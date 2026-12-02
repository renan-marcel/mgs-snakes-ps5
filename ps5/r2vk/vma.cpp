// r2vk: VulkanMemoryAllocator's implementation (extern/vma, 3.3.0, MIT). Its Vulkan functions come from the device
// at run time (VMA_DYNAMIC_VULKAN_FUNCTIONS, set for all of r2vk in CMakeLists.txt): there is no loader to link.
#define VMA_IMPLEMENTATION
#include "vk_mem_alloc.h"
