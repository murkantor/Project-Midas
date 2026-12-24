/* A cart's character table, checked: head and body pools a mod renumbered,
 * the random head / body picks that read them.
 * Moved out of src/game/chr.c. */

#include <ultra64.h>
#include "port_util.h" /* portEnv*: cached environment switches */
#include <PR/gbi.h>
#include <bondgame.h>
#include <bondconstants.h>
#include <bondtypes.h>
#include <random.h>
#include <snd.h>
#include <math.h>
#include "bondaicommands.h"
#include "bg.h"
#include "cheat.h"
#include "chr.h"
#include "chrai.h"
#include "chraction.h"
#include "chrobjdata.h"
#include "debugmenu_handler.h"
#include "dyn.h"
#include "glass.h"
#include "file2.h"
#include "propobj.h"
#include "explosion.h"
#include "file.h"
#include "gun.h"
#include "initanitable.h"
#include "joy.h"
#include "lv.h"
#include "language.h"
#include "matrixmath.h"
#include "objecthandler.h"
#include "player.h"
/* PORT: these declare functions this file called undeclared (implicit int on 64-bit) */
#include "bgfog.h"
#include "vtxstore.h"
#include <stdio.h> /* GE_INTRODBG diag in chrRenderProp */
#include <stdlib.h> /* getenv - GE_HEADPOOL; realloc - the Co-Op target table */
#include <string.h>   /* strlen - portChrIdDerive's name pairing */
#include "romdata.h"  /* romdataFile - portChrFileSize */
#include "propobj.h"
#include "stan.h"
#include "model.h"
#include "tex.h"
#include "port_game.h"
#include "frametiming.h"
#include "cartconst.h" /* CART_K: the head-hat bounds this cart's chrTick holds */
#include "game_internal.h"

/* HEAD POOLS THAT A MOD RENUMBERED OUT FROM UNDER US.
 * See docs/port/mod-table-indexes.md.
 *
 * random_male_heads / random_female_heads store INDEXES into c_item_entries.
 * An index list is only meaningful while the table it points into keeps its
 * numbering, and a mod is free to renumber that table - Goldfinger does: its
 * pool holds the stock id list (57, 54, 55, 62, ...), but in ITS table those
 * slots are CmechredZ, CmaidZ, CkischarmyZ, CfelixknoxZ - whole BODIES. The
 * cart is consistent with itself because its own code picks heads its own
 * way; the port runs Rare's code, which trusts the list. Bolting a body onto
 * a body's neck socket is Murk's "enemies are tiny and floating", and the
 * same bad pairs are the random first-mission crashes.
 *
 * So: VALIDATE the list against what it points at, and if it does not hold
 * up, DERIVE a replacement from the character table's own self-describing
 * fields. A record can only be a head if it does not itself need one
 * (hasHead != 0); heads are named Chead*Z in Rare's data and in every mod
 * built from it. Goldfinger has 35 such records that its pool never names.
 * A cart whose list validates (stock: 29 of 29) is left completely alone. */
#define PORT_HEADPOOL_CAP 192

s32 portHeadPoolMale[PORT_HEADPOOL_CAP];
s32 portHeadPoolFemale[PORT_HEADPOOL_CAP];
u32 portNumHeadPoolMale = 0;
u32 portNumHeadPoolFemale = 0;
static s32 sPortHeadPoolActive = 0;

/** A head model never needs a head of its own, and Rare names them Chead*Z. */
static s32 portRecordIsHeadShaped(s32 id)
{
    const char *f = c_item_entries[id].filename;
    s32 i;

    if (f == NULL || c_item_entries[id].hasHead == 0) {
        return 0;
    }

    for (i = 0; f[i] != '\0' && f[i + 1] != '\0' && f[i + 2] != '\0' && f[i + 3] != '\0'; i++) {
        if ((f[i] == 'h' || f[i] == 'H') && (f[i + 1] == 'e' || f[i + 1] == 'E')
            && (f[i + 2] == 'a' || f[i + 2] == 'A') && (f[i + 3] == 'd' || f[i + 3] == 'D')) {
            return 1;
        }
    }

    return 0;
}

/* ==== ONE CHECK FOR EVERY CHARACTER ID (docs/port/mod-table-indexes.md) =====
 *
 * Every id the port turns into a character record - a compiled constant
 * (the gunbarrel, Bond's outfits, the cast's variants), a constant read back
 * from the cart's own code, a served list (bodies, heads, MP characters, the
 * cast) or a setup's BodyID/HeadID - goes through portChrIdCheck. It answers
 * "is this id a usable <body|head> in THIS cart's table?" and, when not,
 * derives one from the records themselves. Stock passes everywhere, so stock
 * is never touched.
 *
 * Two strengths, because who chose the id matters:
 *  - PORT_CHRID_NAMED: the cart chose it (its code's li, its served tables,
 *    its setups). Only what would FAULT is refused - no record there, no
 *    header, a garbage name, or a "head" that itself needs a head. A mod is
 *    free to wear anything else (MarioCharacters' invisible head, a Spy Who
 *    Loved Me head that is 10 KB): the caller may have sized buffers for it.
 *  - unnamed: a compiled constant the cart's code no longer confirms, or a
 *    list the PORT draws from (head pools, the body list). Also refused: a
 *    head that is a whole character, i.e. NOT named like a head AND its file
 *    is at least as large as the smallest body in the cart that needs a head
 *    (both signals must agree - the Compilation Pack names every model C2AZ,
 *    The Spy Who Loved Me ships 10-15 KB heads named Chead*). */
static u32 sPortChrCount;
static s32 sPortChrStale = 1;   /* portHeadPoolBuild (boot, soft reset) forgets what was learned */
static u32 sPortChrBodyFloor;   /* smallest file of a record that needs a head; 0 = unknown */
static u32 sPortChrGen;         /* bumped when the table changes (a soft reset into another cart) */

static void portChrTableScan(void)
{
    u32 n = 0;

    while (n < PORT_CHR_RECORDS_CAP && c_item_entries[n].header != NULL) {
        n++;
    }
    if (n != sPortChrCount || sPortChrStale) {
        sPortChrCount = n;
        sPortChrStale = 0;
        sPortChrBodyFloor = (u32) -1;   /* computed on first use: it reads the file table */
        sPortChrGen++;                  /* the once-per-id log lines below start over */
    }
}

/** Records in this cart's character table (the served table, header != NULL). */
s32 portChrRecordCount(void)
{
    portChrTableScan();
    return (s32) sPortChrCount;
}

static s32 portChrNameSane(const char *f)
{
    s32 i;

    if (f == NULL) {
        return 0;
    }
    for (i = 0; f[i] != '\0'; i++) {
        if (i >= 31 || (u8) f[i] <= 0x20 || (u8) f[i] >= 0x7F) {
            return 0;
        }
    }
    return i >= 2;
}

static s32 portChrNameHasHead(const char *f)
{
    s32 i;

    for (i = 0; f[i] != '\0' && f[i + 1] != '\0' && f[i + 2] != '\0' && f[i + 3] != '\0'; i++) {
        if ((f[i] | 0x20) == 'h' && (f[i + 1] | 0x20) == 'e' && (f[i + 2] | 0x20) == 'a' && (f[i + 3] | 0x20) == 'd') {
            return 1;
        }
    }
    return 0;
}

/* ASCII case-insensitive prefix compare (no <strings.h>: PR/os.h declares bcopy & co) */
static s32 portChrNameEq(const char *a, const char *b, s32 n)
{
    s32 i;

    for (i = 0; i < n; i++) {
        if ((a[i] | 0x20) != (b[i] | 0x20)) {
            return 0;
        }
    }
    return 1;
}

/* the record's model file as stored on the cart, 0 = unknown */
static u32 portChrFileSize(s32 id)
{
    const struct romfile *rf = romdataFile(romdataFileIndex(c_item_entries[id].filename));

    return rf != NULL ? rf->size : 0;
}

static u32 portChrBodyFloor(void)
{
    if (sPortChrBodyFloor == (u32) -1) {
        u32 i, floor = 0;

        for (i = 0; i < sPortChrCount; i++) {
            u32 sz;

            if (c_item_entries[i].hasHead != 0 || !portChrNameSane(c_item_entries[i].filename)) {
                continue;
            }
            sz = portChrFileSize((s32) i);
            if (sz != 0 && (floor == 0 || sz < floor)) {
                floor = sz;
            }
        }
        sPortChrBodyFloor = floor;
    }
    return sPortChrBodyFloor;
}

/**
 * Is `id` a usable `kind` (PORT_CHRID_BODY / PORT_CHRID_HEAD, | PORT_CHRID_NAMED)
 * in this cart's table? A head is judged for `body` (-1: any body that needs
 * one); a head on a body that carries its own is never attached, so only
 * the fault checks apply to it.
 */
s32 portChrIdValid(s32 id, s32 kind, s32 body)
{
    const struct ChrModelFileRecord *r;
    s32 named = (kind & PORT_CHRID_NAMED) != 0;

    portChrTableScan();
    if (id < 0 || id >= (s32) sPortChrCount) {
        return 0;
    }
    r = &c_item_entries[id];
    if (r->header == NULL || !portChrNameSane(r->filename)) {
        return 0;
    }
    if ((kind & PORT_CHRID_HEAD) != 0) {
        s32 attached = body < 0 || body >= (s32) sPortChrCount || c_item_entries[body].hasHead == 0;

        if (attached && r->hasHead == 0) {
            return 0;   /* needs a head of its own, so cannot BE one */
        }
        if (attached && !named && !portChrNameHasHead(r->filename)) {
            u32 floor = portChrBodyFloor(), sz = portChrFileSize(id);

            if (floor != 0 && sz >= floor) {
                return 0;   /* a whole character */
            }
        }
    } else if (!named && r->hasHead != 0 && portChrNameHasHead(r->filename)) {
        u32 floor = portChrBodyFloor(), sz = portChrFileSize(id);

        if (floor != 0 && sz != 0 && sz < floor) {
            return 0;   /* a head walked as a whole character */
        }
    }
    return 1;
}

/* a replacement from the records: -1 when the cart has nothing usable */
static s32 portChrIdDerive(s32 kind, s32 body, const char **how)
{
    s32 i, n = (s32) sPortChrCount;

    if ((kind & PORT_CHRID_HEAD) != 0) {
        s32 male = (body >= 0 && body < n) ? c_item_entries[body].isMale : 1;

        /* CfooZ wears CheadfooZ: the pairing Rare's naming and the mods keep */
        if (body >= 0 && body < n && portChrNameSane(c_item_entries[body].filename)) {
            const char *b = c_item_entries[body].filename;
            s32 bl = (s32) strlen(b);

            for (i = 0; i < n && bl >= 3; i++) {
                const char *h = c_item_entries[i].filename;

                if (portChrNameSane(h) && (s32) strlen(h) == bl + 4 && (h[0] | 0x20) == (b[0] | 0x20)
                    && portChrNameEq(h + 1, "head", 4) && portChrNameEq(h + 5, b + 1, bl - 1)
                    && portChrIdValid(i, PORT_CHRID_HEAD, body)) {
                    *how = "its name pair";
                    return i;
                }
            }
        }
        {   /* the head pool (derived when the cart's own list failed) */
            u32 cnt = 0, k;
            const s32 *pool = portHeadPoolIsActive() ? portHeadPool(male, &cnt)
                            : (male ? random_male_heads : random_female_heads);

            if (!portHeadPoolIsActive()) {
                cnt = male ? num_male_heads : num_female_heads;
            }
            for (k = 0; k < cnt; k++) {
                if (portChrIdValid(pool[k], PORT_CHRID_HEAD, body)) {
                    *how = "the head pool";
                    return pool[k];
                }
            }
        }
        for (i = 0; i < n; i++) {
            if (c_item_entries[i].isMale == male && portChrIdValid(i, PORT_CHRID_HEAD, body)) {
                *how = "the first head record";
                return i;
            }
        }
        for (i = 0; i < n; i++) {
            if (portChrIdValid(i, PORT_CHRID_HEAD, body)) {
                *how = "the first head record";
                return i;
            }
        }
        return -1;
    }

    for (i = 0; i < (s32) num_bodies; i++) {
        s32 id = portBodyPoolEntry((u32) i);

        if (portChrIdValid(id, PORT_CHRID_BODY, -1)) {
            *how = "the body list";
            return id;
        }
    }
    for (i = 0; i < n; i++) {
        if (c_item_entries[i].hasHead == 0 && portChrIdValid(i, PORT_CHRID_BODY, -1)) {
            *how = "the first body record";
            return i;
        }
    }
    return -1;
}

/**
 * `id` if it is a usable `kind` here (see portChrIdValid), else one derived
 * from the records - one line per list and id. Returns `id` unchanged when
 * the cart has nothing better, so the caller's own guards still apply.
 */
s32 portChrIdCheck(s32 id, s32 kind, s32 body, const char *list)
{
    static struct { const char *list; s32 id; } seen[64];
    static u32 nseen, gen;
    const char *how = "";
    s32 d;
    u32 i;

    if (portChrIdValid(id, kind, body)) {
        return id;
    }
    if (gen != sPortChrGen) {
        gen = sPortChrGen;
        nseen = 0;
    }
    d = portChrIdDerive(kind, body, &how);
    for (i = 0; i < nseen && (seen[i].list != list || seen[i].id != id); i++) {
    }
    if (i == nseen) {
        if (nseen < 64) {
            seen[nseen].list = list;
            seen[nseen++].id = id;
        }
        portConLogf("ge: chrid: %s: id %d (%s) is not a usable %s in this cart's %u records - %s %d (%s)%s%s\n",
                    list, id,
                    (id >= 0 && id < (s32) sPortChrCount && portChrNameSane(c_item_entries[id].filename))
                        ? c_item_entries[id].filename : "no such record",
                    (kind & PORT_CHRID_HEAD) ? "head" : "body", sPortChrCount,
                    d >= 0 ? "using" : "nothing to derive, kept", d >= 0 ? d : id,
                    d >= 0 ? c_item_entries[d].filename : "-", d >= 0 ? ", from " : "", how);
    }
    return d >= 0 ? d : id;
}

/**
 * A character id at a STOCK `li rt, imm` in the game code: this cart's own
 * value when the instruction is still that li and names a record here (a mod
 * that renumbered its table patches these - Goldfinger's gunbarrel is 37/110,
 * not Rare's 5/78), else the compiled one. *named says which, so the caller
 * can check a compiled guess harder than the cart's own choice.
 */
s32 portChrCodeLi(u32 vaddr, u32 rt, s32 compiled, s32 *named)
{
    static u32 seen[64];
    static u32 nseen, gen;
    s32 v = romdataCodeLi(vaddr, rt, 0, portChrRecordCount() - 1, -1);
    u32 i;

    if (named != NULL) {
        *named = v >= 0;
    }
    if (v >= 0 && v != compiled) {
        if (gen != sPortChrGen) {
            gen = sPortChrGen;
            nseen = 0;
        }
        for (i = 0; i < nseen && seen[i] != vaddr; i++) {
        }
        if (i == nseen && nseen < 64) {
            seen[nseen++] = vaddr;
            portConLogf("ge: chrid: code id at %08X is %d (%s) on this cart, compiled %d\n", vaddr, v,
                        c_item_entries[v].filename != NULL ? c_item_entries[v].filename : "?", compiled);
        }
    }
    return v >= 0 ? v : compiled;
}

/**
 * A character id the code COMPARES against (`li at, imm` before a beq/bne at
 * a stock address): this cart's constant, whatever it is - a mod disables a
 * compare by patching in a value no record has (Goldfinger's cast gates: 153)
 * - else the compiled one. Every compare site found so far loads `at` (r1).
 */
s32 portChrCodeCmp(u32 vaddr, s32 compiled)
{
    return romdataCodeLi(vaddr, 1, -32768, 32767, compiled);
}

static u32 portHeadPoolCheck(const s32 *pool, u32 count, u32 *bad)
{
    u32 i;

    *bad = 0;

    for (i = 0; i < count; i++) {
        /* the shared check: a record that needs a head of its own cannot BE
         * a head, nor can a whole character */
        if (!portChrIdValid(pool[i], PORT_CHRID_HEAD, -1)) {
            (*bad)++;
        }
    }

    return count - *bad;
}

/* A record can pass every test we can run WITHOUT loading its model and still
 * be unusable once loaded - Goldfinger's CheadwreckZ is named like a head and
 * says hasHead, but its model carries 0 rwdata records, and attaching that
 * walks off the end of the model's rwdata block. Only the attach site can see
 * that, so it tells us here and the head is never offered again. */
static u8 sPortHeadBad[PORT_CHR_RECORDS_CAP];

void portHeadPoolMarkBad(s32 id)
{
    if (id >= 0 && id < PORT_CHR_RECORDS_CAP) {
        sPortHeadBad[id] = 1;
    }
}

/** Already rejected once - also what keeps the attach site's line to one. */
s32 portHeadPoolIsBad(s32 id)
{
    return (id >= 0 && id < PORT_CHR_RECORDS_CAP) ? sPortHeadBad[id] : 0;
}

s32 portHeadPoolIsActive(void)
{
    return sPortHeadPoolActive;
}

/**
 * Did the PORT pick this head out of the derived pool? Only then may it be
 * swapped for another: a head the game asked for by name (the gunbarrel, the
 * cast, a setup's HeadID) is the mod's own choice, and its caller may have
 * sized buffers for exactly that model.
 */
s32 portHeadPoolContains(s32 id)
{
    u32 i;

    if (!sPortHeadPoolActive) {
        return 0;
    }

    for (i = 0; i < portNumHeadPoolMale; i++) {
        if (portHeadPoolMale[i] == id) {
            return 1;
        }
    }

    for (i = 0; i < portNumHeadPoolFemale; i++) {
        if (portHeadPoolFemale[i] == id) {
            return 1;
        }
    }

    return 0;
}

/**
 * Another head for this body, skipping `avoid` and anything the attach site
 * has rejected before. -1 when the pool has nothing left to offer.
 */
s32 portHeadPoolPickOther(s32 isMale, s32 avoid)
{
    u32 count = 0;
    const s32 *pool = portHeadPool(isMale, &count);
    u32 i;

    for (i = 0; i < count; i++) {
        s32 id = pool[i];

        if (id != avoid && id >= 0 && id < PORT_CHR_RECORDS_CAP && sPortHeadBad[id] == 0) {
            return id;
        }
    }

    return -1;
}

const s32 *portHeadPool(s32 isMale, u32 *count)
{
    if (isMale != 0 && portNumHeadPoolMale > 0) {
        *count = portNumHeadPoolMale;
        return portHeadPoolMale;
    }

    if (isMale == 0 && portNumHeadPoolFemale > 0) {
        *count = portNumHeadPoolFemale;
        return portHeadPoolFemale;
    }

    /* one sex may have no heads of its own in this cart - fall back to the
     * other rather than to a body */
    if (portNumHeadPoolMale > 0) {
        *count = portNumHeadPoolMale;
        return portHeadPoolMale;
    }

    *count = portNumHeadPoolFemale;
    return portHeadPoolFemale;
}

void portHeadPoolBuild(void)
{
    u32 badmale = 0, badfemale = 0;
    u32 okmale, okfemale;
    s32 i;

    sPortHeadPoolActive = 0;
    portNumHeadPoolMale = 0;
    portNumHeadPoolFemale = 0;
    sPortChrStale = 1;   /* boot / soft reset: this may be another cart's table */

    {   /* GE_HEADPOOL=0: never derive, always use the cart's list as-is */
        const char *e = getenv("GE_HEADPOOL");

        if (e != NULL && e[0] == '0') {
            return;
        }
    }

    okmale = portHeadPoolCheck(random_male_heads, num_male_heads, &badmale);
    okfemale = portHeadPoolCheck(random_female_heads, num_female_heads, &badfemale);

    if (badmale == 0 && badfemale == 0) {
        return; /* the cart's own lists are heads - vanilla, untouched */
    }

    for (i = 0; i < PORT_CHR_RECORDS_CAP && c_item_entries[i].header != NULL; i++) {
        if (!portRecordIsHeadShaped(i)) {
            continue;
        }

        if (c_item_entries[i].isMale != 0) {
            if (portNumHeadPoolMale < PORT_HEADPOOL_CAP) {
                portHeadPoolMale[portNumHeadPoolMale++] = i;
            }
        } else {
            if (portNumHeadPoolFemale < PORT_HEADPOOL_CAP) {
                portHeadPoolFemale[portNumHeadPoolFemale++] = i;
            }
        }
    }

    if (portNumHeadPoolMale == 0 && portNumHeadPoolFemale == 0) {
        portConLogf("ge: heads: %u of %u pool entries are not heads in this cart, and no "
                    "Chead* records were found to replace them - guards may get a body as a head\n",
                    badmale + badfemale, num_male_heads + num_female_heads);
        return;
    }

    sPortHeadPoolActive = 1;
    portConLogf("ge: heads: %u of %u served pool entries are NOT heads in this cart (a renumbered "
                "character table) - derived %u male / %u female heads from the records instead\n",
                badmale + badfemale, num_male_heads + num_female_heads,
                portNumHeadPoolMale, portNumHeadPoolFemale);
    (void) okmale;
    (void) okfemale;
}

/* list_of_bodies is the same kind of index list as the head pools (served
 * from the cart, drawn from by get_current_random_body for every setup guard
 * with BodyID 0xFFFF): checked the same way, and when an entry is not a
 * usable body here, the usable entries (else the records that need a head)
 * become the list. num_bodies follows, so initguards' draw stays in range. */
static s32 sPortBodyPool[PORT_CHR_RECORDS_CAP];
static s32 sPortBodyPoolActive = 0;

s32 portBodyPoolEntry(u32 i)
{
    return sPortBodyPoolActive ? sPortBodyPool[i] : list_of_bodies[i];
}

void portBodyPoolBuild(void)
{
    u32 i, bad = 0, n = 0;

    sPortBodyPoolActive = 0;
    {
        const char *e = getenv("GE_HEADPOOL");   /* the same A/B knob as the head pools */

        if (e != NULL && e[0] == '0') {
            return;
        }
    }
    for (i = 0; i < num_bodies; i++) {
        if (portChrIdValid(list_of_bodies[i], PORT_CHRID_BODY, -1)) {
            if (n < PORT_CHR_RECORDS_CAP) {
                sPortBodyPool[n++] = list_of_bodies[i];
            }
        } else {
            bad++;
        }
    }
    if (bad == 0) {
        return;   /* vanilla, untouched */
    }
    if (n == 0) {
        s32 r, cnt = portChrRecordCount();

        for (r = 0; r < cnt && n < PORT_CHR_RECORDS_CAP; r++) {
            if (c_item_entries[r].hasHead == 0 && portChrIdValid(r, PORT_CHRID_BODY, -1)) {
                sPortBodyPool[n++] = r;
            }
        }
    }
    portConLogf("ge: chrid: body list: %u of %u entries are not usable bodies in this cart - %u %s\n",
                bad, num_bodies, n, n == 0 ? "left, list kept" : "bodies used instead");
    if (n > 0) {
        sPortBodyPoolActive = 1;
        num_bodies = n;
    }
}


