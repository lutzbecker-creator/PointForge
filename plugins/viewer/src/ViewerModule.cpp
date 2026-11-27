#include "ViewerModule.h"
#include <pc/core/ApplicationContext.h>
#include <pc/core/PerfLog.h>
#include <pc/core/DemoData.h>
#include <pc/core/Deblur.h>
#include <pc/core/Panorama.h>
#include <pc/core/TargetDetect.h>
#include "ClipGridDialog.h"
#include "ClipOverviewWindow.h"
#include <pc/core/IWindowHost.h>
#include "TargetListWindow.h"
#include "SectionRender.h"
#include "SectionWindow.h"
#include "VerticalSectionWindow.h"
#include <pc/core/SectionManager.h>
#include <QTableWidget>
#include <QHeaderView>
#include <pc/core/Classification.h>
#include <pc/core/CoordinateFit.h>
#include <QCheckBox>
#include <pc/render/PanoramaWindow.h>
#include <pc/render/PointCloudView.h>
#include <QElapsedTimer>
#include <QImage>
#include <QBuffer>
#include <QColor>
#include <QDockWidget>
#include <pc/core/ClipBox.h>
#include <pc/core/NormalEstimation.h>
#include <QHBoxLayout>
#include <QCheckBox>
#include <QComboBox>
#include <QSpinBox>
#include <QDoubleSpinBox>
#include <QMenu>
#include <QDialog>
#include <QDialogButtonBox>
#include <QGuiApplication>
#include <QInputDialog>
#include <QLineEdit>
#include <QDir>
#include <QFormLayout>
#include <QListWidget>
#include <QPainter>
#include <QStandardPaths>
#include <QVBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSizePolicy>
#include <QSlider>
#include <QEvent>
#include <QLocale>
#include <QKeySequence>
#include <QPointer>
#include <QShortcut>
#include <QTimer>
#include <QSet>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <future>
#include <map>
#include <mutex>
#include <exception>
#include <iterator>
#include <limits>

using namespace pc;

// Zwischenspeicher der Intensitaets- und Entfernungsbilder je Standpunkt (Scannerachsen, siehe core::PanoramaStore).
// Sicher fuer mehrere Threads; die aeltesten Eintraege fallen heraus, wenn das Budget ueberschritten ist.
struct PanoStoreCache {
    struct Item { QString sig; std::shared_ptr<const core::PanoramaStore> data; quint64 tick = 0; };
    std::mutex m;
    std::map<QString, Item> items;
    quint64 tick = 0;
    size_t budget = static_cast<size_t>(2048) << 20;
    std::shared_ptr<const core::PanoramaStore> get(const QString& id, const QString& sig)
    {
        std::lock_guard<std::mutex> lk(m);
        auto it = items.find(id);
        if (it == items.end() || it->second.sig != sig)
            return nullptr;
        it->second.tick = ++tick;
        return it->second.data;
    }
    void put(const QString& id, const QString& sig, std::shared_ptr<const core::PanoramaStore> d)
    {
        std::lock_guard<std::mutex> lk(m);
        items[id] = Item{sig, std::move(d), ++tick};
        auto bytes = [](const Item& i) { return i.data ? i.data->depthMm.size() * 2 + i.data->intensity.size() : size_t(0); };
        for (;;) {
            size_t total = 0;
            for (const auto& kv : items) total += bytes(kv.second);
            if (total <= budget || items.size() <= 1)
                break;
            auto old = items.begin();
            for (auto it = items.begin(); it != items.end(); ++it)
                if (it->second.tick < old->second.tick) old = it;
            if (old->first == id) break;
            items.erase(old);
        }
    }
    void clear() { std::lock_guard<std::mutex> lk(m); items.clear(); }
};

namespace {

// Sperrt die Ansicht (Maus, Mausrad, Tasten), solange eine grosse Szene im Hintergrund aufgebaut wird.
class BusyFilter : public QObject {
public:
    explicit BusyFilter(QObject* parent) : QObject(parent) {}
    bool busy = false;
protected:
    bool eventFilter(QObject*, QEvent* e) override
    {
        if (!busy)
            return false;
        switch (e->type()) {
        case QEvent::MouseButtonPress:
        case QEvent::MouseButtonRelease:
        case QEvent::MouseButtonDblClick:
        case QEvent::MouseMove:
        case QEvent::Wheel:
        case QEvent::KeyPress:
        case QEvent::KeyRelease:
        case QEvent::ContextMenu:
            return true;
        default:
            return false;
        }
    }
};


using Mat16 = std::array<double, 16>;

Mat16 multiply(const Mat16& a, const Mat16& b)
{
    Mat16 c{};
    for (int r = 0; r < 4; ++r)
        for (int k = 0; k < 4; ++k) {
            double s = 0;
            for (int j = 0; j < 4; ++j)
                s += a[static_cast<size_t>(r * 4 + j)] * b[static_cast<size_t>(j * 4 + k)];
            c[static_cast<size_t>(r * 4 + k)] = s;
        }
    return c;
}

base::Vec3d transformPoint(const base::Matrix4d& T, double x, double y, double z)
{
    return base::Vec3d(T(0, 0) * x + T(0, 1) * y + T(0, 2) * z + T(0, 3),
                       T(1, 0) * x + T(1, 1) * y + T(1, 2) * z + T(1, 3),
                       T(2, 0) * x + T(2, 1) * y + T(2, 2) * z + T(2, 3));
}

struct Bounds {
    std::array<double, 3> lo{std::numeric_limits<double>::max(), std::numeric_limits<double>::max(),
                             std::numeric_limits<double>::max()};
    std::array<double, 3> hi{std::numeric_limits<double>::lowest(), std::numeric_limits<double>::lowest(),
                             std::numeric_limits<double>::lowest()};
    bool valid = false;
    void add(const base::Vec3d& p)
    {
        for (size_t k = 0; k < 3; ++k) {
            lo[k] = std::min(lo[k], p[static_cast<int>(k)]);
            hi[k] = std::max(hi[k], p[static_cast<int>(k)]);
        }
        valid = true;
    }
};

struct Scene {
    core::PointCloudChunk chunk;      // Teil im Speicher (Szenenkoordinaten, relativ zu ref)
    size_t totalPoints = 0;           // alle Punkte aller Datensaetze (Speicher + Octrees)
    size_t shownPoints = 0;           // davon im Speicher-Teil
    bool   hasRgb = false;
    bool   hasIntensity = false;
    float  iMin = 1e30f, iMax = -1e30f;
    base::Vec3d ref = base::Vec3d::Zero();
    Bounds bounds;                    // Szenenkoordinaten
};

// Unveraenderliche Momentaufnahme der Datensaetze, damit die Szene in einem Hintergrund-Thread aufgebaut werden kann.
struct DatasetSnap {
    bool visible = true;
    base::Matrix4d T = base::Matrix4d::Identity();
    std::vector<std::shared_ptr<core::PointCloudChunk>> chunks;
    std::shared_ptr<core::OctreeFile> octree;
};

std::vector<DatasetSnap> makeSnaps(const core::DataManager& data, const core::TransformationManager& transforms)
{
    std::vector<DatasetSnap> v;
    for (const auto& ds : data.datasets()) {
        DatasetSnap d;
        d.visible = ds.visible;
        d.T = transforms.get(ds.datasetId);
        d.chunks = ds.chunks;
        d.octree = ds.lodOctree();
        v.push_back(std::move(d));
    }
    return v;
}

// Bezugspunkt: transformierter Ursprung des ersten Datensatzes mit Punkten, damit die float-Werte klein bleiben.
bool findRef(const std::vector<DatasetSnap>& snaps, base::Vec3d& ref)
{
    for (const auto& ds : snaps) {
        const base::Matrix4d T = ds.T;
        if (ds.octree && ds.octree->pointCount() > 0) {
            const auto& o = ds.octree->origin();
            ref = transformPoint(T, o[0], o[1], o[2]);
            return true;
        }
        for (const auto& c : ds.chunks)
            if (c->pointCount() > 0) {
                ref = transformPoint(T, c->origin[0], c->origin[1], c->origin[2]);
                return true;
            }
    }
    return false;
}

// Fasst alle Chunks im Speicher zusammen. Dabei wird die Transformation des Datensatzes
// (zum Beispiel die E57-Pose) in double angewendet, die Originalpunkte bleiben unveraendert.
// Octree-Datensaetze tragen nur Zaehler, Grenzen und Farbbereiche bei; ihre Punkte holt die LOD-Anzeige.
// clips (optional): Quader in Weltkoordinaten (xmin,xmax,ymin,ymax,zmin,zmax), je um die Hochachse durch ihre Mitte gedreht; mehrere = Vereinigung; nur Punkte darin kommen in die Szene, und das
// Budget gilt fuer diese Punkte.
// progress (optional): erhaelt waehrend der Auswahl 0..70 (der Rest ist das Vorbereiten der Grafikdaten). seqPtr/seq: wird die
// Folgenummer inzwischen weitergezaehlt, ist der Auftrag ueberholt und bricht ab (leere Szene).
Scene buildScene(const std::vector<DatasetSnap>& snaps, size_t maxPoints,
                 const std::vector<core::ClipRegion>& clips = {}, const core::NormalColorOptions* normals = nullptr,
                 std::atomic<int>* progress = nullptr, const std::atomic<quint64>* seqPtr = nullptr, quint64 seq = 0,
                 bool withClasses = false)
{
    Scene s;
    if (!findRef(snaps, s.ref))
        return s;

    size_t memoryPoints = 0;
    for (const auto& ds : snaps) {
        if (!ds.visible)
            continue;
        for (const auto& c : ds.chunks) {
            memoryPoints += c->pointCount();
            s.hasRgb = s.hasRgb || !c->rgb.empty();
            s.hasIntensity = s.hasIntensity || !c->intensity.empty();
        }
        if (ds.octree) {
            s.totalPoints += static_cast<size_t>(ds.octree->pointCount());
            s.hasRgb = s.hasRgb || ds.octree->hasRgb();
            if (ds.octree->hasIntensity()) {
                s.hasIntensity = true;
                s.iMin = std::min(s.iMin, ds.octree->intensityMin());
                s.iMax = std::max(s.iMax, ds.octree->intensityMax());
            }
        }
    }
    s.totalPoints += memoryPoints;

    const base::Vec3d ref = s.ref;
    auto& out = s.chunk;
    out.origin = ref;
    if (memoryPoints > 0) {
        const bool clip = !clips.empty();
        auto inClip = [&](const base::Vec3d& p) { return core::clipContainsAny(clips, p[0], p[1], p[2]); };
        // Mit Quader: Anteil der Punkte darin an einer Stichprobe schaetzen, damit das Budget fuer die Punkte im Quader
        // gilt (und nicht fuer alle Punkte, von denen die meisten wegfallen).
        double inside = 1.0;
        if (clip) {
            size_t sampled = 0, hit = 0;
            for (const auto& ds : snaps) {
                if (!ds.visible)
                    continue;
                const base::Matrix4d T = ds.T;
                for (const auto& cp : ds.chunks) {
                    const core::PointCloudChunk& c = *cp;
                    const size_t n = c.pointCount();
                    for (size_t i = 0; i < n; i += 997) {
                        const base::Vec3d p = transformPoint(T, c.origin[0] + c.xyz[3 * i], c.origin[1] + c.xyz[3 * i + 1],
                                                             c.origin[2] + c.xyz[3 * i + 2]);
                        ++sampled;
                        if (inClip(p))
                            ++hit;
                    }
                }
            }
            inside = sampled ? static_cast<double>(hit) / static_cast<double>(sampled) : 0.0;
        }
        const size_t stride = std::max<size_t>(
            1, static_cast<size_t>(std::ceil(static_cast<double>(memoryPoints) * inside / static_cast<double>(maxPoints))));
        size_t reserve = memoryPoints / stride + 1;
        if (clip)
            reserve = std::min(reserve, maxPoints + maxPoints / 4 + 16);
        out.xyz.reserve(reserve * 3);
        out.stationIdx.reserve(reserve);
        if (withClasses) out.classId.reserve(reserve);
        if (s.hasRgb) out.rgb.reserve(reserve * 3);
        if (s.hasIntensity) out.intensity.reserve(reserve);

        size_t counter = 0;
        size_t donePoints = 0;
        for (const auto& ds : snaps) {
            if (!ds.visible)
                continue;
            const base::Matrix4d T = ds.T;
            for (const auto& cp : ds.chunks) {
                const core::PointCloudChunk& c = *cp;
                const size_t n = c.pointCount();
                if (n == 0)
                    continue;
                if (seqPtr && seqPtr->load() != seq)
                    return Scene{};                            // ueberholt: nicht weiterrechnen
                if (progress)
                    progress->store(static_cast<int>(70.0 * static_cast<double>(donePoints) / static_cast<double>(memoryPoints)));
                donePoints += n;
                // Direkt von Stichprobe zu Stichprobe springen statt alle Punkte zu durchlaufen (bei 1,6 Mrd. Punkten
                // im Speicher war das die Wartezeit); gewaehlt werden dieselben Punkte wie zuvor.
                size_t i = (stride - counter % stride) % stride;
                counter += n;
                for (; i < n; i += stride) {
                    const base::Vec3d p = transformPoint(T, c.origin[0] + c.xyz[3 * i],
                                                         c.origin[1] + c.xyz[3 * i + 1],
                                                         c.origin[2] + c.xyz[3 * i + 2]);
                    if (!inClip(p))
                        continue;
                    out.xyz.push_back(static_cast<float>(p[0] - ref[0]));
                    out.xyz.push_back(static_cast<float>(p[1] - ref[1]));
                    out.xyz.push_back(static_cast<float>(p[2] - ref[2]));
                    out.stationIdx.push_back(c.stationIdx.empty() ? 0u : c.stationIdx[i]);
                    if (withClasses)
                        out.classId.push_back(c.classId.size() == n ? c.classId[i] : static_cast<uint8_t>(0));
                    if (s.hasRgb) {
                        if (c.rgb.empty()) out.rgb.insert(out.rgb.end(), {200, 200, 200});
                        else               out.rgb.insert(out.rgb.end(), c.rgb.begin() + 3 * i, c.rgb.begin() + 3 * i + 3);
                    }
                    if (s.hasIntensity) {
                        const float v = c.intensity.empty() ? 0.f : c.intensity[i];
                        out.intensity.push_back(v);
                        s.iMin = std::min(s.iMin, v);
                        s.iMax = std::max(s.iMax, v);
                    }
                }
            }
        }
    }
    if (normals && out.pointCount() > 0)
        core::estimateNormalColors(out.xyz, out.stationIdx, *normals, out.normalRgb);        // Farbmodus "Normalen"
    s.shownPoints = out.pointCount();

    // Grenzen in Szenenkoordinaten: die acht Ecken der Chunk-Boxen bzw. der Octree-Grenzen transformieren
    for (const auto& ds : snaps) {
        if (!ds.visible)
            continue;
        const base::Matrix4d T = ds.T;
        auto addBox = [&](const double* lo, const double* hi, const base::Vec3d& off) {
            for (int corner = 0; corner < 8; ++corner) {
                const base::Vec3d p = transformPoint(T, off[0] + ((corner & 1) ? hi[0] : lo[0]),
                                                     off[1] + ((corner & 2) ? hi[1] : lo[1]),
                                                     off[2] + ((corner & 4) ? hi[2] : lo[2]));
                s.bounds.add(p - ref);
            }
        };
        for (const auto& cp : ds.chunks) {
            if (cp->pointCount() == 0)
                continue;
            const double lo[3] = {cp->bounds.min[0], cp->bounds.min[1], cp->bounds.min[2]};
            const double hi[3] = {cp->bounds.max[0], cp->bounds.max[1], cp->bounds.max[2]};
            addBox(lo, hi, base::Vec3d::Zero());
        }
        if (ds.octree && ds.octree->pointCount() > 0)
            addBox(ds.octree->boundsMin().data(), ds.octree->boundsMax().data(), ds.octree->origin());
    }
    return s;
}

// Startfarbmodus fuer einen neuen Datensatz: Originalfarben, wenn vorhanden,
// bei den Demodaten die Standpunktfarben, sonst Hoehenfarben.
render::ColorMode modeFor(const core::PointCloudDataset& ds)
{
    if (ds.octree && ds.octree->hasRgb())
        return render::ColorMode::Rgb;
    for (const auto& c : ds.chunks)
        if (!c->rgb.empty())
            return render::ColorMode::Rgb;
    return ds.sourceFormat == QStringLiteral("Demo") ? render::ColorMode::Station
                                                      : render::ColorMode::Height;
}

// Standardansichten ueber die Achsen: Kamera auf der +/- Seite der jeweiligen Achse (Z oben).
struct AxisView {
    const char* id;          // Befehl
    const char* key;         // Einstellung "shortcut/<id>"
    const char* title;
    const char* defaultKey;
    double x, y, z;
};
const AxisView kAxisViews[] = {
    {"view.dir.px", "view.dir.px", "Ansicht aus +X (Rechts)",  "X",     1, 0, 0},
    {"view.dir.nx", "view.dir.nx", "Ansicht aus −X (Links)",   "Alt+X", -1, 0, 0},
    {"view.dir.py", "view.dir.py", "Ansicht aus +Y (Hinten)",  "Y",     0, 1, 0},
    {"view.dir.ny", "view.dir.ny", "Ansicht aus −Y (Vorne)",   "Alt+Y", 0, -1, 0},
    {"view.dir.pz", "view.dir.pz", "Ansicht aus +Z (Oben)",    "Z",     0, 0, 1},
    {"view.dir.nz", "view.dir.nz", "Ansicht aus −Z (Unten)",   "Alt+Z", 0, 0, -1},
};

// Ausdehnung der sichtbaren Scans in Weltkoordinaten, aus den Daten und nicht aus der gerade angezeigten (vielleicht begrenzten) Szene.
// Einzelne Streupunkte (Durchblicke durch Fenster, Reflexionen) zaehlen nicht: Wie bei einem Boxplot wird der aeusserste Anteil
// kPct der Punkte je Seite uebergangen. Grundlage sind die Octree-Knoten (ohne Dateizugriff) bzw. eine Stichprobe der Speicher-Scans.
// false ohne Punkte.
bool dataExtentWorld(core::ApplicationContext& ctx, std::array<double, 6>& out)
{
    constexpr double kPct = 0.005;
    struct Item { double lo[3]; double hi[3]; double w; };
    std::vector<Item> items;
    for (const auto& ds : ctx.data().datasets()) {
        if (!ds.visible)
            continue;
        const auto T = ctx.transforms().get(ds.datasetId);
        auto add = [&](const double c[3], const double h[3], double w) {          // Mitte und Halbausdehnung (lokal) -> Welt
            Item it{};
            it.w = w;
            for (int i = 0; i < 3; ++i) {
                const double m = T(i, 0) * c[0] + T(i, 1) * c[1] + T(i, 2) * c[2] + T(i, 3);
                const double e = std::abs(T(i, 0)) * h[0] + std::abs(T(i, 1)) * h[1] + std::abs(T(i, 2)) * h[2];
                it.lo[i] = m - e;
                it.hi[i] = m + e;
            }
            items.push_back(it);
        };
        if (ds.octree && ds.octree->pointCount() > 0 && ds.chunks.empty()) {
            const auto& o = ds.octree->origin();
            for (const auto& n : ds.octree->nodes()) {
                if (n.pointCount == 0)
                    continue;
                bool leaf = true;
                for (const int32_t ch : n.children)
                    if (ch >= 0) { leaf = false; break; }
                if (!leaf)
                    continue;                                   // grosse innere Wuerfel ragen ueber die Daten hinaus; die Blaetter genuegen
                const double c[3] = {o[0] + n.center[0], o[1] + n.center[1], o[2] + n.center[2]};
                const double h[3] = {n.half, n.half, n.half};
                add(c, h, static_cast<double>(n.pointCount));
            }
        } else if (!ds.chunks.empty()) {
            for (const auto& ck : ds.chunks) {
                if (!ck || ck->pointCount() == 0)
                    continue;
                const size_t n = ck->pointCount();
                const size_t stride = std::max<size_t>(1, n / 3000);          // wenige tausend Punkte je Block genuegen fuer die Ausdehnung
                for (size_t i = 0; i < n; i += stride) {
                    const double c[3] = {ck->origin[0] + ck->xyz[3 * i], ck->origin[1] + ck->xyz[3 * i + 1], ck->origin[2] + ck->xyz[3 * i + 2]};
                    const double h[3] = {0, 0, 0};
                    add(c, h, static_cast<double>(stride));
                }
            }
        } else if (ds.octree && ds.octree->pointCount() > 0) {
            const auto& o = ds.octree->origin();
            const auto& a = ds.octree->boundsMin();
            const auto& b = ds.octree->boundsMax();
            const double c[3] = {o[0] + 0.5 * (a[0] + b[0]), o[1] + 0.5 * (a[1] + b[1]), o[2] + 0.5 * (a[2] + b[2])};
            const double h[3] = {0.5 * (b[0] - a[0]), 0.5 * (b[1] - a[1]), 0.5 * (b[2] - a[2])};
            add(c, h, 1.0);
        }
    }
    if (items.empty())
        return false;
    double total = 0;
    for (const Item& it : items)
        total += it.w;
    for (int k = 0; k < 3; ++k) {
        std::sort(items.begin(), items.end(), [k](const Item& a, const Item& b) { return a.lo[k] < b.lo[k]; });
        double acc = 0, lo = items.front().lo[k];
        for (const Item& it : items) {
            acc += it.w;
            if (acc >= kPct * total) { lo = it.lo[k]; break; }
        }
        std::sort(items.begin(), items.end(), [k](const Item& a, const Item& b) { return a.hi[k] > b.hi[k]; });
        acc = 0;
        double hi = items.front().hi[k];
        for (const Item& it : items) {
            acc += it.w;
            if (acc >= kPct * total) { hi = it.hi[k]; break; }
        }
        out[static_cast<size_t>(2 * k)] = lo;
        out[static_cast<size_t>(2 * k + 1)] = std::max(lo, hi);
    }
    return true;
}

// Achsenparalleler Quader um alle Quader (auch gedrehte) einer Begrenzung (Weltkoordinaten).
std::array<double, 6> regionsBounds(const std::vector<core::ClipRegion>& regions)
{
    std::array<double, 6> b{1e300, -1e300, 1e300, -1e300, 1e300, -1e300};
    for (const core::ClipRegion& r : regions) {
        const double cx = 0.5 * (r.box[0] + r.box[1]), cy = 0.5 * (r.box[2] + r.box[3]);
        const double hx = 0.5 * (r.box[1] - r.box[0]), hy = 0.5 * (r.box[3] - r.box[2]);
        const double c = std::cos(r.yaw), sn = std::sin(r.yaw);
        for (int k = 0; k < 4; ++k) {
            const double lx = (k & 1) ? hx : -hx, ly = (k & 2) ? hy : -hy;
            const double x = cx + c * lx - sn * ly, y = cy + sn * lx + c * ly;
            b[0] = std::min(b[0], x); b[1] = std::max(b[1], x);
            b[2] = std::min(b[2], y); b[3] = std::max(b[3], y);
        }
        b[4] = std::min(b[4], r.box[4]); b[5] = std::max(b[5], r.box[5]);
    }
    return b;
}

void backgroundColor(int index, float& r, float& g, float& b)
{
    static const float table[4][3] = {{0.12f, 0.12f, 0.14f}, {0.f, 0.f, 0.f}, {1.f, 1.f, 1.f}, {0.75f, 0.77f, 0.80f}};
    index = std::clamp(index, 0, 3);
    r = table[index][0]; g = table[index][1]; b = table[index][2];
}


// Sichtbarer Punktabstand der vordersten Oberflaeche auf dem Bildschirm in Pixeln (0 = unbekannt).
// Beim Zusammenfuegen vieler Scans liegen mehrere Schichten hintereinander (Innenraeume, Baumkronen); die Punkte
// dahinter fuellen die Pixel zwischen den vorderen Punkten und taeuschten bisher eine geschlossene Flaeche vor.
// Deshalb zaehlen je 8x8-Block nur Punkte, die bis auf 5 % so nah an der Kamera liegen wie der naechste Punkt des
// Blocks. Aus dem Anteil f der von diesen Punkten belegten Pixel
// folgt der Abstand 1/sqrt(f).
double screenSpacingPx(const std::vector<float>& xyz, const Mat16& m, int w, int h)
{
    if (w <= 0 || h <= 0)
        return 0;
    constexpr int B = 8;
    const int bw = (w + B - 1) / B, bh = (h + B - 1) / B;
    const size_t nb = static_cast<size_t>(bw) * static_cast<size_t>(bh);
    std::vector<float> minW(nb, 1e30f);
    std::vector<unsigned short> occ(nb, 0);                // belegte Pixel je Block (vorderste Schicht)
    std::vector<unsigned char> pix(static_cast<size_t>(w) * static_cast<size_t>(h), 0);
    const size_t n = xyz.size() / 3;

    // Gemeinsame Projektion: liefert Pixel und Tiefe, false wenn der Punkt nicht im Bild liegt.
    auto project = [&](size_t i, int& px, int& py, double& cw) {
        const double x = xyz[3 * i], y = xyz[3 * i + 1], z = xyz[3 * i + 2];
        cw = m[12] * x + m[13] * y + m[14] * z + m[15];
        if (cw <= 1e-9)
            return false;
        const double nx = (m[0] * x + m[1] * y + m[2] * z + m[3]) / cw;
        const double ny = (m[4] * x + m[5] * y + m[6] * z + m[7]) / cw;
        if (nx < -1.0 || nx > 1.0 || ny < -1.0 || ny > 1.0)
            return false;
        px = std::min(static_cast<int>((nx * 0.5 + 0.5) * w), w - 1);
        py = std::min(static_cast<int>((ny * 0.5 + 0.5) * h), h - 1);
        return true;
    };

    bool any = false;
    for (size_t i = 0; i < n; ++i) {                       // 1. naechster Punkt je Block
        int px, py; double cw;
        if (!project(i, px, py, cw))
            continue;
        float& mw = minW[static_cast<size_t>(py / B) * static_cast<size_t>(bw) + static_cast<size_t>(px / B)];
        if (static_cast<float>(cw) < mw)
            mw = static_cast<float>(cw);
        any = true;
    }
    if (!any)
        return 0;
    for (size_t i = 0; i < n; ++i) {                       // 2. nur Punkte der vordersten Schicht belegen Pixel
        int px, py; double cw;
        if (!project(i, px, py, cw))
            continue;
        const size_t b = static_cast<size_t>(py / B) * static_cast<size_t>(bw) + static_cast<size_t>(px / B);
        if (cw > static_cast<double>(minW[b]) * 1.05)
            continue;
        unsigned char& pv = pix[static_cast<size_t>(py) * static_cast<size_t>(w) + static_cast<size_t>(px)];
        if (!pv) {
            pv = 1;
            ++occ[b];
        }
    }
    // Abstand je Block aus dem Anteil belegter Pixel; ueber alle Bloecke wird der Wert genommen, unter dem 70 %
    // der belegten Pixel liegen (gewichtet nach belegten Pixeln). Einzelne Streupunkte fallen kaum ins Gewicht,
    // duenn besetzte Bereiche werden aber nicht von dichten uebertoent.
    std::vector<std::pair<double, double>> items;
    double total = 0;
    for (size_t b = 0; b < nb; ++b) {
        if (occ[b] == 0)
            continue;
        const double fill = std::min(1.0, static_cast<double>(occ[b]) / (B * B));
        items.emplace_back(1.0 / std::sqrt(fill), static_cast<double>(occ[b]));
        total += static_cast<double>(occ[b]);
    }
    if (items.empty())
        return 0;
    std::sort(items.begin(), items.end());
    double acc = 0;
    for (const auto& it : items) {
        acc += it.second;
        if (acc >= 0.7 * total)
            return it.first;
    }
    return items.back().first;
}

}  // namespace

bool ViewerModule::initialize(core::ApplicationContext& ctx)
{
    if (!ctx.windowHost())
        return false;
    m_ctx = &ctx;
    m_mode = static_cast<int>(render::ColorMode::Height);
    m_pool.setMaxThreadCount(1);
    m_buildPool.setMaxThreadCount(1);

    // Einstellungen (erscheinen im Optionen-Fenster unter "Darstellung")
    auto& reg = ctx.settings();
    {   // Kamerabild schaerfen: Werte, die beim Start der Schaerfung vorgeschlagen werden
        using T = core::SettingDescriptor::Type;
        auto add = [&reg](const QString& key, const QString& title, const QString& tip, T type, QVariant def, double lo, double hi,
                          int dec, const QString& unit, int order, QStringList choices = {}) {
            core::SettingDescriptor d;
            d.key = key; d.category = QStringLiteral("Kamerabild/Schärfung"); d.title = title; d.tooltip = tip; d.type = type;
            d.defaultValue = def; d.minimum = lo; d.maximum = hi; d.decimals = dec; d.unit = unit; d.order = order; d.choices = choices;
            reg.add(d);
        };
        add(QStringLiteral("camera/enhanceMethod"), QStringLiteral("Verfahren"),
            QStringLiteral("Automatisch misst eine Streifen-Unschärfe (Drehung des Scanners) an den Kanten des Kamerabilds. Die anderen Verfahren "
                           "rechnen mit der angegebenen Länge, ohne zu messen."),
            T::Choice, 0, 0, 0, 0, {}, 10,
            {QStringLiteral("Automatisch (Streifen-Unschärfe messen)"), QStringLiteral("Waagerecht (Streifen)"),
             QStringLiteral("Senkrecht (Streifen)"), QStringLiteral("Allseitig weich (Gauß)"),
             QStringLiteral("Keine Entfaltung, nur Kantenschärfung"), QStringLiteral("Doppelbild senkrecht (fester Versatz)"),
             QStringLiteral("Doppelbild senkrecht (Versatz suchen)")});
        add(QStringLiteral("camera/enhanceLength"), QStringLiteral("Länge der Unschärfe"),
            QStringLiteral("Bei Streifen die Länge, bei „Allseitig“ der Gauß-Radius (Sigma), beim Doppelbild der senkrechte Versatz. "
                           "Nur für die festen Verfahren."),
            T::Double, 6.0, 0.5, 100, 1, QStringLiteral("px"), 20);
        add(QStringLiteral("camera/enhanceGhostWeight"), QStringLiteral("Anteil des Zweitbilds (Doppelbild)"),
            QStringLiteral("Wie stark die zweite, versetzte Kopie im Kamerabild ist. 0 = automatisch aus den Kanten bestimmen."),
            T::Double, 0, 0, 48, 0, QStringLiteral("%"), 25);
        add(QStringLiteral("camera/enhanceIterations"), QStringLiteral("Durchläufe"),
            QStringLiteral("Mehr Durchläufe schärfen stärker, verstärken aber auch Rauschen und Nachläufer."),
            T::Int, 10, 1, 40, 0, {}, 30);
        add(QStringLiteral("camera/enhanceStrength"), QStringLiteral("Stärke der Entfaltung"),
            QStringLiteral("100 % rechnet die geschätzte Unschärfe ganz heraus, weniger mischt mit dem Original."),
            T::Double, 85, 10, 100, 0, QStringLiteral("%"), 40);
        add(QStringLiteral("camera/enhanceSharpAmount"), QStringLiteral("Kantenschärfung zusätzlich"),
            QStringLiteral("Unscharf maskieren nach der Entfaltung. 0 schaltet es aus, 100 % ist mittel."),
            T::Double, 0, 0, 400, 0, QStringLiteral("%"), 50);
        add(QStringLiteral("camera/enhanceSharpRadius"), QStringLiteral("Radius der Kantenschärfung"),
            QStringLiteral("Kleine Werte schärfen feine Kanten, große gröbere Strukturen."),
            T::Double, 1.5, 0.5, 8, 1, QStringLiteral("px"), 60);
        add(QStringLiteral("camera/enhanceRatio"), QStringLiteral("Erkennungsschwelle (automatisch)"),
            QStringLiteral("Um dieses Verhältnis müssen Kanten in einer Richtung breiter sein als quer dazu. Kleiner = empfindlicher, "
                           "aber eher Fehlerkennung."),
            T::Double, 1.6, 1.05, 4, 2, {}, 70);
        add(QStringLiteral("camera/enhanceGuide"), QStringLiteral("Gegenprobe mit der Intensität (automatisch)"),
            QStringLiteral("Die Richtung wird zusätzlich mit dem Intensitätsbild der Scanpunkte verglichen."),
            T::Bool, true, 0, 1, 0, {}, 80);
        add(QStringLiteral("camera/enhanceVerify"), QStringLiteral("Ergebnis prüfen"),
            QStringLiteral("Verwirft die Entfaltung, wenn die Kanten danach nicht merklich schmaler sind."),
            T::Bool, true, 0, 1, 0, {}, 90);
    }
    {
        core::SettingDescriptor d;
        d.key = QStringLiteral("view/pointSize");
        d.category = QStringLiteral("Darstellung/Punktwolke");
        d.title = QStringLiteral("Punktgröße");
        d.tooltip = QStringLiteral("Größe eines Punktes auf dem Bildschirm.");
        d.type = core::SettingDescriptor::Type::Double;
        d.defaultValue = 2.0; d.minimum = 1; d.maximum = 16; d.decimals = 1; d.unit = QStringLiteral("px");
        d.order = 10;
        reg.add(d);
        core::SettingDescriptor b;
        b.key = QStringLiteral("view/background");
        b.category = QStringLiteral("Darstellung/Punktwolke");
        b.title = QStringLiteral("Hintergrundfarbe");
        b.type = core::SettingDescriptor::Type::Choice;
        b.choices = {QStringLiteral("Dunkelgrau"), QStringLiteral("Schwarz"), QStringLiteral("Weiß"),
                     QStringLiteral("Hellgrau")};
        b.defaultValue = 0; b.order = 20;
        reg.add(b);
        core::SettingDescriptor sc;
        sc.key = QStringLiteral("view/showCube");
        sc.category = QStringLiteral("Darstellung/Navigationswürfel");
        sc.title = QStringLiteral("Navigationswürfel anzeigen");
        sc.tooltip = QStringLiteral("Würfel oben rechts im Viewer: zeigt die Ausrichtung und richtet die Ansicht per Klick "
                                    "auf Fläche, Kante oder Ecke aus.");
        sc.type = core::SettingDescriptor::Type::Bool;
        sc.defaultValue = true; sc.order = 10;
        reg.add(sc);
        core::SettingDescriptor tt;
        tt.key = QStringLiteral("view/turntable");
        tt.category = QStringLiteral("Darstellung/Navigation");
        tt.title = QStringLiteral("Drehen nur wie auf einem Drehteller");
        tt.tooltip = QStringLiteral("Beim Drehen bleibt die Platte waagerecht: Die Ansicht dreht nur um die senkrechte Z-Achse und um die "
                                    "waagerechte Achse parallel zum Bildschirm (Neigen). Ein Kippen zur Seite gibt es nicht. "
                                    "Ein- und ausschalten auch über Ansicht > Drehen nur um Z-Achse.");
        tt.type = core::SettingDescriptor::Type::Bool;
        tt.defaultValue = false; tt.order = 5;
        reg.add(tt);
        core::SettingDescriptor ps;
        ps.key = QStringLiteral("pano/storeInProject");
        ps.category = QStringLiteral("Zielerkennung/Intensitätsbilder");
        ps.title = QStringLiteral("Intensitäts- und Entfernungsbilder im Projekt speichern");
        ps.tooltip = QStringLiteral("Die für die Zielsuche berechneten Bilder (Intensität 8 Bit, Entfernung 16 Bit in mm, je Standpunkt in Scannerachsen) "
                                    "werden im Projekt gespeichert. Die nächste Zielsuche, auch nach einer Registrierung, spart dann die Berechnung. "
                                    "Das Projekt wird je Standpunkt um einige MB größer. Gilt für Ziele erkennen und für „Intensitätsbilder berechnen“.");
        ps.type = core::SettingDescriptor::Type::Bool;
        ps.defaultValue = false; ps.order = 10;
        reg.add(ps);
        core::SettingDescriptor pkm;
        pkm.key = QStringLiteral("pano/keepInMemory");
        pkm.category = QStringLiteral("Zielerkennung/Intensitätsbilder");
        pkm.title = QStringLiteral("Intensitätsbilder im Arbeitsspeicher halten");
        pkm.tooltip = QStringLiteral("Berechnete Bilder bleiben nach der Zielsuche im Arbeitsspeicher, solange das Budget reicht; eine weitere Suche rechnet sie nicht neu. "
                                     "Aus: Nur der Standpunkt, der gerade vorbereitet wird, liegt im Speicher; nach der Suche wird alles freigegeben (spart Speicher, kostet Zeit bei jeder neuen Suche).");
        pkm.type = core::SettingDescriptor::Type::Bool;
        pkm.defaultValue = true; pkm.order = 15;
        reg.add(pkm);
        core::SettingDescriptor pcm;
        pcm.key = QStringLiteral("pano/cacheMB");
        pcm.category = QStringLiteral("Zielerkennung/Intensitätsbilder");
        pcm.title = QStringLiteral("Arbeitsspeicher für berechnete Intensitätsbilder");
        pcm.tooltip = QStringLiteral("Bis zu dieser Größe bleiben die berechneten Bilder im Arbeitsspeicher; die ältesten fallen zuerst heraus. "
                                    "Ein Standpunkt braucht bei 8192 Pixel Breite etwa 100 MB.");
        pcm.type = core::SettingDescriptor::Type::Int;
        pcm.defaultValue = 2048; pcm.minimum = 256; pcm.maximum = 32768; pcm.unit = QStringLiteral("MB");
        pcm.order = 20;
        reg.add(pcm);
        core::SettingDescriptor cs;
        cs.key = QStringLiteral("view/cubeSize");
        cs.category = QStringLiteral("Darstellung/Navigationswürfel");
        cs.title = QStringLiteral("Größe des Würfels");
        cs.type = core::SettingDescriptor::Type::Int;
        cs.defaultValue = 120; cs.minimum = 60; cs.maximum = 300; cs.unit = QStringLiteral("px");
        cs.order = 20;
        reg.add(cs);
        int order = 10;
        for (const AxisView& a : kAxisViews) {
            core::SettingDescriptor k;
            k.key = QStringLiteral("shortcut/") + QString::fromLatin1(a.key);
            k.category = QStringLiteral("Darstellung/Tastenkürzel");
            k.title = QString::fromUtf8(a.title);
            k.tooltip = QStringLiteral("Tastenkombination, z. B. X, Alt+X oder Ctrl+Shift+Z. Leer = keine Taste. "
                                       "Wirkt, sobald die Eingabe gültig ist.");
            k.type = core::SettingDescriptor::Type::Text;
            k.defaultValue = QString::fromLatin1(a.defaultKey);
            k.order = order++;
            reg.add(k);
        }
        core::SettingDescriptor pm;
        pm.key = QStringLiteral("view/pointSizeMode");
        pm.category = QStringLiteral("Darstellung/Punktwolke");
        pm.title = QStringLiteral("Punktgröße anpassen");
        pm.tooltip = QStringLiteral("Fest: immer die eingestellte Punktgröße. Dynamisch: Die Größe wird bei jeder Änderung der "
                                    "Ansicht neu berechnet; die Punkte werden größer, wenn sie auf dem Bildschirm weit "
                                    "auseinanderliegen, damit die Fläche geschlossen wirkt (zwischen kleinster und größter "
                                    "dynamischer Größe).");
        pm.type = core::SettingDescriptor::Type::Choice;
        pm.choices = {QStringLiteral("Fest"), QStringLiteral("Dynamisch")};
        pm.defaultValue = 1; pm.order = 11;
        reg.add(pm);
        core::SettingDescriptor pn;
        pn.key = QStringLiteral("view/pointSizeMin");
        pn.category = QStringLiteral("Darstellung/Punktwolke");
        pn.title = QStringLiteral("Kleinste dynamische Punktgröße");
        pn.tooltip = QStringLiteral("Untergrenze, wenn die Punktgröße dynamisch berechnet wird.");
        pn.type = core::SettingDescriptor::Type::Double;
        pn.defaultValue = 1.0; pn.minimum = 1; pn.maximum = 16; pn.decimals = 1; pn.unit = QStringLiteral("px");
        pn.order = 12;
        reg.add(pn);
        core::SettingDescriptor pmeth;
        pmeth.key = QStringLiteral("view/pointSizeMethod");
        pmeth.category = QStringLiteral("Darstellung/Punktwolke");
        pmeth.title = QStringLiteral("Verfahren der dynamischen Punktgröße");
        pmeth.tooltip = QStringLiteral("Messung: Der Punktabstand wird an den tatsächlich gezeichneten Punkten gemessen "
                                       "(genau, kostet bei Szenen im Speicher mit sehr vielen Punkten etwas Zeit). "
                                       "Schätzung: Der Abstand wird aus der Anzahl der Punkte und der Größe der Szene bzw. "
                                       "aus den Octree-Knoten geschätzt (schnell, aber ungenauer). "
                                       "Datenabstand und Zoom: Die Größe folgt dem echten Punktabstand der Daten und der Entfernung: "
                                       "weit weg Größe 1 (kleinste Größe), beim Hineinzoomen werden die Punkte größer. Die Ausdünnung "
                                       "(gezeigte im Verhältnis zu vorhandenen Punkten) wird eingerechnet, deshalb passt derselbe Faktor "
                                       "(Richtwert 1) für große und kleine Projekte. Reagiert sofort, ohne Messung.");
        pmeth.type = core::SettingDescriptor::Type::Choice;
        pmeth.choices = {QStringLiteral("Messung am Bild (genau)"), QStringLiteral("Schätzung (schnell)"), QStringLiteral("Datenabstand und Zoom")};
        pmeth.defaultValue = 0; pmeth.order = 11;
        reg.add(pmeth);
        core::SettingDescriptor pbg;
        pbg.key = QStringLiteral("view/pointSizeBackground");
        pbg.category = QStringLiteral("Darstellung/Punktwolke");
        pbg.title = QStringLiteral("Messung im Hintergrund");
        pbg.tooltip = QStringLiteral("Die Messung der Punktgröße läuft in einem eigenen Thread, die Ansicht hängt dabei nicht. "
                                     "Dafür wird eine zusätzliche Kopie der Punktkoordinaten gehalten (12 Byte je angezeigtem Punkt). "
                                     "Aus: Die Messung läuft im Hauptthread, spart Speicher, kann bei sehr vielen Punkten kurz hängen.");
        pbg.type = core::SettingDescriptor::Type::Bool;
        pbg.defaultValue = true; pbg.order = 11;
        reg.add(pbg);
        core::SettingDescriptor ppe;
        ppe.key = QStringLiteral("view/pointSizePauseEdit");
        ppe.category = QStringLiteral("Darstellung/Punktwolke");
        ppe.title = QStringLiteral("Dynamische Punktgröße beim Bearbeiten des Begrenzungsquaders aussetzen");
        ppe.tooltip = QStringLiteral("Solange der Begrenzungsquader bearbeitet wird, wird die Punktgröße nicht gemessen, "
                                     "die zuletzt verwendete Größe bleibt. Das hält die Ansicht bei sehr großen Punktwolken flüssig. "
                                     "Nach dem Beenden der Bearbeitung (Q) wird wieder gemessen.");
        ppe.type = core::SettingDescriptor::Type::Bool;
        ppe.defaultValue = true; ppe.order = 12;
        reg.add(ppe);
        {
            QStringList combos{QStringLiteral("Nicht belegt")};
            for (const char* mod : {"", "Strg + ", "Umschalt + ", "Alt + "})
                for (const char* btn : {"Linke Maustaste", "Mittlere Maustaste", "Rechte Maustaste"})
                    combos << QString::fromUtf8(mod) + QString::fromUtf8(btn);
            struct MouseOpt { const char* key; const char* title; const char* tip; int def; int order; };
            const MouseOpt opts[] = {
                {"mouse/rotate", "Ansicht drehen",
                 "Taste zum Drehen der Ansicht um den Blickpunkt. Das Zoomen erfolgt mit dem Mausrad. "
                 "Bei gleicher Belegung haben Drehen und Verschieben Vorrang vor der Auswahl. "
                 "Während der Begrenzungsquader bearbeitet wird, gehört die linke Taste (ohne Umschalttaste) dem Quader.", 2, 1},
                {"mouse/pan", "Ansicht verschieben",
                 "Taste zum Verschieben der Ansicht. Das Zoomen erfolgt mit dem Mausrad.", 3, 2},
                {"mouse/select", "Scans auswählen",
                 "Taste für das Picken bzw. Aufziehen des Auswahlfensters (wirkt nur, wenn oben in der Schaltflächenleiste "
                 "„Scan picken“ oder „Scans per Fenster“ aktiv ist). Ist sie ohne Umschalttaste belegt, fügt Umschalt die "
                 "Scans zur Auswahl hinzu und Strg schaltet sie um.", 1, 3},
            };
            for (const MouseOpt& o : opts) {
                core::SettingDescriptor d;
                d.key = QString::fromLatin1(o.key);
                d.category = QStringLiteral("Eingabe/Maus");
                d.title = QString::fromUtf8(o.title);
                d.tooltip = QString::fromUtf8(o.tip);
                d.type = core::SettingDescriptor::Type::Choice;
                d.choices = combos;
                d.defaultValue = o.def; d.order = o.order;
                reg.add(d);
            }
            core::SettingDescriptor pr;
            pr.key = QStringLiteral("selection/pickRadius");
            pr.category = QStringLiteral("Eingabe/Auswahl");
            pr.title = QStringLiteral("Pickradius (Pixel)");
            pr.tooltip = QStringLiteral("Beim Picken wird der vorderste Punkt (bzw. die vorderste Kugel) innerhalb dieses Radius um den Mauszeiger genommen.");
            pr.type = core::SettingDescriptor::Type::Int;
            pr.defaultValue = 6; pr.minimum = 1; pr.maximum = 50; pr.order = 1;
            reg.add(pr);
        }
        core::SettingDescriptor pf;
        pf.key = QStringLiteral("view/pointSizeFactor");
        pf.category = QStringLiteral("Darstellung/Punktwolke");
        pf.title = QStringLiteral("Faktor der dynamischen Punktgröße");
        pf.tooltip = QStringLiteral("Gemessener Punktabstand auf dem Bildschirm mal diesem Faktor ergibt die Punktgröße. "
                                    "Größer = geschlossenere Flächen, kleiner = feinere Punkte.");
        pf.type = core::SettingDescriptor::Type::Double;
        pf.defaultValue = 2.0; pf.minimum = 0.5; pf.maximum = 40; pf.decimals = 1;
        pf.order = 12;
        reg.add(pf);
        core::SettingDescriptor px;
        px.key = QStringLiteral("view/pointSizeMax");
        px.category = QStringLiteral("Darstellung/Punktwolke");
        px.title = QStringLiteral("Größte dynamische Punktgröße");
        px.type = core::SettingDescriptor::Type::Double;
        px.defaultValue = 8.0; px.minimum = 1; px.maximum = 32; px.decimals = 1; px.unit = QStringLiteral("px");
        px.order = 13;
        reg.add(px);
        core::SettingDescriptor pi;
        pi.key = QStringLiteral("view/pointInfo");
        pi.category = QStringLiteral("Darstellung/Punktwolke");
        pi.title = QStringLiteral("Punktzahl in der Statusleiste");
        pi.tooltip = QStringLiteral("Zeigt unten im Fenster, wie viele der vorhandenen Punkte gerade gezeichnet werden.");
        pi.type = core::SettingDescriptor::Type::Choice;
        pi.choices = {QStringLiteral("Aus"), QStringLiteral("Anzahl"), QStringLiteral("Anzahl und Prozent"),
                      QStringLiteral("Anzahl, Prozent und Octree-Knoten")};
        pi.defaultValue = 2; pi.order = 6;
        reg.add(pi);
        core::SettingDescriptor sh;
        sh.key = QStringLiteral("view/stationSpheres");
        sh.category = QStringLiteral("Darstellung/Standpunkte");
        sh.title = QStringLiteral("Standpunkte als Kugeln anzeigen");
        sh.tooltip = QStringLiteral("Zeigt an jedem Scannerstandpunkt eine transparente Kugel. Einzelne Standpunkte lassen sich "
                                    "im Projektbrowser ein- und ausblenden.");
        sh.type = core::SettingDescriptor::Type::Bool;
        sh.defaultValue = true; sh.order = 10;
        reg.add(sh);
        core::SettingDescriptor sd;
        sd.key = QStringLiteral("view/stationSphereDiameter");
        sd.category = QStringLiteral("Darstellung/Standpunkte");
        sd.title = QStringLiteral("Durchmesser");
        sd.tooltip = QStringLiteral("In Metern (Einheit der Punktwolke).");
        sd.type = core::SettingDescriptor::Type::Double;
        sd.defaultValue = 0.5; sd.minimum = 0.01; sd.maximum = 1000; sd.decimals = 2; sd.unit = QStringLiteral("m");
        sd.order = 20;
        reg.add(sd);
        core::SettingDescriptor sk;
        sk.key = QStringLiteral("view/stationSphereOwnColor");
        sk.category = QStringLiteral("Darstellung/Standpunkte");
        sk.title = QStringLiteral("Farbe des Standpunkts verwenden");
        sk.tooltip = QStringLiteral("Aus: alle Kugeln haben die Farbe unten. An: jede Kugel hat die Farbe ihres Standpunkts.");
        sk.type = core::SettingDescriptor::Type::Bool;
        sk.defaultValue = false; sk.order = 30;
        reg.add(sk);
        core::SettingDescriptor sc2;
        sc2.key = QStringLiteral("view/stationSphereColor");
        sc2.category = QStringLiteral("Darstellung/Standpunkte");
        sc2.title = QStringLiteral("Farbe");
        sc2.type = core::SettingDescriptor::Type::Color;
        sc2.defaultValue = QStringLiteral("#ffa500"); sc2.order = 40;
        reg.add(sc2);
        core::SettingDescriptor so;
        so.key = QStringLiteral("view/stationSphereOpacity");
        so.category = QStringLiteral("Darstellung/Standpunkte");
        so.title = QStringLiteral("Deckkraft");
        so.tooltip = QStringLiteral("1 = undurchsichtig, kleine Werte = transparent.");
        so.type = core::SettingDescriptor::Type::Double;
        so.defaultValue = 0.35; so.minimum = 0.05; so.maximum = 1.0; so.decimals = 2;
        so.order = 50;
        reg.add(so);
        core::SettingDescriptor td;
        td.key = QStringLiteral("view/targetMarkerDiameter");
        td.category = QStringLiteral("Darstellung/Ziele");
        td.title = QStringLiteral("Durchmesser der Zielmarken");
        td.tooltip = QStringLiteral("Erkannte Ziele erscheinen als Kugeln in dieser Größe (Meter). Ein- und ausblenden im Projektbrowser.");
        td.type = core::SettingDescriptor::Type::Double;
        td.defaultValue = 0.2; td.minimum = 0.01; td.maximum = 10; td.decimals = 2; td.unit = QStringLiteral("m");
        td.order = 10;
        reg.add(td);
        core::SettingDescriptor tc;
        tc.key = QStringLiteral("view/targetMarkerColor");
        tc.category = QStringLiteral("Darstellung/Ziele");
        tc.title = QStringLiteral("Farbe der Zielmarken");
        tc.type = core::SettingDescriptor::Type::Color;
        tc.defaultValue = QStringLiteral("#ff2bd6"); tc.order = 20;
        reg.add(tc);
        {
            core::SettingDescriptor hs;
            hs.key = QStringLiteral("clipbox/handleSize");
            hs.category = QStringLiteral("Darstellung/Begrenzungsquader");
            hs.title = QStringLiteral("Größe der Kugeln");
            hs.tooltip = QStringLiteral("Größe der Griffe, mit denen der Begrenzungsquader gezogen und verschoben wird.");
            hs.type = core::SettingDescriptor::Type::Double;
            hs.defaultValue = 12.0; hs.minimum = 3.0; hs.maximum = 80.0; hs.decimals = 0; hs.unit = QStringLiteral("px");
            hs.order = 10;
            reg.add(hs);
            core::SettingDescriptor hc0;
            hc0.key = QStringLiteral("clipbox/handleColor0");
            hc0.category = QStringLiteral("Darstellung/Begrenzungsquader");
            hc0.title = QStringLiteral("Farbe: Fläche −X");
            hc0.type = core::SettingDescriptor::Type::Color;
            hc0.defaultValue = QStringLiteral("#e03030"); hc0.order = 20;
            reg.add(hc0);
            core::SettingDescriptor hc1;
            hc1.key = QStringLiteral("clipbox/handleColor1");
            hc1.category = QStringLiteral("Darstellung/Begrenzungsquader");
            hc1.title = QStringLiteral("Farbe: Fläche +X");
            hc1.type = core::SettingDescriptor::Type::Color;
            hc1.defaultValue = QStringLiteral("#e03030"); hc1.order = 30;
            reg.add(hc1);
            core::SettingDescriptor hc2;
            hc2.key = QStringLiteral("clipbox/handleColor2");
            hc2.category = QStringLiteral("Darstellung/Begrenzungsquader");
            hc2.title = QStringLiteral("Farbe: Fläche −Y");
            hc2.type = core::SettingDescriptor::Type::Color;
            hc2.defaultValue = QStringLiteral("#30b030"); hc2.order = 40;
            reg.add(hc2);
            core::SettingDescriptor hc3;
            hc3.key = QStringLiteral("clipbox/handleColor3");
            hc3.category = QStringLiteral("Darstellung/Begrenzungsquader");
            hc3.title = QStringLiteral("Farbe: Fläche +Y");
            hc3.type = core::SettingDescriptor::Type::Color;
            hc3.defaultValue = QStringLiteral("#30b030"); hc3.order = 50;
            reg.add(hc3);
            core::SettingDescriptor hc4;
            hc4.key = QStringLiteral("clipbox/handleColor4");
            hc4.category = QStringLiteral("Darstellung/Begrenzungsquader");
            hc4.title = QStringLiteral("Farbe: Fläche −Z");
            hc4.type = core::SettingDescriptor::Type::Color;
            hc4.defaultValue = QStringLiteral("#3070e0"); hc4.order = 60;
            reg.add(hc4);
            core::SettingDescriptor hc5;
            hc5.key = QStringLiteral("clipbox/handleColor5");
            hc5.category = QStringLiteral("Darstellung/Begrenzungsquader");
            hc5.title = QStringLiteral("Farbe: Fläche +Z");
            hc5.type = core::SettingDescriptor::Type::Color;
            hc5.defaultValue = QStringLiteral("#3070e0"); hc5.order = 70;
            reg.add(hc5);
            core::SettingDescriptor hc6;
            hc6.key = QStringLiteral("clipbox/handleColor6");
            hc6.category = QStringLiteral("Darstellung/Begrenzungsquader");
            hc6.title = QStringLiteral("Farbe: Mitte (Quader verschieben)");
            hc6.type = core::SettingDescriptor::Type::Color;
            hc6.defaultValue = QStringLiteral("#e0c020"); hc6.order = 80;
            reg.add(hc6);
        }
        core::SettingDescriptor pj;
        pj.key = QStringLiteral("view/projection");
        pj.category = QStringLiteral("Darstellung");
        pj.title = QStringLiteral("Projektion");
        pj.tooltip = QStringLiteral("Zentralperspektive (wie das Auge: Nahes erscheint größer) oder Parallelperspektive "
                                    "(Maßstab unabhängig vom Abstand, Parallelen bleiben parallel). Umschalten auch über Ansicht > Projektion.");
        pj.type = core::SettingDescriptor::Type::Choice;
        pj.choices = {QStringLiteral("Zentralperspektive"), QStringLiteral("Parallelperspektive")};
        pj.defaultValue = 0; pj.order = 5;
        reg.add(pj);
        core::SettingDescriptor hh;
        hh.key = QStringLiteral("view/hideHorizontal");
        hh.category = QStringLiteral("Darstellung/Horizontale Flächen");
        hh.title = QStringLiteral("Horizontale Flächen ausblenden");
        hh.tooltip = QStringLiteral("Blendet Punkte auf waagerechten Flächen (Boden, Decken, Tischplatten) aus, sodass Wände, Stützen und "
                                    "Einbauten frei sichtbar sind. Die Punkte bleiben erhalten, sie werden nur nicht gezeichnet. "
                                    "Ein- und ausschalten auch über Ansicht > Horizontale Flächen ausblenden.");
        hh.type = core::SettingDescriptor::Type::Bool;
        hh.defaultValue = false; hh.order = 5;
        reg.add(hh);
        {   // Klassen ein- und ausblenden (Reiter Punkte)
            struct Cls { const char* key; const char* title; int order; };
            const Cls cls[] = {{"view/showClassGround", "Boden anzeigen", 10}, {"view/showClassBuilding", "Bauten anzeigen", 20},
                               {"view/showClassVegetation", "Vegetation anzeigen", 30}, {"view/showClassElevated", "Überirdisch anzeigen", 40},
                               {"view/showClassNone", "Nicht klassifizierte Punkte anzeigen", 50}};
            for (const Cls& c : cls) {
                core::SettingDescriptor d;
                d.key = QString::fromLatin1(c.key);
                d.category = QStringLiteral("Darstellung/Klassen");
                d.title = QString::fromUtf8(c.title);
                d.tooltip = QStringLiteral("Blendet die Punkte dieser Klasse aus oder ein (Reiter Punkte). Die Punkte bleiben erhalten, "
                                           "sie werden nur nicht gezeichnet. Wirkt erst, wenn die Punktwolke klassifiziert ist.");
                d.type = core::SettingDescriptor::Type::Bool;
                d.defaultValue = true; d.order = c.order;
                reg.add(d);
            }
            const struct { uint8_t id; const char* title; int order; } cols[] = {
                {2, "Farbe: Boden", 11}, {6, "Farbe: Bauten", 21}, {5, "Farbe: Vegetation", 31}, {64, "Farbe: Überirdisch", 41}, {0, "Farbe: Nicht klassifiziert", 51}};
            for (const auto& c : cols) {
                core::SettingDescriptor d;
                d.key = QStringLiteral("view/classColor") + QString::fromLatin1(core::classKeySuffix(c.id));
                d.category = QStringLiteral("Darstellung/Klassen");
                d.title = QString::fromUtf8(c.title);
                d.tooltip = QStringLiteral("Farbe der Klasse im Farbmodus „Farbe nach Klasse“. Auch änderbar per Doppelklick auf das Farbfeld im Projektbrowser (Knoten Klassen).");
                d.type = core::SettingDescriptor::Type::Color;
                const auto rgb = core::classColor(c.id);
                d.defaultValue = QColor(rgb[0], rgb[1], rgb[2]).name();
                d.order = c.order;
                reg.add(d);
            }
        }
        {   // Farben des Farbmodus "Normalen": je Hauptseite, bezogen auf die Richtung zum Standpunkt
            struct Side { const char* title; const char* tip; const char* def; };
            const Side sides[6] = {
                {"Fläche schaut nach rechts (+X)", "Die Normale zeigt, zum Standpunkt hin ausgerichtet, nach +X: Wandseite, die nach rechts (+X) blickt.", "#e03030"},
                {"Fläche schaut nach links (−X)", "Die Normale zeigt nach −X: Wandseite, die nach links blickt.", "#e09030"},
                {"Fläche schaut nach hinten (+Y)", "Die Normale zeigt nach +Y: Wandseite, die nach hinten blickt.", "#30b030"},
                {"Fläche schaut nach vorn (−Y)", "Die Normale zeigt nach −Y: Wandseite, die nach vorn blickt.", "#30b0b0"},
                {"Fläche schaut nach oben (+Z)", "Die Normale zeigt nach oben (+Z): Böden und Tischplatten (der Scanner steht darüber).", "#3070e0"},
                {"Fläche schaut nach unten (−Z)", "Die Normale zeigt nach unten (−Z): Decken (der Scanner steht darunter).", "#e0d030"}};
            for (int k = 0; k < 6; ++k) {
                core::SettingDescriptor nc;
                nc.key = QStringLiteral("view/normalColor%1").arg(k);
                nc.category = QStringLiteral("Darstellung/Normalenfarben");
                nc.title = QString::fromUtf8(sides[k].title);
                nc.tooltip = QString::fromUtf8(sides[k].tip) +
                             QStringLiteral(" Zwischenrichtungen mischen die Farben. Gilt für Ansicht > Farbmodus > Normalen.");
                nc.type = core::SettingDescriptor::Type::Color;
                nc.defaultValue = QString::fromLatin1(sides[k].def);
                nc.order = 10 + 10 * k;
                reg.add(nc);
            }
        }
        core::SettingDescriptor hn;
        hn.key = QStringLiteral("view/hideNoNormal");
        hn.category = QStringLiteral("Darstellung/Horizontale Flächen");
        hn.title = QStringLiteral("Punkte ohne Normale ausblenden");
        hn.tooltip = QStringLiteral("Blendet Punkte aus, für die sich keine Flächennormale berechnen lässt: vereinzelte Punkte, Streupunkte und "
                                    "Rauschen ohne Nachbarn. Dünn besetzte Flächen (weit entfernte Wände, ausgedünnte Anzeige) bleiben sichtbar. "
                                    "Die Punkte bleiben erhalten, sie werden nur nicht gezeichnet. "
                                    "Ein- und ausschalten auch über Ansicht > Punkte ohne Normale ausblenden.");
        hn.type = core::SettingDescriptor::Type::Bool;
        hn.defaultValue = false; hn.order = 7;
        reg.add(hn);
        core::SettingDescriptor ha;
        ha.key = QStringLiteral("view/hideHorizontalAngle");
        ha.category = QStringLiteral("Darstellung/Horizontale Flächen");
        ha.title = QStringLiteral("Neigungstoleranz");
        ha.tooltip = QStringLiteral("Größte Abweichung der Flächennormalen von der Senkrechten, bis zu der eine Fläche als horizontal gilt. "
                                    "Kleine Werte blenden nur ebene, waagerechte Flächen aus; große auch Rampen und schräge Dächer.");
        ha.type = core::SettingDescriptor::Type::Double;
        ha.defaultValue = 15.0; ha.minimum = 1.0; ha.maximum = 60.0; ha.decimals = 0; ha.unit = QStringLiteral("°"); ha.order = 10;
        reg.add(ha);
        core::SettingDescriptor hz;
        hz.key = QStringLiteral("view/showHorizon");
        hz.category = QStringLiteral("Darstellung/Horizontfläche");
        hz.title = QStringLiteral("Horizontfläche anzeigen");
        hz.tooltip = QStringLiteral("Halbtransparente waagerechte Ebene mit Gitter als Orientierungshilfe. "
                                    "Ein- und ausblenden auch mit dem Tastenkürzel.");
        hz.type = core::SettingDescriptor::Type::Bool;
        hz.defaultValue = false; hz.order = 10;
        reg.add(hz);
        {
            core::SettingDescriptor zc;
            zc.key = QStringLiteral("view/zoomToCursor");
            zc.category = QStringLiteral("Darstellung/Navigation");
            zc.title = QStringLiteral("3D-Ansicht: Mausrad zoomt zum Mauszeiger");
            zc.tooltip = QStringLiteral("An: Die Kamera fährt auf den Punkt unter dem Mauszeiger zu bzw. von ihm weg (wie in den Schnittfenstern). "
                                        "Aus: Zoomen auf die Bildmitte.");
            zc.type = core::SettingDescriptor::Type::Bool;
            zc.defaultValue = true; zc.order = 40;
            reg.add(zc);
            core::SettingDescriptor zs;
            zs.key = QStringLiteral("section/zoomToCursor");
            zs.category = QStringLiteral("Schnitte");
            zs.title = QStringLiteral("Schnittfenster: Mausrad zoomt zum Mauszeiger");
            zs.tooltip = QStringLiteral("An: Der Punkt unter dem Mauszeiger bleibt beim Zoomen stehen (der Rand wandert je nach Lage des Zeigers). "
                                        "Aus: Zoomen auf die Fenstermitte.");
            zs.type = core::SettingDescriptor::Type::Bool;
            zs.defaultValue = true; zs.order = 30;
            reg.add(zs);
        }
        {
            core::SettingDescriptor rb;
            rb.key = QStringLiteral("ui/ribbonIcons");
            rb.category = QStringLiteral("Darstellung/Ribbon");
            rb.title = QStringLiteral("Ribbon mit Symbolen (Versuch)");
            rb.tooltip = QStringLiteral("Reiter „Ansicht“ mit Symbolen, großen und kleinen Schaltflächen und einem Aufklappmenü für den Farbmodus. "
                                        "Ohne Haken wie bisher nur mit Text. Wirkt nach dem nächsten Neuaufbau der Leiste (z. B. Neustart).");
            rb.type = core::SettingDescriptor::Type::Bool;
            rb.defaultValue = true; rb.order = 10;
            reg.add(rb);
        }
        {
            core::SettingDescriptor ax;
            ax.key = QStringLiteral("view/showAxes");
            ax.category = QStringLiteral("Darstellung/Koordinatenkreuz");
            ax.title = QStringLiteral("Koordinatenkreuz anzeigen");
            ax.tooltip = QStringLiteral("Zeigt die Achsen des aktiven Koordinatensystems (X rot, Y grün, Z blau) am Ursprung des Systems. "
                                        "Liegt der Ursprung weit außerhalb der Punkte (Standardsystem), steht das Kreuz in der Mitte der Szene.");
            ax.type = core::SettingDescriptor::Type::Bool;
            ax.defaultValue = true; ax.order = 10;
            reg.add(ax);
            core::SettingDescriptor al;
            al.key = QStringLiteral("view/axesLength");
            al.category = QStringLiteral("Darstellung/Koordinatenkreuz");
            al.title = QStringLiteral("Länge der Achsen");
            al.tooltip = QStringLiteral("Länge der Achsen des Koordinatenkreuzes in Metern; 0 = automatisch (etwa 10 % der Szene, mindestens 1 m).");
            al.type = core::SettingDescriptor::Type::Double;
            al.defaultValue = 0.0; al.minimum = 0.0; al.maximum = 1000.0; al.decimals = 2; al.unit = QStringLiteral("m"); al.order = 20;
            reg.add(al);
        }
        core::SettingDescriptor hl;
        hl.key = QStringLiteral("view/horizonLevel");
        hl.category = QStringLiteral("Darstellung/Horizontfläche");
        hl.title = QStringLiteral("Höhe der Fläche");
        hl.tooltip = QStringLiteral("Lage der Ebene im Verhältnis zur Höhe der Punktwolke.");
        hl.type = core::SettingDescriptor::Type::Choice;
        hl.choices = {QStringLiteral("Unterkante der Punktwolke"), QStringLiteral("Mitte der Punktwolke"),
                      QStringLiteral("Oberkante der Punktwolke")};
        hl.defaultValue = 0; hl.order = 20;
        reg.add(hl);
        core::SettingDescriptor ho;
        ho.key = QStringLiteral("view/horizonOpacity");
        ho.category = QStringLiteral("Darstellung/Horizontfläche");
        ho.title = QStringLiteral("Deckkraft");
        ho.type = core::SettingDescriptor::Type::Double;
        ho.defaultValue = 0.25; ho.minimum = 0.05; ho.maximum = 1.0; ho.decimals = 2;
        ho.order = 30;
        reg.add(ho);
        core::SettingDescriptor hk;
        hk.key = QStringLiteral("shortcut/view.horizon");
        hk.category = QStringLiteral("Darstellung/Tastenkürzel");
        hk.title = QStringLiteral("Horizontfläche ein/aus");
        hk.tooltip = QStringLiteral("Tastenkombination, z. B. P oder Ctrl+H. Leer = keine Taste.");
        hk.type = core::SettingDescriptor::Type::Text;
        hk.defaultValue = QStringLiteral("P"); hk.order = 50;
        reg.add(hk);
        core::SettingDescriptor ck;
        ck.key = QStringLiteral("shortcut/view.clipbox");
        ck.category = QStringLiteral("Darstellung/Tastenkürzel");
        ck.title = QStringLiteral("Begrenzungsquader anzeigen/bearbeiten");
        ck.tooltip = QStringLiteral("Tastenkombination, z. B. Q oder Ctrl+B. Leer = keine Taste.");
        ck.type = core::SettingDescriptor::Type::Text;
        ck.defaultValue = QStringLiteral("Q"); ck.order = 51;
        reg.add(ck);
        core::SettingDescriptor cm;
        cm.key = QStringLiteral("view/startColorMode");
        cm.category = QStringLiteral("Darstellung/Punktwolke");
        cm.title = QStringLiteral("Farbmodus beim Laden");
        cm.tooltip = QStringLiteral("Mit welchem Farbmodus ein geladenes Projekt oder eine neue Punktwolke angezeigt wird. Die Auswahl im Ribbon "
                                    "(Ansicht > Farbmodus) wird hier gemerkt. Fehlen die nötigen Daten (z. B. keine Farben), gilt „Automatisch“: "
                                    "Originalfarben, sonst Höhenfarben.");
        cm.type = core::SettingDescriptor::Type::Choice;
        cm.defaultValue = 0; cm.order = 49;
        cm.choices = {QStringLiteral("Automatisch"), QStringLiteral("Original-RGB"), QStringLiteral("Intensität"), QStringLiteral("Höhenfarben"),
                      QStringLiteral("Scannerstandpunkt"), QStringLiteral("Normalen"), QStringLiteral("Reflektivität"), QStringLiteral("Farbe nach Klasse")};
        reg.add(cm);
        core::SettingDescriptor l;
        l.key = QStringLiteral("view/lodBudgetMpts");
        l.category = QStringLiteral("Darstellung/Leistung");
        l.category = QStringLiteral("Darstellung/Punktwolke");
        l.title = QStringLiteral("Maximale Anzahl angezeigter Punkte");
        l.tooltip = QStringLiteral("So viele Punkte werden höchstens gleichzeitig gezeichnet. Kleine Punktwolken werden darüber "
                                   "gleichmäßig ausgedünnt, große (Octree) laden nur so viele Detailstufen. Mehr Punkte ergeben "
                                   "ein dichteres Bild, brauchen aber eine stärkere Grafikkarte und ruckeln früher.");
        l.type = core::SettingDescriptor::Type::Double;
        l.defaultValue = 10.0; l.minimum = 0.5; l.maximum = 200; l.decimals = 1; l.unit = QStringLiteral("Mio. Punkte");
        l.order = 5;
        reg.add(l);
        {   // Schnittebenen in der 3D-Ansicht und Rahmen der Ansichten (Ausschnitte)
            for (int v = 0; v < 2; ++v) {
                const QString sfx = v ? QStringLiteral("V") : QStringLiteral("H");
                const QString nm = v ? QStringLiteral("senkrechte") : QStringLiteral("waagerechte");
                core::SettingDescriptor sc;
                sc.key = QStringLiteral("view/sectionColor") + sfx;
                sc.category = QStringLiteral("Darstellung/Schnitte");
                sc.title = QStringLiteral("Farbe der %1 Schnitte").arg(nm);
                sc.tooltip = QStringLiteral("Feste Farbe der %1 Schnittebenen in der 3D-Ansicht, unabhängig von der Blickrichtung. "
                                            "Gilt nicht, wenn „Schnittfarbe nach Flächennormale“ für diese Schnitte eingeschaltet ist.").arg(nm);
                sc.type = core::SettingDescriptor::Type::Color;
                sc.defaultValue = v ? QStringLiteral("#40bff2") : QStringLiteral("#f28c26");
                sc.order = 10 + 20 * v;
                reg.add(sc);
                core::SettingDescriptor sn;
                sn.key = QStringLiteral("view/sectionNormal") + sfx;
                sn.category = QStringLiteral("Darstellung/Schnitte");
                sn.title = QStringLiteral("Schnittfarbe der %1 Schnitte nach Flächennormale").arg(nm);
                sn.tooltip = QStringLiteral("Die %1 Schnittebenen bekommen die Farbe der Normalen (Optionen > Darstellung > Normalenfarben), die in "
                                            "die Blickrichtung des Schnitts zeigt (waagerecht: von oben, Normale −Z; senkrecht: in Richtung der Schnittnormalen). "
                                            "Die Blickrichtung lässt sich je Schnitt umkehren (Rechtsklick auf den Schnitt > Blickrichtung umkehren).").arg(nm);
                sn.type = core::SettingDescriptor::Type::Bool;
                sn.defaultValue = false; sn.order = 20 + 20 * v;
                reg.add(sn);
            }
            core::SettingDescriptor sa;
            sa.key = QStringLiteral("view/sectionArrows");
            sa.category = QStringLiteral("Darstellung/Schnitte");
            sa.title = QStringLiteral("Blickrichtungs-Pfeile an den Ecken");
            sa.tooltip = QStringLiteral("Zeigt an den vier Ecken jeder Schnittebene in der 3D-Ansicht einen kleinen Pfeil in Blickrichtung des Schnitts. "
                                        "Die Pfeilspitze liegt auf der Ecke; die Farbe entspricht der Schnittfarbe. Die Richtung lässt sich je Schnitt umkehren.");
            sa.type = core::SettingDescriptor::Type::Bool;
            sa.defaultValue = true; sa.order = 60;
            reg.add(sa);
            core::SettingDescriptor sl;
            sl.key = QStringLiteral("view/sectionArrowLength");
            sl.category = QStringLiteral("Darstellung/Schnitte");
            sl.title = QStringLiteral("Länge der Blickrichtungs-Pfeile");
            sl.tooltip = QStringLiteral("Länge der Pfeile an den Ecken in Prozent der kürzeren Seite der Schnittebene.");
            sl.type = core::SettingDescriptor::Type::Double;
            sl.defaultValue = 8.0; sl.minimum = 1.0; sl.maximum = 50.0; sl.decimals = 0; sl.unit = QStringLiteral("%");
            sl.order = 70;
            reg.add(sl);
            struct Box { const char* key; const char* title; const char* tip; const char* def; int order; };
            const Box boxes[3] = {
                {"view/viewBoxColor", "Rahmenfarbe der Ansichten", "Farbe der Ausschnitt-Rahmen (Ansichten), die weder gewählt noch im Hauptfenster angezeigt sind.", "#ff8c00", 10},
                {"view/viewBoxActiveColor", "Rahmenfarbe: im Hauptfenster angezeigt", "Farbe des Rahmens der Ansichten, die im Hauptfenster gerade angezeigt werden (Fenster „3D Auswahl“).", "#3cdc5a", 20},
                {"view/viewBoxSelectedColor", "Rahmenfarbe: gewählt", "Farbe des Rahmens der im Fenster „3D Auswahl“ gewählten Ansichten.", "#ffe600", 30}};
            for (const Box& b : boxes) {
                core::SettingDescriptor bc;
                bc.key = QString::fromLatin1(b.key);
                bc.category = QStringLiteral("Darstellung/Ansichtsboxen");
                bc.title = QString::fromUtf8(b.title);
                bc.tooltip = QString::fromUtf8(b.tip);
                bc.type = core::SettingDescriptor::Type::Color;
                bc.defaultValue = QString::fromLatin1(b.def);
                bc.order = b.order;
                reg.add(bc);
            }
            core::SettingDescriptor bw;
            bw.key = QStringLiteral("view/viewBoxLineWidth");
            bw.category = QStringLiteral("Darstellung/Ansichtsboxen");
            bw.title = QStringLiteral("Linienstärke der Rahmen");
            bw.tooltip = QStringLiteral("Linienstärke der Ansichts-Rahmen im Fenster „3D Auswahl“ und in der Rastervorschau.");
            bw.type = core::SettingDescriptor::Type::Double;
            bw.defaultValue = 2.5; bw.minimum = 1.0; bw.maximum = 10.0; bw.decimals = 1; bw.unit = QStringLiteral("px");
            bw.order = 40;
            reg.add(bw);
        }
        core::SettingDescriptor ob;
        ob.key = QStringLiteral("view/overviewBudgetMpts");
        ob.category = QStringLiteral("Darstellung/Punktwolke");
        ob.title = QStringLiteral("Punktzahl der 3D-Auswahl (Ausschnitte)");
        ob.tooltip = QStringLiteral("So viele Punkte zeigt das Fenster „3D Auswahl“ höchstens. 0 = wie das Hauptfenster "
                                    "(Maximale Anzahl angezeigter Punkte, dichtes Bild, die Vorschau braucht dann etwas länger). "
                                    "Kleinere Werte machen die Vorschau schneller.");
        ob.type = core::SettingDescriptor::Type::Double;
        ob.defaultValue = 0.0; ob.minimum = 0.0; ob.maximum = 200; ob.decimals = 1; ob.unit = QStringLiteral("Mio. Punkte");
        ob.order = 6;
        reg.add(ob);
        core::SettingDescriptor m;
        m.key = QStringLiteral("view/lodMinSpacingPx");
        m.category = QStringLiteral("Darstellung/Leistung");
        m.title = QStringLiteral("Gewünschter Punktabstand");
        m.tooltip = QStringLiteral("Es wird nachgeladen, bis benachbarte Punkte auf dem Bildschirm nur noch so weit "
                                   "auseinanderliegen. Kleinere Werte ergeben dichtere Bilder und mehr Ladevorgänge.");
        m.type = core::SettingDescriptor::Type::Double;
        m.defaultValue = 1.5; m.minimum = 0.5; m.maximum = 10; m.decimals = 1; m.unit = QStringLiteral("px");
        m.order = 20;
        reg.add(m);
        core::SettingDescriptor c;
        c.key = QStringLiteral("performance/nodeCacheMb");
        c.category = QStringLiteral("Darstellung/Leistung");
        c.title = QStringLiteral("Zwischenspeicher für Octree-Knoten");
        c.tooltip = QStringLiteral("Arbeitsspeicher, in dem bereits geladene Teile großer Punktwolken gehalten werden.");
        c.type = core::SettingDescriptor::Type::Int;
        c.defaultValue = 512; c.minimum = 64; c.maximum = 65536; c.unit = QStringLiteral("MB");
        c.order = 30;
        reg.add(c);
    }

    m_view = new render::PointCloudView;
    m_secRefreshTimer.setSingleShot(true);
    m_secRefreshTimer.setInterval(300);
    connect(&m_secRefreshTimer, &QTimer::timeout, this, [this] { refreshSectionWindows(); });
    connect(m_view, &render::PointCloudView::visibilityFilterChanged, this, [this] { m_secRefreshTimer.start(); });
    m_busyFilter = new BusyFilter(m_view);
    m_view->installEventFilter(m_busyFilter);
    m_progressTimer = new QTimer(this);
    m_progressTimer->setInterval(1000);                  // Prozentanzeige jede Sekunde
    connect(m_progressTimer, &QTimer::timeout, this, [this] { updateBuildLabel(); });
    ctx.windowHost()->setCentralWidget(m_view);   // Besitz geht an das Fenster
    m_view->installEventFilter(this);
    m_horizonShortcut = new QShortcut(QKeySequence(), m_view);
    m_horizonShortcut->setContext(Qt::WindowShortcut);
    connect(m_horizonShortcut, &QShortcut::activated, this, [this] {
        auto& st = m_ctx->settings();
        st.setValue(QStringLiteral("view/showHorizon"), !st.boolValue(QStringLiteral("view/showHorizon")));
    });
    m_clipShortcut = new QShortcut(QKeySequence(), m_view);
    m_clipShortcut->setContext(Qt::WindowShortcut);
    connect(m_clipShortcut, &QShortcut::activated, this, [this] { m_ctx->commands().execute(QStringLiteral("view.clip.edit"), *m_ctx); });
    // Auswahl von Scans: Picken / Fenster im Viewer, Hervorhebung der gewaehlten Scans
    connect(m_view, &render::PointCloudView::stationsSelected, this, [this](std::vector<int> idx, int op) {
        const auto& sts = m_ctx->stations().stations();
        QSet<QString> ids;
        for (int i : idx)
            if (i >= 0 && static_cast<size_t>(i) < sts.size())
                ids.insert(sts[static_cast<size_t>(i)].internalId);
        auto& sel = m_ctx->selection();
        if (op == 1) sel.add(ids);
        else if (op == 2) sel.toggle(ids);
        else sel.set(ids);
    });
    // Auswahl von Punkten (Reiter Punkte): Fenster aufziehen -> Volumen in Weltkoordinaten
    connect(m_view, &render::PointCloudView::pointWindowSelected, this, [this](std::vector<std::array<double, 4>> planes, int op) {
        auto& ps = m_ctx->pointSelection();
        if (planes.empty()) {
            if (op == 0)
                ps.clear();
            return;
        }
        core::SelVolume v;
        for (auto p : planes) {
            p[3] -= p[0] * m_ref[0] + p[1] * m_ref[1] + p[2] * m_ref[2];    // Szene -> Welt
            v.planes.push_back(p);
        }
        if (op == 0)
            ps.set({std::move(v)});
        else
            ps.add(std::move(v));
    });
    connect(&ctx.pointSelection(), &core::PointSelection::changed, this, [this] { updateSelectionVolumes(true); });
    // Gizmo: Verschieben und Drehen der gewaehlten Scans
    m_view->setGizmoTiltConfirm([this](int axis) -> bool {
        QMessageBox box(m_view);
        box.setIcon(QMessageBox::Question);
        box.setWindowTitle(QStringLiteral("Neigung ändern"));
        box.setText(QStringLiteral("Der Scan ist auf „Horizontale beibehalten“ gestellt."));
        box.setInformativeText(QStringLiteral("Wenn du die Neigung (Drehung um %1) änderst, wird diese Einstellung in den "
                                              "Eigenschaften der Transformation des Scans auf „Horizontale nicht beibehalten“ "
                                              "umgestellt.").arg(axis == 0 ? QStringLiteral("X") : QStringLiteral("Y")));
        QPushButton* ok = box.addButton(QStringLiteral("Neigung zulassen"), QMessageBox::AcceptRole);
        box.addButton(QStringLiteral("Abbrechen"), QMessageBox::RejectRole);
        box.exec();
        if (box.clickedButton() != ok)
            return false;
        m_ctx->registration().setKeepHorizontal(selectedScanIds(), false);
        return true;
    });
    // Weltbewegung des Gizmos (Verschiebung t oder Drehung um die Achse durch den Gizmo-Punkt)
    auto gizmoDelta = [this](const std::array<double, 3>& t, int axis, double angle) {
        base::Matrix4d D = base::Matrix4d::Identity();
        if (axis < 0) {
            D(0, 3) = t[0]; D(1, 3) = t[1]; D(2, 3) = t[2];
        } else {
            const double c = std::cos(angle), s = std::sin(angle);
            base::Matrix4d R = base::Matrix4d::Identity();
            if (axis == 0)      { R(1, 1) = c;  R(1, 2) = -s; R(2, 1) = s;  R(2, 2) = c; }
            else if (axis == 1) { R(0, 0) = c;  R(0, 2) = s;  R(2, 0) = -s; R(2, 2) = c; }
            else                { R(0, 0) = c;  R(0, 1) = -s; R(1, 0) = s;  R(1, 1) = c; }
            const base::Vec3d p(m_gizmoWorld[0], m_gizmoWorld[1], m_gizmoWorld[2]);
            D = R;                                           // x' = R (x - p) + p
            for (int i = 0; i < 3; ++i)
                D(i, 3) = p[i] - (R(i, 0) * p[0] + R(i, 1) * p[1] + R(i, 2) * p[2]);
        }
        return D;
    };
    // Vorschau waehrend des Ziehens: Schnittfenster zeigen die bewegten Scans in Echtzeit
    connect(m_view, &render::PointCloudView::gizmoMoving, this, [this, gizmoDelta](std::array<double, 3> t, int axis, double angle) {
        const QStringList scans = selectedScanIds();
        if (scans.isEmpty())
            return;
        const base::Matrix4d D = gizmoDelta(t, axis, angle);
        QVector<double> d16(16);
        for (int r = 0; r < 4; ++r)
            for (int k = 0; k < 4; ++k)
                d16[r * 4 + k] = D(r, k);
        m_ctx->registration().previewDelta(scans, d16);
    });
    connect(m_view, &render::PointCloudView::gizmoReleased, this, [this, gizmoDelta](std::array<double, 3> t, int axis, double angle) {
        const QStringList scans = selectedScanIds();
        if (scans.isEmpty())
            return;
        const base::Matrix4d D = gizmoDelta(t, axis, angle);
        const QStringList skipped = m_ctx->registration().applyWorldDelta(scans, D);
        if (skipped.size() >= scans.size())
            m_ctx->registration().previewCleared();             // nichts wurde bewegt: Vorschau zuruecknehmen
        if (!skipped.isEmpty()) {
            int fixedCount = 0;
            for (const QString& id : skipped)
                fixedCount += m_ctx->registration().isFixed(id) ? 1 : 0;
            QString text;
            if (fixedCount > 0)
                text += QStringLiteral("%1 Scan(s) sind festgehalten und wurden nicht bewegt.\n").arg(fixedCount);
            if (fixedCount < skipped.size())
                text += QStringLiteral("Für %1 Scan(s) ist „Horizontale beibehalten“ eingestellt; sie wurden nicht geneigt.")
                            .arg(skipped.size() - fixedCount);
            QMessageBox::information(m_view, QStringLiteral("Nicht bewegt"), text.trimmed());
        }
    });
    connect(&ctx.registration(), &core::RegistrationManager::changed, this, [this] { updateGizmo(); });

    auto updateHighlight = [this] {
        const auto& sts = m_ctx->stations().stations();
        auto& sel = m_ctx->selection();
        {   // gewaehlte Scans, die es nicht mehr gibt (neues Projekt, Loeschen), abwaehlen
            QSet<QString> gone;
            for (const QString& id : sel.stations()) {
                bool found = false;
                for (const auto& st : sts)
                    if (st.internalId == id) { found = true; break; }
                if (!found)
                    gone.insert(id);
            }
            if (!gone.isEmpty())
                sel.remove(gone);   // loest changed erneut aus; die Hervorhebung wird dort aktualisiert
        }
        std::vector<uint8_t> flags;
        if (sel.count() > 0) {
            flags.assign(sts.size(), 0);
            for (size_t i = 0; i < sts.size(); ++i)
                flags[i] = sel.isSelected(sts[i].internalId) ? 1 : 0;
        }
        m_view->setHighlightedStations(std::move(flags));
    };
    connect(&ctx.selection(), &core::SelectionManager::changed, this, updateHighlight);
    connect(&ctx.stations(), &core::ScanStationManager::changed, this, updateHighlight);
    connect(&ctx.selection(), &core::SelectionManager::targetChanged, this, [this] {
        m_view->setSelectionTarget(static_cast<int>(m_ctx->selection().target()));
    });
    connect(&ctx.selection(), &core::SelectionManager::changed, this, [this] { updateSpheres(); });
    connect(&ctx.selection(), &core::SelectionManager::modeChanged, this, [this] {
        m_pointWindowActive = false;                 // ein anderer Auswahlmodus beendet die Punktauswahl per Fenster
        m_view->setSelectionMode(static_cast<int>(m_ctx->selection().mode()));
    });
    connect(&ctx.stations(), &core::ScanStationManager::panoramaRequested, this, [this](const QString& stationId) {
        const int i = m_ctx->stations().indexOf(stationId);
        if (i >= 0)
            showPanorama(i);
    });
    connect(m_view, &render::PointCloudView::stationDoubleClicked, this, [this](int idx) { showPanorama(idx); });
    // Schnitte: Ebenen in der Ansicht, Ziehen am Pfeil, Doppelklick oeffnet das Fenster
    connect(&ctx.sections(), &core::SectionManager::changed, this, [this] {
        // Schnell aufeinanderfolgende Aenderungen (mehrfaches Klicken auf Haken) zu einer Neuzeichnung zusammenfassen
        if (m_secPlanesPending)
            return;
        core::PerfLog::mark("Schnitte geändert (Haken, Anlegen, Ausdehnung, Ziehen)");
        m_secPlanesPending = true;
        QTimer::singleShot(30, this, [this] {
            m_secPlanesPending = false;
            updateSectionPlanes();
        });
    });
    connect(&ctx.coordinateSystems(), &core::CoordinateSystemManager::changed, this, [this] { updateHorizon(); });   // Kreuz, Horizontflaeche, Ansichtswuerfel
    connect(m_view, &render::PointCloudView::sectionMoving, this, [this](const QString& id, double zScene) {
        m_ctx->sections().moveTemporarily(id, zScene + m_ref[2]);
    });
    connect(m_view, &render::PointCloudView::sectionMoved, this, [this](const QString& id, double zScene) {
        m_ctx->sections().setZ(id, zScene + m_ref[2]);
        updateSectionPlanes();
    });
    // Ziehen an den Raendern: Ausdehnung bzw. Schnittbreite; waehrend des Ziehens folgt das Schnittfenster, beim Loslassen wird gespeichert
    connect(m_view, &render::PointCloudView::sectionEdited, this,
            [this](const QString& id, std::array<double, 4> e, double thickness, bool extentChanged, bool finished) {
        const core::Section* s = m_ctx->sections().find(id);
        if (!s)
            return;
        if (extentChanged)
            m_ctx->sections().setGeometry(id, e[0] + m_ref[0], e[1] + m_ref[0], e[2] + m_ref[1], e[3] + m_ref[1], thickness, !finished);
        else if (finished)
            m_ctx->sections().setWidth(id, thickness);
        else
            m_ctx->sections().setWidthTemporarily(id, thickness);                // Breite aendert sich, die Ausdehnung bleibt wie sie war
    });
    // Senkrechte Ebene in der 3D-Ansicht verschoben/gedreht/veraendert: waehrend des Ziehens folgt das Fenster, beim Loslassen wird gespeichert
    connect(m_view, &render::PointCloudView::pointPicked, this, [this](double x, double y, double z) { coordinatePointPicked(x, y, z); });
    connect(m_view, &render::PointCloudView::pointPickMissed, this, [this] {
        if (m_csPicking && m_ctx && m_ctx->windowHost())
            m_ctx->windowHost()->showStatusMessage(QStringLiteral("Hier ist kein Punkt – bitte direkt auf die Punktwolke klicken (Esc bricht ab)."));
    });
    connect(m_view, &render::PointCloudView::pickCancelled, this, [this] { cancelCoordinatePick(true); });
    connect(m_view, &render::PointCloudView::verticalEdited, this,
            [this](const QString& id, double cx, double cy, double az, double u0, double u1, double z0, double z1, bool finished) {
        const core::Section* s = m_ctx->sections().find(id);
        if (!s)
            return;
        double deg = az * 180.0 / 3.14159265358979323846;
        deg = std::fmod(deg, 360.0);
        m_ctx->sections().setVertical(id, cx + m_ref[0], cy + m_ref[1], deg, u0, u1, z0 + m_ref[2], z1 + m_ref[2], s->width, !finished);
        if (finished)
            updateSectionPlanes();
    });
    // Schnittbilder fuer den Registrierungsbericht
    ctx.sections().setReportRenderer([this](const QString& id, const core::SectionManager::Transforms& b, const core::SectionManager::Transforms& a,
                                             int w, int h, QByteArray& bp, QByteArray& ap) {
        return pcviewer::renderSectionForReport(*m_ctx, id, b, a, w, h, bp, ap);
    });
    connect(&ctx.sections(), &core::SectionManager::createViewRequested, this, [this](const QString& id) { createViewFromSection(id); });
    connect(&ctx.sections(), &core::SectionManager::fitToViewRequested, this, [this](const QString& id) { fitSectionToView(id); });
    connect(m_view, &render::PointCloudView::sectionDoubleClicked, this, [this](const QString& id) { showSection(id); });
    connect(&ctx.sections(), &core::SectionManager::openRequested, this, [this](const QString& id) { showSection(id); });
    connect(m_view, &render::PointCloudView::targetContextRequested, this, [this](const QString& id, const QPoint& pos) { showTargetMenu(id, pos); });
    connect(&ctx.stations(), &core::ScanStationManager::enhanceRequested, this, [this](const QString& id) { enhancePanorama(id); });
    connect(&ctx.stations(), &core::ScanStationManager::changed, this, [this] { refreshPanoImage(); });
    connect(&ctx.targets(), &core::TargetManager::panoramaRequested, this, [this](const QString& targetId) { showTargetPanorama(targetId); });
    // Begrenzung der Anzeige durch einen Quader (Teilansichten, siehe ViewManager)
    // Leistungsprotokoll: Einstellungen anwenden und einen Wächter starten, der Hänger der Oberfläche meldet
    ctx.applyPerfSettings();
    if (core::PerfLog::enabled())
        ctx.log(QStringLiteral("Leistungsprotokoll aktiv: %1").arg(ctx.perfLogPath()));
    {
        auto* beat = new QTimer(this);
        beat->setInterval(100);
        auto last = std::make_shared<QElapsedTimer>();
        last->start();
        connect(beat, &QTimer::timeout, this, [last] {
            const qint64 gap = last->restart();
            if (gap > 400 && core::PerfLog::enabled())
                core::PerfLog::stall(static_cast<double>(gap));
        });
        beat->start();
    }
    connect(&ctx.views(), &core::ViewManager::clipChanged, this, [this] { core::PerfLog::mark("Ausschnitt/Begrenzung geändert"); onClipChanged(); });
    connect(&ctx.views(), &core::ViewManager::editingChanged, this, [this] { onEditingChanged(); });
    m_clipRefreshTimer = new QTimer(this);
    m_clipRefreshTimer->setSingleShot(true);
    m_clipRefreshTimer->setInterval(900);
    connect(m_clipRefreshTimer, &QTimer::timeout, this, [this] {
        if (m_clipDirty && !m_shutdown) {
            m_clipDirty = false;
            scheduleRefresh({});                // Ruhe: Punktbudget jetzt auf den Quader verteilen
        }
    });
    connect(m_view, &render::PointCloudView::clipBoxEdited, this, [this](std::array<double, 6> b, double yaw, bool finished) {
        if (!m_haveRef)
            return;
        if (!finished) {
            m_clipRefreshTimer->stop();         // mitten in der Bearbeitung nichts neu aufbauen
            return;
        }
        m_selfClip = true;                      // der Quader steht schon richtig im Viewer
        m_ctx->views().setClip(sceneToWorld(b), yaw);
        m_selfClip = false;
        if (m_clipDirty)
            m_clipRefreshTimer->start();
    });
    for (size_t i = 0; i < std::size(kAxisViews); ++i) {
        auto* sc = new QShortcut(QKeySequence(), m_view);
        sc->setContext(Qt::WindowShortcut);
        const AxisView a = kAxisViews[i];
        connect(sc, &QShortcut::activated, this, [this, a] { setViewAxis(a.x, a.y, a.z); });
        m_shortcuts.push_back(sc);
    }

    m_throttle.setSingleShot(true);
    m_throttle.setInterval(250);       // Entprellen: erst nachladen, wenn die Kamera kurz ruhig ist
    connect(&m_throttle, &QTimer::timeout, this, [this] { requestLod(false); });
    m_sizeTimer.setSingleShot(true);
    m_sizeTimer.setInterval(200);   // wartet das Ende der Bewegung ab (jede Kamerabewegung startet neu)
    connect(&m_sizeTimer, &QTimer::timeout, this, [this] { applyPointSize(); });
    connect(m_view, &render::PointCloudView::cameraChanged, this, [this] {
        if (m_clipRefreshTimer && m_clipRefreshTimer->isActive())
            m_clipRefreshTimer->start();        // Neuaufbau erst, wenn auch die Kamera ruht
        // Ansicht wirklich veraendert (nicht nur Clipping-Bereich): vorlaeufige Punktgroesse verwerfen
        if (m_manualSize > 0 && m_view && m_view->cameraState().pose != m_manualPose) {
            m_manualSize = -1;
            m_sizeTimer.start();
        }
        // Szene im Speicher: dynamische Punktgroesse folgt der Kamera (Octree-Szenen nach dem Nachladen)
        // Auch bei Octree-Szenen: die Groesse sofort aus den gerade gezeigten Punkten neu berechnen, nicht erst nach dem Nachladen
        if (m_ctx->settings().intValue(QStringLiteral("view/pointSizeMode")) == 1)
            m_sizeTimer.start();
        if (!m_sources.empty())
            m_throttle.start();         // startet bei jeder Bewegung neu: waehrend des Drehens wird nichts geladen
    });
    connect(&reg, &core::SettingsRegistry::changed, this, [this](const QString& key) {
        applySettings();
        if (key.startsWith(QStringLiteral("view/section")) || key.startsWith(QStringLiteral("view/normalColor")))
            updateSectionPlanes();
        if (key.startsWith(QStringLiteral("registration/")))
            updateGizmo();
        if (key == QStringLiteral("view/pointInfo"))
            reportPoints(m_lastShown, m_totalPoints, m_lastNodes);
        else if (key == QStringLiteral("view/lodBudgetMpts"))
            scheduleRefresh({});                    // auch der Teil im Speicher richtet sich nach dem Budget
        else if (key.startsWith(QStringLiteral("view/lod")) || key == QStringLiteral("view/pointSizeMethod")
                 || key == QStringLiteral("view/pointSizeBackground") || key == QStringLiteral("view/pointSizePauseEdit")) {
            m_memMeasured = false;
            requestLod(true);
            applyPointSize();
        }
    });
    // Schieberegler fuer die Punktgroesse in der Statusleiste
    {
        auto* box = new QWidget;
        auto* lay = new QHBoxLayout(box);
        lay->setContentsMargins(6, 0, 6, 0);
        lay->setSpacing(6);
        lay->addWidget(new QLabel(QStringLiteral("Punktgröße")));
        m_sizeSlider = new QSlider(Qt::Horizontal);
        m_sizeSlider->setRange(1, 16);                 // ganze Pixel
        m_sizeSlider->setFixedWidth(140);
        m_sizeSlider->setToolTip(QStringLiteral("Punktgröße in Pixeln. Bei dynamischer Größe zeigt der Regler die aktuelle "
                                                "(gerundete) Größe; ein Verstellen gilt nur bis zur nächsten Änderung der Ansicht."));
        m_sizeLabel = new QLabel;
        m_sizeLabel->setMinimumWidth(36);
        m_dynCheck = new QCheckBox(QStringLiteral("Dynamisch"));
        m_dynCheck->setToolTip(QStringLiteral("Punktgröße automatisch an die Dichte der Punkte anpassen"));
        lay->addWidget(m_sizeSlider);
        lay->addWidget(m_sizeLabel);
        lay->addWidget(m_dynCheck);
        const double v = reg.doubleValue(QStringLiteral("view/pointSize"));
        m_sizeSlider->setValue(static_cast<int>(std::lround(v)));
        m_sizeLabel->setText(QStringLiteral("%1 px").arg(std::lround(v)));
        m_dynCheck->setChecked(reg.intValue(QStringLiteral("view/pointSizeMode")) == 1);
        connect(m_sizeSlider, &QSlider::valueChanged, this, [this](int px) {
            // Anzeige sofort mitfuehren: applyPointSize() fasst Regler und Text waehrend des Ziehens nicht an
            if (m_sizeLabel)
                m_sizeLabel->setText(QStringLiteral("%1 px").arg(px));
            if (m_ctx->settings().intValue(QStringLiteral("view/pointSizeMode")) == 1) {
                // Dynamisch: nur vorlaeufig setzen. Bei der naechsten Aenderung der Ansicht wird wieder normal berechnet.
                m_manualSize = px;
                if (m_view)
                    m_manualPose = m_view->cameraState().pose;
                applyPointSize();
            } else {
                m_ctx->settings().setValue(QStringLiteral("view/pointSize"), static_cast<double>(px));   // meldet changed -> applySettings
            }
        });
        connect(m_sizeSlider, &QSlider::sliderReleased, this, [this] { applyPointSize(); });   // nach dem Ziehen Regler und Text mit der echten Groesse abgleichen
        connect(m_dynCheck, &QCheckBox::toggled, this, [this](bool on) {
            m_ctx->settings().setValue(QStringLiteral("view/pointSizeMode"), on ? 1 : 0);
        });
        // Feste Mindestbreite, damit die Statusleiste das Feld bei langem Text nicht auf Null zusammendrueckt.
        box->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Preferred);
        box->setMinimumWidth(box->sizeHint().width());
        box->setObjectName(QStringLiteral("PointSizeControls"));
        ctx.windowHost()->addStatusWidget(box);
        box->show();
    }
    applySettings();
    showEmptyScene();                                   // Startansicht: Grundfläche mittig

    // Jeder neue oder entfernte Datensatz aktualisiert die Ansicht, egal welches Modul ihn angelegt hat.
    // Mehrere Datensaetze kurz nacheinander (Datei mit vielen Scans) ergeben nur einen Neuaufbau.
    connect(&ctx.data(), &core::DataManager::datasetAdded, this, [this](const QString& id) { scheduleRefresh(id); });
    connect(&ctx.data(), &core::DataManager::datasetVisibilityChanged, this, [this](const QString&) { core::PerfLog::mark("Sichtbarkeit eines Scans geändert"); scheduleRefresh({}); });
    connect(&ctx.stations(), &core::ScanStationManager::changed, this, [this] {
        scheduleSpheres();
        if (m_view && m_mode == static_cast<int>(render::ColorMode::Station) && m_ctx)
            m_view->setStationColors(m_ctx->stations().colors());      // geaenderte Scanfarbe: Ansicht neu faerben (rebuild nur bei Unterschied)
    });
    connect(&ctx.targets(), &core::TargetManager::changed, this, [this] { scheduleSpheres(); });
    connect(&ctx.registration(), &core::RegistrationManager::applied, this, [this] { scheduleRefresh({}); });
    connect(&ctx.data(), &core::DataManager::residencyProgress, this, [this](int pct) {
        m_residencyPct = pct;
        updateLoadLabel();
        reportPoints(m_lastShown, m_totalPoints, m_lastNodes);       // Statuszeile mit Fortschritt neu schreiben
    });
    connect(&ctx.data(), &core::DataManager::datasetClassesChanged, this, [this](const QString&) { scheduleRefresh({}); });
    connect(&ctx.data(), &core::DataManager::datasetResidencyChanged, this, [this](const QString&) { scheduleRefresh({}); });
    connect(&ctx.data(), &core::DataManager::datasetRemoved, this, [this](const QString&) { scheduleRefresh({}); });
    connect(&ctx.data(), &core::DataManager::datasetsReset, this, [this] {
        // Projekt geladen oder neues Projekt: Farbmodus nach dem zuletzt geladenen Datensatz waehlen.
        const auto& all = m_ctx->data().datasets();
        // Die alte Punktwolke sofort entfernen, sonst bleibt sie sichtbar, bis das neue Projekt angezeigt wird.
        ++m_generation;
        m_sources.clear(); m_selNodes.reset(); m_dataSpacing = -1;
        m_memChunk.reset();
        m_haveLast = false;
        if (m_view) {
            m_view->setScene(core::PointCloudChunk{}, {}, static_cast<render::ColorMode>(m_mode), /*resetCamera=*/false);
            m_view->setStationPositions({});
        }
        m_loadingProject = !all.empty();
        setBusy(m_loadingProject, QStringLiteral("Projekt wird angezeigt …"));     // gesperrt, bis die Punkte da sind
        scheduleRefresh(all.empty() ? QString() : all.back().datasetId);
    });
    return true;
}

void ViewerModule::updateLoadLabel()
{
    if (!m_view)
        return;
    if (m_residencyPct < 0) {
        if (m_loadLabel)
            m_loadLabel->hide();
        return;
    }
    if (!m_loadLabel) {
        m_loadLabel = new QLabel(m_view);
        m_loadLabel->setAlignment(Qt::AlignCenter);
        m_loadLabel->setAttribute(Qt::WA_TransparentForMouseEvents);
        m_loadLabel->setStyleSheet(QStringLiteral(
            "background: rgba(25, 25, 25, 190); color: white; font-size: 10pt; padding: 5px 14px; border-radius: 6px;"));
    }
    m_loadLabel->setText(QStringLiteral("Punkte werden in den Arbeitsspeicher geladen … %1 %  (Sie können schon arbeiten)").arg(m_residencyPct));
    m_loadLabel->adjustSize();
    m_loadLabel->move((m_view->width() - m_loadLabel->width()) / 2, 12);
    m_loadLabel->show();
    m_loadLabel->raise();
}

void ViewerModule::shutdown()
{
    m_shutdown = true;
    ++m_generation;          // laufende Auswahl bricht ab
    m_throttle.stop();
    m_pool.waitForDone();
    m_buildPool.waitForDone();
}

namespace {
// Punkte eines Standpunkts fuer das berechnete Panorama (Hintergrund-Thread).
struct PanoSource {
    std::vector<std::shared_ptr<core::PointCloudChunk>> chunks;
    std::shared_ptr<core::OctreeFile> octree;
    base::Matrix4d T = base::Matrix4d::Identity();
};

// Quellen (Punkte, Lage) eines Standpunkts fuer das Panorama. false: keine Punkte oder keine Lage.
bool collectPanoSources(const core::ApplicationContext& ctx, const core::ScanStation& st, std::vector<PanoSource>& sources,
                        base::Vec3d& center, size_t& available)
{
    center = st.position;
    bool haveCenter = st.hasPosition;
    available = 0;
    for (const QString& scanId : st.scanIds) {
        const core::PointCloudDataset* ds = ctx.data().dataset(scanId);
        if (!ds)
            continue;
        PanoSource s;
        s.chunks = ds->chunks;
        s.octree = ds->lodOctree();
        s.T = ctx.transforms().get(scanId);
        if (ctx.transforms().has(scanId)) {
            center = transformPoint(s.T, 0, 0, 0);
            haveCenter = true;
        }
        available += static_cast<size_t>(std::max<qint64>(0, ds->pointCount));
        sources.push_back(std::move(s));
    }
    return !sources.empty() && haveCenter;
}

core::PanoramaLayers computePanorama(const std::vector<PanoSource>& sources, const base::Vec3d& center, uint32_t stationIdx,
                                     size_t budget, int width, int height, const std::atomic<quint64>& seq, quint64 mySeq)
{
    core::PanoramaBuilder builder(width, height);
    size_t used = 0;
    auto addChunk = [&](const core::PointCloudChunk& c, const base::Matrix4d& T, float iLo, float iHi) {
        const size_t n = c.pointCount();
        const bool haveIdx = c.stationIdx.size() == n;
        const bool haveInt = c.intensity.size() == n;
        (void)iLo; (void)iHi;
        for (size_t i = 0; i < n; ++i) {
            if (haveIdx && c.stationIdx[i] != stationIdx)
                continue;
            const base::Vec3d w = transformPoint(T, c.origin[0] + c.xyz[3 * i], c.origin[1] + c.xyz[3 * i + 1],
                                                 c.origin[2] + c.xyz[3 * i + 2]);
            uint8_t r = 200, g = 200, b = 200;
            if (c.rgb.size() == c.xyz.size()) {
                r = c.rgb[3 * i]; g = c.rgb[3 * i + 1]; b = c.rgb[3 * i + 2];
            }
            builder.add(w[0] - center[0], w[1] - center[1], w[2] - center[2], r, g, b,
                        haveInt ? c.intensity[i] : std::numeric_limits<float>::quiet_NaN());
            ++used;
        }
    };
    for (const PanoSource& s : sources) {
        if (seq.load() != mySeq)
            return {};
        for (const auto& c : s.chunks) {
            float lo = 1e30f, hi = -1e30f;
            for (float v : c->intensity) { lo = std::min(lo, v); hi = std::max(hi, v); }
            addChunk(*c, s.T, lo, hi);
        }
        if (s.octree) {
            const auto& nodes = s.octree->nodes();
            std::vector<uint32_t> order(nodes.size());
            for (size_t i = 0; i < order.size(); ++i)
                order[i] = static_cast<uint32_t>(i);
            std::stable_sort(order.begin(), order.end(),
                             [&](uint32_t a, uint32_t b) { return nodes[a].level < nodes[b].level; });   // grob nach fein
            const float lo = static_cast<float>(s.octree->intensityMin()), hi = static_cast<float>(s.octree->intensityMax());
            for (uint32_t id : order) {
                if (used >= budget || seq.load() != mySeq)
                    break;
                if (auto chunk = s.octree->readNode(id))
                    addChunk(*chunk, s.T, lo, hi);
            }
        }
    }
    if (seq.load() != mySeq)
        return {};
    return builder.finishLayers(width >= 4096 ? 6 : 4);
}

// Fortschritt eines Teilschritts auf einen Bereich des Gesamtbalkens abbilden.
class ScaledSink : public core::ProgressSink {
public:
    ScaledSink(core::ProgressSink& base, int from, int to) : m_base(base), m_from(from), m_to(to) {}
    void report(int percent) override { m_base.report(m_from + (m_to - m_from) * std::clamp(percent, 0, 100) / 100); }
    bool isCancelled() const override { return m_base.isCancelled(); }
private:
    core::ProgressSink& m_base;
    int m_from, m_to;
};

struct StationTargets {
    std::vector<core::DetectedTarget> targets;
    QString message;
    bool ok = false;
    QString storeSig;                       // fuer den Zwischenspeicher im Projekt
    int storeW = 0, storeH = 0;
    QByteArray encIntensity, encDepth;      // leer = nichts zu speichern
};

core::GrayImage grayFromQImage(const QImage& image)
{
    const QImage rgb = image.convertToFormat(QImage::Format_RGB888);
    if (rgb.isNull())
        return {};
    std::vector<uint8_t> buf(static_cast<size_t>(rgb.width()) * static_cast<size_t>(rgb.height()) * 3);
    for (int y = 0; y < rgb.height(); ++y)
        std::copy_n(rgb.constScanLine(y), static_cast<size_t>(rgb.width()) * 3, buf.begin() + static_cast<std::ptrdiff_t>(y) * rgb.width() * 3);
    return core::grayFromRgb(buf.data(), rgb.width(), rgb.height());
}

core::AffineMatcher makeMatcher(const core::TargetTemplate& tpl)
{
    const core::GrayImage g = grayFromQImage(QImage::fromData(tpl.image));
    return core::AffineMatcher(g, tpl.centerX, tpl.centerY, tpl.squarePx);
}

// Kamerabild des Standpunkts in der gewaehlten Fassung (Original oder mit der Intensitaet geschaerft)
const QByteArray& shownCameraBytes(const core::ScanStation& st)
{
    return st.panoramaShown == 1 && !st.panoramaEnhanced.isEmpty() ? st.panoramaEnhanced : st.panorama;
}

// Das Kamerabild liegt im Scannersystem, das Punktpanorama im Weltsystem (Scan-Transformation, bei E57 die Lage des Scans).
// Drehung Welt -> Scanner (zeilenweise 3x3); identity = gleiche Achsen.
bool worldToScanner(const core::ApplicationContext& ctx, const core::ScanStation& st, double R[9])
{
    base::Matrix4d T = base::Matrix4d::Identity();
    for (const QString& id : st.scanIds)
        if (ctx.data().dataset(id)) {
            T = ctx.transforms().get(id);
            break;
        }
    bool identity = true;
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) {
            R[i * 3 + j] = T(j, i);                                  // Transponierte = Umkehrung der Drehung
            identity = identity && std::abs(R[i * 3 + j] - (i == j ? 1.0 : 0.0)) < 1e-9;
        }
    return !identity;
}

// Kamerabild im Weltsystem (Graustufen), fuer die Zielsuche
core::GrayImage cameraGrayWorld(const QByteArray& bytes, const double Rwl[9], bool rotate)
{
    core::GrayImage g = grayFromQImage(QImage::fromData(bytes));
    if (g.empty() || !rotate)
        return g;
    g.px = core::rotateEquirect(g.px.data(), g.w, g.h, 1, Rwl);
    return g;
}

// Kamerabild im Weltsystem (Farbe), fuer die Anzeige: dann stimmen Kamera- und Punktansicht ueberein
QImage cameraImageWorld(const QImage& cam, const double Rwl[9])
{
    const QImage rgb = cam.convertToFormat(QImage::Format_RGB888);
    std::vector<uint8_t> buf(static_cast<size_t>(rgb.width()) * static_cast<size_t>(rgb.height()) * 3);
    for (int y = 0; y < rgb.height(); ++y)
        std::copy_n(rgb.constScanLine(y), static_cast<size_t>(rgb.width()) * 3, buf.begin() + static_cast<std::ptrdiff_t>(y) * rgb.width() * 3);
    const std::vector<uint8_t> out = core::rotateEquirect(buf.data(), rgb.width(), rgb.height(), 3, Rwl);
    return QImage(out.data(), rgb.width(), rgb.height(), rgb.width() * 3, QImage::Format_RGB888).copy();
}

struct WaitCursor {
    WaitCursor() { QGuiApplication::setOverrideCursor(Qt::WaitCursor); }
    ~WaitCursor() { QGuiApplication::restoreOverrideCursor(); }
};

// Ziel aus einem Oberflaechenpunkt (relativ zum Standpunkt) in Koordinaten des Scans.
core::DetectedTarget targetAtSurface(const core::ApplicationContext& ctx, const QString& stationId, const QString& scanId,
                                     const std::array<double, 3>& center, const core::SurfacePoint& sp)
{
    const base::Matrix4d inv = ctx.transforms().get(scanId).inverse();
    core::DetectedTarget t;
    t.stationId = stationId;
    t.scanId = scanId;
    const double wx = center[0] + sp.xyz[0], wy = center[1] + sp.xyz[1], wz = center[2] + sp.xyz[2];
    for (int i = 0; i < 3; ++i) {
        t.local[i] = inv(i, 0) * wx + inv(i, 1) * wy + inv(i, 2) * wz + inv(i, 3);
        t.normal[i] = inv(i, 0) * sp.normal[0] + inv(i, 1) * sp.normal[1] + inv(i, 2) * sp.normal[2];
    }
    t.rangeM = sp.range;
    t.planeRmsM = sp.planeRms;
    t.hasPlane = sp.plane;
    return t;
}

struct RouteStats {
    size_t raw = 0, sizeOk = 0, accepted = 0;
    size_t noDepth = 0, badSize = 0, ratioFail = 0, structFail = 0;
    double bestRejected = -1;
    double bestAny = -1, bestAnyRatio = 0;      // beste Uebereinstimmung ueberhaupt und ihr Verhaeltnis Feldkante / erwartet
};

// Ein gepruefter Treffer: Mittelpunkt im Suchbild und im Panorama, Ort im Raum.
struct VCand {
    double x = 0, y = 0, sizePx = 0, score = 0;      // im Suchbild (Bildpixel); score = Uebereinstimmung mit der Vorlage
    double panoX = 0, panoY = 0;                     // im Entfernungsbild
    core::SurfacePoint sp;
};

// Findet Zielmarken in einem Graustufenbild (Weltachsen wie das Entfernungsbild) und prueft sie mit der Vorlage.
// Kandidaten: der Rasterfinder fuer frontal gesehene Muster und der Kreuzungsfinder fuer schraeg gesehene (Stauchung,
// Scherung, Drehung). Jeder Kandidat bekommt aus der Entfernung die erwartete Feldkante und wird mit der Vorlage unter
// einer affinen Verformung verglichen. g kann ein Ausschnitt sein: (offX, offY) ist sein Ursprung im Gesamtbild,
// sx/sy rechnen Pixel des Gesamtbildes in Pixel des Entfernungsbildes um.
std::vector<VCand> findTargets(const core::GrayImage& g, bool wrapX, double offX, double offY, double sx, double sy, int W, int H,
                               const std::vector<float>& depth, const core::TargetTemplate& tmpl, const core::AffineMatcher& matcher,
                               const core::CheckerOptions& opt, double minNcc, int maxCand, RouteStats& stats,
                               std::vector<std::array<double, 3>>* dbgRaw = nullptr, std::vector<std::array<double, 3>>* dbgSize = nullptr,
                               std::vector<std::array<double, 3>>* dbgOk = nullptr)
{
    constexpr double kPi = 3.14159265358979323846;
    std::vector<VCand> out;
    if (g.empty() || !matcher.valid())
        return out;
    struct C0 { double x, y, prio, size; };
    std::vector<C0> cs;
    for (const core::CheckerHit& h : core::detectCheckerboards(g, opt))
        cs.push_back({h.x, h.y, 1.0 + h.score, h.sizePx});
    for (const core::Junction& j : core::detectJunctions(g, 400, std::max(0.12, 0.6 * opt.minContrast), std::max(6.0, opt.minAbsContrast), wrapX)) {
        bool dup = false;
        for (const C0& c : cs) {
            const double lim = std::max(6.0, 0.6 * c.size);
            if (std::abs(c.x - j.x) < lim && std::abs(c.y - j.y) < lim) { dup = true; break; }
        }
        if (!dup)
            cs.push_back({j.x, j.y, j.response, 0});
    }
    std::sort(cs.begin(), cs.end(), [](const C0& a, const C0& b) { return a.prio > b.prio; });
    if (static_cast<int>(cs.size()) > maxCand)
        cs.resize(static_cast<size_t>(maxCand));
    stats.raw = cs.size();
    auto wrapPano = [&](double fullX) { return std::fmod(std::fmod(fullX * sx, W) + W, W); };
    std::vector<core::AffineCandidate> ac;
    std::vector<double> epano;
    for (const C0& c : cs) {
        if (dbgRaw) dbgRaw->push_back({c.x, c.y, c.size > 0 ? c.size : 8.0});
        const double py = (offY + c.y) * sy;
        if (std::abs((0.5 - py / H) * kPi) > 70.0 * kPi / 180.0) {
            ++stats.noDepth;
            continue;                                           // nahe den Polen verzerrt das Panorama zu stark
        }
        core::SurfacePoint sp;
        if (!core::locateOnSurface(depth, W, H, wrapPano(offX + c.x), py, std::max(4.0, c.size > 0 ? 1.5 * c.size * sx : 8.0), sp)) {
            ++stats.noDepth;
            continue;
        }
        const double Epano = tmpl.squareM / (sp.range * kPi / H);          // Feldkante in Pixeln bei frontaler Ansicht
        const double Eimg = Epano / sx;
        if (Eimg < 3.0 || Eimg > 600.0) {
            ++stats.badSize;
            continue;
        }
        ac.push_back({c.x, c.y, Eimg});
        epano.push_back(Epano);
    }
    stats.sizeOk = ac.size();
    const std::vector<core::AffineMatch> res = core::matchAffineMany(matcher, g, ac, wrapX, 45.0);
    for (size_t i = 0; i < res.size(); ++i) {
        const core::AffineMatch& m = res[i];
        const double ratio = m.sizePx() / ac[i].expectedPx;
        if (m.score > stats.bestAny) {
            stats.bestAny = m.score;
            stats.bestAnyRatio = ratio;
        }
        if (ratio < 0.35 || ratio > 2.2) {
            ++stats.ratioFail;
            continue;                                           // Groesse passt nicht zur Entfernung
        }
        if (dbgSize) dbgSize->push_back({ac[i].x, ac[i].y, std::max(3.0, m.sizePx())});
        if (m.score < minNcc) {
            stats.bestRejected = std::max(stats.bestRejected, m.score);
            continue;                                           // sieht der Vorlage nicht aehnlich
        }
        if (!core::checkQuadrants(g, m, wrapX).ok) {
            ++stats.structFail;
            continue;                                           // vier einheitliche, diagonal gleiche Felder fehlen
        }
        double rx = m.cx, ry = m.cy;
        if (!core::refineSaddle(g, m.sizePx(), rx, ry) || std::hypot(rx - m.cx, ry - m.cy) > 0.2 * m.sizePx()) {
            rx = m.cx;
            ry = m.cy;
        }
        VCand v;
        v.x = rx; v.y = ry; v.sizePx = m.sizePx(); v.score = m.score;
        v.panoX = wrapPano(offX + rx);
        v.panoY = (offY + ry) * sy;
        if (!core::locateOnSurface(depth, W, H, v.panoX, v.panoY, std::max(3.0, 1.2 * epano[i]), v.sp)) {
            ++stats.noDepth;
            continue;
        }
        out.push_back(v);
    }
    std::sort(out.begin(), out.end(), [](const VCand& a, const VCand& b) { return a.score > b.score; });
    std::vector<VCand> kept;                                    // dieselbe Marke aus mehreren Kandidaten: nur die beste
    for (const VCand& v : out) {
        bool dup = false;
        for (const VCand& k : kept)
            if (std::abs(v.x - k.x) < 0.6 * k.sizePx && std::abs(v.y - k.y) < 0.6 * k.sizePx) { dup = true; break; }
        if (!dup)
            kept.push_back(v);
    }
    stats.accepted = kept.size();
    if (dbgOk)
        for (const VCand& v : kept) dbgOk->push_back({v.x, v.y, v.sizePx});
    return kept;
}

// Treffer der Suche in einem vom Benutzer aufgezogenen Bereich.
struct RegionCand {
    bool ok = false;
    double panoX = 0, panoY = 0, ncc = -1, sizePano = 0;
    int hits = 0;
    core::SurfacePoint sp;
};

// Sucht im Rechteck (bx0, by0)-(bx1, by1) des Bildes img das Muster, das der Vorlage am meisten gleicht. Die Schwellen
// sind bewusst lockerer als bei der Suche im ganzen Bild: der Benutzer hat gesagt, dass dort ein Ziel ist; entschieden
// wird allein ueber den Vergleich mit der Vorlage. sx/sy rechnen Bildpixel in Pixel des Entfernungsbildes um.
RegionCand searchRegion(const core::GrayImage& img, bool wrapX, double bx0, double by0, double bx1, double by1, double toPanoX,
                        double toPanoY, int W, int H, const std::vector<float>& depth, const core::TargetTemplate& tmpl,
                        const core::AffineMatcher& matcher)
{
    RegionCand best;
    if (img.empty())
        return best;
    const double bw = bx1 - bx0, bh = by1 - by0;
    const int margin = std::max(48, static_cast<int>(0.5 * std::max(bw, bh)));
    int x0 = static_cast<int>(std::floor(bx0)) - margin, x1 = static_cast<int>(std::ceil(bx1)) + margin;
    const int y0 = std::max(0, static_cast<int>(std::floor(by0)) - margin), y1 = std::min(img.h, static_cast<int>(std::ceil(by1)) + margin);
    if (wrapX) {
        if (x1 - x0 > img.w) { x0 = static_cast<int>(std::floor((bx0 + bx1) / 2)) - img.w / 2; x1 = x0 + img.w; }
    } else {
        x0 = std::max(0, x0);
        x1 = std::min(img.w, x1);
    }
    if (x1 - x0 < 8 || y1 - y0 < 8)
        return best;
    const core::GrayImage crop = core::cropGray(img, x0, y0, x1 - x0, y1 - y0, wrapX);
    core::CheckerOptions opt;
    opt.wrapX = false;
    opt.minSquarePx = 2.5;
    opt.maxSquarePx = std::clamp(0.4 * std::min(crop.w, crop.h), 8.0, std::max(40.0, 0.025 * img.w));
    opt.scaleSteps = 16;
    opt.minScore = 0.30;
    opt.minContrast = 0.20;
    opt.minAbsContrast = 6;
    RouteStats st;
    const auto found = findTargets(crop, false, x0, y0, toPanoX, toPanoY, W, H, depth, tmpl, matcher, opt, 0.0, 120, st);
    best.hits = static_cast<int>(st.raw);
    const double cx = (bx0 + bx1) / 2, cy = (by0 + by1) / 2;
    for (const VCand& v : found) {                                  // nur Treffer innerhalb des gewaehlten Bereichs
        double dx = (x0 + v.x) - cx;
        if (wrapX) {
            while (dx > img.w / 2.0) dx -= img.w;
            while (dx < -img.w / 2.0) dx += img.w;
        }
        if (std::abs(dx) > 0.75 * bw + 4 || std::abs((y0 + v.y) - cy) > 0.75 * bh + 4)
            continue;
        if (v.score > best.ncc) {                                   // found ist nach Uebereinstimmung sortiert
            best.ok = true;
            best.ncc = v.score;
            best.panoX = v.panoX;
            best.panoY = v.panoY;
            best.sizePano = v.sizePx * toPanoX;
            best.sp = v.sp;
        }
    }
    return best;
}

// Sucht die Ziele eines Standpunkts auf zwei Wegen: im Reflektivitaetsbild der Scanpunkte und im Kamerabild.
// Beide Wege nutzen die Punkte fuer den Ort (Ebene durch die Punkte um das Muster, Schnitt mit dem Sehstrahl).
// Jeder Treffer muss zur Groesse der Vorlage passen und dem Vorlagenbild aehneln (Kreuzkorrelation). Treffer beider
// Wege am selben Ort bestaetigen sich gegenseitig; ihr Abstand ist ein Mass fuer die Genauigkeit.

QImage debugImage(const core::GrayImage& g, const std::vector<std::array<double, 3>>& raw,
                  const std::vector<std::array<double, 3>>& sizeOk, const std::vector<std::array<double, 3>>& ok)
{
    QImage img(g.w, g.h, QImage::Format_RGB32);
    for (int y = 0; y < g.h; ++y) {
        auto* line = reinterpret_cast<QRgb*>(img.scanLine(y));
        for (int x = 0; x < g.w; ++x) {
            const int v = g.at(x, y);
            line[x] = qRgb(v, v, v);
        }
    }
    QPainter p(&img);
    auto draw = [&](const std::vector<std::array<double, 3>>& v, QColor c, double grow) {
        p.setPen(QPen(c, std::max(1.0, g.w / 4096.0)));
        for (const auto& h : v) {
            const double r = h[2] * grow;
            p.drawEllipse(QPointF(h[0], h[1]), r, r);
        }
    };
    draw(raw, QColor(255, 220, 0), 1.0);          // gelb: Kandidat des Musterfinders
    draw(sizeOk, QColor(255, 120, 0), 1.6);       // orange: passt zur Groesse
    draw(ok, QColor(0, 255, 60), 2.4);            // gruen: passt auch zur Vorlage
    return img;
}

// ---- Zwischenspeicher der Intensitaets-/Entfernungsbilder (Zielsuche, Vorab-Berechnung, Projekt) -------------------------

QString storeSignature(const core::ScanStation& st, size_t available)
{
    return QStringLiteral("v1|%1|%2|%3").arg(available).arg(st.scanIds.join(QLatin1Char(',')), st.sourceFile);
}

// Aus den Bytes im Projekt (siehe encodeStore); nullptr bei Fehler.
std::shared_ptr<core::PanoramaStore> decodeStore(const core::ScanStation& st)
{
    if (st.panoCacheDepth.isEmpty() || st.panoCacheW < 2 || st.panoCacheH < 2)
        return nullptr;
    const size_t n = static_cast<size_t>(st.panoCacheW) * static_cast<size_t>(st.panoCacheH);
    const QByteArray raw = qUncompress(st.panoCacheDepth);
    if (static_cast<size_t>(raw.size()) != n * 2)
        return nullptr;
    auto s = std::make_shared<core::PanoramaStore>();
    s->w = st.panoCacheW;
    s->h = st.panoCacheH;
    s->depthMm.resize(n);
    const auto* b = reinterpret_cast<const uint8_t*>(raw.constData());
    for (size_t i = 0; i < n; ++i)                       // zuerst alle hohen, dann alle niedrigen Bytes
        s->depthMm[i] = static_cast<uint16_t>((b[i] << 8) | b[n + i]);
    if (!st.panoCacheIntensity.isEmpty()) {
        QImage im = QImage::fromData(st.panoCacheIntensity, "PNG");
        if (im.width() == s->w && im.height() == s->h) {
            im = im.convertToFormat(QImage::Format_Grayscale8);
            s->intensity.resize(n);
            for (int y = 0; y < s->h; ++y)
                std::memcpy(s->intensity.data() + static_cast<size_t>(y) * static_cast<size_t>(s->w), im.constScanLine(y), static_cast<size_t>(s->w));
            s->hasIntensity = true;
        }
    }
    return s;
}

// Intensitaet als PNG, Entfernung als Byte-Ebenen (hoch, niedrig) mit zlib.
void encodeStore(const core::PanoramaStore& s, QByteArray& intensity, QByteArray& depth)
{
    const size_t n = s.depthMm.size();
    QByteArray raw(static_cast<qsizetype>(n * 2), 0);
    auto* b = reinterpret_cast<uint8_t*>(raw.data());
    for (size_t i = 0; i < n; ++i) {
        b[i] = static_cast<uint8_t>(s.depthMm[i] >> 8);
        b[n + i] = static_cast<uint8_t>(s.depthMm[i] & 0xff);
    }
    depth = qCompress(raw, 6);
    intensity.clear();
    if (s.hasIntensity && s.intensity.size() == n) {
        QImage im(s.w, s.h, QImage::Format_Grayscale8);
        for (int y = 0; y < s.h; ++y)
            std::memcpy(im.scanLine(y), s.intensity.data() + static_cast<size_t>(y) * static_cast<size_t>(s.w), static_cast<size_t>(s.w));
        QBuffer buf(&intensity);
        buf.open(QIODevice::WriteOnly);
        im.save(&buf, "PNG");
    }
}

// Ergebnis von ensureStore: der Eintrag und (nur bei frischer Berechnung) die Bilder schon in Weltachsen.
struct StoreResult {
    std::shared_ptr<const core::PanoramaStore> store;
    QString sig;
    bool fresh = false;
    std::vector<uint8_t> grayWorld;       // nur wenn fresh
    std::vector<float> depthWorld;        // nur wenn fresh
    base::Vec3d center = base::Vec3d::Zero();
    QByteArray encIntensity, encDepth;    // Bytes fuer das Projekt, wenn encode angefordert war und noetig
};

// Holt Intensitaet und Entfernung eines Standpunkts: aus dem Speicher, aus dem Projekt oder frisch aus den Punkten.
// Laeuft im Hintergrund-Thread. width 0 = nach Punktzahl. encode: fuers Projekt aufbereiten, wenn dort noch nichts Gueltiges steht.
StoreResult ensureStore(const core::ApplicationContext& ctx, const core::ScanStation& st, uint32_t stationIdx, int width,
                        PanoStoreCache& cache, bool encode)
{
    StoreResult R;
    std::vector<PanoSource> sources;
    size_t available = 0;
    if (!collectPanoSources(ctx, st, sources, R.center, available))
        return R;
    R.sig = storeSignature(st, available);
    std::shared_ptr<const core::PanoramaStore> have = cache.get(st.internalId, R.sig);
    if (have && width > 0 && have->w != width)
        have = nullptr;
    if (!have && width <= 0 && st.panoCacheSig == R.sig)
        if (auto d = decodeStore(st)) {
            cache.put(st.internalId, R.sig, d);
            have = d;
        }
    if (have) {
        R.store = have;
    } else {
        const int W = width > 0 ? width : (available >= 6'000'000 ? 8192 : 4096), H = W / 2;
        const size_t budget = W >= 8192 ? 40'000'000 : 12'000'000;
        std::atomic<quint64> seq{0};
        core::PanoramaLayers L = computePanorama(sources, R.center, stationIdx, budget, W, H, seq, 0);
        if (L.empty() || L.depth.empty())
            return R;
        std::vector<uint8_t> gray;
        if (L.hasIntensity)
            gray = core::grayFromRgb(L.intensity).px;
        double Rws[9];
        worldToScanner(ctx, st, Rws);
        auto s = std::make_shared<core::PanoramaStore>(core::panoramaStoreFromWorld(gray, L.depth, W, H, Rws));
        if (s->empty())
            return R;
        cache.put(st.internalId, R.sig, s);
        R.store = s;
        R.fresh = true;
        R.grayWorld = std::move(gray);
        R.depthWorld = std::move(L.depth);
    }
    if (encode && R.store && (R.fresh || st.panoCacheSig != R.sig || st.panoCacheDepth.isEmpty()))
        encodeStore(*R.store, R.encIntensity, R.encDepth);
    return R;
}

StationTargets detectStationTargets(const core::ApplicationContext& ctx, const core::ScanStation& st, uint32_t stationIdx,
                                    const core::TargetTemplate& tmpl, const core::AffineMatcher& matcher,
                                    const TargetDetectOptions& o, PanoStoreCache& storeCache, core::ProgressSink& progress)
{
    constexpr double kPi = 3.14159265358979323846;
    StationTargets R;
    const QString name = st.sourceName.isEmpty() ? st.internalId : st.sourceName;
    std::vector<PanoSource> sources;
    base::Vec3d center;
    size_t available = 0;
    if (!collectPanoSources(ctx, st, sources, center, available)) {
        R.message = QStringLiteral("%1: keine Punkte oder keine Lage, übersprungen.").arg(name);
        return R;
    }
    // Gespeichert wird in den Koordinaten des ersten Scans des Standpunkts
    QString scanId;
    for (const QString& id : st.scanIds)
        if (ctx.data().dataset(id)) { scanId = id; break; }
    if (scanId.isEmpty())
        return R;
    const base::Matrix4d inv = ctx.transforms().get(scanId).inverse();

    progress.report(3);
    StoreResult SR = ensureStore(ctx, st, stationIdx, o.width, storeCache, o.persistStores);
    if (!SR.store || progress.isCancelled()) {
        R.message = QStringLiteral("%1: Panorama aus den Punkten nicht berechenbar.").arg(name);
        return R;
    }
    const int W = SR.store->w, H = SR.store->h;
    std::vector<uint8_t> grayW;
    std::vector<float> depthW;
    if (SR.fresh) {
        grayW = std::move(SR.grayWorld);
        depthW = std::move(SR.depthWorld);
    } else {
        double Rws[9];
        worldToScanner(ctx, st, Rws);
        core::panoramaStoreToWorld(*SR.store, Rws, grayW, depthW);
    }
    const bool hasIntensity = SR.store->hasIntensity && !grayW.empty();
    R.storeSig = SR.sig;
    R.storeW = W;
    R.storeH = H;
    R.encIntensity = std::move(SR.encIntensity);
    R.encDepth = std::move(SR.encDepth);
    progress.report(40);

    // Empfindlichkeit: streng / normal / empfindlich
    static const double kMinScore[3] = {0.60, 0.50, 0.40}, kMinContrast[3] = {0.50, 0.40, 0.28}, kMinNcc[3] = {0.90, 0.85, 0.75};
    const int sens = std::clamp(o.sensitivity, 0, 2);
    core::CheckerOptions opt;
    opt.minSquarePx = 3;
    opt.maxSquarePx = 45;                                // der Rasterfinder deckt kleine, frontal gesehene Muster ab; grosse (nahe) und
    opt.scaleSteps = 12;                                 // schraeg gesehene findet der Kreuzungsfinder ueber alle Pyramidenstufen
    opt.minScore = kMinScore[sens];
    opt.minContrast = kMinContrast[sens];

    struct Cand {
        double x = 0, y = 0, sizePx = 0, score = 0, ncc = 0;      // x, y: Pixel im Entfernungsbild
        core::SurfacePoint sp;
    };
    auto toCands = [](const std::vector<VCand>& v, double sx) {
        std::vector<Cand> out;
        for (const VCand& c : v) {
            Cand k;
            k.x = c.panoX; k.y = c.panoY; k.sizePx = c.sizePx * sx; k.score = c.score; k.ncc = c.score; k.sp = c.sp;
            out.push_back(k);
        }
        return out;
    };

    const QString dbgDir = o.saveDebug ? QDir(QStandardPaths::writableLocation(QStandardPaths::TempLocation)).filePath(QStringLiteral("PointForge-Ziele")) : QString();
    if (o.saveDebug)
        QDir().mkpath(dbgDir);
    QStringList notes;
    std::vector<Cand> byPts, byCam;
    RouteStats sp, sc;
    if (o.usePoints && hasIntensity) {
        // Standard: die Intensitaet direkt aus dem Scan (nur der Grauwert ist gedehnt), auf Wunsch die Reflektivitaet
        core::GrayImage gi;
        gi.w = W; gi.h = H; gi.px = grayW;
        const core::GrayImage g = core::stretchContrast(gi);     // Intensitaet direkt aus dem Scan
        std::vector<std::array<double, 3>> dr, ds, dok;
        byPts = toCands(findTargets(g, true, 0, 0, 1.0, 1.0, W, H, depthW, tmpl, matcher, opt, kMinNcc[sens], 300, sp,
                                    o.saveDebug ? &dr : nullptr, o.saveDebug ? &ds : nullptr, o.saveDebug ? &dok : nullptr), 1.0);
        if (o.saveDebug) {
            const QString f = QDir(dbgDir).filePath(QStringLiteral("%1_%2.png").arg(st.internalId, QStringLiteral("Intensitaet")));
            debugImage(g, dr, ds, dok).save(f);
            notes << QStringLiteral("Zwischenbild: %1").arg(QDir::toNativeSeparators(f));
        }
    } else if (o.usePoints) {
        notes << QStringLiteral("keine Intensität in den Punkten: Scanpunkte-Weg entfällt");
    }
    progress.report(70);
    if (o.useCamera && !st.panorama.isEmpty() && !progress.isCancelled()) {
        double Rwl[9];
        const bool rot = worldToScanner(ctx, st, Rwl);
        const core::GrayImage g = core::stretchContrast(cameraGrayWorld(shownCameraBytes(st), Rwl, rot));      // im Weltsystem wie das Punktpanorama
        if (!g.empty()) {
            std::vector<std::array<double, 3>> dr, ds, dok;
            const double csx = static_cast<double>(W) / g.w, csy = static_cast<double>(H) / g.h;
            byCam = toCands(findTargets(g, true, 0, 0, csx, csy, W, H, depthW, tmpl, matcher, opt, kMinNcc[sens], 300, sc,
                                        o.saveDebug ? &dr : nullptr, o.saveDebug ? &ds : nullptr, o.saveDebug ? &dok : nullptr), csx);
            if (o.saveDebug) {
                const QString f = QDir(dbgDir).filePath(QStringLiteral("%1_Kamera.png").arg(st.internalId));
                debugImage(g, dr, ds, dok).save(f);
                notes << QStringLiteral("Zwischenbild: %1").arg(QDir::toNativeSeparators(f));
            }
        }
    } else if (o.useCamera && st.panorama.isEmpty()) {
        notes << QStringLiteral("kein Kamerabild: Kamera-Weg entfällt");
    }
    progress.report(92);

    auto dirOf = [&](const Cand& c, double d[3]) { core::panoramaDirection(c.x, c.y, W, H, d); };
    auto makeTarget = [&](const Cand& c, bool pts, bool camHit, double deviation) {
        core::DetectedTarget t;
        t.scanId = scanId;
        t.templateId = tmpl.id;
        const double wx = center[0] + c.sp.xyz[0], wy = center[1] + c.sp.xyz[1], wz = center[2] + c.sp.xyz[2];
        for (int i = 0; i < 3; ++i) {
            t.local[i] = inv(i, 0) * wx + inv(i, 1) * wy + inv(i, 2) * wz + inv(i, 3);
            t.normal[i] = inv(i, 0) * c.sp.normal[0] + inv(i, 1) * c.sp.normal[1] + inv(i, 2) * c.sp.normal[2];
        }
        t.score = c.ncc > 0 ? c.ncc : c.score;
        t.byPoints = pts;
        t.byCamera = camHit;
        t.deviationM = deviation;
        t.rangeM = c.sp.range;
        t.planeRmsM = c.sp.planeRms;
        t.hasPlane = c.sp.plane;
        return t;
    };

    const double cosTol = std::cos(1.5 * kPi / 180.0);
    std::vector<bool> camUsed(byCam.size(), false);
    int both = 0, onlyPts = 0, onlyCam = 0, notFlat = 0, weakSingle = 0;
    // Ein Papierziel liegt flach an einer Wand: ragen die Scanpunkte darum stark aus einer Ebene (Vorhang, Gitter,
    // Fensterglas), ist es keins. Ein Weg allein muss ausserdem deutlich besser passen als die Mindestschwelle.
    const double singleMin = std::min(0.95, kMinNcc[sens] + 0.07);
    auto flatOk = [&](const Cand& c) { return !c.sp.plane || c.sp.planeRms <= 0.02; };
    auto pushSingle = [&](const Cand& c, bool pts) {
        if (!flatOk(c)) { ++notFlat; return false; }
        if ((c.ncc > 0 ? c.ncc : c.score) < singleMin) { ++weakSingle; return false; }
        R.targets.push_back(makeTarget(c, pts, !pts, -1));
        return true;
    };
    double worst = 0;
    for (const Cand& p : byPts) {
        double dp[3];
        dirOf(p, dp);
        int match = -1;
        for (size_t j = 0; j < byCam.size(); ++j) {
            if (camUsed[j])
                continue;
            double dc[3];
            dirOf(byCam[j], dc);
            if (dp[0] * dc[0] + dp[1] * dc[1] + dp[2] * dc[2] >= cosTol) { match = static_cast<int>(j); break; }
        }
        if (match >= 0) {
            camUsed[static_cast<size_t>(match)] = true;
            const core::SurfacePoint& q = byCam[static_cast<size_t>(match)].sp;
            const double dev = std::sqrt(std::pow(p.sp.xyz[0] - q.xyz[0], 2) + std::pow(p.sp.xyz[1] - q.xyz[1], 2) + std::pow(p.sp.xyz[2] - q.xyz[2], 2));
            if (!flatOk(p)) { ++notFlat; continue; }
            worst = std::max(worst, dev);
            R.targets.push_back(makeTarget(p, true, true, dev));
            ++both;
        } else if (pushSingle(p, true)) {
            ++onlyPts;
        }
    }
    for (size_t j = 0; j < byCam.size(); ++j)
        if (!camUsed[j] && pushSingle(byCam[j], false))
            ++onlyCam;
    progress.report(100);
    R.ok = true;
    auto stat = [](const QString& label, const RouteStats& r) {
        QString t = QStringLiteral("%1: %2 Kandidaten (%3 ohne Entfernung, %4 mit unplausibler Größe), %5 mit der Vorlage verglichen, %6 angenommen")
                        .arg(label).arg(r.raw).arg(r.noDepth).arg(r.badSize).arg(r.sizeOk).arg(r.accepted);
        if (r.structFail > 0)
            t += QStringLiteral(", %1 ohne Schachbrettaufbau verworfen").arg(r.structFail);
        if (r.bestAny > -1)
            t += QStringLiteral("; beste Übereinstimmung %1 bei Größenverhältnis %2 (gültig 0,35 bis 2,2, %3 mal außerhalb))")
                     .arg(r.bestAny, 0, 'f', 2).arg(r.bestAnyRatio, 0, 'f', 2).arg(r.ratioFail);
        return t;
    };
    R.message = QStringLiteral("%1: %2 Ziel(e) – %3 mit beiden Wegen bestätigt, %4 nur Scanpunkte, %5 nur Kamera%6")
                    .arg(name).arg(R.targets.size()).arg(both).arg(onlyPts).arg(onlyCam)
                    .arg(both > 0 ? QStringLiteral("; größter Abstand der beiden Wege %1 mm").arg(worst * 1000.0, 0, 'f', 1) : QString());
    if (notFlat > 0 || weakSingle > 0)
        R.message += QStringLiteral(" (verworfen: %1 nicht eben, %2 nur von einem Weg und zu unsicher)").arg(notFlat).arg(weakSingle);
    R.message += QStringLiteral("\n    Vorlage %1: Feldkante %2 mm").arg(tmpl.name).arg(tmpl.squareM * 1000.0, 0, 'f', 1);
    if (o.usePoints && hasIntensity)
        R.message += QStringLiteral("\n    ") + stat(QStringLiteral("Scanpunkte"), sp);
    if (o.useCamera && sc.raw > 0)
        R.message += QStringLiteral("\n    ") + stat(QStringLiteral("Kamera"), sc);
    for (const QString& n : notes)
        R.message += QStringLiteral("\n    ") + n;
    return R;
}
}  // namespace

// Zwischenspeicher des gezeigten 360°-Standpunkts fuer das Setzen von Zielen von Hand
struct PanoCache {
    int station = -1;
    int W = 0, H = 0;
    std::vector<float> depth;       // Entfernung je Pixel (Meter), < 0 = leer
    core::GrayImage pts;            // Intensitaet der Scanpunkte als Grauwerte (leer ohne Intensitaet)
    core::GrayImage cam;            // Kamerabild im Weltsystem (leer ohne Kamerabild)
};

namespace {
QString stationScanId(const core::ApplicationContext& ctx, const core::ScanStation& st)
{
    for (const QString& id : st.scanIds)
        if (ctx.data().dataset(id))
            return id;
    return {};
}
}  // namespace

// Ziele des Standpunkts im 360°-Fenster markieren
// Zeigt im offenen 360°-Fenster die gewaehlte Fassung (Original/verbessert) des Kamerabilds, wenn sich die Wahl geaendert hat.
void ViewerModule::refreshPanoImage()
{
    if (!m_ctx || !m_panoWindow || m_panoStation < 0)
        return;
    const auto& list = m_ctx->stations().stations();
    if (m_panoStation >= static_cast<int>(list.size()))
        return;
    const core::ScanStation& st = list[static_cast<size_t>(m_panoStation)];
    const int shown = (st.panoramaShown == 1 && !st.panoramaEnhanced.isEmpty()) ? 1 : 0;
    if (shown == m_panoShownVariant || st.panorama.isEmpty())
        return;
    m_panoShownVariant = shown;
    const QImage img = QImage::fromData(shown == 1 ? st.panoramaEnhanced : st.panorama);
    if (img.isNull())
        return;
    double Rwl[9];
    auto* win = static_cast<render::PanoramaWindow*>(m_panoWindow.data());
    win->setCameraImage(worldToScanner(*m_ctx, st, Rwl) ? cameraImageWorld(img, Rwl) : img);
}

namespace {
struct EnhanceOptions {
    int method = 0;              // 0 automatisch, 1 waagerecht, 2 senkrecht, 3 allseitig, 4 nur Kantenschaerfung, 5 Doppelbild fest, 6 Doppelbild suchen
    double length = 6.0;
    double ghostWeight = 0;      // Prozent, 0 = automatisch
    int iterations = 10;
    double strength = 85;        // Prozent
    double sharpAmount = 0;      // Prozent
    double sharpRadius = 1.5;
    double minRatio = 1.6;
    bool useGuide = true;
    bool verify = true;
};

struct EnhancePreset { const char* name; int method; double length; int iterations; double strength; double sharpAmount; double sharpRadius; double ghostWeight = 0; };
const EnhancePreset kEnhancePresets[] = {
    {"Automatisch (Streifen-Unschärfe messen)", 0, 6.0, 10, 85, 0, 1.5},
    {"Waagerecht, leicht (6 px)", 1, 6.0, 10, 85, 0, 1.5},
    {"Waagerecht, mittel (10 px)", 1, 10.0, 10, 85, 0, 1.5},
    {"Waagerecht, stark (16 px)", 1, 16.0, 12, 85, 0, 1.5},
    {"Senkrecht, mittel (10 px)", 2, 10.0, 10, 85, 0, 1.5},
    {"Allseitig weich, leicht (Sigma 1,5 px)", 3, 1.5, 10, 85, 0, 1.5},
    {"Allseitig weich, mittel (Sigma 2,5 px)", 3, 2.5, 10, 85, 0, 1.5},
    {"Allseitig weich, stark (Sigma 3,5 px)", 3, 3.5, 12, 80, 0, 1.5},
    {"Nur Kantenschärfung, sanft", 4, 0, 1, 100, 80, 1.5},
    {"Nur Kantenschärfung, kräftig", 4, 0, 1, 100, 150, 2.0},
    {"Allseitig mittel und Kantenschärfung", 3, 2.5, 10, 85, 80, 1.5},
    {"Doppelbild senkrecht: Versatz und Anteil suchen", 6, 10.0, 1, 100, 0, 1.5, 0},
    {"Doppelbild senkrecht: 10 px, Anteil automatisch", 5, 10.0, 1, 100, 0, 1.5, 0},
    {"Doppelbild senkrecht: 15 px, Anteil automatisch", 5, 15.0, 1, 100, 0, 1.5, 0},
    {"Doppelbild senkrecht: 10 px, 30 %", 5, 10.0, 1, 100, 0, 1.5, 30},
};
}  // namespace

// Fragt die Werte fuer die Schaerfung ab (Voreinstellungen oder eigene Werte aus den Optionen).
static bool askEnhanceOptions(core::ApplicationContext& ctx, QWidget* parent, EnhanceOptions& o)
{
    auto& st = ctx.settings();
    o.method = st.intValue(QStringLiteral("camera/enhanceMethod"));
    o.length = st.doubleValue(QStringLiteral("camera/enhanceLength"));
    o.ghostWeight = st.doubleValue(QStringLiteral("camera/enhanceGhostWeight"));
    o.iterations = st.intValue(QStringLiteral("camera/enhanceIterations"));
    o.strength = st.doubleValue(QStringLiteral("camera/enhanceStrength"));
    o.sharpAmount = st.doubleValue(QStringLiteral("camera/enhanceSharpAmount"));
    o.sharpRadius = st.doubleValue(QStringLiteral("camera/enhanceSharpRadius"));
    o.minRatio = st.doubleValue(QStringLiteral("camera/enhanceRatio"));
    o.useGuide = st.boolValue(QStringLiteral("camera/enhanceGuide"));
    o.verify = st.boolValue(QStringLiteral("camera/enhanceVerify"));

    QDialog dlg(parent);
    dlg.setProperty("helpTopic", QStringLiteral("kamerabild-schaerfen"));      // F1
    dlg.setWindowTitle(QStringLiteral("Kamerabild schärfen"));
    auto* lay = new QVBoxLayout(&dlg);
    auto* intro = new QLabel(QStringLiteral(
        "Das Ergebnis erscheint als „Verbessert“ unter dem 360°-Bild des Scans, das Original bleibt erhalten. "
        "Eine frühere verbesserte Fassung wird ersetzt. Die Werte stehen auch unter Optionen > Kamerabild > Schärfung."));
    intro->setWordWrap(true);
    lay->addWidget(intro);
    auto* form = new QFormLayout;
    lay->addLayout(form);
    auto* preset = new QComboBox;
    preset->addItem(QStringLiteral("Gespeicherte Werte (aus den Optionen)"));
    for (const auto& p : kEnhancePresets)
        preset->addItem(QString::fromUtf8(p.name));
    form->addRow(QStringLiteral("Voreinstellung"), preset);
    auto* method = new QComboBox;
    method->addItems({QStringLiteral("Automatisch (Streifen-Unschärfe messen)"), QStringLiteral("Waagerecht (Streifen)"),
                      QStringLiteral("Senkrecht (Streifen)"), QStringLiteral("Allseitig weich (Gauß)"),
                      QStringLiteral("Keine Entfaltung, nur Kantenschärfung"), QStringLiteral("Doppelbild senkrecht (fester Versatz)"),
                      QStringLiteral("Doppelbild senkrecht (Versatz suchen)")});
    form->addRow(QStringLiteral("Verfahren"), method);
    auto* length = new QDoubleSpinBox;
    length->setRange(0.5, 100);
    length->setDecimals(1);
    length->setSuffix(QStringLiteral(" px"));
    length->setToolTip(QStringLiteral("Streifen: Länge der Unschärfe. Allseitig: Gauß-Radius (Sigma). Doppelbild: senkrechter Versatz."));
    form->addRow(QStringLiteral("Länge / Sigma"), length);
    auto* gweight = new QDoubleSpinBox;
    gweight->setRange(0, 48);
    gweight->setDecimals(0);
    gweight->setSuffix(QStringLiteral(" %"));
    gweight->setSpecialValueText(QStringLiteral("automatisch"));
    gweight->setToolTip(QStringLiteral("Doppelbild: Anteil der zweiten, versetzten Kopie. Automatisch = aus den Kanten bestimmen."));
    form->addRow(QStringLiteral("Anteil des Zweitbilds"), gweight);
    auto* iters = new QSpinBox;
    iters->setRange(1, 40);
    form->addRow(QStringLiteral("Durchläufe"), iters);
    auto* strength = new QDoubleSpinBox;
    strength->setRange(10, 100);
    strength->setDecimals(0);
    strength->setSuffix(QStringLiteral(" %"));
    form->addRow(QStringLiteral("Stärke der Entfaltung"), strength);
    auto* sharp = new QDoubleSpinBox;
    sharp->setRange(0, 400);
    sharp->setDecimals(0);
    sharp->setSuffix(QStringLiteral(" %"));
    sharp->setToolTip(QStringLiteral("Zusätzliche Kantenschärfung (Unscharf maskieren). 0 = aus."));
    form->addRow(QStringLiteral("Kantenschärfung zusätzlich"), sharp);
    auto* radius = new QDoubleSpinBox;
    radius->setRange(0.5, 8);
    radius->setDecimals(1);
    radius->setSuffix(QStringLiteral(" px"));
    form->addRow(QStringLiteral("Radius der Kantenschärfung"), radius);
    auto* ratio = new QDoubleSpinBox;
    ratio->setRange(1.05, 4);
    ratio->setDecimals(2);
    ratio->setToolTip(QStringLiteral("Nur automatisch: um dieses Verhältnis müssen Kanten in einer Richtung breiter sein als quer dazu."));
    form->addRow(QStringLiteral("Erkennungsschwelle (automatisch)"), ratio);
    auto* guide = new QCheckBox(QStringLiteral("Gegenprobe mit der Intensität (automatisch)"));
    lay->addWidget(guide);
    auto* verify = new QCheckBox(QStringLiteral("Ergebnis prüfen (verwerfen, wenn die Kanten nicht schmaler werden)"));
    lay->addWidget(verify);
    auto* save = new QCheckBox(QStringLiteral("Diese Werte als Standard in den Optionen speichern"));
    lay->addWidget(save);
    auto fill = [&](int m, double len, int it, double str, double sa, double sr, double gw) {
        method->setCurrentIndex(m); length->setValue(len); iters->setValue(it); strength->setValue(str);
        sharp->setValue(sa); radius->setValue(sr); gweight->setValue(gw);
    };
    auto enableFor = [&] {
        const int m = method->currentIndex();
        length->setEnabled((m >= 1 && m <= 3) || m == 5);
        gweight->setEnabled(m == 5);
        iters->setEnabled(m <= 3);
        strength->setEnabled(m <= 3 || m >= 5);
        ratio->setEnabled(m == 0);
        guide->setEnabled(m == 0);
    };
    fill(o.method, o.length, o.iterations, o.strength, o.sharpAmount, o.sharpRadius, o.ghostWeight);
    ratio->setValue(o.minRatio);
    guide->setChecked(o.useGuide);
    verify->setChecked(o.verify);
    enableFor();
    QObject::connect(preset, &QComboBox::currentIndexChanged, &dlg, [&](int i) {
        if (i <= 0)
            fill(o.method, o.length, o.iterations, o.strength, o.sharpAmount, o.sharpRadius, o.ghostWeight);
        else {
            const EnhancePreset& p = kEnhancePresets[i - 1];
            fill(p.method, p.length, p.iterations, p.strength, p.sharpAmount, p.sharpRadius, p.ghostWeight);
        }
        enableFor();
    });
    QObject::connect(method, &QComboBox::currentIndexChanged, &dlg, [&](int) { enableFor(); });
    auto* bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    bb->button(QDialogButtonBox::Ok)->setText(QStringLiteral("Schärfen"));
    QObject::connect(bb, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    QObject::connect(bb, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    lay->addWidget(bb);
    if (dlg.exec() != QDialog::Accepted)
        return false;
    o.method = method->currentIndex();
    o.length = length->value();
    o.ghostWeight = gweight->value();
    o.iterations = iters->value();
    o.strength = strength->value();
    o.sharpAmount = sharp->value();
    o.sharpRadius = radius->value();
    o.minRatio = ratio->value();
    o.useGuide = guide->isChecked();
    o.verify = verify->isChecked();
    if (save->isChecked()) {
        st.setValue(QStringLiteral("camera/enhanceMethod"), o.method);
        st.setValue(QStringLiteral("camera/enhanceLength"), o.length);
        st.setValue(QStringLiteral("camera/enhanceGhostWeight"), o.ghostWeight);
        st.setValue(QStringLiteral("camera/enhanceIterations"), o.iterations);
        st.setValue(QStringLiteral("camera/enhanceStrength"), o.strength);
        st.setValue(QStringLiteral("camera/enhanceSharpAmount"), o.sharpAmount);
        st.setValue(QStringLiteral("camera/enhanceSharpRadius"), o.sharpRadius);
        st.setValue(QStringLiteral("camera/enhanceRatio"), o.minRatio);
        st.setValue(QStringLiteral("camera/enhanceGuide"), o.useGuide);
        st.setValue(QStringLiteral("camera/enhanceVerify"), o.verify);
    }
    return true;
}

// Schaerft das Kamerabild eines Standpunkts (siehe pc/core/Deblur.h) und legt das Ergebnis als zweite Fassung neben dem Original ab.
void ViewerModule::enhancePanorama(const QString& stationId)
{
    if (!m_ctx)
        return;
    QWidget* parent = m_panoWindow ? m_panoWindow.data() : (m_ctx->windowHost() ? m_ctx->windowHost()->dialogParent() : nullptr);
    const core::ScanStation* stp = m_ctx->stations().station(stationId);
    const int idx = m_ctx->stations().indexOf(stationId);
    if (!stp || idx < 0)
        return;
    const core::ScanStation st = *stp;
    if (st.panorama.isEmpty()) {
        QMessageBox::information(parent, QStringLiteral("Kamerabild schärfen"),
                                 QStringLiteral("Dieser Standpunkt hat kein Kamerabild. Die 360°-Ansicht wird aus den Punkten berechnet."));
        return;
    }
    if (m_enhanceBusy.load())
        return;
    EnhanceOptions opt;
    if (!askEnhanceOptions(*m_ctx, parent, opt))
        return;
    // Die Intensitaet wird nur fuer die Gegenprobe der automatischen Messung gebraucht.
    std::vector<PanoSource> sources;
    base::Vec3d center;
    size_t available = 0;
    bool guideNote = false;
    bool needGuide = opt.method == 0 && opt.useGuide;
    if (needGuide && (!collectPanoSources(*m_ctx, st, sources, center, available) || available == 0)) {
        needGuide = false;                                                        // keine Scanpunkte geladen: ohne Gegenprobe messen
        guideNote = true;
    }
    if (m_enhanceBusy.exchange(true))
        return;
    auto* busy = new QDialog(parent);
    busy->setWindowTitle(QStringLiteral("Kamerabild schärfen"));
    busy->setAttribute(Qt::WA_DeleteOnClose);
    busy->setWindowModality(Qt::NonModal);
    auto* bl = new QVBoxLayout(busy);
    bl->addWidget(new QLabel(QStringLiteral("Das Kamerabild wird geschärft …\n(bei großen Bildern kann das eine halbe Minute dauern)")));
    busy->show();
    QPointer<QDialog> busyPtr = busy;
    std::array<double, 9> Rwl{};
    const bool rot = worldToScanner(*m_ctx, st, Rwl.data());
    const int W = std::clamp(static_cast<int>(std::lround(QImage::fromData(st.panorama).width() / 1024.0)) * 1024, 4096, 8192);
    const size_t budget = W >= 8192 ? 24'000'000 : 8'000'000;
    m_buildPool.start([this, sources = std::move(sources), center, idx, W, budget, st, Rwl, rot, busyPtr, opt, needGuide, guideNote,
                       parent = QPointer<QWidget>(parent)] {
        QString message;
        QByteArray jpeg;
        QString info;
        [&] {
            const QImage cam = QImage::fromData(st.panorama).convertToFormat(QImage::Format_RGB888);
            if (cam.isNull()) { message = QStringLiteral("Das Kamerabild kann nicht gelesen werden."); return; }
            QImage tight(cam.width(), cam.height(), QImage::Format_RGB888);
            for (int y = 0; y < cam.height(); ++y)
                std::memcpy(tight.scanLine(y), cam.constScanLine(y), static_cast<size_t>(cam.width()) * 3);      // ohne Zeilenauffüllung
            const int w = tight.width(), h = tight.height();
            const core::GrayImage camGray = core::grayFromRgb(tight.constBits(), w, h);
            // Doppelbild (zwei versetzt ueberlagerte Aufnahmen): zuerst pruefen, es ist unabhaengig von der Intensitaet
            core::GhostEstimate gh;
            double ghostBefore = 0;
            if (opt.method == 0 || opt.method == 6) {
                gh = core::estimateGhost(camGray, 80.0, opt.method == 6 ? 0.015 : 0.03);
                ghostBefore = gh.score;
                if (opt.method == 6 && !gh.found) {
                    message = QStringLiteral("Es wurde kein senkrechtes Doppelbild gefunden (stärkste Spitze %1, nötig 0,015). "
                                             "Probiere „Doppelbild senkrecht (fester Versatz)“ mit einem Versatz, den du am Bild abliest.")
                                  .arg(gh.score, 0, 'f', 3);
                    return;
                }
            } else if (opt.method == 5) {
                gh.offset = std::max(1.0, std::round(opt.length));
                gh.weight = opt.ghostWeight / 100.0;
                if (gh.weight > 0.0) {
                    gh.sign = core::ghostSign(camGray, static_cast<int>(gh.offset), gh.weight);
                } else {
                    gh.weight = 0.3;
                    gh.sign = core::ghostSign(camGray, static_cast<int>(gh.offset), gh.weight, &gh.weight);
                }
                gh.found = true;
                if (opt.verify)
                    ghostBefore = core::estimateGhost(camGray, 80.0, 0.0).score;
            }
            if (gh.found) {
                std::vector<uint8_t> dec = core::deghostRgb(tight.constBits(), w, h, static_cast<int>(gh.offset), gh.weight, gh.sign,
                                                            opt.strength / 100.0);
                if (opt.verify && ghostBefore > 0.0) {                      // Gegenprobe: die Spitze muss deutlich kleiner geworden sein
                    const double after = core::estimateGhost(core::grayFromRgb(dec.data(), w, h), 80.0, 0.0).score;
                    if (after > 0.7 * ghostBefore) {
                        message = QStringLiteral("Das Herausrechnen des Doppelbilds (Versatz %1 px, Anteil %2 %) hat die Doppelkanten nicht merklich "
                                                 "verringert (%3 → %4) und wurde verworfen. Probiere einen anderen Versatz oder schalte "
                                                 "„Ergebnis prüfen“ aus.")
                                      .arg(gh.offset, 0, 'f', 0).arg(gh.weight * 100.0, 0, 'f', 0).arg(ghostBefore, 0, 'f', 3).arg(after, 0, 'f', 3);
                        return;
                    }
                }
                std::vector<uint8_t> out = std::move(dec);
                QString gInfo = QStringLiteral("Doppelbild senkrecht, Versatz %1 px, Anteil %2 %, Kopie %3")
                                   .arg(gh.offset, 0, 'f', 0).arg(gh.weight * 100.0, 0, 'f', 0)
                                   .arg(gh.sign > 0 ? QStringLiteral("oberhalb") : QStringLiteral("unterhalb"));
                if (opt.sharpAmount > 0) {
                    out = core::unsharpRgb(out.data(), w, h, opt.sharpAmount / 100.0, opt.sharpRadius);
                    gInfo += QStringLiteral(", Kanten %1 %").arg(opt.sharpAmount, 0, 'f', 0);
                }
                QImage res(out.data(), w, h, w * 3, QImage::Format_RGB888);
                QBuffer gbuf(&jpeg);
                gbuf.open(QIODevice::WriteOnly);
                if (!res.save(&gbuf, "JPG", 95)) { message = QStringLiteral("Das verbesserte Bild kann nicht gespeichert werden."); jpeg.clear(); return; }
                message = QStringLiteral("Angewendet: %1. Das verbesserte Bild steht unter dem 360°-Bild des Scans neben dem Original. "
                                         "Stimmt der Versatz nicht, wähle „Doppelbild senkrecht (fester Versatz)“ und stelle ihn ein.").arg(gInfo);
                info = gInfo;
                return;
            }
            core::GrayImage guide;
            std::vector<uint8_t> mask;
            if (needGuide) {
                const std::atomic<quint64> never{0};
                core::PanoramaLayers L = computePanorama(sources, center, static_cast<uint32_t>(idx), budget, W, W / 2, never, 0);
                if (L.empty() || !L.hasIntensity) { message = QStringLiteral("Die Scanpunkte dieses Standpunkts haben keine Intensität. Schalte die Gegenprobe mit der Intensität aus."); return; }
                // Intensität (Welt) -> Scannerachsen -> Größe des Kamerabilds; gültig = echte Messpunkte
                std::vector<uint8_t> g(static_cast<size_t>(W) * (W / 2)), v(g.size());
                const core::GrayImage gi = core::grayFromRgb(L.intensity);
                for (size_t i = 0; i < g.size(); ++i) { g[i] = gi.px[i]; v[i] = (i < L.depth.size() && L.depth[i] > 0.f) ? 255 : 0; }
                if (rot) {
                    double Rsw[9];
                    for (int r = 0; r < 3; ++r)
                        for (int c = 0; c < 3; ++c)
                            Rsw[3 * r + c] = Rwl[3 * c + r];                          // Rwl^T: Scanner -> Welt
                    g = core::rotateEquirect(g.data(), W, W / 2, 1, Rsw);
                    v = core::rotateEquirect(v.data(), W, W / 2, 1, Rsw);
                }
                core::GrayImage valid;
                guide.w = valid.w = W; guide.h = valid.h = W / 2; guide.px = std::move(g); valid.px = std::move(v);
                guide = core::resizeGray(guide, w, h);
                valid = core::resizeGray(valid, w, h);
                mask.resize(valid.px.size());
                for (size_t i = 0; i < mask.size(); ++i) mask[i] = valid.px[i] > 200 ? 1 : 0;
            }
            // Unschärfe bestimmen (automatisch) oder aus den Werten übernehmen
            core::BlurEstimate e;
            if (opt.method == 0) {
                e = core::estimateBlur(camGray, guide, mask, 60.0, opt.minRatio, needGuide);
            } else {
                size_t cnt = 0;
                core::measureEdgeWidths(camGray, e.widthH, e.widthV, cnt);
                e.samples = cnt;
                if (opt.method == 1) e.direction = core::BlurEstimate::Horizontal;
                else if (opt.method == 2) e.direction = core::BlurEstimate::Vertical;
                else if (opt.method == 3) e.direction = core::BlurEstimate::Gaussian;
                e.length = opt.length;
            }
            auto dirName = [&](core::BlurEstimate::Direction d) {
                return d == core::BlurEstimate::Horizontal ? QStringLiteral("waagerecht")
                     : d == core::BlurEstimate::Vertical   ? QStringLiteral("senkrecht")
                     : d == core::BlurEstimate::Gaussian   ? QStringLiteral("allseitig") : QStringLiteral("keine");
            };
            std::vector<uint8_t> out(tight.constBits(), tight.constBits() + static_cast<size_t>(w) * h * 3);
            QStringList parts;
            if (e.direction != core::BlurEstimate::None) {
                std::vector<uint8_t> dec = core::deblurRgb(out.data(), w, h, e, opt.iterations, opt.strength / 100.0);
                bool keep = true;
                double before = 0, after = 0;
                if (opt.verify) {                                                // Gegenprobe: Kanten müssen schmaler geworden sein
                    double wh = 0, wv = 0;
                    size_t cnt = 0;
                    core::measureEdgeWidths(core::grayFromRgb(dec.data(), w, h), wh, wv, cnt);
                    const bool iso = e.direction == core::BlurEstimate::Gaussian;
                    before = iso ? 0.5 * (e.widthH + e.widthV) : (e.direction == core::BlurEstimate::Horizontal ? e.widthH : e.widthV);
                    after = iso ? 0.5 * (wh + wv) : (e.direction == core::BlurEstimate::Horizontal ? wh : wv);
                    keep = after < 0.92 * before;
                }
                if (keep) {
                    out = std::move(dec);
                    parts << QStringLiteral("%1 %2 px").arg(dirName(e.direction)).arg(e.length, 0, 'f', 1);
                } else {
                    message = QStringLiteral("Die Entfaltung (%1, %2 px) hat die Kanten nicht merklich schmaler gemacht (%3 → %4 Pixel) und "
                                             "wurde verworfen. Probiere eine andere Länge oder schalte „Ergebnis prüfen“ aus.")
                                  .arg(dirName(e.direction)).arg(e.length, 0, 'f', 1).arg(before, 0, 'f', 1).arg(after, 0, 'f', 1);
                    if (opt.sharpAmount <= 0)
                        return;
                }
            }
            if (opt.sharpAmount > 0) {
                out = core::unsharpRgb(out.data(), w, h, opt.sharpAmount / 100.0, opt.sharpRadius);
                parts << QStringLiteral("Kanten %1 %").arg(opt.sharpAmount, 0, 'f', 0);
            }
            if (parts.isEmpty()) {
                message = QStringLiteral("Es wurde keine deutliche Streifen-Unschärfe festgestellt: Die Kanten im Kamerabild sind waagerecht %1 und "
                                         "senkrecht %2 Pixel breit (%3 Kanten gemessen; Schwelle: Verhältnis %4). Ist das Bild allseitig weich, "
                                         "wähle „Allseitig weich“ oder die Kantenschärfung. Das Kamerabild bleibt, wie es ist.")
                              .arg(e.widthH, 0, 'f', 1).arg(e.widthV, 0, 'f', 1).arg(e.samples).arg(opt.minRatio, 0, 'f', 2);
                return;
            }
            QImage res(out.data(), w, h, w * 3, QImage::Format_RGB888);
            QBuffer buf(&jpeg);
            buf.open(QIODevice::WriteOnly);
            if (!res.save(&buf, "JPG", 95)) { message = QStringLiteral("Das verbesserte Bild kann nicht gespeichert werden."); jpeg.clear(); return; }
            info = parts.join(QStringLiteral(", "));
            message = QStringLiteral("Angewendet: %1. Kantenbreite vorher: waagerecht %2, senkrecht %3 Pixel%4. "
                                     "Das verbesserte Bild steht unter dem 360°-Bild des Scans neben dem Original.")
                          .arg(info).arg(e.widthH, 0, 'f', 1).arg(e.widthV, 0, 'f', 1)
                          .arg(guideNote ? QStringLiteral(" (ohne Gegenprobe: keine Scanpunkte geladen)")
                                         : (opt.method == 0 && e.guideLength > 0 ? QStringLiteral("; Vergleich mit der Intensität bestätigt %1 px").arg(e.guideLength, 0, 'f', 1) : QString()));
        }();
        QMetaObject::invokeMethod(this, [this, message, jpeg, info, busyPtr, parent, id = st.internalId] {
            m_enhanceBusy = false;
            if (busyPtr)
                busyPtr->close();
            if (m_shutdown)
                return;
            if (!jpeg.isEmpty())
                m_ctx->stations().setEnhancedPanorama(id, jpeg, QStringLiteral("jpg"), info);
            QMessageBox::information(parent, QStringLiteral("Kamerabild schärfen"), message);
        }, Qt::QueuedConnection);
    });
}

// Oeffnet das 360°-Fenster des Standpunkts, in dem das Ziel gefunden wurde, und richtet es auf das Ziel.
void ViewerModule::showTargetPanorama(const QString& targetId)
{
    if (!m_ctx)
        return;
    const core::DetectedTarget* t = m_ctx->targets().findTarget(targetId);
    if (!t)
        return;
    const int idx = m_ctx->stations().indexOf(t->stationId);
    if (idx < 0)
        return;
    const core::DetectedTarget tg = *t;
    showPanorama(idx);
    auto* win = static_cast<render::PanoramaWindow*>(m_panoWindow.data());
    if (!win || !m_panoCenterKnown)
        return;
    const base::Matrix4d M = m_ctx->transforms().get(tg.scanId);
    double w[3];
    for (int i = 0; i < 3; ++i)
        w[i] = M(i, 0) * tg.local[0] + M(i, 1) * tg.local[1] + M(i, 2) * tg.local[2] + M(i, 3);
    const double dx = w[0] - m_panoCenter[0], dy = w[1] - m_panoCenter[1], dz = w[2] - m_panoCenter[2];
    const double r = std::sqrt(dx * dx + dy * dy + dz * dz);
    if (r < 1e-6)
        return;
    win->lookAt(std::atan2(dy, dx), std::asin(std::clamp(dz / r, -1.0, 1.0)), 0.35);      // etwa 20 Grad Blickfeld
}

// Menue zu einem Ziel im 360°-Fenster (Rechtsklick auf die Marke).
void ViewerModule::showTargetMenu(const QString& targetId, const QPoint& globalPos)
{
    if (!m_ctx)
        return;
    const core::DetectedTarget* t = m_ctx->targets().findTarget(targetId);
    if (!t)
        return;
    const QString stationId = t->stationId;
    const QString number = t->number;
    QWidget* parent = m_panoWindow ? m_panoWindow.data() : (m_ctx->windowHost() ? m_ctx->windowHost()->dialogParent() : nullptr);
    QMenu menu(parent);
    menu.addAction(QStringLiteral("360°-Ansicht des Standpunkts öffnen"), [this, targetId] { showTargetPanorama(targetId); });
    menu.addAction(QStringLiteral("Punktnummer eintragen …"), [this, targetId, number, parent] {
        bool ok = false;
        const QString nr = QInputDialog::getText(parent, QStringLiteral("Punktnummer"),
                                                 QStringLiteral("Punktnummer des Ziels (wie auf dem Papier):"),
                                                 QLineEdit::Normal, number, &ok);
        if (ok)
            m_ctx->targets().setTargetNumber(targetId, nr);
    });
    menu.addAction(QStringLiteral("Standpunkt im Projekt auswählen"), [this, stationId] {
        m_ctx->selection().set(QSet<QString>{stationId});
    });
    menu.addAction(QStringLiteral("Ziel löschen"), [this, targetId] { m_ctx->targets().removeTarget(targetId); });
    menu.exec(globalPos);
}

// Andere Standpunkte als Kugeln im Panorama: Richtung und Entfernung vom Standpunkt dieser Ansicht, Farbe und Groesse wie in der 3D-Ansicht
void ViewerModule::refreshPanoStations()
{
    auto* win = static_cast<render::PanoramaWindow*>(m_panoWindow.data());
    if (!win || !m_ctx || m_panoStation < 0 || !m_panoCenterKnown)
        return;
    const auto& sts = m_ctx->stations().stations();
    const auto& s = m_ctx->settings();
    const double radius = std::max(0.01, s.doubleValue(QStringLiteral("view/stationSphereDiameter"))) * 0.5;
    const bool own = s.boolValue(QStringLiteral("view/stationSphereOwnColor"));
    const QColor fixedColor(s.stringValue(QStringLiteral("view/stationSphereColor")));
    const std::vector<base::Rgb8> colors = m_ctx->stations().colors();
    std::vector<render::PanoramaWindow::StationMark> marks;
    for (size_t i = 0; i < sts.size(); ++i) {
        if (static_cast<int>(i) == m_panoStation || !sts[i].visible)
            continue;
        base::Vec3d c = sts[i].position;
        bool have = sts[i].hasPosition;
        for (const QString& scanId : sts[i].scanIds) {
            if (m_ctx->transforms().has(scanId)) {
                c = transformPoint(m_ctx->transforms().get(scanId), 0, 0, 0);       // Scanner im Weltsystem
                have = true;
            }
        }
        if (!have)
            continue;
        const double dx = c[0] - m_panoCenter[0], dy = c[1] - m_panoCenter[1], dz = c[2] - m_panoCenter[2];
        const double r = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (r < 1e-3)
            continue;
        render::PanoramaWindow::StationMark m;
        m.az = std::atan2(dy, dx);
        m.el = std::asin(std::clamp(dz / r, -1.0, 1.0));
        m.dist = r;
        m.radius = radius;
        m.index = static_cast<int>(i);
        m.label = sts[i].sourceName.isEmpty() ? sts[i].internalId : sts[i].sourceName;
        if (own && i < colors.size())
            m.color = QColor(colors[i].r, colors[i].g, colors[i].b);
        else if (fixedColor.isValid())
            m.color = fixedColor;
        marks.push_back(std::move(m));
    }
    win->setStationMarks(std::move(marks));
}

void ViewerModule::refreshPanoMarks()
{
    auto* win = static_cast<render::PanoramaWindow*>(m_panoWindow.data());
    if (!win || !m_ctx || m_panoStation < 0 || !m_panoCenterKnown)
        return;
    const auto& sts = m_ctx->stations().stations();
    if (static_cast<size_t>(m_panoStation) >= sts.size())
        return;
    const QString sid = sts[static_cast<size_t>(m_panoStation)].internalId;
    std::vector<render::PanoramaWindow::Mark> marks;
    for (const core::DetectedTarget& t : m_ctx->targets().targets()) {
        if (t.stationId != sid || !t.visible)
            continue;
        const base::Matrix4d M = m_ctx->transforms().get(t.scanId);
        double w[3];
        for (int i = 0; i < 3; ++i)
            w[i] = M(i, 0) * t.local[0] + M(i, 1) * t.local[1] + M(i, 2) * t.local[2] + M(i, 3);
        const double dx = w[0] - m_panoCenter[0], dy = w[1] - m_panoCenter[1], dz = w[2] - m_panoCenter[2];
        const double r = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (r < 1e-6)
            continue;
        render::PanoramaWindow::Mark m;
        m.az = std::atan2(dy, dx);
        m.el = std::asin(std::clamp(dz / r, -1.0, 1.0));
        m.id = t.id;
        m.label = t.number.isEmpty() ? t.id : t.number;
        m.manual = t.isManual();
        marks.push_back(m);
    }
    win->setMarks(std::move(marks));
}

// Passpunkt: Klick im Bild. Der Ort kommt aus einer Ebene durch die Scanpunkte um die Stelle (Entfernungsbild des Panoramas).
void ViewerModule::addManualPoint(int stationIdx, double az, double el)
{
    if (!m_ctx || !m_ctx->windowHost())
        return;
    QWidget* parent = m_ctx->windowHost()->dialogParent();
    const auto cache = m_panoCache;
    if (!cache || cache->station != stationIdx || cache->depth.empty() || !m_panoCenterKnown) {
        m_ctx->windowHost()->showStatusMessage(QStringLiteral("Die Entfernungen des Panoramas werden noch aus den Punkten berechnet – bitte kurz warten und noch einmal klicken."));
        if (auto* win = static_cast<render::PanoramaWindow*>(m_panoWindow.data()))
            win->setMode(render::PanoramaWindow::PointsRgb);       // startet die Berechnung, falls noch nicht geschehen
        return;
    }
    const auto& sts = m_ctx->stations().stations();
    if (stationIdx < 0 || static_cast<size_t>(stationIdx) >= sts.size())
        return;
    const core::ScanStation& st = sts[static_cast<size_t>(stationIdx)];
    const QString scanId = stationScanId(*m_ctx, st);
    if (scanId.isEmpty())
        return;
    const double dir[3] = {std::cos(el) * std::cos(az), std::cos(el) * std::sin(az), std::sin(el)};
    double px, py;
    core::panoramaPixel(dir, cache->W, cache->H, px, py);
    core::SurfacePoint sp;
    if (!core::locateOnSurface(cache->depth, cache->W, cache->H, px, py, 3.0, sp)) {
        m_ctx->windowHost()->showStatusMessage(QStringLiteral("An dieser Stelle gibt es keine Scanpunkte (leeres Pixel im Entfernungsbild)."));
        return;
    }
    bool ok = false;
    const QString number = QInputDialog::getText(
        parent, QStringLiteral("Passpunkt"),
        QStringLiteral("Punktnummer (in allen Scans dieselbe Nummer für denselben Punkt; leer = ohne Nummer):"), QLineEdit::Normal, QString(), &ok)
                               .trimmed();
    if (!ok)
        return;
    core::DetectedTarget t = targetAtSurface(*m_ctx, st.internalId, scanId, m_panoCenter, sp);
    t.templateId = core::manualTemplateId();
    t.number = number;
    t.score = 1;
    m_ctx->targets().upsertTarget(t);
    m_ctx->log(QStringLiteral("Passpunkt%1 gesetzt in %2: Entfernung %3 m, %4")
                   .arg(number.isEmpty() ? QString() : QStringLiteral(" ") + number, st.sourceName.isEmpty() ? st.internalId : st.sourceName)
                   .arg(sp.range, 0, 'f', 2)
                   .arg(sp.plane ? QStringLiteral("Ebene aus %1 Punkten, Abweichung %2 mm").arg(sp.used).arg(sp.planeRms * 1000.0, 0, 'f', 1)
                                 : QStringLiteral("nur der Entfernungswert eines Pixels (zu wenige Punkte für eine Ebene)")));
}

// Ziel mit der Maus im 360-Grad-Bild verschoben: neuer Ort aus der Ebene durch die Scanpunkte um die Stelle, Nummer und Id bleiben.
void ViewerModule::moveTargetTo(int stationIdx, const QString& targetId, double az, double el)
{
    if (!m_ctx || !m_ctx->windowHost())
        return;
    const core::DetectedTarget* old = m_ctx->targets().findTarget(targetId);
    if (!old)
        return;
    const auto cache = m_panoCache;
    if (!cache || cache->station != stationIdx || cache->depth.empty() || !m_panoCenterKnown) {
        m_ctx->windowHost()->showStatusMessage(QStringLiteral("Die Entfernungen des Panoramas werden noch berechnet – das Ziel wurde nicht verschoben. Bitte kurz warten und noch einmal ziehen."));
        if (auto* win = static_cast<render::PanoramaWindow*>(m_panoWindow.data()))
            win->setMode(render::PanoramaWindow::PointsRgb);
        refreshPanoMarks();
        return;
    }
    const auto& sts = m_ctx->stations().stations();
    if (stationIdx < 0 || static_cast<size_t>(stationIdx) >= sts.size())
        return;
    const core::ScanStation& st = sts[static_cast<size_t>(stationIdx)];
    const QString scanId = old->scanId.isEmpty() ? stationScanId(*m_ctx, st) : old->scanId;
    if (scanId.isEmpty())
        return;
    const double dir[3] = {std::cos(el) * std::cos(az), std::cos(el) * std::sin(az), std::sin(el)};
    double px, py;
    core::panoramaPixel(dir, cache->W, cache->H, px, py);
    core::SurfacePoint sp;
    if (!core::locateOnSurface(cache->depth, cache->W, cache->H, px, py, 3.0, sp)) {
        m_ctx->windowHost()->showStatusMessage(QStringLiteral("An dieser Stelle gibt es keine Scanpunkte: das Ziel wurde nicht verschoben."));
        refreshPanoMarks();                      // Marke springt an den alten Platz zurueck
        return;
    }
    const core::DetectedTarget placed = targetAtSurface(*m_ctx, st.internalId, scanId, m_panoCenter, sp);
    const QString label = old->number.isEmpty() ? old->id : old->number;
    const double shift = std::sqrt((placed.local[0] - old->local[0]) * (placed.local[0] - old->local[0]) +
                                   (placed.local[1] - old->local[1]) * (placed.local[1] - old->local[1]) +
                                   (placed.local[2] - old->local[2]) * (placed.local[2] - old->local[2]));
    m_ctx->targets().moveTarget(targetId, placed);
    m_ctx->log(QStringLiteral("Ziel %1 verschoben um %2 cm (Entfernung %3 m, %4)")
                   .arg(label).arg(shift * 100.0, 0, 'f', 1).arg(sp.range, 0, 'f', 2)
                   .arg(sp.plane ? QStringLiteral("Ebene aus %1 Punkten, Abweichung %2 mm").arg(sp.used).arg(sp.planeRms * 1000.0, 0, 'f', 1)
                                 : QStringLiteral("nur der Entfernungswert eines Pixels")));
}

// Ziel in einem aufgezogenen Bereich suchen und mit der Vorlage vergleichen.
void ViewerModule::detectInRegion(int stationIdx, const std::vector<QPointF>& corners)
{
    if (!m_ctx || !m_ctx->windowHost() || corners.size() < 4)
        return;
    constexpr double kPi = 3.14159265358979323846;
    QWidget* parent = m_ctx->windowHost()->dialogParent();
    const auto& templates = m_ctx->targets().templates();
    if (templates.empty()) {
        QMessageBox::information(parent, QStringLiteral("Ziel suchen"),
                                 QStringLiteral("Es gibt noch keine Zielvorlage. Bitte zuerst über Registrieren > „Vorlage einlesen …“ eine Vorlage anlegen."));
        return;
    }
    const auto cache = m_panoCache;
    if (!cache || cache->station != stationIdx || cache->depth.empty() || !m_panoCenterKnown) {
        m_ctx->windowHost()->showStatusMessage(QStringLiteral("Die Entfernungen des Panoramas werden noch aus den Punkten berechnet – bitte kurz warten und den Bereich noch einmal aufziehen."));
        if (auto* win = static_cast<render::PanoramaWindow*>(m_panoWindow.data()))
            win->setMode(render::PanoramaWindow::PointsRgb);
        return;
    }
    const auto& sts = m_ctx->stations().stations();
    if (stationIdx < 0 || static_cast<size_t>(stationIdx) >= sts.size())
        return;
    const core::ScanStation st = sts[static_cast<size_t>(stationIdx)];
    const QString scanId = stationScanId(*m_ctx, st);
    if (scanId.isEmpty())
        return;
    const core::TargetTemplate* tmpl = &templates.front();
    if (templates.size() > 1) {
        QStringList names;
        for (const auto& t : templates)
            names << QStringLiteral("%1 (%2)").arg(t.name, t.id);
        bool ok = false;
        const QString pick = QInputDialog::getItem(parent, QStringLiteral("Ziel suchen"), QStringLiteral("Vorlage:"), names, 0, false, &ok);
        if (!ok)
            return;
        tmpl = &templates[static_cast<size_t>(std::max<qsizetype>(0, names.indexOf(pick)))];
    }
    const core::TargetTemplate tpl = *tmpl;
    const WaitCursor wait;
    const core::AffineMatcher matcher = makeMatcher(tpl);

    // Bereich in Pixeln des Entfernungsbildes; ueber die Naht hinweg relativ zur ersten Ecke
    const int W = cache->W, H = cache->H;
    double xs[4], ys[4];
    for (int i = 0; i < 4; ++i) {
        const double az = corners[static_cast<size_t>(i)].x(), el = corners[static_cast<size_t>(i)].y();
        const double dir[3] = {std::cos(el) * std::cos(az), std::cos(el) * std::sin(az), std::sin(el)};
        core::panoramaPixel(dir, W, H, xs[i], ys[i]);
        if (i > 0) {
            while (xs[i] - xs[0] > W / 2.0) xs[i] -= W;
            while (xs[i] - xs[0] < -W / 2.0) xs[i] += W;
        }
    }
    const double bx0 = *std::min_element(xs, xs + 4), bx1 = *std::max_element(xs, xs + 4);
    const double by0 = *std::min_element(ys, ys + 4), by1 = *std::max_element(ys, ys + 4);

    RegionCand rp, rc;
    if (!cache->pts.empty())
        rp = searchRegion(cache->pts, true, bx0, by0, bx1, by1, 1.0, 1.0, W, H, cache->depth, tpl, matcher);
    if (!cache->cam.empty()) {                       // Kamerabild im Weltsystem, wie das Punktpanorama
        const core::GrayImage& cam = cache->cam;
        const double sx = static_cast<double>(cam.w) / W, sy = static_cast<double>(cam.h) / H;
        rc = searchRegion(cam, true, bx0 * sx, by0 * sy, bx1 * sx, by1 * sy, 1.0 / sx, 1.0 / sy, W, H, cache->depth, tpl, matcher);
    }
    constexpr double kMinNcc = 0.5;
    const bool okP = rp.ok && rp.ncc >= kMinNcc, okC = rc.ok && rc.ncc >= kMinNcc;
    const QString name = st.sourceName.isEmpty() ? st.internalId : st.sourceName;
    auto detail = [](const QString& label, const RegionCand& r) {
        return QStringLiteral("%1: %2 Kandidaten im Bereich, beste Übereinstimmung %3").arg(label).arg(r.hits).arg(r.ok ? QString::number(r.ncc, 'f', 2) : QStringLiteral("–"));
    };
    if (!okP && !okC) {
        m_ctx->log(QStringLiteral("%1: im gewählten Bereich wurde kein Ziel gefunden (nötig: Übereinstimmung ≥ %2).\n    %3\n    %4")
                       .arg(name).arg(kMinNcc, 0, 'f', 2).arg(detail(QStringLiteral("Scanpunkte"), rp), detail(QStringLiteral("Kamera"), rc)));
        m_ctx->windowHost()->showStatusMessage(QStringLiteral("Im Bereich wurde kein passendes Ziel gefunden (Einzelheiten im Protokoll). Passpunkt von Hand setzen geht immer."));
        return;
    }
    const RegionCand* primary = okP && (!okC || rp.ncc >= rc.ncc) ? &rp : &rc;
    bool both = false;
    double dev = -1;
    if (okP && okC) {
        double d1[3], d2[3];
        core::panoramaDirection(rp.panoX, rp.panoY, W, H, d1);
        core::panoramaDirection(rc.panoX, rc.panoY, W, H, d2);
        if (d1[0] * d2[0] + d1[1] * d2[1] + d1[2] * d2[2] >= std::cos(1.5 * kPi / 180.0)) {
            both = true;
            dev = std::sqrt(std::pow(rp.sp.xyz[0] - rc.sp.xyz[0], 2) + std::pow(rp.sp.xyz[1] - rc.sp.xyz[1], 2) + std::pow(rp.sp.xyz[2] - rc.sp.xyz[2], 2));
        }
    }
    core::DetectedTarget t = targetAtSurface(*m_ctx, st.internalId, scanId, m_panoCenter, primary->sp);
    t.templateId = tpl.id;
    t.score = primary->ncc;
    t.byPoints = both || primary == &rp;
    t.byCamera = both || primary == &rc;
    t.deviationM = dev;
    const QString id = m_ctx->targets().upsertTarget(t);
    m_ctx->log(QStringLiteral("%1: Ziel %2 im gewählten Bereich gefunden – Übereinstimmung mit der Vorlage %3, Entfernung %4 m, %5%6\n    %7\n    %8")
                   .arg(name, id).arg(primary->ncc, 0, 'f', 2).arg(primary->sp.range, 0, 'f', 2)
                   .arg(both ? QStringLiteral("von beiden Wegen bestätigt") : primary == &rp ? QStringLiteral("nur Scanpunkte") : QStringLiteral("nur Kamera"))
                   .arg(both ? QStringLiteral(", Abstand %1 mm").arg(dev * 1000.0, 0, 'f', 1) : QString())
                   .arg(detail(QStringLiteral("Scanpunkte"), rp), detail(QStringLiteral("Kamera"), rc)));
    m_ctx->windowHost()->showStatusMessage(QStringLiteral("Ziel %1 gefunden (Übereinstimmung %2). Punktnummer im Projektbrowser eintragen.").arg(id).arg(primary->ncc, 0, 'f', 2));
}

void ViewerModule::showPanorama(int stationIdx)
{
    if (!m_ctx || stationIdx < 0)
        return;
    const auto& sts = m_ctx->stations().stations();
    if (static_cast<size_t>(stationIdx) >= sts.size())
        return;
    const core::ScanStation st = sts[static_cast<size_t>(stationIdx)];
    const QString title = QStringLiteral("360°-Ansicht – %1").arg(st.sourceName.isEmpty() ? st.internalId : st.sourceName);

    auto* win = static_cast<render::PanoramaWindow*>(m_panoWindow.data());
    if (!win) {
        win = new render::PanoramaWindow(m_ctx->windowHost() ? m_ctx->windowHost()->dialogParent() : nullptr);
        win->setAttribute(Qt::WA_DeleteOnClose, true);
        m_panoWindow = win;
        // andockbar: das Fenster steckt in einem Dock (zuerst frei schwebend; per Ziehen oder Doppelklick auf die Titelleiste andocken)
        if (m_ctx->windowHost()) {
            if (QWidget* dock = m_ctx->windowHost()->createDock(QStringLiteral("pano360"), win->windowTitle(), win, true)) {
                dock->setAttribute(Qt::WA_DeleteOnClose, true);          // Schliessen des Docks zerstoert auch das 360°-Fenster
                m_panoDock = dock;
            }
        }
        connect(win, &QObject::destroyed, this, [this] {      // Zwischenspeicher (Entfernungsbild) freigeben
            m_panoCache.reset();
            m_panoStation = -1;
            m_panoCenterKnown = false;
        });
    }
    win->setWindowTitle(title);
    if (m_panoDock)
        m_panoDock->setWindowTitle(title);
    win->resetView();
    win->clearContent();
    win->setPickMode(render::PanoramaWindow::PickNone);
    win->setMarks({});
    win->setStationMarks({});
    m_panoStation = stationIdx;
    m_panoCache.reset();
    m_panoCenterKnown = false;
    {   // Standpunktmitte schon jetzt bestimmen (nicht erst nach der Panorama-Berechnung), damit die Ziele auch im Kamerabild erscheinen
        std::vector<PanoSource> srcs;
        base::Vec3d c;
        size_t avail = 0;
        if (collectPanoSources(*m_ctx, st, srcs, c, avail)) {
            m_panoCenter = {c[0], c[1], c[2]};
            m_panoCenterKnown = true;
        }
    }
    win->onPickPoint = [this, stationIdx](double az, double el) { addManualPoint(stationIdx, az, el); };
    win->onPickRegion = [this, stationIdx](const std::vector<QPointF>& c) { detectInRegion(stationIdx, c); };
    win->onMarkMenu = [this](const QString& id, const QPoint& pos) { showTargetMenu(id, pos); };
    win->onMarkMoved = [this, stationIdx](const QString& id, double az, double el) { moveTargetTo(stationIdx, id, az, el); };
    win->onStationActivated = [this](int index) {
        // Doppelklick auf die Kugel eines anderen Standpunkts: dessen 360-Grad-Ansicht laden (spaeter, nicht im Mausereignis des Fensters)
        QTimer::singleShot(0, this, [this, index] { showPanorama(index); });
    };
    {
        const QString stationId = st.internalId;
        win->onContextMenu = [this, stationId](QMenu& menu) {
            const core::ScanStation* s = m_ctx->stations().station(stationId);
            QAction* a = menu.addAction(QStringLiteral("Kamerabild schärfen (mit Intensität) …"),
                                        [this, stationId] { m_ctx->stations().requestEnhance(stationId); });
            a->setEnabled(s && !s->panorama.isEmpty());
            if (s && !s->panoramaEnhanced.isEmpty()) {
                menu.addAction(s->panoramaShown == 1 ? QStringLiteral("Original anzeigen") : QStringLiteral("Verbessertes Bild anzeigen"),
                               [this, stationId, shown = s->panoramaShown] { m_ctx->stations().setPanoramaShown(stationId, shown == 1 ? 0 : 1); });
                menu.addAction(QStringLiteral("Verbessertes Bild löschen"), [this, stationId] { m_ctx->stations().clearEnhancedPanorama(stationId); });
            }
        };
    }
    connect(&m_ctx->targets(), &core::TargetManager::changed, this, &ViewerModule::refreshPanoMarks, Qt::UniqueConnection);
    connect(&m_ctx->stations(), &core::ScanStationManager::changed, this, &ViewerModule::refreshPanoStations, Qt::UniqueConnection);
    const quint64 seq = ++m_panoSeq;
    // Die Punktbilder (RGB, Normalen, Intensitaet, Reflektivitaet) werden erst berechnet, wenn eine Punkt-Darstellung gezeigt wird.
    win->setPointsRequestedCallback([this, stationIdx, seq] { computePanoramaLayers(stationIdx, seq); });
    {
        QWidget* top = m_panoDock ? m_panoDock.data() : static_cast<QWidget*>(win);
        top->show();
        top->raise();
        top->activateWindow();
    }
    refreshPanoMarks();
    refreshPanoStations();

    // Kamerabild aus der Datei (z. B. E57 images2D) zuerst, sonst gleich die Scanpunkte
    const bool showEnhanced = st.panoramaShown == 1 && !st.panoramaEnhanced.isEmpty();
    m_panoShownVariant = showEnhanced ? 1 : 0;
    if (!st.panorama.isEmpty()) {
        const QImage img = QImage::fromData(showEnhanced ? st.panoramaEnhanced : st.panorama);
        if (!img.isNull()) {
            // Zur Fehlersuche: Groesse und Pruefsumme der gespeicherten Bytes. Vor dem Speichern und nach dem Laden muessen sie gleich sein.
            m_ctx->log(QStringLiteral("360°-Bild %1: %2 × %3 Pixel, %4 KB, Prüfsumme %5")
                           .arg(st.internalId).arg(img.width()).arg(img.height()).arg(st.panorama.size() / 1024)
                           .arg(qChecksum(QByteArrayView(st.panorama)), 4, 16, QLatin1Char('0')));
            double Rwl[9];
            win->setCameraImage(worldToScanner(*m_ctx, st, Rwl) ? cameraImageWorld(img, Rwl) : img);   // im Weltsystem wie die Punkte
            return;
        }
    }
    win->setMode(render::PanoramaWindow::PointsRgb);
}

// Auswahlfenster: welche Vorlage, welche Standpunkte, welche Wege, wie genau.
bool ViewerModule::askTargetOptions(TargetDetectOptions& o)
{
    QWidget* parent = m_ctx->windowHost() ? m_ctx->windowHost()->dialogParent() : nullptr;
    const auto& templates = m_ctx->targets().templates();
    if (templates.empty()) {
        QMessageBox::information(parent, QStringLiteral("Ziele erkennen"),
                                 QStringLiteral("Es gibt noch keine Zielvorlage. Bitte zuerst über Registrieren > „Vorlage einlesen …“ eine Vorlage anlegen."));
        return false;
    }
    QDialog dlg(parent);
    dlg.setProperty("helpTopic", QStringLiteral("zielmarken-erkennen"));      // F1
    dlg.setWindowTitle(QStringLiteral("Ziele erkennen"));
    dlg.resize(520, 560);
    auto* lay = new QVBoxLayout(&dlg);
    auto* form = new QFormLayout;
    auto* tmplBox = new QComboBox;
    int bestIdx = -1;                                   // neueste Vorlage mit plausibler Feldkante vorwaehlen
    for (const auto& t : templates) {
        const bool ok = t.squareM >= 0.005 && t.squareM <= 1.0;
        tmplBox->addItem(QStringLiteral("%1 [%2] (%3 mm)%4").arg(t.name, t.id).arg(t.squareM * 1000.0, 0, 'f', 1)
                             .arg(ok ? QString() : QStringLiteral(" – unplausibel")), t.id);
        if (ok)
            bestIdx = tmplBox->count() - 1;
    }
    if (bestIdx >= 0)
        tmplBox->setCurrentIndex(bestIdx);
    form->addRow(QStringLiteral("Vorlage:"), tmplBox);
    lay->addLayout(form);

    lay->addWidget(new QLabel(QStringLiteral("Standpunkte, in denen gesucht wird:")));
    auto* list = new QListWidget;
    const QStringList pre = m_ctx->selection().stationList();
    for (const auto& st : m_ctx->stations().stations()) {
        if (st.scanIds.isEmpty())
            continue;
        qint64 pts = 0;
        for (const QString& id : st.scanIds)
            if (const auto* ds = m_ctx->data().dataset(id))
                pts += ds->pointCount;
        auto* it = new QListWidgetItem(QStringLiteral("%1 · %2 Mio. Punkte · Kamerabild: %3")
                                           .arg(st.sourceName.isEmpty() ? st.internalId : st.sourceName)
                                           .arg(static_cast<double>(pts) / 1e6, 0, 'f', 1)
                                           .arg(st.panorama.isEmpty() ? QStringLiteral("nein") : QStringLiteral("ja")),
                                       list);
        it->setData(Qt::UserRole, st.internalId);
        it->setFlags(it->flags() | Qt::ItemIsUserCheckable);
        it->setCheckState(pre.isEmpty() || pre.contains(st.internalId) ? Qt::Checked : Qt::Unchecked);
    }
    lay->addWidget(list, 1);
    auto* pickRow = new QHBoxLayout;
    auto* allBtn = new QPushButton(QStringLiteral("Alle"));
    auto* noneBtn = new QPushButton(QStringLiteral("Keine"));
    pickRow->addWidget(allBtn);
    pickRow->addWidget(noneBtn);
    pickRow->addStretch(1);
    lay->addLayout(pickRow);
    auto setAll = [list](Qt::CheckState cs) {
        for (int i = 0; i < list->count(); ++i)
            list->item(i)->setCheckState(cs);
    };
    connect(allBtn, &QPushButton::clicked, &dlg, [setAll] { setAll(Qt::Checked); });
    connect(noneBtn, &QPushButton::clicked, &dlg, [setAll] { setAll(Qt::Unchecked); });

    auto* pts = new QCheckBox(QStringLiteral("Scanpunkte (Intensität direkt aus dem Scan)"));
    auto* cam = new QCheckBox(QStringLiteral("Kamerabild (nur Standpunkte mit Kamerabild)"));
    pts->setChecked(o.usePoints);
    cam->setChecked(o.useCamera);
    lay->addWidget(pts);
    lay->addWidget(cam);
    auto* form2 = new QFormLayout;
    auto* res = new QComboBox;
    res->addItem(QStringLiteral("Automatisch (nach Punktzahl)"), 0);
    res->addItem(QStringLiteral("Schnell (4096 Pixel Breite)"), 4096);
    res->addItem(QStringLiteral("Genau (8192 Pixel Breite)"), 8192);
    res->setCurrentIndex(std::max(0, res->findData(o.width)));
    form2->addRow(QStringLiteral("Auflösung:"), res);
    auto* sens = new QComboBox;
    sens->addItem(QStringLiteral("Streng (wenige, sichere Treffer)"));
    sens->addItem(QStringLiteral("Normal"));
    sens->addItem(QStringLiteral("Empfindlich (mehr Treffer, mehr falsche)"));
    sens->setCurrentIndex(std::clamp(o.sensitivity, 0, 2));
    form2->addRow(QStringLiteral("Empfindlichkeit:"), sens);
    lay->addLayout(form2);
    auto* dbg = new QCheckBox(QStringLiteral("Zwischenbilder mit den Kandidaten speichern (zur Fehlersuche)"));
    dbg->setChecked(o.saveDebug);
    lay->addWidget(dbg);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    buttons->button(QDialogButtonBox::Ok)->setText(QStringLiteral("Erkennen"));
    connect(buttons, &QDialogButtonBox::accepted, &dlg, [&] {
        bool any = false;
        for (int i = 0; i < list->count(); ++i)
            any = any || list->item(i)->checkState() == Qt::Checked;
        if (!any) {
            QMessageBox::information(&dlg, dlg.windowTitle(), QStringLiteral("Bitte mindestens einen Standpunkt wählen."));
            return;
        }
        if (!pts->isChecked() && !cam->isChecked()) {
            QMessageBox::information(&dlg, dlg.windowTitle(), QStringLiteral("Bitte mindestens einen Weg wählen."));
            return;
        }
        dlg.accept();
    });
    connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    lay->addWidget(buttons);
    if (dlg.exec() != QDialog::Accepted)
        return false;
    o.templateId = tmplBox->currentData().toString();
    o.stationIds.clear();
    for (int i = 0; i < list->count(); ++i)
        if (list->item(i)->checkState() == Qt::Checked)
            o.stationIds << list->item(i)->data(Qt::UserRole).toString();
    o.usePoints = pts->isChecked();
    o.useCamera = cam->isChecked();
    o.width = res->currentData().toInt();
    o.sensitivity = sens->currentIndex();
    o.saveDebug = dbg->isChecked();
    return true;
}

void ViewerModule::detectTargets(const TargetDetectOptions& optionsIn)
{
    if (!m_ctx || !m_ctx->windowHost())
        return;
    TargetDetectOptions o = optionsIn;
    QWidget* parent = m_ctx->windowHost()->dialogParent();
    const auto& templates = m_ctx->targets().templates();
    const core::TargetTemplate* tmpl = o.templateId.isEmpty() ? nullptr : m_ctx->targets().find(o.templateId);
    if (!tmpl && o.templateId.isEmpty())                 // ohne Angabe: neueste plausible Vorlage
        for (const auto& t : templates)
            if (t.squareM >= 0.005 && t.squareM <= 1.0)
                tmpl = &t;
    if (!tmpl && !templates.empty())
        tmpl = &templates.back();
    if (!tmpl) {
        QMessageBox::information(parent, QStringLiteral("Ziele erkennen"),
                                 QStringLiteral("Es gibt noch keine Zielvorlage. Bitte zuerst über Registrieren > „Vorlage einlesen …“ eine Vorlage anlegen."));
        return;
    }
    const core::TargetTemplate tpl = *tmpl;
    if (tpl.squareM < 0.005 || tpl.squareM > 1.0) {
        QMessageBox box(QMessageBox::Warning, QStringLiteral("Ziele erkennen"),
                        QStringLiteral("Die Feldkante der Vorlage „%1“ [%2] ist mit %3 mm unplausibel (erwartet: 5 mm bis 1 m; "
                                       "gespeichert: %4 Pixel im Bild, %5 Vorlagen im Projekt). Bitte die Vorlage öffnen, "
                                       "Papierformat prüfen, „Muster neu suchen“ wählen und mit OK speichern.")
                            .arg(tpl.name, tpl.id).arg(tpl.squareM * 1000.0, 0, 'f', 1).arg(tpl.squarePx, 0, 'f', 1).arg(templates.size()),
                        QMessageBox::NoButton, parent);
        QPushButton* openBtn = box.addButton(QStringLiteral("Vorlage öffnen"), QMessageBox::AcceptRole);
        box.addButton(QMessageBox::Close);
        box.exec();
        if (box.clickedButton() == openBtn)
            m_ctx->windowHost()->openTargetTemplateDialog(tpl.id);
        return;
    }
    const core::AffineMatcher matcher = makeMatcher(tpl);      // Vorlagenbild fuer den Vergleich
    struct Job { core::ScanStation st; uint32_t idx; };
    std::vector<Job> jobs;
    const auto& all = m_ctx->stations().stations();
    for (size_t i = 0; i < all.size(); ++i)
        if (!all[i].scanIds.isEmpty() && (o.stationIds.isEmpty() || o.stationIds.contains(all[i].internalId)))
            jobs.push_back({all[i], static_cast<uint32_t>(i)});
    if (jobs.empty()) {
        QMessageBox::information(parent, QStringLiteral("Ziele erkennen"), QStringLiteral("Keine Standpunkte mit Scans gewählt."));
        return;
    }
    if (!m_storeCache)
        m_storeCache = std::make_shared<PanoStoreCache>();
    const bool keepMem = m_ctx->settings().boolValue(QStringLiteral("pano/keepInMemory"));
    // Ohne Halten im Speicher nur wenige Eintraege (aktueller und naechster Standpunkt); nach dem Lauf wird alles freigegeben
    m_storeCache->budget = keepMem ? static_cast<size_t>(std::max(256, m_ctx->settings().intValue(QStringLiteral("pano/cacheMB")))) << 20 : (static_cast<size_t>(512) << 20);
    o.persistStores = m_ctx->settings().boolValue(QStringLiteral("pano/storeInProject"));
    std::vector<StationTargets> results(jobs.size());
    const std::shared_ptr<PanoStoreCache> storeCache = m_storeCache;
    const bool done = m_ctx->windowHost()->runWithProgress(QStringLiteral("Ziele erkennen"), [&](core::ProgressSink& p) {
        std::future<void> ahead;      // Bilder des naechsten Standpunkts entstehen schon, waehrend der aktuelle durchsucht wird
        auto startAhead = [&](size_t next) {
            if (next >= jobs.size())
                return;
            ahead = std::async(std::launch::async, [&, next] {
                try {
                    ensureStore(*m_ctx, jobs[next].st, jobs[next].idx, o.width, *storeCache, false);
                } catch (...) {
                }
            });
        };
        for (size_t i = 0; i < jobs.size() && !p.isCancelled(); ++i) {
            if (ahead.valid())
                ahead.wait();
            startAhead(i + 1);
            const int from = static_cast<int>(100 * i / jobs.size()), to = static_cast<int>(100 * (i + 1) / jobs.size());
            ScaledSink sub(p, from, to);
            try {
                results[i] = detectStationTargets(*m_ctx, jobs[i].st, jobs[i].idx, tpl, matcher, o, *storeCache, sub);
            } catch (const std::exception& e) {
                results[i].message = QStringLiteral("%1: Fehler: %2").arg(jobs[i].st.internalId, QString::fromUtf8(e.what()));
            }
        }
        if (ahead.valid())
            ahead.wait();
    });
    if (!keepMem)
        m_storeCache->clear();
    for (size_t i = 0; i < jobs.size(); ++i)       // Zwischenspeicher fuers Projekt (im GUI-Thread)
        if (!results[i].encDepth.isEmpty())
            m_ctx->stations().setPanoCache(jobs[i].st.internalId, results[i].storeW, results[i].storeH, results[i].storeSig,
                                           results[i].encIntensity, results[i].encDepth);
    if (!done) {
        m_ctx->log(QStringLiteral("Zielerkennung abgebrochen; es wurde nichts übernommen."));
        return;
    }
    int total = 0;
    for (size_t i = 0; i < jobs.size(); ++i) {
        if (results[i].ok)
            total += m_ctx->targets().replaceTargetsOfStation(jobs[i].st.internalId, std::move(results[i].targets));
        if (!results[i].message.isEmpty())
            m_ctx->log(results[i].message);
    }
    m_ctx->windowHost()->showStatusMessage(QStringLiteral("%1 Ziel(e) erkannt. Punktnummern bitte im Projektbrowser eintragen/prüfen.").arg(total));
    if (o.showResult && total > 0) {
        QStringList recent;
        for (size_t i = 0; i < jobs.size(); ++i)
            if (results[i].ok)
                recent << jobs[i].st.internalId;
        for (const StationTargets& r : results)
            if (!r.message.isEmpty())
                m_ctx->log(r.message);
        showTargetList(recent, QStringLiteral("%1 Ziel(e) erkannt. Bitte die Punktnummern eintragen oder prüfen; die Einzelheiten der Erkennung stehen im Protokoll.").arg(total));
    } else if (o.showResult) {
        QStringList lines;
        for (const StationTargets& r : results)
            if (!r.message.isEmpty())
                lines << r.message;
        QMessageBox box(QMessageBox::Information, QStringLiteral("Ziele erkennen"),
                        total > 0 ? QStringLiteral("%1 Ziel(e) erkannt. Sie stehen im Projektbrowser unter Registrierung > Ziele.").arg(total)
                                  : QStringLiteral("Es wurde kein Ziel übernommen. Die Einzelheiten stehen unten und im Protokoll."),
                        QMessageBox::Ok, parent);
        box.setDetailedText(lines.join(QStringLiteral("\n")));
        box.exec();
    }
}

// ---- Schnitte ------------------------------------------------------------------------------------------------------------

// Farbe einer Schnittebene: feste Farbe je Schnittart aus den Optionen oder (Option "nach Flaechennormale") die Farbe der Normalen, die in die
// Blickrichtung (bx, by, bz; Projektkoordinaten-Achsen) des Schnitts zeigt; Zwischenrichtungen mischen nach dem Quadrat des Anteils.
std::array<double, 3> ViewerModule::sectionColor(bool vertical, double bx, double by, double bz) const
{
    const auto& st = m_ctx->settings();
    const QString sfx = vertical ? QStringLiteral("V") : QStringLiteral("H");
    if (st.boolValue(QStringLiteral("view/sectionNormal") + sfx)) {
        const double comp[3] = {bx, by, bz};
        double w[6] = {0, 0, 0, 0, 0, 0}, sum = 0;
        for (int a = 0; a < 3; ++a) {
            const double q = comp[a] * comp[a];
            w[2 * a + (comp[a] >= 0 ? 0 : 1)] = q;               // Reihenfolge wie bei den Normalenfarben: +X, -X, +Y, -Y, +Z, -Z
            sum += q;
        }
        if (sum > 1e-12) {
            std::array<double, 3> out{0, 0, 0};
            for (int k = 0; k < 6; ++k) {
                if (w[k] <= 0)
                    continue;
                const QColor c(st.stringValue(QStringLiteral("view/normalColor%1").arg(k)));
                if (!c.isValid())
                    continue;
                out[0] += w[k] / sum * c.redF();
                out[1] += w[k] / sum * c.greenF();
                out[2] += w[k] / sum * c.blueF();
            }
            return out;
        }
    }
    const QColor c(st.stringValue(QStringLiteral("view/sectionColor") + sfx));
    return c.isValid() ? std::array<double, 3>{c.redF(), c.greenF(), c.blueF()} : std::array<double, 3>{0.95, 0.55, 0.15};
}

void ViewerModule::updateSectionPlanes()
{
    if (!m_view || !m_ctx)
        return;
    const bool arrows = m_ctx->settings().boolValue(QStringLiteral("view/sectionArrows"));
    const double arrowFrac = std::max(0.01, m_ctx->settings().doubleValue(QStringLiteral("view/sectionArrowLength")) / 100.0);
    core::PerfScope perf("Schnittebenen setzen");
    std::vector<render::PointCloudView::SectionPlane> planes;
    std::vector<render::PointCloudView::VerticalPlane> vplanes;
    const double mx = 0.1 * std::max(1.0, m_sceneBounds[1] - m_sceneBounds[0]), my = 0.1 * std::max(1.0, m_sceneBounds[3] - m_sceneBounds[2]);
    int k = 0;
    for (const core::Section& s : m_ctx->sections().sections()) {
        ++k;
        if (!s.visible)
            continue;
        if (s.kind == 1) {                                  // senkrechter Schnitt
            render::PointCloudView::VerticalPlane v;
            v.id = s.id;
            v.cx = s.cx - m_ref[0]; v.cy = s.cy - m_ref[1];
            v.azimuth = s.azimuth * 3.14159265358979323846 / 180.0;
            v.u0 = s.u0; v.u1 = s.u1;
            v.z0 = s.z0 - m_ref[2]; v.z1 = s.z1 - m_ref[2];
            v.thickness = s.width;
            const double na = s.azimuth * 3.14159265358979323846 / 180.0;
            const double sg = s.flipped ? -1.0 : 1.0;                                    // Blickrichtung n = (-sin a, cos a), umkehrbar
            v.color = sectionColor(true, -std::sin(na) * sg, std::cos(na) * sg, 0.0);
            if (arrows) {
                v.viewDir = {-std::sin(na) * sg, std::cos(na) * sg, 0.0};
                v.arrowLen = arrowFrac;
            }
            vplanes.push_back(std::move(v));
            continue;
        }
        render::PointCloudView::SectionPlane p;
        p.id = s.id;
        p.z = s.z - m_ref[2];
        p.thickness = s.width;
        if (s.hasExtent)
            p.extent = {s.x0 - m_ref[0], s.x1 - m_ref[0], s.y0 - m_ref[1], s.y1 - m_ref[1]};
        else
            p.extent = {m_sceneBounds[0] - mx, m_sceneBounds[1] + mx, m_sceneBounds[2] - my, m_sceneBounds[3] + my};
        p.color = sectionColor(false, 0.0, 0.0, s.flipped ? 1.0 : -1.0);
        if (arrows) {
            p.viewDir = {0.0, 0.0, s.flipped ? 1.0 : -1.0};
            p.arrowLen = arrowFrac;
        }    // von oben: Blickrichtung -Z
        planes.push_back(std::move(p));
    }
    m_view->setSectionPlanes(std::move(planes), false);     // eine Neuzeichnung fuer beide genuegt
    m_view->setVerticalPlanes(std::move(vplanes));
}

// Ausschnitt aus einem Schnitt: waagerecht = Ausdehnung des Schnitts (sonst der ganzen Szene) und Hoehe z +- Breite/2; senkrecht = die
// Scheibe quer zur Schnittebene (Laenge u0..u1, Dicke = Breite, Hoehe z0..z1), um den Azimut gedreht. Es zaehlen also nur die Punkte
// des Schnitts.
void ViewerModule::createViewFromSection(const QString& id)
{
    const core::Section* s = m_ctx->sections().find(id);
    if (!s)
        return;
    std::array<double, 6> box{};
    double yaw = 0.0;
    if (s->kind == 1) {
        const double a = s->azimuth * 3.14159265358979323846 / 180.0;
        const double um = 0.5 * (s->u0 + s->u1);
        const double mx = s->cx + um * std::cos(a), my = s->cy + um * std::sin(a);
        const double hx = 0.5 * (s->u1 - s->u0), hy = 0.5 * s->width;
        box = {mx - hx, mx + hx, my - hy, my + hy, s->z0, s->z1};
        yaw = a;
    } else {
        std::array<double, 6> w = m_haveRef ? sceneToWorld(m_sceneBounds) : std::array<double, 6>{0, 0, 0, 0, 0, 0};
        if (s->hasExtent)
            w = {s->x0, s->x1, s->y0, s->y1, 0, 0};
        box = {w[0], w[1], w[2], w[3], s->z - 0.5 * s->width, s->z + 0.5 * s->width};
    }
    auto& vm = m_ctx->views();
    if (!core::ViewManager::isValid(box)) {
        if (m_ctx->windowHost())
            m_ctx->windowHost()->showStatusMessage(QStringLiteral("Aus diesem Schnitt lässt sich kein Ausschnitt bilden."));
        return;
    }
    if (vm.freeBoxActive())
        vm.endFreeBox();
    const QString vid = vm.addView(s->name, box, yaw);
    if (!vid.isEmpty())
        vm.activate(vid);
}

void ViewerModule::fitSectionToView(const QString& id)
{
    if (!m_ctx || !m_ctx->sections().find(id))
        return;
    if (!m_haveRef || m_sceneBounds[1] <= m_sceneBounds[0] || m_sceneBounds[3] <= m_sceneBounds[2]) {
        if (m_ctx->windowHost())
            m_ctx->windowHost()->showStatusMessage(QStringLiteral("Keine Punkte in der Ansicht, an die sich der Schnitt anpassen ließe."));
        return;
    }
    const core::Section* s = m_ctx->sections().find(id);
    if (s->kind == 1) {                                     // senkrecht: Mitte, Laenge und Hoehe aus der Ausdehnung der Ansicht (Winkel bleibt)
        const double a = s->azimuth * 3.14159265358979323846 / 180.0, tx = std::cos(a), ty = std::sin(a);
        const double cx = 0.5 * (m_sceneBounds[0] + m_sceneBounds[1]) + m_ref[0], cy = 0.5 * (m_sceneBounds[2] + m_sceneBounds[3]) + m_ref[1];
        double umin = 1e300, umax = -1e300;
        for (const double x : {m_sceneBounds[0], m_sceneBounds[1]})
            for (const double y : {m_sceneBounds[2], m_sceneBounds[3]}) {
                const double u = (x + m_ref[0] - cx) * tx + (y + m_ref[1] - cy) * ty;
                umin = std::min(umin, u); umax = std::max(umax, u);
            }
        m_ctx->sections().setVertical(id, cx, cy, s->azimuth, umin, umax, m_sceneBounds[4] + m_ref[2], m_sceneBounds[5] + m_ref[2], s->width);
        return;
    }
    m_ctx->sections().setGeometry(id, m_sceneBounds[0] + m_ref[0], m_sceneBounds[1] + m_ref[0], m_sceneBounds[2] + m_ref[1],
                                  m_sceneBounds[3] + m_ref[1], s->width);
    if (m_ctx->windowHost())
        m_ctx->windowHost()->showStatusMessage(QStringLiteral("Schnitt an die Ausdehnung der Ansicht angepasst."));
}

// Je Schnittart (waagerecht, senkrecht, kuenftig geneigt) gibt es genau ein Fenster; ein anderer Schnitt derselben Art ersetzt dessen Inhalt.
static QWidget* sectionInner(QWidget* shell)
{
    if (auto* d = qobject_cast<QDockWidget*>(shell))
        return d->widget();
    return shell;
}

void ViewerModule::showSection(const QString& id)
{
    if (!m_ctx || !m_ctx->sections().find(id))
        return;
    const int kind = m_ctx->sections().find(id)->kind;
    QPointer<QWidget>& slot = m_sectionDocks[QStringLiteral("kind%1").arg(kind)];
    if (slot) {
        QWidget* inner = sectionInner(slot);
        if (auto* h = qobject_cast<pcviewer::SectionWindow*>(inner))
            h->setSection(id);
        else if (auto* v = qobject_cast<pcviewer::VerticalSectionWindow*>(inner))
            v->setSection(id);
    }
    if (!slot) {
        // Schnelle Quelle: die Punkte, die die Ansicht gerade zeigt (schon im Speicher, Szenenkoordinaten, origin = Bezugspunkt)
        auto provider = [this]() -> std::shared_ptr<const pc::core::PointCloudChunk> {
            if (!m_view || m_view->chunk().pointCount() == 0)
                return nullptr;
            return std::make_shared<const pc::core::PointCloudChunk>(m_view->visibleChunk());      // nur, was die Ansicht auch zeichnet
        };
        QWidget* win = nullptr;
        if (kind == 1)
            win = new pcviewer::VerticalSectionWindow(*m_ctx, id, provider);
        else
            win = new pcviewer::SectionWindow(*m_ctx, id, provider);
        QWidget* shell = win;
        if (m_ctx->windowHost())
            if (QWidget* dock = m_ctx->windowHost()->createDock(QStringLiteral("section_kind%1").arg(kind), win->windowTitle(), win, true)) {
                dock->setAttribute(Qt::WA_DeleteOnClose, true);
                shell = dock;
            }
        if (shell == win) {
            win->setAttribute(Qt::WA_DeleteOnClose, true);
            win->resize(900, 700);
        }
        slot = shell;
    }
    slot->show();
    slot->raise();
    slot->activateWindow();
}

// Schnittfenster mit den Punkten der Ansicht neu fuellen (nach Aenderung von Ausblenden: Horizontalflaechen, ohne Normale, Klassen)
void ViewerModule::refreshSectionWindows()
{
    for (auto& kv : m_sectionDocks) {
        if (!kv.second || !kv.second->isVisible())
            continue;
        QWidget* inner = sectionInner(kv.second);
        if (auto* h = qobject_cast<pcviewer::SectionWindow*>(inner))
            h->refreshFromView();
        else if (auto* v = qobject_cast<pcviewer::VerticalSectionWindow*>(inner))
            v->refreshFromView();
    }
}

QString ViewerModule::chooseSection(const QString& title)
{
    const auto& list = m_ctx->sections().sections();
    if (list.empty()) {
        m_ctx->windowHost()->showStatusMessage(QStringLiteral("Es gibt noch keinen Schnitt. Schnitte > Horizontalen Schnitt anlegen …"));
        return {};
    }
    if (list.size() == 1)
        return list.front().id;
    QStringList names;
    for (const core::Section& s : list)
        names << (s.kind == 1 ? QStringLiteral("%1 (senkrecht, %2°, Breite %3 m)").arg(s.name).arg(std::fmod(s.azimuth, 360.0), 0, 'f', 1).arg(s.width, 0, 'f', 3)
                              : QStringLiteral("%1 (Z = %2 m, Breite %3 m)").arg(s.name).arg(s.z, 0, 'f', 3).arg(s.width, 0, 'f', 3));
    bool ok = false;
    const QString pick = QInputDialog::getItem(m_ctx->windowHost()->dialogParent(), title, QStringLiteral("Schnitt:"), names, 0, false, &ok);
    if (!ok)
        return {};
    return list[static_cast<size_t>(names.indexOf(pick))].id;
}

QString ViewerModule::defaultSectionName(int kind) const
{
    QString prefix = m_ctx->settings().stringValue(kind == 0 ? QStringLiteral("sections/namePrefixH") : QStringLiteral("sections/namePrefixV"));
    if (prefix.trimmed().isEmpty())
        prefix = kind == 0 ? QStringLiteral("Horizontal-Schnitt-") : QStringLiteral("Vertikal-Schnitt-");
    int maxNr = 0;
    for (const core::Section& sec : m_ctx->sections().sections()) {
        if (sec.kind != kind || !sec.name.startsWith(prefix))
            continue;
        bool ok = false;
        const int n = sec.name.mid(prefix.size()).toInt(&ok);
        if (ok)
            maxNr = std::max(maxNr, n);
    }
    return prefix + QString::number(maxNr + 1);
}

void ViewerModule::addSectionDialog()
{
    QWidget* parent = m_ctx->windowHost() ? m_ctx->windowHost()->dialogParent() : nullptr;
    QDialog dlg(parent);
    dlg.setWindowTitle(QStringLiteral("Horizontalen Schnitt anlegen"));
    auto* form = new QFormLayout(&dlg);
    auto* name = new QLineEdit(&dlg);
    name->setText(defaultSectionName(0));
    name->selectAll();
    auto* z = new QDoubleSpinBox(&dlg);
    z->setRange(-1e6, 1e6); z->setDecimals(3); z->setSuffix(QStringLiteral(" m"));
    z->setValue(0.5 * (m_sceneBounds[4] + m_sceneBounds[5]) + m_ref[2] - m_ctx->coordinateSystems().active().oz);
    z->setToolTip(QStringLiteral("Höhe der Schnittebene im aktiven Koordinatensystem (Z = 0 ist dessen Ursprung). Später in der 3D-Ansicht am Pfeil verschiebbar."));
    auto* w = new QDoubleSpinBox(&dlg);
    w->setRange(0.001, 1000.0); w->setDecimals(3); w->setSingleStep(0.05); w->setSuffix(QStringLiteral(" m"));
    w->setValue(0.20);
    w->setToolTip(QStringLiteral("Schnittbreite: Punkte bis zur halben Breite über und unter der Ebene gehören zum Schnitt. Lässt sich später ändern."));
    form->addRow(QStringLiteral("Name:"), name);
    form->addRow(QStringLiteral("Höhe (Z):"), z);
    form->addRow(QStringLiteral("Schnittbreite:"), w);
    auto* bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
    form->addRow(bb);
    connect(bb, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(bb, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    if (dlg.exec() != QDialog::Accepted)
        return;
    const QString id = m_ctx->sections().addHorizontal(z->value() + m_ctx->coordinateSystems().active().oz, w->value(), name->text());
    updateSectionPlanes();
    showSection(id);
}

void ViewerModule::addVerticalSectionDialog()
{
    QWidget* parent = m_ctx->windowHost() ? m_ctx->windowHost()->dialogParent() : nullptr;
    QDialog dlg(parent);
    dlg.setWindowTitle(QStringLiteral("Vertikalen Schnitt anlegen"));
    auto* form = new QFormLayout(&dlg);
    auto* name = new QLineEdit(&dlg);
    name->setText(defaultSectionName(1));
    name->selectAll();
    auto* orient = new QComboBox(&dlg);
    const bool stdCs = m_ctx->coordinateSystems().isStandard(m_ctx->coordinateSystems().activeId());
    const QString csName = m_ctx->coordinateSystems().active().name;
    orient->addItems({QStringLiteral("Parallel zur X-Achse (0°, Blick in Richtung +Y)"), QStringLiteral("Parallel zur Y-Achse (90°, Blick in Richtung -X)"),
                      QStringLiteral("Eigener Winkel")});
    orient->setToolTip(QStringLiteral("Bezogen auf das aktive Koordinatensystem: %1").arg(csName));
    auto* az = new QDoubleSpinBox(&dlg);
    az->setRange(-360.0, 360.0); az->setDecimals(2); az->setSuffix(QStringLiteral(" °"));
    az->setEnabled(false);
    az->setToolTip(QStringLiteral("Drehung um die Z-Achse, von der X-Achse gegen den Uhrzeigersinn (von oben gesehen). Später in der 3D-Ansicht drehbar."));
    connect(orient, &QComboBox::currentIndexChanged, &dlg, [az](int i) {
        az->setEnabled(i == 2);
        if (i == 0) az->setValue(0.0);
        if (i == 1) az->setValue(90.0);
    });
    const bool haveScene = m_haveRef && m_sceneBounds[1] > m_sceneBounds[0];
    const auto& cs = m_ctx->coordinateSystems().active();
    const auto mloc = m_ctx->coordinateSystems().toLocal(haveScene ? 0.5 * (m_sceneBounds[0] + m_sceneBounds[1]) + m_ref[0] : 0.0,
                                                          haveScene ? 0.5 * (m_sceneBounds[2] + m_sceneBounds[3]) + m_ref[1] : 0.0, 0.0);
    const double mx = mloc[0], my = mloc[1];                // Mitte der Szene im aktiven Koordinatensystem
    auto mkSpin = [&](double v, double lo, double hi) {
        auto* sp = new QDoubleSpinBox(&dlg);
        sp->setRange(lo, hi); sp->setDecimals(3); sp->setSuffix(QStringLiteral(" m")); sp->setSingleStep(0.5);
        sp->setValue(v);
        return sp;
    };
    auto* cx = mkSpin(mx, -1e9, 1e9);
    auto* cy = mkSpin(my, -1e9, 1e9);
    cx->setToolTip(QStringLiteral("Mittelpunkt der Ebene im aktiven Koordinatensystem. Standard: Mitte der Szene."));
    const double diag = haveScene ? std::max(1.0, std::hypot(m_sceneBounds[1] - m_sceneBounds[0], m_sceneBounds[3] - m_sceneBounds[2])) : 20.0;
    auto* len = mkSpin(diag, 0.01, 1e6);
    auto* z0 = mkSpin(haveScene ? m_sceneBounds[4] + m_ref[2] - cs.oz : 0.0, -1e6, 1e6);
    auto* z1 = mkSpin(haveScene ? m_sceneBounds[5] + m_ref[2] - cs.oz : 3.0, -1e6, 1e6);
    auto* w = mkSpin(0.20, 0.001, 1000.0);
    w->setSingleStep(0.05);
    w->setToolTip(QStringLiteral("Schnittbreite: Punkte bis zur halben Breite vor und hinter der Ebene gehören zum Schnitt."));
    form->addRow(QStringLiteral("Name:"), name);
    form->addRow(QStringLiteral("Ausrichtung:"), orient);
    form->addRow(QStringLiteral("Winkel um Z:"), az);
    if (!stdCs)
        form->addRow(QStringLiteral("Koordinatensystem:"), new QLabel(csName, &dlg));
    form->addRow(QStringLiteral("Mitte X:"), cx);
    form->addRow(QStringLiteral("Mitte Y:"), cy);
    form->addRow(QStringLiteral("Länge:"), len);
    form->addRow(QStringLiteral("Höhe von:"), z0);
    form->addRow(QStringLiteral("Höhe bis:"), z1);
    form->addRow(QStringLiteral("Schnittbreite:"), w);
    auto* bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
    form->addRow(bb);
    connect(bb, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(bb, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    if (dlg.exec() != QDialog::Accepted)
        return;
    const auto wc = m_ctx->coordinateSystems().toWorld(cx->value(), cy->value(), 0.0);       // zurueck in interne Koordinaten
    const QString id = m_ctx->sections().addVertical(wc[0], wc[1], az->value() + cs.yawDeg, -0.5 * len->value(), 0.5 * len->value(), z0->value() + cs.oz,
                                                     z1->value() + cs.oz, w->value(), name->text());
    updateSectionPlanes();
    showSection(id);
}

void ViewerModule::manageSectionsDialog()
{
    QWidget* parent = m_ctx->windowHost() ? m_ctx->windowHost()->dialogParent() : nullptr;
    QDialog dlg(parent);
    dlg.setWindowTitle(QStringLiteral("Schnitte verwalten"));
    dlg.resize(720, 360);
    auto* lay = new QVBoxLayout(&dlg);
    auto* table = new QTableWidget(&dlg);
    table->setColumnCount(4);
    table->setHorizontalHeaderLabels({QStringLiteral("Name"), QStringLiteral("Höhe Z [m]"), QStringLiteral("Breite [m]"), QStringLiteral("Ebene zeigen")});
    table->horizontalHeader()->setStretchLastSection(true);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    lay->addWidget(table, 1);
    auto* btns = new QHBoxLayout;
    auto* openBtn = new QPushButton(QStringLiteral("Fenster öffnen"), &dlg);
    auto* newBtn = new QPushButton(QStringLiteral("Neu …"), &dlg);
    auto* delBtn = new QPushButton(QStringLiteral("Löschen"), &dlg);
    auto* closeBtn = new QPushButton(QStringLiteral("Schließen"), &dlg);
    btns->addWidget(openBtn); btns->addWidget(newBtn); btns->addWidget(delBtn); btns->addStretch(1); btns->addWidget(closeBtn);
    lay->addLayout(btns);

    bool filling = false;
    std::function<void()> fill = [&] {
        filling = true;
        const auto list = m_ctx->sections().sections();
        table->clearContents();
        table->setRowCount(static_cast<int>(list.size()));
        for (int r = 0; r < static_cast<int>(list.size()); ++r) {
            const core::Section& s = list[static_cast<size_t>(r)];
            auto* n = new QTableWidgetItem(s.name);
            n->setData(Qt::UserRole, s.id);
            table->setItem(r, 0, n);
            auto* zs = new QDoubleSpinBox; zs->setRange(-1e6, 1e6); zs->setDecimals(3); zs->setSingleStep(0.1); zs->setValue(s.z - m_ctx->coordinateSystems().active().oz);
            auto* ws = new QDoubleSpinBox; ws->setRange(0.001, 1000.0); ws->setDecimals(3); ws->setSingleStep(0.05); ws->setValue(s.width);
            auto* vis = new QCheckBox; vis->setChecked(s.visible);
            if (s.kind == 1) {
                zs->setEnabled(false);
                zs->setToolTip(QStringLiteral("Senkrechter Schnitt (%1°): Lage und Winkel im Schnittfenster oder in der 3D-Ansicht ändern.").arg(std::fmod(s.azimuth - m_ctx->coordinateSystems().yawDeg(), 360.0), 0, 'f', 1));
            }
            const QString id = s.id;
            connect(zs, &QDoubleSpinBox::editingFinished, &dlg, [this, zs, id] { m_ctx->sections().setZ(id, zs->value() + m_ctx->coordinateSystems().active().oz); });
            connect(ws, &QDoubleSpinBox::editingFinished, &dlg, [this, ws, id] { m_ctx->sections().setWidth(id, ws->value()); });
            connect(vis, &QCheckBox::toggled, &dlg, [this, id](bool on) { m_ctx->sections().setVisible(id, on); });
            table->setCellWidget(r, 1, zs);
            table->setCellWidget(r, 2, ws);
            table->setCellWidget(r, 3, vis);
        }
        table->setColumnWidth(0, 220);
        filling = false;
    };
    fill();
    connect(table, &QTableWidget::itemChanged, &dlg, [&](QTableWidgetItem* it) {
        if (!filling && it->column() == 0)
            m_ctx->sections().setName(it->data(Qt::UserRole).toString(), it->text());
    });
    auto currentId = [&]() -> QString {
        const int r = table->currentRow();
        return r >= 0 && table->item(r, 0) ? table->item(r, 0)->data(Qt::UserRole).toString() : QString();
    };
    connect(openBtn, &QPushButton::clicked, &dlg, [&] { const QString id = currentId(); if (!id.isEmpty()) showSection(id); });
    connect(newBtn, &QPushButton::clicked, &dlg, [&] { addSectionDialog(); fill(); });
    connect(delBtn, &QPushButton::clicked, &dlg, [&] {
        const QString id = currentId();
        if (id.isEmpty())
            return;
        if (QMessageBox::question(&dlg, QStringLiteral("Schnitt löschen"), QStringLiteral("Schnitt %1 löschen?").arg(id)) != QMessageBox::Yes)
            return;
        m_ctx->sections().remove(id);
        fill();
    });
    connect(closeBtn, &QPushButton::clicked, &dlg, &QDialog::accept);
    dlg.exec();
}

// Intensitaets- und Entfernungsbilder der gewaehlten (ohne Auswahl: aller) Standpunkte vorab berechnen.
void ViewerModule::precomputeStores()
{
    if (!m_ctx || !m_ctx->windowHost())
        return;
    struct Job { core::ScanStation st; uint32_t idx; };
    std::vector<Job> jobs;
    const QStringList sel = m_ctx->selection().stationList();
    const auto& all = m_ctx->stations().stations();
    for (size_t i = 0; i < all.size(); ++i)
        if (!all[i].scanIds.isEmpty() && (sel.isEmpty() || sel.contains(all[i].internalId)))
            jobs.push_back({all[i], static_cast<uint32_t>(i)});
    if (jobs.empty()) {
        m_ctx->windowHost()->showStatusMessage(QStringLiteral("Keine Standpunkte mit Scans."));
        return;
    }
    if (!m_storeCache)
        m_storeCache = std::make_shared<PanoStoreCache>();
    const bool keepMem = m_ctx->settings().boolValue(QStringLiteral("pano/keepInMemory"));
    // Ohne Halten im Speicher nur wenige Eintraege (aktueller und naechster Standpunkt); nach dem Lauf wird alles freigegeben
    m_storeCache->budget = keepMem ? static_cast<size_t>(std::max(256, m_ctx->settings().intValue(QStringLiteral("pano/cacheMB")))) << 20 : (static_cast<size_t>(512) << 20);
    const bool persist = m_ctx->settings().boolValue(QStringLiteral("pano/storeInProject"));
    const std::shared_ptr<PanoStoreCache> cache = m_storeCache;
    struct Out { StoreResult r; bool ok = false; };
    std::vector<Out> outs(jobs.size());
    const bool done = m_ctx->windowHost()->runWithProgress(QStringLiteral("Intensitätsbilder berechnen"), [&](core::ProgressSink& p) {
        std::future<void> ahead;
        for (size_t i = 0; i < jobs.size() && !p.isCancelled(); ++i) {
            if (ahead.valid())
                ahead.wait();
            if (i + 1 < jobs.size())
                ahead = std::async(std::launch::async, [&, n = i + 1] {
                    try { ensureStore(*m_ctx, jobs[n].st, jobs[n].idx, 0, *cache, false); } catch (...) {}
                });
            try {
                StoreResult r = ensureStore(*m_ctx, jobs[i].st, jobs[i].idx, 0, *cache, persist);
                r.grayWorld.clear(); r.depthWorld.clear();
                outs[i].ok = r.store != nullptr;
                outs[i].r = std::move(r);
            } catch (...) {
            }
            p.report(static_cast<int>(100 * (i + 1) / jobs.size()));
        }
        if (ahead.valid())
            ahead.wait();
    });
    if (!keepMem)
        m_storeCache->clear();
    int n = 0, saved = 0;
    for (size_t i = 0; i < jobs.size(); ++i) {
        if (!outs[i].ok)
            continue;
        ++n;
        if (!outs[i].r.encDepth.isEmpty() && m_ctx->stations().setPanoCache(jobs[i].st.internalId, outs[i].r.store->w, outs[i].r.store->h,
                                                                             outs[i].r.sig, outs[i].r.encIntensity, outs[i].r.encDepth))
            ++saved;
    }
    m_ctx->windowHost()->showStatusMessage(done ? QStringLiteral("Intensitätsbilder: %1 von %2 Standpunkten bereit%3.").arg(n).arg(jobs.size())
                                                      .arg(persist ? QStringLiteral(", %1 im Projekt gespeichert").arg(saved) : QString())
                                                : QStringLiteral("Berechnung abgebrochen (%1 Standpunkte fertig).").arg(n));
}

void ViewerModule::showTargetList(const QStringList& recentStations, const QString& info)
{
    pcviewer::TargetListWindow* win = m_targetListDock ? m_targetListDock->findChild<pcviewer::TargetListWindow*>() : nullptr;
    if (!win && m_targetListDock && qobject_cast<pcviewer::TargetListWindow*>(m_targetListDock.data()))
        win = qobject_cast<pcviewer::TargetListWindow*>(m_targetListDock.data());
    if (!win) {
        win = new pcviewer::TargetListWindow(*m_ctx);
        QWidget* shell = win;
        if (m_ctx->windowHost())
            if (QWidget* dock = m_ctx->windowHost()->createDock(QStringLiteral("targetlist"), win->windowTitle(), win, true)) {
                dock->setAttribute(Qt::WA_DeleteOnClose, true);
                shell = dock;
            }
        if (shell == win)
            win->setAttribute(Qt::WA_DeleteOnClose, true);
        m_targetListDock = shell;
    }
    win->setRecentStations(recentStations, info);
    QWidget* shell = m_targetListDock.data();
    shell->show();
    shell->raise();
    shell->activateWindow();
}

void ViewerModule::computePanoramaLayers(int stationIdx, quint64 seq)
{
    auto* win = static_cast<render::PanoramaWindow*>(m_panoWindow.data());
    if (!m_ctx || !win || stationIdx < 0 || seq != m_panoSeq.load())
        return;
    const auto& sts = m_ctx->stations().stations();
    if (static_cast<size_t>(stationIdx) >= sts.size())
        return;
    const core::ScanStation st = sts[static_cast<size_t>(stationIdx)];

    std::vector<PanoSource> sources;
    base::Vec3d center;
    size_t available = 0;
    if (!collectPanoSources(*m_ctx, st, sources, center, available)) {
        win->setBusyText(QStringLiteral("Für diesen Standpunkt gibt es weder ein Bild noch Punkte."));
        return;
    }
    win->setBusyText(QStringLiteral("Panorama wird aus den Punkten berechnet …"));
    m_panoCenter = {center[0], center[1], center[2]};
    m_panoCenterKnown = true;
    // Je mehr Punkte, desto feiner das Bild (Winkelschritt 360 Grad / Breite); Punktbudget wachsen mit.
    const int w = available >= 30'000'000 ? 8192 : available >= 6'000'000 ? 4096 : 2048;
    const size_t budget = w >= 8192 ? 24'000'000 : 8'000'000;
    const uint32_t idx = static_cast<uint32_t>(stationIdx);
    QPointer<QWidget> pw = m_panoWindow;
    std::array<double, 9> Rwl{};
    const bool rotCam = worldToScanner(*m_ctx, st, Rwl.data());
    const QByteArray camBytes = shownCameraBytes(st);
    m_buildPool.start([this, sources = std::move(sources), center, idx, w, budget, seq, pw, Rwl, rotCam, camBytes] {
        core::PanoramaLayers L = computePanorama(sources, center, idx, budget, w, w / 2, m_panoSeq, seq);
        if (L.empty())
            return;
        auto toImage = [](const core::PanoramaImage& im) {
            return QImage(im.rgb.data(), im.width, im.height, im.width * 3, QImage::Format_RGB888).copy();
        };
        const QImage rgb = toImage(L.rgb), nrm = toImage(L.normal), inten = toImage(L.intensity), refl = toImage(L.reflectance);
        const bool hasInt = L.hasIntensity;
        auto cache = std::make_shared<PanoCache>();
        cache->station = static_cast<int>(idx);
        cache->W = w;
        cache->H = w / 2;
        if (hasInt)
            cache->pts = core::grayFromRgb(L.intensity);
        if (!camBytes.isEmpty())
            cache->cam = cameraGrayWorld(camBytes, Rwl.data(), rotCam);
        cache->depth = std::move(L.depth);
        QMetaObject::invokeMethod(this, [this, rgb, nrm, inten, refl, hasInt, seq, pw, cache] {
            if (m_shutdown || seq != m_panoSeq.load() || !pw)
                return;
            m_panoCache = cache;
            if (auto* pwin = static_cast<render::PanoramaWindow*>(pw.data()))
                pwin->setPointLayers(rgb, nrm, inten, refl, hasInt);
            refreshPanoMarks();
        }, Qt::QueuedConnection);
    });
}

bool ViewerModule::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == m_view && event->type() == QEvent::Resize && !m_sources.empty())
        m_throttle.start();
    return QObject::eventFilter(watched, event);
}

// Geschaetzter Abstand der gezeichneten Punkte auf dem Bildschirm in Pixeln (0 = unbekannt).
// Octree-Szene: aus der Auswahl (Knotenabstaende und Entfernung). Szene im Speicher: Das Verhaeltnis der Bildflaeche
// des Szenenkastens zur Punktzahl; beim Hineinzoomen waechst die Flaeche, der Abstand damit auch.
double ViewerModule::estimateSpacingPx() const
{
    if (!m_sources.empty() && m_view && m_ctx->settings().intValue(QStringLiteral("view/pointSizeMethod")) == 2) {
        // Ausduennung: Von den vorhandenen Punkten wird nur ein Teil gezeigt; die Luecken sind dann um sqrt(vorhanden / gezeigt)
        // groesser als der Datenabstand. So passt der Faktor bei dichten und bei duennen Projekten gleichermassen.
        const double thin = (m_lastShown > 0 && m_totalPoints > m_lastShown)
                                ? std::min(std::sqrt(static_cast<double>(m_totalPoints) / static_cast<double>(m_lastShown)), 50.0)
                                : 1.0;
        const double d = dataSpacingWorld() * thin;
        const render::CameraState cs = m_view->cameraState();
        double dist = 1.0;
        if (cs.pose[10] < 0.5) {                           // Perspektive: Tiefe der gezeigten Punkte (nicht des Blickpunkts)
            const double dx = cs.pose[0] - cs.pose[3], dy = cs.pose[1] - cs.pose[4], dz = cs.pose[2] - cs.pose[5];
            dist = std::max(std::sqrt(dx * dx + dy * dy + dz * dz), 1e-6);
            if (m_selNodes && !m_selNodes->empty()) {
                std::vector<core::OctreeSource> osrc;
                osrc.reserve(m_sources.size());
                for (const auto& src : m_sources) {
                    core::OctreeSource o;
                    o.file = src.file.get();
                    o.toClip = multiply(cs.viewProj, src.toScene);
                    o.toScene = src.toScene;
                    osrc.push_back(o);
                }
                const double depth = core::estimateSelectionDepth(osrc, *m_selNodes, 0.25);
                if (depth > 0)
                    dist = depth;
            }
        }
        m_diagText = QStringLiteral("Abstand der gezeigten Punkte %1 mm (Datenabstand mal Ausdünnung %5), Tiefe %2 m, Brennweite %3 px, Knoten %4")
                         .arg(d * 1000.0, 0, 'g', 4).arg(dist, 0, 'g', 4).arg(cs.focalPx, 0, 'f', 0)
                         .arg(m_selNodes ? static_cast<qulonglong>(m_selNodes->size()) : 0ull)
                         .arg(thin, 0, 'f', 1);
        return d > 0 ? d * cs.focalPx / dist : 0;
    }
    if (m_lastShown == 0 || !m_view)
        return m_sources.empty() ? 0 : m_spacingPx;
    if (m_memSpacing > 0 && m_memMeasured)
        return m_memSpacing;            // gemessen an den gezeichneten Punkten (siehe measureMemoryScene)
    if (!m_sources.empty())
        return m_spacingPx;             // Octree-Szene: Wert aus der letzten Auswahl, bis die Messung der gezeigten Punkte da ist
    const render::CameraState cs = m_view->cameraState();
    double screenArea = static_cast<double>(cs.widthPx) * cs.heightPx;
    double minX = 1e300, maxX = -1e300, minY = 1e300, maxY = -1e300;
    bool allInFront = true;
    for (int corner = 0; corner < 8 && allInFront; ++corner) {
        const double x = (corner & 1) ? m_sceneBounds[1] : m_sceneBounds[0];
        const double y = (corner & 2) ? m_sceneBounds[3] : m_sceneBounds[2];
        const double z = (corner & 4) ? m_sceneBounds[5] : m_sceneBounds[4];
        const auto& m = cs.viewProj;
        const double w = m[12] * x + m[13] * y + m[14] * z + m[15];
        if (w <= 1e-9) { allInFront = false; break; }
        const double nx = (m[0] * x + m[1] * y + m[2] * z + m[3]) / w;
        const double ny = (m[4] * x + m[5] * y + m[6] * z + m[7]) / w;
        minX = std::min(minX, nx); maxX = std::max(maxX, nx);
        minY = std::min(minY, ny); maxY = std::max(maxY, ny);
    }
    if (allInFront)       // Kasten komplett vor der Kamera: seine Bildflaeche in Pixeln (Kamera ausserhalb der Wolke)
        screenArea = 0.25 * (maxX - minX) * (maxY - minY) * cs.widthPx * cs.heightPx;
    return std::sqrt(std::max(screenArea, 1.0) / static_cast<double>(m_lastShown));
}

// Typischer Punktabstand der Daten in Metern: je Scan der punktgewichtete Median der Blattabstaende (feinste Stufe des Octrees),
// ueber alle Scans der Median. Einmal je Szene bestimmt.
double ViewerModule::dataSpacingWorld() const
{
    if (m_dataSpacing >= 0)
        return m_dataSpacing;
    std::vector<double> perFile;
    for (const auto& src : m_sources) {
        if (!src.file)
            continue;
        std::vector<double> sp;                             // Abstand je Blatt (ungewichtet: Haeufungen doppelter Punkte zaehlen nicht mehr)
        for (const auto& n : src.file->nodes()) {
            if (n.pointCount < 50)
                continue;
            bool leaf = true;
            for (int c = 0; c < 8; ++c)
                if (n.children[c] >= 0) { leaf = false; break; }
            if (!leaf)
                continue;
            sp.push_back(2.0 * static_cast<double>(n.half) * 0.7 / std::sqrt(static_cast<double>(n.pointCount)));
        }
        if (sp.empty())
            continue;
        std::nth_element(sp.begin(), sp.begin() + static_cast<std::ptrdiff_t>(sp.size() / 2), sp.end());
        perFile.push_back(sp[sp.size() / 2]);
    }
    if (perFile.empty())
        return m_dataSpacing = 0;
    std::sort(perFile.begin(), perFile.end());
    return m_dataSpacing = std::max(perFile[perFile.size() / 2], 0.0002);      // mindestens 0,2 mm
}

// Szene im Speicher (keine Octree-Auswahl): Punktabstand aus den gezeichneten Punkten messen, wie bei Octree-Szenen.
// Laeuft im GUI-Thread, aber nur wenn sich die Kamera seit der letzten Messung geaendert hat (Zeitgeber wartet
// das Ende der Bewegung ab).
void ViewerModule::measureMemoryScene()
{
    if (!m_view || m_lastShown == 0)
        return;
    const auto& st = m_ctx->settings();
    const int method = st.intValue(QStringLiteral("view/pointSizeMethod"));
    if (method == 2 && !m_sources.empty())
        return;                         // Datenabstand und Zoom: keine Messung noetig
    if (method == 1) {
        if (!m_sources.empty())
            return;                     // Octree-Szene: Schaetzung der Auswahl (m_spacingPx)
        m_memSpacing = 0;               // Schaetzung: grobe Rechnung aus Szenenkasten und Punktzahl
        return;
    }
    const bool background = st.boolValue(QStringLiteral("view/pointSizeBackground"));
    if (!background)
        m_memXyz.reset();               // Kopie freigeben
    const render::CameraState cs = m_view->cameraState();
    if (m_memMeasured && cs.pose == m_memPose && cs.widthPx == m_memW && cs.heightPx == m_memH)
        return;

    if (!background) {                  // im GUI-Thread messen
        m_memSpacing = screenSpacingPx(m_view->chunk().xyz, cs.viewProj, cs.widthPx, cs.heightPx);
        m_memPose = cs.pose; m_memW = cs.widthPx; m_memH = cs.heightPx; m_memMeasured = true;
        return;
    }

    if (m_memBusy)
        return;                         // nach Abschluss wird mit der dann aktuellen Kamera neu gemessen
    if (!m_memXyz)                      // einmal je Szene: Kopie der Koordinaten fuer den Hintergrund-Thread
        m_memXyz = std::make_shared<const std::vector<float>>(m_view->chunk().xyz);
    m_memBusy = true;
    const auto xyz = m_memXyz;
    const Mat16 viewProj = cs.viewProj;
    const int w = cs.widthPx, h = cs.heightPx;
    const auto pose = cs.pose;
    const int sceneGen = m_memSceneGen;
    QPointer<ViewerModule> self(this);
    m_pool.start([xyz, viewProj, w, h, pose, sceneGen, self]() {
        const double d = screenSpacingPx(*xyz, viewProj, w, h);
        if (!self)
            return;
        QMetaObject::invokeMethod(self.data(), [self, d, pose, w, h, sceneGen]() {
            if (!self || self->m_shutdown)
                return;
            self->m_memBusy = false;
            if (sceneGen == self->m_memSceneGen) {
                self->m_memSpacing = d;
                self->m_memPose = pose; self->m_memW = w; self->m_memH = h; self->m_memMeasured = true;
            }
            self->applyPointSize();     // uebernimmt das Ergebnis und startet bei geaenderter Kamera eine neue Messung
        }, Qt::QueuedConnection);
    });
}

void ViewerModule::applyPointSize()
{
    if (!m_view || !m_ctx)
        return;
    const auto& s = m_ctx->settings();
    const double base = s.doubleValue(QStringLiteral("view/pointSize"));
    const bool dynamic = s.intValue(QStringLiteral("view/pointSizeMode")) == 1;
    double size = base;
    const bool paused = dynamic && s.boolValue(QStringLiteral("view/pointSizePauseEdit")) && m_ctx->views().editing();
    if (paused) {
        // Quader wird bearbeitet: nicht messen, letzte brauchbare Groesse behalten
        const double lo = s.doubleValue(QStringLiteral("view/pointSizeMin"));
        const double hi = std::max(lo, s.doubleValue(QStringLiteral("view/pointSizeMax")));
        size = std::clamp(m_manualSize > 0 ? m_manualSize : (m_lastGoodSize > 0 ? m_lastGoodSize : base), lo, hi);
        if (m_sizeSlider)
            m_sizeSlider->setToolTip(QStringLiteral("Dynamische Punktgröße pausiert, solange der Quader bearbeitet wird"));
    } else if (dynamic) {
        const double lo = s.doubleValue(QStringLiteral("view/pointSizeMin"));
        const double hi = std::max(lo, s.doubleValue(QStringLiteral("view/pointSizeMax")));
        if (m_manualSize > 0) {
            size = m_manualSize;                                // vom Regler vorlaeufig gesetzt
        } else {
            measureMemoryScene();
            const double measured = estimateSpacingPx();
            const double spacing = measured * s.doubleValue(QStringLiteral("view/pointSizeFactor"));
            if (std::isfinite(spacing) && spacing > 0) {
                size = std::clamp(spacing, lo, hi);
                m_lastGoodSize = size;
            } else {
                // Keine Messung moeglich (z. B. noch keine Auswahl): letzte brauchbare Groesse behalten statt auf
                // die feste Groesse zu springen.
                size = m_lastGoodSize > 0 ? std::clamp(m_lastGoodSize, lo, hi) : std::clamp(base, lo, hi);
            }
            if (m_sizeSlider)
                m_sizeSlider->setToolTip(measured > 0 && std::isfinite(measured)
                    ? QStringLiteral("Gemessener Punktabstand: %1 px (mal Faktor = %2 px)").arg(measured, 0, 'f', 2).arg(spacing, 0, 'f', 2)
                          + (s.intValue(QStringLiteral("view/pointSizeMethod")) == 2 ? QStringLiteral("\n") + m_diagText : QString())
                    : QStringLiteral("Keine Messung möglich: letzte Größe wird beibehalten"));
        }
    }
    // Nur bei echter Aenderung neu zeichnen: Zeichnen aendert den Clipping-Bereich der Kamera und loest damit
    // wieder cameraChanged aus.
    if (std::abs(size - m_appliedSize) > 0.04) {
        m_appliedSize = size;
        m_view->setPointSize(static_cast<float>(size));
    }
    // Der Regler zeigt die gerade verwendete Groesse, gerundet (waehrend des Ziehens nicht ueberschreiben).
    if (m_sizeSlider && !m_sizeSlider->isSliderDown()) {
        const int shown = std::clamp(static_cast<int>(std::lround(size)), m_sizeSlider->minimum(), m_sizeSlider->maximum());
        if (m_sizeSlider->value() != shown) {
            QSignalBlocker block(m_sizeSlider);
            m_sizeSlider->setValue(shown);
        }
        if (m_sizeLabel) {
            m_sizeLabel->setText(QStringLiteral("%1 px").arg(shown));
        }
    }
}

bool ViewerModule::classesNeeded() const
{
    if (m_mode == static_cast<int>(render::ColorMode::Class) || m_hiddenClasses != 0)
        return true;
    if (m_ctx)                                          // Papierkorb-Punkte muessen erkannt werden, damit sie nicht erscheinen
        for (const auto& ds : m_ctx->data().datasets())
            if (ds.octree && ds.octree->hasClasses()) {
                uint64_t tr = 0, pu = 0;
                ds.octree->classByteCounts(tr, pu);
                if (tr + pu > 0)
                    return true;
            }
    return false;
}

void ViewerModule::updateSelectionVolumes(bool rebuild)
{
    if (!m_view || !m_ctx)
        return;
    std::vector<std::vector<std::array<double, 4>>> vols;
    for (const auto& v : m_ctx->pointSelection().volumes()) {
        std::vector<std::array<double, 4>> planes;
        for (auto p : v.planes) {
            p[3] += p[0] * m_ref[0] + p[1] * m_ref[1] + p[2] * m_ref[2];    // Welt -> Szene
            planes.push_back(p);
        }
        vols.push_back(std::move(planes));
    }
    m_view->setSelectionVolumes(std::move(vols), rebuild);
}

void ViewerModule::applySettings()
{
    if (!m_ctx)
        return;
    const auto& s = m_ctx->settings();
    if (m_view)
        m_view->setZoomToCursor(s.boolValue(QStringLiteral("view/zoomToCursor")));
    {   // Normalenfarben geaendert: im Farbmodus "Normalen" die Szene neu berechnen
        QString key;
        for (int k = 0; k < 6; ++k)
            key += s.stringValue(QStringLiteral("view/normalColor%1").arg(k)) + QLatin1Char(';');
        if (key != m_normalColorKey) {
            const bool first = m_normalColorKey.isEmpty();
            m_normalColorKey = key;
            if (!first && m_view && m_mode == static_cast<int>(render::ColorMode::Normal))
                scheduleRefresh({});
        }
    }
    {   // Klassen ein- und ausblenden
        struct Cls { const char* key; uint8_t id; };
        static const Cls kClasses[] = {{"view/showClassGround", 2}, {"view/showClassBuilding", 6}, {"view/showClassVegetation", 5},
                                       {"view/showClassElevated", 64}, {"view/showClassNone", 0}};
        uint32_t mask = 0;
        for (const Cls& c : kClasses)
            if (!s.boolValue(QString::fromLatin1(c.key)))
                mask |= 1u << core::classBit(c.id);
        if (mask != m_hiddenClasses) {
            m_hiddenClasses = mask;
            if (m_view) {
                const bool have = m_view->chunk().classId.size() == m_view->chunk().pointCount();
                m_view->setHiddenClasses(mask, /*rebuild=*/have || mask == 0);
                if (mask && !have)
                    scheduleRefresh({});             // die Szene hat noch keine Klassen: neu aufbauen
            }
        }
    }
    if (m_view) {   // Farben der Klassen
        std::array<std::array<uint8_t, 3>, 6> cc = render::defaultClassColors();
        for (unsigned b = 0; b < 5; ++b) {
            const uint8_t id = core::classIdOfBit(b);
            const QColor col(s.stringValue(QStringLiteral("view/classColor") + QString::fromLatin1(core::classKeySuffix(id))));
            if (col.isValid())
                cc[b] = {static_cast<uint8_t>(col.red()), static_cast<uint8_t>(col.green()), static_cast<uint8_t>(col.blue())};
        }
        m_view->setClassColors(cc);
    }
    if (s.intValue(QStringLiteral("view/pointSizeMode")) != 1)
        m_manualSize = -1;
    if (m_dynCheck) {
        const bool dyn = s.intValue(QStringLiteral("view/pointSizeMode")) == 1;
        if (m_dynCheck->isChecked() != dyn) {
            QSignalBlocker block(m_dynCheck);
            m_dynCheck->setChecked(dyn);
        }
    }
    core::OctreeFile::setCacheBudget(static_cast<size_t>(std::max(64, s.intValue(QStringLiteral("performance/nodeCacheMb"))))
                                     * 1024ull * 1024ull);
    if (m_view) {
        {
            auto code = [&s](const char* key) { return s.intValue(QString::fromLatin1(key)) - 1; };   // -1 = nicht belegt
            m_view->setMouseMapping(code("mouse/select"), code("mouse/rotate"), code("mouse/pan"));
            m_view->setSelectionParams(s.intValue(QStringLiteral("selection/pickRadius")));
            m_view->setSelectionTarget(static_cast<int>(m_ctx->selection().target()));
        }
        m_view->setCubeVisible(s.boolValue(QStringLiteral("view/showCube")));
        m_view->setCubeSize(s.intValue(QStringLiteral("view/cubeSize")));
        for (size_t i = 0; i < m_shortcuts.size() && i < std::size(kAxisViews); ++i)
            m_shortcuts[i]->setKey(QKeySequence::fromString(
                s.stringValue(QStringLiteral("shortcut/") + QString::fromLatin1(kAxisViews[i].key)).trimmed(),
                QKeySequence::PortableText));
        if (m_clipShortcut)
            m_clipShortcut->setKey(QKeySequence::fromString(
                s.stringValue(QStringLiteral("shortcut/view.clipbox")).trimmed(), QKeySequence::PortableText));
        if (m_horizonShortcut)
            m_horizonShortcut->setKey(QKeySequence::fromString(
                s.stringValue(QStringLiteral("shortcut/view.horizon")).trimmed(), QKeySequence::PortableText));
        updateHorizon();
        updateSpheres();
        {
            std::array<std::array<double, 3>, 7> cols{};
            for (int i = 0; i < 7; ++i) {
                const QColor c(s.stringValue(QStringLiteral("clipbox/handleColor%1").arg(i)));
                cols[static_cast<size_t>(i)] = {c.redF(), c.greenF(), c.blueF()};
            }
            m_view->setClipBoxStyle(s.doubleValue(QStringLiteral("clipbox/handleSize")), cols);
        }
        applyPointSize();
        float r, g, b;
        backgroundColor(s.intValue(QStringLiteral("view/background")), r, g, b);
        m_view->setBackground(r, g, b);
    }
}

// Statusleiste: wie viele der vorhandenen Punkte gerade gezeichnet werden (Einstellung "view/pointInfo").
void ViewerModule::reportPoints(size_t shown, size_t total, qlonglong nodes)
{
    m_lastShown = shown;
    m_lastNodes = nodes;
    applyPointSize();           // dynamische Punktgroesse folgt der Dichte der Anzeige
    if (!m_ctx || !m_ctx->windowHost())
        return;
    const int mode = m_ctx->settings().intValue(QStringLiteral("view/pointInfo"));
    const QString loadInfo = m_residencyPct >= 0
        ? QStringLiteral("  |  Punkte werden im Hintergrund in den Speicher geladen: %1 % (Sie können schon arbeiten)").arg(m_residencyPct)
        : QString();
    if (mode == 0 || total == 0) {
        m_ctx->windowHost()->showStatusMessage(loadInfo.isEmpty() ? QString() : loadInfo.mid(5));
        return;
    }
    const QLocale loc;
    QString text = QStringLiteral("Angezeigt: %1 von %2 Punkten")
                       .arg(loc.toString(static_cast<qlonglong>(shown)), loc.toString(static_cast<qlonglong>(total)));
    if (mode >= 2)
        text += QStringLiteral(" (%1 %)").arg(loc.toString(100.0 * static_cast<double>(shown) / static_cast<double>(total), 'f', 1));
    if (nodes >= 0 && mode >= 3)
        text += QStringLiteral(", %1 Knoten").arg(loc.toString(nodes));
    if (!m_timing.isEmpty())
        text += QStringLiteral(" | ") + m_timing;
    m_ctx->windowHost()->showStatusMessage(text + loadInfo);
}

void ViewerModule::scheduleSpheres()
{
    if (m_spheresPending)
        return;
    m_spheresPending = true;
    QTimer::singleShot(0, this, [this] {
        m_spheresPending = false;
        updateSpheres();
    });
}

// Standpunktkugeln: Mittelpunkt ist der Ursprung des Scanners, also die Verschiebung der Scan-Transformation
// (folgt damit auch einer spaeteren Registrierung). Ohne Transformation gilt die gespeicherte Standpunktlage.
void ViewerModule::updateSpheres()
{
    if (!m_view || !m_ctx)
        return;
    const auto& s = m_ctx->settings();
    std::vector<std::array<double, 3>> centers;
    std::vector<base::Rgb8> colors;
    std::vector<int> sphereIdx;
    const QColor fixed(s.stringValue(QStringLiteral("view/stationSphereColor")));
    const base::Rgb8 fixedColor{static_cast<uint8_t>(fixed.red()), static_cast<uint8_t>(fixed.green()),
                                static_cast<uint8_t>(fixed.blue())};
    const bool ownColor = s.boolValue(QStringLiteral("view/stationSphereOwnColor"));
    if (s.boolValue(QStringLiteral("view/stationSpheres")) && m_haveRef) {
        int stIndex = -1;
        for (const auto& st : m_ctx->stations().stations()) {
            ++stIndex;
            if (!st.visible)
                continue;
            base::Vec3d p = st.position;
            bool have = st.hasPosition;
            for (const QString& scanId : st.scanIds) {
                if (m_ctx->transforms().has(scanId)) {
                    p = transformPoint(m_ctx->transforms().get(scanId), 0, 0, 0);
                    have = true;
                    break;
                }
            }
            if (!have)
                continue;
            centers.push_back({p[0] - m_ref[0], p[1] - m_ref[1], p[2] - m_ref[2]});
            // gewaehlte Standpunkte leuchten orange
            colors.push_back(m_ctx->selection().isSelected(st.internalId) ? base::Rgb8{255, 140, 0}
                                                                          : (ownColor ? st.color : fixedColor));
            sphereIdx.push_back(stIndex);
        }
    }
    m_view->setStationSpheres(centers, colors, fixedColor, s.doubleValue(QStringLiteral("view/stationSphereDiameter")),
                              s.doubleValue(QStringLiteral("view/stationSphereOpacity")), std::move(sphereIdx));
    // Zielmarken: Lage in Scankoordinaten mal aktuelle Lage des Scans (folgt damit der Registrierung)
    {
        std::vector<std::array<double, 3>> tc;
        std::vector<QString> tIds, tLabels;
        if (m_haveRef)
            for (const core::DetectedTarget& t : m_ctx->targets().targets()) {
                if (!t.visible || !m_ctx->data().dataset(t.scanId))
                    continue;
                const base::Vec3d p = transformPoint(m_ctx->transforms().get(t.scanId), t.local[0], t.local[1], t.local[2]);
                tc.push_back({p[0] - m_ref[0], p[1] - m_ref[1], p[2] - m_ref[2]});
                tIds.push_back(t.id);
                tLabels.push_back(t.number.isEmpty() ? t.id : t.number);        // ohne Nummer: Ziel-Id, damit das Ziel auffindbar bleibt
            }
        const QColor c(s.stringValue(QStringLiteral("view/targetMarkerColor")));
        m_view->setTargetMarkers(tc, s.doubleValue(QStringLiteral("view/targetMarkerDiameter")),
                                 base::Rgb8{static_cast<uint8_t>(c.red()), static_cast<uint8_t>(c.green()), static_cast<uint8_t>(c.blue())});
        m_view->setTargetLabels(std::move(tIds), std::move(tLabels));
    }
    updateGizmo();          // haengt wie die Kugeln von Auswahl und Bezugspunkt der Szene ab
}

QStringList ViewerModule::selectedScanIds() const
{
    QStringList out;
    if (!m_ctx)
        return out;
    for (const auto& st : m_ctx->stations().stations())
        if (m_ctx->selection().isSelected(st.internalId))
            for (const QString& id : st.scanIds)
                if (!out.contains(id))
                    out << id;
    return out;
}

// Gizmo am Standpunkt (Mittel der Standpunkte) der gewaehlten Scans, wenn es eingeschaltet ist.
void ViewerModule::updateGizmo()
{
    if (!m_view || !m_ctx)
        return;
    const auto& s = m_ctx->settings();
    m_view->setGizmoAngleUnit(s.intValue(QStringLiteral("registration/angleUnit")));
    m_view->setGizmoSize(s.intValue(QStringLiteral("registration/gizmoSize")));
    base::Vec3d sum = base::Vec3d::Zero();
    int n = 0;
    bool tiltFree = true;
    if (s.boolValue(QStringLiteral("registration/gizmo")) && m_haveRef) {
        for (const auto& st : m_ctx->stations().stations()) {
            if (!m_ctx->selection().isSelected(st.internalId))
                continue;
            base::Vec3d p = st.position;
            bool have = st.hasPosition;
            for (const QString& scanId : st.scanIds) {
                tiltFree = tiltFree && !m_ctx->registration().keepsHorizontal(scanId);
                if (m_ctx->transforms().has(scanId)) {
                    p = transformPoint(m_ctx->transforms().get(scanId), 0, 0, 0);
                    have = true;
                }
            }
            if (!have)
                continue;
            sum += p;
            ++n;
        }
    }
    if (n == 0) {
        m_view->setGizmo(false, {0, 0, 0});
        return;
    }
    const base::Vec3d c = sum / static_cast<double>(n);
    m_gizmoWorld = {c[0], c[1], c[2]};
    m_view->setGizmoTiltAllowed(tiltFree);
    m_view->setGizmo(true, {c[0] - m_ref[0], c[1] - m_ref[1], c[2] - m_ref[2]});
}

void ViewerModule::updateHorizon()
{
    if (!m_view || !m_ctx)
        return;
    const auto& s = m_ctx->settings();
    m_view->setParallelProjection(s.intValue(QStringLiteral("view/projection")) == 1);
    m_view->setTurntable(s.boolValue(QStringLiteral("view/turntable")));
    m_view->setHideNoNormal(s.boolValue(QStringLiteral("view/hideNoNormal")));
    m_view->setHideHorizontal(s.boolValue(QStringLiteral("view/hideHorizontal")),
                              s.doubleValue(QStringLiteral("view/hideHorizontalAngle")));
    {
        const core::CoordinateSystem& cs = m_ctx->coordinateSystems().active();
        const double rad = 3.14159265358979323846 / 180.0;
        m_view->setViewFrame(cs.yawDeg * rad, cs.pitchDeg * rad, cs.rollDeg * rad);
        m_view->setHorizon(s.boolValue(QStringLiteral("view/showHorizon")), m_sceneBounds,
                           s.intValue(QStringLiteral("view/horizonLevel")),
                           s.doubleValue(QStringLiteral("view/horizonOpacity")),
                           cs.yawDeg * rad, cs.pitchDeg * rad, cs.rollDeg * rad);
    }
    updateSectionPlanes();
    updateAxes();
}

// Koordinatenkreuz am Ursprung des aktiven Koordinatensystems. Liegt der Ursprung weit ausserhalb der Szene (z. B. das Standardsystem bei
// grossen Rechtswerten), steht das Kreuz in der Mitte der Szene auf dem tiefsten Punkt, mit den Achsrichtungen des Systems.
// ---- Koordinatensystem durch Picken ------------------------------------------------------------------------------------
void ViewerModule::startCoordinatePick(bool threeD)
{
    if (!m_view || !m_ctx)
        return;
    m_csPicking = true;
    m_csPick3D = threeD;
    m_csPickPts.clear();
    m_view->setPointPickMode(true);
    m_ctx->windowHost()->showStatusMessage(QStringLiteral("Koordinatensystem (%1): Ursprung picken – Klick auf einen Punkt (Esc bricht ab).").arg(threeD ? QStringLiteral("3D") : QStringLiteral("2D")));
}

void ViewerModule::cancelCoordinatePick(bool announce)
{
    if (!m_csPicking)
        return;
    m_csPicking = false;
    m_csPickPts.clear();
    if (m_view)
        m_view->setPointPickMode(false);
    if (announce && m_ctx && m_ctx->windowHost())
        m_ctx->windowHost()->showStatusMessage(QStringLiteral("Koordinatensystem picken abgebrochen."));
}

void ViewerModule::coordinatePointPicked(double sx, double sy, double sz)
{
    if (!m_csPicking || !m_ctx)
        return;
    m_csPickPts.push_back({sx + m_ref[0], sy + m_ref[1], sz + m_ref[2]});
    const auto& p = m_csPickPts.back();
    const QLocale loc;
    const QString at = QStringLiteral("X %1  Y %2  Z %3").arg(loc.toString(p[0], 'f', 3), loc.toString(p[1], 'f', 3), loc.toString(p[2], 'f', 3));
    const size_t need = m_csPick3D ? 3 : 2;
    if (m_csPickPts.size() < need) {
        const QString next = m_csPickPts.size() == 1 ? QStringLiteral("Punkt auf der X-Achse picken") : QStringLiteral("Punkt in der XY-Ebene picken (auf der Seite der +Y-Achse)");
        m_ctx->windowHost()->showStatusMessage(QStringLiteral("Punkt %1 gepickt (%2). Jetzt: %3 (Esc bricht ab).").arg(m_csPickPts.size()).arg(at, next));
        return;
    }
    const std::vector<std::array<double, 3>> pts = m_csPickPts;
    const bool threeD = m_csPick3D;
    cancelCoordinatePick(false);
    // Name und (2D) Hoehe des Ursprungs abfragen
    QWidget* parent = m_ctx->windowHost()->dialogParent();
    QDialog dlg(parent);
    dlg.setWindowTitle(QStringLiteral("Neues Koordinatensystem (%1)").arg(threeD ? QStringLiteral("3D") : QStringLiteral("2D")));
    auto* form = new QFormLayout(&dlg);
    auto* name = new QLineEdit(QStringLiteral("Koordinatensystem %1").arg(m_ctx->coordinateSystems().counter() + 1), &dlg);
    form->addRow(QStringLiteral("Name:"), name);
    QCheckBox* takeZ = nullptr;
    if (!threeD) {
        takeZ = new QCheckBox(QStringLiteral("Höhe (Z) des Ursprungs vom ersten Punkt übernehmen (%1 m)").arg(loc.toString(pts[0][2], 'f', 3)), &dlg);
        takeZ->setChecked(true);
        takeZ->setToolTip(QStringLiteral("Aus: Z bleibt wie in den Projektkoordinaten (Ursprung-Z = 0). An: der erste Punkt liegt auch in der Höhe bei Z = 0, z. B. auf dem Boden."));
        form->addRow(takeZ);
    }
    auto* bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
    form->addRow(bb);
    connect(bb, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(bb, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    if (dlg.exec() != QDialog::Accepted) {
        m_ctx->windowHost()->showStatusMessage(QStringLiteral("Koordinatensystem nicht angelegt."));
        return;
    }
    QString text;
    const QString err = createCoordinateSystemFromPoints(pts, threeD, name->text(), takeZ && takeZ->isChecked(), &text);
    if (!err.isEmpty()) {
        QMessageBox::warning(parent, QStringLiteral("Koordinatensystem"), err);
        return;
    }
    m_ctx->log(text);
    m_ctx->windowHost()->showStatusMessage(text);
}

QString ViewerModule::createCoordinateSystemFromPoints(const std::vector<std::array<double, 3>>& w, bool threeD, const QString& name, bool takeZ, QString* text)
{
    if (!m_ctx || w.size() < (threeD ? 3u : 2u))
        return QStringLiteral("Zu wenige Punkte.");
    const core::CoordinateFrame f = threeD ? core::frameFromPoints3D(w[0].data(), w[1].data(), w[2].data()) : core::frameFromPoints2D(w[0].data(), w[1].data());
    if (!f.ok)
        return QString::fromStdString(f.message);
    const double oz = (threeD || takeZ) ? w[0][2] : 0.0;
    const QString id = m_ctx->coordinateSystems().add(name, w[0][0], w[0][1], oz, f.yawDeg, false, f.pitchDeg, f.rollDeg);
    m_ctx->coordinateSystems().setActive(id);
    if (text) {
        const QLocale loc;
        *text = QStringLiteral("Koordinatensystem %1 (%2) angelegt und aktiviert: Drehung %3°").arg(m_ctx->coordinateSystems().find(id)->name, threeD ? QStringLiteral("3D") : QStringLiteral("2D"), loc.toString(f.yawDeg, 'f', 3));
        if (threeD)
            *text += QStringLiteral(", Neigung %1°, Rollen %2°").arg(loc.toString(f.pitchDeg, 'f', 3), loc.toString(f.rollDeg, 'f', 3));
        *text += QLatin1Char('.');
    }
    return {};
}

void ViewerModule::updateAxes()
{
    if (!m_view || !m_ctx)
        return;
    const auto& s = m_ctx->settings();
    const core::CoordinateSystem& cs = m_ctx->coordinateSystems().active();
    const double yaw = cs.yawDeg * 3.14159265358979323846 / 180.0;
    m_view->setVerticalSnapBase(yaw);
    const bool haveScene = m_haveRef && m_sceneBounds[1] > m_sceneBounds[0];
    std::array<double, 3> o = {cs.ox - m_ref[0], cs.oy - m_ref[1], cs.oz - m_ref[2]};
    double len = s.doubleValue(QStringLiteral("view/axesLength"));
    if (haveScene) {
        const double ex = m_sceneBounds[1] - m_sceneBounds[0], ey = m_sceneBounds[3] - m_sceneBounds[2];
        const double mx = 0.5 * ex, my = 0.5 * ey;
        const bool inside = o[0] >= m_sceneBounds[0] - mx && o[0] <= m_sceneBounds[1] + mx && o[1] >= m_sceneBounds[2] - my && o[1] <= m_sceneBounds[3] + my;
        if (!inside)
            o = {0.5 * (m_sceneBounds[0] + m_sceneBounds[1]), 0.5 * (m_sceneBounds[2] + m_sceneBounds[3]), m_sceneBounds[4]};
        if (len <= 0.0)
            len = std::max(1.0, 0.1 * std::max(ex, ey));
    } else if (len <= 0.0) {
        len = 2.0;
    }
    const double rad = 3.14159265358979323846 / 180.0;
    m_view->setCoordinateAxes(s.boolValue(QStringLiteral("view/showAxes")), o, yaw, len, cs.pitchDeg * rad, cs.rollDeg * rad);
}

// Ohne Daten (Programmstart, neues Projekt): Die Horizontflaeche (20 m x 20 m um den Ursprung) steht mittig im Bild, mit
// schraegem Blick von vorn oben.
void ViewerModule::showEmptyScene()
{
    if (!m_view)
        return;
    m_sceneBounds = {-10.0, 10.0, -10.0, 10.0, 0.0, 0.0};
    updateHorizon();
    m_view->setViewDirection(0.0, -1.0, 0.75);
    m_view->fitCamera(m_sceneBounds);
}

void ViewerModule::setViewAxis(double x, double y, double z)
{
    if (!m_view)
        return;
    // Richtung im aktiven Koordinatensystem (Vorne, Rechts, Oben ... entlang seiner Achsen) -> Szene
    const core::CoordinateSystem& cs = m_ctx->coordinateSystems().active();
    const auto w = core::CoordinateSystemManager::toWorld(cs, x, y, z);
    m_view->setViewDirection(w[0] - cs.ox, w[1] - cs.oy, w[2] - cs.oz);
}

void ViewerModule::scheduleRefresh(const QString& newDatasetId)
{
    if (!newDatasetId.isEmpty())
        m_pendingDataset = newDatasetId;
    if (m_refreshPending)
        return;
    m_refreshPending = true;
    QTimer::singleShot(0, this, [this] {
        m_refreshPending = false;
        const QString id = m_pendingDataset;
        m_pendingDataset.clear();
        refresh(id);
    });
}

std::array<double, 6> ViewerModule::worldToScene(const std::array<double, 6>& w) const
{
    return {w[0] - m_ref[0], w[1] - m_ref[0], w[2] - m_ref[1], w[3] - m_ref[1], w[4] - m_ref[2], w[5] - m_ref[2]};
}

std::array<double, 6> ViewerModule::sceneToWorld(const std::array<double, 6>& b) const
{
    return {b[0] + m_ref[0], b[1] + m_ref[0], b[2] + m_ref[1], b[3] + m_ref[1], b[4] + m_ref[2], b[5] + m_ref[2]};
}

// Begrenzung geaendert (Teilansicht gewaehlt, Quader gezogen, Gesamt): sofort auf der Grafikkarte begrenzen, danach die
// Szene neu aufbauen, damit das Punktbudget auf den Quader entfaellt.
// Vorschau eines Ausschnitte-Rasters: die ganze Punktwolke (im Punktbudget ausgeduennt) und die Quader als Rahmen. Waehrend der
// Vorschau ruht die Begrenzung; beim Beenden stellt onClipChanged den Quader wieder her.
// Fenster "Ausschnitte wählen": ausgeduennte Vorschau der ganzen Punktwolke (Speicherteil gleichmaessig, Octrees grob nach der
// Aufsicht des Fensters) und die Quader aller Ausschnitte; die Vorschau wird im Hintergrund berechnet.
void ViewerModule::openClipOverview()
{
    if (!m_ctx || !m_view || m_shutdown)
        return;
    if (m_overviewWindow && m_overviewShell) {                       // Fenster bleibt erhalten (nur versteckt): Vorschau neu berechnen
        if (!m_haveRef || m_sceneBounds[1] <= m_sceneBounds[0] || m_sceneBounds[3] <= m_sceneBounds[2])
            return;
        static_cast<pcviewer::ClipOverviewWindow*>(m_overviewWindow.data())->setRef({m_ref[0], m_ref[1], m_ref[2]});
        m_overviewShell->show();
        m_overviewShell->raise();
        m_overviewShell->activateWindow();
        startOverviewPreview();
        return;
    }
    if (!m_haveRef || m_sceneBounds[1] <= m_sceneBounds[0] || m_sceneBounds[3] <= m_sceneBounds[2]) {
        m_ctx->log(QStringLiteral("Ausschnitte wählen: Es sind noch keine Punkte geladen."));
        return;
    }
    auto* w = new pcviewer::ClipOverviewWindow(*m_ctx, {m_ref[0], m_ref[1], m_ref[2]}, nullptr);
    m_overviewWindow = w;
    w->setMessage(QStringLiteral("Vorschau wird berechnet …"));
    // andockbar: das Fenster steckt in einem Dock (zuerst frei schwebend; per Ziehen oder Doppelklick auf die Titelleiste andocken)
    QWidget* shell = w;
    if (m_ctx->windowHost())
        if (QWidget* dock = m_ctx->windowHost()->createDock(QStringLiteral("clipoverview"), w->windowTitle(), w, true)) {
            shell = dock;                                            // Schließen versteckt nur (kein Zerstören des OpenGL-Fensters)
        }
    if (shell == w) {                                                 // kein Dock möglich: eigenes Fenster
        w->setWindowFlag(Qt::Window, true);
        w->resize(1000, 700);
    }
    m_overviewShell = shell;
    shell->show();
    // Ribbon-Schalter (Symbol ein/aus) folgt dem Fenster; die Änderungsmeldung der Einstellungen aktualisiert Ribbon und Menü.
    connect(w, &pcviewer::ClipOverviewWindow::visibilityChanged, this, [this] {
        QTimer::singleShot(0, this, [this] {
            if (m_ctx && !m_shutdown)
                emit m_ctx->settings().changed(QStringLiteral("view/overviewOpen"));
        });
    });
    emit m_ctx->settings().changed(QStringLiteral("view/overviewOpen"));
    startOverviewPreview();
}

void ViewerModule::startOverviewPreview()
{
    if (!m_overviewWindow)
        return;
    auto* w = static_cast<pcviewer::ClipOverviewWindow*>(m_overviewWindow.data());
    w->setMessage(QStringLiteral("Vorschau wird berechnet …"));
    QPointer<pcviewer::ClipOverviewWindow> win(w);
    const std::array<double, 6> bounds = m_sceneBounds;
    QTimer::singleShot(50, this, [this, win, bounds] {
        if (!win || m_shutdown)
            return;
        win->fitScene(bounds);
        const render::CameraState cs = win->view()->cameraState();
        const Mat16 viewProj = cs.viewProj;
        const double focalPx = cs.focalPx;
        const std::vector<DatasetSnap> snaps = makeSnaps(m_ctx->data(), m_ctx->transforms());
        const auto sources = m_sources;
        const bool hasRgb = m_hasRgb, hasInt = m_hasIntensity;
        int mode = static_cast<int>(render::ColorMode::Height);
        if (m_mode == static_cast<int>(render::ColorMode::Rgb) && hasRgb)                    mode = m_mode;
        else if (m_mode == static_cast<int>(render::ColorMode::Intensity) && hasInt)         mode = m_mode;
        else if (m_mode == static_cast<int>(render::ColorMode::Station))                     mode = m_mode;
        const auto colors = m_ctx->stations().colors();
        // Punktzahl wie im Hauptfenster (Einstellung "Punktzahl der 3D-Auswahl": 0 = gleich), sonst die gewaehlte Zahl
        const double ovMpts = m_ctx->settings().doubleValue(QStringLiteral("view/overviewBudgetMpts"));
        const bool sameAsMain = ovMpts <= 0.0;
        const size_t kBudget = static_cast<size_t>(
            std::max(0.1, sameAsMain ? m_ctx->settings().doubleValue(QStringLiteral("view/lodBudgetMpts")) : ovMpts) * 1e6);
        const double minSpacing = sameAsMain ? m_ctx->settings().doubleValue(QStringLiteral("view/lodMinSpacingPx")) : 4.0;
        QPointer<ViewerModule> self(this);
        m_pool.start([=]() mutable {
            auto chunk = std::make_shared<core::PointCloudChunk>();
            try {
                Scene s = buildScene(snaps, kBudget);                // Teil im Speicher, ohne Begrenzung
                *chunk = std::move(s.chunk);
                if (!sources.empty()) {
                    std::vector<core::OctreeSource> osrc;
                    for (const auto& src : sources) {
                        core::OctreeSource o;
                        o.file = src.file.get();
                        o.toClip = multiply(viewProj, src.toScene);
                        o.toScene = src.toScene;
                        osrc.push_back(o);
                    }
                    core::SelectionParams params;
                    params.focalPx = focalPx;
                    params.minSpacingPx = minSpacing;
                    params.pointBudget = kBudget;
                    params.alreadyUsed = chunk->pointCount();
                    const auto selected = core::selectNodes(osrc, params);
                    for (const auto& sel : selected) {
                        const LodSource& src = sources[sel.source];
                        const auto nodeChunk = src.file->readNode(sel.node);
                        if (!nodeChunk)
                            continue;
                        const auto& m = src.toScene;
                        const size_t n = nodeChunk->pointCount();
                        for (size_t i = 0; i < n; ++i) {
                            const double x = nodeChunk->xyz[3 * i], y = nodeChunk->xyz[3 * i + 1], z = nodeChunk->xyz[3 * i + 2];
                            chunk->xyz.push_back(static_cast<float>(m[0] * x + m[1] * y + m[2] * z + m[3]));
                            chunk->xyz.push_back(static_cast<float>(m[4] * x + m[5] * y + m[6] * z + m[7]));
                            chunk->xyz.push_back(static_cast<float>(m[8] * x + m[9] * y + m[10] * z + m[11]));
                        }
                        if (nodeChunk->stationIdx.size() == n) chunk->stationIdx.insert(chunk->stationIdx.end(), nodeChunk->stationIdx.begin(), nodeChunk->stationIdx.end());
                        else                                   chunk->stationIdx.insert(chunk->stationIdx.end(), n, 0u);
                        if (hasRgb) {
                            if (nodeChunk->rgb.size() == 3 * n) chunk->rgb.insert(chunk->rgb.end(), nodeChunk->rgb.begin(), nodeChunk->rgb.end());
                            else                                chunk->rgb.insert(chunk->rgb.end(), 3 * n, 200);
                        }
                        if (hasInt) {
                            if (nodeChunk->intensity.size() == n) chunk->intensity.insert(chunk->intensity.end(), nodeChunk->intensity.begin(), nodeChunk->intensity.end());
                            else                                  chunk->intensity.insert(chunk->intensity.end(), n, 0.f);
                        }
                    }
                }
            } catch (...) {
                chunk->xyz.clear();
                chunk->stationIdx.clear();
                chunk->rgb.clear();
                chunk->intensity.clear();
            }
            if (!self)
                return;
            QMetaObject::invokeMethod(self.data(), [self, win, chunk, colors, mode] {
                if (!self || self->m_shutdown || !win)
                    return;
                const size_t n = chunk->pointCount();
                win->setPreview(std::move(*chunk), colors, mode);
                win->setMessage(QStringLiteral("Vorschau: %1 Punkte").arg(n));
            }, Qt::QueuedConnection);
        });
    });
}

void ViewerModule::setGridPreview(const std::vector<core::ClipRegion>& tiles)
{
    if (!m_view || m_shutdown || !m_haveRef)
        return;
    if (tiles.empty()) {
        m_view->setBoxOutlines({});
        if (m_gridPreview) {
            m_gridPreview = false;
            onClipChanged();
        }
        return;
    }
    std::vector<std::array<double, 7>> boxes;
    boxes.reserve(tiles.size());
    for (const core::ClipRegion& t : tiles) {
        const auto b = worldToScene(t.box);
        boxes.push_back({b[0], b[1], b[2], b[3], b[4], b[5], t.yaw});
    }
    const bool wasOn = m_gridPreview;
    m_gridPreview = true;
    m_view->showClipBoxWidget(false, worldToScene(m_ctx->views().clipBox()), 0.0);
    m_view->setClipBox(false, std::array<double, 6>{0, 1, 0, 1, 0, 1}, 0.0, /*render=*/false);
    {
        const QColor gc(m_ctx->settings().stringValue(QStringLiteral("view/viewBoxColor")));
        const std::array<unsigned char, 3> cc = gc.isValid() ? std::array<unsigned char, 3>{static_cast<unsigned char>(gc.red()), static_cast<unsigned char>(gc.green()), static_cast<unsigned char>(gc.blue())}
                                                             : std::array<unsigned char, 3>{255, 140, 0};
        m_view->setBoxOutlines(boxes, std::vector<std::array<unsigned char, 3>>(boxes.size(), cc),
                               static_cast<float>(std::max(1.0, m_ctx->settings().doubleValue(QStringLiteral("view/viewBoxLineWidth")))));
    }
    if (!wasOn)
        scheduleRefresh({});                    // ganze Punktwolke statt nur des Quaders
}

void ViewerModule::onClipChanged()
{
    if (!m_view || m_shutdown)
        return;
    core::PerfScope perf("onClipChanged");
    if (m_gridPreview)
        return;                                 // Vorschau zeigt die ganze Wolke
    const core::ViewManager& vm = m_ctx->views();
    const std::vector<core::ClipRegion> regions = vm.regions();
    const bool single = regions.size() == 1;
    if (m_haveRef) {
        const auto box = worldToScene(vm.clipBox());
        if (single) {
            m_view->setClipBox(true, box, vm.clipYaw());      // ein Quader: Begrenzung auf der Grafikkarte
            if (vm.editing() && !m_selfClip)
                m_view->showClipBoxWidget(true, box, vm.clipYaw());   // Quader im Viewer auf die neue Lage setzen
            else if (!vm.editing())
                m_view->showClipBoxWidget(false, box, vm.clipYaw());
        } else {
            // Gesamt oder mehrere Ansichten: die Szene selbst wird auf die Vereinigung der Quader eingeschraenkt
            m_view->setClipBox(false, box, 0.0);
            m_view->showClipBoxWidget(false, box, 0.0);
        }
    }
    // Beim Bearbeiten eines Quaders genuegt die Begrenzung auf der Grafikkarte, solange die vorhandene Szene den neuen
    // Quader ganz enthaelt. Die teure Neuwahl der Punkte folgt erst, wenn die Bearbeitung beendet ist.
    if (vm.editing() && single) {
        bool covered = m_builtRegions.empty();
        if (m_builtRegions.size() == 1) {
            const auto& c = vm.clipBox();
            const auto& bb = m_builtRegions.front();
            covered = vm.clipYaw() == bb.yaw && c[0] >= bb.box[0] && c[1] <= bb.box[1] && c[2] >= bb.box[2] &&
                      c[3] <= bb.box[3] && c[4] >= bb.box[4] && c[5] <= bb.box[5];
        }
        if (covered) {
            m_clipDirty = true;
            return;
        }
    }
    m_clipDirty = false;
    scheduleRefresh({});
}

void ViewerModule::onEditingChanged()
{
    if (!m_view || m_shutdown || !m_haveRef)
        return;
    const core::ViewManager& vm = m_ctx->views();
    const bool show = vm.editing() && vm.regions().size() == 1;
    m_view->showClipBoxWidget(show, worldToScene(vm.clipBox()), vm.clipYaw());
    m_memMeasured = false;
    applyPointSize();                           // pausiert bzw. setzt die dynamische Punktgroesse fort
    if (!vm.editing() && m_clipDirty) {
        m_clipDirty = false;
        scheduleRefresh({});                      // jetzt Punktbudget auf den Quader verteilen
    }
}

namespace {
// Standpunktpositionen im Szenenkoordinatensystem (Welt minus ref) fuer den Farbmodus "Reflektivitaet". Wie beim Panorama liegt der
// Scanner im Ursprung des (transformierten) Scans; ohne Transformation gilt die Position aus der Datei. NaN = unbekannt.
std::vector<std::array<double, 3>> stationPositionsScene(core::ApplicationContext& ctx, const base::Vec3d& ref)
{
    const double nan = std::numeric_limits<double>::quiet_NaN();
    std::vector<std::array<double, 3>> out;
    for (const auto& st : ctx.stations().stations()) {
        std::array<double, 3> p{nan, nan, nan};
        bool have = false;
        base::Vec3d c = st.position;
        if (st.hasPosition)
            have = true;
        for (const QString& scanId : st.scanIds) {
            if (ctx.transforms().has(scanId)) {
                c = transformPoint(ctx.transforms().get(scanId), 0, 0, 0);
                have = true;
            }
        }
        if (have)
            p = {c[0] - ref[0], c[1] - ref[1], c[2] - ref[2]};
        out.push_back(p);
    }
    return out;
}

// Farben und Standpunkte fuer den Farbmodus "Normalen" (Richtung zum Standpunkt, Farbe je Hauptseite)
core::NormalColorOptions makeNormalOptions(core::ApplicationContext& ctx, const base::Vec3d& ref)
{
    core::NormalColorOptions o;
    for (int k = 0; k < 6; ++k) {
        const QColor c(ctx.settings().stringValue(QStringLiteral("view/normalColor%1").arg(k)));
        if (c.isValid())
            o.colors[static_cast<size_t>(k)] = {static_cast<uint8_t>(c.red()), static_cast<uint8_t>(c.green()), static_cast<uint8_t>(c.blue())};
    }
    for (const auto& p : stationPositionsScene(ctx, ref))
        o.stationPos.push_back({static_cast<float>(p[0]), static_cast<float>(p[1]), static_cast<float>(p[2])});
    return o;
}
}  // namespace

// Hinweis unten in der Ansicht. Er sperrt nichts: die Ansicht bleibt bedienbar (die alte Szene bleibt stehen, bis die neue da ist).
void ViewerModule::setBusy(bool on, const QString& text)
{
    if (!m_view)
        return;
    if (on) {
        if (!m_busyLabel) {
            m_busyLabel = new QLabel(m_view);
            m_busyLabel->setAlignment(Qt::AlignCenter);
            m_busyLabel->setAttribute(Qt::WA_TransparentForMouseEvents);
            m_busyLabel->setStyleSheet(QStringLiteral(
                "background: rgba(25, 25, 25, 190); color: white; font-size: 11pt; padding: 8px 16px; border-radius: 6px;"));
        }
        m_busyLabel->setText(text.isEmpty() ? QStringLiteral("Ansicht wird aufgebaut …") : text);
        m_busyLabel->adjustSize();
        m_busyLabel->move((m_view->width() - m_busyLabel->width()) / 2, m_view->height() - m_busyLabel->height() - 24);
        m_busyLabel->show();
        m_busyLabel->raise();
    } else if (m_busyLabel) {
        m_busyLabel->hide();
    }
}

void ViewerModule::updateBuildLabel()
{
    const int pct = std::clamp(m_buildPct.load(), 0, 100);
    setBusy(true, m_previewShown ? QStringLiteral("Grobe Vorschau steht – volle Ansicht wird aufgebaut … %1 %").arg(pct)
                                 : QStringLiteral("Ansicht wird aufgebaut … %1 %").arg(pct));
}

void ViewerModule::refresh(const QString& newDatasetId)
{
    if (!m_ctx || !m_view || m_shutdown)
        return;
    core::PerfScope perfRefresh("refresh (GUI-Teil, ohne Hintergrund)");
    if (const auto* ds = m_ctx->data().dataset(newDatasetId)) {
        m_mode = static_cast<int>(modeFor(*ds));
        // Gemerkter Farbmodus (Einstellung), soweit die Daten ihn tragen
        const int saved = m_ctx->settings().intValue(QStringLiteral("view/startColorMode")) - 1;
        bool hasRgb = ds->octree && ds->octree->hasRgb(), hasInt = ds->octree && ds->octree->hasIntensity();
        for (const auto& c : ds->chunks) {
            hasRgb = hasRgb || !c->rgb.empty();
            hasInt = hasInt || !c->intensity.empty();
        }
        using CM = render::ColorMode;
        if (saved == static_cast<int>(CM::Rgb) && hasRgb)                                   m_mode = saved;
        else if ((saved == static_cast<int>(CM::Intensity) || saved == static_cast<int>(CM::Reflectance)) && hasInt) m_mode = saved;
        else if (saved == static_cast<int>(CM::Height) || saved == static_cast<int>(CM::Normal)
                 || saved == static_cast<int>(CM::Station))                                 m_mode = saved;
    }

    ++m_generation;                  // laufende Auswahl gehoert zu einer alten Szene
    // Obergrenze der angezeigten Punkte (Einstellung): Der Teil im Speicher wird darueber gleichmaessig ausgeduennt,
    // Octrees laden nur so viele Knoten, wie noch in das Budget passen.
    const size_t maxPoints = static_cast<size_t>(
        std::max(0.1, m_ctx->settings().doubleValue(QStringLiteral("view/lodBudgetMpts"))) * 1e6);
    const core::ViewManager& vm = m_ctx->views();
    const std::vector<core::ClipRegion> regionsWorld = m_gridPreview ? std::vector<core::ClipRegion>{} : vm.regions();
    const bool clipOn = !regionsWorld.empty();
    const quint64 seq = ++m_refreshSeq;
    const bool wantNormals = m_mode == static_cast<int>(render::ColorMode::Normal);
    const bool wantClass = classesNeeded();
    std::vector<DatasetSnap> snaps = makeSnaps(m_ctx->data(), m_ctx->transforms());
    std::shared_ptr<const core::NormalColorOptions> normalOpt;       // nur im Farbmodus "Normalen"
    {
        base::Vec3d refNow = base::Vec3d::Zero();
        findRef(snaps, refNow);                                   // dasselbe Bezugssystem wie die neue Szene
        m_view->setStationPositions(stationPositionsScene(*m_ctx, refNow));
        if (wantNormals)
            normalOpt = std::make_shared<const core::NormalColorOptions>(makeNormalOptions(*m_ctx, refNow));
    }
    size_t memPoints = 0;
    for (const auto& d : snaps)
        if (d.visible)
            for (const auto& c : d.chunks)
                memPoints += c->pointCount();

    // Zweiter Teil: Szene in den Viewer uebernehmen (GUI-Thread)
    auto finish = [this, newDatasetId, clipOn, regionsWorld](Scene scene, std::shared_ptr<render::PreparedScene> prepared,
                                                             bool preview, bool afterPreview) {
        core::PerfScope perfFinish(preview ? "Szene uebernehmen (Vorschau)" : "Szene uebernehmen");
        if (preview) {
            m_previewShown = true;              // Vorschau steht; die volle Szene wird noch aufgebaut
        } else {
            setBusy(false);
            if (m_progressTimer)
                m_progressTimer->stop();
            m_previewShown = false;
        }
        const size_t total = scene.totalPoints;
        const size_t shown = scene.shownPoints;
        m_ref = scene.ref;
        updateSelectionVolumes(false);          // Auswahl gilt in Weltkoordinaten: zum neuen Bezugspunkt umrechnen
        updateSectionPlanes();                  // Schnittebenen immer zum neuen Bezugspunkt (m_ref) neu setzen, auch bei Vorschau ohne gueltige Grenzen
        m_clipOn = clipOn;
        m_clipRegionsScene.clear();
        for (const core::ClipRegion& r : regionsWorld)
            m_clipRegionsScene.push_back({worldToScene(r.box), r.yaw});
        m_builtRegions = regionsWorld;
        m_clipDirty = false;
        if (m_clipRegionsScene.size() == 1)
            m_view->setClipBox(true, m_clipRegionsScene.front().box, m_clipRegionsScene.front().yaw, /*render=*/false);
        else
            m_view->setClipBox(false, std::array<double, 6>{0, 1, 0, 1, 0, 1}, 0.0, /*render=*/false);
        m_totalPoints = total;
        m_haveRef = scene.totalPoints > 0 || m_ctx->data().datasets().size() > 0;
        scheduleSpheres();

        // Octree-Quellen der Datensaetze
        m_sources.clear();
        m_dataSpacing = -1;
        m_selNodes.reset();
        for (const auto& ds : m_ctx->data().datasets()) {
            if (!ds.visible || !ds.lodOctree() || ds.octree->pointCount() == 0)
                continue;
            const base::Matrix4d T = m_ctx->transforms().get(ds.datasetId);
            const auto& o = ds.octree->origin();
            const base::Vec3d t = transformPoint(T, o[0], o[1], o[2]) - scene.ref;
            LodSource src;
            src.file = ds.octree;
            for (int r = 0; r < 3; ++r) {
                for (int c = 0; c < 3; ++c)
                    src.toScene[static_cast<size_t>(r * 4 + c)] = T(r, c);
                src.toScene[static_cast<size_t>(r * 4 + 3)] = t[r];
            }
            src.toScene[15] = 1.0;
            m_sources.push_back(std::move(src));
        }
        m_hasRgb = scene.hasRgb;
        m_hasIntensity = scene.hasIntensity;
        m_haveLast = false;
        if (scene.bounds.valid) {
            m_sceneBounds = {scene.bounds.lo[0], scene.bounds.hi[0], scene.bounds.lo[1], scene.bounds.hi[1],
                             scene.bounds.lo[2], scene.bounds.hi[2]};
            if (!preview) {   // Diagnose bei grossen Koordinaten: Bezugspunkt und Ausdehnung der Szene ins Protokoll
                const double ex = m_sceneBounds[1] - m_sceneBounds[0], ey = m_sceneBounds[3] - m_sceneBounds[2], ez = m_sceneBounds[5] - m_sceneBounds[4];
                m_ctx->log(QStringLiteral("Szene: Bezugspunkt X %1  Y %2  Z %3; Ausdehnung %4 x %5 x %6 m; %7 Punkte gezeigt.")
                               .arg(scene.ref[0], 0, 'f', 3).arg(scene.ref[1], 0, 'f', 3).arg(scene.ref[2], 0, 'f', 3)
                               .arg(ex, 0, 'f', 1).arg(ey, 0, 'f', 1).arg(ez, 0, 'f', 1).arg(shown));
                if (std::max({ex, ey, ez}) > 1.0e5 || !std::isfinite(ex + ey + ez))
                    m_ctx->log(QStringLiteral("Warnung: Die Szene ist ungewöhnlich ausgedehnt (> 100 km). Vermutlich liegen einzelne Ausreißerpunkte (z. B. 0/0/0) weit weg; "
                                              "in der Grafik (32-Bit) wirken Punktwolke und Horizontfläche dann verzerrt."));
            }
            updateHorizon();
        }

        const bool fit = (!newDatasetId.isEmpty() || m_sceneWasEmpty) && !afterPreview;
        m_sceneWasEmpty = (total == 0);
        if (total == 0 && m_ctx->data().datasets().empty())
            showEmptyScene();                           // neues/leeres Projekt: Grundfläche wieder mittig

        if (m_sources.empty()) {
            // Nichts auf der Platte: alles liegt im Speicher.
            m_memChunk.reset();
            m_memMeasured = false;
            m_memXyz.reset();
            ++m_memSceneGen;
            m_view->clearColorRanges();
            const auto colors = m_ctx->stations().colors();
            // Im Hintergrund vorbereitete Szene uebernehmen; hat sich der Farbmodus inzwischen geaendert, langsam neu aufbauen.
            if (prepared && prepared->params.mode == static_cast<render::ColorMode>(m_mode)
                && prepared->params.stationColors.size() == colors.size()) {
                m_view->setPrepared(std::move(*prepared), /*resetCamera=*/fit, /*adoptParams=*/true);
            } else {
                core::PointCloudChunk chunk = prepared ? std::move(prepared->chunk) : std::move(scene.chunk);
                m_view->setScene(std::move(chunk), colors, static_cast<render::ColorMode>(m_mode), /*resetCamera=*/fit);
            }
            // Sicherung: Passen die berechneten Szenengrenzen nicht zu den gezeigten Punkten (Horizontflaeche und Koordinatenkreuz
            // stuenden dann irgendwo im Leeren), gelten die Grenzen der gezeigten Punkte.
            {
                std::array<double, 6> pb{};
                if (m_view->pointBounds(pb)) {
                    const double ex = std::max({pb[1] - pb[0], pb[3] - pb[2], 1.0});
                    const double cx = 0.5 * (pb[0] + pb[1]) - 0.5 * (m_sceneBounds[0] + m_sceneBounds[1]);
                    const double cy = 0.5 * (pb[2] + pb[3]) - 0.5 * (m_sceneBounds[2] + m_sceneBounds[3]);
                    const double cz = 0.5 * (pb[4] + pb[5]) - 0.5 * (m_sceneBounds[4] + m_sceneBounds[5]);
                    if (std::max({std::abs(cx), std::abs(cy), std::abs(cz)}) > ex) {
                        m_ctx->log(QStringLiteral("Hinweis: Die Szenengrenzen lagen neben den gezeigten Punkten; Grenzen aus den Punkten übernommen."));
                        m_sceneBounds = pb;
                        updateHorizon();
                    }
                }
            }
            reportPoints(shown, total, -1);
            m_loadingProject = false;
            if (preview)
                updateBuildLabel();
            return;
        }

        // Feste Farbbereiche, damit sich Hoehen- und Intensitaetsfarben beim Navigieren nicht verschieben.
        const float zMin = scene.bounds.valid ? static_cast<float>(scene.bounds.lo[2]) : 0.f;
        const float zMax = scene.bounds.valid ? static_cast<float>(scene.bounds.hi[2]) : 1.f;
        const bool haveI = scene.iMax >= scene.iMin;
        m_view->setColorRanges(zMin, zMax, haveI ? scene.iMin : 0.f, haveI ? scene.iMax : 1.f);

        m_memChunk = std::make_shared<const core::PointCloudChunk>(std::move(scene.chunk));
        if (fit && scene.bounds.valid) {
            m_view->fitCamera({scene.bounds.lo[0], scene.bounds.hi[0], scene.bounds.lo[1], scene.bounds.hi[1],
                               scene.bounds.lo[2], scene.bounds.hi[2]});
        }
        requestLod(true);
        if (m_loadingProject) {
            // Octree-Projekt: gesperrt lassen, bis die ersten Knoten angezeigt sind (Sicherung: nach 20 s freigeben).
            setBusy(true, QStringLiteral("Punkte werden geladen …"));
            QTimer::singleShot(20000, this, [this] {
                if (m_loadingProject) {
                    m_loadingProject = false;
                    setBusy(false);
                }
            });
        }
    };

    if (memPoints < 3'000'000) {
        core::PerfScope perfB("Szene aufbauen (GUI, klein)", std::to_string(memPoints) + " Punkte");
        finish(buildScene(snaps, maxPoints, regionsWorld, normalOpt.get(), nullptr, nullptr, 0, wantClass), nullptr, false, false);
        return;
    }
    // Grosse Szene im Speicher: Auswahl der Punkte und Aufbereitung der Grafikdaten im Hintergrund, die Ansicht bleibt
    // bedienbar und zeigt bis dahin die alte Szene. Liegt alles im Speicher, kommt zuerst eine grobe Vorschau (etwa
    // 1 Mio. Punkte, in Sekundenbruchteilen), danach die volle Szene. Ueberholte Auftraege werden verworfen.
    bool memoryOnly = true;
    for (const auto& d : snaps)
        if (d.visible && d.octree)
            memoryOnly = false;
    render::BuildParams bp = m_view->buildParams();
    bp.mode = static_cast<render::ColorMode>(m_mode);
    bp.stationColors = m_ctx->stations().colors();
    bp.fixedRanges = false;                      // die Speicher-Szene hat keine festen Farbbereiche
    constexpr size_t kPreviewPoints = 1'200'000;
    const bool twoStages = memoryOnly && maxPoints >= 3 * kPreviewPoints;

    m_buildPct = 0;
    m_previewShown = false;
    updateBuildLabel();
    if (m_progressTimer)
        m_progressTimer->start();
    QPointer<ViewerModule> self(this);
    std::atomic<quint64>* seqPtr = &m_refreshSeq;
    std::atomic<int>* pctPtr = &m_buildPct;
    auto runStage = [=, this](size_t points, bool preview, bool afterPreview) {
        m_buildPool.start([=]() {
            if (seqPtr->load() != seq)
                return;
            pctPtr->store(0);
            std::shared_ptr<Scene> sc;
            {
                core::PerfScope pb("Szene aufbauen (Hintergrund)", std::to_string(points) + " Punkte angefragt, " + std::to_string(snaps.size()) + " Datensaetze");
                sc = std::make_shared<Scene>(buildScene(snaps, points, regionsWorld, normalOpt.get(), pctPtr, seqPtr, seq, wantClass));
                pb.add(std::to_string(sc->shownPoints) + " gezeigt von " + std::to_string(sc->totalPoints));
            }
            if (seqPtr->load() != seq || !self)
                return;
            std::shared_ptr<render::PreparedScene> prep;
            if (memoryOnly && sc->shownPoints > 0) {
                core::PerfScope pp("Grafikdaten vorbereiten (Hintergrund)", std::to_string(sc->shownPoints) + " Punkte");
                prep = std::make_shared<render::PreparedScene>(render::PointCloudView::prepare(std::move(sc->chunk), bp));
            }
            pctPtr->store(100);
            QMetaObject::invokeMethod(self.data(), [self, finish, sc, prep, seq, preview, afterPreview]() {
                if (!self || self->m_shutdown || seq != self->m_refreshSeq.load())
                    return;
                finish(std::move(*sc), prep, preview, afterPreview);
            }, Qt::QueuedConnection);
        });
    };
    if (twoStages)
        runStage(kPreviewPoints, /*preview=*/true, /*afterPreview=*/false);
    runStage(maxPoints, /*preview=*/false, /*afterPreview=*/twoStages);
}

void ViewerModule::requestLod(bool force)
{
    if (!m_view || m_sources.empty() || m_shutdown)
        return;
    if (!force && m_haveLast) {
        // Nur neu auswaehlen, wenn sich die Ansicht wirklich geaendert hat. VTK aendert beim Zeichnen den
        // Clipping-Bereich der Kamera; das meldet die Kamera auch als Aenderung und darf keine Schleife ausloesen.
        const render::CameraState cs = m_view->cameraState();
        if (cs.pose == m_lastPose && cs.widthPx == m_lastW && cs.heightPx == m_lastH)
            return;
    }
    if (m_busy) {
        m_dirty = true;
        return;
    }
    startLodJob();
}

void ViewerModule::startLodJob()
{
    const render::CameraState cs = m_view->cameraState();
    m_lastPose = cs.pose; m_lastW = cs.widthPx; m_lastH = cs.heightPx; m_haveLast = true;
    m_busy = true;
    m_dirty = false;

    const auto& s = m_ctx->settings();
    core::SelectionParams params;
    params.focalPx = cs.focalPx;
    params.minSpacingPx = s.doubleValue(QStringLiteral("view/lodMinSpacingPx"));
    params.pointBudget = static_cast<size_t>(s.doubleValue(QStringLiteral("view/lodBudgetMpts")) * 1e6);
    params.alreadyUsed = m_memChunk ? m_memChunk->pointCount() : 0;
    params.clip = m_clipOn;
    params.clipRegions = m_clipRegionsScene;

    const int gen = m_generation.load();
    const auto sources = m_sources;
    const auto mem = m_memChunk;
    const bool hasRgb = m_hasRgb, hasInt = m_hasIntensity;
    const bool wantNormals = m_mode == static_cast<int>(render::ColorMode::Normal);
    const bool wantClass = classesNeeded();
    const bool pausedMeasure = s.boolValue(QStringLiteral("view/pointSizePauseEdit")) && m_ctx->views().editing();
    const bool measure = !pausedMeasure && s.intValue(QStringLiteral("view/pointSizeMethod")) == 0;   // sonst nur Knotenschaetzung
    const Mat16 viewProj = cs.viewProj;
    const int widthPx = cs.widthPx, heightPx = cs.heightPx;
    m_view->setStationPositions(stationPositionsScene(*m_ctx, m_ref));
    const std::shared_ptr<const core::NormalColorOptions> normalOpt =
        wantNormals ? std::make_shared<const core::NormalColorOptions>(makeNormalOptions(*m_ctx, m_ref)) : nullptr;
    const render::BuildParams buildParams = [&] {            // Farben/Bereiche der Szene fuer die Vorbereitung im Hintergrund
        render::BuildParams bp = m_view->buildParams();
        bp.stationColors = m_ctx->stations().colors();
        bp.mode = static_cast<render::ColorMode>(m_mode);
        return bp;
    }();
    std::atomic<int>* genPtr = &m_generation;
    QPointer<ViewerModule> self(this);

    m_pool.start([=]() mutable {
        auto result = std::make_shared<core::PointCloudChunk>();
        size_t nodeCount = 0;
        double spacingPx = 0;
        QElapsedTimer tm;                                  // Zeiten fuer die Statuszeile (Fehlersuche bei Rucklern)
        tm.start();
        qint64 tSelect = 0, tRead = 0, tAll = 0;
        std::shared_ptr<render::PreparedScene> prepared;
        std::shared_ptr<const std::vector<core::SelectedNode>> selShared;
        try {
            std::vector<core::OctreeSource> osrc;
            osrc.reserve(sources.size());
            for (const auto& src : sources) {
                core::OctreeSource o;
                o.file = src.file.get();
                o.toClip = multiply(viewProj, src.toScene);
                o.toScene = src.toScene;
                osrc.push_back(o);
            }
            const auto selected = core::selectNodes(osrc, params);
            nodeCount = selected.size();
            selShared = std::make_shared<const std::vector<core::SelectedNode>>(selected);
            spacingPx = core::estimateSpacingPx(osrc, selected, params.focalPx);
            tSelect = tm.elapsed();

            if (mem) {
                *result = *mem;                       // Teil im Speicher zuerst
                result->normalRgb.clear();            // wird fuer die gesamte Auswahl neu berechnet
                if (!wantClass)
                    result->classId.clear();
            }
            if (mem)
                result->origin = mem->origin;
            size_t expect = mem ? mem->pointCount() : 0;
            for (const auto& sel : selected)
                expect += sources[sel.source].file->nodes()[sel.node].pointCount;
            result->xyz.reserve(expect * 3);
            result->stationIdx.reserve(expect);
            if (wantClass) result->classId.reserve(expect);
            if (hasRgb) result->rgb.reserve(expect * 3);
            if (hasInt) result->intensity.reserve(expect);
            // Fehlende Spalten des Speicherteils auffuellen, damit alle Spalten gleich lang bleiben.
            if (mem) {
                if (hasRgb && result->rgb.size() != result->xyz.size()) result->rgb.assign(result->xyz.size(), 200);
                if (hasInt && result->intensity.size() != result->pointCount()) result->intensity.assign(result->pointCount(), 0.f);
                if (result->stationIdx.size() != result->pointCount()) result->stationIdx.assign(result->pointCount(), 0u);
                if (wantClass && result->classId.size() != result->pointCount()) result->classId.assign(result->pointCount(), 0);
            }

            for (const auto& sel : selected) {
                if (genPtr->load() != gen)
                    break;                            // Szene hat sich geaendert: Ergebnis wird sowieso verworfen
                const LodSource& src = sources[sel.source];
                const auto chunk = src.file->readNode(sel.node);
                if (!chunk)
                    continue;
                const auto& m = src.toScene;
                const size_t n = chunk->pointCount();
                for (size_t i = 0; i < n; ++i) {
                    const double x = chunk->xyz[3 * i], y = chunk->xyz[3 * i + 1], z = chunk->xyz[3 * i + 2];
                    result->xyz.push_back(static_cast<float>(m[0] * x + m[1] * y + m[2] * z + m[3]));
                    result->xyz.push_back(static_cast<float>(m[4] * x + m[5] * y + m[6] * z + m[7]));
                    result->xyz.push_back(static_cast<float>(m[8] * x + m[9] * y + m[10] * z + m[11]));
                }
                if (chunk->stationIdx.size() == n) result->stationIdx.insert(result->stationIdx.end(), chunk->stationIdx.begin(), chunk->stationIdx.end());
                else                               result->stationIdx.insert(result->stationIdx.end(), n, 0u);
                if (wantClass) {
                    const std::vector<uint8_t> cl = src.file->readClasses(sel.node);
                    if (cl.size() == n) result->classId.insert(result->classId.end(), cl.begin(), cl.end());
                    else                result->classId.insert(result->classId.end(), n, static_cast<uint8_t>(0));
                }
                if (hasRgb) {
                    if (chunk->rgb.size() == 3 * n) result->rgb.insert(result->rgb.end(), chunk->rgb.begin(), chunk->rgb.end());
                    else                            result->rgb.insert(result->rgb.end(), 3 * n, 200);
                }
                if (hasInt) {
                    if (chunk->intensity.size() == n) result->intensity.insert(result->intensity.end(), chunk->intensity.begin(), chunk->intensity.end());
                    else                              result->intensity.insert(result->intensity.end(), n, 0.f);
                }
            }
            tRead = tm.elapsed() - tSelect;
            if (wantNormals && genPtr->load() == gen)
                core::estimateNormalColors(result->xyz, result->stationIdx, *normalOpt, result->normalRgb);
            if (measure && genPtr->load() == gen) {
                const double dens = screenSpacingPx(result->xyz, viewProj, widthPx, heightPx);
                if (dens > 0)
                    spacingPx = dens;                 // gemessene Dichte bevorzugen, Knotenschaetzung als Rueckfall
            }
            if (genPtr->load() == gen)                 // VTK-Daten im Hintergrund aufbauen, das Fenster uebernimmt nur noch
                prepared = std::make_shared<render::PreparedScene>(render::PointCloudView::prepare(std::move(*result), buildParams));
            tAll = tm.elapsed();
        } catch (...) {
            result.reset();
            prepared.reset();
        }

        if (!self)
            return;
        QMetaObject::invokeMethod(self.data(), [self, result, prepared, selShared, gen, nodeCount, spacingPx, tSelect, tRead, tAll]() {
            if (!self || self->m_shutdown)
                return;
            self->m_busy = false;
            // Wurde die Kamera waehrend der Auswahl bewegt, ist das Ergebnis veraltet: nicht anzeigen (ein Neuaufbau
            // der Szene mitten in der Bewegung ruckelt), sondern nach der Bewegung neu auswaehlen.
            bool stale = false;
            if (self->m_view) {
                const render::CameraState now = self->m_view->cameraState();
                stale = now.pose != self->m_lastPose || now.widthPx != self->m_lastW || now.heightPx != self->m_lastH;
            }
            if (prepared && !stale && gen == self->m_generation.load() && self->m_view) {
                const size_t shown = prepared->chunk.pointCount();
                self->m_spacingPx = spacingPx;
                self->m_selNodes = selShared;
                self->m_memMeasured = false;            // neue Punkte: Abstand der gezeigten Punkte neu messen
                self->m_memXyz.reset();
                ++self->m_memSceneGen;
                QElapsedTimer build;
                build.start();
                self->m_view->setPrepared(std::move(*prepared), /*resetCamera=*/false);
                self->m_timing = QStringLiteral("Hintergrund %1 ms (Auswahl %2, Lesen %3), Aufbau im Fenster %4 ms")
                                     .arg(tAll).arg(tSelect).arg(tRead).arg(build.elapsed());
                if (core::PerfLog::enabled()) {
                    core::PerfLog::event("LOD Auswahl (Hintergrund)", static_cast<double>(tSelect), std::to_string(nodeCount) + " Knoten");
                    core::PerfLog::event("LOD Knoten lesen+umrechnen (Hintergrund)", static_cast<double>(tRead), std::to_string(shown) + " Punkte");
                    core::PerfLog::event("LOD gesamt Hintergrund", static_cast<double>(tAll), "");
                    core::PerfLog::event("LOD Aufbau im Fenster (GUI)", static_cast<double>(build.elapsed()), std::to_string(shown) + " Punkte");
                }
                self->reportPoints(shown, self->m_totalPoints, static_cast<qlonglong>(nodeCount));
            }
            if (self->m_loadingProject && gen == self->m_generation.load()) {
                self->m_loadingProject = false;         // erste Knoten sind da: Ansicht freigeben
                self->setBusy(false);
            }
            if (gen != self->m_generation.load()) {
                self->m_dirty = false;
                self->requestLod(true);                 // Szene hat sich geaendert
            } else if (stale || self->m_dirty) {
                self->m_dirty = false;
                self->m_throttle.start();               // nach der Bewegung neu auswaehlen
            }
        }, Qt::QueuedConnection);
    });
}

void ViewerModule::registerCommands(core::CommandRegistry& reg)
{
    struct Entry { const char* id; const char* title; render::ColorMode mode; };
    const Entry entries[] = {
        {"view.color.rgb",       "Original-RGB",      render::ColorMode::Rgb},
        {"view.color.intensity", "Intensität",        render::ColorMode::Intensity},
        {"view.color.height",    "Höhenfarben",       render::ColorMode::Height},
        {"view.color.station",   "Scannerstandpunkt", render::ColorMode::Station},
        {"view.color.normal",    "Normalen",          render::ColorMode::Normal},
        {"view.color.reflectance", "Reflektivität (entfernungskorrigiert)", render::ColorMode::Reflectance},
        {"view.color.class",     "Farbe nach Klasse", render::ColorMode::Class},
    };
    int order = 30;
    for (const Entry& e : entries) {
        core::CommandDescriptor cmd;
        cmd.order = order++;
        cmd.id = QString::fromLatin1(e.id);
        cmd.title = QString::fromUtf8(e.title);
        cmd.ribbonTab = QStringLiteral("view");
        cmd.ribbonGroup = QStringLiteral("Farbmodus");
        cmd.menuPath = QStringLiteral("Ansicht/Farbmodus/") + cmd.title;
        if (e.mode == render::ColorMode::Class) {
            cmd.tooltip = QStringLiteral("Färbt die Punkte nach ihrer Klasse: Boden, Bauten, Vegetation, Überirdisch. Setzt eine Klassifizierung voraus (Punkte > Klassifizieren).");
            cmd.aliases = {QStringLiteral("klassen")};
        }
        cmd.aiCallable = true;
        const render::ColorMode mode = e.mode;
        cmd.isChecked = [this, mode](const core::ApplicationContext&) { return m_mode == static_cast<int>(mode); };   // Auswahl: Haken am gewaehlten Farbmodus
        cmd.execute = [this, mode](core::ApplicationContext& c) {
            m_mode = static_cast<int>(mode);
            c.settings().setValue(QStringLiteral("view/startColorMode"), static_cast<int>(mode) + 1);   // fuer den naechsten Start merken
            if (m_view) {
                m_view->setColorMode(mode);
                // Normalenfarben werden mit der Szene berechnet (Hintergrund-Thread): Szene neu auswaehlen
                if (mode == render::ColorMode::Normal && m_view->chunk().normalRgb.size() != m_view->chunk().xyz.size())
                    scheduleRefresh({});
                // Klassen werden mit der Szene geladen: fehlen sie noch, die Szene neu aufbauen
                if (mode == render::ColorMode::Class && m_view->chunk().classId.size() != m_view->chunk().pointCount())
                    scheduleRefresh({});
            }
        };
        reg.registerCommand(std::move(cmd));
    }


    {
        core::CommandDescriptor cmd;
        cmd.order = 41;
        cmd.id = QStringLiteral("target.detect");
        cmd.title = QStringLiteral("Ziele erkennen");
        cmd.tooltip = QStringLiteral("Sucht Zielmarken (Papiertargets) nach der Vorlage in den gewählten Standpunkten (ohne Auswahl: in allen), im Reflektivitätsbild der Scanpunkte und im Kamerabild");
        cmd.ribbonTab = QStringLiteral("register");
        cmd.ribbonGroup = QStringLiteral("Ziele");
        cmd.menuPath = QStringLiteral("Registrieren/Ziele erkennen");
        cmd.aiCallable = true;
        cmd.aliases = {QStringLiteral("zielerkennung")};
        cmd.params = {{QStringLiteral("template"), core::CommandParam::Type::Text,
                       QStringLiteral("Vorlage: ID (T0001) oder Name; leer = erste Vorlage"), false}};
        cmd.isEnabled = [](const core::ApplicationContext& ctx) { return !ctx.data().datasets().empty(); };
        cmd.execute = [this](core::ApplicationContext& ctx) {
            TargetDetectOptions o;
            o.stationIds = ctx.selection().stationList();
            if (askTargetOptions(o))
                detectTargets(o);
        };
        cmd.executeArgs = [this](core::ApplicationContext& ctx, const core::CommandArgs& a) -> QString {
            const QString t = a.value(QStringLiteral("template")).toString().trimmed();
            QString id;
            if (!t.isEmpty()) {
                for (const auto& x : ctx.targets().templates())
                    if (x.id.compare(t, Qt::CaseInsensitive) == 0 || x.name.compare(t, Qt::CaseInsensitive) == 0)
                        id = x.id;
                if (id.isEmpty())
                    return QStringLiteral("Vorlage „%1“ gibt es nicht.").arg(t);
            }
            TargetDetectOptions o;
            o.templateId = id;
            o.stationIds = ctx.selection().stationList();
            o.showResult = false;
            detectTargets(o);                  // ohne Auswahlfenster (Befehlszeile, KI): alle gewaehlten Standpunkte, beide Wege
            return {};
        };
        reg.registerCommand(std::move(cmd));
    }

    {
        core::CommandDescriptor cmd;
        cmd.order = 43;
        cmd.id = QStringLiteral("pano.precompute");
        cmd.title = QStringLiteral("Intensitätsbilder berechnen");
        cmd.tooltip = QStringLiteral("Berechnet die Intensitäts- und Entfernungsbilder der gewählten Standpunkte (ohne Auswahl: aller) im Voraus, damit „Ziele erkennen“ schneller läuft. Mit der Option „im Projekt speichern“ (Optionen > Zielerkennung) bleiben sie im Projekt.");
        cmd.ribbonTab = QStringLiteral("register");
        cmd.ribbonGroup = QStringLiteral("Ziele");
        cmd.menuPath = QStringLiteral("Registrieren/Intensitätsbilder berechnen");
        cmd.aliases = {QStringLiteral("intensitaetsbilder")};
        cmd.isEnabled = [](const core::ApplicationContext& ctx) { return !ctx.data().datasets().empty(); };
        cmd.execute = [this](core::ApplicationContext&) { precomputeStores(); };
        reg.registerCommand(std::move(cmd));
    }
    {
        core::CommandDescriptor cmd;
        cmd.order = 42;
        cmd.id = QStringLiteral("target.list");
        cmd.title = QStringLiteral("Zielpunkte bearbeiten …");
        cmd.tooltip = QStringLiteral("Tabelle aller Zielpunkte mit Scan, Punktnummer (direkt editierbar) und Bildausschnitten in RGB und Intensität; Klick auf den Scan wählt ihn, Klick auf ein Bild öffnet die 360°-Ansicht");
        cmd.ribbonTab = QStringLiteral("register");
        cmd.ribbonGroup = QStringLiteral("Ziele");
        cmd.menuPath = QStringLiteral("Registrieren/Zielpunkte bearbeiten …");
        cmd.aliases = {QStringLiteral("zielliste"), QStringLiteral("zielpunktliste")};
        cmd.isEnabled = [](const core::ApplicationContext& ctx) { return !ctx.targets().targets().empty(); };
        cmd.execute = [this](core::ApplicationContext&) { showTargetList(); };
        reg.registerCommand(std::move(cmd));
    }

    {
        const QString tab = QStringLiteral("sections");
        const QString group = QStringLiteral("Schnitt");
        {
            core::CommandDescriptor cmd;
            cmd.order = 10;
            cmd.id = QStringLiteral("section.add");
            cmd.title = QStringLiteral("Horizontalen Schnitt anlegen …");
            cmd.tooltip = QStringLiteral("Legt einen waagerechten Schnitt an (Höhe und Schnittbreite werden abgefragt). Die Ebene erscheint in der 3D-Ansicht, am Pfeil lässt sie sich verschieben; Doppelklick auf die Fläche öffnet das Schnittfenster.");
            cmd.ribbonTab = tab; cmd.ribbonGroup = group;
            cmd.menuPath = QStringLiteral("Schnitte/Horizontalen Schnitt anlegen …");
            cmd.aliases = {QStringLiteral("schnitt"), QStringLiteral("schnitt anlegen")};
            cmd.isEnabled = [](const core::ApplicationContext& ctx) { return !ctx.data().datasets().empty(); };
            cmd.execute = [this](core::ApplicationContext&) { addSectionDialog(); };
            reg.registerCommand(std::move(cmd));
        }
        {
            core::CommandDescriptor cmd;
            cmd.order = 11;
            cmd.id = QStringLiteral("section.addvertical");
            cmd.title = QStringLiteral("Vertikalen Schnitt anlegen …");
            cmd.tooltip = QStringLiteral("Legt einen senkrechten Schnitt (Längs- oder Querschnitt) an. Die Ebene lässt sich in der 3D-Ansicht verschieben, um die Z-Achse drehen (grüne Kugel, rastet bei 0/90/180/270° ein) und in Länge und Höhe ziehen (orange Kugeln). Im Schnittfenster: Winkel eingeben oder an der X- bzw. Y-Achse ausrichten.");
            cmd.ribbonTab = tab; cmd.ribbonGroup = group;
            cmd.menuPath = QStringLiteral("Schnitte/Vertikalen Schnitt anlegen …");
            cmd.aliases = {QStringLiteral("vschnitt"), QStringLiteral("laengsschnitt")};
            cmd.isEnabled = [](const core::ApplicationContext& ctx) { return !ctx.data().datasets().empty(); };
            cmd.execute = [this](core::ApplicationContext&) { addVerticalSectionDialog(); };
            reg.registerCommand(std::move(cmd));
        }
        {
            core::CommandDescriptor cmd;
            cmd.order = 36;
            cmd.id = QStringLiteral("section.align");
            cmd.title = QStringLiteral("Senkrechten Schnitt ausrichten …");
            cmd.tooltip = QStringLiteral("Dreht einen senkrechten Schnitt parallel zur X-Achse (0°) oder zur Y-Achse (90°). Der Mittelpunkt bleibt. Mit Parameter: section.align id=C0001 achse=x|y");
            cmd.ribbonTab = tab; cmd.ribbonGroup = group;
            cmd.menuPath = QStringLiteral("Schnitte/Senkrechten Schnitt ausrichten …");
            cmd.aliases = {QStringLiteral("ausrichten")};
            cmd.params = {{QStringLiteral("id"), core::CommandParam::Type::Text, QStringLiteral("Schnitt-Id, z. B. C0001 (ohne Angabe: Auswahl)"), false},
                          {QStringLiteral("achse"), core::CommandParam::Type::Text, QStringLiteral("x oder y"), true}};
            cmd.isEnabled = [](const core::ApplicationContext& ctx) {
                for (const core::Section& s : ctx.sections().sections())
                    if (s.kind == 1)
                        return true;
                return false;
            };
            cmd.execute = [this](core::ApplicationContext&) {
                QString id;
                std::vector<const core::Section*> vs;
                for (const core::Section& s : m_ctx->sections().sections())
                    if (s.kind == 1)
                        vs.push_back(&s);
                if (vs.empty())
                    return;
                if (vs.size() == 1) {
                    id = vs.front()->id;
                } else {
                    QStringList names;
                    for (const core::Section* s : vs)
                        names << QStringLiteral("%1 (%2°)").arg(s->name).arg(std::fmod(s->azimuth, 360.0), 0, 'f', 1);
                    bool ok = false;
                    const QString pick = QInputDialog::getItem(m_ctx->windowHost()->dialogParent(), QStringLiteral("Senkrechten Schnitt ausrichten"),
                                                               QStringLiteral("Schnitt:"), names, 0, false, &ok);
                    if (!ok)
                        return;
                    id = vs[static_cast<size_t>(names.indexOf(pick))]->id;
                }
                bool ok = false;
                const QString ax = QInputDialog::getItem(m_ctx->windowHost()->dialogParent(), QStringLiteral("Senkrechten Schnitt ausrichten"),
                                                         QStringLiteral("Schnittlinie parallel zur:"),
                                                         {QStringLiteral("X-Achse (0°)"), QStringLiteral("Y-Achse (90°)")}, 0, false, &ok);
                if (ok)
                    m_ctx->sections().alignToAxis(id, ax.startsWith(QLatin1Char('X')) ? 0 : 1, m_ctx->coordinateSystems().yawDeg());
            };
            cmd.executeArgs = [this](core::ApplicationContext& ctx, const core::CommandArgs& a) -> QString {
                QString id = a.value(QStringLiteral("id")).toString().trimmed();
                if (id.isEmpty())
                    for (const core::Section& s : ctx.sections().sections())
                        if (s.kind == 1) { id = s.id; break; }
                const core::Section* s = ctx.sections().find(id);
                if (!s || s->kind != 1)
                    return QStringLiteral("Senkrechten Schnitt nicht gefunden: %1").arg(id);
                const QString ax = a.value(QStringLiteral("achse")).toString().trimmed().toLower();
                if (ax != QLatin1String("x") && ax != QLatin1String("y"))
                    return QStringLiteral("Achse muss x oder y sein.");
                ctx.sections().alignToAxis(id, ax == QLatin1String("x") ? 0 : 1, ctx.coordinateSystems().yawDeg());
                return {};
            };
            reg.registerCommand(std::move(cmd));
        }
        {
            core::CommandDescriptor cmd;
            cmd.order = 20;
            cmd.id = QStringLiteral("section.open");
            cmd.title = QStringLiteral("Schnitt anzeigen …");
            cmd.tooltip = QStringLiteral("Öffnet das Fenster eines Schnitts (andockbar): Aufsicht auf die Punkte der Scheibe, Färbung nach Scan zur Prüfung der Registrierung.");
            cmd.ribbonTab = tab; cmd.ribbonGroup = group;
            cmd.menuPath = QStringLiteral("Schnitte/Schnitt anzeigen …");
            cmd.isEnabled = [](const core::ApplicationContext& ctx) { return !ctx.sections().sections().empty(); };
            cmd.execute = [this](core::ApplicationContext&) { const QString id = chooseSection(QStringLiteral("Schnitt anzeigen")); if (!id.isEmpty()) showSection(id); };
            reg.registerCommand(std::move(cmd));
        }
        {
            core::CommandDescriptor cmd;
            cmd.order = 35;
            cmd.id = QStringLiteral("section.fit");
            cmd.title = QStringLiteral("Schnitt an Ansicht anpassen …");
            cmd.tooltip = QStringLiteral("Setzt die horizontale Ausdehnung eines Schnitts auf die Ausdehnung der gerade angezeigten Punkte (z. B. nach dem Zuschneiden der Ansicht mit einem Quader). Die Ausdehnung lässt sich auch in der 3D-Ansicht an den Rändern der Schnittebene ziehen.");
            cmd.ribbonTab = tab; cmd.ribbonGroup = group;
            cmd.menuPath = QStringLiteral("Schnitte/Schnitt an Ansicht anpassen …");
            cmd.isEnabled = [](const core::ApplicationContext& ctx) { return !ctx.sections().sections().empty(); };
            cmd.execute = [this](core::ApplicationContext&) {
                const QString id = chooseSection(QStringLiteral("Schnitt an Ansicht anpassen"));
                if (!id.isEmpty())
                    fitSectionToView(id);
            };
            reg.registerCommand(std::move(cmd));
        }
        {
            core::CommandDescriptor cmd;
            cmd.order = 36;
            cmd.id = QStringLiteral("section.flip");
            cmd.title = QStringLiteral("Blickrichtung des Schnitts umkehren …");
            cmd.tooltip = QStringLiteral("Kehrt die Blickrichtung eines Schnitts um (waagerecht: von unten statt von oben; senkrecht: von der anderen Seite). "
                                         "Bestimmt die Normalenfarbe des Schnitts in der 3D-Ansicht (Optionen > Darstellung > Schnitte) und „von hinten“ im Schnittfenster.");
            cmd.ribbonTab = tab; cmd.ribbonGroup = group;
            cmd.menuPath = QStringLiteral("Schnitte/Blickrichtung des Schnitts umkehren …");
            cmd.params = {{QStringLiteral("id"), core::CommandParam::Type::Text, QStringLiteral("Schnitt-Id (z. B. C0001); leer = Auswahl"), false}};
            cmd.isEnabled = [](const core::ApplicationContext& ctx) { return !ctx.sections().sections().empty(); };
            cmd.execute = [this](core::ApplicationContext& ctx) {
                const QString id = chooseSection(QStringLiteral("Blickrichtung umkehren"));
                if (const core::Section* s = id.isEmpty() ? nullptr : ctx.sections().find(id))
                    ctx.sections().setFlipped(id, !s->flipped);
            };
            cmd.executeArgs = [](core::ApplicationContext& ctx, const core::CommandArgs& a) {
                const QString id = a.value(QStringLiteral("id")).toString();
                const core::Section* s = ctx.sections().find(id);
                if (!s)
                    return QStringLiteral("Schnitt nicht gefunden.");
                ctx.sections().setFlipped(id, !s->flipped);
                return QString();
            };
            reg.registerCommand(std::move(cmd));
        }
        {
            core::CommandDescriptor cmd;
            cmd.order = 30;
            cmd.id = QStringLiteral("section.width");
            cmd.title = QStringLiteral("Schnittbreite ändern …");
            cmd.tooltip = QStringLiteral("Ändert die Breite (Dicke der Scheibe) eines Schnitts. Auch im Schnittfenster und unter „Schnitte verwalten“ einstellbar.");
            cmd.ribbonTab = tab; cmd.ribbonGroup = group;
            cmd.menuPath = QStringLiteral("Schnitte/Schnittbreite ändern …");
            cmd.isEnabled = [](const core::ApplicationContext& ctx) { return !ctx.sections().sections().empty(); };
            cmd.execute = [this](core::ApplicationContext&) {
                const QString id = chooseSection(QStringLiteral("Schnittbreite ändern"));
                const core::Section* s = id.isEmpty() ? nullptr : m_ctx->sections().find(id);
                if (!s)
                    return;
                bool ok = false;
                const double w = QInputDialog::getDouble(m_ctx->windowHost()->dialogParent(), QStringLiteral("Schnittbreite ändern"),
                                                         QStringLiteral("Schnittbreite [m]:"), s->width, 0.001, 1000.0, 3, &ok, Qt::WindowFlags(), 0.05);
                if (ok)
                    m_ctx->sections().setWidth(id, w);
            };
            reg.registerCommand(std::move(cmd));
        }
        {
            core::CommandDescriptor cmd;
            cmd.order = 40;
            cmd.id = QStringLiteral("section.manage");
            cmd.title = QStringLiteral("Schnitte verwalten …");
            cmd.tooltip = QStringLiteral("Liste aller Schnitte: Name, Höhe und Breite ändern, Ebene in der 3D-Ansicht ein- und ausblenden, Fenster öffnen, löschen.");
            cmd.ribbonTab = tab; cmd.ribbonGroup = group;
            cmd.menuPath = QStringLiteral("Schnitte/Schnitte verwalten …");
            cmd.execute = [this](core::ApplicationContext&) { manageSectionsDialog(); };
            reg.registerCommand(std::move(cmd));
        }
    }

    // Standardansichten (Tasten stehen unter Optionen > Darstellung > Tastenkürzel)
    int viewOrder = 50;
    for (const AxisView& a : kAxisViews) {
        core::CommandDescriptor cmd;
        cmd.order = viewOrder++;
        cmd.id = QString::fromLatin1(a.id);
        cmd.title = QString::fromUtf8(a.title);
        cmd.ribbonTab = QStringLiteral("view");
        cmd.ribbonGroup = QStringLiteral("Ansichten");
        cmd.menuPath = QStringLiteral("Ansicht/Standardansichten/") + cmd.title;
        cmd.aiCallable = true;
        const double x = a.x, y = a.y, z = a.z;
        cmd.execute = [this, x, y, z](core::ApplicationContext&) { setViewAxis(x, y, z); };
        reg.registerCommand(std::move(cmd));
    }

    {
        core::CommandDescriptor cmd;
        cmd.order = 59;
        cmd.id = QStringLiteral("view.turntable");
        cmd.title = QStringLiteral("Drehen nur um Z-Achse");
        cmd.tooltip = QStringLiteral("Beim Drehen bleibt die Platte waagerecht: Drehung nur um die Z-Achse und um die waagerechte Achse parallel zum Bildschirm");
        cmd.ribbonTab = QStringLiteral("view");
        cmd.ribbonGroup = QStringLiteral("Ansichten");
        cmd.menuPath = QStringLiteral("Ansicht/Drehen nur um Z-Achse");
        cmd.aliases = {QStringLiteral("drehteller"), QStringLiteral("turntable"), QStringLiteral("horizontal drehen")};
        cmd.aiCallable = true;
        cmd.params = {{QStringLiteral("mode"), core::CommandParam::Type::Text, QStringLiteral("ein, aus oder umschalten (Standard)"), false}};
        cmd.isChecked = [](const core::ApplicationContext& ctx) { return ctx.settings().boolValue(QStringLiteral("view/turntable")); };
        auto setTT = [](core::ApplicationContext& ctx, const QString& mode) -> QString {
            const QString key = QStringLiteral("view/turntable");
            const QString t = mode.trimmed().toLower();
            bool on = !ctx.settings().boolValue(key);
            if (t == QLatin1String("ein") || t == QLatin1String("an") || t == QLatin1String("on"))
                on = true;
            else if (t == QLatin1String("aus") || t == QLatin1String("off"))
                on = false;
            else if (!t.isEmpty() && t != QLatin1String("umschalten") && t != QLatin1String("toggle"))
                return QStringLiteral("„%1“ unbekannt (ein, aus, umschalten).").arg(mode);
            ctx.settings().setValue(key, on);
            ctx.log(on ? QStringLiteral("Drehen nur um die Z-Achse und die waagerechte Bildschirmachse (Platte bleibt waagerecht).")
                       : QStringLiteral("Freies Drehen."));
            return {};
        };
        cmd.execute = [setTT](core::ApplicationContext& ctx) { setTT(ctx, {}); };
        cmd.executeArgs = [setTT](core::ApplicationContext& ctx, const core::CommandArgs& a) { return setTT(ctx, a.value(QStringLiteral("mode")).toString()); };
        reg.registerCommand(std::move(cmd));
    }

    {
        // Notfall-Funktion: baut die Anzeige aus den Daten komplett neu auf (verwaschene oder lückenhafte Ansicht)
        auto rebuildAll = [this](core::ApplicationContext& ctx, const QString& mode) -> QString {
            const QString t = mode.trimmed().toLower();
            const bool keepFilters = t == QLatin1String("filter") || t == QLatin1String("mit filter") || t == QLatin1String("nein");
            if (!t.isEmpty() && !keepFilters && t != QLatin1String("alle") && t != QLatin1String("ja") && t != QLatin1String("alles"))
                return QStringLiteral("„%1“ unbekannt (alle oder filter).").arg(mode);
            if (!keepFilters) {
                // alle Punkte: Filter ausschalten (die Schalter in den Menues folgen den Einstellungen)
                ctx.settings().setValue(QStringLiteral("view/hideNoNormal"), false);
                ctx.settings().setValue(QStringLiteral("view/hideHorizontal"), false);
            }
            ctx.log(keepFilters ? QStringLiteral("Ansicht wird neu aufgebaut (Filter bleiben wie eingestellt).")
                                : QStringLiteral("Ansicht wird mit allen Punkten neu aufgebaut (Filter für horizontale Flächen und Punkte ohne Normale aus)."));
            updateHorizon();                         // Filter-Einstellungen in die Ansicht uebernehmen
            scheduleRefresh({});                     // Szene und Auswahl der Punkte aus den Daten neu berechnen
            return {};
        };
        core::CommandDescriptor cmd;
        cmd.order = 58;
        cmd.id = QStringLiteral("view.rebuild");
        cmd.title = QStringLiteral("Ansicht neu aufbauen");
        cmd.tooltip = QStringLiteral("Baut die Anzeige mit allen Punkten neu auf: schaltet die Filter für horizontale Flächen und Punkte ohne Normale aus "
                                     "und berechnet die Auswahl der Punkte neu. Hilft, wenn die Ansicht verwaschen oder lückenhaft aussieht.");
        cmd.ribbonTab = QStringLiteral("view");
        cmd.ribbonGroup = QStringLiteral("Ansichten");
        cmd.menuPath = QStringLiteral("Ansicht/Ansicht neu aufbauen");
        cmd.shortcut = QStringLiteral("F5");
        cmd.aliases = {QStringLiteral("neuaufbauen"), QStringLiteral("regen"), QStringLiteral("ansicht neu")};
        cmd.aiCallable = true;
        cmd.params = {{QStringLiteral("mode"), core::CommandParam::Type::Text,
                       QStringLiteral("alle (Standard: Filter ausschalten, alle Punkte) oder filter (Filter bleiben eingestellt)"), false}};
        cmd.execute = [rebuildAll](core::ApplicationContext& ctx) { rebuildAll(ctx, {}); };
        cmd.executeArgs = [rebuildAll](core::ApplicationContext& ctx, const core::CommandArgs& a) {
            return rebuildAll(ctx, a.value(QStringLiteral("mode")).toString());
        };
        reg.registerCommand(std::move(cmd));
    }

    {
        auto setHideNN = [](core::ApplicationContext& ctx, const QString& mode) -> QString {
            const QString key = QStringLiteral("view/hideNoNormal");
            const QString t = mode.trimmed().toLower();
            bool on = !ctx.settings().boolValue(key);
            if (t == QLatin1String("ein") || t == QLatin1String("an") || t == QLatin1String("on"))
                on = true;
            else if (t == QLatin1String("aus") || t == QLatin1String("off"))
                on = false;
            else if (!t.isEmpty() && t != QLatin1String("umschalten") && t != QLatin1String("toggle"))
                return QStringLiteral("„%1“ unbekannt (ein, aus, umschalten).").arg(mode);
            ctx.settings().setValue(key, on);
            ctx.log(on ? QStringLiteral("Punkte ohne Normale ausgeblendet.") : QStringLiteral("Punkte ohne Normale werden wieder angezeigt."));
            return {};
        };
        core::CommandDescriptor cmd;
        cmd.order = 57;
        cmd.id = QStringLiteral("view.hideNoNormal");
        cmd.title = QStringLiteral("Punkte ohne Normale ausblenden");
        cmd.tooltip = QStringLiteral("Blendet Punkte aus, für die sich keine Flächennormale berechnen lässt (vereinzelte Punkte, Rauschen), oder wieder ein");
        cmd.ribbonTab = QStringLiteral("view");
        cmd.ribbonGroup = QStringLiteral("Ansichten");
        cmd.menuPath = QStringLiteral("Ansicht/Punkte ohne Normale ausblenden");
        cmd.aliases = {QStringLiteral("ohnenormale"), QStringLiteral("streupunkte ausblenden")};
        cmd.aiCallable = true;
        cmd.params = {{QStringLiteral("mode"), core::CommandParam::Type::Text,
                       QStringLiteral("ein, aus oder umschalten (Standard)"), false}};
        cmd.isChecked = [](const core::ApplicationContext& ctx) { return ctx.settings().boolValue(QStringLiteral("view/hideNoNormal")); };
        cmd.execute = [setHideNN](core::ApplicationContext& ctx) { setHideNN(ctx, {}); };
        cmd.executeArgs = [setHideNN](core::ApplicationContext& ctx, const core::CommandArgs& a) {
            return setHideNN(ctx, a.value(QStringLiteral("mode")).toString());
        };
        reg.registerCommand(std::move(cmd));
    }

    {
        auto setHide = [](core::ApplicationContext& ctx, const QString& mode, double angle) -> QString {
            const QString key = QStringLiteral("view/hideHorizontal");
            const QString t = mode.trimmed().toLower();
            bool on = !ctx.settings().boolValue(key);                       // umschalten
            if (t == QLatin1String("ein") || t == QLatin1String("an") || t == QLatin1String("on"))
                on = true;
            else if (t == QLatin1String("aus") || t == QLatin1String("off"))
                on = false;
            else if (!t.isEmpty() && t != QLatin1String("umschalten") && t != QLatin1String("toggle"))
                return QStringLiteral("„%1“ unbekannt (ein, aus, umschalten).").arg(mode);
            if (angle > 0)
                ctx.settings().setValue(QStringLiteral("view/hideHorizontalAngle"), std::clamp(angle, 1.0, 60.0));
            ctx.settings().setValue(key, on);
            ctx.log(on ? QStringLiteral("Horizontale Flächen ausgeblendet.") : QStringLiteral("Horizontale Flächen werden wieder angezeigt."));
            return {};
        };
        {   // Klassen ein- und ausblenden (Reiter Punkte, Gruppe Anzeige)
            struct Cls { const char* id; const char* key; const char* title; const char* alias; int order; };
            const Cls cls[] = {{"points.show.ground", "view/showClassGround", "Boden anzeigen", "boden", 30},
                               {"points.show.building", "view/showClassBuilding", "Bauten anzeigen", "bauten", 31},
                               {"points.show.vegetation", "view/showClassVegetation", "Vegetation anzeigen", "vegetation", 32},
                               {"points.show.elevated", "view/showClassElevated", "Überirdisch anzeigen", "ueberirdisch", 33},
                               {"points.show.none", "view/showClassNone", "Nicht klassifiziert anzeigen", "unklassifiziert", 34}};
            for (const Cls& c : cls) {
                core::CommandDescriptor cd;
                cd.order = c.order;
                cd.id = QString::fromLatin1(c.id);
                cd.title = QString::fromUtf8(c.title);
                cd.tooltip = QStringLiteral("Blendet die Punkte dieser Klasse aus oder wieder ein. Wirkt, sobald die Punktwolke klassifiziert ist.");
                cd.ribbonTab = QStringLiteral("points");
                cd.ribbonGroup = QStringLiteral("Anzeige");
                cd.menuPath = QStringLiteral("Punkte/Anzeige/") + cd.title;
                cd.aliases = {QString::fromLatin1(c.alias)};
                cd.aiCallable = true;
                const QString key = QString::fromLatin1(c.key);
                cd.isChecked = [key](const core::ApplicationContext& ctx) { return ctx.settings().boolValue(key); };
                cd.execute = [key](core::ApplicationContext& ctx) { ctx.settings().setValue(key, !ctx.settings().boolValue(key)); };
                reg.registerCommand(std::move(cd));
            }
        }
        {   // Auswahl von Punkten (Reiter Punkte, Gruppe Auswahl)
            core::CommandDescriptor cd;
            cd.order = 1;
            cd.id = QStringLiteral("points.select.window");
            cd.title = QStringLiteral("Punkte per Fenster wählen");
            cd.tooltip = QStringLiteral("Zieht in der Ansicht ein Rechteck auf: alle Punkte dahinter (in der ganzen Tiefe) sind gewählt und orange. "
                                        "Umschalt hält die bisherige Auswahl und fügt hinzu. Noch einmal wählen beendet den Modus.");
            cd.ribbonTab = QStringLiteral("points");
            cd.ribbonGroup = QStringLiteral("Auswahl");
            cd.menuPath = QStringLiteral("Punkte/Auswahl/Fenster");
            cd.aliases = {QStringLiteral("fensterauswahl"), QStringLiteral("punktefenster")};
            cd.aiCallable = true;
            cd.isEnabled = [this](const core::ApplicationContext&) { return m_totalPoints > 0; };
            cd.isChecked = [this](const core::ApplicationContext&) { return m_pointWindowActive; };
            cd.execute = [this](core::ApplicationContext& ctx) {
                m_pointWindowActive = !m_pointWindowActive;
                if (m_pointWindowActive) {
                    ctx.selection().setMode(core::SelectionManager::Mode::None);   // meldet modeChanged -> setzt m_pointWindowActive zurueck
                    m_pointWindowActive = true;
                    m_view->setSelectionMode(3);
                    if (ctx.windowHost())
                        ctx.windowHost()->showStatusMessage(QStringLiteral("Rechteck aufziehen: gewählt wird alles dahinter. Umschalt = hinzufügen, Klick ins Leere = Auswahl aufheben."));
                } else {
                    m_view->setSelectionMode(static_cast<int>(ctx.selection().mode()));
                }
            };
            reg.registerCommand(std::move(cd));
        }
        {
            core::CommandDescriptor cd;
            cd.order = 2;
            cd.id = QStringLiteral("points.select.box");
            cd.title = QStringLiteral("Punkte per Quader wählen");
            cd.tooltip = QStringLiteral("Wählt alle Punkte im Begrenzungsquader. Ohne Quader wird zuerst einer gezeichnet: Seiten ziehen, Quader verschieben, "
                                        "dann den Befehl noch einmal wählen. Auch ein aktiver Ausschnitt gilt als Quader.");
            cd.ribbonTab = QStringLiteral("points");
            cd.ribbonGroup = QStringLiteral("Auswahl");
            cd.menuPath = QStringLiteral("Punkte/Auswahl/Quader");
            cd.aliases = {QStringLiteral("quaderauswahl"), QStringLiteral("boxauswahl")};
            cd.aiCallable = true;
            cd.isEnabled = [this](const core::ApplicationContext&) { return m_totalPoints > 0; };
            cd.execute = [this](core::ApplicationContext& ctx) {
                auto& vm = ctx.views();
                if (!vm.clipActive()) {
                    ctx.commands().execute(QStringLiteral("view.clip.edit"), ctx);   // Quader anlegen und zum Bearbeiten zeigen
                    if (ctx.windowHost())
                        ctx.windowHost()->showStatusMessage(QStringLiteral("Quader anpassen (Seiten ziehen, verschieben), dann „Punkte per Quader wählen“ noch einmal wählen."));
                    return;
                }
                std::vector<core::SelVolume> vols;
                for (const core::ClipRegion& r : vm.regions())
                    vols.push_back(core::volumeFromBox(r));
                if (vols.empty())
                    return;
                ctx.pointSelection().set(std::move(vols));
                ctx.commands().execute(QStringLiteral("view.clip.all"), ctx);       // ganze Wolke zeigen, die Auswahl ist orange
            };
            reg.registerCommand(std::move(cd));
        }
        {
            core::CommandDescriptor cd;
            cd.order = 3;
            cd.id = QStringLiteral("points.select.clear");
            cd.title = QStringLiteral("Auswahl aufheben");
            cd.tooltip = QStringLiteral("Hebt die Punktauswahl auf.");
            cd.ribbonTab = QStringLiteral("points");
            cd.ribbonGroup = QStringLiteral("Auswahl");
            cd.menuPath = QStringLiteral("Punkte/Auswahl/Aufheben");
            cd.aliases = {QStringLiteral("auswahlaufheben")};
            cd.aiCallable = true;
            cd.isEnabled = [](const core::ApplicationContext& ctx) { return !ctx.pointSelection().empty(); };
            cd.execute = [](core::ApplicationContext& ctx) { ctx.pointSelection().clear(); };
            reg.registerCommand(std::move(cd));
        }
        core::CommandDescriptor cmd;
        cmd.order = 57;
        cmd.id = QStringLiteral("view.hideHorizontal");
        cmd.title = QStringLiteral("Horizontale Flächen ausblenden");
        cmd.tooltip = QStringLiteral("Blendet Punkte auf waagerechten Flächen (Boden, Decken, Tischplatten) aus oder wieder ein");
        cmd.ribbonTab = QStringLiteral("view");
        cmd.ribbonGroup = QStringLiteral("Ansichten");
        cmd.menuPath = QStringLiteral("Ansicht/Horizontale Flächen ausblenden");
        cmd.aliases = {QStringLiteral("horizontal"), QStringLiteral("boden ausblenden")};
        cmd.aiCallable = true;
        cmd.params = {{QStringLiteral("mode"), core::CommandParam::Type::Text,
                       QStringLiteral("ein, aus oder umschalten (Standard)"), false},
                      {QStringLiteral("angle"), core::CommandParam::Type::Number,
                       QStringLiteral("Neigungstoleranz in Grad (1 bis 60); ohne Angabe bleibt die Einstellung"), false}};
        cmd.isChecked = [](const core::ApplicationContext& ctx) { return ctx.settings().boolValue(QStringLiteral("view/hideHorizontal")); };
        cmd.execute = [setHide](core::ApplicationContext& ctx) { setHide(ctx, {}, 0); };
        cmd.executeArgs = [setHide](core::ApplicationContext& ctx, const core::CommandArgs& a) {
            return setHide(ctx, a.value(QStringLiteral("mode")).toString(), a.value(QStringLiteral("angle")).toDouble());
        };
        reg.registerCommand(std::move(cmd));
    }

    {
        core::CommandDescriptor cmd;
        cmd.order = 57;
        cmd.id = QStringLiteral("view.axes.toggle");
        cmd.title = QStringLiteral("Koordinatenkreuz ein/aus");
        cmd.tooltip = QStringLiteral("Blendet das Koordinatenkreuz des aktiven Koordinatensystems ein oder aus.");
        cmd.ribbonTab = QStringLiteral("view");
        cmd.ribbonGroup = QStringLiteral("Ansichten");
        cmd.menuPath = QStringLiteral("Ansicht/Koordinatenkreuz ein/aus");
        cmd.isChecked = [](const core::ApplicationContext& ctx) { return ctx.settings().boolValue(QStringLiteral("view/showAxes")); };
        cmd.aiCallable = true;
        cmd.execute = [](core::ApplicationContext& ctx) {
            auto& st = ctx.settings();
            st.setValue(QStringLiteral("view/showAxes"), !st.boolValue(QStringLiteral("view/showAxes")));
        };
        reg.registerCommand(std::move(cmd));
    }
    {   // Standpunktkugeln ein/aus (gleiche Einstellung wie Optionen > Darstellung > Standpunkte)
        core::CommandDescriptor cmd;
        cmd.order = 54;
        cmd.id = QStringLiteral("view.stations.toggle");
        cmd.title = QStringLiteral("Standpunkte ein/aus");
        cmd.tooltip = QStringLiteral("Blendet die Kugeln an den Scannerstandpunkten ein oder aus.");
        cmd.ribbonTab = QStringLiteral("view");
        cmd.ribbonGroup = QStringLiteral("Ansichten");
        cmd.menuPath = QStringLiteral("Ansicht/Standpunkte ein/aus");
        cmd.aliases = {QStringLiteral("standpunkte")};
        cmd.aiCallable = true;
        cmd.isChecked = [](const core::ApplicationContext& ctx) { return ctx.settings().boolValue(QStringLiteral("view/stationSpheres")); };
        cmd.execute = [](core::ApplicationContext& ctx) {
            auto& st = ctx.settings();
            st.setValue(QStringLiteral("view/stationSpheres"), !st.boolValue(QStringLiteral("view/stationSpheres")));
        };
        reg.registerCommand(std::move(cmd));
    }
    {
        for (const bool threeD : {false, true}) {
            core::CommandDescriptor cmd;
            cmd.order = threeD ? 60 : 59;
            cmd.id = threeD ? QStringLiteral("cs.pick3d") : QStringLiteral("cs.pick2d");
            cmd.title = threeD ? QStringLiteral("Koordinatensystem picken (3D) …") : QStringLiteral("Koordinatensystem picken (2D) …");
            cmd.tooltip = threeD
                ? QStringLiteral("Erzeugt ein geneigtes Koordinatensystem aus drei gepickten Punkten: Ursprung, Punkt auf der X-Achse, Punkt in der XY-Ebene (auf der Seite der +Y-Achse). Z steht senkrecht auf dieser Ebene. "
                                 "Schnitte und das Koordinatenkreuz nutzen bei geneigten Systemen nur die Drehung um Z. Mit Parametern: cs.pick3d x0= y0= z0= x1= y1= z1= x2= y2= z2= (Projektkoordinaten) name=")
                : QStringLiteral("Erzeugt ein Koordinatensystem aus zwei gepickten Punkten: Ursprung und Punkt auf der X-Achse (nur der Grundriss zählt, Z bleibt senkrecht). "
                                 "Mit Parametern: cs.pick2d x0= y0= z0= x1= y1= name= (Projektkoordinaten; z0 übernimmt die Höhe des Ursprungs)");
            cmd.ribbonTab = QStringLiteral("view");
            cmd.ribbonGroup = QStringLiteral("Ansichten");
            cmd.menuPath = threeD ? QStringLiteral("Ansicht/Koordinatensystem picken (3D) …") : QStringLiteral("Ansicht/Koordinatensystem picken (2D) …");
            cmd.aliases = threeD ? QStringList{QStringLiteral("ks3d")} : QStringList{QStringLiteral("ks2d")};
            cmd.isEnabled = [](const core::ApplicationContext& ctx) { return !ctx.data().datasets().empty(); };
            const QStringList axes = {QStringLiteral("x0"), QStringLiteral("y0"), QStringLiteral("z0"), QStringLiteral("x1"), QStringLiteral("y1"), QStringLiteral("z1"), QStringLiteral("x2"), QStringLiteral("y2"), QStringLiteral("z2")};
            cmd.params.push_back({QStringLiteral("name"), core::CommandParam::Type::Text, QStringLiteral("Name des neuen Systems (optional)"), false});
            for (int i = 0; i < (threeD ? 9 : 5); ++i)
                cmd.params.push_back({axes[i], core::CommandParam::Type::Number, QStringLiteral("Koordinate des gepickten Punkts in Projektkoordinaten (ohne Angabe: Picken in der Ansicht)"), false});
            cmd.execute = [this, threeD](core::ApplicationContext&) { startCoordinatePick(threeD); };
            cmd.executeArgs = [this, threeD, axes](core::ApplicationContext&, const core::CommandArgs& a) -> QString {
                if (!a.contains(QStringLiteral("x0"))) {
                    startCoordinatePick(threeD);
                    return {};
                }
                const int np = threeD ? 3 : 2;
                std::vector<std::array<double, 3>> pts;
                for (int i = 0; i < np; ++i) {
                    std::array<double, 3> p{0, 0, 0};
                    for (int k = 0; k < 3; ++k) {
                        const QString key = axes[i * 3 + k];
                        if (!a.contains(key)) {
                            if (!threeD && i == 1 && k == 2)
                                continue;          // 2D: z1 nicht noetig
                            return QStringLiteral("Parameter %1 fehlt.").arg(key);
                        }
                        p[static_cast<size_t>(k)] = a.value(key).toDouble();
                    }
                    pts.push_back(p);
                }
                QString text;
                const QString err = createCoordinateSystemFromPoints(pts, threeD, a.value(QStringLiteral("name")).toString(), a.contains(QStringLiteral("z0")), &text);
                if (!err.isEmpty())
                    return err;
                m_ctx->log(text);
                return {};
            };
            reg.registerCommand(std::move(cmd));
        }
    }
    {
        core::CommandDescriptor cmd;
        cmd.order = 58;
        cmd.id = QStringLiteral("cs.activate");
        cmd.title = QStringLiteral("Koordinatensystem aktivieren …");
        cmd.tooltip = QStringLiteral("Wählt das Koordinatensystem, in dem Anzeige, Schnitte und später der Export gelten. Mit Parameter: cs.activate ks=KS0001 (Id oder Name; „standard“ = Projektkoordinaten)");
        cmd.ribbonTab = QStringLiteral("view");
        cmd.ribbonGroup = QStringLiteral("Ansichten");
        cmd.menuPath = QStringLiteral("Ansicht/Koordinatensystem aktivieren …");
        cmd.aliases = {QStringLiteral("ksaktiv")};
        cmd.params = {{QStringLiteral("ks"), core::CommandParam::Type::Text, QStringLiteral("Id (KS0001) oder Name; leer = Auswahl"), false}};
        cmd.execute = [](core::ApplicationContext& ctx) {
            QStringList names;
            for (const core::CoordinateSystem& c : ctx.coordinateSystems().systems())
                names << c.name;
            bool ok = false;
            const QString pick = QInputDialog::getItem(ctx.windowHost() ? ctx.windowHost()->dialogParent() : nullptr, QStringLiteral("Koordinatensystem aktivieren"),
                                                       QStringLiteral("Koordinatensystem:"), names, std::max<int>(0, static_cast<int>(names.indexOf(ctx.coordinateSystems().active().name))), false, &ok);
            if (ok)
                for (const core::CoordinateSystem& c : ctx.coordinateSystems().systems())
                    if (c.name == pick)
                        ctx.coordinateSystems().setActive(c.id);
        };
        cmd.executeArgs = [](core::ApplicationContext& ctx, const core::CommandArgs& a) -> QString {
            const QString key = a.value(QStringLiteral("ks")).toString().trimmed();
            if (key.compare(QStringLiteral("standard"), Qt::CaseInsensitive) == 0) {
                ctx.coordinateSystems().setActive(core::CoordinateSystemManager::standardId());
                return {};
            }
            for (const core::CoordinateSystem& c : ctx.coordinateSystems().systems())
                if (c.id.compare(key, Qt::CaseInsensitive) == 0 || c.name.compare(key, Qt::CaseInsensitive) == 0) {
                    ctx.coordinateSystems().setActive(c.id);
                    return {};
                }
            return QStringLiteral("Koordinatensystem nicht gefunden: %1").arg(key);
        };
        reg.registerCommand(std::move(cmd));
    }

    {
        core::CommandDescriptor cmd;
        cmd.order = 56;
        cmd.id = QStringLiteral("view.horizon.toggle");
        cmd.title = QStringLiteral("Horizontfläche ein/aus");
        cmd.ribbonTab = QStringLiteral("view");
        cmd.ribbonGroup = QStringLiteral("Ansichten");
        cmd.menuPath = QStringLiteral("Ansicht/Horizontfläche ein/aus");
        cmd.isChecked = [](const core::ApplicationContext& ctx) { return ctx.settings().boolValue(QStringLiteral("view/showHorizon")); };
        cmd.aiCallable = true;
        cmd.execute = [](core::ApplicationContext& ctx) {
            auto& st = ctx.settings();
            st.setValue(QStringLiteral("view/showHorizon"), !st.boolValue(QStringLiteral("view/showHorizon")));
        };
        reg.registerCommand(std::move(cmd));
    }

    {
        auto setProjection = [](core::ApplicationContext& ctx, const QString& mode) -> QString {
            const QString key = QStringLiteral("view/projection");
            const QString t = mode.trimmed().toLower();
            int v = 1 - ctx.settings().intValue(key);          // umschalten
            if (t == QLatin1String("zentral") || t == QLatin1String("perspektive") || t == QLatin1String("perspective"))
                v = 0;
            else if (t == QLatin1String("parallel") || t == QLatin1String("ortho"))
                v = 1;
            else if (!t.isEmpty() && t != QLatin1String("umschalten") && t != QLatin1String("toggle"))
                return QStringLiteral("Projektion „%1“ unbekannt (zentral, parallel, umschalten).").arg(mode);
            ctx.settings().setValue(key, v);
            ctx.log(v == 1 ? QStringLiteral("Parallelperspektive.") : QStringLiteral("Zentralperspektive."));
            return {};
        };
        core::CommandDescriptor cmd;
        cmd.order = 58;
        cmd.id = QStringLiteral("view.projection");
        cmd.title = QStringLiteral("Zentral-/Parallelperspektive");
        cmd.tooltip = QStringLiteral("Schaltet zwischen Zentralperspektive und Parallelperspektive um");
        cmd.ribbonTab = QStringLiteral("view");
        cmd.ribbonGroup = QStringLiteral("Ansichten");
        cmd.menuPath = QStringLiteral("Ansicht/Zentral-/Parallelperspektive");
        cmd.aliases = {QStringLiteral("projektion"), QStringLiteral("projection")};
        cmd.aiCallable = true;
        cmd.params = {{QStringLiteral("mode"), core::CommandParam::Type::Text,
                       QStringLiteral("zentral, parallel oder umschalten (Standard)"), false}};
        cmd.isChecked = [](const core::ApplicationContext& ctx) { return ctx.settings().intValue(QStringLiteral("view/projection")) == 1; };   // Haken = Parallelperspektive
        cmd.execute = [setProjection](core::ApplicationContext& ctx) { setProjection(ctx, {}); };
        cmd.executeArgs = [setProjection](core::ApplicationContext& ctx, const core::CommandArgs& a) {
            return setProjection(ctx, a.value(QStringLiteral("mode")).toString());
        };
        reg.registerCommand(std::move(cmd));
    }

    // Begrenzung der Anzeige durch einen Quader; Ausschnitte stehen im Projektbrowser unter "Ausschnitte".
    {
        core::CommandDescriptor cmd;
        cmd.order = 57;
        cmd.id = QStringLiteral("view.clip.edit");
        cmd.title = QStringLiteral("Begrenzungsquader anzeigen/bearbeiten");
        cmd.tooltip = QStringLiteral("Zeichnet einen Quader im Viewer. Seitenflächen ziehen oder den Quader verschieben; "
                                     "angezeigt werden nur Punkte darin. Noch einmal gewählt, kehrt die Anzeige zur vorherigen Ansicht zurück "
                                     "(wenn kein Ausschnitt gespeichert wurde); beim Einschalten übernimmt der Quader die Ausmaße der gerade angezeigten Ansicht.");
        cmd.ribbonTab = QStringLiteral("view");
        cmd.ribbonGroup = QStringLiteral("Ansichten");
        cmd.menuPath = QStringLiteral("Ansicht/Begrenzungsquader");
        cmd.aiCallable = true;
        cmd.isChecked = [](const core::ApplicationContext& ctx) { return ctx.views().editing(); };
        cmd.isEnabled = [](const core::ApplicationContext& ctx) { return !ctx.data().datasets().empty(); };
        cmd.execute = [this](core::ApplicationContext& ctx) {
            auto& vm = ctx.views();
            if (vm.editing()) {
                if (!vm.endFreeBox())           // freier Quader: zurueck zur vorherigen Ansicht
                    vm.setEditing(false);       // gespeicherte Ansicht: nur die Bearbeitung beenden
                return;
            }
            if (!vm.clipActive() || vm.multi()) {
                // Anfangsquader: die Ausmasse der gerade angezeigten Ansicht. Mehrere eingeschaltete Ausschnitte: der Quader um
                // alle; Gesamt: die Ausdehnung der ganzen Szene.
                std::array<double, 6> b{};
                const auto regions = vm.regions();
                if (!regions.empty()) {
                    b = regionsBounds(regions);
                    vm.beginFreeBox(b);
                    return;
                }
                b = sceneToWorld(m_sceneBounds);
                vm.beginFreeBox(b);
                return;
            }
            vm.setEditing(true);
        };
        reg.registerCommand(std::move(cmd));
    }
    {
        core::CommandDescriptor cmd;
        cmd.order = 59;
        cmd.id = QStringLiteral("view.clip.grid");
        cmd.title = QStringLiteral("Ausschnitte als Raster erzeugen …");
        cmd.tooltip = QStringLiteral("Zeigt Größe und Position des Begrenzungsquaders (änderbar, auch im Viewer) und erzeugt daraus Ausschnitte "
                                     "gleicher Größe, angrenzend oder mit einer Überlappung, wie in einer Tabelle.");
        cmd.ribbonTab = QStringLiteral("view");
        cmd.ribbonGroup = QStringLiteral("Ansichten");
        cmd.menuPath = QStringLiteral("Ansicht/Ausschnitte als Raster erzeugen");
        cmd.aiCallable = false;
        cmd.isEnabled = [](const core::ApplicationContext& ctx) { return !ctx.data().datasets().empty(); };
        cmd.execute = [this](core::ApplicationContext& ctx) {
            if (m_gridDialog) {
                m_gridDialog->raise();
                m_gridDialog->activateWindow();
                return;
            }
            auto& vm = ctx.views();
            // Gebiet fuer "Automatisch bis zum Rand": der beim Start angezeigte Ausschnitt (bei Gesamt die ganze Szene). Laeuft schon
            // ein freier Quader, gilt, was vor ihm angezeigt wurde.
            std::vector<core::ClipRegion> shown;
            if (vm.freeBoxActive()) {
                for (const QString& id : vm.savedActiveIds())
                    if (const core::SavedView* v = vm.view(id))
                        shown.push_back({v->box, v->yaw});
            } else {
                shown = vm.regions();
            }
            std::array<double, 6> startExtent{};
            if (!shown.empty())
                startExtent = regionsBounds(shown);
            else if (!dataExtentWorld(ctx, startExtent))
                startExtent = m_haveRef ? sceneToWorld(m_sceneBounds) : m_sceneBounds;
            const bool startedBox = !vm.editing();
            if (startedBox)
                ctx.commands().execute(QStringLiteral("view.clip.edit"), ctx);      // Quader im Viewer zeigen
            auto extent = [startExtent]() { return startExtent; };
            auto showPrev = [this](const std::vector<core::ClipRegion>& t) { setGridPreview(t); };
            auto hidePrev = [this]() { setGridPreview({}); };
            auto* dlg = new pcviewer::ClipGridDialog(ctx, extent, showPrev, hidePrev,
                                                     ctx.windowHost() ? ctx.windowHost()->dialogParent() : nullptr);
            m_gridDialog = dlg;
            // Wird der Dialog geschlossen (auch mit Esc oder ohne Erzeugen), verschwindet auch der Quader, den er gestartet hat;
            // die Anzeige kehrt zur vorherigen Ansicht zurueck.
            connect(dlg, &QObject::destroyed, this, [this, startedBox] {
                if (m_shutdown || !m_ctx)
                    return;
                setGridPreview({});
                auto& v = m_ctx->views();
                if (startedBox && v.editing() && !v.endFreeBox())
                    v.setEditing(false);
            });
            dlg->show();
        };
        reg.registerCommand(std::move(cmd));
    }
    {
        core::CommandDescriptor cmd;
        cmd.order = 60;
        cmd.id = QStringLiteral("view.clip.overview");
        cmd.title = QStringLiteral("Ausschnitte in 3D wählen …");
        cmd.tooltip = QStringLiteral("Öffnet ein 3D-Fenster mit einer Vorschau der Punktwolke und allen Ausschnitten. Ausschnitte lassen sich anklicken "
                                     "(Umschalt: mehrere) oder über gewählte Punkte bestimmen und dann im Hauptfenster anzeigen.");
        cmd.ribbonTab = QStringLiteral("view");
        cmd.ribbonGroup = QStringLiteral("Ansichten");
        cmd.menuPath = QStringLiteral("Ansicht/Ausschnitte in 3D wählen");
        cmd.aiCallable = false;
        cmd.isEnabled = [](const core::ApplicationContext& ctx) { return !ctx.data().datasets().empty(); };
        cmd.isChecked = [this](const core::ApplicationContext&) { return m_overviewShell && m_overviewShell->isVisible(); };
        cmd.execute = [this](core::ApplicationContext&) {
            if (m_overviewShell && m_overviewShell->isVisible())
                m_overviewShell->close();                          // Schalter: zweiter Aufruf schließt das Fenster
            else
                openClipOverview();
        };
        reg.registerCommand(std::move(cmd));
    }
    {
        core::CommandDescriptor cmd;
        cmd.order = 58;
        cmd.id = QStringLiteral("view.clip.save");
        cmd.title = QStringLiteral("Ausschnitt aus Quader speichern");
        cmd.tooltip = QStringLiteral("Legt den aktuellen Begrenzungsquader als Ausschnitt unter \"Ausschnitte\" im Projektbrowser ab.");
        cmd.ribbonTab = QStringLiteral("view");
        cmd.ribbonGroup = QStringLiteral("Ansichten");
        cmd.menuPath = QStringLiteral("Ansicht/Ausschnitt aus Quader speichern");
        cmd.aiCallable = true;
        cmd.isEnabled = [](const core::ApplicationContext& ctx) { return ctx.views().editing() && ctx.views().clipActive() && !ctx.views().multi(); };
        cmd.execute = [](core::ApplicationContext& ctx) {
            auto& vm = ctx.views();
            const QString id = vm.addView(QString(), vm.clipBox(), vm.clipYaw());
            if (!id.isEmpty()) {
                vm.activate(id);
                vm.setEditing(false);           // Begrenzung danach ausblenden
            }
        };
        reg.registerCommand(std::move(cmd));
    }
    {
        core::CommandDescriptor cmd;
        cmd.order = 58;
        cmd.id = QStringLiteral("view.clip.update");
        cmd.title = QStringLiteral("Ausschnitt ändern");
        cmd.tooltip = QStringLiteral("Ersetzt den Quader des gerade gezeigten Ausschnitts durch den aktuellen Begrenzungsquader.");
        cmd.ribbonTab = QStringLiteral("view");
        cmd.ribbonGroup = QStringLiteral("Ansichten");
        cmd.menuPath = QStringLiteral("Ansicht/Ausschnitt ändern");
        cmd.aiCallable = true;
        cmd.isEnabled = [](const core::ApplicationContext& ctx) {
            const auto& vm = ctx.views();
            return vm.editing() && vm.clipActive() && !vm.multi() && !vm.freeBoxActive() && !vm.activeIds().empty();
        };
        cmd.execute = [](core::ApplicationContext& ctx) {
            auto& vm = ctx.views();
            if (vm.clipActive() && !vm.multi() && !vm.activeIds().empty())
                vm.updateBox(vm.activeIds().front(), vm.clipBox(), vm.clipYaw());
            vm.setEditing(false);               // Begrenzung danach ausblenden
        };
        reg.registerCommand(std::move(cmd));
    }
    {
        core::CommandDescriptor cmd;
        cmd.order = 58;
        cmd.id = QStringLiteral("view.clip.fromview");
        cmd.title = QStringLiteral("Ausschnitt aus Ansicht");
        cmd.tooltip = QStringLiteral("Legt aus dem, was gerade im Bild zu sehen ist, einen neuen Ausschnitt an (Quader um die sichtbaren Punkte).");
        cmd.ribbonTab = QStringLiteral("view");
        cmd.ribbonGroup = QStringLiteral("Ansichten");
        cmd.menuPath = QStringLiteral("Ansicht/Ausschnitt aus Ansicht");
        cmd.aiCallable = true;
        cmd.isEnabled = [](const core::ApplicationContext& ctx) { return !ctx.data().datasets().empty() && !ctx.views().editing(); };   // bei aktiver Begrenzung grau
        cmd.execute = [this](core::ApplicationContext& ctx) {
            std::array<double, 6> b{};
            // Ist genau ein (gedrehter) Ausschnitt zu sehen, wird der neue Quader in dessen Richtung bestimmt, damit er die sichtbaren
            // Punkte eng umschließt und nicht eine achsenparallele Hülle mit Punkten außerhalb des Bildes.
            const auto shownRegions = ctx.views().regions();
            const double yaw = shownRegions.size() == 1 ? shownRegions.front().yaw : 0.0;
            if (!m_view || !m_haveRef || !m_view->visiblePointBounds(b, yaw)) {
                if (ctx.windowHost())
                    ctx.windowHost()->showStatusMessage(QStringLiteral("Im Bild sind keine Punkte zu sehen."));
                return;
            }
            const auto w = sceneToWorld(b);
            auto& vm = ctx.views();
            if (vm.freeBoxActive())
                vm.endFreeBox();
            const QString id = vm.addView(QString(), w, yaw);
            if (id.isEmpty()) {
                if (ctx.windowHost())
                    ctx.windowHost()->showStatusMessage(QStringLiteral("Die sichtbaren Punkte ergeben keinen gültigen Quader."));
                return;
            }
            vm.activate(id);
        };
        reg.registerCommand(std::move(cmd));
    }
    {
        core::CommandDescriptor cmd;
        cmd.order = 60;
        cmd.id = QStringLiteral("view.zoom.world");
        cmd.title = QStringLiteral("Auf World zoomen");
        cmd.tooltip = QStringLiteral("Zoomt so, dass der aktuelle Ausschnitt (bei Gesamt die ganze Punktwolke) das Bild füllt.");
        cmd.ribbonTab = QStringLiteral("view");
        cmd.ribbonGroup = QStringLiteral("Ansichten");
        cmd.menuPath = QStringLiteral("Ansicht/Auf World zoomen");
        cmd.aiCallable = true;
        cmd.isEnabled = [](const core::ApplicationContext& ctx) { return !ctx.data().datasets().empty(); };
        cmd.execute = [this](core::ApplicationContext& ctx) {
            if (!m_view || !m_haveRef)
                return;
            const auto regions = ctx.views().regions();
            const auto world = regions.empty() ? sceneToWorld(m_sceneBounds) : regionsBounds(regions);   // Ausschnitt oder Gesamt
            m_view->fitCamera(worldToScene(world));
        };
        reg.registerCommand(std::move(cmd));
    }
    {
        core::CommandDescriptor cmd;
        cmd.order = 59;
        cmd.id = QStringLiteral("view.clip.all");
        cmd.title = QStringLiteral("Gesamte Punktwolke anzeigen");
        cmd.tooltip = QStringLiteral("Hebt die Begrenzung auf (Gesamt).");
        cmd.ribbonTab = QStringLiteral("view");
        cmd.ribbonGroup = QStringLiteral("Ansichten");
        cmd.menuPath = QStringLiteral("Ansicht/Gesamt");
        cmd.aiCallable = true;
        cmd.execute = [](core::ApplicationContext& ctx) { ctx.views().showAll(); };
        reg.registerCommand(std::move(cmd));
    }

    // Demodaten: drei ueberlappende Standpunkte, nuetzlich zum Pruefen der Farbmodi.
    core::CommandDescriptor demo;
    demo.id = QStringLiteral("file.sample.demo");
    demo.title = QStringLiteral("Demodaten laden");
    demo.menuPath = QStringLiteral("Datei/Demodaten laden");
    demo.ribbonTab = QStringLiteral("home");
    demo.ribbonGroup = QStringLiteral("Import");
    demo.order = 21;
    demo.execute = [](core::ApplicationContext& ctx) {
        auto& stations = ctx.stations();
        const uint32_t base = static_cast<uint32_t>(stations.stations().size());
        for (int i = 1; i <= 3; ++i)
            stations.createStation({}, QStringLiteral("Demo-Standpunkt %1").arg(i), QStringLiteral("Demo"));
        auto chunk = std::make_shared<core::PointCloudChunk>(core::makeDemoChunk());
        for (auto& idx : chunk->stationIdx)
            idx += base;                       // Demo-Chunk zaehlt ab 0
        core::PointCloudDataset ds;
        ds.displayName = QStringLiteral("Demodaten");
        ds.sourceFile = QStringLiteral("Demo");
        ds.sourceFormat = QStringLiteral("Demo");
        ds.pointCount = static_cast<qint64>(chunk->pointCount());
        ds.chunks.push_back(std::move(chunk));
        ctx.data().addDataset(std::move(ds));
    };
    reg.registerCommand(std::move(demo));
}

void ViewerModule::registerExtensions(core::ExtensionRegistry&)
{
    // Der Viewer stellt keine Erweiterungen fuer andere Module bereit.
}
