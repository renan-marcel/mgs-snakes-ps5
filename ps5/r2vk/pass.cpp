// r2vk: render pass and compute pass commands (recorded as lists, sent to Vulkan at Submit: objects.h).
//
// Render pass: the resources its bind groups and vertex/index buffers use are gathered while it is recorded
// (RenderPassCmd::uses); their barriers go before vkCmdBeginRendering. Bind groups and immediates are bound at the
// next draw (PassState::flush). The viewport is flipped (negative height) as Dawn's Vulkan backend does: WebGPU's
// clip space has y up.
// Compute pass: the barriers of the bound groups go before each dispatch.
#include <algorithm>
#include <cstring>

#include "core.h"
#include "objects.h"

using namespace r2vk;

namespace {

void bindGroup(PassState* s, uint32_t index, WGPUBindGroupImpl* group, size_t count, const uint32_t* offsets) {
    if (index >= 4) return;
    PassState::Group& g = s->groups[index];
    g.group = group;
    g.offsets.assign(offsets, offsets + count);
    g.dirty = true;
}

void setImmediates(PassState* s, uint32_t offset, const std::vector<uint8_t>& data) {
    if (offset + data.size() > sizeof s->immediates) return;
    std::memcpy(s->immediates + offset, data.data(), data.size());
    s->immediateEnd = std::max<uint32_t>(s->immediateEnd, offset + uint32_t(data.size()));
    s->immediatesDirty = true;
}

}  // namespace

// --- render pass -----------------------------------------------------------------------------------------------

#define PASS(encoder) (encoder)->pass
#define KEEP(encoder, object) (encoder)->encoder->keep.emplace_back(object)

void wgpuRenderPassEncoderSetPipeline(WGPURenderPassEncoder encoder, WGPURenderPipeline pipeline) {
    KEEP(encoder, pipeline);
    PassState* s = &PASS(encoder)->state;
    PASS(encoder)->cmds.push_back([s, pipeline](VkCommandBuffer cb) {
        s->pipelineOk = pipeline->pipeline != VK_NULL_HANDLE;
        if (!s->pipelineOk) return;
        vk::CmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline->pipeline);
        s->layout = pipeline->layout.get();
        for (auto& g : s->groups) g.dirty = g.group != nullptr;  // (bound again against this layout)
        s->immediatesDirty = s->immediateEnd != 0;
    });
}

void wgpuRenderPassEncoderSetBindGroup(WGPURenderPassEncoder encoder, uint32_t groupIndex, WGPUBindGroup group,
                                       size_t dynamicOffsetCount, const uint32_t* dynamicOffsets) {
    if (!group) return;
    KEEP(encoder, group);
    PassState* s = &PASS(encoder)->state;
    std::vector<uint32_t> offsets(dynamicOffsets, dynamicOffsets + dynamicOffsetCount);
    PASS(encoder)->uses.push_back([group](std::vector<VkImageMemoryBarrier2>& images,
                                          std::vector<VkBufferMemoryBarrier2>& buffers) { group->use(images, buffers); });
    PASS(encoder)->cmds.push_back([s, groupIndex, group, offsets](VkCommandBuffer) {
        bindGroup(s, groupIndex, group, offsets.size(), offsets.data());
    });
}

void wgpuRenderPassEncoderSetVertexBuffer(WGPURenderPassEncoder encoder, uint32_t slot, WGPUBuffer buffer,
                                          uint64_t offset, uint64_t size) {
    if (!buffer) return;
    KEEP(encoder, buffer);
    PASS(encoder)->uses.push_back([buffer](std::vector<VkImageMemoryBarrier2>&, std::vector<VkBufferMemoryBarrier2>& b) {
        buffer->track.use(buffer->buffer, Use::Vertex, b);
    });
    PASS(encoder)->cmds.push_back([slot, buffer, offset](VkCommandBuffer cb) {
        const VkDeviceSize o = offset;
        vk::CmdBindVertexBuffers(cb, slot, 1, &buffer->buffer, &o);
    });
    (void)size;
}

void wgpuRenderPassEncoderSetIndexBuffer(WGPURenderPassEncoder encoder, WGPUBuffer buffer, WGPUIndexFormat format,
                                         uint64_t offset, uint64_t size) {
    if (!buffer) return;
    KEEP(encoder, buffer);
    PASS(encoder)->uses.push_back([buffer](std::vector<VkImageMemoryBarrier2>&, std::vector<VkBufferMemoryBarrier2>& b) {
        buffer->track.use(buffer->buffer, Use::Index, b);
    });
    const VkIndexType type = format == WGPUIndexFormat_Uint32 ? VK_INDEX_TYPE_UINT32 : VK_INDEX_TYPE_UINT16;
    PASS(encoder)->cmds.push_back([buffer, offset, type](VkCommandBuffer cb) {
        vk::CmdBindIndexBuffer(cb, buffer->buffer, offset, type);
    });
    (void)size;
}

void wgpuRenderPassEncoderSetViewport(WGPURenderPassEncoder encoder, float x, float y, float width, float height,
                                      float minDepth, float maxDepth) {
    PASS(encoder)->cmds.push_back([=](VkCommandBuffer cb) {
        const VkViewport v{x, y + height, width, -height, minDepth, maxDepth};
        vk::CmdSetViewport(cb, 0, 1, &v);
    });
}

void wgpuRenderPassEncoderSetScissorRect(WGPURenderPassEncoder encoder, uint32_t x, uint32_t y, uint32_t width,
                                         uint32_t height) {
    PASS(encoder)->cmds.push_back([=](VkCommandBuffer cb) {
        const VkRect2D r{{int32_t(x), int32_t(y)}, {width, height}};
        vk::CmdSetScissor(cb, 0, 1, &r);
    });
}

void wgpuRenderPassEncoderSetBlendConstant(WGPURenderPassEncoder encoder, const WGPUColor* color) {
    const float c[4] = {float(color->r), float(color->g), float(color->b), float(color->a)};
    PASS(encoder)->cmds.push_back([c0 = c[0], c1 = c[1], c2 = c[2], c3 = c[3]](VkCommandBuffer cb) {
        const float v[4] = {c0, c1, c2, c3};
        vk::CmdSetBlendConstants(cb, v);
    });
}

void wgpuRenderPassEncoderSetStencilReference(WGPURenderPassEncoder encoder, uint32_t reference) {
    PASS(encoder)->cmds.push_back([reference](VkCommandBuffer cb) {
        vk::CmdSetStencilReference(cb, VK_STENCIL_FACE_FRONT_AND_BACK, reference);
    });
}

void wgpuRenderPassEncoderSetImmediates(WGPURenderPassEncoder encoder, uint32_t offset, const void* data, size_t size) {
    PassState* s = &PASS(encoder)->state;
    std::vector<uint8_t> bytes(static_cast<const uint8_t*>(data), static_cast<const uint8_t*>(data) + size);
    PASS(encoder)->cmds.push_back([s, offset, bytes](VkCommandBuffer) { setImmediates(s, offset, bytes); });
}

void wgpuRenderPassEncoderDraw(WGPURenderPassEncoder encoder, uint32_t vertexCount, uint32_t instanceCount,
                               uint32_t firstVertex, uint32_t firstInstance) {
    PassState* s = &PASS(encoder)->state;
    PASS(encoder)->cmds.push_back([=](VkCommandBuffer cb) {
        if (!s->pipelineOk) return;
        s->flush(cb);
        vk::CmdDraw(cb, vertexCount, instanceCount, firstVertex, firstInstance);
    });
}

void wgpuRenderPassEncoderDrawIndexed(WGPURenderPassEncoder encoder, uint32_t indexCount, uint32_t instanceCount,
                                      uint32_t firstIndex, int32_t baseVertex, uint32_t firstInstance) {
    PassState* s = &PASS(encoder)->state;
    PASS(encoder)->cmds.push_back([=](VkCommandBuffer cb) {
        if (!s->pipelineOk) return;
        s->flush(cb);
        vk::CmdDrawIndexed(cb, indexCount, instanceCount, firstIndex, baseVertex, firstInstance);
    });
}

// Debug groups and markers: no VK_EXT_debug_utils on the console's RADV here; nothing to record
void wgpuRenderPassEncoderPushDebugGroup(WGPURenderPassEncoder, WGPUStringView) {}
void wgpuRenderPassEncoderPopDebugGroup(WGPURenderPassEncoder) {}
void wgpuRenderPassEncoderInsertDebugMarker(WGPURenderPassEncoder, WGPUStringView) {}

#undef PASS
#undef KEEP

// --- compute pass ----------------------------------------------------------------------------------------------

WGPUComputePassEncoder wgpuCommandEncoderBeginComputePass(WGPUCommandEncoder encoder,
                                                          const WGPUComputePassDescriptor*) {
    auto* p = new WGPUComputePassEncoderImpl;
    p->encoder = Ref<WGPUCommandEncoderImpl>(encoder);
    p->state = std::make_shared<PassState>();
    auto state = p->state;
    encoder->cmds.push_back([state](VkCommandBuffer) { state->reset(VK_PIPELINE_BIND_POINT_COMPUTE); });
    return p;
}

void wgpuComputePassEncoderSetPipeline(WGPUComputePassEncoder pass, WGPUComputePipeline pipeline) {
    pass->encoder->keep.emplace_back(pipeline);
    auto s = pass->state;
    pass->encoder->cmds.push_back([s, pipeline](VkCommandBuffer cb) {
        s->pipelineOk = pipeline->pipeline != VK_NULL_HANDLE;
        if (!s->pipelineOk) return;
        vk::CmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline->pipeline);
        s->layout = pipeline->layout.get();
        for (auto& g : s->groups) g.dirty = g.group != nullptr;
        s->immediatesDirty = s->immediateEnd != 0;
    });
}

void wgpuComputePassEncoderSetBindGroup(WGPUComputePassEncoder pass, uint32_t groupIndex, WGPUBindGroup group,
                                        size_t dynamicOffsetCount, const uint32_t* dynamicOffsets) {
    if (!group) return;
    pass->encoder->keep.emplace_back(group);
    auto s = pass->state;
    std::vector<uint32_t> offsets(dynamicOffsets, dynamicOffsets + dynamicOffsetCount);
    pass->encoder->cmds.push_back([s, groupIndex, group, offsets](VkCommandBuffer) {
        bindGroup(s.get(), groupIndex, group, offsets.size(), offsets.data());
    });
}

void wgpuComputePassEncoderDispatchWorkgroups(WGPUComputePassEncoder pass, uint32_t x, uint32_t y, uint32_t z) {
    auto s = pass->state;
    pass->encoder->cmds.push_back([s, x, y, z](VkCommandBuffer cb) {
        if (!s->pipelineOk) return;
        std::vector<VkImageMemoryBarrier2> images;
        std::vector<VkBufferMemoryBarrier2> buffers;
        for (auto& g : s->groups) {
            if (g.group) g.group->use(images, buffers);
        }
        barriers(cb, images, buffers);
        s->flush(cb);
        vk::CmdDispatch(cb, x, y, z);
    });
}

void wgpuComputePassEncoderEnd(WGPUComputePassEncoder pass) { pass->ended = true; }
