#include <pc/core/CoordinateFile.h>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <set>

namespace pc::core::coordfile {

namespace {

std::string trim(const std::string& s)
{
    size_t a = 0, b = s.size();
    while (a < b && std::isspace(static_cast<unsigned char>(s[a])))
        ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1])))
        --b;
    return s.substr(a, b - a);
}

std::string lower(std::string s)
{
    for (char& c : s)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// Zeile in Felder teilen. Anfuehrungszeichen schuetzen das Trennzeichen. ' ' trennt bei Leerzeichen und Tabulatoren (Folgen zaehlen einmal).
std::vector<std::string> splitLine(const std::string& line, char delim)
{
    std::vector<std::string> out;
    std::string cur;
    bool quoted = false, any = false;
    auto push = [&] {
        out.push_back(trim(cur));
        cur.clear();
        any = false;
    };
    for (size_t i = 0; i < line.size(); ++i) {
        const char c = line[i];
        if (c == '"') {
            if (quoted && i + 1 < line.size() && line[i + 1] == '"') {
                cur += '"';
                ++i;
            } else {
                quoted = !quoted;
            }
            any = true;
            continue;
        }
        const bool sep = !quoted && (delim == ' ' ? (c == ' ' || c == '\t') : c == delim);
        if (sep) {
            if (delim == ' ') {
                if (any)
                    push();
            } else {
                push();
            }
            continue;
        }
        cur += c;
        any = true;
    }
    if (delim != ' ' || any)
        push();
    return out;
}

bool isNumber(const std::string& t)
{
    double v;
    return parseNumber(t, true, v) || parseNumber(t, false, v);
}

bool isInteger(const std::string& t)
{
    if (t.empty())
        return false;
    size_t i = (t[0] == '+' || t[0] == '-') ? 1 : 0;
    if (i >= t.size())
        return false;
    for (; i < t.size(); ++i)
        if (!std::isdigit(static_cast<unsigned char>(t[i])))
            return false;
    return true;
}

}  // namespace

bool parseNumber(const std::string& token, bool decimalComma, double& value)
{
    std::string s = trim(token);
    if (s.empty())
        return false;
    if (decimalComma) {
        if (std::count(s.begin(), s.end(), ',') > 1)
            return false;
        if (s.find(',') != std::string::npos && s.find('.') != std::string::npos)
            return false;                     // "1.234,5": Tausenderpunkte werden nicht geraten
        std::replace(s.begin(), s.end(), ',', '.');
    } else if (s.find(',') != std::string::npos) {
        return false;
    }
    char* end = nullptr;
    const double v = std::strtod(s.c_str(), &end);
    if (end == s.c_str() || *end != '\0' || !std::isfinite(v))
        return false;
    for (char c : s)                           // strtod nimmt auch "0x10", "inf", "nan": nur Ziffern, Vorzeichen, Punkt, Exponent
        if (!(std::isdigit(static_cast<unsigned char>(c)) || c == '+' || c == '-' || c == '.' || c == 'e' || c == 'E'))
            return false;
    value = v;
    return true;
}

Table parseTable(const std::string& text, char delimiter)
{
    Table t;
    std::vector<std::string> lines;
    std::vector<int> nos;
    {
        size_t pos = 0;
        int no = 0;
        if (text.size() >= 3 && static_cast<unsigned char>(text[0]) == 0xEF && static_cast<unsigned char>(text[1]) == 0xBB &&
            static_cast<unsigned char>(text[2]) == 0xBF)
            pos = 3;                           // UTF-8-Kennung
        while (pos <= text.size()) {
            size_t e = text.find('\n', pos);
            if (e == std::string::npos)
                e = text.size();
            std::string l = text.substr(pos, e - pos);
            if (!l.empty() && l.back() == '\r')
                l.pop_back();
            ++no;
            const std::string tl = trim(l);
            if (!tl.empty() && tl[0] != '#' && tl.compare(0, 2, "//") != 0) {
                lines.push_back(l);
                nos.push_back(no);
            }
            if (e >= text.size())
                break;
            pos = e + 1;
        }
    }
    if (lines.empty())
        return t;

    if (delimiter == 0) {
        // Kandidat, der in den ersten Zeilen eine gleichbleibende Zahl von mindestens zwei Feldern liefert; Semikolon und Tabulator
        // vor Komma (das Komma ist oft das Dezimalzeichen) und Leerzeichen.
        const char cands[] = {';', '\t', ',', ' '};
        const size_t n = std::min<size_t>(lines.size(), 12);
        char best = ' ';
        int bestScore = -1;
        for (char c : cands) {
            const std::vector<std::string> first = splitLine(lines[0], c);
            size_t cols = 0;
            int consistent = 0;
            for (size_t i = 0; i < n; ++i) {
                const size_t k = splitLine(lines[i], c).size();
                if (i == 0 || k == cols)
                    ++consistent;
                if (i == 0)
                    cols = k;
            }
            if (cols < 2)
                continue;
            const int score = consistent * 100 + static_cast<int>(std::min<size_t>(cols, 20));
            if (consistent == static_cast<int>(n) && score > bestScore) {
                best = c;
                bestScore = score;
                if (c == ';' || c == '\t')
                    break;                       // eindeutig genug
            }
        }
        if (bestScore < 0) {                     // keine gleichbleibende Spaltenzahl: das Zeichen mit den meisten Feldern in Zeile 1
            size_t most = 0;
            for (char c : cands) {
                const size_t k = splitLine(lines[0], c).size();
                if (k > most) {
                    most = k;
                    best = c;
                }
            }
        }
        delimiter = best;
    }
    t.delimiter = delimiter;
    for (size_t i = 0; i < lines.size(); ++i) {
        t.rows.push_back(splitLine(lines[i], delimiter));
        t.lineNo.push_back(nos[i]);
    }
    // Kopfzeile: erste Zeile mit weniger als drei Zahlen, gefolgt von einer Zeile mit mindestens drei Zahlen
    auto numbers = [&](const std::vector<std::string>& r) {
        int n = 0;
        for (const std::string& f : r)
            n += isNumber(f);
        return n;
    };
    if (t.rows.size() >= 2 && numbers(t.rows[0]) < 3 && numbers(t.rows[1]) >= 3)
        t.headerRows = 1;
    else if (t.rows.size() == 1 && numbers(t.rows[0]) == 0)
        t.headerRows = 1;
    return t;
}

Mapping guessMapping(const Table& t)
{
    Mapping m;
    const size_t first = static_cast<size_t>(t.headerRows);
    if (t.rows.size() <= first)
        return m;

    // Dezimalzeichen: Komma, wenn irgendwo ein Zahlenfeld ein Komma enthaelt (bei Trennzeichen Komma gilt der Punkt)
    m.decimalComma = false;
    if (t.delimiter != ',')
        for (size_t r = first; r < t.rows.size() && r < first + 50; ++r)
            for (const std::string& f : t.rows[r])
                if (f.find(',') != std::string::npos && isNumber(f))
                    m.decimalComma = true;
    const bool dc = m.decimalComma;
    auto num = [&](const std::string& f) {
        double v;
        return parseNumber(f, dc, v);
    };

    if (t.headerRows == 1) {
        const auto& h = t.rows[0];
        auto is = [](const std::string& n, std::initializer_list<const char*> names) {
            for (const char* c : names)
                if (n == c)
                    return true;
            return false;
        };
        for (size_t c = 0; c < h.size(); ++c) {
            std::string n = lower(h[c]);
            n.erase(std::remove_if(n.begin(), n.end(), [](char ch) { return ch == '.' || ch == ' ' || ch == '_' || ch == '-'; }), n.end());
            if (m.number < 0 && is(n, {"nr", "nummer", "punkt", "punktnummer", "punktnr", "pnr", "pkt", "pktnr", "name", "id", "pt", "point", "pointid", "punktname", "bezeichnung", "no", "number"}))
                m.number = static_cast<int>(c);
            else if (m.x < 0 && is(n, {"x", "e", "east", "easting", "rechts", "re", "rechtswert", "ost", "ostwert"}))
                m.x = static_cast<int>(c);
            else if (m.y < 0 && is(n, {"y", "n", "north", "northing", "hoch", "hw", "hochwert", "nord", "nordwert"}))
                m.y = static_cast<int>(c);
            else if (m.z < 0 && is(n, {"z", "h", "hoehe", "höhe", "height", "elevation", "elev", "alt", "altitude", "hoe"}))
                m.z = static_cast<int>(c);
            else if (m.description < 0 && is(n, {"code", "beschreibung", "bemerkung", "info", "desc", "description", "kommentar", "text", "attr", "attribut"}))
                m.description = static_cast<int>(c);
        }
        if (m.valid())
            return m;
        m = Mapping{};
        m.decimalComma = dc;
    }

    // ohne (brauchbare) Kopfzeile: nach dem Inhalt der Datenzeilen
    const auto& r0 = t.rows[first];
    const size_t n = r0.size();
    if (n < 3)
        return m;
    // alle Datenzeilen (hoechstens 50) auswerten
    auto allIn = [&](size_t col, bool (*pred)(const std::string&), bool useNum) {
        size_t k = 0;
        for (size_t r = first; r < t.rows.size() && r < first + 50; ++r) {
            if (col >= t.rows[r].size())
                return false;
            const std::string& f = t.rows[r][col];
            if (useNum ? !num(f) : !pred(f))
                return false;
            ++k;
        }
        return k > 0;
    };
    const bool c0num = allIn(0, nullptr, true);
    const bool c0int = c0num && allIn(0, isInteger, false);
    bool c123num = n >= 4;
    for (size_t c = 1; c <= 3 && c123num; ++c)
        c123num = allIn(c, nullptr, true);
    if (!c0num && c123num) {                       // Nr (Text) X Y Z
        m.number = 0; m.x = 1; m.y = 2; m.z = 3;
        if (n >= 5) m.description = 4;
    } else if (c0int && c123num) {                 // Nr (ganzzahlig) X Y Z
        m.number = 0; m.x = 1; m.y = 2; m.z = 3;
        if (n >= 5) m.description = 4;
    } else if (c0num && allIn(1, nullptr, true) && allIn(2, nullptr, true)) {   // X Y Z (weitere Spalten ignorieren)
        m.x = 0; m.y = 1; m.z = 2;
    }
    return m;
}

ReadResult extract(const Table& t, const Mapping& m)
{
    ReadResult res;
    if (!m.valid()) {
        res.warnings.push_back("Die Spalten fuer X, Y und Z sind nicht festgelegt.");
        return res;
    }
    std::set<std::string> seen, reported;
    const int need = std::max({m.number, m.x, m.y, m.z, m.description}) + 1;
    int auto_n = 0;
    for (size_t r = static_cast<size_t>(t.headerRows); r < t.rows.size(); ++r) {
        const auto& row = t.rows[r];
        const int line = r < t.lineNo.size() ? t.lineNo[r] : static_cast<int>(r + 1);
        ++auto_n;
        auto fail = [&](const std::string& what) {
            res.warnings.push_back("Zeile " + std::to_string(line) + ": " + what);
            ++res.skipped;
        };
        if (static_cast<int>(row.size()) < need) {
            fail("zu wenige Spalten.");
            continue;
        }
        Point p;
        const char* names[3] = {"X", "Y", "Z"};
        const int cols[3] = {m.x, m.y, m.z};
        double v[3] = {0, 0, 0};
        bool ok = true;
        for (int k = 0; k < 3 && ok; ++k)
            if (!parseNumber(row[static_cast<size_t>(cols[k])], m.decimalComma, v[k])) {
                fail(std::string(names[k]) + " ist keine Zahl („" + row[static_cast<size_t>(cols[k])] + "“).");
                ok = false;
            }
        if (!ok)
            continue;
        p.x = v[0]; p.y = v[1]; p.z = v[2];
        p.number = m.number >= 0 ? row[static_cast<size_t>(m.number)] : std::to_string(auto_n);
        if (p.number.empty())
            p.number = std::to_string(auto_n);
        if (m.description >= 0)
            p.description = row[static_cast<size_t>(m.description)];
        if (!seen.insert(p.number).second && reported.insert(p.number).second)
            res.warnings.push_back("Nummer " + p.number + " kommt mehrfach vor.");
        res.points.push_back(std::move(p));
    }
    return res;
}

std::string write(const std::vector<Point>& points, char delimiter, bool decimalComma, int decimals)
{
    std::string out = std::string("Nr") + delimiter + "X" + delimiter + "Y" + delimiter + "Z" + delimiter + "Beschreibung\n";
    auto num = [&](double v) {
        char buf[64];
        std::snprintf(buf, sizeof buf, "%.*f", std::clamp(decimals, 0, 9), v);
        std::string s = buf;
        if (decimalComma)
            std::replace(s.begin(), s.end(), '.', ',');
        return s;
    };
    auto field = [&](const std::string& s) {
        if (s.find(delimiter) == std::string::npos && s.find('"') == std::string::npos && s.find('\n') == std::string::npos)
            return s;
        std::string q = "\"";
        for (char c : s)
            q += (c == '"') ? std::string("\"\"") : std::string(1, c);
        return q + "\"";
    };
    for (const Point& p : points)
        out += field(p.number) + delimiter + num(p.x) + delimiter + num(p.y) + delimiter + num(p.z) + delimiter + field(p.description) + "\n";
    return out;
}

}  // namespace pc::core::coordfile
