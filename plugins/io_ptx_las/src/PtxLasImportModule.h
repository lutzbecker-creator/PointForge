#pragma once
#include <pc/core/IApplicationModule.h>

// Importer fuer PTX (Leica/FARO-Austausch, mehrere Scans mit Lage) und LAS (unkomprimiert).
// Registriert nur einen IImportProvider; Dateidialog und Datensaetze uebernimmt das Plugin "import".
class PtxLasImportModule : public QObject, public pc::core::IApplicationModule {
    Q_OBJECT
    Q_PLUGIN_METADATA(IID PC_MODULE_IID FILE "../io_ptx_las.json")
    Q_INTERFACES(pc::core::IApplicationModule)
public:
    QString moduleId() const override    { return QStringLiteral("pc.io.ptxlas"); }
    QString displayName() const override { return QStringLiteral("Import PTX und LAS"); }
    bool initialize(pc::core::ApplicationContext&) override { return true; }
    void registerCommands(pc::core::CommandRegistry&) override {}
    void registerExtensions(pc::core::ExtensionRegistry& ext) override;
    void shutdown() override {}
};
