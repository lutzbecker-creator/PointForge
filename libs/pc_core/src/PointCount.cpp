#include <pc/core/PointCount.h>
#include <pc/core/DataManager.h>
#include <pc/core/TransformationManager.h>
#include <algorithm>
#include <cmath>

namespace pc::core {

std::vector<CountSource> makeCountSources(const DataManager& data, const TransformationManager& transforms)
{
    std::vector<CountSource> v;
    for (const auto& ds : data.datasets()) {
        CountSource s;
        s.T = transforms.get(ds.datasetId);
        s.chunks = ds.chunks;
        s.octree = ds.lodOctree();
        if (s.octree && !s.chunks.empty())
            s.octree.reset();                                     // Speicherkopie zaehlt, nicht doppelt
        if (!s.octree && s.chunks.empty() && ds.octree)
            s.octree = ds.octree;                                 // Octree ohne Speicherkopie
        v.push_back(std::move(s));
    }
    return v;
}

namespace {

struct BoxFrame {
    double cx, cy, hx, hy, z0, z1, c, s;     // c, s: Drehung um -yaw (Welt -> Quadersystem)
    // Welt -> Quadersystem
    void toLocal(double x, double y, double& lx, double& ly) const
    {
        const double dx = x - cx, dy = y - cy;
        lx = c * dx + s * dy;
        ly = -s * dx + c * dy;
    }
    bool contains(double x, double y, double z) const
    {
        if (z < z0 || z > z1)
            return false;
        double lx, ly;
        toLocal(x, y, lx, ly);
        return std::abs(lx) <= hx && std::abs(ly) <= hy;
    }
};

inline void apply(const base::Matrix4d& T, double x, double y, double z, double& ox, double& oy, double& oz)
{
    ox = T(0, 0) * x + T(0, 1) * y + T(0, 2) * z + T(0, 3);
    oy = T(1, 0) * x + T(1, 1) * y + T(1, 2) * z + T(1, 3);
    oz = T(2, 0) * x + T(2, 1) * y + T(2, 2) * z + T(2, 3);
}

int64_t subtreeCount(const OctreeFile& f, int32_t node)
{
    int64_t n = 0;
    std::vector<int32_t> stack{node};
    while (!stack.empty()) {
        const OctreeNodeInfo& info = f.nodes()[static_cast<size_t>(stack.back())];
        stack.pop_back();
        n += info.pointCount;
        for (const int32_t c : info.children)
            if (c >= 0)
                stack.push_back(c);
    }
    return n;
}

}  // namespace

int64_t countPointsInBox(const std::vector<CountSource>& sources, const std::array<double, 6>& box, double yaw, const std::atomic<bool>* cancel)
{
    BoxFrame bf{0.5 * (box[0] + box[1]), 0.5 * (box[2] + box[3]), 0.5 * (box[1] - box[0]), 0.5 * (box[3] - box[2]), box[4], box[5],
                std::cos(yaw), std::sin(yaw)};
    int64_t total = 0;
    for (const CountSource& src : sources) {
        // Punkte im Speicher
        for (const auto& chunk : src.chunks) {
            if (!chunk)
                continue;
            if (cancel && cancel->load())
                return -1;
            const size_t n = chunk->pointCount();
            for (size_t i = 0; i < n; ++i) {
                double x, y, z;
                apply(src.T, chunk->origin[0] + chunk->xyz[3 * i], chunk->origin[1] + chunk->xyz[3 * i + 1],
                      chunk->origin[2] + chunk->xyz[3 * i + 2], x, y, z);
                if (bf.contains(x, y, z))
                    ++total;
            }
        }
        // Octree auf der Platte
        if (!src.octree || src.octree->nodes().empty())
            continue;
        OctreeFile& f = *src.octree;
        const auto& nodes = f.nodes();
        const base::Vec3d o = f.origin();
        std::vector<int32_t> stack{0};
        while (!stack.empty()) {
            if (cancel && cancel->load())
                return -1;
            const int32_t id = stack.back();
            stack.pop_back();
            const OctreeNodeInfo& info = nodes[static_cast<size_t>(id)];
            // Ecken des Wuerfels im Quadersystem
            bool allIn = true;
            double minX = 1e300, maxX = -1e300, minY = 1e300, maxY = -1e300, minZ = 1e300, maxZ = -1e300;
            for (int k = 0; k < 8; ++k) {
                const double px = o[0] + info.center[0] + ((k & 1) ? info.half : -info.half);
                const double py = o[1] + info.center[1] + ((k & 2) ? info.half : -info.half);
                const double pz = o[2] + info.center[2] + ((k & 4) ? info.half : -info.half);
                double x, y, z;
                apply(src.T, px, py, pz, x, y, z);
                double lx, ly;
                bf.toLocal(x, y, lx, ly);
                minX = std::min(minX, lx); maxX = std::max(maxX, lx);
                minY = std::min(minY, ly); maxY = std::max(maxY, ly);
                minZ = std::min(minZ, z);  maxZ = std::max(maxZ, z);
                if (std::abs(lx) > bf.hx || std::abs(ly) > bf.hy || z < bf.z0 || z > bf.z1)
                    allIn = false;
            }
            if (maxX < -bf.hx || minX > bf.hx || maxY < -bf.hy || minY > bf.hy || maxZ < bf.z0 || minZ > bf.z1)
                continue;                                         // ganz ausserhalb
            if (allIn) {                                          // ganz innen: alle Punkte des Teilbaums
                total += subtreeCount(f, id);
                continue;
            }
            if (info.pointCount > 0) {                            // am Rand: Punkte dieses Knotens einzeln pruefen
                const auto chunk = f.readNode(static_cast<uint32_t>(id), false);
                if (chunk) {
                    const size_t n = chunk->pointCount();
                    for (size_t i = 0; i < n; ++i) {
                        double x, y, z;
                        apply(src.T, chunk->origin[0] + chunk->xyz[3 * i], chunk->origin[1] + chunk->xyz[3 * i + 1],
                              chunk->origin[2] + chunk->xyz[3 * i + 2], x, y, z);
                        if (bf.contains(x, y, z))
                            ++total;
                    }
                }
            }
            for (const int32_t c : info.children)
                if (c >= 0)
                    stack.push_back(c);
        }
    }
    return total;
}

}  // namespace pc::core
