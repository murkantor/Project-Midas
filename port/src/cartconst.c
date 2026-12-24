/**
 * cartconst.c - constants and small dispatch tables read off the loaded
 * cart's game code (port/include/cartconst.h; docs/port/cart-code.md Part 3).
 *
 * Rules (Murk 2026-11-08/09): root-cause, never per mod - nothing here knows
 * a mod by name/CRC; a site is read only while the cart's word is the stock
 * instruction with just the immediate changed, else the stock value; every
 * value is a pure function of the cart's bytes (deterministic across the
 * dedicated server and its clients, which load the same cart); recomputed
 * at every cart load, so a soft reset back to stock restores stock values.
 */
#include "port_util.h"
#include <ultra64.h>
#include <string.h>
#include <stdlib.h>
#include "bondconstants.h"
#include "bondtypes.h"   /* AIListRecord */
#include "cartconst.h"
#include "romdata_cdata.h"

extern void portConLogf(const char *fmt, ...);
extern u32 portCartCodeCartWord(u32 vaddr);   /* cartcode.c: 0 = no cart / not code */
extern u32 portCartCodeStockWord(u32 vaddr);  /* 0 = no stock cart to compare with */
extern u32 romdataCdataReadU32(u32 vaddr);
extern const char *romdataCdataString(u32 vaddr);

struct ckSite {
    u32 va, stock;
    u8 kind;
    s32 lo, hi;
    u8 grp;
    const char *what;
};

#define CK_X_SITE(id, va, w, kind, lo, hi, grp, what) { va, w, kind, lo, hi, grp, what },
static const struct ckSite sSites[CK_COUNT] = {
    CARTCONST_LIST(CK_X_SITE)
};
#undef CK_X_SITE

/* the stock value of a site, from its stock word (also the compile-time
 * initialiser below, so the values are stock before the first load) */
#define CK_STOCKVAL(kind, w) \
    ((kind) == CKK_SIMM ? (s32) (s16) ((w) & 0xFFFFu) : \
     (kind) == CKK_UIMM ? (s32) ((w) & 0xFFFFu) : \
     (kind) == CKK_HI ? (s32) (((w) & 0xFFFFu) << 16) : \
     (kind) == CKK_BRSENSE ? 1 : \
     (kind) == CKK_LI ? CK_NONE : \
     (kind) == CKK_SKIPS ? 0 : \
     (s32) (s16) ((w) & 0xFFFFu))
#define CK_X_INIT(id, va, w, kind, lo, hi, grp, what) CK_STOCKVAL(kind, w),
s32 g_CartConst[CK_COUNT] = {
    CARTCONST_LIST(CK_X_INIT)
};
#undef CK_X_INIT

/* the destination register a word writes (-1 = none / not decodable) */
static s32 ckDest(u32 w)
{
    u32 op = w >> 26;

    if (op == 0) {
        return (s32) ((w >> 11) & 0x1Fu);   /* SPECIAL: rd */
    }
    if (op == 2 || op == 4 || op == 5 || op == 0x14 || op == 0x15 || op == 1 || op >= 0x28) {
        return -1;                          /* j / branches / REGIMM / stores */
    }
    return (s32) ((w >> 16) & 0x1Fu);       /* I-type: rt */
}

/* the cart's value at a site; *how: 0 = stock word, 1 = cart value,
 * 2 = rewritten (stock kept), 3 = out of bounds (stock kept) */
static s32 ckRead(const struct ckSite *s, s32 *how)
{
    const s32 stockv = CK_STOCKVAL(s->kind, s->stock);
    u32 c = portCartCodeCartWord(s->va);
    s32 v;

    if (c == 0 || c == s->stock) {
        *how = 0;
        return stockv;
    }
    switch (s->kind) {
    case CKK_BRSENSE: {
        const u32 sop = s->stock >> 26, cop = c >> 26;
        const int flip = (sop == 4 && cop == 5) || (sop == 5 && cop == 4) ||
                         (sop == 0x14 && cop == 0x15) || (sop == 0x15 && cop == 0x14);
        if (flip && (c & 0x03FFFFFFu) == (s->stock & 0x03FFFFFFu)) {
            *how = 1;
            return 0;
        }
        if ((c >> 16) == 0x1000u && (c & 0xFFFFu) == (s->stock & 0xFFFFu) && s->hi >= 2) {
            *how = 1;
            return 2;   /* `b` to the stock target: always taken */
        }
        *how = 2;
        return stockv;
    }
    case CKK_LI:
        if ((c >> 26) == 0x09u && ((c >> 21) & 0x1Fu) == 0 && (s32) ((c >> 16) & 0x1Fu) == ckDest(s->stock)) {
            v = (s32) (s16) (c & 0xFFFFu);
            break;
        }
        *how = 2;
        return stockv;
    case CKK_SKIPS:
        if ((c >> 16) == 0x1000u && (c & 0x8000u) == 0 && (c & 0xFFFFu) != 0) {
            v = 1;   /* `b` forward: the code from this site on is not run */
            break;
        }
        *how = 2;
        return stockv;
    case CKK_ADJ:
        if ((c >> 16) == (s->stock >> 16)) {
            v = (s32) (s16) (c & 0xFFFFu);
            break;
        }
        if (ckDest(c) != (s32) ((s->stock >> 16) & 0x1Fu) && ckDest(c) >= 0) {
            v = 0;   /* the cart's word no longer adjusts the register */
            break;
        }
        *how = 2;
        return stockv;
    default:
        if ((c >> 16) != (s->stock >> 16)) {
            *how = 2;
            return stockv;
        }
        v = CK_STOCKVAL(s->kind, c);
        break;
    }
    if (v < s->lo || v > s->hi) {
        *how = 3;
        return stockv;
    }
    *how = 1;
    return v;
}

/* ---- getPropForHeldItem: the cart's jump table ------------------------ */
/* Stock (player.c): items 0..31 dispatch through a jump table at 8005762C
 * (sltiu 32 at 7F09B264) onto `jr ra ; li v0, PROP` pairs (7F09B284..), the
 * default `jr ra ; move v0, v1` (-1) at 7F09B360; item 88 (the token) is a
 * `li at, 88 ; beql ; li v1, 333` before it. A mod that re-points a held
 * item's prop (Goldfinger: the Silver/Gold PP7 to their own props 230/231,
 * the hunting knife to 237) patches the li - or the table. Decoded per item;
 * anything outside the function's stock extent keeps the compiled switch. */
#define PFHI_LO 0x7F09B244u
#define PFHI_HI 0x7F09B368u
#define PFHI_JT 0x8005762Cu
/* 2026-12-13 (Wreck: "The character held Silver and Gold PP7's use normal PP7 model. I updated the
 * prop IDs in the table ... Taser has no character held prop"): the dispatch itself is decoded now,
 * not compared - Tournament Edition has 34 items (slti / sltiu 34), its table moved to 8005C788, and
 * three entries are `jr ra ; li v0, PROP` pairs it put in the DATA segment (8005C770..). So: n from
 * the two tests, the table from lui / lw, a target inside the function or in the cart's data. */
#define PFHI_MAX 64
static s16 sPropForItem[PFHI_MAX + 1];   /* [PFHI_MAX] = the token's item id's prop */
static s16 sPropTokenItem = -1;
static s32 sPropItems = 32;       /* the cart's table length */
static u8 sPropOverride;          /* this cart's map differs from the compiled switch */

s32 portCartPropForItem(s32 item, s32 *prop)
{
    if (!sPropOverride) {
        return 0;
    }
    if (item >= 0 && item < sPropItems) {
        *prop = sPropForItem[item];
        return 1;
    }
    if (item == sPropTokenItem) {
        *prop = sPropForItem[PFHI_MAX];
        return 1;
    }
    *prop = -1;
    return item == 88;    /* the stock token id, when the cart moved it */
}

static void ckPropTableServe(void)
{
    extern s32 getPropForHeldItem(s32 item);   /* the compiled switch (player.c) */
    const u32 slti = portCartCodeCartWord(0x7F09B244u);    /* slti at,a0,n */
    const u32 sltiu = portCartCodeCartWord(0x7F09B264u);   /* sltiu at,a0,n */
    const u32 lui = portCartCodeCartWord(0x7F09B270u);     /* lui at,hi */
    const u32 lw = portCartCodeCartWord(0x7F09B278u);      /* lw t6,lo(at) */
    s16 cart[PFHI_MAX + 1];
    s32 i, n, ndiff = 0, tok, tokprop;
    u32 w, jt;

    sPropOverride = 0;
    sPropTokenItem = 88;
    sPropItems = 32;
    if (slti == 0) {
        return;   /* no cart code to read */
    }
    n = (s32) (slti & 0xFFFFu);
    if ((slti >> 16) != 0x2881u || (sltiu >> 16) != 0x2C81u || (s32) (sltiu & 0xFFFFu) != n || n < 1 || n > PFHI_MAX
        || (lui >> 16) != 0x3C01u || (lw >> 16) != 0x8C2Eu) {
        portConLogf("ge: cartconst: getPropForHeldItem's dispatch is rewritten on this cart (%08X %08X %08X %08X) - the compiled switch kept\n",
                    slti, sltiu, lui, lw);
        return;
    }
    jt = ((lui & 0xFFFFu) << 16) + (u32) (s32) (s16) (lw & 0xFFFFu);
    for (i = 0; i < n; i++) {
        u32 t = romdataCdataReadU32(jt + 4u * (u32) i);
        u32 a, b;
        if ((t & 3u) != 0) {
            return;
        }
        if (t >= PFHI_LO + 0x40u && t + 8u <= PFHI_HI) {
            a = portCartCodeCartWord(t);
            b = portCartCodeCartWord(t + 4u);
        } else if (t >= 0x80000000u && t < 0x80100000u) {
            a = romdataCdataReadU32(t);                   /* a pair the cart keeps in its data segment */
            b = romdataCdataReadU32(t + 4u);
        } else {
            portConLogf("ge: cartconst: getPropForHeldItem's jump table entry %d = %08X is outside the function and the data - the compiled switch kept\n", i, t);
            return;
        }
        if (a != 0x03E00008u) {
            return;
        }
        if (b == 0x00601025u) {
            cart[i] = -1;                                 /* move v0,v1: none */
        } else if ((b >> 16) == 0x2402u) {
            cart[i] = (s16) (b & 0xFFFFu);                /* li v0, PROP */
            if (cart[i] < 0 || cart[i] > 0x3FF) {
                return;
            }
        } else {
            return;
        }
    }
    w = portCartCodeCartWord(0x7F09B250u);                /* li at, token item */
    tok = (w >> 16) == 0x2401u ? (s32) (s16) (w & 0xFFFFu) : -1;
    w = portCartCodeCartWord(0x7F09B258u);                /* li v1, its prop */
    tokprop = (w >> 16) == 0x2403u ? (s32) (s16) (w & 0xFFFFu) : -1;
    if (tok < n || tokprop < 0 || (portCartCodeCartWord(0x7F09B254u) >> 16) != 0x5081u) {
        return;
    }
    cart[PFHI_MAX] = (s16) tokprop;
    for (i = 0; i < n; i++) {
        s32 c = getPropForHeldItem(i);
        if (c != cart[i]) {
            ndiff++;
            portConLogf("ge: cartconst: getPropForHeldItem(%d): prop %d on this cart (compiled %d)\n", i, cart[i], c);
        }
    }
    if (tok != 88 || tokprop != getPropForHeldItem(88)) {
        ndiff++;
        portConLogf("ge: cartconst: getPropForHeldItem: the token is item %d -> prop %d on this cart (compiled 88 -> %d)\n",
                    tok, tokprop, getPropForHeldItem(88));
    }
    if (ndiff) {
        memcpy(sPropForItem, cart, sizeof(sPropForItem));
        sPropTokenItem = (s16) tok;
        sPropItems = n;
        sPropOverride = 1;
    }
}

/* ---- ammo type switches: pickup amounts and the ammo's name ------------- */
/* Three compiled switches on the AMMO TYPE that a cart edits as code (Wreck 2026-12-09, Tournament
 * Edition: "Laser pickup should give 30 cells, not 4", "TE had been modified to say silver bullets"):
 *   ammo_collected_from_weapon 7F04FCF8  rounds in a picked-up gun      `li rX, N` per case
 *   get_ammo_in_magazine       7F04FC3C  rounds in an ammo crate        `li rX, N` per case
 *   apped_text_ammotype        7F04F41C  the ammo's word, a text id     `li / ori a0, id` per case
 * each `addiu idx, type, -base ; sltiu at, idx, n ; lui at ; lw t, table(at) ; jr t`. TE lengthened
 * the tables (ammo type 15, its Watch Laser), moved two of them and changed immediates. Read per
 * type from the cart: the entry's target, then the immediate there. Served only when the result
 * differs from the compiled switch (amounts) or the cart's dispatch differs from Rare's (the name). */
struct ckAmmoSw { const char *what; u32 adjva, sltva, luiva, lwva, lo, hi, deflt; };
static const struct ckAmmoSw sAmmoSw[3] = {
    { "ammo in a picked-up weapon", 0x7F04FD10u, 0x7F04FD1Cu, 0x7F04FD3Cu, 0x7F04FD44u, 0x7F04FD50u, 0x7F04FD8Cu, 0x7F04FD8Cu },
    { "ammo in a magazine",         0x7F04FC4Cu, 0x7F04FC50u, 0x7F04FC5Cu, 0x7F04FC64u, 0x7F04FC70u, 0x7F04FCA4u, 0x7F04FCA4u },
    { "ammo type text",             0x7F04F4C8u, 0x7F04F524u, 0x7F04F530u, 0x7F04F538u, 0x7F04F544u, 0x7F04F750u, 0x7F04F750u },
};
#define CK_AMMO_TYPES 64
static s32 sAmmoVal[3][CK_AMMO_TYPES];   /* amounts: the rounds; text: the id, 0 = none */
static u8 sAmmoOn[3];
static s32 sAmmoPlain3 = 3;              /* the third type that reads just "ammo" (Rare: 3, the rifle's) */

s32 portCartAmmoSwitch(s32 which, s32 type, s32 *value)
{
    if (which < 0 || which > 2 || !sAmmoOn[which] || type < 0 || type >= CK_AMMO_TYPES) {
        return 0;
    }
    *value = sAmmoVal[which][type];
    return 1;
}

s32 portCartAmmoPlainType(void)
{
    return sAmmoOn[2] ? sAmmoPlain3 : 3;
}

static void ckAmmoServe(void)
{
    /* the compiled switches (propobj.c), by ammo type */
    static const s8 kWeapon[16] = { 1, 10, 10, 10, 5, 1, 1, 1, 1, 1, 1, 3, 5, 3, 4, 1 };
    static const s8 kMag[16]    = { 1, 10, 10, 10, 5, 1, 1, 1, 1, 1, 1, 1, 5, 3, 4, 1 };
    s32 w, i;

    for (w = 0; w < 3; w++) {
        const struct ckAmmoSw *d = &sAmmoSw[w];
        const u32 wadj = portCartCodeCartWord(d->adjva), wslt = portCartCodeCartWord(d->sltva);
        const u32 wlui = portCartCodeCartWord(d->luiva), wlw = portCartCodeCartWord(d->lwva);
        s32 val[CK_AMMO_TYPES], base, n, ndiff = 0;
        u32 table;

        sAmmoOn[w] = 0;
        if (wslt == 0) {
            continue;   /* no cart code */
        }
        if ((wadj >> 26) != 0x09u || (wslt >> 26) != 0x0Bu || (wlui >> 26) != 0x0Fu || (wlw >> 26) != 0x23u) {
            portConLogf("ge: cartconst: %s switch is rewritten on this cart (%08X %08X %08X %08X) - the compiled switch kept\n",
                        d->what, wadj, wslt, wlui, wlw);
            continue;
        }
        base = -(s32) (s16) (wadj & 0xFFFFu);
        n = (s32) (wslt & 0xFFFFu);
        table = ((wlui & 0xFFFFu) << 16) + (u32) (s32) (s16) (wlw & 0xFFFFu);
        if (base < 0 || n < 1 || base + n > CK_AMMO_TYPES) {
            continue;
        }
        for (i = 0; i < CK_AMMO_TYPES; i++) {
            val[i] = (w == 2) ? 0 : 1;   /* past the table: the default */
        }
        for (i = 0; i < n; i++) {
            const u32 t = romdataCdataReadU32(table + 4u * (u32) i);
            u32 k;

            if (t == d->deflt) {
                continue;
            }
            if (t < d->lo || t >= d->hi || (t & 3u) != 0) {
                portConLogf("ge: cartconst: %s switch: type %d jumps to %08X, outside its cases - the compiled switch kept\n",
                            d->what, base + i, t);
                break;
            }
            if (w == 2) {   /* the case's `li / ori a0, id` (before its jal langGet) */
                for (k = 0; k < 0x1Cu; k += 4u) {
                    const u32 c = portCartCodeCartWord(t + k);
                    if ((c >> 16) == 0x3404u || (c >> 16) == 0x2404u) {
                        val[base + i] = (s32) (c & 0xFFFFu);
                        break;
                    }
                }
            } else {        /* `b end ; li rX, N`, or the last case's bare `li rX, N` */
                const u32 c0 = portCartCodeCartWord(t), c1 = portCartCodeCartWord(t + 4u);
                const u32 c = ((c0 >> 16) == 0x1000u && (c1 & 0xFFE00000u) == 0x24000000u) ? c1 : c0;
                if ((c & 0xFFE00000u) != 0x24000000u) {
                    portConLogf("ge: cartconst: %s switch: type %d's case at %08X has no amount (%08X) - the compiled switch kept\n",
                                d->what, base + i, t, c);
                    break;
                }
                val[base + i] = (s32) (s16) (c & 0xFFFFu);
            }
        }
        if (i < n) {
            continue;
        }
        if (w == 2) {
            const u32 p3 = portCartCodeCartWord(0x7F04F430u);   /* li at, 3: the third plain "ammo" type */
            sAmmoPlain3 = ((p3 >> 16) == 0x2401u) ? (s32) (p3 & 0xFFFFu) : 3;
            ndiff = (portCartCodeStockWord(d->sltva) != 0)
                 && (wadj != portCartCodeStockWord(d->adjva) || wslt != portCartCodeStockWord(d->sltva)
                     || wlw != portCartCodeStockWord(d->lwva) || wlui != portCartCodeStockWord(d->luiva)
                     || p3 != portCartCodeStockWord(0x7F04F430u));
            if (ndiff) {
                char line[400];
                s32 len = 0;
                for (i = 1; i < 32 && len < (s32) sizeof(line) - 12; i++) {
                    len += snprintf(line + len, sizeof(line) - (size_t) len, " %d:%X", (int) i, (unsigned) val[i]);
                }
                portConLogf("ge: cartconst: %s: this cart's own dispatch (plain \"ammo\" third type %d); text ids by type:%s\n",
                            d->what, (int) sAmmoPlain3, line);
            }
        } else {
            const s8 *k = (w == 0) ? kWeapon : kMag;
            for (i = 0; i < CK_AMMO_TYPES; i++) {
                const s32 c = (i < 16) ? k[i] : 1;
                if (val[i] != c) {
                    ndiff++;
                    portConLogf("ge: cartconst: %s: type %d gives %d on this cart (compiled %d)\n", d->what, (int) i, (int) val[i], (int) c);
                }
            }
        }
        if (ndiff) {
            memcpy(sAmmoVal[w], val, sizeof(val));
            sAmmoOn[w] = 1;
        }
    }
}

/* ---- gunUpdateAndFire's firing switch ---------------------------------- */
/* Stock: `addiu t6, item, -4 ; sltiu at, t6, 20` then a jump table at
 * 80053E38 onto three labels: 7F0617B4 (bullet beam + field_8A0), 7F0617CC
 * (laser), 7F0617D4 (past the switch). A cart that renumbered its items or
 * added one to a case (Goldfinger: its 21-entry table) moves the entries;
 * each entry is read and kept only while it is one of those labels. */
static u8 sGunFireCase[256];
static u8 sGunFireCart;

s32 portCartGunFireCase(s32 item)
{
    if (sGunFireCart) {
        return (item >= 0 && item < 256) ? sGunFireCase[item] : 0;
    }
    if ((item >= ITEM_WPPK && item <= ITEM_FNP90) || (item >= ITEM_SNIPERRIFLE && item <= ITEM_GOLDWPPK)) {
        return 1;   /* the compiled switch's cases (gunfire.c) */
    }
    return (item == ITEM_LASER || item == ITEM_WATCHLASER) ? 2 : 0;
}

static void ckGunFireServe(void)
{
    u32 wadj = portCartCodeCartWord(0x7F061790u), wbound = portCartCodeCartWord(0x7F061794u);
    s32 base, n, i, ndiff = 0;
    u8 tab[256];

    sGunFireCart = 0;
    if (wadj == 0x272EFFFCu && wbound == 0x2DC10014u) {
        /* the stock bounds - the table can still differ */
    } else if ((wadj >> 16) != 0x272Eu || (wbound >> 16) != 0x2DC1u) {
        if (wadj != 0) {
            portConLogf("ge: cartconst: gunUpdateAndFire's firing switch is rewritten on this cart (%08X %08X) - the compiled switch kept\n",
                        wadj, wbound);
        }
        return;
    }
    if (portCartCodeCartWord(0x7F0617A0u) != 0x3C018005u || portCartCodeCartWord(0x7F0617A8u) != 0x8C2E3E38u) {
        return;
    }
    base = -(s32) (s16) (wadj & 0xFFFFu);
    n = (s32) (wbound & 0xFFFFu);
    if (base < 0 || n < 1 || base + n > 256 || n > 64) {
        return;
    }
    memset(tab, 0, sizeof(tab));
    for (i = 0; i < n; i++) {
        u32 t = romdataCdataReadU32(0x80053E38u + 4u * (u32) i);
        if (t == 0x7F0617B4u) {
            tab[base + i] = 1;
        } else if (t == 0x7F0617CCu) {
            tab[base + i] = 2;
        } else if (t != 0x7F0617D4u) {
            portConLogf("ge: cartconst: gunUpdateAndFire's firing switch entry %d = %08X is not one of its cases - the compiled switch kept\n", i, t);
            return;
        }
    }
    for (i = 0; i < 256; i++) {
        s32 c = portCartGunFireCase(i);
        if (c != tab[i]) {
            ndiff++;
            portConLogf("ge: cartconst: gunUpdateAndFire: item %d fires as case %d on this cart (compiled %d; 1 = bullet beam, 2 = laser)\n",
                        i, tab[i], c);
        }
    }
    if (ndiff) {
        memcpy(sGunFireCase, tab, sizeof(tab));
        sGunFireCart = 1;
    }
}

/* ---- item switches compiled to a jump table ----------------------------- */
/* gunTickHandState's trigger-press and firing switches decide HOW a gun
 * fires (semi-auto, automatic, knife, taser, thrown, placed...), two more
 * pick its draw and cock sounds, and generate_language_specific_text_for_weapon
 * names it on pickup. Each is `[addiu idx, item, -base] ; sltiu at, idx, n ;
 * beqz at, default ; ... lui at, %hi(table) ; ... lw t, %lo(table)(at) ;
 * jr t`. A cart that renumbered its items re-points the entries -
 * Goldfinger's handguns 7 and 8 are in its firing switch's semi-auto group
 * where the compiled switch has the Klobb and KF7 (automatic), and a
 * semi-only gun (auto rate -1) in the automatic case is `field_88C % -1 ==
 * 0`: a round every tick. Its pickup-text table sends them to the flare /
 * piton strings it rewrote, where the compiled switch said "Klobb" (its
 * MP40 text).
 *
 * The C switch then runs on a SELECTOR: the item itself while the cart's
 * entry for it is the stock one, else the first stock item whose stock entry
 * is the cart's entry - so the compiled case is the one this cart's code
 * jumps to. Only the switch value changes; the case bodies keep the real
 * item. Every entry must be one of the stock labels, else the compiled
 * switch is kept. The stock tables are compiled in ('a' + label index per
 * entry, from the US cart's data segment), so the result is a pure function
 * of the cart's bytes. Stock: nothing served. */
struct ckItemSwitch {
    const char *what;
    u32 adjva, adjw;    /* addiu idx, item, -base (0 = the index is the item) */
    u32 sltva, sltw;    /* sltiu at, idx, n */
    u32 luiva, luiw;    /* lui at, %hi(table) */
    u32 lwva, lww;      /* lw t, %lo(table)(at) */
    const u32 *labels;  /* [0] = the default (the beqz target) */
    u32 nlabels;
    const char *stock;  /* the stock entry of each index */
};
static const u32 sLblPress[] = { 0x7F064F90u, 0x7F064DD0u, 0x7F064DF4u, 0x7F064E54u, 0x7F064E68u, 0x7F064E7Cu,
                                 0x7F064EACu, 0x7F064EECu, 0x7F064F1Cu, 0x7F064F30u, 0x7F064F7Cu };
static const u32 sLblFire[] = { 0x7F06528Cu, 0x7F064FE8u, 0x7F065034u, 0x7F0650C4u, 0x7F0651D0u, 0x7F06520Cu };
static const u32 sLblPickSnd[] = { 0x7F065EA8u, 0x7F065E54u, 0x7F065E70u, 0x7F065E8Cu, 0x7F065EBCu };
static const u32 sLblCockSnd[] = { 0x7F0661ACu, 0x7F0661C0u };
/* chrlvFireWeaponRelated (chraction.c): [0] default = no tracer, [1] = tracer */
static const u32 sLblGuardTracer[] = { 0x7F02E1E0u, 0x7F02E1D4u };
static const u32 sLblText[] = { 0x7F050190u, 0x7F04FE7Cu, 0x7F04FE9Cu, 0x7F04FEB8u, 0x7F04FED4u, 0x7F04FEF0u, 0x7F04FF0Cu,
                                0x7F04FF28u, 0x7F04FF44u, 0x7F04FF60u, 0x7F04FF7Cu, 0x7F04FF98u, 0x7F04FFB4u, 0x7F04FFD0u,
                                0x7F04FFECu, 0x7F050008u, 0x7F050024u, 0x7F050040u, 0x7F05005Cu, 0x7F050078u, 0x7F050094u,
                                0x7F0500B0u, 0x7F0500CCu, 0x7F0500E8u, 0x7F050104u, 0x7F050120u, 0x7F05013Cu, 0x7F050158u,
                                0x7F050174u };
#define CKSW_N(a) ((u32) (sizeof(a) / sizeof((a)[0])))
static const struct ckItemSwitch sItemSw[CKSW_COUNT] = {
    { "gunTickHandState trigger press", 0x7F064DACu, 0x2638FFFFu, 0x7F064DB0u, 0x2F010058u,
      0x7F064DBCu, 0x3C018005u, 0x7F064DC4u, 0x8C383F24u, sLblPress, CKSW_N(sLblPress),
      "hfiddddddddddddddbdddddbdgeeedjdeeddkkkckkakkkeekkkkkkkkkkkdeaaaaaaaaaaakaaaaaaakkkaaaaa" },
    { "gunTickHandState firing", 0x7F064FBCu, 0x262DFFFEu, 0x7F064FC8u, 0x2DA1003Bu,
      0x7F064FD4u, 0x3C018005u, 0x7F064FDCu, 0x8C2D4084u, sLblFire, CKSW_N(sLblFire),
      "eacccddddddddcccccccccccaaaacfcaaccaaabaaaaaaaaaaaaaaaaaaab" },
    { "gunTickHandState draw sound", 0, 0, 0x7F065E34u, 0x2E21003Eu,
      0x7F065E40u, 0x3C018005u, 0x7F065E48u, 0x8C2D4194u, sLblPickSnd, CKSW_N(sLblPickSnd),
      "eeccaaaaaaaaaaaaaaaaaabeaaedddeeeeeaaaaaeaaaaaaeeaaaaaaaaaaaee" },
    { "gunTickHandState cock sound", 0, 0, 0x7F06618Cu, 0x2E21003Eu,
      0x7F066198u, 0x3C018005u, 0x7F0661A0u, 0x8C384294u, sLblCockSnd, CKSW_N(sLblCockSnd),
      "bbbbaaaaaaaaaaaaaaaaaabbaabbbbbbbbbaaaaabaaaaaabbaaaaaaaaaaabb" },
    { "pickup text", 0x7F04FE58u, 0x2719FFFEu, 0x7F04FE5Cu, 0x2F210057u,
      0x7F04FE68u, 0x3C018005u, 0x7F04FE70u, 0x8C3930D0u, sLblText, CKSW_N(sLblText),
      "cbdefghijklmnopqtuyzvarsbbbbaaabbwxaaaaaaaaaabbaaaaaaaaaaaabaaaaaaaaaaaaaaaaaaa{|}aabbb" },
    /* the guard side: 7 carts re-point it (Goldfinger's renumbered guns, TSWLM's laser,
     * King of the Hill / Dwayne's shotguns, Hill Base / Russian Bunker 2's Ruger...) */
    { "guard shot tracer", 0x7F02E1B0u, 0x25CFFFFCu, 0x7F02E1B4u, 0x2DE10013u,
      0x7F02E1C0u, 0x3C018005u, 0x7F02E1C8u, 0x8C2F1F7Cu, sLblGuardTracer, CKSW_N(sLblGuardTracer),
      "bbbbbbbbbbbaaabbbbb" },
};
static s16 sItemSel[CKSW_COUNT][256];
static u8 sItemSelOn[CKSW_COUNT];

s32 portCartItemSwitch(s32 sw, s32 item)
{
    if (sw < 0 || sw >= CKSW_COUNT || !sItemSelOn[sw] || item < 0 || item > 255) {
        return item;
    }
    return sItemSel[sw][item];
}

/* the label index of `item` in one switch shape; -1 = out of range */
static s32 ckItemSwStockLabel(const struct ckItemSwitch *d, s32 item)
{
    const s32 base = d->adjva ? -(s32) (s16) (d->adjw & 0xFFFFu) : 0;
    const s32 n = (s32) (d->sltw & 0xFFFFu);
    return (item >= base && item < base + n) ? (s32) (d->stock[item - base] - 'a') : -1;
}

static void ckItemSwitchServe(void)
{
    s32 sw;

    for (sw = 0; sw < CKSW_COUNT; sw++) {
        const struct ckItemSwitch *d = &sItemSw[sw];
        const u32 wadj = d->adjva ? portCartCodeCartWord(d->adjva) : 0;
        const u32 wslt = portCartCodeCartWord(d->sltva);
        const u32 wlui = portCartCodeCartWord(d->luiva), wlw = portCartCodeCartWord(d->lwva);
        s32 rep[64], base, n, i, k, ndiff = 0;
        s16 sel[256];
        u32 table;

        sItemSelOn[sw] = 0;
        if (wslt == 0) {
            continue;   /* no cart code */
        }
        {   /* a typo in sItemSw: never read a dispatch we mis-described */
            const u32 va[4] = { d->adjva, d->sltva, d->luiva, d->lwva }, w[4] = { d->adjw, d->sltw, d->luiw, d->lww };
            for (k = 0; k < 4; k++) {
                const u32 sw0 = va[k] ? portCartCodeStockWord(va[k]) : 0;
                if (sw0 != 0 && sw0 != w[k]) {
                    portConLogf("ge: cartconst: SITE TABLE ERROR: %s switch: %08X is %08X on the stock cart, the list says %08X - the compiled switch kept\n",
                                d->what, va[k], sw0, w[k]);
                    break;
                }
            }
            if (k < 4) {
                continue;
            }
        }
        if ((d->adjva && (wadj >> 16) != (d->adjw >> 16)) || (wslt >> 16) != (d->sltw >> 16) ||
            (wlui >> 16) != (d->luiw >> 16) || (wlw >> 16) != (d->lww >> 16)) {
            portConLogf("ge: cartconst: %s switch is rewritten on this cart - the compiled switch kept\n", d->what);
            continue;
        }
        base = d->adjva ? -(s32) (s16) (wadj & 0xFFFFu) : 0;
        n = (s32) (wslt & 0xFFFFu);
        table = ((wlui & 0xFFFFu) << 16) + (u32) (s32) (s16) (wlw & 0xFFFFu);
        if (base < 0 || n < 1 || base + n > 256 || d->nlabels > 64) {
            continue;
        }
        /* each label's representative: the first stock item that jumps there */
        for (k = 0; k < (s32) d->nlabels; k++) {
            rep[k] = ITEM_NOTHING;   /* the compiled `default:` */
        }
        for (i = 255; i >= 0; i--) {
            k = ckItemSwStockLabel(d, i);
            if (k >= 0) {
                rep[k] = i;
            }
        }
        for (i = 0; i < 256; i++) {
            const s32 sk = ckItemSwStockLabel(d, i);
            s32 ck = -1;
            if (i >= base && i < base + n) {
                const u32 t = romdataCdataReadU32(table + 4u * (u32) (i - base));
                for (k = 0; k < (s32) d->nlabels && d->labels[k] != t; k++) {
                }
                if (k == (s32) d->nlabels) {
                    portConLogf("ge: cartconst: %s switch: item %d jumps to %08X, not one of its stock cases - the compiled switch kept\n",
                                d->what, i, t);
                    break;
                }
                ck = k;
            }
            if (ck == sk) {
                sel[i] = (s16) i;   /* the stock entry, or past both tables */
                continue;
            }
            if (ck < 0) {
                ck = 0;             /* past the cart's table: its default */
            }
            if (sk < 0 && ck == 0) {
                sel[i] = (s16) i;   /* past the stock table and the cart's default */
                continue;
            }
            sel[i] = (s16) rep[ck];
            ndiff++;
            portConLogf("ge: cartconst: %s: item %d runs stock item %d's case on this cart (compiled: its own)\n", d->what, i, rep[ck]);
        }
        if (i == 256 && ndiff) {
            memcpy(sItemSel[sw], sel, sizeof(sel));
            sItemSelOn[sw] = 1;
        }
    }
}

/* ---- chrTick's head-hat rows ------------------------------------------- */
/* Stock: heads HEAD_START (42) .. 69 have a row of 6 hat offsets each in
 * headHat_array_8003E464 (28 rows, 168 entries; row = headnum - 42). A cart
 * that renumbered its heads (Goldfinger, GoldenEye With Mario, The Spy Who
 * Loved Me: heads 0..125/112) moved the table (the cdata server follows the
 * code's lui/addiu, romdata_tables.c), dropped the `- 42` and raised the
 * bounds - so its table has a row for EVERY head, more rows than the
 * compiled array. The rows past the compiled 28 are served here into a
 * port array from the cart's own table; chr.c reads a row through
 * portHeadHatRow. */
#define HEADHAT_ROWS_MAX 256
#include "chrobjdata.h"   /* headHat_array_8003E464 */
static u8 sHeadHatExt[HEADHAT_ROWS_MAX * 6 * 24];
static u8 sHeadHatExtOn;

void *portHeadHatRow(s32 row)
{
    return (sHeadHatExtOn ? sHeadHatExt : (u8 *) headHat_array_8003E464) + (u32) row * 6u * 24u;
}

static void ckHeadHatServe(void)
{
    extern u32 romdataCodeLuiAddiu(u32 luiVaddr, u32 addiuVaddr, int *ok);
    static const struct cdataField map[] = {
        { 0x0, 4, 0x0 }, { 0x4, 4, 0x4 }, { 0x8, 4, 0x8 }, { 0xC, 4, 0xC }, { 0x10, 4, 0x10 }, { 0x14, 4, 0x14 }
    };
    const s32 lo = g_CartConst[CK_HEADHAT_LO], hi = g_CartConst[CK_HEADHAT_HI], adj = g_CartConst[CK_HEADHAT_ADJ];
    const s32 rows = hi + adj;
    int ok = 1;
    u32 va;

    sHeadHatExtOn = 0;
    if (lo == 42 && hi == 70 && adj == -42) {
        return;   /* stock */
    }
    if (lo + adj < 0 || rows < 1 || rows > HEADHAT_ROWS_MAX || lo >= hi) {
        portConLogf("ge: cartconst: chrTick's head-hat rows do not add up on this cart (heads %d..%d, row = head %+d) - stock kept\n",
                    lo, hi - 1, adj);
        g_CartConst[CK_HEADHAT_LO] = 42;
        g_CartConst[CK_HEADHAT_HI] = 70;
        g_CartConst[CK_HEADHAT_ADJ] = -42;
        return;
    }
    if (rows <= 28) {
        return;   /* inside the compiled (served) array */
    }
    va = romdataCodeLuiAddiu(0x7F021628u, 0x7F02162Cu, &ok);
    memset(sHeadHatExt, 0, sizeof(sHeadHatExt));
    if (!ok || romdataCdataServe(NULL, va, sHeadHatExt, 24, 24, (u32) rows * 6u, map, 6) < 0) {
        portConLogf("ge: cartconst: chrTick's head-hat table (%d rows) is not readable at %08X on this cart - stock kept\n", rows, va);
        g_CartConst[CK_HEADHAT_LO] = 42;
        g_CartConst[CK_HEADHAT_HI] = 70;
        g_CartConst[CK_HEADHAT_ADJ] = -42;
        return;
    }
    sHeadHatExtOn = 1;
    portConLogf("ge: cartconst: chrTick's head-hat table: %d rows (heads %d..%d, row = head %+d) served from %08X (compiled 28 rows)\n",
                rows, lo, hi - 1, adj, va);
}

/* ---- per-stage memory sizes (boss.c memallocstringtable) --------------- */
/* Each stage's "-ml0 -me0 -mgfx70 -mvtx50 -mt625 -ma275" string sizes its
 * display-list, vertex, texture and mema pools. 248 of Murk's 344 carts
 * raise some (Goldfinger's Dam: gfx 200 / vtx 200 / ma 475; Infil: gfx 500;
 * the XBLA pack: ma 850), and the port read only its compiled table
 * (doubled). The cart's table is found where its code builds the address
 * (4 lui/addiu pairs in bossMainloop - Mario and Tournament Edition moved it
 * to 8002B19C), looked up exactly like bossMainloop does (a multiplayer
 * stage's id+400 entry first), and each size is max(the port's doubled
 * compiled value, the cart's value): the doubling stays a floor, a cart
 * that asks for more gets it. */
static const u32 sMemSites[4][2] = {
    { 0x70006234u, 0x70006238u }, { 0x7000624Cu, 0x70006254u },
    { 0x70006294u, 0x7000629Cu }, { 0x700062B0u, 0x700062B4u },
};
static u32 sMemTable;          /* the cart's table (0 = none decodable) */
static char sMemStr[128];      /* the cart's string for the stage being loaded */
static s32 sMemStage = -1, sMemMp = -1;

static u32 ckMemTableAddr(void)
{
    u32 a = 0;
    s32 i;

    for (i = 0; i < 4; i++) {
        u32 w1 = portCartCodeCartWord(sMemSites[i][0]), w2 = portCartCodeCartWord(sMemSites[i][1]), v;
        if ((w1 >> 26) != 0x0Fu || (w2 >> 26) != 0x09u || ((w1 >> 16) & 0x1Fu) != ((w2 >> 21) & 0x1Fu)) {
            return 0;
        }
        v = ((w1 & 0xFFFFu) << 16) + (u32) (s32) (s16) (w2 & 0xFFFFu);
        if (i > 0 && v != a) {
            return 0;
        }
        a = v;
    }
    return a;
}

/* the value after `key` in `str`, as boss.c's tokenSplit + tokenFind +
 * strtol read it (-1 = no such token) */
static s32 ckMemToken(const char *str, const char *key)
{
    const size_t klen = strlen(key);
    const char *p = str;

    while (*p != '\0') {
        const char *t;
        while (*p == ' ') {
            p++;
        }
        t = p;
        while ((unsigned char) *p > ' ') {
            p++;
        }
        if (p > t && strncmp(t, key, klen) == 0) {
            char buf[32];
            size_t n = (size_t) (p - t) - klen;
            if (n >= sizeof(buf)) {
                n = sizeof(buf) - 1;
            }
            memcpy(buf, t + klen, n);
            buf[n] = '\0';
            return (s32) strtol(buf, NULL, 0);
        }
        if (*p != '\0' && (unsigned char) *p < ' ') {
            p++;   /* a control byte inside: tokenSplit stops a token there too */
        }
    }
    return -1;
}

/* boss.c, where bossMainloop picks the stage's string: the cart's string
 * for it ("" = none). `mp` = the multiplayer lookup (id+400 first);
 * `compiled` = the compiled table's string (logged only when they differ). */
const char *portStageMemSelect(s32 stagenum, s32 mp, const char *compiled)
{
    s32 pass, i;

    sMemStr[0] = '\0';
    if (sMemTable == 0) {
        return sMemStr;
    }
    for (pass = mp ? 0 : 1; pass < 2; pass++) {
        const u32 want = (u32) stagenum + (pass == 0 ? 400u : 0u);
        for (i = 0; i < 256; i++) {
            const u32 id = romdataCdataReadU32(sMemTable + 8u * (u32) i);
            const char *s;
            if (id == 0) {
                break;
            }
            if (id != want) {
                continue;
            }
            s = romdataCdataString(romdataCdataReadU32(sMemTable + 8u * (u32) i + 4u));
            if (s != NULL) {
                strncpy(sMemStr, s, sizeof(sMemStr) - 1);
                sMemStr[sizeof(sMemStr) - 1] = '\0';
            }
            break;
        }
        if (sMemStr[0] != '\0') {
            break;
        }
    }
    if (stagenum != sMemStage || mp != sMemMp) {
        sMemStage = stagenum;
        sMemMp = mp;
        if (sMemStr[0] != '\0' && (compiled == NULL || strcmp(compiled, sMemStr) != 0)) {
            portConLogf("ge: stage memory: stage %d%s: this cart asks \"%s\"\n", stagenum, mp ? " (multiplayer)" : "", sMemStr);
        }
    }
    return sMemStr;
}

/* `bytes` = the port's size for pool `key` ("-mgfx", "-mvtx", "-mt",
 * "-ma"; already doubled); the cart's value when it asks for more */
s32 portStageMemFloor(const char *key, s32 bytes)
{
    const s32 kb = ckMemToken(sMemStr, key);

    if (kb > 0 && kb <= 0x10000 && kb * 1024 > bytes) {
        portConLogf("ge: stage memory: %s %d KB from this cart (the port's doubled stock size: %d KB)\n", key, kb, bytes / 1024);
        return kb * 1024;
    }
    return bytes;
}

static void ckMemServe(void)
{
    sMemTable = ckMemTableAddr();
    sMemStr[0] = '\0';
    sMemStage = sMemMp = -1;
    if (sMemTable == 0) {
        portConLogf("ge: stage memory: this cart's bossMainloop no longer builds its table's address - the port's sizes only\n");
    } else if (sMemTable != 0x800241BCu) {
        portConLogf("ge: stage memory: this cart keeps its stage memory table at %08X (stock 800241BC)\n", sMemTable);
    }
}

/* ---- the new-save template (file2.c BLANKSAVEDATA) --------------------- */
/* A new or erased folder starts as BLANKSAVEDATA - on the cart, ten copies
 * of the 0x60-byte save_data initialiser in file2.o's .data (8002C520,
 * C580, C5E0, then C660.. every 0x60). 169 carts change them: 007 mode
 * already open (165), every cheat unlocked (127), "display ammo" off (62).
 * When all ten copies agree on this cart and differ from stock, that
 * template is every new folder's start (file2.c and the port's midas.sav
 * loader call portBlankSaveApply right after `= BLANKSAVEDATA`). Host
 * layout = the cart's (no pointers): s32 chksum1/2 and u16 options swapped. */
static const u32 sSaveTplVa[10] = {
    0x8002C520u, 0x8002C580u, 0x8002C5E0u, 0x8002C660u, 0x8002C6C0u,
    0x8002C720u, 0x8002C780u, 0x8002C7E0u, 0x8002C840u, 0x8002C8A0u,
};
static u8 sSaveTpl[0x60];   /* host layout */
static u8 sSaveTplOn;

void portBlankSaveApply(void *save)
{
    if (sSaveTplOn && save != NULL) {
        memcpy(save, sSaveTpl, sizeof(sSaveTpl));
    }
}

static void ckSaveTplServe(void)
{
    static const u8 stockTpl[0x60] = { 0, 0, 0, 0, 0, 0, 0, 0, 0x80, 0x00, 0xFF, 0xFF, 0x00, 0x3A };
    u8 be[0x60], other[0x60];
    s32 k, i;
    u32 w;
    u16 opt;

    sSaveTplOn = 0;
    for (k = 0; k < 10; k++) {
        u8 *dst = k == 0 ? be : other;
        for (i = 0; i < 0x60; i += 4) {
            w = romdataCdataReadU32(sSaveTplVa[k] + (u32) i);
            dst[i] = (u8) (w >> 24);
            dst[i + 1] = (u8) (w >> 16);
            dst[i + 2] = (u8) (w >> 8);
            dst[i + 3] = (u8) w;
        }
        if (k > 0 && memcmp(be, other, sizeof(be)) != 0) {
            if (memcmp(be, stockTpl, sizeof(be)) != 0) {
                portConLogf("ge: new save: this cart's ten BLANKSAVEDATA copies do not agree (copy %d at %08X) - the compiled template kept\n",
                            k, sSaveTplVa[k]);
            }
            return;
        }
    }
    if (memcmp(be, stockTpl, sizeof(be)) == 0) {
        return;
    }
    memcpy(sSaveTpl, be, sizeof(sSaveTpl));
    w = portBe32(be);
    memcpy(sSaveTpl + 0, &w, 4);
    w = portBe32(be + 4);
    memcpy(sSaveTpl + 4, &w, 4);
    opt = (u16) (((u16) be[0xC] << 8) | be[0xD]);
    memcpy(sSaveTpl + 0xC, &opt, 2);
    sSaveTplOn = 1;
    portConLogf("ge: new save: this cart's new-folder template: 007 mode %s, options %04X (stock 003A), cheats %02X %02X %02X, flags %02X, volumes %02X/%02X\n",
                be[9] ? "OPEN" : "locked", opt, be[0xE], be[0xF], be[0x10], be[8], be[0xA], be[0xB]);
}

/* ---- the global guard AI lists (chraidata.c g_GlobalAILists) ----------- */
/* 18 lists every setup can jump to (GAILIST_*), byte streams in the data
 * segment, found through the table at 8003744C (chrai.c's two lookups build
 * its address: 7F0352AC/B0, 7F0353F4/F8). 44 carts edit them (42 the same
 * 13 bytes of the persistent chase loop; GoldenEye Tower Project shortens
 * one and adds id 253). The lists are bytes interpreted by chrai.c exactly as
 * a setup's own lists are (romfile_setup.c copies those verbatim; the
 * Footsteps command ids are resolved when they run), so a cart's list is
 * served as its bytes: each one is bounded by the next list in memory (the
 * table itself bounds the last) and must end in EndList where chraiitemsize
 * walks it. A list identical to the compiled one keeps the compiled pointer;
 * the table is rebuilt in the cart's order when anything differs. Any list
 * that does not walk = the whole compiled table kept. */
#define GAI_CAP 64
#define GAI_POOL (32 * 1024)
extern AIListRecord g_GlobalAILists[GAI_CAP];
extern s32 chraiitemsize(u8 *AIList, s32 offset);
static AIListRecord sAiCompiled[GAI_CAP];
static s32 sAiCompiledN = -1;
static u8 sAiPool[GAI_POOL];

/* bytes [va, va+n) of the cart's data segment / pak image (outside reads
 * as 0s, which no list walk accepts: a zero byte is not EndList) */
static void ckCdataBytes(u32 va, u8 *out, u32 n)
{
    u32 i;
    for (i = 0; i < n; i++) {
        const u32 w = romdataCdataReadU32((va + i) & ~3u);
        out[i] = (u8) (w >> (24 - 8 * ((va + i) & 3u)));
    }
}

/* the length of the AI list at `p` up to and including its EndList, within
 * `max` bytes; -1 = it does not end there */
static s32 ckAiListLen(u8 *p, s32 max)
{
    s32 o = 0;
    while (o < max) {
        s32 n;
        if (p[o] == AI_EndList) {
            return o + 1;
        }
        n = chraiitemsize(p, o);
        if (n < 1) {
            return -1;
        }
        o += n;
    }
    return -1;
}

static void ckGlobalAiServe(void)
{
    u32 tab, a1, a2, ptr[GAI_CAP], end;
    s32 id[GAI_CAP], n, i, j, ok1 = 1, ok2 = 1, ndiff = 0, used = 0;
    AIListRecord out[GAI_CAP];
    s32 lens[GAI_CAP];
    extern u32 romdataCodeLuiAddiu(u32 luiVaddr, u32 addiuVaddr, int *ok);

    if (sAiCompiledN < 0) {
        for (sAiCompiledN = 0; sAiCompiledN < GAI_CAP - 1 && g_GlobalAILists[sAiCompiledN].ailist != NULL; sAiCompiledN++) {
            sAiCompiled[sAiCompiledN] = g_GlobalAILists[sAiCompiledN];
        }
    }
    a1 = romdataCodeLuiAddiu(0x7F0352ACu, 0x7F0352B0u, &ok1);
    a2 = romdataCodeLuiAddiu(0x7F0353F4u, 0x7F0353F8u, &ok2);
    if (!ok1 || !ok2 || a1 != a2) {
        portConLogf("ge: global AI lists: this cart's chrai.c lookups do not build one table address (%08X/%08X) - the compiled lists kept\n", a1, a2);
        return;
    }
    tab = a1;
    for (n = 0; n < GAI_CAP - 1; n++) {
        ptr[n] = romdataCdataReadU32(tab + 8u * (u32) n);
        id[n] = (s32) romdataCdataReadU32(tab + 8u * (u32) n + 4u);
        if (ptr[n] == 0) {
            break;
        }
    }
    if (n == 0 || n >= GAI_CAP - 1) {
        portConLogf("ge: global AI lists: this cart's table at %08X has %d entries - the compiled lists kept\n", tab, n);
        return;
    }
    for (i = 0; i < n; i++) {
        u8 *dst = sAiPool + used;
        s32 len, max;
        /* the bound: the nearest list above it, else the table (lists sit
         * below it in stock), else 2 KB */
        end = 0xFFFFFFFFu;
        for (j = 0; j < n; j++) {
            if (ptr[j] > ptr[i] && ptr[j] < end) {
                end = ptr[j];
            }
        }
        if (tab > ptr[i] && tab < end) {
            end = tab;
        }
        max = (end == 0xFFFFFFFFu || end - ptr[i] > 2048u) ? 2048 : (s32) (end - ptr[i]);
        if (used + max > GAI_POOL) {
            portConLogf("ge: global AI lists: this cart's lists pass the %d-byte pool - the compiled lists kept\n", GAI_POOL);
            return;
        }
        ckCdataBytes(ptr[i], dst, (u32) max);
        len = ckAiListLen(dst, max);
        if (len < 0) {
            portConLogf("ge: global AI lists: list %d (id %d) at %08X does not end in EndList within %d bytes - the compiled lists kept\n",
                        i, id[i], ptr[i], max);
            return;
        }
        lens[i] = len;
        out[i].ID = id[i];
        out[i].ailist = (AIRecord *) dst;
        for (j = 0; j < sAiCompiledN; j++) {
            if (sAiCompiled[j].ID == id[i]) {
                u8 *cp = (u8 *) sAiCompiled[j].ailist;
                s32 clen = ckAiListLen(cp, 4096);
                if (clen == len && memcmp(cp, dst, (size_t) len) == 0) {
                    out[i].ailist = sAiCompiled[j].ailist;   /* the same list: the compiled pointer */
                }
                break;
            }
        }
        if ((u8 *) out[i].ailist == dst) {
            ndiff++;
            used += (len + 3) & ~3;
            if (j == sAiCompiledN) {
                portConLogf("ge: global AI lists: id %d (%d bytes at %08X) is this cart's own list - added\n", id[i], len, ptr[i]);
            } else {
                portConLogf("ge: global AI lists: id %d differs on this cart (%d bytes at %08X) - the cart's list served\n", id[i], len, ptr[i]);
            }
        }
    }
    if (n != sAiCompiledN) {
        ndiff++;
    } else {
        for (i = 0; i < n; i++) {
            ndiff += out[i].ID != sAiCompiled[i].ID;
        }
    }
    if (ndiff == 0) {
        return;   /* stock: the compiled table as it is */
    }
    for (i = 0; i < n; i++) {
        g_GlobalAILists[i] = out[i];
    }
    for (; i < GAI_CAP; i++) {
        g_GlobalAILists[i].ailist = NULL;
        g_GlobalAILists[i].ID = 0;
    }
    portConLogf("ge: global AI lists: this cart's table at %08X served (%d lists, %d bytes of its own)\n", tab, n, used);
}

/* ---- the cast parade's random guns (front.c) --------------------------- */
/* random_rifles_in_intro (6 props) / random_pistols_in_intro (10): what a
 * cast member holds. 6 / 5 carts change them (Tomorrow Never Dies: its own
 * guns; the Ken Lobb Classic: every pistol a PP7). Served from where the
 * cast code builds each table's address (7F018A64/68, 7F018AC0/C4); a prop
 * id past the prop records keeps the compiled table. */
extern s32 random_rifles_in_intro[6];
extern s32 random_pistols_in_intro[10];

static void ckCastGunsServe(void)
{
    extern u32 romdataCodeLuiAddiu(u32 luiVaddr, u32 addiuVaddr, int *ok);
    static const struct {
        const char *what;
        u32 lui, addiu;
        s32 *host;
        u32 n;
    } t[2] = {
        { "rifles", 0x7F018A64u, 0x7F018A68u, random_rifles_in_intro, 6 },
        { "pistols", 0x7F018AC0u, 0x7F018AC4u, random_pistols_in_intro, 10 },
    };
    s32 k;
    u32 i;

    for (k = 0; k < 2; k++) {
        s32 v[10], ndiff = 0;
        int ok = 1;
        u32 va = romdataCodeLuiAddiu(t[k].lui, t[k].addiu, &ok);
        if (!ok) {
            continue;
        }
        for (i = 0; i < t[k].n; i++) {
            v[i] = (s32) romdataCdataReadU32(va + 4u * i);
            if (v[i] < 0 || v[i] >= 512) {
                portConLogf("ge: cast parade: this cart's %s table at %08X holds prop %d - the compiled table kept\n", t[k].what, va, v[i]);
                ndiff = -1;
                break;
            }
            ndiff += v[i] != t[k].host[i];
        }
        if (ndiff > 0) {
            memcpy(t[k].host, v, sizeof(s32) * t[k].n);
            portConLogf("ge: cast parade: the random %s are this cart's (%d of %u differ; at %08X)\n", t[k].what, ndiff, t[k].n, va);
        }
    }
}

/* ---- multiplayer defaults (front.c / mp_weapon.c .data) ----------------- */
/* The weapon set and arena a multiplayer menu opens on: mp_weapon_set
 * (80049160, stock 0x0B Automatics... ; Goldfinger / the XBLA pack 1,
 * Tomorrow Never Dies 0, RickRoll 0x0A) and MP_stage_selected (8002B534,
 * stock 1). Only the boot value: a netgame's are the host's (netfront.c
 * copies the manifest's over them), saved match settings still load over
 * them, a demo carries its own. aim_sight_adjustment is not served: the
 * port's per-player aim keys replace Rare's row (front.c). */
extern s32 mp_weapon_set;
extern s32 MP_stage_selected;

static void ckMpDefaultsServe(void)
{
    static const struct {
        const char *what;
        u32 va;
        s32 *host;
        s32 lo, hi;
    } t[2] = {
        { "mp_weapon_set (the weapon set)", 0x80049160u, &mp_weapon_set, 0, 0x0D },
        { "MP_stage_selected (the arena)", 0x8002B534u, &MP_stage_selected, 0, 11 },
    };
    s32 k;

    for (k = 0; k < 2; k++) {
        const s32 v = (s32) romdataCdataReadU32(t[k].va);
        if (v == *t[k].host) {
            continue;
        }
        if (v < t[k].lo || v > t[k].hi) {
            portConLogf("ge: multiplayer default: %s is %d on this cart - out of range, %d kept\n", t[k].what, v, *t[k].host);
            continue;
        }
        portConLogf("ge: multiplayer default: %s %d on this cart (compiled %d)\n", t[k].what, v, *t[k].host);
        *t[k].host = v;
    }
}

/* ---- the watch / HUD text colours -------------------------------------- */
/* The watch pages, the MP watch menu, the player-data screen and the HUD
 * weapon string draw their text in two colours: 0x00FF00B0 (the watch green)
 * and 0xA0FFA0F0 (the highlighted row), each built by a `lui ; ori` pair at
 * every use (40 and 22 sites, found in the stock cart's code by value). Six
 * carts recolour the watch (Goldfinger yellow, TND / RickRoll / TSWLM /
 * Training -1 their own); every one changes ALL the pairs of a colour alike.
 * When every pair of a colour decodes to one value on this cart, the C draws
 * (options.c, mpmenu.c, gunfire.c: WATCHCOL()) use it. */
static const u32 sColGreen[40][2] = {
    { 0x7F069C3Cu, 0x7F069C40u }, { 0x7F0A79FCu, 0x7F0A7A00u }, { 0x7F0A7A60u, 0x7F0A7A64u }, { 0x7F0A7C58u,
    0x7F0A7C5Cu }, { 0x7F0A7CB8u, 0x7F0A7CC4u }, { 0x7F0A7E60u, 0x7F0A7E64u }, { 0x7F0A824Cu, 0x7F0A8250u },
    { 0x7F0A82C0u, 0x7F0A82C4u }, { 0x7F0AB52Cu, 0x7F0AB540u }, { 0x7F0AB5C4u, 0x7F0AB5D0u }, { 0x7F0AB614u,
    0x7F0AB618u }, { 0x7F0AB9B4u, 0x7F0AB9BCu }, { 0x7F0AB9C8u, 0x7F0AB9D0u }, { 0x7F0AB9D8u, 0x7F0AB9DCu },
    { 0x7F0ABA08u, 0x7F0ABA10u }, { 0x7F0ABA1Cu, 0x7F0ABA24u }, { 0x7F0ABA2Cu, 0x7F0ABA30u }, { 0x7F0ABD64u,
    0x7F0ABD68u }, { 0x7F0ABE70u, 0x7F0ABE84u }, { 0x7F0ABF08u, 0x7F0ABF14u }, { 0x7F0ABF60u, 0x7F0ABF64u },
    { 0x7F0AC674u, 0x7F0AC678u }, { 0x7F0AC7E0u, 0x7F0AC7ECu }, { 0x7F0AC9B4u, 0x7F0AC9B8u }, { 0x7F0C365Cu,
    0x7F0C3660u }, { 0x7F0C4294u, 0x7F0C4298u }, { 0x7F0C437Cu, 0x7F0C4380u }, { 0x7F0C44E0u, 0x7F0C44E4u },
    { 0x7F0C46B8u, 0x7F0C46BCu }, { 0x7F0C47C8u, 0x7F0C47CCu }, { 0x7F0C4D28u, 0x7F0C4D2Cu }, { 0x7F0C4E20u,
    0x7F0C4E24u }, { 0x7F0C51A0u, 0x7F0C51A4u }, { 0x7F0C5854u, 0x7F0C5858u }, { 0x7F0C5950u, 0x7F0C5954u },
    { 0x7F0C5A28u, 0x7F0C5A2Cu }, { 0x7F0C5B00u, 0x7F0C5B04u }, { 0x7F0C5C74u, 0x7F0C5C78u }, { 0x7F0C5DD4u,
    0x7F0C5DD8u }, { 0x7F0C5FECu, 0x7F0C5FF0u }
};
static const u32 sColSel[22][2] = {
    { 0x7F0A7938u, 0x7F0A793Cu }, { 0x7F0A8A50u, 0x7F0A8A54u }, { 0x7F0A8C54u, 0x7F0A8C58u }, { 0x7F0A9A68u,
    0x7F0A9A6Cu }, { 0x7F0AB54Cu, 0x7F0AB550u }, { 0x7F0AB69Cu, 0x7F0AB6A0u }, { 0x7F0ABA88u, 0x7F0ABA90u },
    { 0x7F0ABA9Cu, 0x7F0ABAA4u }, { 0x7F0ABAACu, 0x7F0ABAB0u }, { 0x7F0ABD04u, 0x7F0ABD08u }, { 0x7F0ABE90u,
    0x7F0ABE94u }, { 0x7F0ABFD8u, 0x7F0ABFDCu }, { 0x7F0AC34Cu, 0x7F0AC350u }, { 0x7F0AC7B4u, 0x7F0AC7B8u },
    { 0x7F0AC7E4u, 0x7F0AC7F0u }, { 0x7F0AC918u, 0x7F0AC91Cu }, { 0x7F0C36C4u, 0x7F0C36D0u }, { 0x7F0C4220u,
    0x7F0C422Cu }, { 0x7F0C43E8u, 0x7F0C43F4u }, { 0x7F0C454Cu, 0x7F0C4558u }, { 0x7F0C5C00u, 0x7F0C5C0Cu },
    { 0x7F0C5D60u, 0x7F0C5D6Cu }
};
static u32 sWatchGreen = 0x00FF00B0u, sWatchSel = 0xA0FFA0F0u;

u32 portWatchColour(u32 stock)
{
    return stock == 0x00FF00B0u ? sWatchGreen : stock == 0xA0FFA0F0u ? sWatchSel : stock;
}

static u32 ckColPairs(const u32 (*sites)[2], s32 n, u32 stock, const char *what)
{
    u32 v = 0;
    s32 i;

    for (i = 0; i < n; i++) {
        const u32 w1 = portCartCodeCartWord(sites[i][0]), w2 = portCartCodeCartWord(sites[i][1]);
        const u32 r = (w1 >> 16) & 0x1Fu;
        u32 c;
        if ((w1 >> 26) != 0x0Fu || (w2 >> 26) != 0x0Du || ((w2 >> 21) & 0x1Fu) != r || ((w2 >> 16) & 0x1Fu) != r) {
            return stock;   /* a pair no longer there: the code was rewritten */
        }
        c = ((w1 & 0xFFFFu) << 16) | (w2 & 0xFFFFu);
        if (i > 0 && c != v) {
            portConLogf("ge: watch colours: this cart's %s pairs do not agree (%08X / %08X at %08X) - stock kept\n", what, v, c, sites[i][0]);
            return stock;
        }
        v = c;
    }
    if (v != stock) {
        portConLogf("ge: watch colours: the %s is %08X on this cart (stock %08X, %d sites)\n", what, v, stock, n);
    }
    return v;
}

static void ckWatchColServe(void)
{
    sWatchGreen = ckColPairs(sColGreen, 40, 0x00FF00B0u, "watch green");
    sWatchSel = ckColPairs(sColSel, 22, 0xA0FFA0F0u, "highlighted row colour");
}

/* ---- interface_menu07_missionsel: a short campaign's folder clamp -------- */
/* Stock stores the highlighted folder at 7F00E0F0/F4 (`lui at,0x8007 ; sw
 * t6,-0x687C(at)` = mission_difficulty_highlighted). A short campaign jumps
 * from there (`j T ; nop`) into its own loop and back to 7F00E0F4 - the
 * folders past its last mission stay unselectable however the cursor, the
 * mouse or an unlock-all lit them. Seen in two encodings (census 2026-11-09,
 * docs/port/cart-code.md "Mission folder clamp"):
 *   [li a0,1] slti at,t6,N ; beql at,a0,X | bnezl at,X ; lui at,0x8007 ;
 *   li a0,S ; j T | b T ; subu t6,t6,a0 ; X: j 7F00E0F4 ; sw t6,-0x687C(at)
 * T is in the game-code tail (7F0D2Fxx) or the Footsteps data-segment tail
 * (7005Cxxx = 8005Cxxx in the data segment). Anything else at the site is
 * logged and the compiled store (no clamp) kept. */
#define MSEL_SITE   0x7F00E0F0u
#define MSEL_STOCK0 0x3C018007u   /* lui at,0x8007 */
#define MSEL_STOCK1 0xAC2E9784u   /* sw t6,-0x687C(at) */
#define MSEL_SUBU   0x01C47023u   /* subu t6,t6,a0 */
#define MSEL_JBACK  0x0BC0383Du   /* j 7F00E0F4 */
static s32 sMselLimit = -1;       /* N (-1 = no clamp) */
static s32 sMselStep;             /* S */

s32 portMissionSelClamp(s32 h)
{
    if (sMselLimit >= 0) {
        while (h >= sMselLimit) {   /* the cart's loop, as it runs on the console */
            h -= sMselStep;
        }
    }
    return h;
}

/* a word of the cart's code at a jump target: game code, or the data
 * segment's tail as game code addresses it (0x70xxxxxx) */
static u32 ckCodeAt(u32 va)
{
    if (va >= 0x7F000000u) {
        return portCartCodeCartWord(va);
    }
    if (va >= 0x70000000u && va < 0x70800000u) {
        u32 w = portCartCodeCartWord(va);   /* boot code */
        return w != 0 ? w : romdataCdataReadU32(va + 0x10000000u);
    }
    return 0;
}

static void ckMissionSelServe(void)
{
    const u32 w0 = portCartCodeCartWord(MSEL_SITE), w1 = portCartCodeCartWord(MSEL_SITE + 4u);
    u32 t, p, x, w;
    s32 n, s;

    sMselLimit = -1;
    sMselStep = 0;
    if (w0 == 0 || (w0 == MSEL_STOCK0 && w1 == MSEL_STOCK1)) {
        return;
    }
    if ((w0 >> 26) != 2u || w1 != 0) {
        portConLogf("ge: cartconst: %08X mission select's folder store is rewritten (%08X %08X), not a known clamp - not run\n", MSEL_SITE, w0, w1);
        return;
    }
    t = ((MSEL_SITE + 4u) & 0xF0000000u) | ((w0 & 0x03FFFFFFu) << 2);
    p = t;
    if (ckCodeAt(p) == 0x24040001u) {              /* li a0,1 (the beql's comparand) */
        p += 4u;
    }
    w = ckCodeAt(p);                               /* slti at,t6,N */
    if ((w >> 16) != 0x29C1u) {
        goto unknown;
    }
    n = (s32) (s16) (w & 0xFFFFu);
    w = ckCodeAt(p + 4u);                          /* beql at,a0,X (a0 = 1) | bnezl at,X */
    if (!(((w >> 16) == 0x5024u && p != t) || (w >> 16) == 0x5420u)) {
        goto unknown;
    }
    x = p + 8u + ((u32) (s32) (s16) (w & 0xFFFFu) << 2);
    if (ckCodeAt(p + 8u) != MSEL_STOCK0) {         /* lui at,0x8007 (likely slot) */
        goto unknown;
    }
    w = ckCodeAt(p + 12u);                         /* li a0,S */
    if ((w >> 16) != 0x2404u) {
        goto unknown;
    }
    s = (s32) (s16) (w & 0xFFFFu);
    w = ckCodeAt(p + 16u);                         /* j T | b T */
    if (!(((w >> 26) == 2u && (((p + 20u) & 0xF0000000u) | ((w & 0x03FFFFFFu) << 2)) == t) ||
          ((w >> 16) == 0x1000u && p + 20u + ((u32) (s32) (s16) (w & 0xFFFFu) << 2) == t))) {
        goto unknown;
    }
    if (ckCodeAt(p + 20u) != MSEL_SUBU || ckCodeAt(x) != MSEL_JBACK || ckCodeAt(x + 4u) != MSEL_STOCK1) {
        goto unknown;
    }
    if (n < 1 || n > 0x7FFF || s < 1 || s > 0x7FFF) {
        portConLogf("ge: cartconst: mission select clamp at %08X: limit %d step %d out of bounds - not run\n", t, n, s);
        return;
    }
    sMselLimit = n;
    sMselStep = s;
    portConLogf("ge: cartconst: mission select clamp (j %08X): a folder >= %d steps back by %d - this cart's campaign has %d slot(s)\n", t, n, s, n);
    return;
unknown:
    portConLogf("ge: cartconst: %08X mission select's folder store jumps to %08X, not a known clamp (%08X %08X %08X %08X) - not run\n", MSEL_SITE, t,
                ckCodeAt(t), ckCodeAt(t + 4u), ckCodeAt(t + 8u), ckCodeAt(t + 12u));
}

/* ---- the body armour a cheat leaves out (prop.c) ----------------------- */
/* proplvreset2's armour case tests the object's difficulty flags (`lw t4,12(s2)
 * ; and t7,t4,s4` at 7F0045C8) and makes the pickup. Tournament Edition's "No
 * Body Armor" tests a cheat byte in their place (`lui t4,hi ; lb t7,lo(t4)`:
 * g_CheatActivated[22]) and leaves the armour out of the level while it is on;
 * the flags test moved to the tail it then jumps to, so the C's own test stays.
 * Any byte of g_CheatActivated (0x800696A0 + id) is taken, nothing else. */
static s32 sArmourOffCheat;

static void ckArmourCheatServe(void)
{
    const u32 a = ckCodeAt(0x7F0045C8u), b = ckCodeAt(0x7F0045CCu);

    sArmourOffCheat = 0;
    if ((a >> 16) == 0x3C0Cu && (b >> 16) == 0x818Fu) {   /* lui t4,hi ; lb t7,lo(t4) */
        const u32 addr = ((a & 0xFFFFu) << 16) + (u32) (s32) (s16) (b & 0xFFFFu);

        if (addr > 0x800696A0u && addr < 0x800696A0u + (u32) CHEAT_INVALID) {
            sArmourOffCheat = (s32) (addr - 0x800696A0u);
            portConLogf("ge: cartconst: body armour: this cart leaves it out of a level while cheat %d is on (its test at 7F0045C8)\n",
                        sArmourOffCheat);
        } else {
            portConLogf("ge: cartconst: body armour: this cart tests the byte at %08X before making it - not a cheat flag, not followed\n", addr);
        }
    }
}

/** prop.c, the armour case: 1 = this cart's own option says no body armour.
 *  The option is on from the cart's own cheat menu (g_CheatActivated) or, with
 *  2+ players, from its row on the Multiplayer Cheats page. In a netgame only
 *  the page counts: it is the host's on every machine (the manifest's second
 *  cheat word, protocol 94), and what this machine ticked in the cart's menu
 *  nobody else knows. */
s32 portCartArmourOff(void)
{
    extern u8 g_CheatActivated[];
    extern s32 portMpCheatOn(s32 id);   /* port_mpcheats.c */
    extern s32 portMultiRegime(void);

    if (sArmourOffCheat <= 0) {
        return 0;
    }
    return g_CheatActivated[sArmourOffCheat] != 0 || (portMultiRegime() && portMpCheatOn(sArmourOffCheat));
}

/* ---- the aircraft rotor's sound (propobj.c object tick, 7F0481DC) --------- */
/* Rare: `li a1,0x3A ; jal sndPlaySfx` - a spinning rotor in earshot starts the
 * helicopter loop. Tournament Edition's arenas with propellers (Air Raid,
 * Volcano: aircraft objects spun by AircraftRotorSpeed) would all drone, so the
 * cart blanks the call (li a1,0 ; nop). The port's compiled C played it anyway
 * (Murk 2026-12-08). Followed: the call gone = no sound; the id changed = that
 * sound; anything else = Rare's. */
static s32 sRotorSfx = 0x3A;

static void ckRotorSoundServe(void)
{
    const u32 a = ckCodeAt(0x7F0481DCu), b = ckCodeAt(0x7F0481E0u);

    sRotorSfx = 0x3A;
    if ((a >> 16) != 0x2405u) {
        return;   /* not `li a1,imm`: code this does not read */
    }
    if (b == 0u) {
        sRotorSfx = -1;
        portConLogf("ge: cartconst: rotor sound: this cart's code does not play it (the call at 7F0481E0 is blanked)\n");
    } else if ((b >> 26) == 3u && (a & 0xFFFFu) != 0x3Au) {
        sRotorSfx = (s32) (a & 0xFFFFu);
        portConLogf("ge: cartconst: rotor sound: this cart plays sound %d there\n", sRotorSfx);
    }
}

/** propobj.c: the sound a spinning rotor starts on this cart, -1 = none */
s32 portCartRotorSfx(void)
{
    return sRotorSfx;
}


s32 portCartNoSolo(void)
{
    return g_CartConst[CK_MODESEL_FEWPADS_TO] != 0x10 && g_CartConst[CK_MODESEL_SOLO_LABEL] == 1;
}

/* ---- the serve ---------------------------------------------------------- */
void portCartConstServe(void)
{
    s32 v[CK_COUNT], how[CK_COUNT];
    s32 i, j, n = 0, bad = 0;

    for (i = 0; i < CK_COUNT; i++) {
        const u32 sw = portCartCodeStockWord(sSites[i].va);
        if (sw != 0 && sw != sSites[i].stock) {
            /* a typo in CARTCONST_LIST: never read a site we mis-described */
            portConLogf("ge: cartconst: SITE TABLE ERROR: %08X is %08X on the stock cart, the list says %08X (%s) - stock value\n",
                        sSites[i].va, sw, sSites[i].stock, sSites[i].what);
            v[i] = CK_STOCKVAL(sSites[i].kind, sSites[i].stock);
            how[i] = 2;
            bad++;
            continue;
        }
        v[i] = ckRead(&sSites[i], &how[i]);
    }
    /* a constant emitted twice must agree */
    for (i = 0; i < CK_COUNT; i++) {
        if (sSites[i].grp == 0) {
            continue;
        }
        for (j = 0; j < CK_COUNT; j++) {
            if (j != i && sSites[j].grp == sSites[i].grp && v[j] != v[i]) {
                portConLogf("ge: cartconst: %08X and %08X are one constant but this cart has %d / %d - stock kept (%s)\n",
                            sSites[i].va, sSites[j].va, v[i], v[j], sSites[i].what);
                v[i] = CK_STOCKVAL(sSites[i].kind, sSites[i].stock);
                v[j] = CK_STOCKVAL(sSites[j].kind, sSites[j].stock);
                how[i] = how[j] = 2;
            }
        }
    }
    for (i = 0; i < CK_COUNT; i++) {
        const s32 stockv = CK_STOCKVAL(sSites[i].kind, sSites[i].stock);
        g_CartConst[i] = v[i];
        if (how[i] == 1 && v[i] != stockv) {
            n++;
            if (sSites[i].kind == CKK_HI) {
                u32 a = (u32) v[i], b = (u32) stockv;
                f32 fa, fb;
                memcpy(&fa, &a, 4);
                memcpy(&fb, &b, 4);
                portConLogf("ge: cartconst: %08X %s: %08X (float %g) on this cart (stock %08X, %g)\n", sSites[i].va, sSites[i].what,
                            a, (double) fa, b, (double) fb);
            } else {
                portConLogf("ge: cartconst: %08X %s: %d on this cart (stock %d)\n", sSites[i].va, sSites[i].what, v[i], stockv);
            }
        } else if (how[i] >= 2 && portCartCodeCartWord(sSites[i].va) != sSites[i].stock && !bad) {
            portConLogf("ge: cartconst: %08X %s: the cart's word %08X is not the stock instruction%s - stock %d kept\n",
                        sSites[i].va, sSites[i].what, portCartCodeCartWord(sSites[i].va),
                        how[i] == 3 ? " with an immediate in bounds" : "", stockv);
        }
    }
    if (n) {
        portConLogf("ge: cartconst: %d constant(s) of this cart's code applied\n", n);
    }
    ckPropTableServe();
    ckAmmoServe();
    ckGunFireServe();
    ckItemSwitchServe();
    ckHeadHatServe();
    ckMemServe();
    ckSaveTplServe();
    ckGlobalAiServe();
    ckCastGunsServe();
    ckMpDefaultsServe();
    ckWatchColServe();
    ckMissionSelServe();
    ckArmourCheatServe();
    ckRotorSoundServe();
    {
        extern void portFolderStringsServe(void);   /* front.c */
        portFolderStringsServe();
    }
    {
        extern void portExplosionTypesServe(void);   /* explosion.c */
        portExplosionTypesServe();
    }
}

