// r2vk: frame generation (M2 Task 3), recorded by the display thread (display.cpp) under the big lock.
//
// Per game frame, `ingest` copies it (fg_copy) into one of two frame images and takes its quarter-size brightness
// (fg_luma); with the frame before it, block vectors (fg_flow, 16x16 pixels, radius 8 luma texels) and their 3x3
// vector median (fg_median). `make` draws a frame at time t between the two (fg_synth) into the made image. Every
// image stays in GENERAL; the passes are ordered by full memory barriers. Shaders: fg/*.comp (ours, MIT), compiled by
// fg/build.sh into the checked-in fg/*.spv.h.
#pragma once

#include <vector>

#include "objects.h"
#include "vk_mem_alloc.h"

namespace r2vk {

// Ends `cb` and submits it alone on the device's queue (big lock held), with an optional wait and signal; `keep` is
// held until its fence. Returns the submission's serial.
uint64_t submitAlone(WGPUDeviceImpl* device, VkCommandBuffer cb, const VkSemaphoreSubmitInfo* wait,
                     const VkSemaphoreSubmitInfo* signal, std::vector<Ref<RefCounted>> keep);

// A full memory barrier (all commands, writes before reads and writes)
void fullBarrier(VkCommandBuffer cb);

class FrameGen {
public:
    // Images of `width` x `height`; `ring`: the game's offscreen frames ingest reads (the display's ring)
    FrameGen(WGPUDeviceImpl* device, uint32_t width, uint32_t height, const std::vector<WGPUTextureImpl*>& ring);
    ~FrameGen();  // big lock held: waits for the device's submissions, then frees everything
    FrameGen(const FrameGen&) = delete;
    FrameGen& operator=(const FrameGen&) = delete;

    bool ok() const { return ok_; }
    uint32_t width() const { return width_; }
    uint32_t height() const { return height_; }

    void ingest(VkCommandBuffer cb, size_t ring);  // the ring's frame becomes the newest
    bool hasPair() const { return count_ >= 2; }   // made frames can be drawn
    void forget() { count_ = 0; }                  // the next ingest starts again (a pause, a gap)
    void make(VkCommandBuffer cb, float t);        // the made image: the frame at t (0 the last, 1 the newest)
    VkImage made() const { return made_.image; }
    VkImage newest() const { return frames_[cur_].image; }

    // Sharpening (M2 Task 5, fg_sharpen): `source` sharpened by `amount` (0-1) into the sharp image, returned (rgba8,
    // GENERAL, for blitInto). Ring: the game's ring frame `ring` as it is (frame generation not running).
    enum class Source { Made, Newest, Ring, Sharp };  // (Sharp: the sharp image, for hdr only)
    VkImage sharpen(VkCommandBuffer cb, Source source, size_t ring, float amount);
    // HDR10 output (fg_hdr): `source` turned into BT.2100 PQ in the hdr image, returned (rgba16f, GENERAL, for
    // blitInto into an HDR10 swapchain image). The game's white at paperNits, its highlights lifted up to peakNits
    // (= paperNits: none). Ring: the game's ring frame `ring` as it is.
    VkImage hdr(VkCommandBuffer cb, Source source, size_t ring, float paperNits, float peakNits);

    // On the console (R2_FG_SELFTEST=1): a pattern moved 8 px is made at t = 0.5 moved 4 px ("framegen shift ok"),
    // two unrelated pictures give the new one ("framegen cut ok"), a soft edge sharpened at 1 is steeper and at 0
    // unchanged ("framegen sharpen ok"). Takes the big lock.
    static void selfTest(WGPUDeviceImpl* device);
    static void sharpenTest(WGPUDeviceImpl* device);  // (selfTest's soft edge; big lock held)

private:
    struct Image {
        VkImage image = VK_NULL_HANDLE;
        VmaAllocation allocation = nullptr;
        VkImageView view = VK_NULL_HANDLE;
    };
    bool makeImage(Image& out, VkFormat format, uint32_t w, uint32_t h);
    VkPipeline makePipeline(const uint32_t* code, size_t bytes, VkPipelineLayout layout);
    void initLayouts(VkCommandBuffer cb);
    void lumaPass(VkCommandBuffer cb, int slot);
    void vectorPass(VkCommandBuffer cb);  // last = 1 - cur_, new = cur_
    void dispatch(VkCommandBuffer cb, VkPipeline p, VkPipelineLayout l, VkDescriptorSet s, uint32_t w, uint32_t h,
                  uint32_t gx, uint32_t gy);

    WGPUDeviceImpl* device_;
    uint32_t width_, height_;
    std::vector<WGPUTextureImpl*> ring_;
    bool ok_ = false, fresh_ = true;
    int cur_ = 0, count_ = 0;
    Image frames_[2], lumas_[2], raw_, vectors_, made_, sharp_, hdr_;
    VkBuffer totals_ = VK_NULL_HANDLE;
    VmaAllocation totalsAllocation_ = nullptr;
    std::vector<VkImageView> ringViews_;
    VkSampler sampler_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout twoLayout_ = VK_NULL_HANDLE, flowLayout_ = VK_NULL_HANDLE, synthLayout_ = VK_NULL_HANDLE;
    VkPipelineLayout two_ = VK_NULL_HANDLE, flow_ = VK_NULL_HANDLE, synth_ = VK_NULL_HANDLE;
    VkPipeline copyPipe_ = VK_NULL_HANDLE, lumaPipe_ = VK_NULL_HANDLE, flowPipe_ = VK_NULL_HANDLE,
               medianPipe_ = VK_NULL_HANDLE, synthPipe_ = VK_NULL_HANDLE, sharpPipe_ = VK_NULL_HANDLE,
               hdrPipe_ = VK_NULL_HANDLE;
    VkDescriptorPool pool_ = VK_NULL_HANDLE;
    std::vector<VkDescriptorSet> copySets_;  // [ring * 2 + slot]
    VkDescriptorSet lumaSets_[2]{}, flowSets_[2]{}, medianSet_ = VK_NULL_HANDLE, synthSets_[2]{};
    VkDescriptorSet sharpMadeSet_ = VK_NULL_HANDLE, sharpFrameSets_[2]{};
    std::vector<VkDescriptorSet> sharpRingSets_;
    VkDescriptorSet hdrMadeSet_ = VK_NULL_HANDLE, hdrFrameSets_[2]{}, hdrSharpSet_ = VK_NULL_HANDLE;
    std::vector<VkDescriptorSet> hdrRingSets_;
};

}  // namespace r2vk
