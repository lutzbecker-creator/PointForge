#include <pc/core/TargetManager.h>
#include <algorithm>

namespace pc::core {

const TargetTemplate* TargetManager::find(const QString& id) const
{
    for (const TargetTemplate& t : m_templates)
        if (t.id == id)
            return &t;
    return nullptr;
}

QString TargetManager::add(TargetTemplate t)
{
    t.id = QStringLiteral("T%1").arg(++m_counter, 4, 10, QLatin1Char('0'));
    if (t.name.trimmed().isEmpty())
        t.name = QStringLiteral("Vorlage %1").arg(m_counter);
    const QString id = t.id;
    m_templates.push_back(std::move(t));
    emit changed();
    return id;
}

bool TargetManager::update(const TargetTemplate& t)
{
    for (TargetTemplate& x : m_templates)
        if (x.id == t.id) {
            if (x == t)
                return true;
            x = t;
            emit changed();
            return true;
        }
    return false;
}

bool TargetManager::remove(const QString& id)
{
    const auto it = std::remove_if(m_templates.begin(), m_templates.end(), [&](const TargetTemplate& t) { return t.id == id; });
    if (it == m_templates.end())
        return false;
    m_templates.erase(it, m_templates.end());
    emit changed();
    return true;
}

const DetectedTarget* TargetManager::findTarget(const QString& id) const
{
    for (const DetectedTarget& t : m_targets)
        if (t.id == id)
            return &t;
    return nullptr;
}

int TargetManager::replaceTargetsOfStation(const QString& stationId, std::vector<DetectedTarget> found)
{
    std::vector<DetectedTarget> old;
    for (const DetectedTarget& t : m_targets)
        if (t.stationId == stationId && !t.isManual())
            old.push_back(t);
    m_targets.erase(std::remove_if(m_targets.begin(), m_targets.end(),
                                   [&](const DetectedTarget& t) { return t.stationId == stationId && !t.isManual(); }),
                    m_targets.end());
    for (DetectedTarget& n : found) {
        n.id = QStringLiteral("Z%1").arg(++m_targetCounter, 4, 10, QLatin1Char('0'));
        n.stationId = stationId;
        for (const DetectedTarget& o : old) {        // bestaetigte Nummer uebernehmen, wenn es dasselbe Ziel ist
            const double dx = n.local[0] - o.local[0], dy = n.local[1] - o.local[1], dz = n.local[2] - o.local[2];
            if (!o.number.isEmpty() && n.number.isEmpty() && dx * dx + dy * dy + dz * dz < 0.05 * 0.05) {
                n.number = o.number;
                break;
            }
        }
        m_targets.push_back(n);
    }
    emit changed();
    return static_cast<int>(found.size());
}

QString TargetManager::upsertTarget(DetectedTarget t)
{
    if (!t.isManual())
        for (DetectedTarget& o : m_targets) {
            if (o.stationId != t.stationId || o.isManual())
                continue;
            const double dx = t.local[0] - o.local[0], dy = t.local[1] - o.local[1], dz = t.local[2] - o.local[2];
            if (dx * dx + dy * dy + dz * dz < 0.05 * 0.05) {
                t.id = o.id;
                if (t.number.isEmpty())
                    t.number = o.number;
                t.visible = o.visible;
                o = t;
                emit changed();
                return o.id;
            }
        }
    t.id = QStringLiteral("Z%1").arg(++m_targetCounter, 4, 10, QLatin1Char('0'));
    m_targets.push_back(t);
    emit changed();
    return t.id;
}

bool TargetManager::moveTarget(const QString& id, const DetectedTarget& p)
{
    for (DetectedTarget& t : m_targets)
        if (t.id == id) {
            for (int i = 0; i < 3; ++i) {
                t.local[i] = p.local[i];
                t.normal[i] = p.normal[i];
            }
            t.rangeM = p.rangeM;
            t.planeRmsM = p.planeRmsM;
            t.hasPlane = p.hasPlane;
            t.templateId = manualTemplateId();
            t.score = 1;
            t.byPoints = false;
            t.byCamera = false;
            t.deviationM = -1;
            emit changed();
            return true;
        }
    return false;
}

bool TargetManager::setTargetNumber(const QString& id, const QString& number)
{
    for (DetectedTarget& t : m_targets)
        if (t.id == id) {
            if (t.number != number.trimmed()) {
                t.number = number.trimmed();
                emit changed();
            }
            return true;
        }
    return false;
}

bool TargetManager::setTargetVisible(const QString& id, bool visible)
{
    if (!findTarget(id))
        return false;
    setTargetsVisible({id}, visible);
    return true;
}

void TargetManager::setTargetsVisible(const QStringList& ids, bool visible)
{
    bool any = false;
    for (DetectedTarget& t : m_targets)
        if (ids.contains(t.id) && t.visible != visible) {
            t.visible = visible;
            any = true;
        }
    if (any)
        emit changed();
}

bool TargetManager::removeTarget(const QString& id)
{
    const auto it = std::remove_if(m_targets.begin(), m_targets.end(), [&](const DetectedTarget& t) { return t.id == id; });
    if (it == m_targets.end())
        return false;
    m_targets.erase(it, m_targets.end());
    emit changed();
    return true;
}

void TargetManager::restoreTargets(std::vector<DetectedTarget> targets, int counter)
{
    m_targets = std::move(targets);
    m_targetCounter = counter;
    emit changed();
}

void TargetManager::restore(std::vector<TargetTemplate> templates, int counter)
{
    m_templates = std::move(templates);
    m_counter = counter;
    emit changed();
}

QString TargetManager::validate(const TargetTemplate& t)
{
    if (t.image.isEmpty())
        return QStringLiteral("Es ist noch kein Bild geladen.");
    if (t.squarePx <= 0)
        return QStringLiteral("Die Kantenlänge eines Feldes im Bild fehlt (zwei Punkte an den Kanten eines schwarzen Feldes anklicken).");
    if (t.squareM <= 0)
        return QStringLiteral("Die wirkliche Kantenlänge eines Feldes fehlt.");
    if (t.hasNumberRect && (t.numW <= 0 || t.numH <= 0))
        return QStringLiteral("Das Nummernfeld ist leer.");
    return {};
}

}  // namespace pc::core
