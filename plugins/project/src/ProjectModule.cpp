#include "ProjectModule.h"
#include <algorithm>
#include <pc/core/ApplicationContext.h>
#include <pc/core/ResidencyControl.h>
#include <QStandardPaths>
#include <QTimer>
#include <QUuid>
#include <pc/io/ProjectStore.h>
#include <QCheckBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QVBoxLayout>
#include <QFileDialog>
#include <QFileInfo>
#include <QLocale>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <QUuid>
#include <filesystem>
#include <map>
#include <set>

using namespace pc;

namespace {

std::filesystem::path toPath(const QString& s)
{
    return std::filesystem::path(s.toStdWString());
}

QString fromStd(const std::string& s)
{
    return QString::fromStdString(s);
}

// Ordner der Octree-Dateien zu einer Projektdatei: <name>.pcplod neben der .pcp.
QString lodDirName(const QString& file)
{
    return QFileInfo(file).completeBaseName() + QStringLiteral(".pcplod");
}

// Rechnet den Fortschritt eines Teilschritts auf einen Bereich des Gesamtbalkens um.
class ScaledSink : public core::ProgressSink {
public:
    ScaledSink(core::ProgressSink& base, int lo, int hi) : m_base(base), m_lo(lo), m_hi(hi) {}
    void report(int percent) override { m_base.report(m_lo + (m_hi - m_lo) * percent / 100); }
    bool isCancelled() const override { return m_base.isCancelled(); }
private:
    core::ProgressSink& m_base;
    int m_lo, m_hi;
};

io::ProjectData collect(core::ApplicationContext& ctx, const QString& file)
{
    io::ProjectData d;
    const core::Project& p = ctx.project();
    d.projectId = p.projectId.toStdString();
    d.name = p.name.toStdString();
    d.coordinateSystem = p.coordinateSystem.toStdString();
    d.stationCounter = ctx.stations().counter();
    d.datasetCounter = ctx.data().counter();
    d.treeCounter = ctx.tree().counter();
    d.viewCounter = ctx.views().counter();
    for (const core::SavedView& v : ctx.views().views()) {
        io::ViewRecord r;
        r.id = v.id.toStdString();
        r.name = v.name.toStdString();
        r.box = v.box;
        r.yaw = v.yaw;
        r.group = v.groupId.toStdString();
        d.views.push_back(std::move(r));
    }
    d.viewGroupCounter = ctx.views().groupCounter();
    for (const core::ViewGroup& g : ctx.views().groups()) {
        io::ViewGroupRecord r;
        r.id = g.id.toStdString();
        r.name = g.name.toStdString();
        d.viewGroups.push_back(std::move(r));
    }
    for (const core::TreeNode& n : ctx.tree().userNodes()) {
        io::TreeNodeRecord r;
        r.id = n.id.toStdString();
        r.parentId = n.parentId.toStdString();
        r.kind = n.kind == core::NodeKind::Object ? 1 : 0;
        r.category = static_cast<int>(n.category);
        r.name = n.name.toStdString();
        r.objectId = n.objectId.toStdString();
        d.tree.push_back(std::move(r));
    }

    for (const core::ScanStation& s : ctx.stations().stations()) {
        io::StationRecord r;
        r.internalId = s.internalId.toStdString();
        r.sourceId = s.sourceId.toStdString();
        r.sourceName = s.sourceName.toStdString();
        r.sourceFile = s.sourceFile.toStdString();
        r.position = {s.position[0], s.position[1], s.position[2]};
        r.hasPosition = s.hasPosition;
        r.r = s.color.r; r.g = s.color.g; r.b = s.color.b;
        r.visible = s.visible;
        for (const QString& id : s.scanIds)
            r.scanIds.push_back(id.toStdString());
        r.panorama.assign(s.panorama.begin(), s.panorama.end());
        r.panoramaFormat = s.panoramaFormat.toStdString();
        r.panoramaEnhanced.assign(s.panoramaEnhanced.begin(), s.panoramaEnhanced.end());
        r.panoramaEnhancedFormat = s.panoramaEnhancedFormat.toStdString();
        r.panoramaEnhancedInfo = s.panoramaEnhancedInfo.toStdString();
        r.panoramaShown = s.panoramaShown;
        r.panoCacheW = s.panoCacheW; r.panoCacheH = s.panoCacheH;
        r.panoCacheSig = s.panoCacheSig.toStdString();
        r.panoCacheIntensity.assign(s.panoCacheIntensity.begin(), s.panoCacheIntensity.end());
        r.panoCacheDepth.assign(s.panoCacheDepth.begin(), s.panoCacheDepth.end());
        d.stations.push_back(std::move(r));
    }
    for (const core::PointCloudDataset& ds : ctx.data().datasets()) {
        io::DatasetRecord r;
        r.id = ds.datasetId.toStdString();
        r.displayName = ds.displayName.toStdString();
        r.sourceFile = ds.sourceFile.toStdString();
        r.sourceFormat = ds.sourceFormat.toStdString();
        r.pointCount = ds.pointCount;
        r.visible = ds.visible;
        if (!ds.resident)
            r.chunks = ds.chunks;      // geteilte Zeiger, keine Kopie der Punkte (Speicherkopie eines Octrees nicht)
        if (ds.octree)
            r.lodFile = (lodDirName(file) + QStringLiteral("/") + ds.datasetId + QStringLiteral(".pfo")).toStdString();
        d.datasets.push_back(std::move(r));
    }
    for (const core::ScanRegistration& r : ctx.registration().allScans()) {
        io::RegistrationRecord rec;
        rec.scanId = r.scanId.toStdString();
        for (int i = 0; i < 16; ++i)
            rec.base[static_cast<size_t>(i)] = r.base.data()[i];
        rec.model = r.own.modelId.toStdString();
        rec.params = r.own.params;
        rec.group = r.groupId.toStdString();
        rec.keepHorizontal = r.keepHorizontal;
        d.regScans.push_back(std::move(rec));
    }
    for (const core::RegistrationGroup& g : ctx.registration().groups()) {
        io::RegistrationGroupRecord rec;
        rec.id = g.id.toStdString();
        rec.name = g.name.toStdString();
        rec.model = g.transform.modelId.toStdString();
        rec.params = g.transform.params;
        d.regGroups.push_back(std::move(rec));
    }
    d.regGroupCounter = ctx.registration().groupCounter();
    for (const core::TargetTemplate& t : ctx.targets().templates()) {
        io::TargetTemplateRecord rec;
        rec.id = t.id.toStdString();
        rec.name = t.name.toStdString();
        rec.imageFormat = t.imageFormat.toStdString();
        rec.image.assign(reinterpret_cast<const uint8_t*>(t.image.constData()),
                         reinterpret_cast<const uint8_t*>(t.image.constData()) + t.image.size());
        rec.centerX = t.centerX; rec.centerY = t.centerY;
        rec.squarePx = t.squarePx; rec.squareM = t.squareM;
        rec.hasNumberRect = t.hasNumberRect;
        rec.numX = t.numX; rec.numY = t.numY; rec.numW = t.numW; rec.numH = t.numH;
        d.templates.push_back(std::move(rec));
    }
    d.templateCounter = ctx.targets().counter();
    for (const core::DetectedTarget& t : ctx.targets().targets()) {
        io::DetectedTargetRecord r;
        r.id = t.id.toStdString(); r.number = t.number.toStdString(); r.stationId = t.stationId.toStdString();
        r.scanId = t.scanId.toStdString(); r.templateId = t.templateId.toStdString();
        for (int k = 0; k < 3; ++k) { r.local[k] = t.local[k]; r.normal[k] = t.normal[k]; }
        r.score = t.score; r.byPoints = t.byPoints; r.byCamera = t.byCamera; r.hasPlane = t.hasPlane;
        r.deviationM = t.deviationM; r.rangeM = t.rangeM; r.planeRmsM = t.planeRmsM;
        d.targets.push_back(std::move(r));
        if (!t.visible)
            d.hiddenTargets.push_back(t.id.toStdString());
    }
    d.targetCounter = ctx.targets().targetCounter();
    for (const core::ControlPoint& c : ctx.controlPoints().points()) {
        io::ControlPointRecord r;
        r.number = c.number.toStdString(); r.description = c.description.toStdString();
        r.x = c.x; r.y = c.y; r.z = c.z; r.active = c.active;
        r.role = c.role == core::ControlRole::Check ? 1 : 0;
        d.controlPoints.push_back(std::move(r));
    }
    for (const core::Report& rep : ctx.reports().reports()) {
        io::ReportRecord r;
        r.id = rep.id.toStdString(); r.name = rep.name.toStdString(); r.kind = rep.kind.toStdString(); r.created = rep.created.toStdString();
        r.pdf.assign(reinterpret_cast<const uint8_t*>(rep.pdf.constData()), reinterpret_cast<const uint8_t*>(rep.pdf.constData()) + rep.pdf.size());
        d.reports.push_back(std::move(r));
    }
    d.reportCounter = ctx.reports().counter();
    for (const core::Section& s : ctx.sections().sections()) {
        io::SectionRecord r;
        r.id = s.id.toStdString(); r.name = s.name.toStdString();
        r.kind = s.kind; r.z = s.z; r.width = s.width; r.visible = s.visible;
        r.hasExtent = s.hasExtent; r.x0 = s.x0; r.x1 = s.x1; r.y0 = s.y0; r.y1 = s.y1;
        r.cx = s.cx; r.cy = s.cy; r.azimuth = s.azimuth; r.u0 = s.u0; r.u1 = s.u1; r.z0 = s.z0; r.z1 = s.z1;
        d.sections.push_back(std::move(r));
        if (s.flipped)
            d.flippedSections.push_back(s.id.toStdString());
    }
    d.sectionCounter = ctx.sections().counter();
    d.trashLog = ctx.trashLog().toJson().toStdString();
    for (const core::CadLine& l : ctx.cad().lines()) {
        io::CadLineRecord r;
        r.id = l.id.toStdString(); r.name = l.name.toStdString(); r.layer = l.layer.toStdString(); r.sectionId = l.sectionId.toStdString();
        r.closed = l.closed; r.automatic = l.automatic;
        for (const auto& p : l.pts)
            r.pts.insert(r.pts.end(), {p[0], p[1], p[2]});
        d.cadLines.push_back(std::move(r));
    }
    d.cadCounter = ctx.cad().counter();
    for (const core::CoordinateSystem& c : ctx.coordinateSystems().userSystems()) {
        io::CoordinateSystemRecord r;
        r.id = c.id.toStdString(); r.name = c.name.toStdString();
        r.ox = c.ox; r.oy = c.oy; r.oz = c.oz; r.yawDeg = c.yawDeg; r.pitchDeg = c.pitchDeg; r.rollDeg = c.rollDeg; r.automatic = c.automatic;
        d.coordinateSystems.push_back(std::move(r));
    }
    d.coordinateSystemCounter = ctx.coordinateSystems().counter();
    d.activeCoordinateSystem = ctx.coordinateSystems().activeId().toStdString();
    for (const QString& n : ctx.controlPoints().excluded())
        d.excludedPoints.push_back(n.toStdString());
    for (const auto& s : ctx.controlPoints().sigmas())
        d.pointSigmas.emplace_back(s.first.toStdString(), s.second);
    for (const QString& id : ctx.registration().fixedScans())
        d.regFixedScans.push_back(id.toStdString());
    for (const core::RegistrationGroup& g : ctx.registration().groups())
        if (g.fixed)
            d.regFixedGroups.push_back(g.id.toStdString());
    for (const auto& [scanId, m] : ctx.transforms().all()) {
        io::TransformRecord t;
        t.scanId = scanId.toStdString();
        for (int i = 0; i < 16; ++i)
            t.matrix[static_cast<size_t>(i)] = m.data()[i];
        d.transforms.push_back(std::move(t));
    }
    return d;
}

// projectDir: Ordner der Projektdatei. Octree-Dateien, die fehlen oder nicht lesbar sind, werden in warnings gemeldet;
// der Datensatz bleibt dann ohne Punkte im Projekt (die Metadaten bleiben erhalten).
void apply(core::ApplicationContext& ctx, io::ProjectData&& d, const QString& projectDir, QStringList& warnings)
{
    core::Project& p = ctx.project();
    p.projectId = fromStd(d.projectId);
    p.name = fromStd(d.name);
    p.coordinateSystem = fromStd(d.coordinateSystem);
    p.formatVersion = d.formatVersion;

    std::vector<core::ScanStation> stations;
    for (const io::StationRecord& r : d.stations) {
        core::ScanStation s;
        s.internalId = fromStd(r.internalId);
        s.sourceId = fromStd(r.sourceId);
        s.sourceName = fromStd(r.sourceName);
        s.sourceFile = fromStd(r.sourceFile);
        s.position = base::Vec3d(r.position[0], r.position[1], r.position[2]);
        s.hasPosition = r.hasPosition;
        s.color = {r.r, r.g, r.b};
        s.visible = r.visible;
        for (const std::string& id : r.scanIds)
            s.scanIds << fromStd(id);
        s.panorama = QByteArray(reinterpret_cast<const char*>(r.panorama.data()), static_cast<qsizetype>(r.panorama.size()));
        s.panoramaFormat = fromStd(r.panoramaFormat);
        s.panoramaEnhanced = QByteArray(reinterpret_cast<const char*>(r.panoramaEnhanced.data()), static_cast<qsizetype>(r.panoramaEnhanced.size()));
        s.panoramaEnhancedFormat = fromStd(r.panoramaEnhancedFormat);
        s.panoramaEnhancedInfo = fromStd(r.panoramaEnhancedInfo);
        s.panoramaShown = (!s.panoramaEnhanced.isEmpty() && r.panoramaShown == 1) ? 1 : 0;
        s.panoCacheW = r.panoCacheW; s.panoCacheH = r.panoCacheH;
        s.panoCacheSig = fromStd(r.panoCacheSig);
        s.panoCacheIntensity = QByteArray(reinterpret_cast<const char*>(r.panoCacheIntensity.data()), static_cast<qsizetype>(r.panoCacheIntensity.size()));
        s.panoCacheDepth = QByteArray(reinterpret_cast<const char*>(r.panoCacheDepth.data()), static_cast<qsizetype>(r.panoCacheDepth.size()));
        stations.push_back(std::move(s));
    }
    ctx.stations().restore(std::move(stations), d.stationCounter);

    std::vector<std::pair<QString, base::Matrix4d>> transforms;
    for (const io::TransformRecord& t : d.transforms) {
        base::Matrix4d m;
        for (int i = 0; i < 16; ++i)
            m.data()[i] = t.matrix[static_cast<size_t>(i)];
        transforms.emplace_back(fromStd(t.scanId), m);
    }
    ctx.transforms().restore(transforms);

    // Projektbaum vor den Datensaetzen: datasetsReset gleicht ihn danach mit den Datensaetzen ab
    // (Dateien im Format 1 haben keinen Baum, dann entsteht er aus den Datensaetzen).
    std::vector<core::TreeNode> treeNodes;
    for (const io::TreeNodeRecord& r : d.tree) {
        core::TreeNode n;
        n.id = fromStd(r.id);
        n.parentId = fromStd(r.parentId);
        n.kind = r.kind == 1 ? core::NodeKind::Object : core::NodeKind::Folder;
        n.category = r.category == 1 ? core::Category::Cad
                   : r.category == 2 ? core::Category::Bim : core::Category::PointCloud;
        n.name = fromStd(r.name);
        n.objectId = fromStd(r.objectId);
        treeNodes.push_back(std::move(n));
    }
    ctx.tree().restore(std::move(treeNodes), d.treeCounter);
    {
        std::vector<core::SavedView> views;
        for (const io::ViewRecord& r : d.views) {
            core::SavedView v;
            v.id = fromStd(r.id);
            v.name = fromStd(r.name);
            v.box = r.box;
            v.yaw = r.yaw;
            v.groupId = fromStd(r.group);
            views.push_back(std::move(v));
        }
        std::vector<core::ViewGroup> groups;
        for (const io::ViewGroupRecord& r : d.viewGroups) {
            core::ViewGroup g;
            g.id = fromStd(r.id);
            g.name = fromStd(r.name);
            groups.push_back(std::move(g));
        }
        ctx.views().restore(std::move(views), d.viewCounter, std::move(groups), d.viewGroupCounter);      // danach: Gesamt
    }

    // Als Letztes: meldet datasetsReset, der Viewer baut die Szene aus Standpunkten und Daten neu auf.
    std::vector<core::PointCloudDataset> datasets;
    for (io::DatasetRecord& r : d.datasets) {
        core::PointCloudDataset ds;
        ds.datasetId = fromStd(r.id);
        ds.displayName = fromStd(r.displayName);
        ds.sourceFile = fromStd(r.sourceFile);
        ds.sourceFormat = fromStd(r.sourceFormat);
        ds.pointCount = r.pointCount;
        ds.visible = r.visible;
        ds.chunks = std::move(r.chunks);
        if (!r.lodFile.empty()) {
            const QString full = QDir(projectDir).filePath(fromStd(r.lodFile));
            std::string err;
            ds.octree = core::OctreeFile::open(toPath(full), &err, /*temporary=*/false);
            if (!ds.octree)
                warnings << QStringLiteral("%1: %2").arg(QDir::toNativeSeparators(full), fromStd(err));
            else {
                // Der Standpunktindex der Punkte muss zur Reihenfolge der Standpunkte dieses Projekts passen
                for (size_t si = 0; si < d.stations.size(); ++si)
                    for (const std::string& sid : d.stations[si].scanIds)
                        if (sid == r.id)
                            ds.octree->setUniformStation(static_cast<uint32_t>(si));
            }
        }
        datasets.push_back(std::move(ds));
    }
    // Datenhaltung: je nach Rechner und Einstellung werden Octrees komplett in den Speicher geladen (vor der Anzeige,
    // damit der Viewer die Szene nur einmal aufbaut).
    const bool background = ctx.settings().boolValue(QStringLiteral("memory/backgroundLoad"));
    if (ctx.windowHost() && !background) {
        const std::vector<bool> plan = core::residencyPlan(ctx.settings(), datasets);
        bool any = false;
        for (size_t i = 0; i < plan.size(); ++i)
            any = any || (plan[i] && datasets[i].octree);
        if (any) {
            std::string err;
            ctx.windowHost()->runWithProgress(QStringLiteral("Lade Punktdaten in den Arbeitsspeicher …"),
                [&](core::ProgressSink& progress) { core::loadResident(datasets, plan, progress, &err); });
        }
    }
    ctx.data().restore(std::move(datasets), d.datasetCounter);      // loescht auch die Registrierungen
    if (background)             // sofort arbeiten: erst aus den Octrees anzeigen, den Speicher danach im Hintergrund fuellen
        QTimer::singleShot(0, &ctx.data(), [&ctx] { core::applyResidencyInBackground(ctx); });

    std::vector<core::ScanRegistration> regs;
    for (const io::RegistrationRecord& r : d.regScans) {
        core::ScanRegistration s;
        s.scanId = fromStd(r.scanId);
        for (int i = 0; i < 16; ++i)
            s.base.data()[i] = r.base[static_cast<size_t>(i)];
        s.own.modelId = fromStd(r.model);
        s.own.params = r.params;
        s.groupId = fromStd(r.group);
        s.keepHorizontal = r.keepHorizontal;
        regs.push_back(std::move(s));
    }
    std::vector<core::RegistrationGroup> regGroups;
    for (const io::RegistrationGroupRecord& g : d.regGroups) {
        core::RegistrationGroup x;
        x.id = fromStd(g.id);
        x.name = fromStd(g.name);
        x.transform.modelId = fromStd(g.model);
        x.transform.params = g.params;
        regGroups.push_back(std::move(x));
    }
    for (const std::string& id : d.regFixedScans)
        for (core::ScanRegistration& s : regs)
            if (s.scanId == fromStd(id))
                s.fixed = true;
    for (const std::string& id : d.regFixedGroups)
        for (core::RegistrationGroup& g : regGroups)
            if (g.id == fromStd(id))
                g.fixed = true;
    // Festgehaltene Scans ohne eigene Registrierung (z. B. nie bewegte Referenzscans, alter Zwischenstand "reg_reference")
    QStringList fixedWithoutRecord;
    for (const std::string& id : d.regFixedScans) {
        bool has = false;
        for (const core::ScanRegistration& s : regs)
            has = has || s.scanId == fromStd(id);
        if (!has && ctx.data().dataset(fromStd(id)))
            fixedWithoutRecord << fromStd(id);
    }
    ctx.registration().restore(std::move(regs), std::move(regGroups), d.regGroupCounter);
    ctx.registration().restoreFixed(fixedWithoutRecord);

    std::vector<core::TargetTemplate> templates;
    for (const io::TargetTemplateRecord& r : d.templates) {
        core::TargetTemplate t;
        t.id = fromStd(r.id);
        t.name = fromStd(r.name);
        t.imageFormat = fromStd(r.imageFormat);
        t.image = QByteArray(reinterpret_cast<const char*>(r.image.data()), static_cast<qsizetype>(r.image.size()));
        t.centerX = r.centerX; t.centerY = r.centerY;
        t.squarePx = r.squarePx; t.squareM = r.squareM;
        t.hasNumberRect = r.hasNumberRect;
        t.numX = r.numX; t.numY = r.numY; t.numW = r.numW; t.numH = r.numH;
        templates.push_back(std::move(t));
    }
    ctx.targets().restore(std::move(templates), d.templateCounter);
    std::vector<core::DetectedTarget> detected;
    for (const io::DetectedTargetRecord& r : d.targets) {
        core::DetectedTarget t;
        t.id = fromStd(r.id); t.number = fromStd(r.number); t.stationId = fromStd(r.stationId);
        t.scanId = fromStd(r.scanId); t.templateId = fromStd(r.templateId);
        for (int k = 0; k < 3; ++k) { t.local[k] = r.local[k]; t.normal[k] = r.normal[k]; }
        t.score = r.score; t.byPoints = r.byPoints; t.byCamera = r.byCamera; t.hasPlane = r.hasPlane;
        t.deviationM = r.deviationM; t.rangeM = r.rangeM; t.planeRmsM = r.planeRmsM;
        for (const std::string& h : d.hiddenTargets)
            if (fromStd(h) == t.id)
                t.visible = false;
        detected.push_back(std::move(t));
    }
    ctx.targets().restoreTargets(std::move(detected), d.targetCounter);
    std::vector<core::ControlPoint> control;
    for (const io::ControlPointRecord& r : d.controlPoints) {
        core::ControlPoint c;
        c.number = fromStd(r.number); c.description = fromStd(r.description);
        c.x = r.x; c.y = r.y; c.z = r.z; c.active = r.active;
        c.role = r.role == 1 ? core::ControlRole::Check : core::ControlRole::Transformation;
        control.push_back(std::move(c));
    }
    QStringList excluded;
    for (const std::string& n : d.excludedPoints)
        excluded << fromStd(n);
    core::ControlPointManager::SigmaList sigmas;
    for (const auto& s : d.pointSigmas)
        sigmas.emplace_back(fromStd(s.first), s.second);
    ctx.controlPoints().restore(std::move(control), excluded, std::move(sigmas));
    std::vector<core::Report> reports;
    for (const io::ReportRecord& r : d.reports) {
        core::Report rep;
        rep.id = fromStd(r.id); rep.name = fromStd(r.name); rep.kind = fromStd(r.kind); rep.created = fromStd(r.created);
        rep.pdf = QByteArray(reinterpret_cast<const char*>(r.pdf.data()), static_cast<qsizetype>(r.pdf.size()));
        reports.push_back(std::move(rep));
    }
    ctx.reports().restore(std::move(reports), d.reportCounter);
    {
        std::vector<core::Section> secs;
        for (const io::SectionRecord& r : d.sections) {
            core::Section s;
            s.id = fromStd(r.id); s.name = fromStd(r.name);
            s.kind = r.kind; s.z = r.z; s.width = r.width; s.visible = r.visible;
            s.hasExtent = r.hasExtent; s.x0 = r.x0; s.x1 = r.x1; s.y0 = r.y0; s.y1 = r.y1;
            s.cx = r.cx; s.cy = r.cy; s.azimuth = r.azimuth; s.u0 = r.u0; s.u1 = r.u1; s.z0 = r.z0; s.z1 = r.z1;
            s.flipped = std::find(d.flippedSections.begin(), d.flippedSections.end(), r.id) != d.flippedSections.end();
            secs.push_back(std::move(s));
        }
        ctx.sections().restore(std::move(secs), d.sectionCounter);
        ctx.trashLog().fromJson(QByteArray::fromStdString(d.trashLog));
    }
    {
        std::vector<core::CadLine> lines;
        for (const io::CadLineRecord& r : d.cadLines) {
            core::CadLine l;
            l.id = fromStd(r.id); l.name = fromStd(r.name); l.layer = fromStd(r.layer); l.sectionId = fromStd(r.sectionId);
            l.closed = r.closed; l.automatic = r.automatic;
            for (size_t i = 0; i + 2 < r.pts.size(); i += 3)
                l.pts.push_back({r.pts[i], r.pts[i + 1], r.pts[i + 2]});
            lines.push_back(std::move(l));
        }
        ctx.cad().restore(std::move(lines), d.cadCounter);
    }
    {
        std::vector<core::CoordinateSystem> css;
        for (const io::CoordinateSystemRecord& r : d.coordinateSystems) {
            core::CoordinateSystem c;
            c.id = fromStd(r.id); c.name = fromStd(r.name);
            c.ox = r.ox; c.oy = r.oy; c.oz = r.oz; c.yawDeg = r.yawDeg; c.pitchDeg = r.pitchDeg; c.rollDeg = r.rollDeg; c.automatic = r.automatic;
            css.push_back(std::move(c));
        }
        ctx.coordinateSystems().restore(std::move(css), d.coordinateSystemCounter, fromStd(d.activeCoordinateSystem));
    }
}

qint64 totalPoints(const core::ApplicationContext& ctx)
{
    qint64 n = 0;
    for (const auto& ds : ctx.data().datasets())
        n += ds.pointCount;
    return n;
}

}  // namespace

// Zuletzt benutzte Projekte (hoechstens 5, neueste zuerst) in QSettings "project/recent"; das Datei-Menue zeigt sie unten.
static void addRecentProject(const QString& file)
{
    QSettings settings("PointForge", "PointForge");
    const QString abs = QDir::cleanPath(QFileInfo(file).absoluteFilePath());
    QStringList list = settings.value("project/recent").toStringList();
    list.removeAll(abs);
    list.prepend(abs);
    while (list.size() > 5)
        list.removeLast();
    settings.setValue("project/recent", list);
}

static void removeRecentProject(const QString& file)
{
    QSettings settings("PointForge", "PointForge");
    QStringList list = settings.value("project/recent").toStringList();
    list.removeAll(QDir::cleanPath(QFileInfo(file).absoluteFilePath()));
    settings.setValue("project/recent", list);
}

bool ProjectModule::initialize(core::ApplicationContext& ctx)
{
    m_ctx = &ctx;
    core::registerResidencySettings(ctx.settings());
    resetState(ctx);
    // Geaenderte Datenhaltung sofort anwenden (Speicher laden oder freigeben).
    connect(&ctx.settings(), &core::SettingsRegistry::changed, this, [this, &ctx](const QString& key) {
        if (key == QStringLiteral("memory/mode") || key == QStringLiteral("memory/budgetGB"))
            QTimer::singleShot(0, this, [&ctx] { core::applyResidencyInBackground(ctx); });
    });

    // Jeder neue oder entfernte Datensatz markiert das Projekt als geaendert.
    auto markDirty = [this, &ctx] {
        if (m_applying) return;
        m_dirty = true;
        updateTitle(ctx);
    };
    connect(&ctx.targets(), &core::TargetManager::changed, this, markDirty);
    connect(&ctx.controlPoints(), &core::ControlPointManager::changed, this, markDirty);
    connect(&ctx.reports(), &core::ReportManager::changed, this, markDirty);
    connect(&ctx.sections(), &core::SectionManager::changed, this, markDirty);
    connect(&ctx.trashLog(), &core::TrashLog::changed, this, markDirty);
    connect(&ctx.coordinateSystems(), &core::CoordinateSystemManager::changed, this, markDirty);
    connect(&ctx.data(), &core::DataManager::datasetAdded, this, markDirty);
    connect(&ctx.data(), &core::DataManager::datasetRemoved, this, markDirty);
    connect(&ctx.data(), &core::DataManager::datasetVisibilityChanged, this, markDirty);
    connect(&ctx.data(), &core::DataManager::datasetClassesChanged, this, markDirty);
    connect(&ctx.registration(), &core::RegistrationManager::changed, this, markDirty);
    connect(&ctx.stations(), &core::ScanStationManager::changed, this, markDirty);
    connect(&ctx.views(), &core::ViewManager::listChanged, this, markDirty);   // Teilansicht angelegt, umbenannt, geloescht
    connect(&ctx.tree(), &core::ProjectTree::changed, this, markDirty);     // Ordner angelegt, verschoben, umbenannt

    if (ctx.windowHost()) {
        // Beim Schliessen des Fensters ungespeicherte Aenderungen abfragen.
        ctx.windowHost()->setCloseGuard([this, &ctx] { return confirmDiscard(ctx); });
    }
    return true;
}

void ProjectModule::registerCommands(core::CommandRegistry& reg)
{
    auto add = [&reg](const char* id, const char* title, const char* menu, const char* shortcut, int order,
                      std::function<void(core::ApplicationContext&)> run,
                      std::function<bool(const core::ApplicationContext&)> enabled = {},
                      QStringList aliases = {}, std::vector<core::CommandParam> params = {},
                      std::function<QString(core::ApplicationContext&, const core::CommandArgs&)> runArgs = {}) {
        core::CommandDescriptor c;
        c.aliases = std::move(aliases);
        c.params = std::move(params);
        c.executeArgs = std::move(runArgs);
        c.id = QString::fromLatin1(id);
        c.title = QString::fromUtf8(title);
        c.menuPath = QString::fromUtf8(menu);
        c.shortcut = QString::fromLatin1(shortcut);
        c.ribbonTab = QStringLiteral("home");
        c.ribbonGroup = QStringLiteral("Projekt");
        c.order = order;
        c.aiCallable = false;
        c.execute = std::move(run);
        c.isEnabled = std::move(enabled);
        reg.registerCommand(std::move(c));
    };
    const auto hasData = [](const core::ApplicationContext& ctx) { return !ctx.data().datasets().empty(); };

    // Bearbeiten: Rueckgaengig/Wiederherstellen (gemeinsamer Verlauf, siehe core::UndoStack)
    {
        auto addEdit = [&reg](const char* id, const char* title, const char* shortcut, int order, bool undo) {
            core::CommandDescriptor c;
            c.id = QString::fromLatin1(id);
            c.title = QString::fromUtf8(title);
            c.menuPath = QStringLiteral("Bearbeiten/") + c.title;
            c.shortcut = QString::fromLatin1(shortcut);
            c.ribbonTab = QStringLiteral("home");
            c.ribbonGroup = QStringLiteral("Bearbeiten");
            c.order = order;
            c.aiCallable = false;
            c.aliases = undo ? QStringList{QStringLiteral("undo"), QStringLiteral("z")} : QStringList{QStringLiteral("redo"), QStringLiteral("y")};
            c.tooltip = undo ? QStringLiteral("Letzte Änderung rückgängig machen") : QStringLiteral("Rückgängig gemachte Änderung wiederherstellen");
            c.isEnabled = [undo](const core::ApplicationContext& ctx) { return undo ? ctx.undo().canUndo() : ctx.undo().canRedo(); };
            c.execute = [undo](core::ApplicationContext& ctx) {
                const QString text = undo ? ctx.undo().undoText() : ctx.undo().redoText();
                const bool ok = undo ? ctx.undo().undo() : ctx.undo().redo();
                if (ok && ctx.windowHost())
                    ctx.windowHost()->showStatusMessage(QStringLiteral("%1: %2").arg(undo ? QStringLiteral("Rückgängig") : QStringLiteral("Wiederhergestellt"), text));
            };
            reg.registerCommand(std::move(c));
        };
        addEdit("edit.undo", "Rückgängig", "Ctrl+Z", 5, true);
        addEdit("edit.redo", "Wiederherstellen", "Ctrl+Y", 6, false);
    }

    // Ausgewaehlte Scans loeschen (Auswahl im Viewer oder im Projektbrowser)
    {
        core::CommandDescriptor c;
        c.id = QStringLiteral("edit.deleteScans");
        c.title = QStringLiteral("Ausgewählte Scans löschen");
        c.tooltip = QStringLiteral("Löscht die gewählten Scans aus dem Projekt (nicht rückgängig zu machen)");
        c.menuPath = QStringLiteral("Bearbeiten/Ausgewählte Scans löschen");
        c.shortcut = QStringLiteral("Del");
        c.ribbonTab = QStringLiteral("home");
        c.ribbonGroup = QStringLiteral("Bearbeiten");
        c.order = 7;
        c.aiCallable = false;
        c.aliases = {QStringLiteral("delete")};
        c.isEnabled = [](const core::ApplicationContext& ctx) { return ctx.selection().count() > 0; };
        c.execute = [](core::ApplicationContext& ctx) {
            QStringList scans;
            for (const QString& sid : ctx.selection().stationList())
                if (const core::ScanStation* st = ctx.stations().station(sid))
                    for (const QString& id : st->scanIds)
                        if (!scans.contains(id))
                            scans << id;
            if (scans.isEmpty())
                return;
            QWidget* parent = ctx.windowHost() ? ctx.windowHost()->dialogParent() : nullptr;
            const auto answer = QMessageBox::question(
                parent, QStringLiteral("Scans löschen"),
                QStringLiteral("%1 Scan(s) aus dem Projekt löschen?\nDas lässt sich nicht rückgängig machen; die Quelldateien bleiben unberührt.")
                    .arg(scans.size()),
                QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel);
            if (answer != QMessageBox::Yes)
                return;
            ctx.selection().clear();
            for (const QString& id : scans)
                ctx.data().removeDataset(id);
            ctx.log(QStringLiteral("%1 Scan(s) gelöscht.").arg(scans.size()));
        };
        reg.registerCommand(std::move(c));
    }

    // Scan umbenennen (Befehlszeile und Skripte: scan.rename id=D0001 name="Scan 001"); der Name erscheint ueberall
    {
        core::CommandDescriptor c;
        c.id = QStringLiteral("scan.rename");
        c.title = QStringLiteral("Scan umbenennen");
        c.tooltip = QStringLiteral("Benennt einen Scan um (Parameter id und name). Im Projektbrowser geht es auch per Rechtsklick.");
        c.aiCallable = false;
        c.quickAccessAllowed = false;
        c.aliases = {QStringLiteral("rename")};
        c.execute = [](core::ApplicationContext& ctx) { ctx.log(QStringLiteral("Aufruf: scan.rename id=D0001 name=\"Neuer Name\"  (Im Projektbrowser: Rechtsklick > Umbenennen)")); };
        using P = core::CommandParam;
        c.params = {P{QStringLiteral("id"), P::Type::Text, QStringLiteral("Scan-ID (D0001)"), true},
                    P{QStringLiteral("name"), P::Type::Text, QStringLiteral("neuer Name"), true}};
        c.executeArgs = [](core::ApplicationContext& ctx, const core::CommandArgs& a) -> QString {
            const QString id = a.value(QStringLiteral("id")).toString().trimmed();
            const QString name = a.value(QStringLiteral("name")).toString().trimmed();
            if (name.isEmpty())
                return QStringLiteral("Der Name darf nicht leer sein.");
            if (!ctx.data().dataset(id))
                return QStringLiteral("Scan nicht gefunden: %1").arg(id);
            const core::TreeNode* node = ctx.tree().findObject(id);
            if (!node || !ctx.tree().rename(node->id, name))
                ctx.data().setDisplayName(id, name);            // nicht im Projektbaum: Anzeigename direkt setzen
            return {};
        };
        reg.registerCommand(std::move(c));
    }

    add("project.new", "Neues Projekt", "Datei/Neues Projekt", "Ctrl+N", 10,
        [this](core::ApplicationContext& ctx) { newProject(ctx); });
    add("project.open", "Projekt öffnen …", "Datei/Projekt öffnen …", "Ctrl+O", 11,
        [this](core::ApplicationContext& ctx) { openProject(ctx); });
    {   // ohne Menue- und Ribbon-Eintrag: das Datei-Menue ruft ihn fuer die zuletzt benutzten Projekte auf
        core::CommandDescriptor c;
        c.id = QStringLiteral("project.open.recent");
        c.title = QStringLiteral("Zuletzt benutztes Projekt öffnen");
        c.aliases = {QStringLiteral("openrecent")};
        c.quickAccessAllowed = false;
        c.aiCallable = false;
        c.execute = [](core::ApplicationContext& ctx) {
            ctx.log(QStringLiteral("Aufruf: openrecent file=\"C:\\Pfad\\Projekt.pcp\"  (Datei-Menü: die fünf zuletzt benutzten Projekte)"));
        };
        c.params = {{QStringLiteral("file"), core::CommandParam::Type::Text, QStringLiteral("Projektdatei (.pcp)"), true}};
        c.executeArgs = [this](core::ApplicationContext& ctx, const core::CommandArgs& a) -> QString {
            const QString file = a.value(QStringLiteral("file")).toString().trimmed();
            if (file.isEmpty() || !QFileInfo::exists(file)) {
                removeRecentProject(file);
                return QStringLiteral("Projektdatei nicht gefunden: %1").arg(file);
            }
            if (!confirmDiscard(ctx))
                return {};
            return loadFrom(ctx, file) ? QString() : QStringLiteral("Das Projekt konnte nicht geladen werden.");
        };
        reg.registerCommand(std::move(c));
    }
    add("project.save", "Projekt speichern", "Datei/Projekt speichern", "Ctrl+S", 12,
        [this](core::ApplicationContext& ctx) { saveProject(ctx, false); }, hasData);
    add("project.convert", "Für schwächere Rechner vorbereiten (Octree) …", "Datei/Für schwächere Rechner vorbereiten …", "", 14,
        [this](core::ApplicationContext& ctx) { convertToOctree(ctx); }, hasData);
    add("project.import", "PointForge-Projekt importieren …", "Datei/PointForge-Projekt importieren …", "", 15,
        [this](core::ApplicationContext& ctx) { importProject(ctx, QString(), false); }, {}, {QStringLiteral("importproject")},
        {{QStringLiteral("file"), core::CommandParam::Type::Text, QStringLiteral("Projektdatei (.pcp)"), true},
         {QStringLiteral("targets"), core::CommandParam::Type::Bool, QStringLiteral("Zielpunkte mitnehmen (Standard ja)"), false},
         {QStringLiteral("control"), core::CommandParam::Type::Bool, QStringLiteral("Sollkoordinaten ergänzen (Standard ja)"), false}},
        [this](core::ApplicationContext& ctx, const core::CommandArgs& a) -> QString {
            const QString file = a.value(QStringLiteral("file")).toString().trimmed();
            if (file.isEmpty() || !QFileInfo::exists(file))
                return QStringLiteral("Projektdatei nicht gefunden: %1").arg(file);
            m_importTargets = !a.contains(QStringLiteral("targets")) || a.value(QStringLiteral("targets")).toBool();
            m_importControl = !a.contains(QStringLiteral("control")) || a.value(QStringLiteral("control")).toBool();
            return importProject(ctx, file, true) ? QString() : QStringLiteral("Der Import ist fehlgeschlagen.");
        });
    add("project.saveas", "Speichern unter …", "Datei/Projekt speichern unter …", "Ctrl+Shift+S", 13,
        [this](core::ApplicationContext& ctx) { saveProject(ctx, true); }, hasData);
}

void ProjectModule::resetState(core::ApplicationContext& ctx)
{
    core::Project& p = ctx.project();
    p = core::Project{};
    p.projectId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    p.name = QStringLiteral("Unbenannt");
    m_file.clear();
    m_dirty = false;
    updateTitle(ctx);
}

void ProjectModule::updateTitle(core::ApplicationContext& ctx)
{
    if (!ctx.windowHost())
        return;
    ctx.windowHost()->setProjectTitle(ctx.project().name + (m_dirty ? QStringLiteral(" *") : QString()));
}

ProjectModule::Answer ProjectModule::askUnsaved(core::ApplicationContext& ctx)
{
    QWidget* parent = ctx.windowHost() ? ctx.windowHost()->dialogParent() : nullptr;
    QMessageBox box(QMessageBox::Question, QStringLiteral("PointForge"),
                    QStringLiteral("Das Projekt „%1“ hat ungespeicherte Änderungen.").arg(ctx.project().name),
                    QMessageBox::NoButton, parent);
    QPushButton* save = box.addButton(QStringLiteral("Speichern"), QMessageBox::AcceptRole);
    QPushButton* discard = box.addButton(QStringLiteral("Verwerfen"), QMessageBox::DestructiveRole);
    box.addButton(QStringLiteral("Abbrechen"), QMessageBox::RejectRole);
    box.setDefaultButton(save);
    box.exec();
    if (box.clickedButton() == save) return Answer::Save;
    if (box.clickedButton() == discard) return Answer::Discard;
    return Answer::Cancel;
}

bool ProjectModule::confirmDiscard(core::ApplicationContext& ctx)
{
    if (!m_dirty)
        return true;
    switch (askUnsaved(ctx)) {
    case Answer::Save:    return saveProject(ctx, false);
    case Answer::Discard: return true;
    default:              return false;
    }
}

bool ProjectModule::newProject(core::ApplicationContext& ctx)
{
    if (!confirmDiscard(ctx))
        return false;
    m_applying = true;
    ctx.transforms().clear();
    ctx.stations().clear();
    ctx.tree().clear();
    ctx.views().clear();
    ctx.targets().clear();
    ctx.controlPoints().clear();
    ctx.reports().clear();
    ctx.sections().clear();
    ctx.trashLog().clear();
    ctx.cad().clear();
    ctx.coordinateSystems().clear();
    ctx.data().clear();                // meldet datasetsReset, der Viewer wird leer
    m_applying = false;
    resetState(ctx);
    ctx.undo().clear();
    if (ctx.windowHost())
        ctx.windowHost()->showStatusMessage(QStringLiteral("Neues Projekt."));
    return true;
}

bool ProjectModule::openProject(core::ApplicationContext& ctx)
{
    if (!confirmDiscard(ctx))
        return false;
    QWidget* parent = ctx.windowHost() ? ctx.windowHost()->dialogParent() : nullptr;
    QSettings settings("PointForge", "PointForge");
    const QString file = QFileDialog::getOpenFileName(
        parent, QStringLiteral("Projekt öffnen"), settings.value("project/lastDir").toString(),
        QStringLiteral("PointForge-Projekte (*.pcp);;Alle Dateien (*)"));
    if (file.isEmpty())
        return false;
    settings.setValue("project/lastDir", QFileInfo(file).absolutePath());
    return loadFrom(ctx, file);
}

bool ProjectModule::loadFrom(core::ApplicationContext& ctx, const QString& file)
{
    QWidget* parent = ctx.windowHost() ? ctx.windowHost()->dialogParent() : nullptr;
    io::ProjectData data;
    std::string error;
    bool ok = false;
    const std::filesystem::path path = toPath(file);
    const bool finished = ctx.windowHost()->runWithProgress(
        QStringLiteral("Lade %1 …").arg(QFileInfo(file).fileName()),
        [&](core::ProgressSink& progress) { ok = io::ProjectStore().read(path, data, &error, &progress); });
    if (!finished) {
        ctx.windowHost()->showStatusMessage(QStringLiteral("Laden abgebrochen."));
        return false;
    }
    if (!ok) {
        QMessageBox::warning(parent, QStringLiteral("Projekt öffnen"),
                             QStringLiteral("%1 konnte nicht geladen werden.\n\n%2")
                                 .arg(QFileInfo(file).fileName(), fromStd(error)));
        if (!QFileInfo::exists(file))
            removeRecentProject(file);                  // Datei gibt es nicht mehr
        return false;
    }

    QStringList warnings;
    m_applying = true;
    apply(ctx, std::move(data), QFileInfo(file).absolutePath(), warnings);
    m_applying = false;
    ctx.undo().clear();
    if (!warnings.isEmpty()) {
        QMessageBox::warning(parent, QStringLiteral("Projekt öffnen"),
                             QStringLiteral("Zu folgenden Datensätzen fehlen die Octree-Dateien (Ordner „%1“ neben der "
                                            "Projektdatei). Ihre Punkte werden nicht angezeigt.\n\n%2")
                                 .arg(lodDirName(file), warnings.join(QLatin1Char('\n'))));
    }
    if (ctx.project().name.isEmpty())
        ctx.project().name = QFileInfo(file).completeBaseName();
    m_file = file;
    m_dirty = false;
    addRecentProject(file);
    updateTitle(ctx);
    ctx.windowHost()->showStatusMessage(
        QStringLiteral("%1: %2 Datensätze, %3 Punkte geladen.")
            .arg(QFileInfo(file).fileName())
            .arg(static_cast<int>(ctx.data().datasets().size()))
            .arg(QLocale().toString(totalPoints(ctx))));
    return true;
}

bool ProjectModule::importProject(core::ApplicationContext& ctx, const QString& givenFile, bool silent)
{
    QWidget* parent = ctx.windowHost() ? ctx.windowHost()->dialogParent() : nullptr;
    QString file = givenFile;
    QSettings settings("PointForge", "PointForge");
    if (file.isEmpty()) {
        file = QFileDialog::getOpenFileName(
            parent, QStringLiteral("PointForge-Projekt importieren"), settings.value("project/lastDir").toString(),
            QStringLiteral("PointForge-Projekte (*.pcp);;Alle Dateien (*)"));
        if (file.isEmpty())
            return false;
        settings.setValue("project/lastDir", QFileInfo(file).absolutePath());
    }
    if (m_file == file && !silent) {
        QMessageBox::information(parent, QStringLiteral("PointForge-Projekt importieren"),
                                 QStringLiteral("Das ist das offene Projekt. Bitte eine andere Projektdatei wählen."));
        return false;
    }

    io::ProjectData d;
    std::string error;
    bool ok = false;
    const bool finished = ctx.windowHost()->runWithProgress(
        QStringLiteral("Lese %1 …").arg(QFileInfo(file).fileName()),
        [&](core::ProgressSink& progress) { ok = io::ProjectStore().read(toPath(file), d, &error, &progress); });
    if (!finished) {
        ctx.windowHost()->showStatusMessage(QStringLiteral("Import abgebrochen."));
        return false;
    }
    if (!ok) {
        QMessageBox::warning(parent, QStringLiteral("PointForge-Projekt importieren"),
                             QStringLiteral("%1 konnte nicht gelesen werden.\n\n%2").arg(QFileInfo(file).fileName(), fromStd(error)));
        return false;
    }
    if (d.datasets.empty()) {
        QMessageBox::information(parent, QStringLiteral("PointForge-Projekt importieren"),
                                 QStringLiteral("Das Projekt enthält keine Scans."));
        return false;
    }

    auto nameOf = [](const io::DatasetRecord& r) {
        QString n = fromStd(r.displayName);
        if (n.isEmpty())
            n = QFileInfo(fromStd(r.sourceFile)).completeBaseName();
        return n.isEmpty() ? fromStd(r.id) : n;
    };

    // ---- Auswahl --------------------------------------------------------------------------------------------
    std::vector<bool> chosen(d.datasets.size(), true);
    bool doTargets = silent ? m_importTargets : true;
    bool doControl = silent ? m_importControl : true;
    if (!silent) {
        QDialog dlg(parent);
        dlg.setWindowTitle(QStringLiteral("PointForge-Projekt importieren"));
        auto* lay = new QVBoxLayout(&dlg);
        qint64 total = 0;
        for (const io::DatasetRecord& r : d.datasets)
            total += r.pointCount;
        auto* info = new QLabel(QStringLiteral("<b>%1</b><br>%2 Scans, %3 Punkte. Die Scans werden mit ihrer aktuellen Lage übernommen "
                                               "(die Registrierung des anderen Projekts gilt dort als Importlage).")
                                    .arg(QFileInfo(file).fileName().toHtmlEscaped())
                                    .arg(d.datasets.size())
                                    .arg(QLocale().toString(total)));
        info->setWordWrap(true);
        lay->addWidget(info);
        auto* list = new QListWidget;
        for (const io::DatasetRecord& r : d.datasets) {
            auto* it = new QListWidgetItem(QStringLiteral("%1 – %2 Punkte%3")
                                               .arg(nameOf(r), QLocale().toString(static_cast<qint64>(r.pointCount)),
                                                    r.lodFile.empty() ? QString() : QStringLiteral(" (Octree)")));
            it->setFlags(it->flags() | Qt::ItemIsUserCheckable);
            it->setCheckState(Qt::Checked);
            list->addItem(it);
        }
        lay->addWidget(list, 1);
        auto* row = new QHBoxLayout;
        auto* all = new QPushButton(QStringLiteral("Alle"));
        auto* none = new QPushButton(QStringLiteral("Keine"));
        row->addWidget(all);
        row->addWidget(none);
        row->addStretch(1);
        lay->addLayout(row);
        QObject::connect(all, &QPushButton::clicked, list, [list] {
            for (int i = 0; i < list->count(); ++i) list->item(i)->setCheckState(Qt::Checked);
        });
        QObject::connect(none, &QPushButton::clicked, list, [list] {
            for (int i = 0; i < list->count(); ++i) list->item(i)->setCheckState(Qt::Unchecked);
        });
        auto* cbT = new QCheckBox(QStringLiteral("Zielpunkte der Scans mitnehmen (%1 im Projekt)").arg(d.targets.size()));
        cbT->setChecked(true);
        cbT->setEnabled(!d.targets.empty());
        auto* cbC = new QCheckBox(QStringLiteral("Sollkoordinaten ergänzen (%1 im Projekt; vorhandene Nummern bleiben unverändert)").arg(d.controlPoints.size()));
        cbC->setChecked(true);
        cbC->setEnabled(!d.controlPoints.empty());
        lay->addWidget(cbT);
        lay->addWidget(cbC);
        auto* bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
        bb->button(QDialogButtonBox::Ok)->setText(QStringLiteral("Importieren"));
        QObject::connect(bb, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
        QObject::connect(bb, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
        lay->addWidget(bb);
        dlg.resize(560, 460);
        if (dlg.exec() != QDialog::Accepted)
            return false;
        for (int i = 0; i < list->count(); ++i)
            chosen[static_cast<size_t>(i)] = list->item(i)->checkState() == Qt::Checked;
        doTargets = cbT->isChecked();
        doControl = cbC->isChecked();
    }
    if (std::find(chosen.begin(), chosen.end(), true) == chosen.end())
        return false;

    // ---- Uebernehmen --------------------------------------------------------------------------------------------
    const QString projectDir = QFileInfo(file).absolutePath();
    std::map<std::string, std::array<double, 16>> effective;      // Lage je Datensatz im anderen Projekt
    for (const io::TransformRecord& t : d.transforms)
        effective[t.scanId] = t.matrix;
    std::map<std::string, bool> keepOf;
    for (const io::RegistrationRecord& r : d.regScans)
        keepOf[r.scanId] = r.keepHorizontal;

    std::map<std::string, QString> newStationOf;                  // interne Standpunkt-ID -> neue ID
    std::map<std::string, QString> newDatasetOf;                  // Datensatz-ID -> neue ID
    QStringList warnings, tiltScans;
    int nScans = 0;
    qint64 nPoints = 0;
    auto& stations = ctx.stations();

    for (size_t i = 0; i < d.datasets.size(); ++i) {
        if (!chosen[i])
            continue;
        io::DatasetRecord& r = d.datasets[i];
        const io::StationRecord* sr = nullptr;
        for (const io::StationRecord& s : d.stations)
            if (std::find(s.scanIds.begin(), s.scanIds.end(), r.id) != s.scanIds.end()) {
                sr = &s;
                break;
            }

        core::PointCloudDataset ds;
        ds.displayName = nameOf(r);
        ds.sourceFile = fromStd(r.sourceFile);
        ds.sourceFormat = fromStd(r.sourceFormat);
        ds.pointCount = r.pointCount;
        ds.visible = true;
        if (!r.lodFile.empty()) {
            const QString full = QDir(projectDir).filePath(fromStd(r.lodFile));
            std::string err;
            ds.octree = core::OctreeFile::open(toPath(full), &err, /*temporary=*/false);
            if (!ds.octree) {
                warnings << QStringLiteral("%1: %2 (Octree-Ordner „%3“ neben der Projektdatei nötig)")
                                .arg(ds.displayName, fromStd(err), lodDirName(file));
                continue;
            }
        } else {
            ds.chunks = std::move(r.chunks);
        }

        // Standpunkt anlegen (einmal je Standpunkt des anderen Projekts)
        QString stationId;
        if (sr) {
            auto it = newStationOf.find(sr->internalId);
            if (it != newStationOf.end()) {
                stationId = it->second;
            } else {
                stationId = stations.createStation(fromStd(sr->sourceId), sr->sourceName.empty() ? ds.displayName : fromStd(sr->sourceName),
                                                   fromStd(sr->sourceFile));
                if (sr->hasPosition)
                    stations.setPosition(stationId, base::Vec3d(sr->position[0], sr->position[1], sr->position[2]));
                if (!sr->panorama.empty())
                    stations.setPanorama(stationId, QByteArray(reinterpret_cast<const char*>(sr->panorama.data()), static_cast<qsizetype>(sr->panorama.size())),
                                         fromStd(sr->panoramaFormat));
                if (!sr->panoramaEnhanced.empty()) {
                    stations.setEnhancedPanorama(stationId,
                        QByteArray(reinterpret_cast<const char*>(sr->panoramaEnhanced.data()), static_cast<qsizetype>(sr->panoramaEnhanced.size())),
                        fromStd(sr->panoramaEnhancedFormat), fromStd(sr->panoramaEnhancedInfo));
                    stations.setPanoramaShown(stationId, sr->panoramaShown);
                }
                if (sr->panoCacheW > 0 && !sr->panoCacheIntensity.empty())
                    stations.setPanoCache(stationId, sr->panoCacheW, sr->panoCacheH, fromStd(sr->panoCacheSig),
                        QByteArray(reinterpret_cast<const char*>(sr->panoCacheIntensity.data()), static_cast<qsizetype>(sr->panoCacheIntensity.size())),
                        QByteArray(reinterpret_cast<const char*>(sr->panoCacheDepth.data()), static_cast<qsizetype>(sr->panoCacheDepth.size())));
                newStationOf[sr->internalId] = stationId;
            }
        } else {
            stationId = stations.createStation(QString(), ds.displayName, ds.sourceFile);
        }
        // Standpunktindex der Punkte an die Reihenfolge in diesem Projekt anpassen
        const uint32_t newIdx = static_cast<uint32_t>(std::max(0, stations.indexOf(stationId)));
        if (ds.octree) {
            if (!ds.octree->setUniformStation(newIdx))
                warnings << QStringLiteral("%1: Die Octree-Datei enthält mehrere Standpunkte; die Farbe nach Scan und die Zuordnung "
                                           "der Punkte zum Standpunkt können falsch sein.").arg(ds.displayName);
        } else {
            for (auto& c : ds.chunks)
                if (c)
                    c->stationIdx.assign(c->pointCount(), newIdx);
        }

        // Lage setzen, bevor der Datensatz da ist (damit die erste Anzeige stimmt); sie wird zur Importlage dieses Projekts
        const QString newId = ctx.data().nextId();
        const auto eff = effective.find(r.id);
        if (eff != effective.end()) {
            base::Matrix4d m;
            for (int k = 0; k < 16; ++k)
                m.data()[k] = eff->second[static_cast<size_t>(k)];
            ctx.transforms().set(newId, m);
        }
        const QString added = ctx.data().addDataset(std::move(ds));
        stations.assignScan(stationId, added);
        newDatasetOf[r.id] = added;
        const auto kp = keepOf.find(r.id);
        if (kp != keepOf.end() && !kp->second)
            tiltScans << added;
        ++nScans;
        nPoints += r.pointCount;
    }
    if (!tiltScans.isEmpty())
        ctx.registration().setKeepHorizontal(tiltScans, false);

    // Zielpunkte: Vorlagen suchen oder uebernehmen, dann die Ziele der uebernommenen Scans
    int nTargets = 0;
    if (doTargets && !newDatasetOf.empty()) {
        std::map<std::string, QString> templateMap;
        auto mapTemplate = [&](const std::string& srcId) -> QString {
            auto it = templateMap.find(srcId);
            if (it != templateMap.end())
                return it->second;
            QString result = fromStd(srcId);
            for (const io::TargetTemplateRecord& r : d.templates) {
                if (r.id != srcId)
                    continue;
                const QString name = fromStd(r.name);
                bool found = false;
                for (const core::TargetTemplate& t : ctx.targets().templates())
                    if (t.name == name && t.squareM == r.squareM && t.squarePx == r.squarePx) {
                        result = t.id;
                        found = true;
                        break;
                    }
                if (!found) {
                    core::TargetTemplate t;
                    t.name = name;
                    t.imageFormat = fromStd(r.imageFormat);
                    t.image = QByteArray(reinterpret_cast<const char*>(r.image.data()), static_cast<qsizetype>(r.image.size()));
                    t.centerX = r.centerX; t.centerY = r.centerY;
                    t.squarePx = r.squarePx; t.squareM = r.squareM;
                    t.hasNumberRect = r.hasNumberRect;
                    t.numX = r.numX; t.numY = r.numY; t.numW = r.numW; t.numH = r.numH;
                    result = ctx.targets().add(std::move(t));
                }
                break;
            }
            templateMap[srcId] = result;
            return result;
        };
        for (const io::DetectedTargetRecord& r : d.targets) {
            const auto ds = newDatasetOf.find(r.scanId);
            const auto st = newStationOf.find(r.stationId);
            if (ds == newDatasetOf.end() || st == newStationOf.end())
                continue;
            core::DetectedTarget t;
            t.number = fromStd(r.number);
            t.stationId = st->second;
            t.scanId = ds->second;
            t.templateId = r.templateId == core::manualTemplateId().toStdString() ? core::manualTemplateId() : mapTemplate(r.templateId);
            for (int k = 0; k < 3; ++k) { t.local[k] = r.local[k]; t.normal[k] = r.normal[k]; }
            t.score = r.score; t.byPoints = r.byPoints; t.byCamera = r.byCamera; t.hasPlane = r.hasPlane;
            t.deviationM = r.deviationM; t.rangeM = r.rangeM; t.planeRmsM = r.planeRmsM;
            ctx.targets().upsertTarget(std::move(t));
            ++nTargets;
        }
    }

    // Sollkoordinaten: nur Nummern, die es hier noch nicht gibt
    int nControl = 0;
    if (doControl) {
        for (const io::ControlPointRecord& r : d.controlPoints) {
            if (ctx.controlPoints().find(fromStd(r.number)))
                continue;
            core::ControlPoint c;
            c.number = fromStd(r.number); c.description = fromStd(r.description);
            c.x = r.x; c.y = r.y; c.z = r.z; c.active = r.active;
            c.role = r.role == 1 ? core::ControlRole::Check : core::ControlRole::Transformation;
            if (ctx.controlPoints().upsert(std::move(c)))
                ++nControl;
        }
    }

    const QString summary = QStringLiteral("%1: %2 Scans (%3 Punkte), %4 Zielpunkte, %5 Sollkoordinaten übernommen.")
                                .arg(QFileInfo(file).fileName()).arg(nScans).arg(QLocale().toString(nPoints)).arg(nTargets).arg(nControl);
    ctx.windowHost()->showStatusMessage(summary);
    ctx.log(summary);
    if (!warnings.isEmpty() && !silent)
        QMessageBox::warning(parent, QStringLiteral("PointForge-Projekt importieren"),
                             QStringLiteral("Nicht alles konnte übernommen werden:\n\n%1").arg(warnings.join(QLatin1Char('\n'))));
    else
        for (const QString& w : warnings)
            ctx.log(w);
    return nScans > 0;
}

bool ProjectModule::saveProject(core::ApplicationContext& ctx, bool saveAs)
{
    QString file = m_file;
    if (saveAs || file.isEmpty()) {
        QWidget* parent = ctx.windowHost() ? ctx.windowHost()->dialogParent() : nullptr;
        QSettings settings("PointForge", "PointForge");
        const QString startDir = settings.value("project/lastDir").toString();
        const QString suggestion = QDir(startDir).filePath(ctx.project().name + QStringLiteral(".pcp"));
        file = QFileDialog::getSaveFileName(parent, QStringLiteral("Projekt speichern"), suggestion,
                                            QStringLiteral("PointForge-Projekte (*.pcp)"));
        if (file.isEmpty())
            return false;
        if (QFileInfo(file).suffix().compare(QStringLiteral("pcp"), Qt::CaseInsensitive) != 0)
            file += QStringLiteral(".pcp");
        settings.setValue("project/lastDir", QFileInfo(file).absolutePath());
    }
    return saveTo(ctx, file);
}

bool ProjectModule::saveTo(core::ApplicationContext& ctx, const QString& file)
{
    QWidget* parent = ctx.windowHost() ? ctx.windowHost()->dialogParent() : nullptr;
    // Der Projektname folgt dem Dateinamen, solange er noch "Unbenannt" ist oder die Datei neu gewaehlt wurde.
    const QString baseName = QFileInfo(file).completeBaseName();
    if (file != m_file || ctx.project().name.isEmpty())
        ctx.project().name = baseName;

    const io::ProjectData data = collect(ctx, file);     // Punkte werden nicht kopiert, nur Zeiger
    std::string error;
    bool ok = false;
    const std::filesystem::path path = toPath(file);

    // Octree-Dateien (grosse Datensaetze) gehoeren in den Ordner <name>.pcplod neben der Projektdatei.
    struct LodJob { std::shared_ptr<core::OctreeFile> octree; std::filesystem::path target; };
    std::vector<LodJob> lodJobs;
    const QString lodDir = QDir(QFileInfo(file).absolutePath()).filePath(lodDirName(file));
    std::set<std::filesystem::path> keep;          // Dateinamen der noch gebrauchten Octree-Dateien
    for (const auto& ds : ctx.data().datasets()) {
        if (!ds.octree)
            continue;
        const auto target = toPath(QDir(lodDir).filePath(ds.datasetId + QStringLiteral(".pfo")));
        lodJobs.push_back({ds.octree, target});
        keep.insert(target.filename());
    }

    const bool finished = ctx.windowHost()->runWithProgress(
        QStringLiteral("Speichere %1 …").arg(QFileInfo(file).fileName()),
        [&](core::ProgressSink& progress) {
            const int lodShare = lodJobs.empty() ? 0 : 70;      // Kopieren der Octrees ist der grosse Teil
            for (size_t i = 0; i < lodJobs.size(); ++i) {
                if (progress.isCancelled())
                    return;
                std::string e;
                if (!lodJobs[i].octree->storeAt(lodJobs[i].target, &e)) {
                    error = e;
                    return;
                }
                progress.report(static_cast<int>(lodShare * (i + 1) / lodJobs.size()));
            }
            ScaledSink rest(progress, lodShare, 100);
            ok = io::ProjectStore().write(data, path, &error, &rest);
        });
    if (!finished) {
        ctx.windowHost()->showStatusMessage(QStringLiteral("Speichern abgebrochen."));
        return false;
    }
    if (!ok) {
        QMessageBox::warning(parent, QStringLiteral("Projekt speichern"),
                             QStringLiteral("%1 konnte nicht gespeichert werden.\n\n%2")
                                 .arg(QFileInfo(file).fileName(), fromStd(error)));
        return false;
    }
    // Octree-Dateien entfernter Datensaetze aus dem Projektordner loeschen (nur nach erfolgreichem Speichern).
    {
        std::error_code ec;
        const auto dir = toPath(lodDir);
        if (std::filesystem::is_directory(dir, ec)) {
            for (const auto& entry : std::filesystem::directory_iterator(dir, ec)) {
                if (entry.path().extension() == ".pfo" && !keep.count(entry.path().filename()))
                    std::filesystem::remove(entry.path(), ec);
                else if (entry.path().extension() == ".pfc") {          // Klassen zu einer Octree-Datei: D0001.pfo.pfc
                    auto base = entry.path();
                    base.replace_extension();
                    if (!keep.count(base.filename()))
                        std::filesystem::remove(entry.path(), ec);
                }
            }
        }
    }
    m_file = file;
    m_dirty = false;
    addRecentProject(file);
    updateTitle(ctx);
    ctx.windowHost()->showStatusMessage(
        QStringLiteral("Gespeichert: %1 (zusammen mit %2)")
            .arg(QDir::toNativeSeparators(file), baseName + QStringLiteral(".pcpdata")));
    return true;
}

// Wandelt Datensaetze, die nur im Speicher liegen (aeltere Projekte, kleine Importschwelle), in Octrees um. Danach legt das
// Speichern sie als Octree ab und das Projekt laesst sich auch auf Rechnern mit wenig Arbeitsspeicher oeffnen.
void ProjectModule::convertToOctree(core::ApplicationContext& ctx)
{
    struct Job { QString id; std::vector<std::shared_ptr<core::PointCloudChunk>> chunks; std::shared_ptr<core::OctreeFile> octree; };
    std::vector<Job> jobs;
    for (const auto& ds : ctx.data().datasets())
        if (!ds.octree && !ds.chunks.empty() && ds.pointCount > 0)
            jobs.push_back({ds.datasetId, ds.chunks, {}});
    QWidget* parent = ctx.windowHost() ? ctx.windowHost()->dialogParent() : nullptr;
    if (jobs.empty()) {
        QMessageBox::information(parent, QStringLiteral("Für schwächere Rechner vorbereiten"),
                                 QStringLiteral("Alle Datensätze liegen bereits als Octree vor."));
        return;
    }
    const auto& s = ctx.settings();
    core::OctreeParams params;
    params.leafPoints = static_cast<uint32_t>(s.intValue(QStringLiteral("import/octreeLeafPoints")));
    params.gridSize = s.intValue(QStringLiteral("import/octreeGrid"));
    QString dir = s.stringValue(QStringLiteral("files/cacheDir"));
    if (dir.isEmpty())
        dir = QStandardPaths::writableLocation(QStandardPaths::TempLocation) + QStringLiteral("/PointForge/cache");
    const std::filesystem::path cache = toPath(dir);
    std::error_code ec;
    std::filesystem::create_directories(cache, ec);

    std::string error;
    const bool finished = ctx.windowHost()->runWithProgress(
        QStringLiteral("Erzeuge Octrees …"), [&](core::ProgressSink& progress) {
            struct Sub : core::ProgressSink {
                core::ProgressSink& b; int lo, hi;
                Sub(core::ProgressSink& base, int a, int c) : b(base), lo(a), hi(c) {}
                void report(int p) override { b.report(lo + (hi - lo) * p / 100); }
                bool isCancelled() const override { return b.isCancelled(); }
            };
            const int n = static_cast<int>(jobs.size());
            for (int i = 0; i < n; ++i) {
                Sub sub(progress, 100 * i / n, 100 * (i + 1) / n);
                const auto file = cache / (QStringLiteral("pf_%1.pfo").arg(QUuid::createUuid().toString(QUuid::Id128)).toStdWString());
                std::string e;
                if (!core::buildOctree(jobs[static_cast<size_t>(i)].chunks, file, params, &sub, &e)) {
                    if (!progress.isCancelled())
                        error = e;
                    return;
                }
                jobs[static_cast<size_t>(i)].octree = core::OctreeFile::open(file, &e, /*temporary=*/true);
                if (!jobs[static_cast<size_t>(i)].octree) {
                    error = e;
                    return;
                }
            }
        });
    // Fertige Octrees uebernehmen (auch bei Abbruch die bis dahin fertigen: ihre Chunks sind schon geleert).
    int converted = 0;
    for (Job& j : jobs)
        if (j.octree) {
            ctx.data().setOctree(j.id, std::move(j.octree));
            ++converted;
        }
    if (converted > 0) {
        m_dirty = true;
        updateTitle(ctx);
    }
    if (!finished || !error.empty()) {
        // Datensaetze, deren Aufbau abgebrochen wurde, haben nach buildOctree geleerte Chunks: sie sind unbrauchbar.
        QMessageBox::warning(parent, QStringLiteral("Für schwächere Rechner vorbereiten"),
                             QStringLiteral("Die Umwandlung wurde nicht vollständig durchgeführt.\n%1\n\nDer zuletzt "
                                            "bearbeitete Scan kann leer sein. Bitte das Projekt neu öffnen und "
                                            "wiederholen.").arg(fromStd(error)));
    }
    core::applyResidency(ctx);
    ctx.windowHost()->showStatusMessage(QStringLiteral("%1 Datensätze in Octrees umgewandelt. Bitte das Projekt speichern.").arg(converted));
}
