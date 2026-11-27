#include <QtTest>
#include <pc/core/Translation.h>

using namespace pc::core;

class TestTranslation : public QObject {
    Q_OBJECT
private slots:
    void readsTsFileAndSkipsUnfinished()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QFile f(dir.filePath(QStringLiteral("pointforge_xx.ts")));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<!DOCTYPE TS>\n<TS version=\"2.1\" language=\"xx_XX\">\n"
                "<context><name>UI</name>\n"
                "<message><source>Ansicht</source><translation>View</translation></message>\n"
                "<message><source>Offen</source><translation type=\"unfinished\"></translation></message>\n"
                "<message><source>Sp&amp;eziell</source><translation>Sp&amp;ecial</translation></message>\n"
                "</context></TS>\n");
        f.close();
        QString tag;
        const auto table = readTranslationFile(f.fileName(), &tag);
        QCOMPARE(tag, QStringLiteral("xx_XX"));
        QCOMPARE(table.size(), 2);
        QCOMPARE(table.value(QStringLiteral("UI\x1f") + QStringLiteral("Ansicht")), QStringLiteral("View"));
        QCOMPARE(table.value(QStringLiteral("UI\x1f") + QStringLiteral("Sp&eziell")), QStringLiteral("Sp&ecial"));
    }

    void installAndTranslate()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QFile f(dir.filePath(QStringLiteral("pointforge_xx.ts")));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("<TS language=\"xx\"><context><name>UI</name>"
                "<message><source>Werkzeuge</source><translation>Tools</translation></message></context></TS>");
        f.close();
        QCOMPARE(uiText(QStringLiteral("Werkzeuge")), QStringLiteral("Werkzeuge"));      // vor der Installation unveraendert
        QVERIFY(installLanguage(QStringLiteral("xx"), dir.path()));
        QCOMPARE(uiText(QStringLiteral("Werkzeuge")), QStringLiteral("Tools"));
        QCOMPARE(uiText(QStringLiteral("Unbekannt")), QStringLiteral("Unbekannt"));      // ohne Eintrag: Originaltext
        const auto langs = availableLanguages(dir.path());
        QCOMPARE(langs.size(), 2);
        QCOMPARE(langs.at(0).code, QStringLiteral("de"));
        QCOMPARE(langs.at(1).code, QStringLiteral("xx"));
    }

    void germanNeedsNoFile()
    {
        QVERIFY(installLanguage(QStringLiteral("de"), QStringLiteral("/nicht/vorhanden")));
        QVERIFY(!installLanguage(QStringLiteral("zz"), QStringLiteral("/nicht/vorhanden")));
    }
};

QTEST_MAIN(TestTranslation)
#include "test_translation.moc"
