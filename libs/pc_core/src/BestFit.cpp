#include <pc/core/BestFit.h>
#include "LinAlg.h"
#include <algorithm>
#include <cmath>
#include <map>
#include <numeric>

namespace pc::core::bestfit {

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kMinSpread = 0.05;        // Meter: Streuung der Punkte, unter der die Lage unbestimmt ist

Vec3 sub(const Vec3& a, const Vec3& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
double dist(const Vec3& a, const Vec3& b)
{
    const Vec3 d = sub(a, b);
    return std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
}

Vec3 centroid(const std::vector<Vec3>& p)
{
    Vec3 c{0, 0, 0};
    for (const Vec3& x : p)
        for (int i = 0; i < 3; ++i)
            c[i] += x[i];
    for (int i = 0; i < 3; ++i)
        c[i] /= static_cast<double>(p.size());
    return c;
}

Mat4 fromRt(const double r[9], const Vec3& t)
{
    Mat4 m = identity();
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 3; ++j)
            m[i * 4 + j] = r[i * 3 + j];
        m[i * 4 + 3] = t[i];
    }
    return m;
}

// Mehrere Beobachtungen zu einem Punkt: Ziel-Lage nach aktueller Zusatzbewegung
Vec3 moved(const Mat4& d, const Vec3& w) { return transformPoint(d, w); }

}  // namespace

Mat4 identity()
{
    Mat4 m{};
    m[0] = m[5] = m[10] = m[15] = 1.0;
    return m;
}

Mat4 multiply(const Mat4& a, const Mat4& b)
{
    Mat4 m{};
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j) {
            double s = 0;
            for (int k = 0; k < 4; ++k)
                s += a[i * 4 + k] * b[k * 4 + j];
            m[i * 4 + j] = s;
        }
    return m;
}

Vec3 transformPoint(const Mat4& m, const Vec3& p)
{
    return {m[0] * p[0] + m[1] * p[1] + m[2] * p[2] + m[3], m[4] * p[0] + m[5] * p[1] + m[6] * p[2] + m[7],
            m[8] * p[0] + m[9] * p[1] + m[10] * p[2] + m[11]};
}

bool fitRigid(const std::vector<Vec3>& src, const std::vector<Vec3>& dst, bool zOnly, Mat4& out, std::string* note,
              const std::vector<double>* weights)
{
    auto fail = [&](const char* text) {
        if (note)
            *note = text;
        return false;
    };
    const size_t n = src.size();
    if (n != dst.size())
        return fail("Interner Fehler: unterschiedlich viele Punkte.");
    if (n < (zOnly ? 2u : 3u))
        return fail(zOnly ? "Zu wenige Zielpunkte (mindestens 2)." : "Zu wenige Zielpunkte (mindestens 3).");
    // Gewichte auf Mittel 1 bringen (nur das Verhaeltnis zaehlt); ungueltige Gewichte ignorieren
    std::vector<double> wn(n, 1.0);
    if (weights && weights->size() == n) {
        double sum = 0;
        bool ok = true;
        for (double w : *weights) {
            ok = ok && w > 0.0 && std::isfinite(w);
            sum += w;
        }
        if (ok && sum > 0)
            for (size_t k = 0; k < n; ++k)
                wn[k] = (*weights)[k] * static_cast<double>(n) / sum;
    }
    auto wcentroid = [&](const std::vector<Vec3>& p) {
        Vec3 c{0, 0, 0};
        for (size_t k = 0; k < n; ++k)
            for (int i = 0; i < 3; ++i)
                c[i] += wn[k] * p[k][i];
        for (int i = 0; i < 3; ++i)
            c[i] /= static_cast<double>(n);
        return c;
    };
    const Vec3 cs = wcentroid(src), cd = wcentroid(dst);

    if (zOnly) {
        double sxx = 0, sxy = 0, norm = 0;
        for (size_t k = 0; k < n; ++k) {
            const double ax = src[k][0] - cs[0], ay = src[k][1] - cs[1];
            const double bx = dst[k][0] - cd[0], by = dst[k][1] - cd[1];
            sxx += wn[k] * (ax * bx + ay * by);
            sxy += wn[k] * (ax * by - ay * bx);
            norm += ax * ax + ay * ay;
        }
        if (std::sqrt(norm / static_cast<double>(n)) < kMinSpread)
            return fail("Die Zielpunkte liegen (fast) senkrecht übereinander: die Drehung um Z ist unbestimmt.");
        const double ang = std::atan2(sxy, sxx);
        const double c = std::cos(ang), s = std::sin(ang);
        const double r[9] = {c, -s, 0, s, c, 0, 0, 0, 1};
        const Vec3 rc{r[0] * cs[0] + r[1] * cs[1], r[3] * cs[0] + r[4] * cs[1], cs[2]};
        out = fromRt(r, {cd[0] - rc[0], cd[1] - rc[1], cd[2] - rc[2]});
        return true;
    }

    // Streuung: zweite Hauptachse muss gross genug sein, sonst liegen die Punkte auf einer Geraden
    {
        std::vector<double> c(9, 0.0), w, v;
        for (size_t k = 0; k < n; ++k) {
            const Vec3 a = sub(src[k], cs);
            for (int i = 0; i < 3; ++i)
                for (int j = 0; j < 3; ++j)
                    c[static_cast<size_t>(i) * 3 + j] += a[i] * a[j];
        }
        linalg::jacobi(c, 3, w, v);
        std::sort(w.begin(), w.end());
        if (std::sqrt(std::max(0.0, w[1]) / static_cast<double>(n)) < kMinSpread)
            return fail("Die Zielpunkte liegen (fast) auf einer Geraden: die Drehung ist unbestimmt.");
    }

    // Horn: Einheitsquaternion aus dem groessten Eigenwert der 4 x 4 Matrix N
    double S[3][3] = {};
    for (size_t k = 0; k < n; ++k) {
        const Vec3 a = sub(src[k], cs), b = sub(dst[k], cd);
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j)
                S[i][j] += wn[k] * a[i] * b[j];
    }
    std::vector<double> N = {
        S[0][0] + S[1][1] + S[2][2], S[1][2] - S[2][1], S[2][0] - S[0][2], S[0][1] - S[1][0],
        S[1][2] - S[2][1], S[0][0] - S[1][1] - S[2][2], S[0][1] + S[1][0], S[2][0] + S[0][2],
        S[2][0] - S[0][2], S[0][1] + S[1][0], -S[0][0] + S[1][1] - S[2][2], S[1][2] + S[2][1],
        S[0][1] - S[1][0], S[2][0] + S[0][2], S[1][2] + S[2][1], -S[0][0] - S[1][1] + S[2][2]};
    std::vector<double> w, v;
    linalg::jacobi(N, 4, w, v);
    int best = 0;
    for (int i = 1; i < 4; ++i)
        if (w[i] > w[best])
            best = i;
    double q0 = v[0 * 4 + best], q1 = v[1 * 4 + best], q2 = v[2 * 4 + best], q3 = v[3 * 4 + best];
    const double qn = std::sqrt(q0 * q0 + q1 * q1 + q2 * q2 + q3 * q3);
    q0 /= qn; q1 /= qn; q2 /= qn; q3 /= qn;
    const double r[9] = {1 - 2 * (q2 * q2 + q3 * q3), 2 * (q1 * q2 - q0 * q3), 2 * (q1 * q3 + q0 * q2),
                         2 * (q1 * q2 + q0 * q3), 1 - 2 * (q1 * q1 + q3 * q3), 2 * (q2 * q3 - q0 * q1),
                         2 * (q1 * q3 - q0 * q2), 2 * (q2 * q3 + q0 * q1), 1 - 2 * (q1 * q1 + q2 * q2)};
    const Vec3 rc{r[0] * cs[0] + r[1] * cs[1] + r[2] * cs[2], r[3] * cs[0] + r[4] * cs[1] + r[5] * cs[2],
                  r[6] * cs[0] + r[7] * cs[1] + r[8] * cs[2]};
    out = fromRt(r, {cd[0] - rc[0], cd[1] - rc[1], cd[2] - rc[2]});
    return true;
}

namespace {

struct Adjusted {
    Result result;
    int computedScans = 0;
};

Adjusted adjust(const std::vector<ScanInfo>& scans, int pointCount, const std::vector<Observation>& obs,
                const std::vector<char>& rejected, const Options& opt)
{
    const int ns = static_cast<int>(scans.size());
    const int no = static_cast<int>(obs.size());
    Adjusted out;
    Result& res = out.result;
    res.scans.assign(static_cast<size_t>(ns), {});
    for (auto& s : res.scans)
        s.delta = identity();
    res.observations.resize(static_cast<size_t>(no));
    res.points.assign(static_cast<size_t>(pointCount), Vec3{0, 0, 0});
    res.pointValid.assign(static_cast<size_t>(pointCount), false);
    for (int k = 0; k < no; ++k) {
        res.observations[k].scan = obs[k].scan;
        res.observations[k].point = obs[k].point;
        res.observations[k].rejected = rejected[k] != 0;
    }

    // aktive Beobachtungen, Punkte mit mindestens zwei Beobachtungen
    std::vector<int> cnt(static_cast<size_t>(pointCount), 0);
    for (int k = 0; k < no; ++k)
        if (!rejected[k])
            ++cnt[obs[k].point];
    std::vector<char> used(static_cast<size_t>(no), 0);
    std::vector<std::vector<int>> byScan(static_cast<size_t>(ns));
    std::vector<std::vector<int>> byPoint(static_cast<size_t>(pointCount));
    for (int k = 0; k < no; ++k)
        if (!rejected[k] && cnt[obs[k].point] >= 2) {
            used[k] = 1;
            byScan[obs[k].scan].push_back(k);
            byPoint[obs[k].point].push_back(k);
        }

    // zusammenhaengende Teile des Netzes (Scans, die Zielpunkte teilen)
    std::vector<int> parent(static_cast<size_t>(ns));
    std::iota(parent.begin(), parent.end(), 0);
    auto find = [&](int x) {
        while (parent[x] != x) {
            parent[x] = parent[parent[x]];
            x = parent[x];
        }
        return x;
    };
    for (int p = 0; p < pointCount; ++p)
        for (size_t i = 1; i < byPoint[p].size(); ++i)
            parent[find(obs[byPoint[p][i]].scan)] = find(obs[byPoint[p][0]].scan);

    std::vector<Mat4> D(static_cast<size_t>(ns), identity());
    std::vector<char> placed(static_cast<size_t>(ns), 0);
    std::vector<std::string> note(static_cast<size_t>(ns));
    std::vector<char> inComponent(static_cast<size_t>(ns), 0);

    std::map<int, std::vector<int>> comps;
    for (int s = 0; s < ns; ++s)
        if (!byScan[s].empty())
            comps[find(s)].push_back(s);

    for (auto& cp : comps) {
        const std::vector<int>& members = cp.second;
        for (int s : members)
            inComponent[s] = 1;
        bool hasFixed = false;
        for (int s : members)
            hasFixed = hasFixed || scans[s].fixed;
        std::vector<int> pts;                        // Punkte dieses Teils
        {
            std::vector<char> seen(static_cast<size_t>(pointCount), 0);
            for (int s : members)
                for (int k : byScan[s])
                    if (!seen[obs[k].point]) {
                        seen[obs[k].point] = 1;
                        pts.push_back(obs[k].point);
                    }
        }
        std::vector<Vec3> Y(static_cast<size_t>(pointCount), Vec3{0, 0, 0});
        std::vector<char> Yvalid(static_cast<size_t>(pointCount), 0);

        // Lage der Zielpunkte aus den bereits ausgerichteten Scans; Punkte, die ein festgehaltener Scan sieht, liegen fest.
        auto estimate = [&] {
            for (int p : pts) {
                Vec3 sum{0, 0, 0};
                int n = 0, nFixed = 0, nAbs = 0;
                double wSum = 0, wFixed = 0;
                Vec3 sumFixed{0, 0, 0}, sumAbs{0, 0, 0};
                for (int k : byPoint[p]) {
                    const int s = obs[k].scan;
                    if (!placed[s])
                        continue;
                    const Vec3 q = moved(D[s], obs[k].world);
                    const double wk = obs[k].weight > 0.0 ? obs[k].weight : 1.0;
                    for (int i = 0; i < 3; ++i)
                        sum[i] += wk * q[i];
                    wSum += wk;
                    ++n;
                    if (scans[s].absolute) {
                        for (int i = 0; i < 3; ++i)
                            sumAbs[i] += q[i];
                        ++nAbs;
                    }
                    if (scans[s].fixed) {
                        for (int i = 0; i < 3; ++i)
                            sumFixed[i] += wk * q[i];
                        wFixed += wk;
                        ++nFixed;
                    }
                }
                Yvalid[p] = n > 0;
                if (nAbs > 0)
                    for (int i = 0; i < 3; ++i)
                        Y[p][i] = sumAbs[i] / nAbs;
                else if (nFixed > 0)
                    for (int i = 0; i < 3; ++i)
                        Y[p][i] = sumFixed[i] / wFixed;
                else if (n > 0)
                    for (int i = 0; i < 3; ++i)
                        Y[p][i] = sum[i] / wSum;
            }
        };
        // Ausrichtung eines Scans auf die Zielpunkte; liefert Zahl der Punkte (0 bei Fehler)
        auto fitScan = [&](int s, Mat4& m, std::string* why) -> int {
            std::vector<Vec3> a, b;
            std::vector<double> wts;
            for (int k : byScan[s])
                if (Yvalid[obs[k].point]) {
                    a.push_back(obs[k].world);
                    b.push_back(Y[obs[k].point]);
                    wts.push_back(obs[k].weight > 0.0 ? obs[k].weight : 1.0);
                }
            if (a.size() < (scans[s].horizontal ? 2u : 3u)) {
                if (why)
                    *why = scans[s].horizontal ? "Zu wenige gemeinsame Zielpunkte mit ausgerichteten Scans (mindestens 2)."
                                               : "Zu wenige gemeinsame Zielpunkte mit ausgerichteten Scans (mindestens 3).";
                return 0;
            }
            return fitRigid(a, b, scans[s].horizontal, m, why, &wts) ? static_cast<int>(a.size()) : 0;
        };

        // Ausgangsmenge: festgehaltene Scans, sonst der Scan mit den meisten Beobachtungen
        if (hasFixed) {
            for (int s : members)
                if (scans[s].fixed)
                    placed[s] = 1;
        } else {
            int anchor = members.front();
            for (int s : members)
                if (byScan[s].size() > byScan[anchor].size())
                    anchor = s;
            placed[anchor] = 1;
        }
        // Scans der Reihe nach anbauen: immer den mit den meisten Punkten auf bereits ausgerichteten Scans
        for (;;) {
            estimate();
            int bestScan = -1, bestCount = 0;
            Mat4 bestM = identity();
            for (int s : members) {
                if (placed[s])
                    continue;
                Mat4 m;
                std::string why;
                const int c = fitScan(s, m, &why);
                if (c == 0) {
                    note[s] = why;
                } else if (c > bestCount) {
                    bestCount = c;
                    bestScan = s;
                    bestM = m;
                }
            }
            if (bestScan < 0)
                break;
            D[bestScan] = bestM;
            placed[bestScan] = 1;
            note[bestScan].clear();
        }

        // Ausgleichung: Punkte und Scans abwechselnd verbessern
        std::vector<int> freeScans;
        for (int s : members)
            if (placed[s] && !scans[s].fixed)
                freeScans.push_back(s);
        int it = 0;
        bool conv = freeScans.empty();
        for (; it < opt.maxIterations && !conv; ++it) {
            estimate();
            std::vector<Mat4> nd(freeScans.size());
            std::vector<char> ok(freeScans.size(), 0);
            for (size_t i = 0; i < freeScans.size(); ++i) {
                std::string why;
                ok[i] = fitScan(freeScans[i], nd[i], &why) > 0;
            }
            double change = 0.0;
            for (size_t i = 0; i < freeScans.size(); ++i) {
                if (!ok[i])
                    continue;
                const int s = freeScans[i];
                for (int k : byScan[s])
                    change = std::max(change, dist(moved(nd[i], obs[k].world), moved(D[s], obs[k].world)));
                D[s] = nd[i];
            }
            conv = change < opt.convergence;
        }
        res.iterations = std::max(res.iterations, it);
        if (!conv)
            res.converged = false;

        // Ohne festgehaltenen Scan: Lage des Blocks moeglichst nah an der bisherigen (Schwerpunkte der Scans)
        if (!hasFixed) {
            std::vector<Vec3> c0, c1;
            bool anyHorizontal = false;
            for (int s : members)
                if (placed[s]) {
                    std::vector<Vec3> a, b;
                    for (int k : byScan[s]) {
                        a.push_back(obs[k].world);
                        b.push_back(moved(D[s], obs[k].world));
                    }
                    c0.push_back(centroid(a));
                    c1.push_back(centroid(b));
                    anyHorizontal = anyHorizontal || scans[s].horizontal;
                }
            Mat4 T = identity();
            std::string dummy;
            if (!(c0.size() >= 2 && fitRigid(c1, c0, anyHorizontal, T, &dummy))) {
                const Vec3 m0 = centroid(c0), m1 = centroid(c1);
                T = identity();
                for (int i = 0; i < 3; ++i)
                    T[i * 4 + 3] = m0[i] - m1[i];
            }
            for (int s : members)
                if (placed[s])
                    D[s] = multiply(T, D[s]);
        }
        estimate();                              // endgueltige Lage der Zielpunkte
        for (int p : pts) {
            res.points[p] = Y[p];
            res.pointValid[p] = Yvalid[p] != 0;
        }
    }

    // Ergebnisse je Beobachtung und Scan
    double sumSq = 0.0;
    int nUsed = 0;
    for (int k = 0; k < no; ++k) {
        const int s = obs[k].scan, p = obs[k].point;
        ObservationResult& r = res.observations[k];
        if (!used[k] || !placed[s] || !res.pointValid[p])
            continue;
        r.used = true;
        r.residual = dist(moved(D[s], obs[k].world), res.points[p]);
        if (scans[s].absolute)
            continue;
        sumSq += r.residual * r.residual;
        ++nUsed;
    }
    res.rms = nUsed > 0 ? std::sqrt(sumSq / nUsed) : 0.0;
    for (int s = 0; s < ns; ++s) {
        ScanResult& r = res.scans[s];
        r.fixed = scans[s].fixed;
        if (scans[s].fixed) {
            r.note = "festgehalten";
        } else if (!inComponent[s]) {
            r.note = "Keine Zielpunkte, die mit anderen Scans übereinstimmen (Nummern prüfen).";
        } else if (!placed[s]) {
            r.note = note[s].empty() ? "Nicht mit den übrigen Scans verbunden." : note[s];
        } else {
            r.computed = true;
            ++out.computedScans;
        }
        if (!inComponent[s])
            continue;
        r.delta = D[s];
        std::vector<Vec3> a;
        double sq = 0.0;
        int n = 0;
        std::vector<int> seenPoints;
        for (int k : byScan[s]) {
            if (!res.observations[k].used)
                continue;
            a.push_back(obs[k].world);
            sq += res.observations[k].residual * res.observations[k].residual;
            ++n;
            seenPoints.push_back(obs[k].point);
        }
        std::sort(seenPoints.begin(), seenPoints.end());
        r.points = static_cast<int>(std::unique(seenPoints.begin(), seenPoints.end()) - seenPoints.begin());
        r.rms = n > 0 ? std::sqrt(sq / n) : 0.0;
        if (!a.empty()) {
            const Vec3 c = centroid(a);
            r.shift = dist(moved(D[s], c), c);
        }
        const double tr = D[s][0] + D[s][5] + D[s][10];
        r.angleDeg = std::acos(std::clamp((tr - 1.0) / 2.0, -1.0, 1.0)) * 180.0 / kPi;
    }
    return out;
}

}  // namespace

Result solve(const std::vector<ScanInfo>& scans, int pointCount, const std::vector<Observation>& obs, const Options& options)
{
    std::vector<char> rejected(obs.size(), 0);
    Adjusted cur = adjust(scans, pointCount, obs, rejected, options);
    int rejections = 0;
    while (options.tolerance > 0.0 && rejections < options.maxRejections) {
        std::vector<int> order;
        for (size_t k = 0; k < obs.size(); ++k)
            if (cur.result.observations[k].used && cur.result.observations[k].residual > options.tolerance)
                order.push_back(static_cast<int>(k));
        if (order.empty())
            break;
        std::sort(order.begin(), order.end(), [&](int a, int b) {
            return cur.result.observations[a].residual > cur.result.observations[b].residual;
        });
        bool accepted = false;
        for (int k : order) {
            rejected[k] = 1;
            Adjusted cand = adjust(scans, pointCount, obs, rejected, options);
            if (cand.computedScans >= cur.computedScans) {      // der Ausschluss darf keinen Scan unberechenbar machen
                cur = std::move(cand);
                ++rejections;
                accepted = true;
                break;
            }
            rejected[k] = 0;
        }
        if (!accepted)
            break;
    }
    cur.result.rejected = rejections;
    return std::move(cur.result);
}

}  // namespace pc::core::bestfit
