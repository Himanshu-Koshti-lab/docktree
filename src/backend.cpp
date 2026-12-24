#include "backend.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QStandardPaths>
#include <QTimer>

#include <algorithm>
#include <cmath>

#include "parse.h"
#include "treemap.h"

Backend::Backend(QString docker, QString kubectl, QObject *parent)
    : QObject(parent), m_collector(std::move(docker), std::move(kubectl)),
      m_forwarder(m_collector.kubectl()), m_timer(new QTimer(this)) {
    connect(&m_collector, &Collector::useChanged, this, &Backend::dataChanged);
    connect(&m_collector, &Collector::diskChanged, this, &Backend::dataChanged);
    connect(&m_collector, &Collector::podsChanged, this, &Backend::dataChanged);
    connect(&m_collector, &Collector::podsChanged, this, [this] {
        m_forwarder.reload();
        m_outside = m_collector.podsReadOnly ? QList<OutsideForward>() : OutsideForward::running();
        if (std::any_of(m_outside.begin(), m_outside.end(), [](const OutsideForward &f) { return f.kind == "service"; }))
            m_collector.refreshServices();
        updateForwards();
    });
    connect(&m_collector, &Collector::servicesChanged, this, &Backend::updateForwards);
    connect(&m_forwarder, &Forwarder::changed, this, [this] {
        updateForwards();
        // One that moved on to a new pod knows of it before the map does.
        for (const Forward &f : m_forwarder.list())
            if (m_collector.podsLoaded && f.context == m_collector.context && !m_collector.pods.find("p:" + f.space + '/' + f.pod)) {
                m_collector.refreshPods();
                break;
            }
    });
    connect(&m_forwarder, &Forwarder::failed, this, [this](const QString &name, const QString &error) {
        m_failures << QVariantMap{{"name", name}, {"id", ""}, {"error", error}};
    });
    // What an earlier window left running.
    m_forwarder.reload();
    // Neither docker nor a kubelet announces what a container uses, so this
    // one thing is asked for on a timer, and only while the window is in front.
    m_timer->setInterval(5000);
    connect(m_timer, &QTimer::timeout, this, [this] {
        // Docker walks every volume to size it, so the disk is read once a minute.
        if (m_scope == "containers" && m_metric == "disk" && ++m_ticks % 12 != 0)
            return;
        refresh();
    });
}

const Node &Backend::tree() const {
    return m_scope == "pods" ? m_collector.pods : m_metric == "disk" ? m_collector.disk : m_collector.use;
}

const Node *Backend::node(const QString &id) const { return id.isEmpty() ? nullptr : tree().find(id); }

const Node *Backend::root() const {
    const Node *found = node(m_root);
    return found ? found : &tree();
}

bool Backend::loaded() const {
    return m_scope == "pods" ? m_collector.podsLoaded : m_metric == "disk" ? m_collector.diskLoaded : m_collector.useLoaded;
}

Collector::Problem Backend::problem() const {
    return m_scope == "pods" ? m_collector.podsProblem
        : m_metric == "disk" ? m_collector.diskProblem
                             : m_collector.useProblem;
}

void Backend::refresh() {
    if (m_scope == "pods")
        m_collector.refreshPods();
    else if (m_metric == "disk")
        m_collector.refreshDisk();
    else
        m_collector.refreshUse();
}

void Backend::setLive(bool live) {
    if (live == m_live)
        return;
    m_live = live;
    if (live) {
        refresh();
        m_timer->start();
    } else {
        m_timer->stop();
    }
    emit liveChanged();
}

void Backend::setScope(const QString &scope) {
    if (scope == m_scope || (scope != "containers" && scope != "pods"))
        return;
    m_scope = scope;
    m_root.clear();
    m_selected.clear();
    refresh();
    layout();
}

void Backend::setMetric(const QString &metric) {
    if (metric == m_metric || !QStringList{"memory", "cpu", "disk"}.contains(metric))
        return;
    m_metric = metric;
    // A selection that isn't in the other tree goes; the pods' stays.
    if (!node(m_root))
        m_root.clear();
    if (!node(m_selected))
        m_selected.clear();
    refresh();
    layout();
}

void Backend::setFilter(const QString &filter) {
    if (filter == m_filter)
        return;
    m_filter = filter;
    layout();
}

void Backend::setView(double width, double height) {
    if (QSizeF(width, height) == m_view)
        return;
    m_view = {width, height};
    layout();
}

void Backend::dataChanged() {
    if (loaded()) {
        if (!node(m_root))
            m_root.clear();
        if (!node(m_selected))
            m_selected.clear();
    }
    // What disappeared by itself can't be removed any more, and what took its
    // name or its place is something else, that nobody marked. A tree that
    // failed to load says nothing about what is in it.
    m_marks.removeIf([this](const QVariant &value) {
        const QVariantMap mark = value.toMap();
        const QString kind = mark.value("kind").toString(), id = mark.value("id").toString();
        const Collector &c = m_collector;
        bool there = false, changed = false;
        auto look = [&](const Node &tree, bool samePlace) {
            const Node *found = samePlace ? tree.find(id) : nullptr;
            const bool same = found && (kind == "container" || found->info.value("identity") == mark.value("identity"));
            there = there || same;
            changed = changed || !samePlace || (found && !same);
        };
        auto isFrom = [&](const DockerTarget &from) {
            return mark.value("where") == from.name && mark.value("address") == from.host && mark.value("daemon") == from.daemon;
        };
        if (kind == "pod") {
            if (!c.podsLoaded || !c.podsProblem.code.isEmpty())
                return false;
            look(c.pods, mark.value("where") == c.context && mark.value("address") == c.server);
        } else {
            if (kind == "container" && c.useLoaded && c.useProblem.code.isEmpty())
                look(c.use, isFrom(c.useFrom));
            else if (kind == "container" || !c.diskLoaded || !c.diskProblem.code.isEmpty())
                return false;
            if (!there && c.diskLoaded && c.diskProblem.code.isEmpty())
                look(c.disk, isFrom(c.diskFrom));
        }
        if (!there && changed && !busy())
            m_failures << QVariantMap{{"name", mark.value("name")}, {"kind", kind}, {"id", ""}, {"code", "replaced"}, {"error", ""}};
        return !there;
    });
    layout();
}

static bool matches(const Node &node, const QString &filter) {
    if (filter.isEmpty() || node.name.contains(filter, Qt::CaseInsensitive))
        return true;
    return std::any_of(node.children.begin(), node.children.end(),
                       [&](const Node &child) { return matches(child, filter); });
}

void Backend::addTiles(const Node &parent, const QRectF &area, int level, int hue, bool marked) {
    QList<QPair<const Node *, int>> shown; // With their place by name, which picks the color.
    for (int i = 0; i < parent.children.size(); ++i)
        if (parent.children[i].value(m_metric) > 0)
            shown << qMakePair(&parent.children[i], i);
    std::stable_sort(shown.begin(), shown.end(),
                     [this](const auto &a, const auto &b) { return a.first->value(m_metric) > b.first->value(m_metric); });
    QList<double> values;
    for (const auto &entry : std::as_const(shown))
        values << entry.first->value(m_metric);
    const QList<QRectF> rects = squarify(values, area);
    const double gap = level == 0 ? 6 : 2;
    QHash<QString, QVariantList> locals;
    for (const QVariant &forward : std::as_const(m_forwards))
        locals[forward.toMap().value("podId").toString()] << forward.toMap().value("local");
    for (qsizetype i = 0; i < shown.size(); ++i) {
        const Node &child = *shown[i].first;
        const QRectF cell = rects[i];
        const QRectF rect(cell.x(), cell.y(), cell.width() - gap, cell.height() - gap);
        // Too small to see or to point at; the parent's total still counts it.
        if (rect.width() < 3 || rect.height() < 3)
            continue;
        const int own = hue >= 0 ? hue : shown[i].second;
        const bool isMarkedTile = marked || isMarked(child.id);
        const double header = level == 0 ? 30 : 22;
        const bool opens = !child.children.isEmpty() && rect.width() > 40 && rect.height() > header + 16;
        m_tiles << QVariantMap{{"id", child.id},
                               {"kind", child.kind},
                               {"name", child.name},
                               {"type", child.info.value("type")},
                               {"value", child.value(m_metric)},
                               {"state", child.state},
                               {"reclaimable", child.reclaimable > 0},
                               {"x", rect.x()},
                               {"y", rect.y()},
                               {"width", rect.width()},
                               {"height", rect.height()},
                               {"level", level},
                               {"locals", locals.value(child.id)},
                               {"hue", own},
                               {"opens", opens},
                               {"marked", isMarkedTile},
                               {"match", matches(child, m_filter)}};
        if (opens)
            addTiles(child, QRectF(rect.x() + 3, rect.y() + header, rect.width() - 4, rect.height() - header - 1),
                     level + 1, own, isMarkedTile);
    }
}

void Backend::layout() {
    m_tiles.clear();
    const Node *top = root();
    int hue = -1;
    // Inside a group its tiles keep the group's color.
    if (top->kind != "root") {
        for (int i = 0; i < tree().children.size(); ++i)
            if (tree().children[i].find(top->id))
                hue = i;
    }
    if (m_view.width() > 0 && m_view.height() > 0)
        addTiles(*top, QRectF(QPointF(0, 0), m_view + QSizeF(6, 6)), 0, hue, false);
    emit changed();
}

QVariantList Backend::crumbs() const {
    QVariantList found;
    const Node *at = &tree();
    while (!m_root.isEmpty() && at->id != m_root) {
        const Node *next = nullptr;
        for (const Node &child : at->children)
            if (child.find(m_root))
                next = &child;
        if (!next)
            break;
        found << QVariantMap{{"id", next->id}, {"name", next->name}, {"kind", next->kind}, {"type", next->info.value("type")}};
        at = next;
    }
    return found;
}

static void countLeaves(const Node &node, int *all, int *up, int *problems) {
    if (node.kind == "container" || node.kind == "pod") {
        ++*all;
        *up += node.up() ? 1 : 0;
        *problems += node.state == "problem" ? 1 : 0;
        return;
    }
    for (const Node &child : node.children)
        countLeaves(child, all, up, problems);
}

QVariantMap Backend::totals() const {
    int all = 0, up = 0, problems = 0;
    countLeaves(tree(), &all, &up, &problems);
    double marks = 0;
    for (const QVariant &mark : m_marks)
        marks += mark.toMap().value("reclaimable").toDouble();
    return {{"value", tree().value(m_metric)},
            {"count", all},
            {"up", up},
            {"problems", problems},
            {"reclaimable", tree().reclaimable},
            {"markedReclaimable", marks},
            {"memoryTotal", m_scope == "containers" ? m_collector.memoryTotal : 0},
            {"context", m_scope == "pods" ? m_collector.context : QString()}};
}

QVariantMap Backend::describe(const Node &node) const {
    QVariantMap map = node.info;
    map.insert({{"id", node.id},
                {"kind", node.kind},
                {"name", node.name},
                {"state", node.state},
                {"keep", node.keep},
                {"markable", node.markable()},
                {"value", node.value(m_metric)},
                {"memory", node.memory},
                {"cpu", node.cpu},
                {"disk", node.disk},
                {"reclaimable", node.reclaimable},
                {"items", int(node.children.size())}});
    // Where it is, so that what is agreed to there isn't done elsewhere.
    if (m_scope == "pods") {
        map["context"] = map["where"] = m_collector.context;
        map["address"] = m_collector.server;
    } else {
        const DockerTarget &from = dockerFrom();
        map["where"] = from.name;
        map["address"] = from.host;
        map["daemon"] = from.daemon;
        if (node.kind == "container")
            map["identity"] = node.info.value("container");
    }
    return map;
}

QVariantMap Backend::selected() const {
    const Node *found = node(m_selected);
    if (!found)
        return {};
    QVariantMap map = describe(*found);
    const double total = tree().value(m_metric);
    map["share"] = total > 0 ? found->value(m_metric) / total : 0;
    if (const Node *pod = found->kind == "part" ? node(m_selected.section('/', 0, 1)) : found; pod->kind == "pod")
        map["ports"] = portsOf(*pod);
    map["marked"] = isMarked(found->kind == "part" ? m_selected.section('/', 0, 1) : m_selected);
    return map;
}

static void collect(const Node &node, const std::function<bool(const Node &)> &wanted, QList<const Node *> *found) {
    if (wanted(node))
        *found << &node;
    for (const Node &child : node.children)
        collect(child, wanted, found);
}

QVariantList Backend::attention() const {
    QList<const Node *> found;
    const bool disk = m_metric == "disk" && m_scope == "containers";
    collect(tree(), [disk](const Node &n) {
        if (disk)
            return n.reclaimable >= 1e6 && n.children.isEmpty();
        return (n.kind == "container" || n.kind == "pod") && (n.state == "problem" || n.state == "stopped");
    }, &found);
    std::stable_sort(found.begin(), found.end(), [disk](const Node *a, const Node *b) {
        return disk ? a->reclaimable > b->reclaimable : (a->state == "problem") > (b->state == "problem");
    });
    QVariantList list;
    for (const Node *n : std::as_const(found))
        list << describe(*n);
    return list;
}

void Backend::select(const QString &id) {
    if (id == m_selected || (!id.isEmpty() && !node(id)))
        return;
    m_selected = id;
    emit changed();
}

QString Backend::tileAt(double x, double y) const {
    // Later tiles lie inside earlier ones, so the last hit is the innermost.
    for (auto it = m_tiles.crbegin(); it != m_tiles.crend(); ++it) {
        const QVariantMap tile = it->toMap();
        if (QRectF(tile["x"].toDouble(), tile["y"].toDouble(), tile["width"].toDouble(), tile["height"].toDouble())
                .contains(x, y))
            return tile["id"].toString();
    }
    return {};
}

void Backend::move(int dx, int dy) {
    QVariantMap from;
    for (const QVariant &tile : std::as_const(m_tiles))
        if (tile.toMap().value("id") == m_selected)
            from = tile.toMap();
    if (from.isEmpty()) {
        if (!m_tiles.isEmpty())
            select(m_tiles.first().toMap().value("id").toString());
        return;
    }
    auto center = [](const QVariantMap &t) {
        return QPointF(t["x"].toDouble() + t["width"].toDouble() / 2, t["y"].toDouble() + t["height"].toDouble() / 2);
    };
    QString best;
    double nearest = 0;
    for (const QVariant &value : std::as_const(m_tiles)) {
        const QVariantMap tile = value.toMap();
        if (tile["level"] != from["level"] || tile["id"] == from["id"])
            continue;
        const QPointF d = center(tile) - center(from);
        // The gap between the two edges that face each other, then how far off
        // the straight line it lies. A tile that isn't past the edge is not
        // in that direction at all.
        const double along = dx > 0 ? tile["x"].toDouble() - from["x"].toDouble() - from["width"].toDouble()
            : dx < 0                ? from["x"].toDouble() - tile["x"].toDouble() - tile["width"].toDouble()
            : dy > 0                ? tile["y"].toDouble() - from["y"].toDouble() - from["height"].toDouble()
                                    : from["y"].toDouble() - tile["y"].toDouble() - tile["height"].toDouble();
        if (along < -1)
            continue;
        const double distance = along + 2 * std::abs(dx != 0 ? d.y() : d.x()) * 0.5;
        if (best.isEmpty() || distance < nearest) {
            nearest = distance;
            best = tile["id"].toString();
        }
    }
    if (!best.isEmpty())
        select(best);
}

void Backend::next() {
    // Tiles are laid out largest first, so the next at this level is the next
    // in size; after the last it starts over.
    QStringList level;
    QVariant wanted = 0;
    for (const QVariant &tile : std::as_const(m_tiles))
        if (tile.toMap().value("id") == m_selected)
            wanted = tile.toMap().value("level");
    for (const QVariant &tile : std::as_const(m_tiles))
        if (tile.toMap().value("level") == wanted)
            level << tile.toMap().value("id").toString();
    if (!level.isEmpty())
        select(level[(level.indexOf(m_selected) + 1) % level.size()]);
}

void Backend::open(const QString &id) {
    m_root = node(id) && !node(id)->children.isEmpty() ? id : QString();
    if (!node(m_selected) || !root()->find(m_selected) || m_selected == m_root)
        m_selected.clear();
    layout();
}

void Backend::enter(const QString &id) {
    // The deepest group on the way to the tile, but always one that isn't
    // already open: a double click on a pod opens its namespace first.
    const Node *at = root();
    for (const Node &child : at->children) {
        if (child.find(id)) {
            if (child.children.isEmpty())
                return;
            m_root = child.id;
            m_selected = child.id == id ? QString() : id;
            if (m_selected.isEmpty()) {
                const auto largest = std::max_element(child.children.begin(), child.children.end(),
                    [this](const Node &a, const Node &b) { return a.value(m_metric) < b.value(m_metric); });
                m_selected = largest->id;
            }
            layout();
            return;
        }
    }
}

void Backend::up() {
    if (m_root.isEmpty()) {
        select({});
        return;
    }
    const QVariantList trail = crumbs();
    m_selected = m_root;
    m_root = trail.size() > 1 ? trail[trail.size() - 2].toMap().value("id").toString() : QString();
    layout();
}

bool Backend::isMarked(const QString &id) const {
    return std::any_of(m_marks.begin(), m_marks.end(),
                       [&](const QVariant &mark) { return mark.toMap().value("id") == id; });
}

void Backend::toggleMark(const QString &id) {
    if (busy() || lookOnly())
        return;
    const Node *found = node(id);
    // A container can't leave its pod alone, so marking one marks the pod.
    if (found && found->kind == "part")
        found = node(id.section('/', 0, 1));
    if (!found)
        return;
    QList<const Node *> wanted;
    collect(*found, [](const Node &n) { return n.markable(); }, &wanted);
    const bool all = std::all_of(wanted.begin(), wanted.end(), [this](const Node *n) { return isMarked(n->id); });
    for (const Node *n : std::as_const(wanted)) {
        if (all)
            m_marks.removeIf([n](const QVariant &mark) { return mark.toMap().value("id") == n->id; });
        else if (!isMarked(n->id))
            m_marks << describe(*n);
    }
    layout();
}

void Backend::unmark(const QString &id) {
    if (busy())
        return;
    m_marks.removeIf([&](const QVariant &mark) { return mark.toMap().value("id") == id; });
    layout();
}

void Backend::unmarkAll() {
    if (busy())
        return;
    m_marks.clear();
    layout();
}

static QStringList dockerAt(const QVariantMap &target) {
    return QStringList{"docker"} + DockerTarget::argumentsFor(target.value("where").toString(), target.value("address").toString());
}

QList<QStringList> Backend::removal(const QVariantMap &mark) {
    const QString kind = mark.value("kind").toString();
    if (kind == "pod")
        // Asked of the API itself, since `kubectl delete pod` goes by name
        // alone; removalInput() says which pod of that name it has to be.
        return {{"kubectl", "--context", mark.value("where").toString(), "--server", mark.value("address").toString(), "delete",
                 "--raw", "/api/v1/namespaces/" + mark.value("namespace").toString() + "/pods/" + mark.value("pod").toString(),
                 "--filename", "-"}};
    const QStringList docker = dockerAt(mark);
    if (kind == "container") {
        const QString id = mark.value("container").toString();
        // Stopped first rather than removed by force, so a database gets to
        // shut down. Its volumes stay.
        return mark.value("up").toBool() ? QList<QStringList>{docker + QStringList{"stop", id}, docker + QStringList{"rm", id}}
                                         : QList<QStringList>{docker + QStringList{"rm", id}};
    }
    if (kind == "image")
        return {docker + QStringList{"image", "rm", mark.value("image").toString()}};
    if (kind == "volume")
        return {docker + QStringList{"volume", "rm", mark.value("volume").toString()}};
    if (kind == "cache")
        return {docker + QStringList{"builder", "prune", "--all", "--force"}};
    return {};
}

static QByteArray removalInput(const QVariantMap &mark) {
    if (mark.value("kind") != "pod")
        return {};
    // The server compares this in the same step as it deletes.
    return QJsonDocument(QJsonObject{{"apiVersion", "v1"}, {"kind", "DeleteOptions"},
                                     {"preconditions", QJsonObject{{"uid", mark.value("identity").toString()}}}})
        .toJson(QJsonDocument::Compact);
}

void Backend::removeMarked() {
    // Containers go before the images and volumes they hold on to.
    QList<Step> steps;
    for (const bool containers : {true, false})
        for (const QVariant &value : std::as_const(m_marks)) {
            const QVariantMap mark = value.toMap();
            if ((mark.value("kind") == "container") == containers)
                steps << Step{mark, true, removal(mark), removalInput(mark)};
        }
    run(steps);
}

QVariantMap Backend::power(const QString &id) const {
    const Node *found = lookOnly() ? nullptr : node(id);
    QList<const Node *> all;
    if (found)
        collect(*found, [](const Node &n) { return n.kind == "container"; }, &all);
    QStringList up, down;
    for (const Node *n : std::as_const(all))
        (n->info.value("up").toBool() ? up : down) << n->name;
    return {{"stops", !up.isEmpty()}, {"names", up.isEmpty() ? down : up},
            {"target", found ? describe(*found) : QVariantMap()}};
}

void Backend::runPower(const QString &id, bool stop) {
    const Node *found = node(id);
    if (!found || lookOnly())
        return;
    QList<const Node *> all;
    collect(*found, [stop](const Node &n) { return n.kind == "container" && n.info.value("up").toBool() == stop; }, &all);
    QList<Step> steps;
    for (const Node *n : std::as_const(all))
        steps << Step{describe(*n), false, {dockerAt(describe(*n)) + QStringList{stop ? "stop" : "start", n->info.value("container").toString()}}, {}};
    run(steps);
}

void Backend::run(QList<Step> steps) {
    if (busy() || steps.isEmpty())
        return;
    m_busy = std::make_unique<QEventLoopLocker>();
    m_failures.clear();
    emit changed();
    runNext(std::move(steps));
}

void Backend::verify(const QVariantMap &target, std::function<void(const QString &, const QString &)> done) {
    const QString kind = target.value("kind").toString(), identity = target.value("identity").toString();
    // Without knowing what was agreed to, there is nothing to hold it to.
    if (target.value("address").toString().isEmpty() || (identity.isEmpty() && kind != "cache")
        || (kind != "pod" && (target.value("daemon").toString().isEmpty() || !DockerTarget::isLocal(target.value("address").toString())))) {
        done("unknown", {});
        return;
    }
    if (kind == "pod") {
        findCluster(this, m_collector.kubectl(), false, [target, done](const KubeTarget &now) {
            done(now.context == target.value("where") && now.server == target.value("address") ? "" : "moved", {});
        });
        return;
    }
    findDocker(this, m_collector.docker(), [=](const DockerTarget &now) {
        if (now.name != target.value("where") || now.host != target.value("address") || now.daemon != target.value("daemon")) {
            done("moved", {});
            return;
        }
        QStringList question;
        if (kind == "image")
            question = {"image", "inspect", "--format", "{{.ID}}", target.value("image").toString()};
        else if (kind == "volume")
            question = {"volume", "inspect", "--format", "{{.CreatedAt}}", target.value("volume").toString()};
        // A container goes by its id, which is never used again.
        if (question.isEmpty()) {
            done({}, {});
            return;
        }
        runCommand(this, m_collector.docker(), now.arguments + question, [identity, done](const Result &r) {
            if (!r.ok())
                done({}, r.error.isEmpty() ? "docker" : r.error);
            else
                done(QString::fromUtf8(r.out).trimmed() == identity ? "" : "replaced", {});
        });
    });
}

void Backend::skip(QList<Step> steps, const QString &code, const QString &error) {
    const Step step = steps.takeFirst();
    const QString id = step.marked ? step.target.value("id").toString() : QString();
    m_failures << QVariantMap{{"name", step.target.value("name")}, {"kind", step.target.value("kind")}, {"id", id}, {"code", code}, {"error", error}};
    // One that merely failed stays marked, so it can be tried again. One that
    // isn't what was agreed to has to be marked and looked at anew.
    if (!code.isEmpty())
        m_marks.removeIf([&](const QVariant &mark) { return !id.isEmpty() && mark.toMap().value("id") == id; });
    emit changed();
    runNext(std::move(steps));
}

void Backend::runNext(QList<Step> steps) {
    if (steps.isEmpty()) {
        m_busy.reset();
        emit changed();
        refresh();
        return;
    }
    if (steps.first().commands.isEmpty()) {
        const Step step = steps.takeFirst();
        m_marks.removeIf([&](const QVariant &mark) { return step.marked && mark.toMap().value("id") == step.target.value("id"); });
        emit changed();
        runNext(std::move(steps));
        return;
    }
    // Right before each command, as an earlier one can have taken minutes.
    verify(steps.first().target, [this, steps](const QString &code, const QString &error) mutable {
        if (!code.isEmpty() || !error.isEmpty()) {
            skip(std::move(steps), code, error);
            return;
        }
        QStringList command = steps.first().commands.takeFirst();
        const QString program = command.takeFirst() == "kubectl" ? m_collector.kubectl() : m_collector.docker();
        const QByteArray input = steps.first().input;
        // Clearing a large build cache takes minutes.
        runCommand(this, program, command, [this, steps](const Result &result) mutable {
            if (result.ok())
                runNext(std::move(steps));
            else if (steps.first().target.value("kind") == "pod" && result.error.contains("(Conflict)"))
                skip(std::move(steps), "replaced", {});
            else
                skip(std::move(steps), {}, result.error);
        }, 600000, input);
    });
}

void Backend::forward(const QString &id, int remote, int local) {
    const Node *pod = m_collector.pods.find(id);
    if (!pod || pod->kind != "pod" || m_collector.podsReadOnly || remote < 1 || remote > 65535 || !Forwarder::isFree(local))
        return;
    m_failures.clear();
    m_forwarder.start(m_collector.context, *pod, remote, local);
}

void Backend::updateForwards() {
    m_forwards.clear();
    QList<int> own;
    for (const Forward &f : m_forwarder.list()) {
        own << f.local;
        // Another cluster can have a pod of the same name.
        const QString pod = f.context == m_collector.context ? "p:" + f.space + '/' + f.pod : QString();
        m_forwards << QVariantMap{{"id", f.id}, {"podId", pod}, {"pod", f.pod}, {"own", true},
                                  {"remote", f.remote}, {"local", f.local}, {"state", f.state}, {"via", ""}};
    }
    const Node &pods = m_collector.pods;
    for (const OutsideForward &f : std::as_const(m_outside)) {
        // One that names no context took the current one.
        if (!f.context.isEmpty() && f.context != m_collector.context)
            continue;
        for (const auto &[local, remote] : f.ports) {
            if (own.contains(local)) // The kubectl of one of our own.
                continue;
            QList<QPair<const Node *, int>> ends;
            const Node *space = pods.find("n:" + f.space);
            if (f.kind == "service")
                ends = parse::servicePods(m_collector.services, pods, f.space, f.name, remote);
            else if (space)
                for (const Node &pod : space->children)
                    if (f.kind == "pod" ? pod.name == f.name : pod.info.value("workload") == f.kind + '/' + f.name)
                        ends << qMakePair(&pod, parse::podPort(pod, remote));
            // kubectl picks one of a Service's pods and doesn't say which, so
            // each that could be it is shown.
            for (const auto &[pod, port] : std::as_const(ends))
                m_forwards << QVariantMap{{"id", ""}, {"podId", pod->id}, {"pod", pod->name}, {"own", false},
                                          {"remote", port}, {"local", local}, {"state", "active"},
                                          {"via", f.kind == "service" ? "svc/" + f.name : QString()}};
        }
    }
    for (QVariant &value : m_forwards) {
        QVariantMap forward = value.toMap();
        if (const Node *pod = pods.find(forward.value("podId").toString()))
            for (const QVariant &port : pod->info.value("ports").toList())
                if (port.toMap().value("port") == forward.value("remote"))
                    forward["name"] = port.toMap().value("name");
        value = forward;
    }
    layout();
}

QVariantList Backend::portsOf(const Node &pod) const {
    // The ports the pod declares, each with where it is forwarded, then
    // forwards to ports it doesn't declare.
    QVariantList rows, rest;
    for (const QVariant &forward : m_forwards)
        if (forward.toMap().value("podId") == pod.id)
            rest << forward;
    for (const QVariant &declared : pod.info.value("ports").toList()) {
        const QVariantMap port = declared.toMap();
        bool any = false;
        for (qsizetype i = 0; i < rest.size();) {
            QVariantMap row = rest[i].toMap();
            if (row.value("remote") != port.value("port")) {
                ++i;
                continue;
            }
            row["name"] = port.value("name");
            rows << row;
            rest.removeAt(i);
            any = true;
        }
        if (!any)
            rows << QVariantMap{{"id", ""}, {"remote", port.value("port")}, {"name", port.value("name")}, {"local", 0}};
    }
    return rows + rest;
}

void Backend::dismissFailures() {
    m_failures.clear();
    emit changed();
}

QStringList Backend::logCommand(const QString &id) const {
    const Node *found = node(id);
    if (!found || readOnly())
        return {};
    if (found->kind == "container")
        return {m_collector.docker(), "logs", "--follow", "--tail", "500", found->info.value("container").toString()};
    if (found->kind == "pod" || found->kind == "part") {
        QStringList command{m_collector.kubectl(), "--context", m_collector.context, "--namespace",
                            found->info.value("namespace").toString(), "logs", "--follow", "--tail", "500",
                            found->info.value("pod").toString()};
        if (found->kind == "part")
            command << "--container" << found->info.value("part").toString();
        else
            command << "--all-containers" << "--prefix";
        return command;
    }
    return {};
}

void Backend::showLogs(const QString &id) {
    const QStringList command = logCommand(id);
    if (command.isEmpty())
        return;
    const bool omarchy = !QStandardPaths::findExecutable("omarchy-launch-tui").isEmpty();
    if (!QProcess::startDetached(omarchy ? "omarchy-launch-tui" : "xdg-terminal-exec", command)) {
        m_failures = {QVariantMap{{"name", node(id)->name}, {"id", ""}, {"error", "xdg-terminal-exec"}}};
        emit changed();
    }
}
