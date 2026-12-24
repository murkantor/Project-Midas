/**
 * port_mpcheats.c - the Multiplayer Cheats page's switches.
 *
 * Every solo cheat, for matches of 2+ players: lv.c applies the ones that are
 * on at each stage start (and Enemy Rockets at load), per player unless the
 * cheat is global. Like the solo cheat menu, they last for the session only:
 * the options are in the "[session]" section, which portOptSave never writes,
 * and the page is not part of a Load / Save Settings preset.
 *
 * Keys are mpcheat_<name>; the table maps them to CHEAT_* ids. See
 * docs/port/mp-player-options.md (Cheats page).
 */
#include <ultra64.h>
#include "bondtypes.h"

/* headless builds have no SDL, and include/string.h has no strcmp */
static s32 mcEq(const char *a, const char *b)
{
    while (*a != '\0' && *a == *b)
    {
        a++;
        b++;
    }
    return *a == *b;
}

/* ids past every CHEAT_*: match rules that are rows of other pages */
#define PORT_MPCHEAT_FIX_BODY_HEIGHT 208
#define PORT_MPCHEAT_FLAG_WEAPON 209
#define PORT_MPCHEAT_FLAG_HOME   210

static const struct {
    const char *key;
    s32 cheat;
} kMpCheats[] = {
    { "mpcheat_invincibility",   CHEAT_INVINCIBILITY },
    { "mpcheat_2x_health",       CHEAT_2X_HEALTH },
    { "mpcheat_2x_armor",        CHEAT_2X_ARMOR },
    { "mpcheat_10x_health",      CHEAT_10X_HEALTH },
    { "mpcheat_invisibility",    CHEAT_INVISIBILITY },
    { "mpcheat_all_guns",        CHEAT_ALLGUNS },
    { "mpcheat_max_ammo",        CHEAT_MAXAMMO },
    { "mpcheat_infinite_ammo",   CHEAT_INFINITE_AMMO },
    { "mpcheat_extra_weapons",   CHEAT_EXTRA_WEAPONS },
    { "mpcheat_magnum",          CHEAT_MAGNUM },
    { "mpcheat_laser",           CHEAT_LASER },
    { "mpcheat_golden_gun",      CHEAT_GOLDEN_GUN },
    { "mpcheat_silver_pp7",      CHEAT_SILVER_PP7 },
    { "mpcheat_gold_pp7",        CHEAT_GOLD_PP7 },
    { "mpcheat_2x_rocket",       CHEAT_2X_ROCKET_LAUNCHER },
    { "mpcheat_2x_grenade",      CHEAT_2X_GRENADE_LAUNCHER },
    { "mpcheat_2x_rcp90",        CHEAT_2X_RCP90 },
    { "mpcheat_2x_throw_knife",  CHEAT_2X_THROWING_KNIFE },
    { "mpcheat_2x_hunt_knife",   CHEAT_2X_HUNTING_KNIFE },
    { "mpcheat_2x_laser",        CHEAT_2X_LASER },
    { "mpcheat_sniper_rocket",   CHEAT_PORT_SNIPER_ROCKET },
    { "mpcheat_dk_mode",         CHEAT_DK_MODE },
    { "mpcheat_tiny",            CHEAT_TINY_BOND },
    { "mpcheat_paintball",       CHEAT_PAINTBALL },
    { "mpcheat_turbo",           CHEAT_TURBO_MODE },
    { "mpcheat_no_radar",        CHEAT_NO_RADAR_MP },
    { "mpcheat_fast_anim",       CHEAT_FAST_ANIMATION },
    { "mpcheat_slow_anim",       CHEAT_SLOW_ANIMATION },
    { "mpcheat_line_mode",       CHEAT_LINEMODE },
    { "mpcheat_enemy_rockets",   CHEAT_ENEMY_ROCKETS },
    { "mpcheat_enemy_ff",        CHEAT_PORT_ENEMY_FF },
    { "mpcheat_unlock_doors",    CHEAT_PORT_UNLOCK_DOORS },
    /* The slots of Rare's table that neither his menu nor the port's lists: a cart can make
     * one its own option (Goldfinger: 5 No Armor), and without a row here it could not be ticked
     * for a match. Shown only where the cart always lists the slot (portMpCheatCartSlot,
     * menu_mpcheats.c): never on Rare's cart. */
    { "mpcheat_slot_1",          CHEAT_EXTRA_MP_CHARS },
    { "mpcheat_slot_5",          CHEAT_DEBUG_UNK5 },
    { "mpcheat_slot_6",          CHEAT_DEACTIVATE_INVINCIBILITY },
    { "mpcheat_slot_22",         CHEAT_BONDPHASE },
    { "mpcheat_slot_25",         CHEAT_DEBUG_POS },
    /* the arena's Mirrored version, picked on the arena grid (front.c portMpVerList) */
    { "mpcheat_cart_mirror",     206 },
    /* Highlight Teams (Gameplay Options; chr.c portHighlightShade): team games draw each
     * player in their team's color, as Perfect Dark's option of that name. A match rule,
     * since it changes who can be seen. */
    { "mpcheat_highlight",       207 },
    /* Body Height Fix (Gameplay Options; bondview2.c "REAL BODY HEIGHT"): the other players'
     * bodies fall and climb where the players are. A match rule: shots are judged on the
     * drawn body, so every machine draws as the host does. */
    { "mpcheat_fix_body_height", PORT_MPCHEAT_FIX_BODY_HEIGHT },
    /* Allow Weapons (Game Limits, Capture the Flag / Flag Tag; game_modes.c portModeFlagWeapon;
     * protocol 106): the flag's holder keeps both hands and its weapons; no flag is held. */
    { "mpcheat_flag_weapon",     PORT_MPCHEAT_FLAG_WEAPON },
    /* Flag Drop Off (Game Limits, Capture the Flag; game_modes.c portModeFlagHome; protocol 108):
     * a dead carrier's flag goes straight home, as before 108 - on (the default, the key off) it
     * lies where its carrier fell. Murk 2026-12-17: "as a toggle in Limits". */
    { "mpcheat_flag_home",       PORT_MPCHEAT_FLAG_HOME },
};
#define MPCHEAT_COUNT ((s32) (sizeof(kMpCheats) / sizeof(kMpCheats[0])))

static s32 s_On[MPCHEAT_COUNT];

static s32 mpCheatIndex(const char *key)
{
    s32 i;

    for (i = 0; i < MPCHEAT_COUNT; i++)
    {
        if (mcEq(key, kMpCheats[i].key))
        {
            return i;
        }
    }
    return -1;
}

/** 1 = the Cheats page has cheat `id` (a CHEAT_* value) on. */
s32 portMpCheatOn(s32 id)
{
    s32 i;

    for (i = 0; i < MPCHEAT_COUNT; i++)
    {
        if (kMpCheats[i].cheat == id)
        {
            return s_On[i];
        }
    }
    return 0;
}

/** bondview2.c "REAL BODY HEIGHT": 1 = the other players' bodies are drawn at
 * their players' real height (falling, on a ladder), not on the floor below.
 * Two switches, as the Shoot-Through Fix has:
 *  - a multiplayer match: Gameplay Options' Body Height Fix, the row above.
 *    Online it is the host's, with the rest of the page (the manifest's second
 *    cheat word), so the machine that judges a shot and the one that fired it
 *    draw the same body;
 *  - Co-Op: Port Options > Fixes' Body Height Fix ([display] fix_body_height,
 *    video.c), each machine's own - there it is how a teammate looks. */
s32 portFixBodyHeight(void)
{
    extern s32 portCoopActive(void);            /* front.c */
    extern s32 portFixBodyHeightCoop(void);     /* video.c; weak 0 */

    return portCoopActive() ? portFixBodyHeightCoop() : portMpCheatOn(PORT_MPCHEAT_FIX_BODY_HEIGHT);
}

/** 1 = the page has a row for cheat `id` (every slot of Rare's table, 1..34,
 * and the port's own): cheat.c makes a cart's cheat bytes equal to the page in
 * a netgame for exactly these. */
s32 portMpCheatHasRow(s32 id)
{
    s32 i;

    for (i = 0; i < MPCHEAT_COUNT; i++)
    {
        if (kMpCheats[i].cheat == id)
        {
            return 1;
        }
    }
    return 0;
}

/** 1 = `id` is a slot only a cart gives a meaning (the "mpcheat_slot_" rows). */
s32 portMpCheatCartSlot(s32 id)
{
    s32 i;

    for (i = 0; i < MPCHEAT_COUNT; i++)
    {
        if (kMpCheats[i].cheat == id)
        {
            const char *k = kMpCheats[i].key + 8;   /* past "mpcheat_" */

            return k[0] == 's' && k[1] == 'l' && k[2] == 'o' && k[3] == 't' && k[4] == '_';
        }
    }
    return 0;
}

/** 1 = cheat `id` is one of the 2x weapon cheats and the match is not a Co-Op
 * mission (Murk 2026-12-04: "the cheats like 2x weapons don't work in MP as
 * they don't work in the vanilla game"): lv.c does not apply it and the Cheats
 * page does not list it. Co-Op plays the solo missions, where they are Rare's
 * own. A cart that re-pointed its cheat cases (cheat.c port_cheat_cart_owns)
 * keeps every slot - there they are the cart's options. */
s32 portMpCheatDmOff(s32 id)
{
    extern s32 portCoopActive(void);    /* front.c */
    extern s32 port_cheat_cart_owns;    /* cheat.c */

    if (portCoopActive() || port_cheat_cart_owns)
    {
        return 0;
    }
    return id == CHEAT_2X_ROCKET_LAUNCHER || id == CHEAT_2X_GRENADE_LAUNCHER || id == CHEAT_2X_RCP90
        || id == CHEAT_2X_THROWING_KNIFE || id == CHEAT_2X_HUNTING_KNIFE || id == CHEAT_2X_LASER;
}

/* netplay (docs/port/netplay-coop.md): the Cheats page as two words for the
 * manifest, bit i of word w = kMpCheats[32 * w + i]; every machine plays the
 * host's. The second word is protocol 94's. */
static u32 mpCheatWord(s32 w)
{
    u32 m = 0;
    s32 i;

    for (i = 0; i < 32 && 32 * w + i < MPCHEAT_COUNT; i++)
    {
        if (s_On[32 * w + i])
        {
            m |= 1u << i;
        }
    }
    return m;
}

static void mpCheatWordSet(s32 w, u32 m)
{
    s32 i;

    for (i = 0; i < 32 && 32 * w + i < MPCHEAT_COUNT; i++)
    {
        s_On[32 * w + i] = (m >> i) & 1;
    }
}

u32 portMpCheatMask(void)
{
    return mpCheatWord(0);
}

void portMpCheatMaskSet(u32 m)
{
    mpCheatWordSet(0, m);
}

u32 portMpCheatMask2(void)
{
    return mpCheatWord(1);
}

void portMpCheatMask2Set(u32 m)
{
    mpCheatWordSet(1, m);
}

/** The CHEAT_* id behind an mpcheat_* key, -1 for any other key: the Cheats
 * page names its rows with the solo cheat menu's strings (front.c). */
s32 portMpCheatIdOf(const char *key)
{
    const s32 i = (key != NULL) ? mpCheatIndex(key) : -1;

    return (i >= 0) ? kMpCheats[i].cheat : -1;
}

/** The page's rows for the port_options.c bridge: 1 = one of ours. */
s32 portMpCheatOptionGet(const char *key, s32 *out)
{
    const s32 i = mpCheatIndex(key);

    if (i < 0)
    {
        return 0;
    }
    *out = s_On[i];
    return 1;
}

s32 portMpCheatOptionSet(const char *key, s32 v)
{
    const s32 i = mpCheatIndex(key);

    if (i < 0)
    {
        return 0;
    }
    s_On[i] = v != 0;
    return 1;
}

/* lv.c's stage log: the names of the cheats that are on, comma separated */
void portMpCheatLogLine(char *buf, s32 n)
{
    s32 i, len = 0;

    if (n <= 0)
    {
        return;
    }
    buf[0] = '\0';
    for (i = 0; i < MPCHEAT_COUNT && len < n - 1; i++)
    {
        const char *k = kMpCheats[i].key + 8;   /* past "mpcheat_" */

        if (!s_On[i])
        {
            continue;
        }
        if (len > 0 && len < n - 2)
        {
            buf[len++] = ',';
            buf[len++] = ' ';
        }
        while (*k != '\0' && len < n - 1)
        {
            buf[len++] = *k++;
        }
        buf[len] = '\0';
    }
}
