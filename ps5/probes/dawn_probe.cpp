// PS5 port, M2: Dawn on the console, three stages, one klog line each (prefix "dawn_probe:").
//
//   adapter ok / device ok      Dawn's Vulkan backend finds RADV and makes a device
//   offscreen ok                a 256x256 RGBA8 target cleared red with a green triangle, read back
//   present ok                  120 frames to the display plane (PS5 surface source)
//
// A stage runs only when the one before it passed. A failure prints
// "dawn_probe: FAIL <stage> <message>" and the title closes through the shell (platform.c).
#include <webgpu/webgpu_cpp.h>

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

extern "C" {
#include "platform.h"
}

namespace {

constexpr uint32_t kSize = 256;
constexpr uint32_t kPresentFrames = 120;
// The mode asked of the display; another one is taken (and logged by Dawn) when the TV has none such.
constexpr uint32_t kWidth = 1920, kHeight = 1080, kRefreshMilliHz = 59940;

std::string Str(wgpu::StringView v) {
    return v.data ? std::string(v.data, v.length == wgpu::kStrlen ? std::strlen(v.data) : v.length)
                  : std::string();
}

int Fail(const char* stage, const std::string& message) {
    say("dawn_probe: FAIL %s %s", stage, message.c_str());
    return 1;
}

template <typename Done>
void Pump(const wgpu::Instance& instance, Done done) {
    for (int i = 0; i < 100000 && !done(); i++) {
        instance.ProcessEvents();
    }
}

const char* kShader = R"(
@vertex fn vs(@builtin(vertex_index) i : u32) -> @builtin(position) vec4f {
    var p = array<vec2f, 3>(vec2f(0.0, 0.5), vec2f(-0.5, -0.5), vec2f(0.5, -0.5));
    return vec4f(p[i], 0.0, 1.0);
}
@fragment fn fs() -> @location(0) vec4f { return vec4f(0.0, 1.0, 0.0, 1.0); }
)";

wgpu::RenderPipeline MakePipeline(const wgpu::Device& device, wgpu::TextureFormat format) {
    wgpu::ShaderSourceWGSL wgsl;
    wgsl.code = kShader;
    wgpu::ShaderModuleDescriptor moduleDesc;
    moduleDesc.nextInChain = &wgsl;
    wgpu::ShaderModule module = device.CreateShaderModule(&moduleDesc);
    wgpu::ColorTargetState target;
    target.format = format;
    wgpu::FragmentState fragment;
    fragment.module = module;
    fragment.entryPoint = "fs";
    fragment.targetCount = 1;
    fragment.targets = &target;
    wgpu::RenderPipelineDescriptor desc;
    desc.vertex.module = module;
    desc.vertex.entryPoint = "vs";
    desc.fragment = &fragment;
    return device.CreateRenderPipeline(&desc);
}

void Draw(const wgpu::Device& device, const wgpu::RenderPipeline& pipeline,
          const wgpu::TextureView& view, wgpu::Color clear, const wgpu::Texture* copyFrom,
          const wgpu::Buffer* copyTo) {
    wgpu::RenderPassColorAttachment color;
    color.view = view;
    color.loadOp = wgpu::LoadOp::Clear;
    color.storeOp = wgpu::StoreOp::Store;
    color.clearValue = clear;
    wgpu::RenderPassDescriptor pass;
    pass.colorAttachmentCount = 1;
    pass.colorAttachments = &color;
    wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
    wgpu::RenderPassEncoder rp = encoder.BeginRenderPass(&pass);
    rp.SetPipeline(pipeline);
    rp.Draw(3);
    rp.End();
    if (copyFrom && copyTo) {
        wgpu::TexelCopyTextureInfo src;
        src.texture = *copyFrom;
        wgpu::TexelCopyBufferInfo dst;
        dst.buffer = *copyTo;
        dst.layout.bytesPerRow = kSize * 4;
        dst.layout.rowsPerImage = kSize;
        wgpu::Extent3D extent{kSize, kSize, 1};
        encoder.CopyTextureToBuffer(&src, &dst, &extent);
    }
    wgpu::CommandBuffer commands = encoder.Finish();
    device.GetQueue().Submit(1, &commands);
}

}  // namespace

int main() {
    platform_init("dawn_probe");
    say("dawn_probe: start");

    // ---- adapter + device
    wgpu::InstanceDescriptor instanceDesc;
    wgpu::Instance instance = wgpu::CreateInstance(&instanceDesc);
    if (!instance) {
        return Fail("adapter", "wgpuCreateInstance returned null");
    }
    wgpu::RequestAdapterOptions options;
    options.backendType = wgpu::BackendType::Vulkan;
    wgpu::Adapter adapter;
    std::string adapterError;
    bool adapterDone = false;
    instance.RequestAdapter(
        &options, wgpu::CallbackMode::AllowProcessEvents,
        [&](wgpu::RequestAdapterStatus status, wgpu::Adapter a, wgpu::StringView message) {
            if (status == wgpu::RequestAdapterStatus::Success) {
                adapter = std::move(a);
            } else {
                adapterError = Str(message);
            }
            adapterDone = true;
        });
    Pump(instance, [&] { return adapterDone; });
    if (!adapter) {
        return Fail("adapter", adapterDone ? adapterError : "no answer");
    }
    wgpu::AdapterInfo info;
    adapter.GetInfo(&info);
    say("dawn_probe: adapter ok vendor=0x%04x device=0x%04x backend=%d %s / %s", info.vendorID,
        info.deviceID, int(info.backendType), Str(info.device).c_str(),
        Str(info.description).c_str());

    wgpu::DeviceDescriptor deviceDesc;
    deviceDesc.SetUncapturedErrorCallback(
        [](const wgpu::Device&, wgpu::ErrorType type, wgpu::StringView message) {
            say("dawn_probe: device error %d: %s", int(type), Str(message).c_str());
        });
    deviceDesc.SetDeviceLostCallback(
        wgpu::CallbackMode::AllowProcessEvents,
        [](const wgpu::Device&, wgpu::DeviceLostReason reason, wgpu::StringView message) {
            say("dawn_probe: device lost %d: %s", int(reason), Str(message).c_str());
        });
    wgpu::Device device;
    std::string deviceError;
    bool deviceDone = false;
    adapter.RequestDevice(
        &deviceDesc, wgpu::CallbackMode::AllowProcessEvents,
        [&](wgpu::RequestDeviceStatus status, wgpu::Device d, wgpu::StringView message) {
            if (status == wgpu::RequestDeviceStatus::Success) {
                device = std::move(d);
            } else {
                deviceError = Str(message);
            }
            deviceDone = true;
        });
    Pump(instance, [&] { return deviceDone; });
    if (!device) {
        return Fail("device", deviceDone ? deviceError : "no answer");
    }
    say("dawn_probe: device ok");

    // ---- offscreen
    wgpu::TextureDescriptor texDesc;
    texDesc.size = {kSize, kSize, 1};
    texDesc.format = wgpu::TextureFormat::RGBA8Unorm;
    texDesc.usage = wgpu::TextureUsage::RenderAttachment | wgpu::TextureUsage::CopySrc;
    wgpu::Texture target = device.CreateTexture(&texDesc);
    wgpu::BufferDescriptor bufDesc;
    bufDesc.size = uint64_t(kSize) * kSize * 4;
    bufDesc.usage = wgpu::BufferUsage::CopyDst | wgpu::BufferUsage::MapRead;
    wgpu::Buffer readback = device.CreateBuffer(&bufDesc);
    wgpu::RenderPipeline offscreen = MakePipeline(device, wgpu::TextureFormat::RGBA8Unorm);
    Draw(device, offscreen, target.CreateView(), {1, 0, 0, 1}, &target, &readback);
    bool mapped = false, mapDone = false;
    std::string mapError;
    readback.MapAsync(wgpu::MapMode::Read, 0, bufDesc.size, wgpu::CallbackMode::AllowProcessEvents,
                      [&](wgpu::MapAsyncStatus status, wgpu::StringView message) {
                          mapped = status == wgpu::MapAsyncStatus::Success;
                          mapError = Str(message);
                          mapDone = true;
                      });
    Pump(instance, [&] { return mapDone; });
    if (!mapped) {
        return Fail("offscreen", mapDone ? "MapAsync: " + mapError : "MapAsync: no answer");
    }
    const auto* px = static_cast<const uint8_t*>(readback.GetConstMappedRange(0, bufDesc.size));
    const uint8_t* center = px + (size_t(kSize / 2) * kSize + kSize / 2) * 4;
    const uint8_t* corner = px;
    char pixels[96];
    std::snprintf(pixels, sizeof pixels, "center=%u,%u,%u,%u corner=%u,%u,%u,%u", center[0],
                  center[1], center[2], center[3], corner[0], corner[1], corner[2], corner[3]);
    const bool centerGreen = center[0] == 0 && center[1] == 255 && center[2] == 0 && center[3] == 255;
    const bool cornerRed = corner[0] == 255 && corner[1] == 0 && corner[2] == 0 && corner[3] == 255;
    readback.Unmap();
    if (!centerGreen || !cornerRed) {
        return Fail("offscreen", std::string("wrong pixels ") + pixels);
    }
    say("dawn_probe: offscreen ok %s", pixels);

    // ---- present
    wgpu::SurfaceSourcePS5DisplayPlane plane;
    plane.width = kWidth;
    plane.height = kHeight;
    plane.refreshMilliHz = kRefreshMilliHz;
    wgpu::SurfaceDescriptor surfaceDesc;
    surfaceDesc.nextInChain = &plane;
    wgpu::Surface surface = instance.CreateSurface(&surfaceDesc);
    if (!surface) {
        return Fail("present", "CreateSurface returned null");
    }
    wgpu::SurfaceCapabilities caps;
    if (surface.GetCapabilities(adapter, &caps) != wgpu::Status::Success || caps.formatCount == 0) {
        return Fail("present", "GetCapabilities failed (the display surface was not made: see Dawn's lines above)");
    }
    wgpu::SurfaceConfiguration config;
    config.device = device;
    config.format = caps.formats[0];
    config.usage = wgpu::TextureUsage::RenderAttachment;
    config.width = kWidth;
    config.height = kHeight;
    config.presentMode = wgpu::PresentMode::Fifo;
    config.alphaMode = wgpu::CompositeAlphaMode::Opaque;
    surface.Configure(&config);
    wgpu::RenderPipeline onscreen = MakePipeline(device, config.format);
    const double start = now_seconds();
    for (uint32_t frame = 0; frame < kPresentFrames; frame++) {
        wgpu::SurfaceTexture current;
        surface.GetCurrentTexture(&current);
        if (current.status != wgpu::SurfaceGetCurrentTextureStatus::SuccessOptimal &&
            current.status != wgpu::SurfaceGetCurrentTextureStatus::SuccessSuboptimal) {
            return Fail("present", "GetCurrentTexture status " + std::to_string(int(current.status)) +
                                       " at frame " + std::to_string(frame));
        }
        const double t = double(frame) / kPresentFrames;
        Draw(device, onscreen, current.texture.CreateView(), {0.1, 0.1, 0.2 + 0.6 * t, 1}, nullptr,
             nullptr);
        if (surface.Present() != wgpu::Status::Success) {
            return Fail("present", "Present failed at frame " + std::to_string(frame));
        }
        instance.ProcessEvents();
    }
    const double seconds = now_seconds() - start;
    say("dawn_probe: present ok %ux%u@%umHz(asked) format=%d frames=%u in %.2f s", kWidth, kHeight,
        kRefreshMilliHz, int(config.format), kPresentFrames, seconds);
    surface.Unconfigure();
    say("dawn_probe: ends");
    return 0;
}
