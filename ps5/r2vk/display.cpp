// r2vk: the display thread (display.h). Frames are passed through for now (frame generation comes in M2 Task 3).
//
// Ordering: the game's rendering of a frame is submitted before its Present (Aurora submits, then presents), and the
// thread's copy of it is submitted after that Present: one queue, submission order, so the copy's barrier (from the
// texture's tracked state) covers the game's writes. A frame is Free again once its copy is submitted: the game's
// next use of it is submitted later still. The swapchain is the thread's alone.
#include "display.h"

#include <chrono>
#include <cstdio>

#include "core.h"
#include "objects.h"

namespace r2vk {
namespace {

double nowMs() {
    return double(std::chrono::duration_cast<std::chrono::microseconds>(
                      std::chrono::steady_clock::now().time_since_epoch()).count()) / 1000.0;
}

}  // namespace

Display::Display(WGPUSurfaceImpl* surface, std::vector<WGPUTextureImpl*> ring, double vsyncMs)
    : surface_(surface), vsync_(vsyncMs) {
    for (WGPUTextureImpl* t : ring) frames_.push_back({t, State::Free, 0});
    reportAt_ = nowMs() + 5000;
    thread_ = std::thread([this] { run(); });
    log("display: thread started, %zu frames %ux%u, line %.2f ms; frame generation off (M2 Task 2)", frames_.size(),
        ring.empty() ? 0 : ring[0]->width, ring.empty() ? 0 : ring[0]->height, vsync_);
}

Display::~Display() {
    {
        std::lock_guard<std::mutex> l(mutex_);
        stop_ = true;
    }
    cv_.notify_all();
    if (thread_.joinable()) thread_.join();
    Lock big(bigLock());
    for (Frame& f : frames_) release(f.texture);
}

bool Display::lockBig() {
    // (polled: the surface may be reconfigured or destroyed by a thread holding the big lock and joining this one)
    while (!bigLock().try_lock()) {
        {
            std::lock_guard<std::mutex> l(mutex_);
            if (stop_) return false;
        }
        std::this_thread::sleep_for(std::chrono::microseconds(50));
    }
    return true;
}

void Display::acquire(WGPUSurfaceTexture* out) {
    std::lock_guard<std::mutex> l(mutex_);
    out->texture = nullptr;
    if (game_ >= 0) frames_[game_].state = State::Free;  // (acquired twice without a present: the last one counts)
    for (size_t i = 0; i < frames_.size(); i++) {
        if (frames_[i].state != State::Free) continue;
        frames_[i].state = State::Game;
        game_ = int(i);
        addRef(frames_[i].texture);
        out->texture = frames_[i].texture;
        out->status = WGPUSurfaceGetCurrentTextureStatus_SuccessOptimal;
        return;
    }
    game_ = -1;
    out->status = WGPUSurfaceGetCurrentTextureStatus_Timeout;  // (cannot happen with 3: one queued, one showing)
}

int Display::present() {
    {  // held back while a frame is still queued, as a FIFO present held the game (100 ms at most)
        std::unique_lock<std::mutex> l(mutex_);
        cv_.wait_for(l, std::chrono::milliseconds(100), [this] { return queued_ < 0 || stop_; });
    }
    Lock big(bigLock());
    std::lock_guard<std::mutex> l(mutex_);
    if (game_ < 0) return WGPUStatus_Error;
    if (queued_ >= 0) {  // (the wait timed out: the newer one replaces it)
        frames_[queued_].state = State::Free;
        dropped_++;
    }
    queued_ = game_;
    game_ = -1;
    frames_[queued_].state = State::Queued;
    frames_[queued_].queuedAt = nowMs();
    cv_.notify_all();
    return WGPUStatus_Success;
}

void Display::run() {
    WGPUSurfaceImpl* s = surface_;
    WGPUDeviceImpl* device = s->device;
    for (;;) {
        {
            std::unique_lock<std::mutex> l(mutex_);
            cv_.wait(l, [this] { return queued_ >= 0 || stop_; });
            if (stop_) return;
        }
        // a swapchain image: its acquire semaphore's last waiting submission done first (under the big lock)
        const size_t slot = s->nextAcquire;
        s->nextAcquire = (slot + 1) % s->acquires.size();
        auto& acq = s->acquires[slot];
        if (acq.waitedBy) {
            if (!lockBig()) return;
            waitSerial(device, acq.waitedBy, UINT64_MAX);
            bigLock().unlock();
            acq.waitedBy = 0;
        }
        uint32_t index = 0;
        VkResult r = vk::AcquireNextImageKHR(device->device, s->swapchain, UINT64_MAX, acq.semaphore, VK_NULL_HANDLE,
                                             &index);  // (waits for a line under FIFO: not under the big lock)
        if (r != VK_SUCCESS && r != VK_SUBOPTIMAL_KHR) {
            log("display: vkAcquireNextImageKHR %d", int(r));
            std::this_thread::sleep_for(std::chrono::milliseconds(16));
            continue;
        }
        if (!lockBig()) return;
        int idx;
        double queuedAt;
        {
            std::lock_guard<std::mutex> l(mutex_);
            idx = queued_;  // (the newest)
            queued_ = -1;
            frames_[idx].state = State::Showing;
            queuedAt = frames_[idx].queuedAt;
        }
        cv_.notify_all();
        WGPUTextureImpl* src = frames_[idx].texture;
        WGPUTextureImpl* dst = s->images[index].get();
        retire(device);
        VkCommandBuffer cb = beginCommands(device);
        std::vector<VkImageMemoryBarrier2> images;
        src->track.use(src->image, {0, 1, 0, 1}, Use::CopySrc, images);
        dst->track.use(dst->image, {0, 1, 0, 1}, Use::CopyDst, images);
        barriers(cb, images, {});
        VkImageCopy region{};
        region.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        region.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        region.extent = {std::min(src->width, dst->width), std::min(src->height, dst->height), 1};
        vk::CmdCopyImage(cb, src->image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, dst->image,
                         VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
        images.clear();
        dst->track.use(dst->image, {0, 1, 0, 1}, Use::Present, images);
        barriers(cb, images, {});
        vk::EndCommandBuffer(cb);

        VkSemaphoreSubmitInfo wait{VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO};
        wait.semaphore = acq.semaphore;
        wait.stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
        VkSemaphoreSubmitInfo signal{VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO};
        signal.semaphore = s->rendered[index];
        signal.stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
        VkCommandBufferSubmitInfo commands{VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO};
        commands.commandBuffer = cb;
        VkSubmitInfo2 submit{VK_STRUCTURE_TYPE_SUBMIT_INFO_2};
        submit.waitSemaphoreInfoCount = 1;
        submit.pWaitSemaphoreInfos = &wait;
        submit.commandBufferInfoCount = 1;
        submit.pCommandBufferInfos = &commands;
        submit.signalSemaphoreInfoCount = 1;
        submit.pSignalSemaphoreInfos = &signal;
        VkFence fence = takeFence(device);
        r = vk::QueueSubmit2(device->queue, 1, &submit, fence);
        if (r != VK_SUCCESS) error(device, WGPUErrorType_Internal, "vkQueueSubmit2 (display) %d", int(r));
        const uint64_t serial = ++device->submitted;
        WGPUDeviceImpl::InFlight flight{serial, fence, cb, {}, {}};
        flight.keep.emplace_back(src);
        device->inFlight.push_back(std::move(flight));
        acq.waitedBy = serial;
        {
            std::lock_guard<std::mutex> l(mutex_);
            frames_[idx].state = State::Free;
        }
        VkPresentInfoKHR present{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
        present.waitSemaphoreCount = 1;
        present.pWaitSemaphores = &s->rendered[index];
        present.swapchainCount = 1;
        present.pSwapchains = &s->swapchain;
        present.pImageIndices = &index;
        r = vk::QueuePresentKHR(device->queue, &present);
        bigLock().unlock();
        if (r != VK_SUCCESS && r != VK_SUBOPTIMAL_KHR) log("display: vkQueuePresentKHR %d", int(r));

        // the 5 s report: frames shown, made (0 until Task 3), late (queued over a line and a half), the mean step
        const double now = nowMs();
        if (shown_ > 0) stepSum_ += now - lastPresent_;
        lastPresent_ = now;
        shown_++;
        if (now - queuedAt > 1.5 * vsync_) late_++;
        if (now >= reportAt_) {
            std::lock_guard<std::mutex> l(mutex_);  // (dropped_ is the game thread's)
            char line[160];
            std::snprintf(line, sizeof line, "display: %llu shown, 0 made, %llu late, %llu dropped, step %.1f ms",
                          (unsigned long long)shown_, (unsigned long long)late_, (unsigned long long)dropped_,
                          shown_ > 1 ? stepSum_ / double(shown_ - 1) : 0.0);
            log("%s", line);
            setPresentReport(line);
            shown_ = late_ = dropped_ = 0;
            stepSum_ = 0;
            reportAt_ = now + 5000;
        }
    }
}

}  // namespace r2vk
