#pragma once
#include <pc_core_export.h>
#include <string>
#include <vector>

// Koordinatendateien (Sollkoordinaten von Passpunkten) lesen und schreiben, Qt-frei.
//
// Gelesen werden Textdateien mit einem Punkt je Zeile: Punktnummer, X, Y, Z und optional eine Beschreibung. Trennzeichen
// (Semikolon, Tabulator, Komma, Leerzeichen), Dezimalzeichen (Komma oder Punkt), Kopfzeile und Spaltenreihenfolge werden
// erkannt; im Programm lassen sie sich vor dem Einlesen korrigieren.
//  - Kopfnamen: Nr/Punkt/Name/ID ... = Nummer; X/E/East/Rechts/Ost = X; Y/N/North/Hoch/Nord = Y; Z/H/Hoehe/Height = Z;
//    Code/Beschreibung/Bemerkung = Beschreibung. Es wird nichts getauscht: Landeskoordinaten mit Y = Rechtswert und X = Hochwert
//    muessen ueber die Spaltenwahl zugeordnet werden (Spalte "Y" als X).
//  - Ohne Kopfzeile: erste Spalte Text und danach drei Zahlen = Nr X Y Z; drei Zahlen = X Y Z; erste Spalte ganzzahlig und danach
//    drei Zahlen = Nr X Y Z, sonst X Y Z.
//  - Leere Zeilen und Zeilen, die mit # oder // beginnen, werden uebersprungen.
namespace pc::core::coordfile {

struct Table {
    std::vector<std::vector<std::string>> rows;   // alle nicht leeren Zeilen, geteilt in Felder (Kopfzeile eingeschlossen)
    std::vector<int> lineNo;                      // Zeilennummer in der Datei (ab 1) je Eintrag von rows
    char delimiter = ';';                         // ' ' = beliebig viele Leerzeichen/Tabulatoren
    int  headerRows = 0;                          // 1, wenn die erste Zeile eine Kopfzeile ist, sonst 0
    size_t columns() const {                      // groesste Feldzahl
        size_t n = 0;
        for (const auto& r : rows)
            if (r.size() > n) n = r.size();
        return n;
    }
};

struct Mapping {
    int number = -1, x = -1, y = -1, z = -1, description = -1;   // Spaltennummern ab 0, -1 = nicht vorhanden
    bool decimalComma = true;                                    // Dezimalzeichen Komma (sonst Punkt)
    bool valid() const { return x >= 0 && y >= 0 && z >= 0; }
};

struct Point {
    std::string number;
    double x = 0, y = 0, z = 0;
    std::string description;
};

struct ReadResult {
    std::vector<Point> points;
    std::vector<std::string> warnings;    // z. B. "Zeile 7: Z ist keine Zahl.", "Nummer 12 kommt mehrfach vor."
    int skipped = 0;                      // uebersprungene Datenzeilen
};

// Zerlegt den Text. delimiter = 0: automatisch erkennen.
PC_CORE_EXPORT Table parseTable(const std::string& text, char delimiter = 0);
// Vermutet Spalten und Dezimalzeichen.
PC_CORE_EXPORT Mapping guessMapping(const Table& table);
// Liest die Datenzeilen (ohne Kopfzeile) mit der Zuordnung. Ohne Nummernspalte werden die Punkte 1, 2, 3 ... genannt.
PC_CORE_EXPORT ReadResult extract(const Table& table, const Mapping& mapping);
// Zahl lesen; false bei Text oder Resten. decimalComma: "1,5" gilt als 1.5; ein Punkt gilt dann nur ohne weiteres Komma.
PC_CORE_EXPORT bool parseNumber(const std::string& token, bool decimalComma, double& value);

// Schreibt Punkte als Text mit Kopfzeile "Nr;X;Y;Z;Beschreibung" (delimiter ';', Tab oder ','), decimals Nachkommastellen.
PC_CORE_EXPORT std::string write(const std::vector<Point>& points, char delimiter = ';', bool decimalComma = true, int decimals = 4);

}  // namespace pc::core::coordfile
