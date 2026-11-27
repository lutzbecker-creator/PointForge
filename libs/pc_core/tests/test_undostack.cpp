#include <QtTest>
#include <pc/core/UndoStack.h>

using namespace pc::core;

class TestUndoStack : public QObject {
    Q_OBJECT
private slots:
    void blockIsOneStep()
    {
        UndoStack u;
        int v = 0;
        u.registerState<int>("registration", [&] { return v; }, [&](const int& x) { v = x; });
        QVERIFY(u.beginBlock("registration", "Block"));
        for (int i = 0; i < 5; ++i) {
            UndoStack::Scope s(&u, "registration", "einzeln");
            v += 1;
        }
        u.endBlock();
        QCOMPARE(v, 5);
        QCOMPARE(u.undoText(), QStringLiteral("Block"));
        QVERIFY(u.undo());
        QCOMPARE(v, 0);
        QVERIFY(!u.canUndo());      // genau ein Schritt
        QVERIFY(u.redo());
        QCOMPARE(v, 5);
    }

    void emptyBlockRecordsNothingAndUnknownIsRefused()
    {
        UndoStack u;
        int v = 0;
        u.registerState<int>("registration", [&] { return v; }, [&](const int& x) { v = x; });
        QVERIFY(u.beginBlock("registration", "leer"));
        QVERIFY(u.blockActive());
        QVERIFY(!u.beginBlock("registration", "zweiter"));      // es laeuft schon einer
        u.endBlock();
        QVERIFY(!u.blockActive());
        QVERIFY(!u.canUndo());                                   // nichts geaendert
        QVERIFY(!u.beginBlock("unbekannt", "x"));
        u.endBlock();                                            // ohne Block: harmlos
    }
};

QTEST_MAIN(TestUndoStack)
#include "test_undostack.moc"
