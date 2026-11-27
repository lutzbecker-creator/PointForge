#include <pc/core/Deblur.h>
#include <algorithm>
#include <cmath>
#include <numeric>
#include <thread>

namespace pc::core {
namespace {

template <class F>
void parallelFor(int n, F&& f)
{
    const int nt = static_cast<int>(std::max(1u, std::min(16u, std::thread::hardware_concurrency())));
    if (nt == 1 || n < 64) {
        for (int i = 0; i < n; ++i)
            f(i);
        return;
    }
    std::vector<std::thread> th;
    for (int t = 0; t < nt; ++t)
        th.emplace_back([&, t] {
            for (int i = t; i < n; i += nt)
                f(i);
        });
    for (auto& x : th)
        x.join();
}

// Mittelung einer Zeile ueber length Pixel (gebrochene Laenge: die Enden zaehlen anteilig).
void boxRow(const float* in, float* out, int n, double length, bool wrap, std::vector<double>& S, std::vector<float>& pad)
{
    const int P = static_cast<int>(std::ceil(length * 0.5)) + 2;
    pad.resize(static_cast<size_t>(n + 2 * P));
    for (int i = -P; i < n + P; ++i) {
        int j = i;
        if (wrap) {
            j %= n;
            if (j < 0)
                j += n;
        } else
            j = std::clamp(i, 0, n - 1);
        pad[static_cast<size_t>(i + P)] = in[j];
    }
    S.assign(pad.size() + 1, 0.0);
    for (size_t i = 0; i < pad.size(); ++i)
        S[i + 1] = S[i] + pad[i];
    auto C = [&](double t) {                        // Summe der Pixel bis zur Kantenlage t (linear zwischen den Pixeln)
        const double tt = std::clamp(t, 0.0, static_cast<double>(pad.size()));
        const size_t k = std::min(static_cast<size_t>(tt), pad.size() - 1);
        return S[k] + (tt - static_cast<double>(k)) * pad[k];
    };
    const double half = length * 0.5;
    for (int x = 0; x < n; ++x) {
        const double c = x + P + 0.5;
        out[x] = static_cast<float>((C(c + half) - C(c - half)) / length);
    }
}

void transposeF(const std::vector<float>& a, int w, int h, std::vector<float>& b)
{
    b.resize(a.size());
    parallelFor(h, [&](int y) {
        for (int x = 0; x < w; ++x)
            b[static_cast<size_t>(x) * h + y] = a[static_cast<size_t>(y) * w + x];
    });
}

std::vector<float> lumaF(const uint8_t* rgb, int w, int h)
{
    std::vector<float> y(static_cast<size_t>(w) * h);
    for (size_t i = 0; i < y.size(); ++i)
        y[i] = 0.299f * rgb[3 * i] + 0.587f * rgb[3 * i + 1] + 0.114f * rgb[3 * i + 2];
    return y;
}

// Flaechenmittelung um den ganzzahligen Faktor f (Kantenpixel werden mitgemittelt).
std::vector<float> reduce(const std::vector<float>& a, int w, int h, int f, int& ow, int& oh)
{
    ow = w / f;
    oh = h / f;
    std::vector<float> o(static_cast<size_t>(ow) * oh);
    parallelFor(oh, [&](int y) {
        for (int x = 0; x < ow; ++x) {
            double s = 0;
            for (int j = 0; j < f; ++j)
                for (int i = 0; i < f; ++i)
                    s += a[static_cast<size_t>(y * f + j) * w + x * f + i];
            o[static_cast<size_t>(y) * ow + x] = static_cast<float>(s / (f * f));
        }
    });
    return o;
}

double ncc(const std::vector<float>& a, const std::vector<float>& b)
{
    double sa = 0, sb = 0, saa = 0, sbb = 0, sab = 0;
    const size_t n = a.size();
    for (size_t i = 0; i < n; ++i) {
        sa += a[i]; sb += b[i]; saa += double(a[i]) * a[i]; sbb += double(b[i]) * b[i]; sab += double(a[i]) * b[i];
    }
    if (n < 2)
        return 0;
    const double cov = sab - sa * sb / n, va = saa - sa * sa / n, vb = sbb - sb * sb / n;
    return va > 1e-9 && vb > 1e-9 ? cov / std::sqrt(va * vb) : 0;
}

}  // namespace

namespace {
// Mittelung entlang der Zeilen (wrap: waagerechter Umlauf, sonst Randfortsetzung)
std::vector<float> boxRows(const std::vector<float>& src, int w, int h, double length, bool wrap)
{
    std::vector<float> out(src.size());
    parallelFor(h, [&](int y) {
        thread_local std::vector<double> S;
        thread_local std::vector<float> pad;
        boxRow(&src[static_cast<size_t>(y) * w], &out[static_cast<size_t>(y) * w], w, length, wrap, S, pad);
    });
    return out;
}
}  // namespace

std::vector<float> boxBlur(const std::vector<float>& src, int w, int h, double length, bool horizontal)
{
    if (length < 1.0001 || src.size() != static_cast<size_t>(w) * h)
        return src;
    if (horizontal)
        return boxRows(src, w, h, length, true);
    std::vector<float> t, o, out;
    transposeF(src, w, h, t);
    o = boxRows(t, h, w, length, false);
    transposeF(o, h, w, out);
    return out;
}

GrayImage resizeGray(const GrayImage& s, int w, int h)
{
    GrayImage o;
    o.w = w;
    o.h = h;
    o.px.resize(static_cast<size_t>(w) * h);
    if (s.empty() || w <= 0 || h <= 0)
        return o;
    const double fx = static_cast<double>(s.w) / w, fy = static_cast<double>(s.h) / h;
    parallelFor(h, [&](int y) {
        for (int x = 0; x < w; ++x) {
            double v;
            if (fx > 1.5 || fy > 1.5) {                           // verkleinern: Mittel ueber die Quellflaeche
                const int x0 = static_cast<int>(x * fx), x1 = std::max(x0 + 1, std::min(s.w, static_cast<int>((x + 1) * fx)));
                const int y0 = static_cast<int>(y * fy), y1 = std::max(y0 + 1, std::min(s.h, static_cast<int>((y + 1) * fy)));
                double sum = 0;
                for (int j = y0; j < y1; ++j)
                    for (int i = x0; i < x1; ++i)
                        sum += s.at(i, j);
                v = sum / ((x1 - x0) * (y1 - y0));
            } else {
                const double sx = (x + 0.5) * fx - 0.5, sy = (y + 0.5) * fy - 0.5;
                const int x0 = static_cast<int>(std::floor(sx)), y0 = static_cast<int>(std::floor(sy));
                const double ax = sx - x0, ay = sy - y0;
                auto g = [&](int i, int j) { return static_cast<double>(s.at(((i % s.w) + s.w) % s.w, std::clamp(j, 0, s.h - 1))); };
                v = (1 - ay) * ((1 - ax) * g(x0, y0) + ax * g(x0 + 1, y0)) + ay * ((1 - ax) * g(x0, y0 + 1) + ax * g(x0 + 1, y0 + 1));
            }
            o.px[static_cast<size_t>(y) * w + x] = static_cast<uint8_t>(std::clamp(v + 0.5, 0.0, 255.0));
        }
    });
    return o;
}

std::vector<float> gaussBlur(const std::vector<float>& src, int w, int h, double sigma)
{
    if (sigma < 0.3 || src.size() != static_cast<size_t>(w) * h)
        return src;
    const double L = std::sqrt(4.0 * sigma * sigma + 1.0);                  // drei Mittelungen der Laenge L ergeben die Varianz sigma^2
    std::vector<float> a = src;
    for (int i = 0; i < 3; ++i)
        a = boxRows(a, w, h, L, true);                                      // waagerecht mit Umlauf
    std::vector<float> t, out;
    transposeF(a, w, h, t);
    for (int i = 0; i < 3; ++i)
        t = boxRows(t, h, w, L, false);                                     // senkrecht auf der transponierten Fassung
    transposeF(t, h, w, out);
    return out;
}

std::vector<uint8_t> unsharpRgb(const uint8_t* rgb, int w, int h, double amount, double sigma, double coring)
{
    std::vector<uint8_t> out(rgb, rgb + static_cast<size_t>(w) * h * 3);
    if (amount <= 0 || sigma <= 0)
        return out;
    const std::vector<float> Y = lumaF(rgb, w, h);
    const std::vector<float> B = gaussBlur(Y, w, h, sigma);
    parallelFor(h, [&](int y) {
        for (int x = 0; x < w; ++x) {
            const size_t i = static_cast<size_t>(y) * w + x;
            float d = Y[i] - B[i];
            const float a = std::abs(d);
            d = a <= coring ? 0.f : (d > 0 ? a - static_cast<float>(coring) : -(a - static_cast<float>(coring)));       // Rauschen nicht verstaerken
            const float Yn = Y[i] + static_cast<float>(amount) * d;
            const float g = std::clamp((Yn + 1.0f) / (Y[i] + 1.0f), 0.3f, 3.0f);
            for (int c = 0; c < 3; ++c)
                out[3 * i + c] = static_cast<uint8_t>(std::clamp(rgb[3 * i + c] * g + 0.5f, 0.0f, 255.0f));
        }
    });
    return out;
}

void measureEdgeWidths(const GrayImage& img, double& widthH, double& widthV, size_t& count)
{
    widthH = widthV = 0;
    count = 0;
    if (img.w < 64 || img.h < 64)
        return;
    struct Edge { float contrast, width; };
    auto run = [&](bool horizontal) {
        std::vector<Edge> edges;
        const int n = horizontal ? img.w : img.h;
        const int lines = horizontal ? img.h : img.w;
        const int step = std::max(1, lines / 1500);                        // etwa 1500 Zeilen bzw. Spalten genuegen
        std::vector<std::vector<Edge>> per(static_cast<size_t>((lines + step - 1) / step));
        parallelFor(static_cast<int>(per.size()), [&](int li) {
            const int line = li * step;
            auto at = [&](int i) { return static_cast<int>(horizontal ? img.at(((i % n) + n) % n, line) : img.at(line, std::clamp(i, 0, n - 1))); };
            std::vector<Edge>& out = per[static_cast<size_t>(li)];
            for (int i = 4; i < n - 4; ++i) {
                const int g = at(i + 1) - at(i - 1);
                if (std::abs(g) < 16 || std::abs(g) <= std::abs(at(i + 2) - at(i)) || std::abs(g) < std::abs(at(i) - at(i - 2)))
                    continue;                                                  // nur lokale Maxima des Anstiegs
                const int sgn = g > 0 ? 1 : -1;
                int a = i, b = i;                                              // monotoner Auslauf links und rechts (kleine Gegenbewegung durch Rauschen erlaubt)
                while (a > i - 40 && sgn * (at(a) - at(a - 1)) >= -2 && std::abs(at(a) - at(a - 1)) + std::abs(at(a - 1) - at(a - 2)) > 2)
                    --a;
                while (b < i + 40 && sgn * (at(b + 1) - at(b)) >= -2 && std::abs(at(b + 1) - at(b)) + std::abs(at(b + 2) - at(b + 1)) > 2)
                    ++b;
                const int delta = std::abs(at(b) - at(a));
                if (delta < 50)
                    continue;                                                  // nur kontrastreiche Kanten (Papier, Rahmen, Fenster)
                out.push_back({static_cast<float>(delta), static_cast<float>(delta) / (std::abs(g) * 0.5f)});
                i = b;                                                         // eine Kante nur einmal zaehlen
            }
        });
        for (auto& v : per)
            edges.insert(edges.end(), v.begin(), v.end());
        return edges;
    };
    auto median = [](std::vector<Edge>& e, size_t& cnt) {
        cnt = e.size();
        if (e.size() < 200)
            return 0.0;
        std::sort(e.begin(), e.end(), [](const Edge& a, const Edge& b) { return a.contrast > b.contrast; });
        e.resize(std::min<size_t>(e.size(), 20000));                           // die kontrastreichsten Kanten
        std::vector<float> w;
        w.reserve(e.size());
        for (const Edge& x : e)
            w.push_back(x.width);
        std::nth_element(w.begin(), w.begin() + static_cast<long>(w.size() / 2), w.end());
        return static_cast<double>(w[w.size() / 2]);
    };
    std::vector<Edge> eh = run(true), ev = run(false);
    size_t ch = 0, cv = 0;
    widthH = median(eh, ch);
    widthV = median(ev, cv);
    count = std::min(ch, cv);
}

BlurEstimate estimateBlur(const GrayImage& cam, const GrayImage& guide, const std::vector<uint8_t>& valid, double maxLength, double minRatio, bool useGuide)
{
    BlurEstimate est;
    if (cam.empty())
        return est;
    if (!useGuide || cam.w != guide.w || cam.h != guide.h) {            // ohne Intensitaet: nur die Kantenbreiten im Kamerabild
        size_t edges = 0;
        measureEdgeWidths(cam, est.widthH, est.widthV, edges);
        est.samples = edges;
        if (edges >= 200 && est.widthH > 0 && est.widthV > 0) {
            const bool horiz = est.widthH >= est.widthV;
            const double wBlur = horiz ? est.widthH : est.widthV, wSharp = std::max(1.0, horiz ? est.widthV : est.widthH);
            const double L = std::sqrt(std::max(0.0, wBlur * wBlur - wSharp * wSharp));
            if (wBlur >= minRatio * wSharp && L >= 2.5) {
                est.direction = horiz ? BlurEstimate::Horizontal : BlurEstimate::Vertical;
                est.length = L;
            }
        }
        return est;
    }
    // Auf etwa 2000 Pixel Breite verkleinern: genug fuer die Laengenschaetzung, viel schneller.
    const int f = std::max(1, cam.w / 2000);
    auto toF = [](const GrayImage& g) {
        std::vector<float> v(g.px.size());
        for (size_t i = 0; i < v.size(); ++i)
            v[i] = g.px[i];
        return v;
    };
    int w = 0, h = 0;
    std::vector<float> C = reduce(toF(cam), cam.w, cam.h, f, w, h), G = reduce(toF(guide), guide.w, guide.h, f, w, h);
    std::vector<uint8_t> V(static_cast<size_t>(w) * h, 1);
    if (!valid.empty() && valid.size() == guide.px.size())
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                bool ok = true;                                   // gueltig nur, wenn alle Pixel des Blocks Messpunkte haben
                for (int j = 0; j < f && ok; j += std::max(1, f - 1))
                    for (int i = 0; i < f && ok; i += std::max(1, f - 1))
                        ok = valid[static_cast<size_t>(y * f + j) * cam.w + x * f + i] != 0;
                V[static_cast<size_t>(y) * w + x] = ok ? 1 : 0;
            }
    // Mittelwert-Helligkeit angleichen ist nicht noetig: verglichen werden nur Kantenverlaeufe (Differenzen).
    auto gradX = [&](const std::vector<float>& a, int x, int y) {
        const size_t r = static_cast<size_t>(y) * w;
        return a[r + (x + 1) % w] - a[r + (x - 1 + w) % w];
    };
    auto gradY = [&](const std::vector<float>& a, int x, int y) {
        return a[static_cast<size_t>(std::min(y + 1, h - 1)) * w + x] - a[static_cast<size_t>(std::max(y - 1, 0)) * w + x];
    };
    // 1. Versatz bei unveraenderter Intensitaet: Betrag des Verlaufs, Suche +-6 Pixel
    {
        std::vector<float> mc(C.size(), 0), mg(G.size(), 0);
        for (int y = 1; y < h - 1; ++y)
            for (int x = 0; x < w; ++x) {
                mc[static_cast<size_t>(y) * w + x] = std::hypot(gradX(C, x, y), gradY(C, x, y));
                mg[static_cast<size_t>(y) * w + x] = std::hypot(gradX(G, x, y), gradY(G, x, y));
            }
        double best = -2;
        for (int dy = -6; dy <= 6; ++dy)
            for (int dx = -6; dx <= 6; ++dx) {
                std::vector<float> a, b;
                for (int y = 8; y < h - 8; y += 2)
                    for (int x = 0; x < w; x += 2) {
                        const int xs = ((x + dx) % w + w) % w, ys = y + dy;
                        if (!V[static_cast<size_t>(ys) * w + xs])
                            continue;
                        a.push_back(mc[static_cast<size_t>(y) * w + x]);
                        b.push_back(mg[static_cast<size_t>(ys) * w + xs]);
                    }
                const double c = ncc(a, b);
                if (c > best) { best = c; est.shiftX = dx * f; est.shiftY = dy * f; }
            }
    }
    const int sx = est.shiftX / f, sy = est.shiftY / f;
    // Intensitaet um (sx, sy) verschoben (Umlauf waagerecht)
    std::vector<float> Gs(G.size(), 0);
    std::vector<uint8_t> Vs(V.size(), 0);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const int xs = ((x + sx) % w + w) % w, ys = std::clamp(y + sy, 0, h - 1);
            Gs[static_cast<size_t>(y) * w + x] = G[static_cast<size_t>(ys) * w + xs];
            Vs[static_cast<size_t>(y) * w + x] = V[static_cast<size_t>(ys) * w + xs];
        }
    // 2. Laenge je Richtung: Intensitaet weichzeichnen und die Kanten mit dem Kamerabild vergleichen
    struct Result { double corr0 = 0, corrBest = -2, len = 0; size_t n = 0; };
    auto scan = [&](bool horizontal) {
        Result r;
        // Kantenpixel der Intensitaet (staerkste 15 %), nur gueltige Stellen; Rand wegen Verschiebung auslassen
        std::vector<float> mag;
        std::vector<int> idx;
        for (int y = 2; y < h - 2; ++y)
            for (int x = 0; x < w; ++x) {
                const size_t i = static_cast<size_t>(y) * w + x;
                if (!Vs[i])
                    continue;
                idx.push_back(static_cast<int>(i));
                mag.push_back(std::abs(horizontal ? gradX(Gs, x, y) : gradY(Gs, x, y)));
            }
        if (idx.size() < 2000)
            return r;
        std::vector<float> sorted = mag;
        std::nth_element(sorted.begin(), sorted.begin() + static_cast<long>(sorted.size() * 0.95), sorted.end());
        const float thr = sorted[static_cast<size_t>(sorted.size() * 0.95)];
        std::vector<int> pick;
        for (size_t k = 0; k < idx.size(); ++k)
            if (mag[k] >= thr && mag[k] > 10.0f)
                pick.push_back(idx[k]);
        r.n = pick.size();
        if (pick.size() < 2000)
            return r;
        std::vector<float> a(pick.size());
        for (size_t k = 0; k < pick.size(); ++k) {
            const int y = pick[k] / w, x = pick[k] % w;
            a[k] = horizontal ? gradX(C, x, y) : gradY(C, x, y);
        }
        const double Lmax = std::max(1.0, maxLength / f);
        for (double L = 0; L <= Lmax + 1e-9; L += (L < 4 ? 0.5 : 1.0) * 0.5) {
            const std::vector<float> Gb = L < 1.0001 ? Gs : boxBlur(Gs, w, h, L, horizontal);
            std::vector<float> b(pick.size());
            for (size_t k = 0; k < pick.size(); ++k) {
                const int y = pick[k] / w, x = pick[k] % w;
                b[k] = horizontal ? gradX(Gb, x, y) : gradY(Gb, x, y);
            }
            const double c = ncc(a, b);
            if (L == 0)
                r.corr0 = c;
            if (c > r.corrBest) { r.corrBest = c; r.len = L; }
        }
        return r;
    };
    const Result rh = scan(true), rv = scan(false);
    // Richtung nach dem Gewinn waehlen, nicht nach dem absoluten Wert: senkrechte Kanten stimmen von Haus aus besser ueberein
    const bool horizontalWins = (rh.corrBest - rh.corr0) >= (rv.corrBest - rv.corr0);
    const Result& best = horizontalWins ? rh : rv;
    est.samples = best.n;
    est.corrNone = best.corr0;
    est.corrBest = best.corrBest;
    // Gegenprobe aus dem Vergleich mit der Intensitaet. Allein ist sie nicht verlaesslich: schon wenige Pixel Versatz zwischen
    // Kamera- und Intensitaetsbild (Parallaxe, Drehung) oder Rauschen im Intensitaetsbild lassen das Weichzeichnen der
    // Intensitaet wie eine Unschaerfe der Kamera aussehen.
    const double gl = best.len * f * 0.8;
    const bool guideSaysBlur = best.n >= 2000 && (best.corrBest - best.corr0 >= 0.02 || (best.corrBest - best.corr0 >= 0.005 && best.corrBest - best.corr0 >= 0.25 * (1.0 - best.corr0))) && gl >= 1.5;
    est.guideLength = guideSaysBlur ? gl : 0;
    est.corrNone = best.corr0;
    est.corrBest = best.corrBest;
    // Entscheidend ist die Kantenbreite im Kamerabild selbst: Streifen-Unschaerfe macht Kanten in einer Richtung deutlich breiter
    // als in der anderen. Die Breite quer dazu gibt die eigene Schaerfe des Bilds an.
    size_t edges = 0;
    measureEdgeWidths(cam, est.widthH, est.widthV, edges);
    est.samples = edges;
    est.length = 0;
    est.direction = BlurEstimate::None;
    if (edges >= 200 && est.widthH > 0 && est.widthV > 0) {
        const bool horiz = est.widthH >= est.widthV;
        const double wBlur = horiz ? est.widthH : est.widthV, wSharp = std::max(1.0, horiz ? est.widthV : est.widthH);
        const double L = std::sqrt(std::max(0.0, wBlur * wBlur - wSharp * wSharp));
        if (wBlur >= minRatio * wSharp && L >= 2.5 && (guideSaysBlur ? (horizontalWins == horiz) : true)) {
            est.direction = horiz ? BlurEstimate::Horizontal : BlurEstimate::Vertical;
            est.length = L;
            if (est.guideLength > 0 && horizontalWins == horiz && est.guideLength > 0.6 * L && est.guideLength < 1.7 * L)
                est.length = std::sqrt(L * est.guideLength);                     // beide stimmen ueberein: Mittelwert
        }
    }
    return est;
}

std::vector<uint8_t> deblurRgb(const uint8_t* rgb, int w, int h, const BlurEstimate& est, int iterations, double strength)
{
    std::vector<uint8_t> out(rgb, rgb + static_cast<size_t>(w) * h * 3);
    if (est.direction == BlurEstimate::None || est.length < (est.direction == BlurEstimate::Gaussian ? 0.3 : 1.0) || strength <= 0)
        return out;
    const bool horiz = est.direction == BlurEstimate::Horizontal;
    const bool gauss = est.direction == BlurEstimate::Gaussian;
    const std::vector<float> Y = lumaF(rgb, w, h);
    std::vector<float> u = Y;
    // Richardson-Lucy mit symmetrischem Streifenkern (Kern = Kern gespiegelt)
    for (int it = 0; it < iterations; ++it) {
        std::vector<float> est1 = gauss ? gaussBlur(u, w, h, est.length) : boxBlur(u, w, h, est.length, horiz);
        std::vector<float> ratio(Y.size());
        parallelFor(h, [&](int y) {
            for (int x = 0; x < w; ++x) {
                const size_t i = static_cast<size_t>(y) * w + x;
                ratio[i] = (Y[i] + 1.0f) / (est1[i] + 1.0f);              // +1: keine Teilung durch Null in dunklen Bereichen
            }
        });
        std::vector<float> corr = gauss ? gaussBlur(ratio, w, h, est.length) : boxBlur(ratio, w, h, est.length, horiz);
        parallelFor(h, [&](int y) {
            for (int x = 0; x < w; ++x) {
                const size_t i = static_cast<size_t>(y) * w + x;
                u[i] = std::clamp((u[i] + 1.0f) * corr[i] - 1.0f, 0.0f, 300.0f);
            }
        });
    }
    parallelFor(h, [&](int y) {
        for (int x = 0; x < w; ++x) {
            const size_t i = static_cast<size_t>(y) * w + x;
            const float Yn = Y[i] + static_cast<float>(strength) * (u[i] - Y[i]);
            const float g = std::clamp((Yn + 1.0f) / (Y[i] + 1.0f), 0.3f, 3.0f);        // gleiche Verstaerkung fuer alle Farbkanaele
            for (int c = 0; c < 3; ++c)
                out[3 * i + c] = static_cast<uint8_t>(std::clamp(rgb[3 * i + c] * g + 0.5f, 0.0f, 255.0f));
        }
    });
    return out;
}

namespace {

// Spaltenweise Daten (Spalte hintereinander): nc Spalten der Hoehe h, jede dritte ... bis zu etwa maxCols Spalten.
struct ColData {
    int nc = 0, h = 0;
    std::vector<float> v;
};

ColData sampleColumns(const GrayImage& g, int maxCols)
{
    ColData c;
    c.h = g.h;
    const int sx = std::max(1, g.w / maxCols);
    c.nc = (g.w + sx - 1) / sx;
    c.v.resize(static_cast<size_t>(c.nc) * g.h);
    for (int i = 0; i < c.nc; ++i)
        for (int y = 0; y < g.h; ++y)
            c.v[static_cast<size_t>(i) * g.h + y] = g.px[static_cast<size_t>(y) * g.w + std::min(g.w - 1, i * sx)];
    return c;
}

// Schwelle fuer starke Kanten: etwa das 97. Perzentil der senkrechten Helligkeitsaenderungen (mindestens 8 Grauwerte).
float strongEdgeThreshold(const ColData& c)
{
    std::vector<float> a;
    for (int i = 0; i < c.nc; i += std::max(1, c.nc / 128))
        for (int y = 0; y + 1 < c.h; y += 2)
            a.push_back(std::fabs(c.v[static_cast<size_t>(i) * c.h + y + 1] - c.v[static_cast<size_t>(i) * c.h + y]));
    if (a.empty())
        return 8.0f;
    const size_t k = static_cast<size_t>(a.size() * 0.97);
    std::nth_element(a.begin(), a.begin() + static_cast<long>(k), a.end());
    return std::max(8.0f, a[k]);
}

// Autokorrelation der senkrechten Helligkeitsaenderung fuer die Abstaende 0..maxLag (normiert auf Abstand 0), nur an Kanten
// mit mindestens T Grauwerten Anstieg.
std::vector<double> gradAutocorr(const ColData& c, int maxLag, float T)
{
    std::vector<double> r(static_cast<size_t>(maxLag) + 1, 0.0);
    const int nl = maxLag + 1;
    std::vector<std::vector<double>> part(static_cast<size_t>(nl));
    parallelFor(nl, [&](int k) {
        double s = 0;
        for (int i = 0; i < c.nc; ++i) {
            const float* a = &c.v[static_cast<size_t>(i) * c.h];
            for (int y = 0; y + 1 + k < c.h; ++y) {
                const float g0 = a[y + 1] - a[y];
                if (std::fabs(g0) < T)
                    continue;                                          // nur starke Kanten: Rauschen und Textur zaehlen nicht
                const float g1 = a[y + 1 + k] - a[y + k];
                s += static_cast<double>(g0) * g1;
            }
        }
        part[static_cast<size_t>(k)] = {s};
    });
    for (int k = 0; k < nl; ++k)
        r[static_cast<size_t>(k)] = part[static_cast<size_t>(k)][0];
    const double r0 = std::max(1e-9, r[0]);
    for (auto& x : r)
        x /= r0;
    return r;
}

// Summe der Betraege der senkrechten Helligkeitsaenderungen (Gesamtvariation). Ein Doppelbild hat dieselbe wie das Original,
// ein falsch herum herausgerechnetes hat mehr Kanten und damit eine groessere.
double totalVariation(const ColData& c)
{
    double s = 0;
    for (int i = 0; i < c.nc; ++i) {
        const float* a = &c.v[static_cast<size_t>(i) * c.h];
        for (int y = 0; y + 1 < c.h; ++y)
            s += std::fabs(a[y + 1] - a[y]);
    }
    return s;
}

// Spitze bei Abstand k gegenueber der Umgebung (Mittel der Werte bei k-m und k+m).
double prominence(const std::vector<double>& r, int k, int m)
{
    if (k - m < 1 || k + m >= static_cast<int>(r.size()))
        return -1;
    return r[static_cast<size_t>(k)] - 0.5 * (r[static_cast<size_t>(k - m)] + r[static_cast<size_t>(k + m)]);
}

// Inverses des Doppelbilds auf einem Wertefeld (Spalten), sign +1: Kopie bei y-d, -1: bei y+d.
void deghostColumn(const float* in, float* out, int h, int d, double a, int sign)
{
    const double inv = 1.0 / (1.0 - a);
    if (sign >= 0) {
        for (int y = 0; y < h; ++y) {
            const double prev = y >= d ? out[y - d] : in[y];
            out[y] = static_cast<float>(std::clamp((in[y] - a * prev) * inv, -20.0, 320.0));
        }
    } else {
        for (int y = h - 1; y >= 0; --y) {
            const double prev = y + d < h ? out[y + d] : in[y];
            out[y] = static_cast<float>(std::clamp((in[y] - a * prev) * inv, -20.0, 320.0));
        }
    }
}

}  // namespace

GhostEstimate estimateGhost(const GrayImage& cam, double maxOffset, double minScore)
{
    GhostEstimate g;
    if (cam.empty() || cam.h < 200)
        return g;
    const int maxLag = std::clamp(static_cast<int>(maxOffset), 5, std::max(5, cam.h / 8));
    const ColData c = sampleColumns(cam, 1024);
    const float T = strongEdgeThreshold(c);
    const std::vector<double> r = gradAutocorr(c, maxLag + 8, T);
    double best = 0;
    int bk = 0;
    for (int k = 3; k <= maxLag; ++k) {
        const int m = std::max(3, k / 3);
        const double p = prominence(r, k, m);
        if (p > best && r[static_cast<size_t>(k)] >= r[static_cast<size_t>(k - 1)] && r[static_cast<size_t>(k)] >= r[static_cast<size_t>(k + 1)]) {
            best = p;
            bk = k;
        }
    }
    g.score = best;
    if (bk == 0 || best < minScore)
        return g;
    g.offset = bk;
    g.weight = 0.3;
    const int sg = ghostSign(cam, bk, g.weight, &g.weight);                  // Richtung und Anteil aus der Gegenprobe
    g.sign = sg;
    g.found = true;
    return g;
}

int ghostSign(const GrayImage& cam, int offset, double weight, double* bestWeight)
{
    if (cam.empty() || offset < 1)
        return 1;
    const ColData c = sampleColumns(cam, 256);
    const float T = strongEdgeThreshold(c);
    const int m = std::max(3, offset / 3);
    const double tv0 = totalVariation(c);
    // Restspitzen nach dem Herausrechnen bei d und 2d; positiv = zu wenig, negativ = zu viel korrigiert. Die richtige Richtung
    // kann beide gleichzeitig zum Verschwinden bringen, die falsche nicht.
    auto residual = [&](int sign, double a, double& r1) {
        ColData o = c;
        parallelFor(c.nc, [&](int i) {
            deghostColumn(&c.v[static_cast<size_t>(i) * c.h], &o.v[static_cast<size_t>(i) * c.h], c.h, offset, a, sign);
        });
        const std::vector<double> r = gradAutocorr(o, 2 * offset + 2 * m + 2, T);
        r1 = prominence(r, offset, m);
        const double tv = totalVariation(o) / std::max(1e-9, tv0);
        return std::fabs(r1) + std::fabs(prominence(r, 2 * offset, m)) + 0.5 * std::max(0.0, tv - 1.0);
    };
    if (!bestWeight) {                                                       // nur die Richtung bei gegebenem Anteil
        double r1;
        return residual(1, weight, r1) <= residual(-1, weight, r1) ? 1 : -1;
    }
    double bestCost = 1e9, bestA = weight;
    int bestSign = 1;
    for (int s = 0; s < 2; ++s) {
        const int sign = s == 0 ? 1 : -1;
        double pa = 0, pr = 0;
        for (double a = 0.05; a <= 0.451; a += 0.05) {
            double r1;
            const double cost = residual(sign, a, r1);
            double ca = a;
            if (a > 0.06 && pr > 0 && r1 <= 0)
                ca = pa + (a - pa) * pr / (pr - r1);                         // Nullstelle der Spitze bei d
            if (cost < bestCost) { bestCost = cost; bestA = ca; bestSign = sign; }
            pa = a;
            pr = r1;
        }
    }
    *bestWeight = std::clamp(bestA, 0.05, 0.45);
    return bestSign;
}

std::vector<uint8_t> deghostRgb(const uint8_t* rgb, int w, int h, int offset, double weight, int sign, double strength)
{
    std::vector<uint8_t> out(rgb, rgb + static_cast<size_t>(w) * h * 3);
    if (offset < 1 || offset >= h || weight <= 0 || strength <= 0)
        return out;
    weight = std::min(weight, 0.48);
    const std::vector<float> Y = lumaF(rgb, w, h);
    std::vector<float> u(Y.size());
    const double inv = 1.0 / (1.0 - weight);
    constexpr int kBlock = 32;                                               // Spaltenbloecke: Zeilenzugriffe bleiben zusammenhaengend
    const int nb = (w + kBlock - 1) / kBlock;
    parallelFor(nb, [&](int b) {
        const int x0 = b * kBlock, x1 = std::min(w, x0 + kBlock);
        auto step = [&](int y, int py) {
            for (int x = x0; x < x1; ++x) {
                const size_t i = static_cast<size_t>(y) * w + x;
                const double prev = py >= 0 && py < h ? u[static_cast<size_t>(py) * w + x] : Y[i];
                u[i] = static_cast<float>(std::clamp((Y[i] - weight * prev) * inv, -20.0, 320.0));
            }
        };
        if (sign >= 0)
            for (int y = 0; y < h; ++y)
                step(y, y - offset);
        else
            for (int y = h - 1; y >= 0; --y)
                step(y, y + offset);
    });
    parallelFor(h, [&](int y) {
        for (int x = 0; x < w; ++x) {
            const size_t i = static_cast<size_t>(y) * w + x;
            const float Yn = Y[i] + static_cast<float>(strength) * (u[i] - Y[i]);
            const float g = std::clamp((std::max(Yn, 0.0f) + 1.0f) / (Y[i] + 1.0f), 0.3f, 3.0f);
            for (int c = 0; c < 3; ++c)
                out[3 * i + c] = static_cast<uint8_t>(std::clamp(rgb[3 * i + c] * g + 0.5f, 0.0f, 255.0f));
        }
    });
    return out;
}

}  // namespace pc::core
