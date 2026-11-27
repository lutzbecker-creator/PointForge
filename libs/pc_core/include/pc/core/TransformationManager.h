#pragma once
#include <pc_core_export.h>
#include <pc/base/Types.h>
#include <QString>
#include <map>
#include <utility>
#include <vector>

namespace pc::core {

// Transformation je Scan ins Projektkoordinatensystem. Originalpunkte bleiben unveraendert.
class PC_CORE_EXPORT TransformationManager {
public:
    void set(const QString& scanId, const base::Matrix4d& t);
    base::Matrix4d get(const QString& scanId) const;     // Einheitsmatrix, wenn nicht gesetzt
    bool has(const QString& scanId) const;
    void remove(const QString& scanId) { m_transforms.erase(scanId); }      // Scan wurde geloescht
    bool undo();                                         // letzte Aenderung zuruecknehmen

    // Fuer Projekt speichern/laden. Der Undo-Verlauf wird nicht gespeichert.
    std::vector<std::pair<QString, base::Matrix4d>> all() const;
    void restore(const std::vector<std::pair<QString, base::Matrix4d>>& transforms);
    void clear() { m_transforms.clear(); m_history.clear(); }

private:
    struct HistoryEntry {
        QString scanId;
        bool hadValue;
        base::Matrix4d previous;
    };
    std::map<QString, base::Matrix4d> m_transforms;
    std::vector<HistoryEntry> m_history;
};

}  // namespace pc::core
