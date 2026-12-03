// r2vk: the display thread (frame generation, M2 Task 2). docs/superpowers/plans/2026-12-02-ps5-frame-generation-m2.md
//
// With it, the surface hands the game an offscreen frame from a ring of 3 (GetCurrentTexture) and Present queues it;
// the thread takes the newest queued frame, acquires a swapchain image, copies the frame into it and presents it.
// The game is held back while a frame is still queued (as FIFO present held it). With frame generation on (framegen.h)
// the frames made between the last game frame and this one are shown first, then this one, at presentTimes.
#pragma once

#include <condition_variable>
#include <functional>
#include <memory>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

struct WGPUSurfaceImpl;
struct WGPUTextureImpl;
struct WGPUSurfaceTexture;
struct R2vkPresentOptions;
typedef struct VkCommandBuffer_T* VkCommandBuffer;

namespace r2vk {

// Pure (host tested, tests/test_pacing.cpp). When the `shown` frames of one game frame go on screen, in ms: one
// step apart, the step being the game's `interval` over `shown` in whole display lines (at least one line); the first
// on the first line at or after `arrival`, and never before one step after the last shown (`lastShown`; -inf: none).
std::vector<double> presentTimes(double arrival, double interval, int shown, double vsync, double lastShown);

// Pure (host tested, tests/test_multiplier.cpp). Frames shown per game frame: frame generation `mode` (0 off, 1 Auto,
// 2-4 fixed) against the display lines the game's frame interval covers (more than the lines would pile up), at most
// 4; 1 while the port's menu is open, with memory low, after a gap over kFrameGapMs (loading) or before an interval.
constexpr double kFrameGapMs = 100.0;
int multiplier(int mode, double gameIntervalMs, double displayHz, double gapMs, bool menuOpen, bool memoryLow);

void setPresentReport(const std::string& report);  // (control.cpp: r2vkPresentReport)
void setDisplayRates(const std::vector<int>& rates);  // (control.cpp: r2vkDisplayRates; surface.cpp sets them)
class FrameGen;

class Display {
public:
    // Starts the thread; the ring is made of `ring` textures of the surface's size and format
    Display(WGPUSurfaceImpl* surface, std::vector<WGPUTextureImpl*> ring, double vsyncMs);
    ~Display();  // stops and joins the thread (not under r2vk's big lock: the thread may be waiting for it)
    Display(const Display&) = delete;
    Display& operator=(const Display&) = delete;

    void acquire(WGPUSurfaceTexture* out);  // under the big lock (GetCurrentTexture)
    int present();                          // not under the big lock (Present): WGPUStatus

private:
    enum class State { Free, Game, Queued, Showing };
    struct Frame {
        WGPUTextureImpl* texture;
        State state;
        double queuedAt;
    };
    void run();
    bool lockBig();  // the big lock, polled so a stop is seen; false: stopping
    bool applyRate(const R2vkPresentOptions& options);  // (the display mode's rate; false: stopping)
    bool applyHdr(bool want);  // (HDR10 output on or off, the swapchain made again; false: stopping)
    // One frame on screen: a swapchain image acquired, `record` fills it (big lock held), submitted and presented
    // at `at` (ms, steady clock; 0: now) when pacing. False: stopping.
    bool show(const std::function<void(VkCommandBuffer, WGPUTextureImpl*)>& record, double at, bool pace);

    WGPUSurfaceImpl* surface_;
    std::vector<Frame> frames_;
    double vsync_;
    std::mutex mutex_;  // frames_, queued_, game_, stop_ (taken after the big lock, never before it)
    std::condition_variable cv_;
    int queued_ = -1, game_ = -1;
    bool stop_ = false;
    std::thread thread_;
    std::unique_ptr<FrameGen> fg_;  // (the thread's; made on first use, under the big lock)
    double lastArrival_ = 0, interval_ = 0, lastShown_ = 0;
    int failedHz_ = 0;  // a display rate that could not be set
    bool hdrFailed_ = false;  // HDR10 output could not be set up: not tried again until HDR is turned off
    // stats for the 5 s report (the thread's own)
    uint64_t shown_ = 0, made_ = 0, skipped_ = 0, late_ = 0, dropped_ = 0;  // skipped: a newer one came
    double stepSum_ = 0, lastPresent_ = 0, reportAt_ = 0;
};

}  // namespace r2vk
