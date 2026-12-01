#!/usr/bin/env bash
# PS5: CMake's link step for a title target (RULE_LAUNCH_LINK, ps5/CMakeLists.txt).
#
#   link-launcher.sh SCE_SYS_DIR DIST_DIR -- <the link command CMake would run>
#
# Takes the objects and static libraries out of CMake's command, in their order, and links them with RADV
# through ps5/tools/link.sh (the compiler driver's own link cannot make a title). The output CMake names
# (-o) is touched so the build knows the step ran; the title is DIST_DIR/<titleId>/.
set -euo pipefail
sce_sys=$1 dist=$2
shift 2
[[ $1 == -- ]] && shift
inputs=() output=
while (( $# )); do
    case $1 in
        -o) output=$2; shift ;;
        # zlib: RADV's archive (linked --whole-archive) already holds one; a second copy duplicates every
        # symbol. Aurora's zlib-ng is built in zlib-compatible mode, so its users take RADV's instead.
        */zlib-build/libz.a) ;;
        *.o | *.obj | *.a) inputs+=("$1") ;;
    esac
    shift
done
[[ -n $output ]] || { echo "link-launcher: no -o in the link command" >&2; exit 2; }
work="$output.ps5link"
mkdir -p "$work"
printf '%s\n' "${inputs[@]}" > "$work/inputs.txt"
bash "$(dirname -- "${BASH_SOURCE[0]}")/link.sh" "$work" "$sce_sys" "$dist" "${inputs[@]}"
touch "$output"
