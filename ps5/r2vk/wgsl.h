// r2vk: WGSL through Tint (from Dawn's tree): parsed once per shader module, compiled to SPIR-V per entry point when
// a pipeline is made.
//
// Bindings stay as written: WGSL @group(g) @binding(b) is Vulkan set g, binding b (the layouts are built the same
// way); `var<immediate>` becomes a push constant block at offset 0 (the pipeline layouts have one range for all
// stages).
#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace r2vk {

struct WgslModule;  // a parsed program (Tint's), or the error that stopped it

std::shared_ptr<WgslModule> parseWgsl(std::string_view source, std::string_view label);
// Empty if the source parsed and validated; else Tint's diagnostics
const std::string& wgslError(const WgslModule& module);

struct Spirv {
    std::vector<uint32_t> words;
    std::string error;  // empty on success
};
// pointSize: a vertex stage drawing a point list (Vulkan reads PointSize then; WebGPU points are 1 pixel)
Spirv compileWgsl(const WgslModule& module, const std::string& entryPoint, bool pointSize = false);

}  // namespace r2vk
