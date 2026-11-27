#include <pc/core/PerfLog.h>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <sstream>
#include <thread>

using namespace pc::core;

static int fails = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FEHLER Zeile %d: %s\n", __LINE__, #c); ++fails; } } while (0)

static std::string readAll(const std::string& p)
{
    std::ifstream f(p);
    std::stringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

int main()
{
    const std::string path = "perflog_test.txt";
    PerfLog::configure(true, 10.0, path);
    PerfLog::mark("Test: Haken");
    {
        PerfScope s("langsam", "3 Scans");
        std::this_thread::sleep_for(std::chrono::milliseconds(30));
    }
    {
        PerfScope s("schnell");                       // unter der Schwelle: nicht protokolliert
    }
    std::thread([] { PerfScope s("im Hintergrund"); std::this_thread::sleep_for(std::chrono::milliseconds(15)); }).join();
    PerfLog::stall(250);
    PerfLog::note("freie Zeile");
    const std::string t = readAll(path);
    CHECK(t.find("Aktion A1: Test: Haken") != std::string::npos);
    CHECK(t.find("langsam 3") != std::string::npos);                  // 30,x ms mit Komma
    CHECK(t.find("(3 Scans)") != std::string::npos);
    CHECK(t.find("schnell") == std::string::npos);
    CHECK(t.find("[Hintergrund] im Hintergrund") != std::string::npos);
    CHECK(t.find("[GUI] langsam") != std::string::npos);
    CHECK(t.find("reagierte 250 ms nicht") != std::string::npos);
    CHECK(t.find("freie Zeile") != std::string::npos);
    CHECK(PerfLog::lastAction() == "Test: Haken");
    // Aus: nichts mehr schreiben
    PerfLog::configure(false, 10.0, path);
    { PerfScope s("aus"); std::this_thread::sleep_for(std::chrono::milliseconds(20)); }
    CHECK(readAll(path).find("aus ") == std::string::npos);
    CHECK(!PerfLog::enabled());
    std::remove(path.c_str());
    std::printf(fails ? "perflog: %d Fehler\n" : "perflog: alles bestanden\n", fails);
    return fails ? 1 : 0;
}
