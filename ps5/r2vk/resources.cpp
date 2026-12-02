// r2vk: buffers (VMA; mapping), textures (VMA) and samplers (one per descriptor).
//
// Mapping: a buffer with MapRead or MapWrite usage lives in host-visible memory, mapped from creation to the end;
// MapAsync completes once every submission so far has (they are the only GPU work that can touch it), and every
// submission ends with a barrier making the GPU's writes visible to the host. A buffer created mappedAtCreation
// that the host cannot see gets a shadow copy, uploaded at Unmap through the queue's pending writes.
#include <algorithm>
#include <cstdio>
#include <cstring>

#include "core.h"
#include "objects.h"
#include "vk_mem_alloc.h"

using namespace r2vk;

// --- buffers ---------------------------------------------------------------------------------------------------

void WGPUBufferImpl::destroy() {
    if (destroyed) return;
    destroyed = true;
    if (mapFuture) {  // (a pending MapAsync ends as aborted: through the instance's futures, below in Unmap)
        wgpuBufferUnmap(this);
    }
    if (!buffer) return;
    VmaAllocator vma = device->vma;
    VkBuffer b = buffer;
    VmaAllocation a = allocation;
    deferDestroy(device, [vma, b, a] { vmaDestroyBuffer(vma, b, a); });
    buffer = VK_NULL_HANDLE;
    allocation = nullptr;
    mapped = nullptr;
}

WGPUBufferImpl::~WGPUBufferImpl() { destroy(); }

WGPUBuffer wgpuDeviceCreateBuffer(WGPUDevice device, const WGPUBufferDescriptor* descriptor) {
    Lock lock(bigLock());
    auto* b = new WGPUBufferImpl;
    b->device = device;
    b->size = descriptor->size;
    b->usage = descriptor->usage;
    VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    info.size = std::max<uint64_t>(descriptor->size, 4);
    const WGPUBufferUsage u = descriptor->usage;
    // (copies in and out always: queue writes and clears go through copies)
    info.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    if (u & WGPUBufferUsage_Index) info.usage |= VK_BUFFER_USAGE_INDEX_BUFFER_BIT;
    if (u & WGPUBufferUsage_Vertex) info.usage |= VK_BUFFER_USAGE_VERTEX_BUFFER_BIT;
    if (u & WGPUBufferUsage_Uniform) info.usage |= VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT;
    if (u & WGPUBufferUsage_Storage) info.usage |= VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
    if (u & WGPUBufferUsage_Indirect) info.usage |= VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT;
    info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    VmaAllocationCreateInfo alloc{};
    alloc.usage = VMA_MEMORY_USAGE_AUTO;
    const bool host = u & (WGPUBufferUsage_MapRead | WGPUBufferUsage_MapWrite);
    if (host) {
        alloc.flags = VMA_ALLOCATION_CREATE_MAPPED_BIT | ((u & WGPUBufferUsage_MapRead)
                                                              ? VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT
                                                              : VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT);
    }
    VmaAllocationInfo got{};
    const VkResult r = vmaCreateBuffer(device->vma, &info, &alloc, &b->buffer, &b->allocation, &got);
    if (r != VK_SUCCESS) {
        b->buffer = VK_NULL_HANDLE;
        error(device, WGPUErrorType_OutOfMemory, "vmaCreateBuffer %d (%llu bytes)", int(r),
              (unsigned long long)descriptor->size);
        return b;
    }
    if (host) b->mapped = static_cast<uint8_t*>(got.pMappedData);
    if (descriptor->mappedAtCreation) {
        if (!b->mapped) b->shadow.assign(size_t(descriptor->size), 0);
        b->mapState = WGPUBufferMapState_Mapped;
        b->mapMode = WGPUMapMode_Write;
    }
    return b;
}

void wgpuBufferDestroy(WGPUBuffer buffer) {
    Lock lock(bigLock());
    buffer->destroy();
}

WGPUBufferMapState wgpuBufferGetMapState(WGPUBuffer buffer) { return buffer->mapState; }

void* wgpuBufferGetMappedRange(WGPUBuffer buffer, size_t offset, size_t size) {
    if (buffer->mapState != WGPUBufferMapState_Mapped) return nullptr;
    if (size == WGPU_WHOLE_MAP_SIZE) size = size_t(buffer->size) - offset;
    if (offset + size > buffer->size) return nullptr;
    uint8_t* base = buffer->mapped ? buffer->mapped : buffer->shadow.data();
    return base + offset;
}

const void* wgpuBufferGetConstMappedRange(WGPUBuffer buffer, size_t offset, size_t size) {
    return wgpuBufferGetMappedRange(buffer, offset, size);
}

WGPUFuture wgpuBufferMapAsync(WGPUBuffer buffer, WGPUMapMode mode, size_t offset, size_t size,
                              WGPUBufferMapCallbackInfo callbackInfo) {
    Lock lock(bigLock());
    WGPUDeviceImpl* device = buffer->device;
    auto finish = [callbackInfo](WGPUMapAsyncStatus status, const char* message) {
        if (callbackInfo.callback) callbackInfo.callback(status, view(message), callbackInfo.userdata1, callbackInfo.userdata2);
    };
    if (!buffer->mapped || buffer->mapState != WGPUBufferMapState_Unmapped || buffer->destroyed) {
        const char* why = buffer->destroyed ? "the buffer is destroyed"
                          : !buffer->mapped ? "the buffer has no MapRead or MapWrite usage"
                                            : "the buffer is mapped or pending";
        error(device, WGPUErrorType_Validation, "MapAsync: %s", why);
        return newFuture(device->instance, 0, callbackInfo.mode,
                         [finish, why] { finish(WGPUMapAsyncStatus_Error, why); });
    }
    buffer->mapState = WGPUBufferMapState_Pending;
    buffer->mapMode = mode;
    Ref<WGPUBufferImpl> keep(buffer);
    const WGPUFuture f = newFuture(device->instance, device->submitted, callbackInfo.mode, [keep, finish] {
        WGPUBufferImpl* b = keep.get();
        if (b->mapState != WGPUBufferMapState_Pending) return;  // (unmapped meanwhile: told then)
        b->mapFuture = 0;
        b->mapState = WGPUBufferMapState_Mapped;
        vmaInvalidateAllocation(b->device->vma, b->allocation, 0, VK_WHOLE_SIZE);
        finish(WGPUMapAsyncStatus_Success, "");
    });
    buffer->mapFuture = f.id;
    (void)offset;
    (void)size;
    return f;
}

void wgpuBufferUnmap(WGPUBuffer buffer) {
    Lock lock(bigLock());
    WGPUDeviceImpl* device = buffer->device;
    if (buffer->mapState == WGPUBufferMapState_Pending) {  // the MapAsync callback: aborted, now
        auto it = device->instance->futures.find(buffer->mapFuture);
        buffer->mapState = WGPUBufferMapState_Unmapped;
        buffer->mapFuture = 0;
        if (it != device->instance->futures.end()) {
            device->instance->futures.erase(it);  // (its callback would see the state and return)
        }
        return;
    }
    if (buffer->mapState != WGPUBufferMapState_Mapped) return;
    buffer->mapState = WGPUBufferMapState_Unmapped;
    if (buffer->mapped) {
        if (buffer->mapMode & WGPUMapMode_Write) vmaFlushAllocation(device->vma, buffer->allocation, 0, VK_WHOLE_SIZE);
    } else if (!buffer->shadow.empty()) {  // mappedAtCreation of a device-only buffer: a queue write
        std::vector<uint8_t> data = std::move(buffer->shadow);
        buffer->shadow.clear();
        wgpuQueueWriteBuffer(device->queueObject, buffer, 0, data.data(), data.size());
    }
    buffer->mapMode = WGPUMapMode_None;
}

// --- textures --------------------------------------------------------------------------------------------------

WGPUTexture wgpuDeviceCreateTexture(WGPUDevice device, const WGPUTextureDescriptor* descriptor) {
    Lock lock(bigLock());
    const FormatInfo& f = formatInfo(descriptor->format);
    auto* t = new WGPUTextureImpl;
    t->device = device;
    t->format = descriptor->format;
    t->usage = descriptor->usage;
    t->dimension = descriptor->dimension;
    t->width = descriptor->size.width;
    t->height = descriptor->size.height;
    t->depthOrLayers = descriptor->size.depthOrArrayLayers;
    t->mips = descriptor->mipLevelCount;
    t->samples = descriptor->sampleCount;
    const uint32_t layers = t->dimension == WGPUTextureDimension_3D ? 1 : t->depthOrLayers;
    t->track = TextureTrack(t->mips, layers, f.aspect);
    if (f.vk == VK_FORMAT_UNDEFINED) {
        error(device, WGPUErrorType_Validation, "CreateTexture: format %d is not offered", int(descriptor->format));
        return t;
    }
    VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    info.imageType = t->dimension == WGPUTextureDimension_3D   ? VK_IMAGE_TYPE_3D
                     : t->dimension == WGPUTextureDimension_1D ? VK_IMAGE_TYPE_1D
                                                               : VK_IMAGE_TYPE_2D;
    info.format = f.vk;
    info.extent = {t->width, t->height, t->dimension == WGPUTextureDimension_3D ? t->depthOrLayers : 1};
    info.mipLevels = t->mips;
    info.arrayLayers = layers;
    info.samples = VkSampleCountFlagBits(t->samples);
    info.tiling = VK_IMAGE_TILING_OPTIMAL;
    info.usage = imageUsage(t->usage, t->format) | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    if (descriptor->viewFormatCount > 0) info.flags |= VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT;
    if (info.imageType == VK_IMAGE_TYPE_2D && layers >= 6 && t->width == t->height && t->samples == 1) {
        info.flags |= VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT;
    }
    VmaAllocationCreateInfo alloc{};
    alloc.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
    if (t->usage & WGPUTextureUsage_RenderAttachment) alloc.flags |= VMA_ALLOCATION_CREATE_DEDICATED_MEMORY_BIT;
    const VkResult r = vmaCreateImage(device->vma, &info, &alloc, &t->image, &t->allocation, nullptr);
    if (r != VK_SUCCESS) {
        t->image = VK_NULL_HANDLE;
        t->allocation = nullptr;
        error(device, WGPUErrorType_OutOfMemory, "vmaCreateImage %d (%ux%ux%u, format %d)", int(r), t->width,
              t->height, t->depthOrLayers, int(descriptor->format));
    }
    return t;
}

void wgpuTextureDestroy(WGPUTexture texture) {
    Lock lock(bigLock());
    texture->destroy();
}

// --- samplers --------------------------------------------------------------------------------------------------

WGPUSamplerImpl::~WGPUSamplerImpl() {
    if (!sampler) return;
    WGPUDeviceImpl* d = device;
    VkSampler s = sampler;
    deferDestroy(d, [d, s] { vk::DestroySampler(d->device, s, nullptr); });
}

namespace {
VkSamplerAddressMode addressMode(WGPUAddressMode m) {
    switch (m) {
    case WGPUAddressMode_Repeat: return VK_SAMPLER_ADDRESS_MODE_REPEAT;
    case WGPUAddressMode_MirrorRepeat: return VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT;
    default: return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    }
}
VkFilter filter(WGPUFilterMode m) { return m == WGPUFilterMode_Linear ? VK_FILTER_LINEAR : VK_FILTER_NEAREST; }
VkCompareOp compareOp(WGPUCompareFunction c) {
    switch (c) {
    case WGPUCompareFunction_Never: return VK_COMPARE_OP_NEVER;
    case WGPUCompareFunction_Less: return VK_COMPARE_OP_LESS;
    case WGPUCompareFunction_Equal: return VK_COMPARE_OP_EQUAL;
    case WGPUCompareFunction_LessEqual: return VK_COMPARE_OP_LESS_OR_EQUAL;
    case WGPUCompareFunction_Greater: return VK_COMPARE_OP_GREATER;
    case WGPUCompareFunction_NotEqual: return VK_COMPARE_OP_NOT_EQUAL;
    case WGPUCompareFunction_GreaterEqual: return VK_COMPARE_OP_GREATER_OR_EQUAL;
    default: return VK_COMPARE_OP_ALWAYS;
    }
}
}  // namespace

WGPUSampler wgpuDeviceCreateSampler(WGPUDevice device, const WGPUSamplerDescriptor* descriptor) {
    Lock lock(bigLock());
    WGPUSamplerDescriptor d{};
    d.addressModeU = d.addressModeV = d.addressModeW = WGPUAddressMode_ClampToEdge;
    d.magFilter = d.minFilter = WGPUFilterMode_Nearest;
    d.mipmapFilter = WGPUMipmapFilterMode_Nearest;
    d.lodMinClamp = 0.0f;
    d.lodMaxClamp = 32.0f;
    d.maxAnisotropy = 1;
    if (descriptor) {
        d = *descriptor;
        d.nextInChain = nullptr;
        d.label = WGPUStringView{nullptr, 0};
    }
    if (d.addressModeU == WGPUAddressMode_Undefined) d.addressModeU = WGPUAddressMode_ClampToEdge;
    if (d.addressModeV == WGPUAddressMode_Undefined) d.addressModeV = WGPUAddressMode_ClampToEdge;
    if (d.addressModeW == WGPUAddressMode_Undefined) d.addressModeW = WGPUAddressMode_ClampToEdge;
    if (d.maxAnisotropy == 0) d.maxAnisotropy = 1;
    char keyText[128];
    std::snprintf(keyText, sizeof keyText, "%d %d %d %d %d %d %a %a %d %u", int(d.addressModeU), int(d.addressModeV),
                  int(d.addressModeW), int(d.magFilter), int(d.minFilter), int(d.mipmapFilter), double(d.lodMinClamp),
                  double(d.lodMaxClamp), int(d.compare), unsigned(d.maxAnisotropy));
    const std::string key(keyText);
    if (auto it = device->samplers.find(key); it != device->samplers.end()) {
        WGPUSamplerImpl* s = it->second.get();
        addRef(s);
        return s;
    }
    VkSamplerCreateInfo info{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    info.magFilter = filter(d.magFilter);
    info.minFilter = filter(d.minFilter);
    info.mipmapMode = d.mipmapFilter == WGPUMipmapFilterMode_Linear ? VK_SAMPLER_MIPMAP_MODE_LINEAR
                                                                    : VK_SAMPLER_MIPMAP_MODE_NEAREST;
    info.addressModeU = addressMode(d.addressModeU);
    info.addressModeV = addressMode(d.addressModeV);
    info.addressModeW = addressMode(d.addressModeW);
    info.minLod = d.lodMinClamp;
    info.maxLod = d.lodMaxClamp;
    if (d.maxAnisotropy > 1 && device->adapter->instance->features.samplerAnisotropy) {
        info.anisotropyEnable = VK_TRUE;
        info.maxAnisotropy = std::min(float(d.maxAnisotropy),
                                      device->adapter->instance->properties.limits.maxSamplerAnisotropy);
    }
    if (d.compare != WGPUCompareFunction_Undefined) {
        info.compareEnable = VK_TRUE;
        info.compareOp = compareOp(d.compare);
    }
    auto* s = new WGPUSamplerImpl;
    s->device = device;
    if (const VkResult r = vk::CreateSampler(device->device, &info, nullptr, &s->sampler); r != VK_SUCCESS) {
        s->sampler = VK_NULL_HANDLE;
        error(device, WGPUErrorType_Internal, "vkCreateSampler %d", int(r));
        return s;
    }
    device->samplers.emplace(key, Ref<WGPUSamplerImpl>(s));
    return s;
}
