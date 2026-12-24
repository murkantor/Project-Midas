# Linux build: what differs from Windows, and the traps that live there

Read this before debugging anything that "works on Windows but not Linux",
before touching `port/fast3d/gfx_opengl.cpp`'s shader-text builder, and
before assuming a `#ifndef TARGET_N64` arm is a PC-wide behaviour with no
platform edge.

Written 2026-08-22 from a Linux bring-up session triggered by a user report
of a rendering bug on Linux that `GE_FULLHEIGHT=0 GE_EDGEINSET=1` cured.

## Status of the open item

**UNRESOLVED, awaiting tester data.** A Linux user reported near-total
loss of world geometry in-mission (see "The open report" below), cured by
setting both `GE_FULLHEIGHT=0` and `GE_EDGEINSET=1`. This session did NOT
reproduce it. The leading hypothesis is the main-thread stack size
asymmetry documented below; the test to confirm or kill it is one command
and is listed there.

## Build recipe

The Linux tree is a WSL cross-tree, same shape as `build_win`:

```sh
wsl cmake --build build_linux -j$(nproc)
```

`build_linux/CMakeCache.txt` is configured with `CMAKE_BUILD_TYPE=Release`
and `/usr/bin/cc` (GCC 13.3 on Ubuntu, `-m32`). Run the binary from
`build_linux/` — `midas.ini` lives next to it, the save in `Data/Saves/eeprom.bin`
(next to it too before 2026-10-14; an old one is moved there on first load).

WSLg gives a working `DISPLAY=:0` and a Mesa **llvmpipe** GL 3.0 / GLSL 130
context, which is enough for headless screenshot A/Bs:

```sh
cd build_linux
GE_SKIPINTRO=1 GE_STAGE=dam GE_FRAMES=700 GE_SHOT=600 GE_WINDOW=1998x817 ./ge
```

### Gotcha: do NOT use `GE_NOSLEEP=1` on Linux

`GE_NOSLEEP=1` removes the pump's pacing wait. On Linux this **starves the
game thread completely** — the pump free-spins, `mainproc` never advances
past boot, and the run ends with `gfxtasks=0`, no eeprom line, no
`GE_STAGE direct launch` line, and no screenshots. It looks exactly like a
hang or a dead renderer and it is neither. Leave pacing on for Linux soaks.

## THE ASYMMETRY LIST

These are the only places the two PC targets genuinely diverge. When a bug
is Windows-clean and Linux-broken, start here — not with the game code,
which is identical.

### 1. Main-thread stack size (16 MB vs `ulimit -s`)

The game runs on the **main thread**. `osCreateThread`
(`port/src/libultra_shim.c:158`) is state-only — nothing runs the emulated
N64 threads, so every recursive room/portal walk happens on the process's
main stack.

`CMakeLists.txt`:

```cmake
if(WIN32)
    ... -Wl,--stack,16777216)      # 16 MB, explicit
    # "the Dam stage load crashed with an EMPTY stderr - an AV the SEH
    #  handler couldn't report, the signature of stack exhaustion
    #  (recursive room/portal walks + PC frame bloat vs the 1MB PE default)"
else()
    add_link_options(-m32 -no-pie) # nothing - whatever ulimit -s gives
endif()
```

Windows got 16 MB **specifically because the recursive room/portal walk
blew the default**. The Linux arm has no equivalent: it inherits
`ulimit -s`, normally 8 MB, and a Steam/gamescope session may differ again.

This matters because anything that **enlarges the room-culling / portal
clip rect** deepens that walk. Both overscan knobs do exactly that.

### 2. ELF global symbol interposition (Linux only; PE has no equivalent)

The executable defines its own copies of libc symbols. Intersecting
`nm --defined-only ge` with `libc.so.6`:

```
atexit isalpha isdigit isspace sprintf strcat strcmp strcpy
strncmp strncpy strtol toupper
```

On Linux these are global `T` symbols in the executable, so under ELF
resolution rules they **override glibc for every shared library in the
process** — SDL3, libGL, PulseAudio, and Mesa's GLSL compiler all get
GoldenEye's N64 decomp versions of `isdigit`, `strcmp`, `strtol` and
friends. On Windows/PE there is no interposition: each DLL binds its own
CRT, so the identical source is inert.

`sprintf` is the one already known to be dangerous — `src/sprintf.c`
returns `written - 1` by original-game quirk. That is why
`gfx_opengl.cpp` defines the `f3d_sprintf` wrapper at all.

Not yet addressed. A `-Wl,-Bsymbolic` or a version script on the Linux
link would contain it. Treat any Linux-only misbehaviour inside SDL or the
GL driver as a suspect for this.

### 3. 32-bit stack addresses sit at the top of the address space

Linux i386 puts the main stack at ~`0xFFFF_xxxx`. Windows 32-bit PE user
space tops out at `0x7FFF_FFFF` and the image base is pinned to
`0x10000000`. **Any pointer arithmetic that adds a large constant to a
stack address wraps on Linux and not on Windows.**

This bit us for real — see the shader-text bug below.

On the 64-bit build (default since the SDL3/x64 migration,
`docs/port/sdl3-x64-migration.md` 1.4) this asymmetry is gone and a
stricter rule replaces it: everything a display list or a `u32` pointer
field can reference is pinned inside `[0x10000000, 0x80000000)`, the "DL
window". `pcsched.c` places the memp arena (hint `0x20000000`), the high
arena (`0x30000000` and up) and every `portAllocHigh`/`portAllocHighDedicated`
block (the ROM image among them) with `mmap(hint, MAP_FIXED_NOREPLACE)`,
falls back to `MAP_32BIT` when a hint is taken, and **exits** if the result
is still outside the window (Windows x64 walks `VirtualAlloc` hints upward
inside the window, then its region scan, then exits the same way). The
arena lines in the log say where each landed:

```
ge: memp arena: 64 MB at 0x20000000..0x24000000 (base 0x20000000 size 0x4000000)
ge: portAllocHigh: 64 MB arena at 0x30000000..0x34000000 (base 0x30000000 size 0x4000000)
ge: portAllocHigh: dedicated 12288 KB at 0x50000000..0x50c00000
ge: romdata: ROM mapped at 0x50000000..0x50c00000 (base 0x50000000 size 0xC00000)
```

`grep -i 'arena\|portAllocHigh\|romdata.*map'` on a run log must show only
addresses inside the window. The exe image is pinned by the link
(`-no-pie -Wl,-Ttext-segment=0x10000000`), and no `malloc` result may reach
a display list: the 64-bit glibc heap and the stack sit above 4 GB. The
`_FILE_OFFSET_BITS 64` defines in the port files are no-ops on 64-bit and
stay for the 32-bit build (`GE_32BIT=ON`), which keeps the old
">= 0x10000000 and settle for the rest" behaviour.

### 4. Compile flags

`build_linux` is a Release configure (`-O3 -DNDEBUG` prefix); `build_win`
is configured with no build type. Both end with `-Og`, which wins, so the
optimisation level matches — but `NDEBUG` is defined only on Linux. Float
codegen is identical (`-msse2 -mfpmath=sse` on both, C and C++).

## FIXED THIS SESSION: `f3d_sprintf` corrupted every shader on Linux

`port/fast3d/gfx_opengl.cpp:33`. The wrapper passed a **fake buffer size**:

```c
int n = vsnprintf(dst, 0x10000, fmt, ap);   /* dst is vs_buf[2048]/fs_buf[8192] */
```

Combined with asymmetry 3, `dst + 0x10000` wraps the 32-bit address space
and glibc silently drops the **last character of every formatted chunk**
while still returning the untruncated length. Proven in-process, same call,
two destinations:

```
heap  (0x0baa0030): 23 76 ... 31 33 30 0a 00   "#version 130\n"   OK
stack (0xffffad04): 23 76 ... 31 33 30 00      "#version 130"     newline gone
```

Most lost newlines are survivable — GLSL is not line-based, so
`INPUT vec3 aInput1;OUTPUT vec3 vInput1;` still parses. The fatal one is
the `#version` line: a preprocessor directive **requires** its newline, and
what replaces it is a NUL, which terminates the source for the compiler
even though `glShaderSource` was given the full length. Result:

```
ge: FATAL: Vertex shader compilation failed:
0:1(13): error: syntax error, unexpected end of file
```

Column 13 is the NUL. Every shader fails; nothing renders; the process
dies at the first draw.

**Fix:** format into a bounded 1 KB scratch buffer with a truthful size,
then `memcpy` into `dst`. No call-site changes (all 19 go through the
`#define sprintf f3d_sprintf`). Compile-verified and runtime-verified —
Dam renders correctly after the change.

### How it was found (reusable recipe)

The failure was invisible in normal runs because the fatal message
interleaved away and the run still hit its `GE_FRAMES` limit with
`gfxtasks=0`. It surfaced under gdb, because the breakpoint on the pump let
the game thread run far enough to submit a draw:

```sh
cd build_linux
gdb -batch -ex "set pagination off" -ex "break portPumpEvents" \
    -ex run -ex "ignore 1 200" -ex continue \
    -ex "thread apply all bt 20" ./ge
```

`ptrace_scope` blocks `gdb -p` attach in WSL, so **run under gdb rather
than attaching**. Breaking at `gfx_opengl.cpp:560` (`vs_buf[vs_len] = 0`)
and doing `x/200cb vs_buf` is what exposed the embedded NULs; calling
`f3d_sprintf` and `snprintf` from the gdb prompt with the same format, once
into a stack address and once into `malloc`'d memory, is what proved the
address dependence.

## The open report

A Linux user, in-mission, at a ~2.44:1 window:

- The entire frame is flat dark maroon with one thin corner-to-corner
  diagonal hairline. HUD ammo renders correctly. 60 fps / 60 tps.
- Title bar: `draws 10`, `gl12.9`.
- Cured only by setting **both** `GE_FULLHEIGHT=0` **and**
  `GE_EDGEINSET=1`. Neither alone is enough.

**Read the title bar carefully.** `draws` is draw_triangles *batches per
frame* and `gl` is ms spent inside `gfx_run`. 12.9 ms for 10 batches is
enormous — this is **a handful of gigantic triangles with massive
overdraw**, not an empty scene. Geometry is being blown up or garbaged, not
culled away. The hairline is one triangle's edge.

### What was ruled out

- **Not platform-conditional code.** `portFullHeightActive()`
  (`src/game/bondview2.c:8616`) and the edge-gutter arm (`src/game/bg.c:5649`)
  are plain `#ifndef TARGET_N64` — live in the Windows build too. The only
  platform `#ifdef` anywhere in the viewport-to-scissor path is an SDL DPI
  hint at `gfx_sdl3.cpp:90` (SDL2 days; SDL3 is always DPI aware, the hint is gone).
- **Not reproducible here.** With the shader fix in, this WSL/llvmpipe
  Linux build renders Dam correctly with **both features on**, at 640x480
  and at 1998x817. The A/B confirms the knobs were live: with them off the
  overscan bands come back.

### Leading hypothesis

Both knobs enlarge the room-culling / portal clip rect — full-height adds
20 rows (220 -> 240 at uly 0), the edge fix adds 1 px on every side. That
deepens the recursive portal descent, which runs on the main stack, which
is the one thing Windows explicitly bought 16 MB of and Linux did not
(asymmetry 1). "Both knobs required" fits: neither alone crosses the line.

**The test, in one command:**

```sh
ulimit -s 65536 && ./ge      # knobs left at default
```

If that cures it, the fix belongs on the Linux link/rlimit side, not in
backing out the viewport work.

### Data still needed from the tester

1. `ulimit -s` on that machine, and whether `ulimit -s 65536` cures it.
2. Which level, and whether it is wrong from the very first frame of the
   mission.
3. The startup line
   `ge: gfx: window moved to display 0 ... renderer="..." vendor="..."`
   — GPU and driver.
4. Distro / glibc version.

## Honest limits

- Everything about `f3d_sprintf` is proven by direct in-process
  observation and re-verified by a rendered Dam frame.
- The stack-size hypothesis for the open report is **reasoning from the
  code plus the Windows commit's own stated history**, not an observation.
  It has not been reproduced or measured. Do not close the report on it
  without the `ulimit` result.
- The interposition list (asymmetry 2) is measured (`nm` intersection) but
  no bug has yet been traced to it.

## Steam Deck: low power (2026-10-31)

Options > Display > Video > Renderer > **Power Preset: Low Power** (also on the watch)
sets the values that cost the most power. It stores nothing itself
(`[session]`, port_options.c `sPowerPreset`); the values are ordinary options
and the row reads Custom once any of them changes.

| Key | Low Power | Why |
| --- | --- | --- |
| `n64_aa` | 0 | Classic Mode forces 4x MSAA |
| `maxfps` | 60 | Also sets the tick rate: the default 120 runs the sim twice per 60 Hz frame |
| `vsync` | 1 | Paced by the swap; the 60 Hz limiter's last stretch spins (`SDL_DelayPrecise`) |
| `render_thread` | 0 | One core less awake |
| `room_cache` | 2 | Far fewer draw calls (gpu-retained-cache.md: Dam 244 to 147, Cradle 429 to 90) |
| `low_res` | 480 | 480-line 3D render: the GPU fill at low clocks |
| `msaa` | 1 | Off |
| `filtering` | bilinear | Free in hardware |
| `anisotropy` | 0 | |

Renderer: the SDL_GPU build (Vulkan on RADV) should cost less CPU per draw
than OpenGL, which is what matters at a 3 to 4 W TDP, but nobody has measured
it on a Deck yet. A/B it with `renderer=gl` vs `renderer=gpu` at the same TDP
limit and compare the `ge: stats:` lines (gl ms, idle %). Line Mode and N64 AA
do not work on SDL_GPU.
