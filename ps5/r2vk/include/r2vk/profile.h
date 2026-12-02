// r2vk: a per-function profile of the WebGPU calls (both engines: gen/dispatch.cpp times each call it forwards) and of
// the time spent waiting for r2vk's big lock. On with R2_VK_PROFILE=1 (the title folder's r2_env.txt on the PS5);
// every 5 s the log gets the calls that took the most time ("prof: ..."). Off, a call costs one test of a bool.
#pragma once

#include <cstdint>

namespace r2vk::prof {

bool on();  // R2_VK_PROFILE=1 (read once)
uint64_t nowNs();
void add(int fn, const char* name, uint64_t ns);  // a call of function `fn` took ns (and maybe writes the report)
void lockWait(uint64_t ns);                        // time spent waiting for the big lock

// Times 1 call in kSample of each thread (reading the clock costs about as much as a small call on the PS5), and
// counts it as kSample calls of that length
constexpr uint32_t kSample = 16;
inline thread_local uint32_t t_calls = 0;

struct Scope {
    int fn;
    const char* name;
    uint64_t start;
    Scope(int f, const char* n) : fn(f), name(n), start(on() && (++t_calls % kSample) == 0 ? nowNs() : 0) {}
    ~Scope() {
        if (start) add(fn, name, nowNs() - start);
    }
};

}  // namespace r2vk::prof
