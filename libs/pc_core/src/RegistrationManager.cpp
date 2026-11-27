#include <pc/core/RegistrationManager.h>
#include <pc/core/TransformationManager.h>
#include <pc/core/UndoStack.h>
#include <algorithm>
#include <cmath>

namespace pc::core {

namespace {

base::Matrix4d rotationZYX(double omega, double phi, double kappa)
{
    // R = Rz(kappa) * Ry(phi) * Rx(omega)
    const double cx = std::cos(omega), sx = std::sin(omega);
    const double cy = std::cos(phi),   sy = std::sin(phi);
    const double cz = std::cos(kappa), sz = std::sin(kappa);
    base::Matrix4d m = base::Matrix4d::Identity();
    m(0, 0) = cz * cy;  m(0, 1) = cz * sy * sx - sz * cx;  m(0, 2) = cz * sy * cx + sz * sx;
    m(1, 0) = sz * cy;  m(1, 1) = sz * sy * sx + cz * cx;  m(1, 2) = sz * sy * cx - cz * sx;
    m(2, 0) = -sy;      m(2, 1) = cy * sx;                 m(2, 2) = cy * cx;
    return m;
}

bool isRigid(const base::Matrix4d& m)
{
    // Spalten orthonormal, letzte Zeile (0 0 0 1)
    for (int a = 0; a < 3; ++a)
        for (int b = a; b < 3; ++b) {
            double d = 0;
            for (int k = 0; k < 3; ++k) d += m(k, a) * m(k, b);
            if (std::abs(d - (a == b ? 1.0 : 0.0)) > 1e-6)
                return false;
        }
    return std::abs(m(3, 0)) < 1e-9 && std::abs(m(3, 1)) < 1e-9 && std::abs(m(3, 2)) < 1e-9 && std::abs(m(3, 3) - 1.0) < 1e-9;
}

// Starr mit 6 Parametern: tx, ty, tz, omega (um X), phi (um Y), kappa (um Z); x' = R * x + t
class Rigid6 : public ITransformModel {
public:
    QString id() const override { return QStringLiteral("rigid6"); }
    QString name() const override { return QStringLiteral("Starr, 6 Parameter"); }
    QString description() const override
    {
        return QStringLiteral("Drei Verschiebungen und drei Drehwinkel (ω um X, φ um Y, κ um Z; Drehreihenfolge Rz·Ry·Rx), "
                              "ohne Maßstab. x' = R·x + t in Projektkoordinaten.");
    }
    std::vector<TransformParam> params() const override
    {
        return {{QStringLiteral("tx"), QStringLiteral("Verschiebung X"), QStringLiteral("m"), false, 0, QStringLiteral("tx")},
                {QStringLiteral("ty"), QStringLiteral("Verschiebung Y"), QStringLiteral("m"), false, 0, QStringLiteral("ty")},
                {QStringLiteral("tz"), QStringLiteral("Verschiebung Z"), QStringLiteral("m"), false, 0, QStringLiteral("tz")},
                {QStringLiteral("ω"), QStringLiteral("Drehung um X"), {}, true, 0, QStringLiteral("omega")},
                {QStringLiteral("φ"), QStringLiteral("Drehung um Y"), {}, true, 0, QStringLiteral("phi")},
                {QStringLiteral("κ"), QStringLiteral("Drehung um Z"), {}, true, 0, QStringLiteral("kappa")}};
    }
    base::Matrix4d matrix(const std::vector<double>& p) const override
    {
        std::vector<double> v = p;
        v.resize(6, 0.0);
        base::Matrix4d m = rotationZYX(v[3], v[4], v[5]);
        m(0, 3) = v[0]; m(1, 3) = v[1]; m(2, 3) = v[2];
        return m;
    }
    bool fromMatrix(const base::Matrix4d& m, std::vector<double>& p) const override
    {
        if (!isRigid(m))
            return false;
        const double phi = std::asin(std::clamp(-m(2, 0), -1.0, 1.0));
        double omega, kappa;
        if (std::abs(std::cos(phi)) > 1e-9) {
            omega = std::atan2(m(2, 1), m(2, 2));
            kappa = std::atan2(m(1, 0), m(0, 0));
        } else {                       // Kardan-Sperre: kappa = 0 setzen
            omega = std::atan2(-m(1, 2), m(1, 1));
            kappa = 0.0;
        }
        p = {m(0, 3), m(1, 3), m(2, 3), omega, phi, kappa};
        return true;
    }
};

// 4 Parameter: Verschiebung X, Y, Z und Drehung um die Z-Achse (Lotrichtung bleibt)
class Four : public ITransformModel {
public:
    QString id() const override { return QStringLiteral("four"); }
    QString name() const override { return QStringLiteral("4 Parameter (Lage und Höhe)"); }
    QString description() const override
    {
        return QStringLiteral("Verschiebung in X, Y und Z sowie Drehung nur um die Z-Achse (κ). Für Scans mit "
                              "ausgerichtetem Neigungssensor; es entsteht keine Kippung.");
    }
    std::vector<TransformParam> params() const override
    {
        return {{QStringLiteral("tx"), QStringLiteral("Verschiebung X"), QStringLiteral("m"), false, 0, QStringLiteral("tx")},
                {QStringLiteral("ty"), QStringLiteral("Verschiebung Y"), QStringLiteral("m"), false, 0, QStringLiteral("ty")},
                {QStringLiteral("tz"), QStringLiteral("Verschiebung Z"), QStringLiteral("m"), false, 0, QStringLiteral("tz")},
                {QStringLiteral("κ"), QStringLiteral("Drehung um Z"), {}, true, 0, QStringLiteral("kappa")}};
    }
    base::Matrix4d matrix(const std::vector<double>& p) const override
    {
        std::vector<double> v = p;
        v.resize(4, 0.0);
        base::Matrix4d m = rotationZYX(0, 0, v[3]);
        m(0, 3) = v[0]; m(1, 3) = v[1]; m(2, 3) = v[2];
        return m;
    }
    bool fromMatrix(const base::Matrix4d& m, std::vector<double>& p) const override
    {
        if (!isRigid(m))
            return false;
        if (std::abs(m(2, 0)) > 1e-7 || std::abs(m(2, 1)) > 1e-7 || std::abs(m(0, 2)) > 1e-7 || std::abs(m(1, 2)) > 1e-7
            || std::abs(m(2, 2) - 1.0) > 1e-7)
            return false;
        p = {m(0, 3), m(1, 3), m(2, 3), std::atan2(m(1, 0), m(0, 0))};
        return true;
    }
};

}  // namespace

RegistrationManager::RegistrationManager(TransformationManager& transforms, QObject* parent)
    : QObject(parent), m_transforms(transforms)
{
    registerModel(std::make_unique<Rigid6>());
    registerModel(std::make_unique<Four>());
}

RegistrationManager::~RegistrationManager() = default;

void RegistrationManager::registerModel(std::unique_ptr<ITransformModel> m)
{
    if (!m || model(m->id()))
        return;
    m_models.push_back(std::move(m));
}

const ITransformModel* RegistrationManager::model(const QString& id) const
{
    for (const auto& m : m_models)
        if (m->id() == id)
            return m.get();
    return nullptr;
}

TransformSpec RegistrationManager::identitySpec(const QString& modelId) const
{
    const ITransformModel* m = model(modelId);
    if (!m)
        m = model(defaultModelId());
    TransformSpec s;
    s.modelId = m ? m->id() : modelId;
    if (m)
        for (const TransformParam& p : m->params())
            s.params.push_back(p.defaultValue);
    return s;
}

base::Matrix4d RegistrationManager::matrixOf(const TransformSpec& s) const
{
    const ITransformModel* m = model(s.modelId);
    return m ? m->matrix(s.params) : base::Matrix4d::Identity();
}

const ScanRegistration* RegistrationManager::registration(const QString& scanId) const
{
    auto it = m_scans.find(scanId);
    return it == m_scans.end() ? nullptr : &it->second;
}

ScanRegistration& RegistrationManager::ensure(const QString& scanId)
{
    auto it = m_scans.find(scanId);
    if (it != m_scans.end())
        return it->second;
    ScanRegistration r;
    r.scanId = scanId;
    r.base = m_transforms.get(scanId);          // Lage beim Import (oder Einheitsmatrix)
    r.own = identitySpec(defaultModelId());
    return m_scans.emplace(scanId, std::move(r)).first->second;
}

base::Matrix4d RegistrationManager::effective(const QString& scanId) const
{
    const ScanRegistration* r = registration(scanId);
    if (!r)
        return m_transforms.get(scanId);
    base::Matrix4d g = base::Matrix4d::Identity();
    if (const RegistrationGroup* grp = group(r->groupId))
        g = matrixOf(grp->transform);
    return g * matrixOf(r->own) * r->base;
}

base::Vec3d RegistrationManager::origin(const QString& scanId) const
{
    const base::Matrix4d m = effective(scanId);
    return base::Vec3d(m(0, 3), m(1, 3), m(2, 3));
}

void RegistrationManager::apply(const QStringList& scanIds)
{
    for (const QString& id : scanIds)
        if (m_scans.count(id))
            m_transforms.set(id, effective(id));
    emit applied();
    emit changed();
}

bool RegistrationManager::isScanFixed(const QString& scanId) const
{
    const ScanRegistration* r = registration(scanId);
    return r && r->fixed;
}

bool RegistrationManager::isGroupFixed(const QString& groupId) const
{
    const RegistrationGroup* g = group(groupId);
    return g && g->fixed;
}

bool RegistrationManager::isFixed(const QString& scanId) const
{
    const ScanRegistration* r = registration(scanId);
    return r && (r->fixed || isGroupFixed(r->groupId));
}

QStringList RegistrationManager::fixedScans() const
{
    QStringList out;
    for (const auto& [id, r] : m_scans)
        if (r.fixed)
            out << id;
    return out;
}

void RegistrationManager::restoreFixed(const QStringList& scanIds)
{
    bool any = false;
    for (const QString& id : scanIds) {
        ScanRegistration& r = ensure(id);
        if (!r.fixed) {
            r.fixed = true;
            any = true;
        }
    }
    if (any)
        emit changed();
}

void RegistrationManager::setFixed(const QStringList& scanIds, bool fixed)
{
    UndoStack::Scope undo(m_undo, QStringLiteral("registration"),
                          fixed ? QStringLiteral("Scans festhalten") : QStringLiteral("Festhaltung aufheben"));
    bool any = false;
    for (const QString& id : scanIds) {
        if (!fixed && !m_scans.count(id))
            continue;
        ScanRegistration& r = ensure(id);
        if (r.fixed != fixed) {
            r.fixed = fixed;
            any = true;
        }
    }
    if (any)
        emit changed();          // keine Lage geaendert: kein applied()
}

void RegistrationManager::setGroupFixed(const QString& groupId, bool fixed)
{
    UndoStack::Scope undo(m_undo, QStringLiteral("registration"),
                          fixed ? QStringLiteral("Gruppe festhalten") : QStringLiteral("Festhaltung der Gruppe aufheben"));
    for (auto& g : m_groups)
        if (g.id == groupId && g.fixed != fixed) {
            g.fixed = fixed;
            emit changed();
            return;
        }
}

bool RegistrationManager::setScanTransform(const QString& scanId, const TransformSpec& spec)
{
    if (isFixed(scanId))
        return false;
    UndoStack::Scope undo(m_undo, QStringLiteral("registration"), QStringLiteral("Transformation ändern"), QStringLiteral("reg.scan.") + scanId);
    ensure(scanId).own = spec;
    apply({scanId});
    return true;
}

bool RegistrationManager::keepsHorizontal(const QString& scanId) const
{
    const ScanRegistration* r = registration(scanId);
    return !r || r->keepHorizontal;
}

void RegistrationManager::setKeepHorizontal(const QStringList& scanIds, bool keep)
{
    UndoStack::Scope undo(m_undo, QStringLiteral("registration"),
                          keep ? QStringLiteral("Horizontale beibehalten") : QStringLiteral("Neigung erlauben"));
    bool any = false;
    for (const QString& id : scanIds) {
        ScanRegistration& r = ensure(id);
        if (r.keepHorizontal != keep) {
            r.keepHorizontal = keep;
            any = true;
        }
    }
    if (any)
        emit changed();          // keine Lage geaendert: kein applied()
}

QStringList RegistrationManager::applyWorldDelta(const QStringList& scanIds, const base::Matrix4d& d)
{
    const bool tilt = std::abs(d(2, 0)) > 1e-9 || std::abs(d(2, 1)) > 1e-9 || std::abs(d(0, 2)) > 1e-9
                      || std::abs(d(1, 2)) > 1e-9 || std::abs(d(2, 2) - 1.0) > 1e-9;
    UndoStack::Scope undo(m_undo, QStringLiteral("registration"), QStringLiteral("Scans verschieben/drehen"));
    QStringList skipped, moved;
    for (const QString& id : scanIds) {
        ScanRegistration& r = ensure(id);
        if (isFixed(id) || (tilt && r.keepHorizontal)) {
            skipped << id;
            continue;
        }
        base::Matrix4d g = base::Matrix4d::Identity();
        if (const RegistrationGroup* grp = group(r.groupId))
            g = matrixOf(grp->transform);
        // wirksam = g * own * base; gewuenscht: d * g * own * base  ->  own' = g^-1 * d * g * own
        setOwnMatrix(r, g.inverse() * d * g * matrixOf(r.own));
        moved << id;
    }
    if (!moved.isEmpty())
        apply(moved);
    return skipped;
}

bool RegistrationManager::resetScan(const QString& scanId)
{
    if (isFixed(scanId))
        return false;
    UndoStack::Scope undo(m_undo, QStringLiteral("registration"), QStringLiteral("Auf Importlage zurücksetzen"));
    auto it = m_scans.find(scanId);
    if (it == m_scans.end())
        return true;
    it->second.own = identitySpec(it->second.own.modelId);
    apply({scanId});
    return true;
}

// ---- Gruppen

const RegistrationGroup* RegistrationManager::group(const QString& id) const
{
    if (id.isEmpty())
        return nullptr;
    for (const auto& g : m_groups)
        if (g.id == id)
            return &g;
    return nullptr;
}

QString RegistrationManager::groupOf(const QString& scanId) const
{
    const ScanRegistration* r = registration(scanId);
    return r ? r->groupId : QString();
}

QStringList RegistrationManager::members(const QString& groupId) const
{
    QStringList out;
    for (const auto& [id, r] : m_scans)
        if (r.groupId == groupId)
            out << id;
    return out;
}

QString RegistrationManager::createGroup(const QString& name, const QStringList& scanIds)
{
    UndoStack::Scope undo(m_undo, QStringLiteral("registration"), QStringLiteral("Registriergruppe anlegen"));
    RegistrationGroup g;
    g.id = QStringLiteral("R%1").arg(++m_groupCounter, 4, 10, QLatin1Char('0'));
    g.name = name.trimmed().isEmpty() ? QStringLiteral("Gruppe %1").arg(m_groupCounter) : name.trimmed();
    g.transform = identitySpec(defaultModelId());
    m_groups.push_back(g);
    addToGroup(g.id, scanIds);
    emit changed();
    return g.id;
}

bool RegistrationManager::renameGroup(const QString& id, const QString& name)
{
    UndoStack::Scope undo(m_undo, QStringLiteral("registration"), QStringLiteral("Registriergruppe umbenennen"));
    for (auto& g : m_groups)
        if (g.id == id && !name.trimmed().isEmpty()) {
            g.name = name.trimmed();
            emit changed();
            return true;
        }
    return false;
}

// Setzt die Korrektur so, dass die wirksame Lage m * base ergibt, ohne die Gruppe zu beruecksichtigen.
void RegistrationManager::setOwnMatrix(ScanRegistration& r, const base::Matrix4d& m)
{
    std::vector<double> p;
    const ITransformModel* cur = model(r.own.modelId);
    if (cur && cur->fromMatrix(m, p)) {
        r.own.params = p;
        return;
    }
    const ITransformModel* fallback = model(defaultModelId());
    if (fallback && fallback->fromMatrix(m, p)) {
        r.own.modelId = fallback->id();
        r.own.params = p;
    }
}

void RegistrationManager::addToGroup(const QString& groupId, const QStringList& scanIds)
{
    UndoStack::Scope undo(m_undo, QStringLiteral("registration"), QStringLiteral("Scans zur Gruppe hinzufügen"));
    const RegistrationGroup* g = group(groupId);
    if (!g)
        return;
    const base::Matrix4d gm = matrixOf(g->transform);
    for (const QString& id : scanIds) {
        ScanRegistration& r = ensure(id);
        if (r.groupId == groupId)
            continue;
        const base::Matrix4d eff = effective(id);           // Lage vor dem Wechsel
        r.groupId = groupId;
        // Die Lage soll gleich bleiben: eff = gm * own' * base  ->  own' = gm^-1 * eff * base^-1
        setOwnMatrix(r, gm.inverse() * eff * r.base.inverse());
    }
    apply(scanIds);
}

void RegistrationManager::removeFromGroup(const QStringList& scanIds)
{
    UndoStack::Scope undo(m_undo, QStringLiteral("registration"), QStringLiteral("Scans aus Gruppe entfernen"));
    for (const QString& id : scanIds) {
        auto it = m_scans.find(id);
        if (it == m_scans.end() || it->second.groupId.isEmpty())
            continue;
        const base::Matrix4d eff = effective(id);
        it->second.groupId.clear();
        setOwnMatrix(it->second, eff * it->second.base.inverse());
    }
    apply(scanIds);
}

bool RegistrationManager::removeGroup(const QString& id)
{
    UndoStack::Scope undo(m_undo, QStringLiteral("registration"), QStringLiteral("Registriergruppe auflösen"));
    if (!group(id))
        return false;
    removeFromGroup(members(id));
    m_groups.erase(std::remove_if(m_groups.begin(), m_groups.end(), [&](const RegistrationGroup& g) { return g.id == id; }),
                   m_groups.end());
    emit changed();
    return true;
}

bool RegistrationManager::setGroupTransform(const QString& groupId, const TransformSpec& spec)
{
    if (isGroupFixed(groupId))
        return false;
    for (const QString& id : members(groupId))
        if (isScanFixed(id))
            return false;
    UndoStack::Scope undo(m_undo, QStringLiteral("registration"), QStringLiteral("Gruppentransformation ändern"), QStringLiteral("reg.group.") + groupId);
    for (auto& g : m_groups)
        if (g.id == groupId) {
            g.transform = spec;
            apply(members(groupId));
            return true;
        }
    return false;
}

void RegistrationManager::bakeGroup(const QString& groupId)
{
    UndoStack::Scope undo(m_undo, QStringLiteral("registration"), QStringLiteral("Gruppentransformation übergeben"));
    RegistrationGroup* g = nullptr;
    for (auto& x : m_groups)
        if (x.id == groupId)
            g = &x;
    if (!g)
        return;
    const base::Matrix4d gm = matrixOf(g->transform);
    for (const QString& id : members(groupId)) {
        ScanRegistration& r = m_scans[id];
        setOwnMatrix(r, gm * matrixOf(r.own));
    }
    g->transform = identitySpec(g->transform.modelId);
    apply(members(groupId));
}

// ---- Projekt

std::vector<ScanRegistration> RegistrationManager::allScans() const
{
    std::vector<ScanRegistration> v;
    for (const auto& [id, r] : m_scans)
        v.push_back(r);
    return v;
}

void RegistrationManager::restore(std::vector<ScanRegistration> scans, std::vector<RegistrationGroup> groups, int groupCounter)
{
    m_scans.clear();
    for (auto& r : scans)
        m_scans[r.scanId] = std::move(r);
    m_groups = std::move(groups);
    m_groupCounter = groupCounter;
    emit changed();          // ohne applied(): die gespeicherten Matrizen sind schon wirksam
}

RegistrationManager::Snapshot RegistrationManager::snapshot() const
{
    Snapshot s;
    s.scans = allScans();
    s.groups = m_groups;
    return s;
}

void RegistrationManager::restoreSnapshot(const Snapshot& snap)
{
    // Scans, die im Schnappschuss keine Registrierung hatten, kehren auf ihre Importlage zurueck.
    std::map<QString, base::Matrix4d> revert;
    for (const auto& [id, r] : m_scans) {
        bool found = false;
        for (const auto& x : snap.scans)
            found = found || x.scanId == id;
        if (!found)
            revert[id] = r.base;
    }
    m_scans.clear();
    for (const auto& r : snap.scans)
        m_scans[r.scanId] = r;
    m_groups = snap.groups;
    for (const auto& [id, r] : m_scans)
        m_transforms.set(id, effective(id));
    for (const auto& [id, base] : revert)
        m_transforms.set(id, base);
    emit applied();
    emit changed();
}

void RegistrationManager::clear()
{
    m_scans.clear();
    m_groups.clear();
    m_groupCounter = 0;
    emit changed();
}

void RegistrationManager::forgetScan(const QString& scanId)
{
    if (m_scans.erase(scanId))
        emit changed();
}

}  // namespace pc::core
