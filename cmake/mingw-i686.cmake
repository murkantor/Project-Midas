# Cross-compile toolchain: 32-bit Windows PE via MinGW-w64 (from WSL/Docker),
# the A/B partner of cmake/mingw-x86_64.cmake.
# Usage: cmake -B build_win32 -DCMAKE_TOOLCHAIN_FILE=cmake/mingw-i686.cmake
set(CMAKE_SYSTEM_NAME Windows)
set(CMAKE_SYSTEM_PROCESSOR x86)

# i386 everywhere: -m32, the `_` PE symbol prefix, the i686-w64-mingw32 SDL3.
set(GE_32BIT ON CACHE BOOL "32-bit (i386) build with the old -m32 flags" FORCE)

set(CMAKE_C_COMPILER i686-w64-mingw32-gcc)
set(CMAKE_CXX_COMPILER i686-w64-mingw32-g++)
set(CMAKE_RC_COMPILER i686-w64-mingw32-windres)
set(CMAKE_OBJCOPY i686-w64-mingw32-objcopy)

set(CMAKE_FIND_ROOT_PATH /usr/i686-w64-mingw32)
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
