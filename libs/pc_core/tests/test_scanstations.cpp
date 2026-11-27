#include <QtTest>
#include <pc/core/ScanStationManager.h>
#include <pc/core/TransformationManager.h>

using namespace pc::core;

class TestScanStations : public QObject {
    Q_OBJECT
private slots:
    void internalIdsAreSequential()
    {
        ScanStationManager m;
        QCOMPARE(m.createStation(), QString("S0001"));
        QCOMPARE(m.createStation(), QString("S0002"));
        QCOMPARE(m.createStation(), QString("S0003"));
    }

    void sourceIdIsKeptButInternalIdStaysOwn()
    {
        ScanStationManager m;
        const QString id = m.createStation("Station_001", "Scan 1", "projekt.e57");
        QCOMPARE(id, QString("S0001"));
        const ScanStation* s = m.station(id);
        QVERIFY(s != nullptr);
        QCOMPARE(s->sourceId, QString("Station_001"));
        QCOMPARE(s->sourceFile, QString("projekt.e57"));
    }

    void stationWithoutSourceIdStillGetsInternalId()
    {
        ScanStationManager m;
        const QString id = m.createStation({}, {}, "scan_003.xyzrgb");
        QVERIFY(m.station(id)->sourceId.isEmpty());
        QCOMPARE(m.station(id)->internalId, id);
    }

    void colorsFollowStationOrderAndCanBeChanged()
    {
        ScanStationManager m;
        const QString a = m.createStation();
        const QString b = m.createStation();
        auto colors = m.colors();
        QCOMPARE(colors.size(), size_t(2));
        QVERIFY(colors[0].r != colors[1].r || colors[0].g != colors[1].g
                || colors[0].b != colors[1].b);
        QVERIFY(m.setColor(b, {1, 2, 3}));
        QCOMPARE(int(m.colors()[1].b), 3);
        QCOMPARE(m.indexOf(a), 0);
        QCOMPARE(m.indexOf("unbekannt"), -1);
    }

    void oneStationCanHoldSeveralScans()
    {
        ScanStationManager m;
        const QString id = m.createStation();
        QVERIFY(m.assignScan(id, "scan-a"));
        QVERIFY(m.assignScan(id, "scan-b"));
        QCOMPARE(m.station(id)->scanIds.size(), 2);
    }

    void transformationUndoRestoresPreviousState()
    {
        TransformationManager t;
        QVERIFY(!t.has("scan-a"));
        pc::base::Matrix4d m = pc::base::Matrix4d::Identity();
        m(0, 3) = 5.0;
        t.set("scan-a", m);
        QVERIFY(t.has("scan-a"));
        QCOMPARE(t.get("scan-a")(0, 3), 5.0);
        QVERIFY(t.undo());
        QVERIFY(!t.has("scan-a"));
    }
};

QTEST_APPLESS_MAIN(TestScanStations)
#include "test_scanstations.moc"
