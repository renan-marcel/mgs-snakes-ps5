// r2vk host tests: descriptor pool bookkeeping (pools.h) and pipeline keys (keys.h)
#include <vector>

#include "keys.h"
#include "pools.h"
#include "test.h"

using namespace r2vk;

namespace {
SetCounts oneUniformOneSampler() {
    SetCounts k{};
    k.counts[size_t(DescriptorKind::Uniform)] = 1;
    k.counts[size_t(DescriptorKind::Sampler)] = 1;
    return k;
}

// A render pipeline descriptor that owns its parts (so a copy can be changed without touching the original)
struct Desc {
    WGPUBlendState blend{};
    WGPUColorTargetState target{};
    WGPUFragmentState fragment{};
    WGPUVertexAttribute attribute{};
    WGPUVertexBufferLayout buffer{};
    WGPURenderPipelineDescriptor d{};
    Desc() {
        blend.color = {WGPUBlendOperation_Add, WGPUBlendFactor_SrcAlpha, WGPUBlendFactor_OneMinusSrcAlpha};
        blend.alpha = {WGPUBlendOperation_Add, WGPUBlendFactor_One, WGPUBlendFactor_Zero};
        target.format = WGPUTextureFormat_RGBA8Unorm;
        target.writeMask = WGPUColorWriteMask_All;
        target.blend = &blend;
        fragment.module = reinterpret_cast<WGPUShaderModule>(0x1000);
        fragment.entryPoint = WGPUStringView{"fs_main", WGPU_STRLEN};
        fragment.targetCount = 1;
        fragment.targets = &target;
        attribute = {nullptr, WGPUVertexFormat_Float32x3, 0, 0};
        buffer = {nullptr, WGPUVertexStepMode_Vertex, 12, 1, &attribute};
        d.layout = reinterpret_cast<WGPUPipelineLayout>(0x2000);
        d.vertex.module = reinterpret_cast<WGPUShaderModule>(0x1000);
        d.vertex.entryPoint = WGPUStringView{"vs_main", WGPU_STRLEN};
        d.vertex.bufferCount = 1;
        d.vertex.buffers = &buffer;
        d.primitive.topology = WGPUPrimitiveTopology_TriangleList;
        d.multisample.count = 1;
        d.multisample.mask = ~0u;
        d.fragment = &fragment;
    }
    Desc(const Desc& o) : Desc() {
        blend = o.blend;
        target = o.target;
        target.blend = &blend;
        fragment = o.fragment;
        fragment.targets = &target;
        attribute = o.attribute;
        buffer = o.buffer;
        buffer.attributes = &attribute;
        d = o.d;
        d.vertex.buffers = &buffer;
        d.fragment = &fragment;
    }
};
}  // namespace

TEST(pools_grow) {
    PoolSet p(64);
    for (int i = 0; i < 5000; i++) p.take(oneUniformOneSampler());
    CHECK_EQ(p.poolCount(), size_t(79));
}

TEST(pools_reset_on_retire) {
    PoolSet p(64);
    std::vector<size_t> taken;
    for (int i = 0; i < 200; i++) taken.push_back(p.take(oneUniformOneSampler()).pool);
    p.retire();
    CHECK_EQ(p.freePools(), size_t(0));  // (every set still alive: nothing may be reset)
    for (size_t pool : taken) p.release(pool);
    p.retire();
    CHECK_EQ(p.freePools(), p.poolCount());
    const PoolSet::Take again = p.take(oneUniformOneSampler());
    CHECK(again.reset);   // a free pool is used again (reset first), no new one
    CHECK(!again.fresh);
    CHECK_EQ(p.poolCount(), size_t(4));
}

TEST(pipeline_key_equal) {
    Desc a;
    Desc copy(a);
    CHECK_EQ(hashKey(a.d), hashKey(copy.d));
    Desc other(a);
    other.blend.color.srcFactor = WGPUBlendFactor_One;
    CHECK(hashKey(a.d) != hashKey(other.d));
    Desc entry(a);
    entry.fragment.entryPoint = WGPUStringView{"fs_other", WGPU_STRLEN};
    CHECK(hashKey(a.d) != hashKey(entry.d));
}
