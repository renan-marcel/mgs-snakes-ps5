// PS5: a line every 10 s in the session log, so a log shows that the game is still running (without a picture
// nothing else is logged at the title screen) and what memory it holds, in the three parts the console
// charges differently (docs/ps5/port-notes.md):
//   guest     the arena (memory.cpp): MEM1 + its heap extension (one object), the fiber stacks and pages past
//             MEM1 committed as they are touched
//   heap      the platform heap in direct memory (malloc: the runtime, Aurora, Dawn, SDL)
//   free      the direct memory left, the largest block
// and the retraces since the last line (about 599 in 10 s at 59.94 Hz) with the game thread's busy share.
// The heap's free top goes back to the pool each time (ps5platform/heap.h asks for a trim every 10 s or so).
#include <ps5platform/heap.h>
#include <ps5platform/kernel.h>
#include <ps5platform/shm.h>

#include <chrono>
#include <thread>

#include "runtime.h"

namespace rt {
extern u64 g_idleTb;  // profiler.cpp: time the game thread waited for the next event
}

namespace ps5 {

using rt::u32;
using rt::u64;

static void heartbeat() {
    using namespace std::chrono;
    u32 lastRetraces = 0;
    u64 lastTb = 0, lastIdle = 0;
    for (int beat = 1;; beat++) {
        std::this_thread::sleep_for(seconds(10));
        ps5_heap_trim();
        ps5_shm_stats shm{};
        ps5_shm_live(&shm);
        struct ps5_heap_stats heap{};
        ps5_heap_stats(&heap);
        int64_t at = 0;
        size_t largest = 0;
        sceKernelAvailableDirectMemorySize(0, sceKernelGetDirectMemorySize(), 0x10000, &at, &largest);
        const u32 retraces = rt::viRetraceCount();
        const u64 tb = rt::tbNow(), idle = rt::g_idleTb;
        const double busy = lastTb && tb > lastTb ? 100.0 * (1.0 - double(idle - lastIdle) / double(tb - lastTb)) : 0.0;
        rt::logf("ps5", "%d s: %u retraces (+%u), game thread busy %.0f%%; guest %llu MiB (MEM1 %llu + committed %llu), "
                        "heap %llu MiB in use of %llu mapped (peak %llu, %u arenas, %llu libc fallbacks), direct memory "
                        "free %llu MiB",
                 beat * 10, retraces, retraces - lastRetraces, busy < 0 ? 0.0 : busy > 100 ? 100.0 : busy,
                 (unsigned long long)((shm.object_bytes + shm.committed_bytes) >> 20),
                 (unsigned long long)(shm.object_bytes >> 20), (unsigned long long)(shm.committed_bytes >> 20),
                 (unsigned long long)(heap.in_use_bytes >> 20), (unsigned long long)(heap.mapped_bytes >> 20),
                 (unsigned long long)(heap.peak_bytes >> 20), heap.arenas, heap.libc_fallbacks,
                 (unsigned long long)(largest >> 20));
        lastRetraces = retraces;
        lastTb = tb;
        lastIdle = idle;
    }
}

void heartbeatStart() { std::thread(heartbeat).detach(); }

}  // namespace ps5
