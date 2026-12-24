/**
 * Animation wave (docs/port/phase2-decisions.md D9): build the runtime
 * animation segment images from the compiled-in asset data.
 *
 * On N64 two ROM segments feed the animation system:
 *  - animation_data (0xE7E0): ModelAnimation headers + root-motion bit
 *    descriptors + small bit-streams. alloc_load_expand_ani_table copies it
 *    into a memp allocation (ptr_animation_table) and expand_ani_table_entries
 *    rewrites the offset fields into pointers.
 *  - animation_entries (0x169EC0): the per-frame bit-stream data, streamed
 *    with romCopy at anim->address + frame offsets.
 *
 * The compiled-in C (assets/animationtable_data.c / animationtable_entries.c)
 * stores the segments as u32 words holding the BIG-ENDIAN word values, so on
 * a little-endian host the in-memory BYTES are word-swapped relative to the
 * N64 image. Consumers are mixed-granularity:
 *  - bit-stream decoders (model.c modelAnimReadRootMotionValue etc.) read
 *    BYTES -> need the byte-exact N64 image;
 *  - ModelAnimation headers and ModelAnimBitField descriptors are read as
 *    typed structs (u16/u8/u32 fields) -> need NATIVE field storage.
 *
 * So: copy each blob swap32'd (byte-exact N64 image), then walk every
 * animation entry (raw offsets read from animation_table_ptrs1/2 BEFORE the
 * game's fixup pass runs) and convert its 0x44-byte header and its
 * descriptor table [word2, word4) back to native field layout.
 *
 * Layout precondition: the asset TUs tile their segment contiguously in
 * declaration order (-fno-toplevel-reorder -malign-data=abi in CMakeLists).
 * The probes below abort loudly if the linker drifted.
 *
 * HONEST LIMITS: compile-verified transformation; animation PLAYBACK
 * correctness (decoder vs these bytes) is runtime-pending. ANIM_DATA_empty
 * (offset 0, 0x1C bytes) is treated as plain stream data - it is idle's
 * descriptor table, not a header.
 */
#include <stdio.h>
#include "port_util.h"
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <ultra64.h>
#include "romdata.h" /* animation segments are loaded from the ROM */

/* port_console.c: same output as the fprintf(stderr, ...) this replaced,
 * plus a silent copy in the tilde console ring (spec section 7). */
extern void portConLogf(const char *fmt, ...);

#define ANIM_DATA_SEG_SIZE    0xE7E0u
#define ANIM_ENTRIES_SEG_SIZE 0x169EC0u
/* Only the first 0x14 bytes of ModelAnimation are real packed data: entries
 * tile at 0x30-byte spacings and each entry's descriptors/stream PRECEDE its
 * header, so the struct's unk14..unk3c tail overlays neighboring data. No
 * code reads those fields (grep-verified) - the decomp struct over-declares. */
#define ANIM_HEADER_SIZE      0x14u

/* zero-filled backing arrays in segments.c; the game romCopy's from these */
extern unsigned char _animation_dataSegmentRomStart[];
extern unsigned char _animation_entriesSegmentRomStart[];

/* initanitable.c: raw PTR_ANIM_* segment offsets (0-terminated, 1 = null
 * entry) - still offsets here because expand_ani_table_entries runs later */
extern int32_t animation_table_ptrs1[];
extern int32_t animation_table_ptrs2[];

#ifdef GE_ROMDATA_FALLBACK
/* compiled-in segment blobs (assets/animationtable_data.c, in file order) */
extern uint32_t ANIM_DATA_empty[];             /* segment offset 0x0000 */
extern uint32_t ANIM_DATA_idle[];              /* segment offset 0x001C */
extern uint32_t ANIM_DATA_bond_eye_walk[];     /* segment offset 0x4144 */
extern uint32_t ANIM_DATA_helicopter_takeoff[];/* segment offset 0xE7C0 */

/* compiled-in frame streams (assets/animationtable_entries.c, in file order) */
extern uint32_t ANIM_ENTRY_idle[];             /* segment offset 0x000000 */
extern uint32_t ANIM_ENTRY_fire_standing[];    /* segment offset 0x002b4c */
extern uint32_t ANIM_ENTRY_helicopter_takeoff[]; /* segment offset 0x169bd0 */
#endif

static void portAnimProbe(const void *base, const void *sym, uint32_t expect, const char *name)
{
    uint32_t got = (uint32_t) ((const unsigned char *) sym - (const unsigned char *) base);
    if (got != expect) {
        portConLogf("ge: animdata layout drift: %s at +0x%x, expected +0x%x "
                        "(linker reordered the asset TU?)\n", name, got, expect);
        exit(1);
    }
}

/* copy `size` bytes of compiled u32 words as the byte-exact N64 image */
static void portAnimCopySwapped(unsigned char *dst, const uint32_t *src, uint32_t size)
{
    uint32_t i;
    for (i = 0; i < size / 4; i++) {
        uint32_t w = src[i];
        dst[i * 4 + 0] = (unsigned char) (w >> 24);
        dst[i * 4 + 1] = (unsigned char) (w >> 16);
        dst[i * 4 + 2] = (unsigned char) (w >> 8);
        dst[i * 4 + 3] = (unsigned char) w;
    }
}

/* processed-byte map for the data segment: headers may be listed twice and
 * descriptor tables may be shared; converting twice would corrupt them */
static unsigned char s_AnimDone[ANIM_DATA_SEG_SIZE + ROMDATA_ANIM_DATA_CAP];

/* the data segment's size for THIS cart (stock 0xE7E0; a mod that adds
 * animations is larger) - initanitable.c allocates this much */
static uint32_t s_AnimDataSize = ANIM_DATA_SEG_SIZE;

u32 portAnimDataSize(void)
{
    return s_AnimDataSize;
}

/* where initanitable.c puts the table: NULL = memp (stock size), else a
 * host buffer for a larger cart's (the N64 mod's loader also bypasses memp) */
void *portAnimDataHome(void)
{
    static unsigned char home[ANIM_DATA_SEG_SIZE + ROMDATA_ANIM_DATA_CAP];
    return s_AnimDataSize > ANIM_DATA_SEG_SIZE ? home : NULL;
}

/* 0 = untouched, 1 = fully done, -1 = partial overlap (a data bug) */
static int portAnimRangeState(uint32_t start, uint32_t end)
{
    uint32_t i, done = 0;
    for (i = start; i < end; i++) {
        done += s_AnimDone[i];
    }
    if (done == 0) return 0;
    if (done == end - start) return 1;
    return -1;
}

static void portAnimMarkRange(uint32_t start, uint32_t end)
{
    memset(s_AnimDone + start, 1, end - start);
}

static void portAnimNative32(unsigned char *p)
{
    uint32_t v = portBe32(p);
    memcpy(p, &v, 4);
}

static void portAnimNative16(unsigned char *p)
{
    uint16_t v = portBe16(p);
    memcpy(p, &v, 2);
}

/* rebase: added to the header's two segment offsets (+8, +0x10) - a mod's
 * data sits ANIM_DATA_SEG_SIZE into the buffer (portAnimBuildModLayout) */
static void portAnimConvertEntry(uint32_t offset, uint32_t rebase)
{
    unsigned char *seg = _animation_dataSegmentRomStart;
    unsigned char *hdr = seg + offset;
    uint32_t desc_start, desc_end, i;
    int state;

    if (offset + ANIM_HEADER_SIZE > s_AnimDataSize) {
        portConLogf("ge: animdata entry offset 0x%x out of segment\n", offset);
        exit(1);
    }

    state = portAnimRangeState(offset, offset + ANIM_HEADER_SIZE);
    if (state == 1) return; /* duplicate table entry */
    if (state == -1) {
        portConLogf("ge: animdata header overlap at 0x%x\n", offset);
        exit(1);
    }

    /* descriptor extents while the words are still big-endian */
    desc_start = portBe32(hdr + 0x08) + rebase;
    desc_end   = portBe32(hdr + 0x10) + rebase;

    /* ModelAnimation (bondtypes.h): +0 s32 address; +4 u16; +6/+7 u8;
     * +8 ptr; +C/+E u16; +10 ptr (unk14+ never stored - see ANIM_HEADER_SIZE) */
    portAnimNative32(hdr + 0x00);
    portAnimNative16(hdr + 0x04);
    portAnimNative32(hdr + 0x08);
    portAnimNative16(hdr + 0x0C);
    portAnimNative16(hdr + 0x0E);
    portAnimNative32(hdr + 0x10);
    if (rebase != 0) {
        uint32_t v;
        memcpy(&v, hdr + 0x08, 4);
        v += rebase;
        memcpy(hdr + 0x08, &v, 4);
        memcpy(&v, hdr + 0x10, 4);
        v += rebase;
        memcpy(hdr + 0x10, &v, 4);
    }
    portAnimMarkRange(offset, offset + ANIM_HEADER_SIZE);

    /* root-motion descriptor table [bitDescriptors, bitStream): stride-6
     * ModelAnimBitField {u16 bitOffset; u8 bitCount; u8 pad; u16 valueOffset} */
    if (desc_start > desc_end || desc_end > s_AnimDataSize ||
        (desc_end - desc_start) % 6 != 0) {
        portConLogf("ge: animdata entry 0x%x: bad descriptor range 0x%x..0x%x\n",
                offset, desc_start, desc_end);
        exit(1);
    }
    state = portAnimRangeState(desc_start, desc_end);
    if (state == 1) return; /* shared table, already converted */
    if (state == -1) {
        portConLogf("ge: animdata descriptor overlap at 0x%x..0x%x\n", desc_start, desc_end);
        exit(1);
    }
    for (i = desc_start; i < desc_end; i += 6) {
        portAnimNative16(seg + i);
        portAnimNative16(seg + i + 4);
    }
    portAnimMarkRange(desc_start, desc_end);
}

/* the byte-exact N64 images from the compiled arrays (the pre-ROM path,
 * and the probe reference while the arrays are still linked) */
#ifdef GE_ROMDATA_FALLBACK
static void portAnimBuildCompiled(void)
{
    portAnimProbe(ANIM_DATA_empty, ANIM_DATA_idle, 0x1C, "ANIM_DATA_idle");
    portAnimProbe(ANIM_DATA_empty, ANIM_DATA_bond_eye_walk, 0x4144, "ANIM_DATA_bond_eye_walk");
    portAnimProbe(ANIM_DATA_empty, ANIM_DATA_helicopter_takeoff, 0xE7C0, "ANIM_DATA_helicopter_takeoff");
    portAnimProbe(ANIM_ENTRY_idle, ANIM_ENTRY_fire_standing, 0x2b4c, "ANIM_ENTRY_fire_standing");
    portAnimProbe(ANIM_ENTRY_idle, ANIM_ENTRY_helicopter_takeoff, 0x169bd0, "ANIM_ENTRY_helicopter_takeoff");

    portAnimCopySwapped(_animation_dataSegmentRomStart, ANIM_DATA_empty, ANIM_DATA_SEG_SIZE);
    /* NOTE: the compiled entries blob may end slightly before the full ROM
     * span (last entry tail); the copy then reads adjacent .data, which is
     * harmless - no animation addresses past the last real stream. */
    if (getenv("GE_ANIM_ZERO") == NULL) {
        /* GE_ANIM_ZERO=1: bring-up A/B switch - leave the frame streams
         * zeroed (pre-anim-wave behavior) to isolate whether a rendering
         * bug lives in the frame decode or elsewhere. */
        portAnimCopySwapped(_animation_entriesSegmentRomStart, ANIM_ENTRY_idle, ANIM_ENTRIES_SEG_SIZE);
    }
}

/* ROM vs compiled, before the switch: where the first difference is, if any */
static void portAnimProbeRom(const char *name, const unsigned char *built, const unsigned char *rom, uint32_t size)
{
    uint32_t i;
    for (i = 0; i < size && built[i] == rom[i]; i++) {
    }
    if (i == size) {
        portConLogf("ge: romdata: seg %-18s ROM bytes identical to the compiled-in copy (%u)\n", name, size);
    } else {
        portConLogf("ge: romdata: seg %-18s ROM DIFFERS from the compiled-in copy at byte %u of %u (a mod - expected - or a relocated segment)\n",
                name, i, size);
    }
}
#endif

/* this cart's offset table at `vaddr` (romdataAnimTables: what its loader
 * expands) into out[]; the count before the 0, or -1 */
static int portAnimReadCartTable(u32 vaddr, int32_t *out, u32 slots)
{
    extern const u8 *romdataCdata(u32 *size);
    extern u32 romdataCdataVaddr(void);
    u32 csize = 0, n, base = romdataCdataVaddr();
    const u8 *cd = romdataCdata(&csize);

    if (cd == NULL || vaddr < base) {
        return -1;
    }
    for (n = 0; n < slots && vaddr - base + n * 4 + 4 <= csize; n++) {
        out[n] = (int32_t) portBe32(cd + vaddr - base + n * 4);
        if (out[n] == 0) {
            return (int) n;
        }
    }
    return -1;
}

/* Every place the stock data segment names an animation by offset, with
 * the table index it names (scripts/port/gen_anim_refs.py). */
#include "../generated/anim_refs.h"

/**
 * The layout below maps each compiled (stock) animation offset to the cart's
 * animation with the SAME TABLE INDEX. That is an assumption about the cart,
 * so check it against the cart's own references: a mod that relays its
 * animations rewrites every offset its data segment holds, and each of those
 * words says which of ITS animations that site plays. A site that held stock
 * animation i and now holds the cart's table[i] agrees; one that holds the
 * cart's table[j] says the cart moved that animation to index j - and when
 * the references for i say so, stock offset i is mapped to j instead.
 * Measured on Murk's Mods folder: all 28 relaying carts agree 314/314 (even
 * Triple Pack, which swaps the CONTENT of 129 and 170 but references by
 * index), so this changes nothing today; it is what keeps a cart that truly
 * reorders from playing the wrong animation everywhere, silently.
 * GE_ANIMREFS=0 keeps the plain index layout (A/B).
 */
static void portAnimVerifyByReference(int32_t *cart[2], const int ncart[2], int remap[2][256])
{
    extern const u8 *romdataCdata(u32 *size);
    extern u32 romdataCdataVaddr(void);
    static int agreeN[2][256], disJ[2][256], disN[2][256];
    u32 csize = 0, base = romdataCdataVaddr(), k;
    const u8 *cd = romdataCdata(&csize);
    int t, i, agree = 0, dis = 0, unknown = 0, moved = 0;
    const char *e = getenv("GE_ANIMREFS");

    for (t = 0; t < 2; t++) {
        for (i = 0; i < 256; i++) {
            remap[t][i] = i;
            agreeN[t][i] = disN[t][i] = 0;
            disJ[t][i] = -1;
        }
    }
    if (cd == NULL) {
        return;
    }
    for (k = 0; k < sizeof(sAnimRefs) / sizeof(sAnimRefs[0]); k++) {
        u32 va = sAnimRefs[k].vaddr;
        int32_t c;
        int j;

        t = sAnimRefs[k].table;
        i = sAnimRefs[k].index;
        if (va < base || va - base + 4 > csize || i >= ncart[t]) {
            unknown++;
            continue;
        }
        c = (int32_t) portBe32(cd + va - base);
        if (c == cart[t][i]) {
            agreeN[t][i]++;
            agree++;
            continue;
        }
        for (j = 0; j < ncart[t] && cart[t][j] != c; j++) {
        }
        if (j == ncart[t]) {
            unknown++;   /* not an animation of this cart: the site was rewritten */
            continue;
        }
        dis++;
        if (disJ[t][i] < 0 || disJ[t][i] == j) {
            disJ[t][i] = j;
            disN[t][i]++;
        }
    }
    for (t = 0; t < 2; t++) {
        for (i = 0; i < ncart[t] && i < 256; i++) {
            if (disN[t][i] > agreeN[t][i] && (e == NULL || e[0] != '0')) {
                remap[t][i] = disJ[t][i];
                moved++;
                portConLogf("ge: romdata: anim: stock animation %d is the cart's %d by its own references (%d sites, %d by index)\n",
                            i, disJ[t][i], disN[t][i], agreeN[t][i]);
            }
        }
    }
    portConLogf("ge: romdata: anim: the cart's own references: %d of %d follow the table index, %d point elsewhere, %d unreadable - %s\n",
                agree, (int) (sizeof(sAnimRefs) / sizeof(sAnimRefs[0])), dis, unknown,
                moved ? "re-pointed by reference" : dis > 0 ? "index layout KEPT (GE_ANIMREFS=0 or no majority)"
                : agree > 0 ? "index layout verified" : "index layout ASSUMED");
}

/**
 * A CART THAT ADDS ANIMATIONS (an ASM mod: MarioCharacters) rebuilds the
 * data segment, so every animation sits at a new offset - and ~400
 * compiled sites (chr.c's anim groups, chraction.c, bondview.c, the tables)
 * carry the STOCK offsets as PTR_ANIM_* constants. The mod kept the stock
 * index order (verified on Mario: all 183 stock indices, 314 of its data
 * segment's offset words remapped by index), so rather than chase those
 * sites the buffer is laid out for them:
 *   [0, 0xE7E0)        zeros, plus at each STOCK header offset a copy of
 *                      the cart's header for the same table index;
 *   [0xE7E0, +size)    the cart's data segment, headers and descriptor
 *                      tables converted in place (offsets rebased by 0xE7E0).
 * The header copies point into the second region, so a compiled offset
 * finds the mod's animation. Indices past the compiled tables (the mod's
 * new animations) and any stock offset claimed twice take the cart's own
 * header (0xE7E0 + offset) in the host table's spare slots.
 * HONEST LIMIT: the mod's own ASM (code that plays its new animations) is
 * not run - the port's C code is; the new ones are reachable by index only.
 */
static void portAnimBuildModLayout(const u8 *romdata, u32 datasize, int32_t *host[2], int32_t *cart[2],
                                   int ncart[2], const u32 slots[2])
{
    unsigned char *seg = _animation_dataSegmentRomStart;
    static uint32_t placedAt[512], placedFrom[512];
    static uint32_t mapFrom[512], mapTo[512]; /* cart offset -> the header the host tables use */
    uint32_t nplaced = 0, copies = 0, own = 0, nmap = 0, k;
    int t, i;
    static int remap[2][256];   /* stock index -> the cart index its offset plays */

    memset(seg, 0, ANIM_DATA_SEG_SIZE);
    memcpy(seg + ANIM_DATA_SEG_SIZE, romdata, datasize);
    s_AnimDataSize = ANIM_DATA_SEG_SIZE + datasize;

    for (t = 0; t < 2; t++) {
        for (i = 0; i < ncart[t]; i++) {
            if (cart[t][i] != 1) {
                portAnimConvertEntry(ANIM_DATA_SEG_SIZE + (uint32_t) cart[t][i], ANIM_DATA_SEG_SIZE);
            }
        }
    }
    portAnimVerifyByReference(cart, ncart, remap);
    for (t = 0; t < 2; t++) {
        int ncomp = 0;
        while (host[t][ncomp] != 0) {
            ncomp++;
        }
        for (i = 0; i < ncart[t]; i++) {
            uint32_t b = (uint32_t) cart[t][i < 256 ? remap[t][i] : i];
            uint32_t a = i < ncomp ? (uint32_t) host[t][i] : 1;

            if (b == 1) {
                host[t][i] = 1;
                continue;
            }
            if (a != 1 && a + ANIM_HEADER_SIZE <= ANIM_DATA_SEG_SIZE) {
                for (k = 0; k < nplaced && placedAt[k] != a; k++) {
                }
                if (k == nplaced && nplaced < 512) {
                    memcpy(seg + a, seg + ANIM_DATA_SEG_SIZE + b, ANIM_HEADER_SIZE);
                    placedAt[nplaced] = a;
                    placedFrom[nplaced++] = b;
                    copies++;
                    if (nmap < 512) {
                        mapFrom[nmap] = b;
                        mapTo[nmap++] = a;
                    }
                    continue; /* host[t][i] stays the stock offset */
                }
                if (k < nplaced && placedFrom[k] == b) {
                    continue; /* the same header listed twice, as in stock */
                }
            }
            host[t][i] = (int32_t) (ANIM_DATA_SEG_SIZE + b);
            own++;
            if (nmap < 512) {
                mapFrom[nmap] = b;
                mapTo[nmap++] = ANIM_DATA_SEG_SIZE + b;
            }
        }
        for (i = ncart[t]; i < (int) slots[t]; i++) {
            host[t][i] = 0;
        }
    }
    portConLogf("ge: romdata: anim: mod layout: %d+%d animations, %u at their stock offsets (header copies), %u at the cart's own (+0x%X) - data %u bytes\n",
                ncart[0], ncart[1], copies, own, ANIM_DATA_SEG_SIZE, datasize);

    /* The one cdata table that holds animation OFFSETS, stage_intro_anim_table
     * (bondview.c, the intro camera's Bond animations), is served from the
     * cart (romdata_tables.c) - so its values are the CART's offsets, and in
     * this layout the stock offset they name is a zero region unless a table
     * index put a header copy there (RickrollEye: AV reading root motion at
     * the first-person switch, every stage). Each is pointed at the header the
     * offset tables use for that cart animation - expand_ani_table_entries
     * turns exactly those into pointers and ROM addresses at boot. A cart
     * animation no table lists is converted and given a spare table slot, so
     * it is expanded like the rest (a bare header would keep offsets and DMA
     * from address 0x7FB74 - the second RickrollEye crash). */
    {
        extern s32 romdataCdataEnabled(void);
        extern int32_t stage_intro_anim_table[]; /* struct_4 {s32 anim; f32 x3}: stride 4 words */
        const int nintro = 9;                    /* bondview.c's 9 rows */
        int n = 0, added = 0, spare = ncart[0];

        if (romdataCdataEnabled()) {
            for (i = 0; i < nintro; i++) {
                int32_t *e = &stage_intro_anim_table[i * 4];
                uint32_t b = (uint32_t) e[0];

                if (e[0] <= 0 || b + ANIM_HEADER_SIZE > datasize) {
                    continue;
                }
                for (k = 0; k < nmap && mapFrom[k] != b; k++) {
                }
                if (k < nmap) {
                    e[0] = (int32_t) mapTo[k];
                } else if (spare + 1 < (int) slots[0]) {
                    portAnimConvertEntry(ANIM_DATA_SEG_SIZE + b, ANIM_DATA_SEG_SIZE);
                    host[0][spare++] = (int32_t) (ANIM_DATA_SEG_SIZE + b);
                    host[0][spare] = 0;
                    if (nmap < 512) {
                        mapFrom[nmap] = b;
                        mapTo[nmap++] = ANIM_DATA_SEG_SIZE + b;
                    }
                    e[0] = (int32_t) (ANIM_DATA_SEG_SIZE + b);
                    added++;
                } else {
                    portConLogf("ge: romdata: anim: stage intro row %d (cart offset 0x%X) has no table slot left - left as is\n", i, b);
                    continue;
                }
                n++;
            }
            portConLogf("ge: romdata: anim: stage intro table: %d of %d rows on the cart's animations (%d not in the offset tables, given spare slots)\n",
                        n, nintro, added);
        }
    }
}

void portAnimDataInit(void)
{
    int32_t *tables[2];
    int t;
    u32 datasize = 0, entsize = 0;
    const u8 *romdata = romdataSeg("animation_data", &datasize);
    const u8 *roment = romdataSeg("animation_entries", &entsize);

    /* a soft reset runs this again over freshly copied (big-endian) images:
     * the "already converted" map is for THIS build of them only */
    memset(s_AnimDone, 0, sizeof(s_AnimDone));

    /* ROM LOADING PHASE C: both segments are BYTE-EXACT ROM spans (the
     * N64 romCopy'd them raw); the header/descriptor conversion below is
     * the same pass either way. The compiled arrays remain only as the
     * GE_ROMDATA_FALLBACK path (and the probe reference). */
    if (romdata != NULL && roment != NULL && datasize >= ANIM_DATA_SEG_SIZE && datasize <= ROMDATA_ANIM_DATA_CAP &&
        entsize >= ANIM_ENTRIES_SEG_SIZE && entsize <= ROMDATA_ANIM_ENTRIES_CAP) {
        extern void romdataAnimTables(u32 *table1, u32 *table2);
        extern const u32 g_PortAnimTableSlots[2];
        static int32_t cart1[256], cart2[16];
        int32_t *cart[2] = { cart1, cart2 };
        int ncart[2] = { -1, -1 };
        u32 t1 = 0, t2 = 0;
        int modlayout = datasize != ANIM_DATA_SEG_SIZE;
#ifdef GE_ROMDATA_FALLBACK
        portAnimBuildCompiled();
        portAnimProbeRom("animation_data", _animation_dataSegmentRomStart, romdata, ANIM_DATA_SEG_SIZE);
        portAnimProbeRom("animation_entries", _animation_entriesSegmentRomStart, roment, ANIM_ENTRIES_SEG_SIZE);
#else
        portConLogf("ge: romdata: seg animation_data     -> ROM (%u bytes)\n", datasize);
        portConLogf("ge: romdata: seg animation_entries  -> ROM (%u bytes)\n", entsize);
#endif
        memcpy(_animation_entriesSegmentRomStart, roment, entsize);
        romdataAnimTables(&t1, &t2);
        if (t1 != 0 && t2 != 0) {
            ncart[0] = portAnimReadCartTable(t1, cart1, sizeof(cart1) / sizeof(cart1[0]));
            ncart[1] = portAnimReadCartTable(t2, cart2, sizeof(cart2) / sizeof(cart2[0]));
        }
        if (ncart[0] >= 0 && ncart[1] >= 0 && (u32) ncart[0] < g_PortAnimTableSlots[0] && (u32) ncart[1] < g_PortAnimTableSlots[1]) {
            int k;
            for (k = 0; k <= ncart[0] && !modlayout; k++) {
                modlayout = cart1[k] != animation_table_ptrs1[k];
            }
            for (k = 0; k <= ncart[1] && !modlayout; k++) {
                modlayout = cart2[k] != (int32_t) animation_table_ptrs2[k];
            }
        } else if (modlayout) {
            portConLogf("ge: romdata: anim: the data segment moved but this cart's offset tables do not read (%d/%d) - the animations will not line up\n",
                        ncart[0], ncart[1]);
            modlayout = 0;
        }
        if (modlayout) {
            int32_t *host[2] = { animation_table_ptrs1, (int32_t *) animation_table_ptrs2 };
            portAnimBuildModLayout(romdata, datasize, host, cart, ncart, g_PortAnimTableSlots);
            return;
        }
        memcpy(_animation_dataSegmentRomStart, romdata, datasize);
        s_AnimDataSize = datasize;
    } else {
#ifdef GE_ROMDATA_FALLBACK
        if (romdata != NULL || roment != NULL) {
            portConLogf("ge: romdata: animation segments unusable (sizes %u/%u) - compiled-in copies\n", datasize, entsize);
        }
        portAnimBuildCompiled();
#else
        portConLogf("ge: romdata: no animation segments in the ROM and no compiled-in copies (GE_ROMDATA_FALLBACK=OFF) - exiting\n");
        exit(3);
#endif
    }

    tables[0] = animation_table_ptrs1;
    tables[1] = animation_table_ptrs2;
    for (t = 0; t < 2; t++) {
        int32_t *p;
        for (p = tables[t]; *p != 0; p++) {
            if (*p != 1) {
                portAnimConvertEntry((uint32_t) *p, 0);
            }
        }
    }
}
