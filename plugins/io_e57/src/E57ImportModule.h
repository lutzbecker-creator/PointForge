#pragma once
#include <pc/core/IApplicationModule.h>

// E57-Import. Jeder Scan der Datei wird ein Datensatz mit eigenem Standpunkt;
// die Pose des Scans wird als Transformation gespeichert, die Originalpunkte bleiben unveraendert.
class E57ImportModule : public QObject, public pc::core::IApplicationModule {
    Q_OBJECT
    Q_PLUGIN_METADATA(IID PC_MODULE_IID FILE "../io_e57.json")
    Q_INTERFACES(pc::core::IApplicationModule)
public:
    QString moduleId() const override    { return QStringLiteral("pc.io.e57"); }
    QString displayName() const override { return QStringLiteral("Import E57"); }
    bool initialize(pc::core::ApplicationContext&) override { return true; }
    void registerCommands(pc::core::CommandRegistry&) override {}
    void registerExtensions(pc::core::ExtensionRegistry& ext) override;
    void shutdown() override {}
};
