#include <QtTest>
#include <pc/core/TargetManager.h>

using namespace pc::core;

class TestTargets : public QObject {
    Q_OBJECT
private slots:
    void addUpdateRemove()
    {
        TargetManager m;
        QSignalSpy spy(&m, &TargetManager::changed);
        TargetTemplate t;
        t.image = "bytes";
        t.imageFormat = "png";
        t.squarePx = 100;
        t.squareM = 0.05;
        const QString id = m.add(t);
        QCOMPARE(id, QString("T0001"));
        QCOMPARE(m.templates().front().name, QString("Vorlage 1"));
        QCOMPARE(spy.count(), 1);
        QVERIFY(std::abs(m.find(id)->metersPerPixel() - 0.0005) < 1e-12);
        TargetTemplate u = *m.find(id);
        u.name = "A5 Schachbrett";
        QVERIFY(m.update(u));
        QCOMPARE(m.find(id)->name, QString("A5 Schachbrett"));
        const int n = spy.count();
        QVERIFY(m.update(u));                       // keine Aenderung: kein Signal
        QCOMPARE(spy.count(), n);
        QCOMPARE(m.add(t), QString("T0002"));
        QVERIFY(m.remove(id));
        QVERIFY(!m.remove(id));
        QCOMPARE(m.add(t), QString("T0003"));       // IDs werden nicht neu vergeben
    }
    void validation()
    {
        TargetTemplate t;
        QVERIFY(!TargetManager::validate(t).isEmpty());          // kein Bild
        t.image = "x";
        QVERIFY(!TargetManager::validate(t).isEmpty());          // keine Feldgroesse im Bild
        t.squarePx = 80;
        QVERIFY(!TargetManager::validate(t).isEmpty());          // keine wirkliche Groesse
        t.squareM = 0.06;
        QVERIFY(TargetManager::validate(t).isEmpty());
        t.hasNumberRect = true;
        QVERIFY(!TargetManager::validate(t).isEmpty());          // leeres Nummernfeld
        t.numW = 10; t.numH = 5;
        QVERIFY(TargetManager::validate(t).isEmpty());
    }
    void detectedTargets()
    {
        TargetManager m;
        DetectedTarget a;
        a.scanId = "D0001"; a.local[0] = 1.0; a.local[1] = 2.0; a.local[2] = 3.0; a.byPoints = true;
        DetectedTarget b = a;
        b.local[0] = 5.0;
        QCOMPARE(m.replaceTargetsOfStation("S0001", {a, b}), 2);
        QCOMPARE(m.targets().size(), size_t(2));
        QCOMPARE(m.targets()[0].id, QString("Z0001"));
        QVERIFY(m.setTargetNumber("Z0001", " 001 "));
        QCOMPARE(m.findTarget("Z0001")->number, QString("001"));
        // erneute Erkennung: Nummer bleibt bei demselben Ziel (wenige cm daneben), neues Ziel bekommt neue ID
        DetectedTarget a2 = a;
        a2.local[0] = 1.02;
        DetectedTarget other = a;
        other.stationId = "S0002";
        m.replaceTargetsOfStation("S0002", {other});
        m.replaceTargetsOfStation("S0001", {a2});
        QCOMPARE(m.targets().size(), size_t(2));         // S0002 bleibt unberuehrt
        const DetectedTarget* kept = nullptr;
        for (const auto& t : m.targets())
            if (t.stationId == "S0001") kept = &t;
        QVERIFY(kept && kept->number == "001" && kept->id == "Z0004");
        QVERIFY(kept->visible);
        QVERIFY(m.setTargetVisible(kept->id, false));
        QVERIFY(!m.findTarget(kept->id)->visible);
        QSignalSpy vis(&m, &TargetManager::changed);
        m.setTargetsVisible({kept->id, "Z0003"}, false);          // nur Z0003 aendert sich: genau ein Signal
        QCOMPARE(vis.count(), 1);
        m.setTargetsVisible({kept->id, "Z0003"}, false);          // nichts mehr zu aendern
        QCOMPARE(vis.count(), 1);
        QVERIFY(m.removeTarget(kept->id));
        QVERIFY(!m.removeTarget("Z9999"));
        m.clear();
        QVERIFY(m.targets().empty() && m.targetCounter() == 0);
    }
    void manualTargets()
    {
        TargetManager m;
        DetectedTarget a;
        a.templateId = "T0001"; a.local[0] = 1.0;
        DetectedTarget p;
        p.templateId = manualTemplateId(); p.number = "P7"; p.stationId = "S0001"; p.local[0] = 5.0;
        const QString pid = m.upsertTarget(p);
        QVERIFY(m.findTarget(pid) && m.findTarget(pid)->isManual());
        m.replaceTargetsOfStation("S0001", {a});               // von Hand gesetzter Passpunkt bleibt
        QCOMPARE(m.targets().size(), size_t(2));
        QVERIFY(m.findTarget(pid) != nullptr);
        DetectedTarget r = a;                                   // Treffer 2 cm daneben ersetzt das vorhandene Ziel
        r.stationId = "S0001"; r.local[0] = 1.02;
        const QString before = m.targets()[1].id;
        QCOMPARE(m.upsertTarget(r), before);
        QCOMPARE(m.targets().size(), size_t(2));
        r.local[0] = 3.0;                                       // weiter weg: neues Ziel
        QVERIFY(m.upsertTarget(r) != before);
        QCOMPARE(m.targets().size(), size_t(3));
    }

    void moveTarget()
    {
        TargetManager m;
        DetectedTarget a;
        a.templateId = "T0001"; a.number = "12"; a.stationId = "S0001"; a.scanId = "D0001"; a.local[0] = 1.0; a.score = 0.7; a.visible = false;
        const QString id = m.upsertTarget(a);
        DetectedTarget placed;
        placed.local[0] = 2.0; placed.local[1] = 3.0; placed.normal[2] = 1.0; placed.rangeM = 4.0; placed.hasPlane = true;
        QVERIFY(m.moveTarget(id, placed));
        const DetectedTarget* t = m.findTarget(id);
        QVERIFY(t && t->isManual());
        QCOMPARE(t->number, QString("12"));                    // Nummer, Standpunkt, Scan und Sichtbarkeit bleiben
        QCOMPARE(t->stationId, QString("S0001"));
        QCOMPARE(t->scanId, QString("D0001"));
        QVERIFY(!t->visible);
        QCOMPARE(t->local[0], 2.0);
        QCOMPARE(t->local[1], 3.0);
        QVERIFY(t->hasPlane && t->score == 1.0);
        QVERIFY(!m.moveTarget("Z9999", placed));
    }

    void restoreAndClear()
    {
        TargetManager m;
        TargetTemplate t;
        t.id = "T0007";
        m.restore({t}, 7);
        QCOMPARE(m.counter(), 7);
        QVERIFY(m.find("T0007") != nullptr);
        m.clear();
        QVERIFY(m.templates().empty() && m.counter() == 0);
    }
};

QTEST_APPLESS_MAIN(TestTargets)
#include "test_targets.moc"
