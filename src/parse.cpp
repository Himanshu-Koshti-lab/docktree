#include "parse.h"

#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QMap>
#include <QRegularExpression>
#include <QSet>

#include <algorithm>

namespace parse {

const char *const psFormat =
    "{\"id\":{{json .ID}},\"name\":{{json .Names}},\"image\":{{json .Image}},\"state\":{{json .State}},"
    "\"status\":{{json .Status}},\"ports\":{{json .Ports}},"
    "\"project\":{{json (.Label \"com.docker.compose.project\")}},"
    "\"kind\":{{json (.Label \"io.x-k8s.kind.cluster\")}}}";

double size(const QString &text) {
    static const QRegularExpression number("^\\s*([0-9.]+(?:e[+-]?[0-9]+)?)\\s*([kKMGTP]?)(i?)B");
    const auto match = number.match(text);
    if (!match.hasMatch())
        return 0;
    double value = match.captured(1).toDouble();
    const double step = match.captured(3).isEmpty() ? 1000 : 1024;
    const int power = match.captured(2).isEmpty() ? 0 : int(QString("KMGTP").indexOf(match.captured(2).toUpper())) + 1;
    for (int i = 0; i < power; ++i)
        value *= step;
    return value;
}

QList<QJsonObject> jsonLines(const QByteArray &out) {
    QList<QJsonObject> found;
    for (const QByteArray &line : out.split('\n')) {
        const QJsonObject object = QJsonDocument::fromJson(line).object();
        if (!object.isEmpty())
            found << object;
    }
    return found;
}

bool containerProblem(const QJsonObject &container) {
    const QString state = container.value("state").toString();
    // A stopped container keeps its last health check's word, which is no news.
    return state == "restarting" || state == "dead"
        || (state == "running" && container.value("status").toString().contains("(unhealthy)"));
}

static QString containerState(const QJsonObject &c) {
    if (containerProblem(c))
        return "problem";
    const QString state = c.value("state").toString();
    return state == "running" || state == "paused" ? "running" : "stopped";
}

static void sortByName(QList<Node> &nodes) {
    std::sort(nodes.begin(), nodes.end(), [](const Node &a, const Node &b) { return a.name < b.name; });
}

static Node containerNode(const QJsonObject &c) {
    Node node;
    node.id = "c:" + c.value("id").toString();
    node.kind = "container";
    node.name = c.value("name").toString();
    node.state = containerState(c);
    if (!c.value("kind").toString().isEmpty())
        node.keep = "kind-node";
    node.info = {{"container", c.value("id").toString()},
                 {"image", c.value("image").toString()},
                 {"status", c.value("status").toString()},
                 {"ports", c.value("ports").toString()},
                 // Paused containers can be stopped too.
                 {"up", node.state != "stopped" && c.value("state").toString() != "dead"}};
    return node;
}

Node dockerUse(const QByteArray &ps, const QByteArray &stats, double *memoryTotal) {
    QHash<QString, QJsonObject> use;
    double total = 0;
    for (const QJsonObject &s : jsonLines(stats)) {
        use.insert(s.value("ID").toString().left(12), s);
        total = std::max(total, size(s.value("MemUsage").toString().section('/', 1)));
    }
    if (memoryTotal)
        *memoryTotal = total;

    QMap<QString, Node> groups;
    for (const QJsonObject &c : jsonLines(ps)) {
        const QString project = c.value("project").toString(), cluster = c.value("kind").toString();
        const QString key = !cluster.isEmpty() ? "kind/" + cluster : !project.isEmpty() ? "compose/" + project : "none/";
        Node &group = groups[key];
        group.id = "g:" + key;
        group.kind = "group";
        group.name = !cluster.isEmpty() ? cluster : project;
        group.info = {{"type", key.section('/', 0, 0)}};

        Node node = containerNode(c);
        const QJsonObject s = use.value(c.value("id").toString().left(12));
        node.memory = size(s.value("MemUsage").toString().section('/', 0, 0));
        node.cpu = s.value("CPUPerc").toString().remove('%').toDouble();
        group.add(node);
    }
    Node root;
    root.kind = "root";
    for (Node &group : groups) {
        sortByName(group.children);
        root.add(group);
    }
    return root;
}

QStringList volumeNames(const QByteArray &verbose) {
    QStringList names;
    for (const QJsonValue &v : QJsonDocument::fromJson(verbose).object().value("Volumes").toArray())
        names << v.toObject().value("Name").toString();
    return names;
}

Node dockerDisk(const QByteArray &verbose, const QByteArray &totals, const QByteArray &ps, const QByteArray &volumeDetails) {
    const QJsonObject df = QJsonDocument::fromJson(verbose).object();
    double imagesTotal = 0, cacheTotal = 0, cacheReclaimable = 0;
    for (const QJsonObject &t : jsonLines(totals)) {
        const QString type = t.value("Type").toString();
        if (type == "Images")
            imagesTotal = size(t.value("Size").toString());
        if (type == "Build Cache") {
            cacheTotal = size(t.value("Size").toString());
            cacheReclaimable = size(t.value("Reclaimable").toString());
        }
    }
    auto section = [](const char *name) {
        Node node;
        node.id = QString("s:") + name;
        node.kind = "section";
        node.name = name;
        return node;
    };

    Node containers = section("containers");
    QHash<QString, QJsonObject> known;
    for (const QJsonObject &c : jsonLines(ps))
        known.insert(c.value("id").toString().left(12), c);
    QHash<QString, QStringList> volumeUsers;
    for (const QJsonValue &value : df.value("Containers").toArray()) {
        const QJsonObject c = value.toObject();
        for (const QString &mount : c.value("Mounts").toString().split(',', Qt::SkipEmptyParts))
            volumeUsers[mount] << c.value("Names").toString();
        // Only what `docker ps` knows too: it carries the labels that say
        // whether a container may be removed.
        const QString id = c.value("ID").toString().left(12);
        if (!known.contains(id))
            continue;
        Node node = containerNode(known.value(id));
        node.disk = size(c.value("Size").toString());
        containers.add(node);
    }

    Node images = section("images");
    double unique = 0;
    for (const QJsonValue &value : df.value("Images").toArray()) {
        const QJsonObject i = value.toObject();
        const QString repository = i.value("Repository").toString(), tag = i.value("Tag").toString();
        const QString imageId = i.value("ID").toString();
        const bool tagged = repository != "<none>" && tag != "<none>" && !repository.isEmpty();
        Node node;
        node.kind = "image";
        node.name = tagged ? repository + ':' + tag : imageId.section(':', -1).left(12);
        // Removing by tag takes only that tag, as docker's own prompt would.
        node.id = "i:" + (tagged ? node.name : imageId);
        node.disk = size(i.value("UniqueSize").toString());
        unique += node.disk;
        const int users = i.value("Containers").toString().toInt();
        if (users > 0)
            node.keep = "in-use";
        else
            node.reclaimable = node.disk;
        node.state = users > 0 ? "running" : "unused";
        node.info = {{"image", tagged ? node.name : imageId},
                     {"identity", imageId},
                     {"full", size(i.value("Size").toString())},
                     {"created", i.value("CreatedSince").toString()},
                     {"users", users}};
        images.add(node);
    }
    // Layers several images share belong to none of them alone, so they get a
    // tile of their own rather than being counted once per image.
    if (imagesTotal - unique > 1e6) {
        Node shared;
        shared.id = "shared";
        shared.kind = "shared";
        shared.keep = "shared";
        shared.disk = imagesTotal - unique;
        images.add(shared);
    }

    QHash<QString, QString> made;
    for (const QJsonValue &v : QJsonDocument::fromJson(volumeDetails).array())
        made.insert(v.toObject().value("Name").toString(), v.toObject().value("CreatedAt").toString());
    Node volumes = section("volumes");
    static const QRegularExpression anonymous("^[0-9a-f]{64}$");
    for (const QJsonValue &value : df.value("Volumes").toArray()) {
        const QJsonObject v = value.toObject();
        Node node;
        const QString name = v.value("Name").toString();
        node.id = "v:" + name;
        node.kind = "volume";
        // A nameless volume says more by the container it belongs to.
        const QString user = volumeUsers.value(name).join(", ");
        node.name = !anonymous.match(name).hasMatch() ? name
            : user.isEmpty()                          ? name.left(12)
                                                      : user + " (" + name.left(12) + ')';
        node.disk = size(v.value("Size").toString());
        const int links = v.value("Links").toString().toInt();
        if (links > 0)
            node.keep = "in-use";
        else
            node.reclaimable = node.disk;
        node.state = links > 0 ? "running" : "unused";
        node.info = {{"volume", name}, {"identity", made.value(name)}, {"users", links}, {"usedBy", user}};
        volumes.add(node);
    }

    Node cache;
    cache.id = "cache";
    cache.kind = "cache";
    cache.disk = cacheTotal;
    cache.reclaimable = cacheReclaimable;
    cache.state = "unused";
    cache.info = {{"entries", int(df.value("BuildCache").toArray().size())}};

    Node root;
    root.kind = "root";
    root.add(containers);
    root.add(images);
    root.add(volumes);
    root.add(cache);
    return root;
}

QVariantMap podStatus(const QJsonObject &pod) {
    const QJsonObject meta = pod.value("metadata").toObject();
    const QJsonObject status = pod.value("status").toObject();
    const QJsonObject spec = pod.value("spec").toObject();
    // Native sidecars are init containers that keep running beside the app,
    // and kubectl counts them with the app's containers once they've started.
    QSet<QString> sidecars;
    for (const QJsonValue &init : spec.value("initContainers").toArray())
        if (init.toObject().value("restartPolicy").toString() == "Always")
            sidecars << init.toObject().value("name").toString();

    int ready = 0, restarts = 0;
    const QString phase = status.value("phase").toString();
    QString reason = status.value("reason").toString(phase);
    if (reason.isEmpty())
        reason = phase;

    // An init container still working, or failing, is what the pod is doing.
    const QJsonArray inits = status.value("initContainerStatuses").toArray();
    bool initializing = false;
    for (int i = 0; i < inits.size(); ++i) {
        const QJsonObject init = inits[i].toObject();
        const QJsonObject state = init.value("state").toObject();
        restarts += init.value("restartCount").toInt();
        if (sidecars.contains(init.value("name").toString())) {
            ready += init.value("ready").toBool() ? 1 : 0;
            if (init.value("started").toBool())
                continue;
        }
        const QJsonObject terminated = state.value("terminated").toObject();
        if (!terminated.isEmpty() && terminated.value("exitCode").toInt() == 0)
            continue;
        const QString waiting = state.value("waiting").toObject().value("reason").toString();
        if (!waiting.isEmpty() && waiting != "PodInitializing")
            reason = "Init:" + waiting;
        else if (!terminated.isEmpty())
            reason = "Init:" + terminated.value("reason").toString("Error");
        else
            reason = QString("Init:%1/%2").arg(i).arg(inits.size());
        initializing = true;
        break;
    }

    if (!initializing) {
        bool running = false;
        for (const QJsonValue &value : status.value("containerStatuses").toArray()) {
            const QJsonObject c = value.toObject();
            const QJsonObject state = c.value("state").toObject();
            restarts += c.value("restartCount").toInt();
            ready += c.value("ready").toBool() ? 1 : 0;
            const QString waiting = state.value("waiting").toObject().value("reason").toString();
            const QJsonObject terminated = state.value("terminated").toObject();
            if (!waiting.isEmpty())
                reason = waiting;
            else if (!terminated.isEmpty())
                reason = terminated.value("reason").toString("Error");
            else if (state.contains("running"))
                running = true;
        }
        if (reason == "Completed" && running)
            reason = "Running";
    }
    if (meta.contains("deletionTimestamp"))
        reason = "Terminating";

    const int total = int(spec.value("containers").toArray().size() + sidecars.size());
    const bool finished = reason == "Completed" || phase == "Succeeded";
    // A pod on its way up or down isn't in trouble, only not there yet.
    const bool moving = reason == "Terminating" || reason == "ContainerCreating" || reason == "PodInitializing"
        || (initializing && reason.contains('/'));
    return {{"status", reason},
            {"ready", ready},
            {"containers", total},
            {"restarts", restarts},
            {"finished", finished},
            {"healthy", (reason == "Running" && ready == total) || finished},
            {"problem", !finished && !moving && !(reason == "Running" && ready == total)}};
}

QStringList nodeNames(const QByteArray &podList) {
    QStringList names;
    for (const QJsonValue &value : QJsonDocument::fromJson(podList).object().value("items").toArray())
        names << value.toObject().value("spec").toObject().value("nodeName").toString();
    names.removeAll(QString());
    names.removeDuplicates();
    return names;
}

int podPort(const Node &pod, const QString &port) {
    bool number = false;
    const int value = port.toInt(&number);
    if (number)
        return value;
    for (const QVariant &declared : pod.info.value("ports").toList())
        if (declared.toMap().value("name") == port)
            return declared.toMap().value("port").toInt();
    return 0;
}

QList<QPair<const Node *, int>> servicePods(const QJsonObject &services, const Node &pods, const QString &space,
                                            const QString &service, const QString &port) {
    QList<QPair<const Node *, int>> found;
    const Node *group = pods.find("n:" + space);
    for (const QJsonValue &value : services.value("items").toArray()) {
        const QJsonObject meta = value.toObject().value("metadata").toObject();
        const QJsonObject spec = value.toObject().value("spec").toObject();
        const QVariantMap selector = spec.value("selector").toObject().toVariantMap();
        if (!group || meta.value("name") != service || meta.value("namespace") != space || selector.isEmpty())
            continue;
        // The Service's own port may lead to another number or name in the pod.
        QString target = port;
        for (const QJsonValue &p : spec.value("ports").toArray()) {
            const QJsonObject declared = p.toObject();
            if (declared.value("name").toString() == port || QString::number(declared.value("port").toInt()) == port)
                target = declared.contains("targetPort") ? declared.value("targetPort").toVariant().toString()
                                                         : QString::number(declared.value("port").toInt());
        }
        for (const Node &pod : group->children) {
            const QVariantMap labels = pod.info.value("labels").toMap();
            bool all = true;
            for (auto it = selector.begin(); it != selector.end(); ++it)
                all = all && labels.value(it.key()) == it.value();
            const int number = all ? podPort(pod, target) : 0;
            if (number > 0)
                found << qMakePair(&pod, number);
        }
    }
    return found;
}

Node pods(const QByteArray &podList, const QList<QByteArray> &summaries, bool readOnly) {
    QHash<QString, QJsonObject> use;
    for (const QByteArray &summary : summaries) {
        for (const QJsonValue &value : QJsonDocument::fromJson(summary).object().value("pods").toArray()) {
            const QJsonObject pod = value.toObject();
            // By uid: a StatefulSet's new pod has the old one's name. A static
            // pod's uid differs between the two, so it goes by name as well.
            const QJsonObject ref = pod.value("podRef").toObject();
            use.insert(ref.value("uid").toString(), pod);
            use.insert(ref.value("namespace").toString() + '/' + ref.value("name").toString(), pod);
        }
    }

    QMap<QString, Node> namespaces;
    for (const QJsonValue &value : QJsonDocument::fromJson(podList).object().value("items").toArray()) {
        const QJsonObject pod = value.toObject();
        const QJsonObject meta = pod.value("metadata").toObject();
        const QString ns = meta.value("namespace").toString(), name = meta.value("name").toString();
        Node &group = namespaces[ns];
        group.id = "n:" + ns;
        group.kind = "group";
        group.name = ns;
        group.info = {{"type", "namespace"}};

        Node node;
        node.id = "p:" + ns + '/' + name;
        node.kind = "pod";
        node.name = name;
        const QJsonObject stats = use.contains(meta.value("uid").toString()) ? use.value(meta.value("uid").toString())
                                                                            : use.value(ns + '/' + name);
        for (const QJsonValue &containerValue : stats.value("containers").toArray()) {
            const QJsonObject c = containerValue.toObject();
            Node part;
            part.id = node.id + '/' + c.value("name").toString();
            part.kind = "part";
            part.name = c.value("name").toString();
            part.keep = "part";
            part.memory = c.value("memory").toObject().value("workingSetBytes").toDouble();
            part.cpu = c.value("cpu").toObject().value("usageNanoCores").toDouble() / 1e7;
            // What the container wrote itself and its logs. Volumes are left
            // out: a kubelet reports the whole disk behind a local one.
            part.disk = c.value("rootfs").toObject().value("usedBytes").toDouble()
                + c.value("logs").toObject().value("usedBytes").toDouble();
            part.info = {{"namespace", ns}, {"pod", name}, {"part", part.name}};
            node.add(part);
        }
        sortByName(node.children);
        // A pod with one container is that container; a tile inside it would
        // only repeat its name.
        if (node.children.size() == 1)
            node.children.clear();

        const QVariantMap status = podStatus(pod);
        node.state = status.value("problem").toBool() ? "problem" : status.value("finished").toBool() ? "stopped" : "running";
        node.info = status;
        node.info["namespace"] = ns;
        node.info["pod"] = name;
        node.info["identity"] = meta.value("uid").toString();
        node.info["node"] = pod.value("spec").toObject().value("nodeName").toString();
        node.info["created"] =
            double(QDateTime::fromString(meta.value("creationTimestamp").toString(), Qt::ISODate).toMSecsSinceEpoch());
        QString owner, ownerName;
        for (const QJsonValue &reference : meta.value("ownerReferences").toArray()) {
            owner = reference.toObject().value("kind").toString();
            ownerName = reference.toObject().value("name").toString();
        }
        node.info["owner"] = owner;
        // A Deployment makes a ReplicaSet per version, named after itself and
        // a hash, so without the hash it is the same from one to the next.
        if (!owner.isEmpty())
            node.info["workload"] = owner + '/' + (owner == "ReplicaSet" ? ownerName.section('-', 0, -2) : ownerName);
        node.info["labels"] = meta.value("labels").toObject().toVariantMap();
        QVariantList ports;
        const QJsonObject spec = pod.value("spec").toObject();
        for (const QString &list : {QString("containers"), QString("initContainers")})
            for (const QJsonValue &c : spec.value(list).toArray()) {
                if (list == "initContainers" && c.toObject().value("restartPolicy").toString() != "Always")
                    continue;
                for (const QJsonValue &p : c.toObject().value("ports").toArray())
                    // kubectl forwards TCP only.
                    if (p.toObject().value("protocol").toString("TCP") == "TCP")
                        ports << QVariantMap{{"port", p.toObject().value("containerPort").toInt()},
                                             {"name", p.toObject().value("name").toString()}};
            }
        node.info["ports"] = ports;
        // The kubelet runs a static pod from a file; deleting it does nothing.
        if (owner == "Node")
            node.keep = "static-pod";
        if (readOnly)
            node.keep = "read-only";
        group.add(node);
    }
    Node root;
    root.kind = "root";
    for (Node &group : namespaces) {
        sortByName(group.children);
        root.add(group);
    }
    return root;
}

} // namespace parse
