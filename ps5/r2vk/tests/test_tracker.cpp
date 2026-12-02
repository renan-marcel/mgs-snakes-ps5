#include "test.h"
#include "tracker.h"

using namespace r2vk;

static const VkImage img = reinterpret_cast<VkImage>(uintptr_t(0x1000));
static const VkBuffer buf = reinterpret_cast<VkBuffer>(uintptr_t(0x2000));

TEST(tracker_first_use_from_undefined) {
    TextureTrack t(1, 1, VK_IMAGE_ASPECT_COLOR_BIT);
    std::vector<VkImageMemoryBarrier2> b;
    t.use(img, {0, 1, 0, 1}, Use::Color, b);
    CHECK_EQ(b.size(), 1u);
    if (b.size() != 1) return;
    CHECK_EQ(b[0].oldLayout, VK_IMAGE_LAYOUT_UNDEFINED);
    CHECK_EQ(b[0].newLayout, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    CHECK_EQ(b[0].image, img);
}

TEST(tracker_read_after_read_no_barrier) {
    TextureTrack t(1, 1, VK_IMAGE_ASPECT_COLOR_BIT);
    std::vector<VkImageMemoryBarrier2> b;
    t.use(img, {0, 1, 0, 1}, Use::Sampled, b);
    b.clear();
    t.use(img, {0, 1, 0, 1}, Use::Sampled, b);
    CHECK_EQ(b.size(), 0u);
}

TEST(tracker_color_then_sampled) {
    TextureTrack t(1, 1, VK_IMAGE_ASPECT_COLOR_BIT);
    std::vector<VkImageMemoryBarrier2> b;
    t.use(img, {0, 1, 0, 1}, Use::Color, b);
    b.clear();
    t.use(img, {0, 1, 0, 1}, Use::Sampled, b);
    CHECK_EQ(b.size(), 1u);
    if (b.size() != 1) return;
    CHECK_EQ(b[0].oldLayout, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    CHECK_EQ(b[0].newLayout, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    CHECK(b[0].srcStageMask & VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT);
    CHECK(b[0].dstAccessMask & VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
}

TEST(tracker_one_mip_only) {
    TextureTrack t(4, 1, VK_IMAGE_ASPECT_COLOR_BIT);
    std::vector<VkImageMemoryBarrier2> b;
    t.use(img, {1, 1, 0, 1}, Use::CopyDst, b);
    CHECK_EQ(b.size(), 1u);
    if (b.size() != 1) return;
    CHECK_EQ(b[0].subresourceRange.baseMipLevel, 1u);
    CHECK_EQ(b[0].subresourceRange.levelCount, 1u);
    b.clear();
    t.use(img, {0, 4, 0, 1}, Use::Sampled, b);
    // mips 0, 2 and 3 come from UNDEFINED, mip 1 from TRANSFER_DST
    uint32_t fromUndefined = 0, fromCopy = 0;
    for (const auto& x : b) {
        if (x.oldLayout == VK_IMAGE_LAYOUT_UNDEFINED) fromUndefined += x.subresourceRange.levelCount;
        if (x.oldLayout == VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL) {
            fromCopy += x.subresourceRange.levelCount;
            CHECK_EQ(x.subresourceRange.baseMipLevel, 1u);
        }
        CHECK_EQ(x.newLayout, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    }
    CHECK_EQ(fromUndefined, 3u);
    CHECK_EQ(fromCopy, 1u);
}

TEST(tracker_write_after_write_barrier) {
    TextureTrack t(1, 1, VK_IMAGE_ASPECT_COLOR_BIT);
    std::vector<VkImageMemoryBarrier2> b;
    t.use(img, {0, 1, 0, 1}, Use::StorageWrite, b);
    b.clear();
    t.use(img, {0, 1, 0, 1}, Use::StorageWrite, b);
    CHECK_EQ(b.size(), 1u);
    if (b.size() != 1) return;
    CHECK_EQ(b[0].oldLayout, VK_IMAGE_LAYOUT_GENERAL);
    CHECK_EQ(b[0].newLayout, VK_IMAGE_LAYOUT_GENERAL);
}

TEST(buffer_copy_then_vertex) {
    BufferTrack t;
    std::vector<VkBufferMemoryBarrier2> b;
    t.use(buf, Use::CopyDst, b);
    b.clear();
    t.use(buf, Use::Vertex, b);
    CHECK_EQ(b.size(), 1u);
    if (b.size() != 1) return;
    CHECK(b[0].srcAccessMask & VK_ACCESS_2_TRANSFER_WRITE_BIT);
    CHECK(b[0].dstAccessMask & VK_ACCESS_2_VERTEX_ATTRIBUTE_READ_BIT);
    CHECK_EQ(b[0].buffer, buf);
}

TEST(buffer_reads_merge) {
    BufferTrack t;
    std::vector<VkBufferMemoryBarrier2> b;
    t.use(buf, Use::CopyDst, b);
    t.use(buf, Use::Vertex, b);
    b.clear();
    t.use(buf, Use::Uniform, b);
    CHECK_EQ(b.size(), 0u);
}
