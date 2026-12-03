// r2vk: the objects behind webgpu.h's handles (struct WGPUXxxImpl), and what they share.
//
// Threads: every entry point that touches shared state holds r2vk::bigLock() (Aurora calls WebGPU from its render
// worker and from the game thread). Commands are not recorded into Vulkan when the encoder is used: an encoder keeps
// a list (Cmd), and Queue::Submit records every list into one Vulkan command buffer, in submission order, with the
// barrier trackers (tracker.h) of the textures and buffers. So queue writes made after an encoder was recorded but
// before it was submitted come first, as WebGPU says, and the barriers always see the true previous use.
//
// Lifetime: a handle is reference counted (AddRef / Release). Commands hold references to what they use; a
// submission keeps them until its fence signals. An object at zero references is therefore unused by the GPU and
// is freed at once; Destroy() frees the Vulkan objects after the last submission so far.
#pragma once

#include <atomic>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>
#include <variant>
#include <vector>

#include <vulkan/vulkan_core.h>
#include <webgpu/webgpu.h>

#include "formats.h"
#include "pools.h"
#include "staging.h"
#include "tracker.h"
#include "vk.h"
#include "wgsl.h"

typedef struct VmaAllocator_T* VmaAllocator;
typedef struct VmaAllocation_T* VmaAllocation;

namespace r2vk {
class Display;  // (display.h)

struct RefCounted {
    std::atomic<uint32_t> refs{1};
    virtual ~RefCounted() = default;
};
void addRef(RefCounted* object);
void release(RefCounted* object);  // deletes the object (under the big lock) at zero

// An owned reference
template <class T> class Ref {
public:
    Ref() = default;
    Ref(T* object) : p_(object) {  // takes a new reference
        if (p_) addRef(p_);
    }
    static Ref adopt(T* object) {  // takes over the creator's reference
        Ref r;
        r.p_ = object;
        return r;
    }
    Ref(const Ref& o) : Ref(o.p_) {}
    Ref(Ref&& o) noexcept : p_(o.p_) { o.p_ = nullptr; }
    Ref& operator=(Ref o) noexcept {
        std::swap(p_, o.p_);
        return *this;
    }
    ~Ref() {
        if (p_) release(p_);
    }
    T* get() const { return p_; }
    T* operator->() const { return p_; }
    explicit operator bool() const { return p_ != nullptr; }
    T* detach() {  // gives the reference away (to a caller of a Create function)
        T* p = p_;
        p_ = nullptr;
        return p;
    }

private:
    T* p_ = nullptr;
};

std::recursive_mutex& bigLock();
// The big lock held for a scope; its wait timed for the profile when R2_VK_PROFILE=1 (r2vk/profile.h)
class Lock {
public:
    explicit Lock(std::recursive_mutex& m);
    ~Lock() { m_.unlock(); }
    Lock(const Lock&) = delete;
    Lock& operator=(const Lock&) = delete;

private:
    std::recursive_mutex& m_;
};

std::string str(WGPUStringView view);
WGPUStringView view(const char* text);  // (a static string)

}  // namespace r2vk

// --- the handles -----------------------------------------------------------------------------------------------

struct WGPUInstanceImpl : r2vk::RefCounted {
    VkInstance instance = VK_NULL_HANDLE;
    VkPhysicalDevice physical = VK_NULL_HANDLE;
    VkPhysicalDeviceProperties properties{};
    VkPhysicalDeviceFeatures features{};
    uint32_t family = 0;  // the graphics + compute queue family

    // Futures (RequestAdapter, RequestDevice, OnSubmittedWorkDone, MapAsync): ready when the device's completed
    // serial reaches `serial` (0: ready at once); `fire` runs the callback once
    struct Future {
        uint64_t serial = 0;
        WGPUCallbackMode mode = WGPUCallbackMode_AllowProcessEvents;
        std::function<void()> fire;
    };
    std::unordered_map<uint64_t, Future> futures;
    uint64_t nextFuture = 1;
    WGPUDeviceImpl* device = nullptr;  // (one device)
    ~WGPUInstanceImpl() override;
};

struct WGPUAdapterImpl : r2vk::RefCounted {
    r2vk::Ref<WGPUInstanceImpl> instance;
};

struct WGPUSurfaceImpl;
struct WGPUSamplerImpl;
struct WGPURenderPipelineImpl;

struct WGPUDeviceImpl : r2vk::RefCounted {
    WGPUInstanceImpl* instance = nullptr;
    r2vk::Ref<WGPUAdapterImpl> adapter;
    VkDevice device = VK_NULL_HANDLE;
    VkQueue queue = VK_NULL_HANDLE;
    uint32_t family = 0;
    VmaAllocator vma = nullptr;
    VkCommandPool pool = VK_NULL_HANDLE;
    WGPUQueueImpl* queueObject = nullptr;
    WGPULimits limits{};
    std::vector<WGPUFeatureName> features;
    WGPUUncapturedErrorCallbackInfo onError{};
    WGPUDeviceLostCallbackInfo onLost{};
    WGPULoggingCallbackInfo onLog{};

    // Submissions: serial n is the n-th; `completed` the last whose fence signaled
    uint64_t submitted = 0, completed = 0;
    struct InFlight {
        uint64_t serial;
        VkFence fence;
        VkCommandBuffer commands;
        std::vector<r2vk::Ref<r2vk::RefCounted>> keep;  // what the commands use
        std::vector<std::function<void(VkCommandBuffer)>> writes;  // the queue writes recorded (their staging)
        std::vector<std::function<void()>> done;                    // run when the fence signals
    };
    std::deque<InFlight> inFlight;
    std::vector<VkFence> freeFences;
    std::deque<std::pair<uint64_t, std::function<void()>>> deferred;  // run once `completed` reaches the serial

    // Queue writes (WriteBuffer, WriteTexture) not submitted yet: recorded first at the next submission
    std::vector<std::function<void(VkCommandBuffer)>> pendingWrites;
    std::vector<r2vk::Ref<r2vk::RefCounted>> pendingKeep;
    std::vector<std::function<void()>> pendingDone;  // (one-off staging buffers, freed after that submission)

    // The upload ring: one host-visible buffer, persistently mapped (staging.h; 32 MiB)
    r2vk::Ring ring{32u << 20};
    VkBuffer staging = VK_NULL_HANDLE;
    VmaAllocation stagingAllocation = nullptr;
    uint8_t* stagingData = nullptr;

    // Descriptor sets: pools (pools.h) and their Vulkan pools, one per PoolSet index
    r2vk::PoolSet pools{64};
    std::vector<VkDescriptorPool> descriptorPools;
    // Pipelines: the Vulkan cache (saved to $R2_USER_DIR/r2vk-pipelines.bin), equal descriptors share one
    VkPipelineCache pipelineCache = VK_NULL_HANDLE;
    size_t pipelineCacheSaved = 0;
    double pipelineCacheTime = 0;
    std::unordered_map<uint64_t, r2vk::Ref<WGPURenderPipelineImpl>> renderPipelines;

    // Samplers by descriptor (Aurora asks for the same few again and again)
    std::unordered_map<std::string, r2vk::Ref<WGPUSamplerImpl>> samplers;

    // Surfaces with an image acquired that no submission waited for yet
    std::vector<WGPUSurfaceImpl*> acquired;
    ~WGPUDeviceImpl() override;
};

struct WGPUBufferImpl : r2vk::RefCounted {
    WGPUDeviceImpl* device = nullptr;
    std::atomic<uint64_t> usedAsVertex{0}, usedAsIndex{0};  // (RenderPassCmd::id: its uses gathered once per pass)
    VkBuffer buffer = VK_NULL_HANDLE;
    VmaAllocation allocation = nullptr;
    uint64_t size = 0;
    WGPUBufferUsage usage = 0;
    uint8_t* mapped = nullptr;      // host-visible buffers (MapRead / MapWrite): mapped for their whole life
    std::vector<uint8_t> shadow;    // mappedAtCreation of a buffer the host cannot see: copied in at Unmap
    WGPUBufferMapState mapState = WGPUBufferMapState_Unmapped;
    WGPUMapMode mapMode = WGPUMapMode_None;
    uint64_t mapFuture = 0;         // the MapAsync future while pending
    r2vk::BufferTrack track;
    bool destroyed = false;
    void destroy();
    ~WGPUBufferImpl() override;
};

struct WGPUSamplerImpl : r2vk::RefCounted {
    WGPUDeviceImpl* device = nullptr;
    VkSampler sampler = VK_NULL_HANDLE;
    ~WGPUSamplerImpl() override;
};

struct WGPUQueueImpl : r2vk::RefCounted {
    WGPUDeviceImpl* device = nullptr;
};

struct WGPUTextureImpl : r2vk::RefCounted {
    WGPUDeviceImpl* device = nullptr;
    VkImage image = VK_NULL_HANDLE;
    VmaAllocation allocation = nullptr;  // null: not ours (a swapchain image)
    WGPUTextureFormat format = WGPUTextureFormat_Undefined;
    WGPUTextureUsage usage = 0;
    WGPUTextureDimension dimension = WGPUTextureDimension_2D;
    uint32_t width = 0, height = 0, depthOrLayers = 1, mips = 1, samples = 1;
    r2vk::TextureTrack track{1, 1, VK_IMAGE_ASPECT_COLOR_BIT};
    bool destroyed = false;
    void destroy();
    ~WGPUTextureImpl() override;
};

struct WGPUTextureViewImpl : r2vk::RefCounted {
    r2vk::Ref<WGPUTextureImpl> texture;
    VkImageView view = VK_NULL_HANDLE;
    WGPUTextureFormat format = WGPUTextureFormat_Undefined;
    WGPUTextureViewDimension dimension = WGPUTextureViewDimension_2D;
    r2vk::SubRange range{0, 1, 0, 1};
    VkImageAspectFlags aspect = VK_IMAGE_ASPECT_COLOR_BIT;
    ~WGPUTextureViewImpl() override;
};

struct WGPUSurfaceImpl : r2vk::RefCounted {
    WGPUInstanceImpl* instance = nullptr;
    VkSurfaceKHR surface = VK_NULL_HANDLE;
    uint32_t width = 0, height = 0;  // the display mode's
    WGPUDeviceImpl* device = nullptr;  // configured with
    VkSwapchainKHR swapchain = VK_NULL_HANDLE;
    std::vector<r2vk::Ref<WGPUTextureImpl>> images;
    std::vector<VkSemaphore> rendered;  // per image: the last submission before present signals it
    struct Acquire {
        VkSemaphore semaphore;
        uint64_t waitedBy;  // the serial of the submission that waited for it (0: none yet)
    };
    std::vector<Acquire> acquires;
    size_t nextAcquire = 0;
    uint32_t current = UINT32_MAX;  // the image acquired, until Present
    VkSemaphore acquiredSemaphore = VK_NULL_HANDLE;  // set while no submission waited for it
    size_t acquiredSlot = 0;
    WGPUTextureFormat format = WGPUTextureFormat_Undefined;
    WGPUPresentMode presentMode = WGPUPresentMode_Fifo;
    double lineMs = 1000.0 / 60.0;  // the display mode's refresh period
    uint32_t milliHz = 0;            // the display mode's rate
    WGPUTextureUsage usage = 0;      // configured with
    VkImageUsageFlags swapchainUsage = 0;
    VkExtent2D swapchainExtent{0, 0};
    // The display thread (display.h; null: the game presents swapchain images itself). Stopped before the big lock
    // is taken where possible (Configure, Unconfigure): its thread polls for the lock and sees the stop.
    std::unique_ptr<r2vk::Display> display;
    // The swapchain is HDR10 (A2B10G10R10 in HDR10 ST 2084): the display thread's choice (Display > HDR); only with
    // the display thread, which turns every frame into BT.2100 PQ before it reaches the swapchain
    bool hdr = false;
    void unconfigure();
    void dropSwapchain();
    bool makeSwapchain();
    bool changeRate(int hz);  // (surface.cpp; the display thread's, under the big lock)
    bool setHdr(bool on);     // (surface.cpp; the display thread's, under the big lock): SDR again if HDR10 fails
    ~WGPUSurfaceImpl() override;
};

// --- binding and pipelines -------------------------------------------------------------------------------------

struct WGPUBindGroupLayoutImpl : r2vk::RefCounted {
    WGPUDeviceImpl* device = nullptr;
    VkDescriptorSetLayout layout = VK_NULL_HANDLE;
    struct Entry {
        uint32_t binding;
        VkDescriptorType type;
        r2vk::Use use;       // what a bound resource is used as (barriers)
        bool dynamic;
    };
    std::vector<Entry> entries;  // by binding number
    r2vk::SetCounts counts;
    uint32_t dynamicCount = 0;
    const Entry* find(uint32_t binding) const;
    ~WGPUBindGroupLayoutImpl() override;
};

struct WGPUPipelineLayoutImpl : r2vk::RefCounted {
    WGPUDeviceImpl* device = nullptr;
    VkPipelineLayout layout = VK_NULL_HANDLE;
    std::vector<r2vk::Ref<WGPUBindGroupLayoutImpl>> groups;
    uint32_t immediateSize = 0;  // the push constant range (all stages)
    ~WGPUPipelineLayoutImpl() override;
};

struct WGPUBindGroupImpl : r2vk::RefCounted {
    WGPUDeviceImpl* device = nullptr;
    std::atomic<uint64_t> usedByPass{0};  // (RenderPassCmd::id: its uses gathered once per pass)
    r2vk::Ref<WGPUBindGroupLayoutImpl> layout;
    VkDescriptorSet set = VK_NULL_HANDLE;
    size_t pool = SIZE_MAX;
    struct Resource {
        WGPUBufferImpl* buffer;
        WGPUTextureViewImpl* view;
        r2vk::Use use;
    };
    std::vector<Resource> resources;                  // (for the barriers)
    std::vector<r2vk::Ref<r2vk::RefCounted>> keep;    // what the set points at
    // The barriers its resources need now (before the draws or dispatches that use the set)
    void use(std::vector<VkImageMemoryBarrier2>& images, std::vector<VkBufferMemoryBarrier2>& buffers);
    ~WGPUBindGroupImpl() override;
};

struct WGPUShaderModuleImpl : r2vk::RefCounted {
    WGPUDeviceImpl* device = nullptr;
    std::string label;
    std::shared_ptr<r2vk::WgslModule> wgsl;  // (null: not WGSL)
};

struct WGPURenderPipelineImpl : r2vk::RefCounted {
    WGPUDeviceImpl* device = nullptr;
    VkPipeline pipeline = VK_NULL_HANDLE;  // (null: it failed; its draws are skipped)
    r2vk::Ref<WGPUPipelineLayoutImpl> layout;
    std::vector<r2vk::Ref<WGPUShaderModuleImpl>> modules;
    ~WGPURenderPipelineImpl() override;
};

struct WGPUComputePipelineImpl : r2vk::RefCounted {
    WGPUDeviceImpl* device = nullptr;
    VkPipeline pipeline = VK_NULL_HANDLE;
    r2vk::Ref<WGPUPipelineLayoutImpl> layout;
    ~WGPUComputePipelineImpl() override;
};

// --- recorded commands -----------------------------------------------------------------------------------------

namespace r2vk {

struct ColorTarget {
    Ref<WGPUTextureViewImpl> view, resolve;
    WGPULoadOp load;
    WGPUStoreOp store;
    WGPUColor clear;
};
struct DepthTarget {
    Ref<WGPUTextureViewImpl> view;
    WGPULoadOp depthLoad, stencilLoad;
    WGPUStoreOp depthStore, stencilStore;
    float depthClear;
    uint32_t stencilClear;
    bool depthReadOnly, stencilReadOnly;
};

// A command inside a render or compute pass
using PassCmd = std::function<void(VkCommandBuffer)>;

// What a pass has bound, while its commands are recorded into Vulkan: bind groups and immediates are sent at the
// next draw or dispatch (WebGPU lets them come before the pipeline; Vulkan binds them against its layout)
struct PassState {
    VkPipelineBindPoint point = VK_PIPELINE_BIND_POINT_GRAPHICS;
    WGPUPipelineLayoutImpl* layout = nullptr;
    bool pipelineOk = false;
    static constexpr uint32_t kMaxOffsets = 16;  // (WebGPU: 8 dynamic uniform + 4 dynamic storage buffers at most)
    struct Group {
        WGPUBindGroupImpl* group = nullptr;
        uint32_t offsets[kMaxOffsets];
        uint32_t offsetCount = 0;
        bool dirty = false;
    };
    Group groups[4];
    uint8_t immediates[256] = {};
    uint32_t immediateEnd = 0;  // bytes set so far
    bool immediatesDirty = false;
    void reset(VkPipelineBindPoint bindPoint);
    void flush(VkCommandBuffer cb);  // before a draw or dispatch
};

// A render pass command, plain data (no allocation per command: a pass records thousands of draws). The objects are
// held by the command encoder's keep list; dynamic offsets and immediates bytes are in RenderPassCmd::extra.
struct RenderCmd {
    enum class Op : uint8_t {
        Pipeline,      // object: the pipeline
        BindGroup,     // object: the group; u[0] index, u[1] where its n offsets start in extra
        VertexBuffer,  // object: the buffer; u[0] slot; q[1] offset
        IndexBuffer,   // object: the buffer; u[0] VkIndexType; q[1] offset
        Viewport,      // f[0..5] x, y, width, height, min, max depth
        Scissor,       // u[0..3] x, y, width, height
        Blend,         // f[0..3]
        StencilRef,    // u[0]
        Immediates,    // u[0] offset, u[1] where its n bytes start in extra (as words)
        Draw,          // u[0..3] vertices, instances, first vertex, first instance
        DrawIndexed,   // u[0..4] indices, instances, first index, base vertex (as int), first instance
    };
    Op op;
    uint32_t n = 0;
    void* object = nullptr;
    union {
        uint32_t u[6];
        float f[6];
        uint64_t q[3];
    };
};

struct RenderPassCmd {
    std::vector<ColorTarget> colors;
    std::optional<DepthTarget> depth;
    std::vector<RenderCmd> cmds;
    std::vector<uint32_t> extra;
    PassState state;
    uint64_t id = 0;  // (the uses below are gathered once per pass: an object remembers the last pass that used it)
    // Uses inside the pass (textures sampled, buffers read): barriers before the pass begins
    std::vector<WGPUBindGroupImpl*> groupUses;
    struct BufferUse {
        WGPUBufferImpl* buffer;
        Use use;
    };
    std::vector<BufferUse> bufferUses;
};

// A command outside passes: records itself (with its barriers) into the submission's command buffer
using EncoderCmd = std::function<void(VkCommandBuffer)>;

void recordRenderPass(VkCommandBuffer cb, RenderPassCmd& pass);
void replayRenderCmds(VkCommandBuffer cb, RenderPassCmd& pass);  // (pass.cpp)
void barriers(VkCommandBuffer cb, const std::vector<VkImageMemoryBarrier2>& images,
              const std::vector<VkBufferMemoryBarrier2>& buffers);

}  // namespace r2vk

struct WGPUCommandEncoderImpl : r2vk::RefCounted {
    WGPUDeviceImpl* device = nullptr;
    std::vector<r2vk::EncoderCmd> cmds;
    std::vector<r2vk::Ref<r2vk::RefCounted>> keep;
    bool finished = false;
};

struct WGPUCommandBufferImpl : r2vk::RefCounted {
    WGPUDeviceImpl* device = nullptr;
    std::vector<r2vk::EncoderCmd> cmds;
    std::vector<r2vk::Ref<r2vk::RefCounted>> keep;
};

struct WGPURenderPassEncoderImpl : r2vk::RefCounted {
    r2vk::Ref<WGPUCommandEncoderImpl> encoder;
    std::shared_ptr<r2vk::RenderPassCmd> pass;
    bool ended = false;
};

struct WGPUComputePassEncoderImpl : r2vk::RefCounted {
    r2vk::Ref<WGPUCommandEncoderImpl> encoder;
    std::shared_ptr<r2vk::PassState> state;
    bool ended = false;
};

namespace r2vk {

// --- device services -------------------------------------------------------------------------------------------

// An uncaptured error: the device's callback (Aurora's: FATAL once running), and the log
void error(WGPUDeviceImpl* device, WGPUErrorType type, const char* format, ...) __attribute__((format(printf, 3, 4)));

// Fences that signaled: `completed` moves on, their commands and references go, deferred work and ready futures run
void retire(WGPUDeviceImpl* device);
// Waits (at most timeoutNs) until `completed` reaches `serial`; false on timeout
bool waitSerial(WGPUDeviceImpl* device, uint64_t serial, uint64_t timeoutNs);
// Runs `work` once the submissions so far completed (at once if there are none in flight)
void deferDestroy(WGPUDeviceImpl* device, std::function<void()> work);

// A new future; `fire` runs once (when ready, per mode)
WGPUFuture newFuture(WGPUInstanceImpl* instance, uint64_t serial, WGPUCallbackMode mode, std::function<void()> fire);
// Fires the ready futures that may run outside WaitAny (ProcessEvents, spontaneous)
void fireReady(WGPUInstanceImpl* instance, bool processEvents);

// A command buffer from the device's pool, begun (one submission)
VkCommandBuffer beginCommands(WGPUDeviceImpl* device);
// A fence from the free list (unsignaled)
VkFence takeFence(WGPUDeviceImpl* device);

// Texture copies: the Vulkan region of a buffer <-> texture copy (bufferOffset: where `layout.offset` is in the
// Vulkan buffer), the subresources a copy touches, and the bytes a layout needs for `size`
VkBufferImageCopy bufferImageRegion(VkDeviceSize bufferOffset, const WGPUTexelCopyBufferLayout& layout,
                                    const WGPUTexelCopyTextureInfo& texture, const WGPUExtent3D& size);
SubRange copyRange(const WGPUTexelCopyTextureInfo& texture, const WGPUExtent3D& size);
uint64_t requiredBytes(const WGPUTexelCopyBufferLayout& layout, WGPUTextureFormat format, const WGPUExtent3D& size);

// The Vulkan pipeline cache: read at device creation, written when it grew (every 60 s from Submit, and at the end)
void loadPipelineCache(WGPUDeviceImpl* device);
void savePipelineCache(WGPUDeviceImpl* device, bool force);

// Usage and format conversions
VkImageUsageFlags imageUsage(WGPUTextureUsage usage, WGPUTextureFormat format);
VkImageAspectFlags aspectOf(WGPUTextureFormat format, WGPUTextureAspect aspect);

}  // namespace r2vk
