#pragma once
#include <pc_core_export.h>
#include <pc/core/ProgressSink.h>
#include <QString>
#include <functional>
#include <map>
#include <memory>
#include <mutex>

namespace pc::core {

// Fuehrt Jobs im Qt-Thread-Pool aus. Ergebnisse uebernimmt der Aufrufer im Hauptthread.
class PC_CORE_EXPORT TaskScheduler {
public:
    using Job = std::function<void(ProgressSink&)>;

    TaskScheduler();
    ~TaskScheduler();
    TaskScheduler(const TaskScheduler&) = delete;
    TaskScheduler& operator=(const TaskScheduler&) = delete;

    QString submit(const QString& name, Job job);   // gibt die Job-ID zurueck
    void cancel(const QString& jobId);
    int  progress(const QString& jobId) const;      // 0..100, -1 wenn unbekannt
    bool isFinished(const QString& jobId) const;

private:
    struct State;
    mutable std::mutex m_mutex;
    std::map<QString, std::shared_ptr<State>> m_jobs;
    int m_counter = 0;
};

}  // namespace pc::core
