#pragma once

#include "Honey/core/base.h"

#include <TaskScheduler.h>
#include <functional>
#include <cstdint>
#include <mutex>
#include <vector>

namespace Honey {

    struct TaskHandle {
        enki::ITaskSet* internal = nullptr;

        explicit operator bool() const noexcept { return internal != nullptr; }
    };

    class TaskSystem {
    public:
        static void init();
        static void shutdown();

        static enki::TaskScheduler& raw();

        // Fire-and-forget async tasks. Callable from the main thread or a task. TaskSystem owns the task and releases
        // its captures on the main thread.
        static void run_async(std::function<void()> fn);
        static void wait(TaskHandle handle);

        static void enqueue_main(std::function<void()> fn);
        static void pump_main();

        // True if no run_async() task is queued or running and no enqueue_main() work is waiting. Main thread only.
        // Work that hops between threads can be missed by a single check (see wait.loaded in the editor).
        static bool is_idle();

        // For long waits (an external process, slow I/O), not CPU work. `work` runs on one dedicated
        // background thread, one job at a time in submission order, so it never ties up a worker or gets
        // picked up by a main-thread wait(). `on_done` then runs on the main thread from pump_main().
        // Main thread only. Jobs still running at shutdown are waited for; their `on_done` is dropped.
        static void run_background(std::function<void()> work, std::function<void()> on_done = {});

        // The caller must pass the handle to wait(), which deletes the task.
        template<typename Func>
        [[nodiscard]] static TaskHandle parallel_for(uint32_t begin,
                                       uint32_t end,
                                       Func&& func,
                                       uint32_t minBatchSize = 64);

    private:
        static inline enki::TaskScheduler s_scheduler{};
        static inline bool s_initialized = false;

        static inline std::mutex s_main_mutex{};
        static inline std::vector<std::function<void()>> s_main_queue;

        // Sleeps on the background thread until a BackgroundTask is pinned to it; runs until shutdown.
        struct BackgroundLoopTask final : enki::IPinnedTask {
            void Execute() override;
        };
        struct BackgroundTask final : enki::IPinnedTask {
            std::function<void()> work;
            std::function<void()> on_done;
            void Execute() override { if (work) work(); }
        };

        static void poll_background();
        static void reap_owned_tasks();

        static inline BackgroundLoopTask s_background_loop{};
        static inline uint32_t s_background_thread = 0;
        // Main thread only. Deleted by poll_background() once enkiTS reports them complete, never sooner:
        // enkiTS still touches a task after Execute() returns.
        static inline std::vector<Scope<BackgroundTask>> s_background_tasks;
        // Main OR task threads may add a task to the set, but only the main thread can delete after completion
        static inline std::mutex s_owned_tasks_mutex;
        static inline std::vector<Scope<enki::ITaskSet>> s_owned_tasks;
    };


    template<typename Func>
    TaskHandle TaskSystem::parallel_for(uint32_t begin,
                                        uint32_t end,
                                        Func&& func,
                                        uint32_t minBatchSize)
    {
        if (!s_initialized || begin >= end) {
            return {};
        }

        // Small adapter that forwards range indices [start, end) to a lambda
        struct LambdaTaskSet : enki::ITaskSet {
            Func        func;
            uint32_t    begin;
            uint32_t    end;

            LambdaTaskSet(Func&& f, uint32_t b, uint32_t e, uint32_t setSize)
                : enki::ITaskSet(setSize), func(std::forward<Func>(f)), begin(b), end(e) {}

            void ExecuteRange(enki::TaskSetPartition range, uint32_t) override {
                // enkiTS gives us [start, end) in the same index space
                for (uint32_t i = range.start; i < range.end; ++i) {
                    func(i);
                }
            }
        };

        const uint32_t total = end - begin;
        if (total == 0)
            return {};

        // Choose a reasonable number of partitions based on minBatchSize
        const uint32_t batchSize = (minBatchSize == 0) ? 1u : minBatchSize;
        const uint32_t desiredPartitions = (total + batchSize - 1u) / batchSize;
        const uint32_t partitions = desiredPartitions > 0 ? desiredPartitions : 1u;

        // Allocate on the heap; TaskSystem::wait() will delete it.
        auto* task = new LambdaTaskSet(std::forward<Func>(func), begin, end, partitions);

        s_scheduler.AddTaskSetToPipe(task);
        return TaskHandle{ task };
    }

}