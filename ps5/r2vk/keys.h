// r2vk: a hash of everything a render pipeline descriptor decides (pipeline.cpp shares one VkPipeline between
// equal descriptors: Aurora makes the same pipeline again under other names). No Vulkan: tests/test_binding.cpp.
//
// Objects (shader modules, the layout) count by identity; entry points and constants by value.
#pragma once

#include <cstdint>

#include <webgpu/webgpu.h>

namespace r2vk {

uint64_t hashKey(const WGPURenderPipelineDescriptor& descriptor);

}  // namespace r2vk
