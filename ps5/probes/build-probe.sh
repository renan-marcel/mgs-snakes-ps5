#!/usr/bin/env bash
# PS5 port, M2: the Dawn probe title (PPSA99201).
#
#   ps5/probes/build-probe.sh DAWN_SRC DAWN_BUILD WORK_DIR
#
# Compiles dawn_probe.cpp and the platform layer (ps5/platform, PS5_VulkanTemplate's) with the payload SDK's
# compilers, links them with Dawn's libwebgpu_dawn.a and RADV (ps5/tools/link.sh) into build/ps5/dist/PPSA99201/.
#   PS5_PAYLOAD_SDK, PS5_VULKAN   as for ps5/tools/link.sh
set -euo pipefail
dawn_src=$(cd -- "${1:?DAWN_SRC}" && pwd)
dawn_build=$(cd -- "${2:?DAWN_BUILD}" && pwd)
work=${3:?WORK_DIR}
sdk=${PS5_PAYLOAD_SDK:?}
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../.." && pwd)
mkdir -p "$work/obj"
flags=(-O2 -march=znver2 -fno-omit-frame-pointer -ffunction-sections -fdata-sections -I"$root/ps5/platform")
"$sdk/bin/prospero-clang" "${flags[@]}" -std=c11 -c "$root/ps5/platform/platform.c" -o "$work/obj/platform.o"
"$sdk/bin/prospero-clang" "${flags[@]}" -std=c11 -c "$root/ps5/platform/ps5_libc.c" -o "$work/obj/ps5_libc.o"
"$sdk/bin/prospero-clang++" "${flags[@]}" -std=c++20 \
    -I"$dawn_build/gen/include" -I"$dawn_src/include" \
    -c "$root/ps5/probes/dawn_probe.cpp" -o "$work/obj/dawn_probe.o"
archive=$(find "$dawn_build" -name libwebgpu_dawn.a | head -n1)
bash "$root/ps5/tools/link.sh" "$work" "$root/ps5/probes/sce_sys" "$root/build/ps5/dist" \
    "$work/obj/dawn_probe.o" "$work/obj/platform.o" "$work/obj/ps5_libc.o" "$archive"
