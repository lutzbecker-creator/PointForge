#pragma once
#include <pc/core/ClipBox.h>
#include <pc_core_export.h>
#include <QObject>
#include <QString>
#include <array>
#include <vector>

namespace pc::core {

// Gespeicherte Teilansicht: ein Quader in Weltkoordinaten, um die Hochachse durch seine Mitte gedreht (siehe ClipBox.h).
struct SavedView {
    QString id;                       // "V0001"
    QString name;
    std::array<double, 6> box{};      // xmin, xmax, ymin, ymax, zmin, zmax (vor dem Drehen)
    double yaw = 0.0;                 // Drehung um die Hochachse durch die Quadermitte (Bogenmass)
    QString groupId;                  // leer = ohne Gruppe
    bool operator==(const SavedView&) const = default;
};

// Gruppe von Teilansichten im Projektbrowser (eine Ebene).
struct ViewGroup {
    QString id;                       // "G0001"
    QString name;
    bool operator==(const ViewGroup&) const = default;
};

// Begrenzung der Anzeige. Mehrere Teilansichten koennen gleichzeitig aktiv sein; angezeigt wird die Vereinigung ihrer
// Quader. Ist genau eine Ansicht aktiv (oder nur ein frei gezeichneter Quader), gibt es den Arbeitsquader, der im Viewer
// bearbeitet werden kann. "Gesamt" = nichts aktiv, keine Begrenzung.
class PC_CORE_EXPORT ViewManager : public QObject {
    Q_OBJECT
public:
    using Box = std::array<double, 6>;

    explicit ViewManager(QObject* parent = nullptr) : QObject(parent) {}

    const std::vector<SavedView>& views() const { return m_views; }
    const SavedView* view(const QString& id) const;
    const std::vector<ViewGroup>& groups() const { return m_groups; }
    const ViewGroup* group(const QString& id) const;
    std::vector<QString> viewsOfGroup(const QString& groupId) const;

    // Aenderungen der Liste melden listChanged() und changed().
    QString addView(const QString& name, const Box& box, double yaw = 0.0, const QString& groupId = QString());
    bool rename(const QString& id, const QString& name);
    bool updateBox(const QString& id, const Box& box, double yaw = 0.0);
    bool remove(const QString& id);
    bool setViewGroup(const QString& viewId, const QString& groupId);   // leer = ohne Gruppe

    QString addGroup(const QString& name);                              // leerer Name -> "Gruppe N"
    bool renameGroup(const QString& id, const QString& name);
    bool removeGroup(const QString& id);                                // die Ansichten bleiben, ohne Gruppe

    // Aktive Ansichten.
    const std::vector<QString>& activeIds() const { return m_active; }
    QString activeId() const { return m_active.size() == 1 ? m_active.front() : QString(); }   // nur bei genau einer
    bool isActive(const QString& id) const;
    bool multi() const { return m_active.size() >= 2; }

    // Wirksame Begrenzung. regions() ist leer bei "Gesamt".
    bool clipActive() const { return multi() || m_workOn; }
    std::vector<ClipRegion> regions() const;
    // Arbeitsquader (nur sinnvoll, wenn !multi() und clipActive()).
    const Box& clipBox() const { return m_clip; }
    double clipYaw() const { return m_clipYaw; }
    bool editing() const { return m_editing; }

    void activate(const QString& id);                    // nur diese Ansicht
    void setActive(const QString& id, bool on);          // Ansicht zusaetzlich ein-/ausschalten
    void setActive(const std::vector<QString>& ids, bool on);   // zum Beispiel alle einer Gruppe
    void showAll();                                      // Gesamt: alles aus, Quader ausblenden
    void setClip(const Box& box, double yaw = 0.0);      // Arbeitsquader (keine Ansicht aktiv)
    void setEditing(bool on);                            // Quader im Viewer anzeigen und bearbeiten

    // Freier Quader (ohne gespeicherte Ansicht): beginFreeBox merkt sich die bisher aktiven Ansichten und zeigt den Quader mit den
    // Ausmassen der gerade angezeigten Ansicht (defaultBox, vom Aufrufer berechnet). endFreeBox blendet ihn aus, merkt sich seine Groesse und stellt
    // die vorherige Ansicht wieder her (Gesamt oder die vorher aktiven Teilansichten). Eine gespeicherte oder aktivierte Ansicht,
    // "Gesamt" oder Projektwechsel beenden die Sitzung ohne Wiederherstellung (die Groesse bleibt gemerkt).
    void beginFreeBox(const Box& defaultBox, double defaultYaw = 0.0);
    bool endFreeBox();                                   // false: es lief keine freie Quadersitzung
    bool freeBoxActive() const { return m_freeSession; }
    const std::vector<QString>& savedActiveIds() const { return m_savedActive; }   // Ansichten vor dem freien Quader
    bool hasLastFreeBox() const { return m_lastFreeValid; }
    const Box& lastFreeBox() const { return m_lastFree; }
    double lastFreeYaw() const { return m_lastFreeYaw; }

    // Projekt speichern/laden.
    int  counter() const { return m_counter; }
    int  groupCounter() const { return m_groupCounter; }
    void restore(std::vector<SavedView> views, int counter, std::vector<ViewGroup> groups = {}, int groupCounter = 0);   // danach: Gesamt
    void clear();

    static bool isValid(const Box& b);

signals:
    void listChanged();        // Liste, Namen, Gruppen oder Quader geaendert (wird mit dem Projekt gespeichert)
    void changed();            // irgendetwas geaendert, auch welche Ansichten aktiv sind (Anzeige im Projektbrowser)
    void clipChanged();        // Begrenzung geaendert (an/aus oder andere Quader)
    void editingChanged();     // Quader-Bearbeitung ein/aus

public:
    void setUndoStack(class UndoStack* u) { m_undo = u; }

private:
    class UndoStack* m_undo = nullptr;
    int indexOf(const QString& id) const;
    int groupIndex(const QString& id) const;
    void afterActiveChanged();     // Arbeitsquader und Bearbeitung zum Aktivstatus passend setzen, Signale senden

    std::vector<SavedView> m_views;
    std::vector<ViewGroup> m_groups;
    int     m_counter = 0;
    int     m_groupCounter = 0;
    std::vector<QString> m_active;
    bool    m_workOn = false;
    Box     m_clip{};
    double  m_clipYaw = 0.0;
    bool    m_editing = false;
    bool    m_freeSession = false;
    std::vector<QString> m_savedActive;      // Ansichten vor dem freien Quader
    Box     m_lastFree{};                    // zuletzt benutzter freier Quader (nur im Arbeitsspeicher, nicht im Projekt)
    double  m_lastFreeYaw = 0.0;
    bool    m_lastFreeValid = false;
};

}  // namespace pc::core
