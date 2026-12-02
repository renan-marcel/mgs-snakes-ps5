// PS5 port: the r2vk engine's probe (PPSA99204, "Twin Snakes PS5 r2vk Probe"), built with R2_PS5_ENGINE=vulkan.
//
// Through webgpu_cpp.h exactly as Aurora's gpu.cpp starts its device (instance with TimedWaitAny, the display plane
// surface, adapter and device through WaitAny), then:
//   - readback: a 64x64 gradient written with WriteTexture, copied to a second texture, copied to a MapRead buffer,
//     mapped and compared byte by byte ("readback ok" or the first texel that differs);
//   - 600 frames clearing the screen to a colour that cycles; every frame also makes, writes, uses and releases a
//     1 MiB buffer and a 256x256 texture (what is released must be freed: the memory lines must stay level);
//   - Task 6: a textured quad drawn into a 64x64 target and read back ("quad pixel ok": the uniform at a dynamic
//     offset, the immediates and the viewport's y flip all matter to it), then drawn on the screen every frame (the
//     screen's top half: green over black); 5000 bind groups bound in one frame, twice ("5000 bind groups ok");
//     a broken WGSL module ("WGSL error reported: probe_broken_wgsl"); a compute pass ("compute ok").
// Its log: /data/homebrew/PPSA99204/logs/r2vk_probe_<time>.txt (r2vk's own lines in it too).
// docs/superpowers/plans/2026-12-02-ps5-vulkan-engine-m1.md, Tasks 4 to 6.
#include <webgpu/webgpu_cpp.h>

#include <ps5platform/kernel.h>

#include <cmath>
#include <cstdlib>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "logfile.h"
#include "platform.h"

namespace {
constexpr const char* kTitle = "PPSA99204";
constexpr int kFrames = 600;

bool fail(const char* what) {
    logfile_line("r2vk probe: FAILED %s", what);
    return false;
}

std::string text(wgpu::StringView v) { return v.data ? std::string(v.data, strnlen(v.data, v.length)) : ""; }

void logMemory(int frame) {
    off_t at = 0;
    size_t largest = 0;
    sceKernelAvailableDirectMemorySize(0, sceKernelGetDirectMemorySize(), 0x10000, &at, &largest);
    logfile_line("r2vk probe: frame %d: direct memory free %zu KiB (largest block)", frame, largest >> 10);
}

wgpu::Texture texture(const wgpu::Device& device, uint32_t size, wgpu::TextureUsage usage) {
    const wgpu::TextureDescriptor d{.usage = usage, .size = {size, size, 1}, .format = wgpu::TextureFormat::RGBA8Unorm};
    return device.CreateTexture(&d);
}

// Write, copy, copy back, map, compare
bool readback(const wgpu::Instance& instance, const wgpu::Device& device, const wgpu::Queue& queue) {
    constexpr uint32_t n = 64, row = 256;  // (row: a copy's bytesPerRow must be a multiple of 256)
    std::vector<uint8_t> pixels(row * n);
    for (uint32_t y = 0; y < n; y++) {
        for (uint32_t x = 0; x < n; x++) {
            uint8_t* p = &pixels[y * row + x * 4];
            p[0] = uint8_t(x * 4);
            p[1] = uint8_t(y * 4);
            p[2] = uint8_t(x ^ y);
            p[3] = 255;
        }
    }
    const auto usage = wgpu::TextureUsage::CopySrc | wgpu::TextureUsage::CopyDst;
    wgpu::Texture a = texture(device, n, usage), b = texture(device, n, usage);
    const wgpu::TexelCopyBufferLayout layout{.offset = 0, .bytesPerRow = row, .rowsPerImage = n};
    const wgpu::Extent3D size{n, n, 1};
    const wgpu::TexelCopyTextureInfo at{.texture = a};
    queue.WriteTexture(&at, pixels.data(), pixels.size(), &layout, &size);
    const wgpu::BufferDescriptor bd{.usage = wgpu::BufferUsage::MapRead | wgpu::BufferUsage::CopyDst,
                                    .size = pixels.size()};
    wgpu::Buffer out = device.CreateBuffer(&bd);
    wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
    const wgpu::TexelCopyTextureInfo bt{.texture = b};
    encoder.CopyTextureToTexture(&at, &bt, &size);
    const wgpu::TexelCopyBufferInfo outInfo{.layout = layout, .buffer = out};
    encoder.CopyTextureToBuffer(&bt, &outInfo, &size);
    wgpu::CommandBuffer commands = encoder.Finish();
    queue.Submit(1, &commands);
    bool mapped = false;
    auto future = out.MapAsync(wgpu::MapMode::Read, 0, pixels.size(), wgpu::CallbackMode::WaitAnyOnly,
                               [&](wgpu::MapAsyncStatus status, wgpu::StringView message) {
                                   mapped = status == wgpu::MapAsyncStatus::Success;
                                   if (!mapped) logfile_line("r2vk probe: MapAsync: %s", text(message).c_str());
                               });
    if (instance.WaitAny(future, 5'000'000'000) != wgpu::WaitStatus::Success || !mapped) return fail("MapAsync");
    const auto* got = static_cast<const uint8_t*>(out.GetConstMappedRange(0, pixels.size()));
    if (!got) return fail("GetConstMappedRange");
    for (uint32_t y = 0; y < n; y++) {
        if (std::memcmp(got + y * row, pixels.data() + y * row, n * 4) != 0) {
            uint32_t x = 0;
            while (std::memcmp(got + y * row + x * 4, pixels.data() + y * row + x * 4, 4) == 0) x++;
            logfile_line("r2vk probe: readback mismatch at %u,%u", x, y);
            out.Unmap();
            return false;
        }
    }
    out.Unmap();
    logfile_line("r2vk probe: readback ok");
    return true;
}

// --- Task 6: shaders, bind groups, pipelines, passes ------------------------------------------------------------

int gErrors = 0;
std::string gLastError;

constexpr char kQuadWgsl[] = R"(
struct U { tint: vec4f };
struct Imm { scale: vec4f };
@group(0) @binding(0) var<uniform> u: U;
@group(0) @binding(1) var tex: texture_2d<f32>;
@group(0) @binding(2) var samp: sampler;
var<immediate> imm: Imm;
struct VOut { @builtin(position) pos: vec4f, @location(0) uv: vec2f };
@vertex fn vs_main(@location(0) pos: vec2f, @location(1) uv: vec2f) -> VOut {
    var o: VOut;
    o.pos = vec4f(pos, 0.0, 1.0);
    o.uv = uv;
    return o;
}
@fragment fn fs_main(i: VOut) -> @location(0) vec4f {
    return textureSample(tex, samp, i.uv) * u.tint * imm.scale;
}
)";

constexpr char kComputeWgsl[] = R"(
@group(0) @binding(0) var<storage, read_write> data: array<u32>;
@compute @workgroup_size(64) fn cs_main(@builtin(global_invocation_id) id: vec3u) {
    data[id.x] = data[id.x] * 2u + 1u;
}
)";

wgpu::ShaderModule shader(const wgpu::Device& device, const char* code, const char* label) {
    wgpu::ShaderSourceWGSL wgsl;
    wgsl.code = code;
    wgpu::ShaderModuleDescriptor d;
    d.nextInChain = &wgsl;
    d.label = label;
    return device.CreateShaderModule(&d);
}

wgpu::Buffer buffer(const wgpu::Device& device, uint64_t size, wgpu::BufferUsage usage) {
    const wgpu::BufferDescriptor d{.usage = usage, .size = size};
    return device.CreateBuffer(&d);
}

// Map a MapRead buffer and wait; null if it failed
const uint8_t* mapRead(const wgpu::Instance& instance, const wgpu::Buffer& b, size_t size) {
    bool mapped = false;
    auto future = b.MapAsync(wgpu::MapMode::Read, 0, size, wgpu::CallbackMode::WaitAnyOnly,
                             [&](wgpu::MapAsyncStatus status, wgpu::StringView) {
                                 mapped = status == wgpu::MapAsyncStatus::Success;
                             });
    if (instance.WaitAny(future, 5'000'000'000) != wgpu::WaitStatus::Success || !mapped) return nullptr;
    return static_cast<const uint8_t*>(b.GetConstMappedRange(0, size));
}

// The quad: the target's top half (WebGPU's y is up), a 4x4 texture of one colour, a tint at dynamic offset 256
// (offset 0 holds zeros) and a scale in the immediates (both 1: if either is lost the quad comes out black)
struct Quad {
    wgpu::BindGroupLayout layout;
    wgpu::PipelineLayout pipelineLayout;
    wgpu::ShaderModule module;
    wgpu::Buffer vertices, indices, uniforms;
    wgpu::Texture source;
    wgpu::Sampler sampler;
    static constexpr uint32_t kTintOffset = 256;
    static constexpr float kScale[4] = {1, 1, 1, 1};

    bool make(const wgpu::Device& device, const wgpu::Queue& queue) {
        wgpu::BindGroupLayoutEntry e[3];
        e[0].binding = 0;
        e[0].visibility = wgpu::ShaderStage::Vertex | wgpu::ShaderStage::Fragment;
        e[0].buffer.type = wgpu::BufferBindingType::Uniform;
        e[0].buffer.hasDynamicOffset = true;
        e[1].binding = 1;
        e[1].visibility = wgpu::ShaderStage::Fragment;
        e[1].texture.sampleType = wgpu::TextureSampleType::Float;
        e[2].binding = 2;
        e[2].visibility = wgpu::ShaderStage::Fragment;
        e[2].sampler.type = wgpu::SamplerBindingType::Filtering;
        const wgpu::BindGroupLayoutDescriptor ld{.entryCount = 3, .entries = e};
        layout = device.CreateBindGroupLayout(&ld);
        wgpu::PipelineLayoutDescriptor pd;
        pd.bindGroupLayoutCount = 1;
        pd.bindGroupLayouts = &layout;
        pd.immediateSize = 16;
        pipelineLayout = device.CreatePipelineLayout(&pd);
        module = shader(device, kQuadWgsl, "probe_quad");

        const float v[] = {-1, 0, 0, 1, 1, 0, 1, 1, 1, 1, 1, 0, -1, 1, 0, 0};  // (x, y, u, v)
        vertices = buffer(device, sizeof v, wgpu::BufferUsage::Vertex | wgpu::BufferUsage::CopyDst);
        queue.WriteBuffer(vertices, 0, v, sizeof v);
        const uint16_t i[] = {0, 1, 2, 0, 2, 3};
        indices = buffer(device, sizeof i, wgpu::BufferUsage::Index | wgpu::BufferUsage::CopyDst);
        queue.WriteBuffer(indices, 0, i, sizeof i);
        float u[128] = {};
        for (int k = 0; k < 4; k++) u[kTintOffset / 4 + k] = 1.0f;
        uniforms = buffer(device, sizeof u, wgpu::BufferUsage::Uniform | wgpu::BufferUsage::CopyDst);
        queue.WriteBuffer(uniforms, 0, u, sizeof u);

        source = texture(device, 4, wgpu::TextureUsage::TextureBinding | wgpu::TextureUsage::CopyDst);
        std::vector<uint8_t> texels(256 * 4);
        for (uint32_t y = 0; y < 4; y++) {
            for (uint32_t x = 0; x < 4; x++) {
                uint8_t* p = &texels[y * 256 + x * 4];
                p[0] = 10, p[1] = 200, p[2] = 30, p[3] = 255;
            }
        }
        const wgpu::TexelCopyTextureInfo at{.texture = source};
        const wgpu::TexelCopyBufferLayout tl{.offset = 0, .bytesPerRow = 256, .rowsPerImage = 4};
        const wgpu::Extent3D size{4, 4, 1};
        queue.WriteTexture(&at, texels.data(), texels.size(), &tl, &size);
        sampler = device.CreateSampler();
        return layout && pipelineLayout && module;
    }

    wgpu::RenderPipeline pipeline(const wgpu::Device& device, wgpu::TextureFormat format) const {
        const wgpu::VertexAttribute attributes[2] = {
            {.format = wgpu::VertexFormat::Float32x2, .offset = 0, .shaderLocation = 0},
            {.format = wgpu::VertexFormat::Float32x2, .offset = 8, .shaderLocation = 1}};
        wgpu::VertexBufferLayout vb;
        vb.stepMode = wgpu::VertexStepMode::Vertex;
        vb.arrayStride = 16;
        vb.attributeCount = 2;
        vb.attributes = attributes;
        wgpu::ColorTargetState target;
        target.format = format;
        wgpu::FragmentState fs;
        fs.module = module;
        fs.entryPoint = "fs_main";
        fs.targetCount = 1;
        fs.targets = &target;
        wgpu::RenderPipelineDescriptor d;
        d.label = "probe_quad";
        d.layout = pipelineLayout;
        d.vertex.module = module;
        d.vertex.entryPoint = "vs_main";
        d.vertex.bufferCount = 1;
        d.vertex.buffers = &vb;
        d.fragment = &fs;
        return device.CreateRenderPipeline(&d);
    }

    wgpu::BindGroup group(const wgpu::Device& device, const wgpu::TextureView& view) const {
        wgpu::BindGroupEntry e[3];
        e[0].binding = 0;
        e[0].buffer = uniforms;
        e[0].size = 16;
        e[1].binding = 1;
        e[1].textureView = view;
        e[2].binding = 2;
        e[2].sampler = sampler;
        const wgpu::BindGroupDescriptor d{.layout = layout, .entryCount = 3, .entries = e};
        return device.CreateBindGroup(&d);
    }

    void draw(const wgpu::RenderPassEncoder& pass, const wgpu::RenderPipeline& p, const wgpu::BindGroup& g) const {
        pass.SetPipeline(p);
        pass.SetBindGroup(0, g, 1, &kTintOffset);
        pass.SetVertexBuffer(0, vertices);
        pass.SetIndexBuffer(indices, wgpu::IndexFormat::Uint16);
        pass.SetImmediates(0, kScale, sizeof kScale);
        pass.DrawIndexed(6);
    }
};

// The quad into a 64x64 target, read back: (32,16) is the quad's colour, (32,48) the clear colour
bool quadPixel(const wgpu::Instance& instance, const wgpu::Device& device, const wgpu::Queue& queue, const Quad& quad,
               wgpu::Texture& target) {
    target = texture(device, 64,
                     wgpu::TextureUsage::RenderAttachment | wgpu::TextureUsage::CopySrc |
                         wgpu::TextureUsage::TextureBinding);
    wgpu::RenderPipeline pipeline = quad.pipeline(device, wgpu::TextureFormat::RGBA8Unorm);
    wgpu::BindGroup group = quad.group(device, quad.source.CreateView());
    const wgpu::RenderPassColorAttachment color{.view = target.CreateView(),
                                                .loadOp = wgpu::LoadOp::Clear,
                                                .storeOp = wgpu::StoreOp::Store,
                                                .clearValue = {0, 0, 0, 1}};
    const wgpu::RenderPassDescriptor rp{.colorAttachmentCount = 1, .colorAttachments = &color};
    wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
    wgpu::RenderPassEncoder pass = encoder.BeginRenderPass(&rp);
    quad.draw(pass, pipeline, group);
    pass.End();
    wgpu::Buffer out = buffer(device, 256 * 64, wgpu::BufferUsage::MapRead | wgpu::BufferUsage::CopyDst);
    const wgpu::TexelCopyTextureInfo from{.texture = target};
    const wgpu::TexelCopyBufferInfo to{.layout = {.offset = 0, .bytesPerRow = 256, .rowsPerImage = 64}, .buffer = out};
    const wgpu::Extent3D size{64, 64, 1};
    encoder.CopyTextureToBuffer(&from, &to, &size);
    wgpu::CommandBuffer commands = encoder.Finish();
    queue.Submit(1, &commands);
    const uint8_t* got = mapRead(instance, out, 256 * 64);
    if (!got) return fail("quad MapAsync");
    const uint8_t* in = got + 16 * 256 + 32 * 4;
    const uint8_t* outside = got + 48 * 256 + 32 * 4;
    auto near = [](const uint8_t* p, int r, int g, int b, int a) {
        return std::abs(p[0] - r) <= 2 && std::abs(p[1] - g) <= 2 && std::abs(p[2] - b) <= 2 && std::abs(p[3] - a) <= 2;
    };
    const bool ok = near(in, 10, 200, 30, 255) && near(outside, 0, 0, 0, 255);
    logfile_line("r2vk probe: quad pixel %s (inside %u,%u,%u,%u; outside %u,%u,%u,%u)", ok ? "ok" : "WRONG", in[0],
                 in[1], in[2], in[3], outside[0], outside[1], outside[2], outside[3]);
    out.Unmap();
    return ok;
}

// A broken module: its error must reach the device's callback, with the module's label
void brokenWgsl(const wgpu::Device& device) {
    const int before = gErrors;
    wgpu::ShaderModule broken = shader(device, "@fragment fn broken( -> {", "probe_broken_wgsl");
    if (gErrors > before && gLastError.find("probe_broken_wgsl") != std::string::npos) {
        logfile_line("r2vk probe: WGSL error reported: probe_broken_wgsl");
    } else {
        logfile_line("r2vk probe: WGSL error NOT reported");
    }
    gErrors = before;  // (expected: not counted against the frames)
}

// 64 numbers doubled plus one by a compute pass, read back
bool compute(const wgpu::Instance& instance, const wgpu::Device& device, const wgpu::Queue& queue) {
    wgpu::BindGroupLayoutEntry e;
    e.binding = 0;
    e.visibility = wgpu::ShaderStage::Compute;
    e.buffer.type = wgpu::BufferBindingType::Storage;
    const wgpu::BindGroupLayoutDescriptor ld{.entryCount = 1, .entries = &e};
    wgpu::BindGroupLayout layout = device.CreateBindGroupLayout(&ld);
    wgpu::PipelineLayoutDescriptor pd;
    pd.bindGroupLayoutCount = 1;
    pd.bindGroupLayouts = &layout;
    wgpu::PipelineLayout pipelineLayout = device.CreatePipelineLayout(&pd);
    wgpu::ComputePipelineDescriptor cd;
    cd.layout = pipelineLayout;
    cd.compute.module = shader(device, kComputeWgsl, "probe_compute");
    cd.compute.entryPoint = "cs_main";
    wgpu::ComputePipeline pipeline = device.CreateComputePipeline(&cd);
    uint32_t numbers[64];
    for (uint32_t i = 0; i < 64; i++) numbers[i] = i;
    wgpu::Buffer data = buffer(device, sizeof numbers,
                               wgpu::BufferUsage::Storage | wgpu::BufferUsage::CopySrc | wgpu::BufferUsage::CopyDst);
    queue.WriteBuffer(data, 0, numbers, sizeof numbers);
    wgpu::BindGroupEntry ge;
    ge.binding = 0;
    ge.buffer = data;
    ge.size = sizeof numbers;
    const wgpu::BindGroupDescriptor gd{.layout = layout, .entryCount = 1, .entries = &ge};
    wgpu::BindGroup group = device.CreateBindGroup(&gd);
    wgpu::Buffer out = buffer(device, sizeof numbers, wgpu::BufferUsage::MapRead | wgpu::BufferUsage::CopyDst);
    wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
    wgpu::ComputePassEncoder pass = encoder.BeginComputePass();
    pass.SetPipeline(pipeline);
    pass.SetBindGroup(0, group);
    pass.DispatchWorkgroups(1);
    pass.End();
    encoder.CopyBufferToBuffer(data, 0, out, 0, sizeof numbers);
    wgpu::CommandBuffer commands = encoder.Finish();
    queue.Submit(1, &commands);
    const auto* got = reinterpret_cast<const uint32_t*>(mapRead(instance, out, sizeof numbers));
    if (!got) return fail("compute MapAsync");
    uint32_t wrong = 64;
    for (uint32_t i = 0; i < 64 && wrong == 64; i++) {
        if (got[i] != i * 2 + 1) wrong = i;
    }
    if (wrong == 64) logfile_line("r2vk probe: compute ok");
    else logfile_line("r2vk probe: compute WRONG at %u: %u", wrong, got[wrong]);
    out.Unmap();
    return wrong == 64;
}

// A buffer and a texture made, written, used and released (every frame)
void churn(const wgpu::Device& device, const wgpu::Queue& queue, wgpu::CommandEncoder& encoder,
           const wgpu::Buffer& sink) {
    static std::vector<uint8_t> bytes(1 << 20, 0x5a);
    const wgpu::BufferDescriptor bd{.usage = wgpu::BufferUsage::Vertex | wgpu::BufferUsage::CopySrc |
                                             wgpu::BufferUsage::CopyDst,
                                    .size = bytes.size()};
    wgpu::Buffer buffer = device.CreateBuffer(&bd);
    queue.WriteBuffer(buffer, 0, bytes.data(), bytes.size());
    encoder.CopyBufferToBuffer(buffer, 0, sink, 0, 256);
    constexpr uint32_t n = 256;
    wgpu::Texture t = texture(device, n, wgpu::TextureUsage::CopyDst | wgpu::TextureUsage::CopySrc);
    const wgpu::TexelCopyBufferLayout layout{.offset = 0, .bytesPerRow = n * 4, .rowsPerImage = n};
    const wgpu::Extent3D size{n, n, 1};
    const wgpu::TexelCopyTextureInfo at{.texture = t};
    queue.WriteTexture(&at, bytes.data(), n * n * 4, &layout, &size);
    const wgpu::TexelCopyBufferInfo into{.layout = {.offset = 0, .bytesPerRow = 256, .rowsPerImage = 1}, .buffer = sink};
    const wgpu::Extent3D one{64, 1, 1};
    encoder.CopyTextureToBuffer(&at, &into, &one);
}  // (buffer and t released here, still used by the encoder: freed after its submission)

bool run() {
    const wgpu::InstanceFeatureName features[] = {wgpu::InstanceFeatureName::TimedWaitAny};
    const wgpu::InstanceDescriptor instanceDescriptor{.requiredFeatureCount = 1, .requiredFeatures = features};
    wgpu::Instance instance = wgpu::CreateInstance(&instanceDescriptor);
    if (!instance) return fail("CreateInstance");

    wgpu::SurfaceSourcePS5DisplayPlane source;
    source.width = 1920;
    source.height = 1080;
    source.refreshMilliHz = 59940;
    const wgpu::SurfaceDescriptor surfaceDescriptor{.nextInChain = &source};
    wgpu::Surface surface = instance.CreateSurface(&surfaceDescriptor);
    if (!surface) return fail("CreateSurface");

    wgpu::Adapter adapter;
    const wgpu::RequestAdapterOptions options{.backendType = wgpu::BackendType::Vulkan, .compatibleSurface = surface};
    auto future = instance.RequestAdapter(&options, wgpu::CallbackMode::WaitAnyOnly,
                                          [&](wgpu::RequestAdapterStatus status, wgpu::Adapter a, wgpu::StringView) {
                                              if (status == wgpu::RequestAdapterStatus::Success) adapter = std::move(a);
                                          });
    if (instance.WaitAny(future, 5'000'000'000) != wgpu::WaitStatus::Success || !adapter) return fail("RequestAdapter");
    wgpu::AdapterInfo info;
    adapter.GetInfo(&info);
    logfile_line("r2vk probe: adapter %s (%s)", text(info.device).c_str(), text(info.description).c_str());

    wgpu::Device device;
    wgpu::DeviceDescriptor deviceDescriptor;
    deviceDescriptor.SetUncapturedErrorCallback([](const wgpu::Device&, wgpu::ErrorType type, wgpu::StringView message) {
        logfile_line("r2vk probe: WebGPU error %d: %s", int(type), text(message).c_str());
        gErrors++;
        gLastError = text(message);
    });
    future = adapter.RequestDevice(&deviceDescriptor, wgpu::CallbackMode::WaitAnyOnly,
                                   [&](wgpu::RequestDeviceStatus status, wgpu::Device d, wgpu::StringView message) {
                                       if (status == wgpu::RequestDeviceStatus::Success) device = std::move(d);
                                       else logfile_line("r2vk probe: RequestDevice: %s", text(message).c_str());
                                   });
    if (instance.WaitAny(future, 5'000'000'000) != wgpu::WaitStatus::Success || !device) return fail("RequestDevice");
    wgpu::Queue queue = device.GetQueue();

    readback(instance, device, queue);
    brokenWgsl(device);
    compute(instance, device, queue);
    Quad quad;
    if (!quad.make(device, queue)) return fail("quad objects");
    wgpu::Texture offscreen;
    quadPixel(instance, device, queue, quad, offscreen);

    wgpu::SurfaceCapabilities caps;
    if (surface.GetCapabilities(adapter, &caps) != wgpu::Status::Success || caps.formatCount == 0) {
        return fail("GetCapabilities");
    }
    logfile_line("r2vk probe: surface formats %zu (first %d), present modes %zu", caps.formatCount, int(caps.formats[0]),
                 caps.presentModeCount);
    const wgpu::SurfaceConfiguration config{.device = device,
                                            .format = caps.formats[0],
                                            .usage = wgpu::TextureUsage::RenderAttachment,
                                            .width = 1920,
                                            .height = 1080,
                                            .alphaMode = wgpu::CompositeAlphaMode::Opaque,
                                            .presentMode = wgpu::PresentMode::Fifo};
    surface.Configure(&config);
    wgpu::RenderPipeline screenPipeline = quad.pipeline(device, caps.formats[0]);
    wgpu::BindGroup screenGroup = quad.group(device, offscreen.CreateView());

    const wgpu::BufferDescriptor sinkDescriptor{.usage = wgpu::BufferUsage::CopyDst, .size = 1024};
    wgpu::Buffer sink = device.CreateBuffer(&sinkDescriptor);
    const double start = now_seconds();
    int frames = 0, lost = 0;
    for (int frame = 0; frame < kFrames; frame++) {
        wgpu::SurfaceTexture current;
        surface.GetCurrentTexture(&current);
        if (current.status != wgpu::SurfaceGetCurrentTextureStatus::SuccessOptimal &&
            current.status != wgpu::SurfaceGetCurrentTextureStatus::SuccessSuboptimal) {
            if (++lost % 60 == 1) logfile_line("r2vk probe: GetCurrentTexture status %d", int(current.status));
            continue;
        }
        const double t = frame / 60.0;
        const wgpu::RenderPassColorAttachment color{.view = current.texture.CreateView(),
                                                    .loadOp = wgpu::LoadOp::Clear,
                                                    .storeOp = wgpu::StoreOp::Store,
                                                    .clearValue = {0.5 + 0.5 * std::sin(t), 0.5 + 0.5 * std::sin(t + 2.1),
                                                                   0.5 + 0.5 * std::sin(t + 4.2), 1.0}};
        const wgpu::RenderPassDescriptor pass{.colorAttachmentCount = 1, .colorAttachments = &color};
        wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
        churn(device, queue, encoder, sink);
        wgpu::RenderPassEncoder rp = encoder.BeginRenderPass(&pass);
        quad.draw(rp, screenPipeline, screenGroup);
        std::vector<wgpu::BindGroup> many;  // (frames 60 and 300: 5000 bind groups, the second batch in reset pools)
        if (frame == 60 || frame == 300) {
            const wgpu::TextureView view = quad.source.CreateView();
            for (int i = 0; i < 5000; i++) {
                many.push_back(quad.group(device, view));
                rp.SetBindGroup(0, many.back(), 1, &Quad::kTintOffset);
                rp.DrawIndexed(6);
            }
        }
        rp.End();
        const int errorsBefore = gErrors;
        wgpu::CommandBuffer commands = encoder.Finish();
        queue.Submit(1, &commands);
        if (!many.empty()) {
            logfile_line("r2vk probe: frame %d: %zu bind groups %s", frame, many.size(),
                         gErrors == errorsBefore ? "ok" : "FAILED");
        }
        surface.Present();
        instance.ProcessEvents();
        frames++;
        if (frame % 120 == 0) {
            logfile_line("r2vk probe: frame %d at %.2f s", frame, now_seconds() - start);
            logMemory(frame);
        }
    }
    const double seconds = now_seconds() - start;
    logfile_line("r2vk probe: %d frames in %.2f s (%.2f fps)", frames, seconds, frames / seconds);

    bool drained = false;
    future = queue.OnSubmittedWorkDone(wgpu::CallbackMode::WaitAnyOnly,
                                       [&](wgpu::QueueWorkDoneStatus, wgpu::StringView) { drained = true; });
    instance.WaitAny(future, 5'000'000'000);
    logfile_line("r2vk probe: work done %s", drained ? "yes" : "NO");
    surface.Unconfigure();
    return true;
}
}  // namespace

int main() {
    platform_init("r2vk_probe");
    const int error = logfile_open_launch(kTitle, "r2vk_probe", 10);
    logfile_line("r2vk probe: start (log %s)", error ? std::strerror(error) : "open");
    const bool ok = run();
    logfile_line("r2vk probe: %s", ok ? "ends" : "ends after a failure");
    return ok ? 0 : 1;
}
