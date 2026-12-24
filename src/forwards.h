#pragma once

#include <QFileSystemWatcher>
#include <QObject>
#include <QStringList>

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
    static QList<OutsideForward> running(const QString &proc = "/proc");
};

// One of Docktree's own forwards. It lives in a file of its own in the user's
// runtime folder, which is how the window and the process that keeps it talk.
struct Forward {
    QString id; // The file's name.
    QString kubectl, context, space, pod, workload;
    int remote = 0, local = 0;
    QString state = "starting"; // starting, active, lost, failed
    QString error;
    qint64 keeper = 0; // The process that keeps it, once there is one.

    QString name() const { return QString("%1:%2").arg(pod).arg(remote); }
    bool operator==(const Forward &other) const;

    static QString folder();
    static QString path(const QString &id);
    static std::optional<Forward> load(const QString &id);
    bool save() const;
};

// Keeps one forward for as long as its file is there, with or without a window:
// a kubectl listening on 127.0.0.1 only. When the pod goes away it waits for
// it, or for the pod its Deployment starts instead, and carries on.
class Keeper : public QObject {
    Q_OBJECT

public:
    explicit Keeper(const Forward &forward, QObject *parent = nullptr);
    ~Keeper() override;
    void start();

signals:
    void done();

private:
    void run();
    void ended(const QString &error);
    void look();
    void say(const QString &state);
    void fail(const QString &error);
    void drop();
    QStringList arguments(const QStringList &rest) const;

    Forward m_forward;
    QFileSystemWatcher m_watcher;
    QProcess *m_process = nullptr, *m_gone = nullptr;
    bool m_worked = false;
    int m_tries = 0;
};

// The window's side: starts keepers, and lists what they keep, also those an
// earlier window started.
class Forwarder : public QObject {
    Q_OBJECT

public:
    explicit Forwarder(QString kubectl, QObject *parent = nullptr);

    void start(const QString &context, const Node &pod, int remote, int local);
    void stop(const QString &id);
    const QList<Forward> &list() const { return m_forwards; }
    void reload();

    static bool isFree(int port);
    // The pod's own port when it can be had here, or the next free one.
    static int suggest(int remote);

signals:
    void changed();
    void failed(const QString &name, const QString &error);

private:
    QString m_kubectl;
    QList<Forward> m_forwards;
    QFileSystemWatcher m_watcher;
};
