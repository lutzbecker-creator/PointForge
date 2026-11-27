#include <pc/core/Residency.h>
#include <algorithm>

#if defined(_WIN32)
  #ifndef NOMINMAX
    #define NOMINMAX
  #endif
  #include <windows.h>
#elif defined(__linux__)
  #include <cstdio>
#endif

namespace pc::core {

uint64_t systemMemoryBytes()
{
#if defined(_WIN32)
    MEMORYSTATUSEX st{};
    st.dwLength = sizeof(st);
    if (GlobalMemoryStatusEx(&st))
        return static_cast<uint64_t>(st.ullTotalPhys);
    return 0;
#elif defined(__linux__)
    if (FILE* f = std::fopen("/proc/meminfo", "r")) {
        char line[256];
        unsigned long long kb = 0;
        while (std::fgets(line, sizeof(line), f)) {
            if (std::sscanf(line, "MemTotal: %llu kB", &kb) == 1)
                break;
        }
        std::fclose(f);
        return static_cast<uint64_t>(kb) * 1024ull;
    }
    return 0;
#else
    return 0;
#endif
}

uint64_t residentBytes(const ResidencyItem& it)
{
    const uint64_t perPoint = 12 + (it.hasRgb ? 3 : 0) + (it.hasIntensity ? 4 : 0) + 4;
    return static_cast<uint64_t>(std::max<int64_t>(0, it.points)) * perPoint;
}

uint64_t memoryBudgetBytes(double budgetGB)
{
    const uint64_t sys = systemMemoryBytes();
    if (budgetGB > 0) {
        const uint64_t want = static_cast<uint64_t>(budgetGB * 1024.0 * 1024.0 * 1024.0);
        return sys > 0 ? std::min<uint64_t>(want, sys / 10 * 9) : want;
    }
    return sys > 0 ? sys / 100 * 55 : 4ull * 1024 * 1024 * 1024;     // unbekannt: vorsichtige 4 GB
}

std::vector<bool> planResidency(const std::vector<ResidencyItem>& items, ResidencyMode mode, uint64_t budgetBytes,
                                uint64_t systemBytes)
{
    std::vector<bool> plan(items.size(), false);
    uint64_t limit = budgetBytes;
    if (mode == ResidencyMode::Memory)
        limit = systemBytes > 0 ? systemBytes / 10 * 9 : ~0ull;
    // Datensaetze ohne Octree liegen schon im Speicher.
    uint64_t used = 0;
    for (size_t i = 0; i < items.size(); ++i)
        if (!items[i].hasOctree) {
            plan[i] = true;
            used += residentBytes(items[i]);
        }
    if (mode == ResidencyMode::Octree)
        return plan;
    for (size_t i = 0; i < items.size(); ++i) {
        if (!items[i].hasOctree)
            continue;
        const uint64_t need = residentBytes(items[i]);
        if (used + need <= limit) {
            plan[i] = true;
            used += need;
        }
    }
    return plan;
}

bool readAllNodes(OctreeFile& file, std::vector<std::shared_ptr<PointCloudChunk>>& out, ProgressSink* progress,
                  std::string* error, size_t blockPoints)
{
    const auto& nodes = file.nodes();
    const bool rgb = file.hasRgb(), inten = file.hasIntensity(), classes = file.hasClasses();
    std::shared_ptr<PointCloudChunk> cur;
    auto flush = [&] {
        if (cur && cur->pointCount() > 0)
            out.push_back(std::move(cur));
        cur.reset();
    };
    for (size_t i = 0; i < nodes.size(); ++i) {
        if (progress && progress->isCancelled()) {
            if (error) *error = "abgebrochen";
            return false;
        }
        if (nodes[i].pointCount == 0)
            continue;
        const auto src = file.readNode(static_cast<uint32_t>(i), /*cache=*/false);
        if (!src) {
            if (error) *error = "Knoten nicht lesbar";
            return false;
        }
        if (!cur) {
            cur = std::make_shared<PointCloudChunk>();
            cur->origin = src->origin;
            cur->xyz.reserve(blockPoints * 3 + src->xyz.size());
            if (rgb)   cur->rgb.reserve(blockPoints * 3 + src->rgb.size());
            if (inten) cur->intensity.reserve(blockPoints + src->intensity.size());
            cur->stationIdx.reserve(blockPoints + src->stationIdx.size());
        }
        const size_t n = src->pointCount();
        const size_t before = cur->pointCount();
        cur->xyz.insert(cur->xyz.end(), src->xyz.begin(), src->xyz.end());
        if (rgb && src->rgb.size() == n * 3)
            cur->rgb.insert(cur->rgb.end(), src->rgb.begin(), src->rgb.end());
        else if (rgb)
            cur->rgb.resize((before + n) * 3, 128);
        if (inten && src->intensity.size() == n)
            cur->intensity.insert(cur->intensity.end(), src->intensity.begin(), src->intensity.end());
        else if (inten)
            cur->intensity.resize(before + n, 0.f);
        if (src->stationIdx.size() == n)
            cur->stationIdx.insert(cur->stationIdx.end(), src->stationIdx.begin(), src->stationIdx.end());
        else
            cur->stationIdx.resize(before + n, 0u);
        if (classes) {
            const std::vector<uint8_t> cl = file.readClasses(static_cast<uint32_t>(i));
            if (cl.size() == n)
                cur->classId.insert(cur->classId.end(), cl.begin(), cl.end());
            else
                cur->classId.resize(before + n, 0);
        }
        if (cur->pointCount() >= blockPoints)
            flush();
        if (progress)
            progress->report(static_cast<int>(100 * (i + 1) / nodes.size()));
    }
    flush();
    // Grenzen je Block aus den Punkten berechnen (relativ zum Ursprung, wie beim Import).
    for (auto& c : out) {
        if (c->pointCount() == 0)
            continue;
        base::Vec3d lo(c->xyz[0], c->xyz[1], c->xyz[2]), hi = lo;
        for (size_t p = 1; p < c->pointCount(); ++p)
            for (int k = 0; k < 3; ++k) {
                const double v = c->xyz[p * 3 + static_cast<size_t>(k)];
                lo[k] = std::min(lo[k], v);
                hi[k] = std::max(hi[k], v);
            }
        c->bounds.min = lo;
        c->bounds.max = hi;
    }
    return true;
}

}  // namespace pc::core
