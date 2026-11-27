#pragma once
#include <pc/core/IApplicationModule.h>
#include <QString>

// Python-Skripte: Befehle "py" (eine Zeile oder ein Ausdruck), "py.run" (Skriptdatei) und "py.list". Der Interpreter startet
// erst beim ersten Aufruf. Skripte arbeiten ueber das Modul "pointforge" (pf.run(...) fuehrt Befehle der Befehlszeile aus,
// pf.scans(), pf.stations(), pf.points(...) liefern Daten). Alle Python-Befehle haben die Zugriffsstufe "Skripte": die KI
// darf sie nur aufrufen, wenn ihre Stufe auf "Skripte (Python)" steht.
class PythonModule : public QObject, public pc::core::IApplicationModule {
    Q_OBJECT
    Q_PLUGIN_METADATA(IID PC_MODULE_IID FILE "../python.json")
    Q_INTERFACES(pc::core::IApplicationModule)
public:
    QString moduleId() const override    { return QStringLiteral("pc.python"); }
    QString displayName() const override { return QStringLiteral("Python"); }
    bool initialize(pc::core::ApplicationContext& ctx) override;
    void registerCommands(pc::core::CommandRegistry& reg) override;
    void registerExtensions(pc::core::ExtensionRegistry&) override {}
    void shutdown() override;
};
