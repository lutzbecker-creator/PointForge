#include "SectionWindow.h"
#include <pc/core/PerfLog.h>
#include "SectionCad.h"
#include <pc/core/CadManager.h>
#include <QKeyEvent>
#include <pc/core/ApplicationContext.h>
#include <pc/core/NormalEstimation.h>
#include <pc/core/Octree.h>
#include <pc/core/PointCloudDataset.h>
#include <pc/core/ScanStationManager.h>
#include <pc/core/RegistrationManager.h>
#include <pc/core/SelectionManager.h>
#include <pc/core/TransformationManager.h>
#include <pc/core/SectionManager.h>
#include <QCheckBox>
#include <QDockWidget>
#include <QColor>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QMouseEvent>
#include <QSet>
#include <QPainter>
#include <QPointer>
#include <QPushButton>
#include <QThreadPool>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>
#include <future>
#include <thread>

using namespace pc;

namespace pcviewer {

namespace {

constexpr size_t kMaxPoints = 40'000'000;
constexpr size_t kFullCap = 60'000'000;      // Gesamtindex bis zu dieser Punktzahl (ca. 18 Byte je Punkt)

// Bereich [von, bis) der Punkte mit |z - zc| <= zr in einem nach z sortierten Teil
template <class Part>
std::pair<size_t, size_t> slabRange(const Part& p, double zc, double zr)
{
    const auto b = std::lower_bound(p.z.begin(), p.z.end(), static_cast<float>(zc - zr));
    const auto e = std::upper_bound(p.z.begin(), p.z.end(), static_cast<float>(zc + zr));
    return {static_cast<size_t>(b - p.z.begin()), static_cast<size_t>(std::max(b, e) - p.z.begin())};
}

struct Source {
    int scanIndex = 0;
    std::vector<std::shared_ptr<core::PointCloudChunk>> chunks;
    std::shared_ptr<core::OctreeFile> octree;
    base::Matrix4d T = base::Matrix4d::Identity();
};

QColor scanColor(int i, int)
{
    // gut unterscheidbare Farben: Farbton ueber den Kreis verteilt, abwechselnd hell/dunkel
    const double h = std::fmod(i * 0.381966, 1.0);
    return QColor::fromHsvF(h, 0.85, (i % 2) ? 0.85 : 1.0);
}

}  // namespace

SectionWindow::SectionWindow(core::ApplicationContext& ctx, const QString& sectionId, ViewPointsProvider provider, QWidget* parent)
    : QWidget(parent), m_ctx(ctx), m_id(sectionId), m_seq(std::make_shared<std::atomic<quint64>>(0)), m_provider(std::move(provider))
{
    setMinimumSize(420, 320);
    setMouseTracking(true);
    auto* lay = new QVBoxLayout(this);
    lay->setContentsMargins(4, 4, 4, 4);
    // Werkzeugleisten mit festem Hintergrund: das Schnittbild wird ueber das ganze Fenster gemalt, die Bedienelemente duerfen nicht darauf liegen
    auto* panel1 = new QWidget(this);
    panel1->setAutoFillBackground(true);
    auto* bar = new QHBoxLayout(panel1);
    bar->setContentsMargins(4, 4, 4, 4);
    m_z = new QDoubleSpinBox(this);
    m_z->setRange(-1e6, 1e6); m_z->setDecimals(3); m_z->setSingleStep(0.1); m_z->setSuffix(QStringLiteral(" m"));
    m_z->setToolTip(QStringLiteral("Höhe der Schnittebene (Projektkoordinaten). Der Schnitt lässt sich auch in der 3D-Ansicht am Pfeil verschieben."));
    m_w = new QDoubleSpinBox(this);
    m_w->setRange(0.001, 1000.0); m_w->setDecimals(3); m_w->setSingleStep(0.05); m_w->setSuffix(QStringLiteral(" m"));
    m_w->setToolTip(QStringLiteral("Schnittbreite: Punkte bis zur halben Breite über und unter der Ebene werden gezeigt."));
    m_mode = new QComboBox(this);
    m_mode->addItems({QStringLiteral("nach Scan"), QStringLiteral("Intensität"), QStringLiteral("RGB"), QStringLiteral("Höhe")});
    m_mode->setToolTip(QStringLiteral("Färbung. „nach Scan“ zeigt an doppelten Wänden, ob die Registrierung passt."));
    m_grid = new QCheckBox(QStringLiteral("Raster"), this);
    m_grid->setChecked(true);
    auto* fit = new QPushButton(QStringLiteral("Einpassen"), this);
    auto* fromView = new QPushButton(QStringLiteral("Aus Ansicht"), this);
    fromView->setToolTip(QStringLiteral("Punkte übernehmen, die die 3D-Ansicht gerade zeigt (schnell, Auflösung der Ansicht)."));
    auto* full = new QPushButton(QStringLiteral("Volle Auflösung"), this);
    full->setToolTip(QStringLiteral("Alle Punkte der Scans sammeln. Genauer, dauert bei sehr großen Projekten aber lange (Minuten)."));
    fromView->setVisible(static_cast<bool>(m_provider));
    full->setVisible(static_cast<bool>(m_provider));
    auto* save = new QPushButton(QStringLiteral("Bild speichern …"), this);
    bar->addWidget(new QLabel(QStringLiteral("Höhe:"), this));
    bar->addWidget(m_z);
    bar->addWidget(new QLabel(QStringLiteral("Breite:"), this));
    bar->addWidget(m_w);
    bar->addWidget(new QLabel(QStringLiteral("Farbe:"), this));
    bar->addWidget(m_mode);
    bar->addWidget(m_grid);
    bar->addStretch(1);
    bar->addWidget(fromView);
    bar->addWidget(full);
    bar->addWidget(fit);
    bar->addWidget(save);
    lay->addWidget(panel1);
    auto* panel2 = new QWidget(this);
    panel2->setAutoFillBackground(true);
    m_toolPanels = {panel1, panel2};
    auto* bar2 = new QHBoxLayout(panel2);
    bar2->setContentsMargins(4, 4, 4, 4);
    m_hideH = new QCheckBox(QStringLiteral("Horizontale Flächen ausblenden"), this);
    m_hideH->setToolTip(QStringLiteral("Blendet Punkte auf waagerechten Flächen aus (Boden, Decken, Tischplatten), wie in der 3D-Ansicht. Die Normalen werden einmal berechnet."));
    m_hideN = new QCheckBox(QStringLiteral("Punkte ohne Normale ausblenden"), this);
    m_hideN->setToolTip(QStringLiteral("Blendet vereinzelte Punkte und Rauschen aus, für die sich keine Fläche berechnen lässt, wie in der 3D-Ansicht."));
    auto* fitExt = new QPushButton(QStringLiteral("An Ansicht anpassen"), this);
    fitExt->setToolTip(QStringLiteral("Horizontale Ausdehnung des Schnitts auf die Ausdehnung der angezeigten Punkte setzen. In der 3D-Ansicht lässt sich die Ausdehnung auch an den Rändern der Schnittebene ziehen."));
    auto* allExt = new QPushButton(QStringLiteral("Ganze Szene"), this);
    allExt->setToolTip(QStringLiteral("Eigene Ausdehnung aufheben: der Schnitt gilt für die ganze Szene."));
    bar2->addWidget(m_hideH);
    bar2->addWidget(m_hideN);
    bar2->addStretch(1);
    bar2->addWidget(new QLabel(QStringLiteral("Ausdehnung:"), this));
    m_tool = new QComboBox(this);
    m_tool->addItems({QStringLiteral("Ansicht verschieben"), QStringLiteral("Scan verschieben"), QStringLiteral("Scan drehen")});
    m_tool->setToolTip(QStringLiteral("Maus links: Ansicht verschieben (Standard) oder den Scan unter dem Mauszeiger in der Ebene des Schnitts verschieben bzw. drehen "
                                      "(Drehpunkt: Standpunkt des Scans). Gewählte Scans werden gemeinsam bewegt. Das Ergebnis ist ein Rückgängig-Schritt (Strg+Z)."));
    bar2->insertWidget(2, new QLabel(QStringLiteral("Maus:"), this));
    bar2->insertWidget(3, m_tool);
    m_frameBtn = new QPushButton(QStringLiteral("Aufziehen"), this);
    m_frameBtn->setCheckable(true);
    m_frameBtn->setToolTip(QStringLiteral("Mit der Maus ein Rechteck aufziehen: Es wird zur Ausdehnung des Schnitts (auch mit gedrückter Umschalttaste möglich)."));
    bar2->addWidget(m_frameBtn);
    bar2->addWidget(fitExt);
    bar2->addWidget(allExt);
    auto* mkView = new QPushButton(QStringLiteral("Ausschnitt anlegen"), this);
    mkView->setToolTip(QStringLiteral("Legt einen Ausschnitt an, der nur die Punkte dieses Schnitts enthält (Ausdehnung und Höhe ± Breite/2), "
                                      "und zeigt ihn in der 3D-Ansicht."));
    bar2->addWidget(mkView);
    connect(mkView, &QPushButton::clicked, this, [this] { m_ctx.sections().requestCreateView(m_id); });
    lay->addWidget(panel2);
    {
        SectionCad::Map cm;
        cm.toPlane = [this](const QPointF& s) { return toWorld(s); };
        cm.toScreen = [this](const QPointF& w) { return toScreen(w.x(), w.y()); };
        cm.lift = [this](const QPointF& w) {
            const core::Section* sec = m_ctx.sections().find(m_id);
            return std::array<double, 3>{w.x(), w.y(), sec ? sec->z : 0.0};
        };
        cm.project = [](const std::array<double, 3>& p) { return QPointF(p[0], p[1]); };
        cm.collect = [this](const QRectF& r, const QPointF& o, std::vector<float>& xy) { collectPlane(r, o, xy); };
        cm.scale = [this] { return m_scale; };
        cm.repaint = [this] { update(); };
        m_cad = new SectionCad(m_ctx, m_id, std::move(cm), this);
        QWidget* panel3 = m_cad->createPanel();
        m_toolPanels.push_back(panel3);
        lay->addWidget(panel3);
    }
    setFocusPolicy(Qt::StrongFocus);
    lay->addStretch(1);
    m_info = new QLabel(this);
    m_info->setAutoFillBackground(true);
    m_info->setMargin(3);
    lay->addWidget(m_info);

    m_debounce.setSingleShot(true);
    m_debounce.setInterval(200);
    connect(&m_debounce, &QTimer::timeout, this, [this] { reloadAuto(); });
    m_viewDebounce.setSingleShot(true);
    m_viewDebounce.setInterval(2500);          // die Ansicht baut nach Registrierung/Sichtbarkeit selbst neu auf; kurz warten
    connect(&m_viewDebounce, &QTimer::timeout, this, [this] { requestUpdate(true); });      // nur fuer neu sichtbare Scans
    connect(fromView, &QPushButton::clicked, this, [this] { m_full = false; requestUpdate(true); });
    connect(full, &QPushButton::clicked, this, [this] { m_full = true; requestUpdate(true); });
    connect(m_z, &QDoubleSpinBox::editingFinished, this, [this] { if (!m_updating) m_ctx.sections().setZ(m_id, m_z->value() + m_ctx.coordinateSystems().active().oz); });
    connect(m_w, &QDoubleSpinBox::editingFinished, this, [this] { if (!m_updating) m_ctx.sections().setWidth(m_id, m_w->value()); });
    connect(m_mode, &QComboBox::currentIndexChanged, this, [this] { m_imageDirty = true; update(); });
    connect(m_grid, &QCheckBox::toggled, this, [this] { update(); });
    connect(m_tool, &QComboBox::currentIndexChanged, this, [this](int i) { setCursor(i > 0 ? Qt::PointingHandCursor : Qt::ArrowCursor); });
    connect(&m_ctx.registration(), &core::RegistrationManager::previewDelta, this,
            [this](const QStringList& ids, const QVector<double>& d) { onPreview(ids, d); });
    connect(&m_ctx.registration(), &core::RegistrationManager::previewCleared, this, [this] { m_prevActive = false; m_imageDirty = true; update(); });
    connect(m_frameBtn, &QPushButton::toggled, this, [this](bool on) { setCursor(on ? Qt::CrossCursor : Qt::ArrowCursor); });
    connect(m_hideH, &QCheckBox::toggled, this, [this] { m_imageDirty = true; ensureFlags(); update(); });
    connect(m_hideN, &QCheckBox::toggled, this, [this] { m_imageDirty = true; ensureFlags(); update(); });
    connect(fitExt, &QPushButton::clicked, this, [this] { m_ctx.sections().requestFitToView(m_id); });
    connect(allExt, &QPushButton::clicked, this, [this] { m_ctx.sections().clearExtent(m_id); });
    connect(fit, &QPushButton::clicked, this, [this] { fitView(); });
    connect(save, &QPushButton::clicked, this, [this] {
        const QString f = QFileDialog::getSaveFileName(this, QStringLiteral("Schnittbild speichern"), QStringLiteral("schnitt.png"),
                                                       QStringLiteral("PNG (*.png)"));
        if (!f.isEmpty())
            grab().save(f);
    });
    connect(&m_ctx.sections(), &core::SectionManager::changed, this, [this] { onSectionChanged(); });
    connect(&m_ctx.coordinateSystems(), &core::CoordinateSystemManager::activeChanged, this, [this] { onSectionChanged(); update(); });
    connect(&m_ctx.sections(), &core::SectionManager::moving, this, [this](const QString& id, double z) {
        if (id != m_id)
            return;
        const core::Section* sec = m_ctx.sections().find(m_id);
        m_updating = true;
        m_z->setValue(z - m_ctx.coordinateSystems().active().oz);
        if (sec)
            m_w->setValue(sec->width);              // Breite kann in der 3D-Ansicht gezogen werden
        m_updating = false;
        requestUpdate(false);
    });
    connect(&m_ctx.selection(), &core::SelectionManager::changed, this, [this] { m_imageDirty = true; update(); });     // Auswahl aus dem Projektbrowser/Viewer
    connect(&m_ctx.data(), &core::DataManager::datasetRenamed, this, [this] { update(); });
    connect(&m_ctx.data(), &core::DataManager::datasetVisibilityChanged, this, [this] { onVisibilityChanged(); });
    connect(&m_ctx.registration(), &core::RegistrationManager::applied, this, [this] { onRegistrationApplied(); });      // Lage geaendert: Punkte umrechnen, kein Neuaufbau
    onSectionChanged();
}

SectionWindow::~SectionWindow()
{
    m_seq->fetch_add(1);          // laufende Berechnung abbrechen
}

void SectionWindow::onSectionChanged()
{
    const core::Section* s = m_ctx.sections().find(m_id);
    if (!s) {
        QWidget* shell = parentWidget() ? parentWidget() : this;      // Dock (oder freies Fenster) mitschliessen
        shell->close();
        return;
    }
    const bool changed = std::fabs(m_z->value() - (s->z - m_ctx.coordinateSystems().active().oz)) > 1e-9 || std::fabs(m_w->value() - s->width) > 1e-9;
    m_updating = true;
    m_z->setValue(s->z - m_ctx.coordinateSystems().active().oz);
    m_w->setValue(s->width);
    m_updating = false;
    setWindowTitle(QStringLiteral("%1 – Schnitt bei Z = %2 m, Breite %3 m").arg(s->name).arg(s->z - m_ctx.coordinateSystems().active().oz, 0, 'f', 3).arg(s->width, 0, 'f', 3));
    if (auto* dock = qobject_cast<QDockWidget*>(parentWidget()))
        dock->setWindowTitle(windowTitle());
    {   // Ein-/Ausblenden und Umbenennen aendern das Bild nicht
        core::Section key = *s;
        key.visible = true;
        key.name.clear();
        if (m_haveKey && key == m_lastKey && m_pts)
            return;
        m_lastKey = key;
        m_haveKey = true;
    }
    m_imageDirty = true;                        // auch Ausdehnung kann sich geaendert haben
    update();
    if (changed || !m_pts)
        requestUpdate(false);
}

void SectionWindow::requestUpdate(bool dataChanged)
{
    pc::core::PerfScope perf("Schnittfenster: requestUpdate (GUI)");
    if (dataChanged)
        m_cacheStale = true;
    const core::Section* s = m_ctx.sections().find(m_id);
    if (!s)
        return;
    // Zwischenspeicher deckt die gewuenschte Scheibe ab: sofort neu zeichnen, kein Neuaufbau noetig
    if (!m_cacheStale && m_pts && !m_pts->truncated && s->z - 0.5 * s->width >= m_pts->lo && s->z + 0.5 * s->width <= m_pts->hi) {
        m_debounce.stop();
        m_seq->fetch_add(1);          // evtl. laufende Berechnung verwerfen
        m_loading = false;
        m_imageDirty = true;
        updateInfo();
        update();
        return;
    }
    // sonst: die bisherige Darstellung bleibt stehen, im Hintergrund wird neu aufgebaut (neue Aenderungen starten den Auftrag neu)
    m_seq->fetch_add(1);
    m_loading = true;
    m_imageDirty = true;
    updateInfo();
    update();
    m_debounce.start();
}

void SectionWindow::setSection(const QString& id)
{
    if (id == m_id || !m_ctx.sections().find(id))
        return;
    m_id = id;
    m_haveKey = false;
    m_pts.reset();                              // Punkte des alten Schnitts verwerfen: neu laden
    m_cacheStale = true;
    m_imageDirty = true;
    onSectionChanged();
}

void SectionWindow::refreshFromView()
{
    if (m_provider && !m_full) {
        m_seq->fetch_add(1);
        loadFromView();
    }
}

void SectionWindow::reloadAuto()
{
    if (m_provider && !m_full)
        loadFromView();
    else
        reload();
}

// Punkte der 3D-Ansicht uebernehmen: liegen schon im Speicher (Szenenkoordinaten, origin = Bezugspunkt), werden nur nach Hoehe sortiert.
void SectionWindow::loadFromView()
{
    const std::shared_ptr<const core::PointCloudChunk> chunk = m_provider ? m_provider() : nullptr;
    m_pendingScans.clear();
    const auto& stations = m_ctx.stations().stations();
    for (size_t i = 0; i < stations.size(); ++i)
        m_pendingScans.push_back({stations[i].internalId, scanColor(static_cast<int>(i), static_cast<int>(stations.size()))});
    captureSnapState();
    const quint64 seq = m_seq->fetch_add(1) + 1;
    m_cacheStale = false;
    if (!chunk || chunk->pointCount() == 0) {
        auto P = std::make_shared<Points>();
        P->lo = -1e12; P->hi = 1e12;
        m_scans = m_pendingScans;
        m_snapT = m_pendingSnapT; m_snapVisible = m_pendingSnapVisible;
        m_pts = P;
        m_imageDirty = true;
        m_loading = false;
        updateInfo();
        update();
        return;
    }
    m_loading = true;
    updateInfo();
    update();
    QPointer<SectionWindow> self(this);
    const auto seqPtr = m_seq;
    QThreadPool::globalInstance()->start([self, seqPtr, seq, chunk] {
        const size_t n = chunk->pointCount();
        auto P = std::make_shared<Points>();
        P->ox = chunk->origin[0]; P->oy = chunk->origin[1]; P->zRef = chunk->origin[2];
        P->lo = -1e12; P->hi = 1e12;
        Part& Q = P->parts.emplace_back();
        const bool haveInt = chunk->intensity.size() == n, haveRgb = chunk->rgb.size() == chunk->xyz.size(), haveSt = chunk->stationIdx.size() == n;
        float lo = 0.f, hi = 1.f;
        if (haveInt) {
            lo = 1e30f; hi = -1e30f;
            for (float v : chunk->intensity) { lo = std::min(lo, v); hi = std::max(hi, v); }
        }
        const float span = std::max(hi - lo, 1e-6f);
        Q.x.resize(n); Q.y.resize(n); Q.z.resize(n); Q.scan.resize(n); Q.inten.resize(n); Q.rgb.resize(3 * n);
        for (size_t i = 0; i < n; ++i) {
            if ((i & 0xFFFFF) == 0 && seqPtr->load() != seq)
                return;
            Q.x[i] = chunk->xyz[3 * i]; Q.y[i] = chunk->xyz[3 * i + 1]; Q.z[i] = chunk->xyz[3 * i + 2];
            Q.scan[i] = haveSt ? static_cast<uint16_t>(std::min<uint32_t>(chunk->stationIdx[i], 65535u)) : 0;
            Q.inten[i] = haveInt ? static_cast<uint8_t>(std::clamp((chunk->intensity[i] - lo) / span, 0.f, 1.f) * 255.f) : 160;
            for (int k = 0; k < 3; ++k)
                Q.rgb[3 * i + k] = haveRgb ? chunk->rgb[3 * i + k] : 180;
        }
        {
            std::vector<uint32_t> idx(n);
            for (size_t i = 0; i < n; ++i) idx[i] = static_cast<uint32_t>(i);
            std::sort(idx.begin(), idx.end(), [&](uint32_t a, uint32_t b) { return Q.z[a] < Q.z[b]; });
            if (seqPtr->load() != seq)
                return;
            Part R;
            R.x.resize(n); R.y.resize(n); R.z.resize(n); R.scan.resize(n); R.inten.resize(n); R.rgb.resize(3 * n);
            for (size_t i = 0; i < n; ++i) {
                const uint32_t k = idx[i];
                R.x[i] = Q.x[k]; R.y[i] = Q.y[k]; R.z[i] = Q.z[k]; R.scan[i] = Q.scan[k]; R.inten[i] = Q.inten[k];
                R.rgb[3 * i] = Q.rgb[3 * k]; R.rgb[3 * i + 1] = Q.rgb[3 * k + 1]; R.rgb[3 * i + 2] = Q.rgb[3 * k + 2];
            }
            Q = std::move(R);
        }
        if (!self || seqPtr->load() != seq)
            return;
        QMetaObject::invokeMethod(self.data(), [self, P, seq] {
            if (self)
                self->applyPoints(P, seq);
        }, Qt::QueuedConnection);
    });
}

void SectionWindow::reload()
{
    const core::Section* s = m_ctx.sections().find(m_id);
    if (!s)
        return;
    const double z0 = s->z, half = 0.5 * s->width;
    const double bandHalf = half + std::max(1.5, 3.0 * half);      // Zwischenspeicher: Scheibe plus Rand, damit Verschieben sofort geht
    std::vector<Source> sources;
    m_pendingScans.clear();
    captureSnapState();
    int idx = 0;
    for (const core::PointCloudDataset& ds : m_ctx.data().datasets()) {
        if (!ds.visible)
            continue;
        Source src;
        src.scanIndex = idx++;
        src.chunks = ds.chunks;
        src.octree = ds.lodOctree();
        src.T = m_ctx.transforms().get(ds.datasetId);
        sources.push_back(std::move(src));
        m_pendingScans.push_back({ds.datasetId, QColor()});
    }
    for (size_t i = 0; i < m_pendingScans.size(); ++i)
        m_pendingScans[i].color = scanColor(static_cast<int>(i), static_cast<int>(m_pendingScans.size()));
    const quint64 seq = m_seq->fetch_add(1) + 1;
    m_cacheStale = false;
    m_loading = true;
    updateInfo();
    update();
    QPointer<SectionWindow> self(this);
    const auto seqPtr = m_seq;
    QThreadPool::globalInstance()->start([self, seqPtr, seq, z0, half, bandHalf, sources = std::move(sources)] {
      // Sammelt die Punkte EINES Scans mit |z - z0| <= bh; bricht ab (nullptr), wenn ein neuerer Auftrag laeuft.
      // total zaehlt die Punkte aller Scans (gemeinsame Obergrenze), ox/oy ist der gemeinsame Bezugspunkt.
      auto collectSrc = [&](const Source& src, double bh, std::atomic<size_t>& total, size_t cap, double ox, double oy) -> std::shared_ptr<Points> {
        auto P = std::make_shared<Points>();
        P->zRef = z0; P->lo = z0 - bh; P->hi = z0 + bh; P->ox = ox; P->oy = oy;
        Part& Q = P->parts.emplace_back();
        auto add = [&](const core::PointCloudChunk& c, float lo, float hi) {
            const size_t n = c.pointCount();
            const size_t before = Q.x.size();
            const bool haveInt = c.intensity.size() == n;
            const bool haveRgb = c.rgb.size() == c.xyz.size();
            const float span = std::max(hi - lo, 1e-6f);
            const auto& T = src.T;
            for (size_t i = 0; i < n; ++i) {
                const double lx = c.origin[0] + c.xyz[3 * i], ly = c.origin[1] + c.xyz[3 * i + 1], lz = c.origin[2] + c.xyz[3 * i + 2];
                const double wz = T(2, 0) * lx + T(2, 1) * ly + T(2, 2) * lz + T(2, 3);
                if (std::fabs(wz - z0) > bh)
                    continue;
                const double wx = T(0, 0) * lx + T(0, 1) * ly + T(0, 2) * lz + T(0, 3);
                const double wy = T(1, 0) * lx + T(1, 1) * ly + T(1, 2) * lz + T(1, 3);
                Q.x.push_back(static_cast<float>(wx - P->ox));
                Q.y.push_back(static_cast<float>(wy - P->oy));
                Q.z.push_back(static_cast<float>(wz - z0));
                Q.scan.push_back(static_cast<uint16_t>(src.scanIndex));
                Q.inten.push_back(haveInt ? static_cast<uint8_t>(std::clamp((c.intensity[i] - lo) / span, 0.f, 1.f) * 255.f) : 160);
                if (haveRgb) {
                    Q.rgb.push_back(c.rgb[3 * i]); Q.rgb.push_back(c.rgb[3 * i + 1]); Q.rgb.push_back(c.rgb[3 * i + 2]);
                } else {
                    Q.rgb.push_back(180); Q.rgb.push_back(180); Q.rgb.push_back(180);
                }
            }
            total.fetch_add(Q.x.size() - before);
        };
        {
            if (seqPtr->load() != seq)
                return nullptr;
            for (const auto& ch : src.chunks) {
                float lo = 1e30f, hi = -1e30f;
                for (float v : ch->intensity) { lo = std::min(lo, v); hi = std::max(hi, v); }
                add(*ch, lo, hi);
                if (total.load() > cap) { P->truncated = true; break; }
            }
            if (src.octree && !P->truncated) {
                const auto& nodes = src.octree->nodes();
                const base::Vec3d o = src.octree->origin();
                const float lo = static_cast<float>(src.octree->intensityMin()), hi = static_cast<float>(src.octree->intensityMax());
                std::vector<uint32_t> stack;
                if (!nodes.empty())
                    stack.push_back(0);
                while (!stack.empty()) {
                    if (seqPtr->load() != seq)
                        return nullptr;
                    const uint32_t id = stack.back();
                    stack.pop_back();
                    const auto& nd = nodes[id];
                    // Wuerfel des Knotens in Projektkoordinaten: Hoehenbereich seiner acht Ecken
                    double zmin = 1e300, zmax = -1e300;
                    for (int k = 0; k < 8; ++k) {
                        const double lx = o[0] + nd.center[0] + ((k & 1) ? nd.half : -nd.half);
                        const double ly = o[1] + nd.center[1] + ((k & 2) ? nd.half : -nd.half);
                        const double lz = o[2] + nd.center[2] + ((k & 4) ? nd.half : -nd.half);
                        const double wz = src.T(2, 0) * lx + src.T(2, 1) * ly + src.T(2, 2) * lz + src.T(2, 3);
                        zmin = std::min(zmin, wz);
                        zmax = std::max(zmax, wz);
                    }
                    if (zmax < z0 - bh || zmin > z0 + bh)
                        continue;
                    if (nd.pointCount > 0)
                        if (auto chunk = src.octree->readNode(id))
                            add(*chunk, lo, hi);
                    if (total.load() > cap) { P->truncated = true; break; }
                    for (int32_t ch : nd.children)
                        if (ch >= 0)
                            stack.push_back(static_cast<uint32_t>(ch));
                }
            }
        }
        // nach Hoehe sortieren (einmal je Scan, im jeweiligen Arbeitsfaden)
        {
            const size_t n = Q.z.size();
            if (n > 1) {
                std::vector<uint32_t> idx(n);
                for (size_t i = 0; i < n; ++i) idx[i] = static_cast<uint32_t>(i);
                std::sort(idx.begin(), idx.end(), [&](uint32_t a, uint32_t b) { return Q.z[a] < Q.z[b]; });
                Part R;
                R.x.resize(n); R.y.resize(n); R.z.resize(n); R.scan.resize(n); R.inten.resize(n); R.rgb.resize(3 * n);
                for (size_t i = 0; i < n; ++i) {
                    const uint32_t k = idx[i];
                    R.x[i] = Q.x[k]; R.y[i] = Q.y[k]; R.z[i] = Q.z[k]; R.scan[i] = Q.scan[k]; R.inten[i] = Q.inten[k];
                    R.rgb[3 * i] = Q.rgb[3 * k]; R.rgb[3 * i + 1] = Q.rgb[3 * k + 1]; R.rgb[3 * i + 2] = Q.rgb[3 * k + 2];
                }
                Q = std::move(R);
            }
        }
        return P;
      };
      // Alle Scans parallel (je Scan ein Arbeitsfaden), danach zusammenfuehren
      auto collect = [&](double bh, size_t cap) -> std::shared_ptr<Points> {
        const size_t ns = sources.size();
        auto out = std::make_shared<Points>();
        out->zRef = z0; out->lo = z0 - bh; out->hi = z0 + bh;
        if (ns == 0)
            return out;
        out->ox = sources[0].T(0, 3);
        out->oy = sources[0].T(1, 3);
        std::vector<std::shared_ptr<Points>> parts(ns);
        std::atomic<size_t> total{0}, nextIdx{0};
        std::atomic<bool> aborted{false};
        auto worker = [&] {
            for (;;) {
                const size_t k = nextIdx.fetch_add(1);
                if (k >= ns || aborted.load())
                    return;
                parts[k] = collectSrc(sources[k], bh, total, cap, out->ox, out->oy);
                if (!parts[k])
                    aborted = true;
            }
        };
        const size_t nt = std::max<size_t>(1, std::min<size_t>(ns, std::thread::hardware_concurrency()));
        std::vector<std::future<void>> fut;
        for (size_t t = 1; t < nt; ++t)
            fut.push_back(std::async(std::launch::async, worker));
        worker();
        for (auto& f : fut)
            f.get();
        if (aborted)
            return nullptr;
        for (auto& p : parts) {
            out->truncated = out->truncated || p->truncated;
            for (Part& q : p->parts)
                out->parts.push_back(std::move(q));
        }
        return out;
      };
      // erst das dickere Band (begrenzt); wird es zu gross, nur die Scheibe selbst
      // Gesamtindex (alle Punkte aller Scans nach Hoehe sortiert): danach ist jede Verschiebung und Breitenaenderung in Echtzeit.
      // Nur wenn alles in den Speicher passt; sonst Band, sonst nur die Scheibe.
      size_t estimate = 0;
      for (const Source& src : sources) {
          for (const auto& ch : src.chunks)
              estimate += ch->pointCount();
          if (src.octree)
              for (const auto& nd : src.octree->nodes())
                  estimate += static_cast<size_t>(nd.pointCount);
      }
      std::shared_ptr<Points> P;
      if (estimate <= kFullCap) {
          P = collect(1e9, kFullCap);
          if (!P)
              return;
      }
      if (!P || P->truncated) {
          P = collect(bandHalf, 12'000'000);
          if (!P)
              return;
          if (P->truncated) {
              P = collect(half, kMaxPoints);
              if (!P)
                  return;
          }
      }
        if (seqPtr->load() != seq)
            return;
        if (!self)
            return;
        QMetaObject::invokeMethod(self.data(), [self, P, seq] {
            if (self)
                self->applyPoints(P, seq);
        }, Qt::QueuedConnection);
    });
}

void SectionWindow::applyPoints(std::shared_ptr<Points> p, quint64 seq)
{
    if (seq != m_seq->load())
        return;
    m_pts = std::move(p);
    m_scans = std::move(m_pendingScans);
    m_snapT = m_pendingSnapT;
    m_snapVisible = m_pendingSnapVisible;
    m_prevActive = false;                       // neue Punkte enthalten die Bewegung schon
    m_loading = false;
    m_imageDirty = true;
    if (!m_fitted && m_pts->count() > 0) {
        fitView();
        m_fitted = true;
    }
    onRegistrationApplied();                    // inzwischen geaenderte Lagen nachziehen
    updateInfo();
    update();
    ensureFlags();
}

void SectionWindow::ensureFlags()
{
    if (!m_pts || m_flagsBusy || !(m_hideH->isChecked() || m_hideN->isChecked()))
        return;
    const bool needH = m_hideH->isChecked(), needN = m_hideN->isChecked();
    bool missing = false;
    for (const Part& p : m_pts->parts)
        if ((needH && p.hidH.empty() && !p.x.empty()) || (needN && p.hidN.empty() && !p.x.empty()))
            missing = true;
    if (!missing)
        return;
    m_flagsBusy = true;
    update();
    const std::shared_ptr<Points> pts = m_pts;
    QPointer<SectionWindow> self(this);
    QThreadPool::globalInstance()->start([self, pts, needH, needN] {
        struct Result { std::vector<uint8_t> h, n; };
        auto res = std::make_shared<std::vector<Result>>(pts->parts.size());
        for (size_t k = 0; k < pts->parts.size(); ++k) {
            const Part& p = pts->parts[k];
            const size_t n = p.x.size();
            if (n == 0)
                continue;
            std::vector<float> xyz(3 * n);
            for (size_t i = 0; i < n; ++i) {
                xyz[3 * i] = p.x[i]; xyz[3 * i + 1] = p.y[i]; xyz[3 * i + 2] = p.z[i];
            }
            if (needH && p.hidH.empty())
                core::estimateHidden(xyz, true, 15.0, false, (*res)[k].h);
            if (needN && p.hidN.empty())
                core::estimateHidden(xyz, false, 15.0, true, (*res)[k].n);
        }
        if (!self)
            return;
        QMetaObject::invokeMethod(self.data(), [self, pts, res] {
            if (!self)
                return;
            self->m_flagsBusy = false;
            if (self->m_pts == pts) {
                for (size_t k = 0; k < pts->parts.size(); ++k) {
                    if (!(*res)[k].h.empty()) pts->parts[k].hidH = std::move((*res)[k].h);
                    if (!(*res)[k].n.empty()) pts->parts[k].hidN = std::move((*res)[k].n);
                }
                self->m_imageDirty = true;
                self->update();
                self->ensureFlags();          // Schalter koennen inzwischen gewechselt haben
            }
        }, Qt::QueuedConnection);
    });
}

void SectionWindow::fitView()
{
    if (!m_pts)
        return;
    const core::Section* sec = m_ctx.sections().find(m_id);
    if (sec && sec->hasExtent) {            // eigene Ausdehnung: genau darauf einpassen
        const double w = std::max(1.0, sec->x1 - sec->x0), h = std::max(1.0, sec->y1 - sec->y0);
        m_cx = 0.5 * (sec->x0 + sec->x1);
        m_cy = 0.5 * (sec->y0 + sec->y1);
        const double availW = std::max(100, width() - 20), availH = std::max(100, height() - 110);
        m_scale = std::min(availW / w, availH / h) * 0.95;
        m_imageDirty = true;
        update();
        return;
    }
    const double zc = (sec ? sec->z : m_pts->zRef) - m_pts->zRef, zr = 0.5 * (sec ? sec->width : 0.2);
    // Ausreisser vermeiden: Perzentile 0,5 % / 99,5 % aus einer Stichprobe der Scheibe
    std::vector<float> xs, ys;
    size_t total = 0;
    for (const Part& p : m_pts->parts) {
        const auto r = slabRange(p, zc, zr);
        total += r.second - r.first;
    }
    if (total == 0)
        return;
    const size_t step = std::max<size_t>(1, total / 200000);
    for (const Part& p : m_pts->parts) {
        const auto r = slabRange(p, zc, zr);
        for (size_t i = r.first; i < r.second; i += step) { xs.push_back(p.x[i]); ys.push_back(p.y[i]); }
    }
    std::sort(xs.begin(), xs.end());
    std::sort(ys.begin(), ys.end());
    const float x0 = xs[xs.size() * 5 / 1000], x1 = xs[std::min(xs.size() - 1, xs.size() * 995 / 1000)];
    const float y0 = ys[ys.size() * 5 / 1000], y1 = ys[std::min(ys.size() - 1, ys.size() * 995 / 1000)];
    const double w = std::max(1.0, static_cast<double>(x1 - x0)), h = std::max(1.0, static_cast<double>(y1 - y0));
    m_cx = m_pts->ox + 0.5 * (x0 + x1);
    m_cy = m_pts->oy + 0.5 * (y0 + y1);
    const double availW = std::max(100, width() - 20), availH = std::max(100, height() - 110);
    m_scale = std::min(availW / w, availH / h) * 0.95;
    m_imageDirty = true;
    update();
}

QPointF SectionWindow::toScreen(double wx, double wy) const
{
    return QPointF((wx - m_cx) * m_scale + width() * 0.5, height() * 0.5 - (wy - m_cy) * m_scale);
}

QPointF SectionWindow::toWorld(const QPointF& s) const
{
    return QPointF((s.x() - width() * 0.5) / m_scale + m_cx, (height() * 0.5 - s.y()) / m_scale + m_cy);
}

void SectionWindow::captureSnapState()
{
    m_pendingSnapT.clear();
    m_pendingSnapVisible.clear();
    for (const core::PointCloudDataset& ds : m_ctx.data().datasets()) {
        m_pendingSnapT[ds.datasetId] = m_ctx.transforms().get(ds.datasetId);
        if (ds.visible)
            m_pendingSnapVisible.insert(ds.datasetId);
    }
}

QString SectionWindow::datasetOfEntry(size_t i) const
{
    if (i >= m_scans.size())
        return {};
    const QString& id = m_scans[i].id;
    if (m_ctx.data().dataset(id))
        return id;                                  // volle Aufloesung: Eintrag ist ein Datensatz
    const QStringList ids = scansOfStation(id);     // Punkte der Ansicht: Eintrag ist ein Standpunkt
    return ids.isEmpty() ? QString() : ids.first();
}

void SectionWindow::onVisibilityChanged()
{
    m_imageDirty = true;
    update();
    bool fresh = false;                              // ein Scan, dessen Punkte noch nicht enthalten sind
    for (const core::PointCloudDataset& ds : m_ctx.data().datasets())
        if (ds.visible && !m_snapVisible.count(ds.datasetId))
            fresh = true;
    if (!fresh)
        return;                                      // nur ausgeblendet: wird beim Zeichnen weggelassen
    if (m_provider && !m_full)
        m_viewDebounce.start();                      // die Ansicht muss die neuen Punkte erst aufbauen
    else
        requestUpdate(true);
}

// Registrierung angewendet (Gizmo, Fenster, Dialog, Best-Fit, Rueckgaengig ...): Die Punkte der bewegten Scans werden um die Aenderung ihrer
// Lage umgerechnet. Das braucht weder die Ansicht noch einen Neuaufbau und ist sofort fertig.
void SectionWindow::onRegistrationApplied()
{
    m_imageDirty = true;
    if (!m_pts || m_loading) {                       // Punkte kommen noch (Vorschau bleibt stehen): applyPoints ruft das hier danach nochmal auf
        update();
        return;
    }
    m_prevActive = false;
    const size_t ns = m_scans.size();
    std::vector<base::Matrix4d> delta(ns, base::Matrix4d::Identity());
    std::vector<char> has(ns, 0);
    bool anyZ = false;
    std::map<QString, base::Matrix4d> newT = m_snapT;
    for (size_t k = 0; k < ns; ++k) {
        const QString ds = datasetOfEntry(k);
        const auto it = m_snapT.find(ds);
        if (ds.isEmpty() || it == m_snapT.end())
            continue;
        const base::Matrix4d now = m_ctx.transforms().get(ds);
        const base::Matrix4d D = now * it->second.inverse();
        if ((D - base::Matrix4d::Identity()).cwiseAbs().maxCoeff() < 1e-12)
            continue;
        delta[k] = D;
        has[k] = 1;
        newT[ds] = now;
        if (std::fabs(D(2, 0)) > 1e-12 || std::fabs(D(2, 1)) > 1e-12 || std::fabs(D(2, 2) - 1.0) > 1e-12 || std::fabs(D(2, 3)) > 1e-12)
            anyZ = true;
    }
    bool any = false;
    for (char h : has)
        any = any || h;
    if (!any) {
        update();
        return;
    }
    Points& P = *m_pts;
    for (Part& Q : P.parts) {
        const size_t n = Q.x.size();
        std::vector<uint32_t> mv;
        for (size_t i = 0; i < n; ++i)
            if (Q.scan[i] < ns && has[Q.scan[i]])
                mv.push_back(static_cast<uint32_t>(i));
        if (mv.empty())
            continue;
        struct Np { float x, y, z; uint32_t i; };
        std::vector<Np> np(mv.size());
        for (size_t j = 0; j < mv.size(); ++j) {
            const uint32_t i = mv[j];
            const base::Matrix4d& D = delta[Q.scan[i]];
            const double wx = P.ox + Q.x[i], wy = P.oy + Q.y[i], wz = P.zRef + Q.z[i];
            np[j] = {static_cast<float>(D(0, 0) * wx + D(0, 1) * wy + D(0, 2) * wz + D(0, 3) - P.ox),
                     static_cast<float>(D(1, 0) * wx + D(1, 1) * wy + D(1, 2) * wz + D(1, 3) - P.oy),
                     static_cast<float>(D(2, 0) * wx + D(2, 1) * wy + D(2, 2) * wz + D(2, 3) - P.zRef), i};
        }
        if (!anyZ) {                                 // Hoehe unveraendert: Reihenfolge bleibt, nur x/y ersetzen
            for (const Np& v : np) { Q.x[v.i] = v.x; Q.y[v.i] = v.y; }
            continue;
        }
        // Hoehe geaendert: die bewegten Punkte nach z sortieren und mit den unveraenderten (schon sortierten) zusammenfuehren
        std::sort(np.begin(), np.end(), [](const Np& a, const Np& b) { return a.z < b.z; });
        std::vector<char> isMv(n, 0);
        for (uint32_t i : mv) isMv[i] = 1;
        Part R;
        R.x.reserve(n); R.y.reserve(n); R.z.reserve(n); R.scan.reserve(n); R.inten.reserve(n); R.rgb.reserve(3 * n);
        const bool fh = Q.hidH.size() == n, fn = Q.hidN.size() == n;
        if (fh) R.hidH.reserve(n);
        if (fn) R.hidN.reserve(n);
        auto push = [&](size_t src, float x, float y, float z) {
            R.x.push_back(x); R.y.push_back(y); R.z.push_back(z);
            R.scan.push_back(Q.scan[src]); R.inten.push_back(Q.inten[src]);
            R.rgb.push_back(Q.rgb[3 * src]); R.rgb.push_back(Q.rgb[3 * src + 1]); R.rgb.push_back(Q.rgb[3 * src + 2]);
            if (fh) R.hidH.push_back(Q.hidH[src]);
            if (fn) R.hidN.push_back(Q.hidN[src]);
        };
        size_t ia = 0, ib = 0;
        for (;;) {
            while (ia < n && isMv[ia]) ++ia;
            if (ia >= n && ib >= np.size())
                break;
            if (ib >= np.size() || (ia < n && Q.z[ia] <= np[ib].z)) {
                push(ia, Q.x[ia], Q.y[ia], Q.z[ia]);
                ++ia;
            } else {
                push(np[ib].i, np[ib].x, np[ib].y, np[ib].z);
                ++ib;
            }
        }
        Q = std::move(R);
    }
    m_snapT = std::move(newT);
    update();
}

void SectionWindow::onPreview(const QStringList& ids, const QVector<double>& d)
{
    if (d.size() != 16)
        return;
    m_prevScans = ids;
    for (int i = 0; i < 16; ++i)
        m_prevD[static_cast<size_t>(i)] = d[i];
    m_prevActive = true;
    m_imageDirty = true;
    update();
}

QStringList SectionWindow::scansOfStation(const QString& stationId) const
{
    if (const core::ScanStation* st = m_ctx.stations().station(stationId))
        return st->scanIds;
    return {};
}

QString SectionWindow::stationIdOf(size_t i) const
{
    if (i >= m_scans.size())
        return {};
    const QString& id = m_scans[i].id;
    if (m_ctx.stations().station(id))
        return id;                                  // Punkte der Ansicht: Eintrag ist schon der Standpunkt
    if (const core::ScanStation* st = m_ctx.stations().stationOfScan(id))
        return st->internalId;                      // volle Aufloesung: Eintrag ist ein Scan
    return {};
}

int SectionWindow::pickScanAt(const QPointF& pos) const
{
    if (!m_pts)
        return -1;
    const core::Section* sec = m_ctx.sections().find(m_id);
    const Points& P = *m_pts;
    const double zr = std::max(0.5 * (sec ? sec->width : 0.2), 1e-6), zc = (sec ? sec->z : P.zRef) - P.zRef;
    const bool hH = m_hideH->isChecked(), hN = m_hideN->isChecked();
    const bool useExt = sec && sec->hasExtent;
    const float ex0 = useExt ? static_cast<float>(sec->x0 - P.ox) : 0.f, ex1 = useExt ? static_cast<float>(sec->x1 - P.ox) : 0.f;
    const float ey0 = useExt ? static_cast<float>(sec->y0 - P.oy) : 0.f, ey1 = useExt ? static_cast<float>(sec->y1 - P.oy) : 0.f;
    std::vector<char> vis(m_scans.size(), 1);
    for (size_t k = 0; k < m_scans.size(); ++k)
        if (const core::PointCloudDataset* d = m_ctx.data().dataset(datasetOfEntry(k)))
            vis[k] = d->visible ? 1 : 0;
    const QPointF w = toWorld(pos);
    const double r = 7.0 / m_scale;                 // 7 Pixel in Metern
    int best = -1;
    double bestD2 = r * r;
    for (const Part& Q : P.parts) {
        const auto range = slabRange(Q, zc, zr);
        for (size_t i = range.first; i < range.second; ++i) {
            if (useExt && (Q.x[i] < ex0 || Q.x[i] > ex1 || Q.y[i] < ey0 || Q.y[i] > ey1))
                continue;
            if ((hH && !Q.hidH.empty() && Q.hidH[i]) || (hN && !Q.hidN.empty() && Q.hidN[i]))
                continue;
            if (Q.scan[i] < vis.size() && !vis[Q.scan[i]])
                continue;
            const double dx = P.ox + Q.x[i] - w.x(), dy = P.oy + Q.y[i] - w.y();
            const double d2 = dx * dx + dy * dy;
            if (d2 < bestD2) {
                bestD2 = d2;
                best = Q.scan[i];
            }
        }
    }
    return best;
}

void SectionWindow::updateInfo()
{
    const core::Section* s = m_ctx.sections().find(m_id);
    QString t;
    if (m_loading && !m_pts)
        t = QStringLiteral("Schnitt wird aufgebaut …");
    else if (m_pts)
        t = QStringLiteral("%1 Punkte (%3)%2").arg(m_pts->count()).arg(m_pts->truncated ? QStringLiteral(" (begrenzt, Breite verkleinern)") : QString()).arg(m_full || !m_provider ? QStringLiteral("volle Auflösung") : QStringLiteral("Auflösung der Ansicht"));
    if (s)
        t += QStringLiteral("   |   Ebene Z = %1 m, Breite %2 m").arg(s->z - m_ctx.coordinateSystems().active().oz, 0, 'f', 3).arg(s->width, 0, 'f', 3);
    t += QStringLiteral("   |   Maßstab 1 : %1").arg(m_scale > 0 ? static_cast<long long>(std::llround(96.0 / 0.0254 / m_scale)) : 0);
    t += QStringLiteral("   |   Ziehen: verschieben, Rad: zoomen, Doppelklick: einpassen");
    m_info->setText(t);
}

void SectionWindow::rebuildImage()
{
    pc::core::PerfScope perf("Schnittfenster: Bild neu zeichnen (GUI)");
    const int W = width(), H = height();
    m_image = QImage(W, H, QImage::Format_RGB32);
    m_image.fill(QColor(24, 26, 30));
    if (!m_pts || m_pts->parts.empty()) {
        m_imageDirty = false;
        return;
    }
    const Points& P = *m_pts;
    const int mode = m_mode->currentIndex();
    // Farbtabelle je Scan
    std::vector<QRgb> scanRgb;
    const bool anySel = m_ctx.selection().count() > 0;
    for (size_t k = 0; k < m_scans.size(); ++k) {
        QColor col = m_scans[k].color;
        if (anySel && !m_ctx.selection().isSelected(stationIdOf(k)))
            col = QColor::fromRgbF(col.redF() * 0.35, col.greenF() * 0.35, col.blueF() * 0.35);      // nicht gewaehlte Scans abdunkeln
        scanRgb.push_back(col.rgb());
    }
    const core::Section* sec = m_ctx.sections().find(m_id);
    double zr = 0.5 * (sec ? sec->width : 0.2);
    zr = std::max(zr, 1e-6);
    const double zc = (sec ? sec->z : P.zRef) - P.zRef;      // aktuelle Schnitthoehe relativ zu zRef (Zwischenspeicher kann dicker sein)
    const double ox = P.ox - m_cx, oy = P.oy - m_cy;
    size_t n = 0;
    for (const Part& q : P.parts) {
        const auto r = slabRange(q, zc, zr);
        n += r.second - r.first;
    }
    const bool hH = m_hideH->isChecked(), hN = m_hideN->isChecked();
    const bool useExt = sec && sec->hasExtent;
    const float ex0 = useExt ? static_cast<float>(sec->x0 - P.ox) : 0.f, ex1 = useExt ? static_cast<float>(sec->x1 - P.ox) : 0.f;
    const float ey0 = useExt ? static_cast<float>(sec->y0 - P.oy) : 0.f, ey1 = useExt ? static_cast<float>(sec->y1 - P.oy) : 0.f;
    // Vorschau bewegter Scans: Weltbewegung auf (x, y) in der Ebene des Schnitts anwenden (z = Schnitthoehe)
    std::vector<char> moving(m_scans.size(), 0);
    if (m_prevActive) {
        QSet<QString> st;
        for (const QString& sid : m_prevScans)
            if (const core::ScanStation* s = m_ctx.stations().stationOfScan(sid))
                st.insert(s->internalId);
        for (size_t k = 0; k < m_scans.size(); ++k)
            moving[k] = st.contains(stationIdOf(k)) ? 1 : 0;
    }
    std::vector<char> vis(m_scans.size(), 1);        // ausgeblendete Scans weglassen
    for (size_t k = 0; k < m_scans.size(); ++k)
        if (const core::PointCloudDataset* d = m_ctx.data().dataset(datasetOfEntry(k)))
            vis[k] = d->visible ? 1 : 0;
    const double zs = sec ? sec->z : P.zRef;
    const std::array<double, 16> D = m_prevD;
    const bool big = n < 3'000'000 && m_scale > 8.0;       // wenige Punkte, stark vergroessert: 2 x 2 Pixel je Punkt
    QRgb* bits = reinterpret_cast<QRgb*>(m_image.bits());
    const int stride = m_image.bytesPerLine() / 4;
    for (const Part& Q : P.parts) {
    const auto range = slabRange(Q, zc, zr);
    for (size_t i = range.first; i < range.second; ++i) {
        const double dz = Q.z[i] - zc;
        if (useExt && (Q.x[i] < ex0 || Q.x[i] > ex1 || Q.y[i] < ey0 || Q.y[i] > ey1))
            continue;
        if ((hH && !Q.hidH.empty() && Q.hidH[i]) || (hN && !Q.hidN.empty() && Q.hidN[i]))
            continue;
        if (Q.scan[i] < vis.size() && !vis[Q.scan[i]])
            continue;
        double rx = Q.x[i] + ox, ry = Q.y[i] + oy;                 // relativ zur Bildmitte (Meter)
        if (m_prevActive && Q.scan[i] < moving.size() && moving[Q.scan[i]]) {
            const double wx = P.ox + Q.x[i], wy = P.oy + Q.y[i];
            rx = D[0] * wx + D[1] * wy + D[2] * zs + D[3] - m_cx;
            ry = D[4] * wx + D[5] * wy + D[6] * zs + D[7] - m_cy;
        }
        const int px = static_cast<int>(std::lround(rx * m_scale + W * 0.5));
        const int py = static_cast<int>(std::lround(H * 0.5 - ry * m_scale));
        if (px < 0 || py < 0 || px >= W - 1 || py >= H - 1)
            continue;
        QRgb c;
        switch (mode) {
        case 0: c = Q.scan[i] < scanRgb.size() ? scanRgb[Q.scan[i]] : qRgb(200, 200, 200); break;
        case 1: c = qRgb(Q.inten[i], Q.inten[i], Q.inten[i]); break;
        case 2: c = qRgb(Q.rgb[3 * i], Q.rgb[3 * i + 1], Q.rgb[3 * i + 2]); break;
        default: {
            const double t = std::clamp(0.5 + 0.5 * dz / zr, 0.0, 1.0);
            c = QColor::fromHsvF((1.0 - t) * 0.7, 0.9, 1.0).rgb();
        }
        }
        bits[static_cast<size_t>(py) * stride + px] = c;
        if (big) {
            bits[static_cast<size_t>(py) * stride + px + 1] = c;
            bits[static_cast<size_t>(py + 1) * stride + px] = c;
            bits[static_cast<size_t>(py + 1) * stride + px + 1] = c;
        }
    }
    }
    m_imageDirty = false;
}

namespace {
double niceStep(double raw)
{
    const double e = std::pow(10.0, std::floor(std::log10(raw)));
    const double f = raw / e;
    return (f < 1.5 ? 1.0 : f < 3.5 ? 2.0 : f < 7.5 ? 5.0 : 10.0) * e;
}
}  // namespace

void SectionWindow::drawOverlay(QPainter& p)
{
    p.setRenderHint(QPainter::Antialiasing, false);
    if (m_grid->isChecked()) {
        // Raster parallel zu den Achsen des aktiven Koordinatensystems (nur Drehung um Z, Ursprung des Systems);
        // das Bild selbst bleibt unveraendert, die Schnitte bewegen sich nicht gegenueber dem Modell.
        core::CoordinateSystem cs = m_ctx.coordinateSystems().active();
        cs.pitchDeg = 0; cs.rollDeg = 0;
        using CSM = core::CoordinateSystemManager;
        const double step = niceStep(80.0 / m_scale);
        const QPointF w0 = toWorld(QPointF(0, height())), w1 = toWorld(QPointF(width(), 0)), w2 = toWorld(QPointF(0, 0)), w3 = toWorld(QPointF(width(), height()));
        double umin = 1e300, umax = -1e300, vmin = 1e300, vmax = -1e300;
        for (const QPointF& w : {w0, w1, w2, w3}) {
            const auto l = CSM::toLocal(cs, w.x(), w.y(), 0.0);
            umin = std::min(umin, l[0]); umax = std::max(umax, l[0]);
            vmin = std::min(vmin, l[1]); vmax = std::max(vmax, l[1]);
        }
        auto scr = [&](double u, double v) {
            const auto w = CSM::toWorld(cs, u, v, 0.0);
            return toScreen(w[0], w[1]);
        };
        const QPen gridPen(QColor(255, 255, 255, 40), 1);
        QFont f = p.font(); f.setPointSizeF(8.0); p.setFont(f);
        const QLineF bottom(0, height() - 1, width(), height() - 1), left(1, 0, 1, height());
        auto label = [&](double v) { return QString::number(v, 'f', step < 1 ? 2 : 0); };
        const int maxLines = 400;
        int n = 0;
        for (double u = std::ceil(umin / step) * step; u <= umax && n < maxLines; u += step, ++n) {      // Linien u = const (entlang der lokalen Y-Achse)
            const QLineF ln(scr(u, vmin), scr(u, vmax));
            p.setPen(gridPen);
            p.drawLine(ln);
            QPointF at;
            if (ln.intersects(bottom, &at) == QLineF::BoundedIntersection) {
                p.setPen(QColor(200, 200, 200, 170));
                p.drawText(at + QPointF(3, -4), label(u));
            }
        }
        n = 0;
        for (double v = std::ceil(vmin / step) * step; v <= vmax && n < maxLines; v += step, ++n) {      // Linien v = const (entlang der lokalen X-Achse)
            const QLineF ln(scr(umin, v), scr(umax, v));
            p.setPen(gridPen);
            p.drawLine(ln);
            QPointF at;
            if (ln.intersects(left, &at) == QLineF::BoundedIntersection) {
                p.setPen(QColor(200, 200, 200, 170));
                p.drawText(at + QPointF(3, -3), label(v));
            }
        }
    }
    // Massstabsbalken
    {
        const double len = niceStep(120.0 / m_scale);
        const double px = len * m_scale;
        const QPointF o(width() - px - 20, height() - 40);
        p.setPen(QPen(Qt::white, 3));
        p.drawLine(o, o + QPointF(px, 0));
        p.setPen(Qt::white);
        p.drawText(o + QPointF(0, -6), QStringLiteral("%1 m").arg(len, 0, 'g', 4));
    }
    // Legende (Scans)
    if (m_mode->currentIndex() == 0) {
        QFont f = p.font(); f.setPointSizeF(9.0); p.setFont(f);
        int y = 8;
        for (QWidget* w : m_toolPanels)
            if (w)
                y = std::max(y, w->geometry().bottom() + 8);
        const int maxRows = std::max(1, (height() - y - 60) / 16);
        std::vector<size_t> order;                  // gewaehlte Scans zuerst, damit sie auch bei langer Legende sichtbar sind
        for (size_t i = 0; i < m_scans.size(); ++i)
            if (m_ctx.selection().isSelected(stationIdOf(i)))
                order.push_back(i);
        const size_t nSel = order.size();
        for (size_t i = 0; i < m_scans.size(); ++i)
            if (!m_ctx.selection().isSelected(stationIdOf(i)))
                order.push_back(i);
        for (size_t k = 0; k < order.size() && static_cast<int>(k) < maxRows; ++k) {
            const size_t i = order[k];
            const core::PointCloudDataset* ds = m_ctx.data().dataset(m_scans[i].id);
            QString name = ds && !ds->displayName.isEmpty() ? ds->displayName : QString();
            if (name.isEmpty())
                if (const core::ScanStation* st = m_ctx.stations().station(m_scans[i].id)) {
                    if (!st->scanIds.isEmpty())
                        if (const core::PointCloudDataset* d0 = m_ctx.data().dataset(st->scanIds.first()))
                            name = d0->displayName;
                    if (name.isEmpty())
                        name = st->sourceName.isEmpty() ? st->internalId : st->sourceName;
                }
            if (name.isEmpty())
                name = m_scans[i].id;
            if (k < nSel) {                         // gewaehlter Scan: hinterlegt und fett
                const int tw = p.fontMetrics().horizontalAdvance(name);
                p.fillRect(QRect(6, y - 2, tw + 34, 16), QColor(255, 255, 255, 80));
                QFont fb = p.font(); fb.setBold(true); p.setFont(fb);
            }
            p.fillRect(QRect(10, y, 12, 12), m_scans[i].color);
            p.setPen(Qt::white);
            p.drawText(QPoint(28, y + 11), name);
            if (k < nSel) {
                QFont fb = p.font(); fb.setBold(false); p.setFont(fb);
            }
            y += 16;
        }
    }
    if (m_cursorIn) {
        const QPointF w = toWorld(m_cursor);
        p.setPen(Qt::white);
        const auto lc = m_ctx.coordinateSystems().toLocal(w.x(), w.y(), 0.0);          // im aktiven Koordinatensystem
        p.drawText(QPointF(10, height() - 24), QStringLiteral("X %1   Y %2").arg(lc[0], 0, 'f', 3).arg(lc[1], 0, 'f', 3));
    }
}

void SectionWindow::paintEvent(QPaintEvent*)
{
    if (m_imageDirty || m_image.size() != size())
        rebuildImage();
    QPainter p(this);
    p.drawImage(0, 0, m_image);
    drawOverlay(p);
    if (const core::Section* sec = m_ctx.sections().find(m_id); sec && sec->hasExtent) {      // Ausdehnung des Schnitts
        const QPointF a = toScreen(sec->x0, sec->y1), b = toScreen(sec->x1, sec->y0);
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(QColor(240, 150, 40), 2, Qt::DashLine));
        p.drawRect(QRectF(a, b));
    }
    if (m_cad)
        m_cad->paint(p, size());
    if (m_moveActive && !m_moveText.isEmpty()) {
        p.setPen(Qt::white);
        p.setBrush(QColor(0, 0, 0, 160));
        const QRect box = p.fontMetrics().boundingRect(m_moveText).adjusted(-8, -4, 8, 4).translated(14, m_toolPanels.empty() ? 40 : m_toolPanels.back()->geometry().bottom() + 14);
        p.drawRoundedRect(box, 5, 5);
        p.drawText(box, Qt::AlignCenter, m_moveText);
    }
    if (m_rubber) {
        const QRectF r = QRectF(m_rbStart, m_rbCur).normalized();
        p.setPen(QPen(QColor(255, 220, 90), 1.5, Qt::DashLine));
        p.setBrush(QColor(255, 200, 60, 40));
        p.drawRect(r);
        const QPointF a = toWorld(m_rbStart), b = toWorld(m_rbCur);
        p.setPen(Qt::white);
        p.drawText(r.bottomRight() + QPointF(6, 14), QStringLiteral("%1 × %2 m").arg(std::fabs(b.x() - a.x()), 0, 'f', 2).arg(std::fabs(b.y() - a.y()), 0, 'f', 2));
    }
    if (m_loading && m_pts) {                  // Anzeige bleibt erhalten, im Hintergrund wird aktualisiert
        QFont f = p.font(); f.setPointSizeF(9.0); p.setFont(f);
        const QString msg = QStringLiteral("Wird aktualisiert … (die Anzeige bleibt erhalten)");
        const QRect box = p.fontMetrics().boundingRect(msg).adjusted(-8, -4, 8, 4).translated(width() - p.fontMetrics().horizontalAdvance(msg) - 30,
                                                                                               m_toolPanels.empty() ? 40 : m_toolPanels.back()->geometry().bottom() + 12);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0, 0, 0, 170));
        p.drawRoundedRect(box, 5, 5);
        p.setPen(QColor(255, 220, 90));
        p.drawText(box, Qt::AlignCenter, msg);
    }
    if ((m_loading && !m_pts) || m_flagsBusy) {
        QFont f = p.font(); f.setPointSizeF(16.0); f.setBold(true); p.setFont(f);
        const QString msg = m_loading ? QStringLiteral("Schnitt wird aufgebaut …") : QStringLiteral("Normalen werden berechnet …");
        const QRect r = p.fontMetrics().boundingRect(msg).adjusted(-24, -14, 24, 14).translated(rect().center() - QPoint(0, 0));
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0, 0, 0, 170));
        const QRect box(rect().center() - QPoint(r.width() / 2, r.height() / 2), r.size());
        p.drawRoundedRect(box, 8, 8);
        p.setPen(Qt::white);
        p.drawText(box, Qt::AlignCenter, msg);
        QFont f2 = p.font(); f2.setPointSizeF(9.0); f2.setBold(false); p.setFont(f2);
        p.setPen(QColor(210, 210, 210));
        if (m_loading)
            p.drawText(QRect(0, box.bottom() + 6, width(), 20), Qt::AlignHCenter | Qt::AlignTop,
                       QStringLiteral("Beim ersten Mal dauert es länger – danach lässt sich der Schnitt in Echtzeit verschieben."));
    }
}

void SectionWindow::resizeEvent(QResizeEvent*)
{
    m_imageDirty = true;
}

void SectionWindow::mousePressEvent(QMouseEvent* e)
{
    if (m_cad && m_cad->mousePress(e))
        return;
    if (e->button() == Qt::LeftButton && (m_frameBtn->isChecked() || (e->modifiers() & Qt::ShiftModifier))) {
        m_rubber = true;
        m_rbStart = m_rbCur = e->position();
        update();
        return;
    }
    if (e->button() == Qt::LeftButton && m_tool->currentIndex() > 0 && !(e->modifiers() & Qt::ShiftModifier)) {
        const int idx = pickScanAt(e->position());          // Scan unter dem Mauszeiger bewegen oder drehen; sonst Ansicht verschieben
        const QString sid = idx >= 0 ? stationIdOf(static_cast<size_t>(idx)) : QString();
        if (!sid.isEmpty()) {
            QSet<QString> stations = m_ctx.selection().stations();
            if (!stations.contains(sid)) {
                stations = {sid};
                m_ctx.selection().set(stations);
            }
            m_moveScans.clear();
            for (const QString& s : stations)
                for (const QString& scan : scansOfStation(s))
                    if (!m_moveScans.contains(scan))
                        m_moveScans << scan;
            m_moveStart = toWorld(e->position());
            m_movePivot = m_moveStart;
            if (m_tool->currentIndex() == 2) {              // Drehpunkt: Standpunkt des gegriffenen Scans (Aufsicht)
                const QStringList own = scansOfStation(sid);
                if (!own.isEmpty()) {
                    const base::Vec3d o = m_ctx.registration().origin(own.first());
                    m_movePivot = QPointF(o[0], o[1]);
                }
            }
            m_moveActive = !m_moveScans.isEmpty();
            m_moveText.clear();
            if (m_moveActive)
                return;
        }
    }
    if (e->button() == Qt::LeftButton) {
        m_pressPos = e->position();
        m_pressMoved = false;
        m_pressMods = e->modifiers();
    }
    if (e->button() == Qt::LeftButton || e->button() == Qt::MiddleButton) {
        m_dragging = true;
        m_dragLast = e->position();
        setCursor(Qt::ClosedHandCursor);
    }
}

void SectionWindow::mouseMoveEvent(QMouseEvent* e)
{
    m_cursor = e->position();
    m_cursorIn = true;
    if (m_cad)
        m_cad->mouseMove(e);
    if (m_rubber) {
        m_rbCur = e->position();
        update();
        return;
    }
    if (m_moveActive) {
        const QPointF w = toWorld(e->position());
        base::Matrix4d Dm = base::Matrix4d::Identity();
        if (m_tool->currentIndex() == 1) {
            Dm(0, 3) = w.x() - m_moveStart.x();
            Dm(1, 3) = w.y() - m_moveStart.y();
            m_moveText = QStringLiteral("Verschiebung ΔX %1 m   ΔY %2 m").arg(Dm(0, 3), 0, 'f', 3).arg(Dm(1, 3), 0, 'f', 3);
        } else {
            const double a0 = std::atan2(m_moveStart.y() - m_movePivot.y(), m_moveStart.x() - m_movePivot.x());
            const double a1 = std::atan2(w.y() - m_movePivot.y(), w.x() - m_movePivot.x());
            double da = a1 - a0;
            while (da > 3.14159265358979) da -= 6.28318530717959;
            while (da < -3.14159265358979) da += 6.28318530717959;
            const double c = std::cos(da), s = std::sin(da);
            Dm(0, 0) = c; Dm(0, 1) = -s; Dm(1, 0) = s; Dm(1, 1) = c;
            Dm(0, 3) = m_movePivot.x() - (c * m_movePivot.x() - s * m_movePivot.y());
            Dm(1, 3) = m_movePivot.y() - (s * m_movePivot.x() + c * m_movePivot.y());
            const bool gon = m_ctx.settings().intValue(QStringLiteral("registration/angleUnit")) != 1;
            m_moveText = QStringLiteral("Drehung %1 %2 um den Standpunkt").arg(da * (gon ? 200.0 / 3.14159265358979 : 180.0 / 3.14159265358979), 0, 'f', gon ? 4 : 3)
                             .arg(gon ? QStringLiteral("gon") : QStringLiteral("°"));
        }
        QVector<double> d16(16);
        for (int r = 0; r < 4; ++r)
            for (int k = 0; k < 4; ++k)
                d16[r * 4 + k] = Dm(r, k);
        m_ctx.registration().previewDelta(m_moveScans, d16);       // auch andere Schnittfenster zeigen die Vorschau
        return;
    }
    if (m_dragging && (e->position() - m_pressPos).manhattanLength() > 4)
        m_pressMoved = true;
    if (m_dragging) {
        const QPointF d = e->position() - m_dragLast;
        m_dragLast = e->position();
        m_cx -= d.x() / m_scale;
        m_cy += d.y() / m_scale;
        m_imageDirty = true;
    }
    update();
}

void SectionWindow::mouseReleaseEvent(QMouseEvent* e)
{
    if (m_cad && m_cad->mouseRelease(e))
        return;
    if (m_moveActive && e->button() == Qt::LeftButton) {
        m_moveActive = false;
        m_moveText.clear();
        base::Matrix4d Dm = base::Matrix4d::Identity();
        for (int r = 0; r < 4; ++r)
            for (int k = 0; k < 4; ++k)
                Dm(r, k) = m_prevD[static_cast<size_t>(r * 4 + k)];
        double diff = 0;
        for (int r = 0; r < 4; ++r)
            for (int k = 0; k < 4; ++k)
                diff = std::max(diff, std::fabs(Dm(r, k) - (r == k ? 1.0 : 0.0)));
        if (!m_prevActive || diff < 1e-9) {                        // nichts bewegt
            m_ctx.registration().previewCleared();
            return;
        }
        const QStringList skipped = m_ctx.registration().applyWorldDelta(m_moveScans, Dm);
        if (skipped.size() >= m_moveScans.size()) {
            m_ctx.registration().previewCleared();
            QMessageBox::information(this, QStringLiteral("Nicht bewegt"),
                                     QStringLiteral("Die Scans sind festgehalten (Referenz) oder auf „Horizontale beibehalten“ gestellt und wurden nicht bewegt."));
        }
        return;                                                    // die Vorschau bleibt, bis die Punkte neu gelesen sind
    }
    if (m_rubber && e->button() == Qt::LeftButton) {
        m_rubber = false;
        m_rbCur = e->position();
        update();
        if (std::fabs(m_rbCur.x() - m_rbStart.x()) > 5 && std::fabs(m_rbCur.y() - m_rbStart.y()) > 5) {
            const QPointF a = toWorld(m_rbStart), b = toWorld(m_rbCur);
            if (const core::Section* s = m_ctx.sections().find(m_id))
                m_ctx.sections().setGeometry(m_id, a.x(), b.x(), a.y(), b.y(), s->width);
            m_frameBtn->setChecked(false);
        }
        return;
    }
    const bool wasClick = e->button() == Qt::LeftButton && m_dragging && !m_pressMoved;
    m_dragging = false;
    setCursor(m_frameBtn->isChecked() ? Qt::CrossCursor : (m_tool->currentIndex() > 0 ? Qt::PointingHandCursor : Qt::ArrowCursor));
    if (wasClick) {                                 // Klick auf einen Punkt: zugehoerigen Scan waehlen (Projektbrowser und Legende folgen)
        const int idx = pickScanAt(e->position());
        const QString sid = idx >= 0 ? stationIdOf(static_cast<size_t>(idx)) : QString();
        if (!sid.isEmpty()) {
            if (m_pressMods & Qt::ControlModifier)
                m_ctx.selection().toggle({sid});
            else
                m_ctx.selection().set({sid});
        } else if (!(m_pressMods & Qt::ControlModifier)) {
            m_ctx.selection().clear();
        }
    }
}

void SectionWindow::wheelEvent(QWheelEvent* e)
{
    const double f = std::pow(1.0015, e->angleDelta().y());
    const QPointF anchor = m_ctx.settings().boolValue(QStringLiteral("section/zoomToCursor")) ? e->position() : QPointF(width() * 0.5, height() * 0.5);
    const QPointF before = toWorld(anchor);
    m_scale = std::clamp(m_scale * f, 0.01, 100000.0);
    const QPointF after = toWorld(anchor);
    m_cx += before.x() - after.x();       // der Punkt unter der Maus bleibt stehen
    m_cy += before.y() - after.y();
    m_imageDirty = true;
    updateInfo();
    update();
}

void SectionWindow::mouseDoubleClickEvent(QMouseEvent* e)
{
    if (m_cad && m_cad->mouseDoubleClick(e))
        return;
    fitView();
    updateInfo();
}

void SectionWindow::keyPressEvent(QKeyEvent* e)
{
    if (m_cad && m_cad->keyPress(e)) {
        e->accept();
        return;
    }
    QWidget::keyPressEvent(e);
}

// Punkte der Schnittscheibe im Rechteck (Projektkoordinaten), relativ zu origin, fuer die automatische Linienerkennung
void SectionWindow::collectPlane(const QRectF& rect, const QPointF& origin, std::vector<float>& xy) const
{
    xy.clear();
    if (!m_pts)
        return;
    const Points& P = *m_pts;
    const core::Section* sec = m_ctx.sections().find(m_id);
    const double zr = std::max(0.5 * (sec ? sec->width : 0.2), 1e-6);
    const double zc = (sec ? sec->z : P.zRef) - P.zRef;
    std::vector<char> vis(m_scans.size(), 1);
    for (size_t k = 0; k < m_scans.size(); ++k)
        if (const core::PointCloudDataset* d = m_ctx.data().dataset(datasetOfEntry(k)))
            vis[k] = d->visible ? 1 : 0;
    const bool hH = m_hideH->isChecked(), hN = m_hideN->isChecked();
    const bool useExt = sec && sec->hasExtent;
    const double minX = rect.left() - P.ox, maxX = rect.right() - P.ox, minY = rect.top() - P.oy, maxY = rect.bottom() - P.oy;
    size_t total = 0;
    for (const Part& q : P.parts) {
        const auto r = slabRange(q, zc, zr);
        total += r.second - r.first;
    }
    const size_t stride = std::max<size_t>(1, total / 6'000'000);          // sehr dichte Schnitte ausduennen
    size_t counter = 0;
    for (const Part& Q : P.parts) {
        const auto range = slabRange(Q, zc, zr);
        for (size_t i = range.first; i < range.second; ++i) {
            if (stride > 1 && (counter++ % stride) != 0)
                continue;
            const double x = Q.x[i], y = Q.y[i];
            if (x < minX || x > maxX || y < minY || y > maxY)
                continue;
            if (useExt && (x < sec->x0 - P.ox || x > sec->x1 - P.ox || y < sec->y0 - P.oy || y > sec->y1 - P.oy))
                continue;
            if ((hH && !Q.hidH.empty() && Q.hidH[i]) || (hN && !Q.hidN.empty() && Q.hidN[i]))
                continue;
            if (Q.scan[i] < vis.size() && !vis[Q.scan[i]])
                continue;
            xy.push_back(static_cast<float>(P.ox + x - origin.x()));
            xy.push_back(static_cast<float>(P.oy + y - origin.y()));
        }
    }
}

}  // namespace pcviewer
