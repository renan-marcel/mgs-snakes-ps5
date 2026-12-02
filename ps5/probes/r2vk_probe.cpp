// PS5 port: the r2vk engine's probe (PPSA99204, "Twin Snakes PS5 r2vk Probe"), built with R2_PS5_ENGINE=vulkan.
//
// Through webgpu_cpp.h exactly as Aurora's gpu.cpp starts its device (instance with TimedWaitAny, the display plane
// surface, adapter and device through WaitAny), then: clears the screen to a colour that cycles, 600 frames, and
// logs the frame rate. Its log: /data/homebrew/PPSA99204/logs/r2vk_probe_<time>.txt (r2vk's own lines in it too).
// docs/superpowers/plans/2026-12-02-ps5-vulkan-engine-m1.md, Task 4.
#include <webgpu/webgpu_cpp.h>

#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>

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
        encoder.BeginRenderPass(&pass).End();
        wgpu::CommandBuffer commands = encoder.Finish();
        queue.Submit(1, &commands);
        surface.Present();
        instance.ProcessEvents();
        frames++;
        if (frame % 120 == 0) logfile_line("r2vk probe: frame %d at %.2f s", frame, now_seconds() - start);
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
