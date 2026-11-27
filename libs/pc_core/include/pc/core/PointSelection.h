#pragma once
#include <pc_core_export.h>
#include <pc/core/PointEdit.h>
#include <QObject>
#include <vector>

namespace pc::core {

// Auswahl von Punkten als Volumen (Weltkoordinaten): ein oder mehrere konvexe Volumen (Fenster in der Ansicht, Quader). Die
// Auswahl ist keine Liste von Punkten, sondern ein Gebiet; Bearbeitungsbefehle wenden sie auf die Daten an, die Ansicht faerbt
// die Punkte darin ein. Gehoert nicht zum Projekt (wird nicht gespeichert).
class PC_CORE_EXPORT PointSelection : public QObject {
    Q_OBJECT
public:
    explicit PointSelection(QObject* parent = nullptr) : QObject(parent) {}

    const std::vector<SelVolume>& volumes() const { return m_volumes; }
    bool empty() const { return m_volumes.empty(); }
    void set(std::vector<SelVolume> v) { m_volumes = std::move(v); emit changed(); }
    void add(SelVolume v) { m_volumes.push_back(std::move(v)); emit changed(); }
    void clear() { if (m_volumes.empty()) return; m_volumes.clear(); emit changed(); }

signals:
    void changed();

private:
    std::vector<SelVolume> m_volumes;
};

}  // namespace pc::core
