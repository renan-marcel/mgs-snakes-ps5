// r2vk: the Vulkan functions, loaded from the RADV linked into the title (no loader on the console).
//
// RADV's only entry is vk_icdGetInstanceProcAddr (as patches/dawn/0001-ps5-platform.patch uses it); every function
// r2vk calls is a pointer in r2vk::vk (vk::CreateInstance, ...), loaded once per instance and per device. The
// pointers live in a namespace, so no name can clash with anything RADV's archive defines.
#pragma once

#include <vulkan/vulkan_core.h>

// clang-format off
#define R2VK_GLOBAL_FUNCTIONS(X) \
    X(CreateInstance) X(EnumerateInstanceExtensionProperties) X(EnumerateInstanceVersion)

#define R2VK_INSTANCE_FUNCTIONS(X) \
    X(DestroyInstance) X(EnumeratePhysicalDevices) X(GetPhysicalDeviceProperties) X(GetPhysicalDeviceProperties2) \
    X(GetPhysicalDeviceFeatures) X(GetPhysicalDeviceFeatures2) X(GetPhysicalDeviceQueueFamilyProperties) \
    X(GetPhysicalDeviceMemoryProperties) X(GetPhysicalDeviceMemoryProperties2) X(GetPhysicalDeviceFormatProperties) \
    X(GetPhysicalDeviceImageFormatProperties) X(EnumerateDeviceExtensionProperties) X(CreateDevice) \
    X(GetDeviceProcAddr) X(GetPhysicalDeviceDisplayPropertiesKHR) X(GetDisplayModePropertiesKHR) \
    X(CreateDisplayPlaneSurfaceKHR) X(DestroySurfaceKHR) X(GetPhysicalDeviceSurfaceSupportKHR) \
    X(GetPhysicalDeviceSurfaceCapabilitiesKHR) X(GetPhysicalDeviceSurfaceFormatsKHR) \
    X(GetPhysicalDeviceSurfacePresentModesKHR)

#define R2VK_DEVICE_FUNCTIONS(X) \
    X(DestroyDevice) X(GetDeviceQueue) X(DeviceWaitIdle) X(QueueSubmit2) X(QueueWaitIdle) \
    X(CreateSwapchainKHR) X(DestroySwapchainKHR) X(GetSwapchainImagesKHR) X(AcquireNextImageKHR) X(QueuePresentKHR) \
    X(CreateCommandPool) X(DestroyCommandPool) X(ResetCommandPool) X(AllocateCommandBuffers) X(FreeCommandBuffers) \
    X(BeginCommandBuffer) X(EndCommandBuffer) \
    X(CreateFence) X(DestroyFence) X(GetFenceStatus) X(WaitForFences) X(ResetFences) \
    X(CreateSemaphore) X(DestroySemaphore) \
    X(CreateImage) X(DestroyImage) X(CreateImageView) X(DestroyImageView) X(CreateBuffer) X(DestroyBuffer) \
    X(GetBufferMemoryRequirements) X(GetImageMemoryRequirements) X(BindBufferMemory) X(BindImageMemory) \
    X(AllocateMemory) X(FreeMemory) X(MapMemory) X(UnmapMemory) X(FlushMappedMemoryRanges) \
    X(InvalidateMappedMemoryRanges) X(GetBufferMemoryRequirements2) X(GetImageMemoryRequirements2) \
    X(BindBufferMemory2) X(BindImageMemory2) X(GetDeviceBufferMemoryRequirements) \
    X(GetDeviceImageMemoryRequirements) \
    X(CreateSampler) X(DestroySampler) X(CreateShaderModule) X(DestroyShaderModule) \
    X(CreateDescriptorSetLayout) X(DestroyDescriptorSetLayout) X(CreatePipelineLayout) X(DestroyPipelineLayout) \
    X(CreateDescriptorPool) X(DestroyDescriptorPool) X(ResetDescriptorPool) X(AllocateDescriptorSets) \
    X(UpdateDescriptorSets) \
    X(CreateGraphicsPipelines) X(CreateComputePipelines) X(DestroyPipeline) \
    X(CreatePipelineCache) X(DestroyPipelineCache) X(GetPipelineCacheData) \
    X(CreateQueryPool) X(DestroyQueryPool) \
    X(CmdPipelineBarrier2) X(CmdBeginRendering) X(CmdEndRendering) X(CmdClearColorImage) \
    X(CmdClearDepthStencilImage) X(CmdCopyBuffer) X(CmdCopyBufferToImage) X(CmdCopyImageToBuffer) X(CmdCopyImage) X(CmdBlitImage) \
    X(CmdFillBuffer) X(CmdBindPipeline) X(CmdBindDescriptorSets) X(CmdBindVertexBuffers) X(CmdBindIndexBuffer) \
    X(CmdSetViewport) X(CmdSetScissor) X(CmdSetBlendConstants) X(CmdSetStencilReference) X(CmdPushConstants) \
    X(CmdDraw) X(CmdDrawIndexed) X(CmdDispatch)
// clang-format on

namespace r2vk::vk {
#define R2VK_DECLARE(name) extern PFN_vk##name name;
R2VK_GLOBAL_FUNCTIONS(R2VK_DECLARE)
R2VK_INSTANCE_FUNCTIONS(R2VK_DECLARE)
R2VK_DEVICE_FUNCTIONS(R2VK_DECLARE)
#undef R2VK_DECLARE
extern PFN_vkGetInstanceProcAddr GetInstanceProcAddr;

// RADV's vkGetInstanceProcAddr and the global functions; false if RADV gave none
bool loadGlobal();
// The instance's functions; the names RADV does not give stay null
void loadInstance(VkInstance instance);
// The device's functions (from vkGetDeviceProcAddr)
void loadDevice(VkDevice device);
}  // namespace r2vk::vk
