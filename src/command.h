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
                std::function<void(const Result &)> done, int timeoutMs = 20000);

// Without kubectl, a kind cluster's pods can still be read: its control plane
// is a container that carries a kubectl of its own. Calls back with the docker
// arguments that run it and the cluster's name, both empty without such a node.
void findKindKubectl(QObject *context, const QString &docker,
                     std::function<void(const QStringList &arguments, const QString &cluster)> done);

// Has the kernel stop a long-running child when this program dies, however it does.
class QProcess;
void dieWithParent(QProcess *process);
