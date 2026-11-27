#pragma once
#include <pc_gui_export.h>
#include <pc/core/IWindowHost.h>
#include <QList>
#include <string>
#include <QMainWindow>
#include <QPointer>
#include <QPair>
#include <QVector>
#include <functional>
#include <memory>

class QAction;
class QMenu;
class QCloseEvent;
class QComboBox;
class QByteArray;
class QEvent;

namespace pc::core { class ApplicationContext; }

namespace pc::gui {

class RibbonBar;
class ProjectBrowser;
class DockSideBars;
class PropertiesPanel;
class CommandLine;
class HelpWindow;

// Hauptfenster mit Menueleiste und Ribbon. Beide werden aus der CommandRegistry aufgebaut
// (Felder menuPath, ribbonTab, ribbonGroup, order, shortcut der Befehle).
class PC_GUI_EXPORT MainWindow : public QMainWindow, public core::IWindowHost {
    Q_OBJECT
public:
    explicit MainWindow(core::ApplicationContext& ctx, QWidget* parent = nullptr);

    // IWindowHost
    void setCentralWidget(QWidget* w) override;
    QWidget* createDock(const QString& objectName, const QString& title, QWidget* content, bool floating) override;
    QWidget* dialogParent() override { return this; }
    void showStatusMessage(const QString& text) override;
    void addStatusWidget(QWidget* w) override;
    void setProjectTitle(const QString& name) override;
    bool runWithProgress(const QString& title,
                         const std::function<void(core::ProgressSink&)>& job) override;
    std::unique_ptr<core::IProgressSession> beginProgress(const QString& title, int itemCount) override;
    void openTransformDialog(const QString& id, bool isGroup) override;
    void openRegistrationGroups() override;
    void openTargetTemplateDialog(const QString& id) override;
    void setCloseGuard(std::function<bool()> guard) override { m_closeGuard = std::move(guard); }

    // Nach dem Laden der Plugins aufrufen: baut Menueleiste und Ribbon aus den Befehlen.
    void buildCommandUi();
    // Baut Menue und Ribbon nach einer Anpassung (Befehle ui.*) neu auf; das Fenster-Layout bleibt.
    void refreshCommandUi() { buildCommandUi(); }

    // Arbeitsbereiche (wie in AutoCAD): benannte Oberflächen aus Menü, Ribbon, Kürzeln und (beim Speichern) der
    // Fensteranordnung. "Standard" ist fest eingebaut. Änderungen am Standard landen automatisch in einem neuen
    // Arbeitsbereich "Eigenes Layout"; Änderungen an einem benannten Arbeitsbereich werden dort gespeichert.
    QString activeWorkspace() const { return m_activeWs; }
    QString switchWorkspace(const QString& name);                          // leer = in Ordnung, sonst Fehlertext
    QString saveWorkspaceAs(const QString& name, bool overwrite);          // aktuelle Oberfläche + Fensteranordnung
    QString deleteWorkspace(const QString& name);
    DockSideBars* sideBars() const { return m_sideBars; }
    QString commitUiEdit();                                                // nach jeder Änderung: speichern, neu aufbauen

    // Hilfe: zeigt das Thema (leer = Startseite). Liegt ein modaler Dialog offen, wird das Hilfefenster ebenfalls modal,
    // damit es bedienbar bleibt.
    void showHelp(const QString& topic = {});

protected:
    QMenu* createPopupMenu() override;                                      // Rechtsklick auf Ribbon, Leisten, Titelleisten: Fensterauswahl
    void closeEvent(QCloseEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;     // F1: Hilfe zum Fenster mit dem Fokus

private:
    void registerShellCommands();
    void updateCommandStates();
    void fillRecentProjects(QMenu* fileMenu);        // die fuenf zuletzt benutzten Projekte unten im Datei-Menue
    void rebuildProjectWindows();
    std::string windowStateBlob() const;
    void applyWindowState(const QByteArray& state);       // restoreState + Zeile der Auswahlleiste über dem Ribbon
    void updateWorkspaceUi();                             // Auswahlfeld in der Statusleiste

    core::ApplicationContext& m_ctx;
    QList<QAction*> m_recentActions;                      // Eintraege "zuletzt benutzte Projekte" im Datei-Menue
    QVector<QPair<QAction*, QString>> m_commandActions;   // Aktion und Befehls-ID
    RibbonBar*                m_ribbon = nullptr;
    ProjectBrowser*           m_browser = nullptr;
    PropertiesPanel*          m_props = nullptr;
    DockSideBars*             m_sideBars = nullptr;
    QList<QPointer<ProjectBrowser>> m_extraBrowsers;    // zusaetzliche Projektfenster (Optionen)
    CommandLine*              m_commandLine = nullptr;
    HelpWindow*               m_help = nullptr;
    bool                      m_uiBuilt = false;
    QString                   m_activeWs = QStringLiteral("Standard");
    QComboBox*                m_wsBox = nullptr;
    QString                   m_uiLoadError;
    std::function<bool()>     m_closeGuard;
};

}  // namespace pc::gui
