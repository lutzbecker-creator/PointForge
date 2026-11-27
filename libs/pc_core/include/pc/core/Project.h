#pragma once
#include <QString>

namespace pc::core {

// Projektobjekt. Wird ueber pc_io (SQLite .pcp plus Datendatei .pcpdata) gespeichert.
struct Project {
    QString projectId;
    QString name;
    int     formatVersion = 1;
    QString coordinateSystem;     // z. B. "EPSG:25832", leer = unbekannt
};

}  // namespace pc::core
