#include "VerticalSectionWindow.h"
#include <pc/core/PerfLog.h>
#include "SectionCad.h"
#include <pc/core/CadManager.h>
#include <QKeyEvent>
#include <pc/core/ApplicationContext.h>
#include <pc/core/PointCloudDataset.h>
#include <pc/core/RegistrationManager.h>
#include <pc/core/ScanStationManager.h>
#include <pc/core/SectionManager.h>
#include <pc/core/TransformationManager.h>
#include <QCheckBox>
#include <QColor>
#include <QDockWidget>
#include <QSignalBlocker>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFont>
#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QMouseEvent>
#include <QPainter>
#include <QPointer>
#include <QPushButton>
#include <QThreadPool>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>
#include <thread>

using namespace pc;

namespace pcviewer {

namespace {

constexpr double kPi = 3.14159265358979323846;

QColor scanColor(int i)
{
    const double h = std::fmod(i * 0.381966, 1.0);       // wie im waagerechten Schnitt: gut unterscheidbare Farben
    return QColor::fromHsvF(h, 0.85, (i % 2) ? 0.85 : 1.0);
}

double niceStep(double raw)
{
    const double e = std::pow(10.0, std::floor(std::log10(raw)));
    const double f = raw / e;
    return (f < 1.5 ? 1.0 : f < 3.5 ? 2.0 : f < 7.5 ? 5.0 : 10.0) * e;
}

}  // namespace

VerticalSectionWindow::VerticalSectionWindow(core::ApplicationContext& ctx, const QString& sectionId, ViewPointsProvider provider, QWidget* parent)
    : QWidget(parent), m_ctx(ctx), m_id(sectionId), m_provider(std::move(provider)), m_seq(std::make_shared<std::atomic<quint64>>(0))
{
    setMinimumSize(520, 360);
    setMouseTracking(true);
    auto* lay = new QVBoxLayout(this);
    lay->setContentsMargins(4, 4, 4, 4);
    auto spin = [this](double lo, double hi, int dec, double step, const QString& suffix, const QString& tip) {
        auto* s = new QDoubleSpinBox(this);
        s->setRange(lo, hi); s->setDecimals(dec); s->setSingleStep(step); s->setSuffix(suffix); s->setToolTip(tip);
        s->setKeyboardTracking(false);
        return s;
    };
    // Werkzeugleisten mit festem Hintergrund (das Bild wird ueber das ganze Fenster gemalt)
    auto* panel1 = new QWidget(this);
    panel1->setAutoFillBackground(true);
    auto* bar = new QHBoxLayout(panel1);
    bar->setContentsMargins(4, 4, 4, 4);
    m_cxS = spin(-1e9, 1e9, 3, 0.1, QStringLiteral(" m"), QStringLiteral("Mittelpunkt der Schnittebene, X (Projektkoordinaten). In der 3D-Ansicht lässt sich die Ebene an der cyanen Kugel verschieben."));
    m_cyS = spin(-1e9, 1e9, 3, 0.1, QStringLiteral(" m"), QStringLiteral("Mittelpunkt der Schnittebene, Y (Projektkoordinaten)."));
    m_azS = spin(-360.0, 360.0, 2, 1.0, QStringLiteral(" °"),
                 QStringLiteral("Drehung um die Z-Achse: 0° = Schnittlinie parallel zur X-Achse, 90° = parallel zur Y-Achse (gegen den Uhrzeigersinn, von oben gesehen). "
                                "In der 3D-Ansicht an der grünen Kugel drehbar; bei 0/90/180/270° rastet sie ein."));
    m_wS = spin(0.001, 1000.0, 3, 0.05, QStringLiteral(" m"), QStringLiteral("Schnittbreite (Dicke der Scheibe quer zur Ebene): Punkte bis zur halben Breite vor und hinter der Ebene werden gezeigt."));
    auto* alignX = new QPushButton(QStringLiteral("An X ausrichten"), this);
    alignX->setToolTip(QStringLiteral("Schnittlinie parallel zur X-Achse (Winkel 0°), Blick in Richtung +Y."));
    auto* alignY = new QPushButton(QStringLiteral("An Y ausrichten"), this);
    alignY->setToolTip(QStringLiteral("Schnittlinie parallel zur Y-Achse (Winkel 90°), Blick in Richtung -X."));
    auto* rot90 = new QPushButton(QStringLiteral("+90°"), this);
    rot90->setToolTip(QStringLiteral("Ebene um 90° um die Z-Achse weiterdrehen (Längs- und Querschnitt im Wechsel)."));
    bar->addWidget(new QLabel(QStringLiteral("Mitte X:"), this)); bar->addWidget(m_cxS);
    bar->addWidget(new QLabel(QStringLiteral("Y:"), this)); bar->addWidget(m_cyS);
    bar->addWidget(new QLabel(QStringLiteral("Winkel:"), this)); bar->addWidget(m_azS);
    bar->addWidget(rot90); bar->addWidget(alignX); bar->addWidget(alignY);
    bar->addStretch(1);
    lay->addWidget(panel1);

    auto* panel2 = new QWidget(this);
    panel2->setAutoFillBackground(true);
    auto* bar2 = new QHBoxLayout(panel2);
    bar2->setContentsMargins(4, 4, 4, 4);
    m_lenS = spin(0.01, 1e6, 3, 0.5, QStringLiteral(" m"), QStringLiteral("Länge der Schnittlinie (symmetrisch um die Mitte der Fläche)."));
    m_z0S = spin(-1e6, 1e6, 3, 0.1, QStringLiteral(" m"), QStringLiteral("Untere Grenze (Höhe, Projektkoordinaten)."));
    m_z1S = spin(-1e6, 1e6, 3, 0.1, QStringLiteral(" m"), QStringLiteral("Obere Grenze (Höhe, Projektkoordinaten)."));
    m_mode = new QComboBox(this);
    m_mode->addItems({QStringLiteral("nach Scan"), QStringLiteral("Intensität"), QStringLiteral("RGB"), QStringLiteral("Höhe"), QStringLiteral("Abstand zur Ebene")});
    m_mode->setToolTip(QStringLiteral("Färbung. „nach Scan“ zeigt an doppelten Wänden, ob die Registrierung passt; „Abstand zur Ebene“ zeigt, wie weit Punkte vor oder hinter der Ebene liegen."));
    m_grid = new QCheckBox(QStringLiteral("Raster"), this);
    m_grid->setChecked(true);
    m_flipC = new QCheckBox(QStringLiteral("von hinten"), this);
    m_flipC->setToolTip(QStringLiteral("Blickrichtung umkehren (Ansicht spiegeln): von der anderen Seite auf die Ebene schauen. Wird mit dem Schnitt gespeichert; "
                                       "bestimmt auch die Normalenfarbe des Schnitts in der 3D-Ansicht."));
    bar2->addWidget(new QLabel(QStringLiteral("Länge:"), this)); bar2->addWidget(m_lenS);
    bar2->addWidget(new QLabel(QStringLiteral("Höhe von:"), this)); bar2->addWidget(m_z0S);
    bar2->addWidget(new QLabel(QStringLiteral("bis:"), this)); bar2->addWidget(m_z1S);
    bar2->addWidget(new QLabel(QStringLiteral("Breite:"), this)); bar2->addWidget(m_wS);
    bar2->addWidget(new QLabel(QStringLiteral("Farbe:"), this)); bar2->addWidget(m_mode);
    bar2->addWidget(m_grid); bar2->addWidget(m_flipC);
    bar2->addStretch(1);
    lay->addWidget(panel2);

    auto* panel3 = new QWidget(this);
    panel3->setAutoFillBackground(true);
    auto* bar3 = new QHBoxLayout(panel3);
    bar3->setContentsMargins(4, 4, 4, 4);
    m_frameBtn = new QPushButton(QStringLiteral("Aufziehen"), this);
    m_frameBtn->setCheckable(true);
    m_frameBtn->setToolTip(QStringLiteral("Mit der Maus ein Rechteck aufziehen: Es wird zu Länge und Höhe des Schnitts (auch mit gedrückter Umschalttaste möglich)."));
    auto* fitExt = new QPushButton(QStringLiteral("An Punkte anpassen"), this);
    fitExt->setToolTip(QStringLiteral("Länge und Höhe auf die Ausdehnung der Punkte in der Scheibe setzen."));
    auto* fromView = new QPushButton(QStringLiteral("Aus Ansicht"), this);
    fromView->setToolTip(QStringLiteral("Punkte neu aus der 3D-Ansicht übernehmen (nötig, wenn sich die Ansicht geändert hat, z. B. andere Scans sichtbar)."));
    auto* fit = new QPushButton(QStringLiteral("Einpassen"), this);
    auto* save = new QPushButton(QStringLiteral("Bild speichern …"), this);
    auto* mkView = new QPushButton(QStringLiteral("Ausschnitt anlegen"), this);
    mkView->setToolTip(QStringLiteral("Legt einen Ausschnitt an, der nur die Punkte dieses Schnitts enthält (Länge, Höhe und Breite der Scheibe, "
                                      "gedreht wie der Schnitt), und zeigt ihn in der 3D-Ansicht."));
    connect(mkView, &QPushButton::clicked, this, [this] { m_ctx.sections().requestCreateView(m_id); });
    bar3->addWidget(m_frameBtn); bar3->addWidget(fitExt); bar3->addWidget(mkView);
    bar3->addStretch(1);
    bar3->addWidget(fromView); bar3->addWidget(fit); bar3->addWidget(save);
    lay->addWidget(panel3);
    {
        SectionCad::Map cm;           // Ebene = (u in Anzeigerichtung, Hoehe); „von hinten“ spiegelt u
        cm.toPlane = [this](const QPointF& s) { return toPlane(s); };
        cm.toScreen = [this](const QPointF& q) { return toScreen(q.x(), q.y()); };
        cm.lift = [this](const QPointF& q) {
            const core::Section* sec = m_ctx.sections().find(m_id);
            if (!sec)
                return std::array<double, 3>{0, 0, q.y()};
            const double u = m_flipC->isChecked() ? -q.x() : q.x();
            const double a = sec->azimuth * kPi / 180.0;
            return std::array<double, 3>{sec->cx + u * std::cos(a), sec->cy + u * std::sin(a), q.y()};
        };
        cm.project = [this](const std::array<double, 3>& p) {
            const core::Section* sec = m_ctx.sections().find(m_id);
            if (!sec)
                return QPointF(0, p[2]);
            const double a = sec->azimuth * kPi / 180.0;
            const double u = (p[0] - sec->cx) * std::cos(a) + (p[1] - sec->cy) * std::sin(a);
            return QPointF(m_flipC->isChecked() ? -u : u, p[2]);
        };
        cm.collect = [this](const QRectF& r, const QPointF& o, std::vector<float>& xy) { collectPlane(r, o, xy); };
        cm.scale = [this] { return m_scale; };
        cm.repaint = [this] { update(); };
        m_cad = new SectionCad(m_ctx, m_id, std::move(cm), this);
        QWidget* panel4 = m_cad->createPanel();
        lay->addWidget(panel4);
        m_panels = {panel1, panel2, panel3, panel4};
    }
    setFocusPolicy(Qt::StrongFocus);
    lay->addStretch(1);
    m_info = new QLabel(this);
    m_info->setAutoFillBackground(true);
    m_info->setMargin(3);
    lay->addWidget(m_info);

    m_renderTimer.setSingleShot(true);
    m_renderTimer.setInterval(15);
    connect(&m_renderTimer, &QTimer::timeout, this, [this] { startRender(); });

    auto apply = [this] {
        if (m_updating)
            return;
        const core::Section* s = m_ctx.sections().find(m_id);
        if (!s)
            return;
        const double um = 0.5 * (s->u0 + s->u1), half = 0.5 * m_lenS->value();
        const auto& cs = m_ctx.coordinateSystems().active();                           // Felder gelten im aktiven Koordinatensystem
        const auto w = m_ctx.coordinateSystems().toWorld(m_cxS->value(), m_cyS->value(), 0.0);
        m_ctx.sections().setVertical(m_id, w[0], w[1], m_azS->value() + cs.yawDeg, um - half, um + half, m_z0S->value() + cs.oz, m_z1S->value() + cs.oz,
                                     m_wS->value());
    };
    for (QDoubleSpinBox* sp : {m_cxS, m_cyS, m_azS, m_wS, m_lenS, m_z0S, m_z1S})
        connect(sp, &QDoubleSpinBox::editingFinished, this, apply);
    connect(alignX, &QPushButton::clicked, this, [this] { m_ctx.sections().alignToAxis(m_id, 0, m_ctx.coordinateSystems().yawDeg()); });
    connect(alignY, &QPushButton::clicked, this, [this] { m_ctx.sections().alignToAxis(m_id, 1, m_ctx.coordinateSystems().yawDeg()); });
    connect(rot90, &QPushButton::clicked, this, [this] {
        if (const core::Section* s = m_ctx.sections().find(m_id))
            m_ctx.sections().setVertical(m_id, s->cx, s->cy, s->azimuth + 90.0, s->u0, s->u1, s->z0, s->z1, s->width);
    });
    connect(m_mode, &QComboBox::currentIndexChanged, this, [this] { requestRender(); });
    connect(m_grid, &QCheckBox::toggled, this, [this] { update(); });
    if (const core::Section* fs = m_ctx.sections().find(m_id)) {
        const QSignalBlocker blk(m_flipC);
        m_flipC->setChecked(fs->flipped);                    // gespeicherte Blickrichtung des Schnitts
    }
    connect(m_flipC, &QCheckBox::toggled, this, [this](bool on) {
        m_cu = -m_cu;
        m_ctx.sections().setFlipped(m_id, on);               // mit dem Schnitt speichern (Farbe in der 3D-Ansicht)
        requestRender();
    });
    connect(&m_ctx.sections(), &core::SectionManager::changed, this, [this] {      // von aussen umgekehrt (Menue, Befehl)
        if (const core::Section* fs = m_ctx.sections().find(m_id))
            if (fs->flipped != m_flipC->isChecked())
                m_flipC->setChecked(fs->flipped);
    });
    connect(m_frameBtn, &QPushButton::toggled, this, [this](bool on) { setCursor(on ? Qt::CrossCursor : Qt::ArrowCursor); });
    connect(fitExt, &QPushButton::clicked, this, [this] { fitExtent(); });
    connect(fromView, &QPushButton::clicked, this, [this] { loadFromView(); });
    connect(fit, &QPushButton::clicked, this, [this] { fitView(); });
    connect(save, &QPushButton::clicked, this, [this] {
        const QString f = QFileDialog::getSaveFileName(this, QStringLiteral("Schnittbild speichern"), QStringLiteral("schnitt.png"), QStringLiteral("PNG (*.png)"));
        if (!f.isEmpty())
            grab().save(f);
    });
    connect(&m_ctx.sections(), &core::SectionManager::changed, this, [this] { onSectionChanged(); });
    connect(&m_ctx.coordinateSystems(), &core::CoordinateSystemManager::activeChanged, this, [this] { syncFields(); update(); });
    connect(&m_ctx.sections(), &core::SectionManager::verticalMoving, this, [this](const QString& id) { if (id == m_id) onSectionMoving(); });
    connect(&m_ctx.data(), &core::DataManager::datasetVisibilityChanged, this, [this] { requestRender(); });
    connect(&m_ctx.data(), &core::DataManager::datasetRenamed, this, [this] { update(); });
    connect(&m_ctx.registration(), &core::RegistrationManager::applied, this, [this] { onRegistrationApplied(); });
    connect(&m_ctx.registration(), &core::RegistrationManager::previewDelta, this,
            [this](const QStringList& ids, const QVector<double>& d) { onPreview(ids, d); });
    connect(&m_ctx.registration(), &core::RegistrationManager::previewCleared, this, [this] { m_prevActive = false; requestRender(); });
    syncFields();
    loadFromView();
}

VerticalSectionWindow::~VerticalSectionWindow()
{
    m_seq->fetch_add(1);          // laufende Berechnung abbrechen
}

QPointF VerticalSectionWindow::toScreen(double u, double z) const
{
    return QPointF((u - m_cu) * m_scale + width() * 0.5, height() * 0.5 - (z - m_cz) * m_scale);
}

QPointF VerticalSectionWindow::toPlane(const QPointF& s) const
{
    return QPointF((s.x() - width() * 0.5) / m_scale + m_cu, m_cz - (s.y() - height() * 0.5) / m_scale);
}

void VerticalSectionWindow::syncFields()
{
    const core::Section* s = m_ctx.sections().find(m_id);
    if (!s)
        return;
    m_updating = true;
    const auto& cs = m_ctx.coordinateSystems().active();
    const auto lc = m_ctx.coordinateSystems().toLocal(s->cx, s->cy, 0.0);
    m_cxS->setValue(lc[0]); m_cyS->setValue(lc[1]);
    double az = std::fmod(s->azimuth - cs.yawDeg, 360.0);
    m_azS->setValue(az);
    m_wS->setValue(s->width);
    m_lenS->setValue(s->u1 - s->u0);
    m_z0S->setValue(s->z0 - cs.oz); m_z1S->setValue(s->z1 - cs.oz);
    m_updating = false;
    setWindowTitle(QStringLiteral("%1 – senkrecht, %2°").arg(s->name).arg(az, 0, 'f', 1));
    if (auto* dock = qobject_cast<QDockWidget*>(parentWidget()))
        dock->setWindowTitle(windowTitle());
}

void VerticalSectionWindow::setSection(const QString& id)
{
    if (id == m_id || !m_ctx.sections().find(id))
        return;
    m_id = id;
    m_haveKey = false;
    m_fitted = false;                                    // Ansicht auf den neuen Schnitt einpassen
    syncFields();
    if (auto* dock = qobject_cast<QDockWidget*>(parentWidget()))
        dock->setWindowTitle(windowTitle());
    loadFromView();
}

void VerticalSectionWindow::onSectionChanged()
{
    if (!m_ctx.sections().find(m_id)) {                  // Schnitt wurde geloescht
        if (QWidget* top = window())
            top->close();
        return;
    }
    syncFields();
    // Nur neu rechnen, wenn sich die Lage oder Groesse des Schnitts geaendert hat (Ein-/Ausblenden und Umbenennen aendern das Bild nicht)
    if (const core::Section* s = m_ctx.sections().find(m_id)) {
        core::Section key = *s;
        key.visible = true;
        key.name.clear();
        if (m_haveKey && key == m_lastKey)
            return;
        m_lastKey = key;
        m_haveKey = true;
    }
    requestRender();
}

void VerticalSectionWindow::onSectionMoving()
{
    syncFields();
    requestRender();
}

void VerticalSectionWindow::loadFromView()
{
    m_chunk = m_provider ? m_provider() : nullptr;
    m_snapT.clear();
    const auto& stations = m_ctx.stations().stations();
    for (size_t i = 0; i < stations.size(); ++i)
        m_snapT[i] = stations[i].scanIds.isEmpty() ? base::Matrix4d::Identity() : m_ctx.transforms().get(stations[i].scanIds.first());
    m_iLo = 0.f; m_iSpan = 1.f;
    if (m_chunk && m_chunk->intensity.size() == m_chunk->pointCount() && !m_chunk->intensity.empty()) {
        float lo = 1e30f, hi = -1e30f;
        for (float v : m_chunk->intensity) { lo = std::min(lo, v); hi = std::max(hi, v); }
        m_iLo = lo; m_iSpan = std::max(hi - lo, 1e-6f);
    }
    recomputeDelta();
    m_loading = false;
    if (!m_fitted && m_chunk) {
        fitView();
        m_fitted = true;
    }
    updateInfo();
    requestRender();
}

// Lageaenderung je Standpunkt seit dem Laden: now * snap^-1 (die Punkte der Ansicht haben die Lage von damals)
void VerticalSectionWindow::recomputeDelta()
{
    const auto& stations = m_ctx.stations().stations();
    m_delta.assign(stations.size(), {});
    m_hasDelta.assign(stations.size(), 0);
    for (size_t i = 0; i < stations.size(); ++i) {
        if (stations[i].scanIds.isEmpty() || !m_snapT.count(i))
            continue;
        const base::Matrix4d now = m_ctx.transforms().get(stations[i].scanIds.first());
        const base::Matrix4d D = now * m_snapT[i].inverse();
        if ((D - base::Matrix4d::Identity()).cwiseAbs().maxCoeff() < 1e-12)
            continue;
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 4; ++c)
                m_delta[i][static_cast<size_t>(r * 4 + c)] = D(r, c);
        m_hasDelta[i] = 1;
    }
}

void VerticalSectionWindow::onRegistrationApplied()
{
    recomputeDelta();
    m_prevActive = false;
    requestRender();
}

void VerticalSectionWindow::onPreview(const QStringList& scanIds, const QVector<double>& d)
{
    if (d.size() != 16)
        return;
    m_prevStations.clear();
    for (const QString& sid : scanIds)
        if (const core::ScanStation* s = m_ctx.stations().stationOfScan(sid))
            m_prevStations.insert(s->internalId);
    for (int k = 0; k < 16; ++k)
        m_prevD[static_cast<size_t>(k)] = d[k];
    m_prevActive = !m_prevStations.empty();
    requestRender();
}

void VerticalSectionWindow::requestRender()
{
    if (!m_renderTimer.isActive())
        m_renderTimer.start();
}

QString VerticalSectionWindow::stationName(size_t idx) const
{
    const auto& stations = m_ctx.stations().stations();
    if (idx >= stations.size())
        return QStringLiteral("?");
    const core::ScanStation& st = stations[idx];
    QString name;
    if (!st.scanIds.isEmpty())
        if (const core::PointCloudDataset* d = m_ctx.data().dataset(st.scanIds.first()))
            name = d->displayName;
    if (name.isEmpty())
        name = st.sourceName.isEmpty() ? st.internalId : st.sourceName;
    return name;
}

void VerticalSectionWindow::startRender()
{
    pc::core::PerfScope perf("Vertikalschnitt-Fenster: Auftrag starten (GUI)");
    const core::Section* sec = m_ctx.sections().find(m_id);
    if (!sec || width() < 8 || height() < 8)
        return;
    const quint64 seq = m_seq->fetch_add(1) + 1;
    auto snap = std::make_shared<Snapshot>();
    Snapshot& S = *snap;
    S.cx = sec->cx; S.cy = sec->cy; S.az = sec->azimuth * kPi / 180.0;
    S.u0 = sec->u0; S.u1 = sec->u1; S.z0 = sec->z0; S.z1 = sec->z1; S.w = sec->width;
    S.mode = m_mode->currentIndex();
    S.flip = m_flipC->isChecked();
    S.scale = m_scale; S.cu = m_cu; S.cz = m_cz;
    S.W = width(); S.H = height();
    const auto& stations = m_ctx.stations().stations();
    S.delta.assign(stations.size(), {});
    S.hasDelta.assign(stations.size(), 0);
    for (size_t i = 0; i < stations.size(); ++i) {
        S.scanRgb.push_back(scanColor(static_cast<int>(i)).rgb());
        bool vis = stations[i].scanIds.isEmpty();
        for (const QString& id : stations[i].scanIds)
            if (const core::PointCloudDataset* d = m_ctx.data().dataset(id))
                vis = vis || d->visible;
        S.vis.push_back(vis ? 1 : 0);
        // Lageaenderung seit dem Laden (und die Vorschau eines gerade gezogenen Scans)
        base::Matrix4d D = base::Matrix4d::Identity();
        bool any = false;
        if (i < m_hasDelta.size() && m_hasDelta[i]) {
            for (int r = 0; r < 3; ++r)
                for (int c = 0; c < 4; ++c)
                    D(r, c) = m_delta[i][static_cast<size_t>(r * 4 + c)];
            any = true;
        }
        if (m_prevActive && m_prevStations.count(stations[i].internalId)) {
            base::Matrix4d P;
            for (int r = 0; r < 4; ++r)
                for (int c = 0; c < 4; ++c)
                    P(r, c) = m_prevD[static_cast<size_t>(r * 4 + c)];
            D = P * D;
            any = true;
        }
        if (any) {
            for (int r = 0; r < 3; ++r)
                for (int c = 0; c < 4; ++c)
                    S.delta[i][static_cast<size_t>(r * 4 + c)] = D(r, c);
            S.hasDelta[i] = 1;
        }
    }
    const std::shared_ptr<const core::PointCloudChunk> chunk = m_chunk;
    if (!chunk || chunk->pointCount() == 0) {
        m_image = QImage();
        m_shown = 0;
        updateInfo();
        update();
        return;
    }
    m_loading = true;
    update();
    QPointer<VerticalSectionWindow> self(this);
    const auto seqPtr = m_seq;
    const float iLo = m_iLo, iSpan = m_iSpan;
    QThreadPool::globalInstance()->start([self, seqPtr, seq, snap, chunk, iLo, iSpan] {
        const Snapshot& S = *snap;
        QImage img(S.W, S.H, QImage::Format_RGB32);
        img.fill(QColor(24, 26, 30));
        QRgb* bits = reinterpret_cast<QRgb*>(img.bits());
        const int stride = img.bytesPerLine() / 4;
        const size_t n = chunk->pointCount();
        const bool haveInt = chunk->intensity.size() == n;
        const bool haveRgb = chunk->rgb.size() == chunk->xyz.size();
        const bool haveSt = chunk->stationIdx.size() == n;
        const double tx = std::cos(S.az), ty = std::sin(S.az), nx = -ty, ny = tx;
        const double zr = std::max(0.5 * S.w, 1e-6);
        const double ox = chunk->origin[0], oy = chunk->origin[1], oz = chunk->origin[2];
        const bool big = S.scale > 12.0;                         // stark vergroessert: 2 x 2 Pixel je Punkt
        std::atomic<qint64> shownTotal{0};
        auto work = [&](size_t a, size_t b) {
            qint64 shown = 0;
            for (size_t i = a; i < b; ++i) {
                if (((i - a) & 0xFFFFF) == 0 && seqPtr->load() != seq)
                    return;
                const uint32_t st = haveSt ? chunk->stationIdx[i] : 0;
                double wx = ox + chunk->xyz[3 * i], wy = oy + chunk->xyz[3 * i + 1], wz = oz + chunk->xyz[3 * i + 2];
                if (st < S.hasDelta.size() && S.hasDelta[st]) {
                    const auto& d = S.delta[st];
                    const double x = d[0] * wx + d[1] * wy + d[2] * wz + d[3];
                    const double y = d[4] * wx + d[5] * wy + d[6] * wz + d[7];
                    const double z = d[8] * wx + d[9] * wy + d[10] * wz + d[11];
                    wx = x; wy = y; wz = z;
                }
                const double dx = wx - S.cx, dy = wy - S.cy;
                const double v = dx * nx + dy * ny;
                if (v > zr || v < -zr)
                    continue;
                const double u = dx * tx + dy * ty;
                if (u < S.u0 || u > S.u1 || wz < S.z0 || wz > S.z1)
                    continue;
                if (st < S.vis.size() && !S.vis[st])
                    continue;
                ++shown;
                const double du = S.flip ? -u : u;
                const int px = static_cast<int>(std::lround((du - S.cu) * S.scale + S.W * 0.5));
                const int py = static_cast<int>(std::lround(S.H * 0.5 - (wz - S.cz) * S.scale));
                if (px < 0 || py < 0 || px >= S.W - 1 || py >= S.H - 1)
                    continue;
                QRgb c;
                switch (S.mode) {
                case 0: c = st < S.scanRgb.size() ? S.scanRgb[st] : qRgb(200, 200, 200); break;
                case 1: {
                    const int g = haveInt ? static_cast<int>(std::clamp((chunk->intensity[i] - iLo) / iSpan, 0.f, 1.f) * 255.f) : 160;
                    c = qRgb(g, g, g);
                    break;
                }
                case 2: c = haveRgb ? qRgb(chunk->rgb[3 * i], chunk->rgb[3 * i + 1], chunk->rgb[3 * i + 2]) : qRgb(180, 180, 180); break;
                case 3: {
                    const double t = std::clamp((wz - S.z0) / std::max(S.z1 - S.z0, 1e-9), 0.0, 1.0);
                    c = QColor::fromHsvF((1.0 - t) * 0.7, 0.9, 1.0).rgb();
                    break;
                }
                default: {
                    const double t = std::clamp(0.5 + 0.5 * v / zr, 0.0, 1.0);
                    c = QColor::fromHsvF((1.0 - t) * 0.7, 0.9, 1.0).rgb();
                }
                }
                // Mehrere Threads schreiben in dasselbe Bild; bei gleichem Pixel gewinnt ein Punkt (die Farbe ist ein ganzes Wort)
                bits[static_cast<size_t>(py) * stride + px] = c;
                if (big) {
                    bits[static_cast<size_t>(py) * stride + px + 1] = c;
                    bits[static_cast<size_t>(py + 1) * stride + px] = c;
                    bits[static_cast<size_t>(py + 1) * stride + px + 1] = c;
                }
            }
            shownTotal += shown;
        };
        const unsigned hw = std::max(1u, std::thread::hardware_concurrency());
        const size_t nt = n < 400'000 ? 1 : std::min<size_t>(hw, 8);
        if (nt <= 1) {
            work(0, n);
        } else {
            std::vector<std::thread> th;
            const size_t per = (n + nt - 1) / nt;
            for (size_t t = 1; t < nt; ++t)
                th.emplace_back(work, std::min(n, t * per), std::min(n, (t + 1) * per));
            work(0, std::min(n, per));
            for (std::thread& t : th)
                t.join();
        }
        if (!self || seqPtr->load() != seq)
            return;
        const qint64 shown = shownTotal.load();
        QMetaObject::invokeMethod(self.data(), [self, img, seq, snap, shown] {
            if (!self || self->m_seq->load() != seq)
                return;
            self->m_image = img;
            self->m_imgCu = snap->cu; self->m_imgCz = snap->cz; self->m_imgScale = snap->scale;
            self->m_shown = shown;
            self->m_loading = false;
            self->updateInfo();
            self->update();
        }, Qt::QueuedConnection);
    });
}

void VerticalSectionWindow::fitView()
{
    const core::Section* s = m_ctx.sections().find(m_id);
    if (!s)
        return;
    const double len = std::max(s->u1 - s->u0, 0.01), hgt = std::max(s->z1 - s->z0, 0.01);
    const double um = 0.5 * (s->u0 + s->u1);
    m_cu = m_flipC && m_flipC->isChecked() ? -um : um;
    m_cz = 0.5 * (s->z0 + s->z1);
    int top = 0;
    for (QWidget* w : m_panels)
        if (w)
            top = std::max(top, w->geometry().bottom());
    if (top <= 0)
        top = 150;
    const double availW = std::max(100, width() - 60), availH = std::max(100, height() - top - 70);
    m_scale = std::clamp(std::min(availW / len, availH / hgt), 0.01, 20000.0);
    m_cz += 0.5 * (top - 10) / m_scale;                      // Fenster liegt unter den Werkzeugleisten
    requestRender();
}

// Laenge und Hoehe auf die Punkte in der Scheibe setzen
void VerticalSectionWindow::fitExtent()
{
    const core::Section* s = m_ctx.sections().find(m_id);
    if (!s || !m_chunk || m_chunk->pointCount() == 0)
        return;
    const auto& c = *m_chunk;
    const double tx = std::cos(s->azimuth * kPi / 180.0), ty = std::sin(s->azimuth * kPi / 180.0), nx = -ty, ny = tx;
    const double zr = 0.5 * s->width;
    const size_t n = c.pointCount(), step = std::max<size_t>(1, n / 3'000'000);
    double umin = 1e300, umax = -1e300, zmin = 1e300, zmax = -1e300;
    for (size_t i = 0; i < n; i += step) {
        const double wx = c.origin[0] + c.xyz[3 * i], wy = c.origin[1] + c.xyz[3 * i + 1], wz = c.origin[2] + c.xyz[3 * i + 2];
        const double dx = wx - s->cx, dy = wy - s->cy;
        if (std::fabs(dx * nx + dy * ny) > zr)
            continue;
        const double u = dx * tx + dy * ty;
        umin = std::min(umin, u); umax = std::max(umax, u);
        zmin = std::min(zmin, wz); zmax = std::max(zmax, wz);
    }
    if (umin > umax)
        return;
    const double mu = 0.02 * (umax - umin) + 0.05, mz = 0.02 * (zmax - zmin) + 0.05;
    m_ctx.sections().setVertical(m_id, s->cx, s->cy, s->azimuth, umin - mu, umax + mu, zmin - mz, zmax + mz, s->width);
    fitView();
}

void VerticalSectionWindow::updateInfo()
{
    const core::Section* s = m_ctx.sections().find(m_id);
    if (!s) {
        m_info->clear();
        return;
    }
    if (!m_chunk || m_chunk->pointCount() == 0) {
        m_info->setText(QStringLiteral("Die 3D-Ansicht zeigt keine Punkte. Scans einblenden und „Aus Ansicht“ drücken."));
        return;
    }
    m_info->setText(QStringLiteral("%1 Punkte in der Scheibe (Breite %2 m) · Blick in Richtung %3° · Quelle: Punkte der 3D-Ansicht (%4)%5")
                        .arg(QLocale().toString(m_shown)).arg(s->width, 0, 'f', 3).arg(std::fmod(s->azimuth + 90.0, 360.0), 0, 'f', 1)
                        .arg(QLocale().toString(static_cast<qint64>(m_chunk->pointCount())))
                        .arg(m_loading ? QStringLiteral(" · wird aktualisiert …") : QString()));
}

void VerticalSectionWindow::drawOverlay(QPainter& p)
{
    const core::Section* sec = m_ctx.sections().find(m_id);
    p.setRenderHint(QPainter::Antialiasing, false);
    const bool flip = m_flipC->isChecked();
    if (m_grid->isChecked() && sec) {
        const double step = niceStep(80.0 / m_scale);
        const QPointF a = toPlane(QPointF(0, height())), b = toPlane(QPointF(width(), 0));
        const double dmin = flip ? -sec->u1 : sec->u0;                  // Laenge wird vom linken Rand der Fläche aus gezaehlt
        QFont f = p.font(); f.setPointSizeF(8.0); p.setFont(f);
        for (double u = std::ceil((a.x() - dmin) / step) * step + dmin; u <= b.x(); u += step) {
            const double sx = toScreen(u, 0).x();
            p.setPen(QPen(QColor(255, 255, 255, 40), 1));
            p.drawLine(QPointF(sx, 0), QPointF(sx, height()));
            p.setPen(QColor(200, 200, 200, 170));
            p.drawText(QPointF(sx + 3, height() - 4), QString::number(u - dmin, 'f', step < 1 ? 2 : 0));
        }
        const double oz = m_ctx.coordinateSystems().active().oz;       // Hoehen im aktiven Koordinatensystem
        for (double z = std::ceil((a.y() - oz) / step) * step + oz; z <= b.y(); z += step) {
            const double sy = toScreen(0, z).y();
            p.setPen(QPen(QColor(255, 255, 255, 40), 1));
            p.drawLine(QPointF(0, sy), QPointF(width(), sy));
            p.setPen(QColor(200, 200, 200, 170));
            p.drawText(QPointF(4, sy - 3), QString::number(z - oz, 'f', step < 1 ? 2 : 0));
        }
    }
    if (sec) {                                                           // Grenzen des Schnitts
        const double d0 = flip ? -sec->u1 : sec->u0, d1 = flip ? -sec->u0 : sec->u1;
        const QPointF a = toScreen(d0, sec->z1), b = toScreen(d1, sec->z0);
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(QColor(240, 150, 40), 2, Qt::DashLine));
        p.drawRect(QRectF(a, b));
    }
    {   // Massstabsbalken
        const double len = niceStep(120.0 / m_scale);
        const double px = len * m_scale;
        const QPointF o(width() - px - 20, height() - 40);
        p.setPen(QPen(Qt::white, 3));
        p.drawLine(o, o + QPointF(px, 0));
        p.setPen(Qt::white);
        p.drawText(o + QPointF(0, -6), QStringLiteral("%1 m").arg(len, 0, 'g', 4));
    }
    if (m_mode->currentIndex() == 0) {                                    // Legende
        QFont f = p.font(); f.setPointSizeF(9.0); p.setFont(f);
        int y = 8;
        for (QWidget* w : m_panels)
            if (w)
                y = std::max(y, w->geometry().bottom() + 8);
        const int maxRows = std::max(1, (height() - y - 60) / 16);
        const size_t count = m_ctx.stations().stations().size();
        for (size_t i = 0; i < count && static_cast<int>(i) < maxRows; ++i) {
            p.fillRect(QRect(10, y, 12, 12), scanColor(static_cast<int>(i)));
            p.setPen(Qt::white);
            p.drawText(QPoint(28, y + 11), stationName(i));
            y += 16;
        }
    }
    if (m_cursorIn && sec) {
        const QPointF w = toPlane(m_cursor);
        const double dmin = flip ? -sec->u1 : sec->u0;
        p.setPen(Qt::white);
        p.drawText(QPointF(10, height() - 24), QStringLiteral("Länge %1 m   Höhe Z %2 m").arg(w.x() - dmin, 0, 'f', 3).arg(w.y(), 0, 'f', 3));
    }
}

void VerticalSectionWindow::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.fillRect(rect(), QColor(24, 26, 30));
    if (!m_image.isNull()) {                                              // Bild der letzten Berechnung, an die aktuelle Ansicht angepasst
        const double r = m_scale / m_imgScale;
        p.save();
        p.translate(width() * 0.5 * (1.0 - r) + (m_imgCu - m_cu) * m_scale, height() * 0.5 * (1.0 - r) - (m_imgCz - m_cz) * m_scale);
        p.scale(r, r);
        p.drawImage(0, 0, m_image);
        p.restore();
    }
    drawOverlay(p);
    if (m_cad)
        m_cad->paint(p, size());
    if (m_rubber) {
        const QRectF r = QRectF(m_rbStart, m_rbCur).normalized();
        p.setPen(QPen(QColor(255, 220, 90), 1.5, Qt::DashLine));
        p.setBrush(QColor(255, 200, 60, 40));
        p.drawRect(r);
        const QPointF a = toPlane(m_rbStart), b = toPlane(m_rbCur);
        p.setPen(Qt::white);
        p.drawText(r.bottomRight() + QPointF(6, 14), QStringLiteral("%1 × %2 m").arg(std::fabs(b.x() - a.x()), 0, 'f', 2).arg(std::fabs(b.y() - a.y()), 0, 'f', 2));
    }
    if (m_loading) {
        QFont f = p.font(); f.setPointSizeF(9.0); p.setFont(f);
        const QString msg = QStringLiteral("Wird aktualisiert …");
        int top = 40;
        for (QWidget* w : m_panels)
            if (w)
                top = std::max(top, w->geometry().bottom() + 12);
        const QRect box = p.fontMetrics().boundingRect(msg).adjusted(-8, -4, 8, 4).translated(width() - p.fontMetrics().horizontalAdvance(msg) - 30, top);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0, 0, 0, 170));
        p.drawRoundedRect(box, 5, 5);
        p.setPen(QColor(255, 220, 90));
        p.drawText(box, Qt::AlignCenter, msg);
    }
}

void VerticalSectionWindow::resizeEvent(QResizeEvent*)
{
    requestRender();
}

void VerticalSectionWindow::mousePressEvent(QMouseEvent* e)
{
    if (m_cad && m_cad->mousePress(e))
        return;
    if (e->button() != Qt::LeftButton && e->button() != Qt::MiddleButton)
        return;
    m_dragLast = e->position();
    if (e->button() == Qt::LeftButton && (m_frameBtn->isChecked() || (e->modifiers() & Qt::ShiftModifier))) {
        m_rubber = true;
        m_rbStart = m_rbCur = e->position();
    } else {
        m_dragging = true;
        setCursor(Qt::ClosedHandCursor);
    }
}

void VerticalSectionWindow::mouseMoveEvent(QMouseEvent* e)
{
    m_cursor = e->position();
    m_cursorIn = true;
    if (m_cad)
        m_cad->mouseMove(e);
    if (m_rubber) {
        m_rbCur = e->position();
    } else if (m_dragging) {
        const QPointF d = e->position() - m_dragLast;
        m_dragLast = e->position();
        m_cu -= d.x() / m_scale;
        m_cz += d.y() / m_scale;
        requestRender();
    }
    update();
}

void VerticalSectionWindow::mouseReleaseEvent(QMouseEvent* e)
{
    if (m_cad && m_cad->mouseRelease(e))
        return;
    if (m_rubber) {
        m_rubber = false;
        const QPointF a = toPlane(m_rbStart), b = toPlane(e->position());
        const core::Section* s = m_ctx.sections().find(m_id);
        if (s && std::fabs(b.x() - a.x()) > 0.05 && std::fabs(b.y() - a.y()) > 0.05) {
            double d0 = std::min(a.x(), b.x()), d1 = std::max(a.x(), b.x());
            if (m_flipC->isChecked()) {
                const double t = d0;
                d0 = -d1; d1 = -t;
            }
            m_ctx.sections().setVertical(m_id, s->cx, s->cy, s->azimuth, d0, d1, std::min(a.y(), b.y()), std::max(a.y(), b.y()), s->width);
        }
        m_frameBtn->setChecked(false);
        update();
        return;
    }
    if (m_dragging) {
        m_dragging = false;
        setCursor(m_frameBtn->isChecked() ? Qt::CrossCursor : Qt::ArrowCursor);
    }
}

void VerticalSectionWindow::wheelEvent(QWheelEvent* e)
{
    const double f = std::pow(1.2, e->angleDelta().y() / 120.0);
    const QPointF pos = m_ctx.settings().boolValue(QStringLiteral("section/zoomToCursor")) ? e->position() : QPointF(width() * 0.5, height() * 0.5);
    const QPointF pl = toPlane(pos);
    m_scale = std::clamp(m_scale * f, 0.01, 50000.0);
    m_cu = pl.x() - (pos.x() - width() * 0.5) / m_scale;
    m_cz = pl.y() + (pos.y() - height() * 0.5) / m_scale;
    requestRender();
    update();
}

void VerticalSectionWindow::mouseDoubleClickEvent(QMouseEvent* e)
{
    if (m_cad && m_cad->mouseDoubleClick(e))
        return;
    fitView();
}

void VerticalSectionWindow::keyPressEvent(QKeyEvent* e)
{
    if (m_cad && m_cad->keyPress(e)) {
        e->accept();
        return;
    }
    QWidget::keyPressEvent(e);
}

// Punkte der Scheibe im Rechteck (Ebene: u in Anzeigerichtung, Hoehe), relativ zu origin, fuer die automatische Linienerkennung
void VerticalSectionWindow::collectPlane(const QRectF& rect, const QPointF& origin, std::vector<float>& xy) const
{
    xy.clear();
    const core::Section* sec = m_ctx.sections().find(m_id);
    const std::shared_ptr<const core::PointCloudChunk> chunk = m_chunk;
    if (!sec || !chunk || chunk->pointCount() == 0)
        return;
    const size_t n = chunk->pointCount();
    const bool haveSt = chunk->stationIdx.size() == n;
    const double az = sec->azimuth * kPi / 180.0;
    const double tx = std::cos(az), ty = std::sin(az), nx = -ty, ny = tx;
    const double zr = std::max(0.5 * sec->width, 1e-6);
    const bool flip = m_flipC->isChecked();
    const auto& stations = m_ctx.stations().stations();
    std::vector<char> vis(stations.size(), 1);
    for (size_t i = 0; i < stations.size(); ++i) {
        bool v = stations[i].scanIds.isEmpty();
        for (const QString& id : stations[i].scanIds)
            if (const core::PointCloudDataset* d = m_ctx.data().dataset(id))
                v = v || d->visible;
        vis[i] = v ? 1 : 0;
    }
    const double ox = chunk->origin[0], oy = chunk->origin[1], oz = chunk->origin[2];
    const size_t stride = std::max<size_t>(1, n / 40'000'000);
    for (size_t i = 0; i < n; i += stride) {
        const uint32_t st = haveSt ? chunk->stationIdx[i] : 0;
        double wx = ox + chunk->xyz[3 * i], wy = oy + chunk->xyz[3 * i + 1], wz = oz + chunk->xyz[3 * i + 2];
        if (st < m_hasDelta.size() && m_hasDelta[st]) {
            const auto& d = m_delta[st];
            const double x = d[0] * wx + d[1] * wy + d[2] * wz + d[3];
            const double y = d[4] * wx + d[5] * wy + d[6] * wz + d[7];
            const double z = d[8] * wx + d[9] * wy + d[10] * wz + d[11];
            wx = x; wy = y; wz = z;
        }
        const double dx = wx - sec->cx, dy = wy - sec->cy;
        const double v = dx * nx + dy * ny;
        if (v > zr || v < -zr)
            continue;
        const double u = dx * tx + dy * ty;
        if (u < sec->u0 || u > sec->u1 || wz < sec->z0 || wz > sec->z1)
            continue;
        if (st < vis.size() && !vis[st])
            continue;
        const double du = flip ? -u : u;
        if (du < rect.left() || du > rect.right() || wz < rect.top() || wz > rect.bottom())
            continue;
        xy.push_back(static_cast<float>(du - origin.x()));
        xy.push_back(static_cast<float>(wz - origin.y()));
    }
}

void VerticalSectionWindow::leaveEvent(QEvent*)
{
    m_cursorIn = false;
    update();
}

}  // namespace pcviewer
