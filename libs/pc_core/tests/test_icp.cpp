// ICP-Best-Fit ueber Punktwolken (Qt-frei): Raum mit Boden, Waenden, Saeulen und Rampe aus drei Standpunkten.
#include <pc/core/Icp.h>
#include <cmath>
#include <cstdio>
#include <random>

using namespace pc::core;
using namespace pc::core::bestfit;

static int g_fail = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); ++g_fail; } } while (0)

static const double kPi = 3.14159265358979323846;

static Mat4 rotAxis(double ax, double ay, double az, double deg)
{
    const double n = std::sqrt(ax * ax + ay * ay + az * az);
    ax /= n; ay /= n; az /= n;
    const double a = deg * kPi / 180.0, c = std::cos(a), s = std::sin(a), t = 1 - c;
    Mat4 m = identity();
    m[0] = t * ax * ax + c;      m[1] = t * ax * ay - s * az; m[2] = t * ax * az + s * ay;
    m[4] = t * ax * ay + s * az; m[5] = t * ay * ay + c;      m[6] = t * ay * az - s * ax;
    m[8] = t * ax * az - s * ay; m[9] = t * ay * az + s * ax; m[10] = t * az * az + c;
    return m;
}

static Mat4 translation(const Vec3& t)
{
    Mat4 m = identity();
    m[3] = t[0]; m[7] = t[1]; m[11] = t[2];
    return m;
}

static Mat4 inverseRigid(const Mat4& m)
{
    Mat4 r = identity();
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j)
            r[i * 4 + j] = m[j * 4 + i];
    for (int i = 0; i < 3; ++i)
        r[i * 4 + 3] = -(r[i * 4] * m[3] + r[i * 4 + 1] * m[7] + r[i * 4 + 2] * m[11]);
    return r;
}

struct Patch { Vec3 o, u, v; };      // Rechteck: o + a*u + b*v, a,b in [0,1]

static std::vector<Patch> scene()
{
    std::vector<Patch> p;
    p.push_back({{-10, -8, 0}, {20, 0, 0}, {0, 16, 0}});                   // Boden
    p.push_back({{-10, -8, 0}, {0, 16, 0}, {0, 0, 4}});                    // Wand x = -10
    p.push_back({{10, -8, 0}, {0, 16, 0}, {0, 0, 4}});                     // Wand x = +10
    p.push_back({{-10, -8, 0}, {20, 0, 0}, {0, 0, 4}});                    // Wand y = -8
    p.push_back({{-10, 8, 0}, {20, 0, 0}, {0, 0, 4}});                     // Wand y = +8
    auto box = [&](double x, double y, double w, double h) {               // Saeule mit vier Seiten
        p.push_back({{x, y, 0}, {w, 0, 0}, {0, 0, h}});
        p.push_back({{x, y + w, 0}, {w, 0, 0}, {0, 0, h}});
        p.push_back({{x, y, 0}, {0, w, 0}, {0, 0, h}});
        p.push_back({{x + w, y, 0}, {0, w, 0}, {0, 0, h}});
    };
    box(3, 2, 1.2, 3);
    box(-4, 3, 1.5, 2.5);
    const double t = std::tan(20 * kPi / 180.0);
    p.push_back({{-6, -6, 0}, {4, 0, 4 * t}, {0, 3, 0}});                  // Rampe
    return p;
}

static double area(const Patch& p)
{
    const double cx = p.u[1] * p.v[2] - p.u[2] * p.v[1], cy = p.u[2] * p.v[0] - p.u[0] * p.v[2], cz = p.u[0] * p.v[1] - p.u[1] * p.v[0];
    return std::sqrt(cx * cx + cy * cy + cz * cz);
}

static std::vector<Vec3> surfaceSamples(const std::vector<Patch>& sc, unsigned seed, int perM2)
{
    std::mt19937 r(seed);
    std::uniform_real_distribution<double> u(0, 1);
    std::vector<Vec3> out;
    for (const Patch& p : sc) {
        const int n = static_cast<int>(area(p) * perM2);
        for (int i = 0; i < n; ++i) {
            const double a = u(r), b = u(r);
            out.push_back({p.o[0] + a * p.u[0] + b * p.v[0], p.o[1] + a * p.u[1] + b * p.v[1], p.o[2] + a * p.u[2] + b * p.v[2]});
        }
    }
    return out;
}

struct Net {
    std::vector<icp::ScanCloud> scans;
    std::vector<Mat4> truth, perturb;
    std::vector<Vec3> probe;          // Punkte der Szene zur Kontrolle
};

static Net make(unsigned seed, bool horizontal, int fixedScan, double maxCm = 10, double maxDeg = 5)
{
    std::mt19937 r(seed);
    std::uniform_real_distribution<double> u(-1, 1);
    Net net;
    const auto sc = scene();
    net.probe = surfaceSamples(sc, 999, 2);
    const Vec3 pos[3] = {{0, 0, 1.5}, {6, -3, 1.5}, {-5, 4, 1.5}};
    const double yaw[3] = {0, 40, -100};
    for (int i = 0; i < 3; ++i) {
        Mat4 M = multiply(translation(pos[i]), rotAxis(0, 0, 1, yaw[i]));
        net.truth.push_back(M);
        const Mat4 Mi = inverseRigid(M);
        icp::ScanCloud c;
        c.horizontal = horizontal;
        c.fixed = (i == fixedScan);
        std::normal_distribution<double> noise(0, 0.002);
        for (const Vec3& w : surfaceSamples(sc, 100 + seed * 7 + i, 400)) {
            const double dx = w[0] - pos[i][0], dy = w[1] - pos[i][1], dz = w[2] - pos[i][2];
            if (dx * dx + dy * dy + dz * dz > 14.0 * 14.0)
                continue;
            const Vec3 l = transformPoint(Mi, w);
            c.xyz.push_back(l[0] + noise(r));
            c.xyz.push_back(l[1] + noise(r));
            c.xyz.push_back(l[2] + noise(r));
        }
        Mat4 P = identity();
        if (!c.fixed) {
            const Mat4 rot = horizontal ? rotAxis(0, 0, 1, maxDeg * u(r))
                                        : rotAxis(u(r) + 0.01, u(r), u(r), maxDeg * std::abs(u(r)));
            const Mat4 about = multiply(translation(pos[i]), multiply(rot, translation({-pos[i][0], -pos[i][1], -pos[i][2]})));
            P = multiply(translation({maxCm / 100 * u(r), maxCm / 100 * u(r), horizontal ? maxCm / 100 * u(r) : maxCm / 100 * u(r)}), about);
        }
        net.perturb.push_back(P);
        c.pose = multiply(P, M);
        net.scans.push_back(std::move(c));
    }
    return net;
}

static double dist(const Vec3& a, const Vec3& b)
{
    return std::sqrt((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]));
}

// Fehler der Korrektur A_i = D_i * P_i gegenueber der Wahrheit an den Kontrollpunkten
static double correctionError(const Net& n, const icp::Result& res)
{
    double e = 0;
    for (size_t i = 0; i < n.scans.size(); ++i) {
        if (n.scans[i].fixed)
            continue;
        const Mat4 A = multiply(res.scans[i].delta, n.perturb[i]);
        for (const Vec3& p : n.probe)
            e = std::max(e, dist(transformPoint(A, p), p));
    }
    return e;
}

// Ohne feste Scans: relative Lage der Scans zueinander gegenueber der Wahrheit
static double relativeError(const Net& n, const icp::Result& res)
{
    double e = 0;
    const Mat4 A0 = multiply(res.scans[0].delta, n.perturb[0]);
    for (size_t i = 1; i < n.scans.size(); ++i) {
        const Mat4 Ai = multiply(res.scans[i].delta, n.perturb[i]);
        const Mat4 rel = multiply(inverseRigid(A0), Ai);          // sollte gleich sein, wenn alle um dieselbe starre Bewegung versetzt sind
        for (const Vec3& p : n.probe)
            e = std::max(e, dist(transformPoint(rel, p), p));
    }
    return e;
}

int main()
{
    icp::Options opt;
    opt.spacing = 0.06;
    opt.endRadius = 0.12;
    opt.startRadius = 1.0;
    opt.iterations = 50;

    for (int horizontal = 0; horizontal < 2; ++horizontal) {
        // Mit einem festgehaltenen Scan
        {
            const Net net = make(5 + horizontal, horizontal != 0, 0);
            const icp::Result res = icp::run(net.scans, opt);
            const double e = correctionError(net, res);
            std::printf("fest  h=%d: iter=%d conv=%d rms=%.4f err=%.4f  ov=%.2f/%.2f\n", horizontal, res.iterations, res.converged, res.rms, e,
                        res.scans[1].overlap, res.scans[2].overlap);
            CHECK(res.scans[0].fixed && !res.scans[0].computed);
            CHECK(res.scans[1].computed && res.scans[2].computed);
            CHECK(e < 0.01);                 // unter 1 cm trotz 2 mm Rauschen und 10 cm / 5 Grad Stoerung
            CHECK(res.rms < 0.01);
        }
        // Ohne festgehaltene Scans: Form (relative Lage) stimmt
        {
            const Net net = make(15 + horizontal, horizontal != 0, -1);
            const icp::Result res = icp::run(net.scans, opt);
            const double e = relativeError(net, res);
            double maxShift = 0;
            for (const auto& s : res.scans)
                maxShift = std::max(maxShift, s.shift);
            std::printf("frei  h=%d: iter=%d conv=%d rms=%.4f relErr=%.4f maxShift=%.3f\n", horizontal, res.iterations, res.converged, res.rms, e, maxShift);
            CHECK(e < 0.015);
            CHECK(maxShift < 0.3);
        }
    }
    // Zu wenig Ueberlappung: Scan weit weg
    {
        Net net = make(3, true, 0);
        std::vector<icp::ScanCloud> s = net.scans;
        for (size_t k = 0; k < s[2].xyz.size(); k += 3)
            s[2].xyz[k] += 200.0;              // Scan 2 liegt 200 m entfernt
        const icp::Result res = icp::run(s, opt);
        CHECK(!res.scans[2].computed && !res.scans[2].note.empty());
        CHECK(res.scans[2].delta[3] == 0.0);
    }
    // Duenne Wand mit zwei Seiten: Scan A (links der Wand) sieht Seite x = 0, Scan B (rechts) sieht Seite x = 0,12.
    // Beide sehen Boden und Stirnwand; in x bestimmt sich die Lage nur ueber die Wandseiten. Ohne Beachtung der Normalenrichtung
    // zieht ICP die beiden Seiten aufeinander (B verschiebt sich um etwa 0,12 m), mit Beachtung bleibt B stehen.
    {
        std::mt19937 r(11);
        std::normal_distribution<double> noise(0, 0.002);
        std::vector<Patch> sc;
        sc.push_back({{-8, -6, 0}, {16, 0, 0}, {0, 12, 0}});                 // Boden
        sc.push_back({{-8, 6, 0}, {16, 0, 0}, {0, 0, 4}});                   // Stirnwand y = 6
        sc.push_back({{0, -6, 0}, {0, 12, 0}, {0, 0, 4}});                   // Wandseite x = 0
        sc.push_back({{0.12, -6, 0}, {0, 12, 0}, {0, 0, 4}});                // Wandseite x = 0,12
        const Vec3 pos[2] = {{-3, 0, 1.5}, {3.12, 0, 1.5}};
        icp::ScanCloud cl[2];
        for (int i = 0; i < 2; ++i) {
            const Mat4 M = translation(pos[i]);
            const Mat4 Mi = inverseRigid(M);
            for (const Vec3& w : surfaceSamples(sc, 40 + i, 400)) {
                const bool isA = std::abs(w[0]) < 1e-9, isB = std::abs(w[0] - 0.12) < 1e-9;
                if ((i == 0 && isB) || (i == 1 && isA))
                    continue;                                                // jeder Scan sieht nur seine Wandseite
                const Vec3 l = transformPoint(Mi, w);
                cl[i].xyz.push_back(l[0] + noise(r));
                cl[i].xyz.push_back(l[1] + noise(r));
                cl[i].xyz.push_back(l[2] + noise(r));
            }
        }
        cl[0].pose = translation(pos[0]);
        cl[0].fixed = true;
        cl[1].pose = multiply(translation({0.0, 0.04, 0.03}), translation(pos[1]));     // B: y/z-Fehler, x stimmt
        cl[1].horizontal = true;
        for (int mode = 0; mode < 2; ++mode) {
            icp::Options o2 = opt;
            o2.orientNormals = (mode == 1);
            o2.startRadius = 0.3;
            const icp::Result res = icp::run({cl[0], cl[1]}, o2);
            const double dx = res.scans[1].delta[3];
            std::printf("duenne Wand, Normalenrichtung %s: Verschiebung von B in x = %.3f m (y %.3f, z %.3f)\n", mode ? "beachtet" : "nicht beachtet",
                        dx, res.scans[1].delta[7], res.scans[1].delta[11]);
            if (mode == 0)
                CHECK(std::abs(dx) > 0.05);        // falsche Zuordnung zieht B zur anderen Wandseite
            else {
                CHECK(std::abs(dx) < 0.02);
                CHECK(std::abs(res.scans[1].delta[7] + 0.04) < 0.01);       // y wird weiterhin ueber die Stirnwand korrigiert
                CHECK(std::abs(res.scans[1].delta[11] + 0.03) < 0.01);
            }
        }
    }
    // Abbruch
    {
        const Net net = make(5, true, 0);
        const icp::Result res = icp::run(net.scans, opt, [](int, int, const std::string&) { return false; });
        CHECK(res.cancelled);
    }
    if (g_fail == 0)
        std::printf("test_icp OK\n");
    return g_fail;
}
