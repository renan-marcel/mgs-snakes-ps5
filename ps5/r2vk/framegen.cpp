// r2vk: frame generation (framegen.h).
#include "framegen.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "core.h"
#include "fg/fg_copy.spv.h"
#include "fg/fg_flow.spv.h"
#include "fg/fg_hdr.spv.h"
#include "fg/fg_luma.spv.h"
#include "fg/fg_median.spv.h"
#include "fg/fg_sharpen.spv.h"
#include "fg/fg_synth.spv.h"
#include "formats.h"

namespace r2vk {

namespace {

constexpr float kCut = 0.10f;  // the blocks' mean match error (brightness 0-1) over which two frames are a scene cut

uint32_t groups(uint32_t n, uint32_t size) { return (n + size - 1) / size; }

struct Push {
    float t;
    float cut;
};

}  // namespace

uint64_t submitAlone(WGPUDeviceImpl* device, VkCommandBuffer cb, const VkSemaphoreSubmitInfo* wait,
                     const VkSemaphoreSubmitInfo* signal, std::vector<Ref<RefCounted>> keep) {
    vk::EndCommandBuffer(cb);
    VkCommandBufferSubmitInfo commands{VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO};
    commands.commandBuffer = cb;
    VkSubmitInfo2 submit{VK_STRUCTURE_TYPE_SUBMIT_INFO_2};
    submit.waitSemaphoreInfoCount = wait ? 1 : 0;
    submit.pWaitSemaphoreInfos = wait;
    submit.commandBufferInfoCount = 1;
    submit.pCommandBufferInfos = &commands;
    submit.signalSemaphoreInfoCount = signal ? 1 : 0;
    submit.pSignalSemaphoreInfos = signal;
    VkFence fence = takeFence(device);
    const VkResult r = vk::QueueSubmit2(device->queue, 1, &submit, fence);
    if (r != VK_SUCCESS) error(device, WGPUErrorType_Internal, "vkQueueSubmit2 (display) %d", int(r));
    const uint64_t serial = ++device->submitted;
    WGPUDeviceImpl::InFlight flight{serial, fence, cb, std::move(keep), {}};
    device->inFlight.push_back(std::move(flight));
    return serial;
}

void fullBarrier(VkCommandBuffer cb) {
    VkMemoryBarrier2 m{VK_STRUCTURE_TYPE_MEMORY_BARRIER_2};
    m.srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    m.srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT;
    m.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    m.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
    VkDependencyInfo info{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
    info.memoryBarrierCount = 1;
    info.pMemoryBarriers = &m;
    vk::CmdPipelineBarrier2(cb, &info);
}

bool FrameGen::makeImage(Image& out, VkFormat format, uint32_t w, uint32_t h) {
    VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    info.imageType = VK_IMAGE_TYPE_2D;
    info.format = format;
    info.extent = {std::max(w, 1u), std::max(h, 1u), 1};
    info.mipLevels = 1;
    info.arrayLayers = 1;
    info.samples = VK_SAMPLE_COUNT_1_BIT;
    info.tiling = VK_IMAGE_TILING_OPTIMAL;
    info.usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                 VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    VmaAllocationCreateInfo alloc{};
    alloc.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
    if (vmaCreateImage(device_->vma, &info, &alloc, &out.image, &out.allocation, nullptr) != VK_SUCCESS) {
        out.image = VK_NULL_HANDLE;
        return false;
    }
    VkImageViewCreateInfo view{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    view.image = out.image;
    view.viewType = VK_IMAGE_VIEW_TYPE_2D;
    view.format = format;
    view.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    return vk::CreateImageView(device_->device, &view, nullptr, &out.view) == VK_SUCCESS;
}

VkPipeline FrameGen::makePipeline(const uint32_t* code, size_t bytes, VkPipelineLayout layout) {
    VkShaderModuleCreateInfo m{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    m.codeSize = bytes;
    m.pCode = code;
    VkShaderModule module = VK_NULL_HANDLE;
    if (vk::CreateShaderModule(device_->device, &m, nullptr, &module) != VK_SUCCESS) return VK_NULL_HANDLE;
    VkComputePipelineCreateInfo info{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
    info.stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
    info.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    info.stage.module = module;
    info.stage.pName = "main";
    info.layout = layout;
    VkPipeline p = VK_NULL_HANDLE;
    if (vk::CreateComputePipelines(device_->device, device_->pipelineCache, 1, &info, nullptr, &p) != VK_SUCCESS) {
        p = VK_NULL_HANDLE;
    }
    vk::DestroyShaderModule(device_->device, module, nullptr);
    return p;
}

FrameGen::FrameGen(WGPUDeviceImpl* device, uint32_t width, uint32_t height, const std::vector<WGPUTextureImpl*>& ring)
    : device_(device), width_(width), height_(height), ring_(ring) {
    VkDevice d = device->device;
    const uint32_t lw = groups(width, 4), lh = groups(height, 4), bw = groups(width, 16), bh = groups(height, 16);
    bool good = true;
    for (int i = 0; i < 2; i++) {
        good = good && makeImage(frames_[i], VK_FORMAT_R8G8B8A8_UNORM, width, height);
        good = good && makeImage(lumas_[i], VK_FORMAT_R32_SFLOAT, lw, lh);
    }
    good = good && makeImage(raw_, VK_FORMAT_R16G16B16A16_SFLOAT, bw, bh);
    good = good && makeImage(vectors_, VK_FORMAT_R16G16B16A16_SFLOAT, bw, bh);
    good = good && makeImage(made_, VK_FORMAT_R8G8B8A8_UNORM, width, height);
    good = good && makeImage(sharp_, VK_FORMAT_R8G8B8A8_UNORM, width, height);
    good = good && makeImage(hdr_, VK_FORMAT_R16G16B16A16_SFLOAT, width, height);  // (HDR10: PQ, 16 bits)
    {
        VkBufferCreateInfo b{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        b.size = 16;
        b.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        VmaAllocationCreateInfo alloc{};
        alloc.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
        good = good && vmaCreateBuffer(device->vma, &b, &alloc, &totals_, &totalsAllocation_, nullptr) == VK_SUCCESS;
    }
    for (WGPUTextureImpl* t : ring_) {
        VkImageViewCreateInfo view{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        view.image = t->image;
        view.viewType = VK_IMAGE_VIEW_TYPE_2D;
        view.format = formatInfo(t->format).vk;
        view.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        VkImageView v = VK_NULL_HANDLE;
        good = good && vk::CreateImageView(d, &view, nullptr, &v) == VK_SUCCESS;
        ringViews_.push_back(v);
    }
    {
        VkSamplerCreateInfo s{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
        s.magFilter = s.minFilter = VK_FILTER_LINEAR;
        s.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
        s.addressModeU = s.addressModeV = s.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        s.maxLod = 0.0f;
        good = good && vk::CreateSampler(d, &s, nullptr, &sampler_) == VK_SUCCESS;
    }
    auto layout = [&](std::vector<VkDescriptorType> types, VkDescriptorSetLayout& set, VkPipelineLayout& pipe) {
        std::vector<VkDescriptorSetLayoutBinding> b(types.size());
        for (size_t i = 0; i < types.size(); i++) {
            b[i].binding = uint32_t(i);
            b[i].descriptorType = types[i];
            b[i].descriptorCount = 1;
            b[i].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
        }
        VkDescriptorSetLayoutCreateInfo info{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        info.bindingCount = uint32_t(b.size());
        info.pBindings = b.data();
        good = good && vk::CreateDescriptorSetLayout(d, &info, nullptr, &set) == VK_SUCCESS;
        VkPushConstantRange push{VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(Push)};
        VkPipelineLayoutCreateInfo p{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        p.setLayoutCount = 1;
        p.pSetLayouts = &set;
        p.pushConstantRangeCount = 1;
        p.pPushConstantRanges = &push;
        good = good && vk::CreatePipelineLayout(d, &p, nullptr, &pipe) == VK_SUCCESS;
    };
    constexpr VkDescriptorType kSampled = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    constexpr VkDescriptorType kStorage = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
    constexpr VkDescriptorType kBuffer = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    layout({kSampled, kStorage}, twoLayout_, two_);
    layout({kSampled, kSampled, kStorage, kBuffer}, flowLayout_, flow_);
    layout({kSampled, kSampled, kSampled, kBuffer, kStorage}, synthLayout_, synth_);
    if (!good) {
        log("framegen: images or layouts not made (%ux%u)", width, height);
        return;
    }
    copyPipe_ = makePipeline(fg_copy_spv, sizeof fg_copy_spv, two_);
    lumaPipe_ = makePipeline(fg_luma_spv, sizeof fg_luma_spv, two_);
    flowPipe_ = makePipeline(fg_flow_spv, sizeof fg_flow_spv, flow_);
    medianPipe_ = makePipeline(fg_median_spv, sizeof fg_median_spv, two_);
    synthPipe_ = makePipeline(fg_synth_spv, sizeof fg_synth_spv, synth_);
    sharpPipe_ = makePipeline(fg_sharpen_spv, sizeof fg_sharpen_spv, two_);
    hdrPipe_ = makePipeline(fg_hdr_spv, sizeof fg_hdr_spv, two_);
    if (!copyPipe_ || !lumaPipe_ || !flowPipe_ || !medianPipe_ || !synthPipe_ || !sharpPipe_ || !hdrPipe_) {
        log("framegen: pipelines not made");
        return;
    }

    const uint32_t sets = uint32_t(ring_.size()) * 4 + 2 + 2 + 1 + 2 + 3 + 4;  // (+ the HDR pass: ring, made, 2, sharp)
    const VkDescriptorPoolSize sizes[] = {{kSampled, sets * 3}, {kStorage, sets}, {kBuffer, sets}};
    VkDescriptorPoolCreateInfo pool{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    pool.maxSets = sets;
    pool.poolSizeCount = 3;
    pool.pPoolSizes = sizes;
    if (vk::CreateDescriptorPool(d, &pool, nullptr, &pool_) != VK_SUCCESS) {
        log("framegen: descriptor pool not made");
        return;
    }
    auto allocate = [&](VkDescriptorSetLayout l) {
        VkDescriptorSetAllocateInfo a{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        a.descriptorPool = pool_;
        a.descriptorSetCount = 1;
        a.pSetLayouts = &l;
        VkDescriptorSet s = VK_NULL_HANDLE;
        vk::AllocateDescriptorSets(d, &a, &s);
        return s;
    };
    // (writes: a sampled view in the given layout, a storage view in GENERAL, the totals buffer)
    struct Item {
        VkDescriptorType type;
        VkImageView view;
        VkImageLayout layout;
    };
    auto write = [&](VkDescriptorSet s, std::vector<Item> items) {
        std::vector<VkDescriptorImageInfo> images(items.size());
        VkDescriptorBufferInfo buffer{totals_, 0, VK_WHOLE_SIZE};
        std::vector<VkWriteDescriptorSet> w(items.size());
        for (size_t i = 0; i < items.size(); i++) {
            w[i] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
            w[i].dstSet = s;
            w[i].dstBinding = uint32_t(i);
            w[i].descriptorCount = 1;
            w[i].descriptorType = items[i].type;
            if (items[i].type == kBuffer) {
                w[i].pBufferInfo = &buffer;
            } else {
                images[i] = {items[i].type == kSampled ? sampler_ : VK_NULL_HANDLE, items[i].view, items[i].layout};
                w[i].pImageInfo = &images[i];
            }
        }
        vk::UpdateDescriptorSets(d, uint32_t(w.size()), w.data(), 0, nullptr);
    };
    constexpr VkImageLayout G = VK_IMAGE_LAYOUT_GENERAL;
    for (size_t r = 0; r < ring_.size(); r++) {
        for (int slot = 0; slot < 2; slot++) {
            VkDescriptorSet s = allocate(twoLayout_);
            write(s, {{kSampled, ringViews_[r], VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
                      {kStorage, frames_[slot].view, G}});
            copySets_.push_back(s);
        }
    }
    for (int slot = 0; slot < 2; slot++) {
        lumaSets_[slot] = allocate(twoLayout_);
        write(lumaSets_[slot], {{kSampled, frames_[slot].view, G}, {kStorage, lumas_[slot].view, G}});
        flowSets_[slot] = allocate(flowLayout_);  // (slot: the newest)
        write(flowSets_[slot], {{kSampled, lumas_[1 - slot].view, G},
                                {kSampled, lumas_[slot].view, G},
                                {kStorage, raw_.view, G},
                                {kBuffer, VK_NULL_HANDLE, G}});
        synthSets_[slot] = allocate(synthLayout_);
        write(synthSets_[slot], {{kSampled, frames_[1 - slot].view, G},
                                 {kSampled, frames_[slot].view, G},
                                 {kSampled, vectors_.view, G},
                                 {kBuffer, VK_NULL_HANDLE, G},
                                 {kStorage, made_.view, G}});
    }
    medianSet_ = allocate(twoLayout_);
    write(medianSet_, {{kSampled, raw_.view, G}, {kStorage, vectors_.view, G}});
    sharpMadeSet_ = allocate(twoLayout_);
    write(sharpMadeSet_, {{kSampled, made_.view, G}, {kStorage, sharp_.view, G}});
    for (int slot = 0; slot < 2; slot++) {
        sharpFrameSets_[slot] = allocate(twoLayout_);
        write(sharpFrameSets_[slot], {{kSampled, frames_[slot].view, G}, {kStorage, sharp_.view, G}});
    }
    for (size_t r = 0; r < ring_.size(); r++) {
        VkDescriptorSet s = allocate(twoLayout_);
        write(s, {{kSampled, ringViews_[r], VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}, {kStorage, sharp_.view, G}});
        sharpRingSets_.push_back(s);
    }
    hdrMadeSet_ = allocate(twoLayout_);
    write(hdrMadeSet_, {{kSampled, made_.view, G}, {kStorage, hdr_.view, G}});
    hdrSharpSet_ = allocate(twoLayout_);
    write(hdrSharpSet_, {{kSampled, sharp_.view, G}, {kStorage, hdr_.view, G}});
    for (int slot = 0; slot < 2; slot++) {
        hdrFrameSets_[slot] = allocate(twoLayout_);
        write(hdrFrameSets_[slot], {{kSampled, frames_[slot].view, G}, {kStorage, hdr_.view, G}});
    }
    for (size_t r = 0; r < ring_.size(); r++) {
        VkDescriptorSet s = allocate(twoLayout_);
        write(s, {{kSampled, ringViews_[r], VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}, {kStorage, hdr_.view, G}});
        hdrRingSets_.push_back(s);
    }
    ok_ = true;
    log("framegen: ready, %ux%u (luma %ux%u, %ux%u blocks)", width, height, lw, lh, bw, bh);
}

FrameGen::~FrameGen() {
    waitSerial(device_, device_->submitted, UINT64_MAX);
    VkDevice d = device_->device;
    for (VkPipeline p : {copyPipe_, lumaPipe_, flowPipe_, medianPipe_, synthPipe_, sharpPipe_, hdrPipe_}) {
        if (p) vk::DestroyPipeline(d, p, nullptr);
    }
    if (pool_) vk::DestroyDescriptorPool(d, pool_, nullptr);
    for (VkPipelineLayout l : {two_, flow_, synth_}) {
        if (l) vk::DestroyPipelineLayout(d, l, nullptr);
    }
    for (VkDescriptorSetLayout l : {twoLayout_, flowLayout_, synthLayout_}) {
        if (l) vk::DestroyDescriptorSetLayout(d, l, nullptr);
    }
    if (sampler_) vk::DestroySampler(d, sampler_, nullptr);
    for (VkImageView v : ringViews_) {
        if (v) vk::DestroyImageView(d, v, nullptr);
    }
    for (Image* i : {&frames_[0], &frames_[1], &lumas_[0], &lumas_[1], &raw_, &vectors_, &made_, &sharp_, &hdr_}) {
        if (i->view) vk::DestroyImageView(d, i->view, nullptr);
        if (i->image) vmaDestroyImage(device_->vma, i->image, i->allocation);
    }
    if (totals_) vmaDestroyBuffer(device_->vma, totals_, totalsAllocation_);
}

void FrameGen::initLayouts(VkCommandBuffer cb) {
    if (!fresh_) return;
    fresh_ = false;
    std::vector<VkImageMemoryBarrier2> b;
    for (Image* i : {&frames_[0], &frames_[1], &lumas_[0], &lumas_[1], &raw_, &vectors_, &made_, &sharp_, &hdr_}) {
        VkImageMemoryBarrier2 m{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
        m.srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
        m.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
        m.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
        m.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        m.newLayout = VK_IMAGE_LAYOUT_GENERAL;
        m.srcQueueFamilyIndex = m.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        m.image = i->image;
        m.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        b.push_back(m);
    }
    VkDependencyInfo info{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
    info.imageMemoryBarrierCount = uint32_t(b.size());
    info.pImageMemoryBarriers = b.data();
    vk::CmdPipelineBarrier2(cb, &info);
}

void FrameGen::dispatch(VkCommandBuffer cb, VkPipeline p, VkPipelineLayout l, VkDescriptorSet s, uint32_t w,
                        uint32_t h, uint32_t gx, uint32_t gy) {
    vk::CmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, p);
    vk::CmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, l, 0, 1, &s, 0, nullptr);
    vk::CmdDispatch(cb, groups(w, gx), groups(h, gy), 1);
    fullBarrier(cb);
}

void FrameGen::lumaPass(VkCommandBuffer cb, int slot) {
    dispatch(cb, lumaPipe_, two_, lumaSets_[slot], groups(width_, 4), groups(height_, 4), 16, 8);
}

void FrameGen::vectorPass(VkCommandBuffer cb) {
    vk::CmdFillBuffer(cb, totals_, 0, VK_WHOLE_SIZE, 0);
    fullBarrier(cb);
    const uint32_t bw = groups(width_, 16), bh = groups(height_, 16);
    dispatch(cb, flowPipe_, flow_, flowSets_[cur_], bw, bh, 8, 8);
    dispatch(cb, medianPipe_, two_, medianSet_, bw, bh, 8, 8);
}

void FrameGen::ingest(VkCommandBuffer cb, size_t ring) {
    initLayouts(cb);
    WGPUTextureImpl* game = ring_[ring];
    std::vector<VkImageMemoryBarrier2> b;
    game->track.use(game->image, {0, 1, 0, 1}, Use::Sampled, b);
    barriers(cb, b, {});
    const int slot = count_ == 0 ? cur_ : 1 - cur_;
    dispatch(cb, copyPipe_, two_, copySets_[ring * 2 + slot], width_, height_, 16, 8);
    lumaPass(cb, slot);
    cur_ = slot;
    if (count_ < 2) count_++;
    if (count_ >= 2) vectorPass(cb);
}

void FrameGen::make(VkCommandBuffer cb, float t) {
    const Push push{t, kCut};
    vk::CmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, synthPipe_);
    vk::CmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, synth_, 0, 1, &synthSets_[cur_], 0, nullptr);
    vk::CmdPushConstants(cb, synth_, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof push, &push);
    vk::CmdDispatch(cb, groups(width_, 16), groups(height_, 8), 1);
    fullBarrier(cb);
}

VkImage FrameGen::sharpen(VkCommandBuffer cb, Source source, size_t ring, float amount) {
    initLayouts(cb);
    VkDescriptorSet set = sharpMadeSet_;
    if (source == Source::Newest) set = sharpFrameSets_[cur_];
    if (source == Source::Ring) {
        if (ring >= ring_.size()) return VK_NULL_HANDLE;
        WGPUTextureImpl* game = ring_[ring];
        std::vector<VkImageMemoryBarrier2> b;
        game->track.use(game->image, {0, 1, 0, 1}, Use::Sampled, b);
        barriers(cb, b, {});
        set = sharpRingSets_[ring];
    }
    const Push push{amount, 0.0f};
    vk::CmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, sharpPipe_);
    vk::CmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, two_, 0, 1, &set, 0, nullptr);
    vk::CmdPushConstants(cb, two_, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof push, &push);
    vk::CmdDispatch(cb, groups(width_, 16), groups(height_, 8), 1);
    fullBarrier(cb);
    return sharp_.image;
}

VkImage FrameGen::hdr(VkCommandBuffer cb, Source source, size_t ring, float paperNits, float peakNits) {
    initLayouts(cb);
    VkDescriptorSet set = hdrMadeSet_;
    if (source == Source::Newest) set = hdrFrameSets_[cur_];
    if (source == Source::Sharp) set = hdrSharpSet_;
    if (source == Source::Ring) {
        if (ring >= ring_.size()) return VK_NULL_HANDLE;
        WGPUTextureImpl* game = ring_[ring];
        std::vector<VkImageMemoryBarrier2> b;
        game->track.use(game->image, {0, 1, 0, 1}, Use::Sampled, b);
        barriers(cb, b, {});
        set = hdrRingSets_[ring];
    }
    const Push push{paperNits, std::max(peakNits, paperNits)};
    vk::CmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, hdrPipe_);
    vk::CmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, two_, 0, 1, &set, 0, nullptr);
    vk::CmdPushConstants(cb, two_, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof push, &push);
    vk::CmdDispatch(cb, groups(width_, 16), groups(height_, 8), 1);
    fullBarrier(cb);
    return hdr_.image;
}

// --- the console self-test -------------------------------------------------------------------------------------

namespace {

// a grey level per 8x8 pixel cell (0.1-0.9), from a hash of the cell (negative cells too)
float cell(int x, int y, uint32_t seed) {
    const int cx = x >= 0 ? x / 8 : -((-x + 7) / 8), cy = y >= 0 ? y / 8 : -((-y + 7) / 8);
    uint32_t h = uint32_t(cx) * 0x9E3779B1u ^ uint32_t(cy) * 0x85EBCA77u ^ seed * 0xC2B2AE3Du;
    h ^= h >> 15;
    h *= 0x2C1B3C6Du;
    h ^= h >> 12;
    return 0.1f + 0.8f * float(h & 0xFFFF) / 65535.0f;
}

struct HostBuffer {
    VkBuffer buffer = VK_NULL_HANDLE;
    VmaAllocation allocation = nullptr;
    uint8_t* data = nullptr;
};

HostBuffer hostBuffer(WGPUDeviceImpl* device, size_t bytes) {
    HostBuffer h;
    VkBufferCreateInfo b{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    b.size = bytes;
    b.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    VmaAllocationCreateInfo alloc{};
    alloc.usage = VMA_MEMORY_USAGE_AUTO;
    alloc.flags = VMA_ALLOCATION_CREATE_MAPPED_BIT | VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT;
    VmaAllocationInfo got{};
    if (vmaCreateBuffer(device->vma, &b, &alloc, &h.buffer, &h.allocation, &got) == VK_SUCCESS) {
        h.data = static_cast<uint8_t*>(got.pMappedData);
    }
    return h;
}

}  // namespace

// A soft vertical edge (0.3 | 0.4 0.6 | 0.7 at the middle columns) sharpened at 1 and at 0: at 1 the two middle
// columns move apart (the edge steeper), at 0 the picture is unchanged.
void FrameGen::sharpenTest(WGPUDeviceImpl* device) {
    constexpr uint32_t W = 64, H = 16;
    const size_t bytes = size_t(W) * H * 4;
    auto level = [](uint32_t x) { return x < W / 2 - 1 ? 0.3f : x == W / 2 - 1 ? 0.4f : x == W / 2 ? 0.6f : 0.7f; };
    double step[2] = {0, 0}, change0 = 1;
    for (int pass = 0; pass < 2; pass++) {  // 0: amount 0; 1: amount 1
        FrameGen fg(device, W, H, {});
        HostBuffer up = hostBuffer(device, bytes), down = hostBuffer(device, bytes);
        if (!fg.ok() || !up.data || !down.data) {
            log("framegen self-test: sharpen FAILED (not made)");
            return;
        }
        for (uint32_t y = 0; y < H; y++) {
            for (uint32_t x = 0; x < W; x++) {
                for (int c = 0; c < 4; c++) {
                    up.data[(size_t(y) * W + x) * 4 + c] = c == 3 ? 255 : uint8_t(std::lround(level(x) * 255));
                }
            }
        }
        vmaFlushAllocation(device->vma, up.allocation, 0, VK_WHOLE_SIZE);
        VkCommandBuffer cb = beginCommands(device);
        fg.initLayouts(cb);
        VkBufferImageCopy region{};
        region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        region.imageExtent = {W, H, 1};
        vk::CmdCopyBufferToImage(cb, up.buffer, fg.frames_[0].image, VK_IMAGE_LAYOUT_GENERAL, 1, &region);
        fullBarrier(cb);
        fg.cur_ = 0;
        const VkImage out = fg.sharpen(cb, Source::Newest, 0, pass == 0 ? 0.0f : 1.0f);
        vk::CmdCopyImageToBuffer(cb, out, VK_IMAGE_LAYOUT_GENERAL, down.buffer, 1, &region);
        fullBarrier(cb);
        const uint64_t serial = submitAlone(device, cb, nullptr, nullptr, {});
        waitSerial(device, serial, UINT64_MAX);
        vmaInvalidateAllocation(device->vma, down.allocation, 0, VK_WHOLE_SIZE);
        const size_t row = size_t(H / 2) * W;
        step[pass] = (down.data[(row + W / 2) * 4] - down.data[(row + W / 2 - 1) * 4]) / 255.0;
        if (pass == 0) {
            double worst = 0;
            for (uint32_t x = 0; x < W; x++) worst = std::max(worst, std::fabs(down.data[(row + x) * 4] / 255.0 - level(x)));
            change0 = worst;
        }
        vmaDestroyBuffer(device->vma, up.buffer, up.allocation);
        vmaDestroyBuffer(device->vma, down.buffer, down.allocation);
    }
    const bool pass = change0 < 0.003 && step[1] > step[0] + 0.05;
    log("framegen self-test: sharpen %s (edge step %.3f at 0 -> %.3f at 1; largest change at 0: %.4f)",
        pass ? "ok" : "FAILED", step[0], step[1], change0);
}

void FrameGen::selfTest(WGPUDeviceImpl* device) {
    Lock big(bigLock());
    constexpr uint32_t W = 256, H = 128;
    const size_t bytes = size_t(W) * H * 4;
    sharpenTest(device);
    for (int test = 0; test < 2; test++) {  // 0: moved 8 px right; 1: an unrelated picture (a scene cut)
        FrameGen fg(device, W, H, {});
        HostBuffer up = hostBuffer(device, bytes * 2), down = hostBuffer(device, bytes);
        if (!fg.ok() || !up.data || !down.data) {
            log("framegen self-test: FAILED (not made)");
            return;
        }
        for (uint32_t y = 0; y < H; y++) {
            for (uint32_t x = 0; x < W; x++) {
                const float a = cell(int(x), int(y), 1);
                const float b = test == 0 ? cell(int(x) - 8, int(y), 1) : cell(int(x), int(y), 2);
                for (int c = 0; c < 4; c++) {
                    up.data[(size_t(y) * W + x) * 4 + c] = c == 3 ? 255 : uint8_t(std::lround(a * 255));
                    up.data[bytes + (size_t(y) * W + x) * 4 + c] = c == 3 ? 255 : uint8_t(std::lround(b * 255));
                }
            }
        }
        vmaFlushAllocation(device->vma, up.allocation, 0, VK_WHOLE_SIZE);
        VkCommandBuffer cb = beginCommands(device);
        fg.initLayouts(cb);
        VkBufferImageCopy region{};
        region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        region.imageExtent = {W, H, 1};
        vk::CmdCopyBufferToImage(cb, up.buffer, fg.frames_[0].image, VK_IMAGE_LAYOUT_GENERAL, 1, &region);
        region.bufferOffset = bytes;
        vk::CmdCopyBufferToImage(cb, up.buffer, fg.frames_[1].image, VK_IMAGE_LAYOUT_GENERAL, 1, &region);
        fullBarrier(cb);
        fg.lumaPass(cb, 0);
        fg.lumaPass(cb, 1);
        fg.cur_ = 1;
        fg.count_ = 2;
        fg.vectorPass(cb);
        fg.make(cb, 0.5f);
        region.bufferOffset = 0;
        vk::CmdCopyImageToBuffer(cb, fg.made_.image, VK_IMAGE_LAYOUT_GENERAL, down.buffer, 1, &region);
        fullBarrier(cb);
        const uint64_t serial = submitAlone(device, cb, nullptr, nullptr, {});
        waitSerial(device, serial, UINT64_MAX);
        vmaInvalidateAllocation(device->vma, down.allocation, 0, VK_WHOLE_SIZE);
        // mean difference (0-1) over the inside (32 px from the edges) against the expected picture
        auto differs = [&](auto expected) {
            double sum = 0;
            size_t n = 0;
            for (uint32_t y = 32; y < H - 32; y++) {
                for (uint32_t x = 32; x < W - 32; x++) {
                    sum += std::fabs(down.data[(size_t(y) * W + x) * 4] / 255.0 - expected(int(x), int(y)));
                    n++;
                }
            }
            return sum / double(n);
        };
        if (test == 0) {
            int best = -1;
            double bestError = 1e9;
            for (int s = 0; s <= 8; s++) {
                const double e = differs([s](int x, int y) { return cell(x - s, y, 1); });
                if (e < bestError) bestError = e, best = s;
            }
            const bool pass = best >= 3 && best <= 5 && bestError < 0.03;
            log("framegen self-test: shift %s (the made frame is the pattern moved %d px, error %.4f; 4 expected)",
                pass ? "ok" : "FAILED", best, bestError);
        } else {
            const double e = differs([](int x, int y) { return cell(x, y, 2); });
            log("framegen self-test: cut %s (difference from the new picture %.4f)", e < 0.01 ? "ok" : "FAILED", e);
        }
        vmaDestroyBuffer(device->vma, up.buffer, up.allocation);
        vmaDestroyBuffer(device->vma, down.buffer, down.allocation);
    }
}

}  // namespace r2vk
