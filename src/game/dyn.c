#include <ultra64.h>
#include "dyn.h"
#include <token.h>
#include <str.h>
#include <memp.h>
#include <macro.h>
/* PORT: these declare functions this file called undeclared (implicit int on 64-bit) */
#include "deb.h"
#include "player.h"
#include <string.h>
#include "port_game.h"

#include <stdio.h> /* GE_ROOM_AUDIT dyn-pool watch (see bg.c) */

/**
 * This file handles memory usage for graphics related tasks.
 *
 * There are two pools, "gfx" and "vtx", which are used to store different data.
 *
 * The gfx pool (g_GfxBuffers) is sized based on the stage's -mgfx
 * argument. It contains only the master display list's GBI bytecode.
 * The master gdl is passed through all rendering functions in the game engine,
 * where each appends to the display list.
 *
 * The vtx pool (g_VtxBuffers) is sized based on the stage's -mvtx argument.
 * It is used for auxiliary graphics data such as vertex arrays, matrices and
 * colours.
 *
 * Both the gfx and vtx pools are split into two buffers of equal size.
 * Only one buffer is active at a time - the other is being drawn to the screen
 * while the active one is being built. Each time a frame is finished the active
 * buffer index is swapped to the other one.
 *
 * Both the gfx and vtx pools have a third element in them, but this is just a
 * marker for the end of the second element's allocation.
 */

u8 *g_GfxBuffers[3];
u8 *g_VtxBuffers[3];
u8 *g_GfxMemPos;
u8 g_GfxActiveBufferIndex;
s32 g_GfxRequestedDisplayList;
s32 D_800482E0 = 0;
s32 g_GfxSizesByPlayerCount[MAX_PLAYER_COUNT] = {0x10000, 0x18000, 0x20000, 0x28000,
#if MAX_PLAYER_COUNT > 4
    0x30000, 0x38000, 0x40000, 0x48000   /* PORT: online seats 5-8, the same step a seat */
#endif
};
s32 g_VtxSizesByPlayerCount[MAX_PLAYER_COUNT] = {0x10000, 0x18000, 0x20000, 0x28000,
#if MAX_PLAYER_COUNT > 4
    0x30000, 0x38000, 0x40000, 0x48000
#endif
};

char membars_string1[] = ">>>>>>>>>>>>>>>>>>>>>>>>>";
char membars_string2[] = "=========================";
char membars_string3[] = "-------------------------";

void dynInit(void) {
    debTryAdd(&D_800482E0, "dyn_c_debug");
}

#define PORT_DYN_HALF_MIN 0x100000
void dynInitMemory(void) {
    dynPortStageReset();   /* PORT: a stage's split-frame bookkeeping starts over ([net] d3_model item 2, below) */
    if (tokenFind(1, "-mgfx")) {
        g_GfxSizesByPlayerCount[getPlayerCount() - 1] = strtol(tokenFind(1, "-mgfx"), NULL, 0) * 1024;
    }
    if (tokenFind(1, "-mvtx")) {
        g_VtxSizesByPlayerCount[getPlayerCount() - 1] = strtol(tokenFind(1, "-mvtx"), NULL, 0) * 1024;
    }

    // Double graphics buffers size on PC to avoid graphics corruption bugs
    g_GfxSizesByPlayerCount[getPlayerCount() - 1] *= 2;
    g_VtxSizesByPlayerCount[getPlayerCount() - 1] *= 2;
    {   /* the cart's sizes, when it asks for more (cartconst.c) */
        g_GfxSizesByPlayerCount[getPlayerCount() - 1] = portStageMemFloor("-mgfx", g_GfxSizesByPlayerCount[getPlayerCount() - 1]);
        g_VtxSizesByPlayerCount[getPlayerCount() - 1] = portStageMemFloor("-mvtx", g_VtxSizesByPlayerCount[getPlayerCount() - 1]);
    }
    {   /* PORT: never less than 1 MB a half. The console's sizes are for its six explosions and
         * its draw distance; 30+ mines with More Explosions on took 89 KB of a 40 KB vertex half
         * (and more: the log stops at 8 lines), over the other half (vertex explosions) and over
         * the stage's texture pool, which is allocated next (garbled textures, then a crash:
         * Murk's logs 2026-12-19, and the 2026-11-04 report of docs/port/texpool-audit.md) */
        if (g_GfxSizesByPlayerCount[getPlayerCount() - 1] < PORT_DYN_HALF_MIN)
        {
            g_GfxSizesByPlayerCount[getPlayerCount() - 1] = PORT_DYN_HALF_MIN;
        }
        if (g_VtxSizesByPlayerCount[getPlayerCount() - 1] < PORT_DYN_HALF_MIN)
        {
            g_VtxSizesByPlayerCount[getPlayerCount() - 1] = PORT_DYN_HALF_MIN;
        }
    }
    {   /* GE_ORTHO map captures (harness_ortho.c) draw every room and every object
         * each frame (every object's render matrices come from this pool): x8,
         * or Depot's crates went missing once all objects were on screen */
        extern s32 portOrthoActive(void);

        if (portOrthoActive())
        {
            g_GfxSizesByPlayerCount[getPlayerCount() - 1] *= 8;
            g_VtxSizesByPlayerCount[getPlayerCount() - 1] *= 8;
        }
    }
    {
        /* Co-Op runs a solo stage, whose -mgfx/-mvtx size one view, in
         * up to four: one view's worth each */
        if (portCoopActive())
        {
            g_GfxSizesByPlayerCount[getPlayerCount() - 1] *= getPlayerCount();
            g_VtxSizesByPlayerCount[getPlayerCount() - 1] *= getPlayerCount();
        }
    }

    {
        /* PORT, [net] d3_model item 2: a client that splits frames puts
         * every tick's display list in the frame's gfx half, one behind the
         * other, and starts a tick only with room to spare (below) - in a
         * half sized for one list a 4-seat match hardly ever had it. Such a
         * client's halves are netD3GfxScale() times the stage's size (1
         * everywhere else: the stage's own, as always). The table keeps the
         * stage's value. */
        s32 gsz = g_GfxSizesByPlayerCount[getPlayerCount() - 1];
        g_GfxBuffers[0] = mempAllocBytesInBank(gsz * 2, MEMPOOL_STAGE);
        g_GfxBuffers[1] = (g_GfxBuffers[0] + gsz);
        g_GfxBuffers[2] = (g_GfxBuffers[1] + gsz);
    }

    g_VtxBuffers[0] = mempAllocBytesInBank(g_VtxSizesByPlayerCount[getPlayerCount() - 1] * 2, MEMPOOL_STAGE);
    g_VtxBuffers[1] = (g_VtxBuffers[0] + g_VtxSizesByPlayerCount[getPlayerCount() - 1]);
    g_VtxBuffers[2] = (g_VtxBuffers[1] + g_VtxSizesByPlayerCount[getPlayerCount() - 1]);

    g_GfxActiveBufferIndex = 0;
    g_GfxRequestedDisplayList = FALSE;
    g_GfxMemPos = g_VtxBuffers[0];

    { /* GE_ROOM_AUDIT: record the pool sizes this stage actually got; if the
       * -mgfx/-mvtx stage tokens fail to parse, the 64KB defaults apply. */
        if (portRoomAuditEnabled()) {
            fprintf(stderr, "roomaudit: dyn init gfx=%dKB vtx=%dKB players=%d (mgfx tok %s, mvtx tok %s)\n",
                    g_GfxSizesByPlayerCount[getPlayerCount() - 1] / 1024,
                    g_VtxSizesByPlayerCount[getPlayerCount() - 1] / 1024,
                    getPlayerCount(),
                    tokenFind(1, "-mgfx") ? "found" : "MISSING",
                    tokenFind(1, "-mvtx") ? "found" : "MISSING");
            fflush(stderr);
        }
    }
}

Gfx *dynGetMasterDisplayList(void) {
    g_GfxRequestedDisplayList = TRUE;

    return (Gfx*)g_GfxBuffers[g_GfxActiveBufferIndex];
}

s32 dynGetFreeGfx2(Gfx *gdl) {
    return (Gfx*)g_GfxBuffers[g_GfxActiveBufferIndex + 1] - gdl;
}

/**
 * Address: 7F0BD6C4
 */
static void portTickGuard(s32 size);   /* PORT: [net] d3_model item 2, below */

Vtx *dynAllocateVertices(s32 count) 
{
    void *ptr;
    portTickGuard(count * (s32) sizeof(Vtx));   /* PORT: a split frame's 2nd.. tick only (below) */
    ptr = g_GfxMemPos;
	g_GfxMemPos += count * sizeof(Vtx);
	return ptr;
}

Mtx *dynAllocateMatrix(void)
{
	void *ptr;
    portTickGuard((s32) sizeof(Mtx));   /* PORT: a split frame's 2nd.. tick only (below) */
    ptr = g_GfxMemPos;
	g_GfxMemPos += sizeof(Mtx);
	return ptr;
}

/**
 * Address: 7F0BD6F8
 */
Light *dynAllocateLights(s32 count)
{
    void *ptr;
    portTickGuard(count * (s32) sizeof(Light));   /* PORT: a split frame's 2nd.. tick only (below) */
    ptr = g_GfxMemPos;
    g_GfxMemPos += count * sizeof(Light);
    return ptr;
}

void *dynAllocate(s32 size) {
    void *ptr;
	size = ALIGN16_a(size);
    portTickGuard(size);   /* PORT: a split frame's 2nd.. tick only (below) */
    ptr = g_GfxMemPos;
	g_GfxMemPos += size;
	return ptr;
}

/* port: is p inside the per-frame dynamic vertex arena (both halves)? The
 * GPU-retained part cache (gfx_roomcache.inl) must not key on such a
 * pointer - the front end and glass rebuild those vertices every frame. */
s32 portIsDynVertexPointer(const void *p)
{
    extern s32 portIsDynSubPointer(const void *p);
    return ((const u8 *)p >= (const u8 *)g_VtxBuffers[0] && (const u8 *)p < (const u8 *)g_VtxBuffers[2]) || portIsDynSubPointer(p);
}
/* port, [net] d3_model item 2 (boss.c): several ticks in one frame. A tick
 * whose display list is not shown KEEPS its vertex / matrix arena: the next
 * tick reads what it left there before and while it renders (the camera's
 * previous matrices, every model's render matrices - the hit tests' input),
 * exactly as a frame reads the frame before it. The frame's first tick
 * allocates in the stage's own half, as always; its 2nd.. ticks allocate one
 * after another in a port-owned arena (sPortSub: two halves, by the same
 * frame parity, PORT_SUB_BYTES each - several times the largest stage half,
 * so every tick that fits the stage's half fits here with the others). The
 * allocators above do not check, so a tick may only START when the arena
 * has room for it.
 *
 * The rule (dynPortTickPlan, asked before every tick but a frame's first):
 * `est` = one tick's worst case, taken as half again over the largest tick
 * of this frame and of the recent ones (a peak that decays over ~4 s) plus
 * 4 KB. With r ticks still owed:
 *   split one more off  only if r >= 2 and room for TWO est (it and a last one);
 *   else run the rest as ONE last tick  only if room for one est;
 *   else run nothing more this frame (its remaining fields are dropped: a
 *   hitch, as a frame longer than the split limit already is).
 * dynPortTickCanSplit says, before a frame's first tick, whether a frame
 * may be split at all (not for 10 s after the guard below fired).
 *
 * The DISPLAY LIST has no such arena: every tick's list goes behind the
 * earlier ones in the stage's gfx half (boss.c) and is written through a
 * bare pointer, so it cannot be guarded. Its room test is therefore harder:
 * the estimate is half again over the largest list of this frame, of the
 * recent ones AND of the whole stage (that one never decays), + 8 KB; a
 * tick - the last one too - starts only with twice that free, a split-off
 * one with three times; a further tick whose list ends within
 * PORT_GFX_RESERVE of the half's end, or a split frame the frame-end audit
 * finds over its half, ends splitting for the rest of the stage. What is
 * left: one further tick whose list is more than twice (half again + 8 KB
 * over) anything this stage has drawn - then it is logged, after the fact.
 *
 * An estimate can be wrong (a tick that grows past half again its peak), so
 * the 2nd.. ticks of a split frame also run GUARDED: an allocation that
 * would pass the arena's end is given the tick's own start instead (that
 * tick's drawing is damaged for one frame; no memory outside the arena is
 * written), logged, and no frame is split for the next 10 s. A frame's first
 * tick - every tick with the item off - is not guarded: it allocates exactly
 * as it always did. */
#include "port_sched.h"    /* portNowNs */
#include "port_dynsub.h"   /* the arena itself: a port object (not in the soft reset's snapshot) */
#define PORT_SUB_BYTES PORT_DYN_SUB_BYTES
#define sPortSub g_PortDynSub
static u8 *sPortFirstEnd;       /* where the frame's first tick left the stage's half (a split frame; else NULL) */
static s32 sPortGfxMax, sPortGfxPeak;   /* display-list bytes: this frame's largest tick, the recent peak */
static s32 sPortGfxStageMax;    /* ...and the largest of the whole stage: never decays (dynInitMemory starts it over) */
static s32 sPortStageHold;      /* nothing more is split in this stage (a list came too near the half's end) */
static s32 sPortInSub;          /* this frame's vertex allocations have moved to the port's arena */
#define PORT_GFX_RESERVE 16384  /* a further tick's list must end at least this far before the half's end */
static u8 *sPortTickMark;
static s32 sPortTickMax;        /* this frame's largest tick */
static s32 sPortTickPeak;       /* ...and the recent frames', decaying */
static s32 sPortTickGuard;      /* the running tick is a split frame's 2nd.. */
static u64 sPortTickHoldUntil;  /* portNowNs until which nothing is split (a guard fired) */
u32 g_PortDynGuardHits;

/* the arena the running tick allocates in: its start and end */
static u8 *portTickArena(u8 **end) {
    u8 *sub = sPortSub[g_GfxActiveBufferIndex & 1];
    if ((u8 *) g_GfxMemPos >= sub && (u8 *) g_GfxMemPos <= sub + PORT_SUB_BYTES) {
        *end = sub + PORT_SUB_BYTES;
        return sub;
    }
    *end = (u8 *) g_VtxBuffers[g_GfxActiveBufferIndex + 1];
    return (u8 *) g_VtxBuffers[g_GfxActiveBufferIndex];
}

/* what the 2nd.. ticks' arena still holds (all of it before the first of them) */
static s32 portTickSubLeft(void) {
    u8 *sub = sPortSub[g_GfxActiveBufferIndex & 1];
    if ((u8 *) g_GfxMemPos >= sub && (u8 *) g_GfxMemPos <= sub + PORT_SUB_BYTES) {
        return (s32) (sub + PORT_SUB_BYTES - (u8 *) g_GfxMemPos);
    }
    return PORT_SUB_BYTES;
}

static s32 portTickEst(void) {
    const s32 m = (sPortTickMax > sPortTickPeak) ? sPortTickMax : sPortTickPeak;
    return m + m / 2 + 4096;
}

static s32 portTickHeld(void) {
    return sPortTickHoldUntil != 0 && (u64) portNowNs() < sPortTickHoldUntil;
}

/* boss.c, after EVERY tick (the last one of a frame too - a merged last tick
 * is often the largest): what it took of its arena and of the display list */
void dynPortTickEnd(s32 gfxbytes, s32 gfxleft) {
    const s32 used = (s32) ((u8 *) g_GfxMemPos - sPortTickMark);
    if (used > sPortTickMax) {
        sPortTickMax = used;
    }
    if (gfxbytes > sPortGfxMax) {
        sPortGfxMax = gfxbytes;
    }
    if (gfxbytes > sPortGfxStageMax) {
        sPortGfxStageMax = gfxbytes;
    }
    if (sPortTickGuard && gfxleft < PORT_GFX_RESERVE && !sPortStageHold) {
        /* a further tick's list ended inside the reserve - or past the half
         * (gfxleft < 0: the list is written through a bare pointer, nothing
         * could stop it) - the estimate is not to be trusted in this stage */
        sPortStageHold = 1;
        fprintf(stderr, "ge: dyn: a split frame's display list %s (%d bytes, %d left) - no frame is split for the rest of this stage\n",
                (gfxleft < 0) ? "PASSED THE GFX HALF'S END" : "came within the reserve of the gfx half's end", gfxbytes, gfxleft);
        fflush(stderr);
    }
}

static s32 portTickGfxEst(void) {
    s32 m = (sPortGfxMax > sPortGfxPeak) ? sPortGfxMax : sPortGfxPeak;
    m = (sPortGfxStageMax > m) ? sPortGfxStageMax : m;
    return m + m / 2 + 8192;   /* (+ what boss.c appends after the last tick: menus, the console, the sync) */
}

/* an allocator is about to hand out `size` bytes at g_GfxMemPos */
static void portTickGuard(s32 size) {
    u8 *end, *start;
    if (!sPortTickGuard) {
        /* a frame's first tick (every tick, with the item off): it used to run unchecked, and a
         * frame larger than the stage's half wrote over what memp allocated next (the other
         * half, then the texture pool). It moves on into the port's arena instead, where a
         * split frame's later ticks go; one that fills that too starts the arena over. */
        static s32 said;
        start = portTickArena(&end);
        if (size >= 0 && (u8 *) g_GfxMemPos + size <= end) {
            return;
        }
        if (said < 8) {
            said++;
            fprintf(stderr, "ge: dyn: a frame's vertex data passed its %s (%d bytes wanted at %d of %d) - %s\n",
                    (start == (u8 *) g_VtxBuffers[g_GfxActiveBufferIndex]) ? "half" : "spare arena", size,
                    (s32) ((u8 *) g_GfxMemPos - start), (s32) (end - start),
                    (start == (u8 *) g_VtxBuffers[g_GfxActiveBufferIndex]) ? "going on in the spare arena" : "the arena starts over");
            fflush(stderr);
        }
        if (start == (u8 *) g_VtxBuffers[g_GfxActiveBufferIndex] && !sPortInSub) {
            sPortInSub = 1;
            sPortFirstEnd = (u8 *) g_GfxMemPos;
        }
        g_GfxMemPos = (void *) sPortSub[g_GfxActiveBufferIndex & 1];
        sPortTickMark = (u8 *) g_GfxMemPos;
        return;
    }
    start = portTickArena(&end);
    if (size < 0 || (u8 *) g_GfxMemPos + size > end) {
        if (g_PortDynGuardHits++ < 8) {
            fprintf(stderr, "ge: dyn: a split frame's tick ran out of arena (%d bytes wanted, tick at %d of %d) - its start is reused, no frame is split for 10 s\n",
                    size, (s32) (sPortTickMark - start), (s32) (end - start));
        }
        sPortTickHoldUntil = (u64) portNowNs() + 10000000000ull;
        /* the tick's own start; the arena's when even that leaves too
         * little. A request no arena could hold (larger than all of it, or
         * negative) gets the arena's start as well: it cannot be met, here
         * or in the stage's half 12 times smaller, and is logged above */
        g_GfxMemPos = (void *) ((size >= 0 && (u8 *) sPortTickMark + size <= end) ? sPortTickMark : start);
    }
}

s32 portIsDynSubPointer(const void *p) {
    return (const u8 *) p >= &sPortSub[0][0] && (const u8 *) p < &sPortSub[1][0] + PORT_SUB_BYTES;
}

/* boss.c, at each tick's start; `first` = the frame's first tick */
void dynPortTickMark(s32 first) {
    if (first) {
        if (sPortTickMax > sPortTickPeak) {
            sPortTickPeak = sPortTickMax;
        } else {
            sPortTickPeak -= sPortTickPeak / 256;
        }
        sPortTickMax = 0;
        if (sPortGfxMax > sPortGfxPeak) {
            sPortGfxPeak = sPortGfxMax;
        } else {
            sPortGfxPeak -= sPortGfxPeak / 256;
        }
        sPortGfxMax = 0;
        sPortFirstEnd = NULL;
        sPortInSub = 0;
    }
    sPortTickGuard = !first;
    if (!first && !sPortInSub) {
        sPortInSub = 1;
        sPortFirstEnd = (u8 *) g_GfxMemPos;
        g_GfxMemPos = (void *) sPortSub[g_GfxActiveBufferIndex & 1];   /* the frame's 2nd tick: over to the port's arena */
    }
    sPortTickMark = (u8 *) g_GfxMemPos;
    {   /* GE_DYNINFLATE=bytes[,burst] (harness): every 2nd.. tick of a split
         * frame takes that much more of its arena; every 200th such tick
         * `burst` bytes instead (a tick that outgrows the estimate) */
        static s32 inflate = -1, burst;
        static u32 n;
        if (inflate < 0) {
            const char *e = getenv("GE_DYNINFLATE");
            inflate = 0;
            if (e != NULL) {
                sscanf(e, "%d,%d", &inflate, &burst);
            }
        }
        if (!first && (inflate > 0 || burst > 0)) {
            s32 left = ((++n % 200u) == 0u && burst > 0) ? burst : inflate;
            while (left > 0) {   /* in pieces, as a tick's own allocations come */
                dynAllocate((left > 4096) ? 4096 : left);
                left -= 4096;
            }
        }
    }
}

void dynPortStageReset(void) {
    sPortGfxStageMax = 0;
    sPortStageHold = 0;
    sPortGfxPeak = sPortTickPeak = 0;
}

/* boss.c, before a frame's first tick: may this frame be split at all? */
s32 dynPortTickCanSplit(void) {
    return !portTickHeld() && !sPortStageHold && PORT_SUB_BYTES >= 2 * portTickEst()
        && (s32) (g_GfxBuffers[g_GfxActiveBufferIndex + 1] - g_GfxBuffers[g_GfxActiveBufferIndex]) >= 3 * portTickGfxEst();   /* (the first tick's list and a last tick's twice) */
}

/* boss.c, after a tick (and dynPortTickEnd) with `owed` more ticks of one
 * field still to run and `gfxleft` bytes of the display-list half unused:
 * 1 = split one off, 2 = run them all as one last tick, 0 = run no more.
 * The display list is the scarcer of the two: every tick's list stays where
 * it is (boss.c) and they share the stage's one gfx half. */
s32 dynPortTickPlan(s32 owed, s32 gfxleft) {
    const s32 est = portTickEst(), gest = portTickGfxEst();
    const s32 left = portTickSubLeft();

    if (sPortStageHold) {
        return 0;
    }
    /* gfx: a tick's list is written through a bare pointer and cannot be
     * guarded, so every tick - the last one too - is only started with TWICE
     * the estimate free; splitting one more off needs that for the last one
     * and one estimate for itself */
    if (owed >= 2 && !portTickHeld() && left >= 2 * est && gfxleft >= 3 * gest) {
        return 1;
    }
    return (left >= est && gfxleft >= 2 * gest) ? 2 : 0;
}

void dynSwapBuffers(void) {
    g_GfxActiveBufferIndex = (g_GfxActiveBufferIndex ^ 1);
    g_GfxRequestedDisplayList = FALSE;
    g_GfxMemPos = g_VtxBuffers[g_GfxActiveBufferIndex];
}

void dynRemovedFunc(Gfx *gdl) {
}

s32 dynGetFreeGfx(Gfx *gdl) {
    return (Gfx*)g_GfxBuffers[g_GfxActiveBufferIndex + 1] - gdl;
}

s32 dynGetFreeVtx(void) {
	return g_VtxBuffers[g_GfxActiveBufferIndex + 1] - g_GfxMemPos;
}

// Address 0x7F0BD7CC NTSC
void dynCalculateMembarLength(const char* arg0, f32 arg1, f32 arg2)
{
    s32 len;
    f32 zero = 0;
    
    len = strlen(arg0);
    
    arg1 /= arg2;
    
    if(zero);
    
    if (arg1 < zero && len > 1)
    {
        if (len > 1)
        {
            
        }
    }
}

/* GE_ROOM_AUDIT: frame-end check of gfx/vtx pool usage, called from boss.c
 * with the master display list's end pointer BEFORE dynSwapBuffers. Both pools
 * are unchecked bump allocators that grow with the visible-room set, so an
 * overflow silently corrupts whatever memp allocated next. */
void portDynAuditFrameEnd(Gfx *gdlEnd)
{
    static s32 gfxHigh, vtxHigh;
    static u32 frames;
    s32 cap, used, vcap, vused;

    if (g_GfxBuffers[0] == NULL) {
        return;
    }

    cap   = g_GfxSizesByPlayerCount[getPlayerCount() - 1];
    used  = (u8 *)gdlEnd - g_GfxBuffers[g_GfxActiveBufferIndex];
    vcap  = g_VtxSizesByPlayerCount[getPlayerCount() - 1];
    vused = g_GfxMemPos - g_VtxBuffers[g_GfxActiveBufferIndex];
    if (sPortFirstEnd != NULL) {
        /* PORT, a split frame ([net] d3_model item 2): the stage's half holds
         * the first tick only - that is what is audited against it - and the
         * further ticks' arena is audited by itself */
        const s32 subused = (s32) ((u8 *) g_GfxMemPos - sPortSub[g_GfxActiveBufferIndex & 1]);
        static s32 subsaid;
        vused = (s32) (sPortFirstEnd - g_VtxBuffers[g_GfxActiveBufferIndex]);
        /* ...and against what the halves really are: online they are sized at
         * the stage's load for its seats, while getPlayerCount() here is the
         * players in the match now (2 in a 4-seat match) - the table's value
         * for that count is smaller than the half, and a split frame's lists,
         * one behind the other, pass it without leaving the half */
        cap = (s32) (g_GfxBuffers[g_GfxActiveBufferIndex + 1] - g_GfxBuffers[g_GfxActiveBufferIndex]);
        vcap = (s32) (g_VtxBuffers[g_GfxActiveBufferIndex + 1] - g_VtxBuffers[g_GfxActiveBufferIndex]);
        if ((used > cap || vused > vcap) && !sPortStageHold) {
            sPortStageHold = 1;   /* an overflow on a split frame (reported below): none is split again in this stage */
            fprintf(stderr, "ge: dyn: a split frame overflowed (gfx %d/%d, first tick's vtx %d/%d) - no frame is split for the rest of this stage\n",
                    used, cap, vused, vcap);
        }
        if ((subused < 0 || subused > PORT_SUB_BYTES) && subsaid < 8) {
            subsaid++;
            fprintf(stderr, "ge: dyn: POOL OVERFLOW split-frame arena %d/%d\n", subused, (s32) PORT_SUB_BYTES);
            fflush(stderr);
        }
    }

    if (!portRoomAuditEnabled()) {
        /* always on, the first 8 overflowing frames: an overflow of the
         * second vtx half spills into the stage texture pool allocated right
         * after it (boss.c dynInitMemory, then lvlStageLoad set_mt_tex_alloc;
         * docs/port/texpool-audit.md) */
        static s32 said;
        if ((used > cap || vused > vcap) && said < 8) {
            said++;
            fprintf(stderr, "ge: dyn: POOL OVERFLOW gfx=%d/%d vtx=%d/%d half %d - frame data spilled into the next allocation\n",
                    used, cap, vused, vcap, (s32) g_GfxActiveBufferIndex);
            fflush(stderr);
        }
        return;
    }

    frames++;
    if (used > gfxHigh) {
        gfxHigh = used;
    }
    if (vused > vtxHigh) {
        vtxHigh = vused;
    }

    if (used > cap || vused > vcap) {
        fprintf(stderr,
                "roomaudit: *** DYN POOL OVERFLOW gfx=%d/%d vtx=%d/%d f=%u - frame data spilled into the neighbouring allocation\n",
                used, cap, vused, vcap, frames);
        fflush(stderr);
    } else if (used > cap - 0x400 || vused > vcap - 0x400) {
        fprintf(stderr, "roomaudit: *** DYN POOL NEAR-FULL gfx=%d/%d vtx=%d/%d f=%u\n",
                used, cap, vused, vcap, frames);
        fflush(stderr);
    }

    if ((frames % 60u) == 0u) {
        fprintf(stderr, "roomaudit: dyn usage gfx=%d/%d (hi %d) vtx=%d/%d (hi %d)\n",
                used, cap, gfxHigh, vused, vcap, vtxHigh);
        fflush(stderr);
    }
}


void dynDrawMembars(Gfx *gdl) {
    dynCalculateMembarLength(membars_string2, ((Gfx*)g_GfxBuffers[g_GfxActiveBufferIndex + 1] - gdl), ((Gfx*)g_GfxBuffers[g_GfxActiveBufferIndex + 1] - (Gfx*)g_GfxBuffers[g_GfxActiveBufferIndex]));
    dynCalculateMembarLength(membars_string2, (g_VtxBuffers[g_GfxActiveBufferIndex + 1] - g_GfxMemPos), (g_VtxBuffers[g_GfxActiveBufferIndex + 1] - g_VtxBuffers[g_GfxActiveBufferIndex]));
}
