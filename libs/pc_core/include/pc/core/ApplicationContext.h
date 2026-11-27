#pragma once
#include <pc_core_export.h>
#include <pc/core/CommandRegistry.h>
#include <functional>
#include <pc/core/ControlPointManager.h>
#include <pc/core/DataManager.h>
#include <pc/core/ExtensionRegistry.h>
#include <pc/core/Project.h>
#include <pc/core/ProjectTree.h>
#include <pc/core/RegistrationManager.h>
#include <pc/core/ReportManager.h>
#include <pc/core/CoordinateSystemManager.h>
#include <pc/core/SectionManager.h>
#include <pc/core/TrashLog.h>
#include <pc/core/CadManager.h>
#include <pc/core/IWindowHost.h>
#include <pc/core/ScanStationManager.h>
#include <pc/core/PointSelection.h>
#include <pc/core/SelectionManager.h>
#include <pc/core/SettingsRegistry.h>
#include <pc/core/TargetManager.h>
#include <pc/core/TaskScheduler.h>
#include <pc/core/TransformationManager.h>
#include <pc/core/UndoStack.h>
#include <pc/core/ViewManager.h>

namespace pc::core {

// Zugangspunkt zu allen Core-Diensten. Plugins bekommen nur diese Klasse.
class PC_CORE_EXPORT ApplicationContext {
public:
    ApplicationContext();
    ~ApplicationContext();
    ApplicationContext(const ApplicationContext&) = delete;
    ApplicationContext& operator=(const ApplicationContext&) = delete;

    Project&               project()    { return m_project; }
    CommandRegistry&       commands()   { return m_commands; }
    ExtensionRegistry&     extensions() { return m_extensions; }
    ScanStationManager&    stations()   { return m_stations; }
    DataManager&           data()       { return m_data; }
    ProjectTree&           tree()       { return m_tree; }
    TransformationManager& transforms() { return m_transforms; }
    TaskScheduler&         scheduler()  { return m_scheduler; }
    SettingsRegistry&      settings()   { return m_settings; }
    ViewManager&           views()      { return m_views; }
    SelectionManager&      selection()  { return m_selection; }
    PointSelection&        pointSelection() { return m_pointSelection; }
    UndoStack&             undo()       { return m_undo; }
    RegistrationManager&   registration() { return m_registration; }
    TargetManager&         targets()      { return m_targets; }
    ControlPointManager&   controlPoints() { return m_controlPoints; }
    ReportManager&         reports() { return m_reports; }
    CoordinateSystemManager&       coordinateSystems() { return m_coordSystems; }
    const CoordinateSystemManager& coordinateSystems() const { return m_coordSystems; }
    TrashLog&              trashLog() { return m_trashLog; }
    const TrashLog&        trashLog() const { return m_trashLog; }
    SectionManager&        sections() { return m_sections; }
    const SectionManager&  sections() const { return m_sections; }
    CadManager&            cad() { return m_cad; }
    const CadManager&      cad() const { return m_cad; }
    const ReportManager&   reports() const { return m_reports; }

    // Lesender Zugriff, z. B. fuer CommandDescriptor::isEnabled (bekommt einen const-Kontext).
    const Project&               project()    const { return m_project; }
    const CommandRegistry&       commands()   const { return m_commands; }
    const ExtensionRegistry&     extensions() const { return m_extensions; }
    const ScanStationManager&    stations()   const { return m_stations; }
    const DataManager&           data()       const { return m_data; }
    const ProjectTree&           tree()       const { return m_tree; }
    const TransformationManager& transforms() const { return m_transforms; }
    const SettingsRegistry&      settings()   const { return m_settings; }
    const ViewManager&           views()      const { return m_views; }
    const SelectionManager&      selection()  const { return m_selection; }
    const PointSelection&        pointSelection() const { return m_pointSelection; }
    const UndoStack&             undo()       const { return m_undo; }
    const RegistrationManager&   registration() const { return m_registration; }
    const TargetManager&         targets()      const { return m_targets; }
    const ControlPointManager&   controlPoints() const { return m_controlPoints; }

    // Meldungen an den Benutzer (Befehlszeile). Ohne Senke gehen sie verloren.
    // Aufrufer-Kennung fuer Befehle, die die KI ausloest. Die hoechste Stufe stammt aus der Einstellung "ai/accessLevel"
    // (Funktionen, Daten, Punkte, Skripte). Die KI ruft damit CommandRegistry::run(zeile, ctx, &caller) auf.
    CommandCaller aiCaller() const;
    void setLogSink(std::function<void(const QString&)> sink) { m_logSink = std::move(sink); }
    void log(const QString& text) const { if (m_logSink) m_logSink(text); }

    // Leistungsprotokoll (Einstellungen debug/perfLog*): nach dem Laden der Einstellungen aufrufen.
    void applyPerfSettings();
    QString perfLogPath() const;

    IWindowHost* windowHost() const { return m_windowHost; }
    void setWindowHost(IWindowHost* host) { m_windowHost = host; }

private:
    UndoStack             m_undo;          // zuerst, wird zuletzt zerstoert
    Project               m_project;
    CommandRegistry       m_commands;
    ExtensionRegistry     m_extensions;
    ScanStationManager    m_stations;
    DataManager           m_data;
    ProjectTree           m_tree;
    TransformationManager m_transforms;
    RegistrationManager   m_registration;
    TargetManager         m_targets;
    ControlPointManager   m_controlPoints;
    ReportManager         m_reports;
    CoordinateSystemManager m_coordSystems;
    SectionManager        m_sections;
    TrashLog              m_trashLog;
    CadManager            m_cad;
    TaskScheduler         m_scheduler;
    SettingsRegistry      m_settings;
    ViewManager           m_views;
    SelectionManager      m_selection;
    PointSelection        m_pointSelection;
    IWindowHost*          m_windowHost = nullptr;
    std::function<void(const QString&)> m_logSink;
};

}  // namespace pc::core
