// r2vk: what the objects share (objects.h): references, the big lock, submissions retiring, futures.
#include "objects.h"
#include "r2vk/profile.h"

#include <cstdarg>
#include <cstdio>
#include <cstring>

#include "core.h"

namespace r2vk {

Lock::Lock(std::recursive_mutex& m) : m_(m) {
    if (!prof::on() || m.try_lock()) {
        if (!prof::on()) m.lock();
        return;
    }
    const uint64_t start = prof::nowNs();  // (contended: timed)
    m.lock();
    prof::lockWait(prof::nowNs() - start);
}

std::recursive_mutex& bigLock() {
    static std::recursive_mutex lock;
    return lock;
}

void addRef(RefCounted* object) {
    if (object) object->refs.fetch_add(1, std::memory_order_relaxed);
}

void release(RefCounted* object) {
    if (object && object->refs.fetch_sub(1, std::memory_order_acq_rel) == 1) {
        Lock lock(bigLock());
        delete object;
    }
}

std::string str(WGPUStringView v) {
    if (!v.data) return {};
    return v.length == WGPU_STRLEN ? std::string(v.data) : std::string(v.data, v.length);
}

WGPUStringView view(const char* text) { return WGPUStringView{text, text ? std::strlen(text) : 0}; }

void error(WGPUDeviceImpl* device, WGPUErrorType type, const char* format, ...) {
    char message[2048];
    va_list args;
    va_start(args, format);
    std::vsnprintf(message, sizeof message, format, args);
    va_end(args);
    Lock lock(bigLock());  // (pipelines are made outside it, objects.h)
    log("error (%d): %s", int(type), message);
    if (device && device->onError.callback) {
        WGPUDevice d = device;
        device->onError.callback(&d, type, view(message), device->onError.userdata1, device->onError.userdata2);
    }
}

void retire(WGPUDeviceImpl* device) {
    if (!device) return;
    while (!device->inFlight.empty()) {
        auto& front = device->inFlight.front();
        if (vk::GetFenceStatus(device->device, front.fence) != VK_SUCCESS) break;
        device->completed = front.serial;
        vk::ResetFences(device->device, 1, &front.fence);
        device->freeFences.push_back(front.fence);
        vk::FreeCommandBuffers(device->device, device->pool, 1, &front.commands);
        auto keep = std::move(front.keep);  // (released after the pop: a destructor may defer more work)
        auto done = std::move(front.done);
        device->inFlight.pop_front();
        keep.clear();
        for (auto& work : done) work();
    }
    device->ring.retire(device->completed);
    while (!device->deferred.empty() && device->deferred.front().first <= device->completed) {
        auto work = std::move(device->deferred.front().second);
        device->deferred.pop_front();
        work();
    }
    fireReady(device->instance, false);
}

bool waitSerial(WGPUDeviceImpl* device, uint64_t serial, uint64_t timeoutNs) {
    retire(device);
    if (device->completed >= serial) return true;
    for (auto& f : device->inFlight) {
        if (f.serial >= serial) {
            const VkResult r = vk::WaitForFences(device->device, 1, &f.fence, VK_TRUE, timeoutNs);
            if (r == VK_ERROR_DEVICE_LOST) error(device, WGPUErrorType_Internal, "device lost waiting for a fence");
            break;
        }
    }
    retire(device);
    return device->completed >= serial;
}

void deferDestroy(WGPUDeviceImpl* device, std::function<void()> work) {
    if (!device || device->inFlight.empty()) {
        work();
        return;
    }
    device->deferred.emplace_back(device->submitted, std::move(work));
}

WGPUFuture newFuture(WGPUInstanceImpl* instance, uint64_t serial, WGPUCallbackMode mode, std::function<void()> fire) {
    const uint64_t id = instance->nextFuture++;
    instance->futures.emplace(id, WGPUInstanceImpl::Future{serial, mode, std::move(fire)});
    return WGPUFuture{id};
}

void fireReady(WGPUInstanceImpl* instance, bool processEvents) {
    if (!instance) return;
    const uint64_t completed = instance->device ? instance->device->completed : UINT64_MAX;
    std::vector<std::function<void()>> ready;
    for (auto it = instance->futures.begin(); it != instance->futures.end();) {
        const auto& f = it->second;
        const bool may = f.mode == WGPUCallbackMode_AllowSpontaneous ||
                         (processEvents && f.mode == WGPUCallbackMode_AllowProcessEvents);
        if (may && f.serial <= completed) {
            ready.push_back(std::move(it->second.fire));
            it = instance->futures.erase(it);
        } else {
            ++it;
        }
    }
    for (auto& fire : ready) fire();  // (outside the walk: a callback may make new futures)
}

VkImageUsageFlags imageUsage(WGPUTextureUsage usage, WGPUTextureFormat format) {
    const FormatInfo& f = formatInfo(format);
    VkImageUsageFlags u = 0;
    if (usage & WGPUTextureUsage_CopySrc) u |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    if (usage & WGPUTextureUsage_CopyDst) u |= VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    if (usage & WGPUTextureUsage_TextureBinding) u |= VK_IMAGE_USAGE_SAMPLED_BIT;
    if (usage & WGPUTextureUsage_StorageBinding) u |= VK_IMAGE_USAGE_STORAGE_BIT;
    if (usage & WGPUTextureUsage_RenderAttachment) {
        u |= (f.depth || f.stencil) ? VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT : VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    }
    return u;
}

VkImageAspectFlags aspectOf(WGPUTextureFormat format, WGPUTextureAspect aspect) {
    const FormatInfo& f = formatInfo(format);
    switch (aspect) {
    case WGPUTextureAspect_DepthOnly: return VK_IMAGE_ASPECT_DEPTH_BIT;
    case WGPUTextureAspect_StencilOnly: return VK_IMAGE_ASPECT_STENCIL_BIT;
    default: return f.aspect;
    }
}

void barriers(VkCommandBuffer cb, const std::vector<VkImageMemoryBarrier2>& images,
              const std::vector<VkBufferMemoryBarrier2>& buffers) {
    if (images.empty() && buffers.empty()) return;
    VkDependencyInfo info{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
    info.imageMemoryBarrierCount = uint32_t(images.size());
    info.pImageMemoryBarriers = images.data();
    info.bufferMemoryBarrierCount = uint32_t(buffers.size());
    info.pBufferMemoryBarriers = buffers.data();
    vk::CmdPipelineBarrier2(cb, &info);
}

}  // namespace r2vk

using namespace r2vk;

// --- AddRef / Release ------------------------------------------------------------------------------------------

#define R2VK_REFCOUNT(Type)                                                            \
    void wgpu##Type##AddRef(WGPU##Type object) { r2vk::addRef(object); }               \
    void wgpu##Type##Release(WGPU##Type object) { r2vk::release(object); }
R2VK_REFCOUNT(Instance)
R2VK_REFCOUNT(Adapter)
R2VK_REFCOUNT(Device)
R2VK_REFCOUNT(Queue)
R2VK_REFCOUNT(Surface)
R2VK_REFCOUNT(Texture)
R2VK_REFCOUNT(TextureView)
R2VK_REFCOUNT(CommandEncoder)
R2VK_REFCOUNT(CommandBuffer)
R2VK_REFCOUNT(RenderPassEncoder)
R2VK_REFCOUNT(Buffer)
R2VK_REFCOUNT(Sampler)
#undef R2VK_REFCOUNT
