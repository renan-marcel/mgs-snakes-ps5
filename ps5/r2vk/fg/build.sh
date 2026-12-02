#!/usr/bin/env bash
# r2vk frame generation shaders: GLSL compute -> SPIR-V headers (checked in; rerun after editing a .comp).
#   ps5/r2vk/fg/build.sh        (needs glslangValidator: /usr/bin/glslangValidator on the build machine)
set -euo pipefail
cd "$(dirname "$0")"
for f in *.comp; do
    n=${f%.comp}
    glslangValidator -V --target-env vulkan1.1 --vn "${n}_spv" -o "$n.spv.h" "$f" >/dev/null
    echo "$n.spv.h"
done
