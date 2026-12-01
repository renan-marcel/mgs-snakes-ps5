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

add_library(ps5_platform STATIC platform/platform.c platform/ps5_libc.c platform/logfile.c)
target_include_directories(ps5_platform PUBLIC platform)

# M3: Aurora through Dawn (PPSA99202)
add_executable(aurora_probe probes/aurora_probe.c)
target_link_libraries(aurora_probe PRIVATE ps5_platform aurora::core aurora::gx aurora::vi)
ps5_title(aurora_probe "${CMAKE_CURRENT_SOURCE_DIR}/probes/aurora_sce_sys")
