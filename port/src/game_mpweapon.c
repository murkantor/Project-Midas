/* Multiplayer weapon sets the port adds: custom sets from .gewset files, the
 * weapon catalog, Random / Random Set rolls, spawn-with-weapon.
 * Moved out of src/game/mp_weapon.c. */

#include <ultra64.h>
#include <bondconstants.h>
#include "mp_weapon.h"
#include "assets/obseg/text/LmpweaponsE.h"
#include "port_game.h"
#include "game_mpweapon.h"
#include <stdio.h>


struct s_mp_weapon_set mp_weapon_set_custom[8];
static struct s_mp_weapon_set port_mp_catalog[PORT_MP_CATALOG_MAX];
static s32 port_mp_catalog_n = -1;

/* THE REST OF THE WEAPONS (Murk 2026-12-13: "enable all weapons in the MP weapon selector?
 * Including Hunting knife, tank and silver gold pp7"): the ones no set of Rare's holds, for a
 * custom set's slots. The pickup model and the ammo type are the playing cart's (the catalog is
 * built again on the match's cart): the row's are what stands when the cart names none - Rare has
 * no pickup model for the Watch Laser, the Taser or the Tank, so they lie on a pad as another gun.
 * Random's pool: portMpWeaponNotRandom. */
extern PROP getPropForHeldItem(ITEM_IDS item);
extern s32 get_ammo_type_for_weapon(ITEM_IDS weapon);

static const struct s_mp_weapon_set kPortMpExtra[] = {
    INLINE_S_MP_WEAPON_SET(ITEM_KNIFE,      PROP_CHRKNIFE,       1.0, AMMO_NONE,    0,    1),
    INLINE_S_MP_WEAPON_SET(ITEM_MP5KSIL,    PROP_CHRMP5KSIL,     1.0, AMMO_9MM,     0x64, 1),
    INLINE_S_MP_WEAPON_SET(ITEM_SPECTRE,    PROP_CHRSPECTRE,     1.0, AMMO_9MM,     0x64, 1),
    INLINE_S_MP_WEAPON_SET(ITEM_SHOTGUN,    PROP_CHRSHOTGUN,     1.0, AMMO_SHOTGUN, 0x1E, 1),
    INLINE_S_MP_WEAPON_SET(ITEM_SILVERWPPK, PROP_CHRWPPK,        3.0, AMMO_9MM,     0x32, 1),
    INLINE_S_MP_WEAPON_SET(ITEM_GOLDWPPK,   PROP_CHRWPPK,        3.0, AMMO_9MM,     0x32, 1),
    INLINE_S_MP_WEAPON_SET(ITEM_WATCHLASER, PROP_CHRLASER,       1.0, AMMO_NONE,    0,    1),
    INLINE_S_MP_WEAPON_SET(ITEM_TASER,      PROP_CHRTT33,        1.0, AMMO_NONE,    0,    1),
    INLINE_S_MP_WEAPON_SET(ITEM_TANKSHELLS, PROP_CHRROCKETLAUNCH, 1.5, AMMO_NONE,   0,    1),
};

static u64 sPortMpExtraItems;   /* bit = an item the catalog has from kPortMpExtra, not from a set of the cart's */

static s32 portMpWeaponIsExtra(s32 item)
{
    return item >= 0 && item < 64 && ((sPortMpExtraItems >> item) & 1u);
}

/* Every distinct weapon in Rare's sets, sorted in the game's weapon (ITEM_IDS) order.
 * Each keeps the first slot Rare gave it, which is what a custom slot copies. */
static void portMpWeaponCatalogBuild(void)
{
    const s32 nsets = (s32) (sizeof(mp_weapon_set_text_table) / sizeof(mp_weapon_set_text_table[0]));
    s32 set, slot, k;

    port_mp_catalog_n = 0;
    sPortMpExtraItems = 0;
    for (set = 0; set < nsets; set++)
    {
        for (slot = 0; slot < 8; slot++)
        {
            const struct s_mp_weapon_set *w = &mp_weapon_set_text_table[set].weapon_set[slot];

            for (k = 0; k < port_mp_catalog_n && port_mp_catalog[k].itemID != w->itemID; k++)
            {
            }
            if (k == port_mp_catalog_n && port_mp_catalog_n < PORT_MP_CATALOG_MAX)
            {
                port_mp_catalog[port_mp_catalog_n++] = *w;
            }
        }
    }
    for (set = 0; set < (s32) (sizeof(kPortMpExtra) / sizeof(kPortMpExtra[0])); set++)
    {   /* the weapons no set of Rare's has (kPortMpExtra) */
        struct s_mp_weapon_set w = kPortMpExtra[set];
        const s32 prop = portPropForItemPlain(w.itemID);   /* this cart's own pickup model, when it has one */
        const s32 atype = get_ammo_type_for_weapon((ITEM_IDS) w.itemID);

        for (k = 0; k < port_mp_catalog_n && port_mp_catalog[k].itemID != w.itemID; k++)
        {
        }
        if (k < port_mp_catalog_n || port_mp_catalog_n >= PORT_MP_CATALOG_MAX)
        {
            continue;
        }
        if (prop >= 0)
        {
            w.propID = prop;
        }
        if (atype > 0 && atype <= AMMOTYPE_GLOBAL_MAX)
        {   /* an ammo crate holds the thirteen shared types only (MultiAmmoCrateRecord.slots) */
            w.ammotype = atype;
        }
        else
        {
            w.ammotype = AMMO_NONE;
            w.ammoamount = 0;
        }
        port_mp_catalog[port_mp_catalog_n++] = w;
        sPortMpExtraItems |= (u64) 1 << w.itemID;
    }
    for (set = 1; set < port_mp_catalog_n; set++)
    {   /* insertion sort by item id; stable, and the first-seen slot is already kept */
        const struct s_mp_weapon_set w = port_mp_catalog[set];

        for (k = set; k > 0 && port_mp_catalog[k - 1].itemID > w.itemID; k--)
        {
            port_mp_catalog[k] = port_mp_catalog[k - 1];
        }
        port_mp_catalog[k] = w;
    }
}

s32 portMpWeaponCatalogCount(void)
{
    if (port_mp_catalog_n < 0)
    {
        portMpWeaponCatalogBuild();
    }
    return port_mp_catalog_n;
}

/* the ITEM_IDS of catalog entry k */
s32 portMpWeaponCatalogItem(s32 k)
{
    return (k >= 0 && k < portMpWeaponCatalogCount()) ? (s32) port_mp_catalog[k].itemID : ITEM_UNARMED;
}

/* where `item` sits in the catalog, -1 = not one Rare's sets use */
s32 portMpWeaponCatalogIndex(s32 item)
{
    s32 k;

    for (k = 0; k < portMpWeaponCatalogCount(); k++)
    {
        if ((s32) port_mp_catalog[k].itemID == item)
        {
            return k;
        }
    }
    return -1;
}

/* the eight weapons of built-in set `set` (a New Set starts from the set in force) */
void portMpWeaponSetItems(s32 set, s32 items[8])
{
    const struct s_mp_weapon_set *src = (set == PORT_MP_WEAPONSET_CUSTOM) ? mp_weapon_set_custom
                                      : mp_weapon_set_text_table[(set >= 0 && set < PORT_MP_WEAPONSET_CUSTOM) ? set : 0].weapon_set;
    s32 slot;

    for (slot = 0; slot < 8; slot++)
    {
        items[slot] = (s32) src[slot].itemID;
    }
}

/* fill the custom slots from eight weapons and make it the set in force;
 * a weapon not in the catalog becomes Slappers (a hand-edited file) */
void portMpWeaponCustomApply(const s32 items[8])
{
    s32 slot;

    for (slot = 0; slot < 8; slot++)
    {
        s32 k = portMpWeaponCatalogIndex(items[slot]);

        if (k < 0)
        {
            k = portMpWeaponCatalogIndex(ITEM_UNARMED);
        }
        mp_weapon_set_custom[slot] = port_mp_catalog[(k >= 0) ? k : 0];
    }
    mp_weapon_set = PORT_MP_WEAPONSET_CUSTOM;
}

s32 portMpWeaponIsCustom(void)
{
    return mp_weapon_set == PORT_MP_WEAPONSET_CUSTOM;
}


struct s_mp_weapon_set mp_weapon_set_roll[8];

/* any port set (custom, random, random set): index 14 and up */
s32 portMpWeaponIsPortSet(void)
{
    return mp_weapon_set >= PORT_MP_WEAPONSET_CUSTOM;
}

static u32 portMpWeaponRandState;

static u32 portMpWeaponRand(void)
{
    u32 state = portMpWeaponRandState;

    if (state == 0)
    {
        state = (u32) portProfNow() | 1u;
    }
    state ^= state << 13;   /* xorshift32 */
    state ^= state >> 17;
    state ^= state << 5;
    portMpWeaponRandState = state;
    return state;
}

/* Online every machine rolls its own copy of the match: the roll must be the
 * same on all of them. It was seeded from each machine's clock - Murk's
 * 777b5279 deathmatch with Random weapons put another gun on every pad on
 * every machine (a client picked up the Laser where the host's copy of it
 * picked up a P90; wepdeny / "host did not fire" / ammo adopts, dmlogs).
 * Seeded from the match's game id (the manifest's, the same everywhere) and
 * Random Set limited to Rare's fourteen (a saved custom set is this
 * machine's file). 0 = not online (local multiplayer: the clock, as before). */
static u32 portMpWeaponNetSeed(void)
{
    return 0;
}

/* A MAP SCRIPT'S RANDOM NUMBER ONLINE (2026-12-16): every machine of a deathmatch runs the cart's
 * scripts, each on its own random stream - Perfect Cloak's device went to pad 55 on the host and 59
 * on both clients, so a player was cloaked on some machines only. The n-th draw of a script is made
 * of the match's seed, its place in the script and n. A machine that joined late has missed
 * draws: its numbers are its own until the next match. 0 = not such a match (randomGetNext). */
s32 portScriptRandomOnline(const void *list, s32 offset, u8 *out)
{
    extern s32 chraiGetAIListID(void *AIList, bool *isGlobalAIList);   /* chrai.c */
    static struct { const void *list; u32 draws; } lists[64];
    static u32 match;
    const u32 seed = portMpWeaponNetSeed();
    u32 h;
    s32 i;

    if (seed == 0 || portCoopActive())
    {
        return 0;
    }
    if (match != seed)
    {
        match = seed;
        memset(lists, 0, sizeof(lists));
    }
    for (i = 0; i < 63 && lists[i].list != list && lists[i].list != NULL; i++)
    {
    }
    if (i == 63 && lists[i].list != list && lists[i].list != NULL)
    {   /* (a shared counter: still the same on every machine while every machine runs every script) */
        static s32 told;

        if (!told)
        {
            told = 1;
            fprintf(stderr, "ge: script random: more than 64 scripts draw - the last ones share a count\n");
        }
    }
    lists[i].list = list;
    h = seed ^ ((u32) offset * 0x9E3779B1u) ^ (++lists[i].draws * 0x85EBCA77u);
    {   /* review 2026-12-17: the list's own id too - copies of one script (one a player) at the same
         * place drew the same numbers. Its id, not its address, is the same on every machine. */
        bool global;

        h ^= (u32) chraiGetAIListID((void *) list, &global) * 0xC2B2AE35u;
    }
    h = (h ^ (h >> 15)) * 0x2C1B3C6Du;
    h = (h ^ (h >> 12)) * 0x297A2D39u;
    *out = (u8) (h >> 24);
    return 1;
}

/* Random's explosive groups (Murk 2026-11-06: "only one explosive throwable like
 * the mines and grenades can be chosen, and only one between the grenade and
 * rocket launcher"): 1 = the throwables (Grenade, Remote / Proximity / Timed
 * Mine), 2 = the launchers (Grenade Launcher, Rocket Launcher), 0 = the rest. */
/* Source switch (Murk 2026-11-06: "fall into the one roll"): 1 = every explosive -
 * throwables and launchers - is ONE entry, so a Random set has at most one
 * explosive in all; 0 = one throwable and one launcher may both appear. */
#define PORT_RANDOM_ONE_EXPLOSIVE 1

static s32 portMpWeaponGroup(s32 item)
{
    switch (item)
    {
        case ITEM_GRENADE:
        case ITEM_REMOTEMINE:
        case ITEM_PROXIMITYMINE:
        case ITEM_TIMEDMINE:
            return 1;
        case ITEM_GRENADELAUNCH:
        case ITEM_ROCKETLAUNCH:
            return PORT_RANDOM_ONE_EXPLOSIVE ? 1 : 2;
    }
    return 0;
}

/* Random: 8 different weapons. Each explosive group is ONE entry in the pool
 * beside the ordinary weapons (no Slappers), so "a throwable?" is as likely as
 * any one ordinary weapon (15 of Rare's ordinary weapons + Shotgun, Phantom, D5K Silenced + the explosives); a group
 * drawn then gives one of its members, evenly. Never two of a group. In the
 * game's order: every explosive sorts after every ordinary weapon, so slot 1
 * (spawn with weapon) is never one. Draws: the eight of the shuffle, then one
 * per group drawn, all from portMpWeaponRand. */
/* the first slot is drawn again (below): not while a recording from before protocol 102 plays -
 * its machines rolled without it, and the pads would hold other weapons than its players took */
static s32 portMpWeaponRedraw(void)
{
    return 1;
}

/* Kept out of Random (Murk 2026-12-13: "make sure that the hunting knife, silver and gold pp7,
 * watch laser, tank and taser do not show on the Random weapon loadout"). The other weapons the
 * catalog adds - Shotgun, Phantom, D5K Silenced - roll like any gun from protocol 102; a 101
 * recording's pool is Rare's sets alone, as it was rolled. */
static s32 portMpWeaponNotRandom(s32 item)
{
    switch (item)
    {
        case ITEM_KNIFE:
        case ITEM_SILVERWPPK:
        case ITEM_GOLDWPPK:
        case ITEM_WATCHLASER:
        case ITEM_TASER:
        case ITEM_TANKSHELLS:
            return 1;
    }
    return portMpWeaponIsExtra(item) && !portMpWeaponRedraw();
}

static void portMpWeaponRollRandom(struct s_mp_weapon_set out[8])
{
    s32 pool[PORT_MP_CATALOG_MAX + 2];
    s32 members[3][PORT_MP_CATALOG_MAX];
    s32 nmem[3] = { 0, 0, 0 };
    s32 n = 0;
    s32 k, j, g;

    for (k = 0; k < portMpWeaponCatalogCount(); k++)
    {
        if (port_mp_catalog[k].itemID != ITEM_UNARMED && !portMpWeaponNotRandom((s32) port_mp_catalog[k].itemID))
        {
            g = portMpWeaponGroup((s32) port_mp_catalog[k].itemID);
            members[g][nmem[g]++] = k;
        }
    }
    for (k = 0; k < nmem[0]; k++)
    {
        pool[n++] = members[0][k];
    }
    for (g = 1; g < 3; g++)
    {
        if (nmem[g] > 0)
        {
            pool[n++] = -g;   /* the group's one entry */
        }
    }
    for (k = 0; k < 8 && k < n; k++)
    {   /* partial Fisher-Yates: the first eight of a shuffle, no repeats */
        const s32 r = k + (s32) (portMpWeaponRand() % (u32) (n - k));
        const s32 t = pool[k];

        pool[k] = pool[r];
        pool[r] = t;
    }
    for (k = 0; k < 8 && k < n; k++)
    {   /* a group drawn: one of its members */
        if (pool[k] < 0)
        {
            g = -pool[k];
            pool[k] = members[g][portMpWeaponRand() % (u32) nmem[g]];
        }
    }
    for (k = 1; k < 8 && k < n; k++)
    {   /* the game's order (the catalog is sorted by item) */
        const s32 t = pool[k];

        for (j = k; j > 0 && pool[j - 1] > t; j--)
        {
            pool[j] = pool[j - 1];
        }
        pool[j] = t;
    }
    {   /* SLOT 1 IS DRAWN AGAIN (Wreck 2026-12-09: "Seems to give the lowest ID? Which is why knives
         * appear so frequently"): sorted, slot 1 - the weapon everyone spawns with and every F0 pad's -
         * was always the lowest item of the eight, a knife three matches in four. One of the eight's
         * ordinary weapons, evenly, moves to the front; the rest keep the game's order. */
        const s32 m = portMpWeaponRedraw() ? ((n < 8) ? n : 8) : 0;   /* 0: a 101 recording's roll */
        s32 plain = 0;

        for (k = 0; k < m; k++)
        {
            plain += (portMpWeaponGroup((s32) port_mp_catalog[pool[k]].itemID) == 0);
        }
        if (plain > 1)
        {
            s32 pick = (s32) (portMpWeaponRand() % (u32) plain);

            for (k = 0; k < m; k++)
            {
                if (portMpWeaponGroup((s32) port_mp_catalog[pool[k]].itemID) == 0 && pick-- == 0)
                {
                    const s32 t = pool[k];

                    for (j = k; j > 0; j--)
                    {
                        pool[j] = pool[j - 1];
                    }
                    pool[0] = t;
                    break;
                }
            }
        }
    }
    for (k = 0; k < 8; k++)
    {
        out[k] = port_mp_catalog[pool[(k < n) ? k : 0]];
    }
}

/* GE_WROLLSTATS=N: once, roll Random for the N online seeds of game ids 1..N
 * and log how often each weapon and each group count came up (the roll in
 * force is not touched). */
static void portMpWeaponRollStats(void)
{
    static s32 done = 0;
    const char *e = getenv("GE_WROLLSTATS");
    const u32 saved = portMpWeaponRandState;
    struct s_mp_weapon_set set[8];
    s32 items[256];
    s32 groups[3][9];
    s32 slot1explosive = 0;
    s32 nseeds, i, k, g;

    if (done || e == NULL || (nseeds = atoi(e)) <= 0)
    {
        return;
    }
    done = 1;
    for (k = 0; k < 256; k++)
    {
        items[k] = 0;
    }
    for (g = 0; g < 3; g++)
    {
        for (k = 0; k < 9; k++)
        {
            groups[g][k] = 0;
        }
    }
    for (i = 1; i <= nseeds; i++)
    {
        s32 count[3] = { 0, 0, 0 };

        portMpWeaponRandState = ((u32) i * 2654435761u) | 1u;   /* portMpWeaponNetSeed of game id i */
        portMpWeaponRollRandom(set);
        for (k = 0; k < 8; k++)
        {
            items[set[k].itemID & 0xff]++;
            count[portMpWeaponGroup((s32) set[k].itemID)]++;
        }
        slot1explosive += (portMpWeaponGroup((s32) set[0].itemID) != 0);
        for (g = 0; g < 3; g++)
        {
            groups[g][count[g]]++;
        }
    }
    portConLogf("ge: wrollstats: %d seeds; throwables per set 0:%d 1:%d 2+:%d; launchers per set 0:%d 1:%d 2+:%d; slot 1 explosive %d\n",
        (int) nseeds, (int) groups[1][0], (int) groups[1][1], (int) (nseeds - groups[1][0] - groups[1][1]),
        (int) groups[2][0], (int) groups[2][1], (int) (nseeds - groups[2][0] - groups[2][1]), (int) slot1explosive);
    for (k = 0; k < 256; k++)
    {
        if (items[k] != 0)
        {
            portConLogf("ge: wrollstats: item %d in %d sets (group %d)\n", (int) k, (int) items[k], (int) portMpWeaponGroup(k));
        }
    }
    portMpWeaponRandState = saved;
}

void portMpWeaponRoll(void)
{
    const u32 netseed = portMpWeaponNetSeed();

    if (netseed != 0)
    {
        portMpWeaponRandState = netseed;
    }

    portMpWeaponRollStats();
    if (mp_weapon_set == PORT_MP_WEAPONSET_RANDOM)
    {
        portMpWeaponRollRandom(mp_weapon_set_roll);
        portConLogf("ge: mp: random weapons rolled%s: %d %d %d %d %d %d %d %d\n", (netseed != 0) ? " (online: the match's seed)" : "",
            (int) mp_weapon_set_roll[0].itemID, (int) mp_weapon_set_roll[1].itemID, (int) mp_weapon_set_roll[2].itemID,
            (int) mp_weapon_set_roll[3].itemID, (int) mp_weapon_set_roll[4].itemID, (int) mp_weapon_set_roll[5].itemID,
            (int) mp_weapon_set_roll[6].itemID, (int) mp_weapon_set_roll[7].itemID);
    }
    else if (mp_weapon_set == PORT_MP_WEAPONSET_RANDSET)
    {
        const s32 nbuilt = PORT_MP_WEAPONSET_CUSTOM;   /* Rare's fourteen */
        const s32 r = (s32) (portMpWeaponRand() % (u32) (nbuilt + ((netseed != 0) ? 0 : portWsetCount())));
        s32 slot;

        portMpWeaponCatalogCount();
        if (r < nbuilt)
        {
            for (slot = 0; slot < 8; slot++)
            {
                mp_weapon_set_roll[slot] = mp_weapon_set_text_table[r].weapon_set[slot];
            }
            portConLogf("ge: mp: random set rolled Rare's set %d\n", (int) r);
        }
        else
        {
            s32 items[8];

            portWsetLoad(portWsetName(r - nbuilt), items);
            for (slot = 0; slot < 8; slot++)
            {
                s32 k = portMpWeaponCatalogIndex(items[slot]);

                if (k < 0)
                {
                    k = portMpWeaponCatalogIndex(ITEM_UNARMED);
                }
                mp_weapon_set_roll[slot] = port_mp_catalog[(k >= 0) ? k : 0];
            }
            portConLogf("ge: mp: random set rolled custom set %s\n", portWsetName(r - nbuilt));
        }
    }
}


