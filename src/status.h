#pragma once

#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QTimer>

#include "collector.h"

class QProcess;

// What `docktree status --json` prints: how many containers and pods there are,
// which are in trouble, and which use the most memory.
QJsonObject statusJson(const Collector &collector);

// Follows both by their own events, for the bar: Docker's container events and
// a watch on the pods. Says something only when the counts or troubles change.
class Watcher : public QObject {
    Q_OBJECT

public:
    explicit Watcher(QString docker = "docker", QString kubectl = "kubectl", QObject *parent = nullptr);
    ~Watcher() override;
    // With localOnly, only what runs on this machine; see Collector.
    void start(bool localOnly = false, const QString &dockerRemote = {});
    QJsonObject json() const;

signals:
    void changed();

private:
    void watchDocker();
    void listContainers();
    void watchPods();
    void followPods(const QString &program, const QStringList &before);
    void losePods(const char *code, const QString &detail);
    void readPods();
    void announce();
    void stop(QProcess *&process);

    QString m_docker, m_kubectl, m_context, m_dockerRemote;
    QProcess *m_events = nullptr, *m_pods = nullptr;
    QTimer m_listSoon, m_dockerRetry, m_podsRetry, m_announceSoon;
    QByteArray m_buffer;
    bool m_replaying = false, m_localOnly = false;
    QHash<QString, QVariantMap> m_podStore;
    QJsonObject m_dockerStatus, m_podStatus, m_last;
    class QFileSystemWatcher *m_config;
};
