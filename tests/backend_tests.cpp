#include "support.h"

#include "command.h"

// Every call is held to the address the containers were read from.
static const QString docker = "docker --host unix:///var/run/docker.sock ";

class BackendTests : public QObject {
    Q_OBJECT

private slots:
    void sizesParse() {
        QCOMPARE(parse::size("0B"), 0.0);
        QCOMPARE(parse::size("63B"), 63.0);
        QCOMPARE(parse::size("32.77kB (0%)"), 32770.0);
        QCOMPARE(parse::size("1.5GiB"), 1.5 * 1073741824);
        QCOMPARE(parse::size("44.72GB"), 44.72e9);
        QCOMPARE(parse::size("N/A"), 0.0);
    }

    void squarifyFillsTheAreaInProportion() {
        const QList<double> values{6, 6, 4, 3, 2, 2, 1};
        const QRectF area(10, 20, 600, 400);
        const QList<QRectF> rects = squarify(values, area);
        QCOMPARE(rects.size(), values.size());
        for (int i = 0; i < rects.size(); ++i) {
            QVERIFY(std::abs(rects[i].width() * rects[i].height() - values[i] * 10000) < 0.01);
            QVERIFY(area.adjusted(-0.01, -0.01, 0.01, 0.01).contains(rects[i]));
            QVERIFY(std::max(rects[i].width() / rects[i].height(), rects[i].height() / rects[i].width()) < 4);
            for (int j = 0; j < i; ++j) {
                const QRectF both = rects[i].intersected(rects[j]);
                QVERIFY(both.width() * both.height() < 0.01);
            }
        }
        QCOMPARE(squarify({}, area).size(), 0);
        QCOMPARE(squarify({0, 0}, area).size(), 2);
    }

    void podStatusSaysWhatKubectlDoes() {
        auto status = [](const char *text) { return parse::podStatus(json(text)); };
        QVariantMap pod = status(R"({"spec":{"containers":[{}]},"status":{"phase":"Running","containerStatuses":[
            {"ready":false,"restartCount":7,"state":{"waiting":{"reason":"CrashLoopBackOff"}}}]}})");
        QCOMPARE(pod["status"].toString(), QString("CrashLoopBackOff"));
        QCOMPARE(pod["restarts"].toInt(), 7);
        QVERIFY(pod["problem"].toBool());

        // A finished job is neither running nor in trouble.
        pod = status(R"({"spec":{"containers":[{}]},"status":{"phase":"Succeeded","containerStatuses":[
            {"ready":false,"state":{"terminated":{"reason":"Completed","exitCode":0}}}]}})");
        QVERIFY(pod["finished"].toBool());
        QVERIFY(!pod["problem"].toBool());

        // One that is starting isn't in trouble yet.
        pod = status(R"({"spec":{"containers":[{}]},"status":{"phase":"Pending","containerStatuses":[
            {"ready":false,"state":{"waiting":{"reason":"ContainerCreating"}}}]}})");
        QVERIFY(!pod["healthy"].toBool());
        QVERIFY(!pod["problem"].toBool());

        // A native sidecar counts with the app's containers.
        pod = status(R"({"spec":{"containers":[{}],"initContainers":[{"name":"agent","restartPolicy":"Always"}]},
            "status":{"phase":"Running","initContainerStatuses":[{"name":"agent","ready":true,"started":true,"state":{"running":{}}}],
            "containerStatuses":[{"ready":true,"state":{"running":{}}}]}})");
        QCOMPARE(pod["ready"].toInt(), 2);
        QCOMPARE(pod["containers"].toInt(), 2);
        QVERIFY(pod["healthy"].toBool());
    }

    void containersGroupByProject() {
        Backend backend(fake("docker"), fake("kubectl"));
        backend.setView(800, 600);
        backend.refresh();
        QTRY_VERIFY(backend.loaded());
        QCOMPARE(backend.error(), QString());
        QCOMPARE(backend.totals()["count"].toInt(), 8);
        QCOMPARE(backend.totals()["up"].toInt(), 7);
        QCOMPARE(backend.totals()["problems"].toInt(), 1);
        // The unhealthy one first, then the stopped one.
        QCOMPARE(names(backend.attention()), (QStringList{"shop-worker", "registry"}));
        // Largest project first, its containers inside it; nothing for a stopped one.
        QCOMPARE(backend.tiles().first().toMap()["name"].toString(), QString("shop"));
        QVERIFY(names(backend.tiles()).contains("shop-search"));
        QVERIFY(!names(backend.tiles()).contains("registry"));

        backend.enter(container(2));
        QCOMPARE(names(backend.crumbs()), QStringList{"shop"});
        QCOMPARE(backend.selected()["name"].toString(), QString("shop-db"));
        backend.up();
        QVERIFY(backend.crumbs().isEmpty());
        QCOMPARE(backend.selected()["name"].toString(), QString("shop"));
    }

    void arrowsMoveBetweenTiles() {
        Backend backend(fake("docker"), fake("kubectl"));
        backend.setView(800, 600);
        backend.refresh();
        QTRY_VERIFY(backend.loaded());
        backend.move(1, 0);
        const QString first = backend.selectedId();
        QCOMPARE(first, QString("g:compose/shop"));
        backend.move(1, 0);
        QVERIFY(backend.selectedId() != first);
        backend.move(-1, 0);
        QCOMPARE(backend.selectedId(), first);
        // Nothing lies further left.
        backend.move(-1, 0);
        QCOMPARE(backend.selectedId(), first);
    }

    void diskCountsSharedLayersOnce() {
        Backend backend(fake("docker"), fake("kubectl"));
        backend.setMetric("disk");
        QTRY_VERIFY(backend.loaded());
        const double sum = 2.9e9 + 3.548e9 + 3.8e9 + 18.2e6 + 63 + 4.1e6 + 2.2e6 + 1.1e6 + 3.4e6 + 12e3;
        QVERIFY(std::abs(backend.totals()["value"].toDouble() - sum) < 1e3);
        QCOMPARE(names(backend.attention()).size(), 5);
        // What a container uses can't be marked, alone or with its section.
        backend.toggleMark("v:shop-data");
        QVERIFY(backend.marked().isEmpty());
        backend.toggleMark("s:volumes");
        QCOMPARE(backend.marked().size(), 2);
        backend.toggleMark("s:volumes");
        QVERIFY(backend.marked().isEmpty());
    }

    void podsAddUpTheirContainers() {
        Backend backend(fake("docker"), fake("kubectl"));
        backend.setScope("pods");
        QTRY_VERIFY(backend.loaded());
        QCOMPARE(backend.totals()["context"].toString(), QString("kind-demo"));
        QCOMPARE(backend.totals()["count"].toInt(), 9);
        QCOMPARE(backend.totals()["up"].toInt(), 8);
        backend.select("p:shop/checkout-7c9f5d-x2kvp");
        QCOMPARE(backend.selected()["memory"].toDouble(), 354.0 * 1048576);
        QCOMPARE(backend.selected()["items"].toInt(), 2);
        QCOMPARE(names(backend.attention()), QStringList{"mailer-5f7c9b-lm4rd"});
        // Marking a container in a pod marks the pod; a static pod can't be.
        backend.toggleMark("p:shop/checkout-7c9f5d-x2kvp/proxy");
        QCOMPARE(names(backend.marked()), QStringList{"checkout-7c9f5d-x2kvp"});
        backend.toggleMark("p:kube-system/kube-apiserver-demo");
        QCOMPARE(backend.marked().size(), 1);
        QCOMPARE(backend.logCommand("p:shop/checkout-7c9f5d-x2kvp/proxy").mid(1).join(' '),
                 QString("--context kind-demo --namespace shop logs --follow --tail 500 checkout-7c9f5d-x2kvp --container proxy"));
    }

    void removingRunsOnlyWhatWasMarked() {
        QTemporaryDir dir;
        const QString log = dir.filePath("log");
        qputenv("DOCKTREE_FAKE_LOG", log.toUtf8());
        Backend backend(fake("docker"), fake("kubectl"));
        backend.refresh();
        QTRY_VERIFY(backend.loaded());
        backend.toggleMark("g:kind/demo"); // Its node can only go with the cluster.
        QVERIFY(backend.marked().isEmpty());
        backend.setMetric("disk");
        QTRY_VERIFY(backend.loaded());
        backend.toggleMark("v:old-shop-data");
        backend.toggleMark("i:shop/api:3.1.0");
        backend.toggleMark("cache");
        backend.toggleMark(container(5));
        backend.toggleMark(container(8));
        backend.setScope("pods");
        QTRY_VERIFY(backend.loaded());
        backend.toggleMark("p:default/debug-shell");
        QCOMPARE(backend.marked().size(), 6);
        QVERIFY(calls(log, " rm ").isEmpty());

        backend.removeMarked();
        QVERIFY(backend.busy());
        // Nothing changes under a removal that is running.
        backend.unmarkAll();
        QCOMPARE(backend.marked().size(), 6);
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy(), 15000);
        QVERIFY(backend.failures().isEmpty());
        QVERIFY(backend.marked().isEmpty());
        QStringList ran;
        for (const QString &call : calls(log, ""))
            if (call.contains(QRegularExpression(" (stop|rm|prune|delete) ")))
                ran << call;
        const QString web = container(5).mid(2), registry = container(8).mid(2);
        // Containers first, a running one stopped before it goes; nothing forced.
        QCOMPARE(ran, (QStringList{docker + "stop " + web, docker + "rm " + web, docker + "rm " + registry,
                                   docker + "volume rm old-shop-data", docker + "image rm shop/api:3.1.0",
                                   docker + "builder prune --all --force",
                                   "kubectl --context kind-demo --server https://127.0.0.1:6443 delete --raw "
                                   "/api/v1/namespaces/default/pods/debug-shell --filename -"}));
    }

    void whatChangedSinceTheReviewIsLeftAlone_data() {
        QTest::addColumn<QString>("mark");
        QTest::addColumn<QByteArray>("variable");
        QTest::addColumn<QByteArray>("value");
        QTest::addColumn<QString>("code");
        const QByteArray elsewhere = R"({"clusters":[{"cluster":{"server":"https://127.0.0.1:7443"}}],"users":[{"user":{}}]})";
        for (const QString &mark : {container(8), QString("i:shop/api:3.1.0"), QString("v:old-shop-data"), QString("cache")}) {
            QTest::addRow("%s, another address", qPrintable(mark.left(9))) << mark << QByteArray("DOCKER_HOST") << QByteArray("unix:///other.sock") << "moved";
            QTest::addRow("%s, another daemon", qPrintable(mark.left(9))) << mark << QByteArray("DOCKTREE_FAKE_DAEMON") << QByteArray("daemon-2") << "moved";
        }
        QTest::newRow("a moved tag") << "i:shop/api:3.1.0" << QByteArray("DOCKTREE_FAKE_REPLACED") << QByteArray("shop/api:3.1.0") << "replaced";
        QTest::newRow("a new volume") << "v:old-shop-data" << QByteArray("DOCKTREE_FAKE_REPLACED") << QByteArray("old-shop-data") << "replaced";
        QTest::newRow("a new pod") << "p:default/debug-shell" << QByteArray("DOCKTREE_FAKE_REPLACED") << QByteArray("debug-shell") << "replaced";
        QTest::newRow("another cluster") << "p:default/debug-shell" << QByteArray("DOCKTREE_FAKE_CONFIG") << elsewhere << "moved";
    }
    void whatChangedSinceTheReviewIsLeftAlone() {
        QFETCH(QString, mark);
        QFETCH(QByteArray, variable);
        QFETCH(QByteArray, value);
        QFETCH(QString, code);
        QTemporaryDir dir;
        const QString log = dir.filePath("log");
        qputenv("DOCKTREE_FAKE_LOG", log.toUtf8());
        Backend backend(fake("docker"), fake("kubectl"));
        if (mark.startsWith("p:"))
            backend.setScope("pods");
        else if (!mark.startsWith("c:"))
            backend.setMetric("disk");
        backend.refresh();
        QTRY_VERIFY(backend.loaded());
        backend.toggleMark(mark);
        QCOMPARE(backend.marked().size(), 1);
        // The review can say which one, and where.
        const QVariantMap shown = backend.marked().first().toMap();
        QVERIFY(!shown["address"].toString().isEmpty() && !shown["where"].toString().isEmpty());
        QVERIFY(mark == "cache" || !shown["identity"].toString().isEmpty());

        qputenv(variable.constData(), value);
        backend.removeMarked();
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy(), 10000);
        QCOMPARE(backend.failures().size(), 1);
        QCOMPARE(backend.failures().first().toMap()["code"].toString(), code);
        // It has to be marked, and so reviewed, again.
        QVERIFY(backend.marked().isEmpty());
        for (const QString &call : calls(log, ""))
            QVERIFY2(!call.contains(QRegularExpression(" (stop|rm|prune) ")), qPrintable(call));
        // The new pod was asked for, and refused by the server for its UID.
        QCOMPARE(calls(log, " delete ").size(), mark.startsWith("p:") && code == "replaced" ? 1 : 0);
    }

    void aDockerOverTheNetworkIsLookOnly_data() {
        QTest::addColumn<QByteArray>("host");
        QTest::newRow("tcp") << QByteArray("tcp://203.0.113.9:2376");
        QTest::newRow("ssh") << QByteArray("ssh://somewhere");
    }
    void aDockerOverTheNetworkIsLookOnly() {
        QFETCH(QByteArray, host);
        QTemporaryDir dir;
        const QString log = dir.filePath("log");
        qputenv("DOCKTREE_FAKE_LOG", log.toUtf8());
        qputenv("DOCKER_HOST", host);
        Backend backend(fake("docker"), fake("kubectl"));
        backend.refresh();
        QTRY_VERIFY(backend.loaded());
        QCOMPARE(backend.totals()["count"].toInt(), 8);
        QVERIFY(backend.lookOnly());
        for (const char *metric : {"memory", "disk"}) {
            backend.setMetric(metric);
            QTRY_VERIFY(backend.loaded());
            for (const QString &id : {container(8), QString("cache"), QString("v:old-shop-data"), QString("i:shop/api:3.1.0")})
                backend.toggleMark(id);
        }
        QVERIFY(backend.marked().isEmpty());
        backend.setMetric("memory");
        QVERIFY(backend.power("g:compose/blog")["names"].toStringList().isEmpty());
        backend.stop("g:compose/blog");
        backend.start(container(8));
        backend.removeMarked();
        QVERIFY(!backend.busy());
        for (const QString &call : calls(log, ""))
            QVERIFY2(!call.contains(QRegularExpression(" (stop|start|rm|prune) ")), qPrintable(call));
    }

    void aMarkGoesWhenItsNameIsTakenOver() {
        Backend backend(fake("docker"), fake("kubectl"));
        backend.setMetric("disk");
        QTRY_VERIFY(backend.loaded());
        backend.toggleMark("v:old-shop-data");
        backend.toggleMark("cache");
        qputenv("DOCKTREE_FAKE_REPLACED", "old-shop-data");
        backend.refresh();
        QTRY_COMPARE(backend.marked().size(), 1);
        QCOMPARE(backend.marked().first().toMap()["id"].toString(), QString("cache"));
        QCOMPARE(names(backend.failures()), QStringList{"old-shop-data"});
    }

    void aFailedRemovalIsReportedAndStaysMarked() {
        qputenv("DOCKTREE_FAKE_FAIL", "old-shop-data");
        Backend backend(fake("docker"), fake("kubectl"));
        backend.setMetric("disk");
        QTRY_VERIFY(backend.loaded());
        backend.toggleMark("v:old-shop-data");
        backend.toggleMark("cache");
        backend.removeMarked();
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy(), 15000);
        QCOMPARE(names(backend.failures()), QStringList{"old-shop-data"});
        QVERIFY(backend.failures().first().toMap()["error"].toString().contains("is in use"));
        QCOMPARE(names(backend.marked()), QStringList{"old-shop-data"});
    }

    void stopTakesTheWholeProject() {
        QTemporaryDir dir;
        const QString log = dir.filePath("log");
        qputenv("DOCKTREE_FAKE_LOG", log.toUtf8());
        Backend backend(fake("docker"), fake("kubectl"));
        backend.refresh();
        QTRY_VERIFY(backend.loaded());
        QVERIFY(backend.power("g:compose/blog")["stops"].toBool());
        QCOMPARE(backend.power("g:compose/blog")["names"].toStringList(), (QStringList{"blog-cache", "blog-web"}));
        QVERIFY(!backend.power(container(8))["stops"].toBool());
        backend.stop("g:compose/blog");
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy(), 10000);
        QCOMPARE(calls(log, docker + "stop").size(), 2);
        backend.start(container(8));
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy(), 10000);
        QCOMPARE(calls(log, docker + "start"), QStringList{docker + "start " + container(8).mid(2)});
    }

    void localOnlyLeavesOtherClustersAlone_data() {
        QTest::addColumn<QByteArray>("config");
        QTest::addColumn<bool>("local");
        auto config = [](const QString &server, const QString &clusterKey = {}, const QString &userKey = {}) {
            QJsonObject cluster{{"server", server}}, user;
            if (!clusterKey.isEmpty())
                cluster[clusterKey] = "x";
            if (!userKey.isEmpty())
                user[userKey] = QJsonObject{{"command", "x"}};
            return QJsonDocument(QJsonObject{{"clusters", QJsonArray{QJsonObject{{"cluster", cluster}}}},
                                             {"users", QJsonArray{QJsonObject{{"user", user}}}}}).toJson(QJsonDocument::Compact);
        };
        QTest::newRow("loopback") << config("https://127.0.0.1:6443") << true;
        QTest::newRow("loopback v6") << config("https://[::1]:6443") << true;
        QTest::newRow("remote") << config("https://203.0.113.9:6443") << false;
        QTest::newRow("a name") << config("https://127.0.0.1.example.com") << false;
        QTest::newRow("proxy") << config("https://127.0.0.1:6443", "proxy-url") << false;
        QTest::newRow("login helper") << config("https://127.0.0.1:6443", "", "exec") << false;
        QTest::newRow("unreadable") << QByteArray("nonsense") << false;
    }
    void localOnlyLeavesOtherClustersAlone() {
        QFETCH(QByteArray, config);
        QFETCH(bool, local);
        QTemporaryDir dir;
        const QString log = dir.filePath("log");
        qputenv("DOCKTREE_FAKE_LOG", log.toUtf8());
        qputenv("DOCKTREE_FAKE_CONFIG", config);
        Collector collector(fake("docker"), fake("kubectl"));
        collector.localOnly = true;
        collector.refreshPods();
        QTRY_VERIFY(collector.podsLoaded);
        QCOMPARE(collector.podsProblem.code, local ? QString() : QString("remote"));
        // Left alone means not asked at all; asked, it is at the checked address.
        QCOMPARE(calls(log, " get ").isEmpty(), !local);
        for (const QString &call : calls(log, " get "))
            QVERIFY2(call.contains("--server https://"), qPrintable(call));

        Watcher watcher(fake("docker"), fake("kubectl"));
        watcher.start(true);
        QTRY_VERIFY(!watcher.json()["pods"].toObject().isEmpty());
        QCOMPARE(watcher.json()["pods"].toObject()["error"].toString(), local ? QString() : QString("remote"));
    }

    void localOnlyHoldsDockerToItsSocket() {
        QTemporaryDir dir;
        const QString log = dir.filePath("log");
        qputenv("DOCKTREE_FAKE_LOG", log.toUtf8());
        qputenv("DOCKER_HOST", "tcp://203.0.113.9:2375");
        QString remote = "waiting";
        keepDockerLocal(this, fake("docker"), [&](const QString &r) { remote = r; });
        QTRY_COMPARE(remote, QString("tcp://203.0.113.9:2375"));
        Collector collector(fake("docker"), "/nowhere/kubectl");
        collector.localOnly = true;
        collector.dockerRemote = remote;
        collector.refreshUse();
        collector.refreshPods();
        QTRY_VERIFY(collector.podsLoaded && collector.useLoaded);
        QCOMPARE(collector.useProblem.code, QString("remote"));
        // Nor is it asked for a kind cluster to read through.
        QCOMPARE(calls(log, "docker"), QStringList{"docker context inspect --format {{.Endpoints.docker.Host}}"});

        qunsetenv("DOCKER_HOST");
        keepDockerLocal(this, fake("docker"), [&](const QString &r) { remote = r; });
        QTRY_COMPARE(remote, QString());
        QCOMPARE(qgetenv("DOCKER_HOST"), QByteArray("unix:///var/run/docker.sock"));
        qunsetenv("DOCKER_HOST");
    }

    void missingProgramsAreSaid() {
        Backend backend("/nowhere/docker", "/nowhere/kubectl"); // No kind node to read through either.
        backend.refresh();
        QTRY_VERIFY(backend.loaded());
        QCOMPARE(backend.error(), QString("missing"));
        backend.setScope("pods");
        QTRY_VERIFY(backend.loaded());
        QCOMPARE(backend.error(), QString("missing"));
    }

    void watcherSpeaksOnlyWhenSomethingChanges() {
        Watcher watcher(fake("docker"), fake("kubectl"));
        QSignalSpy spy(&watcher, &Watcher::changed);
        watcher.start();
        QTRY_VERIFY(!spy.isEmpty());
        QTRY_COMPARE(watcher.json()["pods"].toObject()["total"].toInt(), 8); // One pod is deleted on the way.
        QCOMPARE(watcher.json()["containers"].toObject()["up"].toInt(), 7);
        QCOMPARE(watcher.json()["pods"].toObject()["problems"].toArray().size(), 1);
        QTest::qWait(1000);
        // Both sides, then the deletion; the container event changed nothing.
        QVERIFY2(spy.size() <= 2, qPrintable(QString::number(spy.size())));
    }

    void cleanup() {
        qunsetenv("DOCKTREE_FAKE_LOG");
        qunsetenv("DOCKTREE_FAKE_FAIL");
        qunsetenv("DOCKTREE_FAKE_CONFIG");
        qunsetenv("DOCKTREE_FAKE_DAEMON");
        qunsetenv("DOCKTREE_FAKE_REPLACED");
        qunsetenv("DOCKER_HOST");
    }
};

QTEST_GUILESS_MAIN(BackendTests)
#include "backend_tests.moc"
