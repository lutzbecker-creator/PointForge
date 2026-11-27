#pragma once
// Sollkoordinaten (Passpunkte mit bekannten Koordinaten): Einlesen aus Koordinatendateien, Eingabe von Hand, Aendern.
// Befehle: control.edit (Fenster), control.import, control.export, control.add, control.remove, control.list.
#include <pc/core/ApplicationContext.h>
#include <pc/core/CommandRegistry.h>

namespace pfreg {

void registerControlPointCommands(pc::core::CommandRegistry& reg);

// Bearbeitungsfenster: Tabelle mit Nr, X, Y, Z, Beschreibung, Aktiv; Punkte hinzufuegen, loeschen, aendern, einlesen, ausgeben.
void editControlPoints(pc::core::ApplicationContext& ctx);
// Einlesen mit Vorschau. file leer: Dateiwahl. true, wenn Punkte uebernommen wurden.
bool importControlPointsDialog(pc::core::ApplicationContext& ctx, const QString& file = {});

}  // namespace pfreg
