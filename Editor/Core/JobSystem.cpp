#include "Core/JobSystem.h"
#include "Profiler.h"

#include <algorithm>

namespace Sage {

JobSystem* JobSystem::s_instance = nullptr;

namespace {
[[maybe_unused]] const char* WorkerName(unsigned index) {
    static const char* kNames[] = {
        "Worker 0", "Worker 1", "Worker 2",  "Worker 3",  "Worker 4",  "Worker 5",  "Worker 6",  "Worker 7",
        "Worker 8", "Worker 9", "Worker 10", "Worker 11", "Worker 12", "Worker 13", "Worker 14", "Worker 15",
    };
    return kNames[std::min<unsigned>(index, 15)];
}
}

JobSystem::JobSystem(unsigned workerCount) {
    if (workerCount == 0) {
        const unsigned hw = std::thread::hardware_concurrency();
        workerCount = hw > 1 ? hw - 1 : 1;
    }
    m_workers.reserve(workerCount);
    for (unsigned i = 0; i < workerCount; ++i)
        m_workers.emplace_back([this, i] { WorkerMain(i); });
    s_instance = this;
}

JobSystem::~JobSystem() {
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_stop = true;
    }
    m_wake.notify_all();
    for (std::thread& t : m_workers) t.join();
    if (s_instance == this) s_instance = nullptr;
}

void JobSystem::Run(std::function<void()> job, JobCounter* counter) {
    if (counter) counter->m_value.fetch_add(1, std::memory_order_relaxed);
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_queue.push_back(Job{ std::move(job), counter });
    }
    m_wake.notify_one();
}

bool JobSystem::TryRunOne() {
    Job job;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (m_queue.empty()) return false;
        job = std::move(m_queue.front());
        m_queue.pop_front();
    }
    Execute(job);
    return true;
}

void JobSystem::Execute(Job& job) {
    {
        SAGE_ZONE_N("Job");
        job.fn();
    }
    if (job.counter) job.counter->m_value.fetch_sub(1, std::memory_order_release);
    m_executed.fetch_add(1, std::memory_order_relaxed);
}

void JobSystem::Wait(JobCounter& counter) {
    while (!counter.IsDone()) {
        if (!TryRunOne()) std::this_thread::yield();   // nothing queued: the remaining jobs are running elsewhere
    }
}

void JobSystem::ParallelFor(uint32_t count, uint32_t batchSize,
                            const std::function<void(uint32_t, uint32_t)>& body) {
    if (count == 0) return;
    batchSize = std::max<uint32_t>(batchSize, 1);

    JobCounter counter;
    for (uint32_t begin = 0; begin < count; begin += batchSize) {
        const uint32_t end = std::min(begin + batchSize, count);
        Run([&body, begin, end] { body(begin, end); }, &counter);   // 'body' outlives the jobs: we wait below
    }
    Wait(counter);
}

size_t JobSystem::PendingJobs() {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_queue.size();
}

void JobSystem::WorkerMain([[maybe_unused]] unsigned index) {
    SAGE_THREAD_NAME(WorkerName(index));
    for (;;) {
        Job job;
        {
            std::unique_lock<std::mutex> lock(m_mutex);
            m_wake.wait(lock, [this] { return m_stop || !m_queue.empty(); });
            if (m_queue.empty()) return;   // m_stop and drained
            job = std::move(m_queue.front());
            m_queue.pop_front();
        }
        Execute(job);
    }
}

} // namespace Sage