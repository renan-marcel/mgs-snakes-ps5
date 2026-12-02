// r2vk: choosing the WebGPU engine in a PS5 build that carries both (R2_PS5_ENGINE=both).
//
// Aurora, ImGui's backend and the port call r2dispatch_wgpu* (their wgpu* names are renamed by gen/dispatch_rename.h,
// forced into their sources); gen/dispatch.cpp sends each call to Dawn's wgpu* or to r2vk's r2vk_wgpu* (r2vk's names
// renamed by gen/r2vk_rename.h). The engine is chosen once, before Aurora makes its instance; a call made before the
// choice fixes the default, so objects of the two engines never mix.
// docs/superpowers/plans/2026-12-02-ps5-engine-choice.md
#pragma once

#ifdef __cplusplus
#include <atomic>

namespace r2vk {

// "dawn" 0, "r2vk" or "vulkan" 1, anything else (or null) the fallback
int parseEngine(const char* text, int fallback);

class EngineChoice {
public:
    explicit EngineChoice(int (*defaultEngine)()) : default_(defaultEngine) {}
    int get() {  // 0 Dawn, 1 r2vk
        const int e = engine_.load(std::memory_order_acquire);
        return e >= 0 ? e : resolve();
    }
    bool select(int engine);  // false if already chosen (by select or by a first call)

private:
    int resolve();
    std::atomic<int> engine_{-1};
    int (*default_)();
};

}  // namespace r2vk

extern "C" {
#endif

// 0 Dawn, 1 r2vk; returns 0 if the engine was already fixed (the log says which)
int r2dispatchSelect(int engine);
int r2dispatchEngine(void);
// r2vk can run here: a Vulkan instance and a physical device (checked before choosing it)
int r2vkAvailable(void);

#ifdef __cplusplus
}
#endif
