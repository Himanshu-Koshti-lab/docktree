#pragma once

#include <QByteArray>
#include <QHash>
#include <QJsonObject>

#include "node.h"

// Turns what docker, kubectl and the kubelets print into trees of Nodes. No
// processes and no state, so the tests feed it text.
namespace parse {

// "1.242GiB", "555MB", "32.77kB (0%)" in bytes; 0 for anything else.
double size(const QString &text);

QList<QJsonObject> jsonLines(const QByteArray &out);

// What kubectl's STATUS column would say for a pod, and whether it is healthy:
// running with every container ready, or finished successfully.
QVariantMap podStatus(const QJsonObject &pod);
bool containerProblem(const QJsonObject &container);

// The --format that `docker ps` is asked for: one JSON object per container.
extern const char *const psFormat;

// Compose projects (or kind clusters) with their containers, from `docker ps`
// and `docker stats`. memoryTotal is the memory Docker says there is.
Node dockerUse(const QByteArray &ps, const QByteArray &stats, double *memoryTotal = nullptr);
// Images, volumes, build cache and the containers' own layers, from
// `docker system df -v` and the totals of `docker system df`.
Node dockerDisk(const QByteArray &verbose, const QByteArray &totals, const QByteArray &ps, const QByteArray &volumeDetails = {});
QStringList volumeNames(const QByteArray &verbose);
// Namespaces, their pods and the pods' containers, from `kubectl get pods` and
// each node's kubelet summary.
// Read-only pods can be looked at and nothing else.
Node pods(const QByteArray &podList, const QList<QByteArray> &summaries, bool readOnly = false);
// The number of a pod's port given as a number or by its name, or 0.
int podPort(const Node &pod, const QString &port);
// The pods a Service sends its port to, with their own number for that port.
QList<QPair<const Node *, int>> servicePods(const QJsonObject &services, const Node &pods, const QString &space,
                                            const QString &service, const QString &port);
QStringList nodeNames(const QByteArray &podList);

} // namespace parse
