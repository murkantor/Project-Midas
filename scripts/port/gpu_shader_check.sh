#!/bin/bash
# gpu_shader_check.sh <SDL3 install prefix> <out dir> [id files...]
#
# Builds scripts/port/gpu_shader_check.cpp with port/fast3d's shader code
# (gfx_gpu_shaders.cpp, gfx_cc_glsl.cpp, gfx_cc.cpp; static shaderc and
# spirv-cross) and runs it twice over the colour combiner ids in the given
# files (default tools/shaders_base.txt; add the Data/shaders.txt of any run)
# plus every combiner option bit on two synthetic combiners.
# The first run compiles every stage into <out dir>/Data/shadercache, the
# second must load every stage from there. Exit status 0 = all shaders built,
# validated and converted to MSL. GE_CHECK_DEVICE=1 adds a run that creates
# every shader and pipeline on a real SDL_GPU device (for Vulkan on lavapipe:
# VK_ICD_FILENAMES=/usr/share/vulkan/icd.d/lvp_icd.json SDL_GPU_DRIVER=vulkan).
set -eu
R="$(cd "$(dirname "$0")/../.." && pwd)"
SDL="$1"; OUT="$2"; shift 2
[ $# -gt 0 ] || set -- "$R/tools/shaders_base.txt"
LIBDIR=/usr/lib/$(gcc -print-multiarch)
# Debian/Ubuntu's libshaderc_combined.a leaves glslang and SPIRV-Tools out
SHADERC_DEPS=""
for l in glslang SPIRV SPIRV-Tools-opt SPIRV-Tools; do
    if [ -f "$LIBDIR/lib$l.a" ] && ! nm -C "$LIBDIR/libshaderc_combined.a" 2>/dev/null | grep -q " T spvContextCreate"; then
        SHADERC_DEPS="$SHADERC_DEPS $LIBDIR/lib$l.a"
    fi
done
mkdir -p "$OUT"
c++ -std=gnu++20 -O1 -g -Wall -Wextra -DGE_GPU_MSL=1 \
    -I"$R/port/fast3d" -I"$SDL/include" \
    "$R/scripts/port/gpu_shader_check.cpp" "$R/port/fast3d/gfx_gpu_shaders.cpp" \
    "$R/port/fast3d/gfx_cc_glsl.cpp" "$R/port/fast3d/gfx_cc.cpp" \
    -o "$OUT/gpu_shader_check" \
    "$LIBDIR/libshaderc_combined.a" $SHADERC_DEPS \
    "$LIBDIR/libspirv-cross-c.a" "$LIBDIR/libspirv-cross-msl.a" "$LIBDIR/libspirv-cross-glsl.a" \
    "$LIBDIR/libspirv-cross-hlsl.a" "$LIBDIR/libspirv-cross-cpp.a" "$LIBDIR/libspirv-cross-reflect.a" \
    "$LIBDIR/libspirv-cross-util.a" "$LIBDIR/libspirv-cross-core.a" \
    -L"$SDL/lib" -Wl,-rpath,"$SDL/lib" -lSDL3 -lpthread
rm -rf "$OUT/Data" "$OUT/dump1" "$OUT/dump2"
mkdir -p "$OUT/Data" "$OUT/dump1" "$OUT/dump2"
echo "== first run (cold cache)"
"$OUT/gpu_shader_check" --root "$OUT" --dump "$OUT/dump1" --all-opts "$@"
# a real driver: Vulkan (lavapipe in CI) under Xvfb when there is no display
if [ -n "${GE_CHECK_DEVICE:-}" ]; then
    echo "== device run (SDL_GPU_DRIVER=${SDL_GPU_DRIVER:-auto})"
    if [ -z "${DISPLAY:-}" ] && command -v xvfb-run > /dev/null; then
        xvfb-run -a "$OUT/gpu_shader_check" --root "$OUT" --no-val --device --all-opts "$@"
    else
        "$OUT/gpu_shader_check" --root "$OUT" --no-val --device --all-opts "$@"
    fi
fi
echo "== second run (disk cache)"
"$OUT/gpu_shader_check" --root "$OUT" --dump "$OUT/dump2" --no-val --all-opts "$@" | tee "$OUT/second.txt"
# the second run must not compile anything
grep -q "stages compiled 0," "$OUT/second.txt" || { echo "gpu_shader_check: disk cache missed"; exit 1; }
