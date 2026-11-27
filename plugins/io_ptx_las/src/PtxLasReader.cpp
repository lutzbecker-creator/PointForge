#include "PtxLasReader.h"
#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstring>
#include <fstream>
#include <limits>

namespace pc::ioptxlas {

namespace {

// ---- Chunk-Sammler (Ursprung = erster Punkt, wie im ASCII-Importer) ---------------------------
class Builder {
public:
    Builder(ScanData& s, size_t chunkPoints, uint32_t station, bool rgb, bool inten)
        : m_s(s), m_limit(std::max<size_t>(chunkPoints, 1000)), m_station(station), m_rgb(rgb), m_int(inten)
    {
        s.hasRgb = rgb;
        s.hasIntensity = inten;
    }
    bool add(double x, double y, double z, const uint8_t* rgb, float intensity)
    {
        if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z))
            return false;
        if (!m_have) {
            m_origin = {x, y, z};
            m_have = true;
        }
        if (!m_cur)
            start();
        auto& c = *m_cur;
        c.xyz.push_back(static_cast<float>(x - m_origin[0]));
        c.xyz.push_back(static_cast<float>(y - m_origin[1]));
        c.xyz.push_back(static_cast<float>(z - m_origin[2]));
        c.stationIdx.push_back(m_station);
        if (m_rgb) {
            if (rgb) c.rgb.insert(c.rgb.end(), {rgb[0], rgb[1], rgb[2]});
            else     c.rgb.insert(c.rgb.end(), {200, 200, 200});
        }
        if (m_int)
            c.intensity.push_back(intensity);
        const double p[3] = {x, y, z};
        for (int k = 0; k < 3; ++k) {
            m_min[k] = std::min(m_min[k], p[k]);
            m_max[k] = std::max(m_max[k], p[k]);
        }
        if (c.pointCount() >= m_limit)
            close();
        return true;
    }
    void finish() { close(); }

private:
    void start()
    {
        m_cur = std::make_shared<core::PointCloudChunk>();
        m_cur->origin = m_origin;
        for (int k = 0; k < 3; ++k) {
            m_min[k] = std::numeric_limits<double>::max();
            m_max[k] = std::numeric_limits<double>::lowest();
        }
    }
    void close()
    {
        if (!m_cur || m_cur->pointCount() == 0) {
            m_cur.reset();
            return;
        }
        for (int k = 0; k < 3; ++k) {
            m_cur->bounds.min[k] = m_min[k];
            m_cur->bounds.max[k] = m_max[k];
        }
        m_s.pointCount += static_cast<int64_t>(m_cur->pointCount());
        m_s.chunks.push_back(std::move(m_cur));
        m_cur.reset();
    }
    ScanData&  m_s;
    size_t     m_limit;
    uint32_t   m_station;
    bool       m_rgb, m_int;
    bool       m_have = false;
    base::Vec3d m_origin = base::Vec3d::Zero();
    std::shared_ptr<core::PointCloudChunk> m_cur;
    double m_min[3] = {}, m_max[3] = {};
};

// Intensitaet auf 0..1 bringen: Werte bis 1 bleiben, sonst durch 255 / 65535 / Maximum teilen.
void normalizeIntensity(ScanData& s, double maxSeen)
{
    if (!s.hasIntensity || maxSeen <= 1.0)
        return;
    const double div = maxSeen <= 255.0 ? 255.0 : (maxSeen <= 65535.0 ? 65535.0 : maxSeen);
    const float f = static_cast<float>(1.0 / div);
    for (auto& c : s.chunks)
        for (float& v : c->intensity)
            v = std::min(1.0f, v * f);
}

std::string lowerExt(const std::filesystem::path& p)
{
    std::string e = p.extension().string();
    std::transform(e.begin(), e.end(), e.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return e;
}

// ---- PTX ------------------------------------------------------------------------------------
std::string_view trimView(std::string_view s)
{
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r')) s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) s.remove_suffix(1);
    return s;
}

// Liest bis zu max Zahlen einer Zeile (Leerzeichen/Tab, Punkt oder Komma als Dezimalzeichen). Gibt die Anzahl zurueck.
int parseNumbers(std::string_view s, double* out, int max)
{
    int n = 0;
    size_t i = 0;
    while (i < s.size() && n < max) {
        while (i < s.size() && (s[i] == ' ' || s[i] == '\t')) ++i;
        if (i >= s.size()) break;
        size_t j = i;
        while (j < s.size() && s[j] != ' ' && s[j] != '\t') ++j;
        std::string tok(s.substr(i, j - i));
        std::replace(tok.begin(), tok.end(), ',', '.');
        double v = 0.0;
        const char* b = tok.data();
        const char* e = b + tok.size();
        auto r = std::from_chars(b, e, v);
        if (r.ec != std::errc() || r.ptr != e)
            return n;
        out[n++] = v;
        i = j;
    }
    return n;
}

}  // namespace

ReadResult readPtx(const std::filesystem::path& file, const ReadOptions& opt)
{
    ReadResult res;
    res.format = "PTX";
    std::ifstream in(file, std::ios::binary);
    if (!in) {
        res.error = "Datei kann nicht geöffnet werden.";
        return res;
    }
    in.seekg(0, std::ios::end);
    const double fileSize = static_cast<double>(in.tellg());
    in.seekg(0);

    std::string line;
    int64_t bytes = 0;
    auto next = [&](std::string& l) -> bool {
        if (!std::getline(in, l))
            return false;
        bytes += static_cast<int64_t>(l.size()) + 1;
        return true;
    };

    bool anyRgb = false, anyInt = false;
    uint32_t index = 0;
    while (true) {
        // Kopf: Spalten, Zeilen, Position, 3 Achsen, 4 Matrixzeilen
        std::string a, b;
        bool gotHead = false;
        while (next(a)) {
            if (!trimView(a).empty()) { gotHead = true; break; }
        }
        if (!gotHead)
            break;
        if (!next(b)) { res.error = "PTX: Kopf eines Scans unvollständig."; return res; }
        double cols = 0.0, rows = 0.0;
        if (parseNumbers(trimView(a), &cols, 1) != 1 || parseNumbers(trimView(b), &rows, 1) != 1) {
            res.error = "PTX: Kopf eines Scans nicht lesbar (Spalten/Zeilen).";
            return res;
        }
        double pos[3] = {}, ax[9] = {}, m[16] = {};
        {
            std::string l;
            double t[4];
            if (!next(l) || parseNumbers(trimView(l), pos, 3) < 3) { res.error = "PTX: Scannerposition fehlt."; return res; }
            for (int r = 0; r < 3; ++r)
                if (!next(l) || parseNumbers(trimView(l), ax + 3 * r, 3) < 3) { res.error = "PTX: Achsen fehlen."; return res; }
            for (int r = 0; r < 4; ++r) {
                if (!next(l) || parseNumbers(trimView(l), t, 4) < 4) { res.error = "PTX: Transformationsmatrix fehlt."; return res; }
                for (int c = 0; c < 4; ++c) m[r * 4 + c] = t[c];
            }
        }
        const int64_t expected = static_cast<int64_t>(cols) * static_cast<int64_t>(rows);

        ScanData scan;
        scan.name = "Scan " + std::to_string(index + 1);
        // Zeilenvektor-Konvention der Datei: p' = p * M. Als Spaltenmatrix P (p' = P * p) ist P = M^T; im
        // spaltenweisen Speicher von Eigen liegt P(c, r) = M(r, c) an Index r*4+c, also gleich wie in der Datei.
        for (int i = 0; i < 16; ++i)
            scan.pose[static_cast<size_t>(i)] = m[i];
        {
            bool identity = true;
            for (int r = 0; r < 4; ++r)
                for (int c = 0; c < 4; ++c)
                    if (std::abs(m[r * 4 + c] - (r == c ? 1.0 : 0.0)) > 1e-12)
                        identity = false;
            scan.hasPose = !identity;
            scan.hasPosition = true;
            // Position im Dateisystem: Kopfzeile; fehlt sie (0 0 0), die Verschiebung der Matrix
            const bool zeroPos = pos[0] == 0.0 && pos[1] == 0.0 && pos[2] == 0.0;
            scan.position = zeroPos ? std::array<double, 3>{m[12], m[13], m[14]}
                                    : std::array<double, 3>{pos[0], pos[1], pos[2]};
        }

        // Punktzeilen: erst alles lesen, dann Intensitaet normieren
        const uint32_t station = opt.firstStationIdx + index;
        Builder* builder = nullptr;
        std::unique_ptr<Builder> owned;
        double maxInt = 0.0;
        int64_t read = 0;
        int cols0 = 0;
        std::streampos mark;
        while (read < expected) {
            mark = in.tellg();
            std::string l;
            if (!next(l)) break;
            std::string_view sv = trimView(l);
            if (sv.empty()) continue;
            double p[8];
            const int n = parseNumbers(sv, p, 8);
            if (n < 3) {                       // wohl der Kopf des naechsten Scans
                in.clear();
                in.seekg(mark);
                bytes -= static_cast<int64_t>(l.size()) + 1;
                break;
            }
            if (!builder) {
                cols0 = n;
                const bool hasInt = n == 4 || n >= 7;
                const bool hasRgb = n >= 6;
                owned = std::make_unique<Builder>(scan, opt.chunkPoints, station, hasRgb, hasInt);
                builder = owned.get();
            }
            ++read;
            if ((read & 0xFFFF) == 0 && opt.progress) {
                opt.progress->report(fileSize > 0 ? static_cast<int>(100.0 * static_cast<double>(bytes) / fileSize) : 0);
                if (opt.progress->isCancelled()) {
                    res.cancelled = true;
                    return res;
                }
            }
            if (p[0] == 0.0 && p[1] == 0.0 && p[2] == 0.0) {   // ungueltiger Messwert
                ++scan.skipped;
                continue;
            }
            float intensity = 0.f;
            uint8_t rgb[3] = {200, 200, 200};
            const uint8_t* rgbPtr = nullptr;
            if (cols0 == 4 || cols0 >= 7) {
                intensity = static_cast<float>(p[3]);
                maxInt = std::max(maxInt, static_cast<double>(intensity));
            }
            if (cols0 >= 6 && n >= cols0) {
                const int o = cols0 == 6 ? 3 : 4;
                for (int k = 0; k < 3; ++k) rgb[k] = static_cast<uint8_t>(std::clamp(p[o + k], 0.0, 255.0) + 0.5);
                rgbPtr = rgb;
            }
            if (!builder->add(p[0], p[1], p[2], rgbPtr, intensity))
                ++scan.skipped;
        }
        if (builder)
            builder->finish();
        normalizeIntensity(scan, maxInt);
        anyRgb = anyRgb || scan.hasRgb;
        anyInt = anyInt || scan.hasIntensity;
        if (scan.pointCount > 0)
            res.scans.push_back(std::move(scan));
        ++index;
        if (read < expected && !in)       // Dateiende
            break;
    }
    if (res.scans.empty()) {
        res.error = "Die PTX-Datei enthält keine lesbaren Punkte.";
        return res;
    }
    res.description = "X Y Z";
    if (anyInt) res.description += ", Intensität";
    if (anyRgb) res.description += ", RGB";
    res.description += " (" + std::to_string(res.scans.size()) + (res.scans.size() == 1 ? " Scan)" : " Scans)");
    if (opt.progress) opt.progress->report(100);
    return res;
}

// ---- LAS ------------------------------------------------------------------------------------
namespace {
template <class T>
T rd(const unsigned char* p)
{
    T v;
    std::memcpy(&v, p, sizeof(T));      // little endian (Zielsysteme: x86/ARM)
    return v;
}
}  // namespace

ReadResult readLas(const std::filesystem::path& file, const ReadOptions& opt)
{
    ReadResult res;
    res.format = "LAS";
    std::ifstream in(file, std::ios::binary);
    if (!in) {
        res.error = "Datei kann nicht geöffnet werden.";
        return res;
    }
    unsigned char h[375] = {};
    in.read(reinterpret_cast<char*>(h), sizeof(h));
    const std::streamsize got = in.gcount();
    in.clear();
    if (got < 227 || std::memcmp(h, "LASF", 4) != 0) {
        res.error = "Keine gültige LAS-Datei.";
        return res;
    }
    const uint8_t vMaj = h[24], vMin = h[25];
    const uint16_t headerSize = rd<uint16_t>(h + 94);
    const uint32_t dataOffset = rd<uint32_t>(h + 96);
    uint8_t fmtRaw = h[104];
    const uint16_t recLen = rd<uint16_t>(h + 105);
    if ((fmtRaw & 0x80) || (fmtRaw & 0x40)) {
        res.error = "Komprimierte LAZ-Datei: bitte in LAS umwandeln (z. B. mit CloudCompare oder LAStools) oder als E57 exportieren.";
        return res;
    }
    const int fmt = fmtRaw & 0x3F;
    if (fmt > 10) {
        res.error = "LAS-Punktformat " + std::to_string(fmt) + " wird nicht unterstützt.";
        return res;
    }
    uint64_t count = rd<uint32_t>(h + 107);
    if (vMaj == 1 && vMin >= 4 && headerSize >= 375 && got >= 375) {
        const uint64_t c64 = rd<uint64_t>(h + 247);
        if (c64 > 0) count = c64;
    }
    const double sx = rd<double>(h + 131), sy = rd<double>(h + 139), sz = rd<double>(h + 147);
    const double ox = rd<double>(h + 155), oy = rd<double>(h + 163), oz = rd<double>(h + 171);
    static const int minLen[11] = {20, 28, 26, 34, 57, 63, 30, 36, 38, 59, 67};
    if (recLen < minLen[fmt]) {
        res.error = "LAS: Satzlänge passt nicht zum Punktformat.";
        return res;
    }
    int rgbOff = -1;
    switch (fmt) {
        case 2: rgbOff = 20; break;
        case 3: case 5: rgbOff = 28; break;
        case 7: case 8: case 10: rgbOff = 30; break;
        default: break;
    }
    in.seekg(0, std::ios::end);
    const uint64_t fileSize = static_cast<uint64_t>(in.tellg());
    if (dataOffset >= fileSize || count == 0) {
        res.error = "Die LAS-Datei enthält keine Punkte.";
        return res;
    }
    count = std::min<uint64_t>(count, (fileSize - dataOffset) / recLen);   // abgeschnittene Dateien
    in.seekg(dataOffset);

    ScanData scan;
    scan.name = file.stem().string();
    Builder builder(scan, opt.chunkPoints, opt.firstStationIdx, rgbOff >= 0, true);
    constexpr size_t kBatch = 65536;
    std::vector<unsigned char> buf(static_cast<size_t>(recLen) * kBatch);
    // 16-Bit-Farben, die in Wahrheit 8 Bit sind: Maximum pruefen, am Ende skalieren
    std::vector<uint16_t> rgb16;
    uint16_t maxRgb = 0;
    double maxInt = 0.0;
    uint64_t done = 0;
    // RGB zuerst als 16 Bit in einem Hilfsfeld; wir halten dazu Zeiger auf die Chunks.
    while (done < count) {
        const size_t n = static_cast<size_t>(std::min<uint64_t>(kBatch, count - done));
        in.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(n * recLen));
        const size_t gotN = static_cast<size_t>(in.gcount()) / recLen;
        for (size_t i = 0; i < gotN; ++i) {
            const unsigned char* p = buf.data() + i * recLen;
            const double x = rd<int32_t>(p) * sx + ox;
            const double y = rd<int32_t>(p + 4) * sy + oy;
            const double z = rd<int32_t>(p + 8) * sz + oz;
            const uint16_t in16 = rd<uint16_t>(p + 12);
            maxInt = std::max(maxInt, static_cast<double>(in16));
            uint8_t rgb[3] = {200, 200, 200};
            if (rgbOff >= 0) {
                uint16_t c[3] = {rd<uint16_t>(p + rgbOff), rd<uint16_t>(p + rgbOff + 2), rd<uint16_t>(p + rgbOff + 4)};
                for (int k = 0; k < 3; ++k) {
                    maxRgb = std::max(maxRgb, c[k]);
                    rgb[k] = static_cast<uint8_t>(c[k] >> 8);       // 16 Bit -> 8 Bit; bei 8-Bit-Daten spaeter korrigiert
                    rgb16.push_back(c[k]);
                }
            }
            if (!builder.add(x, y, z, rgbOff >= 0 ? rgb : nullptr, static_cast<float>(in16)))
                ++scan.skipped;
        }
        done += gotN;
        if (opt.progress) {
            opt.progress->report(static_cast<int>(100.0 * static_cast<double>(done) / static_cast<double>(count)));
            if (opt.progress->isCancelled()) {
                res.cancelled = true;
                return res;
            }
        }
        if (gotN < n)
            break;
    }
    builder.finish();
    if (rgbOff >= 0 && maxRgb <= 255 && !rgb16.empty()) {         // Farben waren 8 Bit in 16-Bit-Feldern
        size_t k = 0;
        for (auto& c : scan.chunks)
            for (size_t i = 0; i < c->rgb.size() && k < rgb16.size(); ++i, ++k)
                c->rgb[i] = static_cast<uint8_t>(rgb16[k]);
    }
    // LAS-Intensitaet ist 16 Bit: auf 0..1 normieren (Maximum der Datei nutzen, damit schwache Daten sichtbar bleiben)
    if (maxInt > 0.0) {
        const float f = static_cast<float>(1.0 / (maxInt <= 255.0 ? 255.0 : 65535.0));
        for (auto& c : scan.chunks)
            for (float& v : c->intensity)
                v = std::min(1.0f, v * f);
    }
    if (scan.pointCount == 0) {
        res.error = "Die LAS-Datei enthält keine lesbaren Punkte.";
        return res;
    }
    res.description = std::string("X Y Z, Intensität") + (rgbOff >= 0 ? ", RGB" : "") + " (Punktformat " + std::to_string(fmt) + ")";
    res.scans.push_back(std::move(scan));
    if (opt.progress) opt.progress->report(100);
    return res;
}

ReadResult readFile(const std::filesystem::path& file, const ReadOptions& opt)
{
    const std::string e = lowerExt(file);
    if (e == ".ptx")
        return readPtx(file, opt);
    if (e == ".las" || e == ".laz")
        return readLas(file, opt);
    ReadResult r;
    r.error = "Dateiendung wird nicht unterstützt: " + e;
    return r;
}

}  // namespace pc::ioptxlas
