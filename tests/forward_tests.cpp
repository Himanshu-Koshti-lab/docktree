#include "support.h"

class ForwardTests : public QObject {
    Q_OBJECT

private slots:
    void cleanup() {
        qunsetenv("DOCKTREE_FAKE_LOG");
        qunsetenv("DOCKTREE_FAKE_FAIL");
        qunsetenv("DOCKTREE_FAKE_ROLLOUT");
    }

    void outsideForwardsAreUnderstood() {
        auto parse = [](const QString &line) { return OutsideForward::parse(line.split(' ')); };
        auto forward = parse("kubectl -n shop port-forward svc/checkout 8196:http");
        QVERIFY(forward);
        QCOMPARE(forward->space, QString("shop"));
        QCOMPARE(forward->kind, QString("service"));
        QCOMPARE(forward->name, QString("checkout"));
        QCOMPARE(forward->ports.first(), qMakePair(8196, QString("http")));
        forward = parse("/usr/bin/kubectl port-forward --context=kind-demo --address 0.0.0.0 -nshop deployment/catalog 80:8080 9000");
        QVERIFY(forward);
        QCOMPARE(forward->context, QString("kind-demo"));
        QCOMPARE(forward->space, QString("shop"));
        QCOMPARE(forward->kind, QString("ReplicaSet"));
        QCOMPARE(forward->ports.size(), 2);
        QCOMPARE(forward->ports.last(), qMakePair(9000, QString("9000")));
        QCOMPARE(parse("kubectl port-forward web 1234")->kind, QString("pod"));
        QVERIFY(!parse("kubectl port-forward web :80")); // Its local port is anyone's guess.
        QVERIFY(!parse("kubectl get pods port-forward x"));
        QVERIFY(!parse("grep kubectl port-forward web 80"));
    }

    void outsideForwardsAreFoundAmongProcesses() {
        QTemporaryDir proc;
        for (const char *pid : {"41", "self"})
            QVERIFY(QDir(proc.path()).mkpath(pid));
        const QByteArray command = QByteArray("kubectl -n shop port-forward svc/checkout 8196:80 ").replace(' ', '\0');
        for (const char *pid : {"41", "self"})
            QVERIFY(write(proc.filePath(pid) + "/cmdline", command));
        const auto found = OutsideForward::running(proc.path());
        QCOMPARE(found.size(), 1);
        QCOMPARE(found.first().ports.first(), qMakePair(8196, QString("80")));
    }

    void aServiceLeadsToItsPodsPort() {
        Collector collector(fake("docker"), fake("kubectl"));
        collector.refreshPods();
        QTRY_VERIFY(collector.podsLoaded);
        collector.refreshServices();
        QTRY_VERIFY(!collector.services.isEmpty());
        // 80 on the Service is the port the pod calls http, which is 8080.
        const auto ends = parse::servicePods(collector.services, collector.pods, "shop", "checkout", "80");
        QCOMPARE(ends.size(), 1);
        QCOMPARE(ends.first().first->name, QString("checkout-7c9f5d-x2kvp"));
        QCOMPARE(ends.first().second, 8080);
        QVERIFY(parse::servicePods(collector.services, collector.pods, "default", "checkout", "80").isEmpty());
    }

    void aForwardIsLocalAndFollowsItsDeployment() {
        QTemporaryDir dir;
        const QString log = dir.filePath("log"), rollout = dir.filePath("rollout");
        qputenv("DOCKTREE_FAKE_LOG", log.toUtf8());
        qputenv("DOCKTREE_FAKE_ROLLOUT", rollout.toUtf8());
        Backend backend(fake("docker"), fake("kubectl"));
        backend.setScope("pods");
        QTRY_VERIFY(backend.loaded());
        const QString id = "p:shop/checkout-7c9f5d-x2kvp";
        backend.select(id);
        QCOMPARE(backend.selected()["ports"].toList().size(), 2);
        const int local = backend.suggestPort(18080);
        backend.forward(id, 8080, local);
        auto own = [&] {
            for (const QVariant &f : backend.forwards())
                if (f.toMap()["own"].toBool())
                    return f.toMap();
            return QVariantMap();
        };
        QTRY_COMPARE(own()["state"].toString(), QString("active"));
        QCOMPARE(calls(log, "port-forward"),
                 QStringList{QString("kubectl --context kind-demo --namespace shop port-forward --address 127.0.0.1 "
                                     "pod/checkout-7c9f5d-x2kvp %1:8080").arg(local)});
        // The port says where it leads from, and the other one still waits.
        const QVariantList ports = backend.selected()["ports"].toList();
        QCOMPARE(ports[0].toMap()["local"].toInt(), local);
        QCOMPARE(ports[1].toMap()["local"].toInt(), 0);

        // Its Deployment replaces the pod: the same local port goes on.
        QVERIFY(write(rollout, ""));
        QTRY_COMPARE_WITH_TIMEOUT(own()["pod"].toString(), QString("checkout-8d1e2f-n3wer"), 10000);
        QTRY_COMPARE(own()["state"].toString(), QString("active"));
        QCOMPARE(own()["local"].toInt(), local);
        backend.stopForward(own()["id"].toString());
        QVERIFY(own().isEmpty());
        QVERIFY(backend.failures().isEmpty());
    }

    void aForwardOutlivesTheWindow() {
        const QString id = "p:shop/checkout-7c9f5d-x2kvp";
        const int local = Forwarder::suggest(18080);
        qint64 keeper = 0;
        {
            Backend backend(fake("docker"), fake("kubectl"));
            backend.setScope("pods");
            QTRY_VERIFY(backend.loaded());
            backend.forward(id, 8080, local);
            QTRY_VERIFY(!backend.forwards().isEmpty() && backend.forwards().first().toMap()["state"] == "active");
            keeper = Forward::load(backend.forwards().first().toMap()["id"].toString())->keeper;
        }
        // One that has ended can stay in /proc, without its command line, where
        // nobody collects orphans, as in a container.
        auto runs = [&] {
            QFile command(QString("/proc/%1/cmdline").arg(keeper));
            return command.open(QIODevice::ReadOnly) && !command.readAll().isEmpty();
        };
        QVERIFY(keeper > 0);
        QTest::qWait(300);
        QVERIFY(runs());

        // The next window has it as its own, once, and can stop it.
        Backend backend(fake("docker"), fake("kubectl"));
        backend.setScope("pods");
        QTRY_VERIFY(backend.loaded());
        backend.select(id);
        QCOMPARE(backend.forwards().size(), 1);
        const QVariantMap forward = backend.forwards().first().toMap();
        QVERIFY(forward["own"].toBool());
        QCOMPARE(forward["podId"].toString(), id);
        QCOMPARE(backend.selected()["ports"].toList()[0].toMap()["local"].toInt(), local);
        backend.stopForward(forward["id"].toString());
        QVERIFY(backend.forwards().isEmpty());
        QTRY_VERIFY(!runs());
    }

    void aForwardWhoseKeeperDiedIsForgotten() {
        Forward dead;
        dead.id = "1-1";
        dead.kubectl = "kubectl";
        dead.pod = "x";
        dead.remote = dead.local = 1;
        dead.state = "active";
        dead.keeper = QCoreApplication::applicationPid(); // Somebody else's by now.
        QDir().mkpath(Forward::folder());
        QVERIFY(dead.save());
        Forwarder forwarder("kubectl");
        forwarder.reload();
        QVERIFY(forwarder.list().isEmpty());
        QVERIFY(!QFile::exists(Forward::path(dead.id)));
    }

    void aForwardThatNeverWorkedIsReported() {
        Backend backend(fake("docker"), fake("kubectl"));
        backend.setScope("pods");
        QTRY_VERIFY(backend.loaded());
        backend.forward("p:shop/orders-db-0", 1, backend.suggestPort(15432));
        QTRY_COMPARE(backend.failures().size(), 1);
        QVERIFY(backend.failures().first().toMap()["error"].toString().contains("not running"));
        QVERIFY(backend.selected().isEmpty());
    }

    void aTakenPortIsNotOffered() {
        QTcpServer taken;
        QVERIFY(taken.listen(QHostAddress::LocalHost));
        QVERIFY(!Forwarder::isFree(taken.serverPort()));
        QVERIFY(Forwarder::suggest(taken.serverPort()) != taken.serverPort());
        QVERIFY(Forwarder::suggest(80) >= 8080);
        QVERIFY(!Forwarder::isFree(0));
        QVERIFY(!Forwarder::isFree(70000));
    }

    void withoutKubectlPodsAreInfoOnly() {
        QTemporaryDir dir;
        const QString log = dir.filePath("log");
        qputenv("DOCKTREE_FAKE_LOG", log.toUtf8());
        Backend backend(fake("docker"), "/nowhere/kubectl");
        backend.setScope("pods");
        QTRY_VERIFY(backend.loaded());
        QCOMPARE(backend.error(), QString());
        QVERIFY(backend.readOnly());
        QCOMPARE(backend.totals()["context"].toString(), QString("kind-demo"));
        QCOMPARE(backend.totals()["count"].toInt(), 9);
        const QString id = "p:shop/checkout-7c9f5d-x2kvp";
        backend.select(id);
        QCOMPARE(backend.selected()["memory"].toDouble(), 354.0 * 1048576);
        // Nothing can be done to it.
        backend.toggleMark("n:shop");
        QVERIFY(backend.marked().isEmpty());
        backend.forward(id, 8080, backend.suggestPort(18080));
        QVERIFY(backend.forwards().isEmpty());
        QVERIFY(backend.logCommand(id).isEmpty());
        QVERIFY(calls(log, "port-forward").isEmpty());

        // The bar counts them the same way.
        Watcher watcher(fake("docker"), "/nowhere/kubectl");
        watcher.start();
        QTRY_COMPARE(watcher.json()["pods"].toObject()["total"].toInt(), 8);
    }
};

QTEST_GUILESS_MAIN(ForwardTests)
#include "forward_tests.moc"
