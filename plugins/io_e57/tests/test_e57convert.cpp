// Mit -DPF_LOCAL_TEST auch ohne Qt als einfaches Programm baubar.
#include "E57Convert.h"
#include <cmath>
#include <iostream>

#ifdef PF_LOCAL_TEST
static int g_fails = 0;
#define CHECK(c) do { if (!(c)) { std::cout << "FAIL " << __FILE__ << ":" << __LINE__ << "  " #c "\n"; ++g_fails; } } while (0)
#else
#include <QtTest>
#define CHECK(c) QVERIFY(c)
#endif

using namespace pc::ioe57;

constexpr double kPi = 3.14159265358979323846;   // kPi gibt es unter MSVC nicht ohne Zusatzmakro

namespace {

bool near(double a, double b, double eps = 1e-9) { return std::fabs(a - b) < eps; }

// Matrix (spaltenweise) auf einen Punkt anwenden
void apply(const std::array<double, 16>& m, double x, double y, double z, double out[3])
{
    out[0] = m[0] * x + m[4] * y + m[8] * z + m[12];
    out[1] = m[1] * x + m[5] * y + m[9] * z + m[13];
    out[2] = m[2] * x + m[6] * y + m[10] * z + m[14];
}

void identityPose()
{
    const auto m = poseToMatrix(1, 0, 0, 0, 0, 0, 0);
    CHECK(near(m[0], 1) && near(m[5], 1) && near(m[10], 1) && near(m[15], 1) && near(m[12], 0));
    CHECK(isIdentityPose(1, 0, 0, 0, 0, 0, 0));
    CHECK(!isIdentityPose(1, 0, 0, 0, 1, 0, 0));
    CHECK(!isIdentityPose(0.7071067811865476, 0, 0, 0.7071067811865476, 0, 0, 0));
    CHECK(isIdentityPose(0, 0, 0, 0, 0, 0, 0));           // Nullquaternion gilt als Einheit
}

void rotationAboutZ()
{
    // 90 Grad um Z: (1,0,0) -> (0,1,0), danach Verschiebung (10,20,30)
    const double s = std::sqrt(0.5);
    const auto m = poseToMatrix(s, 0, 0, s, 10, 20, 30);
    double p[3];
    apply(m, 1, 0, 0, p);
    CHECK(near(p[0], 10) && near(p[1], 21) && near(p[2], 30));
    apply(m, 0, 1, 0, p);
    CHECK(near(p[0], 9) && near(p[1], 20) && near(p[2], 30));
    CHECK(near(m[15], 1) && near(m[3], 0) && near(m[7], 0) && near(m[11], 0));
}

void rotationAboutX()
{
    // 90 Grad um X: (0,1,0) -> (0,0,1)
    const double s = std::sqrt(0.5);
    const auto m = poseToMatrix(s, s, 0, 0, 0, 0, 0);
    double p[3];
    apply(m, 0, 1, 0, p);
    CHECK(near(p[0], 0) && near(p[1], 0) && near(p[2], 1));
}

void unnormalizedQuaternionIsNormalized()
{
    const auto m = poseToMatrix(2, 0, 0, 0, 0, 0, 0);       // gleich Einheit
    CHECK(near(m[0], 1) && near(m[5], 1) && near(m[10], 1));
}

void spherical()
{
    double x, y, z;
    sphericalToCartesian(2.0, 0.0, 0.0, x, y, z);
    CHECK(near(x, 2) && near(y, 0) && near(z, 0));
    sphericalToCartesian(2.0, kPi / 2, 0.0, x, y, z);
    CHECK(near(x, 0, 1e-12) && near(y, 2) && near(z, 0));
    sphericalToCartesian(3.0, 0.0, kPi / 2, x, y, z);
    CHECK(near(x, 0, 1e-12) && near(y, 0) && near(z, 3));
}

void colors()
{
    CHECK(scaleColor(255, 255) == 255 && scaleColor(0, 255) == 0);
    CHECK(scaleColor(65535, 65535) == 255 && scaleColor(32768, 65535) == 128);
    CHECK(scaleColor(100, 0) == 100);                       // Grenze unbekannt: 8 Bit angenommen
    CHECK(scaleColor(1000, 255) == 255);                    // wird begrenzt
}

void intensity()
{
    CHECK(near(normalizeIntensity(50, 0, 100), 0.5, 1e-6));
    CHECK(near(normalizeIntensity(-5, 0, 100), 0.0));
    CHECK(near(normalizeIntensity(150, 0, 100), 1.0));
    CHECK(near(normalizeIntensity(42, 0, 0), 42.0, 1e-6));  // keine Grenzen: unveraendert
}

}  // namespace

#ifdef PF_LOCAL_TEST
int main()
{
    identityPose(); rotationAboutZ(); rotationAboutX(); unnormalizedQuaternionIsNormalized();
    spherical(); colors(); intensity();
    std::cout << (g_fails ? "FEHLER\n" : "alle Tests bestanden\n");
    return g_fails ? 1 : 0;
}
#else
class TestE57Convert : public QObject {
    Q_OBJECT
private slots:
    void identity() { identityPose(); }
    void rotationZ() { rotationAboutZ(); }
    void rotationX() { rotationAboutX(); }
    void normalizes() { unnormalizedQuaternionIsNormalized(); }
    void sphericalCoordinates() { spherical(); }
    void colorScaling() { colors(); }
    void intensityNormalization() { intensity(); }
};
QTEST_APPLESS_MAIN(TestE57Convert)
#include "test_e57convert.moc"
#endif
