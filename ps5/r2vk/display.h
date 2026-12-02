// r2vk: the display thread (frame generation, M2 Task 2). docs/superpowers/plans/2026-12-02-ps5-frame-generation-m2.md
//
// With it, the surface hands the game an offscreen frame from a ring of 3 (GetCurrentTexture) and Present queues it;
// the thread takes the newest queued frame, acquires a swapchain image, copies the frame into it and presents it.
// The game is held back while a frame is still queued (as FIFO present held it). Frames are shown as they come for
// now; Task 3 makes frames between them, shown at presentTimes.
#pragma once

#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

struct WGPUSurfaceImpl;
struct WGPUTextureImpl;
struct WGPUSurfaceTexture;

namespace r2vk {

// Pure (host tested, tests/test_pacing.cpp). When the `shown` frames of one game frame go on screen, in ms: one
// step apart, the step being the game's `interval` over `shown` in whole display lines (at least one line); the first
// on the first line at or after `arrival`, and never before one step after the last shown (`lastShown`; -inf: none).
std::vector<double> presentTimes(double arrival, double interval, int shown, double vsync, double lastShown);

void setPresentReport(const std::string& report);  // (control.cpp: r2vkPresentReport)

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

    WGPUSurfaceImpl* surface_;
    std::vector<Frame> frames_;
    double vsync_;
    std::mutex mutex_;  // frames_, queued_, game_, stop_ (taken after the big lock, never before it)
    std::condition_variable cv_;
    int queued_ = -1, game_ = -1;
    bool stop_ = false;
    std::thread thread_;
    // stats for the 5 s report (the thread's own)
    uint64_t shown_ = 0, late_ = 0, dropped_ = 0;
    double stepSum_ = 0, lastPresent_ = 0, reportAt_ = 0;
};

}  // namespace r2vk
