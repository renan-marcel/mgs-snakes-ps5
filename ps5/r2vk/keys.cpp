// r2vk: render pipeline keys (keys.h).
#include "keys.h"

#include <cstring>
#include <initializer_list>

namespace r2vk {

namespace {

struct Hash {
    uint64_t h = 1469598103934665603ull;  // FNV-1a
    void bytes(const void* data, size_t n) {
        const auto* p = static_cast<const unsigned char*>(data);
        for (size_t i = 0; i < n; i++) {
            h ^= p[i];
            h *= 1099511628211ull;
        }
    }
    template <class T> void add(const T& v) { bytes(&v, sizeof v); }
    void text(WGPUStringView v) {
        const size_t n = !v.data ? 0 : v.length == WGPU_STRLEN ? std::strlen(v.data) : v.length;
        add(n);
        bytes(v.data, n);
    }
    void constants(size_t count, const WGPUConstantEntry* c) {
        add(count);
        for (size_t i = 0; i < count; i++) {
            text(c[i].key);
            add(c[i].value);
        }
    }
};

}  // namespace

uint64_t hashKey(const WGPURenderPipelineDescriptor& d) {
    Hash h;
    h.add(d.layout);
    const WGPUVertexState& v = d.vertex;
    h.add(v.module);
    h.text(v.entryPoint);
    h.constants(v.constantCount, v.constants);
    h.add(v.bufferCount);
    for (size_t i = 0; i < v.bufferCount; i++) {
        const WGPUVertexBufferLayout& b = v.buffers[i];
        h.add(b.stepMode);
        h.add(b.arrayStride);
        h.add(b.attributeCount);
        for (size_t a = 0; a < b.attributeCount; a++) {
            h.add(b.attributes[a].format);
            h.add(b.attributes[a].offset);
            h.add(b.attributes[a].shaderLocation);
        }
    }
    h.add(d.primitive.topology);
    h.add(d.primitive.stripIndexFormat);
    h.add(d.primitive.frontFace);
    h.add(d.primitive.cullMode);
    h.add(d.primitive.unclippedDepth);
    h.add(d.depthStencil != nullptr);
    if (const WGPUDepthStencilState* s = d.depthStencil) {
        h.add(s->format);
        h.add(s->depthWriteEnabled);
        h.add(s->depthCompare);
        for (const WGPUStencilFaceState* f : {&s->stencilFront, &s->stencilBack}) {
            h.add(f->compare);
            h.add(f->failOp);
            h.add(f->depthFailOp);
            h.add(f->passOp);
        }
        h.add(s->stencilReadMask);
        h.add(s->stencilWriteMask);
        h.add(s->depthBias);
        h.add(s->depthBiasSlopeScale);
        h.add(s->depthBiasClamp);
    }
    h.add(d.multisample.count);
    h.add(d.multisample.mask);
    h.add(d.multisample.alphaToCoverageEnabled);
    h.add(d.fragment != nullptr);
    if (const WGPUFragmentState* f = d.fragment) {
        h.add(f->module);
        h.text(f->entryPoint);
        h.constants(f->constantCount, f->constants);
        h.add(f->targetCount);
        for (size_t i = 0; i < f->targetCount; i++) {
            const WGPUColorTargetState& t = f->targets[i];
            h.add(t.format);
            h.add(t.writeMask);
            h.add(t.blend != nullptr);
            if (t.blend) {
                for (const WGPUBlendComponent* c : {&t.blend->color, &t.blend->alpha}) {
                    h.add(c->operation);
                    h.add(c->srcFactor);
                    h.add(c->dstFactor);
                }
            }
        }
    }
    return h.h;
}

}  // namespace r2vk
