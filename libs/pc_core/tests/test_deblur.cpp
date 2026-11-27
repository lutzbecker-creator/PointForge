// Schaerfung des Kamerabilds mit dem Intensitaetsbild (Qt-frei).
#include <pc/core/Deblur.h>
#include <cmath>
#include <cstdio>
#include <random>

using namespace pc::core;

static int g_fail = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); ++g_fail; } } while (0)

// Zufaellige Rechtecke und Linien mit Rauschen: kantenreiche Szene, scharf
static std::vector<float> scene(int w, int h, unsigned seed)
{
    std::mt19937 r(seed);
    std::vector<float> a(static_cast<size_t>(w) * h, 120.f);
    for (int k = 0; k < 220; ++k) {
        const int x0 = r() % w, y0 = r() % h, ww = 8 + r() % 60, hh = 8 + r() % 40;
        const float v = static_cast<float>(r() % 256);
        for (int y = y0; y < std::min(h, y0 + hh); ++y)
            for (int x = x0; x < std::min(w, x0 + ww); ++x)
                a[static_cast<size_t>(y) * w + x] = v;
    }
    return a;
}

static GrayImage toGray(const std::vector<float>& a, int w, int h)
{
    GrayImage g;
    g.w = w; g.h = h; g.px.resize(a.size());
    for (size_t i = 0; i < a.size(); ++i)
        g.px[i] = static_cast<uint8_t>(std::min(255.f, std::max(0.f, a[i] + 0.5f)));
    return g;
}

static double rms(const std::vector<uint8_t>& rgb, const GrayImage& ref)
{
    double s = 0;
    for (size_t i = 0; i < ref.px.size(); ++i) { const double d = rgb[3 * i] - ref.px[i]; s += d * d; }
    return std::sqrt(s / ref.px.size());
}

int main()
{
    const int w = 2048, h = 1024;
    const std::vector<float> sharp = scene(w, h, 3);
    // Intensitaetsbild: gleiche Kanten, anderer Kontrast (teils umgekehrt), leicht weicher
    std::vector<float> gd(sharp.size());
    for (size_t i = 0; i < gd.size(); ++i)
        gd[i] = 0.6f * (255.f - sharp[i]) * (static_cast<int>(i % 7) < 0 ? 1.f : 0.f) + 0.6f * sharp[i] + 20.f;
    gd = boxBlur(gd, w, h, 2.0, true);
    const GrayImage guide = toGray(gd, w, h);
    const GrayImage ref = toGray(sharp, w, h);

    for (int dir = 0; dir < 2; ++dir) {
        const bool horiz = dir == 0;
        const GrayImage cam = toGray(boxBlur(sharp, w, h, 12.0, horiz), w, h);
        const BlurEstimate e = estimateBlur(cam, guide);
        std::printf("%s: dir %d length %.1f corr %.3f -> %.3f\n", horiz ? "waagerecht" : "senkrecht", e.direction, e.length, e.corrNone, e.corrBest);
        CHECK(e.direction == (horiz ? BlurEstimate::Horizontal : BlurEstimate::Vertical));
        CHECK(e.length > 7.0 && e.length < 14.0);
        std::vector<uint8_t> rgb(cam.px.size() * 3);
        for (size_t i = 0; i < cam.px.size(); ++i) rgb[3 * i] = rgb[3 * i + 1] = rgb[3 * i + 2] = cam.px[i];
        const std::vector<uint8_t> out = deblurRgb(rgb.data(), w, h, e);
        const double before = rms(rgb, ref), after = rms(out, ref);
        std::printf("   Abweichung vom scharfen Bild %.2f -> %.2f\n", before, after);
        CHECK(after < before * 0.92);
        CHECK(deblurRgb(rgb.data(), w, h, e, 12, 0.0) == rgb);           // Staerke 0 laesst das Bild unveraendert
    }
    // scharfes Kamerabild: keine Unschaerfe melden, Bild unveraendert
    {
        const BlurEstimate e = estimateBlur(ref, guide);
        std::printf("scharf: dir %d length %.1f\n", e.direction, e.length);
        CHECK(e.direction == BlurEstimate::None);
        std::vector<uint8_t> rgb(ref.px.size() * 3, 7);
        CHECK(deblurRgb(rgb.data(), w, h, e) == rgb);
    }
    // Scharfes Kamerabild, Intensitaet versetzt und verrauscht (Parallaxe, Hohlstellen): darf nicht als Unschaerfe gelten
    {
        std::vector<float> g2(sharp.size());
        std::mt19937 rn(11);
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
                g2[static_cast<size_t>(y) * w + x] = gd[static_cast<size_t>(y) * w + (x + 5) % w] + static_cast<float>(static_cast<int>(rn() % 41) - 20);
        const BlurEstimate e = estimateBlur(ref, toGray(g2, w, h));
        std::printf("scharf, Intensitaet versetzt: dir %d length %.1f guide %.1f\n", e.direction, e.length, e.guideLength);
        CHECK(e.direction == BlurEstimate::None);
    }
    // Allseitig weich (Gauss): feste Entfaltung macht das Bild dem scharfen aehnlicher, Kantenbreiten sinken
    {
        const GrayImage cam = toGray(gaussBlur(sharp, w, h, 2.5), w, h);
        std::vector<uint8_t> rgb(cam.px.size() * 3);
        for (size_t i = 0; i < cam.px.size(); ++i) rgb[3 * i] = rgb[3 * i + 1] = rgb[3 * i + 2] = cam.px[i];
        BlurEstimate e;
        e.direction = BlurEstimate::Gaussian;
        e.length = 2.5;
        const std::vector<uint8_t> out = deblurRgb(rgb.data(), w, h, e, 10, 0.85);
        const double before = rms(rgb, ref), after = rms(out, ref);
        std::printf("allseitig: Abweichung %.2f -> %.2f\n", before, after);
        CHECK(after < before * 0.9);
        GrayImage og;
        og.w = w; og.h = h; og.px.resize(cam.px.size());
        for (size_t i = 0; i < og.px.size(); ++i) og.px[i] = out[3 * i];
        double wh0, wv0, wh1, wv1;
        size_t n;
        measureEdgeWidths(cam, wh0, wv0, n);
        measureEdgeWidths(og, wh1, wv1, n);
        std::printf("   Kantenbreiten %.1f/%.1f -> %.1f/%.1f\n", wh0, wv0, wh1, wv1);
        CHECK(wh1 < wh0 && wv1 < wv0);
        // Streifen-Erkennung darf ein allseitig weiches Bild nicht als Streifen-Unschaerfe melden
        CHECK(estimateBlur(cam, guide, {}, 60.0, 1.6, false).direction == BlurEstimate::None);
    }
    // Kantenschaerfung: Staerke 0 unveraendert, sonst steilere Kanten
    {
        const GrayImage cam = toGray(gaussBlur(sharp, w, h, 1.5), w, h);
        std::vector<uint8_t> rgb(cam.px.size() * 3);
        for (size_t i = 0; i < cam.px.size(); ++i) rgb[3 * i] = rgb[3 * i + 1] = rgb[3 * i + 2] = cam.px[i];
        CHECK(unsharpRgb(rgb.data(), w, h, 0.0, 1.5) == rgb);
        const std::vector<uint8_t> out = unsharpRgb(rgb.data(), w, h, 1.2, 1.5);
        GrayImage og;
        og.w = w; og.h = h; og.px.resize(cam.px.size());
        for (size_t i = 0; i < og.px.size(); ++i) og.px[i] = out[3 * i];
        double wh0, wv0, wh1, wv1;
        size_t n;
        measureEdgeWidths(cam, wh0, wv0, n);
        measureEdgeWidths(og, wh1, wv1, n);
        std::printf("Kantenschaerfung: Kantenbreiten %.1f/%.1f -> %.1f/%.1f\n", wh0, wv0, wh1, wv1);
        CHECK(wh1 < wh0 && wv1 < wv0);
    }
    // Doppelbild: zwei um d Pixel senkrecht versetzte Aufnahmen ueberlagert
    {
        const int dd[] = {10, 10, 24};
        const double aa[] = {0.35, 0.30, 0.25};
        const int ss[] = {1, -1, 1};
        for (int t = 0; t < 3; ++t) {
            std::vector<float> g(sharp.size());
            for (int y = 0; y < h; ++y) {
                const int py = std::min(h - 1, std::max(0, y - ss[t] * dd[t]));
                for (int x = 0; x < w; ++x)
                    g[static_cast<size_t>(y) * w + x] = static_cast<float>((1 - aa[t]) * sharp[static_cast<size_t>(y) * w + x] + aa[t] * sharp[static_cast<size_t>(py) * w + x]);
            }
            const GrayImage cam = toGray(g, w, h);
            const GhostEstimate e = estimateGhost(cam);
            std::printf("Doppelbild d=%d a=%.2f s=%d -> found %d off %.0f w %.2f sign %d score %.3f\n", dd[t], aa[t], ss[t], e.found, e.offset, e.weight, e.sign, e.score);
            CHECK(e.found && static_cast<int>(e.offset) == dd[t] && e.sign == ss[t] && std::abs(e.weight - aa[t]) < 0.07);
            std::vector<uint8_t> rgb(cam.px.size() * 3);
            for (size_t i = 0; i < cam.px.size(); ++i) rgb[3 * i] = rgb[3 * i + 1] = rgb[3 * i + 2] = cam.px[i];
            const std::vector<uint8_t> out = deghostRgb(rgb.data(), w, h, dd[t], e.weight, e.sign);
            CHECK(rms(out, ref) < 0.6 * rms(rgb, ref));
            CHECK(deghostRgb(rgb.data(), w, h, dd[t], e.weight, e.sign, 0.0) == rgb);
        }
        CHECK(!estimateGhost(ref).found);                                      // scharfes Bild: kein Doppelbild
    }
    // Umlauf: waagerechte Mittelung ueber die Naht
    {
        std::vector<float> a(64 * 4, 0.f);
        for (int y = 0; y < 4; ++y) a[static_cast<size_t>(y) * 64 + 0] = 64.f;
        const auto b = boxBlur(a, 64, 4, 4.0, true);
        CHECK(std::abs(b[63] - 16.f) < 0.5f && std::abs(b[1] - 16.f) < 0.5f);        // Wert verteilt sich ueber die Naht
    }
    if (g_fail == 0)
        std::printf("test_deblur OK\n");
    return g_fail;
}
