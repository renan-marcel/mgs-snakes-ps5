// r2vk: command encoders and render passes (kept as lists, recorded into Vulkan at Submit: objects.h).
#include <algorithm>

#include "core.h"
#include "objects.h"

using namespace r2vk;

namespace {

VkAttachmentLoadOp loadOp(WGPULoadOp op) {
    switch (op) {
    case WGPULoadOp_Clear: return VK_ATTACHMENT_LOAD_OP_CLEAR;
    case WGPULoadOp_Load: return VK_ATTACHMENT_LOAD_OP_LOAD;
    default: return VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    }
}

VkAttachmentStoreOp storeOp(WGPUStoreOp op) {
    return op == WGPUStoreOp_Store ? VK_ATTACHMENT_STORE_OP_STORE : VK_ATTACHMENT_STORE_OP_DONT_CARE;
}

VkExtent2D mipExtent(const WGPUTextureViewImpl* v) {
    const uint32_t m = v->range.baseMip;
    return {std::max(1u, v->texture->width >> m), std::max(1u, v->texture->height >> m)};
}

void trackView(WGPUTextureViewImpl* v, Use use, std::vector<VkImageMemoryBarrier2>& out) {
    v->texture->track.use(v->texture->image, v->range, use, out);
}

}  // namespace

namespace r2vk {

void recordRenderPass(VkCommandBuffer cb, RenderPassCmd& pass) {
    std::vector<VkImageMemoryBarrier2> images;
    std::vector<VkBufferMemoryBarrier2> buffers;
    for (WGPUBindGroupImpl* g : pass.groupUses) g->use(images, buffers);  // (sampled textures, buffers read: before
    for (const RenderPassCmd::BufferUse& b : pass.bufferUses) {            //  the targets)
        b.buffer->track.use(b.buffer->buffer, b.use, buffers);
    }
    for (auto& c : pass.colors) {
        trackView(c.view.get(), Use::Color, images);
        if (c.resolve) trackView(c.resolve.get(), Use::Color, images);
    }
    if (pass.depth) {
        trackView(pass.depth->view.get(), pass.depth->depthReadOnly && pass.depth->stencilReadOnly ? Use::DepthRead
                                                                                                  : Use::DepthWrite,
                  images);
    }
    barriers(cb, images, buffers);

    std::vector<VkRenderingAttachmentInfo> colors;
    VkExtent2D extent{0, 0};
    for (auto& c : pass.colors) {
        VkRenderingAttachmentInfo a{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        a.imageView = c.view->view;
        a.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        a.loadOp = loadOp(c.load);
        a.storeOp = storeOp(c.store);
        a.clearValue.color.float32[0] = float(c.clear.r);
        a.clearValue.color.float32[1] = float(c.clear.g);
        a.clearValue.color.float32[2] = float(c.clear.b);
        a.clearValue.color.float32[3] = float(c.clear.a);
        if (c.resolve) {
            a.resolveMode = VK_RESOLVE_MODE_AVERAGE_BIT;
            a.resolveImageView = c.resolve->view;
            a.resolveImageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        }
        colors.push_back(a);
        if (extent.width == 0) extent = mipExtent(c.view.get());
    }
    VkRenderingAttachmentInfo depth{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    VkRenderingAttachmentInfo stencil{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    bool hasDepth = false, hasStencil = false;
    if (pass.depth) {
        const DepthTarget& d = *pass.depth;
        const FormatInfo& f = formatInfo(d.view->format);
        const VkImageLayout layout = d.depthReadOnly && d.stencilReadOnly ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL
                                                                          : VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        if (f.depth) {
            hasDepth = true;
            depth.imageView = d.view->view;
            depth.imageLayout = layout;
            depth.loadOp = d.depthReadOnly ? VK_ATTACHMENT_LOAD_OP_LOAD : loadOp(d.depthLoad);
            depth.storeOp = d.depthReadOnly ? VK_ATTACHMENT_STORE_OP_STORE : storeOp(d.depthStore);
            depth.clearValue.depthStencil.depth = d.depthClear;
        }
        if (f.stencil) {
            hasStencil = true;
            stencil.imageView = d.view->view;
            stencil.imageLayout = layout;
            stencil.loadOp = d.stencilReadOnly ? VK_ATTACHMENT_LOAD_OP_LOAD : loadOp(d.stencilLoad);
            stencil.storeOp = d.stencilReadOnly ? VK_ATTACHMENT_STORE_OP_STORE : storeOp(d.stencilStore);
            stencil.clearValue.depthStencil.stencil = d.stencilClear;
        }
        if (extent.width == 0) extent = mipExtent(d.view.get());
    }
    VkRenderingInfo info{VK_STRUCTURE_TYPE_RENDERING_INFO};
    info.renderArea = {{0, 0}, extent};
    info.layerCount = 1;
    info.colorAttachmentCount = uint32_t(colors.size());
    info.pColorAttachments = colors.data();
    info.pDepthAttachment = hasDepth ? &depth : nullptr;
    info.pStencilAttachment = hasStencil ? &stencil : nullptr;
    vk::CmdBeginRendering(cb, &info);
    // WebGPU's defaults at the start of a pass: the whole target, blend constant 0, stencil reference 0
    pass.state.reset(VK_PIPELINE_BIND_POINT_GRAPHICS);
    const VkViewport viewport{0, float(extent.height), float(extent.width), -float(extent.height), 0.0f, 1.0f};
    vk::CmdSetViewport(cb, 0, 1, &viewport);
    const VkRect2D scissor{{0, 0}, extent};
    vk::CmdSetScissor(cb, 0, 1, &scissor);
    const float zero[4] = {0, 0, 0, 0};
    vk::CmdSetBlendConstants(cb, zero);
    vk::CmdSetStencilReference(cb, VK_STENCIL_FACE_FRONT_AND_BACK, 0);
    replayRenderCmds(cb, pass);
    vk::CmdEndRendering(cb);
}

}  // namespace r2vk

WGPUCommandEncoder wgpuDeviceCreateCommandEncoder(WGPUDevice device, const WGPUCommandEncoderDescriptor*) {
    auto* e = new WGPUCommandEncoderImpl;
    e->device = device;
    return e;
}

WGPURenderPassEncoder wgpuCommandEncoderBeginRenderPass(WGPUCommandEncoder encoder,
                                                        const WGPURenderPassDescriptor* descriptor) {
    static std::atomic<uint64_t> passes{0};
    auto pass = std::make_shared<RenderPassCmd>();
    pass->id = ++passes;
    for (size_t i = 0; i < descriptor->colorAttachmentCount; i++) {
        const WGPURenderPassColorAttachment& c = descriptor->colorAttachments[i];
        if (!c.view) continue;
        pass->colors.push_back({Ref<WGPUTextureViewImpl>(c.view), Ref<WGPUTextureViewImpl>(c.resolveTarget), c.loadOp,
                                c.storeOp, c.clearValue});
    }
    if (const WGPURenderPassDepthStencilAttachment* d = descriptor->depthStencilAttachment) {
        pass->depth = DepthTarget{Ref<WGPUTextureViewImpl>(d->view), d->depthLoadOp, d->stencilLoadOp,
                                  d->depthStoreOp, d->stencilStoreOp, d->depthClearValue, d->stencilClearValue,
                                  bool(d->depthReadOnly), bool(d->stencilReadOnly)};
    }
    encoder->cmds.push_back([pass](VkCommandBuffer cb) { recordRenderPass(cb, *pass); });
    auto* p = new WGPURenderPassEncoderImpl;
    p->encoder = Ref<WGPUCommandEncoderImpl>(encoder);
    p->pass = std::move(pass);
    return p;
}

void wgpuRenderPassEncoderEnd(WGPURenderPassEncoder pass) { pass->ended = true; }

WGPUCommandBuffer wgpuCommandEncoderFinish(WGPUCommandEncoder encoder, const WGPUCommandBufferDescriptor*) {
    auto* c = new WGPUCommandBufferImpl;
    c->device = encoder->device;
    c->cmds = std::move(encoder->cmds);
    c->keep = std::move(encoder->keep);
    encoder->cmds.clear();
    encoder->keep.clear();
    encoder->finished = true;
    return c;
}
