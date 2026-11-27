#pragma once
#include <pc_core_export.h>
#include <string>
#include <vector>

namespace pc::core {

// Automatische Erzeugung eines Koordinatensystems aus den senkrechten Waenden (ohne Qt).
// Eingabe: Punkte in Projektkoordinaten (x, y, z hintereinander). Ausgabe: Ursprung und Drehung um Z, so dass die Waende
// parallel zu den Achsen liegen (X- und Y-Achse), Z nach oben, Z-Ursprung auf dem Boden.
struct CoordinateFitOptions {
    double cell = 0.05;           // Rasterweite der Grundrissdichte (Meter)
    double wallMargin = 0.30;     // Abstand zu Boden und Decke, innerhalb dessen Punkte nicht fuer die Waende zaehlen (Meter)
    size_t minPoints = 2000;
};

struct CoordinateFitResult {
    bool ok = false;
    double originX = 0, originY = 0, originZ = 0;   // Ursprung des neuen Systems (Projektkoordinaten): linke untere Ecke des Grundrisses auf dem Boden
    double yawDeg = 0;                              // Drehung der X-Achse gegen +X (Grad, gegen den Uhrzeigersinn), -45 < yaw <= 45
    double confidence = 0;                          // 0..1: wie eindeutig die Wandrichtungen sind
    double floorZ = 0, ceilingZ = 0;                // gefundene Boden- und Deckenhoehe (gleich, wenn nicht erkennbar)
    std::string message;                            // Hinweis bei ok == false oder Warnung
};

PC_CORE_EXPORT CoordinateFitResult fitCoordinateSystem(const std::vector<double>& xyz, const CoordinateFitOptions& opt = {});

// Koordinatensystem aus gepickten Punkten (Projektkoordinaten).
struct CoordinateFrame {
    bool ok = false;
    double yawDeg = 0, pitchDeg = 0, rollDeg = 0;
    std::string message;
};
// 2D: X-Achse vom Ursprung p0 zum Punkt p1 (nur der Grundriss zaehlt), Z bleibt senkrecht.
PC_CORE_EXPORT CoordinateFrame frameFromPoints2D(const double p0[3], const double p1[3]);
// 3D: X-Achse von p0 nach p1, p2 liegt in der XY-Ebene auf der Seite der +Y-Achse; Z = X x (p2 - p0).
PC_CORE_EXPORT CoordinateFrame frameFromPoints3D(const double p0[3], const double p1[3], const double p2[3]);

}  // namespace pc::core
