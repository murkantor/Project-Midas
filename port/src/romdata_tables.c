/**
 * romdata_tables.c - the serve list for compiled data tables in the ROM's
 * data segment (docs/port/romdata.md §12e).
 *
 * Every entry comes from port/generated/cdata_tables.h, which
 * scripts/port/gen_cdata_maps.py writes from the Debug objects' DWARF:
 * the N64 address of the table, the host symbol, the element size on the
 * cart and in the exe (they differ on x64 for a struct holding a pointer),
 * the count the HOST array really has, and the field map (every scalar, by
 * its cart and its host offset; host pointers untouched). Every site here
 * reads the cart at N64 offsets / stride and the exe at HOST ones - never
 * one for both (docs/port/romdata.md §12e, "x64"). romdataCdataServe()
 * does the work; this file only
 * walks the list and prints one summary line (per-table lines with
 * GE_ROMDBG=1, and always for a table whose values differ from the
 * compiled ones = a mod's edit imported).
 *
 * To serve another table: add it to TABLES in gen_cdata_maps.py, re-run
 * the script from WSL after a Debug build, rebuild. Validate on the STOCK
 * cart first - every table must log "identical".
 *
 * The weapon tables (gun.c portGunServeFromRom) are served separately,
 * because the 45 WeaponStats are reached through pointers, not a list.
 */
#include "port_util.h"
#include <ultra64.h>
#include <string.h>
#include <stdlib.h>
#include "romdata_cdata.h"
#include "../generated/cdata_tables.h"

extern void portConLogf(const char *fmt, ...);

void portCdataViaServeFromRom(void);

struct cdataTable {
    const char *name;
    u32 vaddr;
    void *host;
    u32 elemSize;   /* on the cart (N64 layout) */
    u32 hostSize;   /* in the exe: sizeof the host element */
    u32 count;
    const struct cdataField *map;
    u32 nmap;
};

#define CDATA_X(desc, vaddr, sym, esz, hsz, cnt, map) { desc, vaddr, sym, esz, hsz, cnt, map, (u32) (sizeof(map) / sizeof(map[0])) },
static const struct cdataTable sTables[] = {
    CDATA_TABLE_LIST(CDATA_X)
};
#undef CDATA_X

/* WHERE THIS CART KEEPS A TABLE. A mod can move a table - Goldfinger puts
 * the character/prop records and head-hat offsets in the expansion pak
 * (0x80700FC0 / 0x8070B400 / 0x80703000) - and patches the code that finds
 * it. The generator recorded, per table, the stock code's lui/addiu pair
 * that builds its address (CDATA_SITE_LIST); decoded on THIS cart it gives
 * the table's real address, read through the data segment or the expansion
 * RAM image (romdata.c romdataExpRamBuild). A pair that no longer decodes
 * means the code was rewritten: 0 = do not serve (the compiled table stays,
 * rather than importing bytes the cart no longer uses from there). A table
 * with no recorded site is served from its stock address, as before. */
struct cdataSite {
    const void *host;
    u32 stock, lui, addiu;
};
#define CDATA_S(sym, vaddr, lui, addiu) { sym, vaddr, lui, addiu },
static const struct cdataSite sSites[] = {
    CDATA_SITE_LIST(CDATA_S)
};
#undef CDATA_S

/* the HOST offset of the member at N64 offset `n64off` in a generated
 * field / pointer list (cdatamap_* / cdataptrs_*), or 0xFFFFFFFF */
#define CDATA_NOFF 0xFFFFFFFFu
static u32 cdataHostOff(const struct cdataField *list, u32 n, u32 n64off, u32 width)
{
    u32 i;
    for (i = 0; i < n; i++) {
        if (list[i].off == n64off && list[i].width == width) {
            return list[i].hoff;
        }
    }
    return CDATA_NOFF;
}
#define CDATA_N(list) ((u32) (sizeof(list) / sizeof(list[0])))

static u32 cdataCartAddr(const char *name, const void *host, u32 stock)
{
    extern u32 romdataCodeLuiAddiu(u32 luiVaddr, u32 addiuVaddr, int *ok);
    u32 i, a;
    int ok = 1;

    for (i = 0; i < sizeof(sSites) / sizeof(sSites[0]); i++) {
        if (sSites[i].host != host) {
            continue;
        }
        a = romdataCodeLuiAddiu(sSites[i].lui, sSites[i].addiu, &ok);
        if (!ok) {
            portConLogf("ge: romdata: cdata: %s: this cart's code no longer builds its address at %08X (rewritten) - compiled table kept\n",
                        name, sSites[i].lui);
            return 0;
        }
        if (a != stock) {
            portConLogf("ge: romdata: cdata: %s moved on this cart: %08X -> %08X (the code's reference at %08X)\n", name, stock, a, sSites[i].lui);
        }
        return a;
    }
    return stock;
}

/* RECORD TABLES A MOD CAN GROW (Goldfinger: 126 characters, 416 props; the
 * PC arrays are PORT_CHR/PROP_RECORDS_CAP long, chrobjdata.h). The cart's
 * record count is its table walked to the first NULL header pointer; the
 * records past the compiled ones get a zeroed host ModelFileHeader here, so
 * the header pass (portCdataViaServeFromRom) fills its counts and skeleton
 * and the filename pass names its file. The last array slot always stays
 * the all-zero terminator. Returns how many records to serve. */
#define RECORD_HDR_SIZE CDATA_HOSTSIZE_ModelFileHeader /* the HOST ModelFileHeader (32 B; 56 on x64) */

/* from a static pool in the exe, NOT the heap: a heap block can sit
 * below 0x10000000, where PORT_IS_HOST_ADDR (and fast3d's seg_addr)
 * read the word as an N64 segment address (Goldfinger's first new
 * head header landed at 0x0498B9B0 and its load went wrong) */
static u8 sNewHeaders[(256 + 512)][RECORD_HDR_SIZE];
static u32 sNewHeaderCount;
void portCartSkeletonReset(void);   /* cart_skeleton.c */

/* SOFT RESET: the tables that pointed at these slots were put back to their
 * compiled values, so the next serve hands the slots out from the start */
void portCdataTablesSoftReset(void)
{
    sNewHeaderCount = 0;
    portCartSkeletonReset();  /* the skeletons built from the last cart (cart_skeleton.c) */
}


static u32 cdataRecordCount(const struct cdataTable *t, u32 va)
{
    u32 compiled = 0, cart = 0, j, added = 0;

    if (t->host != (void *) c_item_entries && t->host != (void *) PitemZ_entries) {
        return t->count;
    }
    /* the header pointer is +0 on both sides (cdataptrs_*ModelFileRecord) */
    while (compiled + 1 < t->count && *(void **) ((u8 *) t->host + compiled * t->hostSize) != NULL) {
        compiled++;
    }
    while (cart + 1 < t->count && romdataCdataReadU32(va + cart * t->elemSize) != 0) {
        cart++;
    }
    for (j = compiled; j < cart; j++) {
        void *h;   /* a slot of sNewHeaders (above) */
        if (sNewHeaderCount >= sizeof(sNewHeaders) / sizeof(sNewHeaders[0])) {
            cart = j;
            break;
        }
        h = sNewHeaders[sNewHeaderCount++];
        memcpy((u8 *) t->host + j * t->hostSize, &h, sizeof(h));
        added++;
    }
    if (added) {
        portConLogf("ge: romdata: cdata: %s: this cart has %u records (compiled %u) - %u added\n", t->name, cart, compiled, added);
    }
    if (cart == t->count - 1) {
        portConLogf("ge: romdata: cdata: %s: the cart's table fills the port's %u slots - any further records are not reachable\n",
                    t->name, t->count - 1);
    }
    return cart > compiled ? cart : compiled;
}

/* RETAIL-BUG FIXES THE TREE CARRIES IN ITS DATA. Serving the stock cart's
 * table verbatim would re-import the bug; a mod that changed the value
 * still wins. Rule: when the ROM holds exactly the retail value, keep the
 * compiled (fixed) one. Each entry is one u32 field: the table, the row,
 * the field's N64 offset (its host offset comes from the table's map), the
 * retail value, the fixed value. Log lines say "retail-bug fix kept". */
struct cdataFixup {
    const u8 *table;
    u32 row;
    u32 off;
    u32 retail;
    u32 fixed;
    const char *what;
};

static const struct cdataFixup sFixups[] = {
    /* 3313728b (AXDOOMER, 2026-09-07): the two AR33 rows of the Remote
     * Mines and Timed Mines MP sets use PROP_CHRKALASH (0xB8, the KF7
     * model) in retail; the tree uses PROP_CHRM16 (0xBC). propID is +0x4
     * of a 24-byte s_mp_weapon_set, rows 4 and 5. */
    { mp_weapon_set_remote_m, 4, 0x4, 0xB8, 0xBC, "Remote Mines AR33 row 4 prop" },
    { mp_weapon_set_remote_m, 5, 0x4, 0xB8, 0xBC, "Remote Mines AR33 row 5 prop" },
    { mp_weapon_set_timed_m, 4, 0x4, 0xB8, 0xBC, "Timed Mines AR33 row 4 prop" },
    { mp_weapon_set_timed_m, 5, 0x4, 0xB8, 0xBC, "Timed Mines AR33 row 5 prop" },
    /* d4a710c5 (AXDOOMER, 2026-08-14): three female MP characters use pov
     * 1.0 in retail; the tree gives them the female heights. pov is +0x8 of
     * a 12-byte MP_selectable_chars. */
    { mp_chr_setup, 15, 0x8, 0x3F800000, 0x3F68F5C3, "MP char 15 (scientist F) pov 0.91" },
    { mp_chr_setup, 21, 0x8, 0x3F800000, 0x3F666666, "MP char 21 (civilian F) pov 0.90" },
    { mp_chr_setup, 32, 0x8, 0x3F800000, 0x3F6147AE, "MP char 32 (moonraker F) pov 0.88" },
    /* a6ead7a7 (AXDOOMER, 2026-09-07): Invisibility and Tiny Bond work in
     * multiplayer - maskfield is +0xC of a 16-byte CheatInfo (24 on x64:
     * the button-list pointer), rows 9 / 13 */
    { g_CheatInfo, 9, 0xC, 0x62, 0x66, "Invisibility cheat mask (MP)" },
    { g_CheatInfo, 13, 0xC, 0x02, 0x26, "Tiny Bond cheat mask (MP)" },
};

/* HIT SOUNDS (tex.c). Each image_sound's counts index its own two arrays
 * (chr.c / chrprop.c: thing2[rand % thing2_len]) and each impact type
 * indexes g_ImpactTypes, so a cart value is clamped to what the host arrays
 * hold. The arrays are served rows themselves: their host counts come from
 * sTables. Stock clamps nothing. */
struct cdataImageSound {   /* struct image_sound (tex.h) */
    u16 *sfx;
    u8 *thing2;
    s16 sfx_len;
    s16 thing2_len;
};

static u32 cdataHostCount(const void *host)
{
    u32 i;
    for (i = 0; i < sizeof(sTables) / sizeof(sTables[0]); i++) {
        if (sTables[i].host == host) {
            return sTables[i].count;
        }
    }
    return 0;
}

static void cdataClampHitSounds(void)
{
    extern struct cdataImageSound *g_HitTypeSounds[];
    u32 i, j, clamped = 0, nimpact = cdataHostCount(g_ImpactTypes);

    if (sizeof(struct cdataImageSound) != CDATA_HOSTSIZE_image_sound) {
        return;   /* the mirror is not the host image_sound: read nothing through it */
    }
    for (i = 0; i < 13; i++) {
        struct cdataImageSound *s = g_HitTypeSounds[i];
        s32 nsfx = (s32) cdataHostCount(s->sfx), ntype = (s32) cdataHostCount(s->thing2);
        if (nsfx == 0 || ntype == 0) {
            continue;   /* not a served set */
        }
        if (s->sfx_len < 0 || s->sfx_len > nsfx) {
            s->sfx_len = (s16) nsfx;
            clamped++;
        }
        if (s->thing2_len < 0 || s->thing2_len > ntype) {
            s->thing2_len = (s16) ntype;
            clamped++;
        }
        for (j = 0; j < (u32) ntype; j++) {
            if (nimpact != 0 && s->thing2[j] >= nimpact) {
                s->thing2[j] = 0;
                clamped++;
            }
        }
    }
    if (clamped) {
        portConLogf("ge: romdata: cdata: hit sounds: %u count/type value(s) past the host arrays clamped\n", clamped);
    }
}

/* THE SHELL-CASING MODELS' FILENAMES (gun.c ejected_cartridge, 8-byte
 * records {header *, char *text}, 0-terminated). init_ejected_cartridges
 * loads each by name, and a cart that renamed the files (Tournament Edition:
 * GcaZ/GcrZ/GcbZ/GcsZ) left the compiled names pointing at nothing - the load
 * fell on other data (AV in modelPromoteNodeOffsetsToPointers). Each host
 * name is pointed at the cart's own string, as the record tables' names are;
 * the headers come across through CDATA_VIA_LIST. */
struct cdataCartridge {   /* gun.c's ejected_cartridge record: 8 bytes on the cart, 16 on x64 */
    void *header;
    const char *text;
};

static void cdataCartridgeNames(void)
{
    extern const char *romdataCdataString(u32 vaddr);
    struct cdataCartridge *rec = (struct cdataCartridge *) ejected_cartridge;
    u32 va = cdataCartAddr("cartridge models", ejected_cartridge, 0x8003246Cu), j, renamed = 0;

    if (va == 0) {
        return;
    }
    for (j = 0; j < 4; j++) {
        const char *cs = romdataCdataString(romdataCdataReadU32(va + j * 8 + 4));   /* N64 {header, text} */
        const char *hs = rec[j].text;
        if (romdataCdataReadU32(va + j * 8) == 0 || hs == NULL) {
            break;
        }
        if (cs != NULL && cs[0] != '\0' && strcmp(hs, cs) != 0) {
            rec[j].text = cs;
            renamed++;
        }
    }
    if (renamed) {
        portConLogf("ge: romdata: cdata: cartridge models: %u filename(s) taken from this cart\n", renamed);
    }
}

/* THE SETUP FILE PER LEVEL (chraidata.c setup_text_pointers, char *[levelID];
 * prop.c prefixes "mp_" after the 'U' in multiplayer). The setup loader
 * builds its address at 7F003CC4/7F003CC8 and bounds the level id with the
 * `slti at,s5,N` at 7F003CB8 (stock 0x800374E4 / 59). Tournament Edition
 * moved it to 0x80054910, extended it to 109 and named every level's setup
 * (UsetupaZ.. - stock has NULL for levels 1-8, so its MP maps on those ids
 * loaded no setup: every player on one spot, no weapons, no ammo). Each host
 * slot takes the cart's string; the count becomes port_setup_name_count. */
static void cdataSetupNames(void)
{
    extern char *setup_text_pointers[];
    extern s32 port_setup_name_count;
    extern const char *romdataCdataString(u32 vaddr);
    extern const u8 *romdataRom(u32 *size);
    const u32 cap = 128;   /* setup_text_pointers' PC length */
    u32 romsize = 0, w, n = 59, k, renamed = 0;
    const u8 *rom = romdataRom(&romsize);
    extern u32 romdataCodeLuiAddiu(u32 luiVaddr, u32 addiuVaddr, int *ok);
    int ok = 1;
    u32 va = romdataCodeLuiAddiu(0x7F003CC4u, 0x7F003CC8u, &ok);

    if (!ok || va == 0 || rom == NULL || romsize < 0x34B30u + 0x3CBCu) {
        portConLogf("ge: romdata: cdata: setup file names: this cart's setup loader no longer builds the table's address at 7F003CC4 - compiled list kept\n");
        return;
    }
    w = portBe32(rom + 0x34B30u + 0x3CB8u);
    if ((w >> 16) == 0x2AA1u && (w & 0xFFFFu) > 0 && (w & 0xFFFFu) <= cap) {
        n = w & 0xFFFFu;   /* slti at,s5,N */
    }
    for (k = 0; k < n; k++) {
        u32 p = romdataCdataReadU32(va + k * 4);
        const char *cs = p != 0 ? romdataCdataString(p) : NULL;
        if (p != 0 && (cs == NULL || cs[0] != 'U')) {
            portConLogf("ge: romdata: cdata: setup file names at %08X: slot %u is not a setup name - compiled list kept\n", va, k);
            return;
        }
    }
    for (k = 0; k < n; k++) {
        u32 p = romdataCdataReadU32(va + k * 4);
        const char *cs = p != 0 ? romdataCdataString(p) : NULL;
        if ((cs == NULL) != (setup_text_pointers[k] == NULL) || (cs != NULL && strcmp(cs, setup_text_pointers[k]) != 0)) {
            renamed++;
        }
        setup_text_pointers[k] = (char *) cs;
    }
    port_setup_name_count = (s32) n;
    if (renamed || va != 0x800374E4u || n != 59) {
        portConLogf("ge: romdata: cdata: setup file names at %08X: %u levels, %u differ from the compiled list (taken from this cart)\n", va, n, renamed);
    }
}

/* TEXT BANKS PER LEVEL. Two compiled pieces decide which L<lvl>E file a
 * level loads: langGetLangBankIndexFromStagenum (language.c, a switch -
 * stock: `addiu t6,a0,-9 / sltiu 46` and a jump table at 7F0C15E0, each case
 * `jr ra / li v0,bank`, the default a deliberate hang) and LnameX_lookuptable
 * (bank -> "LxxxE"/"LxxxJ", 0x800484D4). Tournament Edition re-pointed both:
 * levels 1-107 through a moved jump table, all to bank 4, and every bank's
 * name to "LameE" (one shared text file) - the compiled switch hung on its
 * level 3. Here the cart's function is replayed case by case into
 * port_lang_bank_of_level (a target that is not `jr ra / li v0,n` stays -1,
 * the compiled switch's), and every bank name is the cart's string. */
static void cdataLangBanks(void)
{
    extern s8 port_lang_bank_of_level[128];
    extern void *LnameX_lookuptable[45][2];
    extern const char *romdataCdataString(u32 vaddr);
    extern const u8 *romdataRom(u32 *size);
    u32 romsize = 0, k, j, mapped = 0, names = 0;
    const u8 *rom = romdataRom(&romsize);
#define CODEW(va) ((rom != NULL && 0x34B30u + ((va) - 0x7F000000u) + 4 <= romsize) ? \
    portBe32(rom + 0x34B30u + ((va) - 0x7F000000u)) : 0u)

    for (k = 0; k < 128; k++) {
        port_lang_bank_of_level[k] = -1;
    }
    {
        u32 wbase = CODEW(0x7F0C15E0u), wbound = CODEW(0x7F0C15E4u), wlui = CODEW(0x7F0C15F0u), wlw = CODEW(0x7F0C15F8u);
        /* addiu t6,a0,-K / sltiu at,t6,N / lui at,hi / lw t6,lo(at) */
        if ((wbase >> 16) == 0x248Eu && (wbound >> 16) == 0x2DC1u && (wlui >> 16) == 0x3C01u && (wlw >> 16) == 0x8C2Eu) {
            s32 base = -(s32) (s16) (wbase & 0xFFFFu);
            u32 n = wbound & 0xFFFFu;
            u32 jt = ((wlui & 0xFFFFu) << 16) + (u32) (s32) (s16) (wlw & 0xFFFFu);
            for (k = 0; k < n; k++) {
                u32 target = romdataCdataReadU32(jt + k * 4);
                s32 level = base + (s32) k;
                if (level < 0 || level >= 128 || (target >> 24) != 0x7Fu) {
                    continue;
                }
                if (CODEW(target) == 0x03E00008u && (CODEW(target + 4) >> 16) == 0x2402u) {
                    port_lang_bank_of_level[level] = (s8) (CODEW(target + 4) & 0xFFu);
                    mapped++;
                }
            }
        }
    }
#undef CODEW
    if (mapped == 0) {
        portConLogf("ge: romdata: cdata: level text banks: this cart's lookup at 7F0C15E0 is not the stock switch - compiled switch kept\n");
    }
    {
        /* every bank's filenames; a slot the cart leaves NULL stays NULL */
        const u32 va = 0x800484D4u;
        for (k = 1; k < 45; k++) {
            const char *cs = romdataCdataString(romdataCdataReadU32(va + k * 8));
            if (cs == NULL || cs[0] != 'L') {
                portConLogf("ge: romdata: cdata: text bank names at %08X: slot %u is not an L file - compiled names kept\n", va, k);
                names = 0xFFFFFFFFu;
                break;
            }
        }
        for (k = 1; names != 0xFFFFFFFFu && k < 45; k++) {
            for (j = 0; j < 2; j++) {
                const char *cs = romdataCdataString(romdataCdataReadU32(va + k * 8 + j * 4));
                if (cs != NULL && (LnameX_lookuptable[k][j] == NULL || strcmp(cs, (const char *) LnameX_lookuptable[k][j]) != 0)) {
                    LnameX_lookuptable[k][j] = (void *) cs;
                    names++;
                }
            }
        }
    }
    portConLogf("ge: romdata: cdata: level text banks: %u levels mapped by this cart's lookup; %u bank filename(s) differ from the compiled ones%s\n",
                mapped, names == 0xFFFFFFFFu ? 0u : names, (names == 0 || names == 0xFFFFFFFFu) ? "" : " (taken from this cart)");
}

/* MUSIC. Tournament Edition rewrote getmusictrack_or_randomtrack
 * (7F0D2720): the level table moved to 0x8002B310 and the random pool to
 * 0x8002B3F8 (both still read through a `lui` + `lh/addiu` on the stock
 * registers), three cheat rules were added, and the per-track volume table
 * (music.c) moved to 0x80058340 and grew to its 85 tracks + NONE. The
 * TABLES rows serve the stock addresses; here, each table is read from where
 * the cart's code points when that is somewhere else, and each rule is
 * recognised by its exact instruction words (music_0D2720.c applies them). */
static u32 cdataCodeWord(const u8 *rom, u32 romsize, u32 romofs)
{
    if (rom == NULL || romofs + 4 > romsize) {
        return 0;
    }
    return portBe32(rom + romofs);
}

/* the address a `lui r,hi` at romofs and the next I-type on base r (addiu,
 * lh, lw, ...) within 8 words build; 0 = not that shape */
static u32 cdataLuiPlusImm(const u8 *rom, u32 romsize, u32 romofs)
{
    u32 w = cdataCodeWord(rom, romsize, romofs), k;
    if ((w >> 26) != 0x0Fu) {
        return 0;
    }
    for (k = 1; k <= 8; k++) {
        u32 x = cdataCodeWord(rom, romsize, romofs + k * 4), op = x >> 26;
        if (((x >> 21) & 0x1Fu) == ((w >> 16) & 0x1Fu) && (op == 0x09u || op == 0x21u || op == 0x23u || op == 0x25u)) {
            return ((w & 0xFFFFu) << 16) + (u32) (s32) (s16) (x & 0xFFFFu);
        }
    }
    return 0;
}

static void cdataMusicTables(void)
{
    /* music_setup_entries / random_tracks: the generated header's u8[]
     * declarations; written here as their s16 rows */
    s16 *levelRows = (s16 *) music_setup_entries;   /* 4 x s16 per level */
    s16 *poolRows = (s16 *) random_tracks;
    extern s16 g_musicDefaultTrackVolume[];
    extern s32 port_music_cheat_silence, port_music_cheat_random, port_music_cheat_fullpool, port_music_pool_cut;
    extern const u8 *romdataRom(u32 *size);
    u32 romsize = 0, levels, pool, n;
    const u8 *rom = romdataRom(&romsize);
#define GW(va) cdataCodeWord(rom, romsize, 0x34B30u + ((va) - 0x7F000000u))

    if (rom == NULL || romsize < 0x117880u) {
        return;
    }
    levels = cdataLuiPlusImm(rom, romsize, 0x34B30u + (0x7F0D2850u - 0x7F000000u));
    /* the pool: the stock site first - still the stock address = a stock-
     * shaped function, the TABLES row has it; else TE's lui at 7F0D2758 */
    pool = cdataLuiPlusImm(rom, romsize, 0x34B30u + (0x7F0D2764u - 0x7F000000u));
    if (pool != 0x8004EBD0u) {
        pool = cdataLuiPlusImm(rom, romsize, 0x34B30u + (0x7F0D2758u - 0x7F000000u));
    }
    if (levels != 0 && levels != 0x8004EB10u) {
        for (n = 0; n < 127 && romdataCdataReadU32(levels + n * 8) >> 16 != 0; n++) {
            u32 a = romdataCdataReadU32(levels + n * 8), b = romdataCdataReadU32(levels + n * 8 + 4);
            s16 *row = levelRows + n * 4;
            if ((a >> 16) > 0x7Fu) {
                break;   /* not a level id: not this table */
            }
            row[0] = (s16) (a >> 16);
            row[1] = (s16) (a & 0xFFFFu);
            row[2] = (s16) (b >> 16);
            row[3] = (s16) (b & 0xFFFFu);
        }
        memset(levelRows + n * 4, 0, 8);
        portConLogf("ge: romdata: cdata: stage music: this cart's code reads it at %08X - %u levels served from there\n", levels, n);
    }
    if (pool != 0 && pool != 0x8004EBD0u) {
        for (n = 0; n < 255; n++) {
            u32 w = romdataCdataReadU32(pool + (n & ~1u) * 2);
            s16 v = (s16) ((n & 1) ? (w & 0xFFFFu) : (w >> 16));
            if (v <= 0 || v >= 128) {
                break;
            }
            poolRows[n] = v;
        }
        poolRows[n] = 0;
        portConLogf("ge: romdata: cdata: random music pool: this cart's code reads it at %08X - %u tracks served from there\n", pool, n);
    }
    /* the rules: lbu at,imm(t7) after lui t7,0x8007 - the byte of
     * g_CheatActivated (0x800696A0) each one tests */
    port_music_cheat_silence = port_music_cheat_random = port_music_cheat_fullpool = -1;
    port_music_pool_cut = 0;
    if (GW(0x7F0D2720u) == 0x3C0F8007u && (GW(0x7F0D2724u) >> 16) == 0x91E1u && (GW(0x7F0D2728u) >> 16) == 0x1420u) {
        port_music_cheat_silence = (s32) (0x80070000u + (u32) (s32) (s16) (GW(0x7F0D2724u) & 0xFFFFu) - 0x800696A0u);
    }
    if ((GW(0x7F0D2730u) >> 16) == 0x91E1u && (GW(0x7F0D2734u) >> 16) == 0x1420u) {
        port_music_cheat_random = (s32) (0x80070000u + (u32) (s32) (s16) (GW(0x7F0D2730u) & 0xFFFFu) - 0x800696A0u);
    }
    if (GW(0x7F0D2780u) == 0x3C0F8007u && (GW(0x7F0D2784u) >> 16) == 0x91E1u && GW(0x7F0D2788u) == 0x50200001u &&
        (GW(0x7F0D278Cu) >> 16) == 0x2463u) {
        port_music_cheat_fullpool = (s32) (0x80070000u + (u32) (s32) (s16) (GW(0x7F0D2784u) & 0xFFFFu) - 0x800696A0u);
        port_music_pool_cut = -(s32) (s16) (GW(0x7F0D278Cu) & 0xFFFFu);
    }
#undef GW
    {
        /* each rule's byte must fall inside g_CheatActivated (0x54 bytes) */
        s32 *r[3] = { &port_music_cheat_silence, &port_music_cheat_random, &port_music_cheat_fullpool };
        for (n = 0; n < 3; n++) {
            if (*r[n] >= 0x54) {
                *r[n] = -1;
            }
        }
    }
    if (port_music_cheat_silence >= 0 || port_music_cheat_random >= 0 || port_music_cheat_fullpool >= 0) {
        portConLogf("ge: romdata: cdata: music rules from this cart's code: silence cheat byte %d, always-random byte %d, full-pool byte %d (else the pool's last %d left out)\n",
                    port_music_cheat_silence, port_music_cheat_random, port_music_cheat_fullpool, port_music_pool_cut);
    }
    {
        /* the per-track volumes: boot code `lui a0 / addiu a0` at ROM 0x7CB8
         * (stock 0x80024358, 64 + the -1 terminator) */
        u32 vt = cdataLuiPlusImm(rom, romsize, 0x7CB8u), k;
        s16 vals[130];
        for (k = 0; vt != 0 && k < 129; k++) {
            u32 w = romdataCdataReadU32(vt + (k & ~1u) * 2);
            vals[k] = (s16) ((k & 1) ? (w & 0xFFFFu) : (w >> 16));
            if (vals[k] < 0) {
                break;
            }
        }
        if (vt != 0 && k > 0 && k < 129 && vals[k] < 0) {
            u32 differ = 0;
            for (n = 0; n <= k; n++) {
                if (g_musicDefaultTrackVolume[n] != vals[n]) {
                    differ++;
                }
                g_musicDefaultTrackVolume[n] = vals[n];
            }
            if (differ) {
                portConLogf("ge: romdata: cdata: music volumes at %08X: %u tracks, %u differ from the compiled table (taken from this cart)\n", vt, k, differ);
            }
        } else if (vt != 0) {
            portConLogf("ge: romdata: cdata: music volumes at %08X: no -1 terminator within 129 - compiled table kept\n", vt);
        }
    }
}

/* TEXT IDS IN THE CART'S CODE. Each stock site (port/generated/text_sites.h,
 * scripts/port/gen_text_sites.py) loads a global text id as an immediate; a
 * cart that rebuilt a bank patched the constant (Tournament Edition: "kill
 * count" LGUN 218 -> 35, ~30 LMISC messages -> its empty slot 0). Where the
 * cart's word is the same instruction with another id of the same bank, that
 * is a vote stock id -> cart id; an id whose every site agrees (and no site
 * kept it) goes in the map. language.c langGet applies an entry only when the
 * stock slot lies past the end of the cart's bank - such an id cannot be the
 * cart's own, so it came from the port's compiled code. */
#include "../generated/text_sites.h"
#define PORT_TEXT_REMAP_MAX 128
u16 port_text_remap_from[PORT_TEXT_REMAP_MAX], port_text_remap_to[PORT_TEXT_REMAP_MAX];
s32 port_text_remap_count;

static void cdataTextIdRemap(void)
{
    static const u32 sites[][2] = {
#define TS(va, w) { va, w },
        TEXT_SITE_LIST(TS)
#undef TS
    };
    extern const u8 *romdataRom(u32 *size);
    u32 romsize = 0, i, j;
    const u8 *rom = romdataRom(&romsize);
    /* one vote slot per distinct stock id - at most one per site */
    static u16 to[sizeof(sites) / sizeof(sites[0])], from[sizeof(sites) / sizeof(sites[0])];
    static u8 bad[sizeof(sites) / sizeof(sites[0])];
    u32 n = 0;

    port_text_remap_count = 0;
    if (rom == NULL) {
        return;
    }
    for (i = 0; i < sizeof(sites) / sizeof(sites[0]); i++) {
        u32 s = sites[i][1], c = cdataCodeWord(rom, romsize, 0x34B30u + (sites[i][0] - 0x7F000000u));
        u16 sid = (u16) (s & 0xFFFFu), cid = (u16) (c & 0xFFFFu);
        int vote_keep = (c == s);
        int vote_map = !vote_keep && (c >> 16) == (s >> 16) && (cid >> 10) == (sid >> 10);
        if (!vote_keep && !vote_map) {
            continue;   /* the code around changed: no evidence either way */
        }
        for (j = 0; j < n && from[j] != sid; j++) {
        }
        if (j == n) {
            from[n] = sid;
            to[n] = vote_keep ? sid : cid;
            bad[n] = 0;
            n++;
        } else if (to[j] != (vote_keep ? sid : cid)) {
            bad[j] = 1;   /* sites disagree */
        }
    }
    for (j = 0; j < n && port_text_remap_count < PORT_TEXT_REMAP_MAX; j++) {
        if (!bad[j] && to[j] != from[j]) {
            port_text_remap_from[port_text_remap_count] = from[j];
            port_text_remap_to[port_text_remap_count] = to[j];
            port_text_remap_count++;
        }
    }
    if (port_text_remap_count) {
        portConLogf("ge: romdata: cdata: text ids: this cart's code re-points %d stock id(s) (used where the stock slot is past the cart's bank)\n",
                    port_text_remap_count);
    }
}

/* WHICH CHEATS THE CHEAT MENU LISTS: frontCheckIfCheatIsUnlocked (front.c),
 * a switch over 74 ids through a jump table (`addiu t6,a0,-1 / sltiu at,
 * t6,74` at 7F009848, `lui at / lw t6,lo(at)` at 7F009860 - stock table
 * 0x800518A0). Tournament Edition kept the code and re-pointed the table:
 * its cheats go to the old default (Rare's hang, now `li v0,1`: always
 * available) and the ones it has no name for to `return 0`. Each case that is
 * exactly one of those two becomes a fixed answer; any other keeps the
 * compiled case (stock's save-file unlocks). */
static u32 sCheatUnlockJt, sCheatUnlockN;   /* the unlock jump table this cart's code reads, its entries */
static u32 sCheatUnlockWord[128];           /* each entry as the cart leaves it: its data, then its code's stores */

/* one entry's rule from where it points: -1 Rare's case, 0 never, 1 always */
static s32 cdataCheatUnlockRule(u32 t)
{
    extern const u8 *romdataRom(u32 *size);
    u32 romsize = 0;
    const u8 *rom = romdataRom(&romsize);

    if (rom == NULL || (t >> 24) != 0x7Fu) {
        return -1;
    }
    if ((cdataCodeWord(rom, romsize, 0x34B30u + (t - 0x7F000000u)) >> 16) == 0x1000u &&
        cdataCodeWord(rom, romsize, 0x34B30u + (t + 4u - 0x7F000000u)) == 0x00001025u) {
        return 0;   /* b out / move v0,zero */
    }
    if (cdataCodeWord(rom, romsize, 0x34B30u + (t - 0x7F000000u)) == 0x24020001u) {
        return 1;   /* li v0,1 */
    }
    return -1;
}

/** cartconst.c ckConstStoresServe: this cart's code stores `val` (`size` bytes,
 *  big-endian in the word) at `addr` while it runs. 1 = that is the unlock jump
 *  table: the entry is re-read with the store in it (*cheat = its id, *rule =
 *  its rule now). Goldfinger and Tournament Edition make a cheat of their own
 *  "always listed" this way - the entry in the cart's data says "never". */
s32 portCheatUnlockStore(u32 addr, s32 size, u32 val, s32 *cheat, s32 *rule)
{
    extern s8 port_cheat_unlock_rule[128];
    u32 k, sh, mask;

    if (sCheatUnlockJt == 0 || addr < sCheatUnlockJt || addr + (u32) size > sCheatUnlockJt + 4u * sCheatUnlockN ||
        (size != 1 && size != 2 && size != 4) || ((addr - sCheatUnlockJt) & 3u) + (u32) size > 4u) {
        return 0;
    }
    k = (addr - sCheatUnlockJt) / 4u;
    if (k + 1 >= 128) {
        return 0;
    }
    sh = 8u * (4u - ((addr - sCheatUnlockJt) & 3u) - (u32) size);
    mask = ((size == 4) ? 0xFFFFFFFFu : ((1u << (8 * size)) - 1u)) << sh;
    sCheatUnlockWord[k] = (sCheatUnlockWord[k] & ~mask) | ((val << sh) & mask);
    port_cheat_unlock_rule[k + 1] = (s8) cdataCheatUnlockRule(sCheatUnlockWord[k]);
    *cheat = (s32) k + 1;
    *rule = port_cheat_unlock_rule[k + 1];
    return 1;
}

static void cdataCheatUnlocks(void)
{
    extern s8 port_cheat_unlock_rule[128];
    extern const u8 *romdataRom(u32 *size);
    u32 romsize = 0, k, never = 0, always = 0;
    const u8 *rom = romdataRom(&romsize);
#define CW(va) cdataCodeWord(rom, romsize, 0x34B30u + ((va) - 0x7F000000u))

    for (k = 0; k < 128; k++) {
        port_cheat_unlock_rule[k] = -1;
    }
    sCheatUnlockJt = 0;
    sCheatUnlockN = 0;
    if (rom == NULL || CW(0x7F009848u) != 0x248EFFFFu || (CW(0x7F009850u) >> 16) != 0x2DC1u) {
        return;
    }
    {
        u32 n = CW(0x7F009850u) & 0xFFFFu;
        u32 jt = cdataLuiPlusImm(rom, romsize, 0x34B30u + (0x7F009860u - 0x7F000000u));
        if (jt != 0) {
            sCheatUnlockJt = jt;
            sCheatUnlockN = (n < 127u) ? n : 127u;
        }
        for (k = 0; jt != 0 && k < n && k + 1 < 128; k++) {
            u32 t = romdataCdataReadU32(jt + k * 4);
            sCheatUnlockWord[k] = t;
            if ((t >> 24) != 0x7Fu) {
                continue;
            }
            if ((CW(t) >> 16) == 0x1000u && CW(t + 4) == 0x00001025u) {
                port_cheat_unlock_rule[k + 1] = 0;   /* b out / move v0,zero */
                never++;
            } else if (CW(t) == 0x24020001u) {
                port_cheat_unlock_rule[k + 1] = 1;   /* li v0,1 */
                always++;
            }
        }
    }
#undef CW
    if (always) {
        portConLogf("ge: romdata: cdata: cheat menu: this cart lists %u cheats always and hides %u (its own unlock table)\n", always, never);
    }
}

/* WHAT A CHEAT DOES WHEN IT IS TURNED ON / OFF: cheatButtonHandleCheatsTurnedOn
 * (7F091B64) and ...TurnedOff (7F092438) in cheat.c, each a switch over 74 ids
 * through a jump table (`sltiu at,t9,74` at 7F091BF0, table 0x800572B0;
 * `sltiu at,t7,74` at 7F0924B8, table 0x800573DC). Tournament Edition kept
 * both functions and re-pointed the tables: its cheat menu reuses Rare's
 * slots for its own options (33, Rare's 2x Hunting Knives, is "Surface
 * Nighttime"), so 19 "on" entries and 5 "off" entries now go to the function's
 * end, or to another cheat's case (17 "Invisibility" runs Rare's Bond Phase
 * fade). The port ran the compiled switch: Surface Nighttime handed every
 * player two hunting knives.
 *
 * The cart's entry decides, by where it points: at the id's own stock case =
 * the compiled case as before (-1); at the stock case of another id = that
 * id's case; anywhere else (the end, or code of its own) = nothing. The stock
 * targets are Rare's layout of the two functions, listed here. */
static const u32 kCheatOnStock[74] = {
    0x7F091C10, 0x7F091C20, 0x7F091C50, 0x7F091C80, 0x7F092428, 0x7F091CA0, 0x7F091D28, 0x7F091D38, 0x7F091DB8, 0x7F091E2C,
    0x7F091E5C, 0x7F091E74, 0x7F091E94, 0x7F091F5C, 0x7F091FDC, 0x7F091FF4, 0x7F092068, 0x7F092098, 0x7F0920B4, 0x7F0920E4,
    0x7F092114, 0x7F092144, 0x7F092428, 0x7F092160, 0x7F092190, 0x7F0921B0, 0x7F0921FC, 0x7F092428, 0x7F092248, 0x7F092278,
    0x7F0922A8, 0x7F0922D8, 0x7F092308, 0x7F092324, 0x7F092340, 0x7F092340, 0x7F092340, 0x7F092340, 0x7F092340, 0x7F092340,
    0x7F092340, 0x7F092340, 0x7F092340, 0x7F092340, 0x7F092340, 0x7F092340, 0x7F092340, 0x7F092340, 0x7F092340, 0x7F092340,
    0x7F092340, 0x7F092340, 0x7F092340, 0x7F092340, 0x7F092380, 0x7F092380, 0x7F092380, 0x7F092380, 0x7F092380, 0x7F092380,
    0x7F092380, 0x7F092380, 0x7F092380, 0x7F092380, 0x7F092380, 0x7F092380, 0x7F092380, 0x7F092380, 0x7F092380, 0x7F092380,
    0x7F092380, 0x7F092380, 0x7F092380, 0x7F092380,
};
static const u32 kCheatOffStock[74] = {
    0x7F0926B0, 0x7F0924D8, 0x7F092508, 0x7F0926B0, 0x7F0926B0, 0x7F0926B0, 0x7F092538, 0x7F0926B0, 0x7F0926B0, 0x7F092548,
    0x7F092578, 0x7F092590, 0x7F0926B0, 0x7F0925B0, 0x7F092630, 0x7F0926B0, 0x7F0926B0, 0x7F0926B0, 0x7F0926B0, 0x7F0926B0,
    0x7F0926B0, 0x7F092648, 0x7F0926B0, 0x7F092668, 0x7F092698, 0x7F0926B0, 0x7F0926B0, 0x7F0926B0, 0x7F0926B0, 0x7F0926B0,
    0x7F0926B0, 0x7F0926B0, 0x7F0926B0, 0x7F0926B0, 0x7F0926B0, 0x7F0926B0, 0x7F0926B0, 0x7F0926B0, 0x7F0926B0, 0x7F0926B0,
    0x7F0926B0, 0x7F0926B0, 0x7F0926B0, 0x7F0926B0, 0x7F0926B0, 0x7F0926B0, 0x7F0926B0, 0x7F0926B0, 0x7F0926B0, 0x7F0926B0,
    0x7F0926B0, 0x7F0926B0, 0x7F0926B0, 0x7F0926B0, 0x7F0926B0, 0x7F0926B0, 0x7F0926B0, 0x7F0926B0, 0x7F0926B0, 0x7F0926B0,
    0x7F0926B0, 0x7F0926B0, 0x7F0926B0, 0x7F0926B0, 0x7F0926B0, 0x7F0926B0, 0x7F0926B0, 0x7F0926B0, 0x7F0926B0, 0x7F0926B0,
    0x7F0926B0, 0x7F0926B0, 0x7F0926B0, 0x7F0926B0,
};

static void cdataCheatCases(void)
{
    extern s8 port_cheat_case[2][128];   /* cheat.c: [0] turned on, [1] turned off */
    extern s32 port_cheat_cart_owns;     /* cheat.c: the cheat slots are this cart's own options */
    extern const u8 *romdataRom(u32 *size);
    static const struct { u32 sltiu, sltiuWord, lui; const u32 *stock; const char *what; } fn[2] = {
        { 0x7F091BF0u, 0x2F21004Au, 0x7F091BFCu, kCheatOnStock, "on" },
        { 0x7F0924B8u, 0x2DE1004Au, 0x7F0924C4u, kCheatOffStock, "off" },
    };
    u32 romsize = 0, f, k, j;
    const u8 *rom = romdataRom(&romsize);
#define CW(va) cdataCodeWord(rom, romsize, 0x34B30u + ((va) - 0x7F000000u))

    port_cheat_cart_owns = 0;
    for (f = 0; f < 2; f++) {
        u32 jt, moved = 0, none = 0;

        for (k = 0; k < 128; k++) {
            port_cheat_case[f][k] = -1;
        }
        if (rom == NULL || CW(fn[f].sltiu) != fn[f].sltiuWord) {
            continue;   /* the dispatch is not Rare's: the compiled switch stays */
        }
        jt = cdataLuiPlusImm(rom, romsize, 0x34B30u + (fn[f].lui - 0x7F000000u));
        for (k = 0; jt != 0 && k < 74; k++) {
            u32 t = romdataCdataReadU32(jt + k * 4);
            s8 rule = 0;

            if (t == fn[f].stock[k]) {
                continue;
            }
            for (j = 0; j < 74; j++) {
                /* a case owned by one id only (the unlock cheats share theirs
                 * and read their own id inside it) */
                if (fn[f].stock[j] == t && (j == 0 || fn[f].stock[j - 1] != t) && (j == 73 || fn[f].stock[j + 1] != t)
                    && t != fn[f].stock[4]) {   /* stock[4] (cheat 5) is the function's end in both tables */
                    rule = (s8) (j + 1);
                    break;
                }
            }
            port_cheat_case[f][k + 1] = rule;
            if (rule != 0) {
                moved++;
            } else {
                none++;
            }
        }
        if (moved + none != 0) {
            port_cheat_cart_owns = 1;
            portConLogf("ge: romdata: cdata: cheats turned %s: this cart re-pointed %u of the 74 cases - %u do nothing now, %u run another cheat's case (its own jump table)\n",
                        fn[f].what, moved + none, none, moved);
        }
    }
#undef CW
}

/* LEVEL TABLES WITHOUT THE LAST FLOAT. Tournament Edition moved levelinfotable
 * to 0x800237A4, grew it to ~104 levels and dropped the unused third float to
 * save space: 20-byte rows {levelID, bg, stan, scale, visibility}. The 24-byte
 * TABLES row would read every row after the first shifted. cdataLevelStride
 * tells the two apart (the first rows' levelIDs and "bg/" filenames line up
 * at one stride only); a 20-byte table is served here instead, every row,
 * with port_level_count (bg.c) its length. unknownfloat gets the bits the
 * cart's own sub_GAME_7F0B4848 reads at +20 - the next row's levelID - so the
 * port computes what the cart does. */
struct cdataLevel {   /* struct levelentry (bg.c): 24 bytes in the 32-bit exe, 40 on x64 */
    s32 levelID;
    const char *bg;
    const char *stan;
    f32 scale;
    f32 visibility;
    u32 unknownfloat;   /* f32 bits */
};

static int cdataLevelRowOk(u32 va)
{
    extern const char *romdataCdataString(u32 vaddr);
    u32 id = romdataCdataReadU32(va);
    u32 bg = romdataCdataReadU32(va + 4);
    const char *s = bg != 0 ? romdataCdataString(bg) : NULL;
    return id > 0 && id < 0x100 && s != NULL && s[0] == 'b' && s[1] == 'g' && s[2] == '/';
}

static u32 cdataLevelStride(u32 va)
{
    if (cdataLevelRowOk(va) && cdataLevelRowOk(va + 24) && cdataLevelRowOk(va + 48)) {
        return 24;
    }
    if (cdataLevelRowOk(va) && cdataLevelRowOk(va + 20) && cdataLevelRowOk(va + 40)) {
        return 20;
    }
    return 0;
}

static void cdataServeShortLevels(u32 va)
{
    extern s32 port_level_count;
    extern const char *romdataCdataString(u32 vaddr);
    struct cdataLevel *rows = (struct cdataLevel *) levelinfotable;
    const u32 cap = 128;   /* PORT_LEVELS_CAP (bg.c) */
    u32 n, j;

    if (sizeof(struct cdataLevel) != CDATA_HOSTSIZE_levelentry) {
        portConLogf("ge: romdata: cdata: level info at %08X: 20-byte rows, but struct cdataLevel (%u B) is not the host levelentry (%u B) - compiled table kept\n",
                    va, (u32) sizeof(struct cdataLevel), (u32) CDATA_HOSTSIZE_levelentry);
        return;
    }
    for (n = 0; n < cap - 1 && cdataLevelRowOk(va + n * 20); n++) {
    }
    for (j = 0; j < cap; j++) {
        struct cdataLevel *r = &rows[j];
        u32 a = va + j * 20, w;
        if (j >= n) {
            memset(r, 0, sizeof(*r));
            continue;
        }
        r->levelID = (s32) romdataCdataReadU32(a);
        r->bg = romdataCdataString(romdataCdataReadU32(a + 4));
        r->stan = romdataCdataString(romdataCdataReadU32(a + 8));
        w = romdataCdataReadU32(a + 12);
        memcpy(&r->scale, &w, 4);
        w = romdataCdataReadU32(a + 16);
        memcpy(&r->visibility, &w, 4);
        r->unknownfloat = romdataCdataReadU32(a + 20);
    }
    port_level_count = (s32) n;
    portConLogf("ge: romdata: cdata: level info at %08X: %u levels in 20-byte rows (no unknownfloat) served, every row from this cart\n",
                va, n);
}

/* THE MP ARENA LIST WHEN THE CART REWROTE ITS CODE. Tournament Edition moves
 * multi_stage_setups to a RAM buffer its own code fills (0x80069C38, stock
 * BSS) from ROM it keeps between the data segment and the game code
 * (0x32C30: 73 rows, Random first), so the stock lui/addiu site no longer
 * decodes and the TABLES row kept the compiled list. Then the rows are found
 * in that ROM gap - the longest run of plausible rows whose first is Random
 * (stage -1) - and port_mp_stage_count (front.c) becomes the cart's count.
 * (A cart that moved the table into data the port already images would need
 * the rewritten site decoded instead - not built, no cart does it yet.) */
struct cdataMpStage {   /* struct mp_stage_setup (front.h), 24 bytes either side */
    u16 name, select;
    s32 photo, stage, unlock, minp, maxp;
};

static int cdataMpStageRowOk(const u8 *p)
{
    u32 name = ((u32) p[0] << 8) | p[1];
    s32 photo = (s32) portBe32(p + 4);
    s32 stage = (s32) portBe32(p + 8);
    s32 unlock = (s32) portBe32(p + 12);
    s32 minp = (s32) portBe32(p + 16);
    s32 maxp = (s32) portBe32(p + 20);
    return name != 0 && photo >= 0 && photo < 128 && stage >= -1 && stage < 0x80 && unlock >= -1 && unlock < 64 &&
           minp >= 0 && minp <= 4 && maxp >= 1 && maxp <= 4 && minp <= maxp;
}

static void portMpStagesServeFromRom(void)
{
    extern s32 port_mp_stage_count;
    extern const u8 *romdataRom(u32 *size);
    extern u32 romdataCodeLuiAddiu(u32 luiVaddr, u32 addiuVaddr, int *ok);
    struct cdataMpStage *rows = (struct cdataMpStage *) multi_stage_setups;
    const u32 cap = 128;   /* PORT_MP_STAGES_CAP (front.h) */
    u32 romsize = 0, o, best = 0, bestofs = 0, n, j;
    const u8 *rom = romdataRom(&romsize);
    int ok = 1;

    romdataCodeLuiAddiu(0x7F0100D8u, 0x7F0100DCu, &ok);
    if (ok || rom == NULL || romsize < 0x34B30u) {
        return;   /* the stock site decodes: the TABLES row served it */
    }
    if (sizeof(struct cdataMpStage) != CDATA_HOSTSIZE_mp_stage_setup) {
        portConLogf("ge: romdata: cdata: MP stage list: struct cdataMpStage (%u B) is not the host mp_stage_setup (%u B) - compiled list kept\n",
                    (u32) sizeof(struct cdataMpStage), (u32) CDATA_HOSTSIZE_mp_stage_setup);
        return;
    }
    for (o = 0x21990u; o + 24 <= 0x34B30u; o += 4) {
        const u8 *p = rom + o;
        s32 stage0 = (s32) portBe32(p + 8);
        if (stage0 != -1 || !cdataMpStageRowOk(p)) {
            continue;
        }
        for (n = 1; o + (n + 1) * 24 <= 0x34B30u && cdataMpStageRowOk(p + n * 24); n++) {
        }
        if (n > best) {
            best = n;
            bestofs = o;
        }
    }
    if (best < 13) {
        portConLogf("ge: romdata: cdata: MP stage list: this cart's code moved it and no list was found in ROM 0x21990..0x34B30 - compiled list kept\n");
        return;
    }
    n = best < cap ? best : cap;
    for (j = 0; j < cap; j++) {
        const u8 *p = rom + bestofs + j * 24;
        struct cdataMpStage *r = &rows[j];
        if (j >= n) {
            memset(r, 0, sizeof(*r));
            continue;
        }
        r->name = (u16) ((p[0] << 8) | p[1]);
        r->select = (u16) ((p[2] << 8) | p[3]);
        r->photo = (s32) portBe32(p + 4);
        r->stage = (s32) portBe32(p + 8);
        r->unlock = (s32) portBe32(p + 12);
        r->minp = (s32) portBe32(p + 16);
        r->maxp = (s32) portBe32(p + 20);
    }
    port_mp_stage_count = (s32) n;
    portConLogf("ge: romdata: cdata: MP stage list: %u rows from ROM 0x%X (this cart's code moved the table; the stock site at 7F0100D8 is rewritten)%s\n",
                n, bestofs, best > cap ? " - CUT to the port's capacity" : "");
}

/* THE MP CHARACTER TABLE PAST RARE'S 64 ROWS. The TABLES row serves 64; a
 * cart can hold more (Tournament Edition: 74 - Rare's cast plus Bond's,
 * Natalya's and Trevelyan's other outfits as rows of its own), and its menu
 * code runs to its own count. The rows are read on from the cart for as long
 * as they are character rows: a text id in the same bank as row 0's, a
 * gender, a body and a head that are records of THIS cart, a sane eye
 * height. On the stock cart row 64 is the handicap table (its "body" would
 * be the top half of 10.0f = 16672), so stock stops at 64. front.c
 * (portMpCharsAfterServe) then decides what the pickers show: the port's own
 * outfit rows sit at 64..69 of the same array, so they stand down whenever
 * the cart brings rows there. */
extern void portMpCharsBeforeServe(void);
extern void portMpCharsAfterServe(s32 rows);
extern s32 portMpCharIsStock(s32 c);
extern s32 portChrRecordCount(void);

static int cdataMpCharRowOk(u32 a, u32 bank, s32 records)
{
    u32 w0 = romdataCdataReadU32(a), w1 = romdataCdataReadU32(a + 4), w2 = romdataCdataReadU32(a + 8);
    u32 text = w0 >> 16, gender = (w0 >> 8) & 0xFFu, body = w1 >> 16, head = w1 & 0xFFFFu;
    f32 pov;

    memcpy(&pov, &w2, 4);
    return text != 0 && (text >> 10) == bank && gender <= 1 && (s32) body < records && (s32) head < records &&
           pov >= 0.25f && pov <= 4.0f;
}

static void cdataMpCharRows(u32 va)
{
    const u32 stock = 64, cap = 128;   /* PORT_MP_CHAR_STOCK / PORT_MP_CHAR_CAP (front.h) */
    u32 n = stock;

    if (va != 0) {
        const u32 bank = romdataCdataReadU32(va) >> 26;   /* the text bank of row 0's name */
        const s32 records = portChrRecordCount();

        while (n < cap && cdataMpCharRowOk(va + n * 12, bank, records)) {
            n++;
        }
        if (n > stock) {
            s32 d;

            romdataCdataQuietSummary(1);
            d = romdataCdataServe("MP characters past Rare's 64", va + stock * 12,
                                  mp_chr_setup + stock * CDATA_HOSTSIZE_MP_selectable_chars, 12,
                                  CDATA_HOSTSIZE_MP_selectable_chars, n - stock, cdatamap_MP_selectable_chars,
                                  CDATA_N(cdatamap_MP_selectable_chars));
            romdataCdataQuietSummary(0);
            if (d < 0) {
                n = stock;
            } else {
                portConLogf("ge: romdata: cdata: MP characters: this cart's table runs to %u rows (Rare's 64 + %u) at %08X - all served%s\n",
                            n, n - stock, va, n == cap ? " (the port's capacity: any further rows are not reachable)" : "");
            }
        }
    }
    portMpCharsAfterServe((s32) n);
}

void portCdataTablesServeFromRom(void)
{
    u32 i, n = (u32) (sizeof(sTables) / sizeof(sTables[0]));
    u32 served = 0, differing = 0, fields = 0, kept = 0;
    u32 mpCharVa = 0;   /* where this cart's MP character table was served from; 0 = the compiled one stayed */
    s32 d;

    if (!romdataCdataEnabled()) {
        return;
    }
    portMpCharsBeforeServe();   /* front.c keeps the compiled character table to compare the cart's with */
    for (i = 0; i < n; i++) {
        const struct cdataTable *t = &sTables[i];
        u32 keptHere = 0, j;
        u32 va = cdataCartAddr(t->name, t->host, t->vaddr);
        u32 count;

        if (va == 0) {
            continue;
        }
        if (t->host == (void *) levelinfotable && cdataLevelStride(va) == 20) {
            cdataServeShortLevels(va);   /* Tournament Edition's layout (above) */
            served++;
            differing++;
            continue;
        }
        count = cdataRecordCount(t, va);
        /* A MOVED TABLE MUST LOOK LIKE ITSELF. A rewritten function can keep
         * the stock lui/addiu pair on the same registers for something else:
         * Tournament Edition's 7F011C84 pair now builds 0x8002F6D0, a pointer
         * list, while its handicaps sit untouched at 0x8003F6D8 - serving it
         * imported damage multipliers of 0.0 (players took no damage). A real
         * move keeps much of the stock data (Goldfinger's records, TE's MP
         * characters), so a moved table matching under a quarter of the
         * compiled fields is put back and logged. */
        {
            u32 bytes = t->hostSize * count, total = count * t->nmap;
            u8 *before = (va != t->vaddr) ? (u8 *) malloc(bytes) : NULL;

            if (before != NULL) {
                memcpy(before, t->host, bytes);
            }
            romdataCdataQuietSummary(1);
            d = romdataCdataServe(t->name, va, t->host, t->elemSize, t->hostSize, count, t->map, t->nmap);
            romdataCdataQuietSummary(0);
            if (before != NULL && d >= 0 && total != 0 && (u32) d * 4 > total * 3) {
                memcpy(t->host, before, bytes);
                portConLogf("ge: romdata: cdata: %s: the cart's code points at %08X, but %u of %u fields there differ from this table - not this table (the code was rewritten); compiled table kept\n",
                            t->name, va, (u32) d, total);
                free(before);
                continue;
            }
            free(before);
        }
        if (d < 0) {
            portConLogf("ge: romdata: cdata: %s at %08X (%u x %u B) is outside the data segment - compiled table kept\n",
                        t->name, va, t->count, t->elemSize);
            continue;
        }
        if (t->host == (void *) mp_chr_setup) {
            mpCharVa = va;   /* its rows past Rare's 64 are read after the loop (cdataMpCharRows) */
        }
        for (j = 0; j < sizeof(sFixups) / sizeof(sFixups[0]); j++) {
            const struct cdataFixup *fx = &sFixups[j];
            u32 v, hoff = cdataHostOff(t->map, t->nmap, fx->off, 4);
            u8 *fh;
            if (fx->table != (const u8 *) t->host || fx->row >= t->count || hoff == CDATA_NOFF) {
                continue;
            }
            if (fx->table == (const u8 *) mp_chr_setup && !portMpCharIsStock((s32) fx->row)) {
                /* a fix written for Rare's ROW: on a cart whose row 21 is
                 * another character (Tournament Edition: a Bond, pov 1.0)
                 * that 1.0 is the cart's own value, not the retail bug */
                continue;
            }
            fh = (u8 *) t->host + fx->row * t->hostSize + hoff;
            memcpy(&v, fh, 4);
            if (v == fx->retail) {
                memcpy(fh, &fx->fixed, 4);
                keptHere++;
                if (romdataCdataVerbose()) {
                    portConLogf("ge: romdata: cdata:   %s: retail value %X kept as the tree's %X\n", fx->what, fx->retail, fx->fixed);
                }
            }
        }
        {
            /* the random pools are -1 terminated and counted by walking to
             * it (reset_counter_rand_body_head): the host array's last slot
             * stays -1, so a longer cart list is cut, never overrun */
            if (t->host == (void *) list_of_bodies || t->host == (void *) random_male_heads ||
                t->host == (void *) random_female_heads) {
                ((s32 *) t->host)[t->count - 1] = -1;
            }
            /* the music tables end on 0 (stage_id / M_NONE); their walkers
             * (music_0D2720.c) stop there, so the same rule holds */
            if (t->host == (void *) music_setup_entries || t->host == (void *) random_tracks) {
                memset((u8 *) t->host + (t->count - 1) * t->hostSize, 0, t->hostSize);
            }
        }
        {
            /* FILENAME STRINGS. The field maps skip pointers, but a mod that
             * renames files (Goldfinger: 441) needs these names too - they are
             * what fileLoad looks up. Each host `char *` is pointed at the
             * cart's own string (the data segment / expansion RAM image live
             * for the whole run) when it differs. Offsets are N64; each
             * one's host offset comes from the table's pointer list. */
            static const struct { const void *host; const struct cdataField *ptrs; u32 nptrs; u32 offs[2]; } sStrs[] = {
                { c_item_entries, cdataptrs_ChrModelFileRecord, CDATA_N(cdataptrs_ChrModelFileRecord), { 0x4, 0 } },  /* .filename */
                { PitemZ_entries, cdataptrs_ItemModelFileRecord, CDATA_N(cdataptrs_ItemModelFileRecord), { 0x4, 0 } }, /* .filename */
                { levelinfotable, cdataptrs_levelentry, CDATA_N(cdataptrs_levelentry), { 0x4, 0x8 } }, /* bg_seg_filename, bg_stan_filename */
            };
            extern const char *romdataCdataString(u32 vaddr);
            u32 k, f, renamed = 0;
            for (k = 0; k < sizeof(sStrs) / sizeof(sStrs[0]); k++) {
                if (sStrs[k].host != t->host) {
                    continue;
                }
                for (f = 0; f < 2 && sStrs[k].offs[f] != 0; f++) {
                    u32 hoff = cdataHostOff(sStrs[k].ptrs, sStrs[k].nptrs, sStrs[k].offs[f], 4);
                    if (hoff == CDATA_NOFF) {
                        continue;
                    }
                    for (j = 0; j < count; j++) {
                        u32 cp = romdataCdataReadU32(va + j * t->elemSize + sStrs[k].offs[f]);
                        const char *cs = cp != 0 ? romdataCdataString(cp) : NULL;
                        u8 *hp = (u8 *) t->host + j * t->hostSize + hoff;
                        const char *hs;
                        memcpy(&hs, hp, sizeof(hs));
                        if (cs != NULL && (hs == NULL || strcmp(hs, cs) != 0)) {
                            memcpy(hp, &cs, sizeof(cs));
                            renamed++;
                        }
                    }
                }
            }
            if (renamed) {
                portConLogf("ge: romdata: cdata: %s: %u filename(s) taken from this cart\n", t->name, renamed);
            }
        }
        served++;
        kept += keptHere;
        if ((u32) d > keptHere) {
            differing++;
            fields += (u32) d - keptHere;
        }
        if ((u32) d > keptHere || keptHere || romdataCdataVerbose()) {
            portConLogf("ge: romdata: cdata: %s at %08X: %u x %u B served, %s the compiled table%s%s\n",
                        t->name, va, t->count, t->elemSize,
                        (u32) d > keptHere ? "DIFFERS from" : "identical to",
                        (u32) d > keptHere ? " (mod values imported)" : "",
                        keptHere ? " - retail-bug fix kept" : "");
            if ((u32) d > keptHere) {
                portConLogf("ge: romdata: cdata:   %u field(s) changed\n", (u32) d - keptHere);
            }
        }
    }
    portConLogf("ge: romdata: cdata: %u of %u data tables served; %u differ from the compiled tables (%u field(s) imported, %u retail-bug fix(es) kept)\n",
                served, n, differing, fields, kept);
    cdataClampHitSounds();
    portMpStagesServeFromRom();
    cdataMpCharRows(mpCharVa);

    portCdataViaServeFromRom();
    cdataCartridgeNames();
    cdataSetupNames();
    cdataLangBanks();
    cdataMusicTables();
    cdataCheatUnlocks();
    cdataCheatCases();
    cdataTextIdRemap();
    {
        /* Tournament Edition's environment lookup (bgfog.c
         * portFogSetupLookup): its fogLoadLevelEnvironment loads the setup's
         * "E1SK" / "E2SK" tags as immediates - lui at,0x4531 / ori at,0x534B
         * at 7F0BAAE0 and lui at,0x4532 at 7F0BABBC */
        extern s32 port_fog_setup_tables;
        extern const u8 *romdataRom(u32 *size);
        u32 romsize = 0;
        const u8 *rom = romdataRom(&romsize);
        port_fog_setup_tables = cdataCodeWord(rom, romsize, 0x34B30u + 0xBAAE0u) == 0x3C014531u &&
                                cdataCodeWord(rom, romsize, 0x34B30u + 0xBAAE4u) == 0x3421534Bu &&
                                cdataCodeWord(rom, romsize, 0x34B30u + 0xBABBCu) == 0x3C014532u;
        if (port_fog_setup_tables) {
            portConLogf("ge: romdata: cdata: environments: this cart's lookup reads each setup's E1SK/E2SK tables and falls back to the base level id (Tournament Edition) - done natively\n");
        }
    }
}

/* ---- tables reached through a records table's pointer ------------------ */
/**
 * The ~500 ModelFileHeader (props, characters, guns) are separate symbols
 * the records tables point at; on the cart each record holds the N64
 * address of its header, in the exe the host pointer. Read both, serve
 * the header's scalars (numSwitches / numMatrices / radius / numtextures;
 * the four pointers stay host) once per distinct target. A mod that
 * changed a model's texture or switch count now parses its own file
 * (romdata.md §12 "Mods (R3)": ruger/sniper/uzi no longer fall back).
 */
struct cdataVia {
    const char *name;
    u32 vaddr;
    u8 *host;
    u32 recSize;       /* a record on the cart */
    u32 hostRecSize;   /* ... and in the exe */
    u32 count;
    u32 ptrOff;        /* the pointer in a cart record */
    u32 hostPtrOff;    /* ... and in a host record */
    u32 tgtSize;       /* the pointed-at struct on the cart */
    u32 hostTgtSize;   /* ... and in the exe */
    const struct cdataField *map;
    u32 nmap;
};

#define CDATA_V(desc, vaddr, sym, rsz, hrsz, cnt, poff, hpoff, tsz, htsz, map) \
    { desc, vaddr, sym, rsz, hrsz, cnt, poff, hpoff, tsz, htsz, map, (u32) (sizeof(map) / sizeof(map[0])) },
static const struct cdataVia sVia[] = {
    CDATA_VIA_LIST(CDATA_V)
};
#undef CDATA_V

/* SKELETONS. The header scalars come across above; its pointers stay the
 * compiled ones - which is wrong when a mod re-points one. RickrollEye turns
 * the CheadmandyZ slot (a head: no skeleton) into a whole character, so its
 * header points at a body skeleton on the cart and the port animated it with
 * a NULL one (AV in sub_GAME_7F06D2E4 on Bunker 2). The ~30 skeletons carry
 * no N64 address annotations, but the cart gives the map itself: every
 * served header pairs the cart's N64 Skeleton value with the compiled
 * header's host pointer, and nearly all keep their stock skeleton - so each
 * N64 value maps to the host skeleton most of its headers use (2+ votes, a
 * strict majority). A header whose cart skeleton maps to a different host
 * skeleton than its compiled one takes the mapped one. All three pointed-at
 * tables target ModelFileHeader (32 B, Skeleton at +4; on x64 the host
 * header is 56 B with Skeleton at +8 - cdataptrs_ModelFileHeader). */
#define VIA_SKEL_OFS  4
#define VIA_HDR_SIZE  32

/* A skeleton the port does not have comes from the cart: cart_skeleton.c */
void *portCartSkeletonFromCart(u32 ns, void *const *known, u32 nknown);
u32 portCartSkeletonBuilt(void);
void portCartSkeletonReset(void);

static void portCdataViaServeSkeletons(void)
{
    static struct { u32 n64; void *host; u32 votes; } pairs[256];
    u32 npairs = 0, i, j, k, changed = 0, fromCart = 0;
    const u32 hskel = cdataHostOff(cdataptrs_ModelFileHeader, CDATA_N(cdataptrs_ModelFileHeader), VIA_SKEL_OFS, 4);

    if (hskel == CDATA_NOFF) {
        return;
    }

    for (i = 0; i < sizeof(sVia) / sizeof(sVia[0]); i++) {
        const struct cdataVia *v = &sVia[i];
        u32 vva = cdataCartAddr(v->name, v->host, v->vaddr);
        if (v->tgtSize != VIA_HDR_SIZE) {
            continue;
        }
        for (j = 0; j < v->count; j++) {
            u32 nv = romdataCdataReadU32(vva + j * v->recSize + v->ptrOff), ns;
            u8 *host;
            void *hs;
            memcpy(&host, v->host + j * v->hostRecSize + v->hostPtrOff, sizeof(host));
            if (nv == 0 || host == NULL) {
                continue;
            }
            ns = romdataCdataReadU32(nv + VIA_SKEL_OFS);
            memcpy(&hs, host + hskel, sizeof(hs));
            if (ns == 0 || hs == NULL) {
                continue;
            }
            for (k = 0; k < npairs && !(pairs[k].n64 == ns && pairs[k].host == hs); k++) {
            }
            if (k == npairs) {
                if (npairs == sizeof(pairs) / sizeof(pairs[0])) {
                    continue;
                }
                pairs[npairs].n64 = ns;
                pairs[npairs].host = hs;
                pairs[npairs++].votes = 0;
            }
            pairs[k].votes++;
        }
    }
    for (i = 0; i < sizeof(sVia) / sizeof(sVia[0]); i++) {
        const struct cdataVia *v = &sVia[i];
        u32 vva = cdataCartAddr(v->name, v->host, v->vaddr);
        if (v->tgtSize != VIA_HDR_SIZE) {
            continue;
        }
        for (j = 0; j < v->count; j++) {
            u32 nv = romdataCdataReadU32(vva + j * v->recSize + v->ptrOff), ns, total = 0, best = 0;
            void *hs, *bestHost = NULL;
            u8 *host;
            memcpy(&host, v->host + j * v->hostRecSize + v->hostPtrOff, sizeof(host));
            if (nv == 0 || host == NULL) {
                continue;
            }
            ns = romdataCdataReadU32(nv + VIA_SKEL_OFS);
            memcpy(&hs, host + hskel, sizeof(hs));
            if (ns == 0) {
                continue;
            }
            for (k = 0; k < npairs; k++) {
                if (pairs[k].n64 == ns) {
                    total += pairs[k].votes;
                    if (pairs[k].votes > best) {
                        best = pairs[k].votes;
                        bestHost = pairs[k].host;
                    }
                }
            }
            if (bestHost == NULL || best < 2 || best * 2 <= total) {
                /* no host skeleton voted for this cart value: a header with
                 * none (one the cart added) takes the cart's own */
                if (hs == NULL) {
                    void *known[256];
                    void *built;
                    for (k = 0; k < npairs; k++) {
                        known[k] = pairs[k].host;
                    }
                    built = portCartSkeletonFromCart(ns, known, npairs);
                    if (built != NULL) {
                        memcpy(host + hskel, &built, sizeof(built));
                        fromCart++;
                        if (romdataCdataVerbose()) {
                            portConLogf("ge: romdata: cdata:   %s record %u: skeleton %08X from the cart -> host %p\n", v->name, j, ns, built);
                        }
                    } else {
                        portConLogf("ge: romdata: cdata: %s record %u: skeleton %08X is not readable from this cart - the model stays unanimated\n",
                                    v->name, j, ns);
                    }
                }
                continue;
            }
            if (bestHost == hs) {
                continue;
            }
            memcpy(host + hskel, &bestHost, sizeof(bestHost));
            changed++;
            if (romdataCdataVerbose()) {
                portConLogf("ge: romdata: cdata:   %s record %u: skeleton %08X -> host %p (was %p)\n", v->name, j, ns, bestHost, hs);
            }
        }
    }
    if (changed) {
        portConLogf("ge: romdata: cdata: model skeletons: %u header(s) re-pointed to this cart's skeleton (%u N64/host pairs seen)\n",
                    changed, npairs);
    }
    if (fromCart) {
        portConLogf("ge: romdata: cdata: model skeletons: %u header(s) with no host skeleton take the cart's own (%u built)\n",
                    fromCart, portCartSkeletonBuilt());
    }
}

void portCdataViaServeFromRom(void)
{
    static const void *seen[1024];
    u32 i, j, k, nseen;

    if (!romdataCdataEnabled()) {
        return;
    }
    for (i = 0; i < sizeof(sVia) / sizeof(sVia[0]); i++) {
        const struct cdataVia *v = &sVia[i];
        u32 vva = cdataCartAddr(v->name, v->host, v->vaddr);
        u32 served = 0, differing = 0, fields = 0, skipped = 0;

        nseen = 0;
        for (j = 0; j < v->count; j++) {
            u32 nv = romdataCdataReadU32(vva + j * v->recSize + v->ptrOff);
            void *host;
            s32 d;

            memcpy(&host, v->host + j * v->hostRecSize + v->hostPtrOff, sizeof(host));
            if (nv == 0 || host == NULL) {
                continue;
            }
            for (k = 0; k < nseen; k++) {
                if (seen[k] == host) {
                    break;
                }
            }
            if (k < nseen) {
                continue;
            }
            if (nseen < sizeof(seen) / sizeof(seen[0])) {
                seen[nseen++] = host;
            }
            romdataCdataKeepPristine(host, v->hostTgtSize); /* the compiled header, for a model that falls back */
            romdataCdataQuietSummary(1);
            d = romdataCdataServe(v->name, nv, host, v->tgtSize, v->hostTgtSize, 1, v->map, v->nmap);
            romdataCdataQuietSummary(0);
            if (d < 0) {
                skipped++;
                continue;
            }
            served++;
            if (d > 0) {
                differing++;
                fields += (u32) d;
            }
        }
        portConLogf("ge: romdata: cdata: %s: %u served (of %u records), %u differ from the compiled ones (%u field(s) imported)%s\n",
                    v->name, served, v->count, differing, fields,
                    skipped ? " - SOME pointers outside the data segment (moved cdata?)" : "");
    }
    portCdataViaServeSkeletons();
}

