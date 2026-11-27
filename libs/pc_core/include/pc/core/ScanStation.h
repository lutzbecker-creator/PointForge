#pragma once
#include <pc/base/Types.h>
#include <QByteArray>
#include <QString>
#include <QStringList>

namespace pc::core {

struct ScanStation {
    QString      internalId;      // "S0001", immer vorhanden
    QString      sourceId;        // Original-ID oder GUID, kann leer sein
    QString      sourceName;
    QString      sourceFile;
    base::Vec3d  position = base::Vec3d::Zero();
    bool         hasPosition = false;
    base::Rgb8   color;           // Farbe im Modus "Scannerstandpunkt"
    bool         visible = true;
    QStringList  scanIds;         // ein Standpunkt kann mehrere Scans enthalten
    QByteArray   panorama;        // 360-Grad-Bild aus der Datei (JPEG/PNG, equirektangular); leer = keins
    QString      panoramaFormat;  // "jpg" oder "png"
    // Verbesserte Fassung des Kamerabilds (geschaerft mit der Intensitaet); leer = keine. Gleiche Ausrichtung wie panorama.
    QByteArray   panoramaEnhanced;
    QString      panoramaEnhancedFormat;
    QString      panoramaEnhancedInfo;   // kurze Beschreibung, z. B. "waagerecht 9.0 px"
    int          panoramaShown = 0;      // 0 = Original, 1 = verbessert (nur wenn vorhanden)
    // Zwischenspeicher fuer die Zielsuche (Option "Intensitaeten im Projekt speichern"): Intensitaet (PNG, Grau) und
    // Entfernung (komprimierte 16-Bit-Millimeter) im Scannersystem; Sig kennzeichnet die Punkte, aus denen sie entstanden sind.
    int          panoCacheW = 0, panoCacheH = 0;
    QString      panoCacheSig;
    QByteArray   panoCacheIntensity;
    QByteArray   panoCacheDepth;
};

}  // namespace pc::core
