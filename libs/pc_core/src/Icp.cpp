#include <pc/core/Icp.h>
#include "LinAlg.h"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cmath>
#include <numeric>
#include <unordered_map>

namespace pc::core::icp {

using bestfit::identity;
using bestfit::multiply;
using bestfit::transformPoint;

namespace {

constexpr double kPi = 3.14159265358979323846;
using P3 = std::array<double, 3>;

double dot(const P3& a, const P3& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
P3 cross(const P3& a, const P3& b) { return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}; }
P3 sub(const P3& a, const P3& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }

P3 rotate(const Mat4& m, const P3& v)
{
    return {m[0] * v[0] + m[1] * v[1] + m[2] * v[2], m[4] * v[0] + m[5] * v[1] + m[6] * v[2],
            m[8] * v[0] + m[9] * v[1] + m[10] * v[2]};
}

// Inverse einer starren Matrix
Mat4 inverseRigid(const Mat4& m)
{
    Mat4 r = identity();
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j)
            r[i * 4 + j] = m[j * 4 + i];
    for (int i = 0; i < 3; ++i)
        r[i * 4 + 3] = -(r[i * 4] * m[3] + r[i * 4 + 1] * m[7] + r[i * 4 + 2] * m[11]);
    return r;
}

// ---- k-d-Baum ---------------------------------------------------------------------------------------------

class KdTree {
public:
    void build(const std::vector<P3>* pts)
    {
        m_pts = pts;
        m_nodes.clear();
        std::vector<int> idx(pts->size());
        std::iota(idx.begin(), idx.end(), 0);
        m_nodes.reserve(pts->size());
        m_root = pts->empty() ? -1 : buildRec(idx, 0, static_cast<int>(idx.size()));
    }
    // Naechster Punkt innerhalb von radius; -1, wenn keiner
    int nearest(const P3& q, double radius, double* dist2 = nullptr) const
    {
        double best = radius * radius;
        int bi = -1;
        nearestRec(m_root, q, best, bi);
        if (dist2 && bi >= 0)
            *dist2 = best;
        return bi;
    }
    void radius(const P3& q, double r, std::vector<int>& out) const
    {
        out.clear();
        radiusRec(m_root, q, r * r, out);
    }

private:
    struct Node {
        int left = -1, right = -1, point = 0, axis = 0;
    };
    int buildRec(std::vector<int>& idx, int lo, int hi)
    {
        if (lo >= hi)
            return -1;
        double mn[3] = {1e300, 1e300, 1e300}, mx[3] = {-1e300, -1e300, -1e300};
        for (int i = lo; i < hi; ++i)
            for (int k = 0; k < 3; ++k) {
                mn[k] = std::min(mn[k], (*m_pts)[idx[i]][k]);
                mx[k] = std::max(mx[k], (*m_pts)[idx[i]][k]);
            }
        int axis = 0;
        for (int k = 1; k < 3; ++k)
            if (mx[k] - mn[k] > mx[axis] - mn[axis])
                axis = k;
        const int mid = (lo + hi) / 2;
        std::nth_element(idx.begin() + lo, idx.begin() + mid, idx.begin() + hi,
                         [&](int a, int b) { return (*m_pts)[a][axis] < (*m_pts)[b][axis]; });
        const int me = static_cast<int>(m_nodes.size());
        m_nodes.push_back({});
        m_nodes[me].point = idx[mid];
        m_nodes[me].axis = axis;
        const int l = buildRec(idx, lo, mid);
        const int r = buildRec(idx, mid + 1, hi);
        m_nodes[me].left = l;
        m_nodes[me].right = r;
        return me;
    }
    void nearestRec(int n, const P3& q, double& best, int& bi) const
    {
        if (n < 0)
            return;
        const Node& nd = m_nodes[n];
        const P3& p = (*m_pts)[nd.point];
        const double dx = q[0] - p[0], dy = q[1] - p[1], dz = q[2] - p[2];
        const double d2 = dx * dx + dy * dy + dz * dz;
        if (d2 < best) {
            best = d2;
            bi = nd.point;
        }
        const double diff = q[nd.axis] - p[nd.axis];
        nearestRec(diff < 0 ? nd.left : nd.right, q, best, bi);
        if (diff * diff < best)
            nearestRec(diff < 0 ? nd.right : nd.left, q, best, bi);
    }
    void radiusRec(int n, const P3& q, double r2, std::vector<int>& out) const
    {
        if (n < 0)
            return;
        const Node& nd = m_nodes[n];
        const P3& p = (*m_pts)[nd.point];
        const double dx = q[0] - p[0], dy = q[1] - p[1], dz = q[2] - p[2];
        if (dx * dx + dy * dy + dz * dz <= r2)
            out.push_back(nd.point);
        const double diff = q[nd.axis] - p[nd.axis];
        radiusRec(diff < 0 ? nd.left : nd.right, q, r2, out);
        if (diff * diff <= r2)
            radiusRec(diff < 0 ? nd.right : nd.left, q, r2, out);
    }
    const std::vector<P3>* m_pts = nullptr;
    std::vector<Node> m_nodes;
    int m_root = -1;
};

// ---- Aufbereitung eines Scans ---------------------------------------------------------------------------

struct Prepared {
    std::vector<P3> pts;            // unterabgetastet, Scan-Koordinaten
    std::vector<P3> nrm;            // Normale (Scan-Koordinaten), nur wenn valid
    std::vector<char> valid;
    std::vector<int> sample;        // Indizes der Punkte, die als Quelle dienen
    KdTree tree;
    P3 bmin{}, bmax{};
    Mat4 pose{}, inv{};             // aktuelle Lage und Inverse
    Mat4 delta{};                   // Zusatzbewegung seit Start
    P3 center{};                    // Schwerpunkt (Scan-Koordinaten)
    P3 station{0, 0, 0};            // Standpunkt des Scanners (Scan-Koordinaten)
    double radiusChar = 1.0;        // Streuung der Punkte um den Schwerpunkt (fuer die Skalierung der Drehung)
};

void voxelDownsample(const std::vector<double>& xyz, double s, std::vector<P3>& out)
{
    out.clear();
    const size_t n = xyz.size() / 3;
    if (n == 0)
        return;
    double mn[3] = {1e300, 1e300, 1e300};
    for (size_t i = 0; i < n; ++i)
        for (int k = 0; k < 3; ++k)
            mn[k] = std::min(mn[k], xyz[i * 3 + k]);
    struct Acc { double x = 0, y = 0, z = 0; int n = 0; };
    std::unordered_map<uint64_t, Acc> cells;
    cells.reserve(n / 2 + 16);
    for (size_t i = 0; i < n; ++i) {
        const uint64_t cx = static_cast<uint64_t>((xyz[i * 3] - mn[0]) / s) & 0x1FFFFF;
        const uint64_t cy = static_cast<uint64_t>((xyz[i * 3 + 1] - mn[1]) / s) & 0x1FFFFF;
        const uint64_t cz = static_cast<uint64_t>((xyz[i * 3 + 2] - mn[2]) / s) & 0x1FFFFF;
        Acc& a = cells[(cx << 42) | (cy << 21) | cz];
        a.x += xyz[i * 3]; a.y += xyz[i * 3 + 1]; a.z += xyz[i * 3 + 2];
        ++a.n;
    }
    out.reserve(cells.size());
    for (const auto& kv : cells)
        out.push_back({kv.second.x / kv.second.n, kv.second.y / kv.second.n, kv.second.z / kv.second.n});
    // feste Reihenfolge (unordered_map ist nicht stabil): nach Koordinaten sortieren
    std::sort(out.begin(), out.end());
}

void prepare(const ScanCloud& sc, const Options& opt, Prepared& p)
{
    voxelDownsample(sc.xyz, opt.spacing, p.pts);
    const size_t n = p.pts.size();
    p.nrm.assign(n, P3{0, 0, 0});
    p.valid.assign(n, 0);
    p.station = {sc.station[0], sc.station[1], sc.station[2]};
    p.pose = sc.pose;
    p.inv = inverseRigid(sc.pose);
    p.delta = identity();
    if (n == 0)
        return;
    p.bmin = p.bmax = p.pts[0];
    P3 c{0, 0, 0};
    for (const P3& q : p.pts)
        for (int k = 0; k < 3; ++k) {
            p.bmin[k] = std::min(p.bmin[k], q[k]);
            p.bmax[k] = std::max(p.bmax[k], q[k]);
            c[k] += q[k];
        }
    for (int k = 0; k < 3; ++k)
        c[k] /= static_cast<double>(n);
    p.center = c;
    double sq = 0;
    for (const P3& q : p.pts) {
        const P3 d = sub(q, c);
        sq += dot(d, d);
    }
    p.radiusChar = std::max(1.0, std::sqrt(sq / static_cast<double>(n)));
    p.tree.build(&p.pts);

    // Normalen: Hauptkomponentenanalyse der Nachbarn im Radius 3 * Abstand
    std::vector<int> nb;
    const double rn = 3.0 * opt.spacing;
    for (size_t i = 0; i < n; ++i) {
        p.tree.radius(p.pts[i], rn, nb);
        if (nb.size() < 8)
            continue;
        P3 m{0, 0, 0};
        for (int j : nb)
            for (int k = 0; k < 3; ++k)
                m[k] += p.pts[j][k];
        for (int k = 0; k < 3; ++k)
            m[k] /= static_cast<double>(nb.size());
        std::vector<double> cov(9, 0.0), w, v;
        for (int j : nb) {
            const P3 d = sub(p.pts[j], m);
            for (int a = 0; a < 3; ++a)
                for (int b = 0; b < 3; ++b)
                    cov[static_cast<size_t>(a) * 3 + b] += d[a] * d[b];
        }
        linalg::jacobi(cov, 3, w, v);
        int imin = 0;
        for (int k = 1; k < 3; ++k)
            if (w[k] < w[imin])
                imin = k;
        const double tr = w[0] + w[1] + w[2];
        if (tr <= 0 || w[imin] / tr > 0.04)
            continue;                                   // keine Flaeche (Kante, Ecke, Rauschen)
        P3 nv{v[0 * 3 + imin], v[1 * 3 + imin], v[2 * 3 + imin]};
        if (opt.orientNormals) {
            // zum Standpunkt hin ausrichten; bei streifendem Blick (fast senkrecht zur Blickrichtung) ist die Seite unsicher
            const P3 toStation = sub(p.station, p.pts[i]);
            const double len = std::sqrt(dot(toStation, toStation));
            if (len > 1e-9) {
                const double cs = dot(nv, toStation) / len;
                if (std::abs(cs) < 0.1)
                    continue;
                if (cs < 0)
                    nv = {-nv[0], -nv[1], -nv[2]};
            }
        }
        p.nrm[i] = nv;
        p.valid[i] = 1;
    }
    // Quellpunkte: gleichmaessig ausgewaehlt, bevorzugt mit gueltiger Normale
    std::vector<int> good;
    for (size_t i = 0; i < n; ++i)
        if (p.valid[i])
            good.push_back(static_cast<int>(i));
    const std::vector<int>* src = &good;
    std::vector<int> all;
    if (good.size() < 200) {
        all.resize(n);
        std::iota(all.begin(), all.end(), 0);
        src = &all;
    }
    const size_t m = static_cast<size_t>(std::max(1, opt.maxSourcePoints));
    const size_t step = std::max<size_t>(1, src->size() / m);
    for (size_t i = 0; i < src->size(); i += step)
        p.sample.push_back((*src)[i]);
}

// Loest A x = b (n <= 6) mit Gauss und Spaltenpivot; false bei Singularitaet
bool solve(std::vector<double> A, std::vector<double> b, int n, std::vector<double>& x)
{
    for (int c = 0; c < n; ++c) {
        int piv = c;
        for (int r = c + 1; r < n; ++r)
            if (std::abs(A[static_cast<size_t>(r) * n + c]) > std::abs(A[static_cast<size_t>(piv) * n + c]))
                piv = r;
        if (std::abs(A[static_cast<size_t>(piv) * n + c]) < 1e-14)
            return false;
        if (piv != c) {
            for (int k = 0; k < n; ++k)
                std::swap(A[static_cast<size_t>(c) * n + k], A[static_cast<size_t>(piv) * n + k]);
            std::swap(b[c], b[piv]);
        }
        for (int r = c + 1; r < n; ++r) {
            const double f = A[static_cast<size_t>(r) * n + c] / A[static_cast<size_t>(c) * n + c];
            for (int k = c; k < n; ++k)
                A[static_cast<size_t>(r) * n + k] -= f * A[static_cast<size_t>(c) * n + k];
            b[r] -= f * b[c];
        }
    }
    x.assign(static_cast<size_t>(n), 0.0);
    for (int r = n - 1; r >= 0; --r) {
        double s = b[r];
        for (int k = r + 1; k < n; ++k)
            s -= A[static_cast<size_t>(r) * n + k] * x[k];
        x[r] = s / A[static_cast<size_t>(r) * n + r];
    }
    return true;
}

Mat4 rodrigues(const P3& w)
{
    const double a = std::sqrt(dot(w, w));
    Mat4 m = identity();
    if (a < 1e-15)
        return m;
    const P3 k{w[0] / a, w[1] / a, w[2] / a};
    const double c = std::cos(a), s = std::sin(a), t = 1.0 - c;
    m[0] = t * k[0] * k[0] + c;        m[1] = t * k[0] * k[1] - s * k[2]; m[2] = t * k[0] * k[2] + s * k[1];
    m[4] = t * k[0] * k[1] + s * k[2]; m[5] = t * k[1] * k[1] + c;        m[6] = t * k[1] * k[2] - s * k[0];
    m[8] = t * k[0] * k[2] - s * k[1]; m[9] = t * k[1] * k[2] + s * k[0]; m[10] = t * k[2] * k[2] + c;
    return m;
}

struct Pair {
    P3 x, q, n;       // Quelle (Welt), Gegenstelle (Welt), Normale der Gegenstelle (Welt)
    double r;         // Abstand zur Ebene
};

struct Step {
    bool ok = false;
    int count = 0;
    double rms = 0;
    Mat4 delta = identity();
    double weakness = 0;     // kleinster / groesster Eigenwert (skaliert)
};

// Alle Gegenstellen der Quellpunkte von Scan i in den uebrigen Scans innerhalb von radius
void collect(const std::vector<Prepared>& P, size_t i, double radius, bool oriented, std::vector<Pair>& out, int* sourceCount)
{
    out.clear();
    const Prepared& S = P[i];
    // Weltgrenzen der Quelle
    P3 wmin{1e300, 1e300, 1e300}, wmax{-1e300, -1e300, -1e300};
    for (int c = 0; c < 8; ++c) {
        const P3 corner{(c & 1) ? S.bmax[0] : S.bmin[0], (c & 2) ? S.bmax[1] : S.bmin[1], (c & 4) ? S.bmax[2] : S.bmin[2]};
        const P3 w = transformPoint(S.pose, corner);
        for (int k = 0; k < 3; ++k) {
            wmin[k] = std::min(wmin[k], w[k]);
            wmax[k] = std::max(wmax[k], w[k]);
        }
    }
    std::vector<size_t> targets;
    for (size_t j = 0; j < P.size(); ++j) {
        if (j == i || P[j].pts.empty())
            continue;
        P3 tmin{1e300, 1e300, 1e300}, tmax{-1e300, -1e300, -1e300};
        for (int c = 0; c < 8; ++c) {
            const P3 corner{(c & 1) ? P[j].bmax[0] : P[j].bmin[0], (c & 2) ? P[j].bmax[1] : P[j].bmin[1], (c & 4) ? P[j].bmax[2] : P[j].bmin[2]};
            const P3 w = transformPoint(P[j].pose, corner);
            for (int k = 0; k < 3; ++k) {
                tmin[k] = std::min(tmin[k], w[k]);
                tmax[k] = std::max(tmax[k], w[k]);
            }
        }
        bool overlap = true;
        for (int k = 0; k < 3; ++k)
            if (wmax[k] + radius < tmin[k] || tmax[k] + radius < wmin[k])
                overlap = false;
        if (overlap)
            targets.push_back(j);
    }
    if (sourceCount)
        *sourceCount = static_cast<int>(S.sample.size());
    const double cosMin = 0.5;       // Normalen duerfen hoechstens 60 Grad auseinanderliegen
    for (int idx : S.sample) {
        const P3 x = transformPoint(S.pose, S.pts[static_cast<size_t>(idx)]);
        P3 ns{0, 0, 0};
        const bool hasN = S.valid[static_cast<size_t>(idx)] != 0;
        if (hasN)
            ns = rotate(S.pose, S.nrm[static_cast<size_t>(idx)]);
        for (size_t j : targets) {
            const Prepared& T = P[j];
            const P3 xl = transformPoint(T.inv, x);
            const int k = T.tree.nearest(xl, radius);
            if (k < 0 || !T.valid[static_cast<size_t>(k)])
                continue;
            const P3 n = rotate(T.pose, T.nrm[static_cast<size_t>(k)]);
            if (hasN && (oriented ? dot(n, ns) : std::abs(dot(n, ns))) < cosMin)
                continue;                // bei ausgerichteten Normalen zaehlt die Richtung: gegenueberliegende Seiten passen nicht
            const P3 q = transformPoint(T.pose, T.pts[static_cast<size_t>(k)]);
            out.push_back({x, q, n, dot(n, sub(x, q))});
        }
    }
}

Step solveStep(const Prepared& S, const std::vector<Pair>& pairs, bool horizontal, double radius, double endRadius, int minCorr)
{
    Step st;
    if (static_cast<int>(pairs.size()) < minCorr)
        return st;
    // robuste Schwelle: 2,5 * 1,4826 * Median, begrenzt durch Suchradius, nicht unter dem Endradius
    std::vector<double> ar;
    ar.reserve(pairs.size());
    for (const Pair& p : pairs)
        ar.push_back(std::abs(p.r));
    std::nth_element(ar.begin(), ar.begin() + ar.size() / 2, ar.end());
    const double med = ar[ar.size() / 2];
    const double thr = std::min(radius, std::max(endRadius, 2.5 * 1.4826 * med));

    const P3 c = transformPoint(S.pose, S.center);
    const double R = S.radiusChar;
    const int n = horizontal ? 4 : 6;
    std::vector<double> A(static_cast<size_t>(n) * n, 0.0), b(static_cast<size_t>(n), 0.0);
    int cnt = 0;
    double sq = 0;
    for (const Pair& p : pairs) {
        if (std::abs(p.r) > thr)
            continue;
        const P3 xc = sub(p.x, c);
        const P3 xn = cross(xc, p.n);
        double J[6];
        int m = 0;
        if (horizontal) {
            J[m++] = xn[2] / R;
        } else {
            J[m++] = xn[0] / R; J[m++] = xn[1] / R; J[m++] = xn[2] / R;
        }
        J[m++] = p.n[0]; J[m++] = p.n[1]; J[m++] = p.n[2];
        for (int a = 0; a < n; ++a) {
            for (int bb = 0; bb < n; ++bb)
                A[static_cast<size_t>(a) * n + bb] += J[a] * J[bb];
            b[a] -= J[a] * p.r;
        }
        ++cnt;
        sq += p.r * p.r;
    }
    if (cnt < minCorr)
        return st;
    st.count = cnt;
    st.rms = std::sqrt(sq / cnt);
    {   // Bestimmtheit: Eigenwerte der (skalierten) Normalgleichungen
        std::vector<double> Ac = A, w, v;
        linalg::jacobi(Ac, n, w, v);
        const double mx = *std::max_element(w.begin(), w.end());
        const double mn = *std::min_element(w.begin(), w.end());
        st.weakness = mx > 0 ? mn / mx : 0.0;
    }
    // leichte Daempfung gegen Entartung
    double tr = 0;
    for (int a = 0; a < n; ++a)
        tr += A[static_cast<size_t>(a) * n + a];
    for (int a = 0; a < n; ++a)
        A[static_cast<size_t>(a) * n + a] += 1e-9 * tr / n + 1e-12;
    std::vector<double> x;
    if (!solve(A, b, n, x))
        return st;
    P3 w{0, 0, 0};
    P3 t{0, 0, 0};
    if (horizontal) {
        w[2] = x[0] / R;
        t = {x[1], x[2], x[3]};
    } else {
        w = {x[0] / R, x[1] / R, x[2] / R};
        t = {x[3], x[4], x[5]};
    }
    // Schrittweite begrenzen
    const double maxAngle = 5.0 * kPi / 180.0;
    const double aw = std::sqrt(dot(w, w));
    if (aw > maxAngle)
        for (int k = 0; k < 3; ++k)
            w[k] *= maxAngle / aw;
    const double at = std::sqrt(dot(t, t));
    if (at > radius)
        for (int k = 0; k < 3; ++k)
            t[k] *= radius / at;
    Mat4 d = rodrigues(w);
    const P3 rc = rotate(d, c);
    d[3] = c[0] - rc[0] + t[0];
    d[7] = c[1] - rc[1] + t[1];
    d[11] = c[2] - rc[2] + t[2];
    st.delta = d;
    st.ok = true;
    return st;
}

}  // namespace

Result run(const std::vector<ScanCloud>& scans, const Options& optIn, const Progress& progress)
{
    Options opt = optIn;
    opt.spacing = std::max(1e-4, opt.spacing);
    opt.endRadius = std::max(opt.endRadius, opt.spacing);
    opt.startRadius = std::max(opt.startRadius, opt.endRadius);
    const size_t ns = scans.size();
    Result res;
    res.scans.resize(ns);
    std::vector<Prepared> P(ns);
    for (size_t i = 0; i < ns; ++i) {
        if (progress && !progress(static_cast<int>(i), static_cast<int>(ns), "Punkte aufbereiten")) {
            res.cancelled = true;
            return res;
        }
        prepare(scans[i], opt, P[i]);
        res.scans[i].fixed = scans[i].fixed;
    }
    bool anyFixed = false;
    std::vector<size_t> movers;
    for (size_t i = 0; i < ns; ++i) {
        anyFixed = anyFixed || scans[i].fixed;
        if (!scans[i].fixed && !P[i].pts.empty())
            movers.push_back(i);
    }
    std::vector<char> failed(ns, 0);
    std::vector<double> weak(ns, 1.0);
    std::vector<Pair> pairs;

    const double q = std::pow(opt.endRadius / opt.startRadius, 1.0 / std::max(1.0, 0.6 * opt.iterations));
    int quiet = 0;
    int it = 0;
    for (; it < opt.iterations; ++it) {
        const double radius = std::max(opt.endRadius, opt.startRadius * std::pow(q, it));
        if (progress && !progress(it, opt.iterations, "Ausrichten"))
            res.cancelled = true;
        if (res.cancelled)
            break;
        double change = 0;
        for (size_t i : movers) {
            collect(P, i, radius, opt.orientNormals, pairs, nullptr);
            const Step st = solveStep(P[i], pairs, scans[i].horizontal, radius, opt.endRadius, opt.minCorrespondences);
            failed[i] = !st.ok;
            weak[i] = st.weakness;
            if (!st.ok)
                continue;
            // Bewegung der Punkte (Schwerpunkt und Rand) fuer die Konvergenz
            double mv = std::sqrt(st.delta[3] * st.delta[3] + st.delta[7] * st.delta[7] + st.delta[11] * st.delta[11]);
            const double ang = std::acos(std::clamp((st.delta[0] + st.delta[5] + st.delta[10] - 1.0) / 2.0, -1.0, 1.0));
            mv = std::max(mv, ang * P[i].radiusChar);
            change = std::max(change, mv);
            P[i].pose = multiply(st.delta, P[i].pose);
            P[i].inv = inverseRigid(P[i].pose);
            P[i].delta = multiply(st.delta, P[i].delta);
        }
        quiet = (change < opt.convergence && radius <= opt.endRadius * 1.0001) ? quiet + 1 : 0;
        if (quiet >= 2) {
            ++it;
            res.converged = true;
            break;
        }
    }
    res.iterations = it;
    if (!res.cancelled && !res.converged)
        res.converged = false;

    // Ohne festgehaltenen Scan: Block moeglichst nah an die Ausgangslage legen
    if (!anyFixed && movers.size() >= 1) {
        std::vector<Vec3> c0, c1;
        bool anyH = false;
        for (size_t i : movers) {
            c0.push_back(transformPoint(scans[i].pose, P[i].center));
            c1.push_back(transformPoint(P[i].pose, P[i].center));
            anyH = anyH || scans[i].horizontal;
        }
        Mat4 T = identity();
        std::string dummy;
        if (!(c0.size() >= 2 && bestfit::fitRigid(c1, c0, anyH, T, &dummy))) {
            Vec3 m0{0, 0, 0}, m1{0, 0, 0};
            for (size_t k = 0; k < c0.size(); ++k)
                for (int a = 0; a < 3; ++a) {
                    m0[a] += c0[k][a] / static_cast<double>(c0.size());
                    m1[a] += c1[k][a] / static_cast<double>(c0.size());
                }
            T = identity();
            for (int a = 0; a < 3; ++a)
                T[a * 4 + 3] = m0[a] - m1[a];
        }
        for (size_t i : movers) {
            P[i].pose = multiply(T, P[i].pose);
            P[i].inv = inverseRigid(P[i].pose);
            P[i].delta = multiply(T, P[i].delta);
        }
    }

    // Endkontrolle: Restabstand und Ueberlappung innerhalb des Endradius
    double sumSq = 0;
    int sumN = 0;
    for (size_t i : movers) {
        int srcN = 0;
        collect(P, i, opt.endRadius, opt.orientNormals, pairs, &srcN);
        double sq = 0;
        int n = 0;
        for (const Pair& p : pairs)
            if (std::abs(p.r) <= opt.endRadius) {
                sq += p.r * p.r;
                ++n;
            }
        ScanResult& r = res.scans[i];
        r.correspondences = n;
        r.rms = n > 0 ? std::sqrt(sq / n) : 0.0;
        r.overlap = srcN > 0 ? std::min(1.0, static_cast<double>(n) / srcN) : 0.0;
        r.delta = P[i].delta;
        const P3 c = P[i].center;
        const P3 c0 = transformPoint(scans[i].pose, c), c1 = transformPoint(P[i].pose, c);
        r.shift = std::sqrt(dot(sub(c1, c0), sub(c1, c0)));
        r.angleDeg = std::acos(std::clamp((P[i].delta[0] + P[i].delta[5] + P[i].delta[10] - 1.0) / 2.0, -1.0, 1.0)) * 180.0 / kPi;
        if (failed[i] || n < opt.minCorrespondences) {
            r.computed = false;
            r.note = "Zu wenig Überlappung mit den übrigen Scans (zu wenige Punktpaare). Der Scan wurde nicht bewegt.";
            r.delta = identity();
            r.shift = r.angleDeg = 0.0;
            continue;
        }
        r.computed = true;
        if (r.overlap < 0.10)
            r.note = "Geringe Überlappung (unter 10 %): das Ergebnis ist unsicher.";
        else if (weak[i] < 1e-4)
            r.note = "Nur schwach bestimmt (z. B. Gang oder Fläche ohne Querstrukturen): Verschiebung in einer Richtung unsicher.";
        sumSq += sq;
        sumN += n;
    }
    res.rms = sumN > 0 ? std::sqrt(sumSq / sumN) : 0.0;
    return res;
}

}  // namespace pc::core::icp
