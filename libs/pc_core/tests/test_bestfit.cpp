// Best-Fit ueber Zielpunkte (Qt-frei): Ausgleichung mit und ohne festgehaltene Scans, Ausreisser, Entartung.
#include <pc/core/BestFit.h>
#include <cmath>
#include <cstdio>
#include <random>

using namespace pc::core::bestfit;

static int g_fail = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); ++g_fail; } } while (0)

static Mat4 rot(double ox, double oy, double oz, Vec3 t)       // Rz*Ry*Rx, Winkel in Grad
{
    const double d = 3.14159265358979323846 / 180.0;
    const double cx = std::cos(ox * d), sx = std::sin(ox * d), cy = std::cos(oy * d), sy = std::sin(oy * d), cz = std::cos(oz * d), sz = std::sin(oz * d);
    Mat4 m = identity();
    m[0] = cz * cy;  m[1] = cz * sy * sx - sz * cx;  m[2] = cz * sy * cx + sz * sx;
    m[4] = sz * cy;  m[5] = sz * sy * sx + cz * cx;  m[6] = sz * sy * cx - cz * sx;
    m[8] = -sy;      m[9] = cy * sx;                 m[10] = cy * cx;
    m[3] = t[0]; m[7] = t[1]; m[11] = t[2];
    return m;
}


struct Net {
    std::vector<ScanInfo> scans;
    std::vector<Observation> obs;
    std::vector<Vec3> truth;                 // wahre Lage der Zielpunkte
    std::vector<Mat4> perturb;               // Stoerung je Scan: aktuelle Lage = perturb * wahre Lage
    int points = 0;
};

// n Scans, m Zielpunkte; jeder Scan sieht Punkte mit Wahrscheinlichkeit pSee. horizontal: Stoerung nur um Z.
static Net make(unsigned seed, int n, int m, double pSee, bool horizontal, double noise, std::vector<int> fixedScans = {})
{
    std::mt19937 r(seed);
    std::uniform_real_distribution<double> u(-1.0, 1.0);
    Net net;
    net.points = m;
    for (int p = 0; p < m; ++p)
        net.truth.push_back({u(r) * 12, u(r) * 12, u(r) * 3});
    for (int s = 0; s < n; ++s) {
        ScanInfo si;
        si.horizontal = horizontal;
        for (int f : fixedScans)
            if (f == s)
                si.fixed = true;
        net.scans.push_back(si);
        Mat4 P = si.fixed ? identity()
                          : rot(horizontal ? 0 : 5 * u(r), horizontal ? 0 : 5 * u(r), 5 * u(r), {0.1 * u(r), 0.1 * u(r), 0.1 * u(r)});
        net.perturb.push_back(P);
    }
    std::uniform_real_distribution<double> v(0.0, 1.0);
    for (int s = 0; s < n; ++s)
        for (int p = 0; p < m; ++p)
            if (v(r) < pSee) {
                Vec3 w = transformPoint(net.perturb[s], net.truth[p]);
                for (int i = 0; i < 3; ++i)
                    w[i] += noise * u(r);
                net.obs.push_back({s, p, w});
            }
    return net;
}

static double maxCorrectionError(const Net& net, const Result& res)       // |D*perturb - I| an den wahren Punkten
{
    double e = 0;
    for (size_t s = 0; s < net.scans.size(); ++s) {
        if (!res.scans[s].computed)
            continue;
        const Mat4 T = multiply(res.scans[s].delta, net.perturb[s]);
        for (const Vec3& p : net.truth) {
            const Vec3 q = transformPoint(T, p);
            e = std::max(e, std::sqrt((q[0] - p[0]) * (q[0] - p[0]) + (q[1] - p[1]) * (q[1] - p[1]) + (q[2] - p[2]) * (q[2] - p[2])));
        }
    }
    return e;
}

// Abstaende zwischen den ausgeglichenen Punkten muessen den wahren entsprechen (Netz gleich bis auf starre Bewegung)
static double shapeError(const Net& net, const Result& res)
{
    double e = 0;
    for (int a = 0; a < net.points; ++a)
        for (int b = a + 1; b < net.points; ++b) {
            if (!res.pointValid[a] || !res.pointValid[b])
                continue;
            auto d = [](const Vec3& x, const Vec3& y) { return std::sqrt((x[0] - y[0]) * (x[0] - y[0]) + (x[1] - y[1]) * (x[1] - y[1]) + (x[2] - y[2]) * (x[2] - y[2])); };
            e = std::max(e, std::abs(d(res.points[a], res.points[b]) - d(net.truth[a], net.truth[b])));
        }
    return e;
}

int main()
{
    // 1. Bausteine
    {
        std::vector<Vec3> a = {{0, 0, 0}, {5, 0, 0}, {0, 4, 0}, {1, 2, 3}}, b;
        const Mat4 M = rot(10, -20, 30, {1, 2, 3});
        for (const auto& p : a)
            b.push_back(transformPoint(M, p));
        Mat4 out;
        CHECK(fitRigid(a, b, false, out, nullptr));
        for (int i = 0; i < 16; ++i)
            CHECK(std::abs(out[i] - M[i]) < 1e-9);
        // nur Z
        const Mat4 Z = rot(0, 0, 25, {0.3, -0.2, 0.1});
        b.clear();
        for (const auto& p : a)
            b.push_back(transformPoint(Z, p));
        CHECK(fitRigid(a, b, true, out, nullptr));
        for (int i = 0; i < 16; ++i)
            CHECK(std::abs(out[i] - Z[i]) < 1e-9);
        // Gerade: abgelehnt
        std::vector<Vec3> g = {{0, 0, 0}, {1, 0, 0}, {2, 0, 0}};
        std::string note;
        CHECK(!fitRigid(g, g, false, out, &note) && !note.empty());
        CHECK(!fitRigid({{0, 0, 0}, {0, 0, 5}}, {{0, 0, 0}, {0, 0, 5}}, true, out, &note));     // uebereinander
    }
    // 2. Mit festgehaltenen Scans (0 und 1): alle anderen werden auf die richtige Lage gebracht
    for (int horizontal = 0; horizontal < 2; ++horizontal) {
        const Net net = make(7 + horizontal, 8, 14, 0.7, horizontal != 0, 0.002, {0, 1});
        const Result res = solve(net.scans, net.points, net.obs);
        CHECK(res.converged);
        int computed = 0;
        for (const auto& s : res.scans)
            computed += s.computed;
        CHECK(computed >= 5);
        CHECK(res.scans[0].fixed && !res.scans[0].computed);
        CHECK(maxCorrectionError(net, res) < 0.01);            // Zentimeter genau trotz 2 mm Rauschen
        CHECK(res.rms < 0.005);
    }
    // 3. Ohne festgehaltene Scans: freie Ausgleichung, Form stimmt, Block bleibt nahe der bisherigen Lage
    for (int horizontal = 0; horizontal < 2; ++horizontal) {
        const Net net = make(21 + horizontal, 8, 14, 0.7, horizontal != 0, 0.002);
        const Result res = solve(net.scans, net.points, net.obs);
        CHECK(res.converged);
        CHECK(shapeError(net, res) < 0.01);
        CHECK(res.rms < 0.005);
        double maxShift = 0;
        for (const auto& s : res.scans)
            maxShift = std::max(maxShift, s.shift);
        CHECK(maxShift < 0.3);                                  // bei 10 cm Stoerung bleibt der Block in der Naehe
    }
    // 4. Rauschfrei: exakt
    {
        const Net net = make(5, 6, 12, 0.8, false, 0.0, {0});
        const Result res = solve(net.scans, net.points, net.obs);
        CHECK(maxCorrectionError(net, res) < 1e-6);
    }
    // 5. Ausreisser: eine falsche Beobachtung (0,5 m daneben) wird erkannt und ausgeschlossen
    {
        Net net = make(11, 6, 14, 0.9, false, 0.002, {0});
        net.obs[10].world[0] += 0.5;
        const int wrongScan = net.obs[10].scan, wrongPoint = net.obs[10].point;
        Options o;
        o.tolerance = 0.03;
        const Result res = solve(net.scans, net.points, net.obs, o);
        CHECK(res.rejected >= 1);
        CHECK(res.observations[10].rejected || res.scans[wrongScan].fixed);
        (void)wrongPoint;
        CHECK(res.rms < 0.01);
    }
    // 6. Scan mit zu wenig gemeinsamen Punkten wird gemeldet und nicht bewegt
    {
        Net net = make(3, 4, 8, 0.9, false, 0.001, {0});
        std::vector<Observation> kept;
        int count = 0;
        for (const auto& o : net.obs) {
            if (o.scan == 3 && ++count > 2)
                continue;                                       // Scan 3 sieht nur 2 Punkte
            kept.push_back(o);
        }
        const Result res = solve(net.scans, net.points, kept);
        CHECK(!res.scans[3].computed && !res.scans[3].note.empty());
        CHECK(res.scans[3].delta[0] == 1.0 && res.scans[3].delta[3] == 0.0);
    }
    // 7. Zwei getrennte Teile: der eine mit festgehaltenem Scan, der andere frei
    {
        Net a = make(31, 3, 8, 1.0, false, 0.001, {0});
        Net b = make(32, 3, 8, 1.0, false, 0.001);
        std::vector<ScanInfo> scans = a.scans;
        scans.insert(scans.end(), b.scans.begin(), b.scans.end());
        std::vector<Observation> obs = a.obs;
        for (auto o : b.obs) {
            o.scan += 3;
            o.point += 8;
            obs.push_back(o);
        }
        const Result res = solve(scans, 16, obs);
        CHECK(res.scans[1].computed && res.scans[2].computed && res.scans[4].computed && res.scans[5].computed);
        CHECK(res.rms < 0.005);
    }
    // 8. Sollkoordinaten: gedachter fester Scan mit absoluten Beobachtungen; zwei echte Scans, einer sieht Soll-Punkte allein
    {
        Net net = make(41, 2, 8, 1.0, false, 0.0);
        // wahre Lage der Zielpunkte = Sollkoordinaten, Scans gestoert; Scan 0 sieht alle, Scan 1 alle
        std::vector<ScanInfo> scans = net.scans;
        ScanInfo virt;
        virt.fixed = true;
        virt.absolute = true;
        scans.push_back(virt);
        std::vector<Observation> obs = net.obs;
        for (int p = 0; p < 4; ++p)                              // nur 4 Punkte haben Sollkoordinaten
            obs.push_back({2, p, net.truth[static_cast<size_t>(p)]});
        const Result res = solve(scans, net.points, obs);
        CHECK(res.scans[0].computed && res.scans[1].computed);
        CHECK(res.rms < 1e-6);
        // beide Scans liegen nach der Rechnung auf den wahren Koordinaten
        for (const auto& o : net.obs) {
            const Vec3 w = transformPoint(res.scans[static_cast<size_t>(o.scan)].delta, o.world);
            const Vec3& t = net.truth[static_cast<size_t>(o.point)];
            CHECK(std::fabs(w[0] - t[0]) < 1e-6 && std::fabs(w[1] - t[1]) < 1e-6 && std::fabs(w[2] - t[2]) < 1e-6);
        }
    }
    // 9. Sollkoordinaten schlagen einen festgehaltenen echten Scan; Punkt, den nur ein Scan sieht, zaehlt trotzdem
    {
        std::vector<ScanInfo> scans(3);
        scans[0].fixed = true;                                    // echter Referenzscan, Lage um 1 m verschoben
        scans[1].horizontal = false;
        scans[2].fixed = scans[2].absolute = true;
        const std::vector<Vec3> truth = {{0, 0, 0}, {10, 0, 0}, {0, 10, 0}, {0, 0, 5}};
        std::vector<Observation> obs;
        for (int p = 0; p < 4; ++p) {
            Vec3 w = truth[static_cast<size_t>(p)];
            w[0] += 1.0;                                          // Scan 0 ist verschoben
            obs.push_back({0, p, w});
            obs.push_back({2, p, truth[static_cast<size_t>(p)]});
        }
        const Result res = solve(scans, 4, obs);
        for (int p = 0; p < 4; ++p) {
            CHECK(res.pointValid[static_cast<size_t>(p)]);
            CHECK(std::fabs(res.points[static_cast<size_t>(p)][0] - truth[static_cast<size_t>(p)][0]) < 1e-9);
        }
        // Punkt mit nur einem echten Scan und Sollwert: zaehlt (zwei Beobachtungen)
        std::vector<ScanInfo> s2(2);
        s2[1].fixed = s2[1].absolute = true;
        s2[0].horizontal = false;
        std::vector<Observation> o2;
        for (int p = 0; p < 4; ++p) {
            Vec3 w = truth[static_cast<size_t>(p)];
            w[1] -= 0.5;
            o2.push_back({0, p, w});
            o2.push_back({1, p, truth[static_cast<size_t>(p)]});
        }
        const Result r2 = solve(s2, 4, o2);
        CHECK(r2.scans[0].computed);
        CHECK(std::fabs(r2.scans[0].delta[7] - 0.5) < 1e-6);
        CHECK(r2.rms < 1e-6);
    }
    // 10. Gewichte: ein Punkt mit grossem Fehler und kleinem Gewicht verzieht das Ergebnis kaum
    {
        const std::vector<Vec3> truth = {{0, 0, 0}, {10, 0, 0}, {0, 10, 0}, {10, 10, 5}, {5, 5, 2}};
        std::vector<ScanInfo> scans(2);
        scans[0].fixed = true;
        scans[1].horizontal = false;
        auto build = [&](double weightBad) {
            std::vector<Observation> obs;
            for (size_t p = 0; p < truth.size(); ++p) {
                obs.push_back({0, static_cast<int>(p), truth[p]});
                Vec3 w = truth[p];
                w[0] += 0.2;                                      // Scan 1 liegt um 20 cm daneben ...
                if (p == 3)
                    w[2] += 0.15;                                 // ... und dieser Punkt ist zusaetzlich 15 cm falsch gemessen
                Observation o{1, static_cast<int>(p), w};
                o.weight = p == 3 ? weightBad : 1.0;
                obs.push_back(o);
            }
            return obs;
        };
        const Result eq = solve(scans, 5, build(1.0));
        const Result wt = solve(scans, 5, build(1e-6));
        const double errEq = std::fabs(eq.scans[1].delta[3] + 0.2) + std::fabs(eq.scans[1].delta[11]);
        const double errWt = std::fabs(wt.scans[1].delta[3] + 0.2) + std::fabs(wt.scans[1].delta[11]);
        CHECK(wt.scans[1].computed && eq.scans[1].computed);
        CHECK(errWt < 1e-3);
        CHECK(errEq > 10 * errWt);
        // fitRigid direkt
        std::vector<Vec3> src = truth, dst = truth;
        for (auto& v : dst) v[1] += 1.0;
        dst[3][1] += 0.5;
        std::vector<double> wts = {1, 1, 1, 1e-9, 1};
        Mat4 m;
        CHECK(fitRigid(src, dst, false, m, nullptr, &wts));
        CHECK(std::fabs(m[7] - 1.0) < 1e-4);
    }
    if (g_fail == 0)
        std::printf("test_bestfit OK\n");
    return g_fail;
}
