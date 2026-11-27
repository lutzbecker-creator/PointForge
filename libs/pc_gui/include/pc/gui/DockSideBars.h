#pragma once
#include <QHash>
#include <QList>
#include <QObject>
#include <QPoint>
#include <QPointer>
#include <QStringList>

class QAction;
class QDockWidget;
class QMainWindow;
class QToolBar;
class QTimer;
class QFrame;
class QEvent;

namespace pc::gui {

// Schmale Leisten am linken und rechten Rand fuer angeheftete Andockfenster (wie die Palettenleiste in BricsCAD).
// Ein Fenster bekommt erst dann einen Eintrag (Symbol), wenn man es direkt ueber einer der Leisten ablegt; er bleibt, bis man das Fenster
// wieder aus dem Rand herauszieht. Ein Klick auf das Symbol blendet das Fenster ein oder aus; es bleibt angedockt und sichtbar,
// bis man wieder auf das Symbol klickt. Eingeblendete Eintraege derselben Seite werden als Reiter gestapelt (die Ansicht wird nicht geteilt).
// Legt man ein Fenster auf einem angehefteten Fenster ab, gehoert es zu dessen Eintrag: die Leiste zeigt weiter nur
// einen Eintrag, beim Einblenden erscheinen die Fenster uebereinander.
// Die Zuordnung wird in den Einstellungen gemerkt (restorePins).
class DockSideBars : public QObject {
    Q_OBJECT
public:
    explicit DockSideBars(QMainWindow* window);

    // Fenster bekannt machen (noch ohne Eintrag). Mehrfaches Aufnehmen schadet nicht.
    void add(QDockWidget* dock);
    void remove(QDockWidget* dock);
    // Beim Wiederherstellen des Fensterzustands (restoreState) keine Ablagen auswerten.
    void beginRestore() { m_restoring = true; }
    void endRestore() { m_restoring = false; ensureVisible(); }
    // Die Leisten immer anzeigen (auch wenn ein gespeicherter Fensterzustand sie ausgeblendet oder verschoben hat).
    void ensureVisible();
    // Fuer Menues und den Anpassungsdialog
    QList<QDockWidget*> docks() const { return m_known; }
    int pinnedSide(QDockWidget* dock) const;                // 0 = nicht in der Leiste, 1 = links, 2 = rechts
    void setPinned(QDockWidget* dock, int side);            // side 0 = aus der Leiste nehmen; sonst Eintrag anlegen und einblenden
    void setDockVisible(QDockWidget* dock, bool visible);   // ein-/ausblenden (bei angehefteten Fenstern ueber den Eintrag)
    // Eintraege als Liste (fuer Arbeitsbereiche) und aus einer Liste setzen
    QStringList pinList() const;
    void applyPinList(const QStringList& list);
    // Gemerkte Eintraege anwenden (nach dem Laden der Plugins und restoreState).
    void restorePins();

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;     // Eintraege in der Leiste per Ziehen umsortieren

private:
    QToolBar* barOf(QAction* a) const;                       // Leiste, in der der Eintrag liegt (oder nullptr)
    QAction* dropBefore(QToolBar* bar, QAction* dragged, int globalY) const;   // vor welchem Eintrag wuerde er abgelegt (nullptr = ans Ende)
    void showIndicator(QToolBar* bar, QAction* before);
    void hideIndicator();
    void moveEntry(QAction* a, QAction* before);
    void pinOwn(QDockWidget* dock, bool left);              // eigener Eintrag auf einer Seite
    void joinGroup(QDockWidget* dock, QDockWidget* primary);
    void unpin(QDockWidget* dock);
    void savePins() const;
    void place(QDockWidget* dock, bool left);
    void toggle(QDockWidget* primary);
    void ensureOwn(QDockWidget* dock);
    void dropOwn(QDockWidget* dock);
    void refreshAction(QDockWidget* primary);
    QList<QDockWidget*> members(QDockWidget* primary) const;
    void poll();                                            // schwebende Fenster beim Ziehen beobachten (Ablegen ueber einer Leiste)
    QDockWidget* pinnedAt(const QPoint& globalPos, QDockWidget* except) const;
    int barAt(const QPoint& globalPos) const;               // 0 = keine, 1 = links, 2 = rechts
    void showEntry(QDockWidget* primary);                   // Eintrag zeigen, andere Eintraege dieser Seite ausblenden
    void layoutGroup(QDockWidget* primary);                 // Ausklappfenster der Gruppe uebereinander am Rand der Leiste anordnen

    QMainWindow* m_win;
    QToolBar* m_left = nullptr;
    QToolBar* m_right = nullptr;
    QList<QDockWidget*> m_known;
    QHash<QDockWidget*, QList<QDockWidget*>> m_order;       // Reihenfolge der Fenster einer Gruppe (von oben nach unten)
    QPoint m_gripStart;
    int m_lastAt = 0;                                       // beim Ziehen zuletzt gesehenes Ziel: Leiste (1/2) ...
    QDockWidget* m_lastTarget = nullptr;                    // ... oder angeheftetes Fenster
    bool m_lastUpper = false;                               // Zeiger in der oberen Haelfte des Zielfensters
    int m_busy = 0;                                         // > 0: wir aendern Fenster selbst (kein Abheften)
    bool m_restoring = false;
    QTimer* m_poll = nullptr;
    QAction* m_dragAct = nullptr;                           // Eintrag, der gerade mit der Maus gezogen wird
    QPoint m_dragStart;
    bool m_dragging = false;
    QFrame* m_indicator = nullptr;                          // Einfuegemarke beim Umsortieren
    QDockWidget* m_gripped = nullptr;                       // schwebendes Fenster, das gerade an der Titelleiste gezogen wird
    int m_hot = 0;                                          // Leiste, die gerade als Ablageziel hervorgehoben ist
    QHash<QDockWidget*, QAction*> m_actions;                // nur fuer Fenster mit eigenem Eintrag
    QHash<QDockWidget*, QDockWidget*> m_primary;            // angeheftetes Fenster -> Fenster, dessen Eintrag es steuert
    QHash<QDockWidget*, bool> m_left_;                      // Seite der Eintraege (true = links), je Primaerfenster
};

}  // namespace pc::gui
