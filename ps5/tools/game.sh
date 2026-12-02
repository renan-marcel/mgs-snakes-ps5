#!/usr/bin/env bash
# PS5: configure or build the game (and the probes) in WSL.
#
#   ps5/tools/game.sh configure [CMAKE_ARGS...]   e.g. -DR2_PS5_ENGINE=vulkan
#   ps5/tools/game.sh [TARGETS...]                 default: everything; mgs_snakes for the game
#
#   R2_PS5_BUILD   the build folder (default ~/ps5-m3); a second one keeps another engine's build
#   The title folders land in $R2_PS5_BUILD/dist/<titleId>/ (eboot.bin); upload with ps5/tools/upload.py.
set -uo pipefail
here=$(cd "$(dirname "$0")" && pwd)
R=$(cd "$here/../.." && pwd)
L=$(cd "$R/.." && pwd)
export PATH=$L/PS5_Longshot_Plus/.local/venv/bin:$PATH
export PS5_PAYLOAD_SDK=${PS5_PAYLOAD_SDK:-$L/PS5_VulkanTemplate/.deps/native/ps5-payload-sdk}
export PS5_VULKAN=${PS5_VULKAN:-$L/PS5_Longshot_Plus/ps5/deps/PS5_Vulkan}
B=${R2_PS5_BUILD:-$HOME/ps5-m3}
log=/tmp/$(basename "$B")
if [[ ${1:-} == configure ]]; then
  shift
  cmake -S "$R" -B "$B" -G Ninja -DCMAKE_TOOLCHAIN_FILE="$R/cmake/ps5-toolchain.cmake" -C "$R/ps5/ps5-cache.cmake" \
    -DR2_HOST_RECOMP="$HOME/mgs-host/mgsrecomp" "-DR2_DOL=$R/roms/Metal Gear Solid - The Twin Snakes (USA) (Disc 1).rvz" \
    "$@" > "$log-configure.log" 2>&1
  rc=$?
  echo configure_rc=$rc
  grep -E "CMake Error" -A6 "$log-configure.log" | head -30
  exit $rc
fi
ninja -C "$B" -k 0 "$@" > "$log-build.log" 2>&1
rc=$?
echo build_rc=$rc
grep -E "error:|FAILED|undefined symbol|link.sh:" "$log-build.log" | cut -c1-240 | sed "s|$R/||" | sort | uniq -c | sort -rn | head -60
tail -1 "$log-build.log" | cut -c1-200
exit $rc
