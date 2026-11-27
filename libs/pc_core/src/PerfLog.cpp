#include <pc/core/PerfLog.h>

#include <atomic>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <mutex>
#include <thread>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define PSAPI_VERSION 2                  // GetProcessMemoryInfo aus kernel32, keine zusaetzliche Bibliothek
#include <windows.h>
#include <psapi.h>
#endif

namespace pc::core {
namespace {

std::atomic<bool> g_on{false};
std::atomic<double> g_minMs{10.0};
std::atomic<long long> g_actionNo{0};
std::atomic<long long> g_lastGuiEventUs{0};      // steady_clock in us seit Start, Ende des letzten GUI-Schritts
std::mutex g_mutex;
std::string g_path;
std::string g_action;
std::chrono::steady_clock::time_point g_actionT0 = std::chrono::steady_clock::now();
const std::chrono::steady_clock::time_point g_t0 = std::chrono::steady_clock::now();
std::thread::id g_guiThread;
std::ofstream g_file;

std::string clock_text()
{
    using namespace std::chrono;
    const auto now = system_clock::now();
    const std::time_t t = system_clock::to_time_t(now);
    std::tm tm{};
#ifdef _WIN32
    localtime_s(&tm, &t);
#else
    localtime_r(&t, &tm);
#endif
    const int ms = static_cast<int>(duration_cast<milliseconds>(now.time_since_epoch()).count() % 1000);
    char buf[32];
    std::snprintf(buf, sizeof buf, "%02d:%02d:%02d.%03d", tm.tm_hour, tm.tm_min, tm.tm_sec, ms);
    return buf;
}

std::string num(double v, int decimals)
{
    char buf[48];
    std::snprintf(buf, sizeof buf, "%.*f", decimals, v);
    std::string s = buf;
    for (char& c : s)
        if (c == '.')
            c = ',';                         // deutsche Schreibweise
    return s;
}

void writeLine(const std::string& line)         // Mutex muss gehalten werden
{
    if (g_file.is_open()) {
        g_file << line << '\n';
        g_file.flush();
    }
}

std::string prefix()                              // Mutex muss gehalten werden
{
    const double since = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - g_actionT0).count();
    const bool gui = std::this_thread::get_id() == g_guiThread;
    return clock_text() + " [A" + std::to_string(g_actionNo.load()) + " +" + num(since, 0) + " ms] [" + (gui ? "GUI" : "Hintergrund") + "] ";
}

}  // namespace

void PerfLog::configure(bool enabled, double minMs, const std::string& filePath)
{
    std::lock_guard<std::mutex> lock(g_mutex);
    g_guiThread = std::this_thread::get_id();
    g_minMs = minMs < 0 ? 0 : minMs;
    if (filePath != g_path || (enabled && !g_file.is_open() && !filePath.empty())) {
        if (g_file.is_open())
            g_file.close();
        g_path = filePath;
        if (enabled && !g_path.empty()) {
            g_file.open(g_path, std::ios::out | std::ios::trunc);
            if (g_file.is_open())
                g_file << "PointForge Leistungsprotokoll, Beginn " << clock_text() << "; Schwelle " << num(minMs, 0) << " ms\n";
        }
    }
    g_on = enabled;
}

bool PerfLog::enabled() { return g_on.load(std::memory_order_relaxed); }
double PerfLog::minMs() { return g_minMs.load(); }
std::string PerfLog::path() { std::lock_guard<std::mutex> lock(g_mutex); return g_path; }
std::string PerfLog::lastAction() { std::lock_guard<std::mutex> lock(g_mutex); return g_action; }

long long PerfLog::lastEventAgeMs()
{
    const long long now = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - g_t0).count();
    return (now - g_lastGuiEventUs.load()) / 1000;
}

void PerfLog::mark(const std::string& action)
{
    if (!enabled())
        return;
    std::lock_guard<std::mutex> lock(g_mutex);
    ++g_actionNo;
    g_action = action;
    g_actionT0 = std::chrono::steady_clock::now();
    writeLine(std::string("---- ") + clock_text() + " Aktion A" + std::to_string(g_actionNo.load()) + ": " + action + " | RAM " +
              num(processMemoryMB(), 0) + " MB");
}

void PerfLog::note(const std::string& text)
{
    if (!enabled())
        return;
    std::lock_guard<std::mutex> lock(g_mutex);
    writeLine(prefix() + text);
}

void PerfLog::event(const char* name, double ms, const std::string& detail)
{
    if (!enabled())
        return;
    if (std::this_thread::get_id() == g_guiThread)
        g_lastGuiEventUs = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - g_t0).count();
    if (ms < g_minMs.load())
        return;
    std::lock_guard<std::mutex> lock(g_mutex);
    std::string line = prefix() + name + " " + num(ms, 1) + " ms";
    if (!detail.empty())
        line += " (" + detail + ")";
    line += " | RAM " + num(processMemoryMB(), 0) + " MB";
    writeLine(line);
}

void PerfLog::stall(double ms)
{
    if (!enabled())
        return;
    std::lock_guard<std::mutex> lock(g_mutex);
    writeLine(prefix() + "!!! Oberflaeche reagierte " + num(ms, 0) + " ms nicht (letzte Aktion: " + g_action + ")");
}

double PerfLog::processMemoryMB()
{
#ifdef _WIN32
    PROCESS_MEMORY_COUNTERS pmc{};
    if (GetProcessMemoryInfo(GetCurrentProcess(), &pmc, sizeof pmc))
        return static_cast<double>(pmc.WorkingSetSize) / (1024.0 * 1024.0);
    return 0.0;
#else
    std::ifstream f("/proc/self/statm");
    long long pages = 0, resident = 0;
    if (f >> pages >> resident)
        return static_cast<double>(resident) * 4096.0 / (1024.0 * 1024.0);
    return 0.0;
#endif
}

}  // namespace pc::core
