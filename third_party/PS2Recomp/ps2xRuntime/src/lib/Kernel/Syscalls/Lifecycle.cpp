#include "../../vblank_music_diag.h"
#include "Common.h"
#include "Interrupt.h"
#include "Lifecycle.h"

namespace ps2_syscalls
{
    namespace interrupt_state
    {
        // Private ownership stays in Interrupt.cpp; finalized only after its
        // worker has joined. These do not enter a public runtime header.
        extern std::atomic<uint32_t> g_pending_dmac_mask;
        extern std::atomic<uint32_t> g_pending_intc_mask;
        extern uint8_t *g_irq_worker_rdram;
    }
    using namespace interrupt_state;
    void joinInterruptWorker();
    void resetInterruptHandlerRegistry(); // Owns the registry used by Interrupt.cpp.
    void prepareRuntimeWorkers()
    {
        // The previous runtime's coordinator has already joined this worker.
        std::lock_guard<std::mutex> lock(g_alarm_worker_mutex);
        if (g_alarm_worker.joinable())
            throw std::logic_error("Previous alarm worker was not joined");
        g_alarm_worker_stop.store(false, std::memory_order_release);
        ps2_vblank_music_diag::begin();
    }

    void requestRuntimeWorkerStop()
    {
        stopInterruptWorker();
        requestAlarmWorkerStop();

        std::vector<std::shared_ptr<ThreadInfo>> threads;
        threads.reserve(32);
        {
            std::lock_guard<std::mutex> lock(g_thread_map_mutex);
            for (const auto &entry : g_threads)
            {
                if (entry.second)
                {
                    threads.push_back(entry.second);
                }
            }
        }

        for (const auto &threadInfo : threads)
        {
            {
                std::lock_guard<std::mutex> lock(threadInfo->m);
                threadInfo->forceRelease = true;
                threadInfo->terminated = true;
            }
            threadInfo->cv.notify_all();
        }

        std::vector<std::shared_ptr<SemaInfo>> semas;
        {
            std::lock_guard<std::mutex> lock(g_sema_map_mutex);
            semas.reserve(g_semas.size());
            for (const auto &entry : g_semas)
            {
                if (entry.second)
                {
                    semas.push_back(entry.second);
                }
            }
        }
        for (const auto &sema : semas)
        {
            { std::lock_guard<std::mutex> lock(sema->m); }
            sema->cv.notify_all();
        }

        std::vector<std::shared_ptr<EventFlagInfo>> eventFlags;
        {
            std::lock_guard<std::mutex> lock(g_event_flag_map_mutex);
            eventFlags.reserve(g_eventFlags.size());
            for (const auto &entry : g_eventFlags)
            {
                if (entry.second)
                {
                    eventFlags.push_back(entry.second);
                }
            }
        }
        for (const auto &eventFlag : eventFlags)
        {
            { std::lock_guard<std::mutex> lock(eventFlag->m); }
            eventFlag->cv.notify_all();
        }

        g_alarm_cv.notify_all();

        // Registries and exit callbacks remain valid until every worker has
        // unwound. This function is callable while the guest CPU is held.
    }

    void finishRuntimeStop()
    {
        joinInterruptWorker();
        joinAlarmWorker();
        ps2_vblank_music_diag::flush(); // all guest producers joined by the existing caller
        resetInterruptHandlerRegistry();
        {
            std::lock_guard<std::mutex> lock(g_irq_handler_mutex);
            g_pending_dmac_mask.store(0u, std::memory_order_release);
            g_pending_intc_mask.store(0u, std::memory_order_release);
        }
        {
            std::lock_guard<std::mutex> lock(g_vsync_flag_mutex);
            g_vsync_registration = {};
            g_vsync_tick_counter = 0u;
            g_irq_worker_rdram = nullptr;
        }
        {
            std::lock_guard<std::mutex> lock(g_thread_map_mutex);
            g_threads.clear();
            g_nextThreadId = 2;
        }
        g_currentThreadId = 1;
        {
            std::lock_guard<std::mutex> lock(g_sema_map_mutex);
            g_semas.clear();
            g_nextSemaId = 1;
        }
        {
            std::lock_guard<std::mutex> lock(g_event_flag_map_mutex);
            g_eventFlags.clear();
            g_nextEventFlagId = 1;
        }
        {
            std::lock_guard<std::mutex> lock(g_alarm_mutex);
            g_alarms.clear();
            g_nextAlarmId = 1;
        }

        {
            std::lock_guard<std::mutex> lock(g_exit_handler_mutex);
            g_exit_handlers.clear();
        }
        {
            std::lock_guard<std::mutex> lock(g_syscall_override_mutex);
            g_syscall_overrides.clear();
        }
    }

    // Keep the existing explicit kernel-reset entrypoint synchronous for
    // standalone callers/tests. Runtime requestStop uses only the signal
    // phase above, because it may be called while holding the guest CPU.
    void notifyRuntimeStop()
    {
        requestRuntimeWorkerStop();
        joinAllHostThreads();
        finishRuntimeStop();
        prepareRuntimeWorkers();
    }

    void joinAllGuestHostThreads()
    {
        // An already-running guest can finish a StartThread syscall after the
        // first registry snapshot. Keep joining until that producer is gone.
        do
        {
            joinAllHostThreads();
            if (g_activeThreads.load(std::memory_order_acquire) > 0)
                std::this_thread::yield();
        } while (g_activeThreads.load(std::memory_order_acquire) > 0);
        joinAllHostThreads();
    }

    void detachAllGuestHostThreads()
    {
        detachAllHostThreads();
    }
}
