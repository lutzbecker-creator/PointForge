// ASCII-Importer: XYZ, TXT, ASC, PTS, CSV.
//
// Ablauf: Eine Vorschau liest die ersten bis zu 2000 Datenzeilen und erkennt daraus
// Trennzeichen und Spaltenbelegung. Danach liest ein zweiter Durchlauf die ganze Datei.
// Spaltenbelegung:
//   1. Hat die Datei eine Kopfzeile mit Namen (x y z r g b intensity ...), gelten die Namen.
//   2. Sonst entscheidet die Spaltenzahl: 3 = XYZ, 4 bis 5 = XYZ + Intensitaet,
//      6 = XYZ + RGB (nur wenn Spalte 4 bis 6 ganze Zahlen von 0 bis 255 sind, sonst z. B. Normalen: ignoriert),
//      7 und mehr = XYZ + Intensitaet + RGB (PTS-Reihenfolge), sonst nur Intensitaet.
#include "ChunkBuilder.h"
#include <array>
#include <cctype>
#include <charconv>
#include <fstream>
#include <map>
#include <string_view>
#include <system_error>

namespace pc::iotext {

namespace {

constexpr int kMaxTok = 32;
constexpr size_t kSampleLines = 2000;

struct Delim {
    char sep = 0;               // 0 = Leerzeichen/Tabulator (mehrfach erlaubt)
    bool decimalComma = false;  // Semikolon-CSV mit Dezimalkomma
};

struct Layout {
    int ix = 0, iy = 1, iz = 2, ii = -1, ir = -1, ig = -1, ib = -1;
    double rgbFactor = 1.0;
    int maxCol() const { return std::max({ix, iy, iz, ii, ir, ig, ib}); }
    bool hasRgb() const { return ir >= 0 && ig >= 0 && ib >= 0; }
};

struct Row {
    std::array<double, kMaxTok> v{};
    int n = 0;   // Anzahl fuehrender Zahlen
};

std::string_view trim(std::string_view s)
{
    auto isTrim = [](char c) { return c == ' ' || c == '\t' || c == '"' || c == '\r'; };
    while (!s.empty() && isTrim(s.front())) s.remove_prefix(1);
    while (!s.empty() && isTrim(s.back())) s.remove_suffix(1);
    return s;
}

bool dataLike(std::string_view s)
{
    if (s.empty())
        return false;
    const char c = s.front();
    return (c >= '0' && c <= '9') || c == '-' || c == '+' || c == '.';
}

bool isComment(std::string_view s)
{
    return !s.empty() && (s.front() == '#' || (s.size() > 1 && s[0] == '/' && s[1] == '/'));
}

Delim detectDelim(std::string_view s)
{
    Delim d;
    if (s.find('\t') != std::string_view::npos) return d;              // Tabulator: wie Leerzeichen behandeln
    if (s.find(';') != std::string_view::npos) {
        d.sep = ';';
        d.decimalComma = s.find(',') != std::string_view::npos;
    } else if (s.find(',') != std::string_view::npos) {
        d.sep = ',';
    }
    return d;
}

int split(std::string_view line, const Delim& d, std::string_view* tok, int maxTok)
{
    int n = 0;
    size_t i = 0;
    const size_t len = line.size();
    if (d.sep == 0) {
        while (n < maxTok) {
            while (i < len && (line[i] == ' ' || line[i] == '\t')) ++i;
            if (i >= len) break;
            size_t j = i;
            while (j < len && line[j] != ' ' && line[j] != '\t') ++j;
            tok[n++] = line.substr(i, j - i);
            i = j;
        }
    } else {
        while (n < maxTok) {
            size_t j = line.find(d.sep, i);
            if (j == std::string_view::npos) j = len;
            tok[n++] = trim(line.substr(i, j - i));
            if (j >= len) break;
            i = j + 1;
        }
    }
    return n;
}

bool parseNumber(std::string_view t, bool decimalComma, double& out)
{
    if (t.empty()) return false;
    char buf[64];
    if (decimalComma) {
        if (t.size() >= sizeof(buf)) return false;
        for (size_t i = 0; i < t.size(); ++i) buf[i] = t[i] == ',' ? '.' : t[i];
        t = std::string_view(buf, t.size());
    }
    if (t.front() == '+') t.remove_prefix(1);
    if (t.empty()) return false;
    const char* b = t.data();
    const char* e = b + t.size();
    const auto r = std::from_chars(b, e, out);
    return r.ec == std::errc() && r.ptr == e;
}

int numericPrefix(const std::string_view* tok, int n, bool dc, double* out)
{
    int k = 0;
    while (k < n && parseNumber(tok[k], dc, out[k])) ++k;
    return k;
}

std::string normalizeName(std::string_view t)
{
    std::string s;
    for (char c : trim(t)) {
        if (c == '#' || c == '/' || c == '"' || c == ' ') continue;
        s.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    }
    return s;
}

// Kopfzeile mit Spaltennamen auswerten. Gibt true zurueck, wenn x, y und z vorkommen.
bool layoutFromNames(const std::vector<std::string>& names, Layout& L)
{
    Layout t;
    t.ix = t.iy = t.iz = -1;
    for (int i = 0; i < static_cast<int>(names.size()) && i < kMaxTok; ++i) {
        const std::string& n = names[static_cast<size_t>(i)];
        if (n == "x") t.ix = i;
        else if (n == "y") t.iy = i;
        else if (n == "z") t.iz = i;
        else if (n == "r" || n == "red" || n == "rf") t.ir = i;
        else if (n == "g" || n == "green" || n == "gf") t.ig = i;
        else if (n == "b" || n == "blue" || n == "bf") t.ib = i;
        else if (n == "i" || n == "intensity" || n == "intens" || n == "scalarintensity"
                 || n == "scalar_intensity" || n == "reflectance" || n == "refl")
            t.ii = i;
    }
    if (t.ix < 0 || t.iy < 0 || t.iz < 0)
        return false;
    if (!(t.ir >= 0 && t.ig >= 0 && t.ib >= 0))
        t.ir = t.ig = t.ib = -1;
    L = t;
    return true;
}

// Prueft fuer die Spalten c0..c0+count-1, ob alle Stichprobenwerte ganze Zahlen von 0 bis 255 sind.
// outMax liefert den groessten Wert.
bool columnsAreByteInts(const std::vector<Row>& rows, int n, int c0, int count, double& outMax)
{
    outMax = 0.0;
    bool any = false;
    for (const Row& r : rows) {
        if (r.n != n) continue;
        for (int k = c0; k < c0 + count; ++k) {
            const double v = r.v[static_cast<size_t>(k)];
            if (v < 0.0 || v > 255.0 || v != static_cast<double>(static_cast<long long>(v)))
                return false;
            outMax = std::max(outMax, v);
            any = true;
        }
    }
    return any;
}

// Faktor, der die Farbwerte der Spalten auf 0..255 bringt (0..1-Gleitkomma oder 16 Bit).
double rgbFactorFor(const std::vector<Row>& rows, int n, const Layout& L)
{
    double mx = 0.0;
    bool allInt = true;
    for (const Row& r : rows) {
        if (r.n != n) continue;
        for (int c : {L.ir, L.ig, L.ib}) {
            const double v = r.v[static_cast<size_t>(c)];
            mx = std::max(mx, v);
            if (v != static_cast<double>(static_cast<long long>(v))) allInt = false;
        }
    }
    if (mx <= 1.0 && !allInt) return 255.0;
    if (mx > 255.0 && mx <= 65535.0) return 255.0 / 65535.0;
    return 1.0;
}

Layout layoutFromShape(const std::vector<Row>& rows, int n)
{
    Layout L;                       // x y z
    const int extras = n - 3;
    double mx = 0.0;
    if (extras == 1 || extras == 2) {
        L.ii = 3;
    } else if (extras == 3) {
        if (columnsAreByteInts(rows, n, 3, 3, mx) && mx > 1.0) {
            L.ir = 3; L.ig = 4; L.ib = 5;
        }                           // sonst z. B. Normalen: ignorieren
    } else if (extras >= 4) {
        L.ii = 3;
        if (columnsAreByteInts(rows, n, 4, 3, mx) && mx > 1.0) {
            L.ir = 4; L.ig = 5; L.ib = 6;
        }
    }
    return L;
}

std::string describe(const Layout& L)
{
    std::string s = "X Y Z";
    if (L.ii >= 0) s += ", Intensität";
    if (L.hasRgb()) s += ", RGB";
    return s;
}

}  // namespace

ImportResult importAscii(const std::filesystem::path& file, const ImportOptions& opt)
{
    ImportResult res;
    res.format = "ASCII";

    std::error_code ec;
    const auto fileSize = std::filesystem::file_size(file, ec);
    std::ifstream probe(file, std::ios::binary);
    if (ec || !probe) {
        res.error = "Datei kann nicht geöffnet werden.";
        return res;
    }

    // ---- Durchlauf 1: Vorschau ------------------------------------------------------
    Delim delim;
    bool haveDelim = false;
    std::vector<std::string> preLines;   // Zeilen vor den ersten Daten (moegliche Kopfzeile)
    std::vector<Row> rows;
    {
        std::string line;
        std::string_view tok[kMaxTok];
        size_t linesRead = 0;
        while (std::getline(probe, line) && rows.size() < kSampleLines && linesRead < 200000) {
            ++linesRead;
            std::string_view sv = trim(line);
            if (sv.empty()) continue;
            if (!haveDelim) {
                if (dataLike(sv) && sv.find_first_of(" \t,;") != std::string_view::npos) {
                    delim = detectDelim(sv);
                    haveDelim = true;
                } else {
                    if (preLines.size() < 50) preLines.push_back(std::string(sv));
                    continue;
                }
            }
            if (!dataLike(sv)) continue;
            const int n = split(sv, delim, tok, kMaxTok);
            Row r;
            r.n = numericPrefix(tok, n, delim.decimalComma, r.v.data());
            if (r.n >= 3) rows.push_back(r);
        }
    }
    probe.close();
    if (rows.empty()) {
        res.error = "Keine Punktdaten gefunden. Erwartet werden Zeilen mit mindestens drei Zahlen (X Y Z).";
        return res;
    }

    // Haeufigste Spaltenzahl der Stichprobe (bei Gleichstand die groessere).
    std::map<int, int> hist;
    for (const Row& r : rows) ++hist[r.n];
    int modal = 3, best = 0;
    for (const auto& [n, cnt] : hist)
        if (cnt >= best) { best = cnt; modal = n; }

    // Kopfzeile mit Namen?
    Layout L;
    bool fromHeader = false;
    for (const std::string& pl : preLines) {
        std::string_view sv = trim(pl);
        while (!sv.empty() && (sv.front() == '#' || sv.front() == '/')) sv.remove_prefix(1);
        std::string_view tok[kMaxTok];
        const int n = split(sv, delim, tok, kMaxTok);
        std::vector<std::string> names;
        for (int i = 0; i < n; ++i) names.push_back(normalizeName(tok[i]));
        Layout cand;
        if (layoutFromNames(names, cand) && cand.maxCol() < modal) {
            L = cand;
            fromHeader = true;
        }
    }
    if (!fromHeader)
        L = layoutFromShape(rows, modal);
    if (L.hasRgb())
        L.rgbFactor = rgbFactorFor(rows, modal, L);

    res.description = describe(L) + (fromHeader ? " (aus Kopfzeile)" : "");

    // ---- Durchlauf 2: ganze Datei ---------------------------------------------------
    std::ifstream in(file, std::ios::binary);
    if (!in) {
        res.error = "Datei kann nicht geöffnet werden.";
        return res;
    }
    ChunkBuilder builder(res, opt, L.hasRgb(), L.ii >= 0);
    const int need = L.maxCol() + 1;
    std::string line;
    std::string_view tok[kMaxTok];
    int64_t bytes = 0, lineNo = 0;
    bool seenData = false;

    while (std::getline(in, line)) {
        bytes += static_cast<int64_t>(line.size()) + 1;
        if ((++lineNo & 0xFFFF) == 0 && opt.progress) {
            opt.progress->report(fileSize ? static_cast<int>(100 * bytes / static_cast<int64_t>(fileSize)) : 0);
            if (opt.progress->isCancelled()) {
                res.cancelled = true;
                return res;
            }
        }
        std::string_view sv = trim(line);
        if (sv.empty() || isComment(sv)) continue;
        if (!dataLike(sv)) {
            if (seenData) ++res.skippedLines;
            continue;
        }
        const int n = split(sv, delim, tok, need);
        double x, y, z;
        if (n < need
            || !parseNumber(tok[L.ix], delim.decimalComma, x)
            || !parseNumber(tok[L.iy], delim.decimalComma, y)
            || !parseNumber(tok[L.iz], delim.decimalComma, z)) {
            if (seenData) ++res.skippedLines;
            continue;
        }
        seenData = true;

        float intensity = 0.f;
        if (L.ii >= 0) {
            double v = 0.0;
            if (parseNumber(tok[L.ii], delim.decimalComma, v)) intensity = static_cast<float>(v);
        }
        uint8_t rgb[3] = {200, 200, 200};
        const uint8_t* rgbPtr = nullptr;
        if (L.hasRgb()) {
            double r, g, b;
            if (parseNumber(tok[L.ir], delim.decimalComma, r) && parseNumber(tok[L.ig], delim.decimalComma, g)
                && parseNumber(tok[L.ib], delim.decimalComma, b)) {
                rgb[0] = clampToByte(r * L.rgbFactor);
                rgb[1] = clampToByte(g * L.rgbFactor);
                rgb[2] = clampToByte(b * L.rgbFactor);
                rgbPtr = rgb;
            }
        }
        if (!builder.add(x, y, z, rgbPtr, intensity))
            ++res.skippedLines;
    }
    builder.finish();
    if (res.pointCount == 0)
        res.error = "Die Datei enthält keine lesbaren Punkte.";
    else if (opt.progress)
        opt.progress->report(100);
    return res;
}

}  // namespace pc::iotext
