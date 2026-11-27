#include "TargetListWindow.h"
#include <pc/core/ApplicationContext.h>
#include <pc/core/IWindowHost.h>
#include <pc/core/PointCloudDataset.h>
#include <pc/core/ProgressSink.h>
#include <pc/core/TargetManager.h>
#include <pc/core/TargetMatching.h>
#include <QBrush>
#include <QCheckBox>
#include <QDoubleSpinBox>
#include <QColor>
#include <QFont>
#include <QSet>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QIcon>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QShortcut>
#include <QItemSelectionModel>
#include <QPixmap>
#include <QScrollBar>
#include <QPointer>
#include <QPushButton>
#include <QTableWidget>
#include <QTimer>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <memory>

using namespace pc;

namespace pcviewer {

namespace {

constexpr int kThumb = 160;      // Kantenlaenge der Ausschnitte (Pixel)

enum Col { ColScan, ColNr, ColSuggest, ColRgb, ColInt, ColId, ColStation, ColRange, ColScore, ColMethod, ColDev, ColPlane, ColKind, ColCount };

struct Source {
    std::vector<std::shared_ptr<core::PointCloudChunk>> chunks;
    std::shared_ptr<core::OctreeFile> octree;
};

struct Crop {
    bool ok = false;
    bool hasRgb = false;
    QImage rgb, intensity;
};

// Ausschnitt um ein Ziel aus den Scanpunkten: Blick vom Scanner zum Ziel, waagerechte Bildachse, Ausschnitt halfW Meter
// vom Mittelpunkt nach jeder Seite. Je Pixel gewinnt der naechste Punkt in einer Schicht um das Ziel; kleine Luecken werden gefuellt.
Crop computeCrop(const Source& src, const double c[3], double halfW)
{
    Crop out;
    const int N = kThumb;
    double v[3] = {c[0], c[1], c[2]};
    double len = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    if (len < 1e-6) { v[0] = 1; v[1] = v[2] = 0; len = 1; }
    for (double& x : v) x /= len;
    double up0[3] = {0, 0, 1};
    if (std::abs(v[2]) > 0.98) { up0[1] = 1; up0[2] = 0; }
    double r[3] = {v[1] * up0[2] - v[2] * up0[1], v[2] * up0[0] - v[0] * up0[2], v[0] * up0[1] - v[1] * up0[0]};
    const double rl = std::sqrt(r[0] * r[0] + r[1] * r[1] + r[2] * r[2]);
    for (double& x : r) x /= rl;
    const double u[3] = {r[1] * v[2] - r[2] * v[1], r[2] * v[0] - r[0] * v[2], r[0] * v[1] - r[1] * v[0]};

    const double slab = 0.25;
    const double R = halfW * 1.5 + slab + 0.1;
    const float nan = std::numeric_limits<float>::quiet_NaN();
    std::vector<float> depth(static_cast<size_t>(N) * N, std::numeric_limits<float>::max());
    std::vector<uint8_t> rgb(static_cast<size_t>(N) * N * 3, 0);
    std::vector<float> inten(static_cast<size_t>(N) * N, nan);
    std::vector<uint8_t> have(static_cast<size_t>(N) * N, 0);
    size_t used = 0;
    bool anyRgb = false, anyInt = false;

    auto addChunk = [&](const core::PointCloudChunk& ch) {
        const size_t n = ch.pointCount();
        const bool haveRgb = ch.rgb.size() == ch.xyz.size();
        const bool haveInt = ch.intensity.size() == n;
        for (size_t i = 0; i < n; ++i) {
            const double dx = ch.origin[0] + ch.xyz[3 * i] - c[0];
            const double dy = ch.origin[1] + ch.xyz[3 * i + 1] - c[1];
            const double dz = ch.origin[2] + ch.xyz[3 * i + 2] - c[2];
            if (std::abs(dx) > R || std::abs(dy) > R || std::abs(dz) > R)
                continue;
            const double z = dx * v[0] + dy * v[1] + dz * v[2];
            if (std::abs(z) > slab)
                continue;
            const double x = dx * r[0] + dy * r[1] + dz * r[2];
            const double y = dx * u[0] + dy * u[1] + dz * u[2];
            if (std::abs(x) >= halfW || std::abs(y) >= halfW)
                continue;
            const int px = std::clamp(static_cast<int>((x / halfW * 0.5 + 0.5) * N), 0, N - 1);
            const int py = std::clamp(static_cast<int>((0.5 - y / halfW * 0.5) * N), 0, N - 1);
            const size_t k = static_cast<size_t>(py) * N + px;
            if (static_cast<float>(z) >= depth[k])
                continue;
            depth[k] = static_cast<float>(z);
            have[k] = 1;
            if (haveRgb) {
                rgb[3 * k] = ch.rgb[3 * i]; rgb[3 * k + 1] = ch.rgb[3 * i + 1]; rgb[3 * k + 2] = ch.rgb[3 * i + 2];
                anyRgb = true;
            }
            inten[k] = haveInt ? ch.intensity[i] : nan;
            anyInt = anyInt || haveInt;
            ++used;
        }
    };
    for (const auto& ch : src.chunks)
        addChunk(*ch);
    if (src.octree) {
        const auto& nodes = src.octree->nodes();
        const base::Vec3d o = src.octree->origin();
        const double cl[3] = {c[0] - o[0], c[1] - o[1], c[2] - o[2]};
        std::vector<uint32_t> stack;
        if (!nodes.empty())
            stack.push_back(0);
        while (!stack.empty()) {
            const uint32_t id = stack.back();
            stack.pop_back();
            const auto& nd = nodes[id];
            const double reach = nd.half + R;
            if (std::abs(nd.center[0] - cl[0]) > reach || std::abs(nd.center[1] - cl[1]) > reach || std::abs(nd.center[2] - cl[2]) > reach)
                continue;
            if (nd.pointCount > 0)
                if (auto chunk = src.octree->readNode(id))
                    addChunk(*chunk);
            for (int32_t ch : nd.children)
                if (ch >= 0)
                    stack.push_back(static_cast<uint32_t>(ch));
        }
    }
    if (used == 0)
        return out;

    // Luecken fuellen (Mittel der Nachbarn)
    for (int it = 0; it < 4; ++it) {
        std::vector<uint8_t> have2 = have;
        std::vector<uint8_t> rgb2 = rgb;
        std::vector<float> int2 = inten;
        for (int y = 0; y < N; ++y)
            for (int x = 0; x < N; ++x) {
                const size_t k = static_cast<size_t>(y) * N + x;
                if (have[k])
                    continue;
                int cnt = 0, sr = 0, sg = 0, sb = 0, ci = 0;
                float si = 0;
                for (int dy = -1; dy <= 1; ++dy)
                    for (int dx = -1; dx <= 1; ++dx) {
                        const int xx = x + dx, yy = y + dy;
                        if (xx < 0 || yy < 0 || xx >= N || yy >= N)
                            continue;
                        const size_t kk = static_cast<size_t>(yy) * N + xx;
                        if (!have[kk])
                            continue;
                        ++cnt; sr += rgb[3 * kk]; sg += rgb[3 * kk + 1]; sb += rgb[3 * kk + 2];
                        if (!std::isnan(inten[kk])) { si += inten[kk]; ++ci; }
                    }
                if (cnt == 0)
                    continue;
                have2[k] = 1;
                rgb2[3 * k] = static_cast<uint8_t>(sr / cnt); rgb2[3 * k + 1] = static_cast<uint8_t>(sg / cnt); rgb2[3 * k + 2] = static_cast<uint8_t>(sb / cnt);
                int2[k] = ci ? si / static_cast<float>(ci) : nan;
            }
        have.swap(have2); rgb.swap(rgb2); inten.swap(int2);
    }

    out.ok = true;
    out.hasRgb = anyRgb;
    if (anyRgb) {
        out.rgb = QImage(N, N, QImage::Format_RGB888);
        for (int y = 0; y < N; ++y) {
            uchar* line = out.rgb.scanLine(y);
            for (int x = 0; x < N; ++x) {
                const size_t k = static_cast<size_t>(y) * N + x;
                for (int ch = 0; ch < 3; ++ch)
                    line[3 * x + ch] = have[k] ? rgb[3 * k + ch] : 40;
            }
        }
    }
    if (anyInt) {
        std::vector<float> vals;
        for (size_t k = 0; k < inten.size(); ++k)
            if (have[k] && !std::isnan(inten[k]))
                vals.push_back(inten[k]);
        if (!vals.empty()) {
            const size_t a = vals.size() * 2 / 100, b = std::min(vals.size() - 1, vals.size() * 98 / 100);
            std::nth_element(vals.begin(), vals.begin() + a, vals.end());
            const float lo = vals[a];
            std::nth_element(vals.begin(), vals.begin() + b, vals.end());
            const float hi = vals[b];
            const float span = std::max(hi - lo, 1e-6f);
            out.intensity = QImage(N, N, QImage::Format_Grayscale8);
            for (int y = 0; y < N; ++y) {
                uchar* line = out.intensity.scanLine(y);
                for (int x = 0; x < N; ++x) {
                    const size_t k = static_cast<size_t>(y) * N + x;
                    line[x] = (have[k] && !std::isnan(inten[k]))
                                  ? static_cast<uchar>(std::clamp((inten[k] - lo) / span, 0.f, 1.f) * 255.f)
                                  : 40;
                }
            }
        }
    }
    return out;
}

// Halbe Ausschnittbreite aus der Groesse der Vorlage (Papier mit Rand), sonst 15 cm.
double halfWidthFor(const core::TargetTemplate* t)
{
    double w = 0.45;
    if (t && t->squareM > 0)
        w = t->squareM * 6.0;        // 2 x 2 Felder plus breiter Rand (Umgebung sichtbar)
    return std::clamp(w, 0.2, 1.2) * 0.5;
}

QString signatureOf(const core::DetectedTarget& t, double halfW)
{
    return QStringLiteral("%1|%2|%3|%4|%5|%6").arg(t.scanId).arg(t.local[0], 0, 'f', 4).arg(t.local[1], 0, 'f', 4)
        .arg(t.local[2], 0, 'f', 4).arg(halfW, 0, 'f', 3).arg(t.id);
}

}  // namespace

TargetListWindow::TargetListWindow(core::ApplicationContext& ctx, QWidget* parent) : QWidget(parent), m_ctx(ctx)
{
    setWindowTitle(QStringLiteral("Zielpunkte"));
    resize(980, 640);
    auto* lay = new QVBoxLayout(this);
    m_info = new QLabel(this);
    m_info->setWordWrap(true);
    m_info->setVisible(false);
    lay->addWidget(m_info);

    auto* bar = new QHBoxLayout;
    m_onlyOpen = new QCheckBox(QStringLiteral("nur ohne Nummer"), this);
    m_onlySelected = new QCheckBox(QStringLiteral("nur gewählte Standpunkte"), this);
    m_onlyRecent = new QCheckBox(QStringLiteral("nur zuletzt erkannte Standpunkte"), this);
    m_onlyRecent->setVisible(false);
    m_radius = new QDoubleSpinBox(this);
    m_radius->setRange(0.05, 50.0); m_radius->setDecimals(2); m_radius->setSingleStep(0.25); m_radius->setValue(1.0);
    m_radius->setSuffix(QStringLiteral(" m"));
    m_radius->setToolTip(QStringLiteral("Ziele aus verschiedenen Scans, die im Projekt höchstens so weit auseinander liegen, gelten als dasselbe Ziel (Vorschläge für die Nummer)"));
    auto* acceptAll = new QPushButton(QStringLiteral("Vorschläge übernehmen"), this);
    acceptAll->setToolTip(QStringLiteral("Trägt alle angezeigten Vorschläge als Punktnummer ein"));
    auto* del = new QPushButton(QStringLiteral("Ausgewählte löschen"), this);
    del->setToolTip(QStringLiteral("Löscht die markierten Zielpunkte (Zeilen mit Strg/Umschalt markieren; Taste Entf). Nicht rückgängig zu machen."));
    auto* reload = new QPushButton(QStringLiteral("Ausschnitte neu berechnen"), this);
    reload->setToolTip(QStringLiteral("Berechnet alle Bildausschnitte neu aus den Scanpunkten"));
    bar->addWidget(m_onlyOpen);
    bar->addWidget(m_onlySelected);
    bar->addWidget(m_onlyRecent);
    bar->addStretch(1);
    bar->addWidget(new QLabel(QStringLiteral("Suchradius für Vorschläge:"), this));
    bar->addWidget(m_radius);
    bar->addWidget(acceptAll);
    bar->addWidget(del);
    bar->addWidget(reload);
    lay->addLayout(bar);

    m_table = new QTableWidget(this);
    m_table->setColumnCount(ColCount);
    m_table->setHorizontalHeaderLabels({QStringLiteral("Scan"), QStringLiteral("Nr"), QStringLiteral("Vorschlag"), QStringLiteral("RGB"), QStringLiteral("Intensität"),
                                        QStringLiteral("Ziel"), QStringLiteral("Standpunkt"), QStringLiteral("Entfernung [m]"),
                                        QStringLiteral("Eindeutigkeit"), QStringLiteral("Erkannt über"), QStringLiteral("Abweichung [mm]"),
                                        QStringLiteral("Ebene RMS [mm]"), QStringLiteral("Art")});
    m_table->horizontalHeaderItem(ColScan)->setToolTip(QStringLiteral("Klick wählt den Scan (Standpunkt) aus"));
    m_table->horizontalHeaderItem(ColNr)->setToolTip(QStringLiteral("Punktnummer des Zielpunkts; hier direkt eintragen. Enter springt zur nächsten Zeile."));
    m_table->horizontalHeaderItem(ColSuggest)->setToolTip(QStringLiteral("Nummer desselben Ziels aus einem anderen Scan (Lage im Projekt und Bildvergleich). Klick übernimmt sie."));
    m_table->horizontalHeaderItem(ColRgb)->setToolTip(QStringLiteral("Ausschnitt in Originalfarben; Klick öffnet die 360°-Ansicht am Ziel"));
    m_table->horizontalHeaderItem(ColInt)->setToolTip(QStringLiteral("Ausschnitt in Intensität; Klick öffnet die 360°-Ansicht am Ziel"));
    m_table->horizontalHeaderItem(ColScore)->setToolTip(QStringLiteral("Übereinstimmung mit der Vorlage (0 bis 1)"));
    m_table->horizontalHeaderItem(ColDev)->setToolTip(QStringLiteral("Abstand der Ergebnisse aus Punkten und Kamerabild"));
    m_table->setIconSize(QSize(kThumb, kThumb));
    m_table->verticalHeader()->setDefaultSectionSize(kThumb + 6);
    m_table->verticalHeader()->setVisible(false);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_table->setEditTriggers(QAbstractItemView::AllEditTriggers);
    m_table->setWordWrap(false);
    { QFont f = m_table->font(); f.setPointSizeF(f.pointSizeF() * 1.3); m_table->setFont(f); }
    m_table->horizontalHeader()->setStretchLastSection(true);
    lay->addWidget(m_table, 1);
    m_summary = new QLabel(this);
    lay->addWidget(m_summary);

    connect(m_table, &QTableWidget::cellClicked, this, &TargetListWindow::onCellClicked);
    connect(m_table, &QTableWidget::itemChanged, this, &TargetListWindow::onItemChanged);
    for (QCheckBox* cb : {m_onlyOpen, m_onlySelected, m_onlyRecent})
        connect(cb, &QCheckBox::toggled, this, [this] { refresh(); });
    connect(del, &QPushButton::clicked, this, [this] { deleteSelected(); });
    auto* delKey = new QShortcut(QKeySequence(Qt::Key_Delete), m_table);
    delKey->setContext(Qt::WidgetShortcut);
    connect(delKey, &QShortcut::activated, this, [this] { deleteSelected(); });
    m_table->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_table, &QWidget::customContextMenuRequested, this, [this](const QPoint& pos) {
        const int row = m_table->rowAt(pos.y());
        if (row >= 0 && !m_table->selectionModel()->isRowSelected(row, QModelIndex()))
            m_table->selectRow(row);
        QMenu menu(this);
        QAction* a = menu.addAction(QStringLiteral("Ausgewählte Zielpunkte löschen"));
        a->setEnabled(!m_table->selectionModel()->selectedRows().isEmpty());
        if (menu.exec(m_table->viewport()->mapToGlobal(pos)) == a)
            deleteSelected();
    });
    connect(m_radius, &QDoubleSpinBox::editingFinished, this, [this] { refresh(); });
    connect(acceptAll, &QPushButton::clicked, this, [this] {
        m_updating = true;
        for (auto it = m_suggestions.cbegin(); it != m_suggestions.cend(); ++it)
            m_ctx.targets().setTargetNumber(it.key(), it.value().number);
        m_updating = false;
        refresh();
    });
    connect(reload, &QPushButton::clicked, this, [this] { m_thumbs.clear(); refresh(); });
    connect(&ctx.targets(), &core::TargetManager::changed, this, [this] { if (!m_updating) refresh(); });
    connect(&ctx.data(), &core::DataManager::datasetRenamed, this, [this] { if (!m_updating) refresh(); });
    connect(&ctx.selection(), &core::SelectionManager::changed, this, [this] { if (m_onlySelected->isChecked()) refresh(); });
    refresh();
}

void TargetListWindow::setRecentStations(const QStringList& stationIds, const QString& info)
{
    m_recent = stationIds;
    m_info->setText(info);
    m_info->setVisible(!info.isEmpty());
    m_onlyRecent->setVisible(!stationIds.isEmpty());
    m_onlyRecent->blockSignals(true);
    m_onlyRecent->setChecked(!stationIds.isEmpty());
    m_onlyRecent->blockSignals(false);
    refresh();
}

void TargetListWindow::refresh()
{
    const QSet<QString> selected = m_ctx.selection().stations();
    const QSet<QString> recent(m_recent.begin(), m_recent.end());
    std::vector<core::DetectedTarget> list;
    for (const core::DetectedTarget& t : m_ctx.targets().targets()) {
        if (m_onlyOpen->isChecked() && !t.number.trimmed().isEmpty())
            continue;
        if (m_onlySelected->isChecked() && !selected.contains(t.stationId))
            continue;
        if (m_onlyRecent->isVisible() && m_onlyRecent->isChecked() && !recent.contains(t.stationId))
            continue;
        list.push_back(t);
    }
    std::stable_sort(list.begin(), list.end(), [](const core::DetectedTarget& a, const core::DetectedTarget& b) {
        if (a.scanId != b.scanId) return a.scanId < b.scanId;
        return a.id < b.id;
    });

    // fehlende Ausschnitte berechnen (Hintergrund, mit Abbrechen)
    struct Job { QString id, key; Source src; double c[3]; double halfW; Crop crop; };
    std::vector<Job> jobs;
    for (const core::DetectedTarget& t : list) {
        const double hw = halfWidthFor(m_ctx.targets().find(t.templateId));
        const QString key = signatureOf(t, hw);
        auto it = m_thumbs.find(t.id);
        if (it != m_thumbs.end() && it->key == key && it->done)
            continue;
        const core::PointCloudDataset* ds = m_ctx.data().dataset(t.scanId);
        Job j;
        j.id = t.id; j.key = key; j.halfW = hw;
        j.c[0] = t.local[0]; j.c[1] = t.local[1]; j.c[2] = t.local[2];
        if (ds) {
            j.src.chunks = ds->chunks;
            j.src.octree = ds->lodOctree();
        }
        jobs.push_back(std::move(j));
    }
    if (!jobs.empty() && m_ctx.windowHost()) {
        std::vector<char> finished(jobs.size(), 0);
        m_ctx.windowHost()->runWithProgress(QStringLiteral("Zielausschnitte berechnen"), [&](core::ProgressSink& p) {
            for (size_t i = 0; i < jobs.size() && !p.isCancelled(); ++i) {
                try {
                    jobs[i].crop = computeCrop(jobs[i].src, jobs[i].c, jobs[i].halfW);
                } catch (...) {
                }
                finished[i] = 1;
                p.report(static_cast<int>(100 * (i + 1) / jobs.size()));
            }
        });
        for (size_t i = 0; i < jobs.size(); ++i) {
            if (!finished[i])
                continue;
            Thumb th;
            th.key = jobs[i].key;
            th.rgb = jobs[i].crop.rgb;
            th.intensity = jobs[i].crop.intensity;
            th.done = true;
            m_thumbs.insert(jobs[i].id, th);
        }
    }

    // Vorschlaege fuer Nummern: dasselbe Ziel in einem anderen Scan (Lage im Projekt, Bildvergleich)
    m_suggestions.clear();
    {
        std::vector<core::TargetObservation> obs;
        for (const core::DetectedTarget& t : m_ctx.targets().targets()) {
            core::TargetObservation o;
            o.id = t.id.toStdString();
            o.scanId = t.scanId.toStdString();
            o.number = t.number.trimmed().toStdString();
            const base::Matrix4d T = m_ctx.transforms().get(t.scanId);
            for (int i = 0; i < 3; ++i)
                o.world[i] = T(i, 0) * t.local[0] + T(i, 1) * t.local[1] + T(i, 2) * t.local[2] + T(i, 3);
            const auto th = m_thumbs.constFind(t.id);
            if (th != m_thumbs.constEnd() && th->done && !th->intensity.isNull() && th->intensity.format() == QImage::Format_Grayscale8) {
                o.thumbSize = th->intensity.width();
                o.thumb.resize(static_cast<size_t>(o.thumbSize) * static_cast<size_t>(th->intensity.height()));
                for (int y = 0; y < th->intensity.height(); ++y)
                    std::copy(th->intensity.constScanLine(y), th->intensity.constScanLine(y) + th->intensity.width(),
                              o.thumb.begin() + static_cast<std::ptrdiff_t>(y) * th->intensity.width());
            }
            obs.push_back(std::move(o));
        }
        for (const auto& kv : core::suggestNumbers(obs, m_radius->value()))
            m_suggestions[QString::fromStdString(kv.first)] = {QString::fromStdString(kv.second.number), QString::fromStdString(kv.second.fromId),
                                                               kv.second.distance, kv.second.similarity};
    }

    // Tabelle fuellen; Position und Auswahl bleiben erhalten
    const int scrollV = m_table->verticalScrollBar()->value();
    QString curId;
    if (m_table->currentRow() >= 0)
        if (auto* it = m_table->item(m_table->currentRow(), ColId))
            curId = it->text();
    const int curCol = std::max(0, m_table->currentColumn());
    m_updating = true;
    m_table->setUpdatesEnabled(false);
    m_table->clearContents();
    m_table->setRowCount(static_cast<int>(list.size()));
    auto text = [&](int row, int col, const QString& s, bool editable = false, Qt::Alignment al = Qt::AlignCenter) {
        auto* it = new QTableWidgetItem(s);
        it->setFlags(editable ? (Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsEditable) : (Qt::ItemIsEnabled | Qt::ItemIsSelectable));
        it->setTextAlignment(al);
        m_table->setItem(row, col, it);
        return it;
    };
    for (int row = 0; row < static_cast<int>(list.size()); ++row) {
        const core::DetectedTarget& t = list[static_cast<size_t>(row)];
        const core::PointCloudDataset* ds = m_ctx.data().dataset(t.scanId);
        const QString scanText = ds && !ds->displayName.isEmpty() ? QStringLiteral("%1 (%2)").arg(t.scanId, ds->displayName) : t.scanId;
        auto* scanItem = text(row, ColScan, scanText);
        scanItem->setForeground(QColor(0x1a, 0x5f, 0xb4));
        QFont f = scanItem->font(); f.setUnderline(true); scanItem->setFont(f);
        scanItem->setToolTip(QStringLiteral("Klick wählt diesen Scan aus"));
        text(row, ColNr, t.number, true)->setToolTip(QStringLiteral("Punktnummer eintragen; Enter springt zur nächsten Zeile"));
        {
            auto* sg = text(row, ColSuggest, QString(), false, Qt::AlignCenter);
            const auto sit = m_suggestions.constFind(t.id);
            if (sit != m_suggestions.constEnd() && t.number.trimmed().isEmpty()) {
                sg->setText(QStringLiteral("→ %1").arg(sit->number));
                sg->setForeground(QColor(0x1a, 0x7f, 0x37));
                sg->setBackground(QColor(0xdd, 0xf5, 0xdd));
                QFont f = sg->font(); f.setBold(true); sg->setFont(f);
                sg->setToolTip(QStringLiteral("Vorschlag aus Ziel %1: Abstand %2 m%3. Klick übernimmt die Nummer.")
                                   .arg(sit->fromId).arg(sit->distance, 0, 'f', 2)
                                   .arg(sit->similarity >= 0 ? QStringLiteral(", Bildähnlichkeit %1").arg(sit->similarity, 0, 'f', 2) : QString()));
            }
        }
        const auto th = m_thumbs.constFind(t.id);
        for (int col : {static_cast<int>(ColRgb), static_cast<int>(ColInt)}) {
            auto* it = text(row, col, QString(), false, Qt::AlignCenter);
            const QImage* img = th != m_thumbs.constEnd() ? (col == ColRgb ? &th->rgb : &th->intensity) : nullptr;
            if (img && !img->isNull())
                it->setIcon(QIcon(QPixmap::fromImage(*img)));
            else
                it->setText(th == m_thumbs.constEnd() || !th->done ? QStringLiteral("…")
                            : (col == ColRgb ? QStringLiteral("keine Farbe") : QStringLiteral("keine Intensität")));
            it->setToolTip(QStringLiteral("Klick öffnet die 360°-Ansicht am Ziel"));
        }
        text(row, ColId, t.id);
        const core::ScanStation* st = m_ctx.stations().station(t.stationId);
        text(row, ColStation, st ? (st->sourceName.isEmpty() ? st->internalId : QStringLiteral("%1 (%2)").arg(st->internalId, st->sourceName)) : t.stationId);
        const Qt::Alignment ar = Qt::AlignCenter;
        text(row, ColRange, QString::number(t.rangeM, 'f', 1), false, ar);
        text(row, ColScore, t.isManual() ? QStringLiteral("–") : QString::number(t.score, 'f', 2), false, ar);
        text(row, ColMethod, t.isManual() ? QStringLiteral("von Hand")
                             : (t.byPoints && t.byCamera ? QStringLiteral("Punkte + Kamera") : t.byPoints ? QStringLiteral("Punkte") : t.byCamera ? QStringLiteral("Kamera") : QStringLiteral("–")));
        text(row, ColDev, t.deviationM >= 0 ? QString::number(t.deviationM * 1000.0, 'f', 1) : QStringLiteral("–"), false, ar);
        text(row, ColPlane, t.hasPlane ? QString::number(t.planeRmsM * 1000.0, 'f', 1) : QStringLiteral("–"), false, ar);
        text(row, ColKind, t.isManual() ? QStringLiteral("Passpunkt von Hand") : QStringLiteral("Zielmarke"));
        if (!t.id.isEmpty() && t.id == curId)
            m_table->setCurrentCell(row, curCol);
    }
    m_table->setColumnWidth(ColScan, 150);
    m_table->setColumnWidth(ColNr, 110);
    m_table->setColumnWidth(ColSuggest, 100);
    m_table->setColumnWidth(ColRgb, kThumb + 12);
    m_table->setColumnWidth(ColInt, kThumb + 12);
    m_table->setColumnWidth(ColId, 60);
    m_table->setColumnWidth(ColStation, 130);
    m_table->setColumnWidth(ColRange, 90);
    m_table->setColumnWidth(ColScore, 90);
    m_table->setColumnWidth(ColMethod, 110);
    m_table->setColumnWidth(ColDev, 100);
    m_table->setColumnWidth(ColPlane, 100);
    m_table->setUpdatesEnabled(true);
    m_table->verticalScrollBar()->setValue(scrollV);
    m_updating = false;
    markDuplicates();
    updateSummary();
}

void TargetListWindow::markDuplicates()
{
    // Gleiche Nummer zweimal im selben Scan: orange markieren
    std::map<QString, int> count;
    for (int r = 0; r < m_table->rowCount(); ++r) {
        const QString n = m_table->item(r, ColNr)->text().trimmed();
        if (!n.isEmpty())
            ++count[m_table->item(r, ColScan)->text() + QLatin1Char('|') + n];
    }
    m_updating = true;
    for (int r = 0; r < m_table->rowCount(); ++r) {
        auto* it = m_table->item(r, ColNr);
        const QString n = it->text().trimmed();
        const bool dup = !n.isEmpty() && count[m_table->item(r, ColScan)->text() + QLatin1Char('|') + n] > 1;
        it->setBackground(dup ? QBrush(QColor(255, 200, 120)) : (n.isEmpty() ? QBrush(QColor(255, 245, 190)) : QBrush()));
        it->setToolTip(dup ? QStringLiteral("Diese Nummer kommt im selben Scan mehrfach vor") : QStringLiteral("Punktnummer eintragen; Enter springt zur nächsten Zeile"));
    }
    m_updating = false;
}

void TargetListWindow::updateSummary()
{
    int open = 0;
    for (const core::DetectedTarget& t : m_ctx.targets().targets())
        if (t.number.trimmed().isEmpty())
            ++open;
    m_summary->setText(QStringLiteral("%1 von %2 Zielpunkten angezeigt, %3 ohne Nummer, %4 Vorschläge. Klick auf den Scan wählt ihn aus, Klick auf einen Ausschnitt öffnet die 360°-Ansicht.")
                           .arg(m_table->rowCount()).arg(m_ctx.targets().targets().size()).arg(open).arg(m_suggestions.size()));
}

void TargetListWindow::onCellClicked(int row, int col)
{
    auto* idItem = m_table->item(row, ColId);
    if (!idItem)
        return;
    const core::DetectedTarget* t = m_ctx.targets().findTarget(idItem->text());
    if (!t)
        return;
    if (col == ColScan) {
        m_ctx.selection().set(QSet<QString>{t->stationId});
    } else if (col == ColSuggest) {
        const auto sit = m_suggestions.constFind(t->id);
        if (sit != m_suggestions.constEnd() && t->number.trimmed().isEmpty()) {
            const QString id = t->id, nr = sit->number;
            QTimer::singleShot(0, this, [this, id, nr] { m_ctx.targets().setTargetNumber(id, nr); });
        }
    } else if (col == ColRgb || col == ColInt) {
        m_ctx.targets().requestPanorama(t->id);
    }
}

void TargetListWindow::deleteSelected()
{
    QStringList ids;
    for (const QModelIndex& ix : m_table->selectionModel()->selectedRows())
        if (auto* it = m_table->item(ix.row(), ColId))
            ids << it->text();
    ids.removeDuplicates();
    if (ids.isEmpty())
        return;
    const QString what = ids.size() == 1 ? QStringLiteral("den Zielpunkt %1").arg(ids.first()) : QStringLiteral("%1 Zielpunkte").arg(ids.size());
    if (QMessageBox::question(this, QStringLiteral("Zielpunkte löschen"), QStringLiteral("Soll %1 gelöscht werden? Das lässt sich nicht rückgängig machen.").arg(what),
                              QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes)
        return;
    m_updating = true;
    for (const QString& id : ids) {
        m_thumbs.remove(id);
        m_ctx.targets().removeTarget(id);
    }
    m_updating = false;
    refresh();
}

void TargetListWindow::onItemChanged(QTableWidgetItem* item)
{
    if (m_updating || !item || item->column() != ColNr)
        return;
    auto* idItem = m_table->item(item->row(), ColId);
    if (!idItem)
        return;
    QString nextId;
    if (item->row() + 1 < m_table->rowCount())
        if (auto* n = m_table->item(item->row() + 1, ColId))
            nextId = n->text();
    m_updating = true;                       // eigene Aenderung: setTargetNumber loest keinen Neuaufbau aus
    m_ctx.targets().setTargetNumber(idItem->text(), item->text().trimmed());
    m_updating = false;
    // Danach Tabelle (Vorschlaege) neu aufbauen und zur Nummer der naechsten Zeile springen
    QTimer::singleShot(0, this, [this, nextId] {
        refresh();
        if (nextId.isEmpty())
            return;
        for (int r = 0; r < m_table->rowCount(); ++r)
            if (auto* n = m_table->item(r, ColId); n && n->text() == nextId) {
                m_table->setCurrentCell(r, ColNr);
                m_table->editItem(m_table->item(r, ColNr));
                break;
            }
    });
}

}  // namespace pcviewer
