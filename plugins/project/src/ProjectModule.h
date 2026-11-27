#pragma once
#include <pc/core/IApplicationModule.h>
#include <QString>

// Projekt neu, oeffnen, speichern. Verbindet ApplicationContext mit der Projektdatei aus pc_io.
class ProjectModule : public QObject, public pc::core::IApplicationModule {
    Q_OBJECT
    Q_PLUGIN_METADATA(IID PC_MODULE_IID FILE "../project.json")
    Q_INTERFACES(pc::core::IApplicationModule)
public:
    QString moduleId() const override    { return QStringLiteral("pc.project"); }
    QString displayName() const override { return QStringLiteral("Projekt"); }
    bool initialize(pc::core::ApplicationContext& ctx) override;
    void registerCommands(pc::core::CommandRegistry& reg) override;
    void registerExtensions(pc::core::ExtensionRegistry&) override {}
    void shutdown() override {}

private:
    enum class Answer { Save, Discard, Cancel };

    bool newProject(pc::core::ApplicationContext& ctx);
    bool openProject(pc::core::ApplicationContext& ctx);
    bool saveProject(pc::core::ApplicationContext& ctx, bool saveAs);
    bool saveTo(pc::core::ApplicationContext& ctx, const QString& file);
    bool loadFrom(pc::core::ApplicationContext& ctx, const QString& file);
    void convertToOctree(pc::core::ApplicationContext& ctx);
    // Scans (mit Lage, 360-Grad-Bild, Zielpunkten) aus einer anderen Projektdatei uebernehmen. file leer = Dateidialog;
    // silent: kein Auswahlfenster, alle Scans.
    bool importProject(pc::core::ApplicationContext& ctx, const QString& file, bool silent);
    bool confirmDiscard(pc::core::ApplicationContext& ctx);   // false = Benutzer bricht ab
    Answer askUnsaved(pc::core::ApplicationContext& ctx);
    void resetState(pc::core::ApplicationContext& ctx);
    void updateTitle(pc::core::ApplicationContext& ctx);

    pc::core::ApplicationContext* m_ctx = nullptr;
    QString m_file;                // aktuelle Projektdatei, leer = noch nicht gespeichert
    bool    m_dirty = false;
    bool    m_importTargets = true;     // Einstellung fuer den Befehl project.import mit Parametern
    bool    m_importControl = true;
    bool    m_applying = false;    // true waehrend ein Projekt geladen wird (keine Aenderungsmarkierung)
};
