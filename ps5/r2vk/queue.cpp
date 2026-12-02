// r2vk: the queue: submissions (the encoders' lists recorded into Vulkan, in order), fences, work-done futures,
// and writes (WriteBuffer, WriteTexture: the data into the upload ring now, the copy recorded first at the next
// submission).
#include <chrono>
#include <cstring>

#include "core.h"
#include "objects.h"
#include "vk_mem_alloc.h"

using namespace r2vk;

namespace {

// Room for `size` bytes of upload data for the next submission: in the ring, or in a buffer of its own (freed
// after that submission) when the ring has no room
struct Upload {
    VkBuffer buffer;
    VkDeviceSize offset;
    uint8_t* data;
};

bool upload(WGPUDeviceImpl* device, size_t size, size_t align, Upload& out) {
    if (!device->staging) {
        VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        info.size = device->ring.size();
        info.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
        VmaAllocationCreateInfo alloc{};
        alloc.usage = VMA_MEMORY_USAGE_AUTO;
        alloc.flags = VMA_ALLOCATION_CREATE_MAPPED_BIT | VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT;
        VmaAllocationInfo got{};
        if (vmaCreateBuffer(device->vma, &info, &alloc, &device->staging, &device->stagingAllocation, &got) !=
            VK_SUCCESS) {
            device->staging = VK_NULL_HANDLE;
            error(device, WGPUErrorType_OutOfMemory, "the upload ring (%zu bytes)", device->ring.size());
            return false;
        }
        device->stagingData = static_cast<uint8_t*>(got.pMappedData);
    }
    if (auto at = device->ring.alloc(size, align, device->submitted + 1)) {
        out = {device->staging, *at, device->stagingData + *at};
        return true;
    }
    VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    info.size = size;
    info.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    VmaAllocationCreateInfo alloc{};
    alloc.usage = VMA_MEMORY_USAGE_AUTO;
    alloc.flags = VMA_ALLOCATION_CREATE_MAPPED_BIT | VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT;
    VmaAllocationInfo got{};
    VkBuffer buffer;
    VmaAllocation allocation;
    if (vmaCreateBuffer(device->vma, &info, &alloc, &buffer, &allocation, &got) != VK_SUCCESS) {
        error(device, WGPUErrorType_OutOfMemory, "an upload of %zu bytes", size);
        return false;
    }
    VmaAllocator vma = device->vma;
    device->pendingDone.push_back([vma, buffer, allocation] { vmaDestroyBuffer(vma, buffer, allocation); });
    out = {buffer, 0, static_cast<uint8_t*>(got.pMappedData)};
    return true;
}

}  // namespace

void wgpuQueueWriteBuffer(WGPUQueue queue, WGPUBuffer buffer, uint64_t bufferOffset, const void* data, size_t size) {
    Lock lock(bigLock());
    WGPUDeviceImpl* device = queue->device;
    if (size == 0 || !buffer->buffer) return;
    Upload u;
    if (!upload(device, size, 16, u)) return;
    std::memcpy(u.data, data, size);
    device->pendingKeep.emplace_back(buffer);
    device->pendingWrites.push_back([buffer, u, bufferOffset, size](VkCommandBuffer cb) {
        std::vector<VkBufferMemoryBarrier2> buffers;
        buffer->track.use(buffer->buffer, Use::CopyDst, buffers);
        barriers(cb, {}, buffers);
        const VkBufferCopy region{u.offset, bufferOffset, size};
        vk::CmdCopyBuffer(cb, u.buffer, buffer->buffer, 1, &region);
    });
}

void wgpuQueueWriteTexture(WGPUQueue queue, const WGPUTexelCopyTextureInfo* destination, const void* data,
                           size_t dataSize, const WGPUTexelCopyBufferLayout* dataLayout, const WGPUExtent3D* writeSize) {
    Lock lock(bigLock());
    WGPUDeviceImpl* device = queue->device;
    WGPUTextureImpl* t = destination->texture;
    if (!t->image || !writeSize->width || !writeSize->height || !writeSize->depthOrArrayLayers) return;
    const uint64_t bytes = requiredBytes(*dataLayout, t->format, *writeSize);
    if (bytes == 0 || dataLayout->offset + bytes > dataSize) {
        error(device, WGPUErrorType_Validation, "WriteTexture: %llu bytes at %llu needed, %zu given",
              (unsigned long long)bytes, (unsigned long long)dataLayout->offset, dataSize);
        return;
    }
    Upload u;
    if (!upload(device, size_t(bytes), 16, u)) return;
    std::memcpy(u.data, static_cast<const uint8_t*>(data) + dataLayout->offset, size_t(bytes));
    const VkBufferImageCopy region = bufferImageRegion(u.offset, *dataLayout, *destination, *writeSize);
    const SubRange range = copyRange(*destination, *writeSize);
    device->pendingKeep.emplace_back(t);
    device->pendingWrites.push_back([t, u, region, range](VkCommandBuffer cb) {
        std::vector<VkImageMemoryBarrier2> images;
        t->track.use(t->image, range, Use::CopyDst, images);
        barriers(cb, images, {});
        vk::CmdCopyBufferToImage(cb, u.buffer, t->image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
    });
}

namespace r2vk {

VkCommandBuffer beginCommands(WGPUDeviceImpl* device) {
    VkCommandBufferAllocateInfo allocate{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    allocate.commandPool = device->pool;
    allocate.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    allocate.commandBufferCount = 1;
    VkCommandBuffer cb = VK_NULL_HANDLE;
    vk::AllocateCommandBuffers(device->device, &allocate, &cb);
    VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vk::BeginCommandBuffer(cb, &begin);
    return cb;
}

VkFence takeFence(WGPUDeviceImpl* device) {
    if (!device->freeFences.empty()) {
        VkFence f = device->freeFences.back();
        device->freeFences.pop_back();
        return f;
    }
    VkFenceCreateInfo info{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    VkFence f = VK_NULL_HANDLE;
    vk::CreateFence(device->device, &info, nullptr, &f);
    return f;
}

}  // namespace r2vk

void wgpuQueueSubmit(WGPUQueue queue, size_t commandCount, const WGPUCommandBuffer* commands) {
    Lock lock(bigLock());
    WGPUDeviceImpl* device = queue->device;
    retire(device);
    if (commandCount == 0 && device->pendingWrites.empty() && device->acquired.empty()) return;

    VkCommandBuffer cb = beginCommands(device);
    WGPUDeviceImpl::InFlight flight{0, VK_NULL_HANDLE, cb, std::move(device->pendingKeep), {}};
    device->pendingKeep.clear();
    for (auto& write : device->pendingWrites) write(cb);
    flight.writes = std::move(device->pendingWrites);
    device->pendingWrites.clear();
    for (size_t i = 0; i < commandCount; i++) {
        WGPUCommandBufferImpl* c = commands[i];
        for (auto& cmd : c->cmds) cmd(cb);
        flight.keep.emplace_back(c);  // (its commands and references, until the fence)
    }
    flight.done = std::move(device->pendingDone);
    device->pendingDone.clear();
    {  // Everything written is visible to the host once the fence signals (MapAsync reads, objects.h)
        VkMemoryBarrier2 host{VK_STRUCTURE_TYPE_MEMORY_BARRIER_2};
        host.srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
        host.srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT;
        host.dstStageMask = VK_PIPELINE_STAGE_2_HOST_BIT;
        host.dstAccessMask = VK_ACCESS_2_HOST_READ_BIT;
        VkDependencyInfo info{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
        info.memoryBarrierCount = 1;
        info.pMemoryBarriers = &host;
        vk::CmdPipelineBarrier2(cb, &info);
    }
    vk::EndCommandBuffer(cb);

    std::vector<VkSemaphoreSubmitInfo> waits;
    for (WGPUSurfaceImpl* s : device->acquired) {
        VkSemaphoreSubmitInfo w{VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO};
        w.semaphore = s->acquiredSemaphore;
        w.stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
        waits.push_back(w);
    }
    VkCommandBufferSubmitInfo info{VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO};
    info.commandBuffer = cb;
    VkSubmitInfo2 submit{VK_STRUCTURE_TYPE_SUBMIT_INFO_2};
    submit.waitSemaphoreInfoCount = uint32_t(waits.size());
    submit.pWaitSemaphoreInfos = waits.data();
    submit.commandBufferInfoCount = 1;
    submit.pCommandBufferInfos = &info;
    flight.fence = takeFence(device);
    const VkResult r = vk::QueueSubmit2(device->queue, 1, &submit, flight.fence);
    if (r != VK_SUCCESS) error(device, WGPUErrorType_Internal, "vkQueueSubmit2 %d", int(r));
    flight.serial = ++device->submitted;
    for (WGPUSurfaceImpl* s : device->acquired) {
        s->acquires[s->acquiredSlot].waitedBy = flight.serial;
        s->acquiredSemaphore = VK_NULL_HANDLE;
    }
    device->acquired.clear();
    device->inFlight.push_back(std::move(flight));
    const double now = double(std::chrono::duration_cast<std::chrono::milliseconds>(
                                  std::chrono::steady_clock::now().time_since_epoch()).count()) / 1000.0;
    if (now - device->pipelineCacheTime >= 60.0) {
        device->pipelineCacheTime = now;
        savePipelineCache(device, false);
    }
}

WGPUFuture wgpuQueueOnSubmittedWorkDone(WGPUQueue queue, WGPUQueueWorkDoneCallbackInfo callbackInfo) {
    Lock lock(bigLock());
    WGPUDeviceImpl* device = queue->device;
    return newFuture(device->instance, device->submitted, callbackInfo.mode, [callbackInfo] {
        if (callbackInfo.callback) {
            callbackInfo.callback(WGPUQueueWorkDoneStatus_Success, view(""), callbackInfo.userdata1,
                                  callbackInfo.userdata2);
        }
    });
}
