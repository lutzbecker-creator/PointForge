#pragma once
#include <pc_core_export.h>
#include <pc/core/CoordinateFile.h>
#include <QObject>
#include <QString>
#include <QStringList>
#include <utility>
#include <vector>

namespace pc::core {

// Passpunkt mit Sollkoordinaten (Weltkoordinaten, z. B. aus der Vermessung). Der Schluessel ist die Punktnummer; sie ist dieselbe
// wie bei den Zielen (DetectedTarget::number), damit sich Ziele und Sollkoordinaten zuordnen lassen.
// Art eines Passpunkts bei der Registrierung
enum class ControlRole {
    Transformation,    // Transformationspunkt: geht in die Berechnung ein
    Check              // nur Passpunkt: geht nicht ein, der Restfehler gegen die Sollkoordinaten wird nur gezeigt (Kontrolle)
};

struct ControlPoint {
    QString number;
    double x = 0, y = 0, z = 0;
    QString description;
    bool active = true;            // false: Punkt bleibt gespeichert, wird aber nicht verwendet
    ControlRole role = ControlRole::Transformation;
    bool operator==(const ControlPoint& o) const
    {
        return number == o.number && x == o.x && y == o.y && z == o.z && description == o.description && active == o.active &&
               role == o.role;
    }
};

class PC_CORE_EXPORT ControlPointManager : public QObject {
    Q_OBJECT
public:
    enum class ImportMode {
        Replace,      // vorhandene Punkte vorher loeschen
        Merge,        // neue Punkte ergaenzen, gleiche Nummern mit den neuen Koordinaten ueberschreiben
        AddOnly       // nur neue Nummern ergaenzen, vorhandene bleiben unveraendert
    };
    struct ImportStats { int added = 0, updated = 0, unchanged = 0, skipped = 0; };

    explicit ControlPointManager(QObject* parent = nullptr) : QObject(parent) {}

    const std::vector<ControlPoint>& points() const { return m_points; }
    const ControlPoint* find(const QString& number) const;     // Nummern werden ohne Leerzeichen am Rand und ohne Beachtung der Gross-/Kleinschreibung verglichen
    int count() const { return static_cast<int>(m_points.size()); }

    // Neuer Punkt oder (bei gleicher Nummer) Aenderung. Gibt true zurueck, wenn der Punkt neu ist; false bei Aenderung oder leerer Nummer.
    bool upsert(ControlPoint p);
    // Sollkoordinaten eines vorhandenen Punkts aendern; false, wenn es die Nummer nicht gibt.
    bool setCoordinates(const QString& number, double x, double y, double z);
    // Nummer aendern; false, wenn es die alte Nummer nicht gibt, die neue leer ist oder schon vergeben ist.
    bool rename(const QString& oldNumber, const QString& newNumber);
    bool setActive(const QString& number, bool active);
    bool setRole(const QString& number, ControlRole role);
    bool remove(const QString& number);
    void clear();
    // Ganze Liste ersetzen (Bearbeitungsfenster); doppelte oder leere Nummern werden verworfen. Ein einziges changed().
    void replaceAll(std::vector<ControlPoint> points);

    // Aus einer Koordinatendatei uebernommen (ein einziges changed())
    ImportStats importPoints(const std::vector<coordfile::Point>& points, ImportMode mode);
    // Als Punkte der Koordinatendatei (fuer den Export)
    std::vector<coordfile::Point> toFilePoints() const;

    // Zielpunkte ohne Sollkoordinaten, die bei der Registrierung nicht verwendet werden sollen (Nummern wie gespeichert)
    const QStringList& excluded() const { return m_excluded; }
    bool isExcluded(const QString& number) const;
    void setExcluded(const QString& number, bool excluded);

    // Standardabweichung (mm) je Zielpunkt fuer die Gewichtung bei der Registrierung; 0 = nicht angegeben (Standardwert)
    using SigmaList = std::vector<std::pair<QString, double>>;
    static constexpr double kDefaultSigmaMm = 1.0;           // gilt fuer Punkte ohne Angabe; nur das Verhaeltnis der Werte zaehlt
    const SigmaList& sigmas() const { return m_sigmas; }
    double sigmaMm(const QString& number) const;
    void setSigmaMm(const QString& number, double sigmaMm);  // <= 0 entfernt die Angabe

    // Projekt laden / neues Projekt
    void restore(std::vector<ControlPoint> points, QStringList excluded = {}, SigmaList sigmas = {});

    static QString key(const QString& number) { return number.trimmed().toLower(); }

signals:
    void changed();

private:
    int indexOf(const QString& number) const;
    std::vector<ControlPoint> m_points;
    QStringList m_excluded;
    SigmaList m_sigmas;
};

}  // namespace pc::core
