#pragma once
#include <pc/core/SectionManager.h>
#include <QByteArray>
#include <QString>

namespace pc::core { class ApplicationContext; }

namespace pcviewer {

// Zeichnet einen Schnitt zweimal als PNG (Aufsicht, Farbe je Scan): mit den Lagen `before` und `after` (je Datensatz-Id die wirksame
// Matrix; fehlt ein Datensatz, gilt seine aktuelle Lage). Beide Bilder haben den gleichen Ausschnitt, damit sich Versaetze vergleichen lassen.
// Die Punkte kommen aus den Scans selbst (Speicher und Octree, grobe Stufen zuerst, begrenzt auf einige Millionen Punkte je Bild),
// unabhaengig von der Ansicht. Fuer den Registrierungsbericht.
bool renderSectionForReport(pc::core::ApplicationContext& ctx, const QString& sectionId, const pc::core::SectionManager::Transforms& before,
                            const pc::core::SectionManager::Transforms& after, int width, int height, QByteArray& beforePng,
                            QByteArray& afterPng);

}  // namespace pcviewer
