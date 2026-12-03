#!/usr/bin/env bash
# r2vk host tests (WSL, no Vulkan device): the pure parts (formats, barrier tracker, staging ring, pools, keys).
#
#   ps5/r2vk/tests/run.sh
#
#   R2_PS5_BUILD  a build folder configured with R2_PS5_ENGINE=vulkan (default ~/ps5-r2vk): Dawn's generated
#                 webgpu.h comes from it
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
r2vk=$(cd "$here/.." && pwd)
R=$(cd "$r2vk/../.." && pwd)
dawn=$(cd "$R/../PS5_Dawn/src" && pwd)
B=${R2_PS5_BUILD:-$HOME/ps5-r2vk}
out=/tmp/r2vk-tests
# the pure sources: those a test needs that make no Vulkan calls
sources=()
for f in formats.cpp tracker.cpp staging.cpp pools.cpp keys.cpp dispatch_select.cpp control.cpp pacing.cpp; do
    if [[ -e $r2vk/$f ]]; then sources+=("$r2vk/$f"); fi
done
# the port's pure PS5 game parts (no console calls): the light bar's colour, the trophy lists
sources+=("$R/ps5/game/ps5_lightbar_color.cpp")
sources+=("$R/ps5/game/ps5_trophy_list.cpp")
sources+=("$R/ps5/game/ps5_http_util.cpp")
clang++ -std=c++20 -O1 -g -Wall -Wextra -Wno-unused-parameter -I"$r2vk" -I"$r2vk/include" -I"$here" -I"$dawn/include" \
    -I"$B/_deps/dawn-build/gen/include" -I"$dawn/third_party/vulkan-headers/src/include" \
    "$here"/*.cpp "${sources[@]}" -o "$out"
"$out"
