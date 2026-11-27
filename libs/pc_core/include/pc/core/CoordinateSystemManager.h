#pragma once
#include <pc_core_export.h>
#include <QObject>
#include <QString>
#include <array>
#include <vector>

namespace pc::core {

// Koordinatensystem: Ursprung (Projektkoordinaten) und Drehung um die Z-Achse. Die internen Koordinaten der Punkte bleiben immer
// unveraendert; ein Koordinatensystem wird nur bei der Anzeige (und spaeter beim Export) angewendet:
//   lokal = R^T * (intern - Ursprung)   mit R = Rz(yaw) * Ry(pitch) * Rx(roll)
// Ein 2D-System (Normalfall) hat pitch = roll = 0, die Z-Achse bleibt senkrecht.
struct CoordinateSystem {
    QString id;               // "KS0000" = Standard (Projektkoordinaten, immer vorhanden), sonst "KS0001", ...
    QString name;
    double ox = 0, oy = 0, oz = 0;
    double yawDeg = 0;        // Richtung der lokalen X-Achse, von +X gegen den Uhrzeigersinn
    double pitchDeg = 0;      // Neigung (nur 3D-Systeme): Drehung um die gedrehte Y-Achse
    double rollDeg = 0;       // Rollen (nur 3D-Systeme): Drehung um die gedrehte X-Achse
    bool is3D() const { return pitchDeg != 0.0 || rollDeg != 0.0; }
    bool automatic = false;   // aus den Waenden erzeugt
    bool operator==(const CoordinateSystem&) const = default;
};

class PC_CORE_EXPORT CoordinateSystemManager : public QObject {
    Q_OBJECT
public:
    explicit CoordinateSystemManager(QObject* parent = nullptr);

    static QString standardId() { return QStringLiteral("KS0000"); }
    // Alle Systeme, das Standardsystem zuerst
    const std::vector<CoordinateSystem>& systems() const { return m_systems; }
    const CoordinateSystem* find(const QString& id) const;
    const CoordinateSystem& active() const;
    QString activeId() const { return m_activeId; }
    bool isStandard(const QString& id) const { return id == standardId(); }
    int counter() const { return m_counter; }

    QString add(const QString& name, double ox, double oy, double oz, double yawDeg, bool automatic = false, double pitchDeg = 0, double rollDeg = 0);
    bool update(const QString& id, double ox, double oy, double oz, double yawDeg, double pitchDeg = 0, double rollDeg = 0);       // nicht das Standardsystem
    bool rename(const QString& id, const QString& name);
    bool remove(const QString& id);                         // nicht das Standardsystem; war es aktiv, gilt wieder das Standardsystem
    bool setActive(const QString& id);
    void clear();                                           // zurueck auf das Standardsystem
    void restore(std::vector<CoordinateSystem> userSystems, int counter, const QString& activeId);
    std::vector<CoordinateSystem> userSystems() const;      // ohne das Standardsystem (zum Speichern)

    // Umrechnung intern <-> aktives System (oder ein beliebiges)
    std::array<double, 3> toLocal(double x, double y, double z) const { return toLocal(active(), x, y, z); }
    std::array<double, 3> toWorld(double x, double y, double z) const { return toWorld(active(), x, y, z); }
    static std::array<double, 3> toLocal(const CoordinateSystem& cs, double x, double y, double z);
    static std::array<double, 3> toWorld(const CoordinateSystem& cs, double x, double y, double z);
    // Richtung (Grad) intern <-> aktives System: lokaler Winkel = interner Winkel - yaw
    double yawDeg() const { return active().yawDeg; }
    bool isIdentity() const;

signals:
    void changed();                                         // Liste oder ein System geaendert
    void activeChanged();                                   // anderes System aktiv (auch geaenderte Lage des aktiven)

private:
    std::vector<CoordinateSystem> m_systems;                // [0] = Standard
    QString m_activeId;
    int m_counter = 0;
};

}  // namespace pc::core
