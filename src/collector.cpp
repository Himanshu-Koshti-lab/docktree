#include "collector.h"

#include <QJsonDocument>

#include <memory>

#include "parse.h"

Collector::Collector(QString docker, QString kubectl, QObject *parent)
    : QObject(parent), m_docker(std::move(docker)), m_kubectl(std::move(kubectl)) {}

static Collector::Problem problemOf(const Result &result) {
    if (!result.started)
        return {"missing", {}};
    return result.ok() ? Collector::Problem{} : Collector::Problem{"failed", result.error};
}

static const QStringList psArguments{"ps", "--all", "--no-trunc", "--format", parse::psFormat};

void Collector::refreshUse() {
    if (!dockerRemote.isEmpty()) {
        useLoaded = true;
        useProblem = {"remote", dockerRemote};
        emit useChanged();
        return;
    }
    if (m_useBusy)
        return;
    m_useBusy = true;
    // Both at once: `docker stats` takes two seconds to measure the CPU.
    struct Both {
        int left = 2;
        Result ps, stats;
    };
    auto both = std::make_shared<Both>();
    auto finish = [this, both] {
        if (--both->left > 0)
            return;
        m_useBusy = false;
        useLoaded = true;
        useProblem = problemOf(both->ps);
        if (useProblem.code.isEmpty()) {
            use = parse::dockerUse(both->ps.out, both->stats.out, &memoryTotal);
            // A container that stops halfway can fail the stats; the list still stands.
            if (!both->stats.ok())
                useProblem = {"stats", both->stats.error};
        } else {
            use = {};
        }
        emit useChanged();
    };
    findDocker(this, m_docker, [=](const DockerTarget &from) {
        useFrom = from;
        runCommand(this, m_docker, from.arguments + psArguments, [both, finish](const Result &r) { both->ps = r; finish(); });
        runCommand(this, m_docker, from.arguments + QStringList{"stats", "--no-stream", "--no-trunc", "--format", "{{json .}}"},
                   [both, finish](const Result &r) { both->stats = r; finish(); });
    });
}

void Collector::refreshDisk() {
    if (m_diskBusy)
        return;
    m_diskBusy = true;
    struct All {
        int left = 3;
        Result ps, verbose, totals;
    };
    auto all = std::make_shared<All>();
    auto finish = [this, all] {
        if (--all->left > 0)
            return;
        m_diskBusy = false;
        diskProblem = {};
        for (const Result *result : {&all->ps, &all->verbose, &all->totals})
            if (!result->ok())
                diskProblem = problemOf(*result);
        if (!diskProblem.code.isEmpty()) {
            disk = {};
            diskLoaded = true;
            emit diskChanged();
            return;
        }
        // Only this says when a volume was made, which is what tells it from
        // another of the same name. It names those it finds and fails for one
        // that has gone since.
        const QStringList volumes = parse::volumeNames(all->verbose.out);
        auto show = [this, all](const QByteArray &details) {
            disk = parse::dockerDisk(all->verbose.out, all->totals.out, all->ps.out, details);
            m_diskBusy = false;
            diskLoaded = true;
            emit diskChanged();
        };
        if (volumes.isEmpty()) {
            show({});
            return;
        }
        m_diskBusy = true;
        runCommand(this, m_docker, diskFrom.arguments + QStringList{"volume", "inspect"} + volumes,
                   [show](const Result &r) { show(r.out); });
    };
    // Measuring large volumes means walking them, which can take a while.
    const int patient = 120000;
    findDocker(this, m_docker, [=](const DockerTarget &from) {
        diskFrom = from;
        runCommand(this, m_docker, from.arguments + psArguments, [all, finish](const Result &r) { all->ps = r; finish(); });
        runCommand(this, m_docker, from.arguments + QStringList{"system", "df", "--verbose", "--format", "{{json .}}"},
                   [all, finish](const Result &r) { all->verbose = r; finish(); }, patient);
        runCommand(this, m_docker, from.arguments + QStringList{"system", "df", "--format", "{{json .}}"},
                   [all, finish](const Result &r) { all->totals = r; finish(); }, patient);
    });
}

void Collector::refreshPods() {
    if (m_podsBusy)
        return;
    m_podsBusy = true;
    findCluster(this, m_kubectl, localOnly, [this](const KubeTarget &cluster) {
        podsReadOnly = false;
        context = cluster.context;
        server = cluster.server;
        if (!cluster.remote.isEmpty()) {
            finishPods({"remote", cluster.remote});
        } else if (cluster.started && !cluster.error.isEmpty()) {
            finishPods({"context", cluster.error});
        } else if (cluster.started) {
            readPods(m_kubectl, cluster.arguments);
        } else if (!dockerRemote.isEmpty()) {
            finishPods({"missing", {}});
        } else {
            findKindKubectl(this, m_docker, [this](const QStringList &arguments, const QString &name) {
                podsReadOnly = !arguments.isEmpty();
                if (podsReadOnly) {
                    context = "kind-" + name;
                    readPods(m_docker, arguments);
                } else {
                    finishPods({"missing", {}});
                }
            });
        }
    });
}

void Collector::readPods(const QString &program, const QStringList &before) {
    runCommand(this, program,
               before + QStringList{"--request-timeout=10s", "get", "pods", "--all-namespaces", "--output", "json"},
               [this, program, before](const Result &list) {
        if (!list.ok()) {
            pods = {};
            finishPods(problemOf(list));
            return;
        }
        readSummaries(program, before, list.out);
    });
}

void Collector::refreshServices() {
    if (m_servicesBusy || podsReadOnly || context.isEmpty())
        return;
    m_servicesBusy = true;
    runCommand(this, m_kubectl,
               {"--context", context, "--request-timeout=10s", "get", "services", "--all-namespaces", "--output", "json"},
               [this](const Result &r) {
        m_servicesBusy = false;
        const QJsonObject found = QJsonDocument::fromJson(r.out).object();
        if (!r.ok() || found == services)
            return;
        services = found;
        emit servicesChanged();
    });
}

void Collector::readSummaries(const QString &program, const QStringList &before, const QByteArray &list) {
    const QStringList nodes = parse::nodeNames(list);
    if (nodes.isEmpty()) {
        pods = parse::pods(list, {}, podsReadOnly);
        finishPods({});
        return;
    }
    struct Summaries {
        qsizetype left;
        QList<QByteArray> found;
        Problem problem;
    };
    auto all = std::make_shared<Summaries>(Summaries{nodes.size(), {}, {}});
    for (const QString &node : nodes) {
        runCommand(this, program,
                   before + QStringList{"--request-timeout=10s", "get", "--raw", "/api/v1/nodes/" + node + "/proxy/stats/summary"},
                   [this, all, list](const Result &r) {
            if (r.ok())
                all->found << r.out;
            else
                all->problem = {"stats", r.error};
            if (--all->left > 0)
                return;
            pods = parse::pods(list, all->found, podsReadOnly);
            finishPods(all->problem);
        });
    }
}

void Collector::finishPods(const Problem &problem) {
    if (!problem.code.isEmpty() && problem.code != "stats")
        pods = {};
    m_podsBusy = false;
    podsLoaded = true;
    podsProblem = problem;
    emit podsChanged();
}
