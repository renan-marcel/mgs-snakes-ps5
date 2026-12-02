#include "formats.h"
#include "test.h"

using namespace r2vk;

TEST(formats_basic) {
    CHECK_EQ(formatInfo(WGPUTextureFormat_RGBA8Unorm).vk, VK_FORMAT_R8G8B8A8_UNORM);
    CHECK_EQ(formatInfo(WGPUTextureFormat_RGBA8Unorm).blockBytes, 4u);
    CHECK(formatInfo(WGPUTextureFormat_Depth32Float).depth);
    CHECK_EQ(formatInfo(WGPUTextureFormat_Depth32Float).aspect, VkImageAspectFlags(VK_IMAGE_ASPECT_DEPTH_BIT));
    CHECK_EQ(formatInfo(WGPUTextureFormat_BC1RGBAUnorm).blockBytes, 8u);
    CHECK_EQ(formatInfo(WGPUTextureFormat_BC1RGBAUnorm).blockWidth, 4u);
    CHECK_EQ(formatInfo(WGPUTextureFormat(0x7fff)).vk, VK_FORMAT_UNDEFINED);
}

// Every format Aurora and the port name (grep of extern/aurora/lib and src for TextureFormat::, 2026-12-02), except
// ASTC and ETC2: r2vk does not offer those features, so Aurora never makes them
static const WGPUTextureFormat kAuroraFormats[] = {
    WGPUTextureFormat_RGBA8Unorm,       WGPUTextureFormat_BGRA8Unorm,        WGPUTextureFormat_BC1RGBAUnorm,
    WGPUTextureFormat_R32Float,         WGPUTextureFormat_BC5RGUnorm,        WGPUTextureFormat_BC3RGBAUnorm,
    WGPUTextureFormat_BC7RGBAUnorm,     WGPUTextureFormat_RG8Unorm,          WGPUTextureFormat_R8Unorm,
    WGPUTextureFormat_R16Sint,          WGPUTextureFormat_Depth32Float,      WGPUTextureFormat_BC7RGBAUnormSrgb,
    WGPUTextureFormat_BC3RGBAUnormSrgb, WGPUTextureFormat_BC2RGBAUnormSrgb,  WGPUTextureFormat_BC1RGBAUnormSrgb,
    WGPUTextureFormat_Stencil8,         WGPUTextureFormat_RGBA8UnormSrgb,    WGPUTextureFormat_RGB10A2Unorm,
    WGPUTextureFormat_Depth24Plus,      WGPUTextureFormat_BGRA8UnormSrgb,    WGPUTextureFormat_BC6HRGBUfloat,
    WGPUTextureFormat_BC6HRGBFloat,     WGPUTextureFormat_BC5RGSnorm,        WGPUTextureFormat_BC4RUnorm,
    WGPUTextureFormat_BC4RSnorm,        WGPUTextureFormat_BC2RGBAUnorm,
};

TEST(formats_cover_aurora) {
    for (auto f : kAuroraFormats) {
        if (formatInfo(f).vk == VK_FORMAT_UNDEFINED) {
            r2test::fail(__FILE__, __LINE__, "no Vulkan format for " + r2test::show(f));
        }
    }
}
