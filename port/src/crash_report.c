/**
 * crash_report.c - one readable report per crash, never overwritten.
 *
 * main.c's handlers (SEH, first-chance AV, stall watchdog, POSIX signals)
 * write their dumps through portCrashReportFile(), which opens a new
 * Data/Logs/crash-<date>_<time>.log the first time it is called and starts it
 * with what happened and where the game was. portCrashReportFinish() appends
 * the system, the player's midas.ini and the last log lines.
 * Data/Logs/crash-latest.txt names the newest report; the oldest are pruned
 * past PORT_CRASH_KEEP. See docs/port/crash-reports.md.
 *
 * Everything here runs inside a dying process: no heap, static buffers only,
 * and nothing that can wait on another thread.
 */
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <dirent.h>
#endif
#include "port_buildinfo.h"
#include "logsanitize.h"

/* The game's include/string.h shadows the C library's for C files and
 * declares only memcpy, strchr and strlen (unsigned), so this file uses its
 * own helpers rather than undeclared calls that would return int on 64-bit. */
static size_t crLen(const char *s)
{
    size_t n = 0;
    while (s[n] != '\0') {
        n++;
    }
    return n;
}

static int crPrefix(const char *s, const char *prefix)
{
    while (*prefix != '\0') {
        if (*s++ != *prefix++) {
            return 0;
        }
    }
    return 1;
}

static int crCmp(const char *a, const char *b)
{
    while (*a != '\0' && *a == *b) {
        a++;
        b++;
    }
    return (int) (unsigned char) *a - (int) (unsigned char) *b;
}

#define PORT_CRASH_KEEP 30

extern const char *portLogPath(const char *name);
extern FILE *portRootFopen(const char *name, const char *mode);
extern const char *portRootPath(const char *name);

extern int current_menu;
extern int g_StageNum;     /* boss.c: the running stage */
extern unsigned int g_PortFramesPumped;
extern int g_GlobalTimer;
extern int getPlayerCount(void);
extern int lvlGetSelectedDifficulty(void);

/* Branch hooks: a merged branch defines these to add its own state. */
__attribute__((weak)) void portCrashExtraContext(FILE *f) { (void) f; }

/* ---- boot facts and recent lines, captured from the two log printers ---- */

#define CAP_LINES 48
#define CAP_WIDTH 220
static char sCapBoot[CAP_LINES][CAP_WIDTH];
static int sCapBootN;
#define RING_LINES 64
static char sRing[RING_LINES][CAP_WIDTH];
static int sRingNext;
static int sRingCount;

static const char *const kBootPrefixes[] = {
    "ge: sys:", "GL: ", "SDL: ", "ge: romdata: ROM =", "ge: romdata: header", "ge: video: renderer",
    "ge: video: video driver", "ge: video: config", "ge: video: render thread", "ge: audio: opened",
    "ge: sim tick rate", "ge: input: controller '", "ge: steam overlay", "ge: memp arena", "ge: root:",
};

/* Reports get posted publicly, so the player's home folder (and with it the
 * account name) is written as %USERPROFILE% or ~. */
static const char *crHome(void)
{
    static char home[512];
    static int done;

    if (!done) {
        const char *e = getenv("USERPROFILE");
        done = 1;
        if (e == NULL) {
            e = getenv("HOME");
        }
        if (e != NULL && crLen(e) > 3 && crLen(e) < sizeof(home)) {
            memcpy(home, e, crLen(e) + 1);
        }
    }
    return home[0] != '\0' ? home : NULL;
}

/* Every line of the report from outside this file (the system lines, the
 * ini, the log tail, the ROM and mod paths) goes out through
 * logsanitize.c - the same rules as the match log upload's: the home
 * folder, IP addresses, the values of password / secret / token / *key
 * settings, the host names of addresses. A static buffer: the report is
 * written on one thread, in a dying process (no heap). */
static void crPuts(FILE *f, const char *s)
{
    static char out[8192];
#ifdef _WIN32
    const char *tag = "%USERPROFILE%";
#else
    const char *tag = "~";
#endif

    portLogSanitize(s, out, (int) sizeof(out), crHome(), tag);
    fputs(out, f);
}

static void capCopy(char *dst, const char *src)
{
    size_t n = 0;
    while (src[n] != '\0' && src[n] != '\r' && src[n] != '\n') {
        n++;
    }
    if (n >= CAP_WIDTH) {
        n = CAP_WIDTH - 1;
    }
    memcpy(dst, src, n);
    dst[n] = '\0';
}

/* port_console.c portConLogf and sysstubs.c sysLogPrintf call this per line */
void portCrashCaptureLine(const char *line)
{
    size_t i;

    if (line == NULL || line[0] == '\0' || line[0] == '\n') {
        return;
    }
    capCopy(sRing[sRingNext], line);
    sRingNext = (sRingNext + 1) % RING_LINES;
    if (sRingCount < RING_LINES) {
        sRingCount++;
    }
    if (sCapBootN >= CAP_LINES) {
        return;
    }
    for (i = 0; i < sizeof(kBootPrefixes) / sizeof(kBootPrefixes[0]); i++) {
        if (crPrefix(line, kBootPrefixes[i])) {
            capCopy(sCapBoot[sCapBootN++], line);
            return;
        }
    }
}

/* set by main.c when stdout/stderr go to Data/Logs/ge_direct.log */
static char sDirectLog[1200];
void portCrashSetDirectLog(const char *path)
{
    if (path != NULL) {
        snprintf(sDirectLog, sizeof(sDirectLog), "%s", path);
    }
}

/* ---- symbols: ProjectMidas.syms (nm -n of the exe, written at build time) ---- */

#define SYM_MAX 60000
#define SYM_POOL (2u << 20)
static uint64_t sSymAddr[SYM_MAX];
static uint32_t sSymName[SYM_MAX];
static char sSymPool[SYM_POOL];
static int sSymN = -1;

static void symLoad(void)
{
    static char line[512];
    FILE *f;
    uint32_t used = 0;

    sSymN = 0;
    f = portRootFopen("ProjectMidas.syms", "r");
    if (f == NULL) {
        return;
    }
    while (sSymN < SYM_MAX && fgets(line, sizeof(line), f) != NULL) {
        unsigned long long a;
        char type;
        char name[400];
        size_t len;

        if (sscanf(line, "%llx %c %399s", &a, &type, name) != 3) {
            continue;
        }
        if (type != 'T' && type != 't' && type != 'W' && type != 'w') {
            continue;
        }
        len = crLen(name) + 1;
        if (used + len > SYM_POOL) {
            break;
        }
        memcpy(sSymPool + used, name, len);
        sSymAddr[sSymN] = a;
        sSymName[sSymN] = used;
        used += (uint32_t) len;
        sSymN++;
    }
    fclose(f);
}

/* "name+0xoff" for an address in the game's own image, or NULL */
const char *portCrashSymbolize(uintptr_t addr)
{
    static char out[480];
    int lo = 0, hi;

    if (sSymN < 0) {
        symLoad();
    }
    hi = sSymN - 1;
    if (hi < 0 || addr < sSymAddr[0]) {
        return NULL;
    }
    while (lo < hi) {
        int mid = (lo + hi + 1) / 2;
        if (sSymAddr[mid] <= addr) {
            lo = mid;
        } else {
            hi = mid - 1;
        }
    }
    /* past the last function by more than a large function is not ours */
    if (addr - sSymAddr[lo] > 0x100000) {
        return NULL;
    }
    snprintf(out, sizeof(out), "%s+0x%llx", sSymPool + sSymName[lo],
             (unsigned long long) (addr - sSymAddr[lo]));
    return out;
}

/* ---- the report file ---- */

static FILE *sReport;
static char sReportName[96];
static int sFinished;

static const char *levelName(int id)
{
    static const char *const names[] = {
        [9] = "Bunker", [20] = "Silo", [22] = "Statue", [23] = "Control",
        [24] = "Archives", [25] = "Train", [26] = "Frigate", [27] = "Bunker 2", [28] = "Aztec",
        [29] = "Streets", [30] = "Depot", [31] = "Complex", [32] = "Egyptian", [33] = "Dam",
        [34] = "Facility", [35] = "Runway", [36] = "Surface", [37] = "Jungle", [38] = "Temple",
        [39] = "Caverns", [40] = "Citadel", [41] = "Cradle", [42] = "Sho", [43] = "Surface 2",
        [44] = "Eld", [45] = "Basement", [46] = "Stack", [47] = "Lue", [48] = "Library", [49] = "Rit",
        [50] = "Caves", [51] = "Ear", [52] = "Lee", [53] = "Lip", [54] = "Cuba", [55] = "Wax", [56] = "Pam",
    };
    if (id == 90) {
        return "title / front end";
    }
    if (id >= 400 && id < 400 + (int) (sizeof(names) / sizeof(names[0])) && names[id - 400] != NULL) {
        return names[id - 400]; /* the 4-player variants (LEVELID_*_MP) */
    }
    if (id >= 0 && id < (int) (sizeof(names) / sizeof(names[0])) && names[id] != NULL) {
        return names[id];
    }
    return NULL;
}

static const char *difficultyName(int d)
{
    switch (d) {
        case 0: return "Agent";
        case 1: return "Secret Agent";
        case 2: return "00 Agent";
        case 3: return "007";
        default: return "?";
    }
}

/* the same names for Discord Rich Presence (discord_state.c: the map's
 * asset key and name, the difficulty) */
const char *portCrashLevelName(int id)
{
    return levelName(id);
}

const char *portCrashDifficultyName(int d)
{
    return difficultyName(d);
}

static void reportContext(FILE *f)
{
    const char *lvl = levelName(g_StageNum);
    int players = getPlayerCount();
    int i;

    fprintf(f, "== Where the game was ==\n");
    if (g_StageNum < 0 || g_StageNum == 90) {
        fprintf(f, "  In the front end / menus (menu %d).\n", current_menu);
    } else {
        fprintf(f, "  Level:      %s (stage id %d)\n", lvl != NULL ? lvl : "unknown", g_StageNum);
        if (players >= 2) {
            fprintf(f, "  Mode:       Multiplayer, %d players\n", players);
        } else {
            fprintf(f, "  Mode:       Solo mission, difficulty %s\n", difficultyName(lvlGetSelectedDifficulty()));
        }
        fprintf(f, "  Menu:       %d\n", current_menu);
    }
    fprintf(f, "  Frame:      %u (game timer %d, about %d s into this stage)\n", g_PortFramesPumped, g_GlobalTimer,
            g_GlobalTimer / 60);
    for (i = 0; i < sCapBootN; i++) {
        if (crPrefix(sCapBoot[i], "ge: romdata: ROM =") || crPrefix(sCapBoot[i], "ge: romdata: header")) {
            fputs("  ROM:        ", f);
            crPuts(f, sCapBoot[i] + 13);
            fputs("\n", f);
        }
    }
    portCrashExtraContext(f);
    fprintf(f, "\n");
}

static void reportName(char *out, size_t n)
{
#ifdef _WIN32
    SYSTEMTIME t;
    GetLocalTime(&t);
    snprintf(out, n, "crash-%04u-%02u-%02u_%02u-%02u-%02u", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
#else
    time_t now = time(NULL);
    struct tm tm;
    localtime_r(&now, &tm);
    snprintf(out, n, "crash-%04d-%02d-%02d_%02d-%02d-%02d", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour,
             tm.tm_min, tm.tm_sec);
#endif
}

/* Delete the oldest crash-*.log beyond PORT_CRASH_KEEP. The names sort by
 * time, so the smallest names are the oldest. */
static void reportPrune(void)
{
    static char names[256][64];
    static char path[1200];
    int n = 0, i, j;
    const char *dir = portLogPath("");

    snprintf(path, sizeof(path), "%s", dir);
#ifdef _WIN32
    {
        WIN32_FIND_DATAA fd;
        HANDLE h;
        char pat[1300];
        snprintf(pat, sizeof(pat), "%scrash-*.log", path);
        h = FindFirstFileA(pat, &fd);
        if (h == INVALID_HANDLE_VALUE) {
            return;
        }
        do {
            if (n < 256 && crLen(fd.cFileName) < 64) {
                snprintf(names[n++], 64, "%s", fd.cFileName);
            }
        } while (FindNextFileA(h, &fd));
        FindClose(h);
    }
#else
    {
        DIR *d = opendir(path);
        struct dirent *e;
        if (d == NULL) {
            return;
        }
        while ((e = readdir(d)) != NULL) {
            size_t len = crLen(e->d_name);
            if (n < 256 && len < 64 && crPrefix(e->d_name, "crash-") && len > 4 &&
                crCmp(e->d_name + len - 4, ".log") == 0) {
                snprintf(names[n++], 64, "%s", e->d_name);
            }
        }
        closedir(d);
    }
#endif
    if (n <= PORT_CRASH_KEEP) {
        return;
    }
    for (i = 1; i < n; i++) { /* insertion sort, oldest first */
        char tmp[64];
        memcpy(tmp, names[i], 64);
        for (j = i - 1; j >= 0 && crCmp(names[j], tmp) > 0; j--) {
            memcpy(names[j + 1], names[j], 64);
        }
        memcpy(names[j + 1], tmp, 64);
    }
    for (i = 0; i < n - PORT_CRASH_KEEP; i++) {
        char full[1300];
        snprintf(full, sizeof(full), "%s%s", path, names[i]);
        remove(full);
    }
}

FILE *portCrashReportFile(void)
{
    char base[64];
    int k;

    if (sReport != NULL) {
        return sReport;
    }
    reportName(base, sizeof(base));
    for (k = 1; k < 100 && sReport == NULL; k++) {
        FILE *probe;
        if (k == 1) {
            snprintf(sReportName, sizeof(sReportName), "%s.log", base);
        } else {
            snprintf(sReportName, sizeof(sReportName), "%s_%d.log", base, k);
        }
        probe = fopen(portLogPath(sReportName), "r");
        if (probe != NULL) {
            fclose(probe);
            continue;
        }
        sReport = fopen(portLogPath(sReportName), "w");
    }
    if (sReport == NULL) {
        return NULL;
    }
    setvbuf(sReport, NULL, _IONBF, 0);
    fprintf(sReport, "Project Midas crash report\n");
    fprintf(sReport, "Build %s, commit %s, branch %s, %d-bit\n\n", PORT_BUILD_STRING, PORT_BUILD_COMMIT,
            PORT_BUILD_BRANCH[0] != '\0' ? PORT_BUILD_BRANCH : "-", (int) (sizeof(void *) * 8));
    reportContext(sReport);
    fprintf(sReport, "== What the crash handler saw ==\n");
    {
        FILE *latest = fopen(portLogPath("crash-latest.txt"), "w");
        if (latest != NULL) {
            fprintf(latest, "%s\n", sReportName);
            fclose(latest);
        }
    }
    fprintf(stderr, "ge: crash report: Data/Logs/%s\n", sReportName);
    return sReport;
}

/* ---- plain-language cause ---- */

void portCrashExplainAccess(int access, uintptr_t addr)
{
    FILE *f = portCrashReportFile();
    const char *verb = access == 1 ? "write to" : access == 8 ? "run code at" : "read from";
    const char *why;

    if (f == NULL) {
        return;
    }
    if (addr < 0x10000) {
        why = "a NULL pointer: the code used a pointer that was never set (or was cleared), and the address is the "
              "offset of the field it wanted";
    } else if (addr >= (uintptr_t) 0xFFFFFFFF00000000ull && sizeof(void *) == 8) {
        why = "a pointer made from -1 or another negative number (an uninitialized or 'not found' value used as an "
              "address)";
    } else if (sizeof(void *) == 8 && addr > (uintptr_t) 0x00007FFFFFFFFFFFull) {
        why = "not a valid address at all: a corrupt pointer, often two unrelated 4-byte values read as one 8-byte "
              "pointer";
    } else if (addr >= 0x20000000u && addr < 0x24000000u) {
        why = "inside the game's memory pool, past the end of what was in use";
    } else {
        why = "memory that is not mapped: a stale or corrupt pointer";
    }
    fprintf(f, "  What happened: the game tried to %s address 0x%llx, which is %s.\n", verb,
            (unsigned long long) addr, why);
}

void portCrashExplainText(const char *text)
{
    FILE *f = portCrashReportFile();
    if (f != NULL) {
        fprintf(f, "  What happened: %s\n", text);
    }
}

/* ---- the rest: system, midas.ini, recent lines ---- */

static void copyFileTail(FILE *out, const char *path, long tail)
{
    static char buf[4096];
    FILE *in = fopen(path, "rb");

    if (in == NULL) {
        fprintf(out, "  (could not open %s)\n", path);
        return;
    }
    if (tail > 0 && fseek(in, 0, SEEK_END) == 0) {
        long size = ftell(in);
        if (size > tail) {
            fseek(in, size - tail, SEEK_SET);
            fgets(buf, sizeof(buf), in); /* drop the partial first line */
        } else {
            fseek(in, 0, SEEK_SET);
        }
    }
    while (fgets(buf, sizeof(buf) - 8, in) != NULL) {
        size_t n = crLen(buf);
        if (n == sizeof(buf) - 9 && buf[n - 1] != '\n') {
            int c;   /* longer than the buffer: the rest is dropped, not split (a secret or an
                      * address across the cut would leave half of it unmasked) */
            while ((c = fgetc(in)) != EOF && c != '\n') {
            }
            memcpy(buf + n, " [cut]\n", 8);
        }
        crPuts(out, buf);
    }
    fclose(in);
}

void portCrashReportFinish(void)
{
    FILE *f = portCrashReportFile();
    int i;

    if (f == NULL || sFinished) {
        return;
    }
    sFinished = 1;
    fprintf(f, "\n== System ==\n");
    for (i = 0; i < sCapBootN; i++) {
        fputs("  ", f);
        crPuts(f, sCapBoot[i]);
        fputs("\n", f);
    }
    if (sCapBootN == 0) {
        fprintf(f, "  (the crash came before the system lines were logged)\n");
    }

    fprintf(f, "\n== midas.ini (as on disk at the crash) ==\n");
    {
        FILE *ini = portRootFopen("midas.ini", "r");
        static char line[1024];
        const char *section = "";
        if (ini == NULL) {
            fprintf(f, "  (no midas.ini: all settings at their defaults)\n");
        } else {
            while (fgets(line, sizeof(line), ini) != NULL) {
                {
                    size_t k = 0;
                    while (line[k] != '\0' && line[k] != '\r' && line[k] != '\n') {
                        k++;
                    }
                    line[k] = '\0';
                }
                if (line[0] == '\0') {
                    continue;
                }
                fputs(line[0] == '[' ? "  " : "    ", f);
                crPuts(f, line);
                fputs("\n", f);
                if (line[0] == '[') {
                    section = line;
                }
            }
            (void) section;
            fclose(ini);
        }
    }

    fprintf(f, "\n== Last log lines ==\n");
    if (sDirectLog[0] != '\0') {
        fflush(stdout);
        fflush(stderr);
        copyFileTail(f, sDirectLog, 12000);
    } else {
        int start = (sRingNext - sRingCount + RING_LINES) % RING_LINES;
        for (i = 0; i < sRingCount; i++) {
            crPuts(f, sRing[(start + i) % RING_LINES]);
            fputs("\n", f);
        }
    }

    fprintf(f, "\n== For developers ==\n");
    fprintf(f, "  Frames name functions from ProjectMidas.syms beside the exe. For file:line run\n");
    fprintf(f, "  addr2line -f -i -e ProjectMidas.exe <address> on the same build.\n");
    fflush(f);
    reportPrune();
}
