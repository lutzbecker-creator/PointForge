#pragma once
#include <pc/core/IApplicationModule.h>

// Importer fuer ASCII-Punktwolken (XYZ, TXT, ASC, PTS, CSV) und PLY.
// Registriert nur einen IImportProvider; Dateidialog und Datensaetze uebernimmt das Plugin "import".
class TextImportModule : public QObject, public pc::core::IApplicationModule {
    Q_OBJECT
    Q_PLUGIN_METADATA(IID PC_MODULE_IID FILE "../io_text.json")
    Q_INTERFACES(pc::core::IApplicationModule)
public:
    QString moduleId() const override    { return QStringLiteral("pc.io.text"); }
    QString displayName() const override { return QStringLiteral("Import ASCII und PLY"); }
    bool initialize(pc::core::ApplicationContext&) override { return true; }
    void registerCommands(pc::core::CommandRegistry&) override {}
    void registerExtensions(pc::core::ExtensionRegistry& ext) override;
    void shutdown() override {}
};
