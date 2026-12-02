// r2vk: WebGPU texture formats in Vulkan terms (formats.h).
//
// The formats Aurora and the port name (grep for TextureFormat::, 2026-12-02) plus the usual render-target ones.
// ASTC and ETC2 are left out: r2vk reports neither feature, so Aurora never makes them. Depth24Plus is D32_SFLOAT
// (WebGPU allows any depth of at least 24 bits; AMD has no packed D24).
#include "formats.h"

namespace r2vk {

namespace {
constexpr VkImageAspectFlags kColor = VK_IMAGE_ASPECT_COLOR_BIT;
constexpr VkImageAspectFlags kDepth = VK_IMAGE_ASPECT_DEPTH_BIT;
constexpr VkImageAspectFlags kStencil = VK_IMAGE_ASPECT_STENCIL_BIT;

constexpr FormatInfo color(VkFormat vk, uint32_t bytes) {
    return {.vk = vk, .aspect = kColor, .blockBytes = bytes, .renderable = true};
}
constexpr FormatInfo block(VkFormat vk, uint32_t bytes) {
    return {.vk = vk, .aspect = kColor, .blockBytes = bytes, .blockWidth = 4, .blockHeight = 4};
}
}  // namespace

const FormatInfo& formatInfo(WGPUTextureFormat format) {
    static const FormatInfo none{};
    static const FormatInfo r8 = color(VK_FORMAT_R8_UNORM, 1);
    static const FormatInfo rg8 = color(VK_FORMAT_R8G8_UNORM, 2);
    static const FormatInfo r16s = color(VK_FORMAT_R16_SINT, 2);
    static const FormatInfo r32f = color(VK_FORMAT_R32_SFLOAT, 4);
    static const FormatInfo rgba8 = color(VK_FORMAT_R8G8B8A8_UNORM, 4);
    static const FormatInfo rgba8s = color(VK_FORMAT_R8G8B8A8_SRGB, 4);
    static const FormatInfo bgra8 = color(VK_FORMAT_B8G8R8A8_UNORM, 4);
    static const FormatInfo bgra8s = color(VK_FORMAT_B8G8R8A8_SRGB, 4);
    static const FormatInfo rgb10a2 = color(VK_FORMAT_A2B10G10R10_UNORM_PACK32, 4);
    static const FormatInfo rg16f = color(VK_FORMAT_R16G16_SFLOAT, 4);
    static const FormatInfo rgba16f = color(VK_FORMAT_R16G16B16A16_SFLOAT, 8);
    static const FormatInfo rgba32f = color(VK_FORMAT_R32G32B32A32_SFLOAT, 16);
    static const FormatInfo d32{.vk = VK_FORMAT_D32_SFLOAT, .aspect = kDepth, .blockBytes = 4, .depth = true,
                                .renderable = true};
    static const FormatInfo d32s8{.vk = VK_FORMAT_D32_SFLOAT_S8_UINT, .aspect = kDepth | kStencil, .blockBytes = 5,
                                  .depth = true, .stencil = true, .renderable = true};
    static const FormatInfo s8{.vk = VK_FORMAT_S8_UINT, .aspect = kStencil, .blockBytes = 1, .stencil = true,
                               .renderable = true};
    static const FormatInfo bc1 = block(VK_FORMAT_BC1_RGBA_UNORM_BLOCK, 8);
    static const FormatInfo bc1s = block(VK_FORMAT_BC1_RGBA_SRGB_BLOCK, 8);
    static const FormatInfo bc2 = block(VK_FORMAT_BC2_UNORM_BLOCK, 16);
    static const FormatInfo bc2s = block(VK_FORMAT_BC2_SRGB_BLOCK, 16);
    static const FormatInfo bc3 = block(VK_FORMAT_BC3_UNORM_BLOCK, 16);
    static const FormatInfo bc3s = block(VK_FORMAT_BC3_SRGB_BLOCK, 16);
    static const FormatInfo bc4 = block(VK_FORMAT_BC4_UNORM_BLOCK, 8);
    static const FormatInfo bc4s = block(VK_FORMAT_BC4_SNORM_BLOCK, 8);
    static const FormatInfo bc5 = block(VK_FORMAT_BC5_UNORM_BLOCK, 16);
    static const FormatInfo bc5s = block(VK_FORMAT_BC5_SNORM_BLOCK, 16);
    static const FormatInfo bc6u = block(VK_FORMAT_BC6H_UFLOAT_BLOCK, 16);
    static const FormatInfo bc6f = block(VK_FORMAT_BC6H_SFLOAT_BLOCK, 16);
    static const FormatInfo bc7 = block(VK_FORMAT_BC7_UNORM_BLOCK, 16);
    static const FormatInfo bc7s = block(VK_FORMAT_BC7_SRGB_BLOCK, 16);

    switch (format) {
    case WGPUTextureFormat_R8Unorm: return r8;
    case WGPUTextureFormat_RG8Unorm: return rg8;
    case WGPUTextureFormat_R16Sint: return r16s;
    case WGPUTextureFormat_R32Float: return r32f;
    case WGPUTextureFormat_RGBA8Unorm: return rgba8;
    case WGPUTextureFormat_RGBA8UnormSrgb: return rgba8s;
    case WGPUTextureFormat_BGRA8Unorm: return bgra8;
    case WGPUTextureFormat_BGRA8UnormSrgb: return bgra8s;
    case WGPUTextureFormat_RGB10A2Unorm: return rgb10a2;
    case WGPUTextureFormat_RG16Float: return rg16f;
    case WGPUTextureFormat_RGBA16Float: return rgba16f;
    case WGPUTextureFormat_RGBA32Float: return rgba32f;
    case WGPUTextureFormat_Depth32Float:
    case WGPUTextureFormat_Depth24Plus: return d32;
    case WGPUTextureFormat_Depth24PlusStencil8:
    case WGPUTextureFormat_Depth32FloatStencil8: return d32s8;
    case WGPUTextureFormat_Stencil8: return s8;
    case WGPUTextureFormat_BC1RGBAUnorm: return bc1;
    case WGPUTextureFormat_BC1RGBAUnormSrgb: return bc1s;
    case WGPUTextureFormat_BC2RGBAUnorm: return bc2;
    case WGPUTextureFormat_BC2RGBAUnormSrgb: return bc2s;
    case WGPUTextureFormat_BC3RGBAUnorm: return bc3;
    case WGPUTextureFormat_BC3RGBAUnormSrgb: return bc3s;
    case WGPUTextureFormat_BC4RUnorm: return bc4;
    case WGPUTextureFormat_BC4RSnorm: return bc4s;
    case WGPUTextureFormat_BC5RGUnorm: return bc5;
    case WGPUTextureFormat_BC5RGSnorm: return bc5s;
    case WGPUTextureFormat_BC6HRGBUfloat: return bc6u;
    case WGPUTextureFormat_BC6HRGBFloat: return bc6f;
    case WGPUTextureFormat_BC7RGBAUnorm: return bc7;
    case WGPUTextureFormat_BC7RGBAUnormSrgb: return bc7s;
    default: return none;
    }
}

}  // namespace r2vk
