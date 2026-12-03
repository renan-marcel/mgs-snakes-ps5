// r2vk: the console's display plane as a WebGPU surface (VK_KHR_display), its swapchain, acquire and present.
//
// As Dawn's PS5 surface (PS5_Dawn SwapChainVk.cpp, PS5DisplayPlane): plane 0, opaque, the mode asked for or else
// the first. An acquired image is waited for by the next submission; Present records the image's move to
// PRESENT_SRC in a small submission of its own, which signals the semaphore vkQueuePresentKHR waits for.
#include <algorithm>

#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "core.h"
#include "display.h"
#include "r2vk/control.h"
#include "objects.h"

using namespace r2vk;

namespace {

VkFormat surfaceFormat(WGPUTextureFormat format) { return formatInfo(format).vk; }

WGPUTextureFormat webgpuFormat(VkFormat format) {
    switch (format) {
    case VK_FORMAT_B8G8R8A8_UNORM: return WGPUTextureFormat_BGRA8Unorm;
    case VK_FORMAT_B8G8R8A8_SRGB: return WGPUTextureFormat_BGRA8UnormSrgb;
    case VK_FORMAT_R8G8B8A8_UNORM: return WGPUTextureFormat_RGBA8Unorm;
    case VK_FORMAT_R8G8B8A8_SRGB: return WGPUTextureFormat_RGBA8UnormSrgb;
    case VK_FORMAT_A2B10G10R10_UNORM_PACK32: return WGPUTextureFormat_RGB10A2Unorm;
    default: return WGPUTextureFormat_Undefined;
    }
}

VkPresentModeKHR presentMode(WGPUPresentMode mode) {
    switch (mode) {
    case WGPUPresentMode_Immediate: return VK_PRESENT_MODE_IMMEDIATE_KHR;
    case WGPUPresentMode_Mailbox: return VK_PRESENT_MODE_MAILBOX_KHR;
    case WGPUPresentMode_FifoRelaxed: return VK_PRESENT_MODE_FIFO_RELAXED_KHR;
    default: return VK_PRESENT_MODE_FIFO_KHR;
    }
}

WGPUPresentMode webgpuPresentMode(VkPresentModeKHR mode) {
    switch (mode) {
    case VK_PRESENT_MODE_IMMEDIATE_KHR: return WGPUPresentMode_Immediate;
    case VK_PRESENT_MODE_MAILBOX_KHR: return WGPUPresentMode_Mailbox;
    case VK_PRESENT_MODE_FIFO_RELAXED_KHR: return WGPUPresentMode_FifoRelaxed;
    case VK_PRESENT_MODE_FIFO_KHR: return WGPUPresentMode_Fifo;
    default: return WGPUPresentMode_Undefined;
    }
}

std::vector<VkDisplayModePropertiesKHR> displayModes(VkPhysicalDevice physical, VkDisplayKHR* displayOut) {
    uint32_t count = 1;
    VkDisplayPropertiesKHR display{};
    VkResult r = vk::GetPhysicalDeviceDisplayPropertiesKHR(physical, &count, &display);
    if (count == 0 || (r != VK_SUCCESS && r != VK_INCOMPLETE)) {
        log("surface: no display (vkGetPhysicalDeviceDisplayPropertiesKHR %d, %u)", int(r), count);
        return {};
    }
    if (displayOut) *displayOut = display.display;
    vk::GetDisplayModePropertiesKHR(physical, display.display, &count, nullptr);
    std::vector<VkDisplayModePropertiesKHR> modes(count);
    vk::GetDisplayModePropertiesKHR(physical, display.display, &count, modes.data());
    modes.resize(count);
    return modes;
}

// Plane 0, opaque, in `mode`
VkSurfaceKHR planeSurface(WGPUInstanceImpl* instance, const VkDisplayModePropertiesKHR& mode) {
    VkDisplaySurfaceCreateInfoKHR info{VK_STRUCTURE_TYPE_DISPLAY_SURFACE_CREATE_INFO_KHR};
    info.displayMode = mode.displayMode;
    info.planeIndex = 0;
    info.planeStackIndex = 0;
    info.transform = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
    info.globalAlpha = 1.0f;
    info.alphaMode = VK_DISPLAY_PLANE_ALPHA_OPAQUE_BIT_KHR;
    info.imageExtent = mode.parameters.visibleRegion;
    VkSurfaceKHR surface = VK_NULL_HANDLE;
    if (const VkResult r = vk::CreateDisplayPlaneSurfaceKHR(instance->instance, &info, nullptr, &surface); r != VK_SUCCESS) {
        log("surface: vkCreateDisplayPlaneSurfaceKHR %d", int(r));
        return VK_NULL_HANDLE;
    }
    return surface;
}

}  // namespace

// HDR10 from the display driver: the HDR10 RADV (the Mesa fork's mgs-hdr10 branch) has wsi_videoout_set_hdr10, which
// takes VideoOut's pixel format for 10-bit BT.2100 PQ buffers; with it the surface also offers A2B10G10R10 in
// HDR10 ST 2084. The value is the owner's local one (R2_HDR10_PIXEL_FORMAT, ps5/r2vk/CMakeLists.txt). Weak: the
// shared RADV has no such function, and then nothing is offered.
extern "C" __attribute__((weak)) int wsi_videoout_set_hdr10(VkFormat format, uint64_t pixelFormat);

namespace {
void offerHdr10() {
#if defined(R2_HDR10_PIXEL_FORMAT)
    if (!wsi_videoout_set_hdr10) {
        log("surface: HDR10: this RADV has no wsi_videoout_set_hdr10 (ps5/local/radv_archive.txt names the HDR10 one)");
        return;
    }
    const int r = wsi_videoout_set_hdr10(VK_FORMAT_A2B10G10R10_UNORM_PACK32, uint64_t(R2_HDR10_PIXEL_FORMAT));
    log("surface: HDR10: the local pixel format given to the display driver (%d)", r);
#else
    log("surface: HDR10: no local pixel format (ps5/local/hdr10_pixel_format.txt)");
#endif
}
}  // namespace

// The swapchain, its images and semaphores, for device, format, usage and presentMode (under the big lock)
bool WGPUSurfaceImpl::makeSwapchain() {
    VkSurfaceCapabilitiesKHR caps{};
    vk::GetPhysicalDeviceSurfaceCapabilitiesKHR(device->instance->physical, surface, &caps);
    VkExtent2D extent = caps.currentExtent;
    if (extent.width == UINT32_MAX) extent = {width, height};
    uint32_t count = std::max(caps.minImageCount, 3u);
    if (caps.maxImageCount) count = std::min(count, caps.maxImageCount);
    VkBool32 supported = VK_FALSE;
    vk::GetPhysicalDeviceSurfaceSupportKHR(device->instance->physical, device->family, surface, &supported);
    if (!supported) log("surface: queue family %u cannot present to the display plane", device->family);

    VkSwapchainCreateInfoKHR info{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
    info.surface = surface;
    info.minImageCount = count;
    info.imageFormat = hdr ? VK_FORMAT_A2B10G10R10_UNORM_PACK32 : surfaceFormat(format);
    info.imageColorSpace = hdr ? VK_COLOR_SPACE_HDR10_ST2084_EXT : VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
    info.imageExtent = extent;
    info.imageArrayLayers = 1;
    info.imageUsage =
        (imageUsage(usage, format) | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT) &
        caps.supportedUsageFlags;
    info.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    info.preTransform = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
    info.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    info.presentMode = ::presentMode(presentMode);
    info.clipped = VK_TRUE;
    VkResult r = vk::CreateSwapchainKHR(device->device, &info, nullptr, &swapchain);
    if (r != VK_SUCCESS && hdr) {  // (no error: the game's error callback is fatal; setHdr goes back to SDR)
        swapchain = VK_NULL_HANDLE;
        log("surface: the HDR10 swapchain was not made: vkCreateSwapchainKHR %d", int(r));
        return false;
    }
    if (r != VK_SUCCESS) {
        swapchain = VK_NULL_HANDLE;
        error(device, WGPUErrorType_Internal, "vkCreateSwapchainKHR %d (%ux%u, format %d)", int(r), extent.width,
              extent.height, int(info.imageFormat));
        return false;
    }
    swapchainUsage = info.imageUsage;
    swapchainExtent = extent;
    count = 0;
    vk::GetSwapchainImagesKHR(device->device, swapchain, &count, nullptr);
    std::vector<VkImage> vi(count);
    vk::GetSwapchainImagesKHR(device->device, swapchain, &count, vi.data());
    const VkSemaphoreCreateInfo semaphore{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    for (VkImage image : vi) {
        auto* t = new WGPUTextureImpl;
        t->device = device;
        t->image = image;
        t->format = hdr ? WGPUTextureFormat_RGB10A2Unorm : format;
        t->usage = usage | WGPUTextureUsage_RenderAttachment;
        t->width = extent.width;
        t->height = extent.height;
        images.push_back(Ref<WGPUTextureImpl>::adopt(t));
        VkSemaphore s;
        vk::CreateSemaphore(device->device, &semaphore, nullptr, &s);
        rendered.push_back(s);
    }
    for (uint32_t i = 0; i <= count; i++) {
        VkSemaphore s;
        vk::CreateSemaphore(device->device, &semaphore, nullptr, &s);
        acquires.push_back({s, 0});
    }
    nextAcquire = 0;
    log("surface: configured %ux%u, %u images, format %d, present mode %d", extent.width, extent.height, count,
        int(info.imageFormat), int(info.presentMode));
    return true;
}

// The display mode at `hz` (whole Hz, same size): a new plane surface and swapchain; the old rate back if that fails.
// Under the big lock, from the display thread (the game never sees the swapchain then: it draws into the ring).
bool WGPUSurfaceImpl::changeRate(int hz) {
    auto wholeHz = [](uint32_t milli) { return int((milli + 500) / 1000); };
    if (!device || !swapchain || hz == wholeHz(milliHz)) return false;
    const std::vector<VkDisplayModePropertiesKHR> modes = displayModes(instance->physical, nullptr);
    auto find = [&](int rate) -> const VkDisplayModePropertiesKHR* {
        for (const auto& m : modes) {
            if (m.parameters.visibleRegion.width == width && m.parameters.visibleRegion.height == height &&
                wholeHz(m.parameters.refreshRate) == rate) {
                return &m;
            }
        }
        return nullptr;
    };
    const VkDisplayModePropertiesKHR* want = find(hz);
    const VkDisplayModePropertiesKHR* old = find(wholeHz(milliHz));
    if (!want || !old) {
        log("surface: no %ux%u at %d Hz mode", width, height, hz);
        return false;
    }
    auto open = [&](const VkDisplayModePropertiesKHR& m) {
        dropSwapchain();
        if (surface) vk::DestroySurfaceKHR(instance->instance, surface, nullptr);
        surface = planeSurface(instance, m);
        if (!surface || !makeSwapchain()) return false;
        milliHz = m.parameters.refreshRate;
        lineMs = 1e6 / double(milliHz);
        return true;
    };
    if (open(*want)) {
        log("surface: display mode now %ux%u at %u mHz", width, height, milliHz);
        return true;
    }
    log("surface: the %d Hz mode failed; %u mHz again", hz, milliHz);
    if (!open(*old)) log("surface: the %u mHz mode failed too: no display", milliHz);
    return false;
}

// HDR10 output on or off: the swapchain made again in A2B10G10R10 / HDR10 ST 2084, or in the game's format and
// sRGB. Under the big lock, from the display thread. A failed HDR10 swapchain leaves SDR (logged, never fatal).
bool WGPUSurfaceImpl::setHdr(bool on) {
    if (on == hdr) return true;
    if (!device || !swapchain) return false;
    hdr = on;
    dropSwapchain();
    if (makeSwapchain()) {
        log("surface: %s output", on ? "HDR10 (A2B10G10R10, BT.2100 PQ)" : "SDR");
        return true;
    }
    hdr = false;
    if (!makeSwapchain()) log("surface: the SDR swapchain failed too: no display");
    return false;
}

void WGPUSurfaceImpl::unconfigure() {
    display.reset();
    dropSwapchain();
}

void WGPUSurfaceImpl::dropSwapchain() {
    if (!swapchain) return;
    vk::DeviceWaitIdle(device->device);
    retire(device);
    std::erase(device->acquired, this);
    for (VkSemaphore s : rendered) vk::DestroySemaphore(device->device, s, nullptr);
    for (auto& a : acquires) vk::DestroySemaphore(device->device, a.semaphore, nullptr);
    rendered.clear();
    acquires.clear();
    images.clear();
    vk::DestroySwapchainKHR(device->device, swapchain, nullptr);
    swapchain = VK_NULL_HANDLE;
    current = UINT32_MAX;
    acquiredSemaphore = VK_NULL_HANDLE;
}

WGPUSurfaceImpl::~WGPUSurfaceImpl() {
    unconfigure();
    if (surface) vk::DestroySurfaceKHR(instance->instance, surface, nullptr);
}

WGPUSurface wgpuInstanceCreateSurface(WGPUInstance instance, const WGPUSurfaceDescriptor* descriptor) {
    Lock lock(bigLock());
    const WGPUSurfaceSourcePS5DisplayPlane* source = nullptr;
    for (const WGPUChainedStruct* c = descriptor ? descriptor->nextInChain : nullptr; c; c = c->next) {
        if (c->sType == WGPUSType_SurfaceSourcePS5DisplayPlane) {
            source = reinterpret_cast<const WGPUSurfaceSourcePS5DisplayPlane*>(c);
        }
    }
    if (!source) {
        log("surface: only the PS5 display plane (SurfaceSourcePS5DisplayPlane) is offered");
        return nullptr;
    }
    const std::vector<VkDisplayModePropertiesKHR> modes = displayModes(instance->physical, nullptr);
    for (const auto& m : modes) {
        log("surface: display mode %ux%u at %u mHz", m.parameters.visibleRegion.width,
            m.parameters.visibleRegion.height, m.parameters.refreshRate);
    }
    if (modes.empty()) {
        log("surface: the display has no modes");
        return nullptr;
    }
    size_t pick = modes.size();
    for (size_t i = 0; i < modes.size(); i++) {
        const VkDisplayModeParametersKHR& p = modes[i].parameters;
        const bool sizeOk = source->width == 0 ||
                            (p.visibleRegion.width == source->width && p.visibleRegion.height == source->height);
        const bool rateOk = source->refreshMilliHz == 0 || (p.refreshRate + 100 >= source->refreshMilliHz &&
                                                            p.refreshRate <= source->refreshMilliHz + 100);
        if (pick == modes.size() && sizeOk && rateOk) pick = i;
    }
    if (pick == modes.size()) {
        log("surface: no %ux%u at %u mHz mode; the first mode instead", source->width, source->height,
            source->refreshMilliHz);
        pick = 0;
    }
    const VkDisplayModeParametersKHR& chosen = modes[pick].parameters;
    auto* surface = new WGPUSurfaceImpl;
    surface->instance = instance;
    surface->width = chosen.visibleRegion.width;
    surface->height = chosen.visibleRegion.height;
    surface->milliHz = chosen.refreshRate;
    if (chosen.refreshRate) surface->lineMs = 1e6 / double(chosen.refreshRate);
    surface->surface = planeSurface(instance, modes[pick]);
    if (!surface->surface) {
        release(surface);
        return nullptr;
    }
    std::vector<int> rates;  // (the menu's output rates: whole Hz at this size)
    for (const auto& m : modes) {
        const int hz = int((m.parameters.refreshRate + 500) / 1000);
        if (m.parameters.visibleRegion.width == surface->width && m.parameters.visibleRegion.height == surface->height &&
            hz > 0 && std::find(rates.begin(), rates.end(), hz) == rates.end()) {
            rates.push_back(hz);
        }
    }
    std::sort(rates.begin(), rates.end());
    setDisplayRates(rates);
    {  // The surface's formats (Display > HDR: HDR10 only where the display offers it), once in the log
        offerHdr10();
        uint32_t count = 0;
        vk::GetPhysicalDeviceSurfaceFormatsKHR(instance->physical, surface->surface, &count, nullptr);
        std::vector<VkSurfaceFormatKHR> vf(count);
        vk::GetPhysicalDeviceSurfaceFormatsKHR(instance->physical, surface->surface, &count, vf.data());
        vf.resize(count);
        std::vector<int> formats, spaces;
        std::string list;
        for (const VkSurfaceFormatKHR& f : vf) {
            formats.push_back(int(f.format));
            spaces.push_back(int(f.colorSpace));
            list += (list.empty() ? "" : ", ") + std::to_string(int(f.format)) + "/" + std::to_string(int(f.colorSpace));
        }
        const bool hdr10 = hdr10Offered(formats.data(), spaces.data(), int(formats.size()));
        setHdrOffered(hdr10);
        log("surface: formats (VkFormat/VkColorSpaceKHR) %s: %s", list.empty() ? "none" : list.c_str(),
            hdr10 ? "HDR10 offered" : "no HDR10 (sRGB only)");
    }
    log("surface: display plane %ux%u at %u mHz (%zu modes)", surface->width, surface->height, chosen.refreshRate,
        modes.size());
    return surface;
}

WGPUStatus wgpuSurfaceGetCapabilities(WGPUSurface surface, WGPUAdapter adapter, WGPUSurfaceCapabilities* caps) {
    Lock lock(bigLock());
    VkPhysicalDevice physical = surface->instance->physical;
    VkSurfaceCapabilitiesKHR vc{};
    if (vk::GetPhysicalDeviceSurfaceCapabilitiesKHR(physical, surface->surface, &vc) != VK_SUCCESS) {
        return WGPUStatus_Error;
    }
    static std::vector<WGPUTextureFormat> formats;
    static std::vector<WGPUPresentMode> modes;
    static const WGPUCompositeAlphaMode alpha[] = {WGPUCompositeAlphaMode_Opaque};
    uint32_t count = 0;
    vk::GetPhysicalDeviceSurfaceFormatsKHR(physical, surface->surface, &count, nullptr);
    std::vector<VkSurfaceFormatKHR> vf(count);
    vk::GetPhysicalDeviceSurfaceFormatsKHR(physical, surface->surface, &count, vf.data());
    formats.clear();
    for (const auto& f : vf) {
        const WGPUTextureFormat w = webgpuFormat(f.format);
        if (w != WGPUTextureFormat_Undefined && std::find(formats.begin(), formats.end(), w) == formats.end()) {
            formats.push_back(w);
        }
    }
    vk::GetPhysicalDeviceSurfacePresentModesKHR(physical, surface->surface, &count, nullptr);
    std::vector<VkPresentModeKHR> vm(count);
    vk::GetPhysicalDeviceSurfacePresentModesKHR(physical, surface->surface, &count, vm.data());
    modes.clear();
    for (VkPresentModeKHR m : vm) {
        if (const WGPUPresentMode w = webgpuPresentMode(m); w != WGPUPresentMode_Undefined) modes.push_back(w);
    }
    WGPUTextureUsage usages = WGPUTextureUsage_RenderAttachment;
    if (vc.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_SRC_BIT) usages |= WGPUTextureUsage_CopySrc;
    if (vc.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_DST_BIT) usages |= WGPUTextureUsage_CopyDst;
    if (vc.supportedUsageFlags & VK_IMAGE_USAGE_SAMPLED_BIT) usages |= WGPUTextureUsage_TextureBinding;
    if (vc.supportedUsageFlags & VK_IMAGE_USAGE_STORAGE_BIT) usages |= WGPUTextureUsage_StorageBinding;
    WGPUChainedStruct* chain = caps->nextInChain;
    *caps = WGPUSurfaceCapabilities{};
    caps->nextInChain = chain;
    caps->usages = usages;
    caps->formatCount = formats.size();
    caps->formats = formats.data();
    caps->presentModeCount = modes.size();
    caps->presentModes = modes.data();
    caps->alphaModeCount = 1;
    caps->alphaModes = alpha;
    return WGPUStatus_Success;
}

void wgpuSurfaceCapabilitiesFreeMembers(WGPUSurfaceCapabilities) {}  // (static)

void wgpuSurfaceConfigure(WGPUSurface surface, const WGPUSurfaceConfiguration* config) {
    surface->display.reset();  // (before the big lock: its thread may be waiting for it)
    Lock lock(bigLock());
    WGPUDeviceImpl* device = config->device;
    surface->unconfigure();
    surface->device = device;
    surface->format = config->format;
    surface->usage = config->usage;
    surface->presentMode = config->presentMode;
    if (!surface->makeSwapchain()) return;
    const VkExtent2D extent = surface->swapchainExtent;

    // The display thread (R2_DISPLAY_THREAD=0 in r2_env.txt: none): the game renders into a ring of 3 offscreen frames
    const char* env = std::getenv("R2_DISPLAY_THREAD");
    const bool wanted = !(env && std::strcmp(env, "0") == 0);
    if (wanted && (surface->swapchainUsage & VK_IMAGE_USAGE_TRANSFER_DST_BIT)) {
        std::vector<WGPUTextureImpl*> ring;
        WGPUTextureDescriptor d{};
        d.usage = config->usage | WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_CopySrc |
                  WGPUTextureUsage_TextureBinding;
        d.dimension = WGPUTextureDimension_2D;
        d.size = {extent.width, extent.height, 1};
        d.format = config->format;
        d.mipLevelCount = 1;
        d.sampleCount = 1;
        for (int i = 0; i < 3; i++) {
            WGPUTextureImpl* t = wgpuDeviceCreateTexture(device, &d);
            if (!t->image) {
                release(t);
                break;
            }
            ring.push_back(t);
        }
        if (ring.size() == 3) {
            surface->display = std::make_unique<r2vk::Display>(surface, std::move(ring), surface->lineMs);
        } else {
            for (WGPUTextureImpl* t : ring) release(t);
            log("display: no offscreen frames; the game presents itself");
        }
    } else if (wanted) {
        log("display: the swapchain cannot be copied into; the game presents itself");
    }
}

void wgpuSurfaceUnconfigure(WGPUSurface surface) {
    surface->display.reset();  // (before the big lock: its thread may be waiting for it)
    Lock lock(bigLock());
    surface->unconfigure();
}

void wgpuSurfaceGetCurrentTexture(WGPUSurface surface, WGPUSurfaceTexture* out) {
    Lock lock(bigLock());
    out->texture = nullptr;
    if (!surface->swapchain) {
        out->status = WGPUSurfaceGetCurrentTextureStatus_Error;
        return;
    }
    if (surface->display) {
        surface->display->acquire(out);
        return;
    }
    WGPUDeviceImpl* device = surface->device;
    retire(device);
    const size_t slot = surface->nextAcquire;
    surface->nextAcquire = (slot + 1) % surface->acquires.size();
    auto& acquire = surface->acquires[slot];
    if (acquire.waitedBy) waitSerial(device, acquire.waitedBy, UINT64_MAX);  // (its last wait finished)
    uint32_t index = 0;
    const VkResult r =
        vk::AcquireNextImageKHR(device->device, surface->swapchain, UINT64_MAX, acquire.semaphore, VK_NULL_HANDLE, &index);
    if (r == VK_ERROR_OUT_OF_DATE_KHR) {
        out->status = WGPUSurfaceGetCurrentTextureStatus_Outdated;
        return;
    }
    if (r != VK_SUCCESS && r != VK_SUBOPTIMAL_KHR) {
        out->status = r == VK_TIMEOUT ? WGPUSurfaceGetCurrentTextureStatus_Timeout : WGPUSurfaceGetCurrentTextureStatus_Lost;
        return;
    }
    acquire.waitedBy = 0;
    surface->current = index;
    surface->acquiredSemaphore = acquire.semaphore;
    surface->acquiredSlot = slot;
    device->acquired.push_back(surface);
    WGPUTextureImpl* t = surface->images[index].get();
    addRef(t);
    out->texture = t;
    out->status = r == VK_SUBOPTIMAL_KHR ? WGPUSurfaceGetCurrentTextureStatus_SuccessSuboptimal
                                         : WGPUSurfaceGetCurrentTextureStatus_SuccessOptimal;
}

WGPUStatus wgpuSurfacePresent(WGPUSurface surface) {
    if (surface->display) return WGPUStatus(surface->display->present());  // (not under the big lock: it may wait)
    Lock lock(bigLock());
    if (!surface->swapchain || surface->current == UINT32_MAX) return WGPUStatus_Error;
    WGPUDeviceImpl* device = surface->device;
    retire(device);
    const uint32_t index = surface->current;
    WGPUTextureImpl* image = surface->images[index].get();

    VkCommandBuffer cb = beginCommands(device);
    std::vector<VkImageMemoryBarrier2> images;
    image->track.use(image->image, {0, 1, 0, 1}, Use::Present, images);
    barriers(cb, images, {});
    vk::EndCommandBuffer(cb);

    VkSemaphoreSubmitInfo wait{VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO};
    const bool waits = surface->acquiredSemaphore != VK_NULL_HANDLE;
    if (waits) {
        wait.semaphore = surface->acquiredSemaphore;
        wait.stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    }
    VkSemaphoreSubmitInfo signal{VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO};
    signal.semaphore = surface->rendered[index];
    signal.stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    VkCommandBufferSubmitInfo commands{VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO};
    commands.commandBuffer = cb;
    VkSubmitInfo2 submit{VK_STRUCTURE_TYPE_SUBMIT_INFO_2};
    submit.waitSemaphoreInfoCount = waits ? 1 : 0;
    submit.pWaitSemaphoreInfos = &wait;
    submit.commandBufferInfoCount = 1;
    submit.pCommandBufferInfos = &commands;
    submit.signalSemaphoreInfoCount = 1;
    submit.pSignalSemaphoreInfos = &signal;
    VkFence fence = takeFence(device);
    VkResult r = vk::QueueSubmit2(device->queue, 1, &submit, fence);
    if (r != VK_SUCCESS) error(device, WGPUErrorType_Internal, "vkQueueSubmit2 (present) %d", int(r));
    const uint64_t serial = ++device->submitted;
    device->inFlight.push_back({serial, fence, cb, {}, {}});
    if (waits) {
        surface->acquires[surface->acquiredSlot].waitedBy = serial;
        surface->acquiredSemaphore = VK_NULL_HANDLE;
        std::erase(device->acquired, surface);
    }

    VkPresentInfoKHR present{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
    present.waitSemaphoreCount = 1;
    present.pWaitSemaphores = &surface->rendered[index];
    present.swapchainCount = 1;
    present.pSwapchains = &surface->swapchain;
    present.pImageIndices = &index;
    r = vk::QueuePresentKHR(device->queue, &present);
    surface->current = UINT32_MAX;
    if (r != VK_SUCCESS && r != VK_SUBOPTIMAL_KHR) {
        log("surface: vkQueuePresentKHR %d", int(r));
        return WGPUStatus_Error;
    }
    return WGPUStatus_Success;
}
