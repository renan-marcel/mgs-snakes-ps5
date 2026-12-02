// r2vk: the engine choice in a build with both engines (r2vk/dispatch.h): the one EngineChoice, its default
// (R2_GFX_ENGINE in the environment, else r2vk: the PS5 default since 2026-12-02), and r2vkAvailable.
#include <cstdio>
#include <cstdlib>

#include "core.h"
#include "r2vk/dispatch.h"
#include "vk.h"

namespace {

const char* engineName(int e) { return e == 1 ? "r2vk (Vulkan)" : "Dawn"; }

int defaultEngine() {
    const int e = r2vk::parseEngine(std::getenv("R2_GFX_ENGINE"), 1);
    r2vk::log("gpu engine: %s (default%s)", engineName(e), std::getenv("R2_GFX_ENGINE") ? ", R2_GFX_ENGINE" : "");
    return e;
}

r2vk::EngineChoice& choice() {
    static r2vk::EngineChoice c(defaultEngine);
    return c;
}

}  // namespace

extern "C" int r2dispatchSelect(int engine) {
    if (choice().select(engine)) {
        r2vk::log("gpu engine: %s", engineName(choice().get()));
        return 1;
    }
    r2vk::log("gpu engine: %s asked, %s already in use", engineName(engine), engineName(choice().get()));
    return 0;
}

extern "C" int r2dispatchEngine(void) { return choice().get(); }

// A Vulkan instance with a physical device: what r2vk needs before Aurora asks it for an adapter
extern "C" int r2vkAvailable(void) {
    using namespace r2vk;
    if (!vk::loadGlobal()) {
        log("available: no Vulkan (RADV gave no vkGetInstanceProcAddr)");
        return 0;
    }
    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.apiVersion = VK_API_VERSION_1_3;
    VkInstanceCreateInfo info{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    info.pApplicationInfo = &app;
    VkInstance instance = VK_NULL_HANDLE;
    if (const VkResult r = vk::CreateInstance(&info, nullptr, &instance); r != VK_SUCCESS) {
        log("available: vkCreateInstance %d", int(r));
        return 0;
    }
    vk::loadInstance(instance);
    uint32_t count = 0;
    vk::EnumeratePhysicalDevices(instance, &count, nullptr);
    vk::DestroyInstance(instance, nullptr);
    if (!count) log("available: no physical device");
    return count ? 1 : 0;
}
