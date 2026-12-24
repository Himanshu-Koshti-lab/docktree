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
    // "missing", "context", "failed", "stats" or, when only this machine
    // may be asked, "remote", with the program's own message.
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
    QString context, server;
    DockerTarget useFrom, diskFrom; // Whose containers, and whose disk, these are.
    // There is no kubectl, and the pods were read through a kind node instead:
    // good for looking, not for doing.
    bool podsReadOnly = false;
    QJsonObject services;

    // Asks only what runs on this machine. The bar widget starts by itself, so
    // it has no business with a cluster far away unless it was told to.
    bool localOnly = false;
    QString dockerRemote; // Docker's address, when it was left alone for that.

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
