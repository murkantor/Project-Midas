#!/bin/bash
# Compile-only check of every PC-port translation unit with the CMakeLists
# flags, for a given pointer width and SDL include directory. No link: the
# asset objects need the ROM, which a bare checkout does not have.
#
# Usage: bash scripts/port/compile_check.sh <32|64> <SDL include dir> [outdir]
#   The SDL dir is the one holding SDL.h (SDL2) or SDL3/SDL.h (SDL3); the
#   script adds both -I<dir> and -I<dir>/SDL3 so either layout works.
# Writes per-file logs for failures to <outdir>/logs and a summary line.
set -u
cd "$(dirname "$0")/../.."
BITS=${1:?bits}; SDLINC=${2:?sdl include dir}; OUT=${3:-port_check_$BITS}
rm -rf "$OUT"; mkdir -p "$OUT/logs" "$OUT/generated"
cmake -DSRC="$PWD" -DOUT="$OUT/generated/port_buildinfo.h" -P scripts/port/buildinfo.cmake >/dev/null

COMMON="-m$BITS -msse2 -mfpmath=sse -fno-strict-aliasing -fwrapv -funsigned-char -fno-omit-frame-pointer -O2 -w -c
 -DVERSION_US -DLANG_US -DREFRESH_NTSC -DLEFTOVERDEBUG -DLEFTOVERSPECTRUM -DBUGFIX_R0 -DNONMATCHING -DAVOID_UB -D_LANGUAGE_C -DGE_VIDEO=1
 -I. -Iinclude -Iinclude/ultra64 -Iinclude/PR -Isrc -Isrc/game -Isrc/inflate -Iport/include -Isrc/libultra -I$OUT/generated
 -I$SDLINC -I$SDLINC/SDL3"
CFLAGS="$COMMON -std=gnu11 -ffreestanding -fms-extensions -fcommon"
CXXFLAGS="$COMMON -std=gnu++20"

C_FILES=$(ls src/game/*.c src/*.c port/src/*.c src/libultrare/io/vitbl.c | grep -vE 'src/(boot|tlb_manage|tlb_hardwire|rmon|usb|debug|crash|motor)\.c|port/src/headless_stubs\.c')
C_FILES="$C_FILES $(sed -n 's/^ *\(src\/libultra[a-z]*\/[a-z]*\/[a-z0-9]*\.c\).*/\1/p' CMakeLists.txt)"
CXX_FILES="port/fast3d/gfx_pc.cpp port/fast3d/gfx_cc.cpp port/fast3d/gfx_cc_glsl.cpp port/fast3d/gfx_opengl.cpp $(ls port/fast3d/gfx_sdl*.cpp)"
# The SDL_GPU shader compiler needs shaderc (and spirv-cross for MSL); check it when the headers are present,
# with the same GE_GPU_MSL=1 the CMake build defines so the spirv-cross path is compiled too.
GPU_SHADER_FLAGS=""
if [ -f /usr/include/shaderc/shaderc.h ]; then
  CXX_FILES="$CXX_FILES port/fast3d/gfx_gpu_shaders.cpp"
  [ -f /usr/include/spirv_cross/spirv_cross_c.h ] && GPU_SHADER_FLAGS="-DGE_GPU_MSL=1"
fi

pass=0; fail=0; failed=""
for f in $C_FILES; do
  log="$OUT/logs/$(echo "$f" | tr '/' '_').log"
  if [ "$f" = "port/src/segments.c" ]; then extra="-Wa,-Iassets/images/combined -Wa,-Iassets/music"; else extra=""; fi
  if gcc $CFLAGS $extra "$f" -o /dev/null 2> "$log"; then pass=$((pass+1)); rm -f "$log"; else fail=$((fail+1)); failed="$failed $f"; fi
done
for f in $CXX_FILES; do
  log="$OUT/logs/$(echo "$f" | tr '/' '_').log"
  if [ "$f" = "port/fast3d/gfx_gpu_shaders.cpp" ]; then extra="$GPU_SHADER_FLAGS"; else extra=""; fi
  if g++ $CXXFLAGS $extra "$f" -o /dev/null 2> "$log"; then pass=$((pass+1)); rm -f "$log"; else fail=$((fail+1)); failed="$failed $f"; fi
done
echo "== compile_check $BITS-bit: $pass compiled, $fail failed ==" | tee "$OUT/summary.txt"
for f in $failed; do echo "  FAIL $f: $(grep -m1 'error' "$OUT/logs/$(echo "$f" | tr '/' '_').log" | cut -c1-160)"; done | tee -a "$OUT/summary.txt"
exit $fail
