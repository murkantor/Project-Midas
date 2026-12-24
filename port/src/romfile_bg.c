/**
 * romfile_bg.c - the bg (level geometry) preprocess pass.
 *
 * A bg file arrives from the cart as the N64 memory image: an uncompressed
 * big-endian front matter (bg_header, room_data_table,
 * global_visibility_commands, portal_data_table, portal point structs) with
 * segment-0x0F offsets, followed by per-room geometry as 1172-compressed blobs.
 * The bg file is used in place (obGetBGFileData); BG_SEG_TO_PTR resolves the
 * offsets and the existing room-streaming path handles the compressed geometry,
 * so this pass only byteswaps the front matter to native and leaves offsets as
 * offsets.
 *
 * Field widths (verified against the cart and the compiled bg object, docs/port/romdata.md 12b):
 *   bg_header            5 x W4 (RESERVED, room*, portal*, vis*, PADDING)
 *   room_data_table      6 x W4 per entry (3 offsets + f32 x/y/z)
 *   global vis commands {u8 type; u8 length; u8 pad[2]; s32 arg}: word0 is
 *   bytes (no swap), only the s32 arg swaps
 *   portal_data_table offset_portal W4; room1/room2 bytes; control_bytes is the
 *   cart's [cb1][cb2] pair, already in runtime order
 *   portal_N_point       u8 numpoints + 3 pad, then N x coord3d (3 x f32 = W4)
 *
 * The compiled bg needs load-time fixups (portSwapGlobalVisCommands /
 * portSwapPortalControlBytes) because its data was baked as native-endian
 * literals; for a served bg bg.c skips them (romdataFileServed) and this pass
 * replaces them. It converts in place in the writable ROM arena, once per file.
 */
#include <stdio.h>
#include "port_util.h"
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <ultra64.h>
#include "bondtypes.h"
#include "bg.h"

/* port_console.c: same output as the fprintf(stderr, ...) this replaced,
 * plus a silent copy in the tilde console ring (spec section 7). */
extern void portConLogf(const char *fmt, ...);

#if UINTPTR_MAX > 0xFFFFFFFFu
static void romfileBgWiden(u8 *data, u32 size, u32 roomOff, u32 visOff, u32 portalTableOff, const char *name);
#endif

#define BG_MAX_CONVERTED 256   /* a file not recorded here is byte-swapped again at its next load; carts with about 104 levels exist (romdata_tables.c) */
static const u8 *bg_converted[BG_MAX_CONVERTED];
static s32 bg_convertedCount;

/* SOFT RESET INTO ANOTHER CART (romdata.c romdataReload): the list holds
 * addresses inside the OLD cart's image, and the new one may land at the same
 * addresses with unconverted bytes. Never for a same-cart reset - that image
 * stays converted. */
void portBgSoftReset(void)
{
    extern void portWidenForgetBg(void); /* romfile_widen.c: the old image's 64-bit room/portal blocks */

    bg_convertedCount = 0;
    portWidenForgetBg();
}

/* Convert a served bg file's front matter to host layout, in place. Returns 1
 * (idempotent - a second call on the same file is a no-op). */
s32 romfileBgConvert(u8 *data, u32 size, const char *name)
{
    u32 roomOff, portalTableOff, visOff, o;
    u32 binStart, portalRegion;
    s32 i;
    u32 rooms = 0, vis = 0, portals = 0;

    if (data == NULL || size < 0x14) {
        return 0;
    }
    for (i = 0; i < bg_convertedCount; i++) {
        if (bg_converted[i] == data) {
            return 1; /* already converted (stage reload) */
        }
    }

    /* header offsets are still big-endian here; strip the 0x0F segment tag */
    roomOff = portBe32(data + 4) & 0x00FFFFFFu;
    portalTableOff = portBe32(data + 8) & 0x00FFFFFFu;
    visOff = portBe32(data + 0xc) & 0x00FFFFFFu;

    /* the room binaries begin right after the portal region; find their start
     * from the smallest room-table binary offset (read BE, before the swap) so
     * the portal walk below knows where to stop */
    binStart = size;
    if (roomOff <= visOff && visOff <= size) {
        for (o = roomOff; o + 24 <= visOff; o += 24) {
            u32 k;
            for (k = 0; k < 3; k++) {          /* point / pri / sec binary offsets */
                u32 b = portBe32(data + o + k * 4) & 0x00FFFFFFu;
                if (b != 0 && b < binStart) {
                    binStart = b;
                }
            }
        }
    }

    /* bg_header: 5 x W4 */
    portSwap4Run(data, 5);

    /* room_data_table [roomOff, visOff): every field is W4 (3 offsets + f32
     * x/y/z), so the whole span swaps as W4 words */
    if (roomOff <= visOff && visOff <= size) {
        portSwap4Run(data + roomOff, (visOff - roomOff) / 4u);
        rooms = (visOff - roomOff) / 24u;
    }

    /* global_visibility_commands [visOff, portalTableOff): 8-byte commands,
     * word 0 is the {type,length,pad,pad} byte image (no swap), word 1 is the
     * s32 arg (W4). Trailing padding swaps harmlessly (zero). */
    if (visOff <= portalTableOff && portalTableOff <= size) {
        for (o = visOff; o + 8 <= portalTableOff; o += 8) {
            portSwap4Run(data + o + 4, 1);
            vis++;
        }
    }

    /* portal_data_table [portalTableOff, portalRegion): 8-byte entries
     * {offset_portal W4; u8 room1; u8 room2; u8 cb1; u8 cb2} until the NULL
     * offset_portal terminator. Only offset_portal swaps; the room and control
     * bytes keep the cart order. */
    portalRegion = size;
    if (portalTableOff <= size) {
        for (o = portalTableOff; o + 8 <= size; o += 8) {
            if (portBe32(data + o) == 0) {
                portalRegion = o + 8; /* portals begin after the NULL entry */
                break;
            }
            portSwap4Run(data + o, 1);                    /* offset_portal */
        }
    }

    /* Portal point structs are laid out consecutively as {u8 numpoints; u8
     * pad[3]; numpoints x coord3d}, so walk them linearly and swap the floats.
     * This covers every portal exactly once, including ones shared by several
     * table entries and orphans no entry references, where a reference-driven
     * swap would double-swap or miss them. */
    if (portalRegion < binStart && binStart <= size) {
        o = portalRegion;
        while (o + 4 <= binStart) {
            u32 n = data[o];
            u32 span;
            if (n == 0) {
                o += 4; /* zero padding between the table and the portals, or
                         * between portals (cradle) - skip and keep scanning */
                continue;
            }
            if (n > 32) {
                break; /* not a portal header - misalignment guard */
            }
            span = 4u + n * 12u;
            if (o + span > binStart) {
                break;
            }
            portSwap4Run(data + o + 4, n * 3u);
            o += span;
            portals++;
        }
    }

    if (bg_convertedCount < BG_MAX_CONVERTED) {
        bg_converted[bg_convertedCount++] = data;
    } else {
        portConLogf("ge: romdata: bg %s: the converted list is full (%d) - this file will be converted twice if loaded again\n",
                name ? name : "?", BG_MAX_CONVERTED);
    }
    portConLogf("ge: romdata: bg %-20s converted (%u rooms, %u vis cmds, %u portals)\n",
            name ? name : "?", rooms, vis, portals);
#if UINTPTR_MAX > 0xFFFFFFFFu
    romfileBgWiden(data, size, roomOff, visOff, portalTableOff, name);
#endif
    return 1;
}

/* ==== 64-bit: host-layout room and portal tables ======================= */

#include "port_widen.h"
#if PORT_WIDEN
/* bg.c reads the room table as bg_room_data[] and the portal table as
 * bg_portal_data_entry[], both with pointer members, so on 64-bit they cannot
 * overlay the converted image (24 -> 40 and 8 -> 16 bytes). Copy both into a
 * pinned host-layout block and point the header words at the copies: the
 * values inside stay the file's 0x0F offsets, which BG_SEG_TO_PTR resolves as
 * before, and a word at or above 0x400000 passes through it as a pointer,
 * which is how bg.c already finds compiled-in tables. The block is keyed by
 * the image so a stage reload reuses it (the in-place offset_portal rebase in
 * load_bg_file is then a no-op on the already-real pointers). */
static void romfileBgWiden(u8 *data, u32 size, u32 roomOff, u32 visOff, u32 portalTableOff, const char *name)
{
    u32 rooms = (roomOff <= visOff && visOff <= size) ? (visOff - roomOff) / 24u : 0;
    u32 portals = 0, o, i, total;
    u8 *block;
    bg_room_data *hr;
    bg_portal_data_entry *hp;
    u32 w;
    static s32 announced;

    for (o = portalTableOff; o + 8 <= size; o += 8) {
        portals++;
        memcpy(&w, data + o, 4);
        if (w == 0) {
            break; /* the NULL terminator is part of the table */
        }
    }
    if (rooms == 0 || portals == 0) {
        portConLogf("ge: romdata: bg %s: no room or portal table to rebuild - cannot run\n", name ? name : "?");
        exit(1);
    }
    total = rooms * sizeof(bg_room_data) + 16 + portals * sizeof(bg_portal_data_entry);
    block = (u8 *) portWidenAlloc(PORT_WIDEN_TAG_BG, (u32) (uintptr_t) data, total, "bg tables");
    hr = (bg_room_data *) block;
    for (i = 0; i < rooms; i++) {
        portWidenCopy(&hr[i], data + roomOff + i * 24, &kLayout_bg_room_data, 24);
    }
    hp = (bg_portal_data_entry *) (block + ((rooms * sizeof(bg_room_data) + 15u) & ~15u));
    for (i = 0; i < portals; i++) {
        portWidenCopy(&hp[i], data + portalTableOff + i * 8, &kLayout_bg_portal_data_entry, 8);
    }
    w = (u32) (uintptr_t) hr;
    memcpy(data + 4, &w, 4);
    w = (u32) (uintptr_t) hp;
    memcpy(data + 8, &w, 4);
    if (!announced) {
        announced = 1;
        portConLogf("ge: romdata: 64-bit: bg room/portal tables are rebuilt in host layout (first: %s, %u rooms, %u portals)\n",
                name ? name : "?", rooms, portals);
    }
}
#endif
