/**
 * romfile_setup.c - the setup-file preprocess pass.
 *
 * A setup file (Usetup<lvl>Z / Ump_setup<lvl>Z) arrives from the ROM as the N64
 * memory image: big-endian, with every internal reference a file offset. The
 * game's loader (prop.c) rebases the offsets itself, so this pass only fixes
 * byte order, producing the same host layout the compiled-in setups
 * (assets/obseg/setup/*.c) have so the rest of the game is unchanged.
 *
 * That layout is not "swap every word": the setup generator wrapped some words
 * in _mkword()/_mkshort() (byte order kept) and wrote others as plain u32s. So
 * each word of each record type has a kind:
 *   K32  native u32/f32/offset     K16  two u16
 *   K8   four bytes                KSK  a u16 then two bytes
 *   KKS  two bytes then a u16
 * The per-type tables are derived from data, not hand-written:
 * scripts/port/gen_setup_kinds.py compares the compiled objects with the ROM
 * files for all 34 retail setups and writes port/generated/setup_kinds.h.
 * The fixed-layout sections (pads, paths, name tables...) are hard-coded below
 * and checked by the same script.
 *
 * Special cases handled here:
 *  - propdef word 0 is always {u16 scale; u8 hidden; u8 type} (KSK),
 *    whatever the table says.
 *  - the CREDITS intro record's word 1 is a file offset to a CreditsEntry
 *    table; bondview_r.c needs a real pointer, so it is resolved here (the
 *    only pointer this pass resolves) and the table is swapped up to its
 *    {0,0} terminator.
 *  - UsetupsevbunkerZ.c's OBJECTIVE_DEPOSIT_OBJECT record (index 13) has a
 *    wrong header in the compiled-in data (reads as type 0); the ROM is
 *    correct, so nothing is needed.
 *
 * Probe (GE_ROMDATA_FALLBACK builds): while the compiled-in setup is still
 * linked, every section of the converted image is compared against it,
 * following pointers on both sides. "identical" means the conversion is
 * correct; a modded ROM is expected to report DIFFERS.
 */
#include <stdio.h>
#include "port_util.h"
#include <stdlib.h>
#include <string.h>
#include <ultra64.h>
#include "bondtypes.h"
#include "port_hostptr.h"
#include "../generated/setup_kinds.h"

/* port_console.c: prints to stderr like the fprintf it replaced, and also
 * keeps a silent copy in the tilde console's log. */
extern void portConLogf(const char *fmt, ...);

extern s32 sizepropdef(PropDefHeaderRecord *pdef); /* loadobjectmodel.c: size in words by type */

#define SETUP_HDR_WORDS 10 /* struct stagesetup: 10 offsets */
enum { H_WP = 0, H_WG, H_INTRO, H_PD, H_PATHS, H_AI, H_PADS, H_BPADS, H_PN, H_BPN };

static void kindApply(u8 *w, int kind)
{
    u8 t;
    switch (kind) {
    case SETUP_KIND_K32:
        t = w[0]; w[0] = w[3]; w[3] = t;
        t = w[1]; w[1] = w[2]; w[2] = t;
        break;
    case SETUP_KIND_K16:
        t = w[0]; w[0] = w[1]; w[1] = t;
        t = w[2]; w[2] = w[3]; w[3] = t;
        break;
    case SETUP_KIND_KSK:
        t = w[0]; w[0] = w[1]; w[1] = t;
        break;
    case SETUP_KIND_KKS:
        t = w[2]; w[2] = w[3]; w[3] = t;
        break;
    default:
        break; /* K8 */
    }
}

static void k32Run(u8 *p, u32 words)
{
    while (words--) {
        kindApply(p, SETUP_KIND_K32);
        p += 4;
    }
}

struct conv {
    u8 *d;
    u32 size;
    const char *name;
    u32 hdr[SETUP_HDR_WORDS]; /* native offsets after step 1 */
    u32 pdWords, introWords;  /* walked lengths, for the probe */
    u32 npads, nbpads, nwp, nwg, npaths, nai;
    int bad;
};

static int inb(struct conv *c, u32 off, u32 len, const char *what)
{
    if (off > c->size || len > c->size - off) {
        if (!c->bad) {
            portConLogf("ge: romdata: setup %s: %s at 0x%X (+%u) is outside the %u-byte file\n", c->name, what, off, len, c->size);
        }
        c->bad++;
        return 0;
    }
    return 1;
}

/* a -1-terminated s32 list (BE) */
static void listConvert(struct conv *c, u32 off, const char *what)
{
    u32 o = off;
    for (;;) {
        s32 v;
        if (!inb(c, o, 4, what)) return;
        v = (s32) portBe32(c->d + o);
        kindApply(c->d + o, SETUP_KIND_K32);
        o += 4;
        if (v < 0) return;
    }
}

/* a pad list: `size`-byte big-endian records of 32-bit words up to the one
 * whose plink (+36) is 0; `count` gets the records before that terminator */
static void convertPadList(struct conv *c, u32 o, u32 size, const char *what, u32 *count)
{
    for (;;) {
        u32 plink;
        if (!inb(c, o, size, what)) return;
        plink = portBe32(c->d + o + 36);
        k32Run(c->d + o, size / 4);
        o += size;
        if (plink == 0) return;
        (*count)++;
    }
}

static void convertPads(struct conv *c)
{
    convertPadList(c, c->hdr[H_PADS], 44, "pad", &c->npads);
}

static void convertBoundPads(struct conv *c)
{
    convertPadList(c, c->hdr[H_BPADS], 68, "boundpad", &c->nbpads);
}

static void convertWaypoints(struct conv *c)
{
    u32 o = c->hdr[H_WP];
    for (;;) {
        s32 padid;
        u32 nb;
        if (!inb(c, o, 16, "waypoint")) return;
        padid = (s32) portBe32(c->d + o);
        nb = portBe32(c->d + o + 4);
        k32Run(c->d + o, 4);
        o += 16;
        if (padid < 0) return;
        listConvert(c, nb, "waypoint neighbours");
        c->nwp++;
    }
}

static void convertWaygroups(struct conv *c)
{
    u32 o = c->hdr[H_WG];
    for (;;) {
        u32 nb, wp;
        if (!inb(c, o, 12, "waygroup")) return;
        nb = portBe32(c->d + o);
        wp = portBe32(c->d + o + 4);
        k32Run(c->d + o, 3);
        o += 12;
        if (nb == 0) return;
        listConvert(c, nb, "waygroup neighbours");
        listConvert(c, wp, "waygroup waypoints");
        c->nwg++;
    }
}

static void convertPaths(struct conv *c)
{
    u32 o = c->hdr[H_PATHS];
    for (;;) {
        u32 wp;
        if (!inb(c, o, 8, "path")) return;
        wp = portBe32(c->d + o);
        kindApply(c->d + o, SETUP_KIND_K32);
        kindApply(c->d + o + 4, SETUP_KIND_KKS); /* u8 ID, u8 isLoop, u16 len */
        o += 8;
        if (wp == 0) return;
        listConvert(c, wp, "path waypoints");
        c->npaths++;
    }
}

static void convertAilists(struct conv *c)
{
    u32 o = c->hdr[H_AI];
    for (;;) {
        u32 al;
        if (!inb(c, o, 8, "ailist")) return;
        al = portBe32(c->d + o);
        k32Run(c->d + o, 2); /* the streams themselves are bytes */
        o += 8;
        if (al == 0) return;
        c->nai++;
    }
}

static void convertNames(struct conv *c, u32 off, const char *what)
{
    u32 o = off;
    if (off == 0) return;
    for (;;) {
        u32 p;
        if (!inb(c, o, 4, what)) return;
        p = portBe32(c->d + o);
        kindApply(c->d + o, SETUP_KIND_K32);
        o += 4;
        if (p == 0) return;
    }
}

static void convertPropDefs(struct conv *c)
{
    u32 o = c->hdr[H_PD];
    u32 n = 0;
    for (;;) {
        u32 type, words, w;
        if (!inb(c, o, 4, "propdef")) return;
        type = c->d[o + 3];
        if (type >= SETUP_PROPDEF_TYPES) {
            portConLogf("ge: romdata: setup %s: propdef %u has type %u (max %d) - stopping the walk\n", c->name, n, type, SETUP_PROPDEF_TYPES - 1);
            c->bad++;
            return;
        }
        words = kSetupPropdefKinds[type].words;
        if (!inb(c, o, words * 4, "propdef record")) return;
        kindApply(c->d + o, SETUP_KIND_KSK); /* {u16 scale; u8 hidden; u8 type} on every type */
        for (w = 1; w < words; w++) {
            kindApply(c->d + o + w * 4, kSetupPropdefKinds[type].kind[w]);
        }
        o += words * 4;
        n++;
        if (type == SETUP_PROPDEF_TYPES - 1) { /* PROPDEF_END */
            c->pdWords = (o - c->hdr[H_PD]) / 4;
            return;
        }
    }
}

/** A raw (N64 image, inflated) setup file: how many of its PROPDEF_PROP / PROPDEF_MONITOR
 * records carry object model `model` - read without converting or loading the file
 * (game_modes.c portModeSupportScan: which arenas carry a mode's objects). */
s32 romfileSetupRawModelCount(const u8 *d, u32 size, s32 model)
{
    u32 o, type, words;
    s32 n = 0;

    if (d == NULL || size < SETUP_HDR_WORDS * 4) {
        return 0;
    }
    o = ((u32) d[H_PD * 4] << 24) | ((u32) d[H_PD * 4 + 1] << 16) | ((u32) d[H_PD * 4 + 2] << 8) | d[H_PD * 4 + 3];
    while (o >= SETUP_HDR_WORDS * 4 && o + 8 <= size) {
        type = d[o + 3];
        if (type >= SETUP_PROPDEF_TYPES - 1) {   /* PROPDEF_END, or not a record */
            break;
        }
        words = kSetupPropdefKinds[type].words;
        if (words == 0 || o + words * 4 > size) {
            break;
        }
        if ((type == PROPDEF_PROP || type == PROPDEF_MONITOR) && (s32) (s16) (((u16) d[o + 4] << 8) | d[o + 5]) == model) {
            n++;
        }
        o += words * 4;
    }
    return n;
}

static void convertCredits(struct conv *c, u32 off)
{
    u32 o = off;
    for (;;) {
        u32 t1, t2;
        if (!inb(c, o, 12, "credits entry")) return;
        t1 = ((u32) c->d[o] << 8) | c->d[o + 1];
        t2 = ((u32) c->d[o + 2] << 8) | c->d[o + 3];
        kindApply(c->d + o, SETUP_KIND_K16);
        kindApply(c->d + o + 4, SETUP_KIND_K16);
        kindApply(c->d + o + 8, SETUP_KIND_K16);
        o += 12;
        if (t1 == 0 && t2 == 0) return;
    }
}

static void convertIntro(struct conv *c)
{
    u32 o = c->hdr[H_INTRO];
    u32 n = 0;
    for (;;) {
        u32 type, words, w;
        if (!inb(c, o, 4, "intro")) return;
        type = c->d[o + 3];
        if (type >= SETUP_INTRO_TYPES) {
            portConLogf("ge: romdata: setup %s: intro %u has type %u (max %d) - stopping the walk\n", c->name, n, type, SETUP_INTRO_TYPES - 1);
            c->bad++;
            return;
        }
        words = kSetupIntroKinds[type].words;
        if (!inb(c, o, words * 4, "intro record")) return;
        if (type == 8) { /* INTROTYPE_CREDITS: word 1 = offset of the CreditsEntry table */
            u32 tbl = portBe32(c->d + o + 4);
            u32 ptr;
            convertCredits(c, tbl);
            ptr = (u32) (uintptr_t) (c->d + tbl);
            memcpy(c->d + o + 4, &ptr, 4); /* promoted here: bondview_r.c's PC arm reads a pointer */
            kindApply(c->d + o, kSetupIntroKinds[type].kind[0]);
        } else {
            for (w = 0; w < words; w++) {
                kindApply(c->d + o + w * 4, kSetupIntroKinds[type].kind[w]);
            }
        }
        o += words * 4;
        n++;
        if (type == SETUP_INTRO_TYPES - 1) { /* INTROTYPE_END */
            c->introWords = (o - c->hdr[H_INTRO]) / 4;
            return;
        }
    }
}

/* ==== the probe ======================================================== */

static u32 probeMismatch(const u8 *a, const u8 *b, u32 n)
{
    u32 i, m = 0;
    for (i = 0; i < n; i++) {
        if (a[i] != b[i]) m++;
    }
    return m;
}

/* -1-terminated s32 lists behind two pointers */
static u32 probeList(const s32 *a, const s32 *b)
{
    u32 m = 0;
    for (;;) {
        if (*a != *b) m++;
        if (*a < 0 || *b < 0) return m;
        a++;
        b++;
    }
}

static void romfileSetupProbe(struct conv *c, const u8 *compiled)
{
    const struct stagesetup *cs = (const struct stagesetup *) compiled;
    const u8 *d = c->d;
    u32 i, m;
    u32 total = 0;
    char report[512];
    int rl = 0;

#define REP(what, mm) do { total += (mm); if ((mm) != 0 && rl < (int) sizeof(report) - 40) rl += snprintf(report + rl, sizeof(report) - rl, " %s=%u", what, (unsigned) (mm)); } while (0)

    /* propDefs + intro: whole regions, no pointers in them (credits aside).
     * A mod's file can be longer than the compiled one, so every loop below
     * must also stop at the compiled side's terminator or it reads out of
     * bounds. */
    {
        const u8 *cp = (const u8 *) cs->propDefs;
        u32 cw = 0;
        for (;;) { /* the compiled walk, by the same type table */
            u32 type = cp[cw * 4 + 3];
            u32 words = kSetupPropdefKinds[type < SETUP_PROPDEF_TYPES ? type : 0].words;
            cw += words;
            if (type >= SETUP_PROPDEF_TYPES - 1 || cw >= c->pdWords + 4096) {
                break;
            }
        }
        m = probeMismatch(cp, d + c->hdr[H_PD], (cw < c->pdWords ? cw : c->pdWords) * 4);
        m += (cw > c->pdWords ? cw - c->pdWords : c->pdWords - cw) * 4;
        REP("propDefs", m);
    }
    {
        const u8 *ci = (const u8 *) cs->intro;
        const u8 *di = d + c->hdr[H_INTRO];
        u32 o = 0;
        m = 0;
        while (o < c->introWords * 4) {
            if (ci[o + 3] != di[o + 3]) { /* the compiled record stream diverged: stop, count the rest */
                m += c->introWords * 4 - o;
                break;
            }
            u32 type = di[o + 3];
            u32 words = kSetupIntroKinds[type < SETUP_INTRO_TYPES ? type : 0].words;
            if (type == 8) {
                const CreditsEntry *ca = *(CreditsEntry *const *) (ci + o + 4);
                const CreditsEntry *da = *(CreditsEntry *const *) (di + o + 4);
                m += probeMismatch(ci + o, di + o, 4);
                for (;;) {
                    m += probeMismatch((const u8 *) ca, (const u8 *) da, sizeof(CreditsEntry));
                    if ((ca->TextId1 == 0 && ca->TextId2 == 0) || (da->TextId1 == 0 && da->TextId2 == 0)) break;
                    ca++;
                    da++;
                }
            } else {
                m += probeMismatch(ci + o, di + o, words * 4);
            }
            o += words * 4;
        }
        REP("intro", m);
    }
    /* pads / boundpads: everything but plink (compared as strings) and stan */
    {
        const PadRecord *cp = cs->pads;
        const PadRecord *dp = (const PadRecord *) (d + c->hdr[H_PADS]);
        m = 0;
        for (i = 0; i < c->npads; i++) {
            if (cp[i].plink == NULL) {
                m += c->npads - i; /* the compiled list is shorter */
                break;
            }
            m += probeMismatch((const u8 *) &cp[i], (const u8 *) &dp[i], 36);
            m += strcmp(cp[i].plink, (const char *) d + (u32) (uintptr_t) dp[i].plink) != 0;
        }
        REP("pads", m);
        m = 0;
        {
            const BoundPadRecord *cb = cs->boundpads;
            const BoundPadRecord *db = (const BoundPadRecord *) (d + c->hdr[H_BPADS]);
            for (i = 0; i < c->nbpads; i++) {
                if (cb[i].plink == NULL) {
                    m += c->nbpads - i;
                    break;
                }
                m += probeMismatch((const u8 *) &cb[i], (const u8 *) &db[i], 36);
                m += probeMismatch((const u8 *) &cb[i].bbox, (const u8 *) &db[i].bbox, 24);
                m += strcmp(cb[i].plink, (const char *) d + (u32) (uintptr_t) db[i].plink) != 0;
            }
        }
        REP("boundpads", m);
    }
    /* waypoints / waygroups / paths: values + the lists behind the pointers */
    {
        const waypoint *cw = cs->pathwaypoints;
        const waypoint *dw = (const waypoint *) (d + c->hdr[H_WP]);
        m = 0;
        for (i = 0; i < c->nwp; i++) {
            if (cw[i].padID < 0) {
                m += c->nwp - i;
                break;
            }
            m += (cw[i].padID != dw[i].padID) + (cw[i].groupNum != dw[i].groupNum) + (cw[i].dist != dw[i].dist);
            m += probeList(cw[i].neighbours, (const s32 *) (d + (u32) (uintptr_t) dw[i].neighbours));
        }
        REP("waypoints", m);
        {
            const waygroup *cg = cs->waypointgroups;
            const waygroup *dg = (const waygroup *) (d + c->hdr[H_WG]);
            m = 0;
            for (i = 0; i < c->nwg; i++) {
                if (cg[i].neighbours == NULL) {
                    m += c->nwg - i;
                    break;
                }
                m += (cg[i].dist != dg[i].dist);
                m += probeList(cg[i].neighbours, (const s32 *) (d + (u32) (uintptr_t) dg[i].neighbours));
                m += probeList(cg[i].waypoints, (const s32 *) (d + (u32) (uintptr_t) dg[i].waypoints));
            }
            REP("waygroups", m);
        }
        {
            const PathRecord *cp = cs->patrolpaths;
            const PathRecord *dp = (const PathRecord *) (d + c->hdr[H_PATHS]);
            m = 0;
            for (i = 0; i < c->npaths; i++) {
                if (cp[i].waypoints == NULL) {
                    m += c->npaths - i;
                    break;
                }
                m += (cp[i].ID != dp[i].ID) + (cp[i].isLoop != dp[i].isLoop);
                m += probeList(cp[i].waypoints, (const s32 *) (d + (u32) (uintptr_t) dp[i].waypoints));
            }
            REP("paths", m);
        }
        {
            const AIListRecord *ca = cs->ailists;
            const AIListRecord *da = (const AIListRecord *) (d + c->hdr[H_AI]);
            m = 0;
            for (i = 0; i < c->nai; i++) {
                if (ca[i].ailist == NULL) {
                    m += c->nai - i;
                    break;
                }
                m += (ca[i].ID != da[i].ID);
            }
            REP("ailist-ids", m);
        }
    }
#undef REP
    if (total == 0) {
        portConLogf("ge: romdata: setup %-16s identical to the compiled-in file (%u propdef words, %u intro words, %u pads, %u boundpads, %u waypoints, %u paths, %u ailists)\n",
                c->name, c->pdWords, c->introWords, c->npads, c->nbpads, c->nwp, c->npaths, c->nai);
    } else {
        portConLogf("ge: romdata: setup %-16s DIFFERS from the compiled-in file:%s (a mod - expected - or a converter bug: scripts/port/gen_setup_kinds.py)\n",
                c->name, report);
    }
}

/* ==== entry ============================================================ */

/* data = the inflated file in its memp bank (the loader rebases offsets
 * after this); compiled = the linked-in copy for the probe, or NULL */
s32 romfileSetupConvert(u8 *data, u32 size, const char *name, const u8 *compiled)
{
    struct conv c;
    u32 i;

    /* the credits table pointer is stored as a 32-bit word: the buffer must be
     * inside the pinned window (port_hostptr.h) or it would truncate */
    if (!PORT_IS_HOST_ADDR32(data) || !PORT_IS_HOST_ADDR32(data + size)) {
        portConLogf("ge: romdata: setup %s: buffer %p is outside the 32-bit window - pointers would truncate\n", name, (void *) data);
        return 0;
    }
    memset(&c, 0, sizeof(c));
    c.d = data;
    c.size = size;
    c.name = name;

    if (size < SETUP_HDR_WORDS * 4) {
        portConLogf("ge: romdata: setup %s: %u bytes is no setup file\n", name, size);
        return 0;
    }
    for (i = 0; i < SETUP_HDR_WORDS; i++) {
        c.hdr[i] = portBe32(data + i * 4);
        kindApply(data + i * 4, SETUP_KIND_K32);
        if (c.hdr[i] >= size && !(i >= H_PN && c.hdr[i] == 0)) {
            portConLogf("ge: romdata: setup %s: header offset %u = 0x%X is outside the %u-byte file - not a setup?\n", name, i, c.hdr[i], size);
            return 0;
        }
    }
    convertPads(&c);
    convertBoundPads(&c);
    convertWaypoints(&c);
    convertWaygroups(&c);
    convertPaths(&c);
    convertAilists(&c);
    convertNames(&c, c.hdr[H_PN], "padnames");
    convertNames(&c, c.hdr[H_BPN], "boundpadnames");
    convertPropDefs(&c);
    convertIntro(&c);

    if (c.bad) {
        portConLogf("ge: romdata: setup %s: %d bounds problems during conversion - expect trouble\n", name, c.bad);
    }
    if (compiled != NULL) {
        romfileSetupProbe(&c, compiled);
    } else {
        portConLogf("ge: romdata: setup %-16s converted (%u propdef words, %u intro words, %u pads)\n", name, c.pdWords, c.introWords, c.npads);
    }
    return c.bad == 0;
}

/* ==== 64-bit: host-layout setup ======================================== */

#include "port_widen.h"
#if PORT_WIDEN
/* The image converted above is the N64 layout, and on 64-bit the game's
 * structs no longer overlay it (a stagesetup is 80 bytes, an ObjectRecord 144).
 * So the setup is rebuilt in a pinned host-layout block: the header and every
 * table with pointer members (pads, boundpads, waypoints, waygroups, paths,
 * ailists, name tables, the propdef stream) are copied record by record with
 * the layout64.h maps, and the offsets they hold become real pointers into the
 * image, where the -1 lists, names, AI streams and intro records stay. prop.c
 * then uses the result as it uses a compiled-in setup (SETUP_PROMOTE passes
 * pointers through). The propdef stream is walked by the N64 word counts
 * (kSetupPropdefKinds) here and by sizepropdef's host strides afterwards,
 * which come from the same table (romfileSetupHostWords). */

/* Objective records objective.c links through its own structs: the 'next'
 * pointer is the last N64 word, at a wider offset on 64-bit. Without these
 * the link lands on the following record's header (Dam's propdef stream
 * starts with five objective texts, so nothing after them loaded). */
static const struct portLayoutSpan kSpans_setup_objective_text[] = {{0, 0, 12}, {12, offsetof(struct setup_objective_text, next), 4}};
static const struct portLayout kLayout_setup_objective_text = { "setup_objective_text", 16, sizeof(struct setup_objective_text), 2, kSpans_setup_objective_text };
static const struct portLayoutSpan kSpans_criteria_roomentered[] = {{0, 0, 12}, {12, offsetof(struct criteria_roomentered, next), 4}};
static const struct portLayout kLayout_criteria_roomentered = { "criteria_roomentered", 16, sizeof(struct criteria_roomentered), 2, kSpans_criteria_roomentered };
static const struct portLayoutSpan kSpans_criteria_deposit[] = {{0, 0, 16}, {16, offsetof(struct criteria_deposit, next), 4}};
static const struct portLayout kLayout_criteria_deposit = { "criteria_deposit", 20, sizeof(struct criteria_deposit), 2, kSpans_criteria_deposit };

/* propdef types with pointer members and the struct the game reads them as;
 * the rest keep the N64 layout (no pointers, walked by their word count) */
static const struct portLayout *const kSetupHostLayout[SETUP_PROPDEF_TYPES] = {
    [PROPDEF_WATCH_MENU_OBJECTIVE_TEXT]           = &kLayout_setup_objective_text,
    [PROPDEF_OBJECTIVE_ENTER_ROOM]                = &kLayout_criteria_roomentered,
    [PROPDEF_OBJECTIVE_DEPOSIT_OBJECT_IN_ROOM]    = &kLayout_criteria_deposit,
    [PROPDEF_DOOR]                 = &kLayout_DoorRecord,
    [PROPDEF_PROP]                 = &kLayout_ObjectRecord,
    [PROPDEF_KEY]                  = &kLayout_KeyRecord,
    [PROPDEF_ALARM]                = &kLayout_ObjectRecord,
    [PROPDEF_CCTV]                 = &kLayout_CCTVRecord,
    [PROPDEF_MAGAZINE]             = &kLayout_AmmoCrateRecord,
    [PROPDEF_COLLECTABLE]          = &kLayout_WeaponObjRecord,
    [PROPDEF_GUARD]                = &kLayout_GuardRecord,
    [PROPDEF_MONITOR]              = &kLayout_MonitorObjRecord,
    [PROPDEF_MULTI_MONITOR]        = &kLayout_MultiMonitorObjRecord,
    [PROPDEF_RACK]                 = &kLayout_ObjectRecord,
    [PROPDEF_AUTOGUN]              = &kLayout_AutogunRecord,
    [PROPDEF_LINK]                 = &kLayout_LinkRecord,
    [PROPDEF_HAT]                  = &kLayout_HatRecord,
    [PROPDEF_SWITCH]               = &kLayout_LinkRecord,
    [PROPDEF_AMMO]                 = &kLayout_MultiAmmoCrateRecord,
    [PROPDEF_ARMOUR]               = &kLayout_BodyArmourRecord,
    [PROPDEF_TAG]                  = &kLayout_TagObjectRecord,
    [PROPDEF_OBJECTIVE_START]      = &kLayout_MissionObjectiveRecord,
    [PROPDEF_OBJECTIVE_PHOTOGRAPH] = &kLayout_PhotographObjectRecord,
    [PROPDEF_GAS_RELEASING]        = &kLayout_ObjectRecord,
    [PROPDEF_RENAME]               = &kLayout_RenameObjectRecord,
    [PROPDEF_LOCK_DOOR]            = &kLayout_LockDoorRecord,
    [PROPDEF_VEHICHLE]             = &kLayout_VehichleRecord,
    [PROPDEF_AIRCRAFT]             = &kLayout_AircraftRecord,
    [PROPDEF_GLASS]                = &kLayout_GlassRecord,
    [PROPDEF_SAFE]                 = &kLayout_SafeRecord,
    [PROPDEF_SAFE_ITEM]            = &kLayout_SafeObjectRecord,
    [PROPDEF_TANK]                 = &kLayout_TankRecord,
    [PROPDEF_TINTED_GLASS]         = &kLayout_TintedGlassRecord,
};

/* sizepropdef's 64-bit arm: the host stride of a propdef record, in words */
s32 romfileSetupHostWords(u32 type)
{
    if (type >= SETUP_PROPDEF_TYPES) {
        return 1; /* the N64 default: sizeof(PropDefHeaderRecord) / 4 */
    }
    if (kSetupHostLayout[type] != NULL) {
        return kSetupHostLayout[type]->size64 / 4;
    }
    return kSetupPropdefKinds[type].words;
}

extern void portSetupFixPropDefWords(u32 type, u32 *pd); /* prop.c */

struct wsect { u32 off; u32 n; u32 bytes; };


/* count a section's records up to and including its terminator */
static u32 wsCount(struct conv *c, u32 off, u32 rec, u32 termOff, int termIsNeg)
{
    u32 n = 0;
    for (;;) {
        u32 v;
        if (off + (n + 1) * rec > c->size) {
            c->bad++;
            return n;
        }
        memcpy(&v, c->d + off + n * rec + termOff, 4);
        n++;
        if (termIsNeg ? ((s32) v < 0) : (v == 0)) {
            return n;
        }
    }
}

static void *wsPtr(struct conv *c, u32 off)
{
    if (off == 0) {
        return NULL;
    }
    if (off >= c->size) {
        c->bad++;
    }
    return c->d + off;
}

#define WS_PTR(field) (field) = wsPtr(c, (u32) (uintptr_t) (field))

void *romfileSetupWiden(u8 *data, u32 size, const char *name, s32 fileidx)
{
    struct conv cv, *c = &cv;
    u32 i, o, total;
    u32 nwp, nwg, npath, nai, npad, nbpad, npn, nbpn, pdBytes, pdN, inBytes, inN;
    u8 *block, *cur;
    stagesetup *hs;
    static s32 announced;

    memset(c, 0, sizeof(*c));
    c->d = data;
    c->size = size;
    c->name = name;
    for (i = 0; i < SETUP_HDR_WORDS; i++) {
        memcpy(&c->hdr[i], data + i * 4, 4);
    }

    /* measure */
    nwp = wsCount(c, c->hdr[H_WP], 16, 0, 1);
    nwg = wsCount(c, c->hdr[H_WG], 12, 0, 0);
    npath = wsCount(c, c->hdr[H_PATHS], 8, 0, 0);
    nai = wsCount(c, c->hdr[H_AI], 8, 0, 0);
    npad = wsCount(c, c->hdr[H_PADS], 44, 36, 0);
    nbpad = wsCount(c, c->hdr[H_BPADS], 68, 36, 0);
    npn = c->hdr[H_PN] ? wsCount(c, c->hdr[H_PN], 4, 0, 0) : 0;
    nbpn = c->hdr[H_BPN] ? wsCount(c, c->hdr[H_BPN], 4, 0, 0) : 0;
    /* intro records: only INTROTYPE_CAMERA has pointer members (its lang
     * slots and prev link); the rest keep the N64 layout, which is what
     * bondview_r.c's sizeof steps expect for them */
    inBytes = 0;
    inN = 0;
    for (o = c->hdr[H_INTRO];;) {
        u32 type, words;
        if (o + 4 > c->size) {
            c->bad++;
            break;
        }
        type = data[o + 3];
        if (type >= SETUP_INTRO_TYPES) {
            c->bad++;
            break;
        }
        words = kSetupIntroKinds[type].words;
        inBytes += (type == INTROTYPE_CAMERA) ? kLayout_SetupIntroCamera.size64 : words * 4;
        inN++;
        o += words * 4;
        if (type == SETUP_INTRO_TYPES - 1) {
            break;
        }
    }
    pdBytes = 0;
    pdN = 0;
    for (o = c->hdr[H_PD];;) {
        u32 type, words;
        if (o + 4 > c->size) {
            c->bad++;
            break;
        }
        type = data[o + 3];
        if (type >= SETUP_PROPDEF_TYPES) {
            c->bad++;
            break;
        }
        words = kSetupPropdefKinds[type].words;
        pdBytes += (u32) romfileSetupHostWords(type) * 4;
        pdN++;
        o += words * 4;
        if (type == SETUP_PROPDEF_TYPES - 1) {
            break;
        }
    }
    if (c->bad) {
        portConLogf("ge: romdata: setup %s: %d bounds problems measuring the host layout - cannot run\n", name, c->bad);
        exit(1);
    }

    total = sizeof(stagesetup) + 8
          + nwp * sizeof(waypoint) + 8 + nwg * sizeof(waygroup) + 8
          + npath * sizeof(PathRecord) + 8 + nai * sizeof(AIListRecord) + 8
          + npad * sizeof(PadRecord) + 8 + nbpad * sizeof(BoundPadRecord) + 8
          + npn * sizeof(pname) + 8 + nbpn * sizeof(pname) + 8 + pdBytes + 8 + inBytes + 8;
    block = (u8 *) portWidenAlloc(PORT_WIDEN_TAG_SETUP, (u32) fileidx, total, "setup");
    hs = (stagesetup *) block;
    cur = block + sizeof(stagesetup);

    cur = portAlign8(cur);
    hs->pathwaypoints = (waypoint *) cur;
    for (i = 0; i < nwp; i++, cur += sizeof(waypoint)) {
        waypoint *w = (waypoint *) cur;
        portWidenCopy(w, data + c->hdr[H_WP] + i * 16, &kLayout_waypoint, 16);
        WS_PTR(w->neighbours);
    }
    cur = portAlign8(cur);
    hs->waypointgroups = (waygroup *) cur;
    for (i = 0; i < nwg; i++, cur += sizeof(waygroup)) {
        waygroup *g = (waygroup *) cur;
        portWidenCopy(g, data + c->hdr[H_WG] + i * 12, &kLayout_waygroup, 12);
        WS_PTR(g->neighbours);
        WS_PTR(g->waypoints);
    }
    cur = portAlign8(cur);
    hs->intro = (s32 *) cur;
    for (o = c->hdr[H_INTRO], i = 0; i < inN; i++) {
        u32 type = data[o + 3];
        u32 words = kSetupIntroKinds[type].words;
        if (type == INTROTYPE_CAMERA) {
            portWidenCopy(cur, data + o, &kLayout_SetupIntroCamera, words * 4);
            cur += kLayout_SetupIntroCamera.size64;
        } else {
            memcpy(cur, data + o, words * 4);
            cur += words * 4;
        }
        o += words * 4;
    }

    cur = portAlign8(cur);
    hs->propDefs = (PropDefHeaderRecord *) cur;
    for (o = c->hdr[H_PD], i = 0; i < pdN; i++) {
        u32 type = data[o + 3];
        u32 words = kSetupPropdefKinds[type].words;
        const struct portLayout *L = kSetupHostLayout[type];
        /* the compiled-setup word quirks prop.c corrects on load, applied to
         * the N64 layout here because its word indices are N64 ones */
        portSetupFixPropDefWords(type, (u32 *) (data + o));
        if (L != NULL) {
            portWidenCopy(cur, data + o, L, words * 4);
            cur += L->size64;
        } else {
            memcpy(cur, data + o, words * 4);
            cur += words * 4;
        }
        o += words * 4;
    }

    cur = portAlign8(cur);
    hs->patrolpaths = (PathRecord *) cur;
    for (i = 0; i < npath; i++, cur += sizeof(PathRecord)) {
        PathRecord *p = (PathRecord *) cur;
        portWidenCopy(p, data + c->hdr[H_PATHS] + i * 8, &kLayout_PathRecord, 8);
        WS_PTR(p->waypoints);
    }
    cur = portAlign8(cur);
    hs->ailists = (AIListRecord *) cur;
    for (i = 0; i < nai; i++, cur += sizeof(AIListRecord)) {
        AIListRecord *a = (AIListRecord *) cur;
        portWidenCopy(a, data + c->hdr[H_AI] + i * 8, &kLayout_AIListRecord, 8);
        WS_PTR(a->ailist);
    }
    cur = portAlign8(cur);
    hs->pads = (PadRecord *) cur;
    for (i = 0; i < npad; i++, cur += sizeof(PadRecord)) {
        PadRecord *p = (PadRecord *) cur;
        portWidenCopy(p, data + c->hdr[H_PADS] + i * 44, &kLayout_PadRecord, 44);
        WS_PTR(p->plink);
        p->stan = NULL;
    }
    cur = portAlign8(cur);
    hs->boundpads = (BoundPadRecord *) cur;
    for (i = 0; i < nbpad; i++, cur += sizeof(BoundPadRecord)) {
        BoundPadRecord *p = (BoundPadRecord *) cur;
        portWidenCopy(p, data + c->hdr[H_BPADS] + i * 68, &kLayout_BoundPadRecord, 68);
        WS_PTR(p->plink);
        p->stan = NULL;
    }
    cur = portAlign8(cur);
    hs->padnames = npn ? (pname *) cur : NULL;
    for (i = 0; i < npn; i++, cur += sizeof(pname)) {
        pname *p = (pname *) cur;
        portWidenCopy(p, data + c->hdr[H_PN] + i * 4, &kLayout_pname, 4);
        WS_PTR(p->p);
    }
    cur = portAlign8(cur);
    hs->boundpadnames = nbpn ? (pname *) cur : NULL;
    for (i = 0; i < nbpn; i++, cur += sizeof(pname)) {
        pname *p = (pname *) cur;
        portWidenCopy(p, data + c->hdr[H_BPN] + i * 4, &kLayout_pname, 4);
        WS_PTR(p->p);
    }
    if ((u32) (cur - block) > total) {
        portConLogf("ge: romdata: setup %s: host layout overran its block (%u > %u) - cannot run\n",
                name, (u32) (cur - block), total);
        exit(1);
    }
    if (!announced) {
        announced = 1;
        portConLogf("ge: romdata: 64-bit: setup files are rebuilt in host layout (first: %s, %u propdefs, %u intro records, %u pads, %u bytes)\n",
                name, pdN, inN, npad, total);
    }
    if (c->bad) {
        portConLogf("ge: romdata: setup %s: %d offsets outside the file in the host-layout rebuild\n", name, c->bad);
    }
    return hs;
}

#else
#endif
