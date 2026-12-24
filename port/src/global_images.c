/**
 * global_images.c - the global image table's sImageTableEntry records from
 * THIS cart (docs/port/mod-table-indexes.md Round 5).
 *
 * texReset romCopies the Globalimagetable segment (VMA 0x02000000, 0x1400
 * bytes on stock: 17 texture-load display lists, then 196 twelve-byte
 * sImageTableEntry records) and points 32 globals - genericimage,
 * ammo9mmimage, crosshairimage, monitorimages, ... - at offsets inside it.
 * The port compiles the records in (assets/oddtextures.c), so a mod's edits
 * never arrived: Goldfinger re-cut 23 of them (its 9mm ammo icon is 4x13,
 * stock 5x12, and the icon decoded at the wrong size drew half garbage).
 *
 * portGlobalImagesServe() (texReset, right after the compiled records are
 * put back to their pristine bytes) copies the cart's records over the
 * compiled arrays, each array from the offset THIS cart's texReset builds
 * for it (the lui/addiu pairs at 7F0CC024.., stock values = the compiled
 * layout), so a cart that moved an array is read where it put it. Because
 * it runs on every texReset from whatever cart is loaded, a soft reset or a
 * mod switch needs nothing more: the stock cart serves the stock bytes.
 *
 * Record (N64, big-endian, no bitfields - bondtypes.h sImageTableEntry):
 *   +0 u32 index, +4 u8 width, +5 height, +6 level, +7 format, +8 depth,
 *   +9 flagsS, +10 flagsT, +11 pad
 *
 * An array is kept compiled when its pair does not decode, points outside
 * the cart's table, or any record fails a sanity test (texture number
 * outside this cart's directory, width or height 0, format > 4, depth > 3).
 *
 * The 17 display lists are NOT served: they are Gfx commands the port runs
 * natively from oddtextures.c, and none of Murk's 347 carts changes one
 * byte of them (census 2026-11-09, scratchpad img_census.py).
 *
 * ONE CONTIGUOUS TABLE (mod-table-indexes.md Round 6). On N64 the arrays are
 * offsets into one copied segment, so an index past an array's end reads on
 * into the next array: Gasworks / Hill Base name monitor images 50-60 (the
 * skywater / mainfolder / mpradar / mpcharsel records), the Compilation Pack
 * has 61 monitor records, Spy / TND64 / Mario add MP character photos. So
 * every record of the cart's table after the display lists is copied into
 * sGimgTable (big-endian -> host, the N64 record grid from GIMG_DL_LEN) and
 * portGlobalImagesPoint() - texReset, after it set the pointers to the
 * compiled arrays - points each served array INTO that copy. An array that
 * does not decode, fails the sanity test or sits off the record grid keeps
 * its compiled copy, with the cart's records copied into it as before.
 * portMonitorImageCount() / portMpCharPhotoRecords() give the consumers the
 * cart's bound: records from the array's start to the end of the table.
 * Stock: the copy holds exactly the compiled bytes (196 records).
 */
#include <ultra64.h>
#include "port_textures.h"
#include "port_util.h"
#include <string.h>
#include <stdlib.h>
#include "bondtypes.h"

extern const u8 *romdataRom(u32 *size);
extern u32 romdataCodeLuiAddiu(u32 luiVaddr, u32 addiuVaddr, int *ok);
extern u32 romdataTextureCount(void);
extern s32 romdataCdataEnabled(void);
extern void portConLogf(const char *fmt, ...);

extern sImageTableEntry s_genericimage[], s_impactimages[], s_explosion_smokeimages[], s_scattered_explosions[],
    s_flareimage1[], s_flareimage2[], s_flareimage3[], s_flareimage4[], s_flareimage5[],
    s_ammo9mmimage[], s_rifleammoimage[], s_shotgunammoimage[], s_knifeammoimage[], s_glammoimage[],
    s_rocketammoimage[], s_genericmineammoimage[], s_grenadeammoimage[], s_magnumammoimage[],
    s_goldengunammoimage[], s_remotemineammoimage[], s_timedmineammoimage[], s_proxmineammoimage[],
    s_tankammoimage[], s_crosshairimage[], s_betacrosshairimage[], s_glassoverlayimage[], s_monitorimages[],
    s_skywaterimages[], s_mainfolderimages[], s_mpradarimages[], s_mpcharselimages[], s_mpstageselimages[];

#define GIMG_SEG       0x02000000u
#define GIMG_STOCK_LEN 0x1400u
#define GIMG_DL_LEN    0xAC8u      /* the 17 display lists */
#define GIMG_MAX_LEN   0x10000u    /* sane bound on a cart's table */
#define GIMG_REC       12u

/* each array: host records, count, stock offset, and texReset's lui/addiu
 * pair that builds its address (stock values = the stock offsets) */
static const struct {
    sImageTableEntry *host;
    u32 count, stockOfs, lui, addiu;
    const char *name;
} sArrays[] = {
    { s_genericimage,           1, 0x0AC8, 0x7F0CC024, 0x7F0CC02C, "generic" },
    { s_impactimages,          20, 0x0AD4, 0x7F0CC03C, 0x7F0CC044, "impact" },
    { s_explosion_smokeimages,  6, 0x0BC4, 0x7F0CC054, 0x7F0CC064, "smoke" },
    { s_scattered_explosions,   5, 0x0C0C, 0x7F0CC058, 0x7F0CC068, "scattered" },
    { s_flareimage1,            1, 0x0C48, 0x7F0CC06C, 0x7F0CC080, "flare1" },
    { s_flareimage2,            1, 0x0C54, 0x7F0CC094, 0x7F0CC09C, "flare2" },
    { s_flareimage3,            1, 0x0C60, 0x7F0CC0A8, 0x7F0CC0B0, "flare3" },
    { s_flareimage4,            1, 0x0C6C, 0x7F0CC0BC, 0x7F0CC0C4, "flare4" },
    { s_flareimage5,            1, 0x0C78, 0x7F0CC0D0, 0x7F0CC0D8, "flare5" },
    { s_ammo9mmimage,           1, 0x0C84, 0x7F0CC0E4, 0x7F0CC0EC, "9mm" },
    { s_rifleammoimage,         1, 0x0C90, 0x7F0CC0F8, 0x7F0CC100, "rifle" },
    { s_shotgunammoimage,       1, 0x0C9C, 0x7F0CC10C, 0x7F0CC114, "shotgun" },
    { s_knifeammoimage,         1, 0x0CA8, 0x7F0CC120, 0x7F0CC128, "knife" },
    { s_glammoimage,            1, 0x0CB4, 0x7F0CC134, 0x7F0CC13C, "glaunch" },
    { s_rocketammoimage,        1, 0x0CC0, 0x7F0CC148, 0x7F0CC150, "rocket" },
    { s_genericmineammoimage,   1, 0x0CCC, 0x7F0CC15C, 0x7F0CC164, "mine" },
    { s_grenadeammoimage,       1, 0x0CD8, 0x7F0CC170, 0x7F0CC178, "grenade" },
    { s_magnumammoimage,        1, 0x0CE4, 0x7F0CC184, 0x7F0CC18C, "magnum" },
    { s_goldengunammoimage,     1, 0x0CF0, 0x7F0CC198, 0x7F0CC1A0, "goldengun" },
    { s_remotemineammoimage,    1, 0x0CFC, 0x7F0CC1AC, 0x7F0CC1B4, "remotemine" },
    { s_timedmineammoimage,     1, 0x0D08, 0x7F0CC1C0, 0x7F0CC1C8, "timedmine" },
    { s_proxmineammoimage,      1, 0x0D14, 0x7F0CC1D4, 0x7F0CC1DC, "proxmine" },
    { s_tankammoimage,          1, 0x0D20, 0x7F0CC1E8, 0x7F0CC1F0, "tank" },
    { s_crosshairimage,         1, 0x0D2C, 0x7F0CC1FC, 0x7F0CC204, "crosshair" },
    { s_betacrosshairimage,     1, 0x0D38, 0x7F0CC210, 0x7F0CC218, "betacrosshair" },
    { s_glassoverlayimage,      2, 0x0D44, 0x7F0CC224, 0x7F0CC22C, "glass" },
    { s_monitorimages,         50, 0x0D5C, 0x7F0CC238, 0x7F0CC240, "monitor" },
    { s_skywaterimages,         3, 0x0FB4, 0x7F0CC24C, 0x7F0CC254, "skywater" },
    { s_mainfolderimages,       6, 0x0FD8, 0x7F0CC260, 0x7F0CC268, "mainfolder" },
    { s_mpradarimages,          1, 0x1020, 0x7F0CC274, 0x7F0CC27C, "mpradar" },
    { s_mpcharselimages,       64, 0x102C, 0x7F0CC288, 0x7F0CC290, "mpcharsel" },
    { s_mpstageselimages,      17, 0x132C, 0x7F0CC29C, 0x7F0CC2A4, "mpstagesel" },
};
#define GIMG_ARRAYS (sizeof(sArrays) / sizeof(sArrays[0]))

/* where each array sits in THIS cart's table (portGlobalImageAt) */
static u32 sCartOfs[GIMG_ARRAYS];
static u8 sCartOfsSet;

/* the cart's records after the display lists, one contiguous host copy (a
 * static array: the port keeps image pointers in 32 bits, like the compiled
 * arrays and the served monitor scripts) */
#define GIMG_TABLE_MAX ((GIMG_MAX_LEN - GIMG_DL_LEN) / GIMG_REC)
static sImageTableEntry sGimgTable[GIMG_TABLE_MAX];
static u32 sGimgRecs;                 /* records in sGimgTable; 0 = not served */
static u8 sInTable[GIMG_ARRAYS];      /* the array is pointed into sGimgTable */

/* the pointer each array's consumers read (image_bank.c) */
extern sImageTableEntry *genericimage, *impactimages, *explosion_smokeimages, *scattered_explosions,
    *flareimage1, *flareimage2, *flareimage3, *flareimage4, *flareimage5,
    *ammo9mmimage, *rifleammoimage, *shotgunammoimage, *knifeammoimage, *glaunchammoimage,
    *rocketammoimage, *genericmineammoimage, *grenadeammoimage, *magnumammoimage,
    *goldengunammoimage, *remotemineammoimage, *timedmineammoimage, *proxmineammoimage,
    *tankammoimage, *crosshairimage, *betacrosshairimage, *glassoverlayimage, *monitorimages,
    *skywaterimages, *mainfolderimages, *mpradarimages, *mpcharselimages, *mpstageselimages;
static sImageTableEntry **const sPtrs[] = {
    &genericimage, &impactimages, &explosion_smokeimages, &scattered_explosions,
    &flareimage1, &flareimage2, &flareimage3, &flareimage4, &flareimage5,
    &ammo9mmimage, &rifleammoimage, &shotgunammoimage, &knifeammoimage, &glaunchammoimage,
    &rocketammoimage, &genericmineammoimage, &grenadeammoimage, &magnumammoimage,
    &goldengunammoimage, &remotemineammoimage, &timedmineammoimage, &proxmineammoimage,
    &tankammoimage, &crosshairimage, &betacrosshairimage, &glassoverlayimage, &monitorimages,
    &skywaterimages, &mainfolderimages, &mpradarimages, &mpcharselimages, &mpstageselimages,
};
_Static_assert(sizeof(sPtrs) / sizeof(sPtrs[0]) == sizeof(sArrays) / sizeof(sArrays[0]), "one pointer per array");
#define GIMG_MONITOR   26u   /* sArrays[] index of "monitor" */
#define GIMG_MPCHARSEL 30u   /* sArrays[] index of "mpcharsel" */

s32 portMonitorImageCount(void);
s32 portMpCharPhotoRecords(void);

static int gimgRecordOk(const u8 *p, u32 textures)
{
    u32 index = portBe32(p);

    return index < textures && p[4] != 0 && p[5] != 0 && p[7] <= 4 && p[8] <= 3;
}

static void gimgRecordRead(const u8 *p, sImageTableEntry *e)
{
    e->index = portBe32(p);
    e->width = p[4];
    e->height = p[5];
    e->level = p[6];
    e->format = p[7];
    e->depth = p[8];
    e->flagsS = p[9];
    e->flagsT = p[10];
    e->pad = p[11];
}

static int gimgRecordSame(const u8 *p, const sImageTableEntry *e)
{
    return portBe32(p) == e->index && p[4] == e->width && p[5] == e->height && p[6] == e->level &&
           p[7] == e->format && p[8] == e->depth && p[9] == e->flagsS && p[10] == e->flagsT && p[11] == e->pad;
}

void portGlobalImagesServe(void)
{
    static const u8 *loggedRom;
    static u32 loggedKey;
    u32 romsize = 0, start, len, textures, i, k;
    u32 served = 0, differ = 0, moved = 0, kept = 0, key;
    int ok1 = 1, ok2 = 1, ok3 = 1;
    const u8 *rom = romdataRom(&romsize);
    const u8 *t;
    char keptNames[160];
    const int dbg = getenv("GE_GIMGDBG") != NULL;   /* every record that differs, once per cart */

    keptNames[0] = '\0';
    for (i = 0; i < GIMG_ARRAYS; i++) {
        sCartOfs[i] = sArrays[i].stockOfs;
        sInTable[i] = 0;
    }
    sCartOfsSet = 1;
    sGimgRecs = 0;
    if (rom == NULL || !romdataCdataEnabled()) {
        return;
    }
    start = romdataCodeLuiAddiu(0x7F0CC000u, 0x7F0CC008u, &ok1);
    len = romdataCodeLuiAddiu(0x7F0CBFB4u, 0x7F0CBFC4u, &ok2) - romdataCodeLuiAddiu(0x7F0CBFB8u, 0x7F0CBFC0u, &ok3);
    if (!ok1 || !ok2 || !ok3 || len < GIMG_DL_LEN || len > GIMG_MAX_LEN || start >= romsize || len > romsize - start) {
        if (loggedRom != rom) {
            loggedRom = rom;
            portConLogf("ge: romdata: global images: this cart's texReset does not build its table (ROM 0x%X + 0x%X, ok %d/%d/%d) - compiled records kept\n",
                        start, len, ok1, ok2, ok3);
        }
        return;
    }
    t = rom + start;
    /* every record after the display lists, as the N64 copy holds them */
    sGimgRecs = (len - GIMG_DL_LEN) / GIMG_REC;
    for (k = 0; k < sGimgRecs; k++) {
        gimgRecordRead(t + GIMG_DL_LEN + k * GIMG_REC, &sGimgTable[k]);
    }
    textures = romdataTextureCount();
    if (textures == 0) {
        textures = 3001; /* NUM_TEXTURES: the compiled directory is in use */
    }
    for (i = 0; i < GIMG_ARRAYS; i++) {
        int ok = 1;
        u32 a = romdataCodeLuiAddiu(sArrays[i].lui, sArrays[i].addiu, &ok);
        u32 ofs = a - GIMG_SEG;

        if (!ok || a < GIMG_SEG + GIMG_DL_LEN || ofs + sArrays[i].count * GIMG_REC > len) {
            ok = 0;
        }
        for (k = 0; ok && k < sArrays[i].count; k++) {
            ok = gimgRecordOk(t + ofs + k * GIMG_REC, textures);
        }
        if (!ok) {
            kept++;
            if (strlen(keptNames) + strlen(sArrays[i].name) + 2 < sizeof(keptNames)) {
                strcat(keptNames, " ");
                strcat(keptNames, sArrays[i].name);
            }
            continue;
        }
        if (ofs != sArrays[i].stockOfs) {
            moved++;
        }
        sCartOfs[i] = ofs;
        /* on the record grid: the array is read IN the contiguous copy
         * (portGlobalImagesPoint); off it, its compiled copy takes the
         * cart's records (no index past it reaches the next array) */
        sInTable[i] = (ofs - GIMG_DL_LEN) % GIMG_REC == 0;
        for (k = 0; k < sArrays[i].count; k++) {
            const u8 *p = t + ofs + k * GIMG_REC;
            sImageTableEntry *e = &sArrays[i].host[k];

            if (!gimgRecordSame(p, e)) {
                differ++;
                if (dbg && loggedRom != rom) {
                    portConLogf("ge: romdata: global images: %s[%u] (0x%X): image %u %ux%u fmt %u/%u -> image %u %ux%u fmt %u/%u\n",
                                sArrays[i].name, k, ofs + k * GIMG_REC, e->index, e->width, e->height, e->format, e->depth,
                                portBe32(p), p[4], p[5], p[7], p[8]);
                }
            }
            if (!sInTable[i]) {
                gimgRecordRead(p, e);
            }
            served++;
        }
    }
    /* one line per cart (texReset runs every stage load) */
    key = start ^ (len << 8) ^ (differ << 16) ^ (moved << 24) ^ kept;
    if (loggedRom != rom || loggedKey != key) {
        loggedRom = rom;
        loggedKey = key;
        portConLogf("ge: romdata: global images: %u records in %u arrays from the cart (ROM 0x%X, table 0x%X bytes = %u records, "
                    "monitor images %d, MP photo records %d)%s; %u differ from the compiled ones%s%s%s\n",
                    served, (u32) GIMG_ARRAYS - kept, start, len, sGimgRecs, (int) portMonitorImageCount(),
                    (int) portMpCharPhotoRecords(), moved ? " - some arrays MOVED" : "", differ,
                    differ == 0 ? " (identical)" : " (this cart's own icons/sizes imported)",
                    kept ? "; compiled kept for:" : "", kept ? keptNames : "");
    }
}

/* texReset, after it pointed every array at its compiled copy: the served
 * arrays read the contiguous copy of the cart's table instead */
void portGlobalImagesPoint(void)
{
    u32 i;

    for (i = 0; sGimgRecs != 0 && i < GIMG_ARRAYS; i++) {
        if (sInTable[i]) {
            *sPtrs[i] = &sGimgTable[(sCartOfs[i] - GIMG_DL_LEN) / GIMG_REC];
        }
    }
}

/* records a consumer may index from array i's start: to the end of the
 * cart's table when it is read in the contiguous copy, else the compiled
 * array's own count */
static s32 gimgRecordsFrom(u32 i)
{
    if (sGimgRecs != 0 && sInTable[i]) {
        return (s32) (sGimgRecs - (sCartOfs[i] - GIMG_DL_LEN) / GIMG_REC);
    }
    return (s32) sArrays[i].count;
}

/* overrides propobj.c's weak 50: monitor images a screen script may name */
s32 portMonitorImageCount(void)
{
    return gimgRecordsFrom(GIMG_MONITOR);
}

/* MP character photo records (4 per photo, front.c) */
s32 portMpCharPhotoRecords(void)
{
    return gimgRecordsFrom(GIMG_MPCHARSEL);
}

/* the record a raw 0x0200xxxx global-image address names in THIS cart's
 * layout (ammo_related[].IconImage holds such addresses), or NULL */
sImageTableEntry *portGlobalImageAt(u32 segaddr)
{
    u32 i, ofs;

    if (segaddr < GIMG_SEG || segaddr >= GIMG_SEG + GIMG_MAX_LEN) {
        return NULL;
    }
    ofs = segaddr - GIMG_SEG;
    for (i = 0; i < GIMG_ARRAYS; i++) {
        u32 base = sCartOfsSet ? sCartOfs[i] : sArrays[i].stockOfs;
        if (ofs >= base && ofs < base + sArrays[i].count * GIMG_REC && (ofs - base) % GIMG_REC == 0) {
            return *sPtrs[i] + (ofs - base) / GIMG_REC;   /* where the consumers read it */
        }
    }
    return NULL;
}
