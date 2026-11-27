// PLY-Importer: ascii, binary_little_endian und binary_big_endian.
// Gelesen werden die Punkte des Elements "vertex": x y z, optional red green blue und intensity.
// Flaechen (face) und andere Elemente werden uebersprungen. Listen im Element "vertex" sind nicht erlaubt.
#include "ChunkBuilder.h"
#include <algorithm>
#include <bit>
#include <cctype>
#include <charconv>
#include <cstring>
#include <fstream>
#include <string_view>

namespace pc::iotext {

namespace {

enum class T { I8, U8, I16, U16, I32, U32, F32, F64, Bad };

struct Prop {
    std::string name;
    T           type = T::Bad;
    bool        isList = false;
    int         size = 0;
};

struct Element {
    std::string       name;
    int64_t           count = 0;
    std::vector<Prop> props;
    bool hasList() const
    {
        return std::any_of(props.begin(), props.end(), [](const Prop& p) { return p.isList; });
    }
    size_t recordSize() const
    {
        size_t s = 0;
        for (const Prop& p : props) s += static_cast<size_t>(p.size);
        return s;
    }
};

T parseType(const std::string& s)
{
    if (s == "char" || s == "int8") return T::I8;
    if (s == "uchar" || s == "uint8") return T::U8;
    if (s == "short" || s == "int16") return T::I16;
    if (s == "ushort" || s == "uint16") return T::U16;
    if (s == "int" || s == "int32") return T::I32;
    if (s == "uint" || s == "uint32") return T::U32;
    if (s == "float" || s == "float32") return T::F32;
    if (s == "double" || s == "float64") return T::F64;
    return T::Bad;
}

int sizeOf(T t)
{
    switch (t) {
    case T::I8: case T::U8: return 1;
    case T::I16: case T::U16: return 2;
    case T::I32: case T::U32: case T::F32: return 4;
    case T::F64: return 8;
    default: return 0;
    }
}

template <class V>
V loadRaw(const char* p, bool swap)
{
    unsigned char b[sizeof(V)];
    std::memcpy(b, p, sizeof(V));
    if (swap) std::reverse(b, b + sizeof(V));
    V v;
    std::memcpy(&v, b, sizeof(V));
    return v;
}

double readValue(const char* p, T t, bool swap)
{
    switch (t) {
    case T::I8:  return static_cast<double>(loadRaw<int8_t>(p, false));
    case T::U8:  return static_cast<double>(loadRaw<uint8_t>(p, false));
    case T::I16: return static_cast<double>(loadRaw<int16_t>(p, swap));
    case T::U16: return static_cast<double>(loadRaw<uint16_t>(p, swap));
    case T::I32: return static_cast<double>(loadRaw<int32_t>(p, swap));
    case T::U32: return static_cast<double>(loadRaw<uint32_t>(p, swap));
    case T::F32: return static_cast<double>(loadRaw<float>(p, swap));
    case T::F64: return loadRaw<double>(p, swap);
    default:     return 0.0;
    }
}

// Farbwert nach 0..255: 16 Bit wird herunterskaliert, Gleitkomma gilt als 0..1.
double colorValue(double v, T t)
{
    switch (t) {
    case T::U16: return v / 257.0;
    case T::F32: case T::F64: return v * 255.0;
    default: return v;
    }
}

std::vector<std::string> words(const std::string& line)
{
    std::vector<std::string> w;
    size_t i = 0;
    while (i < line.size()) {
        while (i < line.size() && std::isspace(static_cast<unsigned char>(line[i]))) ++i;
        if (i >= line.size()) break;
        size_t j = i;
        while (j < line.size() && !std::isspace(static_cast<unsigned char>(line[j]))) ++j;
        w.push_back(line.substr(i, j - i));
        i = j;
    }
    return w;
}

std::string lowerStr(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

bool toDouble(std::string_view t, double& out)
{
    if (t.empty()) return false;
    if (t.front() == '+') t.remove_prefix(1);
    const auto r = std::from_chars(t.data(), t.data() + t.size(), out);
    return r.ec == std::errc() && r.ptr == t.data() + t.size();
}

struct Mapping {
    int x = -1, y = -1, z = -1, r = -1, g = -1, b = -1, intensity = -1;
};

Mapping mapProps(const std::vector<Prop>& props)
{
    Mapping m;
    for (int i = 0; i < static_cast<int>(props.size()); ++i) {
        const std::string n = lowerStr(props[static_cast<size_t>(i)].name);
        if (n == "x") m.x = i;
        else if (n == "y") m.y = i;
        else if (n == "z") m.z = i;
        else if (n == "red" || n == "r" || n == "diffuse_red") m.r = i;
        else if (n == "green" || n == "g" || n == "diffuse_green") m.g = i;
        else if (n == "blue" || n == "b" || n == "diffuse_blue") m.b = i;
        else if (n == "intensity" || n == "scalar_intensity" || n == "reflectance") m.intensity = i;
    }
    if (m.r < 0 || m.g < 0 || m.b < 0) m.r = m.g = m.b = -1;
    return m;
}

}  // namespace

ImportResult importPly(const std::filesystem::path& file, const ImportOptions& opt)
{
    ImportResult res;
    res.format = "PLY";

    std::ifstream in(file, std::ios::binary);
    if (!in) {
        res.error = "Datei kann nicht geöffnet werden.";
        return res;
    }

    // ---- Kopf ---------------------------------------------------------------------
    std::string line;
    auto readLine = [&]() -> bool {
        if (!std::getline(in, line)) return false;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        return true;
    };
    if (!readLine() || line != "ply") {
        res.error = "Keine gültige PLY-Datei (Kennung 'ply' fehlt).";
        return res;
    }
    enum class Fmt { Ascii, BinLE, BinBE, Unknown } fmt = Fmt::Unknown;
    std::vector<Element> elements;
    bool headerEnded = false;
    for (int i = 0; i < 2000 && readLine(); ++i) {
        const auto w = words(line);
        if (w.empty()) continue;
        if (w[0] == "end_header") { headerEnded = true; break; }
        if (w[0] == "format" && w.size() >= 2) {
            fmt = w[1] == "ascii" ? Fmt::Ascii
                : w[1] == "binary_little_endian" ? Fmt::BinLE
                : w[1] == "binary_big_endian" ? Fmt::BinBE : Fmt::Unknown;
        } else if (w[0] == "element" && w.size() >= 3) {
            Element e;
            e.name = w[1];
            try { e.count = std::stoll(w[2]); } catch (...) { e.count = -1; }
            if (e.count < 0) { res.error = "Ungültige Elementanzahl im PLY-Kopf."; return res; }
            elements.push_back(std::move(e));
        } else if (w[0] == "property" && !elements.empty()) {
            Prop p;
            if (w.size() >= 5 && w[1] == "list") {
                p.isList = true;
                p.name = w[4];
            } else if (w.size() >= 3) {
                p.type = parseType(w[1]);
                p.size = sizeOf(p.type);
                p.name = w[2];
                if (p.type == T::Bad) {
                    res.error = "Unbekannter PLY-Datentyp: " + w[1];
                    return res;
                }
            } else {
                continue;
            }
            elements.back().props.push_back(std::move(p));
        }
    }
    if (!headerEnded) { res.error = "PLY-Kopf ist unvollständig (end_header fehlt)."; return res; }
    if (fmt == Fmt::Unknown) { res.error = "Unbekanntes PLY-Format."; return res; }

    size_t vIdx = elements.size();
    for (size_t i = 0; i < elements.size(); ++i)
        if (elements[i].name == "vertex") { vIdx = i; break; }
    if (vIdx == elements.size()) { res.error = "Die PLY-Datei enthält keine Punkte (Element 'vertex')."; return res; }
    const Element& vertex = elements[vIdx];
    if (vertex.hasList()) { res.error = "Listen im Element 'vertex' werden nicht unterstützt."; return res; }
    const Mapping m = mapProps(vertex.props);
    if (m.x < 0 || m.y < 0 || m.z < 0) { res.error = "Die Eigenschaften x, y und z fehlen im Element 'vertex'."; return res; }

    res.description = "X Y Z";
    if (m.intensity >= 0) res.description += ", Intensität";
    if (m.r >= 0) res.description += ", RGB";
    for (const Element& e : elements)
        if (e.name == "face" && e.count > 0) res.description += " (Flächen werden ignoriert)";

    // ---- Elemente vor "vertex" ueberspringen ----------------------------------------
    for (size_t i = 0; i < vIdx; ++i) {
        const Element& e = elements[i];
        if (fmt == Fmt::Ascii) {
            for (int64_t k = 0; k < e.count; ++k)
                if (!readLine()) { res.error = "PLY-Datei ist vorzeitig zu Ende."; return res; }
        } else {
            if (e.hasList()) { res.error = "Elemente mit Listen vor 'vertex' werden nicht unterstützt."; return res; }
            in.seekg(static_cast<std::streamoff>(e.recordSize()) * e.count, std::ios::cur);
        }
    }

    ChunkBuilder builder(res, opt, m.r >= 0, m.intensity >= 0);
    const int64_t total = vertex.count;
    auto report = [&](int64_t done) -> bool {          // false = abgebrochen
        if (!opt.progress) return true;
        opt.progress->report(total ? static_cast<int>(100 * done / total) : 100);
        return !opt.progress->isCancelled();
    };

    if (fmt == Fmt::Ascii) {
        const size_t nProps = vertex.props.size();
        for (int64_t i = 0; i < total; ++i) {
            if ((i & 0xFFFF) == 0 && !report(i)) { res.cancelled = true; return res; }
            if (!readLine()) { res.skippedLines += total - i; break; }
            const auto w = words(line);
            if (w.size() < nProps) { ++res.skippedLines; continue; }
            double x, y, z;
            if (!toDouble(w[static_cast<size_t>(m.x)], x) || !toDouble(w[static_cast<size_t>(m.y)], y)
                || !toDouble(w[static_cast<size_t>(m.z)], z)) {
                ++res.skippedLines;
                continue;
            }
            float intensity = 0.f;
            if (m.intensity >= 0) {
                double v = 0.0;
                if (toDouble(w[static_cast<size_t>(m.intensity)], v)) intensity = static_cast<float>(v);
            }
            uint8_t rgb[3] = {200, 200, 200};
            const uint8_t* rgbPtr = nullptr;
            if (m.r >= 0) {
                double r, g, b;
                if (toDouble(w[static_cast<size_t>(m.r)], r) && toDouble(w[static_cast<size_t>(m.g)], g)
                    && toDouble(w[static_cast<size_t>(m.b)], b)) {
                    rgb[0] = clampToByte(colorValue(r, vertex.props[static_cast<size_t>(m.r)].type));
                    rgb[1] = clampToByte(colorValue(g, vertex.props[static_cast<size_t>(m.g)].type));
                    rgb[2] = clampToByte(colorValue(b, vertex.props[static_cast<size_t>(m.b)].type));
                    rgbPtr = rgb;
                }
            }
            if (!builder.add(x, y, z, rgbPtr, intensity)) ++res.skippedLines;
        }
    } else {
        const bool fileLittle = fmt == Fmt::BinLE;
        const bool swap = fileLittle != (std::endian::native == std::endian::little);
        const size_t recSize = vertex.recordSize();
        std::vector<size_t> offset(vertex.props.size());
        size_t off = 0;
        for (size_t i = 0; i < vertex.props.size(); ++i) {
            offset[i] = off;
            off += static_cast<size_t>(vertex.props[i].size);
        }
        const size_t perBlock = std::max<size_t>(1, (size_t{1} << 20) / recSize);
        std::vector<char> buf(perBlock * recSize);
        auto prop = [&](const char* rec, int idx) {
            const Prop& p = vertex.props[static_cast<size_t>(idx)];
            return readValue(rec + offset[static_cast<size_t>(idx)], p.type, swap);
        };
        int64_t done = 0;
        while (done < total) {
            if (!report(done)) { res.cancelled = true; return res; }
            const size_t want = static_cast<size_t>(std::min<int64_t>(total - done, static_cast<int64_t>(perBlock)));
            in.read(buf.data(), static_cast<std::streamsize>(want * recSize));
            const size_t got = static_cast<size_t>(in.gcount()) / recSize;
            for (size_t k = 0; k < got; ++k) {
                const char* rec = buf.data() + k * recSize;
                float intensity = m.intensity >= 0 ? static_cast<float>(prop(rec, m.intensity)) : 0.f;
                uint8_t rgb[3];
                const uint8_t* rgbPtr = nullptr;
                if (m.r >= 0) {
                    rgb[0] = clampToByte(colorValue(prop(rec, m.r), vertex.props[static_cast<size_t>(m.r)].type));
                    rgb[1] = clampToByte(colorValue(prop(rec, m.g), vertex.props[static_cast<size_t>(m.g)].type));
                    rgb[2] = clampToByte(colorValue(prop(rec, m.b), vertex.props[static_cast<size_t>(m.b)].type));
                    rgbPtr = rgb;
                }
                if (!builder.add(prop(rec, m.x), prop(rec, m.y), prop(rec, m.z), rgbPtr, intensity))
                    ++res.skippedLines;
            }
            done += static_cast<int64_t>(got);
            if (got < want) {                        // Datei kuerzer als im Kopf angegeben
                res.skippedLines += total - done;
                break;
            }
        }
    }

    builder.finish();
    if (res.pointCount == 0)
        res.error = "Die Datei enthält keine lesbaren Punkte.";
    else
        report(total);
    return res;
}

}  // namespace pc::iotext
