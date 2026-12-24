#include "forwards.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QHostAddress>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QSaveFile>
#include <QStandardPaths>
#include <QTcpServer>
#include <QTimer>

#include <algorithm>

#include "command.h"
#include "parse.h"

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

QList<OutsideForward> OutsideForward::running(const QString &proc) {
    QList<OutsideForward> found;
    for (const QString &pid : QDir(proc).entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        bool number = false;
        pid.toLongLong(&number);
        if (!number)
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

bool Forward::operator==(const Forward &o) const {
    return id == o.id && context == o.context && space == o.space && pod == o.pod && remote == o.remote && local == o.local
        && state == o.state;
}

QString Forward::folder() { return QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation) + "/docktree"; }

QString Forward::path(const QString &id) { return folder() + '/' + id + ".json"; }

std::optional<Forward> Forward::load(const QString &id) {
    QFile file(path(id));
    if (!file.open(QIODevice::ReadOnly))
        return {};
    const QJsonObject o = QJsonDocument::fromJson(file.readAll()).object();
    Forward f;
    f.id = id;
    f.kubectl = o.value("kubectl").toString();
    f.context = o.value("context").toString();
    f.space = o.value("space").toString();
    f.pod = o.value("pod").toString();
    f.workload = o.value("workload").toString();
    f.remote = o.value("remote").toInt();
    f.local = o.value("local").toInt();
    f.state = o.value("state").toString();
    f.error = o.value("error").toString();
    f.keeper = o.value("keeper").toInteger();
    if (f.kubectl.isEmpty() || f.pod.isEmpty() || f.remote < 1 || f.local < 1)
        return {};
    return f;
}

bool Forward::save() const {
    const QJsonObject o{{"kubectl", kubectl}, {"context", context}, {"space", space},   {"pod", pod},     {"workload", workload},
                        {"remote", remote},   {"local", local},     {"state", state},   {"error", error}, {"keeper", keeper}};
    QSaveFile file(path(id));
    file.setDirectWriteFallback(false);
    return file.open(QIODevice::WriteOnly) && file.write(QJsonDocument(o).toJson(QJsonDocument::Compact)) > 0 && file.commit();
}

Keeper::Keeper(const Forward &forward, QObject *parent) : QObject(parent), m_forward(forward) {
    m_forward.keeper = QCoreApplication::applicationPid();
    // Taking the file away is how a forward is stopped. The runtime folder
    // goes when the user logs out, and the forward with it.
    m_watcher.addPath(Forward::folder());
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, this, [this] {
        if (!QFile::exists(Forward::path(m_forward.id)))
            emit done();
    });
}

Keeper::~Keeper() { drop(); }

void Keeper::start() {
    say("starting");
    run();
}

QStringList Keeper::arguments(const QStringList &rest) const {
    return QStringList{"--context", m_forward.context, "--namespace", m_forward.space} + rest;
}

void Keeper::say(const QString &state) {
    m_forward.state = state;
    // Never written anew once it is gone, or a stopped forward would return.
    if (!QFile::exists(Forward::path(m_forward.id)) || !m_forward.save())
        QTimer::singleShot(0, this, &Keeper::done);
}

void Keeper::fail(const QString &error) {
    drop();
    m_forward.error = error;
    say("failed");
    QTimer::singleShot(0, this, &Keeper::done);
}

void Keeper::run() {
    m_process = new QProcess(this);
    dieWithParent(m_process);
    connect(m_process, &QProcess::readyReadStandardOutput, this, [this] {
        // "Forwarding from 127.0.0.1:8080 -> 80" says it listens; a line for
        // every connection follows, which is only read to be thrown away.
        if (!m_process->readAllStandardOutput().contains("Forwarding from") || m_forward.state == "active")
            return;
        m_worked = true;
        m_tries = 0;
        say("active");
    });
    // So does what it says about connections that broke, but for the last of it.
    connect(m_process, &QProcess::readyReadStandardError, this, [this] {
        const QString said = QString::fromUtf8(m_process->readAllStandardError()).trimmed();
        if (!said.isEmpty())
            m_forward.error = said.section('\n', -1).left(400);
    });
    connect(m_process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart)
            ended("kubectl");
    });
    connect(m_process, &QProcess::finished, this, [this] { ended(m_forward.error); });
    m_forward.error.clear();
    m_process->start(m_forward.kubectl, arguments({"port-forward", "--address", "127.0.0.1", "pod/" + m_forward.pod,
                                                   QString("%1:%2").arg(m_forward.local).arg(m_forward.remote)}));

    // The forward itself notices a deleted pod only when it next talks to it.
    m_gone = new QProcess(this);
    dieWithParent(m_gone);
    m_gone->setStandardOutputFile(QProcess::nullDevice());
    m_gone->setStandardErrorFile(QProcess::nullDevice());
    connect(m_gone, &QProcess::finished, this, [this](int code, QProcess::ExitStatus status) {
        if (code == 0 && status == QProcess::NormalExit && m_worked)
            ended({});
    });
    m_gone->start(m_forward.kubectl, arguments({"wait", "--for=delete", "pod/" + m_forward.pod, "--timeout=-1s"}));
}

void Keeper::drop() {
    for (QProcess **process : {&m_process, &m_gone}) {
        if (!*process)
            continue;
        (*process)->disconnect(this);
        (*process)->kill();
        (*process)->waitForFinished(1000);
        (*process)->deleteLater();
        *process = nullptr;
    }
}

void Keeper::ended(const QString &error) {
    drop();
    if (!m_worked) {
        fail(error);
        return;
    }
    say("lost");
    // At once the first time, and then at a pace that leaves the cluster alone.
    QTimer::singleShot(m_tries == 0 ? 0 : 2000, this, &Keeper::look);
}

void Keeper::look() {
    if (++m_tries > 60) {
        fail("lost connection to pod");
        return;
    }
    runCommand(this, m_forward.kubectl, arguments({"--request-timeout=10s", "get", "pods", "--output", "json"}), [this](const Result &r) {
        const Node pods = r.ok() ? parse::pods(r.out, {}) : Node();
        auto ready = [](const Node &n) { return n.kind == "pod" && n.info.value("healthy").toBool(); };
        // A StatefulSet's pods aren't interchangeable, and come back under
        // the same name; a Deployment's have a new name and any will do.
        const Node *next = pods.find("p:" + m_forward.space + '/' + m_forward.pod);
        if (next && !ready(*next))
            next = nullptr;
        if (!next && m_forward.workload.startsWith("ReplicaSet/"))
            if (const Node *space = pods.find("n:" + m_forward.space))
                for (const Node &other : space->children)
                    if (!next && ready(other) && other.info.value("workload") == m_forward.workload)
                        next = &other;
        if (!next) {
            QTimer::singleShot(2000, this, &Keeper::look);
            return;
        }
        m_forward.pod = next->name;
        say("starting");
        run();
    });
}

Forwarder::Forwarder(QString kubectl, QObject *parent) : QObject(parent), m_kubectl(std::move(kubectl)) {
    QDir().mkpath(Forward::folder());
    m_watcher.addPath(Forward::folder());
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, this, &Forwarder::reload);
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

void Forwarder::start(const QString &context, const Node &pod, int remote, int local) {
    Forward forward;
    forward.id = QString("%1-%2").arg(QDateTime::currentMSecsSinceEpoch()).arg(local);
    forward.kubectl = m_kubectl;
    forward.context = context;
    forward.space = pod.info.value("namespace").toString();
    forward.pod = pod.name;
    forward.workload = pod.info.value("workload").toString();
    forward.remote = remote;
    forward.local = local;
    // A process of its own, so it outlives this one. The tests' programs are
    // beside docktree too.
    QProcess keeper;
    keeper.setProgram(QCoreApplication::applicationDirPath() + "/docktree");
    keeper.setArguments({"forward", forward.id});
    keeper.setWorkingDirectory("/");
    keeper.setStandardInputFile(QProcess::nullDevice());
    keeper.setStandardOutputFile(QProcess::nullDevice());
    keeper.setStandardErrorFile(QProcess::nullDevice());
    if (!forward.save() || !keeper.startDetached()) {
        QFile::remove(Forward::path(forward.id));
        emit failed(forward.name(), "docktree");
        emit changed();
        return;
    }
    reload();
}

void Forwarder::stop(const QString &id) {
    if (std::any_of(m_forwards.begin(), m_forwards.end(), [&](const Forward &f) { return f.id == id; }))
        QFile::remove(Forward::path(id));
    reload();
}

// Whether the process that keeps it is there; one that was killed can't say.
static bool isKept(const Forward &forward) {
    if (forward.keeper == 0) // Hasn't begun yet.
        return QFileInfo(Forward::path(forward.id)).lastModified().secsTo(QDateTime::currentDateTime()) < 10;
    QFile command(QString("/proc/%1/cmdline").arg(forward.keeper));
    return command.open(QIODevice::ReadOnly) && command.readAll().split('\0').contains(forward.id.toUtf8());
}

void Forwarder::reload() {
    QList<Forward> now;
    bool news = false;
    for (const QFileInfo &file : QDir(Forward::folder()).entryInfoList({"*.json"}, QDir::Files, QDir::Name)) {
        const auto forward = Forward::load(file.completeBaseName());
        if (forward && forward->state != "failed" && isKept(*forward)) {
            now << *forward;
            continue;
        }
        QFile::remove(file.filePath());
        if (forward && forward->state == "failed") {
            emit failed(forward->name(), forward->error);
            news = true;
        }
    }
    if (now == m_forwards && !news)
        return;
    m_forwards = now;
    emit changed();
}
