// r2vk: the Vulkan functions (vk.h).
#include "vk.h"

// RADV's ICD entry, linked into the title (ps5/tools/link.sh)
extern "C" VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL vk_icdGetInstanceProcAddr(VkInstance instance, const char* name);

namespace r2vk::vk {
#define R2VK_DEFINE(name) PFN_vk##name name = nullptr;
R2VK_GLOBAL_FUNCTIONS(R2VK_DEFINE)
R2VK_INSTANCE_FUNCTIONS(R2VK_DEFINE)
R2VK_DEVICE_FUNCTIONS(R2VK_DEFINE)
#undef R2VK_DEFINE
PFN_vkGetInstanceProcAddr GetInstanceProcAddr = nullptr;

bool loadGlobal() {
    GetInstanceProcAddr =
        reinterpret_cast<PFN_vkGetInstanceProcAddr>(vk_icdGetInstanceProcAddr(VK_NULL_HANDLE, "vkGetInstanceProcAddr"));
    if (!GetInstanceProcAddr) return false;
#define R2VK_LOAD(name) name = reinterpret_cast<PFN_vk##name>(GetInstanceProcAddr(VK_NULL_HANDLE, "vk" #name));
    R2VK_GLOBAL_FUNCTIONS(R2VK_LOAD)
#undef R2VK_LOAD
    return CreateInstance != nullptr;
}

void loadInstance(VkInstance instance) {
#define R2VK_LOAD(name) name = reinterpret_cast<PFN_vk##name>(GetInstanceProcAddr(instance, "vk" #name));
    R2VK_INSTANCE_FUNCTIONS(R2VK_LOAD)
#undef R2VK_LOAD
}

void loadDevice(VkDevice device) {
#define R2VK_LOAD(name) name = reinterpret_cast<PFN_vk##name>(GetDeviceProcAddr(device, "vk" #name));
    R2VK_DEVICE_FUNCTIONS(R2VK_LOAD)
#undef R2VK_LOAD
}
}  // namespace r2vk::vk
