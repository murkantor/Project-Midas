/**
 * romdata.c - the runtime ROM loader.
 *
 * The exe does not ship Rare's data: each user supplies their own cart image
 * and the game data is read from it at runtime, one asset class at a time
 * (docs/port/rom-asset-loading.md is the overview, docs/port/romdata.md the
 * implementation notes and gotchas). Modelled on the Perfect Dark port's
 * romdata.c, and sits underneath ob.c rather than beside it.
 *
 * PHASE A (this file's first landing): find, validate and normalise the
 * ROM, inflate its data segment with the game's own 1172 inflater, parse
 * the 727-entry file directory (file_resource_table, the "21990 file"),
 * check the ROM-segment table generated from scripts/filelist.u.csv, and
 * enumerate ./Mods. READ-ONLY: nothing in the game consumes any of it yet
 * - the compiled-in assets still run the game. GE_ROMDATA=0 skips the ROM
 * entirely (the knob and the compiled-in path both go in the last phase).
 *
 * ROM resolution order (first that loads wins, always logged):
 *   1. argv[1] not starting with '-'   (drag-and-drop onto ge.exe)
 *   2. --rom-file <path> / --rom-file=<path>
 *   3. GE_ROM=<path>                    (env var, e.g. the launcher's env box)
 *   4. midas.ini [data] rom=<path>         (relative = next to the exe)
 *   5. <exe dir>/Data/*                 (alphabetical, first valid file)
 *   6. <exe dir>/baserom.u.z64, <exe dir>/../baserom.u.z64  (dev tree)
 *   7. a native file dialog (video.c portRomPickFile), saved as [data] rom=
 *
 * Formats: .z64 (80 37 12 40), .v64 byte-swapped (37 80 40 12) and .n64
 * word-swapped (40 12 37 80), detected from the first four bytes (never the
 * extension) and normalised to z64 order in memory.
 *
 * Acceptance (mod-loader): size must be at least a stock cart, the magic
 * must be one of the three, the header title/game-code must read
 * GOLDENEYE / NGE (a renamed header only warns when the file was named
 * explicitly), and the file table must parse. The whole-image CRC32 and
 * the CIC-6102 CRC are reported only - a modded ROM (R3: relocated/resized
 * files, expanded carts) is this branch's business; pc-port rejects it.
 *
 * WHERE THE BUFFER LIVES IS LOAD-BEARING: fast3d's seg_addr() treats any
 * word with top byte 1..15 that fails PORT_IS_HOST_ADDR() as a segment
 * reference, so a ROM mapped below 0x10000000 would break display lists that
 * point into it. portAllocHighDedicated (pcsched.c) maps it high.
 *
 * Knobs: [data] rom= / mods= (midas.ini), GE_ROM, GE_ROMDATA=0, GE_ROMDBG=1
 * (per-file + per-segment lines; scripts/port/romtable_lint.py diffs them
 * against scripts/filelist.u.csv).
 */
#include "romdata_internal.h"
#include "assets/oddtextures.h"

u8 *sRom;            /* normalised z64 bytes, high address */
u32 sRomSize;
u32 sRomCrc32;       /* crc32 of the image as loaded (patched, normalised): the cart's online identity */
static int sRomInHeap;      /* no high mapping was free: sRom is the heap copy */
static char sRomPath[1200];
static enum romsource sRomSource;
static u8 *sCdata;          /* the inflated data segment: it IS the directory */
static u32 sCdataSize;
static struct romfile sFiles[ROMDATA_MAX_FILES];
static s32 sFileCount;
static s32 sLoaded;
static int sDebug;          /* GE_ROMDBG */

/* midas.ini [data] */
static char sIniRom[1024];

/* the non-file-table ROM regions, from scripts/filelist.u.csv */
struct romseg {
    const char *name;
    u32 romofs;
    u32 size;
    const char *source;
};
#define ROMSEG(n, ofs, sz, src) { #n, ofs, sz, src },
/* not const: romdataAudioLocate re-homes the five audio banks to where
 * THIS cart's boot code says they are (an expanded mod relocates them) */
static struct romseg sSegs[] = { ROMSEG_LIST() };
#undef ROMSEG

static const char *romdataSourceName(enum romsource s)
{
    switch (s) {
    case ROMSRC_ARGV:    return "argv[1] (drag-and-drop)";
    case ROMSRC_ARGFLAG: return "--rom-file";
    case ROMSRC_ENV:     return "GE_ROM";
    case ROMSRC_INI:     return "midas.ini [data] rom=";
    case ROMSRC_DATADIR: return "./" ROMDATA_DATA_DIR " scan";
    case ROMSRC_LEGACY:  return "legacy repo baserom (dev)";
    case ROMSRC_DIALOG:  return "file dialog";
    default:             return "none";
    }
}

/* ==== paths ============================================================ */

static int romdataPathIsAbsolute(const char *p)
{
    if (p[0] == '/' || p[0] == '\\') {
        return 1;
    }
    if (((p[0] >= 'A' && p[0] <= 'Z') || (p[0] >= 'a' && p[0] <= 'z')) && p[1] == ':') {
        return 1;
    }
    return 0;
}

/* <exe dir>/rel unless rel is already absolute */
static void romdataResolve(char *out, size_t n, const char *rel)
{
    if (romdataPathIsAbsolute(rel)) {
        snprintf(out, n, "%s", rel);
    } else {
        snprintf(out, n, "%s", portRootPath(rel));
    }
}

/* a stat failure that is not "no such file" is named (rate-limited): the
 * EOVERFLOW above was invisible as "Data is empty" */
int romdataStat(const char *path, struct stat *st)
{
    if (stat(path, st) == 0) {
        return 1;
    }
    if (port_errno != ENOENT) {
        static int budget = 4;
        if (budget > 0) {
            budget--;
            portConLogf("ge: romdata: stat(%s): %s\n", path, strerror(port_errno));
        }
    }
    return 0;
}

static int romdataIsDir(const char *path)
{
    struct stat st;
    return romdataStat(path, &st) && S_ISDIR(st.st_mode);
}

int romdataIsFile(const char *path)
{
    struct stat st;
    return romdataStat(path, &st) && S_ISREG(st.st_mode);
}

/* create <exe dir>/name when missing (for Data, a fresh install then shows
 * the user where the ROM goes) */
void romdataEnsureDir(const char *name)
{
    const char *path = portRootPath(name);
    int rc;

    if (romdataIsDir(path)) {
        return;
    }
#ifdef _WIN32
    rc = _mkdir(path);
#else
    rc = mkdir(path, 0755);
#endif
    if (rc == 0) {
        portConLogf("ge: romdata: created %s\n", path);
    } else {
        portConLogf("ge: romdata: could not create %s (read-only install dir?)\n", path);
    }
}

static int romdataCmpStr(const void *a, const void *b)
{
    return strcmp(*(const char *const *) a, *(const char *const *) b);
}

/* sorted names of a directory's entries (regular files when wantdirs=0,
 * directories otherwise); returns the count, names in a caller buffer */
int romdataListDir(const char *dirpath, int wantdirs, char names[][256], int max)
{
    DIR *d = opendir(dirpath);
    struct dirent *de;
    static const char *ptrs[ROMDATA_LIST_MAX];   /* static: 256 KB is too much stack */
    static char tmp[ROMDATA_LIST_MAX][256];
    int n = 0;
    int i;

    if (d == NULL) {
        return 0;
    }
    if (max > ROMDATA_LIST_MAX) {
        max = ROMDATA_LIST_MAX;
    }
    /* Read the whole directory and keep the first `max` names in alphabetical
     * order, not readdir order (which is hash order on some filesystems).
     * Otherwise the ROM could be left out of a crowded Data folder. */
    while ((de = readdir(d)) != NULL) {
        char full[1500];
        int slot = n;
        if (de->d_name[0] == '.') {
            continue; /* ., .., dotfiles */
        }
        if (n >= max) {
            int j;
            if (max <= 0) {
                break;
            }
            slot = 0;
            for (j = 1; j < n; j++) {
                if (strcmp(tmp[j], tmp[slot]) > 0) {
                    slot = j;
                }
            }
            if (strcmp(de->d_name, tmp[slot]) >= 0) {
                continue;
            }
        }
        snprintf(full, sizeof(full), "%s" PATHSEP "%s", dirpath, de->d_name);
        if (wantdirs ? !romdataIsDir(full) : !romdataIsFile(full)) {
            continue;
        }
        snprintf(tmp[slot], sizeof(tmp[slot]), "%s", de->d_name);
        ptrs[slot] = tmp[slot];
        if (slot == n) {
            n++;
        }
    }
    closedir(d);
    /* readdir order is filesystem-dependent; alphabetical is what the
     * doc promises (and, for Mods, the future default load order) */
    qsort(ptrs, (size_t) n, sizeof(ptrs[0]), romdataCmpStr);
    for (i = 0; i < n; i++) {
        snprintf(names[i], 256, "%s", ptrs[i]);
    }
    return n;
}

/* ==== midas.ini [data] ==================================================== */

char *romdataTrim(char *s)
{
    size_t len;

    s += strspn(s, " \t");
    len = strlen(s);
    while (len > 0 && strchr(" \t\r\n", s[len - 1]) != NULL) {
        len--;
    }
    s[len] = '\0';
    return s;
}

/* video.c's reader is section-blind and video.c is not in headless
 * builds, so [data] has its own (section-aware) reader here */
static void romdataReadIni(void)
{
    FILE *f = portRootFopen("midas.ini", "r");
    char line[1200];
    int indata = 0;

    if (f == NULL) {
        return;
    }
    while (fgets(line, sizeof(line), f) != NULL) {
        char *s = romdataTrim(line);
        char *eq;
        if (s[0] == '\0' || s[0] == ';' || s[0] == '#') {
            continue;
        }
        if (s[0] == '[') {
            indata = (strncmp(s, "[data]", 6) == 0);
            continue;
        }
        if (!indata) {
            continue;
        }
        eq = strchr(s, '=');
        if (eq == NULL) {
            continue;
        }
        *eq = '\0';
        s = romdataTrim(s);
        if (strcmp(s, "rom") == 0) {
            snprintf(sIniRom, sizeof(sIniRom), "%s", romdataTrim(eq + 1));
        }
    }
    fclose(f);
}

s32 romdataIsIniKey(const char *key)
{
    return strcmp(key, "rom") == 0;
}

/* ==== byte order ======================================================= */


enum romorder romdataDetectOrder(const u8 *p)
{
    if (p[0] == 0x80 && p[1] == 0x37 && p[2] == 0x12 && p[3] == 0x40) return ORDER_Z64;
    if (p[0] == 0x37 && p[1] == 0x80 && p[2] == 0x40 && p[3] == 0x12) return ORDER_V64;
    if (p[0] == 0x40 && p[1] == 0x12 && p[2] == 0x37 && p[3] == 0x80) return ORDER_N64;
    return ORDER_UNKNOWN;
}

void romdataNormalise(u8 *rom, u32 size, enum romorder order)
{
    u32 i;
    if (order == ORDER_V64) {
        for (i = 0; i + 1 < size; i += 2) {
            u8 t = rom[i];
            rom[i] = rom[i + 1];
            rom[i + 1] = t;
        }
    } else if (order == ORDER_N64) {
        for (i = 0; i + 3 < size; i += 4) {
            u8 t0 = rom[i], t1 = rom[i + 1];
            rom[i] = rom[i + 3];
            rom[i + 1] = rom[i + 2];
            rom[i + 2] = t1;
            rom[i + 3] = t0;
        }
    }
}

/* ==== CIC-6102 CRC (informational) ===================================== */

#define ROL(i, b) ((b) ? (((i) << (b)) | ((i) >> (32 - (b)))) : (i))

static void romdataCrc6102(const u8 *rom, u32 *crc1, u32 *crc2)
{
    const u32 seed = 0xF8CA4DDCu;
    u32 t1 = seed, t2 = seed, t3 = seed, t4 = seed, t5 = seed, t6 = seed;
    u32 i;

    for (i = 0x1000; i < 0x1000 + 0x100000; i += 4) {
        u32 d = portBe32(rom + i);
        u32 r;
        if ((t6 + d) < t6) {
            t4++;
        }
        t6 += d;
        t3 ^= d;
        r = ROL(d, (d & 0x1F));
        t5 += r;
        if (t2 > d) {
            t2 ^= r;
        } else {
            t2 ^= t6 ^ d;
        }
        t1 += t5 ^ d;
    }
    *crc1 = t6 ^ t4 ^ t3;
    *crc2 = t5 ^ t2 ^ t1;
}

/* zlib-compatible CRC-32 of the whole image: the "is this the stock
 * cart" answer (the CIC CRC above stops 1 MB in - a setup/model mod
 * leaves it intact). ~12 M table steps; a blink even in a Debug build. */
u32 romdataCrc32(const u8 *p, u32 n)
{
    /* slicing-by-8: table[k][b] is byte b's CRC seen k bytes further on, so
     * eight bytes take eight lookups with no dependency between them. The
     * same polynomial and result as the byte-at-a-time loop (table[0]). */
    static u32 table[8][256];
    u32 c;
    u32 i;

    if (table[0][1] == 0) {
        for (i = 0; i < 256; i++) {
            u32 k;
            c = i;
            for (k = 0; k < 8; k++) {
                c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            }
            table[0][i] = c;
        }
        for (i = 0; i < 256; i++) {
            u32 k;
            c = table[0][i];
            for (k = 1; k < 8; k++) {
                c = table[0][c & 0xFF] ^ (c >> 8);
                table[k][i] = c;
            }
        }
    }
    c = 0xFFFFFFFFu;
    for (i = 0; i + 8 <= n; i += 8) {
        const u32 lo = c ^ ((u32) p[i] | ((u32) p[i + 1] << 8) | ((u32) p[i + 2] << 16) | ((u32) p[i + 3] << 24));

        c = table[7][lo & 0xFF] ^ table[6][(lo >> 8) & 0xFF] ^ table[5][(lo >> 16) & 0xFF] ^ table[4][lo >> 24]
          ^ table[3][p[i + 4]] ^ table[2][p[i + 5]] ^ table[1][p[i + 6]] ^ table[0][p[i + 7]];
    }
    for (; i < n; i++) {
        c = table[0][(c ^ p[i]) & 0xFF] ^ (c >> 8);
    }
    return c ^ 0xFFFFFFFFu;
}

/* ==== the directory ==================================================== */

/* One of the boot segment's linker-symbol accessors (ROM 0x10BC..: `lui v0,hi
 * ; jr ra ; addiu v0,v0,lo`, one per symbol): the value it returns on THIS
 * cart, or 0 when the three words are not that shape. */
static u32 romdataBootAccessor(const u8 *rom, u32 romsize, u32 ofs)
{
    u32 w1, w2, w3;

    if (ofs + 12 > romsize) {
        return 0;
    }
    w1 = portBe32(rom + ofs);
    w2 = portBe32(rom + ofs + 4);
    w3 = portBe32(rom + ofs + 8);
    if ((w1 & 0xFFFF0000u) != 0x3C020000u || w2 != 0x03E00008u || (w3 & 0xFFFF0000u) != 0x24420000u) {
        return 0;
    }
    return ((w1 & 0xFFFFu) << 16) + (u32) (s32) (s16) (w3 & 0xFFFFu);
}

/* the file table's offset in an inflated data segment: the stock place, else
 * the first spot where entries 0..7 count up, name strings inside the segment,
 * at ROM offsets that only grow (a relinked cart moved it) - 0 when none */
#define ROMDATA_FTAB_PROBE 8
static u32 romdataFindFileTable(const u8 *cd, u32 n, u32 vaddr)
{
    u32 o = ROMDATA_FILETABLE_OFS, i, last;
    int scan = 0;

    for (;;) {
        if (o + ROMDATA_FTAB_PROBE * ROMDATA_FILEENTRY_SIZE <= n) {
            for (i = 0, last = 0x1000u; i < ROMDATA_FTAB_PROBE; i++) {
                const u8 *e = cd + o + i * ROMDATA_FILEENTRY_SIZE;
                const u32 np = portBe32(e + 4), hw = portBe32(e + 8);
                if (portBe32(e) != i) {
                    break;
                }
                if (i > 0) {
                    if (np < vaddr || np >= vaddr + n || hw < last) {
                        break;
                    }
                    last = hw;
                }
            }
            if (i == ROMDATA_FTAB_PROBE) {
                return o;
            }
        } else if (scan) {
            return 0;
        }
        o = scan ? o + 4 : 0;
        scan = 1;
    }
}

/* inflate cdata and walk file_resource_table into sFiles. 0 = not a
 * usable GoldenEye image (reason logged). */
static int romdataParseTables(const u8 *rom, u32 romsize)
{
    const u8 *src;
    u32 n, ftab;
    s32 i;
    s32 ncomp = 0;
    s32 nalias = 0;
    /* the cart's own word for where its data segment and game code are: the
     * boot accessors for _cdataSegmentRomStart (0x10C8), the segment's RAM
     * address (0x10BC) and the game code's ROM start (0x10EC) - stock 0x21990,
     * 80020D90, 0x34B30. A shape that does not decode keeps the stock place. */
    u32 cdrom = romdataBootAccessor(rom, romsize, 0x10C8u);
    u32 cdva = romdataBootAccessor(rom, romsize, 0x10BCu);
    u32 gcrom = romdataBootAccessor(rom, romsize, 0x10ECu);
    int bootsays = 1;

    if (cdrom < 0x1000u || cdrom + 2 > romsize || cdva < 0x80000400u || cdva >= 0x80400000u || gcrom < 0x1000u || gcrom >= romsize) {
        cdrom = ROMDATA_CDATA_ROMOFS;
        cdva = ROMDATA_CDATA_VADDR;
        gcrom = 0x34B30u;
        bootsays = 0;
    }
    src = rom + cdrom;
    if (cdrom + 2 > romsize || ((src[0] != 0x11 || src[1] != 0x72) && !bootsays)) {
        portConLogf("ge: romdata: no 1172 stream at 0x%X (found %02X %02X) and no boot code that says where the data segment is - "
                    "not a GoldenEye image\n", cdrom, src[0], src[1]);
        return 0;
    }
    if (src[0] != 0x11 || src[1] != 0x72) {
        /* the game's own inflater skips the two header bytes without looking
         * (decompress.c computes header_check and drops it), so a cart may put
         * anything there (Pheonarx's anti-tamper header) - inflate where the
         * boot code points, as the N64 does */
        portConLogf("ge: romdata: data segment at 0x%X starts %02X %02X, not 11 72 - the game's inflater ignores those two bytes; inflating as the cart's boot code does\n",
                cdrom, src[0], src[1]);
    }
    if (cdrom != ROMDATA_CDATA_ROMOFS || cdva != ROMDATA_CDATA_VADDR || gcrom != 0x34B30u) {
        /* A cart rebuilt from source (TankBond): every table, code site and
         * segment (animation, images, audio) sits somewhere else, and nothing
         * in the cart says where for most of them - refused by name of the
         * cause instead of booting into the first stock-offset read. */
        portConLogf("ge: romdata: this cart's boot code moves its segments: data segment ROM 0x%X at %08X, game code ROM 0x%X "
                    "(stock 0x%X at %08X, 0x34B30) - a build relinked from source; its other segments cannot be located yet - not loaded\n",
                cdrom, cdva, gcrom, ROMDATA_CDATA_ROMOFS, ROMDATA_CDATA_VADDR);
        return 0;
    }
    free(sCdata);   /* the previous cart's (a soft reset into another cart re-parses) */
    sCdata = (u8 *) malloc(ROMDATA_CDATA_ALLOC);
    if (sCdata == NULL) {
        portConLogf("ge: romdata: out of memory for cdata\n");
        return 0;
    }
    /* decompressdata's PC arm ignores the huft arg (it owns a static
     * workspace); src is read-only here - the inflater never writes src */
    n = decompressdata((u8 *) src, sCdata, NULL);
    sCdataSize = n;
    if (n != ROMDATA_CDATA_SIZE) {
        portConLogf("ge: romdata: cdata inflated to %u bytes, stock is %u - data segment layout differs (JP/EU cart, or a code mod)\n",
                n, ROMDATA_CDATA_SIZE);
    }
    ftab = romdataFindFileTable(sCdata, n, cdva);
    if (ftab == 0) {
        portConLogf("ge: romdata: no file table in the %u-byte data segment (stock %u), neither from the standard inflate nor from the cart's own boot - its stream is damaged, or the patch was made over another base\n",
                n, ROMDATA_CDATA_SIZE);
        free(sCdata);
        sCdata = NULL;
        return 0;
    }
    if (ftab != ROMDATA_FILETABLE_OFS) {
        portConLogf("ge: romdata: file table at cdata+0x%X (stock 0x%X)\n", ftab, ROMDATA_FILETABLE_OFS);
    }

    /* walk until the self-index stops counting (the table is followed
     * by zeros: entry "727" reads index 0 and stops the walk) */
    for (i = 0; i < ROMDATA_MAX_FILES; i++) {
        const u8 *e = sCdata + ftab + (u32) i * ROMDATA_FILEENTRY_SIZE;
        u32 idx, nameptr, hw;
        if (ftab + (u32) (i + 1) * ROMDATA_FILEENTRY_SIZE > n) {
            break;
        }
        idx = portBe32(e);
        nameptr = portBe32(e + 4);
        hw = portBe32(e + 8);
        if (idx != (u32) i) {
            break;
        }
        if (nameptr < cdva || nameptr >= cdva + n) {
            if (i == 0) {
                sFiles[0].name = "";
            } else {
                break;
            }
        } else {
            /* the padded pool the table points at (there is a SECOND
             * copy of the strings in cdata - resolving against the wrong
             * one yields truncated names; this one is the pointer's) */
            const char *name = (const char *) sCdata + (nameptr - cdva);
            if (memchr(name, '\0', n - (nameptr - cdva)) == NULL) {
                break; /* unterminated: not a string pool */
            }
            sFiles[i].name = name;
        }
        sFiles[i].romofs = hw;
        sFiles[i].size = 0;
        sFiles[i].compressed = 0;
    }
    sFileCount = i;
    if (sFileCount < 3) {
        portConLogf("ge: romdata: file table at cdata+0x%X did not parse (%d entries)\n", ftab, sFileCount);
        free(sCdata);
        sCdata = NULL;
        sFileCount = 0;
        return 0;
    }

    /* size = next - this (ob.c obInit), so the table must be
     * address-sorted and inside the image */
    for (i = 1; i < sFileCount; i++) {
        if (sFiles[i].romofs > romsize) {
            portConLogf("ge: romdata: file %d \"%s\" at 0x%X is beyond the %u-byte image\n",
                    i, sFiles[i].name, sFiles[i].romofs, romsize);
            goto bad;
        }
        if (i + 1 < sFileCount) {
            if (sFiles[i + 1].romofs < sFiles[i].romofs) {
                portConLogf("ge: romdata: file table not address-sorted at %d (\"%s\" 0x%X > \"%s\" 0x%X)\n",
                        i, sFiles[i].name, sFiles[i].romofs, sFiles[i + 1].name, sFiles[i + 1].romofs);
                goto bad;
            }
            sFiles[i].size = sFiles[i + 1].romofs - sFiles[i].romofs;
        }
        if (sFiles[i].size == 0) {
            if (i + 1 < sFileCount) {
                nalias++; /* the last entry (ob/ob_end.seg) only bounds the one before */
            }
        } else if (sFiles[i].romofs + 2 <= romsize && rom[sFiles[i].romofs] == 0x11 && rom[sFiles[i].romofs + 1] == 0x72) {
            sFiles[i].compressed = 1;
            ncomp++;
        }
    }
    if (strcmp(sFiles[sFileCount - 1].name, "ob/ob_end.seg") != 0) {
        portConLogf("ge: romdata: last file is \"%s\", expected ob/ob_end.seg (the size bound) - a mod that appended files?\n",
                sFiles[sFileCount - 1].name);
    }
    portConLogf("ge: romdata: cdata inflated %u bytes; file table %d entries (%d compressed, %d zero-length aliases), obseg 0x%X..0x%X\n",
            n, sFileCount, ncomp, nalias, sFiles[1].romofs, sFiles[sFileCount - 1].romofs);
    if (sDebug) {
        for (i = 0; i < sFileCount; i++) {
            portConLogf("ge: romfile %4d %-28s 0x%06X %7u %s\n", i, sFiles[i].name, sFiles[i].romofs, sFiles[i].size,
                    sFiles[i].compressed ? "1172" : (sFiles[i].size == 0 ? "alias" : "raw"));
        }
    }
    return 1;

bad:
    free(sCdata);
    sCdata = NULL;
    sFileCount = 0;
    return 0;
}

/* every ROMSEG must lie inside the image; a mod that shrank the cart
 * below a region would otherwise read past the buffer in Phase B */
/* ==== audio bank locations: read from THIS cart's boot code ============== */

/* The five audio banks (sfx.ctl/tbl, instruments.ctl/tbl, music.sbk) have
 * no directory entry: music.c's musicSeqPlayerInit reaches them through
 * the linker constants _sfxctlSegmentRomStart etc., which the compiler
 * left as `lui rX, hi` / `addiu rY, rX, lo` pairs in the UNCOMPRESSED
 * boot segment (ROM 0x1050, vaddr 0x70000450). An expanded mod (GEMod:
 * instruments.ctl 0x3B4450 -> 0x4198E8, music.sbk 0x419790 -> 0x47EC28)
 * relocates the banks and patches those immediates - both sites of each,
 * or the N64 would not play either. So the cart itself says where its
 * banks are: read both sites, demand they agree and decode as lui/addiu
 * on the same register, sanity-check what they point at (ctl: 'B1' bank
 * magic; sbk: a seqCount in 1..127; tbl: after its ctl), and re-home the
 * romseg_list.h entries. Anything off keeps the stock offsets and the
 * segments.c pre-flight then decides between ROM and compiled copy.
 * Offsets are the stock (U) cart's, found by value search (the same code
 * on GEMod decoded intact); an ASM hack that moves music.c's code is not
 * followed. Sizes: ctl = tbl - ctl (music.c's own rule); tbl and sbk keep
 * the stock size when it fits, else run to the end of the ROM. */
/* A CONSTANT THE CART'S CODE HOLDS: the immediate of a `li rt, imm`
 * (addiu rt, $zero, imm) at game-code address `vaddr` (uncompressed at ROM
 * 0x34B30 + vaddr - 0x7F000000). A mod that re-points a constant patches the
 * immediate in place (RickrollEye: solo_char_load's Bond heads 75/74 -> 78,
 * because it turned those head slots into whole characters). Only taken
 * while the word is still that instruction on that register and the value
 * is in [lo, hi]; anything else - no ROM, moved code - is `fallback`. */
s32 romdataCodeLi(u32 vaddr, u32 rt, s32 lo, s32 hi, s32 fallback)
{
    u32 ofs = 0x34B30u + (vaddr - 0x7F000000u), w;
    s32 v;

    if (!sLoaded || sRom == NULL || ofs + 4 > sRomSize) {
        return fallback;
    }
    w = portBe32(sRom + ofs);
    if ((w >> 26) != 0x09u || ((w >> 21) & 0x1Fu) != 0 || ((w >> 16) & 0x1Fu) != rt) {
        return fallback;
    }
    v = (s32) (s16) (w & 0xFFFFu);
    if (v < lo || v > hi) {
        return fallback;
    }
    if (v != fallback && sDebug) {
        portConLogf("ge: romdata: code constant at %08X: %d on this cart (compiled %d)\n", vaddr, v, fallback);
    }
    return v;
}

/* A TABLE OFFSET THE CART'S CODE HOLDS: the immediate of `lw rt, imm(rs)` at
 * game-code `vaddr` - a record index compiled in as a field offset (the
 * gunbarrel's PitemZ_entries[191] is `lw a0,0x8F4(s0)`; Dark Edition loads
 * 0x99C = record 205). Only while the word is still that lw on those
 * registers and the offset is >= 0; anything else is `fallback`. */
s32 romdataCodeLwImm(u32 vaddr, u32 rt, u32 rs, s32 fallback)
{
    u32 ofs = 0x34B30u + (vaddr - 0x7F000000u), w;
    s32 v;

    if (!sLoaded || sRom == NULL || ofs + 4 > sRomSize) {
        return fallback;
    }
    w = portBe32(sRom + ofs);
    if ((w >> 26) != 0x23u || ((w >> 21) & 0x1Fu) != rs || ((w >> 16) & 0x1Fu) != rt) {
        return fallback;
    }
    v = (s32) (s16) (w & 0xFFFFu);
    return v >= 0 ? v : fallback;
}

/* A FLOAT CONSTANT THE CART'S CODE HOLDS: `lui rt, hi` at game-code `vaddr`
 * builds the f32 hi << 16 (IDO's way to load 15.0f: lui at,0x4170 ; mtc1).
 * K.I.L.L.E.R. Expanded makes MoveBond's tank-engine scale 15.0 -> 60.0.
 * Only while the word is still `lui rt` and the value is finite and in
 * [lo, hi]; else `fallback`. */
f32 romdataCodeLuiF32(u32 vaddr, u32 rt, f32 lo, f32 hi, f32 fallback)
{
    u32 ofs = 0x34B30u + (vaddr - 0x7F000000u), w, bits;
    f32 v;

    if (!sLoaded || sRom == NULL || ofs + 4 > sRomSize) {
        return fallback;
    }
    w = portBe32(sRom + ofs);
    if ((w >> 26) != 0x0Fu || ((w >> 16) & 0x1Fu) != rt) {
        return fallback;
    }
    bits = (w & 0xFFFFu) << 16;
    memcpy(&v, &bits, sizeof(v));
    if (!(v >= lo && v <= hi)) {   /* NaN fails too */
        return fallback;
    }
    return v;
}

/* THE CART'S ALU-IMMEDIATE, APPLIED TO A VALUE. On the stock cart the word at
 * game-code `vaddr` is `stockWord`, an addi/addiu/slti/sltiu/andi/ori/xori
 * rt, rs, imm the native C mirrors as an expression of `x` (the value in rs).
 * A mod that edits that instruction - another compare constant, or another
 * operation on the same registers (15 carts turn MoveBond's
 * `xori v1,v0,ITEM_TANKSHELLS` into `addi v1,v0,32`: the tank's turret
 * never shows a firing flash) - is applied the cart's way; any other word
 * (moved code, a jump) gives the stock instruction's result. */
s32 romdataCodeAluImm(u32 vaddr, u32 stockWord, s32 x)
{
    u32 ofs = 0x34B30u + (vaddr - 0x7F000000u), w = stockWord, op;
    s32 simm;
    u32 zimm;

    if (sLoaded && sRom != NULL && ofs + 4 <= sRomSize) {
        u32 c = portBe32(sRom + ofs);
        op = c >> 26;
        if (op >= 0x08u && op <= 0x0Eu && ((c >> 16) & 0x1Fu) == ((stockWord >> 16) & 0x1Fu) &&
            ((c >> 21) & 0x1Fu) == ((stockWord >> 21) & 0x1Fu)) {
            w = c;
        }
    }
    op = w >> 26;
    simm = (s32) (s16) (w & 0xFFFFu);
    zimm = w & 0xFFFFu;
    switch (op) {
    case 0x08u: /* addi */
    case 0x09u: /* addiu */
        return (s32) ((u32) x + (u32) simm);
    case 0x0Au: /* slti */
        return x < simm;
    case 0x0Bu: /* sltiu */
        return (u32) x < (u32) simm;
    case 0x0Cu: /* andi */
        return (s32) ((u32) x & zimm);
    case 0x0Du: /* ori */
        return (s32) ((u32) x | zimm);
    case 0x0Eu: /* xori */
        return (s32) ((u32) x ^ zimm);
    default:
        return x;
    }
}

static u32 romdataReadLuiAddiu(u32 luiOfs, u32 addiuOfs, int *ok);

/* The address a `lui r / addiu r,r` pair at game-code addresses (vaddr
 * 0x7F000000.., uncompressed at ROM 0x34B30) builds on THIS cart; *ok = 0
 * when the words are no longer that pair (the code was rewritten). */
u32 romdataCodeLuiAddiu(u32 luiVaddr, u32 addiuVaddr, int *ok)
{
    *ok = sRom != NULL;
    if (!*ok) {
        return 0;
    }
    return romdataReadLuiAddiu(0x34B30u + (luiVaddr - 0x7F000000u), 0x34B30u + (addiuVaddr - 0x7F000000u), ok);
}

static u32 romdataReadLuiAddiu(u32 luiOfs, u32 addiuOfs, int *ok)
{
    u32 w1, w2;
    s32 lo;

    if (addiuOfs + 4 > sRomSize) {
        *ok = 0;
        return 0;
    }
    w1 = portBe32(sRom + luiOfs);
    w2 = portBe32(sRom + addiuOfs);
    if ((w1 >> 26) != 0x0Fu || (w2 >> 26) != 0x09u || ((w1 >> 16) & 0x1Fu) != ((w2 >> 21) & 0x1Fu)) {
        *ok = 0;
        return 0;
    }
    lo = (s32) (s16) (w2 & 0xFFFFu);
    return (u32) (((w1 & 0xFFFFu) << 16) + lo);
}

static struct romseg *romdataSegByName(const char *name)
{
    size_t i;
    for (i = 0; i < sizeof(sSegs) / sizeof(sSegs[0]); i++) {
        if (strcmp(sSegs[i].name, name) == 0) {
            return &sSegs[i];
        }
    }
    return NULL;
}

static void romdataAudioLocate(void)
{
    static const struct {
        const char *seg;
        u32 lui[2], addiu[2]; /* two code sites each */
    } sites[] = {
        { "sfxctl",         { 0x7698, 0x76C4 }, { 0x769C, 0x76CC } },
        { "sfxtbl",         { 0x7694, 0x76DC }, { 0x76A0, 0x76E0 } },
        { "instrumentsctl", { 0x76F4, 0x772C }, { 0x76FC, 0x7734 } },
        { "instrumentstbl", { 0x76F0, 0x7744 }, { 0x7700, 0x7748 } },
        { "musicsampletbl", { 0x7784, 0x7800 }, { 0x778C, 0x7804 } },
    };
    u32 found[5];
    size_t i;
    int moved = 0;

    for (i = 0; i < 5; i++) {
        int ok1 = 1, ok2 = 1;
        u32 a = romdataReadLuiAddiu(sites[i].lui[0], sites[i].addiu[0], &ok1);
        u32 b = romdataReadLuiAddiu(sites[i].lui[1], sites[i].addiu[1], &ok2);
        if (!ok1 || !ok2 || a != b || a > sRomSize || sRomSize - a < 4) {
            portConLogf("ge: romdata: audio: %s: boot-code sites at 0x%X/0x%X do not decode to one address (%08X/%08X, ok %d/%d) - stock offsets kept\n",
                        sites[i].seg, sites[i].lui[0], sites[i].lui[1], a, b, ok1, ok2);
            return;
        }
        found[i] = a;
    }
    /* what they point at */
    if (portBe16(sRom + found[0]) != 0x4231u || portBe16(sRom + found[2]) != 0x4231u) {
        portConLogf("ge: romdata: audio: ctl banks at 0x%06X/0x%06X lack the 'B1' magic - stock offsets kept\n", found[0], found[2]);
        return;
    }
    if (portBe16(sRom + found[4]) < 1 || portBe16(sRom + found[4]) > 127) {
        portConLogf("ge: romdata: audio: sequence bank at 0x%06X has seqCount %u - stock offsets kept\n", found[4], portBe16(sRom + found[4]));
        return;
    }
    if (found[1] <= found[0] || found[1] - found[0] > 0x100000u || found[3] <= found[2] || found[3] - found[2] > 0x100000u) {
        portConLogf("ge: romdata: audio: a .tbl does not follow its .ctl (sfx 0x%06X/0x%06X, inst 0x%06X/0x%06X) - stock offsets kept\n",
                    found[0], found[1], found[2], found[3]);
        return;
    }
    for (i = 0; i < 5; i++) {
        struct romseg *s = romdataSegByName(sites[i].seg);
        if (s == NULL) {
            continue;
        }
        if (s->romofs != found[i]) {
            portConLogf("ge: romdata: audio: %-15s relocated 0x%06X -> 0x%06X (this cart's boot code)\n", sites[i].seg, s->romofs, found[i]);
            moved++;
        }
        s->romofs = found[i];
        if (i == 0 || i == 2) {
            s->size = found[i + 1] - found[i]; /* ctl = tbl - ctl, music.c's rule */
        } else if (s->romofs + s->size > sRomSize) {
            s->size = sRomSize - s->romofs; /* tbl / sbk: stock size when it fits, else to the end */
        }
    }
    portConLogf("ge: romdata: audio: 5 bank locations read from the boot code%s\n",
                moved ? "" : " - all at the stock offsets");
}

/* ==== animation segments: read from THIS cart's game code ================ */

/* Same idea as the audio banks, for an ASM mod that adds animations
 * (MarioCharacters): alloc_load_expand_ani_table (game code 0x7F000AAC,
 * UNCOMPRESSED at ROM 0x355DC..0x35680) holds the animation_data ROM start
 * (romCopy's a1) and the two offset tables it expands (a0 of both
 * expand_ani_table_entries calls), and expand_ani_table_entries the
 * animation_entries ROM start (0x355A4/0x355A8). The mod rewrites that
 * function inside the same bounds: data 0x28E980 -> 0x299450, tables
 * 0x80029D6C/0x8002A04C -> 0x80023718/0x80023A04 (186 animations, every
 * offset changed), and on an 8 MB console it copies 0x40000 of data.
 * Sizes: the stock size at the stock start; a moved data segment runs to
 * the cap (the mod's own copy length) and the entries up to the data. */
static u32 sAnimTable1, sAnimTable2;

void romdataAnimTables(u32 *table1, u32 *table2)
{
    *table1 = sAnimTable1;
    *table2 = sAnimTable2;
}

/* the lui/addiu pair that last set `reg` before code word `k` (+ its delay
 * slot) inside [lo, k+1]; 0 when there is none */
static u32 romdataResolveReg(u32 lo, u32 k, u32 reg)
{
    u32 a, l;
    for (a = k + 4; a >= lo + 4 && a + 12 >= k; a -= 4) {
        u32 w = portBe32(sRom + a);
        if ((w >> 26) == 0x09u && ((w >> 21) & 0x1Fu) == reg && ((w >> 16) & 0x1Fu) == reg) {
            for (l = a - 4; l >= lo && l + 48 >= a; l -= 4) {
                u32 x = portBe32(sRom + l);
                if ((x >> 26) == 0x0Fu && ((x >> 16) & 0x1Fu) == reg) {
                    return ((x & 0xFFFFu) << 16) + (u32) (s32) (s16) (w & 0xFFFFu);
                }
            }
            return 0;
        }
    }
    return 0;
}

static void romdataAnimLocate(void)
{
    const u32 fnLo = 0x355DC, fnHi = 0x35680;
    const u32 jalRomCopy = 0x0C001707u, jalExpand = 0x0FC00280u;
    struct romseg *data = romdataSegByName("animation_data");
    struct romseg *ent = romdataSegByName("animation_entries");
    u32 a, dataRom = 0, tables[2] = { 0, 0 }, entRom, cdLo = ROMDATA_CDATA_VADDR;
    int ok = 1, nCopy = 0, nExp = 0;

    if (data == NULL || ent == NULL || fnHi > sRomSize) {
        return;
    }
    entRom = romdataReadLuiAddiu(0x355A4, 0x355A8, &ok);
    for (a = fnLo; a < fnHi; a += 4) {
        u32 w = portBe32(sRom + a);
        if (w == jalRomCopy) {
            dataRom = romdataResolveReg(fnLo, a, 5);
            nCopy++;
        } else if (w == jalExpand && nExp < 2) {
            tables[nExp++] = romdataResolveReg(fnLo, a, 4);
        }
    }
    if (!ok || nCopy != 1 || nExp != 2 || dataRom == 0 || entRom == 0 ||
        dataRom >= sRomSize || entRom >= sRomSize ||
        tables[0] < cdLo || tables[0] >= cdLo + sCdataSize || tables[1] < cdLo || tables[1] >= cdLo + sCdataSize) {
        portConLogf("ge: romdata: anim: loader code does not decode (data %06X entries %06X tables %08X/%08X, %d romCopy %d expand) - stock layout kept\n",
                    dataRom, entRom, tables[0], tables[1], nCopy, nExp);
        return;
    }
    sAnimTable1 = tables[0];
    sAnimTable2 = tables[1];
    if (dataRom != data->romofs) {
        /* up to the next segment (Globalimagetable, its start at 0x100B30
         * in the image walker); else to the cap, the mod's own copy length */
        int okNext = 1;
        u32 next = romdataReadLuiAddiu(0x100B30, 0x100B38, &okNext);
        data->size = sRomSize - dataRom < ROMDATA_ANIM_DATA_CAP ? sRomSize - dataRom : ROMDATA_ANIM_DATA_CAP;
        if (okNext && next > dataRom && next - dataRom >= 0xE7E0u && next - dataRom < data->size) {
            data->size = next - dataRom;
        }
        if (dataRom > entRom && dataRom - entRom > ent->size) {
            ent->size = dataRom - entRom < ROMDATA_ANIM_ENTRIES_CAP ? dataRom - entRom : ROMDATA_ANIM_ENTRIES_CAP;
        }
    }
    if (dataRom != data->romofs || entRom != ent->romofs || tables[0] != 0x80029D6Cu || tables[1] != 0x8002A04Cu) {
        portConLogf("ge: romdata: anim: this cart's loader: data 0x%06X (+0x%X), entries 0x%06X (+0x%X), tables %08X/%08X (stock 0x%06X, 0x%06X, 80029D6C/8002A04C)\n",
                    dataRom, data->size, entRom, ent->size, tables[0], tables[1], data->romofs, ent->romofs);
    }
    data->romofs = dataRom;
    ent->romofs = entRom;
}

/* ==== the other moved segments: fonts, gunbarrel, attract demos ========== */

/* A mod that grows an early segment shifts everything after it
 * (MarioCharacters: +0xB720 from the fonts on) and patches every
 * reference - so read them back. The fonts and gunbarrel have a lui/addiu
 * pair in the UNCOMPRESSED game code (load_font_tables, the gunbarrel
 * loader; offsets found by value search on the stock cart); the 14 attract
 * demos are ramrom_table (ramromreplay.c) in the data segment, {rom, 0}
 * pairs in romseg order. A site that does not decode, or points off the
 * cart, keeps the stock offset.
 * SIZES (docs/port/mod-table-indexes.md Round 5): a
 * mod can grow a segment as well as move it, and the stock size then feeds
 * the consumer a truncated copy (Goldfinger's gunbarrel RLE is 174006 bytes,
 * stock 107890: the bottom of its image decoded leftover bytes).
 *   gunbarrel  the RLE stream's own length (romdataRleStreamLen: header w,h,
 *              then {count, value} pairs from +10 until w*h pixels), 64-byte
 *              aligned like title.c's copy; the cart's own end constant
 *              (lui/addiu 0x3D948/0x3D954) is logged beside it. Stock walks
 *              to 107890 -> 0x1A580, the stock size.
 *   fonts      End - Start, two lui/addiu pairs in load_font_tables; the
 *              port's font buffers are fixed at the stock size, so a
 *              different one is only reported (none of Murk's 347 carts).
 *   demos      ramromreplay.c reads a demo through its own header, never by
 *              the segment size; the stock size only bounds the check. */
#define ROMDATA_GUNBARREL_PIXELS_MAX 0x40400u  /* title.c's decode buffer */
#define ROMDATA_GUNBARREL_STREAM_CAP 0x80000u  /* sane bound on the walk */

/* bytes an rle_expand_8bit stream at p occupies (header + pairs), or 0 when
 * it does not end inside `avail` or its w*h does not fit the decode buffer */
static u32 romdataRleStreamLen(const u8 *p, u32 avail, u32 *w, u32 *h)
{
    s32 remaining;
    u32 i = 10;

    *w = *h = 0;
    if (avail < 12) {
        return 0;
    }
    *w = portBe16(p);
    *h = portBe16(p + 2);
    if (*w == 0 || *h == 0 || *w * *h > ROMDATA_GUNBARREL_PIXELS_MAX) {
        return 0;
    }
    remaining = (s32) (*w * *h);
    while (remaining > 0) {
        if (i + 2 > avail) {
            return 0;
        }
        remaining -= p[i];
        i += 2;
    }
    return i;
}

static void romdataSegsLocate(void)
{
    static const struct { const char *seg; u32 lui, addiu; } sites[] = {
        { "fontbankgothic", 0xE1768, 0xE1780 },
        { "fontzurichbold", 0xE17F4, 0xE180C },
        { "gunbarrel",      0x3D928, 0x3D94C },
    };
    static const char *const ramrom[] = {
        "ramrom_Dam_1", "ramrom_Dam_2", "ramrom_Facility_1", "ramrom_Facility_2", "ramrom_Facility_3",
        "ramrom_Runway_1", "ramrom_Runway_2", "ramrom_BunkerI_1", "ramrom_BunkerI_2", "ramrom_Silo_1",
        "ramrom_Silo_2", "ramrom_Frigate_1", "ramrom_Frigate_2", "ramrom_Train",
    };
    const u32 ramromTable = 0x800483F0u; /* ramrom_table: 14 x {u32 rom, u32 0} */
    size_t i;

    for (i = 0; i < sizeof(sites) / sizeof(sites[0]); i++) {
        struct romseg *s = romdataSegByName(sites[i].seg);
        int ok = 1;
        u32 a = romdataReadLuiAddiu(sites[i].lui, sites[i].addiu, &ok);
        if (s == NULL || !ok || a > sRomSize || s->size > sRomSize - a) {   /* not a + size: that wraps */
            portConLogf("ge: romdata: seg %s: code site 0x%X does not decode to a ROM span (%06X) - stock offset kept\n",
                        sites[i].seg, sites[i].lui, a);
            continue;
        }
        if (a != s->romofs) {
            portConLogf("ge: romdata: seg %-15s relocated 0x%06X -> 0x%06X (this cart's game code)\n", s->name, s->romofs, a);
            s->romofs = a;
        }
    }
    /* the gunbarrel's size: its own RLE stream (see the SIZES note above) */
    {
        struct romseg *s = romdataSegByName("gunbarrel");
        u32 w, h, len = 0, size, avail, end;
        int okEnd = 1;
        if (s != NULL && s->romofs < sRomSize) {
            avail = sRomSize - s->romofs < ROMDATA_GUNBARREL_STREAM_CAP ? sRomSize - s->romofs : ROMDATA_GUNBARREL_STREAM_CAP;
            len = romdataRleStreamLen(sRom + s->romofs, avail, &w, &h);
            end = romdataReadLuiAddiu(0x3D948, 0x3D954, &okEnd);
            size = (len + 0x3Fu) & ~0x3Fu;   /* title.c copies ALIGN64(end - start) */
            if (len == 0 || size > sRomSize - s->romofs) {
                portConLogf("ge: romdata: seg gunbarrel: the RLE stream at 0x%06X does not walk (%ux%u) - stock size 0x%X kept\n",
                            s->romofs, w, h, s->size);
            } else if (size != s->size) {
                portConLogf("ge: romdata: seg gunbarrel: %ux%u RLE stream is %u bytes - size 0x%X (stock 0x%X; this cart's code end says 0x%X)\n",
                            w, h, len, size, s->size, okEnd && end > s->romofs ? end - s->romofs : 0);
                s->size = size;
            }
        }
    }
    /* the fonts' sizes: End - Start in load_font_tables (reported only) */
    {
        static const struct { const char *seg; u32 endLui, endAddiu, startLui, startAddiu; } fsz[] = {
            { "fontbankgothic", 0xE171C, 0xE1730, 0xE1720, 0xE172C },
            { "fontzurichbold", 0xE17BC, 0xE17C8, 0xE17C0, 0xE17C4 },
        };
        for (i = 0; i < sizeof(fsz) / sizeof(fsz[0]); i++) {
            struct romseg *s = romdataSegByName(fsz[i].seg);
            int ok1 = 1, ok2 = 1;
            u32 e = romdataReadLuiAddiu(fsz[i].endLui, fsz[i].endAddiu, &ok1);
            u32 b = romdataReadLuiAddiu(fsz[i].startLui, fsz[i].startAddiu, &ok2);
            if (s != NULL && ok1 && ok2 && e - b != s->size) {
                portConLogf("ge: romdata: seg %s: this cart's code sizes it 0x%X, the port's buffer is the stock 0x%X - stock size read\n",
                            fsz[i].seg, e - b, s->size);
            }
        }
    }
    if (sCdata != NULL && ramromTable - ROMDATA_CDATA_VADDR + 14 * 8 <= sCdataSize) {
        const u8 *t = sCdata + (ramromTable - ROMDATA_CDATA_VADDR);
        for (i = 0; i < 14; i++) {
            struct romseg *s = romdataSegByName(ramrom[i]);
            u32 a = portBe32(t + i * 8);
            if (s == NULL || a == 0 || a > sRomSize || s->size > sRomSize - a) {
                continue;
            }
            if (a != s->romofs) {
                portConLogf("ge: romdata: seg %-15s relocated 0x%06X -> 0x%06X (this cart's ramrom_table)\n", s->name, s->romofs, a);
                s->romofs = a;
            }
        }
    }
}

static int romdataCheckSegs(u32 romsize)
{
    int bad = 0;
    size_t i;
    for (i = 0; i < sizeof(sSegs) / sizeof(sSegs[0]); i++) {
        int ok = sSegs[i].romofs <= romsize && sSegs[i].size <= romsize - sSegs[i].romofs;
        if (!ok) {
            bad++;
        }
        if (sDebug || !ok) {
            portConLogf("ge: romseg %-20s 0x%06X 0x%06X %s\n", sSegs[i].name, sSegs[i].romofs, sSegs[i].size,
                    ok ? "ok" : "OUT OF RANGE");
        }
    }
    portConLogf("ge: romdata: %u ROM segments (romseg_list.h)%s\n", (unsigned) i, bad ? " - SOME OUT OF RANGE" : " in range");
    return bad == 0;
}

/* ==== loading one candidate ============================================ */


/* strict: a ./Data scan candidate must pass the header check; an
 * explicitly named ROM only warns (a mod may have renamed the cart). */
/* The first `want` bytes of a file (fewer when it is shorter) and, when `len`
 * is not NULL, its length. Returns the count read; -1 = cannot open. */
static int romdataPeekMagic(const char *path, u8 *magic, size_t want, long *len)
{
    FILE *f = fopen(path, "rb");
    size_t n;

    if (f == NULL) {
        return -1;
    }
    if (len != NULL) {
        fseek(f, 0, SEEK_END);
        *len = ftell(f);
        fseek(f, 0, SEEK_SET);
    }
    n = fread(magic, 1, want, f);
    fclose(f);
    return (int) n;
}


static int romdataTryLoad(const char *path, enum romsource source, int strict)
{
    FILE *f;
    long len;
    u8 *buf;
    u8 *high;
    enum romorder order;
    int titleok, idok;
    u32 crc1, crc2, hcrc1, hcrc2, crc32;
    char title[21];
    int tl;

    f = fopen(path, "rb");
    if (f == NULL) {
        portConLogf("ge: romdata: %s: cannot open (%s)\n", path, romdataSourceName(source));
        return 0;
    }
    fseek(f, 0, SEEK_END);
    len = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (len < (long) ROMDATA_ROM_SIZE) {
        portConLogf("ge: romdata: %s: %ld bytes, a GoldenEye cart is %u - not a ROM (%s)\n", path, len, ROMDATA_ROM_SIZE,
                romdataSourceName(source));
        fclose(f);
        return 0;
    }
    if (len > (long) ROMDATA_ROM_MAX) {
        portConLogf("ge: romdata: %s: %ld bytes is too big for a cart image (%s)\n", path, len, romdataSourceName(source));
        fclose(f);
        return 0;
    }
    buf = (u8 *) malloc((size_t) len);
    if (buf == NULL || fread(buf, 1, (size_t) len, f) != (size_t) len) {
        portConLogf("ge: romdata: %s: read failed\n", path);
        fclose(f);
        free(buf);
        return 0;
    }
    fclose(f);

    order = romdataDetectOrder(buf);
    if (order == ORDER_UNKNOWN) {
        portConLogf("ge: romdata: %s: first bytes %02X %02X %02X %02X are not an N64 image (.z64 80 37 12 40 / .v64 37 80 40 12 / .n64 40 12 37 80)\n",
                path, buf[0], buf[1], buf[2], buf[3]);
        free(buf);
        return 0;
    }
    romdataNormalise(buf, (u32) len, order);

    memcpy(title, buf + 0x20, 20);
    title[20] = '\0';
    for (tl = 20; tl > 0 && title[tl - 1] == ' '; tl--) {
        title[tl - 1] = '\0'; /* the header pads with spaces */
    }
    titleok = memcmp(buf + 0x20, "GOLDENEYE", 9) == 0;
    idok = memcmp(buf + 0x3B, "NGE", 3) == 0;
    if (!titleok && !idok) {
        portConLogf("ge: romdata: %s: header title \"%s\" id %.4s is not GOLDENEYE/NGEE%s\n", path, title, (const char *) buf + 0x3B,
                strict ? " - skipped" : " - named explicitly, trying it anyway");
        if (strict) {
            free(buf);
            return 0;
        }
    }
    if (!romdataParseTables(buf, (u32) len)) {
        free(buf);
        return 0;
    }

    /* Stock cart only: reject any image whose whole-image CRC32 isn't the
     * retail (U) cart's, before it takes the high mapping, since this build
     * lacks the handling mods need and would fail later in confusing ways. An
     * explicitly named file is rejected too; only the header check above is
     * lenient. */
    {   /* timed: it is the cart's online identity too (romdataCartCrc32) */
        const clock_t c0 = clock();
        crc32 = romdataCrc32(buf, (u32) len);
        portConLogf("ge: romdata: image crc32 %08X over %ld bytes in %ld ms\n", crc32, len,
                (long) ((clock() - c0) * 1000 / CLOCKS_PER_SEC));
    }
    if (crc32 != ROMDATA_STOCK_CRC32)
    {
        portConLogf("ge: romdata: %s: image crc32 %08X is not the stock cart's (%08X) - not loaded (%s)\n",
                path, crc32, (u32) ROMDATA_STOCK_CRC32, romdataSourceName(source));
        free(buf);
        return 0;
    }

    /* A SOFT RESET INTO ANOTHER CART (romdataReload): the image this one
     * replaces goes first - it passed every check above, so the old one is
     * no longer the fallback - and its address range is free for this one.
     * 32-bit: never hold two 16-64 MB carts at once. */
    if (sRom != NULL) {
        if (sRomInHeap) {
            free(sRom);
        } else {
            portFreeHighDedicated(sRom, sRomSize);
        }
        sRom = NULL;
    }

    /* move it high (see the file comment) */
    high = (u8 *) portAllocHighDedicated((u32) len);
    sRomInHeap = (high == NULL);
    if (high == NULL) {
#if UINTPTR_MAX > 0xFFFFFFFFu
        /* 64-bit: the heap copy is outside the DL window, so a segment word
         * pointing into it would truncate; portAllocHighDedicated already
         * said why, this is only the backstop */
        portConLogf("ge: romdata: no address inside [0x10000000,0x80000000) for the %ld-byte ROM - cannot run\n", len);
        exit(1);
#endif
        portConLogf("ge: romdata: no high address for the %ld-byte ROM - keeping the heap copy (segment refs into it would misresolve in fast3d)\n", len);
        high = buf;
    } else {
        memcpy(high, buf, (size_t) len);
        free(buf);
        /* always-on, like the arena lines: the ROM's mapping, for the log */
        portConLogf("ge: romdata: ROM mapped at %p..%p (base 0x%08llX size 0x%lX)\n", (void *) high,
                (void *) (high + len), (unsigned long long) (uintptr_t) high, (unsigned long) len);
    }
    sRom = high;
    sRomSize = (u32) len;
    sRomCrc32 = crc32;
    sRomSource = source;
    snprintf(sRomPath, sizeof(sRomPath), "%s", path);

    /* always-on: which candidate won and what it was */
    portConLogf("ge: romdata: ROM = %s (%s) %u bytes at %p, %s\n", path, romdataSourceName(source), sRomSize, (void *) sRom,
            order == ORDER_Z64 ? "z64 order" : order == ORDER_V64 ? ".v64 byte-swapped, normalised" : ".n64 word-swapped, normalised");
    hcrc1 = portBe32(sRom + 0x10);
    hcrc2 = portBe32(sRom + 0x14);
    romdataCrc6102(sRom, &crc1, &crc2);
    portConLogf("ge: romdata: header \"%s\" %.4s cic-crc %08X/%08X (computed %08X/%08X, %s), image crc32 %08X = %s (informational)\n",
            title, (const char *) sRom + 0x3B, hcrc1, hcrc2, crc1, crc2,
            (crc1 == hcrc1 && crc2 == hcrc2) ? "consistent" : "STALE - emulators may refuse it; the port does not care",
            crc32, crc32 == ROMDATA_STOCK_CRC32 ? "stock GoldenEye 007 (U)" : "MODIFIED image (a mod, another region, or a bad dump - the file table decides)");
    return 1;
}

/* ==== file-table classes (Phase C: text banks) ========================== */

extern fileentry file_resource_table[];                       /* ob.c (compiled, name + linked data) */
extern resource_lookup_data_entry resource_lookup_data_array[]; /* ob.c (rom_size etc.) */
extern s32 file_entry_max;

enum romfileclass { CLASS_NONE = 0, CLASS_TEXT, CLASS_BRIEF, CLASS_SETUP, CLASS_STAN, CLASS_MODEL, CLASS_BG };
static const char *const sClassName[] = { "none", "text", "brief", "setup", "stan", "model", "bg" };

extern s32 romfileSetupConvert(u8 *data, u32 size, const char *name, const u8 *compiled); /* romfile_setup.c */
extern s32 romfileStanConvert(u8 *data, u32 size, const char *name, const u8 *compiled);  /* romfile_stan.c */

/* GE_ROMTEXT / GE_ROMBRIEF / GE_ROMSETUP / GE_ROMSTAN = 0: that class stays
 * compiled-in with the ROM loaded - the per-class A/B knobs */
static int romdataClassEnabled(enum romfileclass cls)
{
    static int cache[7] = { -1, -1, -1, -1, -1, -1, -1 };
    static const char *const env[7] = { NULL, "GE_ROMTEXT", "GE_ROMBRIEF", "GE_ROMSETUP", "GE_ROMSTAN", "GE_ROMMODEL", "GE_ROMBG" };
    if (cache[cls] < 0) {
        const char *e = env[cls] ? getenv(env[cls]) : NULL;
        cache[cls] = !(e != NULL && e[0] == '0');
        if (!cache[cls]) {
            portConLogf("ge: romdata: %s=0: %s files stay compiled-in (A/B)\n", env[cls], sClassName[cls]);
        }
    }
    return cache[cls];
}

static u8 sServed[OBJ_INDEX_MAX];          /* 1 = this compiled index now points at the ROM */
static u8 *sCompiledData[OBJ_INDEX_MAX];   /* the linked data it replaced (probe), or NULL */

/* the class of a file from its ROM name (the prefix grammar in
 * docs/port/rom-asset-loading.md section 1): only the classes a phase has
 * a preprocess pass for are served */
static enum romfileclass romdataClassOf(const char *name)
{
    if (name == NULL || name[0] == '\0') {
        return CLASS_NONE;
    }
    if (name[0] == 'L' && strchr(name, '/') == NULL) {
        return CLASS_TEXT; /* L<lvl>E, L<lvl>J */
    }
    if (strncmp(name, "Ubrief", 6) == 0) {
        return CLASS_BRIEF; /* Ubrief<lvl>Z */
    }
    if (strncmp(name, "Usetup", 6) == 0 || strncmp(name, "Ump_setup", 9) == 0) {
        return CLASS_SETUP; /* Usetup<lvl>Z, Ump_setup<lvl>Z */
    }
    if (strncmp(name, "Tbg", 3) == 0 && name[strlen(name) - 1] == 'Z') {
        return CLASS_STAN; /* Tbg_<lvl>_all_p_stanZ; Tournament Edition renames them Tbg<x>Z */
    }
    if (strncmp(name, "bg/", 3) == 0) {
        return CLASS_BG; /* bg/bg_<lvl>_all_p.seg - converted in load_bg_file */
    }
    {
        size_t l = strlen(name);
        if (l > 2 && name[l - 1] == 'Z' && (name[0] == 'C' || name[0] == 'G' || name[0] == 'P') && strchr(name, '/') == NULL) {
            /* the three inline-texture menu models (PlegalpageZ, PnintendologoZ,
             * PgoldeneyelogoZ) embed segment-5 texture blobs; a served file
             * holds them as the N64 byte image, and objecthandler_2.c's
             * portSwapInlineTextures fromRom arm converts 16/32-bit texels
             * to the importer's native order (a mod's own GoldenEye logo
             * imports, §12e) */
            return CLASS_MODEL; /* C<name>Z chr, G<name>Z gun, P<name>Z prop - converted in load_object_fill_header */
        }
    }
    return CLASS_NONE;
}

/* Called by obInit after its size loop: for each compiled-in entry of a served
 * class that the ROM's directory also has (matched by name), point hw_address
 * at the ROM bytes and set rom_size. The vanilla fileIndexLoadTo* path then
 * loads it from the ROM. */
void romdataFilesApply(void)
{
    s32 i;
    s32 served = 0, missing = 0;
    const char *e;

    if (!sLoaded) {
        return;
    }
    (void) e;

    /* FILES A MOD REPLACED. Goldfinger keeps a 727-entry directory but swaps
     * 441 files for its own (CboilerbondZ -> CbondsneakZ ...), mostly in
     * place and 24 of them shuffled (CheadsogunZ sits where LsevE was; LsevE
     * moved). The port loads files BY NAME, so what matters is that every
     * cart name has a slot: each cart name the compiled table has never
     * heard of takes a compiled slot whose name is gone from the cart - the
     * same index when that slot is free, else the next free one. The slot
     * adopts the cart's name and has NO compiled copy (the linked blob is a
     * different file: never a fallback or a probe reference). */
    {
        static u8 freeSlot[OBJ_INDEX_MAX];
        s32 renamed = 0, moved = 0, unplaced = 0, appended = 0, next = 1, r, pass;
        s32 lim = file_entry_max < OBJ_INDEX_MAX ? file_entry_max : OBJ_INDEX_MAX;

        for (i = 1; i < lim; i++) {
            const char *nm = file_resource_table[i].filename;
            freeSlot[i] = nm != NULL && romdataFileIndex(nm) < 0;
        }
        /* pass 0: names whose own index is free (in place); pass 1: the rest,
         * into whatever slots are left - so a shuffled name never takes the
         * slot a later in-place one needs */
        for (pass = 0; pass < 2; pass++)
        for (r = 1; r < sFileCount; r++) {
            const char *newname = sFiles[r].name;
            s32 k, known = 0, slot = -1;
            if (newname == NULL || newname[0] == '\0' || sFiles[r].size == 0) {
                continue;
            }
            for (k = 1; k < file_entry_max && k < OBJ_INDEX_MAX; k++) {
                if (file_resource_table[k].filename != NULL && strcmp(file_resource_table[k].filename, newname) == 0) {
                    known = 1;
                    break;
                }
            }
            if (known) {
                continue;
            }
            if (r < lim && freeSlot[r]) {
                slot = r;
            } else if (pass == 0) {
                continue;
            } else {
                while (next < lim && !freeSlot[next]) {
                    next++;
                }
                if (next < lim) {
                    slot = next;
                    moved++;
                } else if (file_entry_max < OBJ_INDEX_MAX - 1) {
                    /* no compiled name is gone from this cart any more: it ADDS files (Tournament
                     * Edition keeps Rare's directory and brings more arenas). A spare row at the
                     * table's end, which every by-name search then covers (file_entry_max). */
                    slot = file_entry_max++;
                    freeSlot[slot] = 0;
                    appended++;
                    moved++;
                }
            }
            if (slot < 0) {
                unplaced++;
                portConLogf("ge: romdata: file %s: no free slot left in the port's file table - not loadable\n", newname);
                continue;
            }
            if (sDebug) {
                portConLogf("ge: romdata: file slot %d: %s replaced on this cart by %s\n", slot, file_resource_table[slot].filename, newname);
            }
            freeSlot[slot] = 0;
            file_resource_table[slot].filename = (char *) newname;
            file_resource_table[slot].hw_address = NULL;
            renamed++;
        }
        if (renamed || unplaced) {
            portConLogf("ge: romdata: file table: %d file(s) replaced by this cart (%d in another slot, %d of those in a spare row; its names adopted, no compiled copy)%s\n",
                        renamed, moved, appended, unplaced ? " - SOME had no slot" : "");
        }
    }

    for (i = 1; i < file_entry_max && i < OBJ_INDEX_MAX; i++) {
        const char *name = file_resource_table[i].filename;
        s32 r;
        enum romfileclass cls = romdataClassOf(name);
        if (cls == CLASS_NONE || !romdataClassEnabled(cls)) {
            continue;
        }
        r = romdataFileIndex(name);
        if (r < 0 || sFiles[r].size == 0) {
            portConLogf("ge: romdata: file %-20s not in this ROM's directory - keeping the compiled-in copy\n", name);
            missing++;
            continue;
        }
        sCompiledData[i] = file_resource_table[i].hw_address;
        file_resource_table[i].hw_address = sRom + sFiles[r].romofs;
        resource_lookup_data_array[i].rom_size = (u32) sFiles[r].size;
        sServed[i] = 1;
        served++;
        if (sDebug) {
            portConLogf("ge: romdata: file %-20s served from ROM 0x%06X (%u bytes%s)\n", name, sFiles[r].romofs,
                    sFiles[r].size, sFiles[r].compressed ? ", 1172" : "");
        }
    }
    portConLogf("ge: romdata: file table: %d files served from the ROM (text, briefings, setups, stans)%s\n", served,
            missing ? " (some missing - compiled copies kept)" : "");

    /* GE_ROMPROBE=1: run every served file through the vanilla load path and
     * its preprocess+probe at boot, comparing all setups, stans, briefings and
     * text banks against their compiled-in copies. This is the regression
     * check, since a stage load only exercises its own files. */
    e = getenv("GE_ROMPROBE");
    if (e != NULL && e[0] != '\0' && e[0] != '0') {
        u32 cap = 2u << 20;
#if UINTPTR_MAX > 0xFFFFFFFFu
        /* 64-bit: the stan and setup converters refuse a buffer outside the
         * DL window, and a 2 MB malloc may be mmapped outside it. Pinned, and
         * kept (once at boot, 2 MB). */
        u8 *scratch = (u8 *) portAllocHighDedicated(cap);
#else
        u8 *scratch = (u8 *) malloc(cap);
#endif
        s32 n = 0;
        if (scratch != NULL) {
            for (i = 1; i < file_entry_max && i < OBJ_INDEX_MAX; i++) {
                if (sServed[i] && romdataClassOf(file_resource_table[i].filename) != CLASS_BG) {
                    /* bg files are used in place (obGetBGFileData), never loaded
                     * through a bank, and can exceed the scratch buffer - skip */
                    /* the load path writes poolRemaining / rom_remaining for the
                     * entry - the real stage load must see them untouched */
                    resource_lookup_data_entry saved = resource_lookup_data_array[i];
                    fileIndexLoadToAddr(i, FILELOADMETHOD_DEFAULT, scratch, (s32) cap);
                    resource_lookup_data_array[i] = saved;
                    n++;
                }
            }
#if UINTPTR_MAX <= 0xFFFFFFFFu
            free(scratch);
#endif
        }
        portConLogf("ge: romdata: GE_ROMPROBE: %d served files loaded and probed\n", n);
    }
}

s32 romdataFileServed(s32 index)
{
    return (index > 0 && index < OBJ_INDEX_MAX) ? sServed[index] : 0;
}

/* the pristine compiled-in blob a served file replaced (or NULL) - the model
 * converter's runtime probe compares its output against it */
const u8 *romdataFileCompiled(s32 index)
{
    return (index > 0 && index < OBJ_INDEX_MAX) ? sCompiledData[index] : NULL;
}

/* TEXT BANKS: the ROM file is a table of big-endian, bank-relative offsets
 * followed by strings, while langGet's PC code expects absolute pointers like
 * the compiled-in banks, so rebase in place. The table size is the smallest
 * non-zero offset / 4; when the compiled bank is linked, the probe strcmp's
 * every slot. */
/* PORT STRING PATCHES: the port relabelled a few vanilla strings, so they are
 * applied by bank + slot after the rebase (the probe compares after patching,
 * so a stock cart still reads "identical"). Append-only; keep each string's
 * trailing '\n'. */
static const struct {
    const char *bank;
    u32 slot;
    const char *text;
    const char *was;   /* Rare's string: the slot is relabelled only while it still holds it. A cart that
                        * reuses the slot keeps its own text - Tournament Edition's LoptionsE 24 / 34 / 35
                        * are arena names (Colosseum, Storage Facility, STORAGE), which read "hud", "4:3"
                        * and "wide" (Wreck 2026-12-09: "Storage Base: incorrect names") */
} sTextPatches[] = {
    { "LoptionsE", 24, "hud\n", "ratio\n" },           /* was "ratio": Wide pushes the HUD to the window edges (options.h);
                                             * formerly "hud centering", before Health
                                             * got its own option */
    { "LoptionsE", 34, "4:3\n", "normal\n" },
    { "LoptionsE", 35, "wide\n", "16:9\n" },
};

static void romdataTextPreprocess(s32 index, u8 *data, u32 size)
{
    u32 n = 0;
    u32 first = 0xFFFFFFFFu;
    u32 i;
    u32 differ = 0;
    u32 firstdiff = 0;
    u32 patched = 0;
    const char *bank = file_resource_table[index].filename;
    const char *const *compiled = (const char *const *) sCompiledData[index];

    if (size >= 2 && data[0] == 0x11 && data[1] == 0x72) {
        portConLogf("ge: romdata: text %s arrived still 1172-compressed (raw load) - not rebased\n",
                file_resource_table[index].filename);
        return;
    }
    for (i = 0; i + 4 <= size; i += 4) {
        u32 off = portBe32(data + i);
        if (i >= first) {
            break; /* reached the string area */
        }
        if (off != 0 && off < first) {
            first = off;
        }
        n++;
    }
    if (first == 0xFFFFFFFFu || first > size || (first & 3) != 0) {
        /* the cut stages' banks are 32 zero bytes: an empty table, nothing to rebase */
        for (i = 0; i < size && data[i] == 0; i++) {
        }
        if (i == size) {
            if (sDebug) {
                portConLogf("ge: romdata: text %-8s empty bank (%u zero bytes)\n", bank, size);
            }
            return;
        }
        portConLogf("ge: romdata: text %s: no offset table found (size %u) - left as is\n", bank, size);
        return;
    }
    n = first / 4;
    for (i = 0; i < n; i++) {
        u32 off = portBe32(data + i * 4);
        u32 v = 0;
        if (off != 0) {
            if (off >= size) {
                portConLogf("ge: romdata: text %s: slot %u offset 0x%X beyond the %u-byte bank - zeroed\n",
                        file_resource_table[index].filename, i, off, size);
            } else {
                v = (u32) (uintptr_t) (data + off);
            }
        }
        {
            size_t p;
            for (p = 0; p < sizeof(sTextPatches) / sizeof(sTextPatches[0]); p++) {
                if (sTextPatches[p].slot == i && strcmp(sTextPatches[p].bank, bank) == 0
                        && off != 0 && off < size
                        && strncmp((const char *) (data + off), sTextPatches[p].was, size - off) == 0) {
                    v = (u32) (uintptr_t) sTextPatches[p].text;
                    patched++;
                }
            }
        }
        if (compiled != NULL && v != 0) {
            /* a NULL ROM slot is not compared: the generated char *LxE[]
             * arrays drop trailing NULL slots, so compiled[i] may not exist */
            const char *c = compiled[i];
            const char *r = (const char *) (uintptr_t) v;
            if (c == NULL || strcmp(c, r) != 0) {
                if (differ == 0) {
                    firstdiff = i;
                }
                differ++;
            }
        }
        memcpy(data + i * 4, &v, 4);
    }
    if (compiled != NULL) {
        if (differ == 0) {
            portConLogf("ge: romdata: text %-8s %3u slots, identical to the compiled-in bank%s\n", bank, n,
                    patched ? " (port relabels applied)" : "");
        } else {
            portConLogf("ge: romdata: text %-8s %3u slots, %u DIFFER from the compiled-in bank (first slot %u) - a mod, or a compiled bank that was patched\n",
                    bank, n, differ, firstdiff);
        }
    } else {
        portConLogf("ge: romdata: text %-8s %3u slots from the ROM%s\n", bank, n, patched ? " (port relabels applied)" : "");
    }
}

void romdataFilePreprocess(s32 index, u8 *data, u32 size)
{
    if (!romdataFileServed(index) || data == NULL) {
        return;
    }
    if (size == 0) {
        portConLogf("ge: romdata: file %s: load produced 0 bytes (buffer too small for the compressed image?)\n",
                file_resource_table[index].filename);
        return;
    }
    switch (romdataClassOf(file_resource_table[index].filename)) {
    case CLASS_TEXT:
        romdataTextPreprocess(index, data, size);
        break;
    case CLASS_BRIEF:
        /* struct BriefStruct: u16 brief[4] + 10 x {u16 text, u16 difficulty} = 24 halfwords */
        if (size >= 48) {
            u32 i;
            for (i = 0; i < 48; i += 2) {
                u8 t = data[i];
                data[i] = data[i + 1];
                data[i + 1] = t;
            }
            if (sCompiledData[index] != NULL) {
                portConLogf("ge: romdata: brief %-16s %s the compiled-in file\n", file_resource_table[index].filename,
                        memcmp(sCompiledData[index], data, 48) == 0 ? "identical to" : "DIFFERS from");
            }
        } else {
            portConLogf("ge: romdata: brief %s: %u bytes, expected 48\n", file_resource_table[index].filename, size);
        }
        break;
    case CLASS_SETUP:
        romfileSetupConvert(data, size, file_resource_table[index].filename, sCompiledData[index]);
        break;
    case CLASS_STAN:
        /* bg/stan.c walks the converted tiles with no checks of its own, so a
         * stan that did not convert (reason logged above) cannot be served */
        if (!romfileStanConvert(data, size, file_resource_table[index].filename, sCompiledData[index])) {
            portConLogf("ge: romdata: stan %s could not be converted - cannot run\n", file_resource_table[index].filename);
            exit(1);
        }
        break;
    case CLASS_MODEL:
        /* models are converted in load_object_fill_header (objecthandler_2.c),
         * where the compiled header carries numSwitches/numtextures - the ROM
         * bytes are just served here */
        break;
    case CLASS_BG:
        /* bg files are used in place from hw_address (obGetBGFileData), not
         * loaded through a bank, so the conversion is triggered in load_bg_file
         * (bg.c) via romfileBgConvert - nothing to do on this path */
        break;
    default:
        break;
    }
}

/* ==== the texture directory (g_Textures) and the image bank base ========= */

/* The N64 keeps g_Textures (2699 x {hitSound:4 hitTexture:4 size:24}
 * + flags word, RAM 0x80049300 = cdata+0x28570) in the data segment and
 * finds the bank right after the last file (ob/ob_end.seg is 16 bytes).
 * A mod that repacked the bank rewrites BOTH - and the setup editor's
 * expanded-ROM mode also patches the walker (image_entries_load,
 * ROM 0x35700..) to 4-BYTE entries with a 23-bit size, doubling the
 * table's capacity. Read the stride and the size mask from that code,
 * the way the cart itself does, then copy the table over the compiled
 * g_Textures before boss.c's image_entries_load accumulates the sizes.
 * (Murk's OopsAllAztec: bank moved 0x8F7DF0 -> 0x8E97EA, 4-byte table,
 * mask 0x7FFFFF; the compiled table sent texInflateHuffman into garbage.) */
#define ROMDATA_IMAGETABLE_OFS  0x28570u
#define ROMDATA_CODE_LUI_MASK   0x3570Cu  /* lui $at, mask>>16   (stock 3c0100ff) */
#define ROMDATA_CODE_ORI_MASK   0x35710u  /* ori $at, $at, mask  (stock 3421ffff) */
#define ROMDATA_CODE_STRIDE     0x3576Cu  /* addiu $v0, $v0, stride (stock 24420008) */

static u32 sImagesBase, sImagesSize; /* the bank, from the file table; 0 = static romseg_list entry */
static u32 sTextureCount;            /* entries in this cart's texture table; 0 = compiled table */

/* Dry-run walk of the texture table: report whether it looks valid (sentinel
 * found, >= 100 entries, bank fits in the ROM) and return its entry count and
 * summed size. g_Textures is never half-written by a table that fails. */
static int romdataTexTableFits(u32 stride, u32 mask, u32 *outn, u32 *outtot)
{
    u32 base = sFiles[sFileCount - 1].romofs + 16;
    u32 o, n = 0, total = 0;

    for (o = ROMDATA_IMAGETABLE_OFS; o + stride <= sCdataSize && n < PORT_TEXTURES_MAX - 1; o += stride, n++) {
        u32 size = portBe32(sCdata + o) & mask;
        if (size == 0xFFFFu) {
            *outn = n;
            *outtot = total;
            return n >= 100 && base + total <= sRomSize;
        }
        if (size > sRomSize) {
            return 0; /* a single entry larger than the whole cart: wrong stride */
        }
        total += size;
        if (base + total > sRomSize) {
            return 0; /* the bank ran off the end: wrong stride */
        }
    }
    return 0; /* no sentinel */
}

static void romdataImageTableApply(void)
{
    extern struct image_entry g_Textures[];
    u32 mask = 0x00FFFFFFu, stride = 8, w;
    u32 o, n = 0, total = 0, differ = 0, i;
    u32 codeStride = 0, tn, tt;

    sTextureCount = 0;   /* until this cart's table parses (a soft reset re-runs this) */
    if (sCdataSize < ROMDATA_IMAGETABLE_OFS + 8) {
        return;
    }
    /* the walker's constants, IF the code still sits where stock has it -
     * used only as a hint and a log; the fit test below is authoritative */
    w = portBe32(sRom + ROMDATA_CODE_LUI_MASK);
    if ((w >> 16) == 0x3C01u && portBe32(sRom + ROMDATA_CODE_ORI_MASK) == 0x3421FFFFu) {
        w = ((w & 0xFFFFu) << 16) | 0xFFFFu;
        if (w == 0xFFFFFFu || w == 0x7FFFFFu) {
            /* pair with the stride instruction */
            u32 sw = portBe32(sRom + ROMDATA_CODE_STRIDE);
            if ((sw >> 16) == 0x2442u && ((sw & 0xFFFFu) == 4 || (sw & 0xFFFFu) == 8)) {
                codeStride = sw & 0xFFFFu;
            }
        }
    }

    /* Decide the format by what actually fits the ROM. Prefer the format
     * the code hinted at when it fits; else try stock (8-byte, 24-bit)
     * then the setup-editor expanded form (4-byte, 23-bit). */
    if (codeStride == 4 && romdataTexTableFits(4, 0x7FFFFFu, &tn, &tt)) {
        stride = 4; mask = 0x7FFFFFu;
    } else if (codeStride == 8 && romdataTexTableFits(8, 0x00FFFFFFu, &tn, &tt)) {
        stride = 8; mask = 0x00FFFFFFu;
    } else if (romdataTexTableFits(8, 0x00FFFFFFu, &tn, &tt)) {
        stride = 8; mask = 0x00FFFFFFu;
    } else if (romdataTexTableFits(4, 0x7FFFFFu, &tn, &tt)) {
        stride = 4; mask = 0x7FFFFFu;
    } else {
        portConLogf("ge: romdata: texture table at cdata+0x%X does not fit the ROM at either stride (code hint %u) - compiled-in table kept; textures may be wrong\n",
                ROMDATA_IMAGETABLE_OFS, codeStride);
        return;
    }

    for (o = ROMDATA_IMAGETABLE_OFS; o + stride <= sCdataSize && n < PORT_TEXTURES_MAX - 1; o += stride, n++) {
        u32 w0 = portBe32(sCdata + o);
        u32 w1 = (stride == 8) ? portBe32(sCdata + o + 4) : 0;
        u32 size = w0 & mask;
        if (size == 0xFFFFu) {
            break; /* the sentinel */
        }
        if (n < PORT_TEXTURES_MAX && g_Textures[n].dataoffset != size) {
            differ++;
        }
        g_Textures[n].hitSound = (w0 >> 28) & 0xF;
        g_Textures[n].hitTexture = (w0 >> 24) & 0xF;
        g_Textures[n].dataoffset = size;
        g_Textures[n].flag3 = (w1 >> 28) & 0xF;
        g_Textures[n].flag4 = (w1 >> 24) & 0xF;
        g_Textures[n].flag5 = (w1 >> 20) & 0xF;
        g_Textures[n].flag6 = (w1 >> 16) & 0xF;
        total += size;
    }
    if (n < 100 || o + stride > sCdataSize) {
        portConLogf("ge: romdata: texture table at cdata+0x%X did not parse (%u entries, stride %u) - compiled-in table kept\n",
                ROMDATA_IMAGETABLE_OFS, n, stride);
        return;
    }
    sTextureCount = n;
    /* the sentinel, and anything past it */
    for (i = n; i < PORT_TEXTURES_MAX; i++) {
        g_Textures[i].hitSound = 0;
        g_Textures[i].hitTexture = 0;
        g_Textures[i].dataoffset = (i == n) ? 0xFFFFu : 0;
        g_Textures[i].flag3 = g_Textures[i].flag4 = g_Textures[i].flag5 = g_Textures[i].flag6 = 0;
    }

    /* the bank starts right after the last file (the 16-byte ob_end) */
    sImagesBase = sFiles[sFileCount - 1].romofs + 16;
    sImagesSize = total;
    if (sImagesBase + total > sRomSize) {
        portConLogf("ge: romdata: image bank 0x%X + %u bytes runs past the %u-byte image - textures will be garbage\n",
                sImagesBase, total, sRomSize);
    }
    portConLogf("ge: romdata: texture table: %u entries (%u-byte, size mask 0x%X, code hint %s), %s the compiled-in table; image bank at 0x%X, %u bytes%s\n",
            n, stride, mask, codeStride == stride ? "agrees" : (codeStride ? "DISAGREES - code moved?" : "none"),
            differ ? "DIFFERS from" : "identical to", sImagesBase, total,
            sImagesBase == 0x8F7DF0u && total == 0x2EEF18u ? " (stock)" : " (mod layout - the compiled-in image bank is NOT usable for this ROM)");
}

/* ==== accessors ======================================================== */

s32 romdataLoaded(void)
{
    return sLoaded;
}

/* how many texture numbers this cart's table has (stock 3001 = NUM_TEXTURES;
 * Tournament Edition 3418): texSelect takes an index below it for a texture
 * NUMBER to load, anything else for an already-loaded pointer. 0 = the
 * compiled table is in use (the caller keeps NUM_TEXTURES). */
u32 romdataTextureCount(void)
{
    return sTextureCount;
}

/* the inflated data segment ("21990 cdata"): compiled tables the ROM carries
 * but no directory lists (fog/environment, model headers, ...) live here at
 * their N64 RAM offset minus ROMDATA_CDATA_VADDR. NULL until a ROM is loaded. */
const u8 *romdataCdata(u32 *size)
{
    if (size != NULL) {
        *size = sLoaded ? sCdataSize : 0;
    }
    return sLoaded ? sCdata : NULL;
}

u32 romdataCdataVaddr(void)
{
    return ROMDATA_CDATA_VADDR;
}


const u8 *romdataRom(u32 *size)
{
    if (size != NULL) {
        *size = sRomSize;
    }
    return sRom;
}

s32 romdataFileCount(void)
{
    return sFileCount;
}

const struct romfile *romdataFile(s32 index)
{
    return (index >= 0 && index < sFileCount) ? &sFiles[index] : NULL;
}

s32 romdataFileIndex(const char *name)
{
    s32 i;
    for (i = 1; i < sFileCount; i++) {
        if (strcmp(sFiles[i].name, name) == 0) {
            return i;
        }
    }
    return -1;
}

const u8 *romdataSeg(const char *name, u32 *size)
{
    size_t i;
    if (sRom == NULL) {
        return NULL;
    }
    if (sImagesBase != 0 && strcmp(name, "images") == 0) {
        /* the bank as the file table places it, not the stock offset */
        if (size != NULL) {
            *size = sImagesSize;
        }
        return (sImagesBase <= sRomSize && sImagesSize <= sRomSize - sImagesBase) ? sRom + sImagesBase : NULL;
    }
    for (i = 0; i < sizeof(sSegs) / sizeof(sSegs[0]); i++) {
        if (strcmp(sSegs[i].name, name) == 0 && sSegs[i].romofs <= sRomSize && sSegs[i].size <= sRomSize - sSegs[i].romofs) {
            if (size != NULL) {
                *size = sSegs[i].size;
            }
            return sRom + sSegs[i].romofs;
        }
    }
    return NULL;
}

/* ==== boot ============================================================= */

/* Why the candidate files were refused, for the missing-ROM message box: wrong
 * cart, ROM still inside a .zip, or no ROM at all. Files like Data's own
 * README.txt, desktop.ini and Thumbs.db don't count as ROM attempts. */
static int sRefusedCarts;    /* N64 images, or cart-sized files, that were refused */
static int sRefusedArchives; /* a .zip/.7z/.rar/.gz: the ROM was never extracted */

static void romdataNoteRefusal(const char *path)
{
    u8 m[4];
    long len = 0;

    if (romdataPeekMagic(path, m, 4, &len) != 4) {
        return;
    }
    if ((m[0] == 0x50 && m[1] == 0x4B && m[2] == 0x03 && m[3] == 0x04)     /* zip */
        || (m[0] == 0x37 && m[1] == 0x7A && m[2] == 0xBC && m[3] == 0xAF)  /* 7z */
        || (m[0] == 0x52 && m[1] == 0x61 && m[2] == 0x72 && m[3] == 0x21)  /* rar */
        || (m[0] == 0x1F && m[1] == 0x8B)) {                               /* gzip */
        sRefusedArchives++;
    } else if (romdataDetectOrder(m) != ORDER_UNKNOWN || len >= (long) (ROMDATA_ROM_SIZE / 2)) {
        sRefusedCarts++;
    }
}

static void romdataServe(void);
static int romdataLoadCart(void);
static void romdataFinishLoad(void);
/* video.c: the no-ROM file dialog (1 = a path in out). This weak default is the
 * headless build's: no dialog, the plain exit below. */
__attribute__((weak)) s32 portRomPickFile(char *out, s32 outlen)
{
    (void) out;
    (void) outlen;
    return 0;
}

/* a pick made before midas.ini existed: video.c writes it once the fresh ini is
 * created (writing it here would make videoLoadConfig miss the fresh install) */
static char sPendingIniRom[1200];

const char *romdataPendingIniRom(void)
{
    return sPendingIniRom[0] != '\0' ? sPendingIniRom : NULL;
}

/* a picked ROM loaded: remember it as [data] rom= so the next boot finds it there */
static void romdataRememberPick(const char *path)
{
    const char *keys[1] = { "rom" };
    const char *vals[1];
    FILE *f = portRootFopen("midas.ini", "r");

    if (f == NULL) {
        snprintf(sPendingIniRom, sizeof(sPendingIniRom), "%s", path);
        portConLogf("ge: romdata: no midas.ini yet - [data] rom=%s is written with the fresh ini\n", path);
        return;
    }
    fclose(f);
    vals[0] = path;
    if (portIniWriteStrs("[data]", keys, vals, 1)) {
        snprintf(sIniRom, sizeof(sIniRom), "%s", path);
        portConLogf("ge: romdata: remembered as midas.ini [data] rom=%s\n", path);
    } else {
        portConLogf("ge: romdata: midas.ini not written (GE_WINDOW/GE_NOINISAVE or no ini) - the pick is for this run only\n");
    }
}

s32 romdataInit(int argc, char **argv)
{
    const char *e;
    const char *argvrom = NULL;
    const char *flagrom = NULL;
    int i;

    e = getenv("GE_ROMDBG");
    sDebug = (e != NULL && e[0] != '\0' && e[0] != '0');
#ifdef _WIN32
    portExitArm(); /* first atexit handler = the last to run */
#endif

    romdataEnsureDir(ROMDATA_DATA_DIR);
    romdataReadIni();

    e = getenv("GE_ROMDATA");
    if (e != NULL && e[0] == '0') {
#ifdef GE_ROMDATA_FALLBACK
        portConLogf("ge: romdata: disabled (GE_ROMDATA=0) - compiled-in assets\n");
        return 0;
#else
        portConLogf("ge: romdata: GE_ROMDATA=0 ignored - this build has no compiled-in copies (GE_ROMDATA_FALLBACK=OFF)\n");
#endif
    }

    for (i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--rom-file") == 0 && i + 1 < argc) {
            flagrom = argv[++i];
        } else if (strncmp(argv[i], "--rom-file=", 11) == 0) {
            flagrom = argv[i] + 11;
        } else if (i == 1 && argv[i][0] != '-') {
            argvrom = argv[i]; /* Explorer drop: the dropped file's full path */
        }
    }

    if (argvrom != NULL) {
        if (romdataTryLoad(argvrom, ROMSRC_ARGV, 0)) goto done;
        romdataNoteRefusal(argvrom);
    }
    if (flagrom != NULL) {
        if (romdataTryLoad(flagrom, ROMSRC_ARGFLAG, 0)) goto done;
        romdataNoteRefusal(flagrom);
    }
    e = getenv("GE_ROM");
    if (e != NULL && e[0] != '\0') {
        if (romdataTryLoad(e, ROMSRC_ENV, 0)) goto done;
        romdataNoteRefusal(e);
    }
    if (romdataLoadCart()) goto done;

    {   /* nothing found: let the player pick the cart in a native file dialog
         * (video.c; never under the harness, GE_NOINPUT or without a display).
         * A refused pick says why and asks again; cancel is the exit below. */
        char p[1200];
        while (portRomPickFile(p, (s32) sizeof(p))) {
            if (romdataTryLoad(p, ROMSRC_DIALOG, 0)) {
                romdataRememberPick(p);
                goto done;
            }
            romdataNoteRefusal(p);
            portShowErrorBox("GoldenEye 007",
                             "That file is not a stock GoldenEye 007 (U) cart image "
                             "(a modded ROM, another region, a bad dump, or not a ROM).\n\n"
                             "Pick a .z64, .v64 or .n64 file of the US cart, or cancel to quit.");
        }
    }
    portConLogf("ge: romdata: NO ROM - tried argv[1], --rom-file, GE_ROM, midas.ini [data] rom=, %s, baserom.u.z64\n",
            portRootPath(ROMDATA_DATA_DIR));
#ifdef GE_ROMDATA_FALLBACK
    portConLogf("ge: romdata: put your GoldenEye 007 (U) cart image (.z64/.v64/.n64) in %s or drop it onto the exe; running on the compiled-in assets\n",
            portRootPath(ROMDATA_DATA_DIR));
    return 0;
#else
    {
        /* Show a message box, since someone who double-clicked the exe never
         * sees the console; an empty folder and a folder of refused files get
         * different messages. Only real attempts count (N64 images or
         * cart-sized files), and a packed ROM is named as such so a README or
         * .zip is never called "a modded ROM". */
        char msg[1700];
        const char *dir = portRootPath(ROMDATA_DATA_DIR);

        if (sRefusedCarts > 0) {
            snprintf(msg, sizeof(msg),
                     "No usable GoldenEye 007 ROM found in ./%s.\n\n"
                     "%d cart image(s) were found, but none of them is a stock GoldenEye 007 (U) cart: "
                     "a modded ROM, another region, or a bad dump.\n"
                     "Please provide your ROM into this folder and try again.\n\n"
                     "Looked in:\n%s",
                     ROMDATA_DATA_DIR, sRefusedCarts, dir);
        } else if (sRefusedArchives > 0) {
            snprintf(msg, sizeof(msg),
                     "No GoldenEye 007 ROM found in ./%s.\n\n"
                     "The ROM is still packed in an archive (.zip/.7z/...). "
                     "Extract the .z64, .v64 or .n64 file from it into this folder and try again.\n\n"
                     "Looked in:\n%s",
                     ROMDATA_DATA_DIR, dir);
        } else {
            snprintf(msg, sizeof(msg),
                     "No GoldenEye 007 ROM found in ./%s.\n"
                     "Please provide your ROM into this folder and try again.\n\n"
                     "Looked in:\n%s\n\n"
                     "The ROM may be .z64, .v64 or .n64. You can also drag one onto the game.",
                     ROMDATA_DATA_DIR, dir);
        }
        portConLogf("ge: romdata: %s\n", msg);
        fflush(stderr);
        portShowErrorBox("GoldenEye 007", msg);
        exit(3);
    }
#endif

done:
    romdataFinishLoad();
    return 1;
}

/* The stock cart, from [data] rom=, ./Data or the dev baserom. Boot tries argv[1] /
 * --rom-file / GE_ROM before this. */
static int romdataLoadCart(void)
{
    int i;

    if (sIniRom[0] != '\0') {
        char p[1200];
        romdataResolve(p, sizeof(p), sIniRom);
        if (romdataTryLoad(p, ROMSRC_INI, 0)) return 1;
        romdataNoteRefusal(p);
    }
    {
        static char names[ROMDATA_LIST_MAX][256];
        char datadir[1200];
        int n;
        snprintf(datadir, sizeof(datadir), "%s", portRootPath(ROMDATA_DATA_DIR));
        n = romdataListDir(datadir, 0, names, ROMDATA_LIST_MAX);
        for (i = 0; i < n; i++) {
            char p[1500];
            snprintf(p, sizeof(p), "%s" PATHSEP "%s", datadir, names[i]);
            if (romdataTryLoad(p, ROMSRC_DATADIR, 1)) return 1;
            romdataNoteRefusal(p); /* an EMPTY folder, a packed ROM and the
                                    * WRONG rom are different mistakes and get
                                    * different words */
        }
        if (n == 0) {
            portConLogf("ge: romdata: %s is empty\n", datadir);
        }
    }
    {
        char p[1200];
        snprintf(p, sizeof(p), "%s", portRootPath("baserom.u.z64"));
        if (romdataIsFile(p) && romdataTryLoad(p, ROMSRC_LEGACY, 0)) return 1;
        snprintf(p, sizeof(p), "%s", portRootPath(".." PATHSEP "baserom.u.z64"));
        if (romdataIsFile(p) && romdataTryLoad(p, ROMSRC_LEGACY, 0)) return 1;
    }
    return 0;
}

/* After the cart loaded: locate its segments, and serve it into the game's globals. */
static void romdataFinishLoad(void)
{
    romdataAudioLocate();
    romdataAnimLocate();
    romdataSegsLocate();
    romdataCheckSegs(sRomSize);
    sLoaded = 1;
    romdataServe();
#ifdef GE_ROMDATA_FALLBACK
    portConLogf("ge: romdata: loaded; all asset classes served from the ROM (Phases A-F); compiled-in copies kept for the GE_ROMDATA=0 fallback\n");
#else
    portConLogf("ge: romdata: loaded; all asset classes served from the ROM (Phases A-F); no compiled-in copies (GE_ROMDATA_FALLBACK=OFF)\n");
#endif
}

/* SOFT RESET, same cart (docs/port/soft-reset.md): the game globals were just
 * put back to their boot values, which un-serves everything romdataServe
 * wrote into them; the cart itself (sRom, cdata, the located segments) is
 * romdata's own and still loaded, so serve it again. */
void romdataReserve(void)
{
    if (sLoaded) {
        romdataServe();
    }
}

/* Everything that copies THIS cart into the game's compiled-in globals. Run
 * once by romdataInit and again by every soft reset - so nothing in here may
 * be once-only or convert a buffer in place. */
static void romdataServe(void)
{
    /* the texture directory + bank base from THIS cart (mods move both),
     * before Phase B points the images consumer at the bank */
    romdataImageTableApply();
    /* images, music, ramrom and gunbarrel are read from the cart */
    portRomdataSegsApply();
    /* the fog / environment tables (bgfog.c fog_tables / fog_tables2) are a
     * compiled data table the cart carries in cdata but no directory lists;
     * convert this ROM's copy over the compiled one so a mod's custom fog,
     * sky and water import */
    {
        extern void portFogServeFromRom(void);
        portFogServeFromRom();
    }
    /* the weapon tables (gun.c: 45 WeaponStats, gun records, ammo limits)
     * - the same kind of cdata table, through the generic field-map
     * server in romdata_cdata.c (§12e); more tables hang off that */
    {
        extern void portGunServeFromRom(void);
        portGunServeFromRom();
    }
    /* the cast parade's character list (front.c): body/head/text INDEXES,
     * so a cart that renumbered its records needs its own copy
     * (docs/port/mod-table-indexes.md) */
    {
        extern void portIntroTableServeFromRom(void);
        portIntroTableServeFromRom();
    }
    /* every other listed cdata table (MP weapon sets, level info, damage /
     * explosion types, ...): romdata_tables.c walks the generated list */
    {
        extern void portCdataTablesServeFromRom(void);
        portCdataTablesServeFromRom();
    }
    {
        extern void portCheatLayoutFromCart(void);
        extern void portMoveBondFromCart(void);
        portCheatLayoutFromCart();   /* front.c: Rare's cheat list as this cart's code lays it out (its constant edits) */
        portMoveBondFromCart();      /* bondview2.c: MoveBond's constant edits (logged; read at their sites) */
    }
    /* the monitor screens' scripts (propobj.c): this cart's, from its data
     * segment, wherever its monitorSetImageByNum says they are */
    {
        extern void portMonAnimServeFromRom(void);
        portMonAnimServeFromRom();
    }
    /* constants and small dispatch tables this cart's code holds, read off
     * its code words (cartconst.c, docs/port/cart-code.md Part 3) */
    {
        extern void portCartConstServe(void);
        portCartConstServe();
    }
    /* Phase C: animation + fonts are filled from the ROM by their own
     * builders (animdata.c, segments.c portFontBuildSegments) when they
     * run; text banks are served through the file table (romdataFilesApply
     * from obInit, later in boot) */
}

