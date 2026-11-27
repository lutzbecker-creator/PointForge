#include <pc/core/TargetDetect.h>
#include <pc/core/Panorama.h>
#include <algorithm>
#include <cmath>
#include <functional>
#include <atomic>
#include <thread>

namespace pc::core {

namespace {
constexpr double kPi = 3.14159265358979323846;

struct RawHit {
    int cx, cy;       // Ecke zwischen den Pixeln (cx-1,cx) und (cy-1,cy)
    double s, score;
    bool darkTL;
};

// Integralbild eines Streifens (Zeilen y0..y1), seitlich mit wrap-Rand. Summen passen in 32 Bit (Streifen <= 1100 Zeilen).
struct Band {
    int y0 = 0, y1 = 0, pad = 0, W = 0;
    std::vector<uint32_t> I;       // (rows+1) x (W+2*pad+1)
    int stride() const { return W + 2 * pad + 1; }
    void build(const GrayImage& g, int yb0, int yb1, int padX, bool wrap)
    {
        y0 = yb0; y1 = yb1; pad = padX; W = g.w;
        const int rows = y1 - y0, st = stride();
        I.assign(static_cast<size_t>(rows + 1) * static_cast<size_t>(st), 0u);
        for (int r = 0; r < rows; ++r) {
            uint32_t run = 0;
            const int y = y0 + r;
            for (int c = 0; c < W + 2 * pad; ++c) {
                int x = c - pad;
                if (wrap)
                    x = ((x % W) + W) % W;
                else
                    x = std::clamp(x, 0, W - 1);
                run += g.px[static_cast<size_t>(y) * static_cast<size_t>(W) + static_cast<size_t>(x)];
                I[static_cast<size_t>(r + 1) * static_cast<size_t>(st) + static_cast<size_t>(c + 1)] =
                    I[static_cast<size_t>(r) * static_cast<size_t>(st) + static_cast<size_t>(c + 1)] + run;
            }
        }
    }
    // Summe ueber x in [xa, xb), y in [ya, yb) (Bildkoordinaten, x darf ueber den Rand hinaus um pad)
    uint32_t sum(int xa, int ya, int xb, int yb) const
    {
        const int st = stride();
        auto at = [&](int x, int y) { return I[static_cast<size_t>(y - y0) * static_cast<size_t>(st) + static_cast<size_t>(x + pad)]; };
        return at(xb, yb) - at(xa, yb) - at(xb, ya) + at(xa, ya);
    }
};

void scanBand(const GrayImage& g, const CheckerOptions& opt, const std::vector<int>& sizes, int ya, int yb, std::vector<RawHit>& out)
{
    const int smax = sizes.back();
    const int yb0 = std::max(0, ya - smax), yb1 = std::min(g.h, yb + smax);
    Band band;
    band.build(g, yb0, yb1, smax + 1, opt.wrapX);
    for (int s : sizes) {
        const double area = static_cast<double>(s) * s;
        const int y0 = std::max(ya, s), y1 = std::min(yb, g.h - s);
        const int x0 = opt.wrapX ? 0 : s, x1 = opt.wrapX ? g.w : g.w - s;
        for (int cy = y0; cy < y1; ++cy) {
            for (int cx = x0; cx < x1; ++cx) {
                const double A = band.sum(cx - s, cy - s, cx, cy) / area;       // links oben
                const double B = band.sum(cx, cy - s, cx + s, cy) / area;       // rechts oben
                const double C = band.sum(cx - s, cy, cx, cy + s) / area;       // links unten
                const double D = band.sum(cx, cy, cx + s, cy + s) / area;       // rechts unten
                const double diag = (A + D) * 0.5, anti = (B + C) * 0.5;
                const double c = anti - diag;                                   // > 0: schwarz auf der Diagonale A-D
                const double ac = std::abs(c);
                // Relativer Kontrast (Michelson): unabhaengig von der Gesamthelligkeit. Dunkle Intensitaetsbilder
                // (Scanpunkte) haben kleine Absolutwerte, das Muster ist aber genauso deutlich.
                const double michelson = ac / (A + B + C + D) * 2.0;           // (hell - dunkel) / (hell + dunkel)
                if (ac < opt.minAbsContrast || michelson < opt.minContrast)
                    continue;
                const double imbalance = (std::abs(A - D) + std::abs(B - C)) / (2.0 * ac);
                if (imbalance >= 1.0)
                    continue;
                const double score = std::min(1.0, michelson * 2.0) * (1.0 - imbalance);
                if (score >= opt.minScore)
                    out.push_back({cx, cy, static_cast<double>(s), score, c > 0});
            }
        }
    }
}
}  // namespace

namespace {
// Mittelwert und Streuung eines Vierecks (x in [xa,xb), y in [ya,yb)), seitlich mit wrap
void boxStats(const GrayImage& g, int xa, int ya, int xb, int yb, bool wrap, double& mean, double& sd)
{
    double sum = 0, sq = 0;
    int n = 0;
    for (int y = std::max(0, ya); y < std::min(g.h, yb); ++y)
        for (int x = xa; x < xb; ++x) {
            const int xx = wrap ? ((x % g.w) + g.w) % g.w : std::clamp(x, 0, g.w - 1);
            const double v = g.at(xx, y);
            sum += v; sq += v * v; ++n;
        }
    if (n == 0) { mean = 0; sd = 1e9; return; }
    mean = sum / n;
    sd = std::sqrt(std::max(0.0, sq / n - mean * mean));
}

bool quadrantsUniform(const GrayImage& g, int cx, int cy, int s, bool wrap)
{
    double m[4], sd[4];
    boxStats(g, cx - s, cy - s, cx, cy, wrap, m[0], sd[0]);
    boxStats(g, cx, cy - s, cx + s, cy, wrap, m[1], sd[1]);
    boxStats(g, cx - s, cy, cx, cy + s, wrap, m[2], sd[2]);
    boxStats(g, cx, cy, cx + s, cy + s, wrap, m[3], sd[3]);
    const double contrast = std::abs((m[1] + m[2]) * 0.5 - (m[0] + m[3]) * 0.5);
    const double worst = std::max(std::max(sd[0], sd[1]), std::max(sd[2], sd[3]));
    return contrast > 1e-6 && worst <= 0.5 * contrast;
}
}  // namespace

GrayImage grayFromRgb(const uint8_t* rgb, int w, int h)
{
    GrayImage g;
    g.w = w; g.h = h;
    g.px.resize(static_cast<size_t>(w) * static_cast<size_t>(h));
    for (size_t i = 0; i < g.px.size(); ++i)
        g.px[i] = static_cast<uint8_t>((299u * rgb[3 * i] + 587u * rgb[3 * i + 1] + 114u * rgb[3 * i + 2] + 500u) / 1000u);
    return g;
}

GrayImage grayFromRgb(const PanoramaImage& im)
{
    return im.empty() ? GrayImage{} : grayFromRgb(im.rgb.data(), im.width, im.height);
}

bool refineSaddle(const GrayImage& img, double sizePx, double& x, double& y)
{
    // Gewichtetes Gradientenverfahren: der Mittelpunkt ist der Punkt mit dem kleinsten Abstand zu allen Kanten (Gradient
    // steht senkrecht zur Kante). Gauss-Gewicht um den aktuellen Punkt, Fenster gross genug, dass der Rand kaum zaehlt.
    const double sigma = std::max(1.5, 0.45 * sizePx);
    const int r = static_cast<int>(std::ceil(3.0 * sigma)) + 1;
    double cx = x, cy = y;
    for (int it = 0; it < 12; ++it) {
        const int ix = static_cast<int>(std::floor(cx)), iy = static_cast<int>(std::floor(cy));
        double a11 = 0, a12 = 0, a22 = 0, b1 = 0, b2 = 0;
        for (int j = iy - r; j <= iy + r; ++j) {
            if (j < 1 || j >= img.h - 1)
                continue;
            for (int i = ix - r; i <= ix + r; ++i) {
                const int ii = ((i % img.w) + img.w) % img.w;
                const int il = (ii + img.w - 1) % img.w, ir = (ii + 1) % img.w;
                const double gx = 0.5 * (img.at(ir, j) - img.at(il, j));
                const double gy = 0.5 * (img.at(ii, j + 1) - img.at(ii, j - 1));
                const double px = i + 0.5, py = j + 0.5;
                const double dx = px - cx, dy = py - cy;
                const double w = std::exp(-(dx * dx + dy * dy) / (2.0 * sigma * sigma));
                const double h11 = w * gx * gx, h12 = w * gx * gy, h22 = w * gy * gy;
                a11 += h11; a12 += h12; a22 += h22;
                b1 += h11 * px + h12 * py;
                b2 += h12 * px + h22 * py;
            }
        }
        const double det = a11 * a22 - a12 * a12;
        if (!(det > 1e-9))
            return false;
        const double nx = (a22 * b1 - a12 * b2) / det;
        const double ny = (a11 * b2 - a12 * b1) / det;
        if (std::hypot(nx - x, ny - y) > std::max(1.5, 0.6 * sizePx))       // unplausibel weit vom Startwert
            return false;
        const double step = std::hypot(nx - cx, ny - cy);
        cx = nx; cy = ny;
        if (step < 0.001)
            break;
    }
    x = cx; y = cy;
    return true;
}

std::vector<CheckerHit> detectCheckerboards(const GrayImage& img, const CheckerOptions& opt)
{
    std::vector<CheckerHit> result;
    if (img.empty() || img.w < 16 || img.h < 16)
        return result;
    // Massstaebe geometrisch
    std::vector<int> sizes;
    const int steps = std::max(1, opt.scaleSteps);
    for (int k = 0; k < steps; ++k) {
        const double t = steps == 1 ? 0.0 : static_cast<double>(k) / (steps - 1);
        const int s = static_cast<int>(std::lround(opt.minSquarePx * std::pow(opt.maxSquarePx / opt.minSquarePx, t)));
        if (s >= 2 && (sizes.empty() || s != sizes.back()))
            sizes.push_back(s);
    }
    if (sizes.empty())
        return result;

    // Streifen parallel
    const int bandRows = 700;
    std::vector<std::pair<int, int>> bands;
    for (int y = 0; y < img.h; y += bandRows)
        bands.push_back({y, std::min(img.h, y + bandRows)});
    std::vector<std::vector<RawHit>> parts(bands.size());
    const unsigned nThreads = std::max(1u, std::min<unsigned>(std::thread::hardware_concurrency(), 8u));
    std::vector<std::thread> pool;
    std::atomic<size_t> next{0};
    for (unsigned t = 0; t < nThreads; ++t)
        pool.emplace_back([&] {
            for (size_t i = next++; i < bands.size(); i = next++)
                scanBand(img, opt, sizes, bands[i].first, bands[i].second, parts[i]);
        });
    for (auto& th : pool)
        th.join();

    std::vector<RawHit> raw;
    for (auto& p : parts)
        raw.insert(raw.end(), p.begin(), p.end());
    std::sort(raw.begin(), raw.end(), [](const RawHit& a, const RawHit& b) { return a.score > b.score; });

    // Nicht-Maximum-Unterdrueckung ueber Ort und Massstab. Bei gleichwertigen Treffern (Punktzahl nahe der besten) gilt der
    // groesste Massstab: ein Muster von 10 Pixeln Feldkante wird auch bei 3 Pixeln "gut" erkannt, die Feldkante ist aber 10.
    struct Kept { double x, y, s, score; bool darkTL; std::vector<double> scales; };
    std::vector<Kept> kept;
    for (const RawHit& h : raw) {
        bool dup = false;
        for (Kept& k : kept) {
            double dx = std::abs(h.cx - k.x);
            if (opt.wrapX)
                dx = std::min(dx, img.w - dx);
            const double lim = 1.6 * std::max(h.s, k.s);
            if (dx < lim && std::abs(h.cy - k.y) < lim) {
                dup = true;
                if (h.score >= 0.85 * k.score && h.darkTL == k.darkTL)
                    k.scales.push_back(h.s);
                break;
            }
        }
        if (!dup)
            kept.push_back({static_cast<double>(h.cx), static_cast<double>(h.cy), h.s, h.score, h.darkTL, {h.s}});
    }
    for (Kept& k : kept) {
        // Groesster Massstab, bei dem die vier Viertel in sich gleichmaessig sind (Rauschen und Punktraster scheitern
        // bei jedem; ein zu grosser Massstab greift ueber die Felder hinaus und faellt ebenfalls durch).
        std::sort(k.scales.begin(), k.scales.end(), std::greater<double>());
        double chosen = -1;
        for (double sc : k.scales)
            if (quadrantsUniform(img, static_cast<int>(k.x), static_cast<int>(k.y), static_cast<int>(sc), opt.wrapX)) {
                chosen = sc;
                break;
            }
        if (chosen < 0)
            continue;
        k.s = chosen;
        CheckerHit r;
        r.x = k.x;                 // Ecke zwischen Pixeln = stetige Koordinate cx
        r.y = k.y;
        r.sizePx = k.s;
        r.score = k.score;
        r.darkTopLeft = k.darkTL;
        if (opt.refine) {
            double rx = r.x, ry = r.y;
            if (refineSaddle(img, r.sizePx, rx, ry)) {
                r.x = rx; r.y = ry;
            }
        }
        if (opt.wrapX) {                 // Rand-Treffer: x liegt wieder im Bild
            if (r.x < 0) r.x += img.w;
            if (r.x >= img.w) r.x -= img.w;
        }
        result.push_back(r);
        if (static_cast<int>(result.size()) >= opt.maxHits)
            break;
    }
    return result;
}

void panoramaDirection(double px, double py, int w, int h, double dir[3])
{
    const double az = (0.5 - px / w) * 2.0 * kPi;
    const double el = (0.5 - py / h) * kPi;
    dir[0] = std::cos(el) * std::cos(az);
    dir[1] = std::cos(el) * std::sin(az);
    dir[2] = std::sin(el);
}

void panoramaPixel(const double dir[3], int w, int h, double& px, double& py)
{
    const double az = std::atan2(dir[1], dir[0]);
    const double el = std::atan2(dir[2], std::hypot(dir[0], dir[1]));
    px = (0.5 - az / (2.0 * kPi)) * w;
    if (px < 0) px += w;
    if (px >= w) px -= w;
    py = (0.5 - el / kPi) * h;
}

namespace {
// Kleinster Eigenvektor einer symmetrischen 3x3-Matrix (Jacobi-Verfahren)
void smallestEigenvector(double a[3][3], double v[3])
{
    double V[3][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    for (int sweep = 0; sweep < 30; ++sweep) {
        const double off = std::abs(a[0][1]) + std::abs(a[0][2]) + std::abs(a[1][2]);
        if (off < 1e-18)
            break;
        for (int p = 0; p < 2; ++p)
            for (int q = p + 1; q < 3; ++q) {
                if (std::abs(a[p][q]) < 1e-30)
                    continue;
                const double theta = (a[q][q] - a[p][p]) / (2.0 * a[p][q]);
                const double t = (theta >= 0 ? 1.0 : -1.0) / (std::abs(theta) + std::sqrt(theta * theta + 1.0));
                const double c = 1.0 / std::sqrt(t * t + 1.0), s = t * c;
                for (int k = 0; k < 3; ++k) {
                    const double akp = a[k][p], akq = a[k][q];
                    a[k][p] = c * akp - s * akq;
                    a[k][q] = s * akp + c * akq;
                }
                for (int k = 0; k < 3; ++k) {
                    const double apk = a[p][k], aqk = a[q][k];
                    a[p][k] = c * apk - s * aqk;
                    a[q][k] = s * apk + c * aqk;
                }
                for (int k = 0; k < 3; ++k) {
                    const double vkp = V[k][p], vkq = V[k][q];
                    V[k][p] = c * vkp - s * vkq;
                    V[k][q] = s * vkp + c * vkq;
                }
            }
    }
    int m = 0;
    for (int i = 1; i < 3; ++i)
        if (a[i][i] < a[m][m])
            m = i;
    for (int k = 0; k < 3; ++k)
        v[k] = V[k][m];
}
}  // namespace

bool locateOnSurface(const std::vector<float>& depth, int w, int h, double px, double py, double radiusPx, SurfacePoint& out)
{
    if (w <= 0 || h <= 0 || depth.size() < static_cast<size_t>(w) * static_cast<size_t>(h))
        return false;
    double ray[3];
    panoramaDirection(px, py, w, h, ray);
    const int ix = static_cast<int>(std::floor(px)), iy = static_cast<int>(std::floor(py));
    const int r = std::max(2, static_cast<int>(std::ceil(radiusPx)));

    struct P { double v[3]; };
    std::vector<P> pts;
    for (int j = std::max(0, iy - r); j <= std::min(h - 1, iy + r); ++j)
        for (int i = ix - r; i <= ix + r; ++i) {
            const int ii = ((i % w) + w) % w;
            const float d = depth[static_cast<size_t>(j) * static_cast<size_t>(w) + static_cast<size_t>(ii)];
            if (d < 0.f)
                continue;
            double dir[3];
            panoramaDirection(ii + 0.5, j + 0.5, w, h, dir);
            pts.push_back({{d * dir[0], d * dir[1], d * dir[2]}});
        }

    // Rueckfall: Entfernung des naechsten gueltigen Pixels
    auto fallback = [&]() {
        float best = -1.f;
        double bestD = 1e18;
        for (int j = std::max(0, iy - r); j <= std::min(h - 1, iy + r); ++j)
            for (int i = ix - r; i <= ix + r; ++i) {
                const int ii = ((i % w) + w) % w;
                const float d = depth[static_cast<size_t>(j) * static_cast<size_t>(w) + static_cast<size_t>(ii)];
                if (d < 0.f)
                    continue;
                const double dd = (ii + 0.5 - px) * (ii + 0.5 - px) + (j + 0.5 - py) * (j + 0.5 - py);
                if (dd < bestD) { bestD = dd; best = d; }
            }
        if (best < 0.f)
            return false;
        for (int k = 0; k < 3; ++k)
            out.xyz[k] = best * ray[k];
        out.range = best;
        out.plane = false;
        out.used = 0;
        return true;
    };
    if (pts.size() < 30)
        return fallback();

    double n[3] = {0, 0, 0}, c0[3] = {0, 0, 0};
    double rms = 0;
    std::vector<char> use(pts.size(), 1);
    for (int pass = 0; pass < 3; ++pass) {
        double cnt = 0;
        c0[0] = c0[1] = c0[2] = 0;
        for (size_t i = 0; i < pts.size(); ++i)
            if (use[i]) {
                for (int k = 0; k < 3; ++k) c0[k] += pts[i].v[k];
                cnt += 1;
            }
        if (cnt < 20)
            return fallback();
        for (int k = 0; k < 3; ++k) c0[k] /= cnt;
        double cov[3][3] = {{0, 0, 0}, {0, 0, 0}, {0, 0, 0}};
        for (size_t i = 0; i < pts.size(); ++i)
            if (use[i]) {
                double d[3] = {pts[i].v[0] - c0[0], pts[i].v[1] - c0[1], pts[i].v[2] - c0[2]};
                for (int a = 0; a < 3; ++a)
                    for (int b = 0; b < 3; ++b)
                        cov[a][b] += d[a] * d[b];
            }
        smallestEigenvector(cov, n);
        double sq = 0;
        for (size_t i = 0; i < pts.size(); ++i)
            if (use[i]) {
                const double e = n[0] * (pts[i].v[0] - c0[0]) + n[1] * (pts[i].v[1] - c0[1]) + n[2] * (pts[i].v[2] - c0[2]);
                sq += e * e;
            }
        rms = std::sqrt(sq / cnt);
        const double lim = 3.0 * std::max(rms, 0.004);
        bool changed = false;
        for (size_t i = 0; i < pts.size(); ++i) {
            const double e = std::abs(n[0] * (pts[i].v[0] - c0[0]) + n[1] * (pts[i].v[1] - c0[1]) + n[2] * (pts[i].v[2] - c0[2]));
            const char keep = e <= lim ? 1 : 0;
            if (keep != use[i]) { use[i] = keep; changed = true; }
        }
        if (!changed)
            break;
    }
    const double nd = n[0] * ray[0] + n[1] * ray[1] + n[2] * ray[2];
    if (std::abs(nd) < 0.2)                       // Strahl fast parallel zur Ebene: Schnitt unsicher
        return fallback();
    const double t = (n[0] * c0[0] + n[1] * c0[1] + n[2] * c0[2]) / nd;
    if (t <= 0)
        return fallback();
    for (int k = 0; k < 3; ++k) {
        out.xyz[k] = t * ray[k];
        out.normal[k] = nd > 0 ? n[k] : -n[k];
    }
    out.range = t;
    out.planeRms = rms;
    out.used = static_cast<int>(std::count(use.begin(), use.end(), 1));
    out.plane = true;
    return true;
}

// ---------------------------------------------------------------------------------------------------------------------
// X-Kreuzungen (ChESS)
namespace {
const int kRing[16][2] = {{0, 5}, {2, 4}, {3, 3}, {4, 2}, {5, 0}, {4, -2}, {3, -3}, {2, -4},
                          {0, -5}, {-2, -4}, {-3, -3}, {-4, -2}, {-5, 0}, {-4, 2}, {-3, 3}, {-2, 4}};

struct JRaw { double x, y, rel; int level; };

void chessLevel(const GrayImage& g, int level, double minRel, double minAbs, bool wrapX, std::vector<JRaw>& out)
{
    const int w = g.w, h = g.h;
    if (w < 16 || h < 16)
        return;
    std::vector<int16_t> R(static_cast<size_t>(w) * static_cast<size_t>(h), 0);
    const unsigned nThreads = std::max(1u, std::min<unsigned>(std::thread::hardware_concurrency(), 8u));
    std::atomic<int> next{5};
    auto worker = [&] {
        for (int y = next++; y < h - 5; y = next++) {
            for (int x = wrapX ? 0 : 5; x < (wrapX ? w : w - 5); ++x) {
                int I[16];
                for (int k = 0; k < 16; ++k) {
                    int xx = x + kRing[k][0];
                    xx = wrapX ? ((xx % w) + w) % w : xx;
                    I[k] = g.px[static_cast<size_t>(y + kRing[k][1]) * static_cast<size_t>(w) + static_cast<size_t>(xx)];
                }
                int sr = 0, dr = 0, sum = 0;
                for (int n = 0; n < 4; ++n)
                    sr += std::abs((I[n] + I[n + 8]) - (I[n + 4] + I[n + 12]));
                for (int n = 0; n < 8; ++n)
                    dr += std::abs(I[n] - I[n + 8]);
                for (int k = 0; k < 16; ++k)
                    sum += I[k];
                const size_t c = static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x);
                const int xl = wrapX ? (x + w - 1) % w : x - 1, xr = wrapX ? (x + 1) % w : x + 1;
                const int centre = (g.px[c] + g.px[c - static_cast<size_t>(x) + static_cast<size_t>(xl)] + g.px[c - static_cast<size_t>(x) + static_cast<size_t>(xr)]
                                    + g.px[c - static_cast<size_t>(w)] + g.px[c + static_cast<size_t>(w)]);
                const int mr = std::abs(sum * 5 - centre * 16);        // 16 * |Ringmittel - Mittelpunktmittel| mit gemeinsamem Nenner 80
                const double r = sr - dr - mr / 5.0;
                R[c] = static_cast<int16_t>(std::clamp(r, 0.0, 32000.0));
            }
        }
    };
    std::vector<std::thread> pool;
    for (unsigned t = 0; t < nThreads; ++t)
        pool.emplace_back(worker);
    for (auto& th : pool)
        th.join();
    // Lokale Maxima (5x5), Schwellen absolut und relativ
    const int rad = 3;
    for (int y = 5 + rad; y < h - 5 - rad; ++y)
        for (int x = wrapX ? 0 : 5 + rad; x < (wrapX ? w : w - 5 - rad); ++x) {
            const int16_t v = R[static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)];
            if (v < 8.0 * minAbs)
                continue;
            bool isMax = true;
            for (int dy = -rad; dy <= rad && isMax; ++dy)
                for (int dx = -rad; dx <= rad; ++dx) {
                    if (dx == 0 && dy == 0)
                        continue;
                    const int xx = wrapX ? ((x + dx) % w + w) % w : x + dx;
                    const int16_t o = R[static_cast<size_t>(y + dy) * static_cast<size_t>(w) + static_cast<size_t>(xx)];
                    if (o > v || (o == v && (dy < 0 || (dy == 0 && dx < 0)))) { isMax = false; break; }
                }
            if (!isMax)
                continue;
            int sum = 0;
            for (int k = 0; k < 16; ++k) {
                const int xx = wrapX ? ((x + kRing[k][0]) % w + w) % w : x + kRing[k][0];
                sum += g.px[static_cast<size_t>(y + kRing[k][1]) * static_cast<size_t>(w) + static_cast<size_t>(xx)];
            }
            const double rel = v / (sum + 1.0);                         // ~ v / (16 * Ringmittel)
            if (rel < minRel)
                continue;
            const double scale = static_cast<double>(1 << level);
            out.push_back({(x + 0.5) * scale, (y + 0.5) * scale, rel, level});
        }
}
}  // namespace

std::vector<Junction> detectJunctions(const GrayImage& img, int maxJunctions, double minRel, double minAbs, bool wrapX)
{
    std::vector<Junction> result;
    if (img.empty())
        return result;
    std::vector<JRaw> raw;
    GrayImage cur = img;
    for (int level = 0; std::min(cur.w, cur.h) >= 48 && level < 9; ++level) {
        chessLevel(cur, level, minRel, minAbs, wrapX, raw);
        cur = downscaleGray(cur, 2);
    }
    std::sort(raw.begin(), raw.end(), [](const JRaw& a, const JRaw& b) { return a.rel > b.rel; });
    std::vector<JRaw> kept;
    for (const JRaw& c : raw) {
        bool dup = false;
        for (const JRaw& k : kept) {
            const double lim = 4.0 * (1 << std::max(c.level, k.level));
            double dx = std::abs(c.x - k.x);
            if (wrapX)
                dx = std::min(dx, img.w - dx);
            if (dx < lim && std::abs(c.y - k.y) < lim) { dup = true; break; }
        }
        if (dup)
            continue;
        kept.push_back(c);
        if (static_cast<int>(kept.size()) >= maxJunctions)
            break;
    }
    for (const JRaw& k : kept)
        result.push_back({k.x, k.y, k.rel, k.level});
    return result;
}

// ---------------------------------------------------------------------------------------------------------------------
// Vergleich mit der Vorlage unter einer affinen Abbildung

struct AffineMatcher::Impl {
    static constexpr int N = 36;              // N x N Abtastpunkte
    static constexpr double kHalf = 1.12;     // Ausschnitt: +-1.12 Feldkanten um den Mittelpunkt (die 2x2 Felder mit etwas Rand)
    std::vector<float> patch;                 // Vorlage, Mittelwert 0, Norm 1
    std::vector<float> coarse;                // grobe Fassung (jeder dritte Punkt) fuer die Rastersuche
    static constexpr int NC = N / 3;
    double u(int i) const { return -kHalf + (i + 0.5) * (2.0 * kHalf / N); }
};

static double sampleBilinear(const GrayImage& g, double px, double py, bool wrapX)
{
    const double fx = px - 0.5, fy = std::clamp(py - 0.5, 0.0, static_cast<double>(g.h - 1));
    const int x0 = static_cast<int>(std::floor(fx)), y0 = std::min(static_cast<int>(std::floor(fy)), g.h - 1);
    const double tx = fx - x0, ty = fy - y0;
    int xa = x0, xb = x0 + 1;
    if (wrapX) { xa = ((xa % g.w) + g.w) % g.w; xb = ((xb % g.w) + g.w) % g.w; }
    else { xa = std::clamp(xa, 0, g.w - 1); xb = std::clamp(xb, 0, g.w - 1); }
    const int y1 = std::min(y0 + 1, g.h - 1);
    return (1 - ty) * ((1 - tx) * g.at(xa, y0) + tx * g.at(xb, y0)) + ty * ((1 - tx) * g.at(xa, y1) + tx * g.at(xb, y1));
}

QuadCheck checkQuadrants(const GrayImage& img, const AffineMatch& m, bool wrapX)
{
    QuadCheck r;
    if (img.empty())
        return r;
    double mean[4], sd[4];
    const int sgn[4][2] = {{1, 1}, {-1, 1}, {-1, -1}, {1, -1}};      // Felder 0 und 2 bzw. 1 und 3 liegen sich diagonal gegenueber
    for (int q = 0; q < 4; ++q) {
        double sum = 0, sum2 = 0;
        int n = 0;
        for (int i = 0; i < 5; ++i)
            for (int j = 0; j < 5; ++j) {
                const double u = sgn[q][0] * (0.2 + 0.15 * i), v = sgn[q][1] * (0.2 + 0.15 * j);
                const double val = sampleBilinear(img, m.cx + m.a11 * u + m.a12 * v, m.cy + m.a21 * u + m.a22 * v, wrapX);
                sum += val; sum2 += val * val; ++n;
            }
        mean[q] = sum / n;
        sd[q] = std::sqrt(std::max(0.0, sum2 / n - mean[q] * mean[q]));
    }
    const double d1 = 0.5 * (mean[0] + mean[2]), d2 = 0.5 * (mean[1] + mean[3]);
    r.contrast = std::abs(d1 - d2);
    r.michelson = r.contrast / (d1 + d2 + 1.0) * 2.0;
    if (r.contrast < 1e-6)
        return r;
    r.diagonal = 0.5 * (std::abs(mean[0] - mean[2]) + std::abs(mean[1] - mean[3])) / r.contrast;
    r.spread = 0.25 * (sd[0] + sd[1] + sd[2] + sd[3]) / r.contrast;
    // Umfeld: das weisse Papier um das Muster; Mittelwert aus acht Richtungen in zwei Abstaenden, der Median ist robust gegen Klebeband und Ziffern
    {
        std::vector<double> ring;
        for (double rad : {1.3, 1.55})
            for (int k = 0; k < 8; ++k) {
                const double a = k * 0.7853981633974483;
                const double u = rad * std::cos(a), v = rad * std::sin(a);
                ring.push_back(sampleBilinear(img, m.cx + m.a11 * u + m.a12 * v, m.cy + m.a21 * u + m.a22 * v, wrapX));
            }
        std::sort(ring.begin(), ring.end());
        const double med = 0.5 * (ring[ring.size() / 2 - 1] + ring[ring.size() / 2]);
        const double hi = std::max(d1, d2), lo = std::min(d1, d2);
        r.surround = (med - lo) / (hi - lo);
    }
    r.ok = r.contrast >= 20.0 && r.michelson >= 0.5 && r.diagonal <= 0.2 && r.spread <= 0.25 && r.surround >= 0.5;
    return r;
}

AffineMatcher::AffineMatcher(const GrayImage& tmpl, double cx, double cy, double squarePx)
{
    if (tmpl.empty() || squarePx <= 0)
        return;
    m_ = std::make_shared<Impl>();
    const int N = Impl::N;
    m_->patch.resize(static_cast<size_t>(N) * N);
    double mean = 0;
    for (int j = 0; j < N; ++j)
        for (int i = 0; i < N; ++i) {
            const double v = sampleBilinear(tmpl, cx + m_->u(i) * squarePx, cy + m_->u(j) * squarePx, false);
            m_->patch[static_cast<size_t>(j) * N + i] = static_cast<float>(v);
            mean += v;
        }
    mean /= static_cast<double>(N) * N;
    double nrm = 0;
    for (float& v : m_->patch) { v = static_cast<float>(v - mean); nrm += static_cast<double>(v) * v; }
    nrm = std::sqrt(nrm);
    if (nrm < 1e-6) { m_.reset(); return; }
    for (float& v : m_->patch) v = static_cast<float>(v / nrm);
    const int NC = Impl::NC;
    m_->coarse.resize(static_cast<size_t>(NC) * NC);
    double cm = 0;
    for (int j = 0; j < NC; ++j)
        for (int i = 0; i < NC; ++i) { m_->coarse[static_cast<size_t>(j) * NC + i] = m_->patch[static_cast<size_t>(j * 3 + 1) * N + (i * 3 + 1)]; cm += m_->coarse[static_cast<size_t>(j) * NC + i]; }
    cm /= static_cast<double>(NC) * NC;
    double cn = 0;
    for (float& v : m_->coarse) { v = static_cast<float>(v - cm); cn += static_cast<double>(v) * v; }
    cn = std::sqrt(std::max(cn, 1e-12));
    for (float& v : m_->coarse) v = static_cast<float>(v / cn);
}

namespace {
struct AffParam { double x, y, sx, sy, k, th; };       // Mittelpunkt, Staucheng je Achse, Neigung der Horizontalen, Drehung (Grad)

void paramToMatrix(const AffParam& p, double& a11, double& a12, double& a21, double& a22)
{
    // A = Rot(th) * [[sx, 0], [k*sx, sy]]
    const double t = p.th * 3.14159265358979323846 / 180.0, c = std::cos(t), s = std::sin(t);
    const double m11 = p.sx, m12 = 0, m21 = p.k * p.sx, m22 = p.sy;
    a11 = c * m11 - s * m21; a12 = c * m12 - s * m22;
    a21 = s * m11 + c * m21; a22 = s * m12 + c * m22;
}
}  // namespace

AffineMatch AffineMatcher::match(const GrayImage& img, double x, double y, double expectedPx, bool wrapX, double maxRollDeg) const
{
    AffineMatch best;
    if (!m_ || img.empty() || expectedPx <= 0)
        return best;
    const int N = Impl::N;
    std::vector<double> z(static_cast<size_t>(N) * N);
    auto eval = [&](const AffParam& p, bool coarse = false) {
        double a11, a12, a21, a22;
        paramToMatrix(p, a11, a12, a21, a22);
        const int n = coarse ? Impl::NC : N, st = coarse ? 3 : 1, off = coarse ? 1 : 0;
        const std::vector<float>& pat = coarse ? m_->coarse : m_->patch;
        double mean = 0;
        for (int j = 0; j < n; ++j) {
            const double v = m_->u(j * st + off);
            for (int i = 0; i < n; ++i) {
                const double u = m_->u(i * st + off);
                const double val = sampleBilinear(img, p.x + a11 * u + a12 * v, p.y + a21 * u + a22 * v, wrapX);
                z[static_cast<size_t>(j) * n + i] = val;
                mean += val;
            }
        }
        const size_t cnt = static_cast<size_t>(n) * n;
        mean /= static_cast<double>(cnt);
        double dot = 0, nrm = 0;
        for (size_t i = 0; i < cnt; ++i) {
            const double d = z[i] - mean;
            dot += d * pat[i];
            nrm += d * d;
        }
        return nrm < 1e-6 ? 0.0 : std::abs(dot / std::sqrt(nrm));          // Betrag: Muster um 90 Grad gedreht erscheint invertiert
    };
    struct Coarse { double sc; AffParam p; };
    std::vector<Coarse> top;                                                // beste Raster-Treffer
    AffParam bp{x, y, expectedPx, expectedPx, 0, 0};
    double bs = -1;
    static const double kSx[] = {0.22, 0.32, 0.45, 0.62, 0.8, 1.0, 1.25, 1.6, 2.0}, kSy[] = {0.6, 0.8, 1.0, 1.3, 1.7}, kK[] = {-0.4, -0.2, 0, 0.2, 0.4};
    std::vector<double> rolls;
    for (double r = -maxRollDeg; r <= maxRollDeg + 1e-9; r += 15.0)
        rolls.push_back(r);
    for (double fx : kSx)
        for (double fy : kSy)
            if (const double geo = std::sqrt(fx * fy); geo < 0.4 || geo > 2.0)
                continue;                       // ein X-Kreuz sieht in jedem Massstab gleich aus: die Groesse muss zur Entfernung passen
            else
            for (double k : kK)
                for (double th : rolls) {
                    const AffParam p{x, y, expectedPx * fx, expectedPx * fy, k, th};
                    top.push_back({eval(p, true), p});
                }
    std::sort(top.begin(), top.end(), [](const Coarse& a, const Coarse& b) { return a.sc > b.sc; });
    if (top.size() > 6)
        top.resize(6);
    for (const Coarse& c : top) {                                           // die besten feiner bewerten
        const double sc = eval(c.p);
        if (sc > bs) { bs = sc; bp = c.p; }
    }
    // Verfeinerung durch Koordinatenabstieg
    double step[6] = {0.12 * expectedPx, 0.12 * expectedPx, 0.12, 0.12, 0.08, 4.0};      // x, y als Pixel, sx, sy relativ, k, th
    step[0] = std::max(0.5, 0.08 * bp.sx); step[1] = std::max(0.5, 0.08 * bp.sy);
    for (int round = 0; round < 7; ++round) {
        bool improved = true;
        int guard = 0;
        while (improved && guard++ < 6) {
            improved = false;
            for (int d = 0; d < 6; ++d)
                for (int sign = -1; sign <= 1; sign += 2) {
                    AffParam p = bp;
                    switch (d) {
                    case 0: p.x += sign * step[0]; break;
                    case 1: p.y += sign * step[1]; break;
                    case 2: p.sx *= 1 + sign * step[2]; break;
                    case 3: p.sy *= 1 + sign * step[3]; break;
                    case 4: p.k += sign * step[4]; break;
                    default: p.th += sign * step[5]; break;
                    }
                    const double geoMean = std::sqrt(p.sx * p.sy);
                    if (p.sx < 0.15 * expectedPx || p.sx > 2.2 * expectedPx || p.sy < 0.25 * expectedPx || p.sy > 2.2 * expectedPx
                        || geoMean < 0.35 * expectedPx || geoMean > 2.2 * expectedPx
                        || std::abs(p.k) > 0.8 || std::abs(p.th) > maxRollDeg + 20.0)
                        continue;                                   // Verformung im plausiblen Rahmen halten
                    const double sc = eval(p);
                    if (sc > bs + 1e-6) { bs = sc; bp = p; improved = true; }
                }
        }
        for (double& s : step) s *= 0.55;
    }
    best.score = bs;
    best.cx = bp.x; best.cy = bp.y;
    paramToMatrix(bp, best.a11, best.a12, best.a21, best.a22);
    return best;
}

std::vector<AffineMatch> matchAffineMany(const AffineMatcher& matcher, const GrayImage& img, const std::vector<AffineCandidate>& cands,
                                         bool wrapX, double maxRollDeg)
{
    std::vector<AffineMatch> out(cands.size());
    const unsigned nThreads = std::max(1u, std::min<unsigned>(std::thread::hardware_concurrency(), 8u));
    std::atomic<size_t> next{0};
    std::vector<std::thread> pool;
    for (unsigned t = 0; t < nThreads; ++t)
        pool.emplace_back([&] {
            for (size_t i = next++; i < cands.size(); i = next++)
                out[i] = matcher.match(img, cands[i].x, cands[i].y, cands[i].expectedPx, wrapX, maxRollDeg);
        });
    for (auto& th : pool)
        th.join();
    return out;
}

std::vector<uint8_t> rotateEquirect(const uint8_t* src, int w, int h, int channels, const double Rwl[9])
{
    std::vector<uint8_t> out(static_cast<size_t>(w) * static_cast<size_t>(h) * static_cast<size_t>(channels), 0);
    if (!src || w < 2 || h < 2 || channels < 1)
        return out;
    const unsigned nThreads = std::max(1u, std::min<unsigned>(std::thread::hardware_concurrency(), 8u));
    std::vector<std::thread> pool;
    std::atomic<int> next{0};
    for (unsigned t = 0; t < nThreads; ++t)
        pool.emplace_back([&] {
            for (int y = next++; y < h; y = next++)
                for (int x = 0; x < w; ++x) {
                    double d[3], l[3], px, py;
                    panoramaDirection(x + 0.5, y + 0.5, w, h, d);
                    for (int i = 0; i < 3; ++i)
                        l[i] = Rwl[i * 3] * d[0] + Rwl[i * 3 + 1] * d[1] + Rwl[i * 3 + 2] * d[2];
                    panoramaPixel(l, w, h, px, py);
                    const double fx = px - 0.5, fy = std::clamp(py - 0.5, 0.0, static_cast<double>(h - 1));
                    const int x0 = static_cast<int>(std::floor(fx)), y0 = std::min(static_cast<int>(std::floor(fy)), h - 1);
                    const double tx = fx - x0, ty = fy - y0;
                    const int xa = ((x0 % w) + w) % w, xb = (xa + 1) % w, y1 = std::min(y0 + 1, h - 1);
                    for (int c = 0; c < channels; ++c) {
                        auto at = [&](int xx, int yy) { return static_cast<double>(src[(static_cast<size_t>(yy) * static_cast<size_t>(w) + static_cast<size_t>(xx)) * static_cast<size_t>(channels) + static_cast<size_t>(c)]); };
                        const double v = (1 - ty) * ((1 - tx) * at(xa, y0) + tx * at(xb, y0)) + ty * ((1 - tx) * at(xa, y1) + tx * at(xb, y1));
                        out[(static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)) * static_cast<size_t>(channels) + static_cast<size_t>(c)] = static_cast<uint8_t>(v + 0.5);
                    }
                }
        });
    for (auto& th : pool)
        th.join();
    return out;
}

GrayImage stretchContrast(const GrayImage& img, double lowPct, double highPct)
{
    if (img.empty())
        return img;
    size_t hist[256] = {};
    for (uint8_t v : img.px)
        ++hist[v];
    const double n = static_cast<double>(img.px.size());
    int lo = 0, hi = 255;
    double acc = 0;
    for (int i = 0; i < 256; ++i) { acc += static_cast<double>(hist[i]); if (acc >= n * lowPct / 100.0) { lo = i; break; } }
    acc = 0;
    for (int i = 0; i < 256; ++i) { acc += static_cast<double>(hist[i]); if (acc >= n * highPct / 100.0) { hi = i; break; } }
    if (hi - lo < 8)
        return img;                                              // praktisch einfarbig: nichts zu spreizen
    GrayImage out = img;
    uint8_t lut[256];
    for (int i = 0; i < 256; ++i)
        lut[i] = static_cast<uint8_t>(std::clamp(std::lround((i - lo) * 255.0 / (hi - lo)), 0L, 255L));
    for (uint8_t& v : out.px)
        v = lut[v];
    return out;
}

GrayImage cropGray(const GrayImage& img, int x0, int y0, int w, int h, bool wrapX)
{
    GrayImage out;
    if (img.empty() || w <= 0 || h <= 0)
        return out;
    out.w = w;
    out.h = h;
    out.px.resize(static_cast<size_t>(w) * static_cast<size_t>(h));
    for (int y = 0; y < h; ++y) {
        const int sy = std::clamp(y0 + y, 0, img.h - 1);
        for (int x = 0; x < w; ++x) {
            int sx = x0 + x;
            sx = wrapX ? ((sx % img.w) + img.w) % img.w : std::clamp(sx, 0, img.w - 1);
            out.px[static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)] = img.at(sx, sy);
        }
    }
    return out;
}

GrayImage downscaleGray(const GrayImage& img, int f)
{
    if (f <= 1 || img.empty())
        return img;
    GrayImage out;
    out.w = std::max(1, img.w / f);
    out.h = std::max(1, img.h / f);
    out.px.resize(static_cast<size_t>(out.w) * static_cast<size_t>(out.h));
    for (int y = 0; y < out.h; ++y)
        for (int x = 0; x < out.w; ++x) {
            int sum = 0, n = 0;
            for (int j = 0; j < f && y * f + j < img.h; ++j)
                for (int i = 0; i < f && x * f + i < img.w; ++i) { sum += img.at(x * f + i, y * f + j); ++n; }
            out.px[static_cast<size_t>(y) * static_cast<size_t>(out.w) + static_cast<size_t>(x)] = static_cast<uint8_t>(sum / std::max(1, n));
        }
    return out;
}

struct TemplateMatcher::Impl {
    int w = 0, h = 0;
    std::vector<double> I;        // Integralbild (w+1) x (h+1)
    double cx = 0, cy = 0, sq = 1;
    double box(double u, double v, double half) const        // Mittel ueber das Viereck um (u, v)
    {
        const int x0 = std::clamp(static_cast<int>(std::floor(u - half)), 0, w - 1);
        const int x1 = std::clamp(static_cast<int>(std::ceil(u + half)), x0 + 1, w);
        const int y0 = std::clamp(static_cast<int>(std::floor(v - half)), 0, h - 1);
        const int y1 = std::clamp(static_cast<int>(std::ceil(v + half)), y0 + 1, h);
        const size_t st = static_cast<size_t>(w) + 1;
        auto at = [&](int x, int y) { return I[static_cast<size_t>(y) * st + static_cast<size_t>(x)]; };
        return (at(x1, y1) - at(x0, y1) - at(x1, y0) + at(x0, y0)) / (static_cast<double>(x1 - x0) * (y1 - y0));
    }
};

TemplateMatcher::TemplateMatcher(const GrayImage& tmpl, double cx, double cy, double squarePx)
{
    if (tmpl.empty() || squarePx <= 0)
        return;
    m_ = std::make_shared<Impl>();
    m_->w = tmpl.w; m_->h = tmpl.h; m_->cx = cx; m_->cy = cy; m_->sq = squarePx;
    const size_t st = static_cast<size_t>(tmpl.w) + 1;
    m_->I.assign(st * (static_cast<size_t>(tmpl.h) + 1), 0.0);
    for (int y = 0; y < tmpl.h; ++y) {
        double run = 0;
        for (int x = 0; x < tmpl.w; ++x) {
            run += tmpl.at(x, y);
            m_->I[static_cast<size_t>(y + 1) * st + static_cast<size_t>(x + 1)] = m_->I[static_cast<size_t>(y) * st + static_cast<size_t>(x + 1)] + run;
        }
    }
}

TemplateMatch TemplateMatcher::match(const GrayImage& img, double x, double y, double sizePx, bool wrapX) const
{
    TemplateMatch best;
    if (!m_ || img.empty() || sizePx <= 0)
        return best;
    auto sample = [&](double px, double py) {                // bilinear, Pixelmitte bei +0.5
        const double fx = px - 0.5, fy = std::clamp(py - 0.5, 0.0, img.h - 1.0);
        const int x0 = static_cast<int>(std::floor(fx)), y0 = std::min(static_cast<int>(std::floor(fy)), img.h - 2 < 0 ? 0 : img.h - 2);
        const double tx = fx - x0, ty = fy - y0;
        auto at = [&](int xx, int yy) {
            xx = wrapX ? ((xx % img.w) + img.w) % img.w : std::clamp(xx, 0, img.w - 1);
            yy = std::clamp(yy, 0, img.h - 1);
            return static_cast<double>(img.at(xx, yy));
        };
        return (1 - ty) * ((1 - tx) * at(x0, y0) + tx * at(x0 + 1, y0)) + ty * ((1 - tx) * at(x0, y0 + 1) + tx * at(x0 + 1, y0 + 1));
    };
    for (double f : {0.75, 0.87, 1.0, 1.15, 1.32}) {
        const double size = sizePx * f;
        const double k = size / m_->sq;                      // Bildpixel je Vorlagenpixel
        const double ext = 1.6 * size;
        const int n = static_cast<int>(std::ceil(ext));
        const double half = std::max(0.5, 0.75 / k);         // Vorlage auf Bildaufloesung mitteln, leicht unscharf wie das Bild
        // Vorlagenwerte einmal je Massstab (unabhaengig von der Verschiebung)
        const int side = 2 * n + 1;
        std::vector<double> tv(static_cast<size_t>(side) * static_cast<size_t>(side));
        for (int j = -n; j <= n; ++j)
            for (int i = -n; i <= n; ++i)
                tv[static_cast<size_t>(j + n) * static_cast<size_t>(side) + static_cast<size_t>(i + n)] =
                    m_->box(m_->cx + i / k, m_->cy + j / k, half);
        double tm = 0;
        for (double v : tv) tm += v;
        tm /= static_cast<double>(tv.size());
        double tn = 0;
        for (double v : tv) tn += (v - tm) * (v - tm);
        if (tn < 1e-9)
            continue;
        for (double sy : {-1.0, -0.5, 0.0, 0.5, 1.0})
            for (double sx : {-1.0, -0.5, 0.0, 0.5, 1.0}) {
                double sum = 0, sumSq = 0, cross = 0;
                std::vector<double> av(tv.size());
                for (int j = -n; j <= n; ++j)
                    for (int i = -n; i <= n; ++i) {
                        const double v = sample(x + sx + i, y + sy + j);
                        const size_t idx = static_cast<size_t>(j + n) * static_cast<size_t>(side) + static_cast<size_t>(i + n);
                        av[idx] = v;
                        sum += v; sumSq += v * v;
                    }
                const double am = sum / static_cast<double>(av.size());
                const double an = sumSq - sum * am;
                if (an < 1e-9)
                    continue;
                for (size_t q = 0; q < av.size(); ++q)
                    cross += (av[q] - am) * (tv[q] - tm);
                const double ncc = cross / std::sqrt(an * tn);
                if (ncc > best.score) {
                    best.score = ncc;
                    best.scale = f;
                }
            }
    }
    return best;
}

}  // namespace pc::core
