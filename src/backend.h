#pragma once

#include <QEventLoopLocker>
#include <QObject>
#include <QSet>
#include <QSizeF>
#include <QVariantList>

#include <functional>
#include <memory>

#include "collector.h"
#include "forwards.h"

// The window's state: which tree is shown and measured how, where in it the
// window is, what is selected and marked, and the work of removing it.
class Backend : public QObject {
    Q_OBJECT
    // "containers" or "pods", and "memory", "cpu" or "disk".
    Q_PROPERTY(QString scope READ scope WRITE setScope NOTIFY changed)
    Q_PROPERTY(QString metric READ metric WRITE setMetric NOTIFY changed)
    Q_PROPERTY(QString filter READ filter WRITE setFilter NOTIFY changed)
    // Only while the window is in front are the numbers read again.
    Q_PROPERTY(bool live READ live WRITE setLive NOTIFY liveChanged)
    Q_PROPERTY(bool loaded READ loaded NOTIFY changed)
    // A code the window words ("missing", "context", "failed", "stats"), with
    // the program's own message, if any.
    Q_PROPERTY(QString error READ error NOTIFY changed)
    Q_PROPERTY(QString errorDetail READ errorDetail NOTIFY changed)
    Q_PROPERTY(QVariantList crumbs READ crumbs NOTIFY changed)
    Q_PROPERTY(QVariantList tiles READ tiles NOTIFY changed)
    Q_PROPERTY(QVariantMap totals READ totals NOTIFY changed)
    Q_PROPERTY(QString selectedId READ selectedId NOTIFY changed)
    Q_PROPERTY(QVariantMap selected READ selected NOTIFY changed)
    Q_PROPERTY(QVariantList attention READ attention NOTIFY changed)
    Q_PROPERTY(QVariantList marked READ marked NOTIFY changed)
    // Every port forward to a pod, Docktree's own and those started elsewhere.
    Q_PROPERTY(QVariantList forwards READ forwards NOTIFY changed)
    // There is no kubectl: the pods can be looked at, and nothing else.
    Q_PROPERTY(bool readOnly READ readOnly NOTIFY changed)
    // This Docker is reached over the network, so nothing in it is removed,
    // stopped or started from here; see DockerTarget::isLocal.
    Q_PROPERTY(bool lookOnly READ lookOnly NOTIFY changed)
    // Removing, stopping or starting is under way, and what failed last time.
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(QVariantList failures READ failures NOTIFY changed)

public:
    explicit Backend(QString docker = "docker", QString kubectl = "kubectl", QObject *parent = nullptr);

    QString scope() const { return m_scope; }
    void setScope(const QString &scope);
    QString metric() const { return m_metric; }
    void setMetric(const QString &metric);
    QString filter() const { return m_filter; }
    void setFilter(const QString &filter);
    bool live() const { return m_live; }
    void setLive(bool live);
    bool loaded() const;
    QString error() const { return problem().code; }
    QString errorDetail() const { return problem().detail; }
    QVariantList crumbs() const;
    QVariantList tiles() const { return m_tiles; }
    QVariantMap totals() const;
    QString selectedId() const { return m_selected; }
    QVariantMap selected() const;
    QVariantList attention() const;
    QVariantList marked() const { return m_marks; }
    QVariantList forwards() const { return m_forwards; }
    bool lookOnly() const { return m_scope == "containers" && !DockerTarget::isLocal(dockerFrom().host); }
    bool readOnly() const { return m_scope == "pods" && m_collector.podsReadOnly; }
    bool busy() const { return m_busy != nullptr; }
    QVariantList failures() const { return m_failures; }

    Q_INVOKABLE void refresh();
    Q_INVOKABLE void setView(double width, double height);
    Q_INVOKABLE void select(const QString &id);
    // To the nearest tile at the same level, by arrow; next() goes by size.
    Q_INVOKABLE void move(int dx, int dy);
    Q_INVOKABLE void next();
    // Into the group the tile is or belongs to, and back out.
    Q_INVOKABLE void enter(const QString &id);
    Q_INVOKABLE void open(const QString &id);
    Q_INVOKABLE void up();
    Q_INVOKABLE QString tileAt(double x, double y) const;

    Q_INVOKABLE void toggleMark(const QString &id);
    Q_INVOKABLE void unmark(const QString &id);
    Q_INVOKABLE void unmarkAll();
    Q_INVOKABLE void removeMarked();
    // The containers in this tile that S would stop, or, when none is up, start.
    Q_INVOKABLE QVariantMap power(const QString &id) const;
    Q_INVOKABLE void stop(const QString &id) { runPower(id, true); }
    Q_INVOKABLE void start(const QString &id) { runPower(id, false); }
    // From a port on this machine, and no other, to a pod's.
    Q_INVOKABLE void forward(const QString &pod, int remote, int local);
    Q_INVOKABLE void stopForward(const QString &id) { m_forwarder.stop(id); }
    Q_INVOKABLE int suggestPort(int remote) const { return Forwarder::suggest(remote); }
    Q_INVOKABLE bool portFree(int port) const { return Forwarder::isFree(port); }
    Q_INVOKABLE void showLogs(const QString &id);
    Q_INVOKABLE void dismissFailures();

    // The commands that remove a mark, in order, at the address it was shown
    // with. Nothing is forced: docker and kubectl refuse what is still in use,
    // and the window says so.
    static QList<QStringList> removal(const QVariantMap &mark);
    QStringList logCommand(const QString &id) const;

signals:
    void changed();
    void liveChanged();

private:
    struct Step {
        QVariantMap target; // As it was shown when it was agreed to.
        bool marked = false;
        QList<QStringList> commands; // Each starts with its program.
        QByteArray input;
    };
    const Node &tree() const;
    const DockerTarget &dockerFrom() const { return m_metric == "disk" ? m_collector.diskFrom : m_collector.useFrom; }
    const Node *root() const;
    const Node *node(const QString &id) const;
    Collector::Problem problem() const;
    QVariantMap describe(const Node &node) const;
    bool isMarked(const QString &id) const;
    void addTiles(const Node &parent, const QRectF &area, int level, int hue, bool marked);
    void layout();
    void dataChanged();
    void updateForwards();
    QVariantList portsOf(const Node &pod) const;
    void runPower(const QString &id, bool stop);
    void run(QList<Step> steps);
    void runNext(QList<Step> steps);
    void skip(QList<Step> steps, const QString &code, const QString &error);
    // Whether a target is still where and what it was: an empty code when it
    // is, or "moved", "replaced" or "unknown", or docker's own error.
    void verify(const QVariantMap &target, std::function<void(const QString &code, const QString &error)> done);

    Collector m_collector;
    Forwarder m_forwarder;
    QList<OutsideForward> m_outside;
    class QTimer *m_timer;
    QString m_scope = "containers", m_metric = "memory", m_filter, m_root, m_selected;
    bool m_live = false;
    QSizeF m_view;
    QVariantList m_tiles, m_marks, m_failures, m_forwards;
    // Held while something is being removed, so closing the window doesn't
    // leave the list half done.
    std::unique_ptr<QEventLoopLocker> m_busy;
    int m_ticks = 0;
};
