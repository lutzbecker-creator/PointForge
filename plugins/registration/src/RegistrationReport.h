#pragma once
#include "RegistrationFit.h"
#include <QByteArray>
#include <QString>
#include <QStringList>
#include <vector>

namespace pfreg {

// Lage eines Scans (Ursprung des Scan-Koordinatensystems = Standpunkt) vor und nach der Registrierung
struct ScanPose {
    QString label;
    bool fixed = false;
    bool moved = false;
    double bx = 0, by = 0, bz = 0;        // vorher
    double ax = 0, ay = 0, az = 0;        // nachher
    double angleDeg = 0;                  // Drehung der Zusatzbewegung
};

// Bild eines Schnitts vorher und nachher (PNG), im gleichen Ausschnitt
struct SectionPicture {
    QString name;
    double z = 0, width = 0;
    bool vertical = false;                // senkrechter Schnitt
    double azimuth = 0, length = 0, z0 = 0, z1 = 0;
    QByteArray beforePng, afterPng;
};

struct ReportInput {
    QString title;                        // z. B. "Registrierung (Best-Fit)"
    QString method;                       // Kurzbeschreibung der Verfahren
    QStringList parameters;               // Einstellungen, je Zeile eine
    const TargetFit* target = nullptr;    // Ergebnis ueber Zielpunkte (optional)
    QString icpText;                      // Bericht des ICP-Schritts (optional)
    std::vector<ScanPose> poses;
    QStringList remarks;                  // Hinweise (z. B. nicht veraenderte Scans)
    std::vector<SectionPicture> sections; // Schnittbilder vorher/nachher (optional)
};

// Fertiges PDF (A4 quer). Leer bei Fehler.
QByteArray buildRegistrationPdf(const pc::core::ApplicationContext& ctx, const ReportInput& in);

}  // namespace pfreg
