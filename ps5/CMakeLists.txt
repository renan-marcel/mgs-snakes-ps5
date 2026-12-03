# PS5 targets (configured only with cmake/ps5-toolchain.cmake): docs/ps5/port-notes.md
#
# A title target is an executable whose link CMake hands to ps5/tools/link-launcher.sh, which links it with
# RADV (ps5/tools/link.sh) into ${PS5_DIST}/<titleId>/. Needs PS5_PAYLOAD_SDK and PS5_VULKAN in the
# environment of the build.
set(PS5_DIST "${CMAKE_BINARY_DIR}/dist" CACHE PATH "where the PS5 title folders go")

function(ps5_title target sce_sys)
    set_target_properties(${target} PROPERTIES
        RULE_LAUNCH_LINK "bash ${CMAKE_CURRENT_SOURCE_DIR}/tools/link-launcher.sh ${sce_sys} ${PS5_DIST} --")
endfunction()

# The SDK's libc++ (18.1) has std::jthread and std::stop_token, which Aurora uses, only as experimental
foreach(target aurora_core aurora_gx aurora_vi aurora_pad aurora_si aurora_gd aurora_mtx)
    if(TARGET ${target})
        target_compile_options(${target} PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-fexperimental-library>)
    endif()
endforeach()

# r2vk, the WebGPU engine on Vulkan, when chosen (the top-level CMakeLists.txt's R2_PS5_ENGINE)
if(R2_PS5_ENGINE STREQUAL "vulkan" OR R2_PS5_ENGINE STREQUAL "both")
    add_subdirectory(r2vk)
endif()

add_library(ps5_platform STATIC platform/platform.c platform/ps5_libc.c platform/logfile.c)
target_include_directories(ps5_platform PUBLIC platform)

# M3: Aurora through Dawn (PPSA99202)
add_executable(aurora_probe probes/aurora_probe.c)
target_link_libraries(aurora_probe PRIVATE ps5_platform aurora::core aurora::gx aurora::vi)
ps5_title(aurora_probe "${CMAKE_CURRENT_SOURCE_DIR}/probes/aurora_sce_sys")

# r2vk's probe (PPSA99204): the engine alone, through webgpu_cpp.h (docs/superpowers/plans/2026-12-02-ps5-vulkan-engine-m1.md)
if(R2_PS5_ENGINE STREQUAL "vulkan")
    add_executable(r2vk_probe probes/r2vk_probe.cpp)
    target_compile_features(r2vk_probe PRIVATE cxx_std_20)
    target_link_libraries(r2vk_probe PRIVATE ps5_platform r2vk)
    ps5_title(r2vk_probe "${CMAKE_CURRENT_SOURCE_DIR}/probes/r2vk_sce_sys")
endif()

# M4: the game (PPSA99203). mgs_snakes is the desktop program's target (the top-level CMakeLists.txt);
# here it gets the PS5 start-up (environment, --disc, log folder) and becomes a title.
if(TARGET mgs_snakes)
    target_sources(mgs_snakes PRIVATE game/ps5_startup.cpp game/ps5_heartbeat.cpp game/ps5_pad.cpp game/ps5_controls.cpp game/ps5_audio.cpp
        game/ps5_lightbar.cpp game/ps5_lightbar_color.cpp game/ps5_trophies.cpp game/ps5_trophy_list.cpp
        game/ps5_http.cpp game/ps5_http_util.cpp)
    target_link_libraries(mgs_snakes PRIVATE rcheevos)
    # The console's trophy system: the owner's local file (git-ignored; it calls the system's Universal Data System),
    # built when it is there. Without it ps5_trophies.cpp's weak no-ops stand in: nothing unlocks.
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/local/ps5_trophy_system.cpp")
        target_sources(mgs_snakes PRIVATE local/ps5_trophy_system.cpp)
        message(STATUS "PS5: the trophy system from ps5/local/ps5_trophy_system.cpp")
    endif()
    # The title ID the console sees, when the owner's local ps5/trophies/title_id.txt names one (link.sh puts it in
    # param.json): the game's data folder follows it, /data/homebrew/<ID>/
    set(_title_id_file "${CMAKE_CURRENT_SOURCE_DIR}/trophies/title_id.txt")
    if(EXISTS "${_title_id_file}")
        file(STRINGS "${_title_id_file}" _title_id LIMIT_COUNT 1)
        string(STRIP "${_title_id}" _title_id)
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_title_id_file}")
        set_source_files_properties(game/ps5_startup.cpp TARGET_DIRECTORY mgs_snakes PROPERTIES COMPILE_DEFINITIONS "R2_PS5_TITLE_ID=\"${_title_id}\"")
        message(STATUS "PS5: the title ID ${_title_id} (ps5/trophies/title_id.txt): data in /data/homebrew/${_title_id}/")
    endif()
    target_link_libraries(mgs_snakes PRIVATE ps5_platform)
    ps5_title(mgs_snakes "${CMAKE_CURRENT_SOURCE_DIR}/game/sce_sys")
endif()
