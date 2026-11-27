#pragma once
#include <pc/core/IApplicationModule.h>
#include <QString>

// Reiter "Punkte": Klassifizierung der Punktwolke in Boden, Bauten, Vegetation und Ueberirdisch. Die Berechnung steckt in
// pc_core (Classification.h, ClassificationRun.h); die Klassen liegen als Zusatzdatei neben der Octree-Datei des Scans.
// Anzeige (Farbe nach Klasse, Klassen ein- und ausblenden) liegt im Viewer-Modul.
class ClassificationModule : public QObject, public pc::core::IApplicationModule {
    Q_OBJECT
    Q_PLUGIN_METADATA(IID PC_MODULE_IID FILE "../classification.json")
    Q_INTERFACES(pc::core::IApplicationModule)
public:
    QString moduleId() const override    { return QStringLiteral("pc.classification"); }
    QString displayName() const override { return QStringLiteral("Klassifizierung"); }
    bool initialize(pc::core::ApplicationContext& ctx) override;
    void registerCommands(pc::core::CommandRegistry& reg) override;
    void registerExtensions(pc::core::ExtensionRegistry&) override {}
    void shutdown() override {}
};
