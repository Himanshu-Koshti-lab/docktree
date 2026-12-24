#include "cli.h"

#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTextStream>

#include <cstdio>

#include "status.h"

static const char *const usage =
    "docktree: a treemap of what your Docker containers and Kubernetes pods use\n"
    "\n"
    "usage: docktree                    open the window\n"
    "       docktree status [--json]    print what is running and what uses the most memory\n"
    "       docktree watch              print a JSON line now and whenever a container or pod changes\n"
    "       docktree --help | --version\n"
    "\n"
    "Reads the current docker and kubectl contexts. status exits 1 when neither answers.\n";

bool isCommand(const QStringList &arguments) { return !arguments.isEmpty(); }

static void print(const QJsonObject &object) {
    // Flushed line by line: the bar reads this through a pipe.
    const QByteArray line = QJsonDocument(object).toJson(QJsonDocument::Compact) + '\n';
    if (std::fwrite(line.constData(), 1, size_t(line.size()), stdout) != size_t(line.size()) || std::fflush(stdout) != 0)
        QCoreApplication::exit(1);
}

static void printSide(QTextStream &out, const QString &title, const QJsonObject &side) {
    const QString error = side.value("error").toString();
    if (!error.isEmpty() && error != "stats") {
        out << title << ": " << (error == "missing" ? "not installed" : error == "context" ? "no context" : "not answering")
            << ' ' << side.value("detail").toString() << '\n';
        return;
    }
    out << title << ": " << side.value("up").toInt() << " of " << side.value("total").toInt() << " up, "
        << QString::number(side.value("memory").toDouble() / 1048576, 'f', 0) << " MiB, "
        << QString::number(side.value("cpu").toDouble(), 'f', 1) << "% CPU\n";
    for (const QJsonValue &p : side.value("problems").toArray())
        out << "  ! " << p.toObject().value("name").toString() << ": " << p.toObject().value("status").toString() << '\n';
    for (const QJsonValue &t : side.value("top").toArray())
        out << "  " << QString::number(t.toObject().value("memory").toDouble() / 1048576, 'f', 0).rightJustified(6)
            << " MiB  " << t.toObject().value("name").toString() << '\n';
}

int runCli(int argc, char *argv[]) {
    QCoreApplication app(argc, argv);
    const QStringList arguments = app.arguments().mid(1);
    const QString command = arguments.value(0);
    if (command == "--help" || command == "-h") {
        std::fputs(usage, stdout);
        return 0;
    }
    if (command == "--version") {
        std::puts("docktree " DOCKTREE_VERSION);
        return 0;
    }
    if (command == "watch" && arguments.size() == 1) {
        Watcher watcher;
        QObject::connect(&watcher, &Watcher::changed, &app, [&watcher] { print(watcher.json()); });
        watcher.start();
        return app.exec();
    }
    if (command == "status" && (arguments.size() == 1 || arguments.mid(1) == QStringList{"--json"})) {
        Collector collector;
        int left = 2, code = 0;
        auto done = [&] {
            if (--left > 0)
                return;
            const QJsonObject status = statusJson(collector);
            auto failed = [](const Collector::Problem &p) { return !p.code.isEmpty() && p.code != "stats"; };
            code = failed(collector.useProblem) && failed(collector.podsProblem) ? 1 : 0;
            if (arguments.size() > 1) {
                print(status);
            } else {
                QTextStream out(stdout);
                printSide(out, "Containers", status.value("containers").toObject());
                printSide(out, "Pods", status.value("pods").toObject());
            }
            app.exit(code);
        };
        QObject::connect(&collector, &Collector::useChanged, &app, done);
        QObject::connect(&collector, &Collector::podsChanged, &app, done);
        collector.refreshUse();
        collector.refreshPods();
        return app.exec();
    }
    std::fputs(usage, stderr);
    return 1;
}
