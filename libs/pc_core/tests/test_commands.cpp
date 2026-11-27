#include <QtTest>
#include <pc/core/ApplicationContext.h>

using namespace pc::core;

class TestCommands : public QObject {
    Q_OBJECT
    double m_a = 0, m_b = -1;
    QString m_name;
    int m_calls = 0;

    void setup(ApplicationContext& ctx)
    {
        CommandDescriptor c;
        c.id = QStringLiteral("test.add");
        c.title = QStringLiteral("Addieren");
        c.aliases = {QStringLiteral("plus")};
        c.params = {{QStringLiteral("a"), CommandParam::Type::Number, {}, true},
                    {QStringLiteral("b"), CommandParam::Type::Number, {}, false},
                    {QStringLiteral("name"), CommandParam::Type::Text, {}, false}};
        c.executeArgs = [this](ApplicationContext&, const CommandArgs& a) -> QString {
            ++m_calls;
            m_a = a.value("a").toDouble();
            m_b = a.contains("b") ? a.value("b").toDouble() : -1;
            m_name = a.value("name").toString();
            return {};
        };
        ctx.commands().registerCommand(c);
        CommandDescriptor x1;
        x1.id = QStringLiteral("one.same");
        x1.execute = [this](ApplicationContext&) { ++m_calls; };
        ctx.commands().registerCommand(x1);
        CommandDescriptor x2 = x1;
        x2.id = QStringLiteral("two.same");
        ctx.commands().registerCommand(x2);
    }

private slots:
    void tokenizeHandlesQuotes()
    {
        QCOMPARE(CommandRegistry::tokenize("add  name=\"a b\" c"), (QStringList{"add", "name=a b", "c"}));
        QString err;
        CommandRegistry::tokenize("add \"offen", &err);
        QVERIFY(!err.isEmpty());
        QCOMPARE(CommandRegistry::quote("a b"), QString("\"a b\""));
        QCOMPARE(CommandRegistry::quote("abc"), QString("abc"));
    }

    void resolvesIdAliasLastWordAndPrefix()
    {
        ApplicationContext ctx;
        setup(ctx);
        QVERIFY(ctx.commands().resolve("test.add"));
        QVERIFY(ctx.commands().resolve("PLUS"));
        QVERIFY(ctx.commands().resolve("add"));               // letztes Wort
        QVERIFY(ctx.commands().resolve("test.a"));            // Anfang
        QString err;
        QVERIFY(!ctx.commands().resolve("same", &err));       // mehrdeutig
        QVERIFY(err.contains("mehrdeutig"));
        QVERIFY(!ctx.commands().resolve("gibtesnicht", &err));
    }

    void runsWithPositionalAndNamedArguments()
    {
        ApplicationContext ctx;
        setup(ctx);
        QVERIFY(ctx.commands().run("add 1,5 2", ctx).ok);
        QCOMPARE(m_a, 1.5); QCOMPARE(m_b, 2.0);
        QVERIFY(ctx.commands().run("plus b=3 a=4 name=\"x y\"", ctx).ok);
        QCOMPARE(m_a, 4.0); QCOMPARE(m_b, 3.0); QCOMPARE(m_name, QString("x y"));
        QVERIFY(ctx.commands().run("add 5 b=7", ctx).ok);     // positional fuellt die ersten freien
        QCOMPARE(m_a, 5.0); QCOMPARE(m_b, 7.0);
    }

    void reportsErrors()
    {
        ApplicationContext ctx;
        setup(ctx);
        auto r = ctx.commands().run("add", ctx);               // erforderlicher Parameter fehlt
        QVERIFY(!r.ok && r.message.contains("a"));
        r = ctx.commands().run("add abc", ctx);                // keine Zahl
        QVERIFY(!r.ok);
        r = ctx.commands().run("add 1 2 x extra", ctx);        // zu viele
        QVERIFY(!r.ok);
        QCOMPARE(m_calls, 0);
    }

    void macrosRecordAndStopOnError()
    {
        ApplicationContext ctx;
        setup(ctx);
        QVERIFY(ctx.commands().startRecording("t"));
        QVERIFY(ctx.commands().run("add 1 2", ctx).ok);
        ctx.commands().record("add 3 4");
        const QStringList lines = ctx.commands().stopRecording();
        QCOMPARE(lines, (QStringList{"add 1 2", "add 3 4"}));
        m_calls = 0;
        auto r = ctx.commands().runMacro({"# Kommentar", "", "add 1 2", "add xyz", "add 9 9"}, ctx);
        QVERIFY(!r.ok);
        QVERIFY(r.message.contains("Zeile 4"));
        QCOMPARE(m_calls, 1);                                  // nach dem Fehler wird abgebrochen
    }

    void helpAndCatalog()
    {
        ApplicationContext ctx;
        setup(ctx);
        QVERIFY(ctx.commands().help().contains("test.add"));
        QVERIFY(ctx.commands().help("add").contains("Aufruf"));
        QVERIFY(ctx.commands().completions().contains("plus"));
    }
    void accessLevelsLimitTheCaller()
    {
        ApplicationContext ctx;
        setup(ctx);
        CommandDescriptor pts;
        pts.id = QStringLiteral("test.points");
        pts.access = AccessLevel::Points;
        pts.aiCallable = true;
        pts.execute = [this](ApplicationContext&) { ++m_calls; };
        ctx.commands().registerCommand(pts);

        CommandCaller ai;
        ai.source = CommandSource::Ai;
        ai.maxAccess = AccessLevel::Data;
        auto r = ctx.commands().run("test.points", ctx, &ai);          // Stufe zu niedrig
        QVERIFY(!r.ok && r.message.contains("Zugriffsstufe"));
        r = ctx.commands().run("add 1", ctx, &ai);                      // nicht fuer die KI freigegeben
        QVERIFY(!r.ok && r.message.contains("KI"));
        QCOMPARE(m_calls, 0);
        ai.maxAccess = AccessLevel::Points;
        QVERIFY(ctx.commands().run("test.points", ctx, &ai).ok);
        QVERIFY(ctx.commands().run("test.points", ctx).ok);             // Benutzer: alles erlaubt
        QVERIFY(ctx.commands().catalog(AccessLevel::Data).isEmpty());
        QVERIFY(ctx.commands().catalog(AccessLevel::Points).contains("test.points"));
    }

    void macrosInheritTheCaller()
    {
        ApplicationContext ctx;
        setup(ctx);
        CommandDescriptor pts;
        pts.id = QStringLiteral("test.points");
        pts.access = AccessLevel::Points;
        pts.aiCallable = true;
        pts.execute = [this](ApplicationContext&) { ++m_calls; };
        ctx.commands().registerCommand(pts);
        CommandCaller ai;
        ai.source = CommandSource::Ai;
        ai.maxAccess = AccessLevel::Functions;
        // ein Makro darf die Stufe nicht umgehen
        auto r = ctx.commands().runMacro({"test.points"}, ctx, &ai);
        QVERIFY(!r.ok);
        QCOMPARE(m_calls, 0);
        QCOMPARE(int(ctx.commands().currentCaller().source), int(CommandSource::User));   // Aufrufer wurde zurueckgesetzt
    }

    void rawRestKeepsTheTextAndScriptsAreNotRecorded()
    {
        ApplicationContext ctx;
        setup(ctx);
        QString got;
        CommandDescriptor py;
        py.id = QStringLiteral("test.py");
        py.rawRest = true;
        py.params = {{QStringLiteral("code"), CommandParam::Type::Text, {}, true}};
        py.executeArgs = [&got](ApplicationContext&, const CommandArgs& a) -> QString { got = a.value("code").toString(); return {}; };
        ctx.commands().registerCommand(py);
        QVERIFY(ctx.commands().run("test.py print(\"a  b\"); x = {1: 2}", ctx).ok);
        QCOMPARE(got, QString("print(\"a  b\"); x = {1: 2}"));
        QVERIFY(!ctx.commands().run("test.py", ctx).ok);                // Text ist erforderlich

        QVERIFY(ctx.commands().startRecording("t"));
        ctx.commands().enterScript();
        QVERIFY(ctx.commands().run("add 1 2", ctx).ok);                 // im Skript: nicht aufgezeichnet
        ctx.commands().leaveScript();
        QVERIFY(ctx.commands().run("add 3 4", ctx).ok);
        QCOMPARE(ctx.commands().stopRecording(), (QStringList{"add 3 4"}));
    }
};

QTEST_APPLESS_MAIN(TestCommands)
#include "test_commands.moc"
