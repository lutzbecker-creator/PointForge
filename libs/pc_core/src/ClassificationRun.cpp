#include <pc/core/ClassificationRun.h>
#include <algorithm>
#include <filesystem>
#include <fstream>

namespace fs = std::filesystem;

namespace pc::core {

namespace {

// Fortschritt ueber alle Scans eines Durchlaufs.
struct PassProgress {
    ProgressSink* sink = nullptr;
    int lo = 0, hi = 100;
    double total = 1, done = 0;
    int last = -1;
    void add(double n)
    {
        done += n;
        const int pct = lo + static_cast<int>(static_cast<double>(hi - lo) * std::min(1.0, done / total));
        if (sink && pct != last) {
            last = pct;
            sink->report(pct);
        }
    }
    bool cancelled() const { return sink && sink->isCancelled(); }
};

// Ruft fn(Block) fuer jeden Knoten mit Punkten, in Knotenreihenfolge. false bei Abbruch oder Lesefehler.
template <class Fn>
bool forEachNode(OctreeFile& f, PassProgress& pp, std::string* error, Fn&& fn)
{
    const auto& nodes = f.nodes();
    for (size_t i = 0; i < nodes.size(); ++i) {
        if (pp.cancelled()) {
            if (error) *error = "abgebrochen";
            return false;
        }
        if (nodes[i].pointCount == 0)
            continue;
        const auto c = f.readNode(static_cast<uint32_t>(i), /*cache=*/false);
        if (!c) {
            if (error) *error = "Knoten nicht lesbar";
            return false;
        }
        if (!fn(*c, i))
            return false;
        pp.add(static_cast<double>(nodes[i].pointCount));
    }
    return true;
}

// Punkte eines Blocks in Projektkoordinaten: origin (double) und xyz relativ dazu (float).
struct WorldBlock {
    double origin[3] = {0, 0, 0};
    std::vector<float> xyz;
    std::vector<uint8_t> rgb;
    const float* ptr = nullptr;
    const uint8_t* rgbPtr = nullptr;
    size_t n = 0;                       // Zahl der Punkte (ohne gerade geloeschte)
    std::vector<uint32_t> index;        // nur wenn Punkte weggelassen wurden: Index im Block je Punkt
};

// old: bisherige Klassenbytes des Blocks (leer = keine); als geloescht markierte Punkte nehmen nicht teil.
void toWorld(const PointCloudChunk& c, const std::array<double, 16>& m, bool identity, const std::vector<uint8_t>& old, WorldBlock& w)
{
    size_t n = c.pointCount();
    const bool hasRgb = c.rgb.size() == c.xyz.size();
    bool drop = false;
    for (uint8_t b : old)
        if (isRemoved(b)) {
            drop = true;
            break;
        }
    w.index.clear();
    w.rgbPtr = hasRgb ? c.rgb.data() : nullptr;
    w.n = n;
    if (drop) {
        std::vector<float> keepXyz;
        std::vector<uint8_t> keepRgb;
        keepXyz.reserve(c.xyz.size());
        for (size_t i = 0; i < n; ++i) {
            if (i < old.size() && isRemoved(old[i]))
                continue;
            w.index.push_back(static_cast<uint32_t>(i));
            keepXyz.insert(keepXyz.end(), {c.xyz[3 * i], c.xyz[3 * i + 1], c.xyz[3 * i + 2]});
            if (hasRgb)
                keepRgb.insert(keepRgb.end(), {c.rgb[3 * i], c.rgb[3 * i + 1], c.rgb[3 * i + 2]});
        }
        w.n = w.index.size();
        w.xyz = std::move(keepXyz);
        w.rgb = std::move(keepRgb);
        w.rgbPtr = hasRgb ? w.rgb.data() : nullptr;
        n = w.n;
        if (n == 0) {
            w.origin[0] = c.origin[0]; w.origin[1] = c.origin[1]; w.origin[2] = c.origin[2];
            w.ptr = w.xyz.data();
            return;
        }
        if (identity) {
            w.origin[0] = c.origin[0]; w.origin[1] = c.origin[1]; w.origin[2] = c.origin[2];
            w.ptr = w.xyz.data();
            return;
        }
        std::vector<float> src = std::move(w.xyz);
        w.xyz.clear();
        auto tr0 = [&](double x, double y, double z, double* o) {
            o[0] = m[0] * x + m[1] * y + m[2] * z + m[3];
            o[1] = m[4] * x + m[5] * y + m[6] * z + m[7];
            o[2] = m[8] * x + m[9] * y + m[10] * z + m[11];
        };
        double f0[3];
        tr0(c.origin[0] + src[0], c.origin[1] + src[1], c.origin[2] + src[2], f0);
        w.origin[0] = f0[0]; w.origin[1] = f0[1]; w.origin[2] = f0[2];
        w.xyz.resize(n * 3);
        for (size_t i = 0; i < n; ++i) {
            double o[3];
            tr0(c.origin[0] + src[3 * i], c.origin[1] + src[3 * i + 1], c.origin[2] + src[3 * i + 2], o);
            w.xyz[3 * i] = static_cast<float>(o[0] - f0[0]);
            w.xyz[3 * i + 1] = static_cast<float>(o[1] - f0[1]);
            w.xyz[3 * i + 2] = static_cast<float>(o[2] - f0[2]);
        }
        w.ptr = w.xyz.data();
        return;
    }
    if (identity) {
        w.origin[0] = c.origin[0]; w.origin[1] = c.origin[1]; w.origin[2] = c.origin[2];
        w.ptr = c.xyz.data();
        return;
    }
    auto tr = [&](double x, double y, double z, double* o) {
        o[0] = m[0] * x + m[1] * y + m[2] * z + m[3];
        o[1] = m[4] * x + m[5] * y + m[6] * z + m[7];
        o[2] = m[8] * x + m[9] * y + m[10] * z + m[11];
    };
    double first[3];
    tr(c.origin[0] + c.xyz[0], c.origin[1] + c.xyz[1], c.origin[2] + c.xyz[2], first);
    w.origin[0] = first[0]; w.origin[1] = first[1]; w.origin[2] = first[2];
    w.xyz.resize(n * 3);
    for (size_t i = 0; i < n; ++i) {
        double o[3];
        tr(c.origin[0] + c.xyz[3 * i], c.origin[1] + c.xyz[3 * i + 1], c.origin[2] + c.xyz[3 * i + 2], o);
        w.xyz[3 * i]     = static_cast<float>(o[0] - first[0]);
        w.xyz[3 * i + 1] = static_cast<float>(o[1] - first[1]);
        w.xyz[3 * i + 2] = static_cast<float>(o[2] - first[2]);
    }
    w.ptr = w.xyz.data();
}

bool isIdentity(const std::array<double, 16>& m)
{
    static const std::array<double, 16> id{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    return m == id;
}

}  // namespace

bool classifyOctrees(const std::vector<ClassifyInput>& inputs, const ClassifyParams& params, ProgressSink* progress,
                     std::vector<ClassifyStats>* stats, std::string* error)
{
    if (inputs.empty()) {
        if (error) *error = "Keine Scans.";
        return false;
    }
    Classifier cls(params);
    const bool sep = params.separate;
    double total = 0;
    for (const auto& in : inputs)
        total += static_cast<double>(std::max<int64_t>(1, in.reader->pointCount()));
    const int g1 = sep ? 25 : 50, f1 = sep ? 55 : 50;
    auto pass = [&](int lo, int hi, auto&& body) {
        PassProgress pp;
        pp.sink = progress; pp.lo = lo; pp.hi = hi; pp.total = total;
        for (const auto& in : inputs) {
            const bool ident = isIdentity(in.toWorld);
            WorldBlock w;
            if (!forEachNode(*in.reader, pp, error, [&](const PointCloudChunk& c, size_t nodeIdx) {
                    std::vector<uint8_t> old;
                    if (in.reader->hasClasses())
                        old = in.reader->readClasses(static_cast<uint32_t>(nodeIdx));
                    toWorld(c, in.toWorld, ident, old, w);
                    if (w.n > 0)
                        body(w, c);
                    return true;
                }))
                return false;
        }
        return true;
    };

    if (!pass(0, g1, [&](const WorldBlock& w, const PointCloudChunk&) { cls.addForGround(w.origin, w.ptr, w.n); }))
        return false;
    if (!cls.finishGround(error))
        return false;
    if (sep) {
        if (!pass(25, f1, [&](const WorldBlock& w, const PointCloudChunk&) {
                cls.addForFeatures(w.origin, w.ptr, w.rgbPtr, w.n);
            }))
            return false;
        if (!cls.finishFeatures(error))
            return false;
    }

    // Dritter Durchlauf: je Scan eine Klassendatei (zunaechst als .tmp; erst wenn alle fertig sind, werden sie uebernommen).
    std::vector<fs::path> tmps(inputs.size());
    std::vector<ClassifyStats> st(inputs.size());
    auto cleanup = [&] {
        std::error_code ec;
        for (const auto& t : tmps)
            if (!t.empty())
                fs::remove(t, ec);
    };
    PassProgress pp;
    pp.sink = progress; pp.lo = f1; pp.hi = 100; pp.total = total;
    for (size_t i = 0; i < inputs.size(); ++i) {
        const auto& in = inputs[i];
        tmps[i] = in.target->classPath();
        tmps[i] += ".tmp";
        std::ofstream out(tmps[i], std::ios::binary | std::ios::trunc);
        if (!out || !OctreeFile::writeClassHeader(out, static_cast<uint64_t>(in.reader->pointCount()))) {
            if (error) *error = "Klassendatei kann nicht angelegt werden: " + tmps[i].string();
            cleanup();
            return false;
        }
        const bool ident = isIdentity(in.toWorld);
        WorldBlock w;
        std::vector<uint8_t> labels, merged;
        const bool ok = forEachNode(*in.reader, pp, error, [&](const PointCloudChunk& c, size_t nodeIdx) {
            std::vector<uint8_t> old;
            if (in.reader->hasClasses())
                old = in.reader->readClasses(static_cast<uint32_t>(nodeIdx));
            toWorld(c, in.toWorld, ident, old, w);
            if (w.n > 0)
                cls.label(w.origin, w.ptr, w.n, labels, &st[i]);
            else
                labels.clear();
            // Bytes des Blocks: neue Klasse; geloeschte Punkte behalten ihre Markierung (Papierkorb: Bit 7 + neue Klasse nur bei
            // Papierkorb nicht noetig, die alte Klasse bleibt)
            std::vector<uint8_t>& res = merged;
            res.assign(c.pointCount(), 0);
            if (w.index.empty() && !old.empty() && w.n == c.pointCount()) {
                for (size_t k = 0; k < res.size(); ++k)
                    res[k] = labels[k];
            } else if (w.index.empty()) {
                for (size_t k = 0; k < res.size() && k < labels.size(); ++k)
                    res[k] = labels[k];
            } else {
                for (size_t k = 0; k < res.size(); ++k)
                    res[k] = k < old.size() ? old[k] : 0;          // geloeschte behalten ihr Byte
                for (size_t k = 0; k < w.index.size(); ++k)
                    res[w.index[k]] = labels[k];
            }
            out.write(reinterpret_cast<const char*>(res.data()), static_cast<std::streamsize>(res.size()));
            return static_cast<bool>(out);
        });
        if (!ok || !out) {
            if (ok && error) *error = "Klassendatei konnte nicht geschrieben werden (Datenträger voll?)";
            cleanup();
            return false;
        }
    }
    for (size_t i = 0; i < inputs.size(); ++i) {
        inputs[i].reader->releaseClasses();
        if (!inputs[i].target->replaceClasses(tmps[i], error)) {
            cleanup();
            return false;
        }
        tmps[i].clear();
    }
    if (progress)
        progress->report(100);
    if (stats)
        *stats = std::move(st);
    return true;
}

bool classifyOctree(OctreeFile& reader, OctreeFile& target, const ClassifyParams& params, ProgressSink* progress,
                    ClassifyStats* stats, std::string* error)
{
    ClassifyInput in;
    in.reader = &reader;
    in.target = &target;
    std::vector<ClassifyStats> st;
    if (!classifyOctrees({in}, params, progress, &st, error))
        return false;
    if (stats && !st.empty())
        *stats = st.front();
    return true;
}

bool distributeClasses(OctreeFile& file, const std::vector<std::shared_ptr<PointCloudChunk>>& chunks,
                       std::vector<std::vector<uint8_t>>& out)
{
    out.clear();
    if (!file.hasClasses())
        return false;
    out.resize(chunks.size());
    size_t ci = 0;
    size_t filled = 0;
    auto advance = [&] {
        while (ci < chunks.size() && filled >= chunks[ci]->pointCount()) {
            ++ci;
            filled = 0;
        }
    };
    for (auto& v : out)
        v.clear();
    for (size_t k = 0; k < chunks.size(); ++k)
        out[k].reserve(chunks[k]->pointCount());
    advance();
    for (size_t i = 0; i < file.nodes().size(); ++i) {
        if (file.nodes()[i].pointCount == 0)
            continue;
        const std::vector<uint8_t> cl = file.readClasses(static_cast<uint32_t>(i));
        if (cl.size() != file.nodes()[i].pointCount) {
            out.clear();
            return false;
        }
        for (uint8_t b : cl) {
            if (ci >= chunks.size()) {
                out.clear();
                return false;
            }
            out[ci].push_back(b);
            ++filled;
            advance();
        }
    }
    return ci >= chunks.size();
}

}  // namespace pc::core
