// r2vk: WebGPU texture formats in Vulkan terms.
#pragma once

#include <cstdint>

#include <vulkan/vulkan_core.h>
#include <webgpu/webgpu.h>

namespace r2vk {

struct FormatInfo {
    VkFormat vk = VK_FORMAT_UNDEFINED;  // VK_FORMAT_UNDEFINED: a format r2vk does not offer
    VkImageAspectFlags aspect = 0;
    uint32_t blockBytes = 0;  // bytes per texel block (a texel for the uncompressed ones)
    uint32_t blockWidth = 1, blockHeight = 1;
    bool depth = false, stencil = false;
    bool renderable = false;  // a colour or depth attachment
};

const FormatInfo& formatInfo(WGPUTextureFormat format);

}  // namespace r2vk
