#pragma once

#include <QObject>
#include <QStringList>

#include <functional>

struct Result {
    bool started = true; // false when the program isn't installed
    int code = 0;
    QByteArray out;
    QString error; // The last line it said on stderr, in its own words.
    bool ok() const { return started && code == 0; }
};

// Runs a program without blocking and calls back once, with what it printed.
// One that hasn't finished after the timeout is stopped and counts as failed.
// Nothing is called after `context` is gone.
void runCommand(QObject *context, const QString &program, const QStringList &arguments,
                std::function<void(const Result &)> done, int timeoutMs = 20000, const QByteArray &input = {});

// Without kubectl, a kind cluster's pods can still be read: its control plane
// is a container that carries a kubectl of its own. Calls back with the docker
// arguments that run it and the cluster's name, both empty without such a node.
void findKindKubectl(QObject *context, const QString &docker,
                     std::function<void(const QStringList &arguments, const QString &cluster)> done);

// Where kubectl's current context leads. With localOnly it must be a cluster on
// this machine: a loopback address, with no proxy and no login helper to run.
struct KubeTarget {
    bool started = true; // false when kubectl isn't installed
    QString error;       // kubectl has no context, in its own words.
    QString remote;      // The address that was left alone for not being local.
    QString context, server;
    QStringList arguments; // What every call after this one starts with.
};
void findCluster(QObject *context, const QString &kubectl, bool localOnly, std::function<void(const KubeTarget &)> done);

// Which Docker answers now: the address its current context or DOCKER_HOST
// leads to, and the daemon there, which has an id of its own.
struct DockerTarget {
    QString name, host, daemon;
    QStringList arguments; // Hold every call after this one to it.
    static QStringList argumentsFor(const QString &name, const QString &host);
    // A socket on this machine is the whole of its address. Any other one also
    // goes by certificates or an ssh configuration, which docker looks up anew
    // with every command, so what it leads to can't be held to.
    static bool isLocal(const QString &host) { return host.startsWith("unix://"); }
};
void findDocker(QObject *context, const QString &docker, std::function<void(const DockerTarget &)> done);

// Checks, without contacting it, that docker leads to a socket on this machine,
// and holds every docker started after to that socket. Calls back with the
// address when it is somewhere else.
void keepDockerLocal(QObject *context, const QString &docker, std::function<void(const QString &remote)> done);

// Has the kernel stop a long-running child when this program dies, however it does.
class QProcess;
void dieWithParent(QProcess *process);
