// Koordinatendateien lesen/schreiben (Qt-frei)
#include <pc/core/CoordinateFile.h>
#include <cmath>
#include <cstdio>

using namespace pc::core::coordfile;

static int g_fail = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); ++g_fail; } } while (0)

static ReadResult load(const std::string& text, Mapping* mapOut = nullptr, Table* tabOut = nullptr)
{
    const Table t = parseTable(text);
    const Mapping m = guessMapping(t);
    if (mapOut) *mapOut = m;
    if (tabOut) *tabOut = t;
    return extract(t, m);
}

int main()
{
    // 1) deutsches Excel: Semikolon, Dezimalkomma, Kopfzeile, UTF-8-Kennung, CRLF
    {
        Mapping m; Table t;
        const ReadResult r = load("\xEF\xBB\xBFPunktnummer;X;Y;Z;Beschreibung\r\n1;100,500;200,250;10,125;Ecke\r\nA2;101,5;201;11;\r\n", &m, &t);
        CHECK(t.delimiter == ';' && t.headerRows == 1);
        CHECK(m.number == 0 && m.x == 1 && m.y == 2 && m.z == 3 && m.description == 4 && m.decimalComma);
        CHECK(r.points.size() == 2 && r.skipped == 0);
        CHECK(r.points[0].number == "1" && std::fabs(r.points[0].x - 100.5) < 1e-12 && std::fabs(r.points[0].z - 10.125) < 1e-12 && r.points[0].description == "Ecke");
        CHECK(r.points[1].number == "A2" && r.points[1].description.empty());
    }
    // 2) Tabulator mit Punkt, ohne Kopfzeile, Nr X Y Z
    {
        Mapping m;
        const ReadResult r = load("P1\t10.5\t20.5\t3.25\nP2\t11.5\t21.5\t3.5\n", &m);
        CHECK(m.number == 0 && m.x == 1 && !m.decimalComma);
        CHECK(r.points.size() == 2 && r.points[1].number == "P2" && std::fabs(r.points[1].y - 21.5) < 1e-12);
    }
    // 3) Leerzeichen, ganzzahlige Nummer
    {
        Mapping m;
        const ReadResult r = load("1   5400100.123  5600200.456   312.5\n2   5400101.000  5600201.000   312.6\n", &m);
        CHECK(m.number == 0 && m.x == 1 && m.y == 2 && m.z == 3);
        CHECK(r.points.size() == 2 && std::fabs(r.points[0].x - 5400100.123) < 1e-9);
    }
    // 4) nur X Y Z mit Dezimalpunkt und Kommas als Trenner -> Nummern 1, 2 ...
    {
        Mapping m;
        const ReadResult r = load("1.5,2.5,3.5\n4.5,5.5,6.5\n", &m);
        CHECK(m.number < 0 && m.x == 0 && m.y == 1 && m.z == 2 && !m.decimalComma);
        CHECK(r.points.size() == 2 && r.points[0].number == "1" && r.points[1].number == "2" && std::fabs(r.points[1].z - 6.5) < 1e-12);
    }
    // 5) X Y Z Intensitaet (4 Zahlen, erste Spalte nicht ganzzahlig): keine Nummer
    {
        Mapping m;
        load("1.5 2.5 3.5 200\n4.5 5.5 6.5 180\n", &m);
        CHECK(m.number < 0 && m.x == 0 && m.y == 1 && m.z == 2);
    }
    // 6) Kopfnamen E N H, Rechtswert/Hochwert
    {
        Mapping m;
        load("Pkt;E;N;H\nA;1;2;3\n", &m);
        CHECK(m.number == 0 && m.x == 1 && m.y == 2 && m.z == 3);
        load("Name;Rechts;Hoch;Höhe;Code\nA;1;2;3;x\n", &m);
        CHECK(m.number == 0 && m.x == 1 && m.y == 2 && m.z == 3 && m.description == 4);
    }
    // 7) fehlerhafte Zeilen, Kommentare, leere Zeilen, doppelte Nummern
    {
        const ReadResult r = load("# Passpunkte\n\nNr;X;Y;Z\n1;1;2;3\n2;1;zwei;3\n3;1;2\n1;4;5;6\n// Ende\n");
        CHECK(r.points.size() == 2 && r.skipped == 2);
        bool dup = false, bad = false;
        for (const auto& w : r.warnings) {
            if (w.find("Nummer 1 kommt mehrfach") != std::string::npos) dup = true;
            if (w.find("Zeile 5") != std::string::npos) bad = true;      // Zeilennummer der Datei, nicht der Tabelle
        }
        CHECK(dup && bad);
    }
    // 8) Anfuehrungszeichen mit Trennzeichen im Feld
    {
        const ReadResult r = load("Nr;X;Y;Z;Beschreibung\n1;1;2;3;\"Ecke; links\"\n");
        CHECK(r.points.size() == 1 && r.points[0].description == "Ecke; links");
    }
    // 9) Zahlenpruefung
    {
        double v;
        CHECK(parseNumber("1,5", true, v) && v == 1.5);
        CHECK(!parseNumber("1,5", false, v));
        CHECK(parseNumber("-2.25e1", false, v) && v == -22.5);
        CHECK(!parseNumber("0x10", false, v) && !parseNumber("nan", false, v) && !parseNumber("inf", false, v));
        CHECK(!parseNumber("1.234,5", true, v) && !parseNumber("", true, v) && !parseNumber("12abc", true, v));
    }
    // 10) schreiben und wieder lesen (alle Trenner)
    {
        const std::vector<Point> in = {{"1", 1234567.891, -2.5, 0.0, "Ecke \"A\""}, {"B 2", 0.125, 99.0, 10.0, ""}};
        for (char d : {';', '\t', ','}) {
            const bool dc = d != ',';
            const std::string text = write(in, d, dc, 3);
            Mapping m; Table t;
            const ReadResult r = load(text, &m, &t);
            CHECK(t.delimiter == d);
            CHECK(r.points.size() == 2 && r.skipped == 0);
            if (r.points.size() == 2) {
                CHECK(r.points[0].number == "1" && std::fabs(r.points[0].x - 1234567.891) < 1e-6 && std::fabs(r.points[0].y + 2.5) < 1e-9);
                CHECK(r.points[0].description == "Ecke \"A\"" && r.points[1].number == "B 2");
            }
        }
    }
    // 11) leer / nur Kopf
    {
        CHECK(load("").points.empty());
        CHECK(load("Nr;X;Y;Z\n").points.empty());
        CHECK(!guessMapping(parseTable("")).valid());
    }
    if (g_fail == 0)
        std::printf("test_coordfile OK\n");
    return g_fail;
}
