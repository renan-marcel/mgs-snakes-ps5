#!/usr/bin/env bash
# PS5: link a title with RADV and lay out its folder.
#
#   ps5/tools/link.sh WORK_DIR SCE_SYS_DIR DIST_DIR INPUT...
#
#   WORK_DIR     intermediate files (link/, eboot.elf.new)
#   SCE_SYS_DIR  the title's param.json (+ icon0.png, pic0.dds, pic1.dds, snd0.at9 when present). For the game
#                (ps5/game/sce_sys), ps5/menu/sce_sys is laid over it when there: the owner's own art, music and
#                name (title.txt), made by ps5/tools/title-assets.py and kept out of the repository
#   DIST_DIR     where the title folder goes: DIST_DIR/<titleId>/ (eboot.bin, sce_sys/, sce_module/)
#   INPUT...     objects and static archives (Dawn's libwebgpu_dawn.a, ...)
#
#   PS5_PAYLOAD_SDK  the payload SDK install (27d76d74)
#   PS5_VULKAN       the PS5_Vulkan checkout (05d9c17): link recipe, CRT, native tool, libc.prx
#   RADV_ARCHIVE     optional; default PS5_VULKAN/.deps/native/radv-release/lib/libvulkan_radeon.ps5.a
#
# From PS5_VulkanTemplate's ps5/tools/link-title.sh (which ran on the console in M1), with PS5 Longshot Plus's
# ps5/tools/link.sh additions: --gc-sections and the weak-symbol pass. RADV is linked --whole-archive by the recipe:
# nothing its archive contains (zlib) may be linked a second time.
set -euo pipefail
work=$1 sce_sys=$2 dist=$3
shift 3
inputs=("$@")
sdk=${PS5_PAYLOAD_SDK:?} vulkan=${PS5_VULKAN:?}
archive=${RADV_ARCHIVE:-$vulkan/.deps/native/radv-release/lib/libvulkan_radeon.ps5.a}
# The owner's local RADV build, when ps5/local/radv_archive.txt names one (e.g. the HDR10 one): RADV_ARCHIVE wins
local_radv="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)/local/radv_archive.txt"
if [[ -z ${RADV_ARCHIVE:-} && -s $local_radv ]]; then
    archive=$(head -n 1 "$local_radv" | tr -d '[:space:]')
    echo "link.sh: RADV from ps5/local/radv_archive.txt: $archive"
fi
export PS5_CLANG=${PS5_CLANG:-$(command -v clang || true)}
tool="$vulkan/build/host/ps5-native-tool"
native="$vulkan/tooling/native"
param="$sce_sys/param.json"
for file in "$archive" "$tool" "$param" "$sdk/bin/prospero-lld" "$vulkan/tools/radv-link.sh" "$vulkan/runtime/libc.prx" \
        "${inputs[@]}"; do
    [[ -e $file ]] || { echo "link.sh: missing $file" >&2; exit 2; }
done
mkdir -p "$work/link/obj" "$work/link/stubs"
cc() { PS5_PAYLOAD_SDK="$sdk" sh "$vulkan/tooling/prospero-clang18" "$@"; }
cc -std=c++20 -O2 -fno-exceptions -fno-rtti -c "$native/app_crt.cpp" -o "$work/link/obj/app_crt.o"
stub() {   # RADV calls AGC, which the SDK has no stubs for: these name its imports
    local library=$1 source=$2
    cc -std=c11 -O2 -fPIC -c "$vulkan/$source" -o "$work/link/obj/${library}_stub.o"
    "$sdk/bin/prospero-lld" --shared -soname "${library}.prx" -o "$work/link/stubs/${library}.so" \
        "$work/link/obj/${library}_stub.o"
}
stub libSceAgc vendor/ps5/sdk/stubs/agc_canary_link_stub.c
stub libSceAgcDriver vendor/ps5/sdk/stubs/agc_driver_canary_link_stub.c
# The game's local stub libraries (git-ignored ps5/local/stubs/<library>.c: the names of a system library's functions
# the payload SDK has no stubs for, imported by the owner's local code): made like AGC's
local_stubs=() local_stub_args=()
local_stub_dir=$(cd -- "$sce_sys/../.." && pwd)/local/stubs
if [[ $(basename -- "$(dirname -- "$sce_sys")") == game && -d $local_stub_dir ]]; then
    for source in "$local_stub_dir"/*.c; do
        [[ -f $source ]] || continue
        library=$(basename -- "$source" .c)
        cc -std=c11 -O2 -fPIC -c "$source" -o "$work/link/obj/${library}_stub.o"  # (.sprx: the system library's file name, as the payload SDK's stubs name theirs)
        "$sdk/bin/prospero-lld" --shared -soname "${library}.sprx" -o "$work/link/stubs/${library}.so" \
            "$work/link/obj/${library}_stub.o"
        local_stubs+=("$work/link/stubs/${library}.so")
        local_stub_args+=(--stub "$work/link/stubs/${library}.so")
        echo "link.sh: local stub library $library"
    done
fi
# shellcheck source=/dev/null
source "$vulkan/tools/radv-link.sh"
radv_link_recipe "$vulkan" "$sdk" "$archive" || exit 2
# The platform layer's localeconv, as the template binds it when the recipe does not
if "$sdk/bin/llvm-nm" --defined-only "$sdk/target/lib/libps5platform.a" 2>/dev/null | grep -q " T ps5_localeconv$" &&
        [[ " ${radv_link_flags[*]} " != *" --defsym=localeconv=ps5_localeconv "* ]]; then
    printf '{\n    local:\n        localeconv;\n};\n' > "$work/link/localeconv-local.map"
    radv_link_flags+=(--defsym=localeconv=ps5_localeconv --version-script "$work/link/localeconv-local.map")
fi
# The libc names ps5/platform/ps5_libc.c defines stay inside the title (it may export no libc name);
# a title that pulls none of them in (the r2vk probe) links too: --undefined-version
{
    printf '{\n    local:\n'
    for name in syscall isatty fork vfork setsid fchown strsignal backtrace_symbols readlinkat pathconf getcwd; do
        printf '        %s;\n' "$name"
    done
    printf '};\n'
} > "$work/link/local.map"
link() {
    "$sdk/bin/prospero-lld" "${radv_linker_script[@]}" --eh-frame-hdr "${radv_link_flags[@]}" "$@" \
        --version-script "$native/app-symbols.map" --version-script "$work/link/local.map" \
        --exclude-libs=ALL --gc-sections --error-limit=0 --undefined-version \
        -e _start -Map="$work/link/title.map" -o "$work/link/llvm-pie.elf" \
        "$work/link/obj/app_crt.o" "${inputs[@]}" \
        "$work/link/stubs/libSceAgc.so" "$work/link/stubs/libSceAgcDriver.so" \
        "${radv_link_inputs[@]}" \
        --as-needed "$sdk"/target/lib/*.so "${local_stubs[@]}"
}
link
# What the modules a title loads export: the SDK's stubs but libkernel_sys's and libScePosixForWebKit's, and AGC's.
for library in "$sdk"/target/lib/*.so "$work/link/stubs/libSceAgc.so" "$work/link/stubs/libSceAgcDriver.so" \
        "${local_stubs[@]}"; do
    case ${library##*/} in libkernel_sys.so | libScePosixForWebKit.so) continue ;; esac
    "$sdk/bin/llvm-nm" -D --defined-only "$library" 2>/dev/null | awk '{ print $NF }'
done | sort -u > "$work/link/exported.txt"
# Weak references nothing defines read as null; the native tool would take each for an import. Bound to 0 (Longshot).
"$sdk/bin/llvm-nm" -D --undefined-only "$work/link/llvm-pie.elf" |
    awk '$1 == "w" || $1 == "v" { sub(/@.*/, "", $2); print $2 }' | sort -u |
    comm -23 - "$work/link/exported.txt" | sed 's/.*/--defsym=&=0/' > "$work/link/weak.rsp"
if [[ -s $work/link/weak.rsp ]]; then
    echo "link.sh: $(wc -l < "$work/link/weak.rsp") weak symbols bound to 0 ($work/link/weak.rsp)"
    link @"$work/link/weak.rsp"
fi
null_imports=$(comm -23 \
    <("$sdk/bin/llvm-nm" -D --undefined-only "$work/link/llvm-pie.elf" | awk '$1 == "U" { sub(/@.*/, "", $2); print $2 }' | sort -u) \
    "$work/link/exported.txt")
if [[ -n $null_imports ]]; then
    echo "link.sh: imports that no module a title loads exports (null at run time): ${null_imports//$'\n'/ }" >&2
    exit 1
fi
"$tool" link --in "$work/link/llvm-pie.elf" --out "$work/eboot.elf.new" \
    --stub-dir "$sdk/target/lib" --stub "$work/link/stubs/libSceAgc.so" \
    --stub "$work/link/stubs/libSceAgcDriver.so" "${local_stub_args[@]}" --module-sdk 0x02000009 \
    --companion-sdk 0x08050001 --file-name eboot.elf
title_id=$(python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))["titleId"])' "$param")
app="$dist/$title_id"
mkdir -p "$app/sce_sys" "$app/sce_module"
"$tool" self --sign --in "$work/eboot.elf.new" --out "$app/eboot.bin" --magic 0x1D3D154F
"$tool" self --inspect --file "$app/eboot.bin" > /dev/null
cp "$param" "$app/sce_sys/param.json"
rm -f "$app/sce_sys/snd0.at9"
for asset in icon0.png pic0.dds pic1.dds snd0.at9; do
    [[ -f $sce_sys/$asset ]] && cp "$sce_sys/$asset" "$app/sce_sys/$asset"
done
overlay=$(cd -- "$sce_sys/../.." && pwd)/menu/sce_sys
if [[ $(basename -- "$(dirname -- "$sce_sys")") == game && -d $overlay ]]; then
    for asset in icon0.png pic0.dds pic1.dds snd0.at9; do
        [[ -f $overlay/$asset ]] && cp "$overlay/$asset" "$app/sce_sys/$asset"
    done
    if [[ -f $overlay/title.txt ]]; then
        python3 - "$app/sce_sys/param.json" "$overlay/title.txt" <<'EOF'
import json, sys
path, title = sys.argv[1], open(sys.argv[2], encoding="utf-8").read().strip()
param = json.load(open(path, encoding="utf-8"))
for language, values in param["localizedParameters"].items():
    if isinstance(values, dict) and "titleName" in values:
        values["titleName"] = title
json.dump(param, open(path, "w", encoding="utf-8"), indent=2, ensure_ascii=False)
EOF
    fi
    echo "link.sh: title art from $overlay ($(cd "$overlay" && echo *))"
fi
# The owner's local param.json values for the game (ps5/local/param_overrides.json, git-ignored: values from the
# official SDK stay out of the repository): its top-level keys replace the title's
local_param="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)/local/param_overrides.json"
if [[ $(basename -- "$(dirname -- "$sce_sys")") == game && -s $local_param ]]; then
    python3 - "$app/sce_sys/param.json" "$local_param" <<'EOF'
import json, sys
path, extra = sys.argv[1], json.load(open(sys.argv[2], encoding="utf-8"))
param = json.load(open(path, encoding="utf-8"))
param.update(extra)
json.dump(param, open(path, "w", encoding="utf-8"), indent=2, ensure_ascii=False)
print("link.sh: param.json values from ps5/local/param_overrides.json: " + ", ".join(sorted(extra)))
EOF
fi
# the game's local-mode trophy set (ps5/tools/ra-trophies.py build; git-ignored): trophy2/, uds/, uds_local.json
trophies=$(cd -- "$sce_sys/../.." && pwd)/trophies/sce_sys
rm -rf "$app/sce_sys/trophy2" "$app/sce_sys/uds" "$app/sce_sys/uds_local.json" "$app/sce_sys/nptitle.dat" "$app/trophies.txt"
if [[ $(basename -- "$(dirname -- "$sce_sys")") == game && -f $trophies/trophy2/trophy00_local.ucp ]]; then
    cp -r "$trophies/trophy2" "$trophies/uds" "$app/sce_sys/"
    cp "$trophies/uds_local.json" "$app/sce_sys/"
    # the NP title file, when there (a credential: kept local, never in the repository)
    [[ -f $trophies/nptitle.dat ]] && cp "$trophies/nptitle.dat" "$app/sce_sys/nptitle.dat"
    [[ -f $trophies/../trophies.txt ]] && cp "$trophies/../trophies.txt" "$app/trophies.txt"  # (the triggers)
    echo "link.sh: trophies from $trophies"
fi
(cd "$vulkan/runtime" && sha256sum --check --strict --quiet libc.prx.sha256)
cp "$vulkan/runtime/libc.prx" "$app/sce_module/libc.prx"
echo "link.sh: $app ($(( $(stat -c %s "$app/eboot.bin") >> 20 )) MB eboot.bin)"
