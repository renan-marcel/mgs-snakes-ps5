#!/usr/bin/env bash
# PS5: Dawn (Aurora's pin) built for the console, Vulkan backend only, as one static library.
#
#   ps5/dawn/build-dawn.sh DAWN_SRC BUILD_DIR [NINJA_ARGS...]
#
# DAWN_SRC is encounter/dawn at Aurora's AURORA_DAWN_REF (1155e0ed), its third_party fetched
# (tools/fetch_dawn_dependencies.py) and patches/dawn/*.patch applied. Run in WSL/Linux with:
#   PS5_PAYLOAD_SDK  the payload SDK install (bin/prospero-clang, toolchain/prospero.cmake)
#   PATH             with ninja (PS5_Longshot_Plus/.local/venv/bin has it)
# Ends with BUILD_DIR/src/dawn/native/libwebgpu_dawn.a and checks that it defines wgpuCreateInstance.
set -euo pipefail
src=$(cd -- "${1:?DAWN_SRC}" && pwd)
build=${2:?BUILD_DIR}
sdk=${PS5_PAYLOAD_SDK:?}
mkdir -p "$build"
# Longshot's ps5/build.py flags: Zen 2, frame pointers for the console's backtraces, sections for --gc-sections
flags="-march=znver2 -fno-omit-frame-pointer -ffunction-sections -fdata-sections"
if [[ ! -f $build/build.ninja ]]; then
    cmake -S "$src" -B "$build" -G Ninja \
        -DCMAKE_TOOLCHAIN_FILE="$sdk/toolchain/prospero.cmake" -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_C_FLAGS="$flags" -DCMAKE_CXX_FLAGS="$flags" \
        -DDAWN_BUILD_MONOLITHIC_LIBRARY=STATIC \
        -DDAWN_ENABLE_VULKAN=ON -DDAWN_ENABLE_NULL=OFF -DDAWN_ENABLE_D3D11=OFF -DDAWN_ENABLE_D3D12=OFF \
        -DDAWN_ENABLE_METAL=OFF -DDAWN_ENABLE_DESKTOP_GL=OFF -DDAWN_ENABLE_OPENGLES=OFF \
        -DDAWN_ENABLE_WEBGPU_ON_WEBGPU=OFF -DDAWN_ENABLE_SWIFTSHADER=OFF \
        -DDAWN_USE_X11=OFF -DDAWN_USE_WAYLAND=OFF -DDAWN_USE_GLFW=OFF -DDAWN_USE_WINDOWS_UI=OFF \
        -DDAWN_BUILD_SAMPLES=OFF -DDAWN_BUILD_TESTS=OFF -DDAWN_BUILD_BENCHMARKS=OFF \
        -DDAWN_BUILD_PROTOBUF=OFF -DDAWN_ENABLE_SPIRV_VALIDATION=OFF -DDAWN_ENABLE_INSTALL=OFF \
        -DTINT_BUILD_CMD_TOOLS=OFF -DTINT_BUILD_TESTS=OFF -DTINT_BUILD_BENCHMARKS=OFF \
        -DTINT_BUILD_SPV_WRITER=ON -DTINT_BUILD_GLSL_WRITER=OFF -DTINT_BUILD_GLSL_VALIDATOR=OFF \
        -DTINT_BUILD_HLSL_WRITER=OFF -DTINT_BUILD_MSL_WRITER=OFF -DTINT_BUILD_NULL_WRITER=OFF \
        -DTINT_BUILD_IR_BINARY=OFF
fi
ninja -C "$build" "${@:3}" webgpu_dawn   # (extra arguments go to ninja: -k 0 lists every error)
archive=$(find "$build" -name libwebgpu_dawn.a | head -n1)
[[ -n $archive ]] || { echo "build-dawn: no libwebgpu_dawn.a" >&2; exit 1; }
symbols=$("$sdk/bin/llvm-nm" --defined-only "$archive" 2>/dev/null)   # (not piped into grep -q: pipefail)
grep -q ' T wgpuCreateInstance$' <<< "$symbols" ||
    { echo "build-dawn: $archive does not define wgpuCreateInstance" >&2; exit 1; }
echo "build-dawn: $archive ($(( $(stat -c %s "$archive") >> 20 )) MB)"
