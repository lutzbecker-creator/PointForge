#pragma once
#include "RegistrationFit.h"
#include <functional>
#include <vector>

class QTableWidget;

namespace pfreg {

// Tabelle der Zielpunkte mit Messung, Sollkoordinaten, Art, "Verwenden" und (nach einer Rechnung) den Restfehlern.
// Wird im Fenster "Zielpunkte und Sollkoordinaten" und im Registrierungsfenster benutzt.
// onEdited wird gerufen, wenn der Benutzer Art oder Verwenden aendert (die Ergebnisse sind dann nicht mehr aktuell).
void setupPointTable(QTableWidget* table, std::function<void()> onEdited = {});
void fillPointTable(QTableWidget* table, const std::vector<PointRow>& rows);
// Art und Verwenden in den Bestand uebernehmen (ControlPointManager)
void commitPointTable(pc::core::ApplicationContext& ctx, QTableWidget* table);

// Fenster "Zielpunkte und Sollkoordinaten": alle Zielpunkte, auch ohne Sollkoordinaten, mit Art und Verwenden
void showPointsDialog(pc::core::ApplicationContext& ctx);

}  // namespace pfreg
