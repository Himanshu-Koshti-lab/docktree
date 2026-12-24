#include "status.h"

#include <QDir>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QJsonArray>
#include <QJsonDocument>
#include <QProcess>

#include <algorithm>

#include "parse.h"

static void leaves(const Node &node, QList<const Node *> *found) {
    if (node.kind == "container" || node.kind == "pod") {
        *found << &node;
        return;
    }
    for (const Node &child : node.children)
        leaves(child, found);
}

static QJsonObject side(const Node &tree, const Collector::Problem &problem) {
    QList<const Node *> all;
    leaves(tree, &all);
    int up = 0;
    QJsonArray problems, top;
    for (const Node *n : std::as_const(all)) {
        up += n->up() ? 1 : 0;
        if (n->state == "problem")
            problems << QJsonObject{{"name", n->name}, {"status", n->info.value("status").toString()}};
    }
    std::stable_sort(all.begin(), all.end(), [](const Node *a, const Node *b) { return a->memory > b->memory; });
    for (const Node *n : all.mid(0, 5))
        if (n->memory > 0)
            top << QJsonObject{{"name", n->name}, {"memory", n->memory}, {"cpu", n->cpu}};
    return {{"error", problem.code}, {"detail", problem.detail}, {"up", up},     {"total", int(all.size())},
            {"memory", tree.memory}, {"cpu", tree.cpu},          {"problems", problems}, {"top", top}};
}

QJsonObject statusJson(const Collector &collector) {
    QJsonObject containers = side(collector.use, collector.useProblem);
    containers["memoryTotal"] = collector.memoryTotal;
    QJsonObject pods = side(collector.pods, collector.podsProblem);
    pods["context"] = collector.context;
    return {{"containers", containers}, {"pods", pods}};
}

Watcher::Watcher(QString docker, QString kubectl, QObject *parent)
    : QObject(parent), m_docker(std::move(docker)), m_kubectl(std::move(kubectl)), m_config(new QFileSystemWatcher(this)) {
    // One compose command makes a burst of events; the list is read once after.
    for (QTimer *timer : {&m_listSoon, &m_dockerRetry, &m_podsRetry, &m_announceSoon})
        timer->setSingleShot(true);
    m_listSoon.setInterval(300);
    m_announceSoon.setInterval(100);
    // Nothing announces a daemon or cluster coming back, so a lost one is
    // tried again now and then.
    m_dockerRetry.setInterval(30000);
    m_podsRetry.setInterval(30000);
    connect(&m_listSoon, &QTimer::timeout, this, &Watcher::listContainers);
    connect(&m_dockerRetry, &QTimer::timeout, this, &Watcher::watchDocker);
    connect(&m_podsRetry, &QTimer::timeout, this, &Watcher::watchPods);
    connect(&m_announceSoon, &QTimer::timeout, this, &Watcher::announce);
    // Another context is another cluster. kubectl replaces the file, so the
    // folder is watched and the file's change noticed through the context.
    const QString path = qEnvironmentVariable("KUBECONFIG", QDir::homePath() + "/.kube/config").section(':', 0, 0);
    m_config->addPath(QFileInfo(path).absolutePath());
    connect(m_config, &QFileSystemWatcher::directoryChanged, this, [this] {
        runCommand(this, m_kubectl, {"config", "current-context"}, [this](const Result &r) {
            if (r.started && QString::fromUtf8(r.out).trimmed() != m_context)
                watchPods();
        });
    });
}

Watcher::~Watcher() {
    stop(m_events);
    stop(m_pods);
}

void Watcher::stop(QProcess *&process) {
    if (!process)
        return;
    process->disconnect(this);
    process->kill();
    process->waitForFinished(1000);
    process->deleteLater();
    process = nullptr;
}

void Watcher::start(bool localOnly, const QString &dockerRemote) {
    m_localOnly = localOnly;
    m_dockerRemote = dockerRemote;
    watchDocker();
    watchPods();
}

void Watcher::watchDocker() {
    if (!m_dockerRemote.isEmpty()) {
        m_dockerStatus = side({}, {"remote", m_dockerRemote});
        m_announceSoon.start();
        return;
    }
    stop(m_events);
    m_events = new QProcess(this);
    dieWithParent(m_events);
    connect(m_events, &QProcess::readyReadStandardOutput, this, [this] {
        m_events->readAllStandardOutput();
        m_listSoon.start();
    });
    connect(m_events, &QProcess::finished, this, [this] { listContainers(); m_dockerRetry.start(); });
    QStringList arguments{"events", "--filter", "type=container", "--format", "{{.Action}}"};
    // Every health check is an exec with events of its own; those say nothing.
    for (const char *event : {"create", "start", "restart", "die", "destroy", "pause", "unpause", "rename", "health_status"})
        arguments << "--filter" << QString("event=") + event;
    m_events->start(m_docker, arguments);
    listContainers();
}

void Watcher::listContainers() {
    runCommand(this, m_docker, {"ps", "--all", "--no-trunc", "--format", parse::psFormat}, [this](const Result &r) {
        if (!r.started)
            m_dockerStatus = side({}, {"missing", {}});
        else if (!r.ok())
            m_dockerStatus = side({}, {"failed", r.error});
        else
            m_dockerStatus = side(parse::dockerUse(r.out, {}), {});
        m_announceSoon.start();
    });
}

void Watcher::watchPods() {
    m_podsRetry.stop();
    findCluster(this, m_kubectl, m_localOnly, [this](const KubeTarget &cluster) {
        if (!cluster.remote.isEmpty()) {
            losePods("remote", cluster.remote);
            // Remembered, so that only another context has it looked at again.
            m_context = cluster.context;
            return;
        }
        if (cluster.started && cluster.error.isEmpty()) {
            m_context = cluster.context;
            followPods(m_kubectl, cluster.arguments);
            return;
        }
        if (cluster.started || !m_dockerRemote.isEmpty()) {
            losePods(cluster.started ? "context" : "missing", cluster.started ? cluster.error : QString());
            return;
        }
        findKindKubectl(this, m_docker, [this](const QStringList &arguments, const QString &cluster) {
            if (arguments.isEmpty()) {
                losePods("missing", {});
                return;
            }
            m_context = "kind-" + cluster;
            // What runs inside a container outlives the `docker exec` that
            // started it, so there it ends by itself and is started again.
            QStringList bounded = arguments;
            bounded.insert(2, "timeout");
            bounded.insert(3, "600");
            followPods(m_docker, bounded);
        });
    });
}

void Watcher::losePods(const char *code, const QString &detail) {
    stop(m_pods);
    m_context.clear();
    m_podStore.clear();
    m_podStatus = side({}, {code, detail});
    m_podsRetry.start(30000);
    m_announceSoon.start();
}

void Watcher::followPods(const QString &program, const QStringList &before) {
    stop(m_pods);
    m_buffer.clear();
    // A watch starts by telling every pod again, so the old ones go with
    // the first event, not now, which would show none for a moment.
    m_replaying = true;
    m_pods = new QProcess(this);
    dieWithParent(m_pods);
    connect(m_pods, &QProcess::readyReadStandardOutput, this, &Watcher::readPods);
    connect(m_pods, &QProcess::finished, this, [this](int code) {
        const QString error = QString::fromUtf8(m_pods->readAllStandardError()).trimmed().section('\n', -1).left(400);
        // The API server ends a watch after a while, and so does the timeout
        // above, with 124; that is no failure.
        if ((code == 0 || code == 124) && !m_podStore.isEmpty() && !m_replaying) {
            m_podsRetry.start(1000);
            return;
        }
        m_podStore.clear();
        m_podStatus = side({}, {"failed", error});
        m_podsRetry.start(30000);
        m_announceSoon.start();
    });
    m_pods->start(program, before + QStringList{"get", "pods", "--all-namespaces", "--output", "json", "--watch",
                                                "--output-watch-events"});
}

void Watcher::readPods() {
    m_buffer += m_pods->readAllStandardOutput();
    for (qsizetype end; (end = m_buffer.indexOf('\n')) >= 0;) {
        const QJsonObject event = QJsonDocument::fromJson(m_buffer.left(end)).object();
        m_buffer.remove(0, end + 1);
        const QJsonObject pod = event.value("object").toObject();
        if (pod.value("kind").toString() != "Pod")
            continue;
        if (m_replaying)
            m_podStore.clear();
        m_replaying = false;
        const QJsonObject meta = pod.value("metadata").toObject();
        const QString key = meta.value("namespace").toString() + '/' + meta.value("name").toString();
        if (event.value("type").toString() == "DELETED")
            m_podStore.remove(key);
        else
            m_podStore.insert(key, parse::podStatus(pod));
    }
    int up = 0;
    QJsonArray problems;
    QStringList keys = m_podStore.keys();
    keys.sort();
    for (const QString &key : std::as_const(keys)) {
        const QVariantMap pod = m_podStore.value(key);
        up += pod.value("finished").toBool() || pod.value("problem").toBool() ? 0 : 1;
        if (pod.value("problem").toBool())
            problems << QJsonObject{{"name", key.section('/', 1)}, {"status", pod.value("status").toString()}};
    }
    m_podStatus = {{"error", ""}, {"detail", ""}, {"up", up}, {"total", int(m_podStore.size())}, {"problems", problems},
                   {"context", m_context}};
    m_announceSoon.start();
}

QJsonObject Watcher::json() const { return {{"containers", m_dockerStatus}, {"pods", m_podStatus}}; }

void Watcher::announce() {
    if (m_dockerStatus.isEmpty() || m_podStatus.isEmpty() || json() == m_last)
        return;
    m_last = json();
    emit changed();
}
