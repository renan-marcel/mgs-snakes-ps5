// r2vk: implicit barriers (tracker.h).
#include "tracker.h"

#include <cstdint>

namespace r2vk {

namespace {
constexpr VkPipelineStageFlags2 kShaders = VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT |
                                           VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT |
                                           VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
constexpr VkPipelineStageFlags2 kDepthTests =
    VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT;

struct Access {
    VkPipelineStageFlags2 stages;
    VkAccessFlags2 access;
};

// What a use does: its stages and access
Access accessOf(Use use) {
    switch (use) {
    case Use::None: return {VK_PIPELINE_STAGE_2_NONE, VK_ACCESS_2_NONE};
    case Use::CopySrc: return {VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_READ_BIT};
    case Use::CopyDst: return {VK_PIPELINE_STAGE_2_COPY_BIT | VK_PIPELINE_STAGE_2_CLEAR_BIT,
                               VK_ACCESS_2_TRANSFER_WRITE_BIT};
    case Use::Sampled: return {kShaders, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT};
    case Use::StorageRead: return {kShaders, VK_ACCESS_2_SHADER_STORAGE_READ_BIT};
    case Use::StorageWrite:
        return {kShaders, VK_ACCESS_2_SHADER_STORAGE_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT};
    case Use::Color:
        return {VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT};
    case Use::DepthWrite:
        return {kDepthTests,
                VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT};
    case Use::DepthRead: return {kDepthTests, VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT};
    case Use::Present: return {VK_PIPELINE_STAGE_2_NONE, VK_ACCESS_2_NONE};
    case Use::Vertex: return {VK_PIPELINE_STAGE_2_VERTEX_ATTRIBUTE_INPUT_BIT, VK_ACCESS_2_VERTEX_ATTRIBUTE_READ_BIT};
    case Use::Index: return {VK_PIPELINE_STAGE_2_INDEX_INPUT_BIT, VK_ACCESS_2_INDEX_READ_BIT};
    case Use::Uniform: return {kShaders, VK_ACCESS_2_UNIFORM_READ_BIT};
    case Use::Indirect: return {VK_PIPELINE_STAGE_2_DRAW_INDIRECT_BIT, VK_ACCESS_2_INDIRECT_COMMAND_READ_BIT};
    case Use::HostRead: return {VK_PIPELINE_STAGE_2_HOST_BIT, VK_ACCESS_2_HOST_READ_BIT};
    case Use::HostWrite: return {VK_PIPELINE_STAGE_2_HOST_BIT, VK_ACCESS_2_HOST_WRITE_BIT};
    }
    return {VK_PIPELINE_STAGE_2_NONE, VK_ACCESS_2_NONE};
}

// Everyone who may read a texture in this layout (a write is made visible to all of them at once)
Access readersOf(VkImageLayout layout) {
    switch (layout) {
    case VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL: return {kShaders, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT};
    case VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL: return {VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_READ_BIT};
    case VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL:
        return {kDepthTests | kShaders,
                VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_SHADER_SAMPLED_READ_BIT};
    case VK_IMAGE_LAYOUT_GENERAL:
        return {kShaders, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_READ_BIT};
    default: return {VK_PIPELINE_STAGE_2_NONE, VK_ACCESS_2_NONE};  // (present)
    }
}

// Everyone who may read a buffer
constexpr Access kBufferReaders{
    VK_PIPELINE_STAGE_2_VERTEX_ATTRIBUTE_INPUT_BIT | VK_PIPELINE_STAGE_2_INDEX_INPUT_BIT |
        VK_PIPELINE_STAGE_2_DRAW_INDIRECT_BIT | kShaders | VK_PIPELINE_STAGE_2_COPY_BIT | VK_PIPELINE_STAGE_2_HOST_BIT,
    VK_ACCESS_2_VERTEX_ATTRIBUTE_READ_BIT | VK_ACCESS_2_INDEX_READ_BIT | VK_ACCESS_2_INDIRECT_COMMAND_READ_BIT |
        VK_ACCESS_2_UNIFORM_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_READ_BIT | VK_ACCESS_2_TRANSFER_READ_BIT |
        VK_ACCESS_2_HOST_READ_BIT};
}  // namespace

bool isWrite(Use use) {
    switch (use) {
    case Use::CopyDst:
    case Use::StorageWrite:
    case Use::Color:
    case Use::DepthWrite:
    case Use::HostWrite: return true;
    default: return false;
    }
}

VkImageLayout layoutFor(Use use, bool depthFormat) {
    switch (use) {
    case Use::CopySrc: return VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    case Use::CopyDst: return VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    case Use::Sampled:
        return depthFormat ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    case Use::StorageRead:
    case Use::StorageWrite: return VK_IMAGE_LAYOUT_GENERAL;
    case Use::Color: return VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    case Use::DepthWrite: return VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    case Use::DepthRead: return VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
    case Use::Present: return VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    default: return VK_IMAGE_LAYOUT_UNDEFINED;
    }
}

TextureTrack::TextureTrack(uint32_t mips, uint32_t layers, VkImageAspectFlags aspect)
    : mips_(mips), layers_(layers), aspect_(aspect), depth_((aspect & ~VK_IMAGE_ASPECT_COLOR_BIT) != 0),
      states_(size_t(mips) * layers) {}

void TextureTrack::use(VkImage image, SubRange range, Use use, std::vector<VkImageMemoryBarrier2>& out) {
    const VkImageLayout layout = layoutFor(use, depth_);
    const bool write = isWrite(use);
    const Access what = accessOf(use);
    // After this use: a write leaves its own stages and access; a read (or the layout change before it) leaves
    // every reader of the layout, with the write made visible to all of them
    const Access readers = readersOf(layout);
    const State next = write ? State{layout, what.stages, what.access, true}
                             : State{layout, readers.stages | what.stages, VK_ACCESS_2_NONE, false};
    for (uint32_t layer = range.baseLayer; layer < range.baseLayer + range.layerCount && layer < layers_; layer++) {
        size_t run = SIZE_MAX;  // the barrier the previous mip went into (its old state: runFrom)
        State runFrom{};
        for (uint32_t mip = range.baseMip; mip < range.baseMip + range.mipCount && mip < mips_; mip++) {
            State& s = state(mip, layer);
            if (!write && !s.write && s.layout == layout && s.layout != VK_IMAGE_LAYOUT_UNDEFINED) {
                s.stages |= what.stages;  // a read after reads in the same layout: nothing to wait for
                run = SIZE_MAX;
                continue;
            }
            if (run != SIZE_MAX && runFrom == s) {
                out[run].subresourceRange.levelCount++;
                s = next;
                continue;
            }
            VkImageMemoryBarrier2 b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
            b.srcStageMask = s.stages;
            b.srcAccessMask = s.write ? s.access : VK_ACCESS_2_NONE;
            b.dstStageMask = write ? what.stages : readers.stages | what.stages;
            b.dstAccessMask = write ? what.access : readers.access | what.access;
            b.oldLayout = s.layout;
            b.newLayout = layout;
            b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            b.image = image;
            b.subresourceRange = {aspect_, mip, 1, layer, 1};
            out.push_back(b);
            run = out.size() - 1;
            runFrom = s;
            s = next;
        }
    }
}

void BufferTrack::use(VkBuffer buffer, Use use, std::vector<VkBufferMemoryBarrier2>& out) {
    const bool write = isWrite(use);
    const Access what = accessOf(use);
    if (!write && (!write_ || !used_)) {
        stages_ |= what.stages;  // a read after reads (or of a buffer nothing wrote yet)
        used_ = true;
        return;
    }
    if (used_) {
        VkBufferMemoryBarrier2 b{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER_2};
        b.srcStageMask = stages_;
        b.srcAccessMask = write_ ? access_ : VK_ACCESS_2_NONE;
        b.dstStageMask = write ? what.stages : kBufferReaders.stages;
        b.dstAccessMask = write ? what.access : kBufferReaders.access;
        b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.buffer = buffer;
        b.offset = 0;
        b.size = VK_WHOLE_SIZE;
        out.push_back(b);
    }
    used_ = true;
    if (write) {
        stages_ = what.stages;
        access_ = what.access;
        write_ = true;
    } else {
        stages_ = kBufferReaders.stages;
        access_ = VK_ACCESS_2_NONE;
        write_ = false;
    }
}

}  // namespace r2vk
