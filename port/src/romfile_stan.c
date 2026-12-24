/**
 * romfile_stan.c - the stan (collision tile) preprocess pass for ROM loading.
 *
 * A stan file (Tbg_<lvl>_all_p_stanZ) is laid out as:
 *   [u32 unk1][u32 firstTile offset][u32 room offsets ... 0][tiles back to back]
 * Each tile is an 8-byte header {u32 id:24 room:8; u16 mid; u16 tail} followed
 * by pointCount x {s16 x,y,z; u16 link} (list_of_tilesizes[pointCount] bytes).
 *
 * stan.c's portStanPack builds exactly this packed shape from the compiled-in
 * stans, with real pointers in the header. The ROM file already has that shape,
 * so this pass converts it in place and the game uses it directly:
 *  - header: unk1 = 0, and firstTile plus every room slot become base + offset;
 *  - tile word 0: N64 packs id high and room low, GCC packs the bitfields
 *    LSB-first, so the host word is the N64 word rotated right by 8;
 *  - mid / tail: four 4-bit fields each, so the host halfword is the N64
 *    halfword with its nibbles reversed (stan.h's STAN_PTCOUNT / STAN_MID_NIB match);
 *  - points: s16 x y z and u16 link are byte-swapped.
 *
 * GE_ROMDATA_FALLBACK builds compare the converted image byte-for-byte against
 * portStanPack's output (pointer words compared as offsets).
 */
#include <stdio.h>
#include "port_util.h"
#include <string.h>
#include <ultra64.h>
#include "bondtypes.h"
#include "port_hostptr.h"

/* port_console.c: same output as the fprintf(stderr, ...) this replaced,
 * plus a silent copy in the tilde console ring (spec section 7). */
extern void portConLogf(const char *fmt, ...);

extern u8 list_of_tilesizes[];                                  /* stan.c: bytes per pointCount */
extern struct StanPrefixRecord *portStanPackForProbe(struct StanPrefixRecord *file); /* stan.c */

static void put32(u8 *p, u32 v)
{
    memcpy(p, &v, 4);
}


static void swap16(u8 *p)
{
    u8 t = p[0];
    p[0] = p[1];
    p[1] = t;
}

/* N64 halfword (BE bytes) with nibbles reversed -> host u16 */
static void nibbleReverse(u8 *p)
{
    u16 v = (u16) (((u16) p[0] << 8) | p[1]);
    u16 r = (u16) (((v & 0xF) << 12) | ((v & 0xF0) << 4) | ((v >> 4) & 0xF0) | (v >> 12));
    memcpy(p, &r, 2);
}

s32 romfileStanConvert(u8 *data, u32 size, const char *name, const u8 *compiled)
{
    u32 first, o, nrooms, ntiles = 0;
    u32 i;

    if (size < 16) {
        portConLogf("ge: romdata: stan %s: %u bytes is no stan file\n", name, size);
        return 0;
    }
#if UINTPTR_MAX > 0xFFFFFFFFu
    /* the tile pointers below are stored as 32-bit words: on 64-bit the
     * buffer must be inside the pinned window (port_hostptr.h) or they would
     * truncate; a 32-bit pointer always fits */
    if (!PORT_IS_HOST_ADDR32(data) || !PORT_IS_HOST_ADDR32(data + size)) {
        portConLogf("ge: romdata: stan %s: buffer %p is outside the 32-bit window - pointers would truncate\n", name, (void *) data);
        return 0;
    }
#endif
    first = portBe32(data + 4);
    for (nrooms = 0; 8 + nrooms * 4 < size && portBe32(data + 8 + nrooms * 4) != 0; nrooms++) {
    }
    if (first != 8 + (nrooms + 1) * 4 || first >= size) {
        portConLogf("ge: romdata: stan %s: first tile at 0x%X but the room table ends at 0x%X (%u rooms) - not a stan?\n",
                name, first, 8 + (nrooms + 1) * 4, nrooms);
        return 0;
    }
    put32(data, 0);
    put32(data + 4, (u32) (uintptr_t) (data + first));
    for (i = 0; i < nrooms; i++) {
        u32 off = portBe32(data + 8 + i * 4);
        if (off < first || off >= size) {
            portConLogf("ge: romdata: stan %s: room %u tile offset 0x%X outside the tiles (0x%X..0x%X)\n", name, i, off, first, size);
            return 0;
        }
        put32(data + 8 + i * 4, (u32) (uintptr_t) (data + off));
    }
    /* the zero terminator after the rooms stays zero */

    o = first;
    while (o + 8 <= size) {
        u32 w0 = portBe32(data + o);
        u32 count, tsize, p;
        if (w0 == 0) {
            break; /* the tile walk's end sentinel (stanBuildRoomData: while (*(u32 *)tile)) */
        }
        count = ((u32) data[o + 6] >> 4) & 0xF; /* N64 tail: pointCount is the top nibble */
        tsize = (count <= 10) ? list_of_tilesizes[count] : 0;
        if (tsize == 0 || o + tsize > size) {
            portConLogf("ge: romdata: stan %s: tile %u at 0x%X has %u points (size %u) - walk stopped\n", name, ntiles, o, count, tsize);
            return 0;
        }
        put32(data + o, (w0 >> 8) | (w0 << 24)); /* id:24 | room:8 -> GCC LSB-first unit */
        nibbleReverse(data + o + 4);
        nibbleReverse(data + o + 6);
        for (p = 0; p < count; p++) {
            u8 *pt = data + o + 8 + p * 8;
            swap16(pt);
            swap16(pt + 2);
            swap16(pt + 4);
            swap16(pt + 6);
        }
        o += tsize;
        ntiles++;
    }

    if (compiled != NULL) {
        const u8 *packed = (const u8 *) portStanPackForProbe((struct StanPrefixRecord *) compiled);
        u32 m = 0, hdrbad = 0;
        if (packed != NULL) {
            /* header: compare pointer words as offsets from each image's base */
            for (i = 1; i < 2 + nrooms; i++) {
                u32 a = *(const u32 *) (packed + i * 4) - (u32) (uintptr_t) packed;
                u32 b = *(const u32 *) (data + i * 4) - (u32) (uintptr_t) data;
                if (a != b) hdrbad++;
            }
            for (i = first; i < o; i++) {
                if (packed[i] != data[i]) {
                    if (m < 4) { /* name the first few: which tile, which byte */
                        u32 t = first, ti = 0;
                        while (t + 8 <= o) {
                            u32 cnt = data[t + 6] & 0xF; /* host tail: pointCount low nibble */
                            u32 sz = (cnt <= 10) ? list_of_tilesizes[cnt] : 8;
                            if (i < t + sz) break;
                            t += sz;
                            ti++;
                        }
                        portConLogf("ge: romdata: stan  %s: diff at 0x%X = tile %u +%u: packed %02X rom-derived %02X\n",
                                name, i, ti, i - t, packed[i], data[i]);
                    }
                    m++;
                }
            }
        }
        if (packed != NULL && m == 0 && hdrbad == 0) {
            portConLogf("ge: romdata: stan  %-18s identical to the packed compiled-in stan (%u tiles, %u rooms, %u bytes)\n", name, ntiles, nrooms, o);
        } else {
            portConLogf("ge: romdata: stan  %-18s DIFFERS from the packed compiled-in stan: %u header slots, %u tile bytes (a mod - expected - or a converter bug)\n",
                    name, hdrbad, m);
        }
    } else {
        portConLogf("ge: romdata: stan  %-18s converted (%u tiles, %u rooms, %u bytes)\n", name, ntiles, nrooms, o);
    }
    return 1;
}

/* ==== 64-bit: host-layout prefix ======================================= */

#include "port_widen.h"
#if PORT_WIDEN
/* stan.c reads the file header as struct StanPrefixRecord { s32; StandTile
 * *ptr_firstroom; } followed by room pointers, which on 64-bit puts
 * ptr_firstroom at offset 8 and makes the slots 8 bytes, so the 4-byte-slot
 * header converted above cannot be overlaid. Hand bg.c a pinned host-layout
 * prefix instead (the tiles themselves have no pointers and stay in the
 * image); keyed by the image so a reload reuses it. */
void *romfileStanHostPrefix(void *image)
{
    u8 *data = (u8 *) image;
    u32 nrooms, i, w;
    uintptr_t *host;
    static s32 announced;

    for (nrooms = 0;; nrooms++) {
        memcpy(&w, data + 8 + nrooms * 4, 4);
        if (w == 0) {
            break;
        }
    }
    host = (uintptr_t *) portWidenAlloc(PORT_WIDEN_TAG_STAN, (u32) (uintptr_t) data,
                                        (u32) ((2 + nrooms + 1) * sizeof(uintptr_t)), "stan prefix");
    host[0] = 0; /* stanfile */
    for (i = 0; i < nrooms + 2; i++) {
        memcpy(&w, data + 4 + i * 4, 4);
        host[1 + i] = (uintptr_t) w; /* ptr_firstroom, then the rooms and the NULL */
    }
    if (!announced) {
        announced = 1;
        portConLogf("ge: romdata: 64-bit: stan prefixes are rebuilt in host layout (first: %u rooms)\n", nrooms);
    }
    return host;
}
#endif
