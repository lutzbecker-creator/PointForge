#include <pc/core/PointEdit.h>
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>

namespace fs = std::filesystem;

namespace pc::core {

SelVolume volumeFromBox(const ClipRegion& r)
{
    const auto& b = r.box;
    const double cx = 0.5 * (b[0] + b[1]), cy = 0.5 * (b[2] + b[3]);
    const double c = std::cos(r.yaw), s = std::sin(r.yaw);
    SelVolume v;
    // lokale Koordinaten: x' = cx + c*(x-cx) + s*(y-cy), y' = cy - s*(x-cx) + c*(y-cy)
    const double dx = cx - c * cx - s * cy;
    const double dy = cy + s * cx - c * cy;
    v.planes.push_back({c, s, 0, dx - b[0]});
    v.planes.push_back({-c, -s, 0, b[1] - dx});
    v.planes.push_back({-s, c, 0, dy - b[2]});
    v.planes.push_back({s, -c, 0, b[3] - dy});
    v.planes.push_back({0, 0, 1, -b[4]});
    v.planes.push_back({0, 0, -1, b[5]});
    return v;
}

SelVolume shiftedVolume(const SelVolume& v, const std::array<double, 3>& o)
{
    SelVolume out;
    out.planes.reserve(v.planes.size());
    for (const auto& p : v.planes)
        out.planes.push_back({p[0], p[1], p[2], p[3] - (p[0] * o[0] + p[1] * o[1] + p[2] * o[2])});
    return out;
}

namespace {

struct Xf {
    std::array<double, 16> m;
    void apply(double x, double y, double z, double* o) const
    {
        o[0] = m[0] * x + m[1] * y + m[2] * z + m[3];
        o[1] = m[4] * x + m[5] * y + m[6] * z + m[7];
        o[2] = m[8] * x + m[9] * y + m[10] * z + m[11];
    }
};

// false, wenn der Wuerfel des Knotens (8 Ecken in Weltkoordinaten) ausserhalb jedes Volumens liegt.
bool nodeMayIntersect(const OctreeNodeInfo& n, const double* origin, const Xf& xf, const std::vector<SelVolume>& vols)
{
    double wc[8][3];
    const double h = static_cast<double>(n.half) * 1.002 + 1e-3;
    int k = 0;
    for (int sx = -1; sx <= 1; sx += 2)
        for (int sy = -1; sy <= 1; sy += 2)
            for (int sz = -1; sz <= 1; sz += 2) {
                xf.apply(origin[0] + n.center[0] + sx * h, origin[1] + n.center[1] + sy * h, origin[2] + n.center[2] + sz * h, wc[k]);
                ++k;
            }
    for (const auto& v : vols) {
        bool outside = false;
        for (const auto& p : v.planes) {
            bool allOut = true;
            for (int i = 0; i < 8 && allOut; ++i)
                if (p[0] * wc[i][0] + p[1] * wc[i][1] + p[2] * wc[i][2] + p[3] >= 0.0)
                    allOut = false;
            if (allOut) {
                outside = true;
                break;
            }
        }
        if (!outside)
            return true;
    }
    return vols.empty();
}

}  // namespace

bool editOctrees(const std::vector<ClassifyInput>& inputs, const EditParams& params, ProgressSink* progress,
                 std::vector<EditStats>* stats, std::string* error)
{
    const bool needVolume = params.op == EditOp::Trash || params.op == EditOp::SetClass;
    if (needVolume && params.volumes.empty()) {
        if (error) *error = "Keine Auswahl.";
        return false;
    }
    std::vector<EditStats> st(inputs.size());
    std::vector<fs::path> tmps(inputs.size());
    auto cleanup = [&] {
        std::error_code ec;
        for (const auto& t : tmps)
            if (!t.empty())
                fs::remove(t, ec);
    };
    double total = 0;
    for (const auto& in : inputs)
        total += static_cast<double>(std::max<int64_t>(1, in.reader->pointCount()));
    double done = 0;
    int last = -1;
    auto report = [&](double n) {
        done += n;
        const int pct = static_cast<int>(95.0 * std::min(1.0, done / total));
        if (progress && pct != last) {
            last = pct;
            progress->report(pct);
        }
    };

    for (size_t i = 0; i < inputs.size(); ++i) {
        const auto& in = inputs[i];
        OctreeFile& rd = *in.reader;
        const bool trashOp = params.op == EditOp::Restore || params.op == EditOp::Purge;
        if (trashOp) {                     // Wiederherstellen/Endgueltig: nur wenn es etwas im Papierkorb gibt
            uint64_t tr = 0, pu = 0;
            rd.classByteCounts(tr, pu);
            if (tr == 0) {
                report(static_cast<double>(std::max<int64_t>(1, rd.pointCount())));
                continue;
            }
        }
        const bool hadClasses = rd.hasClasses();
        if (!needVolume && !hadClasses) {          // ohne Klassendatei gibt es nichts zu loeschen oder wiederherzustellen
            report(static_cast<double>(std::max<int64_t>(1, rd.pointCount())));
            continue;
        }
        tmps[i] = in.target->classPath();
        tmps[i] += ".tmp";
        std::ofstream out(tmps[i], std::ios::binary | std::ios::trunc);
        if (!out || !OctreeFile::writeClassHeader(out, static_cast<uint64_t>(rd.pointCount()))) {
            if (error) *error = "Klassendatei kann nicht angelegt werden: " + tmps[i].string();
            cleanup();
            return false;
        }
        const Xf xf{params.volumesAreLocal ? std::array<double, 16>{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1} : in.toWorld};
        const double origin[3] = {rd.origin()[0], rd.origin()[1], rd.origin()[2]};
        const auto& nodes = rd.nodes();
        std::vector<uint8_t> bytes;
        for (size_t nIdx = 0; nIdx < nodes.size(); ++nIdx) {
            if (progress && progress->isCancelled()) {
                if (error) *error = "abgebrochen";
                cleanup();
                return false;
            }
            const size_t cnt = nodes[nIdx].pointCount;
            if (cnt == 0)
                continue;
            bytes = hadClasses ? rd.readClasses(static_cast<uint32_t>(nIdx)) : std::vector<uint8_t>{};
            if (hadClasses && bytes.size() != cnt) {
                if (error) *error = "Klassendatei nicht lesbar";
                cleanup();
                return false;
            }
            if (!hadClasses)
                bytes.assign(cnt, 0);
            if (nodeMayIntersect(nodes[nIdx], origin, xf, params.volumes)) {
                const auto c = rd.readNode(static_cast<uint32_t>(nIdx), /*cache=*/false);
                if (!c || c->pointCount() != cnt) {
                    if (error) *error = "Knoten nicht lesbar";
                    cleanup();
                    return false;
                }
                for (size_t k = 0; k < cnt; ++k) {
                    bool sel = true;
                    if (!params.volumes.empty() || !params.exclude.empty()) {
                        double w[3];
                        xf.apply(c->origin[0] + c->xyz[3 * k], c->origin[1] + c->xyz[3 * k + 1], c->origin[2] + c->xyz[3 * k + 2], w);
                        sel = (params.volumes.empty() || inAnyVolume(params.volumes, w[0], w[1], w[2]))
                              && !inAnyVolume(params.exclude, w[0], w[1], w[2]);
                    }
                    if (!sel)
                        continue;
                    ++st[i].selected;
                    const uint8_t b = bytes[k];
                    uint8_t nb = b;
                    switch (params.op) {
                    case EditOp::Trash:    if (!isRemoved(b)) nb = static_cast<uint8_t>(b | kTrashFlag); break;
                    case EditOp::Restore:  if (isTrashed(b)) nb = classOfByte(b); break;
                    case EditOp::Purge:    if (isTrashed(b)) nb = kPurgedByte; break;
                    case EditOp::SetClass: if (!isRemoved(b)) nb = classOfByte(params.classId); break;
                    case EditOp::ClearClasses: if (!isRemoved(b)) nb = 0; break;
                    }
                    if (nb != b) {
                        bytes[k] = nb;
                        ++st[i].changed;
                    }
                }
            }
            out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
            report(static_cast<double>(cnt));
        }
        if (!out) {
            if (error) *error = "Klassendatei konnte nicht geschrieben werden (Datenträger voll?)";
            cleanup();
            return false;
        }
    }
    // Erst jetzt uebernehmen: bei einem Fehler oben bleibt alles unveraendert.
    for (size_t i = 0; i < inputs.size(); ++i) {
        if (tmps[i].empty())
            continue;
        if (st[i].changed == 0) {
            std::error_code ec;
            fs::remove(tmps[i], ec);
            tmps[i].clear();
            continue;
        }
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

namespace {
// Teilbereich des Fortschritts
struct SubSink : ProgressSink {
    ProgressSink* base; int lo, hi;
    SubSink(ProgressSink* b, int l, int h) : base(b), lo(l), hi(h) {}
    void report(int percent) override { if (base) base->report(lo + (hi - lo) * percent / 100); }
    bool isCancelled() const override { return base && base->isCancelled(); }
};
}  // namespace

std::shared_ptr<OctreeFile> compactOctree(OctreeFile& reader, const fs::path& outFile, const OctreeParams& params,
                                          ProgressSink* progress, uint64_t* removed, std::string* error)
{
    const bool hasCls = reader.hasClasses();
    auto chunk = std::make_shared<PointCloudChunk>();
    chunk->origin = reader.origin();
    const auto& nodes = reader.nodes();
    const size_t total = static_cast<size_t>(std::max<int64_t>(0, reader.pointCount()));
    chunk->xyz.reserve(total * 3);
    uint64_t gone = 0;
    size_t done = 0;
    int last = -1;
    for (size_t n = 0; n < nodes.size(); ++n) {
        if (progress && progress->isCancelled()) {
            if (error) *error = "abgebrochen";
            return nullptr;
        }
        const size_t cnt = nodes[n].pointCount;
        if (cnt == 0)
            continue;
        const auto c = reader.readNode(static_cast<uint32_t>(n), /*cache=*/false);
        if (!c || c->pointCount() != cnt) {
            if (error) *error = "Knoten nicht lesbar";
            return nullptr;
        }
        std::vector<uint8_t> cl;
        if (hasCls) {
            cl = reader.readClasses(static_cast<uint32_t>(n));
            if (cl.size() != cnt) {
                if (error) *error = "Klassendatei nicht lesbar";
                return nullptr;
            }
        }
        const bool rgb = c->rgb.size() == c->xyz.size();
        const bool inten = c->intensity.size() == cnt;
        const bool st = c->stationIdx.size() == cnt;
        for (size_t k = 0; k < cnt; ++k) {
            if (hasCls && isRemoved(cl[k])) {
                ++gone;
                continue;
            }
            chunk->xyz.insert(chunk->xyz.end(), {c->xyz[3 * k], c->xyz[3 * k + 1], c->xyz[3 * k + 2]});
            if (rgb)
                chunk->rgb.insert(chunk->rgb.end(), {c->rgb[3 * k], c->rgb[3 * k + 1], c->rgb[3 * k + 2]});
            if (inten)
                chunk->intensity.push_back(c->intensity[k]);
            chunk->stationIdx.push_back(st ? c->stationIdx[k] : 0u);
            if (hasCls)
                chunk->classId.push_back(cl[k]);
        }
        done += cnt;
        const int pct = total ? static_cast<int>(40.0 * static_cast<double>(done) / static_cast<double>(total)) : 40;
        if (progress && pct != last) {
            last = pct;
            progress->report(pct);
        }
    }
    if (removed)
        *removed = gone;
    if (chunk->pointCount() == 0) {
        if (error) *error = "Es bleiben keine Punkte übrig.";
        return nullptr;
    }
    std::vector<std::shared_ptr<PointCloudChunk>> chunks{chunk};
    chunk.reset();
    SubSink sub(progress, 40, 100);
    if (!buildOctree(chunks, outFile, params, &sub, error))
        return nullptr;
    return OctreeFile::open(outFile, error, /*temporary=*/true);
}

namespace {
// Schluessel einer Punktposition (Weltkoordinaten relativ zum Octree-Ursprung, auf 0,1 mm gerundet)
uint64_t posKey(double x, double y, double z)
{
    const auto q = [](double v) { return static_cast<uint64_t>(static_cast<int64_t>(std::llround(v * 1e4))); };
    uint64_t h = q(x) * 0x9E3779B97F4A7C15ull;
    h ^= (h >> 29);
    h += q(y) * 0xC2B2AE3D27D4EB4Full;
    h ^= (h >> 31);
    h += q(z) * 0x165667B19E3779F9ull;
    h ^= (h >> 32);
    return h;
}
}  // namespace

std::shared_ptr<OctreeFile> mergeMissingPoints(OctreeFile& reader, const std::vector<std::shared_ptr<PointCloudChunk>>& original,
                                               const fs::path& outFile, const OctreeParams& params, ProgressSink* progress,
                                               uint64_t* added, std::string* error)
{
    if (added)
        *added = 0;
    const bool hasCls = reader.hasClasses();
    const auto& nodes = reader.nodes();
    const base::Vec3d ro = reader.origin();
    auto chunk = std::make_shared<PointCloudChunk>();
    chunk->origin = ro;
    const size_t total = static_cast<size_t>(std::max<int64_t>(0, reader.pointCount()));
    chunk->xyz.reserve(total * 3);
    std::vector<uint64_t> keys;
    keys.reserve(total);
    size_t done = 0;
    int last = -1;
    // 1. alle vorhandenen Punkte uebernehmen und ihre Positionen merken
    for (size_t n = 0; n < nodes.size(); ++n) {
        if (progress && progress->isCancelled()) {
            if (error) *error = "abgebrochen";
            return nullptr;
        }
        const size_t cnt = nodes[n].pointCount;
        if (cnt == 0)
            continue;
        const auto c = reader.readNode(static_cast<uint32_t>(n), /*cache=*/false);
        if (!c || c->pointCount() != cnt) {
            if (error) *error = "Knoten nicht lesbar";
            return nullptr;
        }
        std::vector<uint8_t> cl;
        if (hasCls) {
            cl = reader.readClasses(static_cast<uint32_t>(n));
            if (cl.size() != cnt) {
                if (error) *error = "Klassendatei nicht lesbar";
                return nullptr;
            }
        }
        const bool rgb = c->rgb.size() == c->xyz.size();
        const bool inten = c->intensity.size() == cnt;
        const bool st = c->stationIdx.size() == cnt;
        const double dx = c->origin[0] - ro[0], dy = c->origin[1] - ro[1], dz = c->origin[2] - ro[2];
        for (size_t k = 0; k < cnt; ++k) {
            const float x = c->xyz[3 * k], y = c->xyz[3 * k + 1], z = c->xyz[3 * k + 2];
            chunk->xyz.insert(chunk->xyz.end(), {x, y, z});
            keys.push_back(posKey(dx + x, dy + y, dz + z));
            if (rgb)
                chunk->rgb.insert(chunk->rgb.end(), {c->rgb[3 * k], c->rgb[3 * k + 1], c->rgb[3 * k + 2]});
            if (inten)
                chunk->intensity.push_back(c->intensity[k]);
            chunk->stationIdx.push_back(st ? c->stationIdx[k] : 0u);
            if (hasCls)
                chunk->classId.push_back(cl[k]);
        }
        done += cnt;
        const int pct = total ? static_cast<int>(30.0 * static_cast<double>(done) / static_cast<double>(total)) : 30;
        if (progress && pct != last) {
            last = pct;
            progress->report(pct);
        }
    }
    std::sort(keys.begin(), keys.end());
    std::vector<uint8_t> used(keys.size(), 0);
    // 2. Originalpunkte ohne Gegenstueck ergaenzen (doppelte Positionen werden einzeln gezaehlt)
    uint64_t extra = 0;
    const bool rgbOut = !chunk->rgb.empty();
    const bool intenOut = !chunk->intensity.empty();
    for (const auto& oc : original) {
        if (!oc)
            continue;
        if (progress && progress->isCancelled()) {
            if (error) *error = "abgebrochen";
            return nullptr;
        }
        const size_t cnt = oc->pointCount();
        const double dx = oc->origin[0] - ro[0], dy = oc->origin[1] - ro[1], dz = oc->origin[2] - ro[2];
        const bool rgb = oc->rgb.size() == oc->xyz.size();
        const bool inten = oc->intensity.size() == cnt;
        const bool st = oc->stationIdx.size() == cnt;
        for (size_t k = 0; k < cnt; ++k) {
            const double x = dx + oc->xyz[3 * k], y = dy + oc->xyz[3 * k + 1], z = dz + oc->xyz[3 * k + 2];
            const uint64_t key = posKey(x, y, z);
            auto it = std::lower_bound(keys.begin(), keys.end(), key);
            bool found = false;
            for (; it != keys.end() && *it == key; ++it) {
                const size_t idx = static_cast<size_t>(it - keys.begin());
                if (!used[idx]) {
                    used[idx] = 1;
                    found = true;
                    break;
                }
            }
            if (found)
                continue;
            chunk->xyz.insert(chunk->xyz.end(), {static_cast<float>(x), static_cast<float>(y), static_cast<float>(z)});
            if (rgbOut) {
                if (rgb) chunk->rgb.insert(chunk->rgb.end(), {oc->rgb[3 * k], oc->rgb[3 * k + 1], oc->rgb[3 * k + 2]});
                else chunk->rgb.insert(chunk->rgb.end(), {200, 200, 200});
            }
            if (intenOut)
                chunk->intensity.push_back(inten ? oc->intensity[k] : 0.0f);
            chunk->stationIdx.push_back(st ? oc->stationIdx[k] : 0u);
            if (hasCls)
                chunk->classId.push_back(0);
            ++extra;
        }
    }
    if (progress)
        progress->report(35);
    if (added)
        *added = extra;
    if (extra == 0)
        return nullptr;          // nichts fehlt
    keys.clear();
    keys.shrink_to_fit();
    std::vector<std::shared_ptr<PointCloudChunk>> chunks{chunk};
    chunk.reset();
    SubSink sub(progress, 35, 100);
    if (!buildOctree(chunks, outFile, params, &sub, error))
        return nullptr;
    return OctreeFile::open(outFile, error, /*temporary=*/true);
}

}  // namespace pc::core
