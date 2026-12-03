#!/usr/bin/env bash
# PS5: local stub libraries from the official SDK's, for the system libraries the payload SDK has no stubs for.
#
#   ps5/tools/sdk-stubs.sh [LIBRARY...]     (default: libSceNpUniversalDataSystem libSceNpTrophy2 libSceNpManager)
#
#   PS5_SDK          the official SDK (default /mnt/c/Users/Renan/Desktop/PS5_SDK_11.000): its
#                    target/lib/<library>_stub_weak.a name the library's functions
#   PS5_PAYLOAD_SDK  the payload SDK (its llvm-nm)
#
# Writes ps5/local/stubs/<library>.c: the function names only, as empty functions (link.sh makes a stub library of each,
# like AGC's: the console's own library is what runs). ps5/local/ is git-ignored: nothing from the official SDK, which
# is SIE CONFIDENTIAL, goes in the repository. A library the payload SDK has a stub for is left to it.
set -euo pipefail
root=$(cd -- "$(dirname -- "$0")/../.." && pwd)
sdk=${PS5_SDK:-/mnt/c/Users/Renan/Desktop/PS5_SDK_11.000}
payload=${PS5_PAYLOAD_SDK:-$(cd -- "$root/.." && pwd)/PS5_VulkanTemplate/.deps/native/ps5-payload-sdk}
nm="$payload/bin/llvm-nm"
out="$root/ps5/local/stubs"
mkdir -p "$out"
(( $# )) || set -- libSceNpUniversalDataSystem libSceNpTrophy2 libSceNpManager
for library in "$@"; do
    official="$sdk/target/lib/${library}_stub_weak.a"
    if [[ -f $payload/target/lib/$library.so ]]; then
        echo "sdk-stubs: $library: the payload SDK has it, left alone"
        continue
    fi
    [[ -f $official ]] || { echo "sdk-stubs: $library: no $official" >&2; exit 2; }
    names=$("$nm" -D "$official" | awk '{ print $NF }' | grep -E '^[A-Za-z_][A-Za-z0-9_]*$' | sort -u)
    {
        printf '/* LOCAL ONLY (ps5/tools/sdk-stubs.sh, from the official SDK'"'"'s %s): the library'"'"'s function names\n' \
            "${library}_stub_weak.a"
        printf '   for link.sh'"'"'s stub library; the bodies never run, the console'"'"'s %s.sprx is what gets called. */\n' "$library"
        while read -r name; do printf 'void %s(void) {}\n' "$name"; done <<< "$names"
    } > "$out/$library.c"
    echo "sdk-stubs: $library: $(wc -l <<< "$names") functions -> $out/$library.c"
done
