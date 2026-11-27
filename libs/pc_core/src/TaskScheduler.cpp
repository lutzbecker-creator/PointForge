#include <pc/core/TaskScheduler.h>
#include <QThreadPool>
#include <atomic>

namespace pc::core {

struct TaskScheduler::State : ProgressSink {
    QString name;
    std::atomic<int>  percent{0};
    std::atomic<bool> cancelled{false};
    std::atomic<bool> finished{false};

    void report(int p) override { percent = p; }
    bool isCancelled() const override { return cancelled; }
};

TaskScheduler::TaskScheduler() = default;

TaskScheduler::~TaskScheduler()
{
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        for (auto& [id, state] : m_jobs)
            state->cancelled = true;
    }
    QThreadPool::globalInstance()->waitForDone();
}

QString TaskScheduler::submit(const QString& name, Job job)
{
    auto state = std::make_shared<State>();
    state->name = name;
    QString id;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        id = QString("J%1").arg(++m_counter, 4, 10, QChar('0'));
        m_jobs[id] = state;
    }
    QThreadPool::globalInstance()->start([state, job = std::move(job)]() {
        job(*state);
        state->percent = 100;
        state->finished = true;
    });
    return id;
}

void TaskScheduler::cancel(const QString& jobId)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    auto it = m_jobs.find(jobId);
    if (it != m_jobs.end())
        it->second->cancelled = true;
}

int TaskScheduler::progress(const QString& jobId) const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    auto it = m_jobs.find(jobId);
    return it == m_jobs.end() ? -1 : it->second->percent.load();
}

bool TaskScheduler::isFinished(const QString& jobId) const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    auto it = m_jobs.find(jobId);
    return it != m_jobs.end() && it->second->finished.load();
}

}  // namespace pc::core
