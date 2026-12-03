// r2vk: instance, adapter, device; futures (WaitAny, ProcessEvents).
#include <algorithm>
#include <cstring>

#include "core.h"
#include "objects.h"
#include "vk_mem_alloc.h"

using namespace r2vk;

namespace {

bool hasExtension(const std::vector<VkExtensionProperties>& list, const char* name) {
    return std::any_of(list.begin(), list.end(),
                       [&](const VkExtensionProperties& e) { return std::strcmp(e.extensionName, name) == 0; });
}

// WebGPU limits from Vulkan's (the "best" values Aurora asks for)
void fillLimits(WGPUInstanceImpl* instance, WGPULimits* out) {
    const VkPhysicalDeviceLimits& l = instance->properties.limits;
    WGPUChainedStruct* chain = out->nextInChain;
    *out = WGPULimits{};
    out->nextInChain = chain;
    out->maxTextureDimension1D = l.maxImageDimension1D;
    out->maxTextureDimension2D = l.maxImageDimension2D;
    out->maxTextureDimension3D = l.maxImageDimension3D;
    out->maxTextureArrayLayers = l.maxImageArrayLayers;
    out->maxBindGroups = std::min(l.maxBoundDescriptorSets, 4u);
    out->maxBindGroupsPlusVertexBuffers = 24;
    out->maxBindingsPerBindGroup = 1000;
    out->maxDynamicUniformBuffersPerPipelineLayout = std::min(l.maxDescriptorSetUniformBuffersDynamic, 8u);
    out->maxDynamicStorageBuffersPerPipelineLayout = std::min(l.maxDescriptorSetStorageBuffersDynamic, 4u);
    out->maxSampledTexturesPerShaderStage = std::min(l.maxPerStageDescriptorSampledImages, 16u);
    out->maxSamplersPerShaderStage = std::min(l.maxPerStageDescriptorSamplers, 16u);
    out->maxStorageBuffersPerShaderStage = std::min(l.maxPerStageDescriptorStorageBuffers, 8u);
    out->maxStorageTexturesPerShaderStage = std::min(l.maxPerStageDescriptorStorageImages, 4u);
    out->maxUniformBuffersPerShaderStage = std::min(l.maxPerStageDescriptorUniformBuffers, 12u);
    out->maxUniformBufferBindingSize = l.maxUniformBufferRange;
    out->maxStorageBufferBindingSize = l.maxStorageBufferRange;
    out->minUniformBufferOffsetAlignment = uint32_t(std::max<VkDeviceSize>(l.minUniformBufferOffsetAlignment, 1));
    out->minStorageBufferOffsetAlignment = uint32_t(std::max<VkDeviceSize>(l.minStorageBufferOffsetAlignment, 1));
    out->maxVertexBuffers = std::min(l.maxVertexInputBindings, 8u);
    out->maxBufferSize = 1ull << 31;
    out->maxVertexAttributes = std::min(l.maxVertexInputAttributes, 16u);
    out->maxVertexBufferArrayStride = std::min(l.maxVertexInputBindingStride, 2048u);
    out->maxInterStageShaderVariables = 16;
    out->maxColorAttachments = std::min(l.maxColorAttachments, 8u);
    out->maxColorAttachmentBytesPerSample = 32;
    out->maxComputeWorkgroupStorageSize = l.maxComputeSharedMemorySize;
    out->maxComputeInvocationsPerWorkgroup = l.maxComputeWorkGroupInvocations;
    out->maxComputeWorkgroupSizeX = l.maxComputeWorkGroupSize[0];
    out->maxComputeWorkgroupSizeY = l.maxComputeWorkGroupSize[1];
    out->maxComputeWorkgroupSizeZ = l.maxComputeWorkGroupSize[2];
    out->maxComputeWorkgroupsPerDimension = l.maxComputeWorkGroupCount[0];
    out->maxImmediateSize = std::min(l.maxPushConstantsSize, 256u);
    for (WGPUChainedStruct* c = chain; c; c = c->next) {
        if (c->sType == WGPUSType_CompatibilityModeLimits) {
            auto* compat = reinterpret_cast<WGPUCompatibilityModeLimits*>(c);
            compat->maxStorageBuffersInVertexStage = out->maxStorageBuffersPerShaderStage;
            compat->maxStorageBuffersInFragmentStage = out->maxStorageBuffersPerShaderStage;
            compat->maxStorageTexturesInVertexStage = out->maxStorageTexturesPerShaderStage;
            compat->maxStorageTexturesInFragmentStage = out->maxStorageTexturesPerShaderStage;
        }
    }
}

// What r2vk offers: core WebGPU, BC textures, dual-source blending (each if the GPU has it)
std::vector<WGPUFeatureName> supportedFeatures(WGPUInstanceImpl* instance) {
    std::vector<WGPUFeatureName> f{WGPUFeatureName_CoreFeaturesAndLimits};
    if (instance->features.textureCompressionBC) f.push_back(WGPUFeatureName_TextureCompressionBC);
    if (instance->features.dualSrcBlend) f.push_back(WGPUFeatureName_DualSourceBlending);
    return f;
}

}  // namespace

WGPUInstanceImpl::~WGPUInstanceImpl() {
    if (instance) vk::DestroyInstance(instance, nullptr);
}

WGPUDeviceImpl::~WGPUDeviceImpl() {
    if (!device) return;
    vk::DeviceWaitIdle(device);
    retire(this);
    while (!deferred.empty()) {
        deferred.front().second();
        deferred.pop_front();
    }
    renderPipelines.clear();
    samplers.clear();
    if (staging) vmaDestroyBuffer(vma, staging, stagingAllocation);
    while (!deferred.empty()) {  // (the samplers')
        deferred.front().second();
        deferred.pop_front();
    }
    for (VkDescriptorPool p : descriptorPools) {
        if (p) vk::DestroyDescriptorPool(device, p, nullptr);
    }
    if (pipelineCache) {
        savePipelineCache(this, false);
        vk::DestroyPipelineCache(device, pipelineCache, nullptr);
    }
    for (VkFence f : freeFences) vk::DestroyFence(device, f, nullptr);
    if (pool) vk::DestroyCommandPool(device, pool, nullptr);
    if (vma) vmaDestroyAllocator(vma);
    vk::DestroyDevice(device, nullptr);
    if (instance && instance->device == this) instance->device = nullptr;
}

// --- instance --------------------------------------------------------------------------------------------------

WGPUInstance wgpuCreateInstance(const WGPUInstanceDescriptor* descriptor) {
    Lock lock(bigLock());
    if (!vk::loadGlobal()) {
        log("no Vulkan: RADV's vk_icdGetInstanceProcAddr gave no vkGetInstanceProcAddr");
        return nullptr;
    }
    uint32_t apiVersion = VK_API_VERSION_1_0;
    if (vk::EnumerateInstanceVersion) vk::EnumerateInstanceVersion(&apiVersion);
    uint32_t count = 0;
    vk::EnumerateInstanceExtensionProperties(nullptr, &count, nullptr);
    std::vector<VkExtensionProperties> extensions(count);
    vk::EnumerateInstanceExtensionProperties(nullptr, &count, extensions.data());
    std::vector<const char*> enable;
    for (const char* name : {VK_KHR_SURFACE_EXTENSION_NAME, VK_KHR_DISPLAY_EXTENSION_NAME}) {
        if (!hasExtension(extensions, name)) {
            log("the Vulkan instance has no %s", name);
            return nullptr;
        }
        enable.push_back(name);
    }
    // HDR colour spaces (HDR10 ST 2084) are reported by a surface only with this one on (Display > HDR)
    const bool colorspaces = hasExtension(extensions, VK_EXT_SWAPCHAIN_COLOR_SPACE_EXTENSION_NAME);
    if (colorspaces) enable.push_back(VK_EXT_SWAPCHAIN_COLOR_SPACE_EXTENSION_NAME);
    log("instance: %s %s", VK_EXT_SWAPCHAIN_COLOR_SPACE_EXTENSION_NAME, colorspaces ? "on" : "not offered");
    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.pApplicationName = "mgs_snakes";
    app.pEngineName = "r2vk";
    app.apiVersion = VK_API_VERSION_1_3;
    VkInstanceCreateInfo info{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    info.pApplicationInfo = &app;
    info.enabledExtensionCount = uint32_t(enable.size());
    info.ppEnabledExtensionNames = enable.data();
    auto* instance = new WGPUInstanceImpl;
    VkResult r = vk::CreateInstance(&info, nullptr, &instance->instance);
    if (r != VK_SUCCESS) {
        log("vkCreateInstance: %d", int(r));
        delete instance;
        return nullptr;
    }
    vk::loadInstance(instance->instance);
    count = 1;
    r = vk::EnumeratePhysicalDevices(instance->instance, &count, &instance->physical);
    if (count == 0 || (r != VK_SUCCESS && r != VK_INCOMPLETE)) {
        log("no Vulkan physical device (%d)", int(r));
        release(instance);
        return nullptr;
    }
    vk::GetPhysicalDeviceProperties(instance->physical, &instance->properties);
    vk::GetPhysicalDeviceFeatures(instance->physical, &instance->features);
    vk::GetPhysicalDeviceQueueFamilyProperties(instance->physical, &count, nullptr);
    std::vector<VkQueueFamilyProperties> families(count);
    vk::GetPhysicalDeviceQueueFamilyProperties(instance->physical, &count, families.data());
    instance->family = UINT32_MAX;
    for (uint32_t i = 0; i < count; i++) {
        if ((families[i].queueFlags & (VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT)) ==
            (VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT)) {
            instance->family = i;
            break;
        }
    }
    if (instance->family == UINT32_MAX) {
        log("no graphics + compute queue family");
        release(instance);
        return nullptr;
    }
    const uint32_t v = instance->properties.apiVersion;
    log("instance: Vulkan %u.%u.%u (loader %u.%u), %s, driver %08x, queue family %u", VK_API_VERSION_MAJOR(v),
        VK_API_VERSION_MINOR(v), VK_API_VERSION_PATCH(v), VK_API_VERSION_MAJOR(apiVersion),
        VK_API_VERSION_MINOR(apiVersion), instance->properties.deviceName, instance->properties.driverVersion,
        instance->family);
    return instance;
}

void wgpuInstanceProcessEvents(WGPUInstance instance) {
    Lock lock(bigLock());
    retire(instance->device);
    fireReady(instance, true);
}

WGPUWaitStatus wgpuInstanceWaitAny(WGPUInstance instance, size_t count, WGPUFutureWaitInfo* futures,
                                   uint64_t timeoutNS) {
    Lock lock(bigLock());
    auto check = [&] {
        retire(instance->device);
        const uint64_t completed = instance->device ? instance->device->completed : UINT64_MAX;
        bool any = false;
        for (size_t i = 0; i < count; i++) {
            auto it = instance->futures.find(futures[i].future.id);
            if (it == instance->futures.end()) {  // (fired already)
                futures[i].completed = true;
                any = true;
            } else if (it->second.serial <= completed) {
                auto fire = std::move(it->second.fire);
                instance->futures.erase(it);
                fire();
                futures[i].completed = true;
                any = true;
            }
        }
        return any;
    };
    if (check()) return WGPUWaitStatus_Success;
    if (timeoutNS == 0 || !instance->device) return WGPUWaitStatus_TimedOut;
    uint64_t soonest = UINT64_MAX;
    for (size_t i = 0; i < count; i++) {
        auto it = instance->futures.find(futures[i].future.id);
        if (it != instance->futures.end()) soonest = std::min(soonest, it->second.serial);
    }
    if (soonest != UINT64_MAX) waitSerial(instance->device, soonest, timeoutNS);
    return check() ? WGPUWaitStatus_Success : WGPUWaitStatus_TimedOut;
}

WGPUFuture wgpuInstanceRequestAdapter(WGPUInstance instance, const WGPURequestAdapterOptions* options,
                                      WGPURequestAdapterCallbackInfo callbackInfo) {
    Lock lock(bigLock());
    auto* adapter = new WGPUAdapterImpl;
    adapter->instance = Ref<WGPUInstanceImpl>(instance);
    return newFuture(instance, 0, callbackInfo.mode, [adapter, callbackInfo] {
        if (callbackInfo.callback) {
            callbackInfo.callback(WGPURequestAdapterStatus_Success, adapter, view(""), callbackInfo.userdata1,
                                  callbackInfo.userdata2);
        } else {
            release(adapter);
        }
    });
}

// --- adapter ---------------------------------------------------------------------------------------------------

WGPUStatus wgpuAdapterGetInfo(WGPUAdapter adapter, WGPUAdapterInfo* info) {
    const auto& p = adapter->instance->properties;
    static std::string device, description;
    device = p.deviceName;
    description = "r2vk (WebGPU on Vulkan, RADV)";
    WGPUChainedStruct* chain = info->nextInChain;
    *info = WGPUAdapterInfo{};
    info->nextInChain = chain;
    info->vendor = view("AMD");
    info->architecture = view("RDNA2");
    info->device = WGPUStringView{device.data(), device.size()};
    info->description = WGPUStringView{description.data(), description.size()};
    info->backendType = WGPUBackendType_Vulkan;
    info->adapterType = WGPUAdapterType_IntegratedGPU;
    info->vendorID = p.vendorID;
    info->deviceID = p.deviceID;
    info->subgroupMinSize = 32;
    info->subgroupMaxSize = 64;
    return WGPUStatus_Success;
}

void wgpuAdapterInfoFreeMembers(WGPUAdapterInfo) {}  // (static strings)

WGPUStatus wgpuAdapterGetLimits(WGPUAdapter adapter, WGPULimits* limits) {
    fillLimits(adapter->instance.get(), limits);
    return WGPUStatus_Success;
}

void wgpuAdapterGetFeatures(WGPUAdapter adapter, WGPUSupportedFeatures* features) {
    static std::vector<WGPUFeatureName> list;
    list = supportedFeatures(adapter->instance.get());
    features->featureCount = list.size();
    features->features = list.data();
}

void wgpuSupportedFeaturesFreeMembers(WGPUSupportedFeatures) {}  // (static)

WGPUFuture wgpuAdapterRequestDevice(WGPUAdapter adapter, const WGPUDeviceDescriptor* descriptor,
                                    WGPURequestDeviceCallbackInfo callbackInfo) {
    Lock lock(bigLock());
    WGPUInstanceImpl* instance = adapter->instance.get();
    auto fail = [&](const char* why) {
        log("device: %s", why);
        std::string message = why;
        return newFuture(instance, 0, callbackInfo.mode, [callbackInfo, message] {
            if (callbackInfo.callback) {
                callbackInfo.callback(WGPURequestDeviceStatus_Error, nullptr,
                                      WGPUStringView{message.data(), message.size()}, callbackInfo.userdata1,
                                      callbackInfo.userdata2);
            }
        });
    };
    if (instance->device) return fail("r2vk makes one device");

    uint32_t count = 0;
    vk::EnumerateDeviceExtensionProperties(instance->physical, nullptr, &count, nullptr);
    std::vector<VkExtensionProperties> extensions(count);
    vk::EnumerateDeviceExtensionProperties(instance->physical, nullptr, &count, extensions.data());
    std::vector<const char*> enable{VK_KHR_SWAPCHAIN_EXTENSION_NAME};
    if (!hasExtension(extensions, VK_KHR_SWAPCHAIN_EXTENSION_NAME)) return fail("no VK_KHR_swapchain");

    VkPhysicalDeviceVulkan13Features v13{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
    VkPhysicalDeviceVulkan12Features v12{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES};
    v12.pNext = &v13;
    VkPhysicalDeviceFeatures2 have{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
    have.pNext = &v12;
    vk::GetPhysicalDeviceFeatures2(instance->physical, &have);
    if (!v13.dynamicRendering || !v13.synchronization2) return fail("no dynamic rendering or synchronization2");

    VkPhysicalDeviceVulkan13Features want13{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
    want13.dynamicRendering = VK_TRUE;
    want13.synchronization2 = VK_TRUE;
    want13.maintenance4 = v13.maintenance4;
    VkPhysicalDeviceVulkan12Features want12{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES};
    want12.pNext = &want13;
    want12.bufferDeviceAddress = VK_FALSE;
    VkPhysicalDeviceFeatures2 want{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
    want.pNext = &want12;
    const VkPhysicalDeviceFeatures& f = have.features;
    want.features.independentBlend = f.independentBlend;
    want.features.dualSrcBlend = f.dualSrcBlend;
    want.features.textureCompressionBC = f.textureCompressionBC;
    want.features.samplerAnisotropy = f.samplerAnisotropy;
    want.features.depthClamp = f.depthClamp;
    want.features.depthBiasClamp = f.depthBiasClamp;
    want.features.fragmentStoresAndAtomics = f.fragmentStoresAndAtomics;
    want.features.vertexPipelineStoresAndAtomics = f.vertexPipelineStoresAndAtomics;
    want.features.shaderClipDistance = f.shaderClipDistance;
    want.features.imageCubeArray = f.imageCubeArray;
    want.features.sampleRateShading = f.sampleRateShading;

    const float priority = 1.0f;
    VkDeviceQueueCreateInfo queue{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    queue.queueFamilyIndex = instance->family;
    queue.queueCount = 1;
    queue.pQueuePriorities = &priority;
    VkDeviceCreateInfo info{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    info.pNext = &want;
    info.queueCreateInfoCount = 1;
    info.pQueueCreateInfos = &queue;
    info.enabledExtensionCount = uint32_t(enable.size());
    info.ppEnabledExtensionNames = enable.data();

    auto* device = new WGPUDeviceImpl;
    device->instance = instance;
    device->adapter = Ref<WGPUAdapterImpl>(adapter);
    device->family = instance->family;
    VkResult r = vk::CreateDevice(instance->physical, &info, nullptr, &device->device);
    if (r != VK_SUCCESS) {
        device->device = VK_NULL_HANDLE;
        release(device);
        return fail("vkCreateDevice failed");
    }
    vk::loadDevice(device->device);
    vk::GetDeviceQueue(device->device, device->family, 0, &device->queue);

    VmaVulkanFunctions functions{};
    functions.vkGetInstanceProcAddr = vk::GetInstanceProcAddr;
    functions.vkGetDeviceProcAddr = vk::GetDeviceProcAddr;
    VmaAllocatorCreateInfo vma{};
    vma.vulkanApiVersion = VK_API_VERSION_1_3;
    vma.physicalDevice = instance->physical;
    vma.device = device->device;
    vma.instance = instance->instance;
    vma.pVulkanFunctions = &functions;
    if ((r = vmaCreateAllocator(&vma, &device->vma)) != VK_SUCCESS) {
        release(device);
        return fail("vmaCreateAllocator failed");
    }
    VkCommandPoolCreateInfo pool{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    pool.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT | VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    pool.queueFamilyIndex = device->family;
    vk::CreateCommandPool(device->device, &pool, nullptr, &device->pool);

    fillLimits(instance, &device->limits);
    device->limits.nextInChain = nullptr;
    if (descriptor) {
        device->features.assign(descriptor->requiredFeatures,
                                descriptor->requiredFeatures + descriptor->requiredFeatureCount);
        device->onError = descriptor->uncapturedErrorCallbackInfo;
        device->onLost = descriptor->deviceLostCallbackInfo;
    }
    loadPipelineCache(device);
    device->queueObject = new WGPUQueueImpl;
    device->queueObject->device = device;
    instance->device = device;
    log("device: created (dynamic rendering, synchronization2; BC %s, dual-source blending %s)",
        f.textureCompressionBC ? "yes" : "no", f.dualSrcBlend ? "yes" : "no");
    return newFuture(instance, 0, callbackInfo.mode, [device, callbackInfo] {
        if (callbackInfo.callback) {
            callbackInfo.callback(WGPURequestDeviceStatus_Success, device, view(""), callbackInfo.userdata1,
                                  callbackInfo.userdata2);
        } else {
            release(device);
        }
    });
}


// --- device ----------------------------------------------------------------------------------------------------

WGPUStatus wgpuDeviceGetLimits(WGPUDevice device, WGPULimits* limits) {
    WGPUChainedStruct* chain = limits->nextInChain;
    *limits = device->limits;
    limits->nextInChain = chain;
    return WGPUStatus_Success;
}

WGPUQueue wgpuDeviceGetQueue(WGPUDevice device) {
    addRef(device->queueObject);
    return device->queueObject;
}

void wgpuDeviceSetLoggingCallback(WGPUDevice device, WGPULoggingCallbackInfo callbackInfo) {
    Lock lock(bigLock());
    device->onLog = callbackInfo;
}
