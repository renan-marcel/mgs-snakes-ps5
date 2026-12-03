# r2vk: the PS5's WebGPU engine (R2_PS5_ENGINE=vulkan). Our implementation, on Vulkan (RADV), of the wgpu* C
# functions of Dawn's webgpu.h that Aurora, ImGui's WebGPU backend and the port reach; linked in Dawn's place
# (patches/aurora/0062). Dawn is still configured: its headers (dawncpp_headers) and Tint (WGSL to SPIR-V).
# docs/superpowers/specs/2026-12-02-ps5-vulkan-engine-design.md
find_package(Python3 REQUIRED COMPONENTS Interpreter)

# (Dawn was fetched in Aurora's scope: its folders come from FetchContent's global properties)
include(FetchContent)
FetchContent_GetProperties(dawn)
set(R2VK_WEBGPU_H "${dawn_BINARY_DIR}/gen/include/dawn/webgpu.h")
set(R2VK_STUBS_CPP "${CMAKE_CURRENT_BINARY_DIR}/stubs.gen.cpp")

add_library(r2vk STATIC
    binding.cpp
    control.cpp
    copies.cpp
    core.cpp
    display.cpp
    encoder.cpp
    formats.cpp
    framegen.cpp
    instance.cpp
    keys.cpp
    objects.cpp
    pacing.cpp
    pass.cpp
    pipeline.cpp
    pools.cpp
    profile.cpp
    queue.cpp
    resources.cpp
    staging.cpp
    surface.cpp
    texture.cpp
    tracker.cpp
    vk.cpp
    vma.cpp
    wgsl.cpp)
# R2VK_STUBS OFF: no stubs, so the link names every function still missing (how api.txt was measured)
option(R2VK_STUBS "r2vk: stub the webgpu.h functions not implemented yet" ON)
if(R2VK_STUBS)
    # Every webgpu.h function not listed in implemented.txt: logs "r2vk: unimplemented <name>" and aborts
    add_custom_command(OUTPUT "${R2VK_STUBS_CPP}"
        COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/tools/gen-stubs.py" "${R2VK_WEBGPU_H}"
                "${CMAKE_CURRENT_SOURCE_DIR}/implemented.txt" "${R2VK_STUBS_CPP}"
        DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/tools/gen-stubs.py" "${CMAKE_CURRENT_SOURCE_DIR}/implemented.txt"
                dawn_headers
        COMMENT "r2vk: stubs for the webgpu.h functions not implemented yet")
    target_sources(r2vk PRIVATE "${R2VK_STUBS_CPP}")
endif()
target_compile_features(r2vk PRIVATE cxx_std_20)
# No Vulkan prototypes (every call goes through r2vk::vk); VMA loads its functions from the device
target_compile_definitions(r2vk PRIVATE VK_NO_PROTOTYPES VMA_STATIC_VULKAN_FUNCTIONS=0 VMA_DYNAMIC_VULKAN_FUNCTIONS=1)
set_source_files_properties(vma.cpp PROPERTIES COMPILE_OPTIONS "-Wno-nullability-completeness;-Wno-unused-variable")
# HDR10 (Display > HDR): VideoOut's pixel format for 10-bit BT.2100 PQ buffers is not public, so it comes from the
# owner's local, git-ignored ps5/local/hdr10_pixel_format.txt (one hex number); without it r2vk offers no HDR10.
set(_hdr10_file "${CMAKE_CURRENT_SOURCE_DIR}/../local/hdr10_pixel_format.txt")
if(EXISTS "${_hdr10_file}")
    file(STRINGS "${_hdr10_file}" _hdr10 LIMIT_COUNT 1)
    string(STRIP "${_hdr10}" _hdr10)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_hdr10_file}")
    if(_hdr10 MATCHES "^0[xX][0-9a-fA-F]+$")
        set_source_files_properties(surface.cpp PROPERTIES COMPILE_DEFINITIONS "R2_HDR10_PIXEL_FORMAT=${_hdr10}ULL")
        message(STATUS "r2vk: HDR10 pixel format from ps5/local/hdr10_pixel_format.txt")
    else()
        message(WARNING "r2vk: ps5/local/hdr10_pixel_format.txt holds no hex number; no HDR10")
    endif()
endif()
target_compile_options(r2vk PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-fexperimental-library>)
target_include_directories(r2vk PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${DAWN_THIRD_PARTY_DIR}/vulkan-headers/src/include"
                                        "${CMAKE_SOURCE_DIR}/extern/vma/include")
# dawncpp_headers is Dawn's header-only target (webgpu.h, webgpu_cpp.h): nothing of Dawn's own is linked
target_link_libraries(r2vk PUBLIC dawncpp_headers PRIVATE tint_api tint_lang_wgsl_reader tint_lang_spirv_writer)
target_include_directories(r2vk PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
# (the port's PS5 code: r2vk is linked, its control calls exist; r2vk/control.h)
target_compile_definitions(r2vk INTERFACE R2_PS5_HAS_R2VK)

# both: Dawn and r2vk in one eboot (docs/superpowers/plans/2026-12-02-ps5-engine-choice.md). r2vk's wgpu* become
# r2vk_wgpu*; r2gpu (the target Aurora links) forces dispatch_rename.h into its users, whose wgpu* calls then reach
# gen/dispatch.cpp, which calls Dawn's or r2vk's. The gen/ files are checked in (Dawn is pinned); r2gpu_check fails
# the build if Dawn's webgpu.h no longer gives the same files.
if(R2_PS5_ENGINE STREQUAL "both")
    target_compile_options(r2vk PRIVATE "SHELL:-include ${CMAKE_CURRENT_SOURCE_DIR}/gen/r2vk_rename.h")
    add_library(r2gpu STATIC gen/dispatch.cpp dispatch_runtime.cpp dispatch_select.cpp)
    target_compile_features(r2gpu PRIVATE cxx_std_20)
    target_compile_definitions(r2gpu PRIVATE VK_NO_PROTOTYPES)
    target_include_directories(r2gpu PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include"
                                     PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${DAWN_THIRD_PARTY_DIR}/vulkan-headers/src/include")
    target_link_libraries(r2gpu PUBLIC dawn::webgpu_dawn r2vk)
    target_compile_options(r2gpu INTERFACE "SHELL:-include ${CMAKE_CURRENT_SOURCE_DIR}/gen/dispatch_rename.h")
    target_compile_definitions(r2gpu INTERFACE R2_PS5_BOTH_ENGINES)
    add_custom_target(r2gpu_check ALL
        COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/tools/gen-dispatch.py" "${R2VK_WEBGPU_H}"
                "${CMAKE_CURRENT_SOURCE_DIR}/gen" --check
        DEPENDS dawn_headers
        COMMENT "r2vk: ps5/r2vk/gen matches Dawn's webgpu.h")
    add_dependencies(r2gpu r2gpu_check)
endif()
