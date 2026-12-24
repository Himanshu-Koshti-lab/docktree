#include "command.h"

#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QTimer>
#include <QUrl>

#include <csignal>
#include <memory>
#include <sys/prctl.h>

void dieWithParent(QProcess *process) {
    process->setChildProcessModifier([] { ::prctl(PR_SET_PDEATHSIG, SIGTERM); });
}

void runCommand(QObject *context, const QString &program, const QStringList &arguments,
                std::function<void(const Result &)> done, int timeoutMs, const QByteArray &input) {
    auto *process = new QProcess(context);
    auto *timeout = new QTimer(process);
    auto timedOut = std::make_shared<bool>(false);
    timeout->setSingleShot(true);
    QObject::connect(timeout, &QTimer::timeout, process, [process, timedOut] {
        *timedOut = true;
        process->kill();
    });
    QObject::connect(process, &QProcess::errorOccurred, context, [process, done](QProcess::ProcessError error) {
        if (error != QProcess::FailedToStart)
            return;
        Result result;
        result.started = false;
        result.code = -1;
        process->deleteLater();
        done(result);
    });
    QObject::connect(process, &QProcess::finished, context,
                     [process, program, timedOut, done](int code, QProcess::ExitStatus status) {
        Result result;
        result.code = status == QProcess::NormalExit ? code : -1;
        result.out = process->readAllStandardOutput();
        result.error = QString::fromUtf8(process->readAllStandardError()).trimmed().section('\n', -1).left(400);
        if (*timedOut)
            result.error = program.section('/', -1) + ": timed out";
        process->deleteLater();
        done(result);
    });
    dieWithParent(process);
    process->start(program, arguments);
    if (!input.isEmpty())
        process->write(input);
    process->closeWriteChannel();
    timeout->start(timeoutMs);
}

void findKindKubectl(QObject *context, const QString &docker,
                     std::function<void(const QStringList &, const QString &)> done) {
    runCommand(context, docker,
               {"ps", "--filter", "label=io.x-k8s.kind.role=control-plane", "--format",
                "{{.Names}}\t{{.Label \"io.x-k8s.kind.cluster\"}}"},
               [done](const Result &r) {
        const QString first = QString::fromUtf8(r.out).section('\n', 0, 0);
        const QString node = first.section('\t', 0, 0), cluster = first.section('\t', 1).trimmed();
        if (!r.ok() || node.isEmpty())
            done({}, {});
        else
            done({"exec", node, "kubectl", "--kubeconfig", "/etc/kubernetes/admin.conf"}, cluster);
    });
}

void findCluster(QObject *context, const QString &kubectl, bool localOnly, std::function<void(const KubeTarget &)> done) {
    runCommand(context, kubectl, {"config", "current-context"}, [=](const Result &current) {
        KubeTarget target;
        target.started = current.started;
        if (!current.ok()) {
            target.error = current.error.isEmpty() ? "kubectl" : current.error;
            done(target);
            return;
        }
        // The context is pinned for every call after, so a switch halfway
        // can't mix two clusters, and a delete goes where the pod was seen.
        target.context = QString::fromUtf8(current.out).trimmed();
        target.arguments = {"--context", target.context};
        // Reads the file only; nothing is contacted and no helper is run.
        runCommand(context, kubectl, {"--context", target.context, "config", "view", "--minify", "--output", "json"},
                   [target, localOnly, done](const Result &view) mutable {
            const QJsonObject config = QJsonDocument::fromJson(view.out).object();
            const QJsonObject cluster = config.value("clusters").toArray().first().toObject().value("cluster").toObject();
            const QJsonObject user = config.value("users").toArray().first().toObject().value("user").toObject();
            const QString server = cluster.value("server").toString();
            target.server = server;
            const bool local = view.ok() && QHostAddress(QUrl(server).host()).isLoopback() && !cluster.contains("proxy-url")
                && !user.contains("exec") && !user.contains("auth-provider");
            // The address that was checked is the one that is used, whatever
            // the file says by then.
            if (!server.isEmpty())
                target.arguments << "--server" << server;
            if (localOnly && !local)
                target.remote = server.isEmpty() ? target.context : server;
            done(target);
        });
    });
}

QStringList DockerTarget::argumentsFor(const QString &name, const QString &host) {
    // The address itself where that is all there is to it. A TCP one can have
    // certificates that only its context knows.
    if (host.startsWith("unix://") || host.startsWith("ssh://"))
        return {"--host", host};
    return name.isEmpty() ? QStringList() : QStringList{"--context", name};
}

void findDocker(QObject *context, const QString &docker, std::function<void(const DockerTarget &)> done) {
    runCommand(context, docker, {"context", "inspect", "--format", "{{.Name}}\t{{.Endpoints.docker.Host}}"},
               [=](const Result &r) {
        DockerTarget target;
        if (!r.ok()) {
            done(target); // What is asked next says what is wrong.
            return;
        }
        const QString line = QString::fromUtf8(r.out).trimmed();
        target.name = line.section('\t', 0, 0);
        target.host = line.section('\t', 1);
        target.arguments = DockerTarget::argumentsFor(target.name, target.host);
        runCommand(context, docker, target.arguments + QStringList{"info", "--format", "{{.ID}}"},
                   [target, done](const Result &info) mutable {
            if (info.ok())
                target.daemon = QString::fromUtf8(info.out).trimmed();
            done(target);
        });
    });
}

void keepDockerLocal(QObject *context, const QString &docker, std::function<void(const QString &)> done) {
    // Names the current context's address, or DOCKER_HOST, and contacts neither.
    runCommand(context, docker, {"context", "inspect", "--format", "{{.Endpoints.docker.Host}}"}, [done](const Result &r) {
        const QString host = QString::fromUtf8(r.out).trimmed();
        if (!r.started) {
            done({}); // Not installed, which is found out and said later.
        } else if (r.ok() && host.startsWith("unix://")) {
            qunsetenv("DOCKER_CONTEXT");
            qputenv("DOCKER_HOST", host.toUtf8());
            done({});
        } else {
            done(host.isEmpty() ? r.error.isEmpty() ? "docker" : r.error : host);
        }
    });
}
