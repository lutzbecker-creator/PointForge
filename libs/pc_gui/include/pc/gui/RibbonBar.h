#pragma once
#include <pc_gui_export.h>
#include <QPair>
#include <QPointer>
#include <QTabWidget>
#include <QVector>

class QMenu;
class QToolButton;

namespace pc::core { class ApplicationContext; }

namespace pc::gui {

// Einfaches Ribbon: Reiter und Gruppen kommen aus den Feldern ribbonTab und ribbonGroup der Befehle.
// Reihenfolge: nach CommandDescriptor::order, dann nach id. Symbole folgen mit den Icon-Ressourcen.
class PC_GUI_EXPORT RibbonBar : public QTabWidget {
    Q_OBJECT
public:
    explicit RibbonBar(core::ApplicationContext& ctx, QWidget* parent = nullptr);

    void rebuild();          // baut alle Reiter aus der CommandRegistry neu auf
    void updateStates();     // setzt Aktiv/Inaktiv nach CommandDescriptor::isEnabled

private:
    void fillMoreMenu();
    void fillClipMenu();      // Aufklappknopf "Gesamt/Ausschnitt": Gesamt und die Ausschnitte samt Gruppen      // Pfeil rechts: Befehle des Reiters, die wegen der Fensterbreite nicht sichtbar sind

    core::ApplicationContext&           m_ctx;
    QToolButton*                        m_more = nullptr;
    QMenu*                              m_moreMenu = nullptr;
    QVector<QPair<QToolButton*, QString>> m_buttons;   // Knopf und Befehls-ID
    struct IconButton { QToolButton* button; QString id; QString checkedIcon, uncheckedIcon; };
    QVector<IconButton>                   m_iconButtons;  // Knoepfe mit Symbol, das dem Schaltzustand folgt
    struct Dropdown { QToolButton* button; QStringList ids; };
    QPointer<QToolButton>                 m_clipButton;   // Aufklappknopf der Ausschnitte (Text und Symbol folgen der Auswahl)
    QPointer<QMenu>                       m_clipMenu;
    QVector<Dropdown>                     m_dropdowns;    // Aufklappknoepfe (Farbmodus): zeigen den gewaehlten Eintrag
};

}  // namespace pc::gui
