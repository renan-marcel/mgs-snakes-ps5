// r2vk: bind group layouts, pipeline layouts, bind groups (descriptor sets from the PoolSet's pools), and the
// pass state that binds them at draw or dispatch time.
#include <algorithm>
#include <cstring>

#include "core.h"
#include "objects.h"

using namespace r2vk;

namespace {

VkShaderStageFlags stages(WGPUShaderStage s) {
    VkShaderStageFlags f = 0;
    if (s & WGPUShaderStage_Vertex) f |= VK_SHADER_STAGE_VERTEX_BIT;
    if (s & WGPUShaderStage_Fragment) f |= VK_SHADER_STAGE_FRAGMENT_BIT;
    if (s & WGPUShaderStage_Compute) f |= VK_SHADER_STAGE_COMPUTE_BIT;
    return f;
}

DescriptorKind kindOf(VkDescriptorType t) {
    switch (t) {
    case VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER: return DescriptorKind::Uniform;
    case VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC: return DescriptorKind::UniformDynamic;
    case VK_DESCRIPTOR_TYPE_STORAGE_BUFFER: return DescriptorKind::Storage;
    case VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC: return DescriptorKind::StorageDynamic;
    case VK_DESCRIPTOR_TYPE_SAMPLER: return DescriptorKind::Sampler;
    case VK_DESCRIPTOR_TYPE_STORAGE_IMAGE: return DescriptorKind::StorageImage;
    default: return DescriptorKind::SampledImage;
    }
}

VkDescriptorType typeOf(DescriptorKind k) {
    switch (k) {
    case DescriptorKind::Uniform: return VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    case DescriptorKind::UniformDynamic: return VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
    case DescriptorKind::Storage: return VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    case DescriptorKind::StorageDynamic: return VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC;
    case DescriptorKind::Sampler: return VK_DESCRIPTOR_TYPE_SAMPLER;
    case DescriptorKind::StorageImage: return VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
    default: return VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
    }
}

bool isDepth(WGPUTextureFormat f) { return formatInfo(f).depth || formatInfo(f).stencil; }

}  // namespace

// --- bind group layouts ----------------------------------------------------------------------------------------

const WGPUBindGroupLayoutImpl::Entry* WGPUBindGroupLayoutImpl::find(uint32_t binding) const {
    for (const Entry& e : entries) {
        if (e.binding == binding) return &e;
    }
    return nullptr;
}

WGPUBindGroupLayoutImpl::~WGPUBindGroupLayoutImpl() {
    if (!layout) return;
    WGPUDeviceImpl* d = device;
    VkDescriptorSetLayout l = layout;
    deferDestroy(d, [d, l] { vk::DestroyDescriptorSetLayout(d->device, l, nullptr); });
}

WGPUBindGroupLayout wgpuDeviceCreateBindGroupLayout(WGPUDevice device, const WGPUBindGroupLayoutDescriptor* descriptor) {
    Lock lock(bigLock());
    auto* l = new WGPUBindGroupLayoutImpl;
    l->device = device;
    std::vector<VkDescriptorSetLayoutBinding> bindings;
    for (size_t i = 0; i < descriptor->entryCount; i++) {
        const WGPUBindGroupLayoutEntry& e = descriptor->entries[i];
        WGPUBindGroupLayoutImpl::Entry entry{e.binding, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, Use::Sampled, false};
        if (e.buffer.type != WGPUBufferBindingType_BindingNotUsed) {
            const bool uniform = e.buffer.type == WGPUBufferBindingType_Uniform ||
                                 e.buffer.type == WGPUBufferBindingType_Undefined;
            entry.dynamic = e.buffer.hasDynamicOffset;
            entry.type = uniform ? (entry.dynamic ? VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC
                                                  : VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER)
                                 : (entry.dynamic ? VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC
                                                  : VK_DESCRIPTOR_TYPE_STORAGE_BUFFER);
            entry.use = uniform ? Use::Uniform
                        : e.buffer.type == WGPUBufferBindingType_ReadOnlyStorage ? Use::StorageRead
                                                                                  : Use::StorageWrite;
        } else if (e.sampler.type != WGPUSamplerBindingType_BindingNotUsed) {
            entry.type = VK_DESCRIPTOR_TYPE_SAMPLER;
            entry.use = Use::None;
        } else if (e.storageTexture.access != WGPUStorageTextureAccess_BindingNotUsed) {
            entry.type = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
            entry.use = e.storageTexture.access == WGPUStorageTextureAccess_ReadOnly ? Use::StorageRead
                                                                                      : Use::StorageWrite;
        } else {
            entry.type = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
            entry.use = Use::Sampled;
        }
        if (entry.dynamic) l->dynamicCount++;
        l->counts.counts[size_t(kindOf(entry.type))]++;
        l->entries.push_back(entry);
        VkDescriptorSetLayoutBinding b{};
        b.binding = e.binding;
        b.descriptorType = entry.type;
        b.descriptorCount = 1;
        b.stageFlags = stages(e.visibility);
        bindings.push_back(b);
    }
    std::sort(l->entries.begin(), l->entries.end(), [](auto& a, auto& b) { return a.binding < b.binding; });
    VkDescriptorSetLayoutCreateInfo info{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    info.bindingCount = uint32_t(bindings.size());
    info.pBindings = bindings.data();
    if (const VkResult r = vk::CreateDescriptorSetLayout(device->device, &info, nullptr, &l->layout); r != VK_SUCCESS) {
        l->layout = VK_NULL_HANDLE;
        error(device, WGPUErrorType_Internal, "vkCreateDescriptorSetLayout %d", int(r));
    }
    return l;
}

// --- pipeline layouts ------------------------------------------------------------------------------------------

WGPUPipelineLayoutImpl::~WGPUPipelineLayoutImpl() {
    if (!layout) return;
    WGPUDeviceImpl* d = device;
    VkPipelineLayout l = layout;
    deferDestroy(d, [d, l] { vk::DestroyPipelineLayout(d->device, l, nullptr); });
}

WGPUPipelineLayout wgpuDeviceCreatePipelineLayout(WGPUDevice device, const WGPUPipelineLayoutDescriptor* descriptor) {
    Lock lock(bigLock());
    auto* p = new WGPUPipelineLayoutImpl;
    p->device = device;
    std::vector<VkDescriptorSetLayout> sets;
    VkDescriptorSetLayout empty = VK_NULL_HANDLE;
    for (size_t i = 0; i < descriptor->bindGroupLayoutCount; i++) {
        WGPUBindGroupLayoutImpl* g = descriptor->bindGroupLayouts[i];
        p->groups.emplace_back(g);
        if (g) {
            sets.push_back(g->layout);
        } else {  // (a gap: an empty set layout)
            if (!empty) {
                VkDescriptorSetLayoutCreateInfo info{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
                vk::CreateDescriptorSetLayout(device->device, &info, nullptr, &empty);
            }
            sets.push_back(empty);
        }
    }
    p->immediateSize = device->limits.maxImmediateSize & ~3u;
    VkPushConstantRange range{VK_SHADER_STAGE_ALL_GRAPHICS | VK_SHADER_STAGE_COMPUTE_BIT, 0, p->immediateSize};
    VkPipelineLayoutCreateInfo info{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    info.setLayoutCount = uint32_t(sets.size());
    info.pSetLayouts = sets.data();
    info.pushConstantRangeCount = p->immediateSize ? 1 : 0;
    info.pPushConstantRanges = &range;
    if (const VkResult r = vk::CreatePipelineLayout(device->device, &info, nullptr, &p->layout); r != VK_SUCCESS) {
        p->layout = VK_NULL_HANDLE;
        error(device, WGPUErrorType_Internal, "vkCreatePipelineLayout %d", int(r));
    }
    if (empty) vk::DestroyDescriptorSetLayout(device->device, empty, nullptr);
    return p;
}

// --- bind groups -----------------------------------------------------------------------------------------------

WGPUBindGroupImpl::~WGPUBindGroupImpl() {
    if (pool == SIZE_MAX) return;
    WGPUDeviceImpl* d = device;
    const size_t p = pool;
    deferDestroy(d, [d, p] { d->pools.release(p); });  // (its pool is reset once all its sets are gone)
}

void WGPUBindGroupImpl::use(std::vector<VkImageMemoryBarrier2>& images, std::vector<VkBufferMemoryBarrier2>& buffers) {
    for (const Resource& r : resources) {
        if (r.buffer) {
            r.buffer->track.use(r.buffer->buffer, r.use, buffers);
        } else if (r.view) {
            WGPUTextureImpl* t = r.view->texture.get();
            t->track.use(t->image, r.view->range, r.use, images);
        }
    }
}

WGPUBindGroup wgpuDeviceCreateBindGroup(WGPUDevice device, const WGPUBindGroupDescriptor* descriptor) {
    Lock lock(bigLock());
    WGPUBindGroupLayoutImpl* layout = descriptor->layout;
    auto* g = new WGPUBindGroupImpl;
    g->device = device;
    g->layout = Ref<WGPUBindGroupLayoutImpl>(layout);
    if (!layout->layout) return g;

    device->pools.retire();
    const PoolSet::Take take = device->pools.take(layout->counts);
    if (take.fresh) {
        std::vector<VkDescriptorPoolSize> sizes;
        for (size_t k = 0; k < kDescriptorKinds; k++) {
            sizes.push_back({typeOf(DescriptorKind(k)), device->pools.descriptorsPerPool()});
        }
        VkDescriptorPoolCreateInfo info{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        info.maxSets = device->pools.setsPerPool();
        info.poolSizeCount = uint32_t(sizes.size());
        info.pPoolSizes = sizes.data();
        VkDescriptorPool pool = VK_NULL_HANDLE;
        if (const VkResult r = vk::CreateDescriptorPool(device->device, &info, nullptr, &pool); r != VK_SUCCESS) {
            error(device, WGPUErrorType_OutOfMemory, "vkCreateDescriptorPool %d", int(r));
        }
        device->descriptorPools.resize(std::max(device->descriptorPools.size(), take.pool + 1));
        device->descriptorPools[take.pool] = pool;
    } else if (take.reset) {
        vk::ResetDescriptorPool(device->device, device->descriptorPools[take.pool], 0);
    }
    g->pool = take.pool;
    VkDescriptorSetAllocateInfo allocate{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    allocate.descriptorPool = device->descriptorPools[take.pool];
    allocate.descriptorSetCount = 1;
    allocate.pSetLayouts = &layout->layout;
    if (const VkResult r = vk::AllocateDescriptorSets(device->device, &allocate, &g->set); r != VK_SUCCESS) {
        g->set = VK_NULL_HANDLE;
        error(device, WGPUErrorType_Internal, "vkAllocateDescriptorSets %d (pool %zu)", int(r), take.pool);
        return g;
    }

    std::vector<VkWriteDescriptorSet> writes(descriptor->entryCount);
    std::vector<VkDescriptorBufferInfo> bufferInfos(descriptor->entryCount);
    std::vector<VkDescriptorImageInfo> imageInfos(descriptor->entryCount);
    size_t n = 0;
    for (size_t i = 0; i < descriptor->entryCount; i++) {
        const WGPUBindGroupEntry& e = descriptor->entries[i];
        const WGPUBindGroupLayoutImpl::Entry* le = layout->find(e.binding);
        if (!le) {
            error(device, WGPUErrorType_Validation, "CreateBindGroup: binding %u is not in the layout", e.binding);
            continue;
        }
        VkWriteDescriptorSet& w = writes[n];
        w = VkWriteDescriptorSet{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        w.dstSet = g->set;
        w.dstBinding = e.binding;
        w.descriptorCount = 1;
        w.descriptorType = le->type;
        if (e.buffer) {
            WGPUBufferImpl* b = e.buffer;
            VkDescriptorBufferInfo& bi = bufferInfos[n];
            bi.buffer = b->buffer;
            bi.offset = e.offset;
            bi.range = e.size == WGPU_WHOLE_SIZE ? VK_WHOLE_SIZE : e.size;
            w.pBufferInfo = &bi;
            g->resources.push_back({b, nullptr, le->use});
            g->keep.emplace_back(b);
        } else if (e.sampler) {
            VkDescriptorImageInfo& ii = imageInfos[n];
            ii.sampler = e.sampler->sampler;
            w.pImageInfo = &ii;
            g->keep.emplace_back(e.sampler);
        } else if (e.textureView) {
            WGPUTextureViewImpl* v = e.textureView;
            VkDescriptorImageInfo& ii = imageInfos[n];
            ii.imageView = v->view;
            ii.imageLayout = layoutFor(le->use, isDepth(v->texture->format));
            w.pImageInfo = &ii;
            g->resources.push_back({nullptr, v, le->use});
            g->keep.emplace_back(v);
        } else {
            continue;
        }
        n++;
    }
    vk::UpdateDescriptorSets(device->device, uint32_t(n), writes.data(), 0, nullptr);
    return g;
}

// --- pass state ------------------------------------------------------------------------------------------------

void PassState::reset(VkPipelineBindPoint bindPoint) {
    point = bindPoint;
    layout = nullptr;
    pipelineOk = false;
    for (Group& g : groups) g = Group{};
    immediateEnd = 0;
    immediatesDirty = false;
}

void PassState::flush(VkCommandBuffer cb) {
    if (!layout) return;
    const uint32_t count = uint32_t(std::min<size_t>(layout->groups.size(), 4));
    for (uint32_t i = 0; i < count; i++) {
        Group& g = groups[i];
        if (!g.dirty || !g.group || !g.group->set) continue;
        vk::CmdBindDescriptorSets(cb, point, layout->layout, i, 1, &g.group->set, uint32_t(g.offsets.size()),
                                  g.offsets.data());
        g.dirty = false;
    }
    if (immediatesDirty && immediateEnd && layout->immediateSize) {
        vk::CmdPushConstants(cb, layout->layout, VK_SHADER_STAGE_ALL_GRAPHICS | VK_SHADER_STAGE_COMPUTE_BIT, 0,
                             std::min(immediateEnd, layout->immediateSize), immediates);
        immediatesDirty = false;
    }
}

// --- releases --------------------------------------------------------------------------------------------------

#define R2VK_REFCOUNT(Type)                                                            \
    void wgpu##Type##AddRef(WGPU##Type object) { r2vk::addRef(object); }               \
    void wgpu##Type##Release(WGPU##Type object) { r2vk::release(object); }
R2VK_REFCOUNT(BindGroupLayout)
R2VK_REFCOUNT(PipelineLayout)
R2VK_REFCOUNT(BindGroup)
R2VK_REFCOUNT(ShaderModule)
R2VK_REFCOUNT(RenderPipeline)
R2VK_REFCOUNT(ComputePipeline)
R2VK_REFCOUNT(ComputePassEncoder)
#undef R2VK_REFCOUNT
