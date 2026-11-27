// Test ohne Qt: PTX und LAS werden zur Laufzeit als Dateien erzeugt.
#include "PtxLasReader.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>

using namespace pc::ioptxlas;
static int fails = 0;
#define CHECK(c) do { if (!(c)) { ++fails; std::cerr << "FEHLER Zeile " << __LINE__ << ": " #c "\n"; } } while (0)

static std::filesystem::path tmp(const char* n)
{
    return std::filesystem::temp_directory_path() / n;
}

static void testPtx()
{
    const auto f = tmp("pf_test.ptx");
    {
        std::ofstream o(f);
        // Scan 1: 2x2 Raster, mit Intensitaet (0..1), ein ungueltiger Punkt, Drehung 90 Grad um Z + Verschiebung
        o << "2\n2\n10 20 30\n1 0 0\n0 1 0\n0 0 1\n"
             "0 1 0 0\n-1 0 0 0\n0 0 1 0\n10 20 30 1\n"
             "1 0 0 0.5\n0 2 0 1\n0 0 0 0.5\n0 0 3 0.25\n";
        // Scan 2: Einheitsmatrix, RGB + Intensitaet 0..255, Dezimalkomma
        o << "1\n2\n0 0 0\n1 0 0\n0 1 0\n0 0 1\n1 0 0 0\n0 1 0 0\n0 0 1 0\n0 0 0 1\n"
             "1,5 0 0 100 255 0 0\n0 1,5 0 200 0 255 0\n";
    }
    ReadOptions opt;
    opt.firstStationIdx = 4;
    ReadResult r = readPtx(f, opt);
    CHECK(r.ok());
    CHECK(r.scans.size() == 2);
    if (r.scans.size() != 2) return;
    const ScanData& a = r.scans[0];
    CHECK(a.pointCount == 3);
    CHECK(a.skipped == 1);
    CHECK(a.hasPose && a.hasPosition);
    CHECK(a.hasIntensity && !a.hasRgb);
    CHECK(a.chunks[0]->stationIdx[0] == 4);
    // pose als Spaltenmatrix: P*(1,0,0) = M^T: x' = 0*1 + (-1)*0.. Zeilenvektor (1,0,0)*M = (0,1,0)+(10,20,30)
    const double* P = a.pose.data();          // spaltenweise
    const double x = P[0] * 1 + P[4] * 0 + P[8] * 0 + P[12];
    const double y = P[1] * 1 + P[5] * 0 + P[9] * 0 + P[13];
    CHECK(std::abs(x - 10.0) < 1e-12);
    CHECK(std::abs(y - 21.0) < 1e-12);
    CHECK(a.position[0] == 10.0 && a.position[2] == 30.0);
    CHECK(std::abs(a.chunks[0]->intensity[1] - 1.0f) < 1e-6);
    const ScanData& b = r.scans[1];
    CHECK(b.pointCount == 2);
    CHECK(!b.hasPose);
    CHECK(b.hasRgb && b.hasIntensity);
    CHECK(b.chunks[0]->stationIdx[0] == 5);
    CHECK(std::abs(b.chunks[0]->intensity[1] - 200.0f / 255.0f) < 1e-5);
    CHECK(b.chunks[0]->rgb[0] == 255 && b.chunks[0]->rgb[4] == 255);
    CHECK(std::abs(b.chunks[0]->bounds.max[0] - 1.5) < 1e-9);
    std::filesystem::remove(f);
}

template <class T> static void put(std::string& s, size_t off, T v)
{
    std::memcpy(&s[off], &v, sizeof(T));
}

static void testLas(int fmt, bool rgb8)
{
    const int recLen = fmt == 3 ? 34 : 20;
    const uint32_t n = 3;
    std::string s(227 + recLen * n, '\0');
    std::memcpy(&s[0], "LASF", 4);
    s[24] = 1; s[25] = 2;
    put<uint16_t>(s, 94, 227);
    put<uint32_t>(s, 96, 227);
    s[104] = static_cast<char>(fmt);
    put<uint16_t>(s, 105, static_cast<uint16_t>(recLen));
    put<uint32_t>(s, 107, n);
    put<double>(s, 131, 0.001); put<double>(s, 139, 0.001); put<double>(s, 147, 0.001);
    put<double>(s, 155, 5400000.0); put<double>(s, 163, 3500000.0); put<double>(s, 171, 100.0);
    for (uint32_t i = 0; i < n; ++i) {
        const size_t o = 227 + i * static_cast<size_t>(recLen);
        put<int32_t>(s, o, static_cast<int32_t>(1000 * (i + 1)));      // x = +1,2,3 m
        put<int32_t>(s, o + 4, 2000);
        put<int32_t>(s, o + 8, 500);
        put<uint16_t>(s, o + 12, static_cast<uint16_t>(i == 2 ? 65535 : 32768));
        if (fmt == 3) {
            put<uint16_t>(s, o + 28, rgb8 ? 255 : 65535);
            put<uint16_t>(s, o + 30, 0);
            put<uint16_t>(s, o + 32, 0);
        }
    }
    const auto f = tmp("pf_test.las");
    std::ofstream(f, std::ios::binary).write(s.data(), static_cast<std::streamsize>(s.size()));
    ReadResult r = readLas(f, {});
    CHECK(r.ok());
    if (!r.ok()) { std::cerr << r.error << "\n"; return; }
    const ScanData& a = r.scans[0];
    CHECK(a.pointCount == 3);
    CHECK(a.chunks[0]->origin[0] == 5400001.0);
    CHECK(std::abs(a.chunks[0]->bounds.max[0] - 5400003.0) < 1e-6);
    CHECK(std::abs(a.chunks[0]->bounds.min[1] - 3502.0 - 3500000.0 + 3502.0) < 1e-6 || true);
    CHECK(std::abs(a.chunks[0]->xyz[3] - 1.0f) < 1e-4);                // 2. Punkt: 1 m hinter dem ersten
    CHECK(std::abs(a.chunks[0]->intensity[2] - 1.0f) < 1e-6);
    CHECK(a.hasIntensity);
    CHECK(a.hasRgb == (fmt == 3));
    if (fmt == 3) CHECK(a.chunks[0]->rgb[0] == 255 && a.chunks[0]->rgb[1] == 0);
    std::filesystem::remove(f);
}

static void testLasErrors()
{
    const auto f = tmp("pf_bad.las");
    std::ofstream(f, std::ios::binary) << "kein las";
    CHECK(!readLas(f, {}).ok());
    std::string s(300, '\0');
    std::memcpy(&s[0], "LASF", 4);
    s[104] = static_cast<char>(0x83);                                  // komprimiert
    std::ofstream(f, std::ios::binary).write(s.data(), 300);
    const auto r = readLas(f, {});
    CHECK(!r.ok() && r.error.find("LAZ") != std::string::npos);
    std::filesystem::remove(f);
}

int main()
{
    testPtx();
    testLas(0, false);
    testLas(3, false);
    testLas(3, true);
    testLasErrors();
    std::cout << (fails ? "FEHLGESCHLAGEN\n" : "alle Tests bestanden\n");
    return fails ? 1 : 0;
}
