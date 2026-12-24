#pragma once

#include <QJsonObject>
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
    // Only wanted while someone forwards a port through a Service.
    void refreshServices();

    Node use, disk, pods;
    Problem useProblem, diskProblem, podsProblem;
    bool useLoaded = false, diskLoaded = false, podsLoaded = false;
    double memoryTotal = 0;
    QString context;
    // There is no kubectl, and the pods were read through a kind node instead:
    // good for looking, not for doing.
    bool podsReadOnly = false;
    QJsonObject services;

    const QString &docker() const { return m_docker; }
    const QString &kubectl() const { return m_kubectl; }

signals:
    void useChanged();
    void diskChanged();
    void podsChanged();
    void servicesChanged();

private:
    void readPods(const QString &program, const QStringList &before);
    void readSummaries(const QString &program, const QStringList &before, const QByteArray &list);
    void finishPods(const Problem &problem);

    QString m_docker, m_kubectl;
    bool m_useBusy = false, m_diskBusy = false, m_podsBusy = false, m_servicesBusy = false;
};
