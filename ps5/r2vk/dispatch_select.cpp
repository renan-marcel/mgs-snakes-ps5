// r2vk: the engine choice (r2vk/dispatch.h). Pure: no Vulkan, no WebGPU (host tested, tests/test_dispatch.cpp).
#include "r2vk/dispatch.h"

#include <cstring>

namespace r2vk {

int parseEngine(const char* text, int fallback) {
    if (!text) return fallback;
    if (std::strcmp(text, "dawn") == 0) return 0;
    if (std::strcmp(text, "r2vk") == 0 || std::strcmp(text, "vulkan") == 0) return 1;
    return fallback;
}

bool EngineChoice::select(int engine) {
    int expected = -1;
    return engine_.compare_exchange_strong(expected, engine == 1 ? 1 : 0, std::memory_order_acq_rel);
}

int EngineChoice::resolve() {
    int expected = -1;
    engine_.compare_exchange_strong(expected, default_() == 1 ? 1 : 0, std::memory_order_acq_rel);
    return engine_.load(std::memory_order_acquire);
}

}  // namespace r2vk
