// r2vk: the display thread (display.h), with frame generation (framegen.h).
//
// Ordering: the game's rendering of a frame is submitted before its Present (Aurora submits, then presents), and the
// thread's use of it is submitted after that Present: one queue, submission order, so the barrier from the texture's
// tracked state covers the game's writes. A frame is Free again once the submission reading it is made: the game's
// next use of it is submitted later still. The swapchain is the thread's alone. Frame generation's own images are
// ordered by full barriers at the start of each pass (framegen.cpp), which also cover earlier submissions.
#include "display.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>

#include "r2vk/control.h"
#include "core.h"
#include "framegen.h"
#include "objects.h"

namespace r2vk {
namespace {

double nowMs() {
    return double(std::chrono::duration_cast<std::chrono::microseconds>(
                      std::chrono::steady_clock::now().time_since_epoch()).count()) / 1000.0;
}

constexpr double kGapMs = kFrameGapMs;  // a longer wait between game frames (loading): the new frame alone

// Device memory near its budget (VMA's heap budgets, device-local heaps over 90 %): no frame generation then (its
// frames and vectors are ~40 MB at 1080p). Read at most once a second.
bool memoryLow(WGPUDeviceImpl* device) {
    static double checkedAt = -1e9;
    static bool low = false;
    const double now = nowMs();
    if (now - checkedAt < 1000.0) return low;
    checkedAt = now;
    const VkPhysicalDeviceMemoryProperties* props = nullptr;
    vmaGetMemoryProperties(device->vma, &props);
    VmaBudget budgets[VK_MAX_MEMORY_HEAPS];
    vmaGetHeapBudgets(device->vma, budgets);
    bool now_low = false;
    for (uint32_t i = 0; props && i < props->memoryHeapCount; i++) {
        if (!(props->memoryHeaps[i].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) || !budgets[i].budget) continue;
        if (double(budgets[i].usage) > 0.9 * double(budgets[i].budget)) now_low = true;
    }
    if (now_low != low) log("display: device memory %s: frame generation %s", now_low ? "low" : "back",
                            now_low ? "paused" : "resumed");
    low = now_low;
    return low;
}

// a GENERAL rgba8 image of frame generation's, blitted into the swapchain image (the blit converts to its format)
void blitInto(VkCommandBuffer cb, VkImage src, WGPUTextureImpl* dst, uint32_t w, uint32_t h) {
    std::vector<VkImageMemoryBarrier2> images;
    dst->track.use(dst->image, {0, 1, 0, 1}, Use::CopyDst, images);
    barriers(cb, images, {});
    VkImageBlit region{};
    region.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    region.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    region.srcOffsets[1] = {int32_t(std::min(w, dst->width)), int32_t(std::min(h, dst->height)), 1};
    region.dstOffsets[1] = region.srcOffsets[1];
    vk::CmdBlitImage(cb, src, VK_IMAGE_LAYOUT_GENERAL, dst->image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region,
                     VK_FILTER_NEAREST);
}

}  // namespace

Display::Display(WGPUSurfaceImpl* surface, std::vector<WGPUTextureImpl*> ring, double vsyncMs)
    : surface_(surface), vsync_(vsyncMs) {
    for (WGPUTextureImpl* t : ring) frames_.push_back({t, State::Free, 0});
    reportAt_ = nowMs() + 5000;
    thread_ = std::thread([this] { run(); });
    log("display: thread started, %zu frames %ux%u, line %.2f ms", frames_.size(), ring.empty() ? 0 : ring[0]->width,
        ring.empty() ? 0 : ring[0]->height, vsync_);
}

Display::~Display() {
    {
        std::lock_guard<std::mutex> l(mutex_);
        stop_ = true;
    }
    cv_.notify_all();
    if (thread_.joinable()) thread_.join();
    Lock big(bigLock());
    fg_.reset();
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

bool Display::show(const std::function<void(VkCommandBuffer, WGPUTextureImpl*)>& record, double at, bool pace) {
    WGPUSurfaceImpl* s = surface_;
    WGPUDeviceImpl* device = s->device;
    // a swapchain image: its acquire semaphore's last waiting submission done first. Polled, the big lock taken only to
    // look (a wait under it held every other thread for up to a frame: the profile's big lock waits)
    const size_t slot = s->nextAcquire;
    s->nextAcquire = (slot + 1) % s->acquires.size();
    auto& acq = s->acquires[slot];
    while (acq.waitedBy) {
        if (!lockBig()) return false;
        retire(device);
        const bool done = device->completed >= acq.waitedBy;
        bigLock().unlock();
        if (done) {
            acq.waitedBy = 0;
            break;
        }
        std::this_thread::sleep_for(std::chrono::microseconds(250));
    }
    uint32_t index = 0;
    VkResult r = vk::AcquireNextImageKHR(device->device, s->swapchain, UINT64_MAX, acq.semaphore, VK_NULL_HANDLE,
                                         &index);  // (waits for a line under FIFO: not under the big lock)
    if (r != VK_SUCCESS && r != VK_SUBOPTIMAL_KHR) {
        log("display: vkAcquireNextImageKHR %d", int(r));
        std::this_thread::sleep_for(std::chrono::milliseconds(16));
        return true;
    }
    // paced: presented half a line before its line, so FIFO puts it there
    if (pace && at > 0) {
        const double wait = at - 0.5 * vsync_ - nowMs();
        if (wait > 0) std::this_thread::sleep_for(std::chrono::microseconds(int64_t(wait * 1000.0)));
    }
    if (!lockBig()) return false;
    WGPUTextureImpl* dst = s->images[index].get();
    retire(device);
    VkCommandBuffer cb = beginCommands(device);
    record(cb, dst);
    std::vector<VkImageMemoryBarrier2> images;
    dst->track.use(dst->image, {0, 1, 0, 1}, Use::Present, images);
    barriers(cb, images, {});
    VkSemaphoreSubmitInfo wait{VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO};
    wait.semaphore = acq.semaphore;
    wait.stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    VkSemaphoreSubmitInfo signal{VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO};
    signal.semaphore = s->rendered[index];
    signal.stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    acq.waitedBy = submitAlone(device, cb, &wait, &signal, {});
    VkPresentInfoKHR present{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
    present.waitSemaphoreCount = 1;
    present.pWaitSemaphores = &s->rendered[index];
    present.swapchainCount = 1;
    present.pSwapchains = &s->swapchain;
    present.pImageIndices = &index;
    r = vk::QueuePresentKHR(device->queue, &present);
    bigLock().unlock();
    if (r != VK_SUCCESS && r != VK_SUBOPTIMAL_KHR) log("display: vkQueuePresentKHR %d", int(r));
    const double now = nowMs();
    if (shown_ > 0) stepSum_ += now - lastPresent_;
    lastPresent_ = now;
    shown_++;
    return true;
}

// The display's rate as the options ask (r2vk/control.h wantedHz): the mode changed between frames. A rate that
// failed is not tried again until another is asked for. False: stopping.
bool Display::applyRate(const R2vkPresentOptions& options) {
    int rates[8];
    const int count = std::min(r2vkDisplayRates(rates, 8), 8);
    const int hz = wantedHz(options, rates, count);
    const int current = int(std::lround(1000.0 / vsync_));
    if (hz == current || hz == failedHz_) return true;
    if (!lockBig()) return false;
    if (surface_->changeRate(hz)) {
        vsync_ = surface_->lineMs;
        lastShown_ = 0;
        failedHz_ = 0;
    } else {
        failedHz_ = hz;
    }
    bigLock().unlock();
    return true;
}

// HDR10 output as asked (Display > HDR, where r2vkHdrAvailable): the swapchain made again between frames. One that
// failed is not tried again until HDR is turned off. False: stopping.
bool Display::applyHdr(bool want) {
    if (!want) hdrFailed_ = false;
    if (want == surface_->hdr || (want && hdrFailed_)) return true;
    if (!lockBig()) return false;
    if (!surface_->setHdr(want) && want) {
        hdrFailed_ = true;
        log("display: HDR10 output could not be set up: SDR");
    }
    bigLock().unlock();
    return true;
}

void Display::run() {
    WGPUDeviceImpl* device = surface_->device;
    if (const char* e = std::getenv("R2_FG_SELFTEST"); e && std::strcmp(e, "1") == 0) FrameGen::selfTest(device);
    std::vector<WGPUTextureImpl*> ring;
    for (const Frame& f : frames_) ring.push_back(f.texture);
    for (;;) {
        {
            std::unique_lock<std::mutex> l(mutex_);
            cv_.wait(l, [this] { return queued_ >= 0 || stop_; });
            if (stop_) return;
        }
        // what to show: the options (r2vk/control.h), the game's frame interval, a gap
        const R2vkPresentOptions options = presentOptions();
        if (!applyRate(options)) return;
        if (!applyHdr(options.hdr && r2vkHdrAvailable())) return;
        const bool hdrOn = surface_->hdr;  // (set by this thread only)
        setHdrState(hdrOn ? 1 : hdrFailed_ ? 2 : 0);
        // HDR10: the game's white at the brightness asked for; its highlights lifted, but not with the menu open
        const float paper = float(options.hdrPaperNits);
        const float peak = options.paused ? paper : float(options.hdrPeakNits);
        const double arrival = nowMs();
        const double gap = lastArrival_ > 0 ? arrival - lastArrival_ : 1e9;
        lastArrival_ = arrival;
        if (gap <= kGapMs) interval_ = interval_ > 0 ? 0.8 * interval_ + 0.2 * gap : gap;
        const bool low = (options.frameGeneration != 0 || options.sharpness > 0) && memoryLow(device);
        const int shown = multiplier(options.frameGeneration, interval_, 1000.0 / vsync_, gap, options.paused, low);
        const bool generate = shown > 1;
        const float sharp = float(options.sharpness) / 100.0f;  // (0: no pass)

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
        if (nowMs() - queuedAt > 1.5 * vsync_) late_++;  // (waited over a line and a half to be taken)
        WGPUTextureImpl* game = frames_[idx].texture;
        if ((generate || (sharp > 0 && !low) || hdrOn) &&
            (!fg_ || fg_->width() != game->width || fg_->height() != game->height)) {
            fg_.reset();
            fg_ = std::make_unique<FrameGen>(device, game->width, game->height, ring);
        }
        if (hdrOn && !(fg_ && fg_->ok())) {  // (no HDR10 pass: the PQ picture cannot be made, so SDR)
            log("display: no HDR10 pass (frame generation's images not made): SDR");
            surface_->setHdr(false);
            hdrFailed_ = true;
            bigLock().unlock();
            std::lock_guard<std::mutex> l(mutex_);
            frames_[idx].state = State::Free;  // (this frame not shown; the next one is, in SDR)
            continue;
        }
        // A frame of frame generation's (or the ring's) into the swapchain image: sharpened if asked, turned into
        // BT.2100 PQ for HDR10 output, then blitted (the blit converts to the swapchain's format)
        auto output = [&](VkCommandBuffer cb, FrameGen::Source source, size_t ring, WGPUTextureImpl* dst, uint32_t w,
                          uint32_t h) {
            VkImage image = source == FrameGen::Source::Made ? fg_->made() : fg_->newest();
            if (sharp > 0) {
                image = fg_->sharpen(cb, source, ring, sharp);
                source = FrameGen::Source::Sharp;
            }
            if (hdrOn) image = fg_->hdr(cb, source, ring, paper, peak);
            blitInto(cb, image, dst, w, h);
        };
        const bool fgReady = generate && fg_ && fg_->ok();
        if (fgReady) {  // the game's frame into frame generation (its copy, brightness, vectors)
            VkCommandBuffer cb = beginCommands(device);
            fg_->ingest(cb, size_t(idx));
            submitAlone(device, cb, nullptr, nullptr, {Ref<RefCounted>(game)});
            std::lock_guard<std::mutex> l(mutex_);
            frames_[idx].state = State::Free;
        } else if (fg_ && !hdrOn && ((options.frameGeneration == 0 && sharp == 0) || low)) {
            fg_.reset();  // (off, or memory low: its frames and vectors given back; kept for HDR10's pass)
        } else if (fg_) {
            fg_->forget();  // (paused, a gap, nothing to make: the next pair starts again)
        }
        bigLock().unlock();

        if (fgReady) {
            const int count = fg_->hasPair() ? shown : 1;
            const std::vector<double> at = presentTimes(arrival, interval_, count, vsync_, lastShown_);
            const uint32_t w = fg_->width(), h = fg_->height();
            // A newer game frame waiting ends this one's frames: the game never waits for made frames (it would
            // then run at the display's rate over the frames shown, and the measured interval would keep it there).
            auto newer = [this] {
                std::lock_guard<std::mutex> l(mutex_);
                return queued_ >= 0;
            };
            bool cut = false;
            for (int k = 1; k < count && !(cut = newer()); k++) {
                const float t = float(k) / float(count);
                if (!show([&](VkCommandBuffer cb, WGPUTextureImpl* dst) {
                        fg_->make(cb, t);
                        output(cb, FrameGen::Source::Made, 0, dst, w, h);
                    }, at[k - 1], options.pacing)) {
                    return;
                }
                made_++;
                lastShown_ = at[k - 1];
            }
            if (!cut && !newer()) {
                if (!show([&](VkCommandBuffer cb, WGPUTextureImpl* dst) {
                        output(cb, FrameGen::Source::Newest, 0, dst, w, h);
                    },
                          at[count - 1], options.pacing)) {
                    return;
                }
                lastShown_ = at[count - 1];
            } else {
                skipped_++;
            }
        } else if ((sharp > 0 || hdrOn) && fg_ && fg_->ok() && fg_->width() == game->width &&
                   fg_->height() == game->height) {
            // passed through, sharpened and/or HDR10: the game's frame through those passes, blitted into the
            // swapchain image
            const bool ok = show(
                [&](VkCommandBuffer cb, WGPUTextureImpl* dst) {
                    output(cb, FrameGen::Source::Ring, size_t(idx), dst, game->width, game->height);
                    std::lock_guard<std::mutex> l(mutex_);
                    frames_[idx].state = State::Free;  // (its last reader is in this submission)
                },
                0, false);
            if (!ok) return;
            lastShown_ = nowMs();
        } else {  // passed through: the game's frame copied into the swapchain image
            const bool ok = show(
                [&](VkCommandBuffer cb, WGPUTextureImpl* dst) {
                    std::vector<VkImageMemoryBarrier2> images;
                    game->track.use(game->image, {0, 1, 0, 1}, Use::CopySrc, images);
                    dst->track.use(dst->image, {0, 1, 0, 1}, Use::CopyDst, images);
                    barriers(cb, images, {});
                    VkImageCopy region{};
                    region.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
                    region.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
                    region.extent = {std::min(game->width, dst->width), std::min(game->height, dst->height), 1};
                    vk::CmdCopyImage(cb, game->image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, dst->image,
                                     VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
                    std::lock_guard<std::mutex> l(mutex_);
                    frames_[idx].state = State::Free;  // (its last reader is in this submission)
                },
                0, false);
            if (!ok) return;
            lastShown_ = nowMs();
        }

        // the 5 s report: frames shown, made, late (queued over a line and a half), dropped, the mean step
        const double now = nowMs();
        if (now >= reportAt_) {
            std::lock_guard<std::mutex> l(mutex_);  // (dropped_ is the game thread's)
            char line[320];
            std::snprintf(line, sizeof line,
                          "display: %llu shown, %llu made, %llu skipped, %llu late, %llu dropped, step %.1f ms, "
                          "game %.1f ms, frame generation %d (x%d), %.0f Hz, sharpness %d, %s",
                          (unsigned long long)shown_, (unsigned long long)made_, (unsigned long long)skipped_,
                          (unsigned long long)late_,
                          (unsigned long long)dropped_, shown_ > 1 ? stepSum_ / double(shown_ - 1) : 0.0, interval_,
                          options.frameGeneration, generate ? shown : 1, 1000.0 / vsync_, options.sharpness,
                          hdrOn ? "HDR10" : "SDR");
            log("%s", line);
            setPresentReport(line);
            shown_ = made_ = skipped_ = late_ = dropped_ = 0;
            stepSum_ = 0;
            reportAt_ = now + 5000;
        }
    }
}

}  // namespace r2vk
