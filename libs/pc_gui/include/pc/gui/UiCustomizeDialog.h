#pragma once
#include <QDialog>

class QComboBox;
class QLineEdit;
class QTableWidget;

namespace pc::core { class ApplicationContext; }

namespace pc::gui {

class MainWindow;

// Oberflaeche anpassen (wie die CUI in AutoCAD): Arbeitsbereich waehlen, speichern, loeschen; Fenster ein-/ausblenden, positionieren und
// in die Seitenleisten heften; Name, Ribbon-Reiter, Gruppe, Menue und Kuerzel der Befehle aendern. Aenderungen wirken sofort und werden
// im aktiven Arbeitsbereich gespeichert (am Standard entsteht "Eigenes Layout").
class UiCustomizeDialog : public QDialog {
    Q_OBJECT
public:
    UiCustomizeDialog(MainWindow* window, core::ApplicationContext& ctx);

private:
    void fillWorkspaces();
    void fillWindows();
    void fillCommands();
    void applyFilter(const QString& text);
    void commandEdited(int row, int col);
    QString runUiSet(const QString& id, const QString& field, const QString& value);

    MainWindow* m_win;
    core::ApplicationContext& m_ctx;
    QComboBox* m_wsBox = nullptr;
    QTableWidget* m_windows = nullptr;
    QTableWidget* m_cmds = nullptr;
    QLineEdit* m_filter = nullptr;
    bool m_filling = false;
};

}  // namespace pc::gui
