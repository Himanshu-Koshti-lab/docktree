#pragma once

#include <QObject>

#include "command.h"
#include "node.h"

// Asks docker and kubectl what is running and what it uses. Each refresh is
// asynchronous and ends in one signal; one asked for while the same is still
// running is dropped, since its answer is on the way.
class Collector : public QObject {
    Q_OBJECT

public:
    // What went wrong, as a code the window words in the user's language:
    // "missing", "context", "failed" or "stats", with the program's own message.
    struct Problem {
        QString code, detail;
    };

    explicit Collector(QString docker = "docker", QString kubectl = "kubectl", QObject *parent = nullptr);

    void refreshUse();
    void refreshDisk();
    void refreshPods();

    Node use, disk, pods;
    Problem useProblem, diskProblem, podsProblem;
    bool useLoaded = false, diskLoaded = false, podsLoaded = false;
    double memoryTotal = 0;
    QString context;

    const QString &docker() const { return m_docker; }
    const QString &kubectl() const { return m_kubectl; }

signals:
    void useChanged();
    void diskChanged();
    void podsChanged();

private:
    void readSummaries(const QByteArray &list);
    void finishPods(const Problem &problem);

    QString m_docker, m_kubectl;
    bool m_useBusy = false, m_diskBusy = false, m_podsBusy = false;
};
