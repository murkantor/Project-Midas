# 64-bit, SDL3, gyro, multi-mouse and threaded audio: the migration sweep

Written 2026-10-30 as a static code walk of the tree at `bc5f525`
(murkantor: "sweep and document how to convert the game to a fully 64 bit
exe, and converting all instances of SDL2 to SDL3 ... adding basically all
features like Gyro, multiple MnK for multiplayer, and graphics along with any
easy SDL3 optimizations. Also, document threading Audio to lower latency as
much as possible"). It began as a plan; the sections marked done or "as
built" have since landed, been built at both widths and run under the gate
recipes (1.5, 5.5), while the rest is still the static walk: every "today"
claim is a file:line in the tree, every "SDL3" claim is from the SDL 3.2
API, and every estimate is marked as one. Read it before starting any of
the five pieces of work, and keep it current as they land.

Companions: [PORT-PLAN.md](PORT-PLAN.md) (decision D2 made the port 32-bit,
phase 7 is the 64-bit phase), [ge-obstacle-inventory.md](ge-obstacle-inventory.md)
section 5 (the pointer hazards that D2 defused),
[tick-rate-binding.md](tick-rate-binding.md) (what may run per tick vs per
field, which the gyro and audio sections obey),
[optimisation-inventory.md](optimisation-inventory.md) (the measurement
harness), [input-and-display.md](input-and-display.md) and
[per-device-settings.md](per-device-settings.md) (the input model the
multi-mouse work extends), [linux-build-notes.md](linux-build-notes.md).

## 0. Summary and recommended order

The five pieces are more independent than they look, and the order matters:

| # | Piece | Depends on | Size (estimate) | Section |
|---|---|---|---|---|
| 1 | Threaded audio | nothing (works on SDL2's queue API too) | 2 to 3 days, one file plus a lock in two more | 5 |
| 2 | SDL2 to SDL3 | nothing | 4 to 6 days; ~380 distinct symbols, 5 files, 3 of them rewrites in places | 2 |
| 3 | Gyro | 2 is nicer, not required (SDL 2.0.14 already has sensors) | 2 to 3 days | 3.1 |
| 4 | Multiple mice and keyboards | 2 (SDL2 has no per-device IDs) | 4 to 6 days, touches the player-1 contract in 6 places | 3.2 |
| 5 | 64-bit exe | nothing, but do it last: it is the only piece that can change game behaviour | 1 to 2 weeks for the "pinned" route (section 1.4), months for the full PD route | 1 |

Do not combine 2 and 5 in one change. SDL3 is a port-layer rewrite that must
be pixel- and input-identical; 64-bit is a game-code contract change. Each
needs its own bisectable history and its own soak.

Two facts drive the whole document:

- **The port is 32-bit on purpose** (PORT-PLAN D2). Pointers are stored in
  `u32`/`s32` words in ~730 places in the game code, display lists carry host
  pointers in 32-bit words, and fast3d tells a host pointer from an N64
  segment word by its value (`port/include/port_hostptr.h`: host pointers are
  at or above `0x10000000`). Section 1 is about keeping those contracts true
  in a 64-bit process rather than removing them.
- **SDL is confined to five files.** `port/src/input_pc.c` (1027 `SDL_`
  tokens), `port/src/video.c` (511), `port/fast3d/gfx_sdl2.cpp` (231; now
  `gfx_sdl3.cpp`, which also owns the per-player windows of 2026-10-30 -
  input-and-display.md "Player Windows", not planned here),
  `port/src/audio_pc.c` (54) and `port/src/raphnet.c` (27). Four more files
  have one or two mentions each (`gfx_opengl.cpp`, `gfx_pc.cpp`,
  `hitchlog.c`, `port_options.c`, `front.c`). About 700 of the tokens are
  `SDL_strcasecmp`/`SDL_atoi`/`SDL_snprintf`/`SDL_strlcpy` and friends, which
  SDL3 kept unchanged. The real SDL3 work is maybe 400 call sites.

Regenerate the symbol inventory any time with:

```bash
grep -rahoE "SDL_[A-Za-z0-9_]+" port src include tools --include='*.c' --include='*.cpp' --include='*.h' --include='*.hpp' --include='*.inl' | sort | uniq -c | sort -rn
```

(`-a` matters: `gfx_sdl2.cpp` has a non-UTF-8 byte and grep otherwise skips it as binary.)

## 1. A fully 64-bit executable

### 1.1 What "32-bit" is load-bearing for today

Everything below works only because `sizeof(void *) == 4`:

1. **Pointers in 32-bit words.** `ge-obstacle-inventory.md` counted ~730
   pointer/integer casts in 26+ game files. Today's counts of the raw cast
   tokens: `src/game` has 495 `(u32)` and 1110 `(s32)` casts, `src` 65 and
   58, `port/src` 174 and 130 (not all of them on pointers). Structural
   examples that are not "just a cast":
   - `src/game/rsp.c:28-36`: the RDP output buffer pointers are declared `s32`.
   - `src/bondtypes.h:598`: an animation's `address` is `s32`, and
     `src/game/model.c:5887` tests `anim->address & 0x80000000` to mean
     "in RAM, not ROM".
   - `src/game/bg.h:24` `BG_SEG_TO_PTR`: `(u32)base + (u32)off + 0xF1000000`,
     deliberate 32-bit wraparound, plus the three `0xf1000000u` sites at
     `bg.c:2993/3088/3178` that turn a pointer back into a file offset.
   - `port/src/port_textures.c:346`, `romdata.c:930/937`,
     `romfile_setup.c:295`, `romfile_stan.c:77/84`, `romfile_model.c:419`,
     `gunfire.c:7834`: 21 sites that write a host pointer into a `u32` field
     with `(u32)(uintptr_t)`. The ROM-file passes rebase N64 file offsets into
     host pointers **inside the 4-byte slots the N64 image has for them**
     (`romfile_stan.c:77`: `put32(data + 4, (u32)(uintptr_t)(data + first))`).
2. **Display-list words are host pointers.** `include/PR/gbi.h:1729-1731`
   declares `Gwords { uintptr_t w0, w1; }`, so on a 64-bit build `sizeof(Gfx)`
   silently becomes 16. Everything that walks or sizes a display list by
   bytes assumes 8: `src/debugmenu.c:358` (`dynGetFreeGfx(gdl) - 256 *
   sizeof(Gfx)`), `src/game/objecthandler_2.c:56-63`, `bg.c:4446`
   (`((u32 *)tcmd)[1]`), the hand-assembled `G_TRI4` at `model.c:5278`, and
   every display list that comes off the ROM (models, backgrounds) in 8-byte
   big-endian form and is executed after a byteswap, in place.
3. **fast3d resolves segment words by value.** `port/fast3d/gfx_pc.cpp:7038`
   `seg_addr()`: a word that fails `PORT_IS_HOST_ADDR` (below `0x10000000`)
   with top byte 1..15 is a segment reference, anything else is a raw host
   pointer. The whole address-space layout is arranged around it: the Windows
   image is rebased to `0x10000000` (`CMakeLists.txt` link options), the
   memp arena is pinned at `0x20000000` (`port/src/pcsched.c:386`), the high
   arena at `0x30000000` and up (`pcsched.c:162`), the ROM image is mapped
   high (`romdata.c` header, `portAllocHighDedicated`), and `main.c:808-820`
   reserves both arenas at boot before anything else can take those ranges.
4. **Compiled-in assets reproduce the N64 file layout byte for byte.**
   `CMakeLists.txt` "Compiled-in assets": each asset TU is compiled with
   `-fno-toplevel-reorder -malign-data=abi` so that `.data` is the N64 file
   image, and `load_object_fill_header` finds `Textures`/`RootNode` by offset
   arithmetic. That is only true with 4-byte pointers. With
   `GE_ROMDATA_FALLBACK=OFF` (the default) only three inline-texture menu
   models still come from this route (`PlegalpageZ`, `PnintendologoZ`,
   `PgoldeneyelogoZ`, `PORT_ASSET_KEEP_SYMS`) plus the loose
   `assets/oddtextures.c`, `rarewarelogo.c` and `font_dl.c`.
5. **Platform code written for i386.** `port/src/main.c:129-220` and
   `:284-420`: the SEH crash handler reads `ctx->Eip/Ebp/Esp`, walks the EBP
   chain and calls `StackWalk64(IMAGE_FILE_MACHINE_I386, ...)`.
   `ASSET_SYM_PREFIX` is `_` on Windows (i386 PE decorates C symbols; x86-64
   PE does not). `CMakeLists.txt` has `-m32` in four places (compile options,
   both link option branches, `ASSET_C_FLAGS`); the Dockerfile and CI install
   i386 multiarch and build a `-m32` SDL2; `cmake/mingw-i686.cmake` is the
   only toolchain file; `package_release.ps1` ships an i386 `libSDL2`.
   `_FILE_OFFSET_BITS 64` is defined in four port files for the 32-bit
   `stat()` EOVERFLOW case.
6. **`s32` sign tricks.** `src/game/image.c:2741` notes a host pointer can be
   above `0x80000000` and read negative as `s32`; on 32-bit Linux the stack
   is up there (`linux-build-notes.md` asymmetry 3). Any pointer stored in an
   `s32` and compared with `<` is only safe below 2 GB.

What is **not** a problem: `OSMesg` is `void *` (`include/PR/os.h:83`), so
message passing is pointer-width clean; `include/platform_info.h` already
defines `IS_64_BIT` from `UINTPTR_MAX`; `ultratypes.h` already pulls
`stddef.h`/`stdint.h` on non-N64; the gbi macros already cast through
`uintptr_t`; `-mfpmath=sse` is the x86-64 default so the "SSE scalar floats
like the N64 FPU" rule (`CMakeLists.txt` comment) holds for free; the game
code uses `s32`/`u32` typedefs almost everywhere (9 bare `long`s in
`src`/`src/game`, worth a look because `long` is 32-bit on Win64 and 64-bit
on Linux x64); the only inline asm in the PC build is `.incbin` data
(`segments.c`, `ramrom_data.c`, `ucode_dl_stubs.c`), which assembles the same
on x86-64.

### 1.2 Two ways to be 64-bit

**Route A, the Perfect Dark way** (PORT-PLAN phase 7): widen every pointer
slot. PD did ~2800 `uintptr_t` edits, doubled `Gfx` to 16 bytes with a
`GFX_SIZE_MULTIPLIER`, and wrote a load-time preprocess that converts every
ROM structure with pointer fields into a host-width copy (their
`preprocess*.c` files, `DOUBLE_SIZE_ON_64_BIT` for allocations). For GE that
means rewriting the `romfile_*` passes to emit host structs instead of fixing
up the N64 image in place, expanding every ROM display list to 16-byte `Gfx`
on load, and touching all of `bg.c`, `model.c`, `rsp.c`, `audi.c`,
`propobj.c`, `gun.c`, `image.c`, `tex.c`, `music.c` (the "worst subsystems"
list in the obstacle inventory). Months, and every edit is a chance to change
behaviour in a game whose selling point is matching the original.

**Route B, a 64-bit process with the game's memory pinned below 2 GB.** The
process, the code, the C runtime, the renderer, SDL and the OS APIs are all
64-bit (the user's request: no WOW64, no 32-bit driver stack, no 2 GB
address-space ceiling for the GL driver, which is the cause of the
`bug-triage-2026-08.md:1095` NVIDIA failure class). The game's own data,
everything a display list or a `u32` field can point at, is placed in
`[0x10000000, 0x80000000)` so that every existing 32-bit pointer word stays a
valid truncation of the real pointer. `Gfx` stays 8 bytes. No game-code
contract changes. This is what a careful engineer does first, and it is what
section 1.4 spells out. Route A can follow later, one subsystem at a time,
because Route B leaves the code exactly where it is.

Route B is "fully 64-bit" in every sense that matters to a player or a driver.
It is not "pointer-clean"; it keeps the port's existing rule ("host pointers
are 32-bit words at or above `0x10000000`") and adds "and below `0x80000000`".

### 1.3 What breaks on a plain `-m64` build, by file

Harvest the real list with a compile sweep (the harness exists:
`scripts/port/compile_sweep.sh`), on x86-64 with these added to
`add_compile_options` just for the sweep:

```bash
-Werror=pointer-to-int-cast -Werror=int-to-pointer-cast -Wconversion
```

Expected classes, from the walk:

| Class | Where | Route B fix |
|---|---|---|
| `uintptr_t` display-list words (Gfx becomes 16 bytes) | `include/PR/gbi.h:1729` | PC build: `Gwords { uint32_t w0, w1; }`, macros cast `(uint32_t)(uintptr_t)`; `seg_addr` takes `uint32_t`; add `_Static_assert(sizeof(Gfx) == 8)` |
| host pointer written into a `u32` slot | the 21 `(u32)(uintptr_t)` sites | unchanged, guaranteed by pinning; add a debug assert `PORT_IS_HOST_ADDR32(p)` at each |
| pointer read back from a `u32`/`s32` | `(void *)(uintptr_t)word` style, hundreds of sites | unchanged: zero-extension of a pinned pointer is the pointer |
| `s32` holders compared or sign-tested | `rsp.c:28`, `bondtypes.h:598`, `image.c:2741` | unchanged, guaranteed by the 2 GB ceiling |
| `BG_SEG_TO_PTR` wraparound | `bg.h:24`, `bg.c:2993/3088/3178` | `(u32)` arithmetic then widen: `(void *)(uintptr_t)(u32)(...)`; correct because base is pinned |
| structs laid over ROM data with pointer fields | `s_room_info`, `s_bound_info`, `ModelRoData`, setup records | unchanged under Route B; the slots hold truncated pointers that zero-extend correctly |
| propdefs the game links through a different struct | `PROPDEF_WATCH_MENU_OBJECTIVE_TEXT` (`setup_objective_text`), `OBJECTIVE_ENTER_ROOM` (`criteria_roomentered`), `OBJECTIVE_DEPOSIT_OBJECT_IN_ROOM` (`criteria_deposit`) | the layout generator only knew the setup-record structs, so these kept their N64 stride and objective.c's `next` link (8 bytes, at a wider offset) overwrote the next record's header; Dam's stream starts with five objective texts, so no guard, prop or objective loaded. `kSetupHostLayout` now maps them with layouts taken from `offsetof`/`sizeof` of the game's own structs (`romfile_setup.c`) |
| N64 byte/word offsets, strides and word copies on the PC path | found 2026-10-31 after the first x64 test pass: `gunfire.c` ModelRenderData word templates (first-person gun, watch item/controller, casings) and THROWMTX/THROWPOS offsets into `struct player`; `glass2.c` spark colour `[0x28]`; `chraction.c` `act_ubytes.padding[45]` (gopos speed), `act_bytes.padding[84]` read through a weapon prop (weaponIsOneHanded), `act_init.padding[0x13]`, `((f32*)firingtable)[12..17]`; `bondview2.c` cuff Switches stride `<< 2`; `initobjects.c` safe-item `next` written as `ObjectRecord.prop`; `stan.c` ladder `outFlags[1]` (locus `count`); `bondview.h` hand `s32 field_A48` sound handle slot (clobbered the full-auto re-trigger time) | all by field name / `sizeof` under `#ifndef TARGET_N64`. The build compiles with `-w`, which hides the incompatible-pointer warnings that flag part of this family; an audit compile without it (incompatible-pointer-types, int-conversion) is the first check after any width-sensitive change |
| model rwdata (host structs, not ROM data) | `ModelRwData_DisplayList_CollisionRecord`, `ModelRwData_HeadPlaceholderRecord`, `initunk_005520.c` spare slots | the records hold real 8-byte pointers, so `numRecords` (words of `sizeof`) grows; the spare-slot rwdata lengths scale by `sizeof(void *) / 4`, else a model made outside a level reset (the gun-barrel Bond, credits cast, mid-mission guard spawns) gets no slot and NULL |
| compiled-in SEG assets (layout contract) | the 3 kept menu models | serve them from the ROM like everything else, or `.incbin` the N64 file bytes (as `segments.c` does for the image bank) and run them through the model pass; drop `GE_ROMDATA_FALLBACK` on x64 |
| C-runtime heap reaching a display list | `port_textures.c:346` (external BMP textures, already flagged in `menu-overhaul-review-2.md` item on `texLoadSlot`) | allocate from `portAllocHigh` (the review's own suggested fix) |
| crash handler | `main.c` SEH block | `Rip/Rbp/Rsp`, `IMAGE_FILE_MACHINE_AMD64`; the frame-pointer chain walk still works with `-fno-omit-frame-pointer` |
| symbol prefix for objcopy'd assets | `CMakeLists.txt ASSET_SYM_PREFIX` | `""` on x86-64 PE; `port/include/asmsym.h` already does this via `__USER_LABEL_PREFIX__` |
| `-m32` | `CMakeLists.txt` x4, Dockerfile, CI, `mingw-i686.cmake` | new `cmake/mingw-x86_64.cmake`, drop multiarch |
| `long` in game code | 9 sites | check each; `s32`/`s64` as appropriate |

### 1.4 Route B recipe: pinning the game below 2 GB

The set of memory that can be referenced from a 32-bit word ("DL memory"):

- the memp arena (`portGetMempArena`, 64 MB, hint `0x20000000`)
- the high arena (`portAllocHighReserve`, hints `0x30000000 + n * 0x10000000`) and `portAllocHigh`/`portAllocHighDedicated` (hints from `0x50000000`)
- the ROM image (`portAllocHighDedicated`)
- model display-list copies (`objecthandler_2.c:56`, already `portAllocHigh`)
- the exe image itself: static display lists (`assets/font_dl.c`), `sTextPatches[].text`, `oddtextures.c`, the crosshair `copy` in `gunfire.c:7834`, every `static Gfx` in game code
- anything malloc'd that reaches a DL: today only the external-texture blob (move it)

Per platform:

**Windows x64 (MinGW-w64).** `VirtualAlloc` honours an explicit base, so the
existing hints keep working unchanged. Link with
`-Wl,--image-base=0x10000000 -Wl,--disable-dynamicbase` (both valid for
PE32+; keep `--disable-dynamicbase` or the loader may put the image above 4 GB).
The MSVCRT heap lives wherever Windows puts it, usually above 4 GB with
high-entropy ASLR, which is exactly why no `malloc` result may reach a
display list. Keep `-Wl,--stack,16777216`. Replace the dbghelp block as in
the table above. Toolchain: `x86_64-w64-mingw32-gcc`, package
`gcc-mingw-w64-x86-64`.

**Linux x86-64.** Keep `-no-pie` (the asset objects are `-fno-pic`; on x86-64
that means `R_X86_64_32` relocations, which a non-PIE link with the default
small code model accepts as long as the image stays below 2 GB). Set the
image base explicitly: `-Wl,-Ttext-segment=0x10000000`. Without it the
default base is `0x400000`, and an image bigger than 12 MB crosses
`0x01000000`, whose top byte is segment 1, which `lv.c:1109` installs every
frame. The brk heap starts after `.bss`, so small `malloc`s land below 2 GB
by accident; do not rely on it. For the arenas use the hints with
`MAP_FIXED_NOREPLACE`, and `MAP_32BIT` as the fallback (it restricts to the
low 2 GB). The 32-bit `_FILE_OFFSET_BITS` defines become no-ops; leave them.

**Both.** Extend `port_hostptr.h`:

```c
#define PORT_IS_HOST_ADDR(v)   ((uintptr_t)(v) >= 0x10000000u && (uintptr_t)(v) < 0x80000000u)
```

and make `portGetMempArena`, `portAllocHighReserve`, `portAllocHigh`,
`portAllocHighDedicated` and the ROM mapping **fail loudly** (log and exit)
when the result is not inside that window, instead of today's "settle for
wherever Windows puts it" (`pcsched.c:391`). Add a debug-build check in
`seg_addr` that every resolved host pointer is inside the window. Add the
`_Static_assert(sizeof(Gfx) == 8, ...)` next to the `Gwords` change.

Build-system changes, concretely:

1. `CMakeLists.txt`: remove `-m32` from `add_compile_options`, both
   `add_link_options` branches and `ASSET_C_FLAGS`; `-msse2 -mfpmath=sse`
   stay (harmless, and they document intent); `ASSET_SYM_PREFIX` = `""` for
   x86-64 PE; `GE_ROMDATA_FALLBACK` forced OFF when `CMAKE_SIZEOF_VOID_P` is 8
   with a `message(FATAL_ERROR)` otherwise; the three kept models move to the
   ROM route.
2. `cmake/mingw-x86_64.cmake` next to the i686 one.
3. `Dockerfile` / `.github/workflows/main.yml`: drop `dpkg --add-architecture
   i386` and every `:i386` package; install `gcc-mingw-w64-x86-64`; build SDL
   without the `-m32` flags; Windows SDL devel package subfolder
   `x86_64-w64-mingw32`. The i386 `libglib2.0-dev` breakage that forced the
   from-source SDL build goes away; Ubuntu 24.04 still has no SDL3 package
   so the from-source step stays, just without `-m32`.
4. `scripts/port/package_release.ps1`: the deck bundle's whole reason for a
   self-built SDL (SteamOS lacks 32-bit `libdecor`, `libsamplerate`,
   wayland libs) disappears on 64-bit; keep bundling a self-built SDL with
   `RUNPATH $ORIGIN` anyway so the glibc floor stays the only floor. Keep
   both 32-bit and 64-bit artifacts for one release so testers can A/B.
5. `readme.md` "Building" and `linux-build-notes.md`.

Status (2026-10-30, build system): done as listed, behind `GE_32BIT`
(default OFF; `cmake/mingw-i686.cmake` forces it ON) which restores every
`-m32`/i386 behaviour. 64-bit link options: Linux `-no-pie
-Wl,-Ttext-segment=0x10000000`, Windows `--image-base=0x10000000
--disable-dynamicbase --stack,16777216`; `ASSET_C_FLAGS` keep
`-fno-toplevel-reorder -malign-data=abi -fno-pic` without `-m32`;
`GE_ROMDATA_FALLBACK=ON` without `GE_32BIT` is a configure error. The three
inline-texture menu models (`PlegalpageZ`, `PnintendologoZ`,
`PgoldeneyelogoZ`) are no longer kept in the exe: `PORT_ASSET_KEEP_SYMS` is
empty and the model converter serves them from the ROM too
(`romfile_model.c` handles the inline segment-5 textures), so no asset TU is
laid out with the N64 file format on 64-bit. The loose assets are
layout-clean on 64-bit (`font_dl.c`, `oddtextures.c`: `Gfx` and
`sImageTableEntry` have no pointer-sized fields). `GBI_PTRWORD`'s
pointer-to-`uint32_t` narrowing is not a constant expression for GCC, so the
static `Gfx` initializers that name a symbol (`rarewarelogo.c`
`gsSPVertex`/`gsDPSetTextureImage`, `src/debugmenu.c` `gsDPLoadTextureBlock`)
write `PORT_DLPTR(sym)`, which is 0 on 64-bit, and the pointer words are
filled in at runtime (`portRarewareLogoFixPtrs`, `portStaticDlFixup` in
`debugmenu.c`) before the lists are drawn; the CI keeps one 32-bit job
(`build-windows-x86`) and `package_release.ps1` ships both widths.

### 1.5 Proving it

Route B changes no game code, so the proof is "identical behaviour":

- `GE_HEADLESS` + `GE_SANITIZE` on x86-64 is a **real** ASan build for the first
  time (today's 32-bit ASan build has no 32-bit SDL, hence headless-only;
  on x64 a `GE_VIDEO=ON` ASan build with the distro's SDL is possible).
  Run the 14 attract demos (`ramrom_data.c`) and a `GE_MPDRIVE` soak under it.
- Input recordings (`port/src/inputrec.c`, `GE_INPUTREC`/`GE_INPUTPLAY` with
  `portInputRecCheck` position checks) replayed on the 32-bit and 64-bit
  builds must diverge nowhere.
- `GE_SHOT` screenshots of the same frames from both builds, diffed.
- The `ge_direct.log` arena lines (`ge: portAllocHigh: ... arena at %p`)
  must show the pinned ranges on every tester machine, including one with
  the Steam overlay injected (the reason `main.c:808` reserves at boot).

### 1.6 Host-layout records on 64-bit (done 2026-10-30)

The 1.3 row "structs laid over ROM data with pointer fields: unchanged under
Route B" only holds for slots declared `u32`/`s32`. The game declares real
pointer members in its overlay structs, so a 64-bit build lays them out
differently from the N64 image (a `ModelNode` is 48 bytes, an `ObjectRecord`
144, a `stagesetup` 80). The ROM-file passes keep producing the N64 layout (=
the 32-bit build's), and the 64-bit build copies every such record into a
pinned host-layout block (`port_widen.h`, `port/src/romfile_widen.c`):

- `scripts/port/gen_layout64.py` derives the 32-bit to 64-bit byte maps from
  the compiler's DWARF (`port/generated/layout64.h`, committed; regenerate
  after editing a listed struct). A pointer's 4 bytes land in the low half
  of its slot, which zero-extends exactly because of the 2 GB ceiling.
- Models (`romfileModelWiden`): nodes, rodata records, OP05/OP07 child
  tables and the Switches table are rebuilt with their references resolved;
  vertices, display lists, point usage and textures stay in the image, so the
  DL words' segment-5 offsets keep resolving. `Vertex.LinkedTo` and
  `CollisionRelatedNode` stay 4-byte slots (a Vertex overlays Vtx).
- Setups (`romfileSetupWiden`): header, pads, boundpads, waypoints,
  waygroups, paths, ailists, name tables, the propdef stream and the intro
  records; the lists, strings and AI streams stay in the image.
  `sizepropdef` takes its 64-bit strides from the same table
  (`romfileSetupHostWords`); `prop.c` treats the result like a compiled-in
  setup (`g_portSetupWidened`).
- bg: the room and portal tables are rebuilt and the header words point at
  the copies (`BG_SEG_TO_PTR` passes real pointers through); stan: a host
  `StanPrefixRecord`.
- Blocks are keyed by file and reused on reload, so stage reloads do not grow
  the high arena.

The same class of bug lives in the game's own memory, wherever an N64 byte
size stood in for `sizeof`: the `Model`-shaped slot structs
(`objecthandler.h`), the Models embedded in `struct player` by raw offset
(`handmodel`, `watchmodel`, `model`+`bodyrwdata` in `bondview.h`), the
rwdata word indexing (`MODEL_RWDATA_SLOT`), the player/model/InvItem
allocations, the music sequence table and the audio update pool
(`synthesizer.c`). All are fixed under `#ifndef TARGET_N64` so the N64 text
stays. A `GE_VIDEO=ON GE_SANITIZE=ON` 64-bit build runs Dam clean.

### 1.7 Later: Route A pieces that are worth it on their own

Once the port is 64-bit, these can be done one at a time and each is a
contained PR: replace `anim->address & 0x80000000` with a flag
(`model.c:5887`); turn `rsp.c`'s `s32` buffer globals into pointers; make the
`romfile_*` passes emit host structs for one asset class (setups are the
best first candidate because `romfile_setup.c` already resolves one
pointer and the kind tables are generated). Widening `Gfx` is the last step
and only pays off if a backend wants 64-bit DL words; none does.

## 2. SDL2 to SDL3

Status (2026-10-30): built. The tree is SDL3 only (`gfx_sdl3.cpp`, the CI
pins `SDL3_VERSION`, `compile_check.sh` takes the SDL3 include dir); the
`gfx_sdl2.cpp` line numbers and "today" claims below describe the SDL2 tree
at `bc5f525` and are kept as the record of what changed. Not done from the
proof list in 2.4: the on-hardware passes (Windows fullscreen variants, two
monitors, 150% DPI, Wayland, the Steam overlay) - this tree was built and
run headless on X11 only.

### 2.1 Method

1. Pin a version in CI the way `SDL2_VERSION` is pinned today (`main.yml`
   `env:`); SDL 3.2 is the stable series, take the newest 3.2.x point
   release. The release assets have the same shape: a source tarball and
   `SDL3-devel-<ver>-mingw.tar.gz` with `i686-w64-mingw32` and
   `x86_64-w64-mingw32` folders (`SDL3.dll`, `libSDL3.dll.a`).
2. Run SDL's own rename scripts first (they ship in the SDL3 source tree):

   ```bash
   python3 sdl3-src/build-scripts/rename_symbols.py --all-symbols port/src/input_pc.c port/src/video.c port/src/audio_pc.c port/src/raphnet.c port/fast3d/gfx_sdl2.cpp port/fast3d/gfx_opengl.cpp port/fast3d/gfx_pc.cpp
   ```

   plus `rename_macros.py` for the `SDL_VERSION_ATLEAST` and hint names. That
   does the ~300 mechanical renames. What is left is semantics, listed in 2.3.
3. Rename `gfx_sdl2.cpp` to `gfx_sdl3.cpp` (the `FAST3D_SRC` list and the
   `hitchlog.c:8` comment are the only references).
4. `#include <SDL.h>` becomes `#include <SDL3/SDL.h>`; `raphnet.c` keeps its
   "no SDL.h on Windows" rule (its include block explains why).
5. CMake: `SDL2_MINGW_ROOT`/`SDL2_LINUX_ROOT` become `SDL3_*`; the Windows
   link line becomes `${SDL3_ROOT}/lib/libSDL3.dll.a` and the POST_BUILD copy
   becomes `SDL3.dll`; Linux links `SDL3`. The extra Windows system libs
   (`winmm setupapi hid version ole32 oleaut32 imm32 gdi32`) are still what
   the DLL import library needs. `SDL2main` was never linked (`main()` lives
   in `main.c`, which does not include SDL), so nothing changes there.
6. Strings and docs: `readme.md` (acknowledgements, the `SDL2.dll` and
   `libsdl2-2.0-0:i386` lines), `package_release.ps1` (`SDL2.dll`,
   `libSDL2-2.0.so.0`), `tools/THIRD_PARTY_NOTICES.txt`, `Dockerfile`, CI,
   `linux-build-notes.md`, and the `gamecontrollerdb.txt` note: SDL3 reads
   SDL2-format mapping lines, so the community file keeps working.

The safety net: `sdl2-compat` (the SDL2 ABI implemented over SDL3) lets the
**unchanged** SDL2 binary run on an SDL3 runtime. It is a good first
experiment for the audio and window backends (does the game behave the same
on SDL3's WASAPI/PipeWire and Wayland paths?) and costs nothing. It does not
give the game any SDL3 API, so it is a test, not the migration.

### 2.2 Inventory by file

| File | `SDL_` tokens | What it uses | Migration shape |
|---|---|---|---|
| `port/src/input_pc.c` | 1027 | game controller + joystick + hidapi detection, event watch, mouse capture and relative motion, keyboard state for the assign picker, hints | mostly mechanical; two real rewrites (device index to instance ID, bindings) |
| `port/src/video.c` | 511 | keyboard state, scancode names, text input, quit event, render thread (mutex/cond/thread), ticks | mechanical plus `bool *` key arrays and window-scoped text input |
| `port/fast3d/gfx_sdl2.cpp` | 231 | window, GL context, displays and modes, fullscreen variants, event loop, atomics, performance counter, icon | rewrite of the display/fullscreen half; the rest mechanical |
| `port/src/audio_pc.c` | 54 | `SDL_OpenAudioDevice` + `SDL_QueueAudio` + `SDL_GetQueuedAudioSize`, driver fallback loop, `SDL_RWops` file probe, env | rewrite around `SDL_AudioStream`; section 5 does it properly |
| `port/src/raphnet.c` | 27 | `SDL_hid_*`, `SDL_CreateThread` on non-Windows | near zero: all names exist in SDL3 |
| `gfx_opengl.cpp` | 6 | `SDL_GL_GetProcAddress`, `SDL_GL_GetAttribute`, `SDL_GetError` | types only |
| `gfx_pc.cpp`, `hitchlog.c`, `port_options.c`, `front.c` | 1 each | comments | none |

### 2.3 The semantic changes, by area

Everything here is in this tree; the SDL3 side is from `docs/README-migration.md`
in the SDL3 source.

**Return values and types.** `SDL_Init`, `SDL_InitSubSystem`, `SDL_SetHint`,
`SDL_PushEvent`, `SDL_SetWindowFullscreen`, `SDL_GL_SetSwapInterval`,
`SDL_RumbleGamepad` and most other "0 on success" calls now return `bool`
(true on success). Every `!= 0` / `== 0` test on them inverts
(`input_pc.c:2136/2194/3136/3379/8804/8817`, `audio_pc.c:728/750`,
`gfx_sdl2.cpp:290`, ...). `SDL_bool`/`SDL_TRUE`/`SDL_FALSE` are gone.
`SDL_GetTicks` returns `Uint64`: the `(u32)` subtractions at `video.c:1916`
and the `s32` tick compare at `audio_pc.c:1066` keep working, and the
49.7-day wrap class (G229) disappears. `SDL_GetKeyboardState` returns
`const bool *`, so `sHeldOverKeys`, `sFiltKeys`, `s_TextStartHeld`,
`s_BindCapPrev` (`video.c:1892/1893/2378/3683`) and `s_Assign.keyBase`
(`input_pc.c:6760`) change type; `SDL_NUM_SCANCODES` is `SDL_SCANCODE_COUNT`
(22 sites, also `BIND_MOUSE_BASE` at `video.c:1728`, which is what midas.ini
mouse-button binds are offset from, so the on-disk numbers do not change
only if the new constant has the same value; it does, 512, but assert it).

**Events** (`gfx_sdl2.cpp:634-730`, `input_pc.c:1889-1950`,
`video.c:2550`). `SDL_QUIT` is `SDL_EVENT_QUIT`; `SDL_KEYDOWN` is
`SDL_EVENT_KEY_DOWN` with `event.key.scancode`/`.key`/`.mod` directly (no
`keysym`); `SDL_TEXTINPUT` is `SDL_EVENT_TEXT_INPUT` and `event.text.text` is
a `const char *` owned by SDL, not a fixed array; `SDL_MOUSEWHEEL` is
`SDL_EVENT_MOUSE_WHEEL` with float `wheel.y`; `SDL_WINDOWEVENT` with
`event.window.event` subtypes is replaced by one event type per subtype
(`SDL_EVENT_WINDOW_MOVED`, `_DISPLAY_CHANGED`, `_PIXEL_SIZE_CHANGED` for the
drawable size the `SIZE_CHANGED` arm reads at `:709`, `_CLOSE_REQUESTED`,
`_FOCUS_GAINED/LOST`). `SDL_JOYDEVICEADDED.which` was a device **index** in
SDL2 and is an instance ID in SDL3 (removal already was), so the hotplug arm
at `input_pc.c:1899` stops translating. The event-watch callback returns
`bool`. `SDL_TOUCH_MOUSEID` keeps its name.

**Keyboard and text.** `SDL_StartTextInput`, `SDL_StopTextInput` and
`SDL_TextInputActive` take the window (`video.c:2437/2461/2476/2517/4962`;
`gfx_sdl_get_window()` already exists for this). `SDL_GetKeyFromScancode`
takes a modifier state and a `key_event` flag.

**Mouse** (`input_pc.c:8340-8700`). `SDL_GetMouseState` and
`SDL_GetRelativeMouseState` take `float *`; the port's `s_MouseVX`, `dx/dy`
and the park/warp logic are `int`, so accumulate in float and round once,
or the sub-pixel part is lost (SDL3 raw input on Windows reports whole
counts anyway). `SDL_SetRelativeMouseMode(on)` is
`SDL_SetWindowRelativeMouseMode(window, on)` and
`SDL_GetRelativeMouseMode` is `SDL_GetWindowRelativeMouseMode(window)`.
`SDL_ShowCursor(SDL_ENABLE/DISABLE)` is `SDL_ShowCursor()`/`SDL_HideCursor()`.
`SDL_WarpMouseInWindow` takes floats. `SDL_BUTTON(n)` is `SDL_BUTTON_MASK(n)`
(`video.c:1935`). `SDL_HINT_MOUSE_RELATIVE_MODE_WARP` (`input_pc.c:2123`) no
longer exists: SDL3 relative mode is raw input where the platform has it
and warp otherwise, which is the behaviour the hint was forcing.
`SDL_HINT_MOUSE_RELATIVE_SYSTEM_SCALE` still exists.

**Gamepads** (`input_pc.c` throughout). The `SDL_GameController*` family is
`SDL_Gamepad*`; `SDL_INIT_GAMECONTROLLER` is `SDL_INIT_GAMEPAD`. The two
rewrites:

1. *Device enumeration by index is gone.* `SDL_NumJoysticks` (14 sites),
   `SDL_JoystickNameForIndex` (6), `SDL_JoystickGetDeviceGUID` (12),
   `SDL_JoystickGetDeviceInstanceID` (11), `SDL_JoystickGetDeviceVendor/
   Product/Type`, `SDL_IsGameController(index)`, `SDL_GameControllerOpen(index)`
   and `SDL_JoystickOpen(index)` all become instance-ID calls:
   `SDL_GetJoysticks(&count)` returns an array (free with `SDL_free`), then
   `SDL_GetJoystickNameForID`, `SDL_GetJoystickGUIDForID`,
   `SDL_GetJoystickVendorForID`, `SDL_GetJoystickProductForID`,
   `SDL_GetJoystickTypeForID`, `SDL_IsGamepad(id)`, `SDL_OpenGamepad(id)`,
   `SDL_OpenJoystick(id)`. `inputAssignSlotsEx`, the `GE_LISTPADS` probe
   (`:2180`), `inputPinPresent`, `inputDeviceIsRaphnetClass` (`:663-688`) and
   the launcher probes all loop over indices today; make one helper that
   returns the ID array and convert the loops. `SDL_JoystickGetGUIDString`
   is `SDL_GUIDToString`; `SDL_GetJoystickGUIDInfo` keeps its name (the
   `SDL_VERSION_ATLEAST(2, 26, 0)` guard at `:8810` goes away).
2. *Bindings.* `SDL_GameControllerGetBindForButton`/`ForAxis` (13 + 7 sites:
   `:2375`, `:2403 DEF_BTN`, `:2492`, `:2518`, `:2753`, `:2816`, `:2978`) and
   `SDL_GameControllerButtonBind` are removed. `SDL_GetGamepadBindings(gp,
   &count)` returns the whole table once (`SDL_GamepadBinding` with
   `input_type` / `output_type` and the same button/axis/hat union). Fetch it
   once per pad open, index it by output button and axis, and point
   `inputBindToken` at that. This is where the built-in layout seeding
   (`inputDefaultTokens`, `gamecontrollerdefault.txt`) lives, so test it
   with the N64-class pads the layouts file names (NSO N64, 8BitDo 64,
   ModRetro M64), a DualSense and an Xbox pad.

Also: `SDL_CONTROLLER_BUTTON_A/B/X/Y` are `SDL_GAMEPAD_BUTTON_SOUTH/EAST/
WEST/NORTH` (positional; the `use_button_labels` hint is gone and
`SDL_GetGamepadButtonLabel` answers what the glyph is). The ini and layout
tokens stay `a`/`b`/`x`/`y`; map them once in `inputBindToken` and
`SDL_GetGamepadStringForButton` (which returns `"a"` for SOUTH, matching the
mapping-string vocabulary). `TRIGGERLEFT/RIGHT` are `LEFT_TRIGGER/
RIGHT_TRIGGER`; `PADDLE1..4` are `RIGHT_PADDLE1`, `LEFT_PADDLE1`,
`RIGHT_PADDLE2`, `LEFT_PADDLE2`. `SDL_GameControllerHasRumble`/
`SDL_JoystickHasRumble` become property reads
(`SDL_PROP_GAMEPAD_CAP_RUMBLE_BOOLEAN`); `SDL_GameControllerRumble` is
`SDL_RumbleGamepad`. `SDL_GameControllerMapping` is `SDL_GetGamepadMapping`
(still `SDL_free`). `SDL_GameControllerAddMappingsFromRW(SDL_RWFromConstMem(...), 1)`
(`:2083`) is `SDL_AddGamepadMappingsFromIO(SDL_IOFromConstMem(...), true)`;
`SDL_RWFromFile`/`SDL_RWclose` in `audio_pc.c:666` are `SDL_IOFromFile`/
`SDL_CloseIO`. Hints: `SDL_HINT_DIRECTINPUT_ENABLED` is
`SDL_HINT_JOYSTICK_DIRECTINPUT`; `HIDAPI`, `RAWINPUT`, `WGI`,
`XINPUT_ENABLED`, `JOYSTICK_ALLOW_BACKGROUND_EVENTS` keep their names, so
`inputBackendHints()` (`:2008`) survives with one rename. The Steam-overlay
WGI rule (F67) still applies: SDL3's WGI backend is still only there for
trigger rumble.

**Window and display** (`gfx_sdl2.cpp`). This is the part worth rewriting
rather than patching, because SDL3 removed the thing the file works around.
`SDL_CreateWindow(title, w, h, flags)` has no position arguments; position
goes through `SDL_CreateWindowWithProperties` (`SDL_PROP_WINDOW_CREATE_X/Y_NUMBER`)
or `SDL_SetWindowPosition` before `SDL_ShowWindow` (the window is created
`SDL_WINDOW_HIDDEN` already, `:328`). Display indices are `SDL_DisplayID`s:
`SDL_GetDisplays(&n)`, `SDL_GetDisplayForWindow`, `SDL_GetDisplayBounds(id)`,
`SDL_GetDisplayUsableBounds(id)`, `SDL_GetDisplayName(id)`,
`SDL_GetFullscreenDisplayModes(id, &n)` (replaces `GetNumDisplayModes` +
`GetDisplayMode`), `SDL_GetCurrentDisplayMode(id)` and
`SDL_GetDesktopDisplayMode(id)` return pointers,
`SDL_GetClosestFullscreenDisplayMode(id, w, h, hz, include_hdr, &mode)`.
`refresh_rate` is a float. **IDs are not stable across runs**, so the
`window_display` key in midas.ini `[display]` (`saved_display`, `:46`) must
be rewritten as the index into the `SDL_GetDisplays()` array (ordering is
stable enough) or the display name; keep reading the old integer as an
index. `SDL_GetDisplayDPI` is gone: `SDL_GetDisplayContentScale(id)` /
`SDL_GetWindowDisplayScale`. `SDL_WINDOW_ALLOW_HIGHDPI` is
`SDL_WINDOW_HIGH_PIXEL_DENSITY`; `SDL_GL_GetDrawableSize` is
`SDL_GetWindowSizeInPixels`; `SDL_HINT_VIDEO_HIGHDPI_DISABLED` and
`SDL_HINT_WINDOWS_DPI_AWARENESS` (`:277-285`) are gone because SDL3 is
always per-monitor DPI aware on Windows, which changes what
`window_width`/`window_height` mean on a 125% or 150% desktop: verify the
saved geometry round-trips on such a display before shipping.

Fullscreen: `SDL_WINDOW_FULLSCREEN_DESKTOP` is gone. `SDL_SetWindowFullscreen(win, true)`
plus `SDL_SetWindowFullscreenMode(win, NULL)` is borderless-desktop
fullscreen, and `SDL_SetWindowFullscreenMode(win, &mode)` is exclusive. The
port's own "borderless window that takes the display bounds" emulation
(`:35-40`, `:137-230`, `GE_BORDERLESS_EXACT`) exists because SDL2's desktop
fullscreen made a topmost popup on Windows; try SDL3's native path first and
keep the emulation behind the env knob until a Windows tester with two
monitors says it is no longer needed. The three-way ini value (`windowed |
fullscreen | exclusive`, `port_options.c:89`) maps cleanly.

`SDL_CreateRGBSurfaceFrom` (icon, `:430`) is
`SDL_CreateSurfaceFrom(w, h, SDL_PIXELFORMAT_RGBA32, pixels, pitch)` and
`SDL_FreeSurface` is `SDL_DestroySurface`. `SDL_GL_GetSwapInterval(&i)`
returns the value through a pointer (`:1053`); `SDL_GL_DeleteContext` is
`SDL_GL_DestroyContext`; `SDL_GL_GetProcAddress` returns
`SDL_FunctionPointer` (cast at `gfx_opengl.cpp:1438`). `SDL_WINDOWPOS_CENTERED_DISPLAY`
takes an ID. The unused `static SDL_Renderer *renderer` (`:26`) goes.

**Threads and atomics** (`video.c:5074-5300`, `gfx_sdl2.cpp:612-632`,
`raphnet.c:659/876`). `SDL_mutex` is `SDL_Mutex`, `SDL_cond` is
`SDL_Condition` with `SDL_CreateCondition`/`SDL_WaitCondition`/
`SDL_WaitConditionTimeout` (returns `bool`)/`SDL_SignalCondition`;
`SDL_LockMutex` returns void; `SDL_ThreadID()` is `SDL_GetCurrentThreadID()`;
`SDL_CreateThread(fn, name, data)` is unchanged. `SDL_atomic_t` is
`SDL_AtomicInt` with `SDL_AddAtomicInt`/`SDL_SetAtomicInt`; `SDL_AtomicLock`
on an `SDL_SpinLock` is `SDL_LockSpinlock`. The render thread's design
(`PortRtTask` slot, three conditions, `portRenderThreadFollowTick`) needs no
change.

**Audio** (`audio_pc.c:714-850`, `:1036-1200`). `SDL_AudioSpec` is
`{format, channels, freq}`: no `samples`, no callback. The device period is
requested with the hint `SDL_HINT_AUDIO_DEVICE_SAMPLE_FRAMES` ("256" today).
`AUDIO_S16SYS` is `SDL_AUDIO_S16`. The queue API is the stream API:
`SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, NULL, NULL)`
returns an `SDL_AudioStream *` bound to the device, paused;
`SDL_ResumeAudioStreamDevice(stream)` replaces `SDL_PauseAudioDevice(dev, 0)`;
`SDL_PutAudioStreamData(stream, buf, bytes)` replaces `SDL_QueueAudio`;
`SDL_GetAudioStreamQueued(stream)` replaces `SDL_GetQueuedAudioSize` (bytes
in the stream's **source** format, so the byte arithmetic in
`portAudioTrim`/`portAudioStalled`/`PORT_AUDIO_TARGET` stays in 22050 Hz
S16 stereo units however the device is opened). SDL3 resamples inside the
stream, so the device can run at its native rate (48000) with no change to
the synth's 22050 output rate (`alSynConfig outputRate`, `audi.c:344`
`g_FrameSize` math depends on it). The driver fallback loop
(`portAudioOpenAnyDriver`, `:714`) used `SDL_AudioInit(name)`/`SDL_AudioQuit`,
which are gone: set `SDL_HINT_AUDIO_DRIVER` to the name, then
`SDL_InitSubSystem(SDL_INIT_AUDIO)`, and `SDL_QuitSubSystem` between tries.
`SDL_GetNumAudioDevices`/`SDL_GetAudioDeviceName(i, 0)` (`:841-843`) are
`SDL_GetAudioPlaybackDevices(&n)` + `SDL_GetAudioDeviceName(id)`. The
"device stalled, reopen" logic (`portAudioStalled`, `s_AudioReopens`) shrinks:
SDL3 migrates a stream on the default device to the new default when the old
one goes away and posts `SDL_EVENT_AUDIO_DEVICE_REMOVED`; keep the stall
detector as a watchdog, drop the manual reopen first (so a sink that hangs
while still enumerated is no longer recovered: the watchdog clears the stream
and runs the mixer by the clock for the rest of the session). `SDL_setenv` (the
PipeWire module path shim, `:686-701`) is `SDL_setenv_unsafe`. Section 5
replaces this whole file's pacing, so do the SDL3 rename as a thin step and
the threading as the real change, or do them together if the thread lands
first on SDL2.

**hidapi** (`raphnet.c:250-352`). `SDL_hid_init`, `SDL_hid_enumerate`,
`SDL_hid_open_path`, `SDL_hid_get_feature_report`,
`SDL_hid_send_feature_report`, `SDL_hid_close`, `SDL_hid_free_enumeration`
all exist with the same names and signatures; `SDL_hid_open_path` loses its
second argument. The `SDL_VERSION_ATLEAST(2, 0, 18)` arm is the only one left.

**Version guards.** The eight `SDL_VERSION_ATLEAST(2, x, y)` sites
(`input_pc.c:717/819/826/2462/4089/8810/8943`, `raphnet.c:251`) all become
unconditional.

### 2.4 Order of work and proof

1. Build glue and `gfx_sdl3.cpp` (window, GL, events, time). Prove: the
   title screen, every fullscreen mode on Windows and Linux (X11 and Wayland),
   saved window geometry round-trip, two monitors, 150% DPI.
2. `video.c`: key arrays, text input, quit, render thread. Prove: the tilde
   console, name entry, every bind in `midas_ini_help.txt` including mouse
   buttons and wheel, `render_thread=1` at `tickhz=120`.
3. `input_pc.c`: hotplug (`inputLogSlots` table in the log), the four-slot
   assignment with two pads plus keyboard, layouts seeded for the pads named
   in `gamecontrollerdefault.txt`, raphnet RAW path (`GE_LISTPADS`, the
   launcher probes), rumble, the Steam overlay WGI case.
4. `audio_pc.c` thin rename (or section 5).
5. Input recordings replayed on the SDL2 and SDL3 builds must match
   (`portInputRecCheck`). Screenshots must match.

## 3. New SDL3 features

### 3.1 Gyro aiming

Status (2026-10-30): built as written up in input-and-display.md "Gyro
aiming" and per-device-settings.md "Gyro keys". Differences from the design
below: the `padN_gyro*` keys live in midas.ini, and only player 1's pad
record carries them (slots 2-4 keep theirs in midas.ini for the run, the
per-device-settings.md rule); `padN_gyro_space` takes `yaw` and `local`
only, `player` space is not built (it needs the accelerometer gravity
filter) and falls back to `yaw` with a log line. Not done: player space,
the smoothing window for the lowest rates, flick stick, a menu page (ini /
console `set` only). Untested on a real pad.

The API is the same in SDL 2.0.14+ and SDL3 apart from names, so this does not
wait for section 2. SDL3 names: `SDL_GamepadHasSensor(gp, SDL_SENSOR_GYRO)`,
`SDL_SetGamepadSensorEnabled(gp, SDL_SENSOR_GYRO, true)`,
`SDL_GetGamepadSensorDataRate`, `SDL_GetGamepadSensorData(gp, SDL_SENSOR_GYRO,
float[3], 3)` (rad/s, x = pitch, y = yaw, z = roll in SDL's frame), and the
event `SDL_EVENT_GAMEPAD_SENSOR_UPDATE` with `gsensor.data[3]` and
`gsensor.sensor_timestamp` in nanoseconds. Joy-Con pairs expose
`SDL_SENSOR_GYRO_L/R`. Coverage comes from SDL's hidapi drivers: DualShock 4,
DualSense, Switch Pro and Joy-Cons; nothing on Xbox pads. The port's
`[input] hidapi=1` default (`input_pc.c:1992`) is what makes that possible;
`SDL_HINT_JOYSTICK_ENHANCED_REPORTS` (SDL3) must be on for DualSense gyro
over Bluetooth.

Where it plugs in: the mouse-direct path. `bondview2.c:6487-6505` already
takes a per-tick yaw/pitch delta in **degrees** (`portInputMouseLookDeltaDeg`
into `g_portMouseYawDeg`/`g_portMousePitchDeg`) and, in aim mode, the
crosshair scale at `:9008`. A gyro is the same thing: integrate angular rate
into degrees per tick and add it to those two numbers. Nothing in the game
side needs to know it is a gyro.

Design, per pad slot (`padN_*` keys in the pad's `.gedevice` record,
`per-device-settings.md`):

- `padN_gyro = off | always | aim | hold` (`hold` = while a chosen button is
  down, the Switch-style "gyro button"), `padN_gyro_sens_x/y` (degrees of
  camera per degree of controller, 1.0 to 4.0 typical), `padN_gyro_invert_y`,
  `padN_gyro_space = yaw | local | player` (JoyShockMapper's three
  conventions: Y-axis only; local yaw+roll; "player space" which combines
  yaw and roll by the controller's gravity vector from `SDL_SENSOR_ACCEL`).
  Start with `yaw` and `local`; `player` needs the accelerometer filter.
- Calibration: average the rate over the first second the pad is still
  (rate magnitude below a threshold), store the bias in the device record,
  and re-zero on a bind ("recenter gyro").
- Deadzone on the rate (small, 1 to 2 deg/s) and a smoothing window only
  for the lowest rates; never on fast motion.
- Integration must use the sensor timestamps, not tick count:
  `tick-rate-binding.md` says anything that looks like a per-field quantity
  must be scaled by real time once `tickhz` exceeds 60. Sum
  `rate * (timestamp - prev)` per sample on the thread that pumps SDL
  events (the existing `SDL_AddEventWatch` hook at `input_pc.c:2174` runs on
  it; the "one thread pumps SDL events" rule at `:1735` applies), and hand
  the sum to the game at the next `portInputPollTick` under the same latch
  pattern the mouse uses (`portInputMouseTickConsume`, "overwrite, not
  accumulate" so a pause cannot bank a jump; for a gyro, a pause **should**
  discard, not bank).
- Auto-aim: `portMouseBlocksAutoAim` (input-and-display.md "Mouse Auto Aim")
  treats mouse look as precise aiming; a gyro player should get the same
  rule, driven by the same per-slot "is this slot aiming with a direct
  device" predicate section 3.2 introduces.
- Split screen: each slot owns its own gyro state; that is the per-slot
  routing of 3.2 again.

Flick stick is optional and separate: it is a right-stick remap (stick
angle to absolute yaw), not a gyro feature; it fits in the same per-slot
"degrees this tick" sum if wanted.

### 3.2 Multiple mice and keyboards for split screen

Status (2026-10-30): built as written up in input-and-display.md "Multiple
keyboards and mice" (the MULTIPLE KEYBOARDS AND MICE block in `input_pc.c`;
`kbm<N>.gedevice` in per-device-settings.md). Not done: evdev on Wayland
(one seat, one pointer there, as below), and per-player keyboard rebinding
from the menus (a `[binds]` section in the player's `kbm<N>.gedevice`,
hand-edited; the Control tab's rows still bind player 1's keyboard).

**What SDL3 gives.** Per-device IDs on every keyboard and mouse event:
`SDL_EVENT_KEY_DOWN/UP` carry `key.which` (`SDL_KeyboardID`),
`SDL_EVENT_MOUSE_MOTION/BUTTON_DOWN/UP/WHEEL` carry `which` (`SDL_MouseID`),
and `SDL_EVENT_KEYBOARD_ADDED/REMOVED` and `SDL_EVENT_MOUSE_ADDED/REMOVED`
announce devices. `SDL_GetKeyboards(&n)`/`SDL_GetKeyboardNameForID` and
`SDL_GetMice(&n)`/`SDL_GetMouseNameForID` list them. The polled state
functions (`SDL_GetKeyboardState`, `SDL_GetMouseState`,
`SDL_GetRelativeMouseState`) are the **merged** state of all devices and stay
that way, which is why this feature is an event-model change, not a lookup.

**Platform truth, which the ini help must state.** Windows: per-device for
both mice (raw input, which relative mode already uses) and keyboards
(raw keyboard input is behind `SDL_HINT_WINDOWS_RAW_KEYBOARD`; off, every
keyboard reports as one). Linux X11: per-device through XInput2. Linux
Wayland: **one seat, one pointer, one keyboard**; the compositor merges
devices before SDL sees them, so multi-mouse is not possible there without
reading evdev directly (a later option: open `/dev/input/event*` for the
extra players, which is what emulators that support this do). Steam Deck in
gamescope is Wayland. So on Linux the feature needs the X11 video driver
(`SDL_HINT_VIDEO_DRIVER=x11`, or a `[display] video_driver=` key).

**What is hard-wired to player 1 today**, and therefore the change list:

| Site | Today | Change |
|---|---|---|
| `port/src/libultra_shim.c:1355` | `videoGetPad(&data[0])`: the keyboard pad is built into slot 0 only | `videoGetPad(slot, &data[slot])` for every slot that owns a keyboard |
| `port/src/video.c:4229-4300` | one keyboard pad from `SDL_GetKeyboardState` | per-device key arrays maintained from key events (`bool keys[dev][SDL_SCANCODE_COUNT]`), one pad per owning slot; the merged state remains the source for menus and the console |
| `src/game/bondview2.c:6492` | `if (get_cur_playernum() == 0)` gates the mouse delta | `if (portInputSlotHasMouse(get_cur_playernum()))`; `portInputMouseLookDelta(slot, ...)` and `...Deg(slot, ...)` |
| `port/src/input_pc.c:8363` `portInputMouseUpdate` | one relative-motion sample from `SDL_GetRelativeMouseState` | per-mouse accumulation of `motion.xrel/yrel` by `which` in the event watch; the poll reads and clears the slot's accumulator; the "drop the pre-lock jump" and "overwrite, not accumulate" rules apply per device |
| `port/src/input_pc.c:964` `portInputP1Device`, `portInputP1KbmMuted`, `[input] p1_hybrid`, `p1_view`, `p1_settings_for` | the keyboard-and-mouse is a thing that belongs to player 1 | generalise to a `kbm` device record per slot: `Data/Devices/kbm.gedevice` becomes `kbm.gedevice` (device 1) plus `kbm2.gedevice`...; the slot assignment picker (the Input Device row, "press a key or button") assigns the keyboard the key came from, and the next mouse that moves after it, to that slot |
| `port/src/joy_port.c` header: "the keyboard is pad 0" | binds parsed into pad 0's action bytes | the same per-slot bind tables, one per owning keyboard; the ini `[controls]` section stays the player-1 defaults and `kbmN_*` overrides go in the device record |
| `port/src/video.c` `portMouseBlocksAutoAim` | player 1 only | per slot |
| `input_pc.c` smart lock, F1 release, click-to-capture | one capture | relative mode is still one process-wide state (all mice are captured together, there is one OS cursor); keep the existing lock predicate ORed over the slots that own a mouse; the virtual cursor for menus stays on slot 0's mouse (or the first mouse in the list) |
| `midas_ini_help.txt`, `input-and-display.md`, `per-device-settings.md` | document player-1 KBM | document the per-slot model and the Wayland limit |

Device identity across runs: SDL3 gives names, not GUIDs, for mice and
keyboards, and the IDs are per-session. Persist "slot N = keyboard name X,
mouse name Y" and re-match by name at boot, falling back to list order. Two
identical keyboards get list order, which is what every other game does.

Keep the single-device behaviour exactly as it is when only one keyboard
and one mouse exist: the merged state is still what drives slot 0, so a
Wayland user or a laptop loses nothing.

### 3.3 Graphics

What SDL3 changes for the renderer, in order of value for this port:

1. **Nothing in the GL path.** `gfx_opengl.cpp` is 404 GL calls against
   glad; SDL only provides the context and `SDL_GL_GetProcAddress`. The
   context-version ladder (`gfx_sdl2.cpp:387-447`) is unchanged.
2. **Native borderless fullscreen and display modes** (2.3), which removes a
   hack rather than adding a feature.
3. **Wayland by default on Linux.** The CI SDL build has `SDL_WAYLAND=OFF`
   (`main.yml:79`); SDL3 prefers Wayland when it is there, which on the Deck
   means no XWayland hop. It conflicts with 3.2, so make the driver a
   setting and default to Wayland only when no second mouse is wanted.
4. **`SDL_DelayPrecise` / `SDL_DelayNS`** (SDL 3.2): the max-fps limiter
   (`gfx_sdl2.cpp:857-900`, `SDL_Delay` is millisecond-granular) and the
   render thread's vsync-lock timeout (`video.c:5222`,
   `SDL_CondWaitTimeout` in ms) can hold a frame to within tens of
   microseconds instead of a millisecond. Cheap and measurable in the title
   bar stats (`GE_TITLESTATS`).
5. **`SDL_GPU`** (Vulkan, D3D12, Metal behind one API) is the big optional
   item. fast3d has the seam for it (`gfx_rendering_api.h`; the sm64/PD
   lineage has D3D11 and Metal backends of the same shape), so an
   `gfx_sdlgpu.cpp` is a ~3000-line backend like `gfx_opengl.cpp`, plus
   shader output from `gfx_cc.cpp` in a second language (SDL_GPU wants
   SPIR-V/DXIL/MSL; `SDL_shadercross` compiles HLSL to all three at run
   time or build time). It would retire the 32-bit-GL-driver problem class
   outright, give a real answer for macOS, and be the natural home of the
   shader-prewarm list (`tools/shaders_base.txt`). It is weeks, not days,
   and it should not be started before the OpenGL backend is on SDL3 and
   the retained-cache work (`gpu-retained-cache.md`) has settled, because
   that is the code it would have to reproduce.
   *Status 2026-10-30:* done as an opt-in second backend,
   `[display] renderer=gpu` (Vulkan / Metal, shaders through shaderc and
   spirv-cross rather than SDL_shadercross, HDR output); see
   `sdl-gpu-renderer.md`.

**Status 2026-10-30 (items 3 and 4, plus display scale and the ROM dialog):**

- *Pacing.* The maxfps limiter (`gfx_sdl3.cpp` `sync_framerate_with_timer`)
  keeps an absolute `SDL_GetTicksNS` deadline and waits with
  `SDL_DelayPrecise` (1 ms sleeps, a high-resolution waitable timer on
  Windows, then a short spin) instead of `sysSleep` to 1.5 ms early plus a
  `pause` spin. The Windows pacer in `pcsched.c` sleeps in 100 ns units on its
  waitable timer (`paceSleepQpc`) instead of whole ms rounded down, so its
  `Sleep(0)` spin is ~0.7 ms instead of up to 2 ms; Linux already slept on
  `clock_nanosleep` to an absolute target. The audio thread's frame wait is
  `SDL_DelayNS` (was a truncated `SDL_Delay` ms). Condition waits (the
  render thread's vsync lock, `portAudioWaitFrames`) are woken by a signal,
  so their ms timeouts are only backstops and stay. Measured (Linux, Xvfb,
  llvmpipe, Dam, `GE_TICKHZ=60`, maxfps=50 so the limiter paces): frame
  interval p1/p50/p99 18.9/20.0/21.2 ms before and 19.2/20.0/21.3 ms after,
  the same within run noise (the outliers are Xvfb swap stalls); a limiter
  micro-benchmark shows release within 4 us median of the deadline (0 us
  before) at half the CPU (9% vs 18% of a core at 90 fps). The precision win
  is on Windows, where `Sleep` was the old wait.
- *Display scale.* Windows are created with `SDL_WINDOW_HIGH_PIXEL_DENSITY`
  (video.c sets `allow_hidpi`; `GE_HIDPI=0` turns it off), so a scaled
  Wayland output or a Retina Mac renders at full density. The renderer reads
  only pixel sizes; saved geometry, the resolution list's live entry and the
  mouse-to-menu maps are in window units (divided by
  `gfx_sdl_pixel_density()`). `SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED` and
  `SDL_EVENT_DISPLAY_CONTENT_SCALE_CHANGED` refresh the drawable and log the
  scale, for the player windows too; the stats line ends `scale S px D`.
  Weston headless `--scale=2`: a 320x240 window draws 640x480.
- *Wayland.* CI, the Dockerfile and the bundle SDL3 build with
  `SDL_WAYLAND=ON` and libdecor (both dlopen'd: `libSDL3.so.0` still NEEDS
  only libc and libm), and fail loudly when the dev packages are missing.
  With `[display] video_driver=` empty and no `SDL_VIDEO_DRIVER`, SDL picks
  (Wayland first where the compositor has fifo-v1, else XWayland), except
  that Player Windows on, or a split-screen player with a keyboard or mouse
  on record (`Data/Devices/kbm2-4.gedevice`), prefers `x11` when the SDL has
  it and `DISPLAY` is set. The log says `ge: video: video driver: <name>
  (<reason>)`. Verified under weston headless (wayland) and weston + Xvfb
  with Player Windows on (x11).
- *ROM dialog.* No ROM at boot opens `SDL_ShowOpenFileDialog` (see
  `romdata.md`). There is no texture-pack path setting
  (`Data/Textures/Base` is fixed), so no folder dialog was added.

### 3.4 Easy SDL3 optimisations

Things that are a line or a flag each, with where the win shows:

- `SDL_HINT_AUDIO_DEVICE_SAMPLE_FRAMES` small (128 at 48 kHz is 2.7 ms) once
  audio is threaded (section 5); on SDL2 the 256-frame period at 22050 Hz
  was the floor.
- `SDL_GetTicksNS` and `SDL_DelayPrecise` for every pacing wait that uses
  `SDL_GetTicks`/`SDL_Delay` (10 `SDL_Delay` sites; `pcsched.c` already uses
  QPC/`clock_gettime` for its own measurements).
- `SDL_SetCurrentThreadPriority(SDL_THREAD_PRIORITY_TIME_CRITICAL)` on the
  audio thread and `SDL_THREAD_PRIORITY_HIGH` on `ge-render`. On Linux SDL
  asks rtkit over D-Bus for this, so the SDL build needs `SDL_DBUS=ON`
  (CI turns it off today, `main.yml:79`).
- `SDL_HINT_JOYSTICK_ENHANCED_REPORTS=1` for DualSense/DualShock gyro and
  full-rate reports over Bluetooth.
- `SDL_HINT_WINDOWS_RAW_KEYBOARD=1` when more than one keyboard is assigned
  (3.2); leave it off otherwise so IME and layouts keep working for text
  entry.
- SDL3's audio stream resampler is better than SDL2's; letting the device
  open at its native rate (pass `NULL` as the spec to
  `SDL_OpenAudioDeviceStream`'s device, or query `SDL_GetAudioDeviceFormat`)
  avoids a second resample in the OS mixer.
- SDL3 automatically re-targets a default-device stream when the default
  changes (headset plugged in): the 2 s reopen loop can become a log line.
- `SDL_SetEventEnabled(SDL_EVENT_MOUSE_MOTION, false)` while the mouse is
  not captured and no menu needs the cursor is not worth it: the event
  watch counts motion events in `stat_mouse_events` and they are cheap.

## 4. The audio path today, measured in time

`port/src/audio_pc.c`, all numbers from its defines (22050 Hz, S16 stereo,
4 bytes per frame):

| Quantity | Define | Value | Time |
|---|---|---|---|
| synth output rate | `PORT_AUDIO_RATE` | 22050 Hz | |
| device period | `PORT_AUDIO_DEV_SAMPLES` | 256 frames | 11.6 ms |
| one field of audio | `g_FrameSize` (audi.c:344) | ~368 frames | 16.7 ms |
| queue target (floor the trim aims for) | `PORT_AUDIO_TARGET` | 3584 bytes = 896 frames | 40.6 ms |
| raised target after dry-outs | `PORT_AUDIO_TARGET_MAX` | 6144 bytes = 1536 frames | 69.7 ms |
| queue cap | `PORT_AUDIO_QUEUE_MAX` | 16384 bytes = 4096 frames | 186 ms |
| trim window | `PORT_AUDIO_TRIM_MS` | | 500 ms |

So a sound posted by the game waits on average: half a field until the next
pump (8 ms), the queue level (41 to 70 ms), the device period (12 ms), and
the OS mixer (WASAPI shared mode is ~10 ms, PipeWire/PulseAudio similar).
Roughly **70 to 100 ms** from `sndPlay` to the speaker, with the queue
level the dominant term.

The queue is deep for exactly one reason: **the synthesizer runs on the main
thread, once per video field** (`pcsched.c:988-1010` calls `portAudioPump`
from the pump; `audio_pc.c:1075-1100` renders one frame per field that
elapsed). A frame that takes 40 ms (a level load, a shader compile, a
hitch the `hitchlog.c` exists to catch) means no audio is rendered for 40 ms,
and the queue has to hold that much or the device runs dry. The last four
audio commits are all tuning of that trade-off (`796cd92` "aim the queue at
41 ms so regular hitches do not crackle", `9603915`, `ba15190` "pace
synthesis to game fields so gunfire spacing stays even"). The design also
forces three awkward things: the reentrancy guard `s_InPump` (the pump is
reached from inside blocking `osRecvMesg`), `portAudioPumpForce` driven
spin-waits in `music.c:54` and `:1546` (the sequencer only advances inside
`alAudioFrame`, so a track-stop wait has to render frames to make progress),
and the wall-clock credit system (`portAudioClockDue`) for when no device is
open.

On the N64 none of that existed: the audio thread (`amMain`, `audi.c:431`,
priority 20) ran on its own, woken per retrace, and the game thread talked
to it through the AL event queues, which are protected by `osSetIntMask`
(`event.c`, `csplayer.c`, `synaddplayer.c`, `snd.c`). The port's shim makes
`osSetIntMask` a no-op (`libultra_shim.c:1755`), which is correct only while
everything is on one thread.

## 5. Threading the audio for the lowest latency

### 5.1 Target

Render audio on its own thread, in small frames, as close as possible to when
the device needs it, with the queue holding no more than one frame of slack.
Latency becomes: time to the next audio frame boundary (half a frame) +
one frame of queue + device period + OS mixer. With 8.3 ms frames (half a
field, 184 samples at 22050 Hz) and a 128-frame device period at 48 kHz
(2.7 ms): about **4 + 8 + 3 + 10 = 25 ms**, and still immune to main-thread
hitches of any length, because the thread keeps rendering through them, as
the N64 did. With field-sized frames (the current pacing): about 35 ms.
Either is a third of today.

### 5.2 Shared state, the only hard part

Everything `alAudioFrame` touches that the game also touches:

1. **AL event queues.** `snd.c` (22 `al*` calls) and `music.c` (43) post
   through `alSndpPlay/SetPan/SetVol/...` and `alCSPPlay/Stop/SetVol/...`;
   31 post sites in total. Each lands in `alEvtqPostEvent`, which the SDK
   guards with `osSetIntMask`. Make the shim's `osSetIntMask` take and
   release one process-wide `SDL_Mutex` (the "AL lock"); `alAudioFrame` on
   the audio thread takes the same lock for the duration of one frame. This
   is the SDK's own concurrency design, restored. The lock is held by the
   audio thread for one frame's synthesis (`g_PortAudioUs` in the title-bar
   stats says how long that is on the tester's machine; a few hundred
   microseconds is typical for this synth at 22 kHz) and by the game for
   microseconds per post. Check the other `osSetIntMask` callers first:
   `sched.c`, `crash.c`, `speed_graph.c`, `tlb_manage.c` are N64-only or
   deleted, `snd.c` is an audio caller.
2. **`ALSoundState` records and their owner back-pointers.** Rare's sound
   player (`snd.c`) keeps per-sound state the game reads (`g_TankSfxState`
   and friends; `portSndKillAllSfx` at `snd.c:1026` says "main thread only:
   portAudioPump runs on the same thread, so the player is never
   mid-callback here"). Every function in `snd.c` that reads or writes a
   state record from the game side takes the AL lock; `portSndKillAllSfx`
   takes it for its whole loop. Audit list: the `snd*` API surface in
   `snd.c` and the direct `D_800243E4` list walks (`:234`, `:937-948`, `:1029`, `:1308`, `:1555`).
3. **Sequencer state reads.** `alCSPGetState` is a plain load; reading it
   without the lock is fine. The two spin-waits (`music.c:54`, `:1546`)
   replace `portAudioPumpForce()` with `portAudioWaitFrames(1)`: block on a
   condition the audio thread signals after each rendered frame (bounded, as
   today's 512 spins are).
4. **Sample DMA bookkeeping** (`audi.c:700-800`, `g_DmaState`). On the N64
   this ran on the audio thread inside `alAudioFrame`'s callbacks; on the
   PC it has only ever run inside the pump, so it moves to the audio thread
   with no change. The banks it reads are immutable after load.
5. **Globals the pump reads**: `g_FrameSize` (set once at init),
   `currentFrameCounter` (only for the field pacing, which the thread no
   longer needs), `portVideoMuteUnfocused()`/`portInputWindowFocused()`
   (plain loads; make the latter an atomic).
6. **Init order.** `amCreateAudioManager` (`alInit`, `alSynNew`, player
   registration) runs on the main thread before the audio thread starts;
   `portAudioInit` already waits for `alGlobals->drvr.head`.
7. **Shutdown.** Join the thread in the same `atexit` pattern `raphnet.c`
   and the render thread use, before `alClose`.

Nothing in the synth calls back into game code from inside `alAudioFrame`
except the sound player's own handler, which is `snd.c`'s, covered by 2.

### 5.3 Design

One new thread, `ge-audio`, `SDL_THREAD_PRIORITY_TIME_CRITICAL`. Its loop:

```
for (;;) {
    wait until queued < one frame, or quit          (condition signalled by the device callback, with a timeout of one frame)
    lock AL
    alAudioFrame(cmdList, &cmdLen, frameBuf, frameSamples)
    unlock AL
    portAcmdRun(cmdList, cmdLen)                     (reads only the interpreter's own DMEM/state; no lock)
    apply mute_unfocused; SDL_PutAudioStreamData(stream, frameBuf, bytes)
    frames++; signal "frame done" (music.c waits)
}
```

Two choices inside that shape:

- **Frame size.** `g_FrameSize` (one field, ~368) keeps the N64's event
  granularity exactly: a sound starts on the next field boundary, as on the
  console, which is what `ba15190` restored for gunfire spacing. Half-field
  frames (`g_FrameSize / 2`, kept a multiple of 16 as `audi.c:352` requires)
  halve start-latency jitter and change nothing audible about spacing
  because the game only posts once per tick anyway. Make it a `[audio]`
  key with the field size as the default and measure.
- **Wake source.** SDL3's `SDL_SetAudioStreamGetCallback` fires on the
  device thread whenever the device pulls; signalling the audio thread from
  it gives the tightest coupling. On SDL2 there is no such hook, so the
  thread polls `SDL_GetQueuedAudioSize` with `SDL_Delay(1)`; that is fine
  as a first version and is why this piece does not wait for section 2.

No-device mode (today's `byClock` path): the same thread, waking on a
`g_FrameSize / 22050` timer instead of the device; the credit arithmetic in
`portAudioClockDue` is no longer needed.

As built, the thread paces frames on that same wall-clock timer with a
device open too, and uses the queue level only to insert a frame (level
below one device period plus `slack` frames) or skip one (two frames above
that). Rendering purely on the queue level would make each frame's start
follow the device's pull bursts again, the uneven-gunfire symptom `ba15190`
fixed (#51), and a floor below one device period underruns on every pull.
A free-running timer alone is not enough either: its phase drifts against
the game's field tick, and whenever a frame boundary sits near the instant
the game posts, consecutive posts land in frame N or N+1 on pacer jitter.
So the pump publishes each `currentFrameCounter` advance
(`portAudioFieldTick`) and the thread keeps its grid a fixed 1.5 ms after
that tick (`portAudioPhaseLock`, slewing at most 0.3 ms per frame; a jump
only on the first lock after a resync), running free when no tick has come
for two fields (a hitch, the `GE_STALLTEST` park). The insert/skip stays
as the drift correction between the field clock and the device clock.

What goes away: `s_InPump`, `portAudioPumpForce`, the field-counting block
at `audio_pc.c:1075`, `portAudioTrim`, `s_Target`/`PORT_AUDIO_TARGET_MAX`,
the `guard < 20` loop, and the pump call in `pcsched.c:988` (keep the
`g_PortAudioUs` measurement by timing inside the thread and publishing the
number).

What stays: `portAcmdRun` and everything above it (the interpreter is
thread-agnostic), `portAudioInit`'s driver fallback and retry (run from the
thread), the health log (`portAudioHealth`, now counting stream underruns),
`mute_unfocused`.

### 5.4 Latency controls to expose

`[audio]` section, all logged at open:

| key | default | meaning |
|---|---|---|
| `frame` | `field` | `field` or `half`: synth frame size |
| `period` | `256` | device sample frames at the device's rate (`SDL_HINT_AUDIO_DEVICE_SAMPLE_FRAMES`): 256 = 5.3 ms on a 48000 Hz device, 11.6 ms with `rate=22050`; try 128 on a machine that does not crackle; clamped to 32..4096 |
| `slack` | `1` | frames kept queued ahead of the device, 1 or 2 (clamped to 1..8); the thread adds up to 3 more while the queue runs dry and keeps them for the session. The drop cap is the larger of 16 KiB and the floor plus five frames, so no setting puts the floor above it |
| `rate` | `0` | device rate, 0 = native (SDL3 resamples 22050 to it) |

`GE_AUDIOSTATS=1` adds to the title-bar stats the minimum queued level over
the last second and the underrun count, which is the number that says
whether `period` and `slack` can go lower on that machine.

### 5.5 Proof

- A metronome-style test: `GE_JOYPORT_AUTO` fires a reload every N polls
  and a loopback recording (SDL's `disk` audio driver writes a wav; the
  driver loop already skips it, add an env knob to pick it) shows the
  click spacing. Spacing must be as even as `ba15190` made it.
- Level load with music playing: no gap, no crackle, on a machine where the
  load takes 300 ms (today's queue cannot cover that; the thread can).
- `GE_STALLTEST=<seconds, 2 or more>` (`pcsched.c`, parks the main thread
  that far into the run, in-game): music must play on. That is the single
  clearest demonstration of the change. `GE_STALLTEST=1` is `main.c:800`'s
  boot-time park for the stall watchdog, before the audio thread exists, so
  it shows nothing about audio.
- Track-stop waits in `music.c` complete in the same number of frames as
  before (log the spin count both ways).
- Under ASan/TSan on x86-64 (section 1.5): the AL lock discipline is
  exactly what ThreadSanitizer checks.

## 6. Risks and what not to do

- Do not widen `Gfx` or remove the `0x10000000` rule as part of going
  64-bit; that is Route A and it is a different project. Route B leaves the
  game code untouched.
- Do not put the external-texture blob, or any `malloc`, in a display list
  on the 64-bit build; it is already a latent bug on 32-bit Windows.
- Do not land SDL3 and the audio thread in the same change; the audio
  thread works on SDL2 and is easier to bisect alone.
- Do not switch Linux to Wayland by default while multi-mouse is a goal;
  they are incompatible on that driver.
- Do not change gyro or mouse integration to tick-based arithmetic; both
  must be real-time, or `tickhz=120` doubles them.
- Keep the AL lock the only lock around the synth. Two locks (one in
  `snd.c`, one in the shim) is the deadlock shape.
- The 32-bit build stays buildable until a release has shipped 64-bit to
  the Deck and Windows testers; Steam Deck SteamOS images older than glibc
  2.38 are already unsupported (G288) and that floor does not move with
  this work.

## Appendix: SDL2 symbol to SDL3 symbol, for what this tree uses

Grouped; counts are token occurrences in the tree. "same" means the name
and meaning survive. Everything in the stdinc group is "same".

| SDL2 | uses | SDL3 |
|---|---|---|
| `SDL_strcasecmp`, `SDL_atoi`, `SDL_strcmp`, `SDL_snprintf`, `SDL_strlcpy`, `SDL_strlen`, `SDL_strchr`, `SDL_strlcat`, `SDL_free`, `SDL_strncmp`, `SDL_memcpy`, `SDL_strncasecmp`, `SDL_strdup`, `SDL_strstr`, `SDL_memset`, `SDL_atof`, `SDL_abs`, `SDL_clamp`, `SDL_min`, `SDL_memmove`, `SDL_malloc`, `SDL_calloc`, `SDL_zero`, `SDL_tolower`, `SDL_sscanf`, `SDL_sqrt` | ~740 | same |
| `SDL_getenv` | 6 | same (`SDL_getenv_unsafe` also exists) |
| `SDL_setenv` | 2 | `SDL_setenv_unsafe` |
| `SDL_GetTicks` | 35 | same, returns `Uint64` |
| `SDL_Delay` | 10 | same; `SDL_DelayNS`, `SDL_DelayPrecise` new |
| `SDL_GetPerformanceCounter/Frequency` | 3 | same |
| `SDL_GetError` | 15 | same |
| `SDL_Init`, `SDL_InitSubSystem`, `SDL_QuitSubSystem`, `SDL_WasInit` | 15 | same names, `bool` returns |
| `SDL_INIT_GAMECONTROLLER` | 8 | `SDL_INIT_GAMEPAD` |
| `SDL_SetHint`, `SDL_GetHintBoolean` | 12 | same, `bool` return |
| `SDL_HINT_DIRECTINPUT_ENABLED` | 2 | `SDL_HINT_JOYSTICK_DIRECTINPUT` |
| `SDL_HINT_JOYSTICK_HIDAPI/RAWINPUT/WGI`, `SDL_HINT_XINPUT_ENABLED`, `SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS` | 8 | same |
| `SDL_HINT_GAMECONTROLLER_USE_BUTTON_LABELS` | 1 | removed; `SDL_GetGamepadButtonLabel` |
| `SDL_HINT_MOUSE_RELATIVE_MODE_WARP` | 1 | removed |
| `SDL_HINT_MOUSE_RELATIVE_SYSTEM_SCALE` | 2 | same |
| `SDL_HINT_VIDEO_HIGHDPI_DISABLED`, `SDL_HINT_WINDOWS_DPI_AWARENESS` | 2 | removed (always DPI aware) |
| `SDL_GameController` | 22 | `SDL_Gamepad` |
| `SDL_GameControllerOpen(index)` | 5 | `SDL_OpenGamepad(instance_id)` |
| `SDL_GameControllerClose` | 4 | `SDL_CloseGamepad` |
| `SDL_GameControllerGetAxis/GetButton` | 26 | `SDL_GetGamepadAxis/GetGamepadButton` (button returns `bool`) |
| `SDL_GameControllerGetBindForButton/ForAxis`, `SDL_GameControllerButtonBind`, `SDL_CONTROLLER_BINDTYPE_*` | 38 | `SDL_GetGamepadBindings` + `SDL_GamepadBinding`, `SDL_GAMEPAD_BINDTYPE_*` |
| `SDL_GameControllerName`, `SDL_GameControllerNameForIndex` | 9 | `SDL_GetGamepadName`, `SDL_GetGamepadNameForID` |
| `SDL_GameControllerGetJoystick` | 7 | `SDL_GetGamepadJoystick` |
| `SDL_GameControllerGetType`, `SDL_GameControllerType`, `SDL_CONTROLLER_TYPE_*` | 20 | `SDL_GetGamepadType`, `SDL_GamepadType`, `SDL_GAMEPAD_TYPE_*` |
| `SDL_GameControllerGetStringForAxis/Button`, `GetAxisFromString`, `GetButtonFromString` | 13 | `SDL_GetGamepadStringForAxis/Button`, `SDL_GetGamepadAxisFromString/ButtonFromString` |
| `SDL_GameControllerMapping` | 3 | `SDL_GetGamepadMapping` |
| `SDL_GameControllerAddMappingsFromRW/FromFile` | 2 | `SDL_AddGamepadMappingsFromIO/FromFile` |
| `SDL_GameControllerUpdate` | 2 | `SDL_UpdateGamepads` |
| `SDL_GameControllerGetAttached` | 2 | `SDL_GamepadConnected` |
| `SDL_GameControllerSetPlayerIndex` | 1 | `SDL_SetGamepadPlayerIndex` |
| `SDL_GameControllerRumble`, `SDL_GameControllerHasRumble` | 2 | `SDL_RumbleGamepad`, `SDL_PROP_GAMEPAD_CAP_RUMBLE_BOOLEAN` |
| `SDL_IsGameController(index)` | 8 | `SDL_IsGamepad(instance_id)` |
| `SDL_CONTROLLER_BUTTON_A/B/X/Y` | 27 | `SDL_GAMEPAD_BUTTON_SOUTH/EAST/WEST/NORTH` |
| `SDL_CONTROLLER_BUTTON_{BACK,GUIDE,START,LEFTSTICK,RIGHTSTICK,LEFTSHOULDER,RIGHTSHOULDER,DPAD_*,MISC1,TOUCHPAD,MAX,INVALID}` | ~40 | `SDL_GAMEPAD_BUTTON_{BACK,GUIDE,START,LEFT_STICK,RIGHT_STICK,LEFT_SHOULDER,RIGHT_SHOULDER,DPAD_*,MISC1,TOUCHPAD,COUNT,INVALID}` |
| `SDL_CONTROLLER_BUTTON_PADDLE1..4` | 4 | `SDL_GAMEPAD_BUTTON_RIGHT_PADDLE1, LEFT_PADDLE1, RIGHT_PADDLE2, LEFT_PADDLE2` |
| `SDL_CONTROLLER_AXIS_{LEFTX,LEFTY,RIGHTX,RIGHTY}` | 23 | `SDL_GAMEPAD_AXIS_*` same suffixes |
| `SDL_CONTROLLER_AXIS_TRIGGERLEFT/RIGHT`, `_MAX`, `_INVALID` | 29 | `SDL_GAMEPAD_AXIS_LEFT_TRIGGER/RIGHT_TRIGGER`, `_COUNT`, `_INVALID` |
| `SDL_GameControllerAxis/Button` (types) | 47 | `SDL_GamepadAxis/Button` |
| `SDL_Joystick`, `SDL_JoystickID`, `SDL_JoystickGUID` | 30 | `SDL_Joystick`, `SDL_JoystickID`, `SDL_GUID` |
| `SDL_NumJoysticks`, `SDL_JoystickNameForIndex`, `SDL_JoystickGetDeviceGUID`, `SDL_JoystickGetDeviceInstanceID`, `SDL_JoystickGetDeviceVendor/Product/Type` | 48 | `SDL_GetJoysticks`, `SDL_GetJoystickNameForID`, `SDL_GetJoystickGUIDForID`, (the ID itself), `SDL_GetJoystickVendorForID/ProductForID/TypeForID` |
| `SDL_JoystickOpen/Close` | 7 | `SDL_OpenJoystick/CloseJoystick` |
| `SDL_JoystickGetAxis/Button/Hat`, `SDL_JoystickNumAxes/Buttons/Hats` | 85 | `SDL_GetJoystickAxis/Button/Hat`, `SDL_GetNumJoystickAxes/Buttons/Hats` |
| `SDL_JoystickInstanceID` | 4 | `SDL_GetJoystickID` |
| `SDL_JoystickGetGUID`, `SDL_JoystickGetGUIDString`, `SDL_GetJoystickGUIDInfo` | 14 | `SDL_GetJoystickGUID`, `SDL_GUIDToString`, same |
| `SDL_JoystickName`, `SDL_JoystickGetAttached`, `SDL_JoystickUpdate` | 15 | `SDL_GetJoystickName`, `SDL_JoystickConnected`, `SDL_UpdateJoysticks` |
| `SDL_JoystickRumble`, `SDL_JoystickHasRumble` | 4 | `SDL_RumbleJoystick`, `SDL_PROP_JOYSTICK_CAP_RUMBLE_BOOLEAN` |
| `SDL_JOYSTICK_TYPE_UNKNOWN`, `SDL_HAT_*` | 30 | same |
| `SDL_JOYDEVICEADDED/REMOVED` | 2 | `SDL_EVENT_JOYSTICK_ADDED/REMOVED` (both carry instance IDs) |
| `SDL_hid_*` | 12 | same (`SDL_hid_open_path` has one argument) |
| `SDL_Scancode`, `SDL_SCANCODE_*`, `SDL_GetScancodeName`, `SDL_GetScancodeFromName`, `SDL_Keycode`, `SDL_Keymod`, `SDL_GetModState`, `SDL_ResetKeyboard`, `SDL_GetKeyboardFocus` | ~110 | same |
| `SDL_NUM_SCANCODES` | 22 | `SDL_SCANCODE_COUNT` |
| `SDL_GetKeyboardState` | 10 | same, returns `const bool *` |
| `SDL_GetKeyFromScancode` | 2 | same plus `(modstate, key_event)` |
| `SDL_StartTextInput`, `SDL_StopTextInput`, `SDL_IsTextInputActive` | 7 | `SDL_StartTextInput(win)`, `SDL_StopTextInput(win)`, `SDL_TextInputActive(win)` |
| `SDL_KeyboardEvent`, `SDL_KEYDOWN`, `SDL_TEXTINPUT` | 6 | `SDL_KeyboardEvent`, `SDL_EVENT_KEY_DOWN`, `SDL_EVENT_TEXT_INPUT` |
| `SDL_GetMouseState`, `SDL_GetRelativeMouseState`, `SDL_WarpMouseInWindow` | 13 | same, `float` coordinates |
| `SDL_SetRelativeMouseMode`, `SDL_GetRelativeMouseMode` | 2 | `SDL_SetWindowRelativeMouseMode(win, b)`, `SDL_GetWindowRelativeMouseMode(win)` |
| `SDL_ShowCursor(SDL_ENABLE/DISABLE)`, `SDL_QUERY` | 6 | `SDL_ShowCursor()`, `SDL_HideCursor()`, `SDL_CursorVisible()` |
| `SDL_BUTTON(n)`, `SDL_BUTTON_LMASK`, `SDL_BUTTON_LEFT`, `SDL_TOUCH_MOUSEID` | 6 | `SDL_BUTTON_MASK(n)`, same, same, same |
| `SDL_MOUSEWHEEL`, `SDL_MOUSEBUTTONDOWN`, `SDL_MOUSEMOTION` | 4 | `SDL_EVENT_MOUSE_WHEEL`, `SDL_EVENT_MOUSE_BUTTON_DOWN`, `SDL_EVENT_MOUSE_MOTION` |
| `SDL_Event`, `SDL_PollEvent`, `SDL_PumpEvents`, `SDL_PushEvent`, `SDL_AddEventWatch` | 13 | same names; `bool` returns; watch callback returns `bool` |
| `SDL_QUIT` | 4 | `SDL_EVENT_QUIT` |
| `SDL_WINDOWEVENT` + `SDL_WINDOWEVENT_{MOVED,DISPLAY_CHANGED,SIZE_CHANGED,CLOSE,FOCUS_GAINED,FOCUS_LOST}` | 9 | `SDL_EVENT_WINDOW_{MOVED,DISPLAY_CHANGED,PIXEL_SIZE_CHANGED,CLOSE_REQUESTED,FOCUS_GAINED,FOCUS_LOST}` |
| `SDL_Window`, `SDL_GLContext`, `SDL_Surface`, `SDL_Rect`, `SDL_DisplayMode` | 20 | same (mode has `displayID`, float `refresh_rate`, `pixel_density`) |
| `SDL_Renderer` | 1 | delete (unused) |
| `SDL_CreateWindow(title, x, y, w, h, flags)` | 1 | `SDL_CreateWindow(title, w, h, flags)` |
| `SDL_WINDOW_{HIDDEN,RESIZABLE,OPENGL,BORDERLESS,MAXIMIZED,MINIMIZED,FULLSCREEN,INPUT_FOCUS,MOUSE_FOCUS}` | 14 | same |
| `SDL_WINDOW_FULLSCREEN_DESKTOP` | 4 | removed; `SDL_SetWindowFullscreenMode(win, NULL)` |
| `SDL_WINDOW_ALLOW_HIGHDPI` | 1 | `SDL_WINDOW_HIGH_PIXEL_DENSITY` |
| `SDL_WINDOWPOS_CENTERED_DISPLAY(index)` | 2 | `SDL_WINDOWPOS_CENTERED_DISPLAY(id)` |
| `SDL_GetWindowDisplayIndex` | 12 | `SDL_GetDisplayForWindow` |
| `SDL_GetNumVideoDisplays` | 4 | `SDL_GetDisplays(&n)` |
| `SDL_GetDisplayBounds/UsableBounds/Name` | 11 | same, by `SDL_DisplayID` |
| `SDL_GetDisplayDPI` | 1 | `SDL_GetDisplayContentScale` |
| `SDL_GetNumDisplayModes`, `SDL_GetDisplayMode` | 4 | `SDL_GetFullscreenDisplayModes(id, &n)` |
| `SDL_GetCurrentDisplayMode`, `SDL_GetDesktopDisplayMode` | 10 | same names, return `const SDL_DisplayMode *` |
| `SDL_GetClosestDisplayMode` | 2 | `SDL_GetClosestFullscreenDisplayMode(id, w, h, hz, hdr, &out)` |
| `SDL_SetWindowDisplayMode` | 2 | `SDL_SetWindowFullscreenMode` |
| `SDL_SetWindowFullscreen(win, flags)` | 3 | `SDL_SetWindowFullscreen(win, bool)` |
| `SDL_SetWindowBordered/Resizable/Size/Position/Title/Icon`, `SDL_GetWindowPosition/Size/Flags/BordersSize/ID`, `SDL_ShowWindow`, `SDL_MaximizeWindow`, `SDL_RestoreWindow`, `SDL_DestroyWindow` | ~35 | same names (`bool` arguments and returns; flags are `Uint64`) |
| `SDL_GL_GetDrawableSize` | 5 | `SDL_GetWindowSizeInPixels` |
| `SDL_GL_SetAttribute/GetAttribute`, `SDL_GL_CONTEXT_*`, `SDL_GL_DEPTH_SIZE`, `SDL_GL_STENCIL_SIZE`, `SDL_GL_DOUBLEBUFFER`, `SDL_GL_CreateContext`, `SDL_GL_MakeCurrent`, `SDL_GL_SwapWindow`, `SDL_GL_GetCurrentWindow`, `SDL_GL_GetProcAddress` | ~25 | same names |
| `SDL_GL_SetSwapInterval`, `SDL_GL_GetSwapInterval` | 3 | `bool` return; `SDL_GL_GetSwapInterval(int *)` |
| `SDL_CreateRGBSurfaceFrom`, `SDL_FreeSurface` | 2 | `SDL_CreateSurfaceFrom(w, h, fmt, px, pitch)`, `SDL_DestroySurface` |
| `SDL_GetCurrentVideoDriver` | 1 | same |
| `SDL_ShowSimpleMessageBox`, `SDL_MESSAGEBOX_ERROR` | 2 | same |
| `SDL_Thread`, `SDL_CreateThread`, `SDL_WaitThread`, `SDL_GetThreadID` | 7 | same |
| `SDL_ThreadID` | 1 | `SDL_GetCurrentThreadID` |
| `SDL_mutex`, `SDL_CreateMutex`, `SDL_LockMutex`, `SDL_UnlockMutex` | 15 | `SDL_Mutex`, same, same (void) |
| `SDL_cond`, `SDL_CreateCond`, `SDL_CondWait`, `SDL_CondWaitTimeout`, `SDL_CondSignal` | 13 | `SDL_Condition`, `SDL_CreateCondition`, `SDL_WaitCondition`, `SDL_WaitConditionTimeout`, `SDL_SignalCondition` |
| `SDL_atomic_t`, `SDL_AtomicAdd`, `SDL_AtomicSet` | 5 | `SDL_AtomicInt`, `SDL_AddAtomicInt`, `SDL_SetAtomicInt` |
| `SDL_SpinLock`, `SDL_AtomicLock/Unlock` | 5 | `SDL_SpinLock`, `SDL_LockSpinlock/UnlockSpinlock` |
| `SDL_AudioSpec`, `AUDIO_S16SYS` | 5 | `SDL_AudioSpec {format, channels, freq}`, `SDL_AUDIO_S16` |
| `SDL_AudioDeviceID`, `SDL_OpenAudioDevice(NULL, 0, want, have, 0)` | 5 | `SDL_AudioStream *` from `SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, NULL, NULL)` |
| `SDL_PauseAudioDevice(dev, 0)` | 1 | `SDL_ResumeAudioStreamDevice(stream)` |
| `SDL_QueueAudio`, `SDL_GetQueuedAudioSize` | 8 | `SDL_PutAudioStreamData`, `SDL_GetAudioStreamQueued` |
| `SDL_CloseAudioDevice` | 1 | `SDL_DestroyAudioStream` (closes a device opened by `OpenAudioDeviceStream`) |
| `SDL_AudioInit(name)`, `SDL_AudioQuit` | 2 | `SDL_HINT_AUDIO_DRIVER` + `SDL_InitSubSystem(SDL_INIT_AUDIO)`, `SDL_QuitSubSystem` |
| `SDL_GetNumAudioDrivers`, `SDL_GetAudioDriver`, `SDL_GetCurrentAudioDriver` | 4 | same |
| `SDL_GetNumAudioDevices(0)`, `SDL_GetAudioDeviceName(i, 0)` | 2 | `SDL_GetAudioPlaybackDevices(&n)`, `SDL_GetAudioDeviceName(id)` |
| `SDL_RWops`, `SDL_RWFromFile`, `SDL_RWFromConstMem`, `SDL_RWclose` | 4 | `SDL_IOStream`, `SDL_IOFromFile`, `SDL_IOFromConstMem`, `SDL_CloseIO` |
| `SDL_TRUE`, `SDL_FALSE`, `SDL_ENABLE`, `SDL_DISABLE` | 9 | `true`, `false`, (cursor functions) |
| `SDL_VERSION_ATLEAST(2, ...)` | 16 | drop the guards |
