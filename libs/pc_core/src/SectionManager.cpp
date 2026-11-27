#include <pc/core/SectionManager.h>
#include <algorithm>
#include <cmath>

namespace pc::core {

namespace {
constexpr double kMinWidth = 0.001;
}

const Section* SectionManager::find(const QString& id) const
{
    for (const Section& s : m_sections)
        if (s.id == id)
            return &s;
    return nullptr;
}

QString SectionManager::addHorizontal(double z, double width, const QString& name)
{
    Section s;
    ++m_counter;
    s.id = QStringLiteral("C%1").arg(m_counter, 4, 10, QLatin1Char('0'));
    s.name = name.trimmed().isEmpty() ? QStringLiteral("Schnitt-%1").arg(m_counter) : name.trimmed();
    s.kind = 0;
    s.z = z;
    s.width = std::max(kMinWidth, width);
    m_sections.push_back(s);
    emit changed();
    return s.id;
}

QString SectionManager::addVertical(double cx, double cy, double azimuthDeg, double u0, double u1, double z0, double z1, double width,
                                    const QString& name)
{
    Section s;
    ++m_counter;
    s.id = QStringLiteral("C%1").arg(m_counter, 4, 10, QLatin1Char('0'));
    s.name = name.trimmed().isEmpty() ? QStringLiteral("Schnitt-%1").arg(m_counter) : name.trimmed();
    s.kind = 1;
    s.cx = cx; s.cy = cy;
    s.azimuth = std::fmod(azimuthDeg, 360.0);
    s.u0 = std::min(u0, u1); s.u1 = std::max(u0, u1);
    s.z0 = std::min(z0, z1); s.z1 = std::max(z0, z1);
    if (s.u1 - s.u0 < 0.01) { s.u0 -= 0.005; s.u1 += 0.005; }
    if (s.z1 - s.z0 < 0.01) { s.z0 -= 0.005; s.z1 += 0.005; }
    s.z = 0.5 * (s.z0 + s.z1);
    s.width = std::max(kMinWidth, width);
    m_sections.push_back(s);
    emit changed();
    return s.id;
}

bool SectionManager::setVertical(const QString& id, double cx, double cy, double azimuthDeg, double u0, double u1, double z0, double z1,
                                 double width, bool temporary)
{
    for (Section& s : m_sections)
        if (s.id == id && s.kind == 1) {
            s.cx = cx; s.cy = cy;
            s.azimuth = std::fmod(azimuthDeg, 360.0);
            s.u0 = std::min(u0, u1); s.u1 = std::max(u0, u1);
            s.z0 = std::min(z0, z1); s.z1 = std::max(z0, z1);
            if (s.u1 - s.u0 < 0.01) { s.u0 -= 0.005; s.u1 += 0.005; }
            if (s.z1 - s.z0 < 0.01) { s.z0 -= 0.005; s.z1 += 0.005; }
            s.z = 0.5 * (s.z0 + s.z1);
            s.width = std::max(kMinWidth, width);
            if (temporary)
                emit verticalMoving(id);
            else
                emit changed();
            return true;
        }
    return false;
}

bool SectionManager::alignToAxis(const QString& id, int axis, double baseDeg)
{
    const Section* s = find(id);
    if (!s || s->kind != 1)
        return false;
    return setVertical(id, s->cx, s->cy, baseDeg + (axis == 0 ? 0.0 : 90.0), s->u0, s->u1, s->z0, s->z1, s->width);
}

bool SectionManager::setZ(const QString& id, double z)
{
    for (Section& s : m_sections)
        if (s.id == id) {
            if (s.z != z) {
                s.z = z;
                emit changed();
            }
            return true;
        }
    return false;
}

bool SectionManager::setWidth(const QString& id, double width)
{
    for (Section& s : m_sections)
        if (s.id == id) {
            const double w = std::max(kMinWidth, width);
            if (s.width != w) {
                s.width = w;
                emit changed();
            }
            return true;
        }
    return false;
}

bool SectionManager::setName(const QString& id, const QString& name)
{
    const QString n = name.trimmed();
    if (n.isEmpty())
        return false;
    for (Section& s : m_sections)
        if (s.id == id) {
            if (s.name != n) {
                s.name = n;
                emit changed();
            }
            return true;
        }
    return false;
}

bool SectionManager::setFlipped(const QString& id, bool flipped)
{
    for (Section& s : m_sections)
        if (s.id == id) {
            if (s.flipped != flipped) {
                s.flipped = flipped;
                emit changed();
            }
            return true;
        }
    return false;
}

bool SectionManager::setVisible(const QString& id, bool visible)
{
    for (Section& s : m_sections)
        if (s.id == id) {
            if (s.visible != visible) {
                s.visible = visible;
                emit changed();
            }
            return true;
        }
    return false;
}

void SectionManager::moveTemporarily(const QString& id, double z)
{
    for (Section& s : m_sections)
        if (s.id == id) {
            s.z = z;
            emit moving(id, z);
            return;
        }
}

bool SectionManager::setGeometry(const QString& id, double x0, double x1, double y0, double y1, double width, bool temporary)
{
    for (Section& s : m_sections)
        if (s.id == id) {
            s.hasExtent = true;
            s.x0 = std::min(x0, x1); s.x1 = std::max(x0, x1);
            s.y0 = std::min(y0, y1); s.y1 = std::max(y0, y1);
            s.width = std::max(kMinWidth, width);
            if (temporary)
                emit moving(id, s.z);
            else
                emit changed();
            return true;
        }
    return false;
}

void SectionManager::setWidthTemporarily(const QString& id, double width)
{
    for (Section& s : m_sections)
        if (s.id == id) {
            s.width = std::max(kMinWidth, width);
            emit moving(id, s.z);
            return;
        }
}

bool SectionManager::clearExtent(const QString& id)
{
    for (Section& s : m_sections)
        if (s.id == id) {
            if (s.hasExtent) {
                s.hasExtent = false;
                emit changed();
            }
            return true;
        }
    return false;
}

bool SectionManager::remove(const QString& id)
{
    const auto it = std::remove_if(m_sections.begin(), m_sections.end(), [&](const Section& s) { return s.id == id; });
    if (it == m_sections.end())
        return false;
    m_sections.erase(it, m_sections.end());
    emit changed();
    return true;
}

void SectionManager::clear()
{
    m_sections.clear();
    m_counter = 0;
    emit changed();
}

void SectionManager::restore(std::vector<Section> sections, int counter)
{
    m_sections = std::move(sections);
    m_counter = counter;
    emit changed();
}

}  // namespace pc::core
