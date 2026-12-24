/**
 * Crash and hang reporting for the PC port: the fatal-signal / SEH handlers,
 * the backtrace walkers, the GE_WATCH hardware watchpoints and the stall
 * watchdog. Moved out of main.c, which arms them all with one call
 * (portCrashHandlersArm). crash_report.c writes the report file these print
 * into (docs/port/crash-reports.md).
 */
#if !defined(_WIN32) && !defined(_GNU_SOURCE)
#define _GNU_SOURCE /* REG_ERR in <ucontext.h>: write vs read in the crash report */
#endif
#include <stdio.h>
#include <stdlib.h>
#include <signal.h>
#include <stdarg.h>
#include <setjmp.h> /* the soft reset's way back to main (softreset.c) */
#include <ultra64.h>
#include "port_host.h"
#ifdef _WIN32
#include <direct.h>   /* _mkdir: portLogPath */
#else
#include <sys/stat.h> /* mkdir: portLogPath */
#endif

/* port_console.c: same output as the fprintf(stderr, ...) this replaced,
 * plus a silent copy in the tilde console ring (spec section 7). */
extern void portConLogf(const char *fmt, ...);

#include <stdint.h>
#include <string.h>

/* Crash output tee: a launch with no console (the GUI-subsystem exe) would
 * lose the whole dump. Mirror every crash line into a new
 * Data/Logs/crash-<date>_<time>.log (crash_report.c: one report per crash,
 * never overwritten, unbuffered as the process is dying). */
const char *portLogPath(const char *name);
FILE *portCrashReportFile(void);
void portCrashReportFinish(void);
void portCrashExplainAccess(int access, uintptr_t addr);
void portCrashExplainText(const char *text);
const char *portCrashSymbolize(uintptr_t addr);
void portCrashSetDirectLog(const char *path);

/* 1 = a normal quit has begun (the close box, Exit Game, the quit key, a frame
 * limit) and exit() is running the atexit savers: the stall watchdog stops
 * treating the silence as a hang, and relaunch.c's last handler leaves without
 * the DLL detach calls (portExitFinish). */
volatile int g_PortExiting;

/* Bumped by the loaders (osPiStartDma, portAllocHigh): tells the stall
 * watchdog a load that pumps no frames is still getting somewhere. */
volatile unsigned int g_PortLoadProgress;

static FILE *crashLogFile(void)
{
    return portCrashReportFile();
}

/* " in name+0xoff" for a frame in the game's image, or "" */
static const char *crashSym(uintptr_t addr)
{
    static char buf[520];
    const char *s = portCrashSymbolize(addr);
    if (s == NULL) {
        return "";
    }
    snprintf(buf, sizeof(buf), " in %s", s);
    return buf;
}

static void crashPrintf(const char *fmt, ...)
{
    va_list ap;
    FILE *f = crashLogFile();

    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    if (f != NULL) {
        va_start(ap, fmt);
        vfprintf(f, fmt, ap);
        va_end(ap);
    }
}

#ifdef _WIN32
#include <windows.h>
#include <dbghelp.h>
#include <io.h> /* _dup2/_fileno: portDirectLaunchLog */

/* One register set for both PE targets: x64 reads the 64-bit context
 * (Rip/Rbp/Rsp) and walks 8-byte frame slots, i386 keeps Eip/Ebp/Esp.
 * Addresses are printed through PORT_ADDR so one format serves both. */
#ifdef _WIN64
#define PORT_CTX_IP(c) ((c)->Rip)
#define PORT_CTX_FP(c) ((c)->Rbp)
#define PORT_CTX_SP(c) ((c)->Rsp)
#define PORT_IMAGE_MACHINE IMAGE_FILE_MACHINE_AMD64
#else
#define PORT_CTX_IP(c) ((c)->Eip)
#define PORT_CTX_FP(c) ((c)->Ebp)
#define PORT_CTX_SP(c) ((c)->Esp)
#define PORT_IMAGE_MACHINE IMAGE_FILE_MACHINE_I386
#endif
typedef uintptr_t portAddr; /* a code, frame or stack address */
#define PORT_ADDR(a) ((unsigned long long) (uintptr_t) (a))

/* Windows backtrace via dbghelp (SEH catches faults signal() misses on
 * MinGW). addr2line -e build_win/ge.exe on the printed addresses.
 *
 * Rare-logo crash diagnostic (guMtxF2L +0x6a, video-only): also prints the
 * fault address + access type, an EBP-chain walk (StackWalk64 stalls without
 * symbols), the memp arena bounds, and the title-sequence matrix pointers so
 * a wild write target can be told apart from a corrupted pointer/index. */
static int portPtrReadable(const void *p, size_t n)
{
    MEMORY_BASIC_INFORMATION mbi;
    if (!VirtualQuery(p, &mbi, sizeof(mbi))) return 0;
    if (mbi.State != MEM_COMMIT || (mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD))) return 0;
    return (const char *) p + n <= (const char *) mbi.BaseAddress + mbi.RegionSize;
}


/* Name the module that owns an address (stalls often sit under injected DLLs
 * such as gameoverlayrenderer), using VirtualQuery's AllocationBase as the
 * module handle. This is deliberately loader-lock-free: GetModuleFileNameA
 * takes the loader lock, and the watchdog calls this with the main thread
 * suspended, possibly while it holds that lock, so the name is read straight
 * from the mapped image's PE export directory (the exe is matched by its base
 * via GetModuleHandle(NULL)). Every read is bounds-checked and nothing here can
 * block; an unnamed image prints "?" with the absolute address kept as the
 * offset. */
static const char *portModuleFor(portAddr addr, portAddr *offset)
{
    static char name[64];
    MEMORY_BASIC_INFORMATION mbi;
    const unsigned char *base;
    DWORD pe, expRva, nameRva, i;
    WORD magic;

    *offset = addr;
    if (!VirtualQuery((void *) (uintptr_t) addr, &mbi, sizeof(mbi)) || mbi.AllocationBase == NULL) {
        return "?";
    }
    base = (const unsigned char *) mbi.AllocationBase;
    if ((HMODULE) mbi.AllocationBase == GetModuleHandleA(NULL)) {
        *offset = addr - (portAddr) base;
        return "ProjectMidas.exe";
    }
    if (!portPtrReadable(base, 0x40) || base[0] != 'M' || base[1] != 'Z') {
        return "?";
    }
    pe = *(const DWORD *) (base + 0x3C);
    /* "PE\0\0" + COFF(20) + optional header: DataDirectory[EXPORT] sits at
     * pe+0x78 in a PE32 image (magic 0x10B) and pe+0x88 in PE32+ (0x20B) */
    if (pe > 0x1000 || !portPtrReadable(base + pe, 0x90) ||
        *(const DWORD *) (base + pe) != 0x00004550ul) {
        return "?";
    }
    magic = *(const WORD *) (base + pe + 0x18);
    if (magic == 0x10B) {
        expRva = *(const DWORD *) (base + pe + 0x78);
    } else if (magic == 0x20B) {
        expRva = *(const DWORD *) (base + pe + 0x88);
    } else {
        return "?";
    }
    if (expRva == 0 || !portPtrReadable(base + expRva, 0x28)) {
        return "?";
    }
    nameRva = *(const DWORD *) (base + expRva + 0x0C);
    if (nameRva == 0 || !portPtrReadable(base + nameRva, sizeof(name))) {
        return "?";
    }
    for (i = 0; i < sizeof(name) - 1 && base[nameRva + i] != '\0'; i++) {
        name[i] = (char) base[nameRva + i];
    }
    name[i] = '\0';
    *offset = addr - (portAddr) base;
    return name;
}

#ifdef _WIN64
/* x64 keeps no frame-pointer chain: GCC builds SEH frames, so [rbp] holds a
 * saved register or a local and [rbp+8] is not a return address. Unwind
 * through the images' .pdata instead (RtlVirtualUnwind on a CONTEXT copy; a
 * leaf function has no entry and its return address sits at [rsp]). Works on
 * a suspended thread's GetThreadContext as well. */
static int portUnwindStep(CONTEXT *c)
{
    DWORD64 imageBase = 0;
    RUNTIME_FUNCTION *fn;

    if (!portPtrReadable((const void *) (uintptr_t) c->Rsp, sizeof(DWORD64))) {
        return 0;
    }
    fn = RtlLookupFunctionEntry(c->Rip, &imageBase, NULL);
    if (fn == NULL) {
        c->Rip = *(const DWORD64 *) (uintptr_t) c->Rsp;
        c->Rsp += sizeof(DWORD64);
    } else {
        PVOID handlerData = NULL;
        DWORD64 establisher = 0;
        RtlVirtualUnwind(UNW_FLAG_NHANDLER, imageBase, c->Rip, fn, c, &handlerData, &establisher, NULL);
    }
    return c->Rip != 0;
}

static void portUnwindBacktrace(const CONTEXT *start, int frames, const char *prefix)
{
    CONTEXT c = *start;
    int d;

    for (d = 0; d < frames; d++) {
        portAddr off;
        const char *mod;
        if (!portUnwindStep(&c)) break;
        mod = portModuleFor((portAddr) c.Rip, &off);
        crashPrintf("%s#%d 0x%08llx (%s+0x%llx)%s\n", prefix, d, PORT_ADDR(c.Rip), mod, PORT_ADDR(off), crashSym(c.Rip));
    }
}
#endif

/* One sentence on what the exception means, for whoever reads the report. */
static void portCrashExplainCode(EXCEPTION_POINTERS *ep)
{
    const EXCEPTION_RECORD *r = ep->ExceptionRecord;

    switch (r->ExceptionCode) {
        case EXCEPTION_ACCESS_VIOLATION:
            if (r->NumberParameters >= 2) {
                portCrashExplainAccess((int) r->ExceptionInformation[0], (uintptr_t) r->ExceptionInformation[1]);
            }
            break;
        case EXCEPTION_STACK_OVERFLOW:
            portCrashExplainText("the stack overflowed: a function called itself without end, or a huge local array.");
            break;
        case EXCEPTION_ILLEGAL_INSTRUCTION:
            portCrashExplainText("the CPU met an instruction it cannot run: a jump into data, or a CPU missing a required feature.");
            break;
        case EXCEPTION_PRIV_INSTRUCTION:
            portCrashExplainText("the code ran a privileged instruction: a jump into data.");
            break;
        case EXCEPTION_INT_DIVIDE_BY_ZERO:
            portCrashExplainText("an integer division by zero.");
            break;
        case EXCEPTION_IN_PAGE_ERROR:
            portCrashExplainText("Windows could not read part of the game from disk (a removed drive or a failing disk).");
            break;
        case EXCEPTION_DATATYPE_MISALIGNMENT:
            portCrashExplainText("a misaligned memory access: a corrupt pointer.");
            break;
        case 0xC0000409: /* STATUS_STACK_BUFFER_OVERRUN / __fastfail */
            portCrashExplainText("the program stopped itself after detecting corrupted memory (fast fail).");
            break;
        default:
            portCrashExplainText("an unexpected exception (see the code above).");
            break;
    }
}

static LONG WINAPI portSehHandler(EXCEPTION_POINTERS *ep)
{
    extern int current_menu;
    extern int g_MainStageNum;
    extern unsigned int g_PortFramesPumped;
    extern Mtx *matrixBufferRareLogo0, *matrixBufferRareLogo1, *matrixBufferRareLogo2;
    extern Mtx *matrixBufferGunbarrel0, *matrixBufferGunbarrel1;
    extern Mtx *matrixBufferIntroBackdrop, *matrixBufferIntroBond;
    extern u32 D_8002A7D0;
    void *portGetMempArena(u32 *outsize);
    CONTEXT *ctx = ep->ContextRecord;
    STACKFRAME64 sf;
    HANDLE proc = GetCurrentProcess();
    HANDLE thr = GetCurrentThread();
    u32 arenasize = 0;
    void *arena;
    /* snapshot before StackWalk64 - it MUTATES the CONTEXT it walks */
    portAddr faultEip = PORT_CTX_IP(ctx);
#ifdef _WIN64
    CONTEXT ctxStart = *ctx;
#else
    portAddr ebp = PORT_CTX_FP(ctx);
#endif
    int i;

    crashPrintf( "\nge: EXCEPTION 0x%08lx (menu=%d stage=%d frame=%u)\n",
            (unsigned long) ep->ExceptionRecord->ExceptionCode,
            current_menu, g_MainStageNum, g_PortFramesPumped);
    if (ep->ExceptionRecord->ExceptionCode == EXCEPTION_ACCESS_VIOLATION &&
        ep->ExceptionRecord->NumberParameters >= 2) {
        crashPrintf( "  %s of address 0x%08llx at eip 0x%08llx%s\n",
                ep->ExceptionRecord->ExceptionInformation[0] ? "WRITE" : "READ",
                PORT_ADDR(ep->ExceptionRecord->ExceptionInformation[1]),
                PORT_ADDR(PORT_CTX_IP(ctx)), crashSym(PORT_CTX_IP(ctx)));
    }
    portCrashExplainCode(ep);
#ifdef _WIN64
    crashPrintf( "  rax=%016llx rbx=%016llx rcx=%016llx rdx=%016llx\n  rsi=%016llx rdi=%016llx rbp=%016llx rsp=%016llx\n",
            PORT_ADDR(ctx->Rax), PORT_ADDR(ctx->Rbx), PORT_ADDR(ctx->Rcx), PORT_ADDR(ctx->Rdx),
            PORT_ADDR(ctx->Rsi), PORT_ADDR(ctx->Rdi), PORT_ADDR(ctx->Rbp), PORT_ADDR(ctx->Rsp));
    crashPrintf( "  r8=%016llx r9=%016llx r10=%016llx r11=%016llx\n  r12=%016llx r13=%016llx r14=%016llx r15=%016llx\n",
            PORT_ADDR(ctx->R8), PORT_ADDR(ctx->R9), PORT_ADDR(ctx->R10), PORT_ADDR(ctx->R11),
            PORT_ADDR(ctx->R12), PORT_ADDR(ctx->R13), PORT_ADDR(ctx->R14), PORT_ADDR(ctx->R15));
#else
    crashPrintf( "  eax=%08lx ebx=%08lx ecx=%08lx edx=%08lx esi=%08lx edi=%08lx ebp=%08lx esp=%08lx\n",
            ctx->Eax, ctx->Ebx, ctx->Ecx, ctx->Edx, ctx->Esi, ctx->Edi, ctx->Ebp, ctx->Esp);
#endif

    arena = portGetMempArena(&arenasize);
    crashPrintf( "  memp arena: %p + 0x%08lx\n", arena, (unsigned long) arenasize);
    crashPrintf( "  D_8002A7D0=%lu rare0=%p rare1=%p rare2=%p gb0=%p gb1=%p backdrop=%p bond=%p\n",
            (unsigned long) D_8002A7D0,
            (void *) matrixBufferRareLogo0, (void *) matrixBufferRareLogo1,
            (void *) matrixBufferRareLogo2, (void *) matrixBufferGunbarrel0,
            (void *) matrixBufferGunbarrel1, (void *) matrixBufferIntroBackdrop,
            (void *) matrixBufferIntroBond);

    crashPrintf( "ge: StackWalk64 backtrace:\n");
    SymInitialize(proc, NULL, TRUE);
    memset(&sf, 0, sizeof(sf));
    sf.AddrPC.Offset = PORT_CTX_IP(ctx);    sf.AddrPC.Mode = AddrModeFlat;
    sf.AddrFrame.Offset = PORT_CTX_FP(ctx); sf.AddrFrame.Mode = AddrModeFlat;
    sf.AddrStack.Offset = PORT_CTX_SP(ctx); sf.AddrStack.Mode = AddrModeFlat;

    for (i = 0; i < 24; i++) {
        if (!StackWalk64(PORT_IMAGE_MACHINE, proc, thr, &sf, ctx,
                         NULL, SymFunctionTableAccess64, SymGetModuleBase64, NULL))
            break;
        if (sf.AddrPC.Offset == 0) break;
        crashPrintf( "  #%d 0x%08llx\n", i, (unsigned long long) sf.AddrPC.Offset);
    }

#ifdef _WIN64
    {
        portAddr off;
        const char *mod = portModuleFor(faultEip, &off);
        crashPrintf( "ge: .pdata unwind backtrace (rip 0x%08llx first):\n  0x%08llx (%s+0x%llx)%s\n",
                PORT_ADDR(faultEip), PORT_ADDR(faultEip), mod, PORT_ADDR(off), crashSym(faultEip));
        portUnwindBacktrace(&ctxStart, 32, "  ");
    }
#else
    /* Walk the frame-pointer chain by hand ([fp] = caller fp, [fp+ptr] =
     * return address), since StackWalk64 has no PDB symbols to guide it.
     * Needs -fno-omit-frame-pointer, set in CMakeLists. */
    {
        portAddr off;
        const char *mod = portModuleFor(faultEip, &off);
        crashPrintf( "ge: EBP-chain backtrace (eip 0x%08llx first):\n  0x%08llx (%s+0x%llx)%s\n",
                PORT_ADDR(faultEip), PORT_ADDR(faultEip), mod, PORT_ADDR(off), crashSym(faultEip));
    }
    for (i = 0; i < 32; i++) {
        portAddr *fp = (portAddr *) ebp;
        portAddr off;
        const char *mod;
        if (!portPtrReadable(fp, 2 * sizeof(portAddr))) break;
        if (fp[1] == 0) break;
        mod = portModuleFor(fp[1], &off);
        crashPrintf( "  0x%08llx (%s+0x%llx)%s\n", PORT_ADDR(fp[1]), mod, PORT_ADDR(off), crashSym(fp[1]));
        if (fp[0] <= ebp) break; /* stack grows down; next frame must be higher */
        ebp = fp[0];
    }
#endif
    portCrashReportFinish();
    fflush(NULL);
    return EXCEPTION_EXECUTE_HANDLER;
}

static void portCrashHandler(int sig) { (void) sig; _exit(139); }

/* GE_WATCH=1: hardware watchpoints (DR0-DR3) on the title-sequence matrix
 * pointers that arrive corrupted at the rare-logo crash. Logs every writer's
 * EIP (addr2line it); the stomper shows up as a write that is not
 * alloc_intro_matrices. Debug registers must be set while the target thread
 * is suspended, hence the helper thread. */
static void *s_WatchAddr[4];

static LONG WINAPI portWatchHandler(EXCEPTION_POINTERS *ep)
{
    if (ep->ExceptionRecord->ExceptionCode == EXCEPTION_SINGLE_STEP) {
        extern unsigned int g_PortFramesPumped;
        extern int current_menu;
        CONTEXT *c = ep->ContextRecord;
        unsigned long hits = c->Dr6 & 0xF;
        int i;
        for (i = 0; i < 4; i++) {
            if (hits & (1ul << i)) {
                portConLogf("ge: WATCH dr%d %p=0x%08lx written, eip after=0x%08llx (menu=%d frame=%u)\n",
                        i, s_WatchAddr[i], (unsigned long) *(unsigned long *) s_WatchAddr[i],
                        PORT_ADDR(PORT_CTX_IP(c)), current_menu, g_PortFramesPumped);
            }
        }
        fflush(stderr);
        c->Dr6 = 0;
        return EXCEPTION_CONTINUE_EXECUTION;
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

struct PortWatchArgs { HANDLE mainThread; };

static DWORD WINAPI portWatchArmThread(LPVOID param)
{
    struct PortWatchArgs *args = (struct PortWatchArgs *) param;
    CONTEXT ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.ContextFlags = CONTEXT_DEBUG_REGISTERS;
    SuspendThread(args->mainThread);
    if (GetThreadContext(args->mainThread, &ctx)) {
        int i;
        /* DWORD on i386, DWORD64 on x64: uintptr_t fits either */
        ctx.Dr0 = (uintptr_t) s_WatchAddr[0];
        ctx.Dr1 = (uintptr_t) s_WatchAddr[1];
        ctx.Dr2 = (uintptr_t) s_WatchAddr[2];
        ctx.Dr3 = (uintptr_t) s_WatchAddr[3];
        ctx.Dr7 = 0;
        for (i = 0; i < 4; i++) {
            ctx.Dr7 |= 1ul << (2 * i);            /* local enable */
            ctx.Dr7 |= 1ul << (16 + 4 * i);       /* R/W = 01: break on write */
            ctx.Dr7 |= 3ul << (18 + 4 * i);       /* LEN = 11: 4 bytes */
        }
        if (!SetThreadContext(args->mainThread, &ctx)) {
            portConLogf("ge: WATCH arm failed (SetThreadContext err %lu)\n", GetLastError());
        } else {
            portConLogf("ge: WATCH armed on %p %p %p %p\n",
                    s_WatchAddr[0], s_WatchAddr[1], s_WatchAddr[2], s_WatchAddr[3]);
        }
    }
    ResumeThread(args->mainThread);
    CloseHandle(args->mainThread);
    free(args);
    return 0;
}

/**
 * First-chance AV reporter (always on): the Dam-load crash exits 0xC0000005
 * with EMPTY stderr - something (SDL installs its own unhandled filter)
 * swallows the exception before portSehHandler sees it. A vectored handler
 * runs FIRST-CHANCE on the faulting thread, before any filter chain.
 * Print-and-continue-search only; portSehHandler still does the full dump
 * when it does get called.
 */
static LONG WINAPI portFirstChanceAV(EXCEPTION_POINTERS *ep)
{
    static LONG printed = 0;

    if (ep->ExceptionRecord->ExceptionCode == EXCEPTION_ACCESS_VIOLATION &&
        InterlockedIncrement(&printed) <= 3) {
        extern unsigned int g_PortFramesPumped;
        crashPrintf( "ge: AV(first-chance) %s 0x%08llx eip=0x%08llx frame=%u%s\n",
                ep->ExceptionRecord->ExceptionInformation[0] ? "WRITE" : "READ",
                PORT_ADDR(ep->ExceptionRecord->ExceptionInformation[1]),
                PORT_ADDR(PORT_CTX_IP(ep->ContextRecord)), g_PortFramesPumped, crashSym(PORT_CTX_IP(ep->ContextRecord)));
        if (printed == 1) {
            portCrashExplainCode(ep);
        }
#ifdef _WIN64
        portUnwindBacktrace(ep->ContextRecord, 12, "   ");
#else
        {
            portAddr ebp = PORT_CTX_FP(ep->ContextRecord);
            int d;
            for (d = 0; d < 12 && portPtrReadable((void *) ebp, 2 * sizeof(portAddr)); d++) {
                crashPrintf( "   #%d 0x%08llx%s\n", d, PORT_ADDR(((portAddr *) ebp)[1]), crashSym(((portAddr *) ebp)[1]));
                ebp = ((portAddr *) ebp)[0];
            }
        }
#endif
        if (printed == 1) {
            portCrashReportFinish();
        }
        fflush(stderr);
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

/* One look at a thread, taken while it is suspended and printed after it runs
 * again. Nothing between SuspendThread and ResumeThread may take a lock the
 * thread could hold: it is stopped at a random instruction, often inside
 * malloc or a stdio call (a stage load prints and allocates all the time), and
 * a printf from here would then wait for a lock whose owner never runs again -
 * the watchdog froze the game for good that way (crash report 90766540: two
 * samples, then silence). So the shot only reads the context and unwinds
 * (VirtualQuery + the .pdata lookup); module names, symbols and every print
 * come after the resume. */
#define PORT_SHOT_FRAMES 24
struct PortStackShot {
    int ok;
    int n;
    portAddr ip;
    portAddr fp;
    portAddr pc[PORT_SHOT_FRAMES];
};

static void portStackShoot(HANDLE thread, struct PortStackShot *s)
{
    CONTEXT ctx;

    memset(s, 0, sizeof(*s));
    memset(&ctx, 0, sizeof(ctx));
    ctx.ContextFlags = CONTEXT_CONTROL | CONTEXT_INTEGER;
    if (SuspendThread(thread) == (DWORD) -1) {
        return;
    }
    if (GetThreadContext(thread, &ctx)) {
        s->ok = 1;
        s->ip = PORT_CTX_IP(&ctx);
        s->fp = PORT_CTX_FP(&ctx);
#ifdef _WIN64
        {
            CONTEXT c = ctx;
            while (s->n < PORT_SHOT_FRAMES && portUnwindStep(&c)) {
                s->pc[s->n++] = (portAddr) c.Rip;
            }
        }
#else
        {
            portAddr ebp = s->fp;
            while (s->n < PORT_SHOT_FRAMES && portPtrReadable((void *) ebp, 2 * sizeof(portAddr))) {
                s->pc[s->n++] = ((portAddr *) ebp)[1];
                ebp = ((portAddr *) ebp)[0];
            }
        }
#endif
    }
    ResumeThread(thread);
}

/* the thread runs again: names, symbols and the report file are safe now */
static void portStackPrint(const struct PortStackShot *s, const char *who, int sample, unsigned int frame)
{
    portAddr off;
    const char *mod;
    int d;

    if (!s->ok) {
        return;
    }
    mod = portModuleFor(s->ip, &off);
    crashPrintf("ge: STALL %s %d: eip=0x%08llx (%s+0x%llx) ebp=0x%08llx (frame=%u)\n",
            who, sample, PORT_ADDR(s->ip), mod, PORT_ADDR(off), PORT_ADDR(s->fp), frame);
    for (d = 0; d < s->n && d < 12; d++) {
        mod = portModuleFor(s->pc[d], &off);
        crashPrintf("   #%d 0x%08llx (%s+0x%llx)%s\n", d, PORT_ADDR(s->pc[d]), mod, PORT_ADDR(off), crashSym(s->pc[d]));
    }
}

/* OS modal loop, not a wedge: Windows runs window drag/resize, caption-button
 * tracking, menus and message boxes as a loop of its own inside DefWindowProc,
 * so the main thread sits in a window-manager call (win32u) until the user
 * lets go. Seen from that call outward the callers are USER32 and UxTheme (the
 * themed caption) - or a run of USER32 alone for a dialog - before anything of
 * SDL's or ours. The game's own message pump is win32u under one or two USER32
 * frames and then SDL, which this does not match. The thread can also be
 * deeper than the wait, inside a window procedure the loop called (report
 * bdad6160: the GL driver's, waiting), so the win32u frame is looked for down
 * the stack and not only at the top. */
static int portShotIsModalLoop(const struct PortStackShot *s)
{
    portAddr off;
    int i;
    int user = 0;
    int in = 0;   /* 1 = past the win32u frame, counting its callers */

    if (!s->ok) {
        return 0;
    }
    for (i = -1; i < s->n; i++) {
        const char *m = portModuleFor(i < 0 ? s->ip : s->pc[i], &off);

        if (!in) {
            if (_stricmp(m, "win32u.dll") == 0) {
                in = 1;
            } else if (i >= 12) {
                return 0;
            }
            continue;
        }
        if (_stricmp(m, "uxtheme.dll") == 0) {
            return 1;
        }
        if (_stricmp(m, "USER32.dll") == 0) {
            if (++user >= 3) {
                return 1;
            }
            continue;
        }
        if (_stricmp(m, "win32u.dll") == 0 || _stricmp(m, "ntdll.dll") == 0) {
            continue;   /* a nested window-manager call or its callback gate */
        }
        return 0;
    }
    return 0;
}

/* The render thread (video_thread.c tells us when one starts): the task-frozen
 * dump shows it too, as that wedge is usually the main thread waiting for a
 * frame the render thread never finishes. The handle of a thread that has
 * ended stays valid and simply fails to suspend. */
static HANDLE s_RenderThreadForDump;

void portCrashNoteRenderThread(void)
{
    HANDLE h = NULL;
    HANDLE old;

    if (!DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(),
                         &h, 0, FALSE, DUPLICATE_SAME_ACCESS)) {
        h = NULL;
    }
    old = (HANDLE) InterlockedExchangePointer((PVOID volatile *) &s_RenderThreadForDump, h);
    if (old != NULL) {
        CloseHandle(old);
    }
}

/* Leave without the DLL detach calls. ExitProcess runs every DLL's detach on
 * the calling thread, and a capture hook (OBS game capture, Medal) then calls
 * back into an OpenGL that is already half gone - 11 of the 21 crash reports
 * of the 2026-12 beta were that read of address 1, at every quit with a
 * recorder attached. Everything the game wants saved has run by now. */
static void portLeaveNow(int code)
{
    fflush(NULL);
    TerminateProcess(GetCurrentProcess(), (UINT) code);
    _exit(code);
}

/* The last atexit handler of a normal quit (relaunch.c, armed before any
 * other, so every saver has run). Other exits - a tool's exit(0), a fatal
 * exit(1) - leave the usual way with their own code. */
void portExitFinish(int code)
{
    if (g_PortExiting) {
        portLeaveNow(code);
    }
}

static void exitLast(void)
{
    portExitFinish(0);
}

/* Called before any other atexit, so it runs after all of them. */
void portExitArm(void)
{
    static int armed;

    if (!armed) {
        armed = 1;
        atexit(exitLast);
    }
}

/**
 * Stall watchdog (always on, Windows): the port is single-threaded, so any
 * game-code spin freezes the window with no crash handler ever firing.
 * If the frame counter stops for ~4s, sample the main thread's EIP three
 * times (SuspendThread + GetThreadContext), walk the stack (EBP chain on
 * i386, .pdata unwind on x64), and exit -
 * every hard lock becomes a symbolizable backtrace instead of a mystery.
 */
static DWORD WINAPI portStallWatchdog(LPVOID param)
{
    HANDLE mainThread = (HANDLE) param;
    extern unsigned int g_PortFramesPumped;
    extern unsigned int g_PortGfxTasksSubmitted;
    unsigned int last = 0;
    unsigned int lastTasks = 0;
    unsigned int lastLoad = 0;
    int frozen = 0;
    int tasksFrozen = 0;
    int modalEpisode = 0;
    int loading = 0;    /* checks in a row with no frame but the loader at work */
    int exitChecks = 0; /* checks since the quit began */

    for (;;) {
        unsigned int now;
        unsigned int nowTasks;
        unsigned int nowLoad;
        Sleep(2000);
        now = g_PortFramesPumped;
        nowTasks = g_PortGfxTasksSubmitted;
        nowLoad = g_PortLoadProgress;
        /* A quit is running its atexit savers: no frames from here on, by
         * design. A shutdown that never comes back (report 986cb878: SDL
         * closing a WASAPI device, waiting for good) is not a crash to report
         * either - the player asked to leave, so leave. */
        if (g_PortExiting) {
            if (++exitChecks >= 5) {
                portConLogf("ge: exit: the shutdown has not finished after %d s (an audio device or a driver is not answering) - ending the process\n",
                            exitChecks * 2);
                portLeaveNow(0);
            }
            continue;
        }
        {   /* a SOFT RESET is reloading the cart (softreset.c): no frames, by
             * design, for as long as it takes - not a wedge */
            extern volatile int g_PortSoftResetBusy;
            if (g_PortSoftResetBusy) {
                last = now;
                lastTasks = nowTasks;
                lastLoad = nowLoad;
                frozen = 0;
                tasksFrozen = 0;
                loading = 0;
                continue;
            }
        }
        if (nowTasks != lastTasks) {
            lastTasks = nowTasks;
            tasksFrozen = 0;
        } else {
            tasksFrozen++;
        }
        if (now != last) {
            last = now;
            lastLoad = nowLoad;
            frozen = 0;
            modalEpisode = 0;
            loading = 0;
            /* frames alive but NO gfx task for ~16s: the game is stuck in
             * a blocking wait (the pump keeps frames ticking through
             * osRecvMesg) - dump where it sits. Menus always submit
             * tasks, so a long task freeze is a real wedge. */
            if (tasksFrozen < 8) {
                continue;
            }
            portConLogf("ge: STALL (tasks frozen, frames alive) frame=%u tasks=%u\n", now, nowTasks);
        } else {
            frozen++;
            /* A stage load pumps no frame, and a slow one (a busy disk, a
             * slow machine, 8 players' models) is not a wedge: while the
             * loader keeps reading files and taking memory, wait - up to a
             * minute, so a loop that happens to load still gets its dump. */
            if (nowLoad != lastLoad && loading < 30) {
                lastLoad = nowLoad;
                tasksFrozen = 0;
                if (++loading == 2) {
                    portConLogf("ge: STALL: no frame for %d s, but the loader is still working (a slow load, not a wedge) - waiting\n",
                                frozen * 2);
                }
                continue;
            }
        }
        /* Boot grace: Steam's gameoverlayrenderer.dll hooks GL context
         * creation and blocks the main thread on IPC with Steam for many
         * seconds before the FIRST frame is ever pumped (his Steam-launch
         * "crash" was this watchdog exiting at frame=0, ntdll wait under
         * 0x64xxxxxx overlay frames). Slow boot, not a wedge: allow 60s
         * until the first frame. */
        if (now == 0 && frozen < 30) {
            continue;
        }
        if (tasksFrozen < 8 && frozen < 2) {
            continue;
        }

        /* OS modal loop, not a wedge (portShotIsModalLoop): keep waiting and
         * say so once per episode instead of killing a healthy game. */
        {
            struct PortStackShot shot;

            portStackShoot(mainThread, &shot);
            if (portShotIsModalLoop(&shot)) {
                if (modalEpisode == 0) {
                    portConLogf("ge: STALL: main thread inside a Windows modal loop "
                                    "(window drag/resize/caption/menu) at frame=%u - OS pause, not a wedge; waiting\n", now);
                    fflush(stderr);
                }
                modalEpisode++;
                frozen = 0;
                tasksFrozen = 0;
                continue;
            }
            if (modalEpisode) {
                portConLogf("ge: STALL: modal loop ended (%d checks) but frames still frozen - dumping\n", modalEpisode);
            }
            modalEpisode = 0;
        }

        {
            int s;
            for (s = 0; s < 3; s++) {
                struct PortStackShot shot;

                portStackShoot(mainThread, &shot);
                portStackPrint(&shot, "sample", s, now);
                fflush(NULL);
                Sleep(300);
            }
            if (frozen == 0 && s_RenderThreadForDump != NULL) {   /* the task-frozen dump */
                struct PortStackShot shot;

                portStackShoot(s_RenderThreadForDump, &shot);
                portStackPrint(&shot, "render thread", 0, now);
                fflush(NULL);
            }
        }
        /* If frames are moving again by the end of the dump, the OS held the
         * main thread (e.g. a QuickEdit selection blocking console writes), not
         * a wedge, so keep watching. This applies only on the frame-frozen path
         * (frozen > 0); the tasks-frozen wedge above must still exit. */
        if (frozen > 0 && g_PortFramesPumped != now) {
            crashPrintf("ge: STALL: frames resumed during the dump (frame=%u) - OS pause, not a wedge; continuing\n",
                        g_PortFramesPumped);
            fflush(NULL);
            last = g_PortFramesPumped;
            frozen = 0;
            tasksFrozen = 0;
            continue;
        }
        if (g_PortExiting) {
            continue;   /* the quit began during the dump: the branch at the top ends it */
        }
        crashPrintf("ge: STALL: frame counter frozen - exiting after dump\n");
        portCrashExplainText("the game stopped responding (no frame for several seconds) and was closed; the samples above show where it was stuck.");
        portCrashReportFinish();
        portLeaveNow(3);
    }
}

static void portArmStallWatchdog(void)
{
    HANDLE mainThread;
    HANDLE th;

    if (getenv("GE_NOSTALLDUMP") != NULL) {
        return; /* escape hatch for debugger sessions */
    }
    if (!DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(),
                         &mainThread, 0, FALSE, DUPLICATE_SAME_ACCESS)) {
        return;
    }
    th = CreateThread(NULL, 0, portStallWatchdog, mainThread, 0, NULL);
    if (th != NULL) {
        CloseHandle(th);
    }
}

static void portArmWatchpoints(void)
{
    extern Mtx *matrixBufferRareLogo0, *matrixBufferRareLogo1, *matrixBufferRareLogo2;
    extern Mtx *matrixBufferGunbarrel0;
    struct PortWatchArgs *args;
    HANDLE th;

    {
        /* GE_WATCH_ADDR=hex[,hex...]: watch up to 4 arbitrary addresses
         * (deterministic across runs here - arena layout is stable).
         * Plain GE_WATCH=1 keeps the title-matrix-pointer defaults. */
        const char *spec = getenv("GE_WATCH_ADDR");
        if (spec != NULL) {
            int n = 0;
            while (n < 4 && *spec) {
                s_WatchAddr[n++] = (void *) (uintptr_t) strtoul(spec, NULL, 16);
                spec = strchr(spec, ',');
                if (spec == NULL) break;
                spec++;
            }
            while (n < 4) s_WatchAddr[n++] = s_WatchAddr[0];
        } else if (getenv("GE_WATCH") != NULL) {
            s_WatchAddr[0] = &matrixBufferRareLogo0;
            s_WatchAddr[1] = &matrixBufferRareLogo1;
            s_WatchAddr[2] = &matrixBufferRareLogo2;
            s_WatchAddr[3] = &matrixBufferGunbarrel0;
        } else {
            return;
        }
    }

    AddVectoredExceptionHandler(1, portWatchHandler);

    args = malloc(sizeof(*args));
    if (args == NULL) return;
    if (!DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(),
                         &args->mainThread, 0, FALSE, DUPLICATE_SAME_ACCESS)) {
        free(args);
        return;
    }
    th = CreateThread(NULL, 0, portWatchArmThread, args, 0, NULL);
    if (th != NULL) {
        WaitForSingleObject(th, INFINITE);
        CloseHandle(th);
    }
}
#else
#include <execinfo.h>
#include <ucontext.h>

/* Crash handler: the fault, a plain-language cause, a symbolised backtrace
 * (ProjectMidas.syms; addr2line -e ProjectMidas for file:line) and the full
 * report (crash_report.c). */
static void portCrashSigaction(int sig, siginfo_t *si, void *uc)
{
    extern unsigned int g_PortFramesPumped;
    static void *frames[32];
    int n = backtrace(frames, 32);
    int i;

    (void) uc;
    crashPrintf("\nge: fatal signal %d (%s) at address %p, frame=%u\n", sig,
                sig == SIGSEGV ? "SIGSEGV" : sig == SIGBUS ? "SIGBUS" : sig == SIGFPE ? "SIGFPE" :
                sig == SIGILL ? "SIGILL" : sig == SIGABRT ? "SIGABRT" : "signal",
                si != NULL ? si->si_addr : NULL, g_PortFramesPumped);
    if (sig == SIGSEGV || sig == SIGBUS) {
        int access = 0;
#ifdef REG_ERR
        /* x86 page-fault error code: bit 1 set = the access was a write */
        if (uc != NULL && (((ucontext_t *) uc)->uc_mcontext.gregs[REG_ERR] & 2)) {
            access = 1;
        }
#endif
        portCrashExplainAccess(access, si != NULL ? (uintptr_t) si->si_addr : 0);
    } else if (sig == SIGFPE) {
        portCrashExplainText("an arithmetic fault (most often an integer division by zero).");
    } else if (sig == SIGILL) {
        portCrashExplainText("the CPU met an instruction it cannot run: a jump into data, or a CPU missing a required feature.");
    } else if (sig == SIGABRT) {
        portCrashExplainText("the program aborted itself (a failed check or corrupted heap).");
    }
    crashPrintf("ge: backtrace (%d frames):\n", n);
    for (i = 0; i < n; i++) {
        crashPrintf("  #%d %p%s\n", i, frames[i], crashSym((uintptr_t) frames[i]));
    }
    portCrashReportFinish();
    fflush(NULL);
    _exit(128 + sig);
}

static void portCrashHandler(int sig)
{
    portCrashSigaction(sig, NULL, NULL);
}
#endif

/* main() arms these first, because everything after it (arena reservation,
 * overlay check, SDL/GL, controller init) can hang in a hooked process. The
 * watchdog's 60 s boot grace covers all of it. */
void portCrashHandlersArm(void)
{
    signal(SIGSEGV, portCrashHandler);
#ifdef _WIN32
    SetUnhandledExceptionFilter(portSehHandler);
    portArmWatchpoints(); /* GE_WATCH=1: see comment above */
    portArmStallWatchdog(); /* always on: hangs become backtraces */
    AddVectoredExceptionHandler(1, portFirstChanceAV); /* crashes report even if a filter swallows them */
#else
    {
        struct sigaction sa = { 0 };
        sa.sa_sigaction = portCrashSigaction;
        sa.sa_flags = SA_SIGINFO | SA_RESETHAND;
        sigaction(SIGSEGV, &sa, NULL);
        sigaction(SIGBUS, &sa, NULL);
        sigaction(SIGABRT, &sa, NULL);
    }
#endif
    signal(SIGFPE, portCrashHandler);
    signal(SIGILL, portCrashHandler);
}
