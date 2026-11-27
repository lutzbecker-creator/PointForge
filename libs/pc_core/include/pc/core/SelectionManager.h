#pragma once
#include <pc_core_export.h>
#include <QObject>
#include <QSet>
#include <QString>
#include <QStringList>

namespace pc::core {

// Auswahl von Scans (Standpunkten) im Viewer. Funktionsuebergreifend: Registrierung, Export usw. lesen die Auswahl hier.
// Der Auswahlmodus steht in der Schaltflaechenleiste oberhalb des Ribbons.
class PC_CORE_EXPORT SelectionManager : public QObject {
    Q_OBJECT
public:
    enum class Mode { None, Pick, Window };
    // Was gewaehlt wird: Standpunkt = ueber die Kugel (Bubble); GanzerScan = beim Fenster muss der ganze Scan
    // (alle angezeigten Punkte) im Fenster liegen; Teilscan = es genuegt ein Teil. Beim Picken: Kugel bzw. Scan-Punkt.
    enum class Target { Station, FullScan, PartScan };

    explicit SelectionManager(QObject* parent = nullptr) : QObject(parent) {}

    Mode mode() const { return m_mode; }
    void setMode(Mode m);
    Target target() const { return m_target; }
    void setTarget(Target t);

    // Ausgewaehlte Standpunkte (interne IDs "S0001", ...).
    const QSet<QString>& stations() const { return m_stations; }
    QStringList stationList() const;                 // sortiert
    bool isSelected(const QString& stationId) const { return m_stations.contains(stationId); }
    int count() const { return m_stations.size(); }

    void set(const QSet<QString>& ids);              // ersetzt
    void add(const QSet<QString>& ids);
    void remove(const QSet<QString>& ids);
    void toggle(const QSet<QString>& ids);           // jeder Eintrag einzeln
    void clear();

signals:
    void changed();                                  // Auswahl geaendert
    void modeChanged();
    void targetChanged();

private:
    Mode m_mode = Mode::None;
    Target m_target = Target::PartScan;
    QSet<QString> m_stations;
};

}  // namespace pc::core
