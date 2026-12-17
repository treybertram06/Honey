#include "hnpch.h"
#include "task_system.h"

namespace Honey {

    namespace {
        struct FunctionTaskSet final : enki::ITaskSet {
            std::function<void()> fn;

            explicit FunctionTaskSet(std::function<void()> f)
                : fn(std::move(f)) {}

            void ExecuteRange(enki::TaskSetPartition, uint32_t) override {
                if (fn) {
                    fn();
                }
            }
        };
    }

    void TaskSystem::init() {
        if (s_initialized)
            return;

        enki::TaskSchedulerConfig cfg{};
        uint32_t hw = enki::GetNumHardwareThreads();
        // One worker per core besides the main thread, plus the background thread. That one spends its
        // life asleep or waiting on something external, so it doesn't oversubscribe the CPU.
        const uint32_t workers = hw > 1 ? (hw - 1) : 1;
        cfg.numTaskThreadsToCreate = workers + 1;

        s_scheduler.Initialize(cfg);
        s_initialized = true;

        // The last thread enkiTS created. Parking the loop task on it keeps ordinary tasks off it for good.
        s_background_thread = s_scheduler.GetNumTaskThreads() - 1;
        s_background_loop.threadNum = s_background_thread;
        s_scheduler.AddPinnedTask(&s_background_loop);

        HN_CORE_INFO("TaskSystem initialized with {} worker threads + 1 background thread", workers);
    }

    void TaskSystem::shutdown() {
        if (!s_initialized)
            return;

        // Ensure all outstanding work is complete before shutting down. This also ends the background loop
        // (shutdown is requested first, then its thread is woken).
        s_scheduler.WaitforAllAndShutdown();
        s_initialized = false;
        reap_owned_tasks();

        // Drop on_done: it would land on layers that are already gone. A job that never got to run can't be
        // deleted (enkiTS asserts a task is complete in its destructor), so it is leaked; we're exiting.
        for (auto& task : s_background_tasks) {
            if (!task->GetIsComplete()) {
                HN_CORE_WARN("[TaskSystem] a background job never ran before shutdown");
                task.release();
            }
        }
        s_background_tasks.clear();
        
        // Clear any queued main-thread work.
        {
            std::lock_guard<std::mutex> lock(s_main_mutex);
            s_main_queue.clear();
        }

        HN_CORE_INFO("TaskSystem shutdown complete");
    }

    enki::TaskScheduler& TaskSystem::raw() {
        HN_CORE_ASSERT(s_initialized, "TaskSystem::raw() called before init()");
        return s_scheduler;
    }

    void TaskSystem::run_async(std::function<void()> fn) {
        if (!s_initialized || !fn) {
            HN_CORE_WARN("[TaskSystem] run_async called while not running, task discarded.");
            return;
        }

        auto task = CreateScope<FunctionTaskSet>(std::move(fn));
        // Single partition – just run fn() once on some worker.
        // Launch before adding to s_owned_tasks: an unlaunched task reports complete, so the main thread could delete it first.
        // Launch outside the lock: if the pipe is full, fn() runs right here, and it may call run_async() itself.
        s_scheduler.AddTaskSetToPipe(task.get());
        {
            std::scoped_lock lock(s_owned_tasks_mutex);
            s_owned_tasks.emplace_back(std::move(task));
        }
    }

    void TaskSystem::wait(TaskHandle handle) {
        if (!s_initialized || !handle.internal)
            return;

        s_scheduler.WaitforTask(handle.internal);
        delete handle.internal;
        handle.internal = nullptr;
    }
    
    void TaskSystem::enqueue_main(std::function<void()> fn) {
        if (!s_initialized || !fn)
            return;

        std::lock_guard<std::mutex> lock(s_main_mutex);
        s_main_queue.emplace_back(std::move(fn));
    }

    void TaskSystem::pump_main() {
        if (!s_initialized)
            return;

        std::vector<std::function<void()>> local;
        {
            std::lock_guard<std::mutex> lock(s_main_mutex);
            local.swap(s_main_queue);
        }

        for (auto& fn : local) {
            if (fn) fn();
        }

        poll_background();
        reap_owned_tasks();
    }

    bool TaskSystem::is_idle() {
        // Tasks first: one that queues main-thread work does so before it completes.
        {
            std::scoped_lock lock(s_owned_tasks_mutex);
            for (const auto& task : s_owned_tasks)
                if (!task->GetIsComplete())
                    return false;
        }
        std::lock_guard<std::mutex> lock(s_main_mutex);
        return s_main_queue.empty();
    }

    void TaskSystem::run_background(std::function<void()> work, std::function<void()> on_done) {
        if (!s_initialized || !work)
            return;

        auto task = CreateScope<BackgroundTask>();
        task->threadNum = s_background_thread;
        task->work = std::move(work);
        task->on_done = std::move(on_done);
        s_scheduler.AddPinnedTask(task.get());
        s_background_tasks.push_back(std::move(task));
    }

    void TaskSystem::poll_background() {
        // Take the finished ones out first: an on_done may start another background job.
        std::vector<Scope<BackgroundTask>> finished;
        std::vector<Scope<BackgroundTask>> running;
        for (auto& task : s_background_tasks)
            (task->GetIsComplete() ? finished : running).push_back(std::move(task));
        s_background_tasks = std::move(running);

        for (auto& task : finished) {
            if (task->on_done)
                task->on_done();
        }
    }

    void TaskSystem::reap_owned_tasks() {
        // finished is declared outside of the lock on purpose, so tasks are destroyed after unlocking.
        std::vector<Scope<enki::ITaskSet>> finished;
        {
            std::scoped_lock lock(s_owned_tasks_mutex);
            for (auto& task : s_owned_tasks)
                if (task->GetIsComplete())
                    finished.emplace_back(std::move(task));
            std::erase(s_owned_tasks, nullptr);
        }
    }

    void TaskSystem::BackgroundLoopTask::Execute() {
        while (!s_scheduler.GetIsShutdownRequested()) {
            s_scheduler.WaitForNewPinnedTasks();   // sleeps; also woken by shutdown
            s_scheduler.RunPinnedTasks();
        }
    }

}