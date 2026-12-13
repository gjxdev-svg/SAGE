#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

namespace Sage {

// Counts unfinished jobs. Pass one to Run(), then Wait() on it.
class JobCounter {
public:
    bool IsDone() const { return m_value.load(std::memory_order_acquire) == 0; }
private:
    friend class JobSystem;
    std::atomic<int> m_value{ 0 };
};

// ============================================================================
//  JobSystem: a pool of worker threads draining one shared queue.
//
//      JobCounter done;
//      for (...) jobs.Run([=] { ... }, &done);
//      jobs.Wait(done);                       // the waiting thread helps run jobs
//
//      jobs.ParallelFor(count, batch, [&](uint32_t begin, uint32_t end) { ... });
//
//  Jobs may start more jobs and wait for them (Wait never blocks idle). Each job is a Tracy
//  zone named "Job" on a thread named "Worker N".
// ============================================================================
class JobSystem {
public:
    // workerCount 0 = hardware threads - 1 (at least 1). The calling thread also helps while waiting.
    explicit JobSystem(unsigned workerCount = 0);
    ~JobSystem();

    JobSystem(const JobSystem&) = delete;
    JobSystem& operator=(const JobSystem&) = delete;

    void Run(std::function<void()> job, JobCounter* counter = nullptr);
    void Wait(JobCounter& counter);
    void ParallelFor(uint32_t count, uint32_t batchSize,
                     const std::function<void(uint32_t begin, uint32_t end)>& body);

    unsigned WorkerCount() const { return static_cast<unsigned>(m_workers.size()); }
    uint64_t JobsExecuted() const { return m_executed.load(std::memory_order_relaxed); }
    size_t   PendingJobs();

    // The instance created by Application (nullptr if none).
    static JobSystem* Instance() { return s_instance; }

private:
    struct Job {
        std::function<void()> fn;
        JobCounter*           counter = nullptr;
    };

    bool TryRunOne();
    void Execute(Job& job);
    void WorkerMain(unsigned index);

    std::vector<std::thread>  m_workers;
    std::deque<Job>           m_queue;
    std::mutex                m_mutex;
    std::condition_variable   m_wake;
    bool                      m_stop = false;
    std::atomic<uint64_t>     m_executed{ 0 };

    static JobSystem* s_instance;
};

} // namespace Sage