#include <QtTest>
#include <QTemporaryDir>
#include <cmath>
#include <fstream>
#include <string>
#include "TextImport.h"

using namespace pc::iotext;

class TestParsers : public QObject {
    Q_OBJECT
    QTemporaryDir m_dir;

    std::filesystem::path write(const char* name, const std::string& content)
    {
        const std::filesystem::path p((m_dir.path() + "/" + name).toStdWString());
        std::ofstream(p, std::ios::binary) << content;
        return p;
    }

private slots:
    void initTestCase() { QVERIFY(m_dir.isValid()); }

    void asciiThreeColumns()
    {
        ImportOptions o;
        o.stationIdx = 2;
        const auto r = importFile(write("a.xyz", "1 2 3\n4 5 6\n7 8 9\n"), o);
        QVERIFY(r.ok());
        QCOMPARE(r.pointCount, int64_t(3));
        QVERIFY(!r.hasRgb && !r.hasIntensity);
        QCOMPARE(r.chunks[0]->stationIdx[1], uint32_t(2));
        QCOMPARE(r.chunks[0]->bounds.max[2], 9.0);
    }

    void ptsWithCountLineAndIntensityRgb()
    {
        const auto r = importFile(write("b.pts", "2\n1 2 3 -500 255 0 0\n4 5 6 1000 0 255 0\n"), {});
        QVERIFY(r.ok());
        QVERIFY(r.hasRgb && r.hasIntensity);
        QCOMPARE(int(r.chunks[0]->rgb[0]), 255);
        QCOMPARE(r.chunks[0]->intensity[0], -500.f);
    }

    void normalsAreNotTreatedAsColor()
    {
        const auto r = importFile(write("c.xyz", "0 0 0 0 0 1\n1 1 1 0.5 -0.5 0.7\n"), {});
        QVERIFY(r.ok());
        QVERIFY(!r.hasRgb);
    }

    void csvHeaderNamesDecideColumns()
    {
        const auto r = importFile(write("d.csv", "X,Y,Z,Intensity,R,G,B\n1,2,3,0.5,255,128,0\n"), {});
        QVERIFY(r.ok());
        QVERIFY(r.hasRgb && r.hasIntensity);
        QCOMPARE(int(r.chunks[0]->rgb[1]), 128);
    }

    void semicolonCsvWithDecimalComma()
    {
        const auto r = importFile(write("e.csv", "1,5;2,5;3,5\n"), {});
        QVERIFY(r.ok());
        QVERIFY(std::fabs(r.chunks[0]->origin[0] - 1.5) < 1e-9);
    }

    void badLinesAreCounted()
    {
        const auto r = importFile(write("f.xyz", "1 2 3\nabc def\n4 5\n7 8 9\n"), {});
        QVERIFY(r.ok());
        QCOMPARE(r.pointCount, int64_t(2));
        QCOMPARE(r.skippedLines, int64_t(2));
    }

    void largeCoordinatesKeepMillimetrePrecision()
    {
        const auto r = importFile(write("g.xyz", "5400000.123 500000.456 100\n5400001.123 500001.456 101\n"), {});
        QVERIFY(r.ok());
        const auto& c = *r.chunks[0];
        QVERIFY(std::fabs(c.origin[0] + double(c.xyz[3]) - 5400001.123) < 1e-4);
    }

    void splitsIntoChunks()
    {
        std::string s;
        for (int i = 0; i < 5000; ++i) s += std::to_string(i) + " 0 0\n";
        ImportOptions o;
        o.chunkPoints = 1000;
        const auto r = importFile(write("h.xyz", s), o);
        QVERIFY(r.ok());
        QCOMPARE(r.chunks.size(), size_t(5));
    }

    void emptyFileIsAnError()
    {
        QVERIFY(!importFile(write("i.xyz", ""), {}).ok());
        QVERIFY(!importFile(write("j.xyz", "nur text\n"), {}).ok());
    }

    void plyAscii()
    {
        const auto r = importFile(write("a.ply",
            "ply\nformat ascii 1.0\nelement vertex 2\nproperty float x\nproperty float y\nproperty float z\n"
            "property uchar red\nproperty uchar green\nproperty uchar blue\nend_header\n"
            "0 0 0 255 0 0\n1 0 0 0 255 0\n"), {});
        QVERIFY(r.ok());
        QCOMPARE(r.format, std::string("PLY"));
        QCOMPARE(int(r.chunks[0]->rgb[4]), 255);
    }

    void plyBinaryLittleEndian()
    {
        std::string s = "ply\nformat binary_little_endian 1.0\nelement vertex 2\n"
                        "property float x\nproperty float y\nproperty float z\nend_header\n";
        const float v[6] = {1, 2, 3, 4, 5, 6};
        s.append(reinterpret_cast<const char*>(v), sizeof v);
        const auto r = importFile(write("b.ply", s), {});
        QVERIFY(r.ok());
        QCOMPARE(r.pointCount, int64_t(2));
    }

    void plyWithoutXyzIsAnError()
    {
        QVERIFY(!importFile(write("c.ply", "ply\nformat ascii 1.0\nelement vertex 1\nproperty float a\nend_header\n1\n"), {}).ok());
    }
};

QTEST_APPLESS_MAIN(TestParsers)
#include "test_parsers.moc"
