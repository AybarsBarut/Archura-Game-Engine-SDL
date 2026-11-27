#include "JobSystem.h"
#include <algorithm>
#include <iostream>
#include <utility>

namespace Archura {

#ifdef ARCHURA_JOB_SYSTEM_TESTS
// Fault injection is linked only into the contract-test executable.
namespace JobSystemTest { void AfterWorkerCreated(uint32_t workerCount); }
#endif

std::vector<std::thread> JobSystem::s_WorkerThreads;
std::deque<JobSystem::Job> JobSystem::s_JobQueue;
std::mutex JobSystem::s_QueueMutex;
std::condition_variable JobSystem::s_Condition;
std::condition_variable JobSystem::s_IdleCondition;
std::atomic<bool> JobSystem::s_Running = false;
uint64_t JobSystem::s_Session = 0;
std::atomic<uint32_t> JobSystem::s_ActiveJobs = 0;

void JobSystem::Init() {
    std::unique_lock<std::mutex> lock(s_QueueMutex);
    if (s_Running)
        return;

    const uint32_t numCores = std::thread::hardware_concurrency();
    const uint32_t numWorkers = numCores > 1 ? numCores - 1 : 1;

    // Keep workers and submissions behind the mutex until creation succeeds.
    try {
        s_WorkerThreads.reserve(numWorkers);
        for (uint32_t i = 0; i < numWorkers; ++i) {
            s_WorkerThreads.emplace_back(WorkerThread);
#ifdef ARCHURA_JOB_SYSTEM_TESTS
            JobSystemTest::AfterWorkerCreated(i + 1);
#endif
        }
        ++s_Session;
        s_Running = true;
    } catch (...) {
        lock.unlock();
        Shutdown();
        throw;
    }
    
#ifdef _DEBUG
    std::cout << "[JobSystem] Initialized with " << numWorkers << " worker threads.\n";
#endif
}

void JobSystem::Shutdown() {
    {
        std::lock_guard<std::mutex> lock(s_QueueMutex);
        s_Running = false;
    }
    
    // Wake up all threads
    s_Condition.notify_all();

    for (auto& thread : s_WorkerThreads) {
        if (thread.joinable()) {
            thread.join();
        }
    }
    
    s_WorkerThreads.clear();
}

void JobSystem::Execute(const JobSystem::Job& job) {
    if (!job) return;
    uint64_t session;
    {
        std::lock_guard<std::mutex> lock(s_QueueMutex);
        if (!s_Running) return;
        session = s_Session;
    }
    // User-defined copies may throw or block. Do not hold the queue mutex here.
    Job queued(job);
    {
        std::lock_guard<std::mutex> lock(s_QueueMutex);
        if (!s_Running || session != s_Session) return;
        s_JobQueue.push_back(std::move(queued));
        ++s_ActiveJobs;
    }
    
    s_Condition.notify_one();
}

void JobSystem::Dispatch(uint32_t jobCount, uint32_t groupSize, const std::function<void(JobSystem::JobDispatchArgs)>& job) {
    if (jobCount == 0 || groupSize == 0 || !job) return;

    const uint32_t groupCount = (jobCount + groupSize - 1) / groupSize;
    for (uint32_t groupIndex = 0; groupIndex < groupCount; ++groupIndex) {
        const uint32_t start = groupIndex * groupSize;
        const uint32_t end = (std::min)(start + groupSize, jobCount);
        Execute([start, end, groupIndex, job]() {
            for (uint32_t i = start; i < end; ++i) {
                JobSystem::JobDispatchArgs args;
                args.jobIndex = i;
                args.groupIndex = groupIndex;
                job(args);
            }
        });
    }
}

bool JobSystem::IsBusy() {
    return s_ActiveJobs > 0;
}

void JobSystem::Wait() {
    std::unique_lock<std::mutex> lock(s_QueueMutex);
    s_IdleCondition.wait(lock, [] {
        return s_ActiveJobs.load() == 0 && s_JobQueue.empty();
    });
}

void JobSystem::WorkerThread() {
    while (true) {
        JobSystem::Job job;
        {
            std::unique_lock<std::mutex> lock(s_QueueMutex);
            s_Condition.wait(lock, []() { return !s_JobQueue.empty() || !s_Running; });
            
            if (!s_Running && s_JobQueue.empty()) {
                return;
            }
            
            job = std::move(s_JobQueue.front());
            s_JobQueue.pop_front();
        }
        
        // Execute Job
        try {
            job();
        } catch (const std::exception& e) {
            std::cerr << "[JobSystem] Job exception: " << e.what() << '\n';
        } catch (...) {
            std::cerr << "[JobSystem] Job threw an unknown exception\n";
        }
        
        // Release owned captures outside the mutex before publishing completion.
        job = {};
        {
            std::lock_guard<std::mutex> lock(s_QueueMutex);
            --s_ActiveJobs;
        }
        s_IdleCondition.notify_all();
    }
}

} // namespace Archura
