# PS5 (x86_64-sie-ps5): the payload SDK's toolchain (PS5_PAYLOAD_SDK, the 27d76d74 install), with the flags
# PS5 Longshot Plus compiles with (ps5/build.py): Zen 2, frame pointers for the console's backtraces, a
# section per function and per datum for --gc-sections. The toolchain sets PROSPERO (and PS5) for CMake;
# the compiler defines __PROSPERO__.
#
#   cmake -S . -B <build> -G Ninja -DCMAKE_TOOLCHAIN_FILE=cmake/ps5-toolchain.cmake -C ps5/ps5-cache.cmake
if(NOT DEFINED ENV{PS5_PAYLOAD_SDK} AND NOT PS5_PAYLOAD_SDK)
    message(FATAL_ERROR "set PS5_PAYLOAD_SDK to the payload SDK install")
endif()
if(NOT PS5_PAYLOAD_SDK)
    set(PS5_PAYLOAD_SDK "$ENV{PS5_PAYLOAD_SDK}")
endif()
include("${PS5_PAYLOAD_SDK}/toolchain/prospero.cmake")
set(CMAKE_C_FLAGS_INIT "-march=znver2 -fno-omit-frame-pointer -ffunction-sections -fdata-sections")
set(CMAKE_CXX_FLAGS_INIT "-march=znver2 -fno-omit-frame-pointer -ffunction-sections -fdata-sections")
