/*
 * SOFT RESET: the N64's reset button, in process (docs/port/soft-reset.md).
 *
 * A console reset re-runs boot, which reloads the game's data segment from
 * the cart. The port's equivalent of that data segment is the game's own
 * globals: every .data / .bss / COMMON section of the objects under src/ and
 * assets/ (the decompiled game, the engine, the compiled asset tables). Their
 * address ranges come from the linker map, after every link
 * (scripts/port/gen_softreset_ranges.py -> ge.snap next to the exe); this
 * file snapshots them at the first line of main() and copies them back on a
 * reset. The port's own globals (window, GL, audio, input, settings, the
 * console) are not in the table and live on untouched - the window never
 * closes.
 *
 * ge.snap must match THIS exe (PE TimeDateStamp + file size). Missing, stale
 * or a range outside the exe's writable sections = soft reset unavailable,
 * said once.
 *
 * GE_SOFTRESET_VERIFY=1: keep a second copy of the game ranges just before
 * mainproc on the cold boot, and after every soft reset compare the same
 * point byte for byte. Same cart => any difference is state the reset did
 * not put back (a port step that wrote game globals and was not re-run),
 * logged by address for the map to name.
 *
 * Windows only for now (the PE checks); elsewhere it reports unavailable.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif
#include <ultra64.h>
#include "port_video.h"
#include "port_sched.h"
#include "port_host.h"
#include "port_audio.h"
#include "port_textures.h"
#include "port_console.h"


#define SNAP_MAX_RANGES 256

struct snaprange {
    u8 *addr;
    u32 size;
    u8 *copy;     /* the boot values */
    u8 *verify;   /* GE_SOFTRESET_VERIFY: the state just before mainproc on the cold boot */
};

static struct snaprange sRanges[SNAP_MAX_RANGES];
static s32 sRangeCount;
static s32 sAvailable;
static u32 sTotal;
static char sWhy[200] = "not initialised";
static s32 sVerify;

const char *portSoftResetWhyNot(void)
{
    return sAvailable ? "" : sWhy;
}

s32 portSoftResetAvailable(void)
{
    return sAvailable;
}

#ifdef _WIN32
/* the exe's writable sections, from its own in-memory PE header */
static s32 snapInWritableSection(u32 lo, u32 hi)
{
    const u8 *base = (const u8 *) GetModuleHandleW(NULL);
    const IMAGE_DOS_HEADER *dos = (const IMAGE_DOS_HEADER *) base;
    const IMAGE_NT_HEADERS *nt = (const IMAGE_NT_HEADERS *) (base + dos->e_lfanew);
    const IMAGE_SECTION_HEADER *sec = IMAGE_FIRST_SECTION(nt);
    u32 i;

    for (i = 0; i < nt->FileHeader.NumberOfSections; i++) {
        u32 s = (u32) (uintptr_t) base + sec[i].VirtualAddress;
        u32 e = s + sec[i].Misc.VirtualSize;
        if ((sec[i].Characteristics & IMAGE_SCN_MEM_WRITE) && lo >= s && hi <= e) {
            return 1;
        }
    }
    return 0;
}

static u32 snapExeStamp(void)
{
    const u8 *base = (const u8 *) GetModuleHandleW(NULL);
    const IMAGE_DOS_HEADER *dos = (const IMAGE_DOS_HEADER *) base;
    const IMAGE_NT_HEADERS *nt = (const IMAGE_NT_HEADERS *) (base + dos->e_lfanew);
    return nt->FileHeader.TimeDateStamp;
}

static long snapExeSize(void)
{
    char path[MAX_PATH];
    struct stat st;

    if (GetModuleFileNameA(NULL, path, MAX_PATH) == 0 || stat(path, &st) != 0) {
        return -1;
    }
    return (long) st.st_size;
}
#endif

/* First line of main(): read ge.snap, check it is THIS exe's, copy the ranges. */
void portSoftResetBoot(void)
{
#ifdef _WIN32
    FILE *f = fopen(portRootPath("ge.snap"), "r");
    char line[256];
    u32 stamp = 0;
    long size = -1;
    s32 version = 0;
    s32 i;
    const char *e = getenv("GE_SOFTRESET_VERIFY");

    sVerify = (e != NULL && e[0] != '\0' && e[0] != '0');
    if (f == NULL) {
        snprintf(sWhy, sizeof(sWhy), "no ge.snap next to the exe");
        return;
    }
    while (fgets(line, sizeof(line), f) != NULL) {
        unsigned a, n;
        if (sscanf(line, "gesnap %d", &version) == 1) continue;
        if (sscanf(line, "stamp %x", &stamp) == 1) continue;
        if (sscanf(line, "size %ld", &size) == 1) continue;
        if (sscanf(line, "r %x %x", &a, &n) == 2) {
            if (sRangeCount >= SNAP_MAX_RANGES) {
                snprintf(sWhy, sizeof(sWhy), "ge.snap has more than %d ranges", SNAP_MAX_RANGES);
                fclose(f);
                sRangeCount = 0;
                return;
            }
            sRanges[sRangeCount].addr = (u8 *) (uintptr_t) a;
            sRanges[sRangeCount].size = n;
            sRangeCount++;
        }
    }
    fclose(f);
    if (version != 1 || stamp != snapExeStamp() || size != snapExeSize()) {
        snprintf(sWhy, sizeof(sWhy), "ge.snap is not this exe's (stamp %08x/%08x, size %ld/%ld) - rebuild",
                 stamp, snapExeStamp(), size, snapExeSize());
        sRangeCount = 0;
        return;
    }
    for (i = 0; i < sRangeCount; i++) {
        u32 lo = (u32) (uintptr_t) sRanges[i].addr;
        if (!snapInWritableSection(lo, lo + sRanges[i].size)) {
            snprintf(sWhy, sizeof(sWhy), "range %08x+%x is outside the exe's writable sections", lo, sRanges[i].size);
            sRangeCount = 0;
            return;
        }
    }
    for (i = 0; i < sRangeCount; i++) {
        sRanges[i].copy = (u8 *) malloc(sRanges[i].size);
        if (sRanges[i].copy == NULL) {
            snprintf(sWhy, sizeof(sWhy), "no memory for the %u-byte snapshot", sRanges[i].size);
            sRangeCount = 0;
            return;
        }
        memcpy(sRanges[i].copy, sRanges[i].addr, sRanges[i].size);
        sTotal += sRanges[i].size;
    }
    sAvailable = 1;
    portConLogf("ge: softreset: %d game range(s), %u bytes snapshotted%s\n", (int) sRangeCount, sTotal,
                sVerify ? " (GE_SOFTRESET_VERIFY: checking the pre-game state after each reset)" : "");
#else
    snprintf(sWhy, sizeof(sWhy), "Windows only for now");
#endif
}

/* ---- the reset itself ---------------------------------------------------- */

/* the port's side of the reset, one hook per piece of port state the audit
 * found pointing at game or cart data (docs/port/soft-reset.md, the ledger).
 * Weak no-ops where the owner is not in this build (headless: no video.c /
 * audio_pc.c). */
__attribute__((weak)) void portVideoSoftResetBefore(void) {}
__attribute__((weak)) void portVideoSoftResetAfter(void) {}
__attribute__((weak)) void portAudioSoftReset(void) {}
extern void portWidenSoftReset(void);          /* romfile_widen.c: 64-bit host-layout blocks the arena gave back */
extern void portSegmentsSoftReset(void);       /* segments.c: the logo's in-place swap */
extern void portRandomSoftReset(void);         /* n64_random.c: the game's seeds */
extern void portCdataTablesSoftReset(void);    /* romdata_tables.c: added-record header slots */
extern void romdataReserve(void);              /* romdata.c: serve the cart again */
extern void portEepromSoftReset(void);         /* libultra_shim.c: read the save file again */
extern void portSaveSoftReset(void);           /* port_save.c: forget the loaded midas.sav */
extern unsigned int g_PortFramesPumped;

/* main.c's stall watchdog leaves the process alone while this is set: a
 * cart reload pumps no frames for as long as that takes */
volatile int g_PortSoftResetBusy;

static s32 sPending;
static s32 sResets;

/** Ask for a reset at the top of the next game frame, SAME cart. */
s32 portSoftResetRequest(void)
{
    if (!sAvailable) {
        portConLogf("ge: softreset: unavailable (%s)\n", sWhy);
        return 0;
    }
    sPending = 1;
    portConLogf("ge: softreset: requested\n");
    return 1;
}

/* GE_SOFTRESET_AT=<frame>[,<count>]: reset when the pump reaches <frame>,
 * then every <frame> frames after, <count> times (default 1) - the harness. */
static void softResetHarness(void)
{
    static s32 parsed, every, left;
    static unsigned int next;

    if (!parsed) {
        const char *e = getenv("GE_SOFTRESET_AT");
        parsed = 1;
        left = 0;
        if (e != NULL && sscanf(e, "%d", &every) == 1 && every > 0) {
            const char *c = strchr(e, ',');
            left = (c != NULL) ? atoi(c + 1) : 1;
            next = (unsigned int) every;
        }
    }
    if (left > 0 && g_PortFramesPumped >= next) {
        left--;
        next = g_PortFramesPumped + (unsigned int) every;
        portSoftResetRequest();
    }
}

/** boss.c: 1 while a reset has been asked for and has not left yet - the main loop starts no
 * new frame, so the one in flight drains and portSoftResetPoint is reached. */
s32 portSoftResetPending(void)
{
    return sPending;
}

/** boss.c, at the top of a frame with no gfx in flight: the only place the
 * reset may leave from (no port lock held, the pump and audio not nested). */
void portSoftResetPoint(void)
{
    softResetHarness();
    if (!sPending) {
        return;
    }
    sPending = 0;
    g_PortSoftResetBusy = 1;    /* cleared just before mainproc (portSoftResetCheckpoint) */
    portConLogf("ge: softreset: leaving the game at frame %u\n", g_PortFramesPumped);
    portVideoSoftResetBefore(); /* render thread stopped, address-keyed caches dropped */
    portSchedSoftReset();
    portAudioSoftReset();
    portSoftResetJump();        /* never returns */
}

/* THE RESTORE LIST: every piece of port state that pointed into the old game
 * or the old cart, put back in this order once the game's globals are at
 * their boot values and the high arena is back at its mark. A module that
 * caches anything about the running cart adds its hook HERE (the two ends of
 * the reset that need the window - portVideoSoftResetBefore / After - and the
 * cart reload itself stay spelled out in the functions around this). */
static void *sReleased;   /* what portAllocHighReleaseToMark gave back, for the texture hook */

static void softResetTextures(void)
{
    portTexSoftReset(sReleased);
}

static const struct {
    const char *what;
    void (*fn)(void);
} sRestoreHooks[] = {
    { "romfile_widen.c: host-layout blocks the arena gave back", portWidenSoftReset },
    { "port_textures.c: textures in the released arena",         softResetTextures },
    { "segments.c: the logo's in-place swap",                    portSegmentsSoftReset },
    { "audio_bnkf.c: the bank swap's visited list",              portBnkfSoftReset },
    { "n64_random.c: the game's seeds",                          portRandomSoftReset },
    { "romdata_tables.c: added-record header slots",             portCdataTablesSoftReset },
    { "libultra_shim.c: read the save file again",               portEepromSoftReset },
    { "port_save.c: forget the loaded midas.sav",                portSaveSoftReset },
};

/* main.c, back in main after the jump: every game global to its boot value,
 * then the port state that pointed at the old game, then the cart again. */
void portSoftResetRestore(void)
{
    s32 i;

    sResets++;
    for (i = 0; i < sRangeCount; i++) {
        memcpy(sRanges[i].addr, sRanges[i].copy, sRanges[i].size);
    }
    sReleased = portAllocHighReleaseToMark();
    for (i = 0; i < (s32) (sizeof(sRestoreHooks) / sizeof(sRestoreHooks[0])); i++) {
        sRestoreHooks[i].fn();
    }
    romdataReserve();   /* serve the cart again */
    portVideoSoftResetAfter();
    portConLogf("ge: softreset: reset %d done - %u bytes of game globals restored\n", (int) sResets, sTotal);
}

/* Just before mainproc. Cold boot: remember the state (verify mode).
 * After a reset: compare with it and log every differing run of bytes. */
void portSoftResetCheckpoint(s32 afterReset)
{
    s32 i;
    u32 runs = 0, bytes = 0;

    g_PortSoftResetBusy = 0;    /* frames from here on: the watchdog watches again */
    if (!afterReset) {
        portAllocHighSetMark(); /* what the arena holds before the game first runs stays */
    }
    if (!sAvailable || !sVerify) {
        return;
    }
    if (!afterReset) {
        for (i = 0; i < sRangeCount; i++) {
            sRanges[i].verify = (u8 *) malloc(sRanges[i].size);
            if (sRanges[i].verify != NULL) {
                memcpy(sRanges[i].verify, sRanges[i].addr, sRanges[i].size);
            }
        }
        return;
    }
    for (i = 0; i < sRangeCount; i++) {
        const u8 *now = sRanges[i].addr;
        const u8 *was = sRanges[i].verify;
        u32 j = 0;

        if (was == NULL) {
            continue;
        }
        while (j < sRanges[i].size) {
            u32 k;
            if (now[j] == was[j]) {
                j++;
                continue;
            }
            for (k = j; k < sRanges[i].size && now[k] != was[k]; k++) {
            }
            if (runs < 4096) {
                portConLogf("ge: softreset verify: %08x +%u bytes differ from the cold boot (first %02x -> %02x)\n",
                            (unsigned) (uintptr_t) (now + j), k - j, was[j], now[j]);
            }
            runs++;
            bytes += k - j;
            j = k;
        }
    }
    portConLogf("ge: softreset verify: %u differing run(s), %u byte(s) %s\n", runs, bytes,
                runs == 0 ? "- the reset put every game global back" : "(name them: scripts/port/softreset_name.py, docs/port/soft-reset.md)");
}
