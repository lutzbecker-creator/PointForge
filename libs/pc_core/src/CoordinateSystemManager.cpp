#include <pc/core/CoordinateSystemManager.h>
#include <cmath>

namespace pc::core {

namespace {
constexpr double kPi = 3.14159265358979323846;
}

CoordinateSystemManager::CoordinateSystemManager(QObject* parent) : QObject(parent)
{
    CoordinateSystem s;
    s.id = standardId();
    s.name = QStringLiteral("Standard");
    m_systems.push_back(s);
    m_activeId = standardId();
}

const CoordinateSystem* CoordinateSystemManager::find(const QString& id) const
{
    for (const CoordinateSystem& s : m_systems)
        if (s.id == id)
            return &s;
    return nullptr;
}

const CoordinateSystem& CoordinateSystemManager::active() const
{
    if (const CoordinateSystem* s = find(m_activeId))
        return *s;
    return m_systems.front();
}

bool CoordinateSystemManager::isIdentity() const
{
    const CoordinateSystem& a = active();
    return a.ox == 0 && a.oy == 0 && a.oz == 0 && a.yawDeg == 0 && a.pitchDeg == 0 && a.rollDeg == 0;
}

QString CoordinateSystemManager::add(const QString& name, double ox, double oy, double oz, double yawDeg, bool automatic, double pitchDeg, double rollDeg)
{
    CoordinateSystem s;
    ++m_counter;
    s.id = QStringLiteral("KS%1").arg(m_counter, 4, 10, QLatin1Char('0'));
    s.name = name.trimmed().isEmpty() ? QStringLiteral("Koordinatensystem %1").arg(m_counter) : name.trimmed();
    s.ox = ox; s.oy = oy; s.oz = oz;
    s.yawDeg = std::fmod(yawDeg, 360.0);
    s.pitchDeg = pitchDeg; s.rollDeg = rollDeg;
    s.automatic = automatic;
    m_systems.push_back(s);
    emit changed();
    return s.id;
}

bool CoordinateSystemManager::update(const QString& id, double ox, double oy, double oz, double yawDeg, double pitchDeg, double rollDeg)
{
    if (isStandard(id))
        return false;
    for (CoordinateSystem& s : m_systems)
        if (s.id == id) {
            s.ox = ox; s.oy = oy; s.oz = oz;
            s.yawDeg = std::fmod(yawDeg, 360.0);
            s.pitchDeg = pitchDeg; s.rollDeg = rollDeg;
            emit changed();
            if (id == m_activeId)
                emit activeChanged();
            return true;
        }
    return false;
}

bool CoordinateSystemManager::rename(const QString& id, const QString& name)
{
    if (isStandard(id) || name.trimmed().isEmpty())
        return false;
    for (CoordinateSystem& s : m_systems)
        if (s.id == id) {
            s.name = name.trimmed();
            emit changed();
            return true;
        }
    return false;
}

bool CoordinateSystemManager::remove(const QString& id)
{
    if (isStandard(id))
        return false;
    for (size_t i = 0; i < m_systems.size(); ++i)
        if (m_systems[i].id == id) {
            m_systems.erase(m_systems.begin() + static_cast<std::ptrdiff_t>(i));
            const bool wasActive = id == m_activeId;
            if (wasActive)
                m_activeId = standardId();
            emit changed();
            if (wasActive)
                emit activeChanged();
            return true;
        }
    return false;
}

bool CoordinateSystemManager::setActive(const QString& id)
{
    if (!find(id))
        return false;
    if (id == m_activeId)
        return true;
    m_activeId = id;
    emit changed();
    emit activeChanged();
    return true;
}

void CoordinateSystemManager::clear()
{
    m_systems.resize(1);
    m_activeId = standardId();
    m_counter = 0;
    emit changed();
    emit activeChanged();
}

void CoordinateSystemManager::restore(std::vector<CoordinateSystem> userSystems, int counter, const QString& activeId)
{
    m_systems.resize(1);
    for (CoordinateSystem& s : userSystems)
        if (!s.id.isEmpty() && s.id != standardId())
            m_systems.push_back(std::move(s));
    m_counter = counter;
    m_activeId = find(activeId) ? activeId : standardId();
    emit changed();
    emit activeChanged();
}

std::vector<CoordinateSystem> CoordinateSystemManager::userSystems() const
{
    return std::vector<CoordinateSystem>(m_systems.begin() + 1, m_systems.end());
}

namespace {
// Drehmatrix R = Rz(yaw) * Ry(pitch) * Rx(roll), zeilenweise
std::array<double, 9> rotationOf(const CoordinateSystem& cs)
{
    const double a = cs.yawDeg * kPi / 180.0, b = cs.pitchDeg * kPi / 180.0, g = cs.rollDeg * kPi / 180.0;
    const double ca = std::cos(a), sa = std::sin(a), cb = std::cos(b), sb = std::sin(b), cg = std::cos(g), sg = std::sin(g);
    return {ca * cb, ca * sb * sg - sa * cg, ca * sb * cg + sa * sg,
            sa * cb, sa * sb * sg + ca * cg, sa * sb * cg - ca * sg,
            -sb,     cb * sg,                cb * cg};
}
}  // namespace

std::array<double, 3> CoordinateSystemManager::toLocal(const CoordinateSystem& cs, double x, double y, double z)
{
    const double dx = x - cs.ox, dy = y - cs.oy, dz = z - cs.oz;
    if (!cs.is3D()) {
        const double a = cs.yawDeg * kPi / 180.0, c = std::cos(a), s = std::sin(a);
        return {c * dx + s * dy, -s * dx + c * dy, dz};
    }
    const auto R = rotationOf(cs);
    return {R[0] * dx + R[3] * dy + R[6] * dz, R[1] * dx + R[4] * dy + R[7] * dz, R[2] * dx + R[5] * dy + R[8] * dz};
}

std::array<double, 3> CoordinateSystemManager::toWorld(const CoordinateSystem& cs, double x, double y, double z)
{
    if (!cs.is3D()) {
        const double a = cs.yawDeg * kPi / 180.0, c = std::cos(a), s = std::sin(a);
        return {cs.ox + c * x - s * y, cs.oy + s * x + c * y, cs.oz + z};
    }
    const auto R = rotationOf(cs);
    return {cs.ox + R[0] * x + R[1] * y + R[2] * z, cs.oy + R[3] * x + R[4] * y + R[5] * z, cs.oz + R[6] * x + R[7] * y + R[8] * z};
}

}  // namespace pc::core
