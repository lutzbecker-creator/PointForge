#pragma once
#include <pc_core_export.h>
#include <QObject>
#include <QString>
#include <array>
#include <vector>

namespace pc::core {

// CAD-Linie (Polylinie in 3D, Projektkoordinaten), die in einem Schnittfenster gezeichnet oder automatisch erkannt wurde.
// Waagerechter Schnitt: alle Punkte liegen auf der Hoehe des Schnitts; senkrechter Schnitt: Punkte in der Ebene des Schnitts.
struct CadLine {
    QString id;                       // "L0001"
    QString name;                     // Anzeigename ("LINIE 1")
    QString layer = QStringLiteral("LINIE");   // CAD-Layer (spaeter fuer den DXF-Export)
    QString sectionId;                // Schnitt, in dem die Linie entstand (kann inzwischen geloescht sein)
    bool closed = false;              // geschlossene Polylinie
    bool automatic = false;           // automatisch erkannt (sonst von Hand gezeichnet)
    std::vector<std::array<double, 3>> pts;
    bool operator==(const CadLine&) const = default;
};

class PC_CORE_EXPORT CadManager : public QObject {
    Q_OBJECT
public:
    explicit CadManager(QObject* parent = nullptr) : QObject(parent) {}

    const std::vector<CadLine>& lines() const { return m_lines; }
    const CadLine* find(const QString& id) const;
    int counter() const { return m_counter; }

    // Neue Linie (mindestens 2 Punkte); gibt die Id zurueck, leer bei Fehler. Ohne Namen: "LINIE n".
    QString add(const QString& sectionId, std::vector<std::array<double, 3>> pts, bool closed, bool automatic, const QString& name = {},
                const QString& layer = {});
    bool remove(const QString& id);
    int removeAll();                                          // alle Linien; Anzahl
    bool setName(const QString& id, const QString& name);
    bool setLayer(const QString& id, const QString& layer);
    bool setClosed(const QString& id, bool closed);
    bool setPoints(const QString& id, std::vector<std::array<double, 3>> pts);
    // Laenge der Polylinie in Metern (3D)
    static double length(const CadLine& l);
    void clear();
    void restore(std::vector<CadLine> lines, int counter);

signals:
    void changed();

private:
    CadLine* findMutable(const QString& id);
    std::vector<CadLine> m_lines;
    int m_counter = 0;
};

}  // namespace pc::core
