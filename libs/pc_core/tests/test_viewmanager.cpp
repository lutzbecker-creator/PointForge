#include <QtTest>
#include <pc/core/ViewManager.h>

using namespace pc::core;

class TestViewManager : public QObject {
    Q_OBJECT
private slots:
    void freeBoxReturnsToOverallAndStartsWithCurrentExtent()
    {
        ViewManager vm;
        const ViewManager::Box first{0, 10, 0, 10, 0, 10};
        vm.beginFreeBox(first);
        QVERIFY(vm.editing());
        QVERIFY(vm.clipActive());
        QVERIFY(vm.freeBoxActive());
        vm.setClip({2, 4, 2, 4, 1, 3}, 0.5);            // der Benutzer aendert den Quader
        QVERIFY(vm.endFreeBox());
        QVERIFY(!vm.editing());
        QVERIFY(!vm.clipActive());                      // wieder Gesamt
        QVERIFY(vm.hasLastFreeBox());
        vm.beginFreeBox({1, 9, 1, 9, 0, 5});            // naechstes Anzeigen: die Ausmasse der aktuellen Ansicht
        QCOMPARE(vm.clipBox()[0], 1.0);
        QCOMPARE(vm.clipBox()[1], 9.0);
        QCOMPARE(vm.clipYaw(), 0.0);
        QVERIFY(vm.endFreeBox());
    }

    void freeBoxReturnsToPreviousViews()
    {
        ViewManager vm;
        const QString a = vm.addView(QStringLiteral("A"), {0, 1, 0, 1, 0, 1});
        const QString b = vm.addView(QStringLiteral("B"), {5, 6, 5, 6, 5, 6});
        vm.setActive(a, true);
        vm.setActive(b, true);
        QVERIFY(vm.multi());
        vm.beginFreeBox({0, 10, 0, 10, 0, 10});
        QVERIFY(!vm.multi());
        QVERIFY(vm.endFreeBox());
        QVERIFY(vm.multi());                            // beide Ansichten sind wieder aktiv
        QCOMPARE(vm.activeIds().size(), size_t(2));
    }

    void savingAViewEndsTheSessionWithoutRestoring()
    {
        ViewManager vm;
        vm.beginFreeBox({0, 10, 0, 10, 0, 10});
        const QString id = vm.addView(QString(), vm.clipBox(), vm.clipYaw());
        vm.activate(id);
        QVERIFY(!vm.freeBoxActive());
        QVERIFY(!vm.endFreeBox());                      // keine Sitzung mehr: nichts wird zurueckgestellt
        QCOMPARE(vm.activeId(), id);
        QVERIFY(vm.clipActive());
    }

    void clearForgetsTheSize()
    {
        ViewManager vm;
        vm.beginFreeBox({0, 10, 0, 10, 0, 10});
        vm.endFreeBox();
        vm.clear();
        QVERIFY(!vm.hasLastFreeBox());
    }
};

QTEST_MAIN(TestViewManager)
#include "test_viewmanager.moc"
