#!/bin/sh
# The SDL_GPU renderer's shader libraries for the Windows (MinGW) build:
# shaderc (with glslang, SPIRV-Tools, SPIRV-Headers) and spirv-cross, static,
# cross-compiled with the same toolchain as the game (docs/port/sdl-gpu-renderer.md).
#
#   sh scripts/port/build_gpu_mingw.sh [x86_64|i686] [install dir]
#
# Installs to third_party/gpu-mingw/<triple> by default, where CMakeLists.txt
# looks for it; any other folder goes in -DGE_GPU_MINGW_ROOT=<folder>.
# Needs git, python3, cmake, ninja and the mingw-w64 cross compilers. Takes a
# few minutes; the result is only rebuilt when it is deleted.
set -e

ARCH=${1:-x86_64}
TRIPLE=$ARCH-w64-mingw32
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
PREFIX=${2:-$ROOT/third_party/gpu-mingw/$TRIPLE}
SHADERC_TAG=${SHADERC_TAG:-v2025.3}
SPVC_TAG=${SPVC_TAG:-vulkan-sdk-1.4.321.0}
WORK=${WORK:-$HOME/gpu-mingw-src}
TOOLCHAIN=$ROOT/cmake/mingw-$ARCH.cmake

if [ -f "$PREFIX/lib/libshaderc_combined.a" ] && [ -f "$PREFIX/lib/libspirv-cross-c.a" ]; then
    echo "gpu-mingw: already built in $PREFIX"
    exit 0
fi
mkdir -p "$WORK"
cd "$WORK"

[ -d shaderc ] || git clone -q --depth 1 -b "$SHADERC_TAG" https://github.com/google/shaderc.git shaderc
# shaderc pins its glslang / SPIRV-Tools / SPIRV-Headers commits in DEPS
(cd shaderc && python3 utils/git-sync-deps)
[ -d SPIRV-Cross ] || git clone -q --depth 1 -b "$SPVC_TAG" https://github.com/KhronosGroup/SPIRV-Cross.git SPIRV-Cross

cmake -S shaderc -B build-shaderc-$ARCH -G Ninja \
    -DCMAKE_TOOLCHAIN_FILE="$TOOLCHAIN" -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_INSTALL_PREFIX="$PREFIX" -DCMAKE_INSTALL_LIBDIR=lib \
    -DSHADERC_SKIP_TESTS=ON -DSHADERC_SKIP_EXAMPLES=ON -DSHADERC_SKIP_COPYRIGHT_CHECK=ON \
    -DSHADERC_ENABLE_SHARED_CRT=OFF -DSPIRV_SKIP_EXECUTABLES=ON -DSPIRV_SKIP_TESTS=ON \
    -DSPIRV_TOOLS_BUILD_STATIC=ON -DENABLE_GLSLANG_BINARIES=OFF -DENABLE_CTEST=OFF \
    -DBUILD_SHARED_LIBS=OFF -DBUILD_TESTING=OFF
cmake --build build-shaderc-$ARCH --target shaderc_combined
mkdir -p "$PREFIX/lib" "$PREFIX/include"
cp build-shaderc-$ARCH/libshaderc/libshaderc_combined.a "$PREFIX/lib/"
cp -r shaderc/libshaderc/include/shaderc "$PREFIX/include/"

cmake -S SPIRV-Cross -B build-spvc-$ARCH -G Ninja \
    -DCMAKE_TOOLCHAIN_FILE="$TOOLCHAIN" -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_INSTALL_PREFIX="$PREFIX" -DCMAKE_INSTALL_LIBDIR=lib \
    -DSPIRV_CROSS_SHARED=OFF -DSPIRV_CROSS_STATIC=ON -DSPIRV_CROSS_CLI=OFF \
    -DSPIRV_CROSS_ENABLE_TESTS=OFF
cmake --build build-spvc-$ARCH
cmake --install build-spvc-$ARCH > /dev/null

echo "gpu-mingw: shaderc $SHADERC_TAG + spirv-cross $SPVC_TAG installed in $PREFIX"
ls "$PREFIX/lib"
