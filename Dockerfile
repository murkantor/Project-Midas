# Three stages, so a change to HOST_UID / HOST_GID (every developer has their
# own) rebuilds only the cheap user layer: the packages and the SDL3 build do
# not depend on it.
#   base  - the distro packages, one apt layer
#   sdl3  - SDL3 built from source + the MinGW development package
#   final - the dev user, with the two SDL3 folders copied into its home
FROM ubuntu:24.04 AS base

ARG DEBIAN_FRONTEND=noninteractive

# One layer, one `apt update` (a later layer installing from an earlier
# layer's package lists breaks as soon as the mirror moves on), lists removed.
# - the toolchain;
# - PC port (Linux x86_64) build dependencies. The game is 64-bit; gcc-multilib
#   stays only for a GE_32BIT=ON GE_HEADLESS A/B build (no i386 multiarch
#   libraries, so no 32-bit SDL here);
# - Windows x64 and x86 cross-build: x86-64 is the release target; i686 stays
#   for the 32-bit A/B build (cmake/mingw-i686.cmake).
RUN echo ">> install distro packages ..." && \
    apt update && \
    apt -y install bash-completion sudo wget make git python3 build-essential \
        cmake gcc-multilib g++-multilib \
        libx11-dev libxext-dev libxrandr-dev libxcursor-dev \
        libxfixes-dev libxi-dev libxss-dev libasound2-dev \
        libudev-dev libgl-dev libdbus-1-dev \
        libwayland-dev libxkbcommon-dev wayland-protocols libdecor-0-dev libegl-dev \
        libshaderc-dev glslang-dev spirv-tools libspirv-cross-c-shared-dev \
        gcc-mingw-w64-x86-64 g++-mingw-w64-x86-64 binutils-mingw-w64-x86-64 \
        gcc-mingw-w64-i686 g++-mingw-w64-i686 binutils-mingw-w64-i686 && \
    rm -rf /var/lib/apt/lists/*

FROM base AS sdl3

ARG SDL3_VERSION=3.4.18
ARG SDL3_SRC_SHA1=847b04b4db4c1f8e4c8f55df90728a62f701adeb
ARG SDL3_MINGW_SHA1=b3ff857db027b77c2e046902a136fa2c42da5283

# built under /home/dev, the prefix it is used from in the final image (the
# install records its prefix)
RUN mkdir -p /home/dev

# Same recipe as CI's SDL3 step (.github/workflows/main.yml): Ubuntu 24.04 has
# no libsdl3-dev, so build it; SDL_DBUS=ON for rtkit thread priority, Wayland
# and libdecor on (dlopen'd, so the library still needs only libc + libm).
RUN echo ">> build SDL3 (x86_64) from source ..." && \
    cd /home/dev && \
    wget -O sdl3-src.tar.gz "https://github.com/libsdl-org/SDL/releases/download/release-${SDL3_VERSION}/SDL3-${SDL3_VERSION}.tar.gz" && \
    echo "${SDL3_SRC_SHA1}  sdl3-src.tar.gz" | sha1sum -c - && \
    mkdir -p sdl3-src && \
    tar -xzf sdl3-src.tar.gz --strip-components=1 -C sdl3-src && \
    cmake -S sdl3-src -B sdl3-build -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_INSTALL_PREFIX=/home/dev/sdl3-linux-x86_64 -DCMAKE_INSTALL_LIBDIR=lib \
        -DSDL_SHARED=ON -DSDL_STATIC=OFF -DSDL_TESTS=OFF -DSDL_TEST_LIBRARY=OFF -DSDL_EXAMPLES=OFF \
        -DSDL_WAYLAND=ON -DSDL_WAYLAND_SHARED=ON -DSDL_WAYLAND_LIBDECOR=ON -DSDL_WAYLAND_LIBDECOR_SHARED=ON \
        -DSDL_IBUS=OFF -DSDL_FCITX=OFF -DSDL_DBUS=ON \
        -DSDL_PULSEAUDIO=OFF -DSDL_PIPEWIRE=OFF -DSDL_JACK=OFF -DSDL_SNDIO=OFF \
        -DSDL_X11=ON -DSDL_OPENGL=ON -DSDL_VULKAN=ON -DSDL_GPU=ON -DSDL_ALSA=ON && \
    grep -q '^DBUS_FOUND:INTERNAL=1' sdl3-build/CMakeCache.txt && \
    grep -rqs '^#define SDL_VIDEO_DRIVER_WAYLAND 1' sdl3-build/include-config-*/build_config/SDL_build_config.h && \
    grep -rqs '^#define HAVE_LIBDECOR_H 1' sdl3-build/include-config-*/build_config/SDL_build_config.h && \
    cmake --build sdl3-build -j$(nproc) && \
    cmake --install sdl3-build && \
    rm -rf sdl3-src sdl3-build sdl3-src.tar.gz

# one package, both targets: x86_64-w64-mingw32/ and i686-w64-mingw32/
RUN echo ">> get SDL3 (Windows, MinGW development package) ..." && \
    cd /home/dev && \
    wget -O sdl3-mingw.tar.gz "https://github.com/libsdl-org/SDL/releases/download/release-${SDL3_VERSION}/SDL3-devel-${SDL3_VERSION}-mingw.tar.gz" && \
    echo "${SDL3_MINGW_SHA1}  sdl3-mingw.tar.gz" | sha1sum -c - && \
    mkdir -p sdl3-mingw && \
    tar -xzf sdl3-mingw.tar.gz -C sdl3-mingw && \
    rm sdl3-mingw.tar.gz

FROM base

ARG HOST_UID=1000
ARG HOST_GID=1000

RUN echo ">> setup workspace ..." &&  \
    echo '%sudo ALL=(ALL) NOPASSWD:ALL' >> /etc/sudoers && \
    if getent passwd "${HOST_UID}" >/dev/null; then \
        userdel -r "$(getent passwd "${HOST_UID}" | cut -d: -f1)" 2>/dev/null || \
        userdel "$(getent passwd "${HOST_UID}" | cut -d: -f1)"; \
    fi && \
    if getent group "${HOST_GID}" >/dev/null; then \
        groupdel "$(getent group "${HOST_GID}" | cut -d: -f1)" 2>/dev/null || true; \
    fi && \
    groupadd -g "${HOST_GID}" dev && \
    useradd -m -s /bin/bash -u "${HOST_UID}" -g "${HOST_GID}" dev && \
    usermod -aG sudo dev
USER dev

COPY --from=sdl3 --chown=${HOST_UID}:${HOST_GID} /home/dev/sdl3-linux-x86_64 /home/dev/sdl3-linux-x86_64
COPY --from=sdl3 --chown=${HOST_UID}:${HOST_GID} /home/dev/sdl3-mingw /home/dev/sdl3-mingw

WORKDIR /home/dev/project

CMD ["/bin/bash"]
