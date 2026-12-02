// r2vk: the queue: submissions (the encoders' lists recorded into Vulkan, in order), fences, work-done futures.
#include "core.h"
#include "objects.h"

using namespace r2vk;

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
