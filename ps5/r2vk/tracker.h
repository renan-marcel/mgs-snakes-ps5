// r2vk: the barriers WebGPU leaves implicit. Each texture subresource and each buffer remembers its last use;
// a new use returns the barriers it needs (synchronization2), or none.
//
// A read after a write is made visible to every stage that can read in that layout at once (so later reads of
// another kind need no barrier); a write waits for the last write and every reader since.
#pragma once

#include <cstdint>
#include <vector>

#include <vulkan/vulkan_core.h>

namespace r2vk {

enum class Use : uint16_t {
    None,
    CopySrc,
    CopyDst,
    Sampled,
    StorageRead,
    StorageWrite,
    Color,
    DepthWrite,
    DepthRead,
    Present,
    Vertex,
    Index,
    Uniform,
    Indirect,
    HostRead,
    HostWrite,
};

struct SubRange {
    uint32_t baseMip, mipCount, baseLayer, layerCount;
};

bool isWrite(Use use);
VkImageLayout layoutFor(Use use, bool depthFormat);

class TextureTrack {
public:
    TextureTrack(uint32_t mips, uint32_t layers, VkImageAspectFlags aspect);
    // The barriers taking `range` to `use` (appended to out; adjacent mips with the same old state share one)
    void use(VkImage image, SubRange range, Use use, std::vector<VkImageMemoryBarrier2>& out);
    VkImageLayout layout(uint32_t mip, uint32_t layer) const { return state(mip, layer).layout; }

private:
    struct State {
        VkImageLayout layout = VK_IMAGE_LAYOUT_UNDEFINED;
        VkPipelineStageFlags2 stages = VK_PIPELINE_STAGE_2_NONE;  // the last write's, or every reader's since
        VkAccessFlags2 access = VK_ACCESS_2_NONE;                  // the last write's (none after reads)
        bool write = false;
        bool operator==(const State&) const = default;
    };
    State& state(uint32_t mip, uint32_t layer) { return states_[layer * mips_ + mip]; }
    const State& state(uint32_t mip, uint32_t layer) const { return states_[layer * mips_ + mip]; }

    uint32_t mips_, layers_;
    VkImageAspectFlags aspect_;
    bool depth_;
    std::vector<State> states_;
};

class BufferTrack {
public:
    void use(VkBuffer buffer, Use use, std::vector<VkBufferMemoryBarrier2>& out);

private:
    VkPipelineStageFlags2 stages_ = VK_PIPELINE_STAGE_2_NONE;
    VkAccessFlags2 access_ = VK_ACCESS_2_NONE;
    bool write_ = false;
    bool used_ = false;
};

}  // namespace r2vk
