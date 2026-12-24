#pragma once

#include <QList>
#include <QString>
#include <QVariantMap>

// One tile's worth of Docker or Kubernetes: a compose project or namespace
// with what's inside it, or a container, pod, image, volume or the build cache.
struct Node {
    QString id;   // Stable between refreshes: "c:<container id>", "p:<ns>/<pod>", …
    QString kind; // group, section, container, pod, part, image, shared, volume, cache
    QString name;
    double memory = 0; // bytes
    double cpu = 0;    // percent of one core
    double disk = 0;   // bytes
    double reclaimable = 0;
    QString state = "running"; // running, stopped, problem, unused
    // Why it can't be removed ("kind-node", "static-pod", "in-use", "shared"),
    // empty when it can.
    QString keep;
    QVariantMap info; // What the side panel shows about it.
    QList<Node> children;

    double value(const QString &metric) const {
        return metric == "cpu" ? cpu : metric == "disk" ? disk : memory;
    }
    void add(Node child) {
        memory += child.memory;
        cpu += child.cpu;
        disk += child.disk;
        reclaimable += child.reclaimable;
        if (child.state == "problem")
            state = "problem";
        children << std::move(child);
    }
    const Node *find(const QString &wanted) const {
        if (id == wanted)
            return this;
        for (const Node &child : children)
            if (const Node *found = child.find(wanted))
                return found;
        return nullptr;
    }
    // An unhealthy container is up all the same; a crashing pod is not.
    bool up() const { return state == "running" || (kind == "container" && state == "problem"); }
    bool markable() const {
        return keep.isEmpty() && QStringList{"container", "pod", "image", "volume", "cache"}.contains(kind);
    }
};
