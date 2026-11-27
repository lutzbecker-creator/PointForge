#pragma once
#include "TextImport.h"
#include <algorithm>
#include <cmath>
#include <limits>

namespace pc::iotext {

// Sammelt Punkte in Chunks. Der Ursprung (origin) ist der erste Punkt der Datei,
// alle Chunks einer Datei teilen ihn. So bleiben float-Koordinaten auch bei
// Landeskoordinaten (z. B. 5 400 000 m) auf Millimeter genau.
class ChunkBuilder {
public:
    ChunkBuilder(ImportResult& result, const ImportOptions& opt, bool withRgb, bool withIntensity)
        : m_r(result), m_opt(opt), m_rgb(withRgb), m_int(withIntensity)
    {
        m_r.hasRgb = withRgb;
        m_r.hasIntensity = withIntensity;
        m_limit = std::max<size_t>(opt.chunkPoints, 1000);
    }

    // Gibt false zurueck, wenn der Punkt ungueltig war (NaN/Inf).
    bool add(double x, double y, double z, const uint8_t* rgb, float intensity)
    {
        if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z))
            return false;
        if (!m_haveOrigin) {
            m_origin = {x, y, z};
            m_haveOrigin = true;
        }
        if (!m_cur)
            startChunk();
        auto& c = *m_cur;
        c.xyz.push_back(static_cast<float>(x - m_origin[0]));
        c.xyz.push_back(static_cast<float>(y - m_origin[1]));
        c.xyz.push_back(static_cast<float>(z - m_origin[2]));
        c.stationIdx.push_back(m_opt.stationIdx);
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
            closeChunk();
        return true;
    }

    // Schliesst den letzten Chunk ab.
    void finish() { closeChunk(); }

private:
    void startChunk()
    {
        m_cur = std::make_shared<core::PointCloudChunk>();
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

    void closeChunk()
    {
        if (!m_cur || m_cur->pointCount() == 0) {
            m_cur.reset();
            return;
        }
        for (int k = 0; k < 3; ++k) {
            m_cur->bounds.min[k] = m_min[k];
            m_cur->bounds.max[k] = m_max[k];
        }
        m_r.pointCount += static_cast<int64_t>(m_cur->pointCount());
        m_r.chunks.push_back(std::move(m_cur));
        m_cur.reset();
    }

    ImportResult&                         m_r;
    const ImportOptions&                  m_opt;
    bool                                  m_rgb, m_int;
    size_t                                m_limit = 1'000'000;
    bool                                  m_haveOrigin = false;
    base::Vec3d                           m_origin = base::Vec3d::Zero();
    std::shared_ptr<core::PointCloudChunk> m_cur;
    double                                m_min[3] = {};
    double                                m_max[3] = {};
};

inline uint8_t clampToByte(double v)
{
    return static_cast<uint8_t>(std::clamp(v, 0.0, 255.0) + 0.5);
}

}  // namespace pc::iotext
