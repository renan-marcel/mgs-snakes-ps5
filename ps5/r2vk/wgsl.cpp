// r2vk: WGSL through Tint (wgsl.h). As Dawn's Vulkan backend (ShaderModuleVk.cpp): Program → lowered IR →
// SPIR-V writer, with its defaults (robustness on, SPIR-V 1.3) and no binding remapping.
#include "wgsl.h"

#include <mutex>

#include "src/tint/lang/spirv/writer/writer.h"
#include "src/tint/lang/wgsl/reader/reader.h"

namespace r2vk {

struct WgslModule {
    std::unique_ptr<tint::Source::File> file;  // (the program points into it)
    tint::Program program;
    std::string error;
    std::mutex mutex;  // (pipelines on several threads lower the same program; Dawn guards it the same way)
};

std::shared_ptr<WgslModule> parseWgsl(std::string_view source, std::string_view label) {
    auto m = std::make_shared<WgslModule>();
    m->file = std::make_unique<tint::Source::File>(std::string(label.empty() ? "shader" : label), source);
    tint::wgsl::reader::Options options;
    options.allowed_features = tint::wgsl::AllowedFeatures::Everything();
    m->program = tint::wgsl::reader::Parse(m->file.get(), options);
    if (!m->program.IsValid()) m->error = m->program.Diagnostics().Str();
    return m;
}

const std::string& wgslError(const WgslModule& module) { return module.error; }

Spirv compileWgsl(const WgslModule& module, const std::string& entryPoint, bool pointSize) {
    Spirv out;
    if (!module.error.empty()) {
        out.error = module.error;
        return out;
    }
    auto ir = [&] {
        std::lock_guard<std::mutex> lock(const_cast<WgslModule&>(module).mutex);
        return tint::wgsl::reader::ProgramToLoweredIR(module.program);
    }();
    if (ir != tint::Success) {
        out.error = "Tint IR: " + ir.Failure().reason;
        return out;
    }
    tint::spirv::writer::Options options;
    options.entry_point_name = entryPoint;
    options.extensions.use_uniform_buffers = true;  // (as Dawn without its DecomposeUniformBuffers toggle)
    options.emit_vertex_point_size = pointSize;
    auto result = tint::spirv::writer::Generate(ir.Get(), options);
    if (result != tint::Success) {
        out.error = "Tint SPIR-V: " + result.Failure().reason;
        return out;
    }
    out.words = std::move(result.Get().spirv);
    return out;
}

}  // namespace r2vk
