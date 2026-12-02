// r2vk: textures and their views.
#include "core.h"
#include "objects.h"
#include "vk_mem_alloc.h"

using namespace r2vk;

void WGPUTextureImpl::destroy() {
    if (destroyed) return;
    destroyed = true;
    if (!allocation) return;  // (a swapchain's image)
    VmaAllocator vma = device->vma;
    VkImage i = image;
    VmaAllocation a = allocation;
    deferDestroy(device, [vma, i, a] { vmaDestroyImage(vma, i, a); });
    image = VK_NULL_HANDLE;
    allocation = nullptr;
}

WGPUTextureImpl::~WGPUTextureImpl() { destroy(); }

WGPUTextureViewImpl::~WGPUTextureViewImpl() {
    if (!view) return;
    WGPUDeviceImpl* device = texture->device;
    VkImageView v = view;
    deferDestroy(device, [device, v] { vk::DestroyImageView(device->device, v, nullptr); });
}

namespace {
VkImageViewType viewType(WGPUTextureViewDimension d) {
    switch (d) {
    case WGPUTextureViewDimension_1D: return VK_IMAGE_VIEW_TYPE_1D;
    case WGPUTextureViewDimension_2DArray: return VK_IMAGE_VIEW_TYPE_2D_ARRAY;
    case WGPUTextureViewDimension_Cube: return VK_IMAGE_VIEW_TYPE_CUBE;
    case WGPUTextureViewDimension_CubeArray: return VK_IMAGE_VIEW_TYPE_CUBE_ARRAY;
    case WGPUTextureViewDimension_3D: return VK_IMAGE_VIEW_TYPE_3D;
    default: return VK_IMAGE_VIEW_TYPE_2D;
    }
}
}  // namespace

WGPUTextureView wgpuTextureCreateView(WGPUTexture texture, const WGPUTextureViewDescriptor* descriptor) {
    Lock lock(bigLock());
    WGPUTextureViewDescriptor d{};
    if (descriptor) d = *descriptor;
    if (d.format == WGPUTextureFormat_Undefined) d.format = texture->format;
    const uint32_t layers = texture->dimension == WGPUTextureDimension_3D ? 1 : texture->depthOrLayers;
    if (d.dimension == WGPUTextureViewDimension_Undefined) {
        d.dimension = texture->dimension == WGPUTextureDimension_3D   ? WGPUTextureViewDimension_3D
                      : texture->dimension == WGPUTextureDimension_1D ? WGPUTextureViewDimension_1D
                      : layers > 1                                    ? WGPUTextureViewDimension_2DArray
                                                                      : WGPUTextureViewDimension_2D;
    }
    if (d.mipLevelCount == WGPU_MIP_LEVEL_COUNT_UNDEFINED || d.mipLevelCount == 0) {
        d.mipLevelCount = texture->mips - d.baseMipLevel;
    }
    if (d.arrayLayerCount == WGPU_ARRAY_LAYER_COUNT_UNDEFINED || d.arrayLayerCount == 0) {
        d.arrayLayerCount = layers - d.baseArrayLayer;
    }
    auto* v = new WGPUTextureViewImpl;
    v->texture = Ref<WGPUTextureImpl>(texture);
    v->format = d.format;
    v->dimension = d.dimension;
    v->range = {d.baseMipLevel, d.mipLevelCount, d.baseArrayLayer, d.arrayLayerCount};
    v->aspect = aspectOf(d.format, d.aspect);
    VkImageViewCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    info.image = texture->image;
    info.viewType = viewType(d.dimension);
    info.format = formatInfo(d.format).vk;
    info.subresourceRange = {v->aspect, d.baseMipLevel, d.mipLevelCount, d.baseArrayLayer, d.arrayLayerCount};
    const VkResult r = vk::CreateImageView(texture->device->device, &info, nullptr, &v->view);
    if (r != VK_SUCCESS) {
        v->view = VK_NULL_HANDLE;
        error(texture->device, WGPUErrorType_Validation, "vkCreateImageView %d (format %d)", int(r), int(d.format));
    }
    return v;
}
