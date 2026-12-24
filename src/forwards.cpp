#include "forwards.h"

#include <QDir>
#include <QFile>
#include <QHostAddress>
#include <QProcess>
#include <QTcpServer>

#include "command.h"

std::optional<OutsideForward> OutsideForward::parse(const QStringList &command) {
    if (command.isEmpty() || command.first().section('/', -1) != "kubectl" || !command.contains("port-forward"))
        return {};
    OutsideForward found;
    QStringList words;
    // The flags whose value is the next word, when it isn't joined with a =.
    static const QStringList valued{"-n", "--namespace", "--context", "--address", "--kubeconfig", "--cluster", "--user",
                                    "-s", "--server", "--token", "--as", "--as-group", "--request-timeout", "-v",
                                    "--pod-running-timeout", "--cache-dir", "--certificate-authority", "--tls-server-name",
                                    "--client-certificate", "--client-key"};
    for (qsizetype i = 1; i < command.size(); ++i) {
        const QString &word = command[i];
        if (!word.startsWith('-')) {
            words << word;
            continue;
        }
        QString flag = word.section('=', 0, 0), value = word.section('=', 1);
        if (!word.contains('=')) {
            if (valued.contains(word))
                value = command.value(++i);
            else if (word.startsWith("-n") && word.size() > 2 && word[1] != '-') { // -nshop
                flag = "-n";
                value = word.mid(2);
            }
        }
        if (flag == "-n" || flag == "--namespace")
            found.space = value;
        else if (flag == "--context")
            found.context = value;
    }
    if (words.value(0) != "port-forward" || words.size() < 3)
        return {};
    const QString target = words[1];
    static const QHash<QString, QString> kinds{
        {"pod", "pod"}, {"pods", "pod"}, {"po", "pod"},
        {"service", "service"}, {"services", "service"}, {"svc", "service"},
        {"deployment", "ReplicaSet"}, {"deployments", "ReplicaSet"}, {"deploy", "ReplicaSet"},
        {"statefulset", "StatefulSet"}, {"statefulsets", "StatefulSet"}, {"sts", "StatefulSet"}};
    found.kind = target.contains('/') ? kinds.value(target.section('/', 0, 0).section('.', 0, 0)) : "pod";
    found.name = target.section('/', -1);
    for (const QString &pair : words.mid(2)) {
        // "8080:80", or "8080" for both. ":80" lets kubectl pick, and only its
        // own output says which.
        const int local = pair.section(':', 0, 0).toInt();
        if (local > 0)
            found.ports << qMakePair(local, pair.section(':', -1));
    }
    if (found.kind.isEmpty() || found.ports.isEmpty())
        return {};
    return found;
}

QList<OutsideForward> OutsideForward::running(const QList<qint64> &own, const QString &proc) {
    QList<OutsideForward> found;
    for (const QString &pid : QDir(proc).entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        bool number = false;
        if (own.contains(pid.toLongLong(&number)) || !number)
            continue;
        QFile file(proc + '/' + pid + "/cmdline");
        if (!file.open(QIODevice::ReadOnly))
            continue;
        QStringList command;
        for (const QByteArray &word : file.readAll().split('\0'))
            command << QString::fromUtf8(word);
        command.removeLast();
        if (const auto forward = parse(command))
            found << *forward;
    }
    return found;
}

Forwarder::Forwarder(QString kubectl, QObject *parent) : QObject(parent), m_kubectl(std::move(kubectl)) {
    // Runs only while a forward waits for its pod.
    m_retry.setInterval(2000);
    connect(&m_retry, &QTimer::timeout, this, &Forwarder::podsWanted);
}

Forwarder::~Forwarder() {
    for (Forward &forward : m_forwards)
        drop(forward);
}

bool Forwarder::isFree(int port) {
    QTcpServer server;
    return port > 0 && port < 65536 && server.listen(QHostAddress::LocalHost, quint16(port));
}

int Forwarder::suggest(int remote) {
    // Ports below 1024 are root's to open: 80 becomes 8080, 443 becomes 8443.
    int port = remote < 1024 ? remote + 8000 : remote;
    for (int i = 0; i < 200 && port < 65536; ++i, ++port)
        if (isFree(port))
            return port;
    return remote;
}

Forwarder::Forward *Forwarder::find(const QString &id) {
    for (Forward &forward : m_forwards)
        if (forward.id == id)
            return &forward;
    return nullptr;
}

QList<qint64> Forwarder::processes() const {
    QList<qint64> found;
    for (const Forward &forward : m_forwards)
        if (forward.process)
            found << forward.process->processId();
    return found;
}

void Forwarder::start(const QString &context, const Node &pod, int remote, int local) {
    Forward forward;
    forward.id = QString("f%1").arg(++m_next);
    forward.context = context;
    forward.space = pod.info.value("namespace").toString();
    forward.pod = pod.name;
    forward.workload = pod.info.value("workload").toString();
    forward.remote = remote;
    forward.local = local;
    m_forwards << forward;
    run(m_forwards.last());
    emit changed();
}

void Forwarder::run(Forward &forward) {
    const QString id = forward.id;
    auto *process = new QProcess(this);
    forward.process = process;
    dieWithParent(process);
    connect(process, &QProcess::readyReadStandardOutput, this, [this, id, process] {
        // "Forwarding from 127.0.0.1:8080 -> 80" says it listens; a line for
        // every connection follows, which is only read to be thrown away.
        const bool listening = process->readAllStandardOutput().contains("Forwarding from");
        Forward *f = find(id);
        if (!listening || !f || f->state == "active")
            return;
        f->state = "active";
        f->worked = true;
        f->tries = 0;
        emit changed();
    });
    connect(process, &QProcess::errorOccurred, this, [this, id](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart)
            ended(id, "kubectl");
    });
    connect(process, &QProcess::finished, this, [this, id, process] {
        ended(id, QString::fromUtf8(process->readAllStandardError()).trimmed().section('\n', -1).left(400));
    });
    process->start(m_kubectl, {"--context", forward.context, "--namespace", forward.space, "port-forward", "--address",
                               "127.0.0.1", "pod/" + forward.pod, QString("%1:%2").arg(forward.local).arg(forward.remote)});
}

void Forwarder::drop(Forward &forward) {
    if (!forward.process)
        return;
    forward.process->disconnect(this);
    forward.process->kill();
    forward.process->waitForFinished(1000);
    forward.process->deleteLater();
    forward.process = nullptr;
}

void Forwarder::ended(const QString &id, const QString &error) {
    Forward *forward = find(id);
    if (!forward)
        return;
    drop(*forward);
    if (!forward->worked) {
        const QString name = QString("%1:%2").arg(forward->pod).arg(forward->remote);
        m_forwards.removeIf([&](const Forward &f) { return f.id == id; });
        emit failed(name, error);
        emit changed();
        return;
    }
    forward->state = "lost";
    m_retry.start();
    emit changed();
}

void Forwarder::stop(const QString &id) {
    if (Forward *forward = find(id))
        drop(*forward);
    m_forwards.removeIf([&](const Forward &f) { return f.id == id; });
    emit changed();
}

void Forwarder::podsSeen(const QString &context, const Node &pods) {
    bool news = false;
    QStringList gone;
    for (Forward &forward : m_forwards) {
        const bool here = forward.context == context;
        const Node *pod = here ? pods.find("p:" + forward.space + '/' + forward.pod) : nullptr;
        // kubectl notices a deleted pod only when it next talks to it.
        if (forward.state == "active" && here && !pod) {
            drop(forward);
            forward.state = "lost";
            news = true;
        }
        if (forward.state != "lost")
            continue;
        auto ready = [](const Node &n) { return n.kind == "pod" && n.info.value("healthy").toBool(); };
        // A StatefulSet's pods aren't interchangeable, and come back under
        // the same name; a Deployment's have a new name and any will do.
        const Node *next = pod && ready(*pod) ? pod : nullptr;
        if (!next && here && forward.workload.startsWith("ReplicaSet/"))
            if (const Node *space = pods.find("n:" + forward.space))
                for (const Node &other : space->children)
                    if (!next && ready(other) && other.info.value("workload") == forward.workload)
                        next = &other;
        if (next) {
            forward.pod = next->name;
            forward.state = "starting";
            ++forward.tries;
            run(forward);
            news = true;
        } else if (++forward.tries > 60) {
            gone << forward.id;
        }
    }
    for (const QString &id : std::as_const(gone)) {
        const Forward *forward = find(id);
        const QString name = QString("%1:%2").arg(forward->pod).arg(forward->remote);
        m_forwards.removeIf([&](const Forward &f) { return f.id == id; });
        emit failed(name, "lost connection to pod");
        news = true;
    }
    const bool waiting = std::any_of(m_forwards.begin(), m_forwards.end(), [](const Forward &f) { return f.state == "lost"; });
    if (waiting && !m_retry.isActive())
        m_retry.start();
    else if (!waiting)
        m_retry.stop();
    if (news)
        emit changed();
}
