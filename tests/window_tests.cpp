#include "support.h"

class WindowTests : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() { QQuickStyle::setStyle("Material"); }

    void cleanup() {
        qunsetenv("DOCKTREE_FAKE_LOG");
        qunsetenv("DOCKTREE_FAKE_FAIL");
    }

    void windowMarksReviewsAndRemoves() {
        // A temp language and theme, so the test never depends on the desktop's.
        QTemporaryDir dir;
        const QString log = dir.filePath("log");
        qputenv("DOCKTREE_FAKE_LOG", log.toUtf8());
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Backend backend(fake("docker"), fake("kubectl"));

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        // Being in front is what makes it read.
        QTRY_VERIFY(backend.live());
        QTRY_VERIFY(!backend.tiles().isEmpty());

        // Into the shop project, whose largest container is then selected.
        QTest::keyClick(window, Qt::Key_Down);
        QTest::keyClick(window, Qt::Key_Return);
        QCOMPARE(names(backend.crumbs()), QStringList{"shop"});
        QCOMPARE(item(window->contentItem(), "selectedName")->property("text").toString(), QString("shop-search"));
        QTest::keyClick(window, Qt::Key_Space);
        QCOMPARE(names(backend.marked()), QStringList{"shop-search"});

        // Escape in the review removes nothing.
        auto *review = window->findChild<QObject *>("reviewDialog");
        QTest::keyClick(window, Qt::Key_C);
        QTRY_VERIFY(review->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!review->property("visible").toBool());
        QCOMPARE(backend.marked().size(), 1);
        QVERIFY(calls(log, " stop ").isEmpty());

        QTest::keyClick(window, Qt::Key_C);
        QTRY_VERIFY(review->property("opened").toBool());
        // It says which Docker, and which container of that name.
        auto *asked = review->property("contentItem").value<QQuickItem *>();
        QCOMPARE(item(asked, "reviewPlaces")->property("text").toString(), QString("Docker: default at unix:///var/run/docker.sock"));
        QCOMPARE(item(asked, "identity")->property("text").toString(), QString("ID 030303030303"));
        auto *remove = item(review->property("contentItem").value<QQuickItem *>(), "removeButton");
        QVERIFY(remove);
        QTest::mouseClick(window, Qt::LeftButton, {}, remove->mapToScene(QPointF(remove->width() / 2, remove->height() / 2)).toPoint());
        QTRY_COMPARE(calls(log, " rm ").size(), 1);
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy(), 10000);
        QTRY_VERIFY(!review->property("visible").toBool());

        // Letters typed into the filter are text, not shortcuts.
        QTest::keyClick(window, Qt::Key_Slash);
        QTest::keyClick(window, Qt::Key_P);
        QCOMPARE(backend.filter(), QString("p"));
        QCOMPARE(backend.scope(), QString("containers"));
        QTest::keyClick(window, Qt::Key_Escape);
        QCOMPARE(backend.filter(), QString());
        QTest::keyClick(window, Qt::Key_P);
        QCOMPARE(backend.scope(), QString("pods"));
        QTest::keyClick(window, Qt::Key_2);
        QCOMPARE(backend.metric(), QString("cpu"));

        // Forwarding a port: F, a local port, Enter; the panel then says where.
        QTest::keyClick(window, Qt::Key_1);
        QTRY_VERIFY(!backend.tiles().isEmpty());
        backend.select("p:shop/checkout-7c9f5d-x2kvp");
        auto *forward = window->findChild<QObject *>("forwardDialog");
        QTest::keyClick(window, Qt::Key_F);
        QTRY_VERIFY(forward->property("opened").toBool());
        const int local = forward->property("local").toInt();
        QVERIFY(local >= 8080);
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_COMPARE(calls(log, QString("port-forward --address 127.0.0.1 pod/checkout-7c9f5d-x2kvp %1:8080").arg(local)).size(), 1);
        QTRY_VERIFY(!forward->property("visible").toBool());
        QTRY_VERIFY(!backend.forwards().isEmpty() && backend.forwards().first().toMap()["state"] == "active");
        auto *stopForward = item(item(window->contentItem(), "port-8080"), "stopForward");
        QVERIFY(stopForward && stopForward->isVisible());
        QTest::mouseClick(window, Qt::LeftButton, {}, stopForward->mapToScene(QPointF(8, 8)).toPoint());
        QTRY_VERIFY(backend.forwards().isEmpty());

        // Stopping asks first.
        QTest::keyClick(window, Qt::Key_P);
        QTRY_VERIFY(!backend.tiles().isEmpty());
        QTest::keyClick(window, Qt::Key_Down);
        QTest::keyClick(window, Qt::Key_S);
        auto *stop = window->findChild<QObject *>("stopDialog");
        QTRY_VERIFY(stop->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!stop->property("visible").toBool());
        QCOMPARE(calls(log, " stop ").size(), 1);

        auto *help = window->findChild<QObject *>("help");
        QTest::keyClick(window, '?');
        QTRY_VERIFY(help->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!help->property("visible").toBool());

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }
};

QTEST_MAIN(WindowTests)
#include "window_tests.moc"
