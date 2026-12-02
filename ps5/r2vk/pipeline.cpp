// r2vk: shader modules (WGSL parsed once), render and compute pipelines (SPIR-V per entry point through Tint), and
// the Vulkan pipeline cache kept in $R2_USER_DIR/r2vk-pipelines.bin.
//
// Render pipelines: dynamic rendering (VkPipelineRenderingCreateInfo); viewport, scissor, blend constant and stencil
// reference are dynamic. Equal descriptors (keys.h) share one pipeline.
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "core.h"
#include "keys.h"
#include "objects.h"

using namespace r2vk;

namespace {

VkFormat vertexFormat(WGPUVertexFormat f) {
    switch (f) {
    case WGPUVertexFormat_Uint8: return VK_FORMAT_R8_UINT;
    case WGPUVertexFormat_Uint8x2: return VK_FORMAT_R8G8_UINT;
    case WGPUVertexFormat_Uint8x4: return VK_FORMAT_R8G8B8A8_UINT;
    case WGPUVertexFormat_Sint8: return VK_FORMAT_R8_SINT;
    case WGPUVertexFormat_Sint8x2: return VK_FORMAT_R8G8_SINT;
    case WGPUVertexFormat_Sint8x4: return VK_FORMAT_R8G8B8A8_SINT;
    case WGPUVertexFormat_Unorm8: return VK_FORMAT_R8_UNORM;
    case WGPUVertexFormat_Unorm8x2: return VK_FORMAT_R8G8_UNORM;
    case WGPUVertexFormat_Unorm8x4: return VK_FORMAT_R8G8B8A8_UNORM;
    case WGPUVertexFormat_Snorm8: return VK_FORMAT_R8_SNORM;
    case WGPUVertexFormat_Snorm8x2: return VK_FORMAT_R8G8_SNORM;
    case WGPUVertexFormat_Snorm8x4: return VK_FORMAT_R8G8B8A8_SNORM;
    case WGPUVertexFormat_Uint16: return VK_FORMAT_R16_UINT;
    case WGPUVertexFormat_Uint16x2: return VK_FORMAT_R16G16_UINT;
    case WGPUVertexFormat_Uint16x4: return VK_FORMAT_R16G16B16A16_UINT;
    case WGPUVertexFormat_Sint16: return VK_FORMAT_R16_SINT;
    case WGPUVertexFormat_Sint16x2: return VK_FORMAT_R16G16_SINT;
    case WGPUVertexFormat_Sint16x4: return VK_FORMAT_R16G16B16A16_SINT;
    case WGPUVertexFormat_Unorm16: return VK_FORMAT_R16_UNORM;
    case WGPUVertexFormat_Unorm16x2: return VK_FORMAT_R16G16_UNORM;
    case WGPUVertexFormat_Unorm16x4: return VK_FORMAT_R16G16B16A16_UNORM;
    case WGPUVertexFormat_Snorm16: return VK_FORMAT_R16_SNORM;
    case WGPUVertexFormat_Snorm16x2: return VK_FORMAT_R16G16_SNORM;
    case WGPUVertexFormat_Snorm16x4: return VK_FORMAT_R16G16B16A16_SNORM;
    case WGPUVertexFormat_Float16: return VK_FORMAT_R16_SFLOAT;
    case WGPUVertexFormat_Float16x2: return VK_FORMAT_R16G16_SFLOAT;
    case WGPUVertexFormat_Float16x4: return VK_FORMAT_R16G16B16A16_SFLOAT;
    case WGPUVertexFormat_Float32: return VK_FORMAT_R32_SFLOAT;
    case WGPUVertexFormat_Float32x2: return VK_FORMAT_R32G32_SFLOAT;
    case WGPUVertexFormat_Float32x3: return VK_FORMAT_R32G32B32_SFLOAT;
    case WGPUVertexFormat_Float32x4: return VK_FORMAT_R32G32B32A32_SFLOAT;
    case WGPUVertexFormat_Uint32: return VK_FORMAT_R32_UINT;
    case WGPUVertexFormat_Uint32x2: return VK_FORMAT_R32G32_UINT;
    case WGPUVertexFormat_Uint32x3: return VK_FORMAT_R32G32B32_UINT;
    case WGPUVertexFormat_Uint32x4: return VK_FORMAT_R32G32B32A32_UINT;
    case WGPUVertexFormat_Sint32: return VK_FORMAT_R32_SINT;
    case WGPUVertexFormat_Sint32x2: return VK_FORMAT_R32G32_SINT;
    case WGPUVertexFormat_Sint32x3: return VK_FORMAT_R32G32B32_SINT;
    case WGPUVertexFormat_Sint32x4: return VK_FORMAT_R32G32B32A32_SINT;
    case WGPUVertexFormat_Unorm10_10_10_2: return VK_FORMAT_A2B10G10R10_UNORM_PACK32;
    case WGPUVertexFormat_Unorm8x4BGRA: return VK_FORMAT_B8G8R8A8_UNORM;
    case WGPUVertexFormat_Snorm10_10_10_2: return VK_FORMAT_A2B10G10R10_SNORM_PACK32;
    default: return VK_FORMAT_UNDEFINED;
    }
}

VkBlendFactor blendFactor(WGPUBlendFactor f) {
    switch (f) {
    case WGPUBlendFactor_Zero: return VK_BLEND_FACTOR_ZERO;
    case WGPUBlendFactor_One: return VK_BLEND_FACTOR_ONE;
    case WGPUBlendFactor_Src: return VK_BLEND_FACTOR_SRC_COLOR;
    case WGPUBlendFactor_OneMinusSrc: return VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR;
    case WGPUBlendFactor_SrcAlpha: return VK_BLEND_FACTOR_SRC_ALPHA;
    case WGPUBlendFactor_OneMinusSrcAlpha: return VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    case WGPUBlendFactor_Dst: return VK_BLEND_FACTOR_DST_COLOR;
    case WGPUBlendFactor_OneMinusDst: return VK_BLEND_FACTOR_ONE_MINUS_DST_COLOR;
    case WGPUBlendFactor_DstAlpha: return VK_BLEND_FACTOR_DST_ALPHA;
    case WGPUBlendFactor_OneMinusDstAlpha: return VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA;
    case WGPUBlendFactor_SrcAlphaSaturated: return VK_BLEND_FACTOR_SRC_ALPHA_SATURATE;
    case WGPUBlendFactor_Constant: return VK_BLEND_FACTOR_CONSTANT_COLOR;
    case WGPUBlendFactor_OneMinusConstant: return VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_COLOR;
    case WGPUBlendFactor_Src1: return VK_BLEND_FACTOR_SRC1_COLOR;
    case WGPUBlendFactor_OneMinusSrc1: return VK_BLEND_FACTOR_ONE_MINUS_SRC1_COLOR;
    case WGPUBlendFactor_Src1Alpha: return VK_BLEND_FACTOR_SRC1_ALPHA;
    case WGPUBlendFactor_OneMinusSrc1Alpha: return VK_BLEND_FACTOR_ONE_MINUS_SRC1_ALPHA;
    default: return VK_BLEND_FACTOR_ONE;
    }
}

VkBlendOp blendOp(WGPUBlendOperation o) {
    switch (o) {
    case WGPUBlendOperation_Subtract: return VK_BLEND_OP_SUBTRACT;
    case WGPUBlendOperation_ReverseSubtract: return VK_BLEND_OP_REVERSE_SUBTRACT;
    case WGPUBlendOperation_Min: return VK_BLEND_OP_MIN;
    case WGPUBlendOperation_Max: return VK_BLEND_OP_MAX;
    default: return VK_BLEND_OP_ADD;
    }
}

VkCompareOp compareOp(WGPUCompareFunction c) {
    switch (c) {
    case WGPUCompareFunction_Never: return VK_COMPARE_OP_NEVER;
    case WGPUCompareFunction_Less: return VK_COMPARE_OP_LESS;
    case WGPUCompareFunction_Equal: return VK_COMPARE_OP_EQUAL;
    case WGPUCompareFunction_LessEqual: return VK_COMPARE_OP_LESS_OR_EQUAL;
    case WGPUCompareFunction_Greater: return VK_COMPARE_OP_GREATER;
    case WGPUCompareFunction_NotEqual: return VK_COMPARE_OP_NOT_EQUAL;
    case WGPUCompareFunction_GreaterEqual: return VK_COMPARE_OP_GREATER_OR_EQUAL;
    default: return VK_COMPARE_OP_ALWAYS;
    }
}

VkStencilOp stencilOp(WGPUStencilOperation o) {
    switch (o) {
    case WGPUStencilOperation_Zero: return VK_STENCIL_OP_ZERO;
    case WGPUStencilOperation_Replace: return VK_STENCIL_OP_REPLACE;
    case WGPUStencilOperation_Invert: return VK_STENCIL_OP_INVERT;
    case WGPUStencilOperation_IncrementClamp: return VK_STENCIL_OP_INCREMENT_AND_CLAMP;
    case WGPUStencilOperation_DecrementClamp: return VK_STENCIL_OP_DECREMENT_AND_CLAMP;
    case WGPUStencilOperation_IncrementWrap: return VK_STENCIL_OP_INCREMENT_AND_WRAP;
    case WGPUStencilOperation_DecrementWrap: return VK_STENCIL_OP_DECREMENT_AND_WRAP;
    default: return VK_STENCIL_OP_KEEP;
    }
}

VkStencilOpState stencilFace(const WGPUStencilFaceState& f, uint32_t readMask, uint32_t writeMask) {
    VkStencilOpState s{};
    s.failOp = stencilOp(f.failOp);
    s.passOp = stencilOp(f.passOp);
    s.depthFailOp = stencilOp(f.depthFailOp);
    s.compareOp = f.compare == WGPUCompareFunction_Undefined ? VK_COMPARE_OP_ALWAYS : compareOp(f.compare);
    s.compareMask = readMask;
    s.writeMask = writeMask;
    return s;
}

bool stencilUsed(const WGPUStencilFaceState& f) {
    auto keep = [](WGPUStencilOperation o) { return o == WGPUStencilOperation_Undefined || o == WGPUStencilOperation_Keep; };
    const bool always = f.compare == WGPUCompareFunction_Undefined || f.compare == WGPUCompareFunction_Always;
    return !always || !keep(f.failOp) || !keep(f.passOp) || !keep(f.depthFailOp);
}

std::string entryName(WGPUStringView v) {
    std::string s = str(v);
    return s;
}

// A Vulkan shader module for one entry point; VK_NULL_HANDLE (and the error reported, with the label) if not
VkShaderModule stageModule(WGPUDeviceImpl* device, WGPUShaderModuleImpl* module, WGPUStringView entryPoint,
                           const char* stage, bool pointSize = false) {
    if (!module || !module->wgsl) {
        error(device, WGPUErrorType_Validation, "%s stage: no WGSL module", stage);
        return VK_NULL_HANDLE;
    }
    const std::string entry = entryName(entryPoint);
    const Spirv spirv = compileWgsl(*module->wgsl, entry, pointSize);
    if (!spirv.error.empty()) {
        error(device, WGPUErrorType_Validation, "WGSL %s (%s, %s): %s", module->label.c_str(), stage, entry.c_str(),
              spirv.error.c_str());
        return VK_NULL_HANDLE;
    }
    VkShaderModuleCreateInfo info{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    info.codeSize = spirv.words.size() * sizeof(uint32_t);
    info.pCode = spirv.words.data();
    VkShaderModule m = VK_NULL_HANDLE;
    if (const VkResult r = vk::CreateShaderModule(device->device, &info, nullptr, &m); r != VK_SUCCESS) {
        error(device, WGPUErrorType_Internal, "vkCreateShaderModule %d (%s)", int(r), module->label.c_str());
        return VK_NULL_HANDLE;
    }
    return m;
}

std::string cachePath() {
    const char* dir = std::getenv("R2_USER_DIR");
    std::string p = dir && *dir ? dir : ".";
    if (p.back() != '/') p += '/';
    return p + "r2vk-pipelines.bin";
}

}  // namespace

namespace r2vk {

void loadPipelineCache(WGPUDeviceImpl* device) {
    std::vector<char> data;
    if (FILE* f = std::fopen(cachePath().c_str(), "rb")) {
        char buffer[65536];
        size_t n;
        while ((n = std::fread(buffer, 1, sizeof buffer, f)) > 0) data.insert(data.end(), buffer, buffer + n);
        std::fclose(f);
    }
    VkPipelineCacheCreateInfo info{VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO};
    info.initialDataSize = data.size();
    info.pInitialData = data.empty() ? nullptr : data.data();
    if (vk::CreatePipelineCache(device->device, &info, nullptr, &device->pipelineCache) != VK_SUCCESS) {
        info.initialDataSize = 0;  // (a stale or foreign file: start empty)
        info.pInitialData = nullptr;
        vk::CreatePipelineCache(device->device, &info, nullptr, &device->pipelineCache);
        data.clear();
    }
    device->pipelineCacheSaved = data.size();
    log("pipeline cache: %zu bytes from %s", data.size(), cachePath().c_str());
}

void savePipelineCache(WGPUDeviceImpl* device, bool force) {
    if (!device->pipelineCache) return;
    size_t size = 0;
    vk::GetPipelineCacheData(device->device, device->pipelineCache, &size, nullptr);
    if (size <= device->pipelineCacheSaved && !force) return;
    std::vector<char> data(size);
    if (vk::GetPipelineCacheData(device->device, device->pipelineCache, &size, data.data()) != VK_SUCCESS) return;
    const std::string path = cachePath(), temporary = path + ".new";
    if (FILE* f = std::fopen(temporary.c_str(), "wb")) {
        const bool ok = std::fwrite(data.data(), 1, size, f) == size;
        std::fclose(f);
        if (ok && std::rename(temporary.c_str(), path.c_str()) == 0) device->pipelineCacheSaved = size;
    }
}

}  // namespace r2vk

// --- shader modules --------------------------------------------------------------------------------------------

WGPUShaderModule wgpuDeviceCreateShaderModule(WGPUDevice device, const WGPUShaderModuleDescriptor* descriptor) {
    auto* m = new WGPUShaderModuleImpl;
    m->device = device;
    m->label = str(descriptor->label);
    if (m->label.empty()) m->label = "(no label)";
    for (const WGPUChainedStruct* c = descriptor->nextInChain; c; c = c->next) {
        if (c->sType == WGPUSType_ShaderSourceWGSL) {
            const auto* wgsl = reinterpret_cast<const WGPUShaderSourceWGSL*>(c);
            const std::string source = str(wgsl->code);
            m->wgsl = parseWgsl(source, m->label);
            if (!wgslError(*m->wgsl).empty()) {
                error(device, WGPUErrorType_Validation, "WGSL %s: %s", m->label.c_str(), wgslError(*m->wgsl).c_str());
            }
        }
    }
    if (!m->wgsl) error(device, WGPUErrorType_Validation, "CreateShaderModule %s: only WGSL is offered", m->label.c_str());
    return m;
}

// --- render pipelines ------------------------------------------------------------------------------------------

WGPURenderPipelineImpl::~WGPURenderPipelineImpl() {
    if (!pipeline) return;
    WGPUDeviceImpl* d = device;
    VkPipeline p = pipeline;
    deferDestroy(d, [d, p] { vk::DestroyPipeline(d->device, p, nullptr); });
}

WGPUComputePipelineImpl::~WGPUComputePipelineImpl() {
    if (!pipeline) return;
    WGPUDeviceImpl* d = device;
    VkPipeline p = pipeline;
    deferDestroy(d, [d, p] { vk::DestroyPipeline(d->device, p, nullptr); });
}

// Pipelines and shader modules are made outside the big lock: Aurora builds pipelines on several worker threads while
// its render thread records and submits (Tint and the Vulkan pipeline compile are the slow part; vkCreate*Pipelines
// and the pipeline cache are thread safe; a module's Tint program is guarded by its own mutex, wgsl.cpp). Only the
// table of equal descriptors is under the lock.
WGPURenderPipeline wgpuDeviceCreateRenderPipeline(WGPUDevice device, const WGPURenderPipelineDescriptor* descriptor) {
    const uint64_t key = hashKey(*descriptor);
    {
        Lock lock(bigLock());
        if (auto it = device->renderPipelines.find(key); it != device->renderPipelines.end()) {
            WGPURenderPipelineImpl* p = it->second.get();
            addRef(p);
            return p;
        }
    }
    auto* p = new WGPURenderPipelineImpl;
    p->device = device;
    // (the key holds the modules by address: the pipeline keeps them, so no other module gets their address)
    p->modules.emplace_back(descriptor->vertex.module);
    if (descriptor->fragment) p->modules.emplace_back(descriptor->fragment->module);
    const std::string label = str(descriptor->label);
    if (!descriptor->layout) {
        error(device, WGPUErrorType_Validation, "CreateRenderPipeline %s: an explicit layout is needed (no auto)",
              label.c_str());
        return p;
    }
    p->layout = Ref<WGPUPipelineLayoutImpl>(descriptor->layout);

    VkShaderModule vertex = stageModule(device, descriptor->vertex.module, descriptor->vertex.entryPoint, "vertex",
                                        descriptor->primitive.topology == WGPUPrimitiveTopology_PointList);
    VkShaderModule fragment = VK_NULL_HANDLE;
    const WGPUFragmentState* fs = descriptor->fragment;
    if (fs) fragment = stageModule(device, fs->module, fs->entryPoint, "fragment");
    if (!vertex || (fs && !fragment)) {
        if (vertex) vk::DestroyShaderModule(device->device, vertex, nullptr);
        if (fragment) vk::DestroyShaderModule(device->device, fragment, nullptr);
        return p;
    }
    const std::string vsName = str(descriptor->vertex.entryPoint);
    const std::string fsName = fs ? str(fs->entryPoint) : "";
    VkPipelineShaderStageCreateInfo stagesInfo[2]{};
    stagesInfo[0] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
    stagesInfo[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stagesInfo[0].module = vertex;
    stagesInfo[0].pName = vsName.c_str();
    stagesInfo[1] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
    stagesInfo[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stagesInfo[1].module = fragment;
    stagesInfo[1].pName = fsName.c_str();

    std::vector<VkVertexInputBindingDescription> bindings;
    std::vector<VkVertexInputAttributeDescription> attributes;
    for (uint32_t i = 0; i < descriptor->vertex.bufferCount; i++) {
        const WGPUVertexBufferLayout& b = descriptor->vertex.buffers[i];
        if (b.stepMode == WGPUVertexStepMode_Undefined && b.attributeCount == 0) continue;  // (an unused slot)
        bindings.push_back({i, uint32_t(b.arrayStride),
                            b.stepMode == WGPUVertexStepMode_Instance ? VK_VERTEX_INPUT_RATE_INSTANCE
                                                                      : VK_VERTEX_INPUT_RATE_VERTEX});
        for (size_t a = 0; a < b.attributeCount; a++) {
            const WGPUVertexAttribute& at = b.attributes[a];
            attributes.push_back({at.shaderLocation, i, vertexFormat(at.format), uint32_t(at.offset)});
        }
    }
    VkPipelineVertexInputStateCreateInfo vertexInput{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    vertexInput.vertexBindingDescriptionCount = uint32_t(bindings.size());
    vertexInput.pVertexBindingDescriptions = bindings.data();
    vertexInput.vertexAttributeDescriptionCount = uint32_t(attributes.size());
    vertexInput.pVertexAttributeDescriptions = attributes.data();

    VkPipelineInputAssemblyStateCreateInfo assembly{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    switch (descriptor->primitive.topology) {
    case WGPUPrimitiveTopology_PointList: assembly.topology = VK_PRIMITIVE_TOPOLOGY_POINT_LIST; break;
    case WGPUPrimitiveTopology_LineList: assembly.topology = VK_PRIMITIVE_TOPOLOGY_LINE_LIST; break;
    case WGPUPrimitiveTopology_LineStrip: assembly.topology = VK_PRIMITIVE_TOPOLOGY_LINE_STRIP; break;
    case WGPUPrimitiveTopology_TriangleStrip: assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP; break;
    default: assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST; break;
    }
    assembly.primitiveRestartEnable = assembly.topology == VK_PRIMITIVE_TOPOLOGY_LINE_STRIP ||
                                      assembly.topology == VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP;

    VkPipelineViewportStateCreateInfo viewport{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    viewport.viewportCount = 1;
    viewport.scissorCount = 1;

    const WGPUDepthStencilState* ds = descriptor->depthStencil;
    VkPipelineRasterizationStateCreateInfo raster{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    raster.polygonMode = VK_POLYGON_MODE_FILL;
    raster.cullMode = descriptor->primitive.cullMode == WGPUCullMode_Front  ? VK_CULL_MODE_FRONT_BIT
                      : descriptor->primitive.cullMode == WGPUCullMode_Back ? VK_CULL_MODE_BACK_BIT
                                                                            : VK_CULL_MODE_NONE;
    raster.frontFace = descriptor->primitive.frontFace == WGPUFrontFace_CW ? VK_FRONT_FACE_CLOCKWISE
                                                                           : VK_FRONT_FACE_COUNTER_CLOCKWISE;
    raster.depthClampEnable =
        descriptor->primitive.unclippedDepth && device->adapter->instance->features.depthClamp ? VK_TRUE : VK_FALSE;
    raster.lineWidth = 1.0f;
    if (ds && (ds->depthBias != 0 || ds->depthBiasSlopeScale != 0.0f)) {
        raster.depthBiasEnable = VK_TRUE;
        raster.depthBiasConstantFactor = float(ds->depthBias);
        raster.depthBiasSlopeFactor = ds->depthBiasSlopeScale;
        raster.depthBiasClamp = ds->depthBiasClamp;
    }

    VkPipelineMultisampleStateCreateInfo multisample{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    multisample.rasterizationSamples = VkSampleCountFlagBits(std::max(1u, descriptor->multisample.count));
    const VkSampleMask mask = descriptor->multisample.mask;
    multisample.pSampleMask = &mask;
    multisample.alphaToCoverageEnable = descriptor->multisample.alphaToCoverageEnabled;

    VkPipelineDepthStencilStateCreateInfo depth{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    VkFormat depthFormat = VK_FORMAT_UNDEFINED, stencilFormat = VK_FORMAT_UNDEFINED;
    if (ds) {
        const FormatInfo& f = formatInfo(ds->format);
        if (f.depth) depthFormat = f.vk;
        if (f.stencil) stencilFormat = f.vk;
        const VkCompareOp cmp = ds->depthCompare == WGPUCompareFunction_Undefined ? VK_COMPARE_OP_ALWAYS
                                                                                 : compareOp(ds->depthCompare);
        const bool write = ds->depthWriteEnabled == WGPUOptionalBool_True;
        depth.depthTestEnable = cmp != VK_COMPARE_OP_ALWAYS || write;
        depth.depthWriteEnable = write;
        depth.depthCompareOp = cmp;
        depth.stencilTestEnable = f.stencil && (stencilUsed(ds->stencilFront) || stencilUsed(ds->stencilBack));
        depth.front = stencilFace(ds->stencilFront, ds->stencilReadMask, ds->stencilWriteMask);
        depth.back = stencilFace(ds->stencilBack, ds->stencilReadMask, ds->stencilWriteMask);
        depth.maxDepthBounds = 1.0f;
    }

    std::vector<VkPipelineColorBlendAttachmentState> blends;
    std::vector<VkFormat> colorFormats;
    for (size_t i = 0; fs && i < fs->targetCount; i++) {
        const WGPUColorTargetState& t = fs->targets[i];
        colorFormats.push_back(formatInfo(t.format).vk);
        VkPipelineColorBlendAttachmentState b{};
        b.colorWriteMask = VkColorComponentFlags(t.writeMask & 0xF);
        if (t.blend) {
            b.blendEnable = VK_TRUE;
            b.srcColorBlendFactor = blendFactor(t.blend->color.srcFactor);
            b.dstColorBlendFactor = blendFactor(t.blend->color.dstFactor);
            b.colorBlendOp = blendOp(t.blend->color.operation);
            b.srcAlphaBlendFactor = blendFactor(t.blend->alpha.srcFactor);
            b.dstAlphaBlendFactor = blendFactor(t.blend->alpha.dstFactor);
            b.alphaBlendOp = blendOp(t.blend->alpha.operation);
            if (t.blend->color.dstFactor == WGPUBlendFactor_Undefined) b.dstColorBlendFactor = VK_BLEND_FACTOR_ZERO;
            if (t.blend->alpha.dstFactor == WGPUBlendFactor_Undefined) b.dstAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
        }
        blends.push_back(b);
    }
    VkPipelineColorBlendStateCreateInfo blend{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    blend.attachmentCount = uint32_t(blends.size());
    blend.pAttachments = blends.data();

    const VkDynamicState dynamics[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR,
                                       VK_DYNAMIC_STATE_BLEND_CONSTANTS, VK_DYNAMIC_STATE_STENCIL_REFERENCE};
    VkPipelineDynamicStateCreateInfo dynamic{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    dynamic.dynamicStateCount = 4;
    dynamic.pDynamicStates = dynamics;

    VkPipelineRenderingCreateInfo rendering{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
    rendering.colorAttachmentCount = uint32_t(colorFormats.size());
    rendering.pColorAttachmentFormats = colorFormats.data();
    rendering.depthAttachmentFormat = depthFormat;
    rendering.stencilAttachmentFormat = stencilFormat;

    VkGraphicsPipelineCreateInfo info{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    info.pNext = &rendering;
    info.stageCount = fs ? 2 : 1;
    info.pStages = stagesInfo;
    info.pVertexInputState = &vertexInput;
    info.pInputAssemblyState = &assembly;
    info.pViewportState = &viewport;
    info.pRasterizationState = &raster;
    info.pMultisampleState = &multisample;
    info.pDepthStencilState = &depth;
    info.pColorBlendState = &blend;
    info.pDynamicState = &dynamic;
    info.layout = p->layout->layout;
    const VkResult r = vk::CreateGraphicsPipelines(device->device, device->pipelineCache, 1, &info, nullptr, &p->pipeline);
    vk::DestroyShaderModule(device->device, vertex, nullptr);
    if (fragment) vk::DestroyShaderModule(device->device, fragment, nullptr);
    if (r != VK_SUCCESS) {
        p->pipeline = VK_NULL_HANDLE;
        error(device, WGPUErrorType_Validation, "vkCreateGraphicsPipelines %d (%s)", int(r), label.c_str());
        return p;
    }
    Lock lock(bigLock());
    if (auto it = device->renderPipelines.find(key); it != device->renderPipelines.end()) {
        WGPURenderPipelineImpl* first = it->second.get();  // (another thread made the same one meanwhile)
        addRef(first);
        release(p);
        return first;
    }
    device->renderPipelines.emplace(key, Ref<WGPURenderPipelineImpl>(p));
    return p;
}

WGPUComputePipeline wgpuDeviceCreateComputePipeline(WGPUDevice device, const WGPUComputePipelineDescriptor* descriptor) {
    auto* p = new WGPUComputePipelineImpl;
    p->device = device;
    const std::string label = str(descriptor->label);
    if (!descriptor->layout) {
        error(device, WGPUErrorType_Validation, "CreateComputePipeline %s: an explicit layout is needed (no auto)",
              label.c_str());
        return p;
    }
    p->layout = Ref<WGPUPipelineLayoutImpl>(descriptor->layout);
    VkShaderModule module = stageModule(device, descriptor->compute.module, descriptor->compute.entryPoint, "compute");
    if (!module) return p;
    const std::string name = str(descriptor->compute.entryPoint);
    VkComputePipelineCreateInfo info{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
    info.stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
    info.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    info.stage.module = module;
    info.stage.pName = name.c_str();
    info.layout = p->layout->layout;
    const VkResult r = vk::CreateComputePipelines(device->device, device->pipelineCache, 1, &info, nullptr, &p->pipeline);
    vk::DestroyShaderModule(device->device, module, nullptr);
    if (r != VK_SUCCESS) {
        p->pipeline = VK_NULL_HANDLE;
        error(device, WGPUErrorType_Validation, "vkCreateComputePipelines %d (%s)", int(r), label.c_str());
    }
    return p;
}
