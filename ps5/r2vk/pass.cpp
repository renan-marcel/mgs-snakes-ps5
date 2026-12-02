// r2vk: render pass and compute pass commands (recorded as lists, sent to Vulkan at Submit: objects.h).
//
// Render pass: the resources its bind groups and vertex/index buffers use are gathered while it is recorded
// (RenderPassCmd::groupUses, bufferUses: once per pass); their barriers go before vkCmdBeginRendering. Bind groups and immediates are bound at the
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
    g.offsetCount = uint32_t(std::min<size_t>(count, PassState::kMaxOffsets));
    if (g.offsetCount) std::memcpy(g.offsets, offsets, g.offsetCount * sizeof(uint32_t));
    g.dirty = true;
}

void setImmediates(PassState* s, uint32_t offset, const uint8_t* data, size_t size) {
    if (offset + size > sizeof s->immediates) return;
    std::memcpy(s->immediates + offset, data, size);
    s->immediateEnd = std::max<uint32_t>(s->immediateEnd, offset + uint32_t(size));
    s->immediatesDirty = true;
}

// The encoder's keep list, without the same object twice in a row (a pass binds the same pipeline and groups often)
void keep(WGPUCommandEncoderImpl* e, RefCounted* object) {
    if (!e->keep.empty() && e->keep.back().get() == object) return;
    e->keep.emplace_back(object);
}

RenderCmd& push(RenderPassCmd* pass, RenderCmd::Op op) {
    RenderCmd& c = pass->cmds.emplace_back();
    c.op = op;
    return c;
}

}  // namespace

// --- render pass -----------------------------------------------------------------------------------------------
// Recorded as plain RenderCmd entries (objects.h), replayed by replayRenderCmds below (from recordRenderPass).

void wgpuRenderPassEncoderSetPipeline(WGPURenderPassEncoder encoder, WGPURenderPipeline pipeline) {
    keep(encoder->encoder.get(), pipeline);
    push(encoder->pass.get(), RenderCmd::Op::Pipeline).object = pipeline;
}

void wgpuRenderPassEncoderSetBindGroup(WGPURenderPassEncoder encoder, uint32_t groupIndex, WGPUBindGroup group,
                                       size_t dynamicOffsetCount, const uint32_t* dynamicOffsets) {
    if (!group) return;
    RenderPassCmd* pass = encoder->pass.get();
    keep(encoder->encoder.get(), group);
    if (group->usedByPass.exchange(pass->id, std::memory_order_relaxed) != pass->id) pass->groupUses.push_back(group);
    RenderCmd& c = push(pass, RenderCmd::Op::BindGroup);
    c.object = group;
    c.u[0] = groupIndex;
    c.u[1] = uint32_t(pass->extra.size());
    c.n = uint32_t(dynamicOffsetCount);
    pass->extra.insert(pass->extra.end(), dynamicOffsets, dynamicOffsets + dynamicOffsetCount);
}

void wgpuRenderPassEncoderSetVertexBuffer(WGPURenderPassEncoder encoder, uint32_t slot, WGPUBuffer buffer,
                                          uint64_t offset, uint64_t size) {
    if (!buffer) return;
    RenderPassCmd* pass = encoder->pass.get();
    keep(encoder->encoder.get(), buffer);
    if (buffer->usedAsVertex.exchange(pass->id, std::memory_order_relaxed) != pass->id) {
        pass->bufferUses.push_back({buffer, Use::Vertex});
    }
    RenderCmd& c = push(pass, RenderCmd::Op::VertexBuffer);
    c.object = buffer;
    c.u[0] = slot;
    c.q[1] = offset;
    (void)size;
}

void wgpuRenderPassEncoderSetIndexBuffer(WGPURenderPassEncoder encoder, WGPUBuffer buffer, WGPUIndexFormat format,
                                         uint64_t offset, uint64_t size) {
    if (!buffer) return;
    RenderPassCmd* pass = encoder->pass.get();
    keep(encoder->encoder.get(), buffer);
    if (buffer->usedAsIndex.exchange(pass->id, std::memory_order_relaxed) != pass->id) {
        pass->bufferUses.push_back({buffer, Use::Index});
    }
    RenderCmd& c = push(pass, RenderCmd::Op::IndexBuffer);
    c.object = buffer;
    c.u[0] = format == WGPUIndexFormat_Uint32 ? VK_INDEX_TYPE_UINT32 : VK_INDEX_TYPE_UINT16;
    c.q[1] = offset;
    (void)size;
}

void wgpuRenderPassEncoderSetViewport(WGPURenderPassEncoder encoder, float x, float y, float width, float height,
                                      float minDepth, float maxDepth) {
    RenderCmd& c = push(encoder->pass.get(), RenderCmd::Op::Viewport);
    c.f[0] = x, c.f[1] = y, c.f[2] = width, c.f[3] = height, c.f[4] = minDepth, c.f[5] = maxDepth;
}

void wgpuRenderPassEncoderSetScissorRect(WGPURenderPassEncoder encoder, uint32_t x, uint32_t y, uint32_t width,
                                         uint32_t height) {
    RenderCmd& c = push(encoder->pass.get(), RenderCmd::Op::Scissor);
    c.u[0] = x, c.u[1] = y, c.u[2] = width, c.u[3] = height;
}

void wgpuRenderPassEncoderSetBlendConstant(WGPURenderPassEncoder encoder, const WGPUColor* color) {
    RenderCmd& c = push(encoder->pass.get(), RenderCmd::Op::Blend);
    c.f[0] = float(color->r), c.f[1] = float(color->g), c.f[2] = float(color->b), c.f[3] = float(color->a);
}

void wgpuRenderPassEncoderSetStencilReference(WGPURenderPassEncoder encoder, uint32_t reference) {
    push(encoder->pass.get(), RenderCmd::Op::StencilRef).u[0] = reference;
}

void wgpuRenderPassEncoderSetImmediates(WGPURenderPassEncoder encoder, uint32_t offset, const void* data, size_t size) {
    RenderPassCmd* pass = encoder->pass.get();
    RenderCmd& c = push(pass, RenderCmd::Op::Immediates);
    c.u[0] = offset;
    c.u[1] = uint32_t(pass->extra.size());
    c.n = uint32_t(size);
    pass->extra.resize(pass->extra.size() + (size + 3) / 4);
    if (size) std::memcpy(pass->extra.data() + c.u[1], data, size);
}

void wgpuRenderPassEncoderDraw(WGPURenderPassEncoder encoder, uint32_t vertexCount, uint32_t instanceCount,
                               uint32_t firstVertex, uint32_t firstInstance) {
    RenderCmd& c = push(encoder->pass.get(), RenderCmd::Op::Draw);
    c.u[0] = vertexCount, c.u[1] = instanceCount, c.u[2] = firstVertex, c.u[3] = firstInstance;
}

void wgpuRenderPassEncoderDrawIndexed(WGPURenderPassEncoder encoder, uint32_t indexCount, uint32_t instanceCount,
                                      uint32_t firstIndex, int32_t baseVertex, uint32_t firstInstance) {
    RenderCmd& c = push(encoder->pass.get(), RenderCmd::Op::DrawIndexed);
    c.u[0] = indexCount, c.u[1] = instanceCount, c.u[2] = firstIndex, c.u[3] = uint32_t(baseVertex);
    c.u[4] = firstInstance;
}

// Debug groups and markers: no VK_EXT_debug_utils on the console's RADV here; nothing to record
void wgpuRenderPassEncoderPushDebugGroup(WGPURenderPassEncoder, WGPUStringView) {}
void wgpuRenderPassEncoderPopDebugGroup(WGPURenderPassEncoder) {}
void wgpuRenderPassEncoderInsertDebugMarker(WGPURenderPassEncoder, WGPUStringView) {}

namespace r2vk {

// The commands of a pass into Vulkan (recordRenderPass, inside vkCmdBeginRendering)
void replayRenderCmds(VkCommandBuffer cb, RenderPassCmd& pass) {
    PassState* s = &pass.state;
    for (const RenderCmd& c : pass.cmds) {
        switch (c.op) {
        case RenderCmd::Op::Pipeline: {
            auto* pipeline = static_cast<WGPURenderPipelineImpl*>(c.object);
            s->pipelineOk = pipeline->pipeline != VK_NULL_HANDLE;
            if (!s->pipelineOk) break;
            vk::CmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline->pipeline);
            s->layout = pipeline->layout.get();
            for (auto& g : s->groups) g.dirty = g.group != nullptr;  // (bound again against this layout)
            s->immediatesDirty = s->immediateEnd != 0;
            break;
        }
        case RenderCmd::Op::BindGroup:
            bindGroup(s, c.u[0], static_cast<WGPUBindGroupImpl*>(c.object), c.n, pass.extra.data() + c.u[1]);
            break;
        case RenderCmd::Op::VertexBuffer: {
            const VkDeviceSize o = c.q[1];
            vk::CmdBindVertexBuffers(cb, c.u[0], 1, &static_cast<WGPUBufferImpl*>(c.object)->buffer, &o);
            break;
        }
        case RenderCmd::Op::IndexBuffer:
            vk::CmdBindIndexBuffer(cb, static_cast<WGPUBufferImpl*>(c.object)->buffer, c.q[1], VkIndexType(c.u[0]));
            break;
        case RenderCmd::Op::Viewport: {
            const VkViewport v{c.f[0], c.f[1] + c.f[3], c.f[2], -c.f[3], c.f[4], c.f[5]};
            vk::CmdSetViewport(cb, 0, 1, &v);
            break;
        }
        case RenderCmd::Op::Scissor: {
            const VkRect2D r{{int32_t(c.u[0]), int32_t(c.u[1])}, {c.u[2], c.u[3]}};
            vk::CmdSetScissor(cb, 0, 1, &r);
            break;
        }
        case RenderCmd::Op::Blend:
            vk::CmdSetBlendConstants(cb, c.f);
            break;
        case RenderCmd::Op::StencilRef:
            vk::CmdSetStencilReference(cb, VK_STENCIL_FACE_FRONT_AND_BACK, c.u[0]);
            break;
        case RenderCmd::Op::Immediates:
            setImmediates(s, c.u[0], reinterpret_cast<const uint8_t*>(pass.extra.data() + c.u[1]), c.n);
            break;
        case RenderCmd::Op::Draw:
            if (!s->pipelineOk) break;
            s->flush(cb);
            vk::CmdDraw(cb, c.u[0], c.u[1], c.u[2], c.u[3]);
            break;
        case RenderCmd::Op::DrawIndexed:
            if (!s->pipelineOk) break;
            s->flush(cb);
            vk::CmdDrawIndexed(cb, c.u[0], c.u[1], c.u[2], int32_t(c.u[3]), c.u[4]);
            break;
        }
    }
}

}  // namespace r2vk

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
