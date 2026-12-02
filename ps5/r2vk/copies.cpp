// r2vk: copies: the encoder's copy commands and the regions they share with the queue's WriteTexture.
#include <algorithm>

#include "core.h"
#include "objects.h"

using namespace r2vk;

namespace r2vk {

namespace {
uint32_t divUp(uint32_t a, uint32_t b) { return (a + b - 1) / b; }
bool is3D(const WGPUTextureImpl* t) { return t->dimension == WGPUTextureDimension_3D; }
}  // namespace

uint64_t requiredBytes(const WGPUTexelCopyBufferLayout& layout, WGPUTextureFormat format, const WGPUExtent3D& size) {
    const FormatInfo& f = formatInfo(format);
    const uint64_t rowBytes = uint64_t(divUp(size.width, f.blockWidth)) * f.blockBytes;
    const uint32_t rows = divUp(size.height, f.blockHeight);
    if (rowBytes == 0 || rows == 0 || size.depthOrArrayLayers == 0) return 0;
    const uint64_t bpr = layout.bytesPerRow == WGPU_COPY_STRIDE_UNDEFINED ? rowBytes : layout.bytesPerRow;
    const uint64_t rpi = layout.rowsPerImage == WGPU_COPY_STRIDE_UNDEFINED ? rows : layout.rowsPerImage;
    return bpr * rpi * (size.depthOrArrayLayers - 1) + bpr * (rows - 1) + rowBytes;
}

SubRange copyRange(const WGPUTexelCopyTextureInfo& texture, const WGPUExtent3D& size) {
    if (is3D(texture.texture)) return {texture.mipLevel, 1, 0, 1};
    return {texture.mipLevel, 1, texture.origin.z, size.depthOrArrayLayers};
}

VkBufferImageCopy bufferImageRegion(VkDeviceSize bufferOffset, const WGPUTexelCopyBufferLayout& layout,
                                    const WGPUTexelCopyTextureInfo& texture, const WGPUExtent3D& size) {
    const WGPUTextureImpl* t = texture.texture;
    const FormatInfo& f = formatInfo(t->format);
    VkBufferImageCopy r{};
    r.bufferOffset = bufferOffset;
    if (layout.bytesPerRow != WGPU_COPY_STRIDE_UNDEFINED) {
        r.bufferRowLength = layout.bytesPerRow / f.blockBytes * f.blockWidth;
    }
    if (layout.rowsPerImage != WGPU_COPY_STRIDE_UNDEFINED) r.bufferImageHeight = layout.rowsPerImage * f.blockHeight;
    r.imageSubresource.aspectMask = aspectOf(t->format, texture.aspect);
    r.imageSubresource.mipLevel = texture.mipLevel;
    // A compressed mip smaller than its blocks: Vulkan wants the extent cut at the edge of the mip
    const uint32_t mipW = std::max(1u, t->width >> texture.mipLevel);
    const uint32_t mipH = std::max(1u, t->height >> texture.mipLevel);
    const uint32_t w = std::min(size.width, mipW - std::min(mipW, texture.origin.x));
    const uint32_t h = std::min(size.height, mipH - std::min(mipH, texture.origin.y));
    if (is3D(t)) {
        r.imageSubresource.baseArrayLayer = 0;
        r.imageSubresource.layerCount = 1;
        r.imageOffset = {int32_t(texture.origin.x), int32_t(texture.origin.y), int32_t(texture.origin.z)};
        r.imageExtent = {w, h, size.depthOrArrayLayers};
    } else {
        r.imageSubresource.baseArrayLayer = texture.origin.z;
        r.imageSubresource.layerCount = size.depthOrArrayLayers;
        r.imageOffset = {int32_t(texture.origin.x), int32_t(texture.origin.y), 0};
        r.imageExtent = {w, h, 1};
    }
    return r;
}

}  // namespace r2vk

namespace {
bool empty(const WGPUExtent3D* s) { return !s->width || !s->height || !s->depthOrArrayLayers; }
}  // namespace

void wgpuCommandEncoderCopyBufferToBuffer(WGPUCommandEncoder encoder, WGPUBuffer source, uint64_t sourceOffset,
                                          WGPUBuffer destination, uint64_t destinationOffset, uint64_t size) {
    if (size == WGPU_WHOLE_SIZE) size = source->size - sourceOffset;
    if (size == 0) return;
    encoder->keep.emplace_back(source);
    encoder->keep.emplace_back(destination);
    encoder->cmds.push_back([source, sourceOffset, destination, destinationOffset, size](VkCommandBuffer cb) {
        std::vector<VkBufferMemoryBarrier2> buffers;
        source->track.use(source->buffer, Use::CopySrc, buffers);
        destination->track.use(destination->buffer, Use::CopyDst, buffers);
        barriers(cb, {}, buffers);
        const VkBufferCopy region{sourceOffset, destinationOffset, size};
        vk::CmdCopyBuffer(cb, source->buffer, destination->buffer, 1, &region);
    });
}

void wgpuCommandEncoderCopyBufferToTexture(WGPUCommandEncoder encoder, const WGPUTexelCopyBufferInfo* source,
                                           const WGPUTexelCopyTextureInfo* destination, const WGPUExtent3D* copySize) {
    if (empty(copySize)) return;
    WGPUBufferImpl* b = source->buffer;
    WGPUTextureImpl* t = destination->texture;
    encoder->keep.emplace_back(b);
    encoder->keep.emplace_back(t);
    const VkBufferImageCopy region = bufferImageRegion(source->layout.offset, source->layout, *destination, *copySize);
    const SubRange range = copyRange(*destination, *copySize);
    encoder->cmds.push_back([b, t, region, range](VkCommandBuffer cb) {
        std::vector<VkImageMemoryBarrier2> images;
        std::vector<VkBufferMemoryBarrier2> buffers;
        b->track.use(b->buffer, Use::CopySrc, buffers);
        t->track.use(t->image, range, Use::CopyDst, images);
        barriers(cb, images, buffers);
        vk::CmdCopyBufferToImage(cb, b->buffer, t->image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
    });
}

void wgpuCommandEncoderCopyTextureToBuffer(WGPUCommandEncoder encoder, const WGPUTexelCopyTextureInfo* source,
                                           const WGPUTexelCopyBufferInfo* destination, const WGPUExtent3D* copySize) {
    if (empty(copySize)) return;
    WGPUTextureImpl* t = source->texture;
    WGPUBufferImpl* b = destination->buffer;
    encoder->keep.emplace_back(b);
    encoder->keep.emplace_back(t);
    const VkBufferImageCopy region =
        bufferImageRegion(destination->layout.offset, destination->layout, *source, *copySize);
    const SubRange range = copyRange(*source, *copySize);
    encoder->cmds.push_back([b, t, region, range](VkCommandBuffer cb) {
        std::vector<VkImageMemoryBarrier2> images;
        std::vector<VkBufferMemoryBarrier2> buffers;
        t->track.use(t->image, range, Use::CopySrc, images);
        b->track.use(b->buffer, Use::CopyDst, buffers);
        barriers(cb, images, buffers);
        vk::CmdCopyImageToBuffer(cb, t->image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, b->buffer, 1, &region);
    });
}

void wgpuCommandEncoderCopyTextureToTexture(WGPUCommandEncoder encoder, const WGPUTexelCopyTextureInfo* source,
                                            const WGPUTexelCopyTextureInfo* destination, const WGPUExtent3D* copySize) {
    if (empty(copySize)) return;
    WGPUTextureImpl* s = source->texture;
    WGPUTextureImpl* d = destination->texture;
    encoder->keep.emplace_back(s);
    encoder->keep.emplace_back(d);
    // Only the subresource, offset and extent of each side are taken from these regions
    const WGPUTexelCopyBufferLayout none{0, WGPU_COPY_STRIDE_UNDEFINED, WGPU_COPY_STRIDE_UNDEFINED};
    const VkBufferImageCopy from = bufferImageRegion(0, none, *source, *copySize);
    const VkBufferImageCopy to = bufferImageRegion(0, none, *destination, *copySize);
    VkImageCopy region{};
    region.srcSubresource = from.imageSubresource;
    region.srcOffset = from.imageOffset;
    region.dstSubresource = to.imageSubresource;
    region.dstOffset = to.imageOffset;
    region.extent = {std::min(from.imageExtent.width, to.imageExtent.width),
                     std::min(from.imageExtent.height, to.imageExtent.height), from.imageExtent.depth};
    const SubRange fromRange = copyRange(*source, *copySize);
    const SubRange toRange = copyRange(*destination, *copySize);
    encoder->cmds.push_back([s, d, region, fromRange, toRange](VkCommandBuffer cb) {
        std::vector<VkImageMemoryBarrier2> images;
        s->track.use(s->image, fromRange, Use::CopySrc, images);
        d->track.use(d->image, toRange, Use::CopyDst, images);
        barriers(cb, images, {});
        vk::CmdCopyImage(cb, s->image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, d->image,
                         VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
    });
}
