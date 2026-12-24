cmake_minimum_required(VERSION 3.16)
project(ge007 C)

# GoldenEye PC port build (docs/port/PORT-PLAN.md). The process is 64-bit and
# the game's data is pinned below 0x80000000 so its pointer<->s32 casts stay
# exact and Gfx stays 8 bytes (docs/port/sdl3-x64-migration.md section 1).
# The game is built from here only; the Makefile just prepares the assets.

set(CMAKE_C_STANDARD 11)

# GE_CCACHE: compile through ccache (a rebuild after a branch switch or a
# clean then costs seconds). Opt-in: OFF (the default) leaves the compile
# commands as they are even where ccache happens to be installed; AUTO = use
# it if found; ON = required. A launcher given on the command line
# (-DCMAKE_C_COMPILER_LAUNCHER=...) is left alone. Not covered: the asset
# objects below (custom commands, not through the launcher), and the .incbin
# TUs (port/src/segments.c, port/src/ramrom_data.c) are a known hazard -
# ccache keys on the preprocessed source, which does not contain the bytes an
# .incbin pulls in, and whether it spots the directive inside an asm("...")
# string depends on its version (not tested here: no ccache on the machine
# this was written on). With it on, make sure those two recompile when the
# data they embed changes.
set(GE_CCACHE OFF CACHE STRING "Compile through ccache: OFF (default), AUTO (if found), ON (required)")
set_property(CACHE GE_CCACHE PROPERTY STRINGS OFF AUTO ON)
if(GE_CCACHE AND NOT CMAKE_C_COMPILER_LAUNCHER AND NOT CMAKE_CXX_COMPILER_LAUNCHER)
    find_program(GE_CCACHE_PROGRAM ccache)
    if(GE_CCACHE_PROGRAM)
        set(CMAKE_C_COMPILER_LAUNCHER ${GE_CCACHE_PROGRAM})
        set(CMAKE_CXX_COMPILER_LAUNCHER ${GE_CCACHE_PROGRAM})
        message(STATUS "GE_CCACHE: compiling through ${GE_CCACHE_PROGRAM}")
    elseif(NOT GE_CCACHE STREQUAL "AUTO")
        message(FATAL_ERROR "GE_CCACHE=${GE_CCACHE} but no ccache was found (install it, or -DGE_CCACHE=OFF)")
    endif()
endif()

# GE_32BIT: the pre-x64 i386 build (-m32 everywhere, i386 PE symbol prefix,
# i386 SDL), kept so testers can A/B against the 64-bit one.
# cmake/mingw-i686.cmake turns it on; the default native build is 64-bit.
option(GE_32BIT "32-bit (i386) build with the old -m32 flags" OFF)
# A toolchain that is already 32-bit (MSYS2 mingw32, a native i686 compiler)
# needs the same i386 symbol prefix, SDL triple and fallback rule.
if(CMAKE_SIZEOF_VOID_P EQUAL 4)
    set(GE_32BIT ON CACHE BOOL "32-bit (i386) build with the old -m32 flags" FORCE)
endif()
if(GE_32BIT)
    add_compile_options(-m32)
endif()

add_compile_options(
    # Use SSE scalar floats so every operation rounds to single precision like
    # the N64 FPU; x87's 80-bit excess precision flips borderline comparisons
    # (it broke the stan.c tile-walk edge test and room visibility in Egypt).
    -msse2
    -mfpmath=sse
    -fno-strict-aliasing
    -fwrapv
    -funsigned-char
    # crash-handler EBP-chain walk (port/src/main.c) needs real frame pointers
    -fno-omit-frame-pointer
    # DWARF in every build (incl. Windows PE): zero runtime cost, and it
    # upgrades crash symbolization from symbol+offset to file:line
    # (addr2line/gdb work on the exe directly)
    -g
    # -O2, keeping the flags that defuse decompiled-code UB (-fno-strict-aliasing
    # -fwrapv -funsigned-char -msse2 -mfpmath=sse); verified pixel-identical to
    # the old -Og build (see docs/port/optimisation-inventory.md).
    -O2
    # (Audit recipe: swap the -w below for -Wreturn-type and rebuild, since
    # falling off a non-void function is live UB at -O2. Keep the tree clean.)
    -w
    # C-only: game code is self-contained against repo-local headers;
    # fast3d C++ needs hosted stdlib and no ms-extensions quirks.
    $<$<COMPILE_LANGUAGE:C>:-ffreestanding>
    $<$<COMPILE_LANGUAGE:C>:-fms-extensions>
    $<$<COMPILE_LANGUAGE:C>:-fcommon>
    # -ffreestanding also drops GCC's builtins: give sqrtf back (bit-exact,
    # see the header). Two items, not SHELL:, so a path with spaces survives.
    $<$<COMPILE_LANGUAGE:C>:-include>
    "$<$<COMPILE_LANGUAGE:C>:${CMAKE_SOURCE_DIR}/src/game/port_mathbuiltins.h>"
)
# GE_EXTRA_OPT (empty by default): flags added AFTER the -O2 above, so they win -
# e.g. "-march=ivybridge;-O3" for one machine's CPU
# (2026-11-20 benchmark). Never an FMA target (-march=haswell / broadwell or
# newer): fused multiply-adds round differently from the players' builds - a
# desync risk; ivybridge has AVX and no FMA.
set(GE_EXTRA_OPT "" CACHE STRING "Compiler flags appended after -O2 (a ;-list), e.g. -march=ivybridge;-O3")
if(GE_EXTRA_OPT)
    add_compile_options(${GE_EXTRA_OPT})
endif()
# -no-pie: the compiled-in asset objects (below) are built -fno-pic so their
# pointer-laden .data needs no PIC indirection; a PIE final link would reject
# their R_386_32 / R_X86_64_32 relocations. MinGW PE has no PIE concept and
# its gcc driver rejects the flag, so it is ELF-only.
# The exe image is itself DL memory (static display lists, oddtextures.c),
# so both platforms pin it at 0x10000000: above the N64 segment range that
# gfx_pc.cpp seg_addr tells apart from host addresses, below the 0x20000000
# memp arena (pcsched.c).
if(GE_32BIT)
    add_link_options(-m32)
endif()
if(WIN32)
    # Statically link libstdc++/libgcc so the exe needs no extra DLLs, pin the
    # image base (--disable-dynamicbase, or the x64 loader may put a PE32+
    # image above 4 GB), and use a 16MB stack (recursive room/portal walks
    # overflow 1MB).
    add_link_options(-static-libgcc -static-libstdc++
                     -Wl,--image-base=0x10000000 -Wl,--disable-dynamicbase
                     -Wl,--stack,16777216
                     -Wl,-Map=${CMAKE_BINARY_DIR}/ge.map)
    link_libraries(dbghelp)
else()
    # ELF, both widths: the default bases (0x08048000 i386, 0x400000 x86-64)
    # put static display lists in the N64 segment-word range (top byte 8, or
    # segment 1 once an x86-64 image passes 12 MB), which seg_addr's window
    # check rejects, so set the base.
    add_link_options(-no-pie -Wl,-Ttext-segment=0x10000000)
endif()

# The game's defines and include path, once: the tree's own (here) and the
# asset objects' hand-built command line (ASSET_C_FLAGS below) both use them.
set(GE_DEFS
    VERSION_US LANG_US REFRESH_NTSC
    LEFTOVERDEBUG LEFTOVERSPECTRUM BUGFIX_R0
    NONMATCHING AVOID_UB _LANGUAGE_C
)
add_compile_definitions(${GE_DEFS})
if(WIN32)
    # MinGW's ANSI-stdio layer defines static inline sprintf/printf wrappers
    # that collide with GE's own sprintf (src/sprintf.c, bespoke semantics).
    add_compile_definitions(__USE_MINGW_ANSI_STDIO=0)
endif()

# port/include: shim<->scheduler interface (port_libultra.h). src/libultra:
# lets vitbl.c resolve <io/viint.h>. Both appended LAST, so no include that
# resolved before can be shadowed.
set(GE_INCLUDE_DIRS . include include/ultra64 include/PR src src/game src/inflate
                    port/include src/libultra)
include_directories(${GE_INCLUDE_DIRS})

# Game logic: everything in src/game.
file(GLOB GAME_SRC CONFIGURE_DEPENDS src/game/*.c)

# Engine layer: the src/*.c files the N64 build compiles, minus N64-only
# machinery the port deletes (boot chain, TLB pager, rmon, usb, crash handler).
file(GLOB ENGINE_SRC_ALL CONFIGURE_DEPENDS src/*.c)
set(ENGINE_EXCLUDE boot tlb_manage tlb_hardwire rmon usb debug crash motor)
# motor.c is GE's own osMotor* implementation over raw PIF-ram DMA - not
# backable by the shim; port/src/motor_stub.c provides the API.
set(ENGINE_SRC)
foreach(f ${ENGINE_SRC_ALL})
    get_filename_component(base ${f} NAME_WE)
    if(NOT base IN_LIST ENGINE_EXCLUDE)
        list(APPEND ENGINE_SRC ${f})
    endif()
endforeach()

# gu math: explicit list — only the files resolving actually-undefined gu/sins/
# coss symbols. Do NOT glob the dir: sqrtf.s/libm_vals.s are asm-backed, and
# sinf.c/cosf.c (fsin/fcos) are superseded by libm sinf/cosf (link -lm below).
set(GU_SRC
    src/libultra/gu/align.c        # guAlignF
    src/libultra/gu/coss.c         # coss (s16 sine-table cosine)
    src/libultra/gu/lookat.c       # guLookAt
    src/libultra/gu/lookatref.c    # guLookAtReflect
    src/libultra/gu/mtxutil.c      # guMtxF2L (+ guMtxIdentF used by ortho/perspective)
    src/libultra/gu/normalize.c    # guNormalize
    src/libultra/gu/ortho.c        # guOrtho
    src/libultra/gu/perspective.c  # guPerspective/guPerspectiveF
    src/libultra/gu/rotate.c       # guRotate/guRotateF
    src/libultra/gu/scale.c        # guScale/guScaleF
    src/libultra/gu/sins.c         # sins (s16 sine-table)
    src/libultra/gu/translate.c    # guTranslate
    # ---- AUDIO: the real AL synthesizer, which only builds Acmd lists that
    # port/src/audio_pc.c executes. bnkf.c is deliberately absent because
    # audio_stubs.c has the big-endian-aware alBnkfNew.
    src/libultra/audio/sl.c
    src/libultra/audio/synthesizer.c
    src/libultra/audio/event.c
    src/libultra/audio/heapinit.c
    src/libultra/audio/heapalloc.c
    src/libultra/audio/cents2ratio.c
    src/libultra/audio/copy.c
    src/libultra/audio/synaddplayer.c
    src/libultra/audio/synallocfx.c
    src/libultra/audio/synallocvoice.c
    src/libultra/audio/syndelete.c
    src/libultra/audio/synfreevoice.c
    src/libultra/audio/synsetfxmix.c
    src/libultra/audio/synsetpan.c
    src/libultra/audio/synsetpitch.c
    src/libultra/audio/synsetpriority.c
    src/libultra/audio/synsetvol.c
    src/libultra/audio/synstartvoice.c
    src/libultra/audio/synstartvoiceparam.c
    src/libultra/audio/synstopvoice.c
    src/libultra/audio/load.c
    src/libultra/audio/save.c
    src/libultra/audio/resample.c
    src/libultra/audio/filter.c
    src/libultra/audio/mainbus.c
    src/libultra/audio/auxbus.c
    src/libultrare/audio/drvrNew.c
    src/libultrare/audio/reverb.c
    src/libultrare/audio/env.c
    # MUSIC: the compressed-MIDI sequencer
    src/libultra/audio/cseq.c
    src/libultra/audio/csplayer.c
    src/libultra/audio/cspgetstate.c
    src/libultra/audio/cspplay.c
    src/libultra/audio/cspsetseq.c
    src/libultra/audio/cspsetvol.c
    src/libultra/audio/cspstop.c
    src/libultra/audio/seqpsetbank.c
    src/libultra/audio/seqplayer.c   # __lookupVoice/__vsVol/__initFromBank... shared voice machinery
    src/libultra/audio/seq.c
)

# ---------------------------------------------------------------------------
# Compiled-in assets.
#
# The N64 build compiles each asset .c into its own elf, so every Model.c reuses
# the same internal symbol names (proptextures, ModelNode_0x018, ...) and
# stan/setup/bg files reuse tile_0/padlist/header. Globbing them into one
# executable would cause thousands of duplicate definitions, so each asset TU is
# compiled separately and objcopy'd so only its file symbol (CarmourguardZ,
# Ump_setupameZ, ...) stays global:
#
#   DIRECT assets define their file symbol in the C; objcopy -G keeps just it.
#   SEG    assets (models, bg) don't define it anywhere (on N64 it's the
#          address of the linked blob). The TU is compiled with
#          -fno-toplevel-reorder -malign-data=abi -fno-common
#          -fno-zero-initialized-in-bss, which reproduces the N64 file layout
#          in .data byte-for-byte, and objcopy --add-symbol plants the file
#          symbol at .data offset 0. The layout must match because
#          load_object_fill_header finds Textures/RootNode by offset arithmetic.
#
# The per-file list is generated (port/generated/asset_manifest.cmake) by
# scripts/port/gen_asset_aliases.py. Rerun it if assets or the link surface
# change; it is not a configure-time glob.
#
# Known caveats: bg .c interior point tables, ANIM_DATA_* streams and
# oddtextures texel data are big-endian blobs.
# Pointer width: the -fno-toplevel-reorder/-malign-data=abi layout matches the
# N64 file only with 4-byte pointers, so the SEG models kept in the exe
# (PORT_ASSET_KEEP_SYMS) are 32-bit-only; the 64-bit build serves them from
# the ROM. -fno-pic on x86-64 needs the -no-pie link above.
if(GE_32BIT)
    set(ASSET_C_ARCH -m32)
else()
    set(ASSET_C_ARCH)
endif()
set(ASSET_C_FLAGS
    -std=gnu11
    ${ASSET_C_ARCH} -malign-data=abi
    -fms-extensions -ffreestanding -fno-strict-aliasing -fwrapv -funsigned-char
    -fno-common -fno-zero-initialized-in-bss -fno-toplevel-reorder -fno-pic
    -Og -w)
# the tree's defines and include path (GE_DEFS / GE_INCLUDE_DIRS above), spelled for a command line
foreach(d ${GE_DEFS})
    list(APPEND ASSET_C_FLAGS -D${d})
endforeach()
foreach(i ${GE_INCLUDE_DIRS})
    if(i STREQUAL ".")
        list(APPEND ASSET_C_FLAGS -I${CMAKE_SOURCE_DIR})
    else()
        list(APPEND ASSET_C_FLAGS -I${CMAKE_SOURCE_DIR}/${i})
    endif()
endforeach()

if(NOT CMAKE_OBJCOPY)
    set(CMAKE_OBJCOPY objcopy)
endif()
set(ASSET_OBJ_DIR ${CMAKE_BINARY_DIR}/asset_obj)
file(MAKE_DIRECTORY ${ASSET_OBJ_DIR})

# i386 PE/COFF prefixes C symbols with `_` (x86-64 PE and ELF don't), so add
# it here to the manifest's C-level names before objcopy uses them (like
# port/include/asmsym.h).
if(WIN32 AND GE_32BIT)
    set(ASSET_SYM_PREFIX "_")
else()
    set(ASSET_SYM_PREFIX "")
endif()

# Every asset comes from the user's ROM except three inline-texture menu models
# (PORT_ASSET_OBJS_KEEP); with GE_ROMDATA_FALLBACK=OFF the rest are dropped and
# their weak file symbols resolve to NULL (ob_end.seg always lives in ob_seg.s).
set(PORT_ASSET_KEEP_SYMS "") # empty: the inline-texture menu models are served from the ROM too (romfile_model.c)
function(port_asset_record obj sym)
    if(PORT_ASSET_KEEP_SYMS AND ${sym} IN_LIST PORT_ASSET_KEEP_SYMS)
        set_property(GLOBAL APPEND PROPERTY PORT_ASSET_OBJS_KEEP ${obj})
    else()
        set_property(GLOBAL APPEND PROPERTY PORT_ASSET_OBJS_SERVED ${obj})
    endif()
endfunction()

# An asset object's dependencies: the compiler's own list of every header the
# TU read (a depfile), where the generator takes one from a custom command -
# Ninja always, the Makefile generators from CMake 3.20. Elsewhere, the old
# hand-kept list: the source and the four headers the asset data is built
# from (setup ai-list bytes come from aicommands2.h's macros, so it must stay
# in it; if an AI macro edit has no effect there, the asset object is stale).
if(CMAKE_GENERATOR MATCHES "Ninja" OR
   (CMAKE_GENERATOR MATCHES "Makefiles" AND NOT CMAKE_VERSION VERSION_LESS 3.20))
    set(ASSET_DEPFILES ON)
else()
    set(ASSET_DEPFILES OFF)
endif()
set(ASSET_HEADER_DEPS
    ${CMAKE_SOURCE_DIR}/src/bondtypes.h
    ${CMAKE_SOURCE_DIR}/src/bondconstants.h
    ${CMAKE_SOURCE_DIR}/src/bondaicommands.h
    ${CMAKE_SOURCE_DIR}/src/aicommands2.h)

# One asset TU -> asset_obj/<sym>.o with only its file symbol global. ARGN =
# extra objcopy arguments (port_add_asset_seg's --add-symbol).
function(port_add_asset src sym)
    set(obj ${ASSET_OBJ_DIR}/${sym}.o)
    if(ASSET_DEPFILES)
        # the depfile names the object as Ninja knows it: relative to the build tree
        file(RELATIVE_PATH objrel ${CMAKE_BINARY_DIR} ${obj})
        set(depflags -MD -MT ${objrel} -MF ${obj}.d)
        set(depargs DEPENDS ${CMAKE_SOURCE_DIR}/${src} DEPFILE ${obj}.d)
    else()
        set(depflags)
        set(depargs DEPENDS ${CMAKE_SOURCE_DIR}/${src} ${ASSET_HEADER_DEPS})
    endif()
    add_custom_command(OUTPUT ${obj}
        COMMAND ${CMAKE_C_COMPILER} ${ASSET_C_FLAGS} ${depflags} -c ${CMAKE_SOURCE_DIR}/${src} -o ${obj}.raw
        COMMAND ${CMAKE_OBJCOPY} -G ${ASSET_SYM_PREFIX}${sym} ${ARGN} ${obj}.raw ${obj}
        ${depargs}
        COMMENT "asset ${sym}" VERBATIM)
    port_asset_record(${obj} ${sym})
endfunction()

# Asset TU whose C defines the file symbol itself (stan/setup/brief/text):
# localize everything else.
function(port_add_asset_direct src sym)
    port_add_asset(${src} ${sym})
endfunction()

# Asset TU with no file symbol of its own (Model.c, bg .c): localize all
# internals and plant the file symbol at .data offset 0 (the file start).
function(port_add_asset_seg src sym)
    port_add_asset(${src} ${sym} --add-symbol ${ASSET_SYM_PREFIX}${sym}=.data:0,global,object)
endfunction()

include(${CMAKE_SOURCE_DIR}/port/generated/asset_manifest.cmake)
get_property(ASSET_OBJS_KEEP GLOBAL PROPERTY PORT_ASSET_OBJS_KEEP)
get_property(ASSET_OBJS_SERVED GLOBAL PROPERTY PORT_ASSET_OBJS_SERVED)
# GE_ROMDATA_FALLBACK OFF: drop the served asset objects (models/bg/setups/
# stans/text/briefs) - the exe then carries none of Rare's data and the ROM
# is mandatory. ON keeps them for the GE_ROMDATA=0 / missing-ROM fallback.
if(GE_ROMDATA_FALLBACK)
    set(ASSET_OBJS ${ASSET_OBJS_KEEP} ${ASSET_OBJS_SERVED})
else()
    set(ASSET_OBJS ${ASSET_OBJS_KEEP})
    message(STATUS "GE_ROMDATA_FALLBACK=OFF: dropping the served asset objects from the exe (ROM mandatory)")
endif()
set_source_files_properties(${ASSET_OBJS} PROPERTIES EXTERNAL_OBJECT TRUE GENERATED TRUE)

# Loose single-TU asset data (unique symbol names; compiled like game code):
set(ASSET_LOOSE_SRC
    assets/oddtextures.c         # s_*image + globalDL_* (texel data is BE: renders wrong until swapped; resolves image_bank externs)
    assets/rarewarelogo.c        # logo data; only reachable once _rarewarelogoSegment* aliases land (romdata wave)
    assets/font_dl.c             # dlBasicGeometry / dlZBufferGeometry / dlFastPipelineSetup: front.c/lv.c/title.c
                                 # gSPDisplayList(&dl...) them BY SYMBOL, so they stay in every build (the fontdl
                                 # SEGMENT copy comes off the ROM); 184 bytes
)
# ROM loading (docs/port/romdata.md): animation + fonts come off the
# user's ROM; these compiled copies stay only for GE_ROMDATA_FALLBACK (below).
set(ASSET_LOOSE_FALLBACK_SRC
    assets/animationtable_data.c    # animation_data segment blob (see animdata.c)
    assets/animationtable_entries.c # animation frame streams (see animdata.c)
    assets/font/fontBankGothic.c # TEXT WAVE: kerning + chartable + glyph bytes (composed by portFontBuildSegments)
    assets/font/fontZurichBold.c # TEXT WAVE: chartable + glyph bytes (kerning not extracted; zeros)
)
# animdata.c rebuilds the N64 animation segment images from these blobs by
# offset arithmetic - they must tile contiguously in declaration order.
# Kept at -Og with the tree at -O2: data-only TUs, layout is the contract.
set_source_files_properties(assets/animationtable_data.c assets/animationtable_entries.c
    PROPERTIES COMPILE_OPTIONS "-fno-toplevel-reorder;-malign-data=abi;-Og")
# ---------------------------------------------------------------------------

# Port layer (grows as PD-derived pieces land; see docs/port/).
file(GLOB PORT_SRC CONFIGURE_DEPENDS port/src/*.c)

# GE_HEADLESS: no SDL at all (null renderer, silent audio), e.g. for a
# GE_32BIT ASan build where no 32-bit SDL exists. GE_SANITIZE adds ASan+UBSan
# (Linux gcc only).
option(GE_HEADLESS "Build without SDL (null renderer, no audio)" OFF)
option(GE_SANITIZE "AddressSanitizer + UBSan build (implies headless)" OFF)
if(GE_SANITIZE)
    # Only default to headless when GE_VIDEO wasn't explicitly requested -
    # a GE_VIDEO=ON + GE_SANITIZE=ON build (real fast3d/SDL3 renderer,
    # e.g. via Docker's from-source 32-bit SDL3) must NOT also pull in
    # headless_stubs.c, or duplicate-definition link errors result
    # (ge_sky_push, gfx_texture_cache_* defined in both gfx_pc.cpp and
    # headless_stubs.c).
    if(NOT GE_VIDEO)
        set(GE_HEADLESS ON)
    endif()
    # -g3 gives file:line in reports and no-sanitize-recover=all makes every UBSan
    # finding fatal; if deliberate decomp UB floods it, exempt specific checks here.
    # alignment is exempt: on 64-bit the rwdata slots (4-byte words) and the
    # setup/intro records are read through structs with 8-byte members, which
    # x86-64 and arm64 handle (docs/port/sdl3-x64-migration.md 1.6).
    add_compile_options(-g3 -fsanitize=address -fsanitize=undefined
                        -fno-sanitize=alignment
                        -fno-omit-frame-pointer -fno-sanitize-recover=all)
    add_link_options(-fsanitize=address -fsanitize=undefined)
    # ASan redzones put gaps between globals and break animdata's contiguous
    # tiling, so exempt the data-only TUs (manifest assets are already
    # uninstrumented).
    set_source_files_properties(assets/animationtable_data.c assets/animationtable_entries.c
        PROPERTIES COMPILE_OPTIONS "-fno-toplevel-reorder;-malign-data=abi;-Og;-fno-sanitize=all")
    set_source_files_properties(assets/oddtextures.c assets/rarewarelogo.c
        assets/font_dl.c assets/font/fontBankGothic.c assets/font/fontZurichBold.c
        PROPERTIES COMPILE_OPTIONS "-fno-sanitize=all")
endif()
if(GE_HEADLESS)
    list(REMOVE_ITEM PORT_SRC
        ${CMAKE_SOURCE_DIR}/port/src/audio_pc.c
        ${CMAKE_SOURCE_DIR}/port/src/video.c
        ${CMAKE_SOURCE_DIR}/port/src/input_pc.c
        ${CMAKE_SOURCE_DIR}/port/src/raphnet.c)
    list(FILTER PORT_SRC EXCLUDE REGEX "/port/src/input_[a-z]+\\.c$")   # the files split out of input_pc.c
else()
    list(REMOVE_ITEM PORT_SRC ${CMAKE_SOURCE_DIR}/port/src/headless_stubs.c)
endif()
# segments.c .incbin's the raw image bank (texture wave); ramrom_data.c
# .incbin's the gunbarrel swirl RLE blob and the 14 attract-demo
# recordings. Give the assembler the include paths and re-assemble when
# the blobs change.
set_source_files_properties(port/src/segments.c PROPERTIES
    COMPILE_OPTIONS "-Wa,-I${CMAKE_SOURCE_DIR}/assets/images/combined;-Wa,-I${CMAKE_SOURCE_DIR}/assets/music"
    OBJECT_DEPENDS "${CMAKE_SOURCE_DIR}/assets/images/combined/combined.bin;${CMAKE_SOURCE_DIR}/assets/music/sfx.ctl;${CMAKE_SOURCE_DIR}/assets/music/sfx.tbl;${CMAKE_SOURCE_DIR}/assets/music/instruments.ctl;${CMAKE_SOURCE_DIR}/assets/music/instruments.tbl;${CMAKE_SOURCE_DIR}/assets/music/music.sbk")
set(PORT_RAMROM_DEMO_BINS
    ramrom_Dam_1 ramrom_Dam_2 ramrom_Facility_1 ramrom_Facility_2
    ramrom_Facility_3 ramrom_Runway_1 ramrom_Runway_2 ramrom_BunkerI_1
    ramrom_BunkerI_2 ramrom_Silo_1 ramrom_Silo_2 ramrom_Frigate_1
    ramrom_Frigate_2 ramrom_Train)
list(TRANSFORM PORT_RAMROM_DEMO_BINS PREPEND ${CMAKE_SOURCE_DIR}/assets/ramrom/)
list(TRANSFORM PORT_RAMROM_DEMO_BINS APPEND .bin)
set_source_files_properties(port/src/ramrom_data.c PROPERTIES
    COMPILE_OPTIONS "-Wa,-I${CMAKE_SOURCE_DIR}/assets"
    OBJECT_DEPENDS "${CMAKE_SOURCE_DIR}/assets/ge007.u.2A4D50.usedby7F008DE4.bin;${PORT_RAMROM_DEMO_BINS}")
# osViModeTable[42]: compile the repo's REAL table (fr.c/sched.c read
# comRegs.hStart/width/xScale + fldRegs[].vStart/yScale/origin from it)
# instead of transcribing data into the shim.
list(APPEND PORT_SRC src/libultrare/io/vitbl.c)

# ---------------------------------------------------------------------------
# Video: fast3d interpreter + SDL3/OpenGL. OFF by default until the
# GE microcode opcode work lands (docs/port/ge-microcode.md); the null
# renderer in pcsched.c stays the headless default.
option(GE_VIDEO "Build the fast3d renderer (SDL3 + OpenGL)" OFF)

# Testing convenience: every solo mission, bonus stage and difficulty
# (incl. 007 mode) selectable regardless of save state. Progression logic
# untouched otherwise - saves still record normally.
option(GE_UNLOCK_ALL "Unlock all missions and difficulties (testing)" OFF)
if(GE_UNLOCK_ALL)
    add_compile_definitions(GE_UNLOCK_ALL=1)
endif()

# By default the exe carries none of Rare's data and exits without the user's ROM.
# -DGE_ROMDATA_FALLBACK=ON keeps compiled-in copies as a no-ROM fallback (see docs/port/romdata.md).
option(GE_ROMDATA_FALLBACK "Keep compiled-in copies of the ROM-served asset classes (GE_ROMDATA=0 / missing-ROM fallback)" OFF)
# The compiled-in SEG assets reproduce the N64 file layout only with 4-byte
# pointers (ASSET_C_FLAGS above), so the fallback is 32-bit-only. GE_32BIT is
# forced ON above whenever the toolchain itself is 32-bit.
if(GE_ROMDATA_FALLBACK AND NOT GE_32BIT)
    message(FATAL_ERROR "GE_ROMDATA_FALLBACK=ON needs a 32-bit build (-DGE_32BIT=ON): the compiled-in asset layout assumes 4-byte pointers")
endif()
if(GE_ROMDATA_FALLBACK)
    set_source_files_properties(port/src/segments.c port/src/ramrom_data.c port/src/romdata.c port/src/animdata.c
        PROPERTIES COMPILE_DEFINITIONS GE_ROMDATA_FALLBACK=1)
    list(APPEND ASSET_LOOSE_SRC ${ASSET_LOOSE_FALLBACK_SRC})
endif()

if(GE_VIDEO)
    enable_language(CXX)
    set(CMAKE_CXX_STANDARD 20) # gfx_cc.h uses operator<=> (PD builds C++20)
    set(FAST3D_SRC
        port/fast3d/gfx_pc.cpp
        port/fast3d/gfx_cc.cpp
        port/fast3d/gfx_cc_glsl.cpp
        port/fast3d/gfx_opengl.cpp
        port/fast3d/gfx_sdl3.cpp
        port/fast3d/glad/glad.c
    )
    add_compile_definitions(GE_VIDEO=1)

    # GE_GPU: the SDL_GPU renderer beside GL ([display] renderer=gpu,
    # docs/port/sdl-gpu-renderer.md). Shaders are compiled at runtime with
    # shaderc (GLSL -> SPIR-V) and converted with spirv-cross (SPIR-V -> MSL),
    # both linked statically. ON by default when both are found for a 64-bit
    # build: Linux from the distro's packages, MinGW from
    # scripts/port/build_gpu_mingw.sh (third_party/gpu-mingw/<triple>, or
    # GE_GPU_MINGW_ROOT). The i386 builds have no such libraries.
    if(WIN32)
        if(GE_32BIT)
            set(GE_GPU_MINGW_TRIPLE i686-w64-mingw32)
        else()
            set(GE_GPU_MINGW_TRIPLE x86_64-w64-mingw32)
        endif()
        set(GE_GPU_MINGW_ROOT "${CMAKE_SOURCE_DIR}/third_party/gpu-mingw/${GE_GPU_MINGW_TRIPLE}"
            CACHE PATH "shaderc + spirv-cross built for MinGW (scripts/port/build_gpu_mingw.sh)")
        # only that folder: the toolchain file confines finds to the MinGW
        # sysroot, and lifting that alone lets the host's /usr/include win
        set(GE_GPU_FIND_INC PATHS ${GE_GPU_MINGW_ROOT}/include NO_DEFAULT_PATH NO_CMAKE_FIND_ROOT_PATH)
        set(GE_GPU_FIND_LIB PATHS ${GE_GPU_MINGW_ROOT}/lib NO_DEFAULT_PATH NO_CMAKE_FIND_ROOT_PATH)
    else()
        set(GE_GPU_FIND_INC)
        set(GE_GPU_FIND_LIB)
    endif()
    find_path(GE_SHADERC_INCLUDE shaderc/shaderc.h ${GE_GPU_FIND_INC})
    find_library(GE_SHADERC_LIB NAMES libshaderc_combined.a shaderc_combined ${GE_GPU_FIND_LIB})
    find_path(GE_SPVC_INCLUDE spirv_cross/spirv_cross_c.h ${GE_GPU_FIND_INC})
    find_library(GE_SPVC_LIB NAMES libspirv-cross-c.a spirv-cross-c ${GE_GPU_FIND_LIB})
    if(GE_SHADERC_INCLUDE AND GE_SHADERC_LIB AND GE_SPVC_INCLUDE AND GE_SPVC_LIB AND NOT GE_32BIT)
        set(GE_GPU_DEFAULT ON)
    else()
        set(GE_GPU_DEFAULT OFF)
    endif()
    option(GE_GPU "Build the SDL_GPU renderer (needs shaderc and spirv-cross)" ${GE_GPU_DEFAULT})
    if(GE_GPU)
        if(NOT (GE_SHADERC_INCLUDE AND GE_SHADERC_LIB AND GE_SPVC_INCLUDE AND GE_SPVC_LIB))
            message(FATAL_ERROR "GE_GPU=ON needs shaderc (libshaderc-dev) and spirv-cross (libspirv-cross-c-shared-dev; "
                                "for MinGW, scripts/port/build_gpu_mingw.sh); "
                                "found shaderc '${GE_SHADERC_LIB}', spirv-cross '${GE_SPVC_LIB}'")
        endif()
        list(APPEND FAST3D_SRC port/fast3d/gfx_sdlgpu.cpp port/fast3d/gfx_gpu_shaders.cpp)
        add_compile_definitions(GE_GPU=1 GE_GPU_MSL=1)
        message(STATUS "GE_GPU: SDL_GPU renderer on (shaderc ${GE_SHADERC_LIB}, spirv-cross ${GE_SPVC_LIB})")
    else()
        message(STATUS "GE_GPU: SDL_GPU renderer off (renderer=gpu falls back to GL); shaderc / spirv-cross "
                       "for this target not found, or -DGE_GPU=OFF")
    endif()
else()
    set(FAST3D_SRC)
    # video.c/input_pc.c/raphnet.c are GE_VIDEO-only; exclude them from the port glob.
    list(REMOVE_ITEM PORT_SRC
        ${CMAKE_SOURCE_DIR}/port/src/video.c
        ${CMAKE_SOURCE_DIR}/port/src/input_pc.c
        ${CMAKE_SOURCE_DIR}/port/src/raphnet.c)
    list(FILTER PORT_SRC EXCLUDE REGEX "/port/src/input_[a-z]+\\.c$")   # the files split out of input_pc.c
endif()


add_executable(ge ${GAME_SRC} ${ENGINE_SRC} ${GU_SRC} ${PORT_SRC}
               ${ASSET_LOOSE_SRC} ${ASSET_OBJS} ${FAST3D_SRC})
# The executable is named ProjectMidas, but the CMake target stays `ge` so build
# scripts keep working, and ge_direct.log/Profiles keep their names.
set_target_properties(ge PROPERTIES OUTPUT_NAME ProjectMidas)
# The exe's own icon (Explorer, a pinned taskbar entry): port/win/ProjectMidas.ico,
# generated with the window icon by scripts/port/make_icon.py.
if(WIN32)
    enable_language(RC)
    target_sources(ge PRIVATE ${CMAKE_SOURCE_DIR}/port/win/ProjectMidas.rc)
    # No console window: the GUI subsystem, keeping main() as the entry (unlike
    # -mwindows, which wants WinMain). The log goes to ge_direct.log instead
    # (main.c portDirectLaunchLog); redirected runs keep their output.
    target_link_options(ge PRIVATE -Wl,--subsystem,windows)
endif()

# Project Midas build stamp: <git commit count>-<YYYYMMDD>, regenerated on
# every build (scripts/port/buildinfo.cmake has the why). sysstubs.c owns the
# string; the legal screen and the `ge: sys: build` log line both read it.
add_custom_target(ge_buildinfo
    COMMAND ${CMAKE_COMMAND} -DSRC=${CMAKE_SOURCE_DIR}
            -DOUT=${CMAKE_BINARY_DIR}/generated/port_buildinfo.h
            -P ${CMAKE_SOURCE_DIR}/scripts/port/buildinfo.cmake
    BYPRODUCTS ${CMAKE_BINARY_DIR}/generated/port_buildinfo.h
    COMMENT "build stamp"
    VERBATIM)
add_dependencies(ge ge_buildinfo)
# GE_BUILD_NAME="CLOSED NETPLAY": a named build - the window title and the
# legal screen's build line read "<name> Build <YYYYMMDD>" (the day it was
# built) in place of "<branch> Build <count>-<YYYYMMDD>". Empty = as ever.
set(GE_BUILD_NAME "1.1.0" CACHE STRING "A named build: shown with the build date in place of the branch and build number; empty = the branch")
if(GE_BUILD_NAME)
    set_source_files_properties(${CMAKE_SOURCE_DIR}/port/src/sysstubs.c PROPERTIES COMPILE_DEFINITIONS "GE_BUILD_NAME=\"${GE_BUILD_NAME}\"")
    message(STATUS "NAMED BUILD: ${GE_BUILD_NAME}")
endif()
target_include_directories(ge PRIVATE ${CMAKE_BINARY_DIR}/generated)

# SOFT RESET range table (docs/port/soft-reset.md): the game's .data/.bss/
# COMMON ranges, from THIS link's map, written next to the exe as ge.snap.
# Ships with ge.exe; without it (or stale) soft reset says unavailable.
if(WIN32)
    find_package(Python3 COMPONENTS Interpreter)
    if(Python3_FOUND)
        add_custom_command(TARGET ge POST_BUILD
            COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/scripts/port/gen_softreset_ranges.py
                    ${CMAKE_BINARY_DIR}/ge.map $<TARGET_FILE:ge> ${CMAKE_SOURCE_DIR}
                    $<TARGET_FILE_DIR:ge>/ge.snap
            COMMENT "soft reset range table (ge.snap)"
            VERBATIM)
    endif()
endif()


# libm: sinf/cosf/sqrtf (math_sincos.s and gu asm on N64; libm on PC).
target_link_libraries(ge m)

if(GE_VIDEO)
    if(WIN32)
        # the SDL3 MinGW development package: third_party/ by default, or
        # SDL3_MINGW_ROOT (the Docker image unpacks it in the home folder).
        # The package has one subfolder per target; pick it by pointer width.
        if(GE_32BIT)
            set(SDL3_MINGW_TRIPLE i686-w64-mingw32)
        else()
            set(SDL3_MINGW_TRIPLE x86_64-w64-mingw32)
        endif()
        set(SDL3_MINGW_ROOT "" CACHE PATH "SDL3 MinGW package's target folder (default: third_party/SDL3-3.4.18/<x86_64|i686>-w64-mingw32)")
        if(SDL3_MINGW_ROOT)
            set(SDL3_ROOT ${SDL3_MINGW_ROOT})
        else()
            set(SDL3_ROOT ${CMAKE_SOURCE_DIR}/third_party/SDL3-3.4.18/${SDL3_MINGW_TRIPLE})
        endif()
        # the code includes <SDL3/SDL.h>, so only the package's include/ root
        target_include_directories(ge PRIVATE ${SDL3_ROOT}/include)
        # the system libs are what the DLL import library still needs
        target_link_libraries(ge ${SDL3_ROOT}/lib/libSDL3.dll.a opengl32 gdi32 imm32 winmm setupapi hid version ole32 oleaut32)
        # the game needs SDL3.dll beside the exe
        add_custom_command(TARGET ge POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different ${SDL3_ROOT}/bin/SDL3.dll $<TARGET_FILE_DIR:ge>)
    else()
        # SDL3: set SDL3_LINUX_ROOT to a self-built prefix (include/SDL3,
        # lib/libSDL3.so; CI's cached, user-writable install, avoiding a
        # system-wide /usr install; Ubuntu 24.04 has no libsdl3-dev). Without
        # it, the distro's libsdl3-dev (Debian 13, Ubuntu 25.04+) is linked by
        # name. That also covers GE_32BIT with a multiarch libsdl3-dev:i386:
        # gcc -m32 searches the i386 libdir itself, where find_package(SDL3)
        # would not (-m32 is a compile option, so CMake still thinks the
        # toolchain is 64-bit and SDL3ConfigVersion rejects every 32-bit SDL3).
        set(SDL3_LINUX_ROOT "" CACHE PATH "self-built SDL3 install prefix matching the pointer width (include/SDL3, lib/libSDL3.so)")
        if(SDL3_LINUX_ROOT)
            target_include_directories(ge PRIVATE ${SDL3_LINUX_ROOT}/include)
            target_link_libraries(ge ${SDL3_LINUX_ROOT}/lib/libSDL3.so GL dl pthread)
            # the game needs libSDL3.so.0 beside the exe (as SDL3.dll above): the
            # prefix exists only on the machine that built it (a Docker build's
            # $HOME). $ORIGIN first, appended so a CMAKE_BUILD_RPATH survives.
            set_property(TARGET ge APPEND PROPERTY BUILD_RPATH "\$ORIGIN" ${SDL3_LINUX_ROOT}/lib)
            add_custom_command(TARGET ge POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E copy_if_different ${SDL3_LINUX_ROOT}/lib/libSDL3.so.0 $<TARGET_FILE_DIR:ge>)
        else()
            target_link_libraries(ge SDL3 GL dl pthread)
        endif()
    endif()
    if(GE_GPU)
        # Debian/Ubuntu's libshaderc_combined.a leaves glslang and SPIRV-Tools
        # out: add their static libraries when they sit beside it
        get_filename_component(GE_SHADERC_DIR ${GE_SHADERC_LIB} DIRECTORY)
        get_filename_component(GE_SPVC_DIR ${GE_SPVC_LIB} DIRECTORY)
        set(GE_GPU_LIBS ${GE_SHADERC_LIB})
        foreach(l glslang MachineIndependent GenericCodeGen OSDependent SPIRV SPIRV-Tools-opt SPIRV-Tools)
            if(EXISTS ${GE_SHADERC_DIR}/lib${l}.a)
                list(APPEND GE_GPU_LIBS ${GE_SHADERC_DIR}/lib${l}.a)
            endif()
        endforeach()
        list(APPEND GE_GPU_LIBS ${GE_SPVC_LIB})
        foreach(l msl glsl hlsl cpp reflect util core)
            if(EXISTS ${GE_SPVC_DIR}/libspirv-cross-${l}.a)
                list(APPEND GE_GPU_LIBS ${GE_SPVC_DIR}/libspirv-cross-${l}.a)
            endif()
        endforeach()
        target_include_directories(ge PRIVATE ${GE_SHADERC_INCLUDE} ${GE_SPVC_INCLUDE})
        target_link_libraries(ge ${GE_GPU_LIBS})
    endif()
    # the files a release ships beside the game, so a fresh build runs the
    # same: controller mappings and layouts (without them a new install has
    # no default binds), the ini help and the base shader list
    add_custom_command(TARGET ge POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            ${CMAKE_SOURCE_DIR}/tools/gamecontrollerdb.txt
            ${CMAKE_SOURCE_DIR}/tools/gamecontrollerdefault.txt
            ${CMAKE_SOURCE_DIR}/tools/midas_ini_help.txt
            $<TARGET_FILE_DIR:ge>
        COMMAND ${CMAKE_COMMAND} -E make_directory $<TARGET_FILE_DIR:ge>/Data
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            ${CMAKE_SOURCE_DIR}/tools/shaders_base.txt $<TARGET_FILE_DIR:ge>/Data/shaders_base.txt)
endif()
# ProjectMidas.syms: the function map crash reports name stack frames from
# (port/src/crash_report.c, docs/port/crash-reports.md); ships beside the exe
add_custom_command(TARGET ge POST_BUILD
    COMMAND ${CMAKE_COMMAND} -DNM=${CMAKE_NM} -DIN=$<TARGET_FILE:ge>
        -DOUT=$<TARGET_FILE_DIR:ge>/ProjectMidas.syms -P ${CMAKE_SOURCE_DIR}/scripts/port/gen_syms.cmake)
