/**
 * PC fake scheduler (docs/port/phase2-decisions.md D8).
 *
 * The N64 scheduler thread never runs on PC. Graphics tasks are submitted
 * directly (rsp.c's PC arm calls schedSubmitTask), and the shim's blocking
 * osRecvMesg calls portPumpEvents when a queue is empty - which plays the
 * role of the VI retrace interrupt: one pump = one "retrace" fanned out to
 * every registered scheduler client (boss.c's main loop blocks on exactly
 * that message).
 *
 * A GE_VIDEO build hands each task's display list to the fast3d interpreter
 * (video.c, or its render thread); a headless build completes it at once and
 * only counts it. Also here: the pump's frame pacing and tick clocks, and the
 * two arenas (memp, and the high one the 64-bit build keeps inside the
 * display-list window).
 */
#include <ultra64.h>
#include "port_video.h"
#include "port_sched.h"
#include "port_audio.h"
#include "port_util.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <errno.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#endif
#include "sched.h"
#include "game/frametiming.h"   /* portTickHz: GE_TICKHZ pump rate */

/* port_console.c: same output as the fprintf(stderr, ...) this replaced,
 * plus a silent copy in the tilde console ring (spec section 7). */
extern void portConLogf(const char *fmt, ...);

/**
 * Allocate zeroed memory guaranteed to sit ABOVE 0x10000000.
 *
 * Pointers that end up inside display lists or game structures must not
 * live below 0x10000000: fast3d's seg_addr resolves untagged low words as
 * segment references, and the game's address-classification tests assume
 * the N64 ranges are free. The Windows heap complies by accident; the
 * Linux 32-bit brk heap does NOT (it grows straight through 0x0E......,
 * which cost a Dam render crash when a converted-GDL pointer collided
 * with the installed BG-vertex segment 0x0E). Never free()able.
 */
/* The DL window (docs/port/sdl3-x64-migration.md 1.4): every byte a display
 * list or a u32 pointer field can reference lives in [0x10000000, 0x80000000),
 * so a 32-bit word is always the pointer. On 64-bit the arenas and the ROM are
 * pinned inside it and anything else is fatal; 32-bit keeps the old ">= 0x10000000"
 * rule (its stack and mmap results sit above 2 GB on Linux). */
#define PORT_DL_WINDOW_LO 0x10000000u
#define PORT_DL_WINDOW_HI 0x80000000u
#if UINTPTR_MAX > 0xFFFFFFFFu
#define PORT_PIN64 1
#else
#define PORT_PIN64 0
#endif
#if !defined(_WIN32) && !defined(MAP_FIXED_NOREPLACE)
#define MAP_FIXED_NOREPLACE 0x100000 /* Linux 4.17+; older kernels ignore it and the result is checked below */
#endif

/* Is [p, p+size) usable as DL memory on this build? */
static int portAllocHighOk(const void *p, u32 size)
{
    uintptr_t a = (uintptr_t) p;

    if (p == NULL || a < PORT_DL_WINDOW_LO)
    {
        return 0;
    }
    return PORT_PIN64 ? (a < PORT_DL_WINDOW_HI && PORT_DL_WINDOW_HI - a >= size) : 1;
}

/* Give a reservation back (a hint that landed outside the window). */
static void portAllocHighDrop(void *p, u32 size)
{
#ifdef _WIN32
    (void) size;
    VirtualFree(p, 0, 0x8000 /* MEM_RELEASE */);
#else
    munmap(p, size);
#endif
}

/* One reservation attempt at a hinted high address. Returns NULL on miss.
 * The caller keeps hint + size inside the window; Windows honours an explicit
 * base or fails, Linux is asked for exactly the hint (MAP_FIXED_NOREPLACE)
 * and a kernel that ignores that flag hands back another address, which only
 * passes if it is usable too. */
static void *portAllocHighRaw(void *hint, u32 size)
{
    void *p;
#ifdef _WIN32
    p = VirtualAlloc(hint, size, 0x3000 /* MEM_COMMIT|MEM_RESERVE */, 0x04 /* PAGE_READWRITE */);
#else
    p = mmap(hint, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    if (p == MAP_FAILED)
    {
        p = NULL;
    }
#endif
    if (p != NULL && !portAllocHighOk(p, size))
    {
        portAllocHighDrop(p, size);
        p = NULL;
    }
    return p; /* VirtualAlloc/anonymous mmap memory arrives zeroed */
}

/* Walk hinted bases upward from `base` in `step`s, stopping where hint + size
 * would leave the window. */
static void *portAllocHighHints(uintptr_t base, uintptr_t step, u32 size)
{
    int attempt;

    for (attempt = 0; attempt < 8; attempt++)
    {
        uintptr_t hint = base + step * (uintptr_t) attempt;
        void *p;

        if (hint >= PORT_DL_WINDOW_HI || PORT_DL_WINDOW_HI - hint < size)
        {
            break;
        }
        p = portAllocHighRaw((void *) hint, size);
        if (p != NULL)
        {
            return p;
        }
    }
    return NULL;
}

#if !defined(_WIN32)
/* one anonymous read/write mapping the window test accepts, else NULL (both
 * fallbacks below: it must be outside their #if) */
static void *portAllocHighMmap(u32 size, int extraflags)
{
    void *p = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | extraflags, -1, 0);

    if (p == MAP_FAILED)
    {
        return NULL;
    }
    if (!portAllocHighOk(p, size))
    {
        munmap(p, size);
        return NULL;
    }
    return p;
}
#endif

#if !defined(_WIN32) && PORT_PIN64 && defined(MAP_32BIT)
/* Linux x86-64 fallback when every hint is taken: MAP_32BIT keeps the mapping
 * in the low 2 GB, which is the window's upper bound; the lower bound is
 * checked as usual. */
static void *portAllocHighLow2G(u32 size)
{
    return portAllocHighMmap(size, MAP_32BIT);
}
#elif !defined(_WIN32)
/* 32-bit Linux fallback when every hint is taken (MAP_FIXED_NOREPLACE makes a
 * taken hint fail instead of landing elsewhere): any address >= 0x10000000 is
 * fine there, which is what the pre-pinning build accepted. */
static void *portAllocHighAnywhere32(u32 size)
{
    return portAllocHighMmap(size, 0);
}
#endif

/* 64-bit: there is no "settle for wherever the OS puts it" - a pointer outside
 * the window would be truncated the first time it is written into a display
 * list, so say so and stop. 32-bit returns to the caller's old fallback. */
static void portAllocHighFail(const char *what, u32 size)
{
    if (PORT_PIN64)
    {
        portConLogf("ge: %s: no %u KB inside the DL window [0x%08X,0x%08X) - cannot run on this address space\n",
                what, size >> 10, (unsigned) PORT_DL_WINDOW_LO, (unsigned) PORT_DL_WINDOW_HI);
#ifdef _WIN32
        portConLogf("ge: %s: last Windows error %lu\n", what, (unsigned long) GetLastError());
#else
        portConLogf("ge: %s: errno %d\n", what, errno);
#endif
        exit(1);
    }
}

#ifdef _WIN32
/* Address-space scan: find a free 64 MB range between 0x10000000 and the 2 GB line.
 * The game is a 2 GB 32-bit process, so only five fixed 64 MB hint bases are
 * usable, and a 32-bit GL driver DLL or an injected overlay can occupy all of
 * them. When that happens portAllocHigh returns NULL, the model display list
 * stays unconverted, and textures draw as garbage. So we VirtualQuery every
 * region, take the highest free range that fits (the CRT heap grows up from low
 * addresses), and retry lower if a race steals it. Same >= 0x10000000 / <
 * 0x80000000 contract as the hinted path. */
static void *portAllocHighScan(u32 size)
{
    uintptr_t limit = 0x7FFF0000u;
    int attempt;

    for (attempt = 0; attempt < 8; attempt++)
    {
        MEMORY_BASIC_INFORMATION mbi;
        uintptr_t addr = 0x10000000u;
        uintptr_t best = 0;
        void *p;

        while (addr < limit && VirtualQuery((void *) addr, &mbi, sizeof(mbi)) == sizeof(mbi))
        {
            uintptr_t rbase = (uintptr_t) mbi.BaseAddress;
            uintptr_t rend = rbase + mbi.RegionSize;

            if (rend <= addr)
            {
                break; /* no forward progress - stop rather than spin */
            }
            if (mbi.State == MEM_FREE)
            {
                uintptr_t lo = rbase > 0x10000000u ? rbase : 0x10000000u;
                uintptr_t top = rend < limit ? rend : limit;

                lo = (lo + 0xFFFFu) & ~(uintptr_t) 0xFFFFu; /* 64 KB granule */
                if (top > lo && top - lo >= size)
                {
                    best = (top - size) & ~(uintptr_t) 0xFFFFu; /* highest fit, scanned upward */
                }
            }
            addr = rend;
        }
        if (best == 0)
        {
            return NULL;
        }
        p = VirtualAlloc((void *) best, size, 0x3000 /* MEM_COMMIT|MEM_RESERVE */, 0x04 /* PAGE_READWRITE */);
        if (p != NULL)
        {
            return p;
        }
        limit = best; /* taken between the query and the alloc: look lower */
    }
    return NULL;
}
#endif

/* GE_HIGHSCAN=1: skip the fixed hints and go straight to the scan - lets a
 * machine whose hints are free exercise the path the unlucky machine hits.
 * Diagnostic only; never set in midas.ini. */
static int portAllocHighSkipHints(void)
{
    static int skip = -1;
    return portEnvTruthy("GE_HIGHSCAN", &skip);
}

/* Bump-allocate small requests from one reserved high arena instead of one
 * hinted VirtualAlloc per call, which used up the limited hints on stage
 * reloads. Oversize requests still walk the hints individually. */
#define PORT_HIGH_ARENA_SIZE (64u * 1024u * 1024u)
static u8 *s_HighArena;
static u32 s_HighArenaUsed;
static int s_HighArenaTried;

/* Reserve the arena. main() calls this at boot, before SDL/GL/input load DLLs
 * and fragment the 2 GB address space, so the reservation cannot lose.
 * Idempotent; the lazy path still calls it for any caller that runs earlier. */
/* The hint ladder, then the platform's search of the window: the Windows
 * region scan, MAP_32BIT on Linux x86-64, or any address >= 0x10000000 on
 * 32-bit Linux. NULL only when the window really is full. */
static void *portAllocHighInWindow(uintptr_t base, uintptr_t step, u32 size)
{
    void *p = NULL;

    if (!portAllocHighSkipHints())
    {
        p = portAllocHighHints(base, step, size);
    }
#ifdef _WIN32
    if (p == NULL)
    {
        p = portAllocHighScan(size);
    }
#elif PORT_PIN64 && defined(MAP_32BIT)
    if (p == NULL)
    {
        p = portAllocHighLow2G(size);
    }
#elif !PORT_PIN64
    if (p == NULL)
    {
        p = portAllocHighAnywhere32(size);
    }
#endif
    return p;
}

void portAllocHighReserve(void)
{
    if (s_HighArenaTried)
    {
        return;
    }
    s_HighArenaTried = 1;

    s_HighArena = (u8 *) portAllocHighInWindow(0x30000000u, 0x10000000u, PORT_HIGH_ARENA_SIZE);
    if (s_HighArena != NULL)
    {
        /* always-on: a user log then shows WHERE the arena sits,
         * and whether the hints or the scan placed it */
        portConLogf("ge: portAllocHigh: %u MB arena at %p..%p (base 0x%08llX size 0x%X)\n",
                (u32) (PORT_HIGH_ARENA_SIZE >> 20), (void *) s_HighArena,
                (void *) (s_HighArena + PORT_HIGH_ARENA_SIZE),
                (unsigned long long) (uintptr_t) s_HighArena, (unsigned) PORT_HIGH_ARENA_SIZE);
    }
    else
    {
        portAllocHighFail("portAllocHigh arena", PORT_HIGH_ARENA_SIZE);
        portConLogf("ge: portAllocHigh: no %u MB arena anywhere above 0x10000000 - props will draw with unconverted textures\n",
                (u32) (PORT_HIGH_ARENA_SIZE >> 20));
#ifdef _WIN32
        /* the Windows error separates "no contiguous range" (87 /
         * ERROR_INVALID_ADDRESS) from "commit limit" (1455) in a user log */
        portConLogf("ge: portAllocHigh: last Windows error %lu\n", (unsigned long) GetLastError());
#endif
    }
}

/* SOFT RESET (softreset.c, docs/port/soft-reset.md). The arena is a bump
 * allocator nobody frees, and the game's own owners of its blocks (model
 * arena, converted display lists, stan packs) are game globals the reset puts
 * back to NULL - so each reset would take another few MB. The mark is where
 * the arena stood just before the game first started; a reset gives back
 * everything above it, zeroed like fresh pages. A PORT owner of a block above
 * the mark must forget it (port_textures.c portTexSoftReset). */
static u32 s_HighArenaMark = 0xFFFFFFFFu;

void portAllocHighSetMark(void)
{
    s_HighArenaMark = s_HighArenaUsed;
}

/** Give back everything above the mark; returns its first byte (blocks at or
 * past it are gone), or NULL when there was no mark. */
void *portAllocHighReleaseToMark(void)
{
    if (s_HighArena == NULL || s_HighArenaMark == 0xFFFFFFFFu || s_HighArenaUsed < s_HighArenaMark)
    {
        return NULL;
    }
    portConLogf("ge: portAllocHigh: soft reset - %u KB above the boot mark given back\n",
                (s_HighArenaUsed - s_HighArenaMark) >> 10);
    memset(s_HighArena + s_HighArenaMark, 0, s_HighArenaUsed - s_HighArenaMark);
    s_HighArenaUsed = s_HighArenaMark;
    return s_HighArena + s_HighArenaMark;
}

/** 1 = p lies in the shared arena past its current end - memory a soft reset
 * gave back, which the next portAllocHigh hands to someone else. Blocks from
 * the oversize / dedicated windows are never given back (0). */
s32 portAllocHighIsReleased(const void *p)
{
    return s_HighArena != NULL && (const u8 *) p >= s_HighArena + s_HighArenaUsed
        && (const u8 *) p < s_HighArena + PORT_HIGH_ARENA_SIZE;
}

/** 1 = p lies in the shared high arena: port-built data (host-layout model /
 * setup / stan trees, converted display lists, texture blobs), never an N64
 * byte image */
s32 portAllocHighContains(const void *p)
{
    return s_HighArena != NULL && (const u8 *) p >= s_HighArena && (const u8 *) p < s_HighArena + PORT_HIGH_ARENA_SIZE;
}

/** bytes of the shared arena handed out so far (romfile_widen.c's per-load line) */
u32 portAllocHighUsed(void)
{
    return s_HighArenaUsed;
}

void *portAllocHigh(u32 size)
{
    extern volatile unsigned int g_PortLoadProgress;   /* crash_handlers.c: a load is getting somewhere */
    u8 *arena;
    void *p;

    g_PortLoadProgress++;
    size = (size + 15u) & ~15u;

    if (size <= PORT_HIGH_ARENA_SIZE)
    {
        portAllocHighReserve();
        arena = s_HighArena;

        if (arena != NULL && s_HighArenaUsed + size <= PORT_HIGH_ARENA_SIZE)
        {
            void *p = arena + s_HighArenaUsed;
            s_HighArenaUsed += size;
            { /* Early warning: this arena is never freed, so a slow leak
               * shows up as a crash MUCH later (e.g. a NULL stan pack,
               * then a CCTV with no model). Announce each quarter used so
               * the log says "running out" before something dies. */
                static u32 nextmark = PORT_HIGH_ARENA_SIZE / 4;
                if (s_HighArenaUsed >= nextmark)
                {
                    portConLogf("ge: portAllocHigh: %u MB of %u MB used\n",
                            s_HighArenaUsed >> 20, (u32) (PORT_HIGH_ARENA_SIZE >> 20));
                    nextmark += PORT_HIGH_ARENA_SIZE / 4;
                }
            }
            return p;
        }
    }

    p = portAllocHighInWindow(0x50000000u, 0x08000000u, size);
    if (p != NULL)
    {
        portConLogf("ge: portAllocHigh: %u KB block at %p..%p\n", size >> 10, p, (void *) ((u8 *) p + size));
        return p;
    }

    portAllocHighFail("portAllocHigh", size);
    portConLogf("ge: portAllocHigh(%u) found no high address\n", size);
#ifdef _WIN32
    portConLogf("ge: portAllocHigh: last Windows error %lu\n", (unsigned long) GetLastError());
#endif
    return NULL;
}

/* One dedicated high mapping, never the shared arena (the 12 MB ROM image would
 * eat a fifth of it), using the same hint ladder and scan as an oversize
 * request. It must stay >= 0x10000000 so the ROM buffer fails fast3d's
 * segment-reference test like every other asset; NULL (32-bit only) means the
 * caller keeps its heap copy. */
void *portAllocHighDedicated(u32 size)
{
    void *p;

    size = (size + 0xFFFFu) & ~0xFFFFu;
    p = portAllocHighInWindow(0x50000000u, 0x08000000u, size);
    if (p != NULL)
    {
        portConLogf("ge: portAllocHigh: dedicated %u KB at %p..%p\n", size >> 10, p, (void *) ((u8 *) p + size));
        return p;
    }
    portAllocHighFail("portAllocHighDedicated", size);
    return NULL;
}

/** A soft reset into another cart (romdata.c romdataTryLoad): give the old
 * cart's dedicated mapping back. 32-bit cannot hold one per switch. */
void portFreeHighDedicated(void *p, u32 size)
{
    if (p == NULL)
    {
        return;
    }
#ifdef _WIN32
    (void) size;
    VirtualFree(p, 0, 0x8000 /* MEM_RELEASE */);
#else
    munmap(p, (size + 0xFFFFu) & ~0xFFFFu);
#endif
}

u32 g_PortGfxTasksSubmitted;
u32 g_PortFramesPumped;

/* Microseconds spent parked in the pump's pacing wait. The title bar turns
 * this into 'idle%' - the one number that separates "the loop has no slack"
 * from "the loop is waiting and something else sets the rate". */
unsigned long long g_PortPumpSleepUs;

/* Microseconds inside alAudioFrame + portAcmdRun on the ge-audio thread
 * (audio_pc.c adds to it per frame). Fixed work per second of AUDIO, so it
 * does not shrink when the frame rate rises - which is why it is worth
 * showing. A 64-bit add from another thread: the title bar may read a torn
 * value once in a while, which is fine for a stat. */
unsigned long long g_PortAudioUs;

/* joyPoll (controller read) and the whole of portPumpEvents. The pump is
 * the last unmeasured region big enough to hold the missing 10.4ms. */
unsigned long long g_PortJoyUs;
unsigned long long g_PortPumpUs;

/**
 * True once per VIDEO FIELD (1/60s), whatever the pump rate.
 *
 * The pump replaced the N64's retrace interrupt, and several duties Rare
 * hung off that interrupt are authored per FIELD, not per loop iteration:
 * the controller poll and the music fade state machine. While a pump was
 * always a field this distinction did not exist. GE_TICKHZ broke that, and
 * the controller poll is the expensive one - a raphnet exchange is a
 * synchronous USB round trip (HidD_SetFeature then a GetFeature retry loop
 * with Sleep(1) between attempts, raphnet.c:341), several milliseconds
 * each. Running it once per tick instead of once per field is what drops an
 * uncapped 550fps to 140: the frame time becomes the USB round trip.
 *
 * Carries the remainder so the cadence is exactly 60Hz with no drift, and
 * is unconditionally true at tickhz=60 so classic is untouched.
 */
static int portRetraceDutyDue(void)
{
    static u32 acc;
    static u32 last;
    static int primed;
    u32 now;
    u32 dt;

    if (portTickHz() == 60)
    {
        return 1;
    }

    now = osGetCount();
    if (!primed)
    {
        primed = 1;
        last = now;
        return 1;
    }

    dt = now - last;
    last = now;

    /* A stage load can leave a multi-second gap; do not then fire a burst. */
    if (dt > 46875000u)
    {
        dt = 46875000u;
    }

    acc += dt;
    if (acc >= 781250u)
    {
        acc -= 781250u;
        if (acc >= 781250u)
        {
            acc = 0;   /* fell far behind: resync rather than catch up */
        }
        return 1;
    }

    return 0;
}

/* monotonic nanoseconds: the one clock the cost counters share */
unsigned long long portNowNs(void)
{
#ifdef _WIN32
    static LARGE_INTEGER f;
    LARGE_INTEGER c;

    if (f.QuadPart == 0)
    {
        QueryPerformanceFrequency(&f);
    }
    QueryPerformanceCounter(&c);
    return (unsigned long long) ((double) c.QuadPart * 1e9 / (double) f.QuadPart);
#else
    struct timespec ts;

    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (unsigned long long) ts.tv_sec * 1000000000ull + (unsigned long long) ts.tv_nsec;
#endif
}

unsigned long long portProfNow(void)
{
#ifdef _WIN32
    static LARGE_INTEGER f;
    LARGE_INTEGER n;

    if (f.QuadPart == 0)
    {
        QueryPerformanceFrequency(&f);
    }
    QueryPerformanceCounter(&n);
    return (unsigned long long) (n.QuadPart / f.QuadPart) * 1000000ull
         + (unsigned long long) ((n.QuadPart % f.QuadPart) * 1000000 / f.QuadPart);
#else
    struct timespec ts;

    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (unsigned long long) ts.tv_sec * 1000000ull + (unsigned long long) ts.tv_nsec / 1000ull;
#endif
}

/* The game's memp arena on PC (see boss.c's PC arm). 64MB: the N64 had ~3MB
 * here; headroom is free on host and keeps every "pool exhausted" hang path
 * unreachable during bring-up. */
#define PORT_MEMP_ARENA_SIZE (64u * 1024u * 1024u)

void *portGetMempArena(u32 *outsize)
{
    static void *arena;
    if (arena == NULL)
    {
        /* Pin the arena ABOVE the N64 segment-word range (< 0x10000000):
         * arena-backed pointers get embedded into display lists, and
         * fast3d's seg_addr resolves untagged low-range words as segment
         * references (see gfx_pc.cpp). 0x20000000 keeps them disjoint.
         * One hint, then the window search; 64-bit stops there (a memp
         * pointer outside the window cannot be stored in a u32). */
        arena = portAllocHighInWindow(0x20000000u, 0x10000000u, PORT_MEMP_ARENA_SIZE);
        if (arena == NULL)
        {
            portAllocHighFail("memp arena", PORT_MEMP_ARENA_SIZE);
#ifdef _WIN32
            /* 32-bit: settle for wherever Windows puts it (a low arena
             * trips the segment-word WARNING below) */
            arena = VirtualAlloc(NULL, PORT_MEMP_ARENA_SIZE, 0x3000, 0x04);
#else
            arena = portAllocHigh(PORT_MEMP_ARENA_SIZE);
#endif
        }
        if (arena == NULL)
        {
            portConLogf("ge: memp arena allocation failed\n");
            exit(1);
        }
        if ((uintptr_t) arena < 0x10000000u)
        {
            portConLogf("ge: WARNING: memp arena at %p is inside the N64 "
                            "segment-word range; segment resolution may misfire\n", arena);
        }
        /* always-on, paired with the portAllocHigh line: a user log then
         * shows both fixed-hint reservations and whether either moved */
        portConLogf("ge: memp arena: %u MB at %p..%p (base 0x%08llX size 0x%X)\n",
                (u32) (PORT_MEMP_ARENA_SIZE >> 20), arena, (void *) ((u8 *) arena + PORT_MEMP_ARENA_SIZE),
                (unsigned long long) (uintptr_t) arena, (unsigned) PORT_MEMP_ARENA_SIZE);
    }
    *outsize = PORT_MEMP_ARENA_SIZE;
    return arena;
}

static OSScMsg s_PortRetraceMsg = { OS_SC_RETRACE_MSG };

/* Post the task's own reply message (type OS_SC_DONE_MSG) to its reply queue,
 * as sched.c's __scTaskComplete did. It must never drop, or boss.c's
 * mission-start drain loop (pendingGfx != 0) waits forever; if the queue is
 * full we evict one expendable retrace message, since blocking would deadlock
 * the pump. */
static void schedPostDone(OSMesgQueue *q, OSMesg m)
{
    if (q == NULL)
    {
        return;
    }
    if (osSendMesg(q, m, OS_MESG_NOBLOCK) == -1)
    {
        OSMesg scratch;
        portConLogf("ge: sched: reply queue full at task %u - evicting one retrace for the DONE msg\n",
                g_PortGfxTasksSubmitted);
        osRecvMesg(q, &scratch, OS_MESG_NOBLOCK);
        osSendMesg(q, m, OS_MESG_NOBLOCK);
    }
}

#ifdef GE_VIDEO
/* Render-thread mode: tasks are queued to the render thread and their DONE
 * messages are posted from the pump on completion, keeping every osSendMesg on
 * the sim thread. At most 2 tasks are in flight (boss.c's pendingGfx < 2 gate),
 * in FIFO order, so 8 slots is pure margin. */
static struct { OSMesgQueue *q; OSMesg m; } s_DonePending[8];
static u32 s_DoneHead, s_DoneTail;
#endif

/* SOFT RESET: a DONE still owed to the old game would land in the restored
 * queues of the new one (the render thread is stopped by then) */
void portSchedSoftReset(void)
{
#ifdef GE_VIDEO
    s_DoneHead = s_DoneTail = 0;
#endif
}

void schedSubmitTask(OSScTask *t)
{
    g_PortGfxTasksSubmitted++;

#ifdef GE_VIDEO
    /* Phase 3: hand the display list to the fast3d interpreter. GE submits
     * one gfx task per rendered frame; synchronously this brackets the
     * task with start/end frame and presents it immediately, in
     * render-thread mode it is queued and the DONE follows completion. */
    {
        static int novideo = -1;

        portEnvSet("GE_NOVIDEO", &novideo);
        if (novideo)
        {   /* a Fair Host server (net/netfair.c): its frames are never drawn */
            schedPostDone(t->msgQ, t->msg);
            return;
        }
        portRenderThreadFollowTick(); /* between frames: a live tick change starts/stops the render thread (video.c) */
        if (portRenderAsyncActive())
        {
            s_DonePending[s_DoneTail % 8].q = t->msgQ;
            s_DonePending[s_DoneTail % 8].m = t->msg;
            s_DoneTail++;
            videoSubmitAsync((Gfx *) t->list.t.data_ptr);
            return; /* DONE posted by the pump once the frame really finishes */
        }
        videoStartFrame();
        videoSubmitCommands((Gfx *) t->list.t.data_ptr);
        videoEndFrame();
    }
#endif

    /* Complete immediately (synchronous path). */
    schedPostDone(t->msgQ, t->msg);
}

/* Vsync lock: with the render thread on and the swap waiting for vblank, the
 * pump's tick grid and the display clock otherwise run free and beat against
 * each other (uneven frame pacing).
 * - The grid runs 2% above the display (never below tickhz), so the pipeline
 * fills and the swap, i.e. the display, is what holds the sim.
 * - While the pipeline is full (2 frames in flight) the grid point is skipped,
 * the pump wakes the moment a frame finishes (not before boss.c's half-tick
 * gate could pass),
 *   and the grid re-anchors there: one tick per vblank. Waking early only when
 *   full matters; waking on every finished frame serialised sim and render.
 * Only active while the display is at most 1.35x the tick rate and tickhz is
 * not 60 (whose gate is the vanilla constant). GE_VSYNCLOCK=0 turns it off,
 * GE_VSYNCLOCKDBG=1 traces it. */
static s32 portVsyncLock(long long tickhz, long long *pacehz)
{
#ifdef GE_VIDEO
    extern int gfx_vsync_pacing(void);
    extern int gfx_display_refresh_hz(void);
    static s32 s_Env = -1;
    static s32 s_Last = -1;
    s32 hz = 0;
    s32 on;

    if (s_Env < 0)
    {
        const char *e = getenv("GE_VSYNCLOCK");
        s_Env = (e != NULL && e[0] == '0') ? 0 : 1;
    }
    on = s_Env && tickhz > 0 && tickhz != 60 && portRenderAsyncActive() && gfx_vsync_pacing()
      && portRenderCanWaitCompletion();
    if (on)
    {
        hz = gfx_display_refresh_hz();
        on = hz > 0 && (long long) hz * 100 <= tickhz * 135;
    }
    if (on)
    {
        const long long over = (long long) hz + (hz + 49) / 50; /* +2%, at least +1 */

        *pacehz = (over > tickhz) ? over : tickhz;
    }
    if (on != s_Last)
    {
        printf("ge: video: vsync lock %s (display %d Hz, tickhz %d, pump %d Hz, render thread %s, vsync %s%s)\n",
               on ? "ON - frames paced by the swap" : "off",
               on ? hz : gfx_display_refresh_hz(), (int) tickhz, (int) *pacehz,
               portRenderAsyncActive() ? "on" : "off", gfx_vsync_pacing() ? "on" : "off",
               s_Env ? "" : ", GE_VSYNCLOCK=0");
        fflush(stdout);
        s_Last = on;
    }
    return on;
#else
    (void) tickhz;
    (void) pacehz;
    return 0;
#endif
}

/* vsync lock: is the pipeline full - both frames boss.c allows in flight
 * still unfinished, so the sim cannot tick until one is? */
static s32 portVsyncLockFull(void)
{
#ifdef GE_VIDEO
    return (s_DoneTail - s_DoneHead) >= 2u;
#else
    return 0;
#endif
}

/* vsync lock: 1 = a frame finished (already, or within ms) */
static s32 portVsyncLockWait(u32 ms)
{
#ifdef GE_VIDEO
    return portRenderWaitCompletion(ms);
#else
    (void) ms;
    return 0;
#endif
}

/* GE_VSYNCLOCKDBG=1: about once a second, how many pumps ran, how many found
 * the pipeline full and how many of those a finished frame woke. Locked and
 * healthy = all three equal the tick rate; pumps above it = wasted wakes. */
static u32 s_VlockWoke;
static void portVsyncLockDbg(s32 vlock, s32 vwait, long long pacehz)
{
    static s32 s_Dbg = -1;
    static u32 s_Pumps, s_Full;

    if (s_Dbg < 0)
    {
        s_Dbg = (getenv("GE_VSYNCLOCKDBG") != NULL);
    }
    if (!s_Dbg)
    {
        return;
    }
    s_Pumps++;
    s_Full += (vwait != 0);
    if (s_Pumps >= (u32) pacehz)
    {
        printf("ge: vsynclockdbg: lock %s, %u pumps, %u with the pipeline full, %u woken by a finished frame, gfx tasks %u\n",
               vlock ? "on" : "off", s_Pumps, s_Full, s_VlockWoke, g_PortGfxTasksSubmitted);
        s_Pumps = s_Full = s_VlockWoke = 0;
    }
}

#ifdef _WIN32
/* The pacer sleeps on a high-resolution waitable timer (Windows 10 1803+, ~0.5
 * ms) because plain Sleep() can wake ~16 ms late when Windows ignores the 1 ms
 * timer-resolution request of a power-throttled process. The process also opts
 * out of power throttling; plain Sleep() is the fallback on older Windows. */
static HANDLE s_PaceTimer;
static int s_PaceTimerTried;

static void paceSleepSetup(void)
{
    typedef BOOL (WINAPI *SetProcInfoFn)(HANDLE, int, LPVOID, DWORD);
    struct {
        ULONG Version, ControlMask, StateMask;
    } thr;
    SetProcInfoFn setinfo;

    s_PaceTimerTried = 1;
    s_PaceTimer = CreateWaitableTimerExW(NULL, NULL, 0x00000002 /* CREATE_WAITABLE_TIMER_HIGH_RESOLUTION */,
                                         TIMER_ALL_ACCESS);
    setinfo = (SetProcInfoFn) (void *) GetProcAddress(GetModuleHandleA("kernel32.dll"), "SetProcessInformation");
    thr.Version = 1;                  /* PROCESS_POWER_THROTTLING_CURRENT_VERSION */
    thr.ControlMask = 0x1 | 0x4;      /* EXECUTION_SPEED | IGNORE_TIMER_RESOLUTION */
    thr.StateMask = 0;                /* = never throttle either */
    printf("ge: sys: pacer sleep = %s, power throttling opt-out %s\n",
           s_PaceTimer != NULL ? "high-resolution waitable timer" : "Sleep() (no high-resolution timer on this Windows)",
           (setinfo != NULL && setinfo(GetCurrentProcess(), 4 /* ProcessPowerThrottling */, &thr, sizeof(thr)))
               ? "on" : "unavailable");
    fflush(stdout);
}

/* sleep `qpc` performance-counter ticks less the spin margin; 0 if too short to sleep.
 * The timer takes 100 ns units, so the wait is no longer rounded down to whole ms. */
static int paceSleepQpc(LONGLONG qpc, LONGLONG freq)
{
    LONGLONG hns;

    if (!s_PaceTimerTried)
    {
        paceSleepSetup();
    }
    /* stop early by what the wake-up can overshoot: ~0.5 ms on the timer, 1-2 ms on Sleep */
    hns = qpc * 10000000 / freq - (s_PaceTimer != NULL ? 7000 : 20000);
    if (hns <= 0)
    {
        return 0;
    }
    if (s_PaceTimer != NULL)
    {
        LARGE_INTEGER due;

        due.QuadPart = -hns;   /* relative, 100 ns units */
        if (SetWaitableTimer(s_PaceTimer, &due, 0, NULL, NULL, FALSE))
        {
            WaitForSingleObject(s_PaceTimer, INFINITE);
            return 1;
        }
    }
    Sleep((DWORD) (hns / 10000));
    return 1;
}
#endif

/**
 * frametiming.c waitForNextFrame (60 Hz path): its spin waits for the rest of
 * a field on osGetCount, up to ~16 ms of a core per tick. Sleep through all but
 * the last stretch of `counts` (osGetCount units, OS_CPU_COUNTER Hz); the
 * caller keeps spinning to the exact deadline, so its exit condition, and the
 * tick it admits, are unchanged. Too short to sleep safely: returns at once.
 */
void portTickSleepCounts(u32 counts)
{
    const unsigned long long us = (unsigned long long) counts * 1000000ull / (unsigned long long) OS_CPU_COUNTER;

#ifdef _WIN32
    static LARGE_INTEGER freq;   /* fixed at boot: asked once */

    if (freq.QuadPart == 0)
    {
        QueryPerformanceFrequency(&freq);
    }
    /* paceSleepQpc subtracts its own wake-up margin (0.7 ms timer, 2 ms Sleep) */
    (void) paceSleepQpc((LONGLONG) (us * (unsigned long long) freq.QuadPart / 1000000ull), freq.QuadPart);
#else
    if (us > 200ull)
    {   /* wake 0.1 ms early: nanosleep's overshoot (50 us timer slack plus
         * the wake-up) normally stays inside that, and a late wake only
         * moves the tick a little; the carry keeps its time */
        struct timespec d;
        const unsigned long long ns = (us - 100ull) * 1000ull;

        d.tv_sec = (time_t) (ns / 1000000000ull);
        d.tv_nsec = (long) (ns % 1000000000ull);
        nanosleep(&d, NULL);
    }
#endif
}

/* ---- portPumpEvents' harness and diagnostic one-shots --------------------
 * Each runs at the place in the pump it always did; none does anything unless
 * its environment variable is set. */

static void portPumpFrameLimit(void)
{
    static u32 framelimit;
    static s32 framelimit_read;

    /* Bring-up harness: GE_FRAMES=n runs n frames then prints stats and
     * exits cleanly, so the prove-out is scriptable. Unset = run forever. */
    if (!framelimit_read)
    {
        const char *env = getenv("GE_FRAMES");
        framelimit = (env != NULL) ? (u32) strtoul(env, NULL, 0) : 0;
        framelimit_read = 1;
    }
    if (framelimit != 0 && g_PortFramesPumped >= framelimit)
    {
        printf("ge: frame limit reached: frames=%u gfxtasks=%u\n",
               g_PortFramesPumped, g_PortGfxTasksSubmitted);
        {

            portRenderThreadStopForExit();   /* join it before any atexit teardown */
        }
        exit(0);
    }
}

static void portPumpDebugHooks(void)
{
    { /* GE_GUN_AUDIT[=frame#]: one-shot gun-model texture audit (gun.c
       * portGunTexAudit) once menus are up - values < 10 mean "use the
       * default frame". Diagnostic for the white-texture weapons. */
        static s32 auditFrame = -2;

        if (auditFrame == -2)
        {
            const char *e = getenv("GE_GUN_AUDIT");
            auditFrame = -1;
            if (e != NULL)
            {
                auditFrame = (s32) strtoul(e, NULL, 0);
                if (auditFrame < 10)
                {
                    auditFrame = 300;
                }
            }
        }
        if (auditFrame > 0 && g_PortFramesPumped == (u32) auditFrame)
        {
            extern void portGunTexAudit(void);
            portGunTexAudit();
        }
    }

    { /* GE_GUNSCAN[=frame#]: load EVERY gun record's first-person model
       * through the hands path, naming each BEFORE it loads, so a mod model
       * that faults the promote names itself as the log's last line. */
        static s32 scanFrame = -2;

        if (scanFrame == -2)
        {
            const char *e = getenv("GE_GUNSCAN");
            scanFrame = -1;
            if (e != NULL)
            {
                scanFrame = (s32) strtoul(e, NULL, 0);
                if (scanFrame < 10)
                {
                    scanFrame = 300;
                }
            }
        }
        if (scanFrame > 0 && g_PortFramesPumped == (u32) scanFrame)
        {
            extern void portGunModelScan(void);
            extern void portFindIntroTable(void);
            if (getenv("GE_FINDTABLE") != NULL) { portFindIntroTable(); }
            portGunModelScan();
        }
    }

    { /* GE_CRASHTEST=<frame>: write through a NULL pointer at that frame, to
       * check the crash report end to end (docs/port/crash-reports.md) */
        static s32 crashFrame = -2;

        if (crashFrame == -2)
        {
            const char *e = getenv("GE_CRASHTEST");
            crashFrame = (e != NULL) ? (s32) strtoul(e, NULL, 0) : -1;
        }
        if (crashFrame > 0 && g_PortFramesPumped == (u32) crashFrame)
        {
            *(volatile s32 *) (uintptr_t) 0x28 = 1;
        }
    }

    { /* GE_ROOM_AUDIT=1: per-frame room-block integrity sweep (bg.c) -
       * diagnostic for portal-traversal room corruption. The function
       * checks the env flag itself and is a no-op when unset. */
        extern void portRoomAuditTick(void);
        portRoomAuditTick();
    }
}

/* depth-0 duty: after the retrace duties */
static void portPumpStallTest(void)
{
    /* GE_STALLTEST=<seconds> (2 or more): park the main thread for good this
     * far into the run, to show the audio thread playing on through it (the
     * boot-time park for the watchdog is main.c's, any other value). */
    {
        static long stallAt = -1;
        static unsigned long long stallT0;

        if (stallAt < 0)
        {
            const char *e = getenv("GE_STALLTEST");

            stallAt = (e != NULL && atol(e) >= 2) ? atol(e) : 0;
            stallT0 = portProfNow();
        }
        if (stallAt != 0 && portProfNow() - stallT0 >= (unsigned long long) stallAt * 1000000ull)
        {
            portConLogf("ge: GE_STALLTEST: parking the main thread %ld s in - the music should play on\n", stallAt);
            for (;;)
            {
                g_PortFramesPumped++; /* keeps main.c's stall watchdog from ending the demonstration */
#ifdef _WIN32
                Sleep(1000);
#else
                struct timespec ts = { 1, 0 };
                nanosleep(&ts, NULL);
#endif
            }
        }
    }
}

void portPumpEvents(void)
{
    OSScClient *c;
    static s32 s_PumpDepth;
    static unsigned long long s_PumpEntryUs;

    static unsigned long long s_PumpExitUs, s_PumpExitSleepUs;

    if (s_PumpDepth++ == 0)
    {
        s_PumpEntryUs = portProfNow();
        if (s_PumpExitUs != 0)
        {   /* hitchlog.c: the game code since the last pump, less any
             * schedule sleep a nested pump took inside it */
            const unsigned long long span = s_PumpEntryUs - s_PumpExitUs;
            const unsigned long long slept = g_PortPumpSleepUs - s_PumpExitSleepUs;

            portHitchSimSpan(span > slept ? span - slept : 0);
        }
    }

    g_PortFramesPumped++;

    portPumpFrameLimit();
#ifndef GE_VIDEO
    {   /* headless: SIGTERM / SIGINT asked to stop (main.c portQuitSignalHandler) */
        extern int portQuitRequested(void);
        const int sig = portQuitRequested();

        if (sig != 0)
        {
            fprintf(stderr, "ge: signal %d - shutting down\n", sig);
            fprintf(stderr, "ge: clean exit\n");
            fflush(stdout);
            fflush(stderr);
            exit(0);
        }
    }
#endif

    /* Pace the fake retrace to absolute wall-clock targets, resyncing if more
     * than two frames behind; a relative sleep drifts and makes motion judder.
     * GE_NOSLEEP=1 turns pacing off for headless soaks (read once: getenv
     * on every pump was ~0.6% of the game thread). */
    static s32 s_NoSleep = -1;

    portEnvSet("GE_NOSLEEP", &s_NoSleep);
    if (!s_NoSleep)
    {
        /* The pump is the tick source, so GE_TICKHZ sets the interval of the
         * same absolute schedule; tickhz=0 (uncapped) skips pacing. */
        long long pacehz = (long long) portTickHz();

        if (pacehz <= 0)
        {
            goto pace_done;
        }
        /* vsync lock: may raise pacehz to just above the display; vwait =
         * the pipeline is full, so a finished frame ends the sleep */
        const long long gatehz = pacehz; /* boss.c's tick gate stays at tickhz */
        const s32 vlock = portVsyncLock(pacehz, &pacehz);
        const s32 vwait = vlock && portVsyncLockFull();
        portVsyncLockDbg(vlock, vwait, pacehz);
#ifdef _WIN32
        static LARGE_INTEGER s_PaceFreq;
        static LONGLONG s_PaceTarget;
        static LONGLONG s_PaceWake;  /* when the last pump woke ~ the last tick */
        LARGE_INTEGER now;

        if (s_PaceFreq.QuadPart == 0)
        {
            QueryPerformanceFrequency(&s_PaceFreq);
            QueryPerformanceCounter(&now);
            s_PaceTarget = now.QuadPart;
        }

        s_PaceTarget += s_PaceFreq.QuadPart / pacehz;
        QueryPerformanceCounter(&now);

        if (now.QuadPart > s_PaceTarget + (2 * s_PaceFreq.QuadPart / pacehz))
        {
            s_PaceTarget = now.QuadPart; /* fell behind: resync, no catch-up burst */
        }
        if (vwait)
        {
            /* pipeline full: this grid point cannot tick, and waking for it
             * just before the frame lands doubled the pumps (240/s at 120
             * ticks) - give the frame one more period, the timeout only a
             * backstop for a stalled swap */
            s_PaceTarget += s_PaceFreq.QuadPart / pacehz;
        }

        {
            LONGLONG idle_start = now.QuadPart;

            while (now.QuadPart < s_PaceTarget)
            {
                LONGLONG remain_ms = ((s_PaceTarget - now.QuadPart) * 1000) / s_PaceFreq.QuadPart;

                if (vwait)
                {
                    /* the same wait, but a finished frame ends it early (not
                     * before boss.c's half-tick gate could pass), since waking
                     * later with a non-vblank swap (VRR) was a pump the gate
                     * refused */
                    const LONGLONG gate_left = (s_PaceWake + s_PaceFreq.QuadPart / (2 * gatehz)) - now.QuadPart;

                    if (gate_left > 0)
                    {
                        const LONGLONG left = s_PaceTarget - now.QuadPart;

                        if (!paceSleepQpc((gate_left < left) ? gate_left : left, s_PaceFreq.QuadPart))
                        {
                            Sleep(0);
                        }
                    }
                    else if (portVsyncLockWait((remain_ms > 2) ? (u32) (remain_ms - 1) : 0u))
                    {
                        /* tick now, and the grid follows the display */
                        QueryPerformanceCounter(&now);
                        s_PaceTarget = now.QuadPart;
                        s_VlockWoke++;
                        break;
                    }
                    else if (remain_ms <= 2)
                    {
                        Sleep(0);
                    }
                }
                else if (!paceSleepQpc(s_PaceTarget - now.QuadPart, s_PaceFreq.QuadPart))
                {   /* high-resolution timer (paceSleepSetup), else Sleep */
                    Sleep(0); /* final stretch: yield-spin to the exact target */
                }
                QueryPerformanceCounter(&now);
            }
            s_PaceWake = now.QuadPart;

            /* Title-bar 'idle%': how much of each second the pump spends
             * waiting for its schedule. ~0 means the loop genuinely has no
             * slack (real work); a healthy number means the pacer IS
             * sleeping and something else sets the rate (sleep overshoot,
             * granularity). Settles pacer-vs-work without a profiler. */
            g_PortPumpSleepUs += (unsigned long long)
                ((now.QuadPart - idle_start) * 1000000 / s_PaceFreq.QuadPart);
        }
#else
        /* Same absolute schedule as the Windows branch, so frame work eats
         * into the interval instead of adding to a fixed sleep. A target
         * already in the past returns immediately. */
        static struct timespec s_PaceTarget;
        static struct timespec s_PaceWake;  /* when the last pump woke ~ the last tick */
        struct timespec now;
        long long behind;

        clock_gettime(CLOCK_MONOTONIC, &now);
        if (s_PaceTarget.tv_sec == 0 && s_PaceTarget.tv_nsec == 0)
        {
            s_PaceTarget = now;
        }

        s_PaceTarget.tv_nsec += (long) (1000000000LL / pacehz);
        if (s_PaceTarget.tv_nsec >= 1000000000L)
        {
            s_PaceTarget.tv_nsec -= 1000000000L;
            s_PaceTarget.tv_sec += 1;
        }

        /* fell behind by more than two frames: resync, no catch-up burst */
        behind = (long long) (now.tv_sec - s_PaceTarget.tv_sec) * 1000000000LL
               + (now.tv_nsec - s_PaceTarget.tv_nsec);
        if (behind > (2 * 1000000000LL / pacehz))
        {
            s_PaceTarget = now;
        }
        if (vwait)
        {   /* see the Windows branch: pipeline full, one more period */
            s_PaceTarget.tv_nsec += (long) (1000000000LL / pacehz);
            if (s_PaceTarget.tv_nsec >= 1000000000L)
            {
                s_PaceTarget.tv_nsec -= 1000000000L;
                s_PaceTarget.tv_sec += 1;
            }
        }

        if (vwait)
        {   /* see the Windows branch: wait for the target, but a finished
             * frame ends it early and the grid follows the display */
            for (;;)
            {
                struct timespec t;
                long long remain;

                clock_gettime(CLOCK_MONOTONIC, &t);
                remain = (long long) (s_PaceTarget.tv_sec - t.tv_sec) * 1000000000LL
                       + (s_PaceTarget.tv_nsec - t.tv_nsec);
                if (remain <= 0)
                {
                    break;
                }
                {   /* not before boss.c's half-tick gate could pass (Windows branch) */
                    const long long gate_left = (long long) (s_PaceWake.tv_sec - t.tv_sec) * 1000000000LL
                                              + (s_PaceWake.tv_nsec - t.tv_nsec) + 1000000000LL / (2 * gatehz);

                    if (gate_left > 0)
                    {
                        const long long ns = (gate_left < remain) ? gate_left : remain;
                        struct timespec d;

                        d.tv_sec = (time_t) (ns / 1000000000LL);
                        d.tv_nsec = (long) (ns % 1000000000LL);
                        nanosleep(&d, NULL);
                        continue;
                    }
                }
                if (portVsyncLockWait((remain > 2000000LL) ? (u32) (remain / 1000000LL - 1) : 0u))
                {
                    clock_gettime(CLOCK_MONOTONIC, &s_PaceTarget);
                    s_VlockWoke++;
                    break;
                }
                if (remain <= 2000000LL)
                {
                    while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &s_PaceTarget, NULL) == EINTR)
                    {
                    }
                    break;
                }
            }
        }
        else
        {
            while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &s_PaceTarget, NULL) == EINTR)
            {
                /* interrupted by a signal: retry to the same absolute target */
            }
        }

        {   /* see the Windows branch: title-bar 'idle%' */
            struct timespec after;
            clock_gettime(CLOCK_MONOTONIC, &after);
            s_PaceWake = after;
            {
                long long slept = (long long) (after.tv_sec - now.tv_sec) * 1000000000LL
                                + (after.tv_nsec - now.tv_nsec);
                if (slept > 0) { g_PortPumpSleepUs += (unsigned long long) (slept / 1000); }
            }
        }
#endif
pace_done:
        ;   /* tickhz=0 (uncapped) jumps here: no pacing at all */
    }

    /* Visible progress heartbeat, every 60 pumps (once a second at 60 Hz, more
     * often at a higher tick). Keep the cadence and the flush: a harness log
     * has stdout and stderr in one file, and where a stderr line lands among
     * the buffered stdout lines is decided by these flushes - gate this on a
     * clock and the same run's log interleaves differently each time. */
    if ((g_PortFramesPumped % 60u) == 0u)
    {
        printf("ge: frame %u | gfx tasks submitted %u\n",
               g_PortFramesPumped, g_PortGfxTasksSubmitted);
        fflush(stdout);
    }

    portPumpDebugHooks();

    /* Per-frame duties run only in the outermost pump. A pump nested inside
     * an audio-side osRecvMesg would otherwise run musicFadeTick mid-way
     * through sndHandleEvent's list walk and hang it in an endless loop. */
    if (s_PumpDepth == 1)
    {

#ifdef GE_VIDEO
    { /* Render-thread mode: SDL window events must pump on this (window-owning)
       * thread, before joyPoll so fresh device/window state precedes the input
       * read. */
        extern void gfx_poll_events(void);
        gfx_poll_events();
    }
#endif

    /* Stand-in for the N64 retrace handler's joyPoll, without which no input
     * reaches the game. It must run every pump, not at 60Hz: each tick drains
     * the sample ring, and ticks with no sample lose button edges. */
    {
        extern s32 g_ContQueuesCreated;
        extern void joyPoll(void);
        unsigned long long ge_joy_t = portProfNow();

        if (g_ContQueuesCreated)
        {
            joyPoll();
        }
        g_PortJoyUs += portProfNow() - ge_joy_t;
    }

    /* The ge-audio thread phase-locks its frame grid to the game's field
     * tick, so a sound posted in a tick is always in the frame rendered just
     * after it (the pump's lockstep, murkantor/Project-Midas#51). */
    {
        static s32 lastField;

        if (currentFrameCounter != lastField)
        {
            lastField = currentFrameCounter;
            portAudioFieldTick();
        }
    }

    /* The retrace handler's other duty (sched.c:322): advance the music
     * fades. Their steps are authored per retrace, so this one is gated to
     * the retrace rate or fades would run too fast at higher tick rates. */
    if (portRetraceDutyDue())
    {
        extern void musicFadeTick(void);

        musicFadeTick();
    }

    portPumpStallTest();

    }   /* end depth-0 duty block */

#ifdef GE_VIDEO
    /* Render-thread mode, at ANY depth: post the DONE message for each
     * frame the render thread finished. Any depth because the boss loop's
     * blocking osRecvMesg for exactly this DONE re-enters the pump - a
     * depth-0-only drain would deadlock the mission-start drain loop. */
    {
        s32 n = portRenderDrainCompletions();

        while (n-- > 0 && s_DoneHead != s_DoneTail)
        {
            schedPostDone(s_DonePending[s_DoneHead % 8].q, s_DonePending[s_DoneHead % 8].m);
            s_DoneHead++;
        }
    }
#endif

    /* Always fanned out, at any depth: this message is what the blocking
     * wait that re-entered us is waiting for. */
    for (c = os_scheduler.clientList; c != NULL; c = c->next)
    {
        if (c->msgQ != NULL)
        {
            osSendMesg(c->msgQ, (OSMesg) &s_PortRetraceMsg, OS_MESG_NOBLOCK);
        }
    }

    /* Depth-guarded: osRecvMesg re-enters the pump from inside blocking
     * waits, and nested intervals would be counted twice. */
    if (--s_PumpDepth == 0)
    {
        s_PumpExitUs = portProfNow();
        s_PumpExitSleepUs = g_PortPumpSleepUs;
        g_PortPumpUs += s_PumpExitUs - s_PumpEntryUs;
    }
}
