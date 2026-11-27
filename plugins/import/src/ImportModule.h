#pragma once
#include <pc/core/IApplicationModule.h>

// Der eine Befehl "Punktwolke importieren": Dateidialog, Auswahl des Importers nach Dateiendung,
// Anlegen von Standpunkten, Datensaetzen und Transformationen. Die Importer selbst sind eigene Plugins
// und registrieren einen IImportProvider.
class ImportModule : public QObject, public pc::core::IApplicationModule {
    Q_OBJECT
    Q_PLUGIN_METADATA(IID PC_MODULE_IID FILE "../import.json")
    Q_INTERFACES(pc::core::IApplicationModule)
public:
    QString moduleId() const override    { return QStringLiteral("pc.import"); }
    QString displayName() const override { return QStringLiteral("Import"); }
    bool initialize(pc::core::ApplicationContext& ctx) override;
    void registerCommands(pc::core::CommandRegistry& reg) override;
    void registerExtensions(pc::core::ExtensionRegistry&) override {}
    void shutdown() override {}
};
