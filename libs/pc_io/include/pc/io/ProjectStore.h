#pragma once
#include <pc_io_export.h>
#include <pc/core/PointCloudChunk.h>
#include <pc/core/ProgressSink.h>
#include <array>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

// Projektdatei von PointForge. Dieser Teil kennt kein Qt, er arbeitet mit einfachen Datensaetzen.
// Die Umwandlung von und nach ApplicationContext erledigt das Plugin "project".
//
// Aufbau auf der Platte (beide Dateien gehoeren zusammen):
//   <name>.pcp      SQLite: Metadaten, Standpunkte, Datensaetze, Chunk-Verzeichnis, Transformationen
//   <name>.pcpdata  Rohdaten der Chunks (float xyz, rgb, Intensitaet, Standpunktindex), little endian
//   <name>.pcplod/  Octree-Dateien (.pfo) grosser Datensaetze, vom Plugin "project" verwaltet (optional)
// Beim Laden wird so gut wie nichts geparst: jeder Chunk wird als Block in den Speicher gelesen.
namespace pc::io {

struct StationRecord {
    std::string internalId;     // "S0001"
    std::string sourceId;
    std::string sourceName;
    std::string sourceFile;
    std::array<double, 3> position{0, 0, 0};
    bool        hasPosition = false;
    uint8_t     r = 255, g = 0, b = 0;
    bool        visible = true;
    std::vector<std::string> scanIds;
    std::vector<uint8_t> panorama;      // ab Version 8: 360-Grad-Bild (JPEG/PNG), leer = keins
    std::string panoramaFormat;
    std::vector<uint8_t> panoramaEnhanced;   // ab Version 13: verbesserte Fassung des 360-Grad-Bilds, leer = keine
    std::string panoramaEnhancedFormat;
    std::string panoramaEnhancedInfo;
    int panoramaShown = 0;                   // 0 = Original, 1 = verbessert
    int panoCacheW = 0, panoCacheH = 0;      // ab Version 16: Zwischenspeicher Intensitaet/Entfernung (undurchsichtige Bytes), leer = keiner
    std::string panoCacheSig;
    std::vector<uint8_t> panoCacheIntensity;
    std::vector<uint8_t> panoCacheDepth;
};

struct DatasetRecord {
    std::string id;             // "D0001"
    std::string displayName;    // Name im Projektbrowser; leer = Dateiname
    std::string sourceFile;
    std::string sourceFormat;
    int64_t     pointCount = 0;
    std::vector<std::shared_ptr<core::PointCloudChunk>> chunks;
    // Grosse Datensaetze: Octree-Datei (Pfad relativ zur Projektdatei, z. B. "name.pcplod/D0001.pfo"). Die Datei selbst
    // schreibt und liest das Plugin; chunks ist dann leer.
    std::string lodFile;
    bool        visible = true;   // ab Format 4
};

struct TransformRecord {
    std::string scanId;
    std::array<double, 16> matrix{};   // 4x4, spaltenweise (wie Eigen)
};

// Knoten des Projektbaums (Ordner und Objekte). Die drei festen Wurzeln werden nicht gespeichert.
struct TreeNodeRecord {
    std::string id;             // "N0001"
    std::string parentId;
    int         kind = 0;       // 0 = Ordner, 1 = Objekt
    int         category = 0;   // 0 = Punktwolken, 1 = CAD, 2 = BIM
    std::string name;
    std::string objectId;
};

// Gespeicherte Teilansicht (ab Format 5): Quader in Weltkoordinaten.
struct ViewRecord {
    std::string id;             // "V0001"
    std::string name;
    std::array<double, 6> box{};   // xmin, xmax, ymin, ymax, zmin, zmax (vor dem Drehen)
    double yaw = 0.0;              // ab Format 6: Drehung um die Hochachse durch die Quadermitte (Bogenmass)
    std::string group;             // ab Format 7: ID der Gruppe, leer = ohne Gruppe
};

// Gruppe von Teilansichten (ab Format 7).
struct ViewGroupRecord {
    std::string id;                // "G0001"
    std::string name;
};

// Registrierung eines Scans (ab Format 9): Korrektur auf der Importlage, siehe core::RegistrationManager.
struct RegistrationRecord {
    std::string scanId;
    std::array<double, 16> base{};     // Lage beim Import, 4x4 spaltenweise
    std::string model;                 // Transformationsart, z. B. "rigid6"
    std::vector<double> params;
    std::string group;                 // leer = ohne Gruppe
    bool keepHorizontal = true;        // ab Format 10: "Horizontale beibehalten"; aeltere Projekte: true
};

struct RegistrationGroupRecord {
    std::string id;                    // "R0001"
    std::string name;
    std::string model;
    std::vector<double> params;
};

// Zielvorlage (ab Format 11): Bild und Angaben, siehe core::TargetTemplate.
struct TargetTemplateRecord {
    std::string id;
    std::string name;
    std::string imageFormat;
    std::vector<uint8_t> image;
    double centerX = 0, centerY = 0;
    double squarePx = 0, squareM = 0;
    bool hasNumberRect = false;
    double numX = 0, numY = 0, numW = 0, numH = 0;
};

// Gefundenes Ziel (ab Format 12), siehe core::DetectedTarget.
struct DetectedTargetRecord {
    std::string id, number, stationId, scanId, templateId;
    double local[3] = {0, 0, 0};
    double normal[3] = {0, 0, 0};
    double score = 0;
    bool byPoints = false, byCamera = false, hasPlane = false;
    double deviationM = -1, rangeM = 0, planeRmsM = 0;
};

// Passpunkt mit Sollkoordinaten (ab Format 14), siehe core::ControlPoint.
struct ControlPointRecord {
    std::string number, description;
    double x = 0, y = 0, z = 0;
    bool active = true;
    int role = 0;              // ab Format 15: 0 Transformationspunkt, 1 nur Passpunkt (Kontrolle)
};

// Bericht (ab Format 15), siehe core::Report.
struct ReportRecord {
    std::string id, name, kind, created;
    std::vector<uint8_t> pdf;
};

// Schnitt (ab Format 17), siehe core::Section.
struct SectionRecord {
    std::string id, name;
    int kind = 0;
    double z = 0, width = 0.2;
    bool visible = true;
    bool hasExtent = false;                       // ab Format 18: eigene horizontale Ausdehnung (Weltkoordinaten)
    double x0 = 0, x1 = 0, y0 = 0, y1 = 0;
    double cx = 0, cy = 0, azimuth = 0;           // ab Format 19: senkrechter Schnitt (kind = 1), siehe core::Section
    double u0 = -5, u1 = 5, z0 = 0, z1 = 3;
};

// CAD-Linie (ab Format 22), siehe core::CadLine. pts: x, y, z hintereinander.
struct CadLineRecord {
    std::string id, name, layer, sectionId;
    bool closed = false, automatic = false;
    std::vector<double> pts;
};

// Koordinatensystem (ab Format 20), siehe core::CoordinateSystem (das Standardsystem wird nicht gespeichert).
struct CoordinateSystemRecord {
    std::string id, name;
    double ox = 0, oy = 0, oz = 0, yawDeg = 0;
    double pitchDeg = 0, rollDeg = 0;                 // ab Format 21 (3D-Systeme)
    bool automatic = false;
};

struct ProjectData {
    int         formatVersion = 9;
    std::string projectId;
    std::string name;
    std::string coordinateSystem;
    int         stationCounter = 0;
    int         datasetCounter = 0;
    int         treeCounter = 0;
    int         viewCounter = 0;      // ab Format 5
    int         viewGroupCounter = 0; // ab Format 7
    std::vector<TreeNodeRecord>  tree;
    std::vector<StationRecord>   stations;
    std::vector<DatasetRecord>   datasets;
    std::vector<TransformRecord> transforms;
    std::vector<ViewRecord>      views;
    std::vector<ViewGroupRecord> viewGroups;   // ab Format 7
    std::vector<RegistrationRecord>      regScans;    // ab Format 9
    std::vector<RegistrationGroupRecord> regGroups;   // ab Format 9
    int regGroupCounter = 0;                          // ab Format 9
    std::vector<TargetTemplateRecord> templates;      // ab Format 11
    int templateCounter = 0;                          // ab Format 11
    std::vector<DetectedTargetRecord> targets;        // ab Format 12
    int targetCounter = 0;                            // ab Format 12
    std::vector<ControlPointRecord> controlPoints;    // ab Format 14
    std::vector<std::pair<std::string, double>> pointSigmas;   // ab Format 15: Standardabweichung (mm) je Zielpunkt
    std::vector<std::string> excludedPoints;          // ab Format 15: Zielpunkte ohne Sollkoordinaten, die nicht verwendet werden
    std::vector<ReportRecord> reports;                // ab Format 15
    int reportCounter = 0;                            // ab Format 15 (Meta report_counter)
    std::vector<SectionRecord> sections;              // ab Format 17 (Tabelle sections)
    int sectionCounter = 0;                           // ab Format 17 (Meta section_counter)
    std::vector<std::string> flippedSections;         // Schnitte mit umgekehrter Blickrichtung (Meta section_flipped, ohne Formatwechsel)
    std::string trashLog;                             // Loeschvorgaenge des Papierkorbs als JSON (Meta trash_log, ohne Formatwechsel; leer = keine)
    std::vector<CadLineRecord> cadLines;              // ab Format 22 (Tabelle cad_lines)
    int cadCounter = 0;                               // ab Format 22 (Meta cad_counter)
    std::vector<CoordinateSystemRecord> coordinateSystems;   // ab Format 20 (Tabelle coordinate_systems)
    int coordinateSystemCounter = 0;                  // ab Format 20 (Meta cs_counter)
    std::string activeCoordinateSystem;               // ab Format 20 (Meta cs_active), leer = Standard
    std::vector<std::string> hiddenTargets;           // in der Ansicht ausgeblendete Ziele, Meta-Eintrag hidden_targets
    std::vector<std::string> regFixedScans;           // festgehaltene Scans (Datensatz-IDs), Meta-Eintrag reg_fixed_scans
    std::vector<std::string> regFixedGroups;          // festgehaltene Gruppen, Meta-Eintrag reg_fixed_groups
};

class PC_IO_EXPORT ProjectStore {
public:
    // Version 22: CAD-Linien (Tabelle cad_lines, Meta cad_counter). Version 21: Neigung und Rollen der Koordinatensysteme (Spalten pitch, roll). Version 20: Koordinatensysteme (Tabelle coordinate_systems, Meta cs_counter, cs_active). Version 19: senkrechte Schnitte (Spalten cx, cy, azimuth, u0, u1, z0, z1). Version 18: horizontale Ausdehnung der Schnitte (Spalten has_extent, x0, x1, y0, y1). Version 17: Schnitte (Tabelle sections, Meta section_counter). Version 16: Zwischenspeicher der Intensitaets-/Entfernungsbilder (Tabelle pano_cache). Version 15: Art der Sollkoordinaten (Spalte role) und Berichte (Tabelle reports, Meta report_counter). Version 14: Sollkoordinaten (Tabelle control_points). Version 12: gefundene Ziele (Tabelle detected_targets, Meta target_counter). Version 11: Zielvorlagen (Tabelle target_templates, Meta template_counter). Version 10: Schalter "Horizontale beibehalten" je Scan (Spalte keep_horizontal). Version 9: Registrierung (Tabellen registrations, reg_groups). Version 8: 360-Grad-Bilder (Tabelle panoramas). Version 7: Gruppen von Teilansichten (Tabelle view_groups, Spalte grp). Version 6: Drehwinkel der Teilansichten (Spalte yaw). Version 5: gespeicherte Teilansichten (Tabelle views). Version 4: Sichtbarkeit der Datensaetze. Version 3: Octree-Dateien grosser Datensaetze (Spalte lod_file). Version 2: Projektbaum und Anzeigenamen.
    // Aeltere Dateien lassen sich weiter lesen (bei Version 1 wird der Baum aus den Datensaetzen neu aufgebaut).
    static constexpr int kCurrentFormatVersion = 22;

    // Pfad der Datendatei zu einer Projektdatei: gleicher Name, Endung .pcpdata.
    static std::filesystem::path dataFileFor(const std::filesystem::path& projectFile);

    // Schreibt zuerst in temporaere Dateien und ersetzt die alten erst, wenn alles fertig ist.
    // Ein Abbruch oder Fehler laesst ein vorhandenes Projekt unveraendert.
    bool write(const ProjectData& data, const std::filesystem::path& projectFile,
               std::string* error = nullptr, core::ProgressSink* progress = nullptr) const;

    bool read(const std::filesystem::path& projectFile, ProjectData& out,
              std::string* error = nullptr, core::ProgressSink* progress = nullptr) const;
};

}  // namespace pc::io
