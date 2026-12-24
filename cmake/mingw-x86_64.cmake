# Cross-compile toolchain: 64-bit Windows PE via MinGW-w64 (from WSL/Docker).
# Usage: cmake -B build_win -DCMAKE_TOOLCHAIN_FILE=cmake/mingw-x86_64.cmake
# SDL3 comes from the mingw devel package's x86_64-w64-mingw32 folder
# (CMakeLists.txt SDL3_MINGW_ROOT); x86-64 PE has no `_` symbol prefix.
set(CMAKE_SYSTEM_NAME Windows)
set(CMAKE_SYSTEM_PROCESSOR AMD64)

set(CMAKE_C_COMPILER x86_64-w64-mingw32-gcc)
set(CMAKE_CXX_COMPILER x86_64-w64-mingw32-g++)
set(CMAKE_RC_COMPILER x86_64-w64-mingw32-windres)
set(CMAKE_OBJCOPY x86_64-w64-mingw32-objcopy)

set(CMAKE_FIND_ROOT_PATH /usr/x86_64-w64-mingw32)
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
