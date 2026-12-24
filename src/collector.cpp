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
    runCommand(this, m_docker, psArguments, [both, finish](const Result &r) { both->ps = r; finish(); });
    runCommand(this, m_docker, {"stats", "--no-stream", "--no-trunc", "--format", "{{json .}}"},
               [both, finish](const Result &r) { both->stats = r; finish(); });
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
        diskLoaded = true;
        diskProblem = {};
        for (const Result *result : {&all->ps, &all->verbose, &all->totals})
            if (!result->ok())
                diskProblem = problemOf(*result);
        disk = diskProblem.code.isEmpty() ? parse::dockerDisk(all->verbose.out, all->totals.out, all->ps.out) : Node{};
        emit diskChanged();
    };
    // Measuring large volumes means walking them, which can take a while.
    const int patient = 120000;
    runCommand(this, m_docker, psArguments, [all, finish](const Result &r) { all->ps = r; finish(); });
    runCommand(this, m_docker, {"system", "df", "--verbose", "--format", "{{json .}}"},
               [all, finish](const Result &r) { all->verbose = r; finish(); }, patient);
    runCommand(this, m_docker, {"system", "df", "--format", "{{json .}}"},
               [all, finish](const Result &r) { all->totals = r; finish(); }, patient);
}

void Collector::refreshPods() {
    if (m_podsBusy)
        return;
    m_podsBusy = true;
    runCommand(this, m_kubectl, {"config", "current-context"}, [this](const Result &current) {
        if (!current.started) {
            findKindKubectl(this, m_docker, [this](const QStringList &arguments, const QString &cluster) {
                podsReadOnly = !arguments.isEmpty();
                context = podsReadOnly ? "kind-" + cluster : QString();
                if (podsReadOnly) {
                    readPods(m_docker, arguments);
                } else {
                    pods = {};
                    finishPods({"missing", {}});
                }
            });
            return;
        }
        podsReadOnly = false;
        if (!current.ok()) {
            pods = {};
            context.clear();
            finishPods({"context", current.error});
            return;
        }
        // The context is pinned for every call after, so a switch halfway
        // can't mix two clusters, and a delete goes where the pod was seen.
        context = QString::fromUtf8(current.out).trimmed();
        readPods(m_kubectl, {"--context", context});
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
    m_podsBusy = false;
    podsLoaded = true;
    podsProblem = problem;
    emit podsChanged();
}
