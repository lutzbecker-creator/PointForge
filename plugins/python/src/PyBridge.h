#pragma once
// Eingebetteter Python-Interpreter mit dem Modul "pointforge". Diese Schicht kennt weder Qt noch PointForge-Klassen:
// alles, was Python vom Programm braucht, kommt ueber die Schnittstelle Host. So laesst sie sich ohne Qt pruefen.
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace pfpy {

struct ScanInfo {
    std::string id, name, format, file, station;
    long long   points = 0;
    bool        visible = true;
    bool        resident = false;     // true: Punkte liegen im Arbeitsspeicher
    bool        selected = false;     // true: Scan ist gewaehlt (Viewer/Projektbrowser)
};

struct StationInfo {
    std::string              id, name;
    bool                     hasPosition = false;
    double                   x = 0, y = 0, z = 0;
    bool                     visible = true;
    std::vector<std::string> scans;
};

// Ein erkanntes oder von Hand gesetztes Ziel (Zielmarke).
struct TargetInfo {
    std::string id, number, station, scan, templateId;
    double      local[3] = {0, 0, 0};      // Mittelpunkt in Scankoordinaten (Meter)
    double      world[3] = {0, 0, 0};      // Mittelpunkt mit der wirksamen Registrierung des Scans (Weltkoordinaten)
    double      score = 0;                 // 0..1 Eindeutigkeit des Musters
    bool        byPoints = false, byCamera = false, manual = false, visible = true;
    double      deviation = -1;            // Abstand der beiden Ergebnisse (Meter), -1 = nur ein Weg
    double      range = 0;                 // Entfernung vom Standpunkt (Meter)
};

// Ein Punkteblock. Die Zeiger gelten nur waehrend des Aufrufs von Host::chunk; Python kopiert sofort.
struct ChunkView {
    const float*   xyz = nullptr;        // 3 Werte je Punkt, relativ zu origin
    const uint8_t* rgb = nullptr;        // 3 Bytes je Punkt oder nullptr
    const float*   intensity = nullptr;  // 1 Wert je Punkt oder nullptr
    size_t         count = 0;
    double         origin[3] = {0, 0, 0};
};

class Host {
public:
    virtual ~Host() = default;
    virtual std::string run(const std::string& line) = 0;          // Befehlszeile ausfuehren; leer = in Ordnung, sonst Fehlertext
    virtual void log(const std::string& text) = 0;                 // Ausgabe in die Befehlszeile
    virtual std::string catalog() = 0;                             // Befehlskatalog als Text
    virtual std::vector<ScanInfo> scans() = 0;
    virtual std::vector<StationInfo> stations() = 0;
    virtual std::vector<TargetInfo> targets() { return {}; }       // Ziele des Projekts
    // Punkte eines Scans in Bloecken; -1 = Scan unbekannt. Liegt der Scan nur als Octree vor, liest der Host ihn hier ein.
    virtual long long chunkCount(const std::string& scanId, std::string* error) = 0;
    virtual bool chunk(const std::string& scanId, size_t index, ChunkView& out, std::string* error) = 0;
    // Wirksame Matrix des Scans (Registrierung), zeilenweise 4x4.
    virtual bool matrix(const std::string& scanId, double out[16]) = 0;
    // Mehrere Aenderungen eines Teilsystems (z. B. "registration") zu einem Rueckgaengig-Schritt zusammenfassen.
    virtual bool undoBegin(const std::string& subsystem, const std::string& text) = 0;
    virtual void undoEnd() = 0;
};

// pythonHome: Ordner der Python-Installation (leer = automatisch suchen). Muss vor dem ersten Start des Interpreters stehen.
bool initialize(Host* host, const std::string& pythonHome, std::string* error);
bool isInitialized();
void shutdown();
std::string version();

// Fuehrt Code in der gemeinsamen Umgebung aus (Variablen bleiben zwischen Aufrufen erhalten). Ein Ausdruck liefert
// sein Ergebnis in output. Bei Fehlern ist ok false und output der Fehlertext (Traceback).
bool runCode(const std::string& code, std::string* output);
bool runFile(const std::string& path, std::string* output);

}  // namespace pfpy
