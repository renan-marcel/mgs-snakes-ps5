// r2vk: the console's display plane as a WebGPU surface (VK_KHR_display), its swapchain, acquire and present.
//
// As Dawn's PS5 surface (PS5_Dawn SwapChainVk.cpp, PS5DisplayPlane): plane 0, opaque, the mode asked for or else
// the first. An acquired image is waited for by the next submission; Present records the image's move to
// PRESENT_SRC in a small submission of its own, which signals the semaphore vkQueuePresentKHR waits for.
#include <algorithm>

#include <cstdlib>
#include <cstring>

#include "core.h"
#include "display.h"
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

}  // namespace

void WGPUSurfaceImpl::unconfigure() {
    display.reset();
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
    VkPhysicalDevice physical = instance->physical;
    uint32_t count = 1;
    VkDisplayPropertiesKHR display{};
    VkResult r = vk::GetPhysicalDeviceDisplayPropertiesKHR(physical, &count, &display);
    if (count == 0 || (r != VK_SUCCESS && r != VK_INCOMPLETE)) {
        log("surface: no display (vkGetPhysicalDeviceDisplayPropertiesKHR %d, %u)", int(r), count);
        return nullptr;
    }
    vk::GetDisplayModePropertiesKHR(physical, display.display, &count, nullptr);
    std::vector<VkDisplayModePropertiesKHR> modes(count);
    vk::GetDisplayModePropertiesKHR(physical, display.display, &count, modes.data());
    modes.resize(count);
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
    VkDisplaySurfaceCreateInfoKHR info{VK_STRUCTURE_TYPE_DISPLAY_SURFACE_CREATE_INFO_KHR};
    info.displayMode = modes[pick].displayMode;
    info.planeIndex = 0;
    info.planeStackIndex = 0;
    info.transform = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
    info.globalAlpha = 1.0f;
    info.alphaMode = VK_DISPLAY_PLANE_ALPHA_OPAQUE_BIT_KHR;
    info.imageExtent = chosen.visibleRegion;
    auto* surface = new WGPUSurfaceImpl;
    surface->instance = instance;
    surface->width = chosen.visibleRegion.width;
    surface->height = chosen.visibleRegion.height;
    if (chosen.refreshRate) surface->lineMs = 1e6 / double(chosen.refreshRate);
    if ((r = vk::CreateDisplayPlaneSurfaceKHR(instance->instance, &info, nullptr, &surface->surface)) != VK_SUCCESS) {
        log("surface: vkCreateDisplayPlaneSurfaceKHR %d", int(r));
        surface->surface = VK_NULL_HANDLE;
        release(surface);
        return nullptr;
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
    VkSurfaceCapabilitiesKHR caps{};
    vk::GetPhysicalDeviceSurfaceCapabilitiesKHR(device->instance->physical, surface->surface, &caps);
    VkExtent2D extent = caps.currentExtent;
    if (extent.width == UINT32_MAX) extent = {config->width, config->height};
    uint32_t images = std::max(caps.minImageCount, 3u);
    if (caps.maxImageCount) images = std::min(images, caps.maxImageCount);
    VkBool32 supported = VK_FALSE;
    vk::GetPhysicalDeviceSurfaceSupportKHR(device->instance->physical, device->family, surface->surface, &supported);
    if (!supported) log("surface: queue family %u cannot present to the display plane", device->family);

    VkSwapchainCreateInfoKHR info{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
    info.surface = surface->surface;
    info.minImageCount = images;
    info.imageFormat = surfaceFormat(config->format);
    info.imageColorSpace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
    info.imageExtent = extent;
    info.imageArrayLayers = 1;
    info.imageUsage = (imageUsage(config->usage, config->format) | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
                       VK_IMAGE_USAGE_TRANSFER_DST_BIT) &
                      caps.supportedUsageFlags;
    info.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    info.preTransform = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
    info.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    info.presentMode = presentMode(config->presentMode);
    info.clipped = VK_TRUE;
    VkResult r = vk::CreateSwapchainKHR(device->device, &info, nullptr, &surface->swapchain);
    if (r != VK_SUCCESS) {
        surface->swapchain = VK_NULL_HANDLE;
        error(device, WGPUErrorType_Internal, "vkCreateSwapchainKHR %d (%ux%u, format %d)", int(r), extent.width,
              extent.height, int(info.imageFormat));
        return;
    }
    uint32_t count = 0;
    vk::GetSwapchainImagesKHR(device->device, surface->swapchain, &count, nullptr);
    std::vector<VkImage> vi(count);
    vk::GetSwapchainImagesKHR(device->device, surface->swapchain, &count, vi.data());
    const VkSemaphoreCreateInfo semaphore{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    for (VkImage image : vi) {
        auto* t = new WGPUTextureImpl;
        t->device = device;
        t->image = image;
        t->format = config->format;
        t->usage = config->usage | WGPUTextureUsage_RenderAttachment;
        t->width = extent.width;
        t->height = extent.height;
        surface->images.push_back(Ref<WGPUTextureImpl>::adopt(t));
        VkSemaphore s;
        vk::CreateSemaphore(device->device, &semaphore, nullptr, &s);
        surface->rendered.push_back(s);
    }
    for (uint32_t i = 0; i <= count; i++) {
        VkSemaphore s;
        vk::CreateSemaphore(device->device, &semaphore, nullptr, &s);
        surface->acquires.push_back({s, 0});
    }
    surface->format = config->format;
    surface->presentMode = config->presentMode;
    log("surface: configured %ux%u, %u images, format %d, present mode %d", extent.width, extent.height, count,
        int(info.imageFormat), int(info.presentMode));

    // The display thread (R2_DISPLAY_THREAD=0 in r2_env.txt: none): the game renders into a ring of 3 offscreen frames
    const char* env = std::getenv("R2_DISPLAY_THREAD");
    const bool wanted = !(env && std::strcmp(env, "0") == 0);
    if (wanted && (info.imageUsage & VK_IMAGE_USAGE_TRANSFER_DST_BIT)) {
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
