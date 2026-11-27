#include <pc/core/ScanStationManager.h>
#include <pc/core/UndoStack.h>
#include <array>

namespace pc::core {

namespace {
// Farben in der Reihenfolge Rot, Gruen, Blau, Gelb, Violett, danach weitere.
constexpr std::array<base::Rgb8, 8> kPalette = {{
    {230, 60, 60},  {60, 180, 75},  {60, 100, 230}, {235, 200, 40},
    {150, 70, 200}, {40, 190, 200}, {240, 130, 40}, {230, 100, 170}
}};
}

QString ScanStationManager::createStation(const QString& sourceId,
                                          const QString& sourceName,
                                          const QString& sourceFile)
{
    ScanStation s;
    s.internalId = QString("S%1").arg(++m_counter, 4, 10, QChar('0'));
    s.sourceId = sourceId;
    s.sourceName = sourceName;
    s.sourceFile = sourceFile;
    s.color = kPalette[(m_stations.size()) % kPalette.size()];
    m_stations.push_back(s);
    emit changed();
    return s.internalId;
}

void ScanStationManager::restore(std::vector<ScanStation> stations, int counter)
{
    m_stations = std::move(stations);
    m_counter = counter;
    emit changed();
}

int ScanStationManager::indexOf(const QString& stationId) const
{
    for (size_t i = 0; i < m_stations.size(); ++i)
        if (m_stations[i].internalId == stationId)
            return static_cast<int>(i);
    return -1;
}

const ScanStation* ScanStationManager::station(const QString& stationId) const
{
    const int i = indexOf(stationId);
    return i < 0 ? nullptr : &m_stations[static_cast<size_t>(i)];
}

const ScanStation* ScanStationManager::stationOfScan(const QString& scanId) const
{
    for (const auto& s : m_stations)
        if (s.scanIds.contains(scanId))
            return &s;
    return nullptr;
}

void ScanStationManager::removeScan(const QString& scanId)
{
    bool any = false;
    for (ScanStation& st : m_stations) {
        if (st.scanIds.removeAll(scanId) > 0) {
            any = true;
            if (st.scanIds.isEmpty())
                st.visible = false;
        }
    }
    if (any)
        emit changed();
}

bool ScanStationManager::assignScan(const QString& stationId, const QString& scanId)
{
    const int i = indexOf(stationId);
    if (i < 0)
        return false;
    m_stations[static_cast<size_t>(i)].scanIds << scanId;
    emit changed();
    return true;
}

bool ScanStationManager::setColor(const QString& stationId, base::Rgb8 color)
{
    const int i = indexOf(stationId);
    if (i < 0)
        return false;
    m_stations[static_cast<size_t>(i)].color = color;
    emit changed();
    return true;
}

bool ScanStationManager::setPanorama(const QString& stationId, const QByteArray& data, const QString& format)
{
    const int i = indexOf(stationId);
    if (i < 0)
        return false;
    m_stations[static_cast<size_t>(i)].panorama = data;
    m_stations[static_cast<size_t>(i)].panoramaFormat = format;
    emit changed();
    return true;
}

bool ScanStationManager::setEnhancedPanorama(const QString& stationId, const QByteArray& data, const QString& format, const QString& info)
{
    const int i = indexOf(stationId);
    if (i < 0 || data.isEmpty())
        return false;
    ScanStation& s = m_stations[static_cast<size_t>(i)];
    s.panoramaEnhanced = data;
    s.panoramaEnhancedFormat = format;
    s.panoramaEnhancedInfo = info;
    s.panoramaShown = 1;
    emit changed();
    return true;
}

bool ScanStationManager::setPanoCache(const QString& stationId, int w, int h, const QString& sig, const QByteArray& intensity, const QByteArray& depth)
{
    const int i = indexOf(stationId);
    if (i < 0)
        return false;
    ScanStation& s = m_stations[static_cast<size_t>(i)];
    s.panoCacheW = w;
    s.panoCacheH = h;
    s.panoCacheSig = sig;
    s.panoCacheIntensity = intensity;
    s.panoCacheDepth = depth;
    return true;
}

void ScanStationManager::clearPanoCaches()
{
    for (ScanStation& s : m_stations) {
        s.panoCacheW = s.panoCacheH = 0;
        s.panoCacheSig.clear();
        s.panoCacheIntensity.clear();
        s.panoCacheDepth.clear();
    }
}

bool ScanStationManager::clearEnhancedPanorama(const QString& stationId)
{
    const int i = indexOf(stationId);
    if (i < 0)
        return false;
    ScanStation& s = m_stations[static_cast<size_t>(i)];
    s.panoramaEnhanced.clear();
    s.panoramaEnhancedFormat.clear();
    s.panoramaEnhancedInfo.clear();
    s.panoramaShown = 0;
    emit changed();
    return true;
}

bool ScanStationManager::setPanoramaShown(const QString& stationId, int which)
{
    const int i = indexOf(stationId);
    if (i < 0)
        return false;
    ScanStation& s = m_stations[static_cast<size_t>(i)];
    const int w = (which == 1 && !s.panoramaEnhanced.isEmpty()) ? 1 : 0;
    if (s.panoramaShown == w)
        return true;
    s.panoramaShown = w;
    emit changed();
    return true;
}

bool ScanStationManager::setPosition(const QString& stationId, const base::Vec3d& position)
{
    const int i = indexOf(stationId);
    if (i < 0)
        return false;
    m_stations[static_cast<size_t>(i)].position = position;
    m_stations[static_cast<size_t>(i)].hasPosition = true;
    emit changed();
    return true;
}

bool ScanStationManager::setVisible(const QString& stationId, bool visible)
{
    UndoStack::Scope undo(m_undo, QStringLiteral("visibility"), QStringLiteral("Sichtbarkeit ändern"), QStringLiteral("visibility"));
    const int i = indexOf(stationId);
    if (i < 0)
        return false;
    if (m_stations[static_cast<size_t>(i)].visible == visible)
        return true;
    m_stations[static_cast<size_t>(i)].visible = visible;
    emit changed();
    return true;
}

std::vector<base::Rgb8> ScanStationManager::colors() const
{
    std::vector<base::Rgb8> result;
    result.reserve(m_stations.size());
    for (const auto& s : m_stations)
        result.push_back(s.color);
    return result;
}

}  // namespace pc::core
