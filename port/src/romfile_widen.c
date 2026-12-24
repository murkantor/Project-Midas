/**
 * romfile_widen.c - the shared part of the 64-bit host-layout copies.
 *
 * See port_widen.h. The per-file blocks live in the pinned high arena because
 * model records end up referenced from display-list words and setup records
 * are written back as u32 fields; both need addresses below 2 GB. A block is
 * keyed by file (tag + file index for setups, or the image address for
 * models, bg and stan) and handed out again on reload, so reloading a stage
 * does not leak. Model, model display-list and stan blocks are keyed by a memp
 * address, which moves with the load order, so a memp bank reset frees them
 * for reuse.
 * BG blocks are the exception: dedicated mappings, so they survive a soft
 * reset with the converted cart image that points at them (widenKeepAlloc).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "port_widen.h"

#if PORT_WIDEN

extern void portConLogf(const char *fmt, ...);
extern void *portAllocHigh(unsigned size);

void portWidenCopy(void *dst, const void *src, const struct portLayout *L, unsigned avail)
{
    unsigned i;

    memset(dst, 0, L->size64);
    for (i = 0; i < L->nspans; i++) {
        const struct portLayoutSpan *s = &L->spans[i];
        unsigned len = s->len;
        if (s->off32 >= avail) {
            continue;
        }
        if (s->off32 + len > avail) {
            len = avail - s->off32;
        }
        memcpy((unsigned char *) dst + s->off64, (const unsigned char *) src + s->off32, len);
    }
}

struct widenBlock {
    unsigned tag, key, size;
    unsigned free; /* released by portWidenReleaseRange; ptr stays pinned */
    unsigned busytil;        /* free, but a frame may draw it until this many gfx tasks are submitted (GDL; 0 = now) */
    unsigned long long hash; /* GDL: the source list this block was converted from */
    void *ptr;
};

/* Frames from "replaced" to "no reader left": the frame being built may hold the list already, and
 * boss.c starts a frame with fewer than 2 unfinished - so once 3 more are submitted, that one is done. */
#define GDL_FRAMES 3u

static struct widenBlock *sBlocks;
static unsigned sBlockCount, sBlockCap;
static unsigned sBlockBytes;

/* BG blocks outlive a soft reset. A bg file is converted IN PLACE in the cart
 * image (romfile_bg.c), its header words rewritten to point at this block, and
 * a same-cart reset keeps that image converted - so the block must not sit in
 * the part of the high arena a reset gives back (a stage after a same-cart
 * reset walked zeroed / reused room tables: STALL in roomGetProps). They come
 * from dedicated mappings instead, which nothing frees; reuse by key and the
 * free list bound them (one per bg image, freed on a cart switch). */
static unsigned char *sKeepNext;
static unsigned sKeepLeft;

static void *widenKeepAlloc(unsigned size)
{
    extern void *portAllocHighDedicated(unsigned size);
    void *p;

    if (size > sKeepLeft) {
        unsigned chunk = size > (256u << 10) ? size : (256u << 10);
        unsigned char *c = (unsigned char *) portAllocHighDedicated(chunk);
        if (c == NULL) {
            return portAllocHigh(size); /* the arena: still runs; a same-cart soft reset would not be safe */
        }
        sKeepNext = c;
        sKeepLeft = chunk;
    }
    p = sKeepNext;
    sKeepNext += size;
    sKeepLeft -= size;
    return p;
}

/* romfile_bg.c portBgSoftReset - a reset into ANOTHER cart: the old image is
 * gone, so its bg blocks go on the free list for the new one's */
void portWidenForgetBg(void)
{
    unsigned i;

    for (i = 0; i < sBlockCount; i++) {
        if (sBlocks[i].tag == PORT_WIDEN_TAG_BG) {
            sBlocks[i].free = 1;
        }
    }
}

extern u32 g_PortGfxTasksSubmitted; /* pcsched.c */

void *portWidenAlloc(unsigned tag, unsigned key, unsigned size, const char *what)
{
    unsigned i;
    struct widenBlock *b = NULL;

    size = (size + 15u) & ~15u;
    for (i = 0; i < sBlockCount; i++) {
        if (sBlocks[i].tag == tag && sBlocks[i].key == key && !sBlocks[i].free) {
            b = &sBlocks[i];
            break;
        }
    }
    if (b != NULL) {
        if (b->size >= size) {
            memset(b->ptr, 0, size);
            return b->ptr;
        }
        /* a mod grew the file, or a bigger file now sits at this address:
         * the old block goes back on the free list */
        portConLogf("ge: widen: %s block for key %u grew %u -> %u bytes\n", what, key, b->size, size);
        b->free = 1;
        b = NULL;
    }
    /* smallest released block of this tag that fits */
    for (i = 0; i < sBlockCount; i++) {
        if (sBlocks[i].tag == tag && sBlocks[i].free && sBlocks[i].size >= size &&
            (sBlocks[i].busytil == 0 || (int) (g_PortGfxTasksSubmitted - sBlocks[i].busytil) >= 0) &&
            (b == NULL || sBlocks[i].size < b->size)) {
            b = &sBlocks[i];
        }
    }
    if (b != NULL) {
        b->key = key;
        b->free = 0;
        b->busytil = 0;
        memset(b->ptr, 0, size);
        return b->ptr;
    }
    if (sBlockCount >= sBlockCap) {
        unsigned cap = sBlockCap ? sBlockCap * 2 : 256;
        struct widenBlock *n = (struct widenBlock *) realloc(sBlocks, cap * sizeof(*n));
        if (n == NULL) {
            portConLogf("ge: widen: out of memory for the host-layout block index (%s) - cannot run\n", what);
            exit(1);
        }
        sBlocks = n;
        sBlockCap = cap;
    }
    b = &sBlocks[sBlockCount++];
    b->tag = tag;
    b->key = key;
    b->free = 0;
    b->busytil = 0;
    b->hash = 0;
    b->ptr = (tag == PORT_WIDEN_TAG_BG) ? widenKeepAlloc(size) : portAllocHigh(size);
    b->size = size;
    if (b->ptr == NULL) {
        portConLogf("ge: widen: no pinned memory for %u bytes of %s - cannot run\n", size, what);
        exit(1);
    }
    sBlockBytes += size;
    memset(b->ptr, 0, size);
    return b->ptr;
}

/* A gun or a body loads into a buffer the last one used, so its lists have the last one's keys. The
 * block used to be wiped and written again at once, under the render thread: five crashes in gfx_run_dl
 * with half-written commands as addresses (collector, 2026-12-18; since d2ac97bc0, before which every
 * conversion leaked a new block). */
void *portWidenAllocGdl(unsigned key, unsigned size, unsigned long long hash, int *same)
{
    unsigned i;
    void *p;

    *same = 0;
    for (i = 0; i < sBlockCount; i++) {
        struct widenBlock *b = &sBlocks[i];
        if (b->tag == PORT_WIDEN_TAG_GDL && b->key == key && !b->free) {
            if (b->hash == hash && b->size >= size) {
                *same = 1;
                return b->ptr;
            }
            b->free = 1;
            b->busytil = g_PortGfxTasksSubmitted + GDL_FRAMES;
            if (b->busytil == 0) {
                b->busytil = 1;   /* (0 = free now) */
            }
            break;
        }
    }
    p = portWidenAlloc(PORT_WIDEN_TAG_GDL, key, size, "model display list");
    for (i = 0; i < sBlockCount; i++) {
        if (sBlocks[i].ptr == p) {
            sBlocks[i].hash = hash;
            break;
        }
    }
    return p;
}

void portWidenReleaseRange(const void *lo, const void *hi)
{
    extern unsigned portAllocHighUsed(void); /* pcsched.c */
    unsigned i, released = 0;
    unsigned klo = (unsigned) (uintptr_t) lo, khi = (unsigned) (uintptr_t) hi;

    for (i = 0; i < sBlockCount; i++) {
        struct widenBlock *b = &sBlocks[i];
        if ((b->tag == PORT_WIDEN_TAG_MODEL || b->tag == PORT_WIDEN_TAG_STAN || b->tag == PORT_WIDEN_TAG_GDL) &&
            !b->free && b->key >= klo && b->key < khi) {
            b->free = 1;
            released++;
        }
    }
    if (released) {
        /* one line per unloaded stage or menu: a leak into the high arena
         * shows as the last number climbing from load to load */
        portConLogf("ge: widen: %u of %u block(s) free for the next load, high arena %u KB used\n",
                    released, sBlockCount, portAllocHighUsed() >> 10);
    }
}

/* SOFT RESET (softreset.c, docs/port/soft-reset.md): the high arena above the
 * boot mark was just given back (zeroed), and the next portAllocHigh hands
 * those bytes to the model arena, converted DLs, stan packs... A block of this
 * index in there is GONE: handing it out again by key (the same memp address
 * after a reset) or from the free list gave a widened model tree memory that
 * another owner was writing - the AV in modelIterateDisplayLists on the first
 * front-end model after a mod switch. Forget those. A model / stan / setup
 * block that survives goes on the free list (the image keyed to it was reset
 * too); a surviving bg block stays as it is (a same-cart image stays
 * converted and keeps pointing at it). */
void portWidenSoftReset(void)
{
    extern s32 portAllocHighIsReleased(const void *p); /* pcsched.c */
    unsigned i, kept = 0, dropped = 0;

    sBlockBytes = 0;
    for (i = 0; i < sBlockCount; i++) {
        struct widenBlock b = sBlocks[i];
        if (portAllocHighIsReleased(b.ptr)) {
            dropped++;
            continue;
        }
        if (b.tag != PORT_WIDEN_TAG_BG) {
            b.free = 1;
        }
        sBlocks[kept++] = b;
        sBlockBytes += b.size;
    }
    sBlockCount = kept;
    if (dropped || kept) {
        portConLogf("ge: widen: soft reset - %u block(s) given back with the arena, %u kept\n", dropped, kept);
    }
}

#else

void portWidenReleaseRange(const void *lo, const void *hi)
{
    (void) lo;
    (void) hi;
}

void portWidenSoftReset(void)
{
}

void portWidenForgetBg(void)
{
}

#endif
