/**
 * romdata_cdata.c - the generic server for compiled data tables that live
 * in the ROM's data segment (see romdata_cdata.h; docs/port/romdata.md §12e).
 *
 * The consumers own their tables and field maps (gun.c portGunServeFromRom,
 * bgfog.c portFogServeFromRom predates this and keeps its own swap); this
 * file only knows how to read big-endian scalars out of the inflated cdata
 * and write them over a host table, counting what changed.
 */
#include <ultra64.h>
#include <stdlib.h>
#include <string.h>
#include "romdata.h"
#include "romdata_cdata.h"

extern void portConLogf(const char *fmt, ...);

/* romdata.c: the inflated data segment and its N64 base address */
extern const u8 *romdataCdata(u32 *size);
extern u32 romdataCdataVaddr(void);

static s32 sKnobRead = 0;
static s32 sKnob = 1;
static s32 sVerbose = 0;
static s32 sQuietSummary = 0; /* romdata_tables.c prints its own summary lines */

void romdataCdataQuietSummary(s32 quiet)
{
    sQuietSummary = quiet;
}

s32 romdataCdataEnabled(void)
{
    u32 csize = 0;

    if (!sKnobRead) {
        const char *e = getenv("GE_CDATA");
        sKnob = !(e != NULL && e[0] == '0');
        e = getenv("GE_ROMDBG"); /* romdata.c's own debug knob: per-table lines */
        sVerbose = (e != NULL && e[0] != '\0' && e[0] != '0');
        sKnobRead = 1;
        if (!sKnob) {
            portConLogf("ge: romdata: cdata tables NOT served (GE_CDATA=0) - compiled-in tables kept\n");
        }
    }
    return sKnob && romdataCdata(&csize) != NULL && csize != 0;
}

s32 romdataCdataVerbose(void)
{
    romdataCdataEnabled();
    return sVerbose;
}

/* ---- pristine copies ---------------------------------------------------- */
/* The compiled bytes of a served struct, saved before the overwrite, for a
 * consumer that must fall back to compiled DATA and needs the compiled
 * header with it (objecthandler_2.c: a served model that does not convert
 * takes the compiled model blob, whose layout the compiled counts describe,
 * not the mod's). Fixed pool: PRISTINE_MAX structs of up to PRISTINE_BYTES. */
#define PRISTINE_MAX   1024
#define PRISTINE_BYTES 64 /* a HOST ModelFileHeader: 32 bytes in the 32-bit exe, 56 on x64 */
static struct {
    const void *host;
    u32 size;
    u8 bytes[PRISTINE_BYTES];
} sPristine[PRISTINE_MAX];
static u32 sPristineCount = 0;

void romdataCdataKeepPristine(const void *host, u32 size)
{
    u32 i;

    if (host == NULL || size > PRISTINE_BYTES) {
        return;
    }
    for (i = 0; i < sPristineCount; i++) {
        if (sPristine[i].host == host) {
            return; /* first save wins: the compiled bytes */
        }
    }
    if (sPristineCount >= PRISTINE_MAX) {
        return;
    }
    sPristine[sPristineCount].host = host;
    sPristine[sPristineCount].size = size;
    memcpy(sPristine[sPristineCount].bytes, host, size);
    sPristineCount++;
}

const u8 *romdataCdataPristine(const void *host, u32 *size)
{
    u32 i;

    for (i = 0; i < sPristineCount; i++) {
        if (sPristine[i].host == host) {
            if (size != NULL) {
                *size = sPristine[i].size;
            }
            return sPristine[i].bytes;
        }
    }
    return NULL;
}

void romdataCdataAliasPristine(const void *copy, const void *original)
{
    u32 size = 0, i;
    const u8 *p = romdataCdataPristine(original, &size);

    if (p == NULL || copy == NULL || copy == original) {
        return;
    }
    for (i = 0; i < sPristineCount; i++) {
        if (sPristine[i].host == copy) {
            break; /* the same copy slot re-used for another model: update */
        }
    }
    if (i == sPristineCount) {
        if (sPristineCount >= PRISTINE_MAX) {
            return;
        }
        sPristineCount++;
        sPristine[i].host = copy;
    }
    sPristine[i].size = size;
    memcpy(sPristine[i].bytes, p, size);
}

s32 romdataCdataRestorePristine(void *host)
{
    u32 size = 0;
    const u8 *p = romdataCdataPristine(host, &size);

    if (p == NULL) {
        return 0;
    }
    memcpy(host, p, size);
    return 1;
}

/* the cdata bytes for [vaddr, vaddr+len), or NULL */
static const u8 *cdataRange(u32 vaddr, u32 len)
{
    u32 csize = 0;
    const u8 *cdata = romdataCdata(&csize);
    u32 vbase = romdataCdataVaddr();

    if (cdata != NULL && vaddr >= vbase && vaddr - vbase <= csize && len <= csize - (vaddr - vbase)) {
        return cdata + (vaddr - vbase);
    }
    return NULL;
}

/* the cart's NUL-terminated string at N64 address `vaddr` (data segment or
 * expansion RAM image - both live for the whole run), or NULL */
const char *romdataCdataString(u32 vaddr)
{
    const u8 *p = cdataRange(vaddr, 1);
    u32 n;

    if (p == NULL) {
        return NULL;
    }
    for (n = 0; n < 256; n++) {
        if (cdataRange(vaddr + n, 1) == NULL) {
            return NULL;
        }
        if (p[n] == '\0') {
            return (const char *) p;
        }
    }
    return NULL;
}

u32 romdataCdataReadU32(u32 vaddr)
{
    const u8 *p;

    if (!romdataCdataEnabled()) {
        return 0;
    }
    p = cdataRange(vaddr, 4);
    if (p == NULL) {
        return 0;
    }
    return ((u32) p[0] << 24) | ((u32) p[1] << 16) | ((u32) p[2] << 8) | p[3];
}

s32 romdataCdataServe(const char *name, u32 vaddr, void *host, u32 elemSize, u32 hostSize, u32 count,
                      const struct cdataField *map, u32 nmap)
{
    const u8 *src;
    u8 *dst = (u8 *) host;
    u32 e, f, differ = 0;

    if (!romdataCdataEnabled()) {
        return -1;
    }
    src = cdataRange(vaddr, elemSize * count);
    if (src == NULL) {
        portConLogf("ge: romdata: cdata: %s at %08X (%u x %u B) is outside the data segment - compiled table kept\n",
                    name != NULL ? name : "(table)", vaddr, count, elemSize);
        return -1;
    }

    for (e = 0; e < count; e++) {
        const u8 *s = src + e * elemSize;   /* the cart: N64 stride and offsets */
        u8 *d = dst + e * hostSize;         /* the exe: host stride and offsets */
        for (f = 0; f < nmap; f++) {
            const u8 *sp = s + map[f].off;
            u8 *dp = d + map[f].hoff;
            u32 v, h;
            switch (map[f].width) {
            case 4: {
                v = ((u32) sp[0] << 24) | ((u32) sp[1] << 16) | ((u32) sp[2] << 8) | sp[3];
                memcpy(&h, dp, 4);
                if (h != v) {
                    memcpy(dp, &v, 4);
                }
                break;
            }
            case 2: {
                u16 v16 = (u16) (((u16) sp[0] << 8) | sp[1]), h16;
                memcpy(&h16, dp, 2);
                v = v16;
                h = h16;
                if (h16 != v16) {
                    memcpy(dp, &v16, 2);
                }
                break;
            }
            default:
                v = *sp;
                h = *dp;
                if (*dp != *sp) {
                    *dp = *sp;
                }
                break;
            }
            if (h != v) {
                differ++;
                if (sVerbose && differ <= 16) {
                    portConLogf("ge: romdata: cdata:   %s [%u] +0x%X: compiled %08X -> ROM %08X\n",
                                name != NULL ? name : "(table)", e, map[f].off, h, v);
                }
            }
        }
    }

    if (name != NULL && !sQuietSummary && (differ || sVerbose)) {
        portConLogf("ge: romdata: cdata: %s at %08X: %u x %u B served, %s the compiled table%s\n",
                    name, vaddr, count, elemSize,
                    differ ? "DIFFERS from" : "identical to",
                    differ ? " (mod values imported)" : "");
        if (differ) {
            portConLogf("ge: romdata: cdata:   %u field(s) changed\n", differ);
        }
    }
    return (s32) differ;
}

