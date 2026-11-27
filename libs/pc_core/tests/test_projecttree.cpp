#include <QtTest>
#include <pc/core/ProjectTree.h>

using namespace pc::core;

class TestProjectTree : public QObject {
    Q_OBJECT
private slots:
    void hasThreeFixedRoots()
    {
        ProjectTree t;
        QCOMPARE(int(t.nodes().size()), 3);
        QVERIFY(t.node("root.pointclouds") && t.node("root.cad") && t.node("root.bim"));
        QVERIFY(t.node("root.cad")->isRoot());
        QVERIFY(!t.rename("root.cad", "Anderes"));       // Wurzeln bleiben
        QVERIFY(!t.removeFolder("root.bim"));
    }

    void objectsLandInTheirRootAndStayInCategory()
    {
        ProjectTree t;
        const QString a = t.addObject(Category::PointCloud, "D0001", "Scan A");
        QVERIFY(!a.isEmpty());
        QCOMPARE(t.node(a)->parentId, QString("root.pointclouds"));
        QVERIFY(t.addObject(Category::PointCloud, "D0001", "doppelt").isEmpty());   // jede Objekt-ID nur einmal
        const QString cadFolder = t.addFolder("root.cad", "Statik");
        QVERIFY(!cadFolder.isEmpty());
        QVERIFY(!t.move(a, cadFolder));                    // Punktwolke nicht in CAD
        QVERIFY(!t.move(a, "root.cad"));
    }

    void foldersCanBeNestedAndObjectsMoved()
    {
        ProjectTree t;
        const QString f1 = t.addFolder("root.pointclouds", "Aussen");
        const QString f2 = t.addFolder(f1, "Fassade");
        QVERIFY(!f1.isEmpty() && !f2.isEmpty());
        const QString a = t.addObject(Category::PointCloud, "D0001", "Scan A");
        QVERIFY(t.move(a, f2));
        QCOMPARE(t.node(a)->parentId, f2);
        QCOMPARE(int(t.children(f2).size()), 1);
        QVERIFY(t.move(a, "root.pointclouds"));
        QCOMPARE(t.node(a)->parentId, QString("root.pointclouds"));
        QVERIFY(!t.move(a, a));                            // Objekt ist kein Ordner
    }

    void folderCannotMoveIntoItself()
    {
        ProjectTree t;
        const QString f1 = t.addFolder("root.pointclouds", "A");
        const QString f2 = t.addFolder(f1, "B");
        QVERIFY(!t.move(f1, f1));
        QVERIFY(!t.move(f1, f2));                          // nicht in den eigenen Unterordner
        QVERIFY(t.move(f2, "root.pointclouds"));
    }

    void removingFolderMovesContentUp()
    {
        ProjectTree t;
        const QString f1 = t.addFolder("root.pointclouds", "A");
        const QString f2 = t.addFolder(f1, "B");
        const QString o = t.addObject(Category::PointCloud, "D0001", "Scan", f2);
        QVERIFY(t.removeFolder(f2));
        QVERIFY(!t.node(f2));
        QCOMPARE(t.node(o)->parentId, f1);
    }

    void emptyNamesAreRejected()
    {
        ProjectTree t;
        QVERIFY(t.addFolder("root.pointclouds", "   ").isEmpty());
        const QString f = t.addFolder("root.pointclouds", " Innen ");
        QCOMPARE(t.node(f)->name, QString("Innen"));
        QVERIFY(!t.rename(f, ""));
        QVERIFY(t.rename(f, "Aussen"));
    }

    void changedIsEmittedOnlyForRealChanges()
    {
        ProjectTree t;
        const QString f = t.addFolder("root.pointclouds", "A");
        QSignalSpy spy(&t, &ProjectTree::changed);
        QVERIFY(t.rename(f, "A"));                         // gleicher Name: keine Aenderung
        QCOMPARE(spy.count(), 0);
        QVERIFY(t.rename(f, "B"));
        QCOMPARE(spy.count(), 1);
    }

    void reconcileAddsMissingAndDropsOrphans()
    {
        ProjectTree t;
        const QString folder = t.addFolder("root.pointclouds", "Ordner");
        t.addObject(Category::PointCloud, "D0001", "Eins", folder);
        t.addObject(Category::PointCloud, "D0009", "Weg");
        t.reconcilePointClouds({"D0001", "D0002"}, [](const QString& id) { return "Neu " + id; });
        QVERIFY(t.findObject("D0001"));
        QCOMPARE(t.findObject("D0001")->parentId, folder);          // bleibt im Ordner
        QVERIFY(!t.findObject("D0009"));
        QVERIFY(t.findObject("D0002"));
        QCOMPARE(t.findObject("D0002")->name, QString("Neu D0002"));
        QCOMPARE(t.findObject("D0002")->parentId, QString("root.pointclouds"));
    }

    void restoreRebuildsStructure()
    {
        ProjectTree a;
        const QString f1 = a.addFolder("root.pointclouds", "A");
        const QString f2 = a.addFolder(f1, "B");
        a.addObject(Category::PointCloud, "D0001", "Scan", f2);
        ProjectTree b;
        b.restore(a.userNodes(), a.counter());
        QCOMPARE(int(b.nodes().size()), int(a.nodes().size()));
        QVERIFY(b.findObject("D0001"));
        QCOMPARE(b.findObject("D0001")->parentId, f2);
        // der Zaehler laeuft weiter, keine doppelten IDs
        const QString f3 = b.addFolder("root.pointclouds", "C");
        QVERIFY(f3 != f1 && f3 != f2);
    }
};

QTEST_APPLESS_MAIN(TestProjectTree)
#include "test_projecttree.moc"
