#pragma once

#include <QHash>
#include <QObject>
#include <QStringList>
#include <QTimer>

#include <optional>

#include "node.h"

class QProcess;

// A `kubectl port-forward` someone else runs: a terminal, a Makefile, a script.
struct OutsideForward {
    QString context, space = "default";
    QString kind; // pod, service, or the workload's kind as pods name their owner
    QString name;
    QList<QPair<int, QString>> ports; // Local, and the other side's number or name.

    // Reads the command line of one; nothing for any other command.
    static std::optional<OutsideForward> parse(const QStringList &command);
    // The ones running now, without the processes in `own`.
    static QList<OutsideForward> running(const QList<qint64> &own = {}, const QString &proc = "/proc");
};

// Docktree's own forwards. Each is one kubectl listening on 127.0.0.1 only,
// and all of them end with this object. One whose pod goes away waits for it,
// or for the pod its Deployment starts instead, and carries on.
class Forwarder : public QObject {
    Q_OBJECT

public:
    struct Forward {
        QString id, context, space, pod, workload;
        int remote = 0, local = 0;
        QString state = "starting"; // starting, active, lost
        QProcess *process = nullptr;
        bool worked = false;
        int tries = 0;
    };

    explicit Forwarder(QString kubectl, QObject *parent = nullptr);
    ~Forwarder() override;

    void start(const QString &context, const Node &pod, int remote, int local);
    void stop(const QString &id);
    const QList<Forward> &list() const { return m_forwards; }
    QList<qint64> processes() const;
    // Tells which pods there are now, which is when a lost one can carry on.
    void podsSeen(const QString &context, const Node &pods);

    static bool isFree(int port);
    // The pod's own port when it can be had here, or the next free one.
    static int suggest(int remote);

signals:
    void changed();
    void failed(const QString &name, const QString &error);
    // A forward is waiting for its pod, so somebody should look.
    void podsWanted();

private:
    Forward *find(const QString &id);
    void run(Forward &forward);
    void ended(const QString &id, const QString &error);
    void drop(Forward &forward);

    QString m_kubectl;
    QList<Forward> m_forwards;
    QTimer m_retry;
    int m_next = 0;
};
