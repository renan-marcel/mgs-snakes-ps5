// PS5 port: the r2vk engine's probe (PPSA99204, "Twin Snakes PS5 r2vk Probe"), built with R2_PS5_ENGINE=vulkan.
//
// Through webgpu_cpp.h exactly as Aurora's gpu.cpp starts its device (instance with TimedWaitAny, the display plane
// surface, adapter and device through WaitAny), then:
//   - readback: a 64x64 gradient written with WriteTexture, copied to a second texture, copied to a MapRead buffer,
//     mapped and compared byte by byte ("readback ok" or the first texel that differs);
//   - 600 frames clearing the screen to a colour that cycles; every frame also makes, writes, uses and releases a
//     1 MiB buffer and a 256x256 texture (what is released must be freed: the memory lines must stay level).
// Its log: /data/homebrew/PPSA99204/logs/r2vk_probe_<time>.txt (r2vk's own lines in it too).
// docs/superpowers/plans/2026-12-02-ps5-vulkan-engine-m1.md, Tasks 4 and 5.
#include <webgpu/webgpu_cpp.h>

#include <ps5platform/kernel.h>

#include <cmath>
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
    });
    future = adapter.RequestDevice(&deviceDescriptor, wgpu::CallbackMode::WaitAnyOnly,
                                   [&](wgpu::RequestDeviceStatus status, wgpu::Device d, wgpu::StringView message) {
                                       if (status == wgpu::RequestDeviceStatus::Success) device = std::move(d);
                                       else logfile_line("r2vk probe: RequestDevice: %s", text(message).c_str());
                                   });
    if (instance.WaitAny(future, 5'000'000'000) != wgpu::WaitStatus::Success || !device) return fail("RequestDevice");
    wgpu::Queue queue = device.GetQueue();

    readback(instance, device, queue);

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
        encoder.BeginRenderPass(&pass).End();
        wgpu::CommandBuffer commands = encoder.Finish();
        queue.Submit(1, &commands);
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
