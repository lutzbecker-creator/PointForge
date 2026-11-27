#pragma once
#include <pc/core/PointCloudChunk.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <memory>
#include <vector>

namespace pc::core {

// Sammelt Punkte in Chunks (nur Header, ohne Qt). Der Ursprung ist der erste Punkt;
// alle Chunks teilen ihn, damit float-Koordinaten auch bei Landeskoordinaten genau bleiben.
class ChunkAccumulator {
public:
    ChunkAccumulator(std::vector<std::shared_ptr<PointCloudChunk>>& out, size_t chunkPoints,
                     uint32_t stationIdx, bool withRgb, bool withIntensity)
        : m_out(out), m_limit(std::max<size_t>(chunkPoints, 1000)), m_station(stationIdx),
          m_rgb(withRgb), m_int(withIntensity) {}

    // false, wenn der Punkt ungueltig war (NaN/Inf). rgb darf nullptr sein (grau).
    bool add(double x, double y, double z, const uint8_t* rgb, float intensity)
    {
        if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z))
            return false;
        if (!m_haveOrigin) {
            m_origin = base::Vec3d(x, y, z);
            m_haveOrigin = true;
        }
        if (!m_cur)
            start();
        PointCloudChunk& c = *m_cur;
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
        ++m_count;
        if (c.pointCount() >= m_limit)
            close();
        return true;
    }

    void finish() { close(); }
    int64_t count() const { return m_count; }

private:
    void start()
    {
        m_cur = std::make_shared<PointCloudChunk>();
        m_cur->origin = m_origin;
        m_cur->xyz.reserve(m_limit * 3);
        m_cur->stationIdx.reserve(m_limit);
        if (m_rgb) m_cur->rgb.reserve(m_limit * 3);
        if (m_int) m_cur->intensity.reserve(m_limit);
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
        m_out.push_back(std::move(m_cur));
        m_cur.reset();
    }

    std::vector<std::shared_ptr<PointCloudChunk>>& m_out;
    size_t       m_limit;
    uint32_t     m_station;
    bool         m_rgb, m_int;
    bool         m_haveOrigin = false;
    base::Vec3d  m_origin = base::Vec3d::Zero();
    std::shared_ptr<PointCloudChunk> m_cur;
    double       m_min[3] = {};
    double       m_max[3] = {};
    int64_t      m_count = 0;
};

}  // namespace pc::core
