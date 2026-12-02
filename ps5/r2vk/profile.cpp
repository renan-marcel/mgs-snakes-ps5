// r2vk: the WebGPU call profile (r2vk/profile.h).
#include "r2vk/profile.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "core.h"

namespace r2vk::prof {
namespace {

constexpr int kMax = 512;  // (more than webgpu.h's functions)
constexpr uint64_t kPeriodNs = 5'000'000'000ull;

std::atomic<uint64_t> g_calls[kMax], g_ns[kMax], g_lockNs{0}, g_lockWaits{0}, g_next{0};
std::atomic<const char*> g_names[kMax];

void report(uint64_t now, uint64_t periodNs) {
    struct Row {
        int fn;
        uint64_t calls, ns;
    };
    std::vector<Row> rows;
    uint64_t totalNs = 0, totalCalls = 0;
    for (int i = 0; i < kMax; i++) {
        const uint64_t c = g_calls[i].exchange(0, std::memory_order_relaxed);
        const uint64_t n = g_ns[i].exchange(0, std::memory_order_relaxed);
        if (!c) continue;
        rows.push_back({i, c, n});
        totalNs += n;
        totalCalls += c;
    }
    const uint64_t lockNs = g_lockNs.exchange(0, std::memory_order_relaxed);
    const uint64_t lockWaits = g_lockWaits.exchange(0, std::memory_order_relaxed);
    std::sort(rows.begin(), rows.end(), [](const Row& a, const Row& b) { return a.ns > b.ns; });
    const double seconds = double(periodNs) / 1e9;
    log("prof: %.1f ms/s in WebGPU calls (%.0f calls/s, 1 in 16 timed); big lock waited %.1f ms/s (%.0f waits/s)",
        double(totalNs) / 1e6 / seconds, double(totalCalls) / seconds, double(lockNs) / 1e6 / seconds,
        double(lockWaits) / seconds);
    for (size_t i = 0; i < rows.size() && i < 14; i++) {
        const Row& r = rows[i];
        log("prof:   %-44s %8.0f calls/s %7.2f us each %7.1f ms/s", g_names[r.fn].load(std::memory_order_relaxed),
            double(r.calls) / seconds, double(r.ns) / 1e3 / double(r.calls), double(r.ns) / 1e6 / seconds);
    }
    (void)now;
}

}  // namespace

bool on() {
    static const bool enabled = [] {
        const char* e = std::getenv("R2_VK_PROFILE");
        const bool v = e && std::strcmp(e, "1") == 0;
        if (v) log("prof: on (R2_VK_PROFILE=1): a report every 5 s");
        return v;
    }();
    return enabled;
}

uint64_t nowNs() {
    return uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(
                        std::chrono::steady_clock::now().time_since_epoch()).count());
}

void add(int fn, const char* name, uint64_t ns) {
    if (fn < 0 || fn >= kMax) return;
    g_calls[fn].fetch_add(kSample, std::memory_order_relaxed);  // (a sample: kSample calls)
    g_ns[fn].fetch_add(ns * kSample, std::memory_order_relaxed);
    if (!g_names[fn].load(std::memory_order_relaxed)) g_names[fn].store(name, std::memory_order_relaxed);
    const uint64_t now = nowNs();
    uint64_t next = g_next.load(std::memory_order_relaxed);
    if (next == 0) {
        g_next.compare_exchange_strong(next, now + kPeriodNs);
        return;
    }
    if (now >= next && g_next.compare_exchange_strong(next, now + kPeriodNs)) report(now, kPeriodNs);
}

void lockWait(uint64_t ns) {
    g_lockNs.fetch_add(ns, std::memory_order_relaxed);
    g_lockWaits.fetch_add(1, std::memory_order_relaxed);
}

}  // namespace r2vk::prof
