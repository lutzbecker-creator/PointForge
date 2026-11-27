#pragma once
#include <pc_core_export.h>
#include <pc/core/PointCloudDataset.h>
#include <pc/core/ProgressSink.h>
#include <pc/core/Residency.h>
#include <string>
#include <vector>

namespace pc::core {

class ApplicationContext;
class SettingsRegistry;

// Meldet die Einstellungen "memory/mode" und "memory/budgetGB" an.
PC_CORE_EXPORT void registerResidencySettings(SettingsRegistry& reg);

// Plan fuer die gegebenen Datensaetze nach den aktuellen Einstellungen (ein Eintrag je Datensatz).
PC_CORE_EXPORT std::vector<bool> residencyPlan(const SettingsRegistry& reg, const std::vector<PointCloudDataset>& ds);

// Fuer das Laden eines Projekts, bevor die Datensaetze an den DataManager gehen: laedt die Octrees, die der Plan im
// Speicher haben will (Hintergrundthread). Bei Fehler oder Abbruch bleibt der Rest ein Octree.
PC_CORE_EXPORT void loadResident(std::vector<PointCloudDataset>& ds, const std::vector<bool>& plan, ProgressSink& progress,
                                 std::string* error);

// Wendet die Einstellungen auf die geladenen Datensaetze an (Import, geaenderte Einstellung): holt Daten in den Speicher
// oder gibt sie frei. Zeigt dabei einen Fortschrittsdialog.
PC_CORE_EXPORT void applyResidency(ApplicationContext& ctx);

// Wie applyResidency, aber ohne Dialog: Das Laden in den Arbeitsspeicher laeuft im Hintergrund, die Ansicht bleibt bedienbar
// (bis dahin kommen die Punkte aus den Octrees) und stellt je Scan um, sobald er im Speicher liegt. Fortschritt in der
// Statusleiste. Ein Projektwechsel oder ein neuer Aufruf bricht ein laufendes Vorladen ab.
PC_CORE_EXPORT void applyResidencyInBackground(ApplicationContext& ctx);

}  // namespace pc::core
