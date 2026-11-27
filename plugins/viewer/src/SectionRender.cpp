#include "SectionRender.h"
#include <pc/core/ApplicationContext.h>
#include <pc/core/DataManager.h>
#include <pc/core/Octree.h>
#include <pc/core/PointCloudDataset.h>
#include <pc/core/TransformationManager.h>
#include <QBuffer>
#include <QColor>
#include <QImage>
#include <QPainter>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <future>
#include <map>
#include <thread>

using namespace pc;

namespace pcviewer {

namespace {

constexpr size_t kBudgetTotal = 3'000'000;       // Punkte je Zustand (vorher/nachher) ueber alle Scans

struct Pts {
    double ox = 0, oy = 0;
    std::vector<float> x, y;
    std::vector<uint16_t> scan;
};

QColor scanColor(int i)
{
    const double h = std::fmod(i * 0.381966, 1.0);
    return QColor::fromHsvF(h, 0.85, (i % 2) ? 0.85 : 1.0);
}

double niceStep(double raw)
{
    const double e = std::pow(10.0, std::floor(std::log10(raw)));
    const double f = raw / e;
    return (f < 1.5 ? 1.0 : f < 3.5 ? 2.0 : f < 7.5 ? 5.0 : 10.0) * e;
}

struct Src {
    int index = 0;
    std::vector<std::shared_ptr<core::PointCloudChunk>> chunks;
    std::shared_ptr<core::OctreeFile> octree;
    base::Matrix4d T = base::Matrix4d::Identity();
};

// Scheibe eines Schnitts. Waagerecht: |z - z0| <= half (und Ausdehnung), Bildkoordinaten (x - ox, y - oy).
// Senkrecht: |v| <= half quer zur Ebene, u0 <= u <= u1 entlang der Linie, z0 <= z <= z1; Bildkoordinaten (u, z).
struct Slab {
    const core::Section* s = nullptr;
    double ox = 0, oy = 0, half = 0;
    double tx = 1, ty = 0, nx = 0, ny = 1;                 // senkrecht: Richtung der Linie und Normale

    bool vertical() const { return s->kind == 1; }
    bool test(double wx, double wy, double wz, float& a, float& b) const
    {
        if (vertical()) {
            const double dx = wx - s->cx, dy = wy - s->cy;
            const double u = dx * tx + dy * ty, v = dx * nx + dy * ny;
            if (std::fabs(v) > half || u < s->u0 || u > s->u1 || wz < s->z0 || wz > s->z1)
                return false;
            a = static_cast<float>(u); b = static_cast<float>(wz);
            return true;
        }
        if (std::fabs(wz - s->z) > half)
            return false;
        if (s->hasExtent && (wx < s->x0 || wx > s->x1 || wy < s->y0 || wy > s->y1))
            return false;
        a = static_cast<float>(wx - ox); b = static_cast<float>(wy - oy);
        return true;
    }
    // Kann ein Knoten (8 Eckpunkte, Weltkoordinaten) die Scheibe treffen?
    bool nodeMayHit(const double* X, const double* Y, const double* Z) const
    {
        if (vertical()) {
            double umin = 1e300, umax = -1e300, vmin = 1e300, vmax = -1e300, zmin = 1e300, zmax = -1e300;
            for (int k = 0; k < 8; ++k) {
                const double dx = X[k] - s->cx, dy = Y[k] - s->cy;
                const double u = dx * tx + dy * ty, v = dx * nx + dy * ny;
                umin = std::min(umin, u); umax = std::max(umax, u);
                vmin = std::min(vmin, v); vmax = std::max(vmax, v);
                zmin = std::min(zmin, Z[k]); zmax = std::max(zmax, Z[k]);
            }
            return !(vmax < -half || vmin > half || umax < s->u0 || umin > s->u1 || zmax < s->z0 || zmin > s->z1);
        }
        double zmin = 1e300, zmax = -1e300, xmin = 1e300, xmax = -1e300, ymin = 1e300, ymax = -1e300;
        for (int k = 0; k < 8; ++k) {
            zmin = std::min(zmin, Z[k]); zmax = std::max(zmax, Z[k]);
            xmin = std::min(xmin, X[k]); xmax = std::max(xmax, X[k]);
            ymin = std::min(ymin, Y[k]); ymax = std::max(ymax, Y[k]);
        }
        if (zmax < s->z - half || zmin > s->z + half)
            return false;
        return !(s->hasExtent && (xmax < s->x0 || xmin > s->x1 || ymax < s->y0 || ymin > s->y1));
    }
};

// Sammelt die Punkte der Scheibe eines Scans. Speicher: alle Punkte; Octree: Ebene fuer Ebene (grob zuerst), bis das Budget erreicht ist.
void collectSource(const Src& src, const Slab& slab, size_t budget, Pts& out)
{
    const auto& T = src.T;
    size_t taken = 0;
    auto add = [&](const core::PointCloudChunk& c) {
        const size_t n = c.pointCount();
        for (size_t i = 0; i < n; ++i) {
            const double lx = c.origin[0] + c.xyz[3 * i], ly = c.origin[1] + c.xyz[3 * i + 1], lz = c.origin[2] + c.xyz[3 * i + 2];
            const double wz = T(2, 0) * lx + T(2, 1) * ly + T(2, 2) * lz + T(2, 3);
            const double wx = T(0, 0) * lx + T(0, 1) * ly + T(0, 2) * lz + T(0, 3);
            const double wy = T(1, 0) * lx + T(1, 1) * ly + T(1, 2) * lz + T(1, 3);
            float a, b;
            if (!slab.test(wx, wy, wz, a, b))
                continue;
            out.x.push_back(a);
            out.y.push_back(b);
            out.scan.push_back(static_cast<uint16_t>(src.index));
            ++taken;
        }
    };
    for (const auto& ch : src.chunks)
        add(*ch);
    if (!src.octree)
        return;
    const auto& nodes = src.octree->nodes();
    if (nodes.empty())
        return;
    const base::Vec3d o = src.octree->origin();
    std::vector<uint32_t> level{0}, next;
    while (!level.empty() && taken < budget) {
        next.clear();
        for (uint32_t id : level) {
            const auto& nd = nodes[id];
            double X[8], Y[8], Z[8];
            for (int k = 0; k < 8; ++k) {
                const double lx = o[0] + nd.center[0] + ((k & 1) ? nd.half : -nd.half);
                const double ly = o[1] + nd.center[1] + ((k & 2) ? nd.half : -nd.half);
                const double lz = o[2] + nd.center[2] + ((k & 4) ? nd.half : -nd.half);
                X[k] = T(0, 0) * lx + T(0, 1) * ly + T(0, 2) * lz + T(0, 3);
                Y[k] = T(1, 0) * lx + T(1, 1) * ly + T(1, 2) * lz + T(1, 3);
                Z[k] = T(2, 0) * lx + T(2, 1) * ly + T(2, 2) * lz + T(2, 3);
            }
            if (!slab.nodeMayHit(X, Y, Z))
                continue;
            if (nd.pointCount > 0)
                if (auto chunk = src.octree->readNode(id))
                    add(*chunk);
            for (int32_t ch : nd.children)
                if (ch >= 0)
                    next.push_back(static_cast<uint32_t>(ch));
        }
        level.swap(next);
    }
}

Pts collectAll(const std::vector<Src>& srcs, const Slab& slab)
{
    const double ox = slab.ox, oy = slab.oy;
    std::vector<Pts> parts(srcs.size());
    const size_t perSrc = std::max<size_t>(300'000, kBudgetTotal / std::max<size_t>(1, srcs.size()));
    std::atomic<size_t> next{0};
    auto worker = [&] {
        for (;;) {
            const size_t k = next.fetch_add(1);
            if (k >= srcs.size())
                return;
            collectSource(srcs[k], slab, perSrc, parts[k]);
        }
    };
    const size_t nt = std::max<size_t>(1, std::min<size_t>(srcs.size(), std::thread::hardware_concurrency()));
    std::vector<std::future<void>> fut;
    for (size_t t = 1; t < nt; ++t)
        fut.push_back(std::async(std::launch::async, worker));
    worker();
    for (auto& f : fut)
        f.get();
    Pts all;
    all.ox = ox; all.oy = oy;
    for (Pts& p : parts) {
        all.x.insert(all.x.end(), p.x.begin(), p.x.end());
        all.y.insert(all.y.end(), p.y.begin(), p.y.end());
        all.scan.insert(all.scan.end(), p.scan.begin(), p.scan.end());
    }
    return all;
}

// Lage anderer Schnitte im Bild: Linie in Bildkoordinaten (wie view), optional mit Blickrichtungspfeil
struct Overlay {
    double x1 = 0, y1 = 0, x2 = 0, y2 = 0;
    QColor color;
    QString label;
    double arrowX = 0, arrowY = 0;                          // Blickrichtung (Bildkoordinaten), 0/0 = kein Pfeil
};

QByteArray draw(const Pts& P, const QRectF& view, int W, int H, size_t nScans, const std::vector<Overlay>& overlays = {})
{
    QImage img(W, H, QImage::Format_RGB32);
    img.fill(QColor(24, 26, 30));
    const double margin = 14.0;
    const double scale = std::min((W - 2 * margin) / std::max(view.width(), 1e-6), (H - 2 * margin) / std::max(view.height(), 1e-6));
    const double cx = view.center().x(), cy = view.center().y();
    auto sx = [&](double wx) { return (wx - cx) * scale + W * 0.5; };
    auto sy = [&](double wy) { return H * 0.5 - (wy - cy) * scale; };
    std::vector<QRgb> col(std::max<size_t>(nScans, 1));
    for (size_t i = 0; i < col.size(); ++i)
        col[i] = scanColor(static_cast<int>(i)).rgb();
    QRgb* bits = reinterpret_cast<QRgb*>(img.bits());
    const int stride = img.bytesPerLine() / 4;
    const bool big = P.x.size() < 2'000'000 || scale > 6.0;       // wenige Punkte: 2 x 2 Pixel
    for (size_t i = 0; i < P.x.size(); ++i) {
        const int px = static_cast<int>(std::lround(sx(P.ox + P.x[i]))), py = static_cast<int>(std::lround(sy(P.oy + P.y[i])));
        if (px < 0 || py < 0 || px >= W - 1 || py >= H - 1)
            continue;
        const QRgb c = P.scan[i] < col.size() ? col[P.scan[i]] : qRgb(200, 200, 200);
        bits[static_cast<size_t>(py) * stride + px] = c;
        if (big) {
            bits[static_cast<size_t>(py) * stride + px + 1] = c;
            bits[static_cast<size_t>(py + 1) * stride + px] = c;
            bits[static_cast<size_t>(py + 1) * stride + px + 1] = c;
        }
    }
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing, false);
    QFont f = p.font(); f.setPointSizeF(8.0); p.setFont(f);
    const double step = niceStep(90.0 / scale);
    p.setPen(QPen(QColor(255, 255, 255, 40), 1));
    for (double x = std::ceil((cx - W * 0.5 / scale) / step) * step; x <= cx + W * 0.5 / scale; x += step) {
        p.drawLine(QPointF(sx(x), 0), QPointF(sx(x), H));
        p.save(); p.setPen(QColor(200, 200, 200, 170)); p.drawText(QPointF(sx(x) + 3, H - 4), QString::number(x, 'f', step < 1 ? 2 : 0)); p.restore();
    }
    for (double y = std::ceil((cy - H * 0.5 / scale) / step) * step; y <= cy + H * 0.5 / scale; y += step) {
        p.drawLine(QPointF(0, sy(y)), QPointF(W, sy(y)));
        p.save(); p.setPen(QColor(200, 200, 200, 170)); p.drawText(QPointF(4, sy(y) - 3), QString::number(y, 'f', step < 1 ? 2 : 0)); p.restore();
    }
    for (const Overlay& o : overlays) {
        const QPointF a(sx(o.x1), sy(o.y1)), b(sx(o.x2), sy(o.y2));
        p.setPen(QPen(o.color, 3, Qt::DashLine));
        p.drawLine(a, b);
        p.setPen(QPen(o.color, 3));
        p.drawEllipse(a, 4, 4);
        p.drawEllipse(b, 4, 4);
        const QPointF mid = (a + b) * 0.5;
        if (o.arrowX != 0 || o.arrowY != 0) {              // Pfeil von der Linienmitte in Blickrichtung
            const double ax = o.arrowX, ay = -o.arrowY;     // Bild-y zeigt nach unten
            const double L = std::hypot(ax, ay);
            const QPointF d(ax / L, ay / L), nrm(-d.y(), d.x());
            const QPointF tip = mid + d * 34.0;
            p.drawLine(mid, tip);
            p.drawLine(tip, tip - d * 9.0 + nrm * 5.0);
            p.drawLine(tip, tip - d * 9.0 - nrm * 5.0);
        }
        QFont lf = p.font(); lf.setPointSizeF(9.0); lf.setBold(true); p.setFont(lf);
        const QRectF tr = p.fontMetrics().boundingRect(o.label).adjusted(-4, -2, 4, 2);
        QPointF at = a + QPointF(8, -8);
        at.setX(std::clamp(at.x(), 2.0, W - tr.width() - 2.0));
        at.setY(std::clamp(at.y(), tr.height() + 2.0, H - 4.0));
        p.fillRect(QRectF(at.x() - 2, at.y() - tr.height() + 2, tr.width(), tr.height()), QColor(0, 0, 0, 190));
        p.setPen(o.color.lighter(130));
        p.drawText(at, o.label);
        lf.setBold(false); lf.setPointSizeF(8.0); p.setFont(lf);
    }
    const double len = niceStep(140.0 / scale), px = len * scale;
    p.setPen(QPen(Qt::white, 3));
    p.drawLine(QPointF(W - px - 20, H - 30), QPointF(W - 20, H - 30));
    p.setPen(Qt::white);
    p.drawText(QPointF(W - px - 20, H - 36), QStringLiteral("%1 m").arg(len, 0, 'g', 4));
    p.end();
    QByteArray png;
    QBuffer buf(&png);
    buf.open(QIODevice::WriteOnly);
    img.save(&buf, "PNG");
    return png;
}

}  // namespace

bool renderSectionForReport(core::ApplicationContext& ctx, const QString& sectionId, const core::SectionManager::Transforms& before,
                            const core::SectionManager::Transforms& after, int width, int height, QByteArray& beforePng, QByteArray& afterPng)
{
    const core::Section* sp = ctx.sections().find(sectionId);
    if (!sp)
        return false;
    const core::Section sec = *sp;
    auto build = [&](const core::SectionManager::Transforms& tr) {
        std::map<QString, base::Matrix4d> over;
        for (const auto& kv : tr)
            over[kv.first] = kv.second;
        std::vector<Src> srcs;
        int idx = 0;
        for (const core::PointCloudDataset& ds : ctx.data().datasets()) {
            if (!ds.visible)
                continue;
            Src s;
            s.index = idx++;
            s.chunks = ds.chunks;
            s.octree = ds.lodOctree();
            const auto it = over.find(ds.datasetId);
            s.T = it != over.end() ? it->second : ctx.transforms().get(ds.datasetId);
            srcs.push_back(std::move(s));
        }
        return srcs;
    };
    const std::vector<Src> sa = build(after), sb = build(before);
    if (sa.empty())
        return false;
    Slab slab;
    slab.s = &sec;
    slab.half = 0.5 * sec.width;
    QRectF view;
    Pts pa, pb;
    auto collectBoth = [&] {                                 // vorher und nachher gleichzeitig sammeln
        auto fb = std::async(std::launch::async, [&] { return collectAll(sb, slab); });
        pa = collectAll(sa, slab);
        pb = fb.get();
    };
    if (sec.kind == 1) {
        const double a = sec.azimuth * 3.14159265358979323846 / 180.0;
        slab.tx = std::cos(a); slab.ty = std::sin(a);
        slab.nx = -std::sin(a); slab.ny = std::cos(a);
        collectBoth();
        if (pa.x.empty() && pb.x.empty())
            return false;
        view = QRectF(QPointF(sec.u0, sec.z0), QPointF(sec.u1, sec.z1)).normalized();     // u waagerecht, z nach oben
        if (view.width() < 0.1 || view.height() < 0.1)
            return false;
    } else {
        slab.ox = sec.hasExtent ? 0.5 * (sec.x0 + sec.x1) : sa[0].T(0, 3);
        slab.oy = sec.hasExtent ? 0.5 * (sec.y0 + sec.y1) : sa[0].T(1, 3);
        collectBoth();
        if (pa.x.empty() && pb.x.empty())
            return false;
        // Ausschnitt: eigene Ausdehnung, sonst Perzentile der Punkte (nachher), fuer beide Bilder gleich
        if (sec.hasExtent) {
            view = QRectF(QPointF(sec.x0, sec.y0), QPointF(sec.x1, sec.y1)).normalized();
        } else {
            const Pts& ref = pa.x.empty() ? pb : pa;
            std::vector<float> xs, ys;
            const size_t n = ref.x.size(), step = std::max<size_t>(1, n / 200000);
            for (size_t i = 0; i < n; i += step) { xs.push_back(ref.x[i]); ys.push_back(ref.y[i]); }
            std::sort(xs.begin(), xs.end());
            std::sort(ys.begin(), ys.end());
            const float x0 = xs[xs.size() * 5 / 1000], x1 = xs[std::min(xs.size() - 1, xs.size() * 995 / 1000)];
            const float y0 = ys[ys.size() * 5 / 1000], y1 = ys[std::min(ys.size() - 1, ys.size() * 995 / 1000)];
            const double w = std::max(1.0, double(x1 - x0)), h = std::max(1.0, double(y1 - y0));
            view = QRectF(slab.ox + x0 - 0.05 * w, slab.oy + y0 - 0.05 * h, w * 1.1, h * 1.1);
        }
    }
    // Lage der anderen Schnittart eintragen: senkrechte Schnittlinien im Grundriss, waagerechte Hoehen in der Seitenansicht
    std::vector<Overlay> ov;
    for (const core::Section& o : ctx.sections().sections()) {
        if (o.id == sec.id || o.kind == sec.kind)
            continue;
        if (sec.kind == 0) {                                // o ist senkrecht: Linie von u0 bis u1 im Grundriss
            const double a = o.azimuth * 3.14159265358979323846 / 180.0, tx = std::cos(a), ty = std::sin(a);
            Overlay l;
            l.x1 = o.cx + o.u0 * tx; l.y1 = o.cy + o.u0 * ty;
            l.x2 = o.cx + o.u1 * tx; l.y2 = o.cy + o.u1 * ty;
            l.color = QColor(255, 150, 40);
            l.label = QStringLiteral("%1 (%2°)").arg(o.name).arg(std::fmod(o.azimuth, 360.0), 0, 'f', 1);
            l.arrowX = -ty; l.arrowY = tx;                  // Blickrichtung = Normale
            ov.push_back(l);
        } else {                                            // o ist waagerecht: Hoehe als Linie ueber die Laenge der Ansicht
            Overlay l;
            l.x1 = sec.u0; l.y1 = o.z; l.x2 = sec.u1; l.y2 = o.z;
            l.color = QColor(80, 200, 255);
            l.label = QStringLiteral("%1 (Z = %2 m)").arg(o.name).arg(o.z, 0, 'f', 3);
            ov.push_back(l);
        }
    }
    afterPng = draw(pa, view, width, height, sa.size(), ov);
    beforePng = draw(pb, view, width, height, sb.size(), ov);
    return !afterPng.isEmpty() && !beforePng.isEmpty();
}

}  // namespace pcviewer
