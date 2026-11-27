#include <pc/core/LineTrace.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <unordered_map>
#include <unordered_set>

namespace pc::core {

namespace {
constexpr double kPi = 3.14159265358979323846;
using P2 = std::array<double, 2>;

double dist(const P2& a, const P2& b) { return std::hypot(a[0] - b[0], a[1] - b[1]); }

// Gitter fuer Kreisabfragen
struct Grid {
    const std::vector<float>& xy;
    double h;
    std::unordered_map<uint64_t, std::vector<uint32_t>> cells;
    static uint64_t key(int64_t i, int64_t j) { return (static_cast<uint64_t>(i) << 32) ^ (static_cast<uint64_t>(j) & 0xFFFFFFFFull); }
    Grid(const std::vector<float>& pts, double cell) : xy(pts), h(cell)
    {
        const size_t n = pts.size() / 2;
        cells.reserve(n / 4 + 16);
        for (size_t i = 0; i < n; ++i)
            cells[key(static_cast<int64_t>(std::floor(pts[2 * i] / h)), static_cast<int64_t>(std::floor(pts[2 * i + 1] / h)))].push_back(static_cast<uint32_t>(i));
    }
    // ruft f(x, y) fuer alle Punkte im Kreis auf
    template <class F>
    void disc(double cx, double cy, double r, F&& f) const
    {
        const int64_t i0 = static_cast<int64_t>(std::floor((cx - r) / h)), i1 = static_cast<int64_t>(std::floor((cx + r) / h));
        const int64_t j0 = static_cast<int64_t>(std::floor((cy - r) / h)), j1 = static_cast<int64_t>(std::floor((cy + r) / h));
        const double r2 = r * r;
        for (int64_t i = i0; i <= i1; ++i)
            for (int64_t j = j0; j <= j1; ++j) {
                const auto it = cells.find(key(i, j));
                if (it == cells.end())
                    continue;
                for (const uint32_t k : it->second) {
                    const double x = xy[2 * k], y = xy[2 * k + 1];
                    if ((x - cx) * (x - cx) + (y - cy) * (y - cy) <= r2)
                        f(x, y);
                }
            }
    }
    int count(double cx, double cy, double r) const
    {
        int n = 0;
        disc(cx, cy, r, [&](double, double) { ++n; });
        return n;
    }
};

P2 rot(const P2& d, double a)
{
    const double c = std::cos(a), s = std::sin(a);
    return {c * d[0] - s * d[1], s * d[0] + c * d[1]};
}

P2 unit(const P2& d)
{
    const double l = std::hypot(d[0], d[1]);
    return l > 1e-12 ? P2{d[0] / l, d[1] / l} : P2{1, 0};
}

struct Tracer {
    const Grid& g;
    const TraceParams& prm;
    double step, rc;
    std::unordered_set<uint64_t> visited;      // belegte Zellen der bisherigen Spur (beide Richtungen)
    double vcell;
    std::vector<P2> startNeighbourhood;

    Tracer(const Grid& grid, const TraceParams& p) : g(grid), prm(p), step(2.0 * p.halfWidth), rc(1.5 * p.halfWidth), vcell(0.8 * 2.0 * p.halfWidth) {}

    uint64_t vkey(const P2& q) const
    {
        return Grid::key(static_cast<int64_t>(std::floor(q[0] / vcell)), static_cast<int64_t>(std::floor(q[1] / vcell)));
    }

    // Verfeinert q quer zur Laufrichtung d auf den Schwerpunkt der Punkte in der Naehe
    P2 refine(P2 q, const P2& d) const
    {
        double sum = 0;
        int n = 0;
        const P2 nrm{-d[1], d[0]};
        g.disc(q[0], q[1], rc, [&](double x, double y) {
            sum += (x - q[0]) * nrm[0] + (y - q[1]) * nrm[1];
            ++n;
        });
        if (n > 0) {
            const double s = std::clamp(sum / n, -rc, rc);
            q[0] += nrm[0] * s;
            q[1] += nrm[1] * s;
        }
        return q;
    }

    // Spur ab c0 in Richtung d0. skip: Zellen, die nicht betreten werden duerfen (Gegenrichtung). closed wird gesetzt, wenn die Spur
    // zum Start zurueckkehrt.
    std::vector<P2> run(const P2& c0, P2 d, bool& closed, bool markVisited)
    {
        std::vector<P2> path{c0};
        closed = false;
        P2 c = c0;
        double avg = 0;
        int nAvg = 0;
        std::vector<uint64_t> recent;
        for (int it = 0; it < prm.maxVertices; ++it) {
            // Richtung aus den letzten Schritten glaetten
            if (path.size() >= 3)
                d = unit({0.5 * d[0] + 0.5 * unit({c[0] - path[path.size() - 3][0], c[1] - path[path.size() - 3][1]})[0],
                          0.5 * d[1] + 0.5 * unit({c[0] - path[path.size() - 3][0], c[1] - path[path.size() - 3][1]})[1]});
            const double thresh = nAvg >= 3 ? std::max(2.0, 0.35 * avg) : 2.0;
            const auto cand = [&](double a, P2& q, int& n) {
                const P2 dd = rot(d, a);
                q = {c[0] + dd[0] * step, c[1] + dd[1] * step};
                n = g.count(q[0], q[1], rc);
            };
            const auto blocked = [&](const P2& q) {
                // schon belegt (ausser den letzten Schritten)? Schleifenschluss wird getrennt geprueft
                if (!visited.count(vkey(q)))
                    return false;
                for (size_t k = path.size() > 4 ? path.size() - 4 : 0; k < path.size(); ++k)
                    if (vkey(path[k]) == vkey(q))
                        return false;
                return true;
            };
            P2 q{};
            int n = 0;
            bool found = false;
            P2 qs{};
            int ns = 0;
            cand(0.0, qs, ns);
            if (ns >= thresh && !blocked(qs)) {
                q = qs; n = ns; found = true;
            } else {
                int bestN = 0;
                double bestA = 0;
                P2 bestQ{};
                for (int k = 1; k <= 6; ++k)
                    for (int sgn = -1; sgn <= 1; sgn += 2) {
                        const double a = sgn * k * kPi / 12.0;           // 15 Grad Schritte bis 90 Grad
                        P2 qq{};
                        int nn = 0;
                        cand(a, qq, nn);
                        if (nn >= thresh && !blocked(qq) && (nn > bestN || (nn == bestN && std::fabs(a) < std::fabs(bestA)))) {
                            bestN = nn; bestA = a; bestQ = qq;
                        }
                    }
                if (bestN > 0 && bestN > ns) {
                    q = bestQ; n = bestN; found = true;
                } else if (ns >= thresh) {
                    q = qs; n = ns; found = !blocked(qs);
                }
            }
            if (!found) {
                // Luecke ueberbruecken: geradeaus weiter suchen
                const int K = static_cast<int>(std::ceil(prm.gap / step));
                for (int k = 2; k <= K && !found; ++k) {
                    const P2 qq{c[0] + d[0] * step * k, c[1] + d[1] * step * k};
                    const int nn = g.count(qq[0], qq[1], rc);
                    if (nn >= std::max(2.0, thresh) && !blocked(qq)) {
                        q = qq; n = nn; found = true;
                    }
                }
            }
            if (!found)
                break;
            q = refine(q, unit({q[0] - c[0], q[1] - c[1]}));
            // Schleife geschlossen?
            if (path.size() > 6 && dist(q, path[0]) < 1.3 * step) {
                closed = true;
                break;
            }
            avg = nAvg == 0 ? n : 0.8 * avg + 0.2 * n;
            ++nAvg;
            d = unit({q[0] - c[0], q[1] - c[1]});
            c = q;
            path.push_back(c);
            if (markVisited) {
                visited.insert(vkey(c));
            }
        }
        return path;
    }

    // Verlaengert das Ende bis zum letzten Punkt der Struktur
    void extendEnd(std::vector<P2>& path) const
    {
        if (path.size() < 2)
            return;
        const P2 e = path.back();
        const P2 d = unit({e[0] - path[path.size() - 2][0], e[1] - path[path.size() - 2][1]});
        const P2 nrm{-d[1], d[0]};
        double maxAlong = 0;
        g.disc(e[0], e[1], 1.5 * step, [&](double x, double y) {
            const double a = (x - e[0]) * d[0] + (y - e[1]) * d[1];
            const double p = (x - e[0]) * nrm[0] + (y - e[1]) * nrm[1];
            if (a > maxAlong && std::fabs(p) <= 1.5 * prm.halfWidth)
                maxAlong = a;
        });
        path.back() = {e[0] + d[0] * maxAlong, e[1] + d[1] * maxAlong};
    }
};

double perpDist(const P2& p, const P2& a, const P2& b)
{
    const double dx = b[0] - a[0], dy = b[1] - a[1];
    const double l = std::hypot(dx, dy);
    if (l < 1e-12)
        return dist(p, a);
    return std::fabs((p[0] - a[0]) * dy - (p[1] - a[1]) * dx) / l;
}

void dp(const std::vector<P2>& pts, size_t i0, size_t i1, double tol, std::vector<char>& keep)
{
    if (i1 <= i0 + 1)
        return;
    double dmax = 0;
    size_t im = i0;
    for (size_t i = i0 + 1; i < i1; ++i) {
        const double d = perpDist(pts[i], pts[i0], pts[i1]);
        if (d > dmax) {
            dmax = d;
            im = i;
        }
    }
    if (dmax > tol) {
        keep[im] = 1;
        dp(pts, i0, im, tol, keep);
        dp(pts, im, i1, tol, keep);
    }
}

struct Line {
    P2 c{}, d{1, 0};
    bool ok = false;
};

Line fitLine(const std::vector<P2>& pts, size_t a, size_t b)
{
    Line L;
    if (b < a + 1)
        return L;
    double mx = 0, my = 0;
    const size_t n = b - a + 1;
    for (size_t i = a; i <= b; ++i) {
        mx += pts[i][0];
        my += pts[i][1];
    }
    mx /= static_cast<double>(n);
    my /= static_cast<double>(n);
    double sxx = 0, sxy = 0, syy = 0;
    for (size_t i = a; i <= b; ++i) {
        const double dx = pts[i][0] - mx, dy = pts[i][1] - my;
        sxx += dx * dx; sxy += dx * dy; syy += dy * dy;
    }
    const double ang = 0.5 * std::atan2(2 * sxy, sxx - syy);
    L.c = {mx, my};
    L.d = {std::cos(ang), std::sin(ang)};
    // Richtung entlang des Verlaufs
    if (L.d[0] * (pts[b][0] - pts[a][0]) + L.d[1] * (pts[b][1] - pts[a][1]) < 0)
        L.d = {-L.d[0], -L.d[1]};
    L.ok = true;
    return L;
}

P2 project(const Line& L, const P2& p)
{
    const double t = (p[0] - L.c[0]) * L.d[0] + (p[1] - L.c[1]) * L.d[1];
    return {L.c[0] + L.d[0] * t, L.c[1] + L.d[1] * t};
}

bool intersect(const Line& A, const Line& B, P2& out)
{
    const double det = A.d[0] * B.d[1] - A.d[1] * B.d[0];
    if (std::fabs(det) < std::sin(12.0 * kPi / 180.0))
        return false;
    const double t = ((B.c[0] - A.c[0]) * B.d[1] - (B.c[1] - A.c[1]) * B.d[0]) / det;
    out = {A.c[0] + A.d[0] * t, A.c[1] + A.d[1] * t};
    return true;
}
}  // namespace

std::vector<std::array<double, 2>> simplifyPolyline(const std::vector<std::array<double, 2>>& pts, double tol, bool closed)
{
    if (pts.size() < 3)
        return pts;
    if (!closed) {
        std::vector<char> keep(pts.size(), 0);
        keep.front() = keep.back() = 1;
        dp(pts, 0, pts.size() - 1, tol, keep);
        std::vector<P2> out;
        for (size_t i = 0; i < pts.size(); ++i)
            if (keep[i])
                out.push_back(pts[i]);
        return out;
    }
    // Ring: am weitesten vom ersten Punkt entfernten Punkt als zweiten festen Punkt nehmen
    size_t far = 0;
    double best = -1;
    for (size_t i = 0; i < pts.size(); ++i) {
        const double d = dist(pts[i], pts[0]);
        if (d > best) { best = d; far = i; }
    }
    std::vector<P2> a(pts.begin(), pts.begin() + static_cast<long>(far) + 1), b(pts.begin() + static_cast<long>(far), pts.end());
    b.push_back(pts[0]);
    const auto sa = simplifyPolyline(a, tol, false), sb = simplifyPolyline(b, tol, false);
    std::vector<P2> out(sa.begin(), sa.end());
    for (size_t i = 1; i + 1 < sb.size(); ++i)
        out.push_back(sb[i]);
    return out;
}

TraceResult traceLine(const std::vector<float>& xy, double px, double py, const TraceParams& paramsIn)
{
    TraceResult res;
    TraceParams prm = paramsIn;
    prm.halfWidth = std::max(prm.halfWidth, 1e-4);
    const double tol = prm.tolerance > 0 ? prm.tolerance : 0.4 * prm.halfWidth;
    if (xy.size() < 6) {
        res.error = "Zu wenige Punkte im Schnittbild.";
        return res;
    }
    const double step = 2.0 * prm.halfWidth, rc = 1.5 * prm.halfWidth;
    Grid grid(xy, step);
    Tracer T(grid, prm);

    // Start: naechster Punkt am Klick (innerhalb weniger Strukturbreiten)
    P2 c0{px, py};
    {
        double bestD = 1e300;
        P2 bp{};
        grid.disc(px, py, 6.0 * prm.halfWidth + 0.02, [&](double x, double y) {
            const double d = std::hypot(x - px, y - py);
            if (d < bestD) { bestD = d; bp = {x, y}; }
        });
        if (bestD > 1e299) {
            res.error = "Am Klick liegt keine Punktwolke.";
            return res;
        }
        // lokal verfeinern: Schwerpunkt in der Umgebung
        double sx = 0, sy = 0;
        int n = 0;
        grid.disc(bp[0], bp[1], rc, [&](double x, double y) { sx += x; sy += y; ++n; });
        c0 = n > 0 ? P2{sx / n, sy / n} : bp;
    }
    // Startrichtungen: bester Richtungswinkel (24 Richtungen), Gegenrichtung = beste mit mindestens 120 Grad Abstand
    std::vector<double> score(24, 0.0);
    for (int k = 0; k < 24; ++k) {
        const double a = k * kPi / 12.0;
        for (int m = 1; m <= 3; ++m)
            score[static_cast<size_t>(k)] += grid.count(c0[0] + std::cos(a) * step * m, c0[1] + std::sin(a) * step * m, rc) / static_cast<double>(m);
    }
    int k1 = static_cast<int>(std::max_element(score.begin(), score.end()) - score.begin());
    if (score[static_cast<size_t>(k1)] < 2.0) {
        res.error = "Keine linienhafte Struktur an dieser Stelle (Toleranz vergrößern?).";
        return res;
    }
    int k2 = -1;
    double s2 = 0;
    for (int k = 0; k < 24; ++k) {
        int dk = std::abs(k - k1);
        dk = std::min(dk, 24 - dk);
        if (dk >= 8 && score[static_cast<size_t>(k)] > s2) {
            s2 = score[static_cast<size_t>(k)];
            k2 = k;
        }
    }
    const P2 d1{std::cos(k1 * kPi / 12.0), std::sin(k1 * kPi / 12.0)};
    T.visited.insert(T.vkey(c0));
    bool closed1 = false, closed2 = false;
    std::vector<P2> fwd = T.run(c0, d1, closed1, true);
    std::vector<P2> back{c0};
    if (!closed1 && k2 >= 0 && s2 >= 2.0) {
        const P2 d2{std::cos(k2 * kPi / 12.0), std::sin(k2 * kPi / 12.0)};
        back = T.run(c0, d2, closed2, true);
    }
    std::vector<P2> path;
    bool closed = false;
    if (closed1) {
        path = fwd;
        closed = true;
    } else {
        if (closed2) {
            path = back;
            closed = true;
        } else {
            T.extendEnd(fwd);
            T.extendEnd(back);
            path.assign(back.rbegin(), back.rend());
            path.insert(path.end(), fwd.begin() + 1, fwd.end());
        }
    }
    if (path.size() < 2) {
        res.error = "Die Linie ist zu kurz.";
        return res;
    }
    // Vereinfachen und Ecken aus Geradenstuecken neu schneiden
    std::vector<P2> poly = simplifyPolyline(path, tol, closed);
    if (closed && poly.size() >= 3) {
        path.push_back(path[0]);            // Ring wie eine offene Linie behandeln, Anfang und Ende sind dieselbe Ecke
        poly.push_back(poly[0]);
    }
    if (poly.size() >= 2) {
        // Index jedes Eckpunkts im Pfad suchen (naechster Pfadpunkt) und Geraden anpassen
        std::vector<size_t> idx(poly.size());
        for (size_t i = 0; i < poly.size(); ++i) {
            size_t bi = 0;
            double bd = 1e300;
            for (size_t k = 0; k < path.size(); ++k) {
                const double d = dist(path[k], poly[i]);
                if (d < bd) { bd = d; bi = k; }
            }
            idx[i] = bi;
        }
        if (closed) {
            idx.front() = 0;
            idx.back() = path.size() - 1;
        }
        for (size_t i = 1; i < idx.size(); ++i)
            if (idx[i] <= idx[i - 1])
                idx[i] = idx[i - 1] + 1;
        if (idx.back() >= path.size()) {
            poly.clear();
        } else {
            std::vector<Line> lines;
            for (size_t i = 0; i + 1 < poly.size(); ++i) {
                size_t a = idx[i], b = idx[i + 1];
                // Ecknaehe auslassen (Ecken sind abgerundet), wenn genug Punkte bleiben
                const size_t cut = static_cast<size_t>(std::ceil(1.5));
                const size_t a2 = (i > 0 && b > a + 2 * cut + 2) ? a + cut : a;
                const size_t b2 = (i + 2 < poly.size() && b > a2 + 2 * cut + 2) ? b - cut : b;
                lines.push_back(fitLine(path, a2, b2));
            }
            // Kurze Zwischenstuecke (abgerundete Ecken) zu einer Ecke zusammenfassen: Schnittpunkt der Nachbargeraden
            for (bool again = true; again;) {
                again = false;
                for (size_t i = 1; i + 1 < lines.size() && poly.size() > 2; ++i) {
                    if (dist(poly[i], poly[i + 1]) >= 5.0 * step)
                        continue;
                    P2 x{};
                    if (lines[i - 1].ok && lines[i + 1].ok && intersect(lines[i - 1], lines[i + 1], x)
                        && dist(x, poly[i]) < 5.0 * step && dist(x, poly[i + 1]) < 5.0 * step) {
                        poly[i] = x;
                        poly.erase(poly.begin() + static_cast<long>(i) + 1);
                        lines.erase(lines.begin() + static_cast<long>(i));
                        again = true;
                        break;
                    }
                }
            }
            std::vector<P2> out(poly.size());
            for (size_t i = 0; i < poly.size(); ++i) {
                if (closed && (i == 0 || i + 1 == poly.size())) {
                    P2 x{};
                    out[i] = (lines.front().ok && lines.back().ok && intersect(lines.back(), lines.front(), x) && dist(x, poly[i]) < 4.0 * step)
                                 ? x : poly[i];
                } else if (i == 0 || i + 1 == poly.size()) {
                    const Line& L = lines[i == 0 ? 0 : lines.size() - 1];
                    out[i] = L.ok ? project(L, poly[i]) : poly[i];
                } else {
                    P2 x{};
                    if (lines[i - 1].ok && lines[i].ok && intersect(lines[i - 1], lines[i], x) && dist(x, poly[i]) < 4.0 * step)
                        out[i] = x;
                    else
                        out[i] = poly[i];
                }
            }
            poly = out;
            if (closed)
                poly.pop_back();
        }
    }
    // Eckpunkte, die auf der Geraden zwischen ihren Nachbarn liegen (z. B. der Startpunkt mitten in einer Wand), entfernen
    for (bool again = true; again && poly.size() > (closed ? 3u : 2u);) {
        again = false;
        const size_t n = poly.size();
        for (size_t i = closed ? 0 : 1; i < (closed ? n : n - 1); ++i) {
            const P2& a = poly[(i + n - 1) % n];
            const P2& b = poly[(i + 1) % n];
            if (perpDist(poly[i], a, b) < 0.5 * tol) {
                poly.erase(poly.begin() + static_cast<long>(i));
                again = true;
                break;
            }
        }
    }
    if (poly.size() < 2) {
        res.error = "Die Linie ist zu kurz.";
        return res;
    }
    res.pts = poly;
    res.closed = closed;
    return res;
}

}  // namespace pc::core
