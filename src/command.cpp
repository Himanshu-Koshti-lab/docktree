#include "command.h"

#include <QProcess>
#include <QTimer>

#include <csignal>
#include <memory>
#include <sys/prctl.h>

void dieWithParent(QProcess *process) {
    process->setChildProcessModifier([] { ::prctl(PR_SET_PDEATHSIG, SIGTERM); });
}

void runCommand(QObject *context, const QString &program, const QStringList &arguments,
                std::function<void(const Result &)> done, int timeoutMs) {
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
