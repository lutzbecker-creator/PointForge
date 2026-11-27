#pragma once
#include <pc_core_export.h>
#include <chrono>
#include <string>

namespace pc::core {

// Leistungsprotokoll: Zeitmessung der Arbeitsschritte, um bei grossen Projekten zu sehen, wo die Zeit bleibt.
// Qt-frei und thread-sicher. Aus: Ein PerfScope kostet dann nur eine atomare Abfrage.
// Zeilenformat:  hh:mm:ss.zzz [A<Nr> +<ms seit Aktionsbeginn>] [GUI|Hintergrund] <Name> <ms> ms (<Einzelheiten>) | RAM <MB> MB
// Eine Aktion beginnt mit mark() (z. B. Klick auf einen Haken, Wechsel eines Ausschnitts); alle Schritte danach tragen ihre Nummer.
class PC_CORE_EXPORT PerfLog {
public:
    // Muss einmal im GUI-Thread aufgerufen werden (merkt sich den GUI-Thread). file leer = keine Datei.
    // Ruft man es erneut mit anderem Pfad auf, wird die Datei neu angelegt (leer).
    static void configure(bool enabled, double minMs, const std::string& filePath);
    static bool enabled();
    static double minMs();
    static std::string path();

    static void mark(const std::string& action);                    // neue Aktion; schreibt eine Kopfzeile
    static void note(const std::string& text);                      // freie Zeile (immer, wenn aktiv)
    static void event(const char* name, double ms, const std::string& detail);   // abgeschlossener Schritt (Schwelle beachtet)
    static void stall(double ms);                                   // Oberflaeche hat ms nicht reagiert (vom Waechter)

    static double processMemoryMB();                                // Arbeitsspeicher des Prozesses; 0 = unbekannt
    static std::string lastAction();                                // Name der letzten Aktion
    static long long lastEventAgeMs();                              // ms seit dem letzten abgeschlossenen Schritt im GUI-Thread
};

// Misst bis zum Zerstoeren. Beispiel:  pc::core::PerfScope perf("Szene aufbauen", "3 Scans");
class PerfScope {
public:
    explicit PerfScope(const char* name, std::string detail = {})
        : m_name(name), m_detail(std::move(detail)), m_on(PerfLog::enabled())
    {
        if (m_on)
            m_t0 = std::chrono::steady_clock::now();
    }
    PerfScope(const PerfScope&) = delete;
    PerfScope& operator=(const PerfScope&) = delete;
    void detail(const std::string& d) { m_detail = d; }
    void add(const std::string& d) { m_detail += (m_detail.empty() ? "" : ", ") + d; }
    ~PerfScope()
    {
        if (!m_on)
            return;
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - m_t0).count();
        PerfLog::event(m_name, ms, m_detail);
    }

private:
    const char* m_name;
    std::string m_detail;
    bool m_on;
    std::chrono::steady_clock::time_point m_t0;
};

}  // namespace pc::core
