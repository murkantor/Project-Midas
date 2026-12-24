/* Multiplayer setup: the Limits values, and the Scenario screen's pick modes
 * (Game Length, Weapons and custom weapon sets, Limits, Load / Save Settings).
 * Moved out of src/game/front.c. */

#include <os_extension.h>
#include "port_util.h" /* portEnv*: cached environment switches */
#include <stdio.h> /* frontDrawCursor GE_DUMP_BOND probe */
#include <stdlib.h> /* getenv / atoi: harness knobs */
#include "cartconst.h" /* CART_K: constants this cart's code holds (cartconst.c) */
#include <assets/oddtextures.h>
#include "assets/image_externs.h"
#include <ultra64.h>
#include <bondgame.h>
#include <bondconstants.h>
#include <boss.h>
#include <fr.h>
#include "language.h"
#include <joy.h>
#include <music.h>
#include <random.h>
#include <snd.h>
#include <macro.h>  
#include "bondview.h"
#include "chr.h"
#include "chr_b.h"
#include "chraction.h"
#include "cheat.h"
#include "chrobjdata.h"
#include "file2.h"
/* PORT: these declare functions this file called undeclared (implicit int on 64-bit) */
#include "debugmenu_handler.h"
#include "gun.h"
#include "propobj.h"
#include <string.h>
#include <time.h> /* portMpTeamsRoll's seed */
extern int atoi(const char *);     /* libc; the hosted <stdlib.h> clashes with game headers */
#include "romdata_cdata.h"  /* cast parade served from the cart */
#include "front.h"
#include "image_bank.h"
#include "lv.h"
#include "initanitable.h"
#include "mp_weapon.h"
#include "math_floor.h"
#include "objective_status.h"
#include "player.h"
#include "spectrum.h"
#include "textrelated.h"
#include "blood_animation.h"
#include "game/othermodemicrocode.h"
#include "game/bondwalk2.h"
#include "game/file2.h"
#include "objecthandler.h"
#include "dyn.h"
#include "assets/obseg/text/LtitleE.h"
#include "romdata.h"
#include "matrixmath.h"
#include "bg.h"
#include "chrai.h"
#include "title.h"
#include <assets/font_dl.h>
#include "image.h"
#include "ob.h"
#include "gbi_extension.h"
#include "model.h"
#include "port_game.h"
#include "port_mpstats.h" /* the Player Options Stats page */
#include "menu_internal.h"

s32 port_mp_lim[PORT_LIM_COUNT] = { 10, 0, 0 };   /* Rare's default, LEN_10MIN */

/* Game Length's preset i into the time and kill limits */
void portMpLimFromLength(s32 i)
{
    port_mp_lim[PORT_LIM_TIME] = multi_game_lengths[i].time / MINS_TO_TIMER60(1);
    port_mp_lim[PORT_LIM_KILLS] = multi_game_lengths[i].points;
}

s32 get_players_team_or_scenario_item_flag(int player);
void set_players_team_or_scenario_item_flag(int player, s32 flag);

s32 portMpTeamScenario(void)
{
    return scenario == SCENARIO_2v2 || scenario == SCENARIO_3v1 || scenario == SCENARIO_2v1;
}

/* TEAMS IN ANY SCENARIO: Game Limits' Teams row puts three or four players on
 * two sides, red (0) and blue (1), whatever the scenario - 2 v 1, 2 v 2 or
 * 3 v 1 as each player's colour falls. Rare's team scenarios are off the
 * Scenario list; they kept the sides in have_token_or_goldengun, which Flag
 * Tag and the Golden Gun overwrite during a match, so these sides have an
 * array of their own. Demos (and GE_MPSCENARIO) still play Rare's team
 * scenarios, with Rare's sides. */
s32 port_mp_teams_on;
s32 port_mp_team[MAX_PLAYER_COUNT] = { 0, 1, 0, 1,
#if MAX_PLAYER_COUNT > 4
                                                0, 1, 0, 1   /* PORT: online seats 4-7 */
#endif
};

/* FOUR TEAMS (Murk 2026-12-08: "Add two more teams and their colours. Green and Gold").
 * port_mp_team[] holds 0 red, 1 blue, 2 green, 3 gold on Game Limits' player rows. Rare's
 * team scenarios (2 v 2, 3 v 1, 2 v 1) keep their two sides. Everything that asked "blue?"
 * now asks portMpTeamOf / compares two seats; every color comes from portMpTeamRGB. */
const char *portMpTeamName(s32 team)
{
    static const char *const name[PORT_MP_TEAMS] = { "Red", "Blue", "Green", "Gold" };

    return name[team & (PORT_MP_TEAMS - 1)];
}

/** a team's color, 0xRRGGBB. kind 0 = light (text: the radar's own marker, kill feed, chat),
 * 1 = strong (the radar's blips, the menu's side names), 2 = pure (body highlight, pad light) */
u32 portMpTeamRGB(s32 team, s32 kind)
{
    static const u32 rgb[PORT_MP_TEAMS][3] = {
        { 0xFF7777, 0xFF0000, 0xFF0000 },
        { 0x8888FF, 0x2828FF, 0x0000FF },
        { 0x77FF77, 0x00D000, 0x00FF00 },
        { 0xFFD860, 0xFFC000, 0xFFC000 },
    };

    return rgb[team & (PORT_MP_TEAMS - 1)][(kind < 0 || kind > 2) ? 0 : kind];
}

/* THE NUMBER OF TEAMS, AND RANDOM (Murk 2026-12-14: "player names are shown for the teams, with
 * Random being an option and the host can set the Teams counter manually. So we can have random
 * teams that shuffle every round"). Game Limits' Teams row is Off or a number of teams, 2 to 4
 * (port_mp_team_count); a player's row is one of those teams or Random (port_mp_team_random[]).
 * The Random players are dealt at every match's start (portMpTeamsRoll): shuffled, each to the
 * smallest team. port_mp_team[] of a Random player is only the last deal. The deal is the
 * host's: the manifest's teams word carries the sides as it always did; a leader's count and
 * Random picks reach a dedicated host in CLC_LAUNCH's tail (protocol 103). */
s32 port_mp_team_count = 2;
s32 port_mp_team_random[MAX_PLAYER_COUNT];

s32 portMpTeamCount(void)
{
    return (port_mp_team_count < 2) ? 2 : (port_mp_team_count > PORT_MP_TEAMS) ? PORT_MP_TEAMS : port_mp_team_count;
}

/* a player dealt at the start: Random picked, or a pick the number of teams no longer has */
static s32 portMpTeamIsRandom(s32 i)
{
    return port_mp_team_random[i] || (port_mp_team[i] & (PORT_MP_TEAMS - 1)) >= portMpTeamCount();
}

/* the picks as a count of teams and a mask of Random players (CLC_LAUNCH, netfront.c) */
void portMpTeamPicksGet(s32 *count, u32 *random)
{
    s32 i;

    *count = portMpTeamCount();
    *random = 0;
    for (i = 0; i < MAX_PLAYER_COUNT && i < 8; i++)
    {
        *random |= portMpTeamIsRandom(i) ? 1u << i : 0u;
    }
}

void portMpTeamPicksSet(s32 count, u32 random)
{
    s32 i;

    port_mp_team_count = (count < 2) ? 2 : (count > PORT_MP_TEAMS) ? PORT_MP_TEAMS : count;
    for (i = 0; i < MAX_PLAYER_COUNT; i++)
    {
        port_mp_team_random[i] = (i < 8) ? (s32) ((random >> i) & 1u) : 0;
    }
}

/* picks from before there was a count (an older settings file, GE_MPTEAMS): nobody Random, as
 * many teams as the highest pick asks for */
void portMpTeamPicksFromSides(void)
{
    s32 i, top = 1;

    for (i = 0; i < MAX_PLAYER_COUNT; i++)
    {
        top = ((port_mp_team[i] & (PORT_MP_TEAMS - 1)) > top) ? (port_mp_team[i] & (PORT_MP_TEAMS - 1)) : top;
    }
    portMpTeamPicksSet(top + 1, 0);
}

/** a match's start: the first `present` players' Random picks dealt - in a shuffled order,
 * each to the team with the fewest players so far (a tie: any of them) */
void portMpTeamsRoll(s32 present)
{
    static u32 seed;
    const s32 count = portMpTeamCount();
    s32 got[PORT_MP_TEAMS] = { 0, 0, 0, 0 };
    s32 order[MAX_PLAYER_COUNT];
    s32 n = 0, i, k;

    if (seed == 0)
    {
        seed = (u32) osGetCount() ^ ((u32) time(NULL) * 2654435761u) ^ 0x9E3779B9u;
        seed = seed ? seed : 1;
    }
#define PORT_TEAM_RAND(m) (seed ^= seed << 13, seed ^= seed >> 17, seed ^= seed << 5, (s32) ((seed >> 8) % (u32) (m)))
    for (i = 0; i < present && i < MAX_PLAYER_COUNT; i++)
    {
        if (portMpTeamIsRandom(i))
        {
            order[n++] = i;
        }
        else
        {
            got[port_mp_team[i] & (PORT_MP_TEAMS - 1)]++;
        }
    }
    if (n == 0)
    {
        return;
    }
    for (i = n - 1; i > 0; i--)
    {
        const s32 j = PORT_TEAM_RAND(i + 1);
        const s32 t = order[i];

        order[i] = order[j];
        order[j] = t;
    }
    for (i = 0; i < n; i++)
    {
        s32 least = got[0], ties = 0, pick;

        for (k = 1; k < count; k++)
        {
            least = (got[k] < least) ? got[k] : least;
        }
        for (k = 0; k < count; k++)
        {
            ties += (got[k] == least);
        }
        pick = PORT_TEAM_RAND(ties);
        for (k = 0; k < count; k++)
        {
            if (got[k] == least && pick-- == 0)
            {
                break;
            }
        }
        port_mp_team[order[i]] = k;
        got[k]++;
    }
#undef PORT_TEAM_RAND
    fprintf(stderr, "ge: teams: %d Random player(s) of %d dealt into %d teams: red %d blue %d green %d gold %d (sides", (int) n, (int) present,
            (int) count, (int) got[0], (int) got[1], (int) got[2], (int) got[3]);
    for (i = 0; i < present && i < MAX_PLAYER_COUNT; i++)
    {
        fprintf(stderr, " %d", (int) port_mp_team[i]);
    }
    fprintf(stderr, ")\n");
}

/* the number of different teams among the first n players (a Random one is dealt to an empty
 * or smallest team: with one of those there are two at least) */
static s32 portMpTeamsUsed(s32 n)
{
    s32 seen = 0, used = 0, random = 0, i;

    for (i = 0; i < n && i < MAX_PLAYER_COUNT; i++)
    {
        if (portMpTeamIsRandom(i))
        {
            random++;
            continue;
        }
        seen |= 1 << (port_mp_team[i] & (PORT_MP_TEAMS - 1));
    }
    for (i = 0; i < PORT_MP_TEAMS; i++)
    {
        used += (seen >> i) & 1;
    }
    return (random > 0 && n >= 2 && used < 2) ? 2 : used;
}

/* a launch's sides: the first `present` players keep the team they picked or were dealt -
 * Murk 2026-12-20: "teams are getting auto balanced, what if I want to do a 2v6". (Before, a
 * pick stood only until its team had its even share, and the rest were moved: 4 v 4, 4 v 3.)
 * Who wants even sides picks Random: the deal fills the smallest teams (portMpTeamsRoll). The
 * seats present..total-1 (spare: late joiners) still go to the smallest team in use, in turn;
 * with every player on one team the spares get red and blue. got[]: each team's seats. */
static void portMpTeamsEven(s32 present, s32 total, s32 got[PORT_MP_TEAMS])
{
    s32 inuse[PORT_MP_TEAMS] = { 0, 0, 0, 0 };
    s32 i, k;

    for (i = 0; i < PORT_MP_TEAMS; i++)
    {
        got[i] = 0;
    }
    for (i = 0; i < present && i < MAX_PLAYER_COUNT; i++)
    {
        inuse[port_mp_team[i] & (PORT_MP_TEAMS - 1)] = 1;
    }
    if (inuse[0] + inuse[1] + inuse[2] + inuse[3] < 2)
    {
        inuse[0] = inuse[1] = 1;
    }
    for (i = 0; i < total && i < MAX_PLAYER_COUNT; i++)
    {
        s32 t = port_mp_team[i] & (PORT_MP_TEAMS - 1);

        if (i >= present)
        {
            s32 best = -1;

            for (k = 0; k < PORT_MP_TEAMS; k++)
            {
                if (inuse[k] && (best < 0 || got[k] < got[best]))
                {
                    best = k;
                }
            }
            t = best;
        }
        port_mp_team[i] = t;
        got[t]++;
    }
}

/* THE PLAYERS THE TEAMS ARE FOR. Offline, and in a running netgame, the
 * setup's own count. In an online LOBBY that count is stale until a match has
 * been launched (netfront.c sets selected_num_players at the launch only): a
 * host with eight in its lobby had the Teams row greyed, or rows for the last
 * match's players, until it had played one and come back (Murk 2026-12-06).
 * There it is the people who will play - the host's count, or the one a leader
 * client has from SVC_LOBBY. */
static s32 portMpTeamPlayers(void)
{
    return get_selected_num_players();
}

/* Murk 2026-12-13: "Force KOTH, Pad and CTF as team games" */
static s32 portMpModeScenario(s32 scen)
{
    return scen == SCENARIO_KOTH || scen == SCENARIO_PADS || scen == SCENARIO_CTF;
}

/* Flag Tag and the Golden Gun keep their holder's colours: no teams there */
static s32 portMpTeamsAllowed(void)
{
    return (portMpTeamPlayers() >= 3 || (portMpModeScenario(scenario) && portMpTeamPlayers() >= 2))   /* the modes are team games, from two */
        && scenario != SCENARIO_TLD && scenario != SCENARIO_MWTGG
        && scenario != SCENARIO_COOP;   /* Co-Op: everyone on Bond's side */
}

/* Teams set on Game Limits, with the players and a scenario for it */
static s32 portMpTeamsPicked(void)
{
    return (port_mp_teams_on || portMpModeScenario(scenario)) && portMpTeamsAllowed();   /* the modes are always teams */
}

s32 portMpTeamsOn(void)
{
    return portMpTeamScenario() || (portMpTeamsPicked() && get_is_ramrom_flag() == 0);
}

s32 portMpTeamOf(s32 player)
{
    if (player < 0 || player >= MAX_PLAYER_COUNT)
    {
        return 0;
    }
    return portMpTeamScenario() ? (get_players_team_or_scenario_item_flag(player) != 0) : (port_mp_team[player] & (PORT_MP_TEAMS - 1));
}

/* the radar's and score screen's colours: red 0 / blue 1 by team, else Flag
 * Tag's or the Golden Gun's holder as Rare's, else -1 for none */
s32 portMpColourSide(s32 player)
{
    if (portMpTeamsOn())
    {
        return portMpTeamOf(player);
    }
    if (scenario == SCENARIO_TLD || scenario == SCENARIO_MWTGG)
    {
        return g_playerPlayerData[player].have_token_or_goldengun != 0;
    }
    return -1;
}

/* A team scenario's teams live in have_token_or_goldengun, which Flag Tag and
 * the Golden Gun also write during a match and nothing resets, and B backs out
 * of Rare's team screen (portTeamsLeave) without committing. So the flags can
 * hold no teams at all (every player 0: one team, the lives check ends the
 * match at once and Friendly Fire off blocks every hit). When they don't make
 * the scenario's sides (2 v 2, or one lone player on team 1 against the rest),
 * use the team screen's own opening picks (init_menu14_mpteamsel's teamsize:
 * 2v2 = players 1 and 4 v 2 and 3; the lone player is 4, or 3 in 2v1). */
void portMpTeamsEnsure(void)
{
    const s32 n = portMpTeamPlayers();
    const s32 lone = (scenario == SCENARIO_2v1) ? 2 : 3;
    s32 count[PORT_MP_TEAMS] = { 0, 0, 0, 0 };
    s32 i;

    if (!portMpTeamScenario())
    {   /* Game Limits' sides: two teams at least need a player, else the first split. (Online
         * the page also evened the picks every tick until 2026-12-20: it put a tapped row
         * straight back - "some players are stuck on colours" - and no 2 v 6 could be set.
         * The picks stand now, here and at the launch: portMpTeamsEven.) */
        if (portMpTeamsPicked() && portMpTeamsUsed(n) < 2)
        {
            for (i = 0; i < MAX_PLAYER_COUNT; i++)
            {
                port_mp_team[i] = i & 1;
            }
        }
        return;
    }
    for (i = 0; i < n; i++)
    {
        const s32 t = get_players_team_or_scenario_item_flag(i);

        if (t != 0 && t != 1)
        {
            count[0] = -1;
            break;
        }
        count[t]++;
    }
    if (count[0] >= 0 && count[1] == ((scenario == SCENARIO_2v2) ? 2 : 1) && count[0] == n - count[1])
    {
        return;   /* already the scenario's sides */
    }
    for (i = 0; i < MAX_PLAYER_COUNT; i++)
    {   /* the team screen's commit rule (interface_menu14_mpteams) */
        set_players_team_or_scenario_item_flag(i, (scenario == SCENARIO_2v2) ? !(i == 0 || i == lone) : (i == lone));
    }
}


s32 portMpLives(void)
{
    if (scenario == SCENARIO_YOLT)
    {
        return 2;
    }
    return (get_is_ramrom_flag() == 0) ? port_mp_lim[PORT_LIM_LIVES] : 0;
}







/* Game Length and Weapons open this screen (Scenario's list, menu 13) in a pick
 * mode, so all three look and behave the same and a pick returns to setup. 0 =
 * Scenario (vanilla, untouched). */
/* (enum + state: declared above interface_menu0E_mpoptions, which opens the lists) */

extern s32 portMpWeaponSetCount(void);          /* mp_weapon.c */
extern u16 portMpWeaponSetTextID(s32 set);

#define PORT_MP_PICK_Y0      0x83   /* Scenario's first row */
#define PORT_MP_PICK_PITCH   0x16   /* ...and its pitch */
#define PORT_MP_PICK_PERCOL  7      /* rows a column holds at that pitch */
#define PORT_MP_PICK_COLW    0xA8   /* the second column, for Weapons' fourteen */

static s32 portMpPickCount(void)
{
    if (port_mp_pick == PORT_MP_PICK_LENGTH)
    {
        return (scenario != SCENARIO_TLD) ? 7 : 4;   /* select_game_length's own wrap */
    }
    return portMpWeaponSetCount();
}

static s32 portMpLengthPreset(void);

static s32 portMpPickCurrent(void)
{
    return (port_mp_pick == PORT_MP_PICK_LENGTH) ? portMpLengthPreset() : getMPWeaponSet();
}

static u8 *portMpPickText(s32 i)
{
    return (u8 *) langGet((port_mp_pick == PORT_MP_PICK_LENGTH) ? multi_game_lengths[i].text_preset
                                                                 : portMpWeaponSetTextID(i));
}

static void portMpPickPos(s32 i, s32 *x, s32 *y)
{
    *x = 0x39 + (i / PORT_MP_PICK_PERCOL) * PORT_MP_PICK_COLW;
    *y = PORT_MP_PICK_Y0 + (i % PORT_MP_PICK_PERCOL) * PORT_MP_PICK_PITCH;
}

/* THE WEAPONS LIST'S OWN LAYOUT:
 *
 *     Custom            (blank)
 *     Slappers only!    Remote Mines
 *     ...  sets 0-6     ...  sets 7-13
 *
 *     Random            Random Set
 *
 * Nine rows a column, so the pitch closes up to fit the paper. A cell is a set
 * index, PORT_MP_PICK_CUSTOM_CELL for Custom, one of the two random cells, or
 * -1 for nothing. */
#define PORT_MP_WPN_PITCH        0x12
#define PORT_MP_WPN_RULE_GAP     5       /* the rule under the two rows of special cells (Murk 2026-12-08) */
#define PORT_MP_WPN_COL1         7       /* sets in the first column, under Custom - Rare's seven */
#define PORT_MP_PICK_CUSTOM_CELL 100
#define PORT_MP_PICK_RANDOM_CELL 101     /* set 15, mp_weapon.c */
#define PORT_MP_PICK_RANDSET_CELL 102    /* set 16 */
#define PORT_MP_WPN_LASTROW      (PORT_MP_WPN_COL1 + 1)

/* The special cells lead - Custom | Random Set, then Random - and Rare's fourteen
 * follow, seven a column. */
static s32 portMpWpnAt(s32 col, s32 row, s32 nsets)
{
    if (row == 0)
    {
        return (col == 0) ? PORT_MP_PICK_CUSTOM_CELL : PORT_MP_PICK_RANDSET_CELL;
    }
    if (row == 1)
    {
        return (col == 0) ? PORT_MP_PICK_RANDOM_CELL : -1;
    }
    if (row > PORT_MP_WPN_LASTROW)
    {
        return -1;
    }
    row -= 2;
    if (col == 0)
    {
        return (row < nsets) ? row : -1;
    }
    return (PORT_MP_WPN_COL1 + row < nsets) ? PORT_MP_WPN_COL1 + row : -1;
}

static void portMpWpnPos(s32 cell, s32 *x, s32 *y)
{
    s32 col, row;

    if (cell >= PORT_MP_PICK_CUSTOM_CELL)
    {
        col = (cell == PORT_MP_PICK_RANDSET_CELL) ? 1 : 0;
        row = (cell == PORT_MP_PICK_CUSTOM_CELL || cell == PORT_MP_PICK_RANDSET_CELL) ? 0 : 1;
    }
    else
    {
        col = (cell >= PORT_MP_WPN_COL1) ? 1 : 0;
        row = 2 + cell - col * PORT_MP_WPN_COL1;
    }
    *x = 0x39 + col * PORT_MP_PICK_COLW;
    *y = PORT_MP_PICK_Y0 + row * PORT_MP_WPN_PITCH + ((row >= 2) ? PORT_MP_WPN_RULE_GAP : 0);
}

/** menu0E: open the list for one of the two rows. */
void portMpPickOpen(s32 kind)
{
    port_mp_pick = kind;
    port_mp_pick_hover = -1;
    frontChangeMenu(MENU_MP_SCENARIO_SELECT, 0);
}

static void portMpPickLeave(void)
{
    frontChangeMenu(MENU_MP_OPTIONS, FALSE); /* port_mp_pick resets in update_menu13_mpscenario */
}

/* CUSTOM WEAPON SETS: the Weapons list's first row, Custom, opens two more
 * pick modes of this same screen:
 *
 *   PORT_MP_PICK_CUSTOM  "Custom Weapons": New Set and Load Set. Load Set lists
 *                        the saved sets (port_wsets.c, WeaponSets/<NAME>.gewset,
 *                        up to 50) in the CRT drop-down and opens the one picked.
 *                        New Set opens an unnamed draft of the set in force:
 *                        build first, name at the end, to avoid piles of
 *                        badly named sets.
 *   PORT_MP_PICK_EDIT    the set's eight slots down the left (1 = weakest), with
 *                        Use This Set, Save As and Delete Set on the right. Save
 *                        As names the set on the sheet's keyboard (portOsk*) and
 *                        writes it. A draft writes nothing until then (leaving
 *                        drops it); a saved set saves every change at once. A
 *                        slot opens its weapon list (portWsetList*); D-pad
 *                        left / right steps it without the list. Delete asks
 *                        for a second press.
 *
 * A slot holds a weapon only; mp_weapon.c fills the rest from Rare's own sets.
 * B and the Previous tab step back one screen at a time. */
extern s32 portMpWeaponCatalogCount(void);           /* mp_weapon.c */
extern s32 portMpWeaponCatalogItem(s32 k);
extern s32 portMpWeaponCatalogIndex(s32 item);
extern void portMpWeaponSetItems(s32 set, s32 items[8]);
extern void portWsetRescan(void);
extern s32 portWsetFull(void);
extern const char *portWsetCurrent(void);
extern s32 portWsetCleanName(const char *in, char *out, s32 n);
extern s32 portWsetSave(const char *name, const s32 items[8]);
extern s32 portWsetDelete(const char *name);

#define PORT_WSET_EDIT_PITCH 0x12   /* eight slots in the height Scenario's seven take */
#define PORT_WSET_COL2_X     (0x39 + PORT_MP_PICK_COLW)

static char port_wset_name[24];     /* the set the editor has open */
static s32 port_wset_items[8];
static s32 port_wset_del_armed;     /* Delete Set was pressed once */
static s32 port_wset_list_slot = -1; /* the slot whose weapon list is up, -1 = none (portWsetList*) */
extern s32 portMpSetCount(void);        /* port_mpsettings.c */
extern const char *portMpSetName(s32 i);
extern s32 portMpSetFull(void);
extern const char *portMpSetCurrent(void);
extern void portMpSetSetCurrent(const char *name);
extern s32 portMpSetRead(const char *name, char *buf, s32 size);
extern s32 portMpSetWrite(const char *name, const char *text);
extern s32 portMpSetDelete(const char *name);
extern s32 portMpSetBuiltIn(const char *name);

static const char *portWsetWeaponName(s32 item)
{
    switch (item)
    {
        case ITEM_UNARMED:       return "Nothing";   /* Murk 2026-12-17: an empty slot plays the slappers anyway */
        case ITEM_TT33:          return "DD44 Dostovei";
        case ITEM_WPPK:          return "PP7";
        case ITEM_WPPKSIL:       return "PP7 Silenced";
        case ITEM_RUGER:         return "Cougar Magnum";
        case ITEM_THROWKNIFE:    return "Throwing Knife";
        case ITEM_SKORPION:      return "Klobb";
        case ITEM_MP5K:          return "D5K Deutsche";
        case ITEM_UZI:           return "ZMG 9mm";
        case ITEM_FNP90:         return "RC-P90";
        case ITEM_AUTOSHOT:      return "Auto Shotgun";
        case ITEM_AK47:          return "KF7 Soviet";
        case ITEM_M16:           return "AR33 Assault";
        case ITEM_SNIPERRIFLE:   return "Sniper Rifle";
        case ITEM_GRENADE:       return "Hand Grenade";
        case ITEM_GRENADELAUNCH: return "Grenade Launcher";
        case ITEM_ROCKETLAUNCH:  return "Rocket Launcher";
        case ITEM_REMOTEMINE:    return "Remote Mine";
        case ITEM_TIMEDMINE:     return "Timed Mine";
        case ITEM_PROXIMITYMINE: return "Proximity Mine";
        case ITEM_LASER:         return "Moonraker Laser";
        case ITEM_GOLDENGUN:     return "Golden Gun";
        case ITEM_KNIFE:         return "Hunting Knife";
        case ITEM_MP5KSIL:       return "D5K Silenced";
        case ITEM_SPECTRE:       return "Phantom";
        case ITEM_SHOTGUN:       return "Shotgun";
        case ITEM_SILVERWPPK:    return "Silver PP7";
        case ITEM_GOLDWPPK:      return "Gold PP7";
        case ITEM_WATCHLASER:    return "Watch Laser";
        case ITEM_TASER:         return "Taser";
        case ITEM_TANKSHELLS:    return "Tank";
        default:                 return "?";
    }
}

/* the Weapons row on the MP setup screen, while a custom set is in force */
u8 *portWsetRowText(void)
{
    static char text[32];

    snprintf(text, sizeof(text), "%s\n", (getMPWeaponSet() == 15) ? "Random" : (getMPWeaponSet() == 16) ? "Random Set"
                                         : (portWsetCurrent()[0] != '\0') ? portWsetCurrent() : "Custom");
    return (u8 *) text;
}

void portWsetListOpen(void)
{
    portWsetRescan();
    port_mp_pick = PORT_MP_PICK_CUSTOM;
    port_mp_pick_hover = -1;
    tab_start_highlight = FALSE;
}

void portWsetEditOpen(const char *name)
{
    snprintf(port_wset_name, sizeof(port_wset_name), "%s", name);
    if (port_wset_name[0] == '\0')
    {   /* New Set: a draft of the set in force, nothing on disk yet */
        portMpWeaponSetItems(getMPWeaponSet(), port_wset_items);
    }
    else
    {
        portWsetLoad(port_wset_name, port_wset_items);
    }
    {   /* a hand-edited file's unknown weapon shows (and saves) as what plays: Slappers */
        s32 k;

        for (k = 0; k < 8; k++)
        {
            if (portMpWeaponCatalogIndex(port_wset_items[k]) < 0)
            {
                port_wset_items[k] = ITEM_UNARMED;
            }
        }
    }
    port_wset_del_armed = FALSE;
    port_wset_list_slot = -1;
    port_mp_pick = PORT_MP_PICK_EDIT;
    port_mp_pick_hover = -1;
}

/* the edit screen's rows: 0-7 the slots (left), 8 Use This Set, 9 Save As, 10 Delete Set (right) */
static void portWsetEditPos(s32 i, s32 *x, s32 *y)
{
    if (i < 8)
    {
        *x = 0x39;
        *y = PORT_MP_PICK_Y0 + i * PORT_WSET_EDIT_PITCH;
    }
    else
    {
        *x = PORT_WSET_COL2_X;
        *y = PORT_MP_PICK_Y0 + (i - 8) * PORT_MP_PICK_PITCH;
    }
}

static void portWsetPut(s32 slot, s32 item)
{
    port_wset_items[slot] = item;
    if (port_wset_name[0] != '\0')
    {   /* a saved set saves every change; a draft waits for Save As */
        portWsetSave(port_wset_name, port_wset_items);
    }
    if (portMpWeaponIsCustom() && strcmp(portWsetCurrent(), port_wset_name) == 0)
    {
        portMpWeaponCustomApply(port_wset_items);   /* the set in force follows its edits */
    }
}

/* D-pad left / right on a slot: the previous / next weapon, no list */
static void portWsetStep(s32 slot, s32 dir)
{
    const s32 n = portMpWeaponCatalogCount();
    s32 k = portMpWeaponCatalogIndex(port_wset_items[slot]);

    if (n <= 0)
    {
        return;
    }
    k = (k < 0) ? 0 : (k + ((dir < 0) ? n - 1 : 1)) % n;
    portWsetPut(slot, portMpWeaponCatalogItem(k));
}

/* Look-stick quick scroll for the CRT pop-up lists: returns this tick's steps
 * from player 1's look stick (+ = down), one step on the first push, then a
 * rate that grows with deflection (squared) up to ~36 entries a second in 60 Hz
 * fields; the C-up/down that stick also makes is ignored while pushed
 * (portMenuLookActive) to avoid double steps. */
#define PORT_LOOK_DEAD 24
s32 portMenuLookActive(void)
{
    const s32 y = portInputPadLookYP1();

    return y > PORT_LOOK_DEAD || y < -PORT_LOOK_DEAD;
}

s32 portMenuLookSteps(void)
{
    static f32 acc;
    static s32 wasdir;
    const s32 y = portInputPadLookYP1();
    const s32 dir = (y > PORT_LOOK_DEAD) ? -1 : (y < -PORT_LOOK_DEAD) ? 1 : 0;   /* stick up = up the list */
    f32 d;
    s32 steps;

    if (dir == 0)
    {
        acc = 0.0f;
        wasdir = 0;
        return 0;
    }
    if (dir != wasdir)
    {
        acc = 1.0f;   /* a flick is one step at once */
        wasdir = dir;
    }
    else
    {
        d = (f32) ((y < 0 ? -y : y) - PORT_LOOK_DEAD) / (f32) (85 - PORT_LOOK_DEAD);
        if (d > 1.0f) d = 1.0f;
        acc += (0.04f + d * d * 0.56f) * portTickDelta;
    }
    steps = (s32) acc;
    acc -= (f32) steps;
    return steps * dir;
}

/* The slot's weapon list: the options sheet's CRT drop-down, drawn and driven
 * the same way (A picks, B closes, wheel scrolls) but with its own state, so
 * the sheet's list code stays untouched; entries are mp_weapon.c's catalog in
 * game order. */
static s32 port_wset_list_idx;
static s32 port_wset_list_scroll;
static s32 port_wset_list_top;
static s32 port_wset_list_vis;
static f32 port_wset_list_anim;
static s32 port_wset_list_closing;

#define PORT_WSET_LIST_X (0x39 + 0x0E)   /* past the slot's number */

/* LOAD SET: the same list, its entries the saved sets, at the
 * Load Set row; picking one opens it in the editor */
/* a limit's values (PORT_LIM_LIST_BASE + field), defined with the Limits screen */
static s32 portLimListCount(s32 field);
static const char *portLimListText(s32 field, s32 idx);
static s32 portLimListLive(s32 field);
static s32 portLimListRowY(s32 field);
static void portLimListPick(s32 field, s32 idx);

static s32 portWsetListCount(void)
{
    if (port_wset_list_slot >= PORT_LIM_LIST_BASE)
    {
        return portLimListCount(port_wset_list_slot - PORT_LIM_LIST_BASE);
    }
    return (port_wset_list_slot == PORT_MPSET_LIST_LOAD) ? portMpSetCount()
         : (port_wset_list_slot == PORT_WSET_LIST_LOAD) ? portWsetCount() : portMpWeaponCatalogCount();
}

static const char *portWsetListText(s32 idx)
{
    if (port_wset_list_slot >= PORT_LIM_LIST_BASE)
    {
        return portLimListText(port_wset_list_slot - PORT_LIM_LIST_BASE, idx);
    }
    return (port_wset_list_slot == PORT_MPSET_LIST_LOAD) ? portMpSetName(idx)
         : (port_wset_list_slot == PORT_WSET_LIST_LOAD) ? portWsetName(idx) : portWsetWeaponName(portMpWeaponCatalogItem(idx));
}

/* the entry banded as the one in use: the slot's weapon, or the custom set in force */
static s32 portWsetListLive(void)
{
    s32 k;

    if (port_wset_list_slot >= PORT_LIM_LIST_BASE)
    {
        return portLimListLive(port_wset_list_slot - PORT_LIM_LIST_BASE);
    }
    if (port_wset_list_slot == PORT_MPSET_LIST_LOAD)
    {
        for (k = 0; k < portMpSetCount(); k++)
        {
            if (strcmp(portMpSetName(k), portMpSetCurrent()) == 0)
            {
                return k;
            }
        }
        return -1;
    }
    if (port_wset_list_slot != PORT_WSET_LIST_LOAD)
    {
        return portMpWeaponCatalogIndex(port_wset_items[port_wset_list_slot]);
    }
    for (k = 0; portMpWeaponIsCustom() && k < portWsetCount(); k++)
    {
        if (strcmp(portWsetName(k), portWsetCurrent()) == 0)
        {
            return k;
        }
    }
    return -1;
}

static s32 portWsetListX(void)
{
    return (port_wset_list_slot >= PORT_LIM_LIST_BASE) ? PORT_LIM_VALUE_X   /* over the value */
         : (port_wset_list_slot == PORT_MPSET_LIST_LOAD) ? PORT_MPSET_VALUE_X   /* in line with Save / Delete's name */
         : (port_wset_list_slot >= PORT_WSET_LIST_LOAD) ? 0x39 : PORT_WSET_LIST_X;
}

static void portWsetListFollow(void)
{
    const s32 count = portWsetListCount();
    const s32 margin = 2;   /* PORT_SHEET_LIST_MARGIN */

    if (port_wset_list_idx - margin < port_wset_list_scroll)
    {
        port_wset_list_scroll = port_wset_list_idx - margin;
    }
    else if (port_wset_list_idx + margin >= port_wset_list_scroll + port_wset_list_vis)
    {
        port_wset_list_scroll = port_wset_list_idx + margin - port_wset_list_vis + 1;
    }
    if (port_wset_list_scroll > count - port_wset_list_vis) port_wset_list_scroll = count - port_wset_list_vis;
    if (port_wset_list_scroll < 0) port_wset_list_scroll = 0;
}

void portWsetListOpenFor(s32 slot)
{
    const s32 rowy = (slot >= PORT_LIM_LIST_BASE) ? portLimListRowY(slot - PORT_LIM_LIST_BASE)
                   : (slot == PORT_MPSET_LIST_LOAD) ? PORT_MP_PICK_Y0                        /* Load Settings, row 0 */
                   : (slot >= PORT_WSET_LIST_LOAD) ? PORT_MP_PICK_Y0 + PORT_MP_PICK_PITCH   /* Load Set, row 1 */
                                                   : PORT_MP_PICK_Y0 + slot * PORT_WSET_EDIT_PITCH;
    const s32 ymax = PORT_SHEET_LAST_Y;
    s32 count, live, top, at;

    port_wset_list_slot = slot;
    count = portWsetListCount();
    live = portWsetListLive();
    if (count <= 0)
    {
        port_wset_list_slot = -1;
        return;
    }
    if (live < 0) live = 0;
    port_wset_list_vis = (count < PORT_SHEET_LIST_LINES) ? count : PORT_SHEET_LIST_LINES;
    port_wset_list_idx = live;
    top = rowy - live * PORT_SHEET_ROW_PITCH;
    if (top > ymax - (port_wset_list_vis - 1) * PORT_SHEET_ROW_PITCH)
    {
        top = ymax - (port_wset_list_vis - 1) * PORT_SHEET_ROW_PITCH;
    }
    if (top < PORT_SHEET_ROW_Y0)
    {
        top = PORT_SHEET_ROW_Y0;
    }
    at = (rowy - top) / PORT_SHEET_ROW_PITCH;
    if (at < 0) at = 0;
    if (at > port_wset_list_vis - 1) at = port_wset_list_vis - 1;
    port_wset_list_scroll = live - at;
    port_wset_list_top = top;
    portWsetListFollow();
    port_wset_list_anim = 0.0f;
    port_wset_list_closing = FALSE;
}

/* the CRT switch-on / off, one step per banked 60 Hz field (portSheetListAnimTick's rule) */
static void portWsetListAnimTick(void)
{
    static f32 field;

    if (port_wset_list_slot < 0)
    {
        return;
    }
    if (portListAnimStep(&field, &port_wset_list_anim, port_wset_list_closing))
    {
        port_wset_list_slot = -1;
        port_wset_list_closing = FALSE;
        port_wset_list_anim = 0.0f;
    }
}

static s32 portWsetListWidth(void)
{
    s32 wid = 0;
    s32 i;

    for (i = 0; i < portWsetListCount(); i++)
    {
        char text[32];
        s32 th = 0, tw = 0;

        snprintf(text, sizeof(text), "%s\n", portWsetListText(i));
        textMeasure(&th, &tw, text, ptrFontZurichBoldChars, ptrFontZurichBold, 0);
        if (tw > wid) wid = tw;
    }
    wid += PORT_SHEET_LIST_PAD * 2;
    if (portWsetListCount() > port_wset_list_vis)
    {
        wid += 8;   /* the more-above / more-below gutter */
    }
    return wid;
}

/* the list owns the tick while it is up: 1 = it took the input */
static s32 portWsetListTick(void)
{
    static f32 listh = -1.0f, listv = -1.0f;
    const s32 count = portWsetListCount();
    const s32 x0 = portWsetListX() - PORT_SHEET_LIST_PAD;
    const s32 w = portWsetListWidth();
    const s32 was = port_wset_list_idx;
    const s32 cursormoved = (cursor_h_pos != listh || cursor_v_pos != listv);
    s32 wheel;
    s32 e;

    if (port_wset_list_slot < 0)
    {
        return FALSE;
    }
    portWsetListAnimTick();
    listh = cursor_h_pos;
    listv = cursor_v_pos;
    if (port_wset_list_slot < 0 || port_wset_list_closing)
    {
        frontUpdateControlStickPosition();
        return TRUE;   /* shutting: takes nothing, lets nothing through */
    }
    if (port_wset_list_anim >= 2.0f && cursormoved)
    {
        for (e = 0; e < port_wset_list_vis; e++)
        {
            const s32 ey = port_wset_list_top + e * PORT_SHEET_ROW_PITCH;

            if (cursor_h_pos >= (f32) x0 && cursor_h_pos <= (f32) (x0 + w)
                && cursor_v_pos >= (f32) (ey - 1) && cursor_v_pos < (f32) (ey - 1 + PORT_SHEET_ROW_PITCH))
            {
                port_wset_list_idx = port_wset_list_scroll + e;
            }
        }
    }
    wheel = portMouseWheelSteps();
    {   /* up / down: a press steps, a hold repeats (0.4 s, then every 0.1 s -
         * portSheetDpadStep's cadence) - the pad's digital Move D-pad and the
         * D-pad / C buttons alike */
        extern s32 portInputPadDigMoveP1(s32 *dx, s32 *dy) __attribute__((weak)); /* input_pc.c */
        static f32 held[2];
        static s32 prev[2];
        s32 dx = 0, dy = 0;
        s32 dir[2];
        s32 step[2];
        s32 a;

        if (portInputPadDigMoveP1 != NULL)
        {
            portInputPadDigMoveP1(&dx, &dy);
        }
        const s32 lookon = portMenuLookActive();   /* the look stick quick-scrolls below; drop its C echo */

        dir[0] = dy > 0 || joyGetButtons(PLAYER_1, U_JPAD | (lookon ? 0 : U_CBUTTONS));
        dir[1] = dy < 0 || joyGetButtons(PLAYER_1, D_JPAD | (lookon ? 0 : D_CBUTTONS));
        for (a = 0; a < 2; a++)
        {
            step[a] = dir[a] && !prev[a];
            if (dir[a] && prev[a])
            {
                if (portHoldRepeatStep(&held[a], portTickDelta))
                {
                    step[a] = TRUE;
                }
            }
            else
            {
                held[a] = 0.0f;
            }
            prev[a] = dir[a];
        }
        {
            const s32 look = portMenuLookSteps();

            if (look != 0)
            {
                port_wset_list_idx += look;
                if (port_wset_list_idx < 0) port_wset_list_idx = 0;
                if (port_wset_list_idx > count - 1) port_wset_list_idx = count - 1;
                portWsetListFollow();
                wheel = 0;
            }
        }
        if (step[0] && port_wset_list_idx > 0)
        {
            port_wset_list_idx--;
            portWsetListFollow();
            wheel = 0;
        }
        else if (step[1] && port_wset_list_idx < count - 1)
        {
            port_wset_list_idx++;
            portWsetListFollow();
            wheel = 0;
        }
    }
    if (wheel != 0 && count > port_wset_list_vis)
    {   /* the wheel scrolls the window, not the highlight */
        port_wset_list_scroll -= wheel;
        if (port_wset_list_scroll > count - port_wset_list_vis) port_wset_list_scroll = count - port_wset_list_vis;
        if (port_wset_list_scroll < 0) port_wset_list_scroll = 0;
    }
    if (port_wset_list_idx != was)
    {
        sndPlaySfx((struct ALBankAlt_s *) g_musicSfxBufferPtr, OPTION_CLICK2_SFX, NULL);
    }
    if (joyGetButtonsPressedThisFrame(PLAYER_1, START_BUTTON|Z_TRIG|A_BUTTON))
    {   /* A picks the highlight wherever the cursor is */
        sndPlaySfx((struct ALBankAlt_s *) g_musicSfxBufferPtr, DOOR_METAL_CLOSE2_SFX, NULL);
        if (port_wset_list_slot >= PORT_LIM_LIST_BASE)
        {   /* a limit: the value, then the list shuts */
            portLimListPick(port_wset_list_slot - PORT_LIM_LIST_BASE, port_wset_list_idx);
            port_wset_list_closing = TRUE;
            frontUpdateControlStickPosition();
            return TRUE;
        }
        if (port_wset_list_slot == PORT_MPSET_LIST_LOAD)
        {   /* Load Settings: in force, back to the setup to see them */
            const s32 ok = portMpSetApply(portMpSetName(port_wset_list_idx));

            port_wset_list_slot = -1;
            if (ok)
            {
                portMpPickLeave();
            }
            frontUpdateControlStickPosition();
            return TRUE;
        }
        if (port_wset_list_slot == PORT_WSET_LIST_LOAD)
        {   /* Load Set: straight into the set's editor (which drops the list) */
            portWsetEditOpen(portWsetName(port_wset_list_idx));
            frontUpdateControlStickPosition();
            return TRUE;
        }
        portWsetPut(port_wset_list_slot, portMpWeaponCatalogItem(port_wset_list_idx));
        port_wset_list_closing = TRUE;
    }
    else if (joyGetButtonsPressedThisFrame(PLAYER_1, B_BUTTON))
    {
        port_wset_list_closing = TRUE;
        sndPlaySfx((struct ALBankAlt_s *) g_musicSfxBufferPtr, GUN_M60AMMGUN_3_SFX, NULL);
    }
    frontUpdateControlStickPosition();
    return TRUE;
}

static Gfx *portWsetListDraw(Gfx *DL)
{
    const s32 count = portWsetListCount();
    const s32 live = portWsetListLive();
    const s32 x0 = portWsetListX() - PORT_SHEET_LIST_PAD;
    const s32 y0 = port_wset_list_top;
    const s32 w = portWsetListWidth();
    const s32 n = port_wset_list_vis;
    s32 bx0, by0, bx1, by1, cx, cy, e;
    f32 aw, ah;

    /* the sheet list's CRT switch-on: a line out of the centre, then open */
    aw = (port_wset_list_anim < 1.0f) ? port_wset_list_anim : 1.0f;
    ah = (port_wset_list_anim > 1.0f) ? port_wset_list_anim - 1.0f : 0.0f;
    bx0 = x0 - 1;
    bx1 = x0 + w + 1;
    by0 = y0 - 3;
    by1 = y0 + (n - 1) * PORT_SHEET_ROW_PITCH + 16;
    cx = (bx0 + bx1) / 2;
    cy = (by0 + by1) / 2;
    {
        const s32 curw = (s32) ((f32) (bx1 - bx0) * aw);
        s32 curh = (s32) ((f32) (by1 - by0) * ah);

        if (curh < 2) curh = 2;
        bx0 = cx - (bx1 - bx0) / 2 + ((bx1 - bx0) - curw) / 2;
        bx1 = bx0 + curw;
        by0 = cy - (by1 - by0) / 2 + ((by1 - by0) - curh) / 2;
        by1 = by0 + curh;
    }
    if (bx1 - bx0 < 2)
    {
        return DL;
    }
    DL = microcode_constructor_related_to_menus(DL, bx0, by0, bx1, by1, PORT_SHEET_COL_LIST_EDGE);
    if (bx1 - bx0 > 4 && by1 - by0 > 4)
    {
        DL = microcode_constructor_related_to_menus(DL, bx0 + 1, by0 + 1, bx1 - 1, by1 - 1, PORT_SHEET_COL_LIST_BG);
    }
    DL = microcode_constructor(DL);
    if (port_wset_list_anim < 2.0f)
    {
        return DL;
    }
    if (live >= port_wset_list_scroll && live < port_wset_list_scroll + n)
    {
        const s32 ly = y0 + (live - port_wset_list_scroll) * PORT_SHEET_ROW_PITCH;

        DL = microcode_constructor_related_to_menus(DL, x0 + 1, ly - 1, x0 + w - 1, ly + 0xE, PORT_SHEET_COL_LIST_LIVE);
    }
    for (e = 0; e < n; e++)
    {
        const s32 idx = port_wset_list_scroll + e;
        const s32 ey = y0 + e * PORT_SHEET_ROW_PITCH;
        char text[32];
        s32 x = x0 + PORT_SHEET_LIST_PAD;
        s32 y = ey;

        snprintf(text, sizeof(text), "%s\n", portWsetListText(idx));
        if (idx == port_wset_list_idx)
        {
            DL = microcode_constructor_related_to_menus(DL, x0 + 1, ey - 1, x0 + w - 1, ey + 0xE, PORT_SHEET_COL_LIST_HOT);
            DL = frontPrintText(DL, &x, &y, text, ptrFontZurichBoldChars, ptrFontZurichBold, -1, viGetX(), viGetY(), 0, 0);
        }
        else
        {
            DL = frontPrintText(DL, &x, &y, text, ptrFontZurichBoldChars, ptrFontZurichBold, 0xFF, viGetX(), viGetY(), 0, 0);
        }
    }
    {   /* more above / more below */
        const s32 ax = x0 + w - 7;
        s32 k;

        if (port_wset_list_scroll > 0)
        {
            for (k = 0; k < 3; k++)
            {
                DL = microcode_constructor_related_to_menus(DL, ax + k, y0 + k, ax + 6 - k, y0 + k + 1, 0x000000FF);
            }
        }
        if (port_wset_list_scroll + n < count)
        {
            const s32 ay = y0 + (n - 1) * PORT_SHEET_ROW_PITCH + 10;

            for (k = 0; k < 3; k++)
            {
                DL = microcode_constructor_related_to_menus(DL, ax + k, ay + 2 - k, ax + 6 - k, ay + 3 - k, 0x000000FF);
            }
        }
    }
    DL = microcode_constructor(DL);
    return DL;
}


static void portWsetInterface(void)
{
    const s32 press = joyGetButtonsPressedThisFrame(PLAYER_1, START_BUTTON|Z_TRIG|A_BUTTON);
    const s32 back = joyGetButtonsPressedThisFrame(PLAYER_1, B_BUTTON);

    viSetFovY(FOV_Y_F);
    viSetAspect(ASPECT_RATIO_SD);
    viSetZRange(100.0f, 10000.0f);
    viSetUseZBuf(FALSE);
    disable_all_switches(walletinst[0]);
    set_item_visibility_in_objinstance(walletinst[0], SW_TABS, 1);
    set_item_visibility_in_objinstance(walletinst[0], SW_PAPER, 1);
    set_item_visibility_in_objinstance(walletinst[0], SW_OHMSS, 1);
    set_item_visibility_in_objinstance(walletinst[0], SW_CLASSIFIED, 1);

    if (port_osk_open)
    {   /* Save As: the keyboard owns the input, as on the sheet */
        if (portOskTick() && port_osk_done > 0)
        {
            char clean[24];
            const s32 usable = portWsetCleanName(port_osk_text, clean, sizeof(clean));
            s32 exists = FALSE;
            s32 k;

            for (k = 0; usable && k < portWsetCount(); k++)
            {
                exists |= (strcmp(portWsetName(k), clean) == 0);
            }
            if (!usable || (exists && strcmp(clean, port_wset_name) != 0) || (!exists && portWsetFull()))
            {   /* say why in the title and stay up with the name (the layout keyboard's rule):
                 * another set's name, a full list, or nothing usable typed */
                portOskOpen(!usable ? "NAME THIS SET" : exists ? "NAME IN USE" : "LIST FULL", port_osk_text);
            }
            else if (portWsetSave(clean, port_wset_items))
            {   /* the editor carries on, on the saved set */
                portWsetEditOpen(clean);
            }
        }
        frontUpdateControlStickPosition();
        portOskCursorFollow();
        return;
    }

    if (portWsetListTick())
    {
        return;
    }

    if (joyGetButtons(PLAYER_1, Z_TRIG|A_BUTTON) == 0)
    {   /* the highlight follows the cursor while nothing is held */
        const s32 n = (port_mp_pick == PORT_MP_PICK_EDIT) ? 11 : 2;   /* New Set, Load Set */
        s32 i;

        tab_prev_highlight = frontCheckCursorOnPreviousTab();
        port_mp_pick_hover = -1;
        for (i = 0; !tab_prev_highlight && i < n; i++)
        {
            s32 x, y;
            const s32 pitch = (port_mp_pick == PORT_MP_PICK_EDIT && i < 8) ? PORT_WSET_EDIT_PITCH : PORT_MP_PICK_PITCH;

            if (port_mp_pick == PORT_MP_PICK_EDIT)
            {
                portWsetEditPos(i, &x, &y);
            }
            else
            {
                portMpPickPos(i, &x, &y);
            }
            if ((s32) cursor_v_pos >= y - 1 && (s32) cursor_v_pos < y - 1 + pitch
                && (s32) cursor_h_pos >= x - 4 && (s32) cursor_h_pos < x - 4 + PORT_MP_PICK_COLW)
            {
                port_mp_pick_hover = i;
            }
        }
        if (port_mp_pick_hover != 10)
        {
            port_wset_del_armed = FALSE;   /* Delete's second press must be the next thing done */
        }
    }

    if (port_mp_pick == PORT_MP_PICK_EDIT && port_mp_pick_hover >= 0 && port_mp_pick_hover < 8)
    {   /* D-pad left / right on a slot, for a pad */
        if (joyGetButtonsPressedThisFrame(PLAYER_1, L_JPAD))
        {
            portWsetStep(port_mp_pick_hover, -1);
        }
        else if (joyGetButtonsPressedThisFrame(PLAYER_1, R_JPAD))
        {
            portWsetStep(port_mp_pick_hover, 1);
        }
    }

    if (back || (press && tab_prev_highlight))
    {   /* one screen back: the editor to the sets, the sets to the Weapons list */
        sndPlaySfx(g_musicSfxBufferPtr, DOOR_METAL_CLOSE2_SFX, NULL);
        if (port_mp_pick == PORT_MP_PICK_EDIT)
        {
            portWsetListOpen();
        }
        else
        {
            port_mp_pick = PORT_MP_PICK_WEAPONS;
            port_mp_pick_hover = -1;
        }
        return;
    }
    if (!press || port_mp_pick_hover < 0)
    {
        frontUpdateControlStickPosition();
        return;
    }
    sndPlaySfx(g_musicSfxBufferPtr, DOOR_METAL_CLOSE2_SFX, NULL);
    if (port_mp_pick == PORT_MP_PICK_CUSTOM)
    {
        if (port_mp_pick_hover == 0)
        {
            portWsetEditOpen("");   /* a draft: build first, name it with Save As */
        }
        else
        {
            portWsetListOpenFor(PORT_WSET_LIST_LOAD);   /* the saved sets' drop-down (none saved: nothing) */
        }
    }
    else if (port_mp_pick_hover < 8)
    {   /* the slot's weapon list (the sheet's drop-down) */
        portWsetListOpenFor(port_mp_pick_hover);
    }
    else if (port_mp_pick_hover == 8)
    {   /* Use This Set: in force, named on the setup screen ("Custom" for an
         * unsaved draft), back there */
        portMpWeaponCustomApply(port_wset_items);
        portWsetSetCurrent(port_wset_name);
        portMpPickLeave();
        return;
    }
    else if (port_mp_pick_hover == 9)
    {   /* Save As: a draft's name, or a copy of a saved set under a new one */
        portOskOpen("SAVE SET AS", (port_wset_name[0] != '\0') ? port_wset_name : NULL);
    }
    else if (port_wset_name[0] == '\0')
    {
        /* Delete on a draft: nothing on disk to delete (greyed) */
    }
    else if (!port_wset_del_armed)
    {
        port_wset_del_armed = TRUE;
    }
    else
    {
        portWsetDelete(port_wset_name);
        portWsetListOpen();
    }
    frontUpdateControlStickPosition();
}

static Gfx *portWsetConstruct(Gfx *DL)
{
    char line[48];
    s32 x, y, h, w, i;
    const s32 edit = (port_mp_pick == PORT_MP_PICK_EDIT);
    const s32 n = edit ? 11 : 2;

    DL = viSetFillColor(DL, 0, 0, 0);
    DL = viFillScreen(DL);
    DL = frontSetupMenuBackground(DL);
    DL = microcode_constructor(DL);

    snprintf(line, sizeof(line), "%s\n", !edit ? "Custom Weapons" : (port_wset_name[0] != '\0') ? port_wset_name : "New Set");
    x = 0x37;
    y = 0x66;
    DL = frontPrintText(DL, &x, &y, (u8 *) line, ptrFontZurichBoldChars, ptrFontZurichBold, 0xFF, viGetX(), viGetY(), 0, 0);

    for (i = 0; i < n; i++)
    {
        s32 alpha = 0xFF;
        s32 lit = (i == port_mp_pick_hover);

        if (edit && i < 8)
        {
            snprintf(line, sizeof(line), "%d  %s\n", (int) i + 1, portWsetWeaponName(port_wset_items[i]));
        }
        else if (edit)
        {
            snprintf(line, sizeof(line), "%s\n", (i == 8) ? "Use This Set" : (i == 9) ? "Save As"
                                                 : port_wset_del_armed ? "Confirm Delete" : "Delete Set");
            alpha = (i == 10 && port_wset_name[0] == '\0') ? 0x70 : 0xFF;   /* a draft has nothing to delete */
        }
        else
        {
            snprintf(line, sizeof(line), "%s\n", (i == 0) ? "New Set" : "Load Set");
            alpha = (i == 1 && portWsetCount() == 0) ? 0x70 : 0xFF;   /* nothing saved yet */
        }
        textMeasure(&h, &w, (u8 *) line, ptrFontZurichBoldChars, ptrFontZurichBold, 0);
        if (edit)
        {
            portWsetEditPos(i, &x, &y);
        }
        else
        {
            portMpPickPos(i, &x, &y);
        }
        if (lit)
        {
            DL = microcode_constructor_related_to_menus(DL, x - 2, y - 1, x + w + 3, y + 0xE, 0x32);
        }
        DL = frontPrintText(DL, &x, &y, (u8 *) line, ptrFontZurichBoldChars, ptrFontZurichBold, alpha, viGetX(), viGetY(), 0, 0);
    }

    DL = frontAddPreviousTabText(DL);
    if (port_wset_list_slot >= 0)
    {
        DL = portWsetListDraw(DL);
    }
    if (port_osk_open)
    {
        DL = portOskDraw(DL);
    }
    DL = frontDrawCursor(DL);
    return DL;
}

/* GAME LIMITS AND MATCH SETTINGS. Game Limits (the MP setup row that was Game
 * Length) is this screen's PORT_MP_PICK_LIMITS: Time Limit, Point Limit, Lives
 * and Teams, one per row. A on a limit opens its values in the CRT drop-down;
 * D-pad left / right steps it. Teams (three or four players, any scenario)
 * turns sides on, and then each player has a row of their own whose A or
 * D-pad swaps them between red and blue: 2 v 1, 2 v 2 or 3 v 1 as the colours
 * fall. A swap that would empty a side is refused.
 *
 * Load / Save Settings (the setup's bottom row) is PORT_MP_PICK_SETTINGS:
 *
 *   Load Settings    the saved settings (port_mpsettings.c,
 *                    Data/MatchSettings/<NAME>.gemp, up to 50) in the drop-down;
 *                    the one picked is put in force and the setup returns.
 *   Save Settings    names them on the keyboard, offering the last name loaded
 *                    or saved (the only existing name it will overwrite).
 *   Delete Settings  deletes that name, asking twice.
 *
 * A file holds Scenario, Level, the three limits, Teams and the sides, the
 * weapon set (a custom set's eight weapons and name), each player's Health and
 * every Gameplay Options switch (portMpSetSave / portMpSetApply).
 *
 * A limit's values are v[] = { scenario, time, kills, lives }. */
s32 get_players_team_or_scenario_item_flag(int player);

#define PORT_LIM_TEAMS_ROW 3   /* Time, Kills, Lives, Teams, then a row per player */
#define PORT_MPSET_ROWS    3   /* Load, Save, Delete */

static const s32 port_lim_time[] = { 0, 1, 2, 3, 5, 10, 15, 20, 30, 45, 60 };
static const s32 port_lim_kills[] = { 0, 1, 3, 5, 10, 15, 20, 25, 30, 50, 100 };
static const s32 port_lim_lives[] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 15, 20, 25, 30, 35, 40, 45, 50 };

static s32 port_mpset_del_armed;      /* Delete Settings was pressed once */

static s32 portScenValid(s32 base)
{
    if (base < 0 || base == SCENARIO_YOLT   /* off the list: Load Settings' built-in You Only Live Twice (port_mpsettings.c) */
        || !(base < PORT_SCEN_LISTED || base == SCENARIO_COOP || base == SCENARIO_SWOPNPOP || base == SCENARIO_KOTH || base == SCENARIO_PADS
             || base == SCENARIO_CTF))
    {
        return FALSE;
    }
    return mp_player_counts[base].min <= get_selected_num_players()
        && get_selected_num_players() <= mp_player_counts[base].max;
}

/* a field Rare's scenario rules leave fixed: YOLT has two lives and no
 * limits, flag tag has no kill limit. Co-Op has neither a time nor a kill
 * limit (Murk: "grey out the limits menu and allow the player to set a number
 * of lives per player"): only Lives is left to set (lv.c CO-OP LIVES). */
static s32 portLimFixed(s32 base, s32 field)
{
    return (base == SCENARIO_YOLT && field != PORT_SCEN_BASE)
        || (base == SCENARIO_TLD && field == PORT_SCEN_KILLS)
        || (base == SCENARIO_COOP && (field == PORT_SCEN_TIME || field == PORT_SCEN_KILLS));
}

/* step a field to the next / previous value in its list, wrapping */
static void portLimStep(s32 v[PORT_SCEN_FIELDS], s32 field, s32 dir)
{
    const s32 *list;
    s32 n, k, at = 0;

    if (field == PORT_SCEN_BASE || portLimFixed(v[PORT_SCEN_BASE], field))
    {
        return;
    }
    list = (field == PORT_SCEN_TIME) ? port_lim_time : (field == PORT_SCEN_KILLS) ? port_lim_kills : port_lim_lives;
    n = (field == PORT_SCEN_TIME) ? ARRAYCOUNT(port_lim_time) : (field == PORT_SCEN_KILLS) ? ARRAYCOUNT(port_lim_kills)
                                                               : ARRAYCOUNT(port_lim_lives);
    for (k = 0; k < n; k++)
    {
        if (list[k] <= v[field])
        {
            at = k;   /* a hand-edited value steps from the nearest one below */
        }
    }
    v[field] = list[(at + ((dir < 0) ? n - 1 : 1)) % n];
}

static const char *portLimValue(const s32 v[PORT_SCEN_FIELDS], s32 field)
{
    static char text[40];
    const s32 x = v[field];

    if (v[PORT_SCEN_BASE] == SCENARIO_YOLT)
    {
        snprintf(text, sizeof(text), "%s\n", (field == PORT_SCEN_LIVES) ? "2" : "None");
        return text;
    }
    if (portLimFixed(v[PORT_SCEN_BASE], field) || x <= 0)
    {
        snprintf(text, sizeof(text), "%s\n", (field == PORT_SCEN_LIVES) ? "Unlimited" : "None");
    }
    else if (field == PORT_SCEN_TIME)
    {
        snprintf(text, sizeof(text), "%d Min\n", (int) x);
    }
    else
    {
        snprintf(text, sizeof(text), "%d\n", (int) x);
    }
    return text;
}

/* the live settings as a v[] */
static void portLimLive(s32 v[PORT_SCEN_FIELDS])
{
    v[PORT_SCEN_BASE] = scenario;
    v[PORT_SCEN_TIME] = port_mp_lim[PORT_LIM_TIME];
    v[PORT_SCEN_KILLS] = port_mp_lim[PORT_LIM_KILLS];
    v[PORT_SCEN_LIVES] = port_mp_lim[PORT_LIM_LIVES];
}

/* the Game Length preset the limits match, else -1 */
static s32 portMpLengthPreset(void)
{
    s32 i;

    if (scenario == SCENARIO_YOLT)
    {
        return game_length;
    }
    for (i = 0; i < 7; i++)
    {
        if (multi_game_lengths[i].time == MINS_TO_TIMER60(port_mp_lim[PORT_LIM_TIME])
            && multi_game_lengths[i].points == ((scenario == SCENARIO_TLD) ? 0 : port_mp_lim[PORT_LIM_KILLS]))
        {
            return i;
        }
    }
    return -1;
}

/* the Game Limits row: a preset's own name, else the limits spelled out;
 * then the lives, if any (YOLT's two are its own) */
u8 *portMpLengthText(void)
{
    static char text[48];
    const s32 i = portMpLengthPreset();
    const s32 t = port_mp_lim[PORT_LIM_TIME];
    const s32 k = (scenario == SCENARIO_TLD) ? 0 : port_mp_lim[PORT_LIM_KILLS];
    const s32 lives = (scenario == SCENARIO_YOLT) ? 0 : port_mp_lim[PORT_LIM_LIVES];

    if (scenario == SCENARIO_COOP)
    {   /* Co-Op: lives are its only limit */
        if (lives > 0)
        {
            snprintf(text, sizeof(text), "%d %s\n", (int) lives, (lives == 1) ? "Life" : "Lives");
        }
        else
        {
            snprintf(text, sizeof(text), "Unlimited Lives\n");
        }
        return (u8 *) text;
    }
    if (lives > 0)
    {
        char limits[40];
        const char *base = limits;

        if (i >= 0 && (t > 0 || k > 0))
        {
            base = (const char *) langGet(multi_game_lengths[i].text_preset);
        }
        else if (t > 0 && k > 0)
        {
            snprintf(limits, sizeof(limits), "%d Min, %d Pts", (int) t, (int) k);
        }
        else if (t > 0)
        {
            snprintf(limits, sizeof(limits), "%d Min", (int) t);
        }
        else if (k > 0)
        {
            snprintf(limits, sizeof(limits), "%d Points", (int) k);
        }
        else
        {
            limits[0] = '\0';
        }
        snprintf(text, sizeof(text), "%.*s%s%d %s\n", (int) strcspn(base, "\n"), base, (base[0] != '\0' && base[0] != '\n') ? ", " : "",
                 (int) lives, (lives == 1) ? "Life" : "Lives");
        return (u8 *) text;
    }
    if (i >= 0)
    {
        return langGet(multi_game_lengths[i].text_preset);
    }
    if (t > 0 && k > 0)
    {
        snprintf(text, sizeof(text), "%d Min, %d Pts\n", (int) t, (int) k);
    }
    else if (t > 0)
    {
        snprintf(text, sizeof(text), "%d Min\n", (int) t);
    }
    else
    {
        snprintf(text, sizeof(text), "%d Points\n", (int) k);
    }
    return (u8 *) text;
}

/* the Teams row: Off, else the sides, red v blue */
static const char *portLimTeamsText(void)
{
    static char text[32];
    s32 count[PORT_MP_TEAMS] = { 0, 0, 0, 0 };
    s32 i, len = 0;

    if (!portMpTeamsPicked())
    {
        return "Off\n";
    }
    for (i = 0; i < portMpTeamPlayers() && i < MAX_PLAYER_COUNT; i++)
    {
        if (!portMpTeamIsRandom(i))
        {
            count[port_mp_team[i] & (PORT_MP_TEAMS - 1)]++;
        }
    }
    for (i = 0; i < portMpTeamPlayers() && i < MAX_PLAYER_COUNT; i++)
    {   /* Murk 2026-12-14: "2 teams, 3 teams or 4 teams and we divide the best we can. But only do
         * that when on Random" - with a Random player the row is the number of teams (the deal
         * shares them out: portMpTeamsRoll); with every side picked it is the sizes, as it was */
        if (portMpTeamIsRandom(i))
        {
            snprintf(text, sizeof(text), "%d Teams\n", (int) portMpTeamCount());
            return text;
        }
    }
    text[0] = '\0';
    for (i = 0; i < portMpTeamCount(); i++)
    {   /* the number of teams the row is set to, in color order: "4 v 4", "2 v 2 v 2 v 2" */
        len += snprintf(text + len, sizeof(text) - (size_t) len, len ? " v %d" : "%d", (int) count[i]);
    }
    snprintf(text + len, sizeof(text) - (size_t) len, "\n");
    return text;
}

/* the Teams row: Off, 2, 3, 4 teams (no more than there are players), round; the modes are
 * always teams, so no Off there. A pick the new number has no team for becomes Random. */
static void portLimTeamsStep(s32 dir)
{
    const s32 top = (portMpTeamPlayers() < PORT_MP_TEAMS) ? ((portMpTeamPlayers() < 2) ? 2 : portMpTeamPlayers()) : PORT_MP_TEAMS;
    const s32 off = !portMpModeScenario(scenario);
    s32 at = port_mp_teams_on || !off ? portMpTeamCount() : 1;   /* 1 = Off */
    s32 i;

    at = (at > top) ? top : at;
    at += (dir < 0) ? -1 : 1;
    at = (at > top) ? (off ? 1 : 2) : (at < (off ? 1 : 2)) ? top : at;
    port_mp_teams_on = (at >= 2);
    if (at >= 2)
    {
        port_mp_team_count = at;
        for (i = 0; i < MAX_PLAYER_COUNT; i++)
        {
            port_mp_team_random[i] = portMpTeamIsRandom(i);
        }
    }
    portMpTeamsEnsure();
}

/* a player's row: the next of the Teams row's teams (2 = red, blue; 3 = + green; 4 = + gold),
 * then Random, passing over a pick that would leave every player on one team. Murk 2026-12-20:
 * "the Teams Number is independent of the colours. So I can set teams to three, and we cycle Red
 * Blue Green, set it to two and we cycle Red Blue. Instead of the player colours changing the #
 * of teams." (It replaces 2026-12-18's rule, where a tap past the last team grew the number.)
 * Only the Teams row changes the number (portLimTeamsStep); with a team nobody picked the row
 * reads its 0 ("2 v 1 v 0"), and the match plays the teams that have players. */
static void portLimTeamSwap(s32 player)
{
    const s32 most = (portMpTeamPlayers() < PORT_MP_TEAMS) ? ((portMpTeamPlayers() < 2) ? 2 : portMpTeamPlayers()) : PORT_MP_TEAMS;
    const s32 top = (portMpTeamCount() < most) ? portMpTeamCount() : most;
    const s32 wasteam = port_mp_team[player];
    const s32 wasrandom = port_mp_team_random[player];
    const s32 was = portMpTeamIsRandom(player) ? top : (port_mp_team[player] & (PORT_MP_TEAMS - 1));
    s32 k;

    for (k = 1; k <= top; k++)
    {
        const s32 t = (((was > top) ? top : was) + k) % (top + 1);

        port_mp_team_random[player] = (t == top);
        port_mp_team[player] = (t == top) ? (wasteam & (PORT_MP_TEAMS - 1)) : t;
        if (portMpTeamsUsed(portMpTeamPlayers()) >= 2)
        {
            return;
        }
    }
    port_mp_team[player] = wasteam;
    port_mp_team_random[player] = wasrandom;
}

/* a player's row is headed by the player's name (Murk 2026-12-14): in an online lobby the
 * row's seat is the p-th person who plays, in id order (as the launch seats them: netfront.c);
 * else the profile's name, else PN. Cut to the name column's width. */
#define PORT_LIM_GRID_NAMEW  0x34
static void portLimPlayerName(s32 p, char *out, s32 size)
{
    const char *name = NULL;
    s32 h, w, k, len;

    {
        name = portProfilePlayerLabel(p);
    }
    if (name == NULL || name[0] == '\0')
    {
        snprintf(out, (size_t) size, "P%d\n", (int) p + 1);
        return;
    }
    for (len = 0; name[len] != '\0' && name[len] != '\n' && len < size - 2; len++)
    {
        out[len] = ((u8) name[len] >= 0x80 || (u8) name[len] < 0x20) ? '?' : name[len];   /* textMeasure reads a high byte as half a glyph */
    }
    for (;;)
    {
        out[len] = '\n';
        out[len + 1] = '\0';
        textMeasure(&h, &w, (u8 *) out, ptrFontZurichBoldChars, ptrFontZurichBold, 0);
        if (w <= PORT_LIM_GRID_NAMEW || len <= 1)
        {
            return;
        }
        len--;
    }
}

/* Hotseat (online): its Players In Game is a row here, between Lives and Teams
 * (Murk 2026-12-06: "move it to limits") - [net] hotseat_players, netfront.c */
/* ...and King of the Hill's / Pad Intentions' Capture Time (Murk 2026-12-14: "add the Capture
 * length to the Limits menu"): seconds alone in the hill, or a pad kept, for a point. 0 =
 * Standard (15 / 25, game_modes.c). On the wire: CLC_LAUNCH's and the manifest's tails (protocol 103). */
s32 port_mp_capture;
void portMpCaptureSet(s32 v);
static const s32 port_lim_capture[] = { 0, 5, 10, 15, 20, 25, 30, 45, 60, 90, 120 };

s32 portMpCaptureGet(void)
{
    static s32 read;

    if (!read)
    {   /* GE_MPCAPTURE=n (harness): the Capture Time a run starts with */
        const char *e = getenv("GE_MPCAPTURE");

        read = 1;
        if (e != NULL)
        {
            portMpCaptureSet(atoi(e));
        }
    }
    return port_mp_capture;
}

void portMpCaptureSet(s32 v)
{
    port_mp_capture = (v < 0) ? 0 : (v > 255) ? 255 : v;
}

static s32 portLimCapture(void)
{
    return scenario == SCENARIO_KOTH || scenario == SCENARIO_PADS;
}


/* ...and Allow Weapons (Murk 2026-12-15: "a Weapon with Flag option for those game types with
 * flags ... Off by default"): Capture the Flag's and Flag Tag's row, after Random Flag where the
 * cart has that. [session] mpcheat_flag_weapon, on the wire with the Cheats page (protocol 106). */
static s32 portLimFlagWeapon(void)
{
    return scenario == SCENARIO_CTF || scenario == SCENARIO_TLD;
}

/* ...and Flag Drop (Murk 2026-12-17): Capture the Flag's, after Weapon Use. On = a dead carrier's flag
 * lies where it fell; Off = straight home. [session] mpcheat_flag_home, the other way round (so the
 * default, off, is the drop), protocol 108. */
static s32 portLimFlagDrop(void)
{
    return scenario == SCENARIO_CTF;
}

/* the rows between Lives and Teams: how many */
static s32 portLimHot(void)
{
    return portLimCapture() + portLimFlagWeapon() + portLimFlagDrop();
}

/* is row k of them (0-based) Weapon Use? ...Flag Drop? */
static s32 portLimHotIsWeapon(s32 k)
{
    return portLimFlagWeapon() && k == portLimHot() - 1 - portLimFlagDrop();
}

static s32 portLimHotIsDrop(s32 k)
{
    return portLimFlagDrop() && k == portLimHot() - 1;
}

static void portLimHotStep(s32 k, s32 dir)
{
    if (portLimHotIsDrop(k))
    {
        extern s32 portMpCheatOptionGet(const char *key, s32 *out);
        extern s32 portMpCheatOptionSet(const char *key, s32 v);
        s32 on = 0;

        portMpCheatOptionGet("mpcheat_flag_home", &on);
        portMpCheatOptionSet("mpcheat_flag_home", !on);
        return;
    }
    if (portLimHotIsWeapon(k))
    {
        extern s32 portMpCheatOptionGet(const char *key, s32 *out);
        extern s32 portMpCheatOptionSet(const char *key, s32 v);
        s32 on = 0;

        portMpCheatOptionGet("mpcheat_flag_weapon", &on);
        portMpCheatOptionSet("mpcheat_flag_weapon", !on);
        return;
    }
    if (portLimCapture())
    {   /* through the list, wrapping; a value from a file that is not on it goes to the list's start */
        const s32 n = (s32) (sizeof(port_lim_capture) / sizeof(port_lim_capture[0]));
        s32 k, at = 0;

        for (k = 0; k < n; k++)
        {
            at = (port_lim_capture[k] == port_mp_capture) ? k : at;
        }
        port_mp_capture = port_lim_capture[(at + ((dir < 0) ? n - 1 : 1)) % n];
        return;
    }
    (void) dir;
}

static const char *portLimHotText(s32 k)
{
    static char text[12];

    text[0] = '\0';
    if (portLimHotIsDrop(k))
    {
        extern s32 portMpCheatOptionGet(const char *key, s32 *out);
        s32 home = 0;

        portMpCheatOptionGet("mpcheat_flag_home", &home);
        return home ? "Off\n" : "On\n";
    }
    if (portLimHotIsWeapon(k))
    {
        extern s32 portMpCheatOptionGet(const char *key, s32 *out);
        s32 on = 0;

        portMpCheatOptionGet("mpcheat_flag_weapon", &on);
        return on ? "On\n" : "Off\n";
    }
    if (portLimCapture())
    {
        if (port_mp_capture <= 0)
        {
            return "Standard\n";
        }
        snprintf(text, sizeof(text), "%d sec\n", (int) port_mp_capture);
        return text;
    }
    return text;
}

/* the Teams row: after the three limits and Hotseat's row */
static s32 portLimTeamsRow(void)
{
    return PORT_LIM_TEAMS_ROW + portLimHot();
}

/* THE SIDES AS A GRID (Murk 2026-12-06: "2 column and 4 rows, it clips off the
 * bottom"): the players' rows are four to a column at a tighter pitch, P1-P4
 * then P5-P8, the second column over the value column. With Hotseat's row above
 * them as well the rows over the grid close up, so the last one ends where a
 * seven-row list does. */
#define PORT_LIM_GRID_ROWS   4
#define PORT_LIM_GRID_PITCH  0x10
#define PORT_LIM_GRID_COLW   0x70   /* a name, its side ("Random" the widest) and a gap */
#define PORT_LIM_GRID_VALUE  (PORT_LIM_GRID_NAMEW + 4)   /* a side's name, from its column's left */

static s32 portLimTopPitch(void)
{
    return (portMpTeamsPicked() && portLimHot()) ? 0x12 : PORT_MP_PICK_PITCH;
}

/* a row's height: the hover test's */
static s32 portLimRowPitch(s32 i)
{
    return (port_mp_pick == PORT_MP_PICK_LIMITS && i > portLimTeamsRow()) ? PORT_LIM_GRID_PITCH
         : (port_mp_pick == PORT_MP_PICK_LIMITS) ? portLimTopPitch() : PORT_MP_PICK_PITCH;
}

static void portLimRowPos(s32 i, s32 *x, s32 *y)
{
    if (port_mp_pick == PORT_MP_PICK_LIMITS && i > portLimTeamsRow())
    {   /* a player's side: the grid */
        const s32 p = i - portLimTeamsRow() - 1;

        *x = 0x39 + (p / PORT_LIM_GRID_ROWS) * PORT_LIM_GRID_COLW;
        *y = PORT_MP_PICK_Y0 + (portLimTeamsRow() + 1) * portLimTopPitch() + (p % PORT_LIM_GRID_ROWS) * PORT_LIM_GRID_PITCH;
        return;
    }
    *x = 0x39;
    *y = PORT_MP_PICK_Y0 + i * portLimRowPitch(i);
}

/* where a row's value starts */
static s32 portLimValueX(s32 i)
{
    s32 x, y;

    if (port_mp_pick != PORT_MP_PICK_LIMITS)
    {
        return PORT_MPSET_VALUE_X;
    }
    if (i > portLimTeamsRow())
    {
        portLimRowPos(i, &x, &y);
        return x + PORT_LIM_GRID_VALUE;
    }
    if (portLimFlagWeapon())
    {   /* a label wider than the column (Allow Weapons, Weapons use in CTF) ran into its value - the column (every row's,
         * so they stay in line) starts past it */
        s32 h, w, lx, ly;

        portLimRowPos(PORT_LIM_TEAMS_ROW, &lx, &ly);
        textMeasure(&h, &w, (u8 *) "Weapon Use\n", ptrFontZurichBoldChars, ptrFontZurichBold, 0);
        if (lx + w + 8 > PORT_LIM_VALUE_X)
        {
            return lx + w + 8;
        }
    }
    return PORT_LIM_VALUE_X;
}

/* Game Limits: step one of the live settings */
static void portLimLiveStep(s32 row, s32 dir)
{
    s32 v[PORT_SCEN_FIELDS];

    portLimLive(v);
    portLimStep(v, row + 1, dir);   /* rows 0-2 are fields 1-3 */
    port_mp_lim[PORT_LIM_TIME] = v[PORT_SCEN_TIME];
    port_mp_lim[PORT_LIM_KILLS] = v[PORT_SCEN_KILLS];
    port_mp_lim[PORT_LIM_LIVES] = v[PORT_SCEN_LIVES];
}

/* THE LIMITS DROP-DOWN: A on a Time Limit / Point Limit / Lives value opens the
 * options sheet's CRT list of that field's values (portWsetList*, slot
 * PORT_LIM_LIST_BASE + field); D-pad left / right still step. */
static const s32 *portLimListOf(s32 field, s32 *n)
{
    *n = (field == PORT_SCEN_TIME) ? ARRAYCOUNT(port_lim_time) : (field == PORT_SCEN_KILLS) ? ARRAYCOUNT(port_lim_kills)
                                                               : ARRAYCOUNT(port_lim_lives);
    return (field == PORT_SCEN_TIME) ? port_lim_time : (field == PORT_SCEN_KILLS) ? port_lim_kills : port_lim_lives;
}

static s32 portLimListCount(s32 field)
{
    s32 n;

    portLimListOf(field, &n);
    return n;
}

static const char *portLimListText(s32 field, s32 idx)
{
    static char text[24];
    s32 n;
    const s32 x = portLimListOf(field, &n)[idx];

    if (x <= 0)
    {
        return (field == PORT_SCEN_LIVES) ? "Unlimited" : "None";
    }
    snprintf(text, sizeof(text), (field == PORT_SCEN_TIME) ? "%d Min" : "%d", (int) x);
    return text;
}

/* the entry for the value in force: the nearest one below, as portLimStep reads it */
static s32 portLimListLive(s32 field)
{
    s32 v[PORT_SCEN_FIELDS];
    s32 n, k, at = 0;
    const s32 *list = portLimListOf(field, &n);

    portLimLive(v);
    for (k = 0; k < n; k++)
    {
        if (list[k] <= v[field])
        {
            at = k;
        }
    }
    return at;
}

/* the field's row: Time is the first */
static s32 portLimListRowY(s32 field)
{
    return PORT_MP_PICK_Y0 + (field - 1) * portLimTopPitch();
}

static void portLimListPick(s32 field, s32 idx)
{
    s32 n;
    const s32 x = portLimListOf(field, &n)[idx];

    port_mp_lim[field - PORT_SCEN_TIME] = x;   /* fields 1-3 are PORT_LIM_TIME..LIVES */
}

/* parse a whole number, sign allowed (the settings file) */
static s32 portMpSetInt(const char *s)
{
    s32 neg = (*s == '-');
    s32 v = 0;

    s += neg;
    while (*s >= '0' && *s <= '9')
    {
        v = v * 10 + (*s++ - '0');
    }
    return neg ? -v : v;
}

/* the settings in force as a settings file's text (*out: a static buffer) */
static s32 portMpSetBuild(const char *name, const char **out)
{
    static char text[4096];
    s32 len = 0;
    s32 i;

#define PORT_MPSET_PUT(...) \
    len += snprintf(text + len, (len < (s32) sizeof(text)) ? sizeof(text) - len : 0, __VA_ARGS__)
    PORT_MPSET_PUT("[mpsettings]\nname=%s\nversion=1\n", name);
    PORT_MPSET_PUT("scenario=%d\n", (int) ((scenario < PORT_SCEN_LISTED || scenario == SCENARIO_CTF || scenario == SCENARIO_COOP || scenario == SCENARIO_SWOPNPOP || scenario == SCENARIO_KOTH || scenario == SCENARIO_PADS) ? scenario : SCENARIO_NORMAL));
    PORT_MPSET_PUT("level=%d\n", (int) MP_stage_selected);
    PORT_MPSET_PUT("time=%d\nkills=%d\nlives=%d\n", (int) port_mp_lim[PORT_LIM_TIME],
                   (int) port_mp_lim[PORT_LIM_KILLS], (int) port_mp_lim[PORT_LIM_LIVES]);
    PORT_MPSET_PUT("capture=%d\n", (int) port_mp_capture);
    PORT_MPSET_PUT("teams=%d\n", (int) port_mp_teams_on);
    for (i = 0; i < MAX_LOCAL_PLAYERS; i++)
    {
        PORT_MPSET_PUT("team%d=%d\n", (int) i + 1, (int) port_mp_team[i]);
    }
    {   /* the number of teams and the Random players (a mask); a file without them: the sides as picked */
        s32 count;
        u32 random;

        portMpTeamPicksGet(&count, &random);
        PORT_MPSET_PUT("teamcount=%d\nteamrandom=%d\n", (int) count, (int) random);
    }
    PORT_MPSET_PUT("weapons=%d\n", (int) getMPWeaponSet());
    if (portMpWeaponIsCustom())
    {   /* the eight weapons themselves, so a renamed or deleted set still loads */
        s32 items[8];

        portMpWeaponSetItems(getMPWeaponSet(), items);
        PORT_MPSET_PUT("weapons_name=%s\n", portWsetCurrent());
        for (i = 0; i < 8; i++)
        {
            PORT_MPSET_PUT("weapon%d=%d\n", (int) i + 1, (int) items[i]);
        }
    }
    for (i = 0; i < MAX_LOCAL_PLAYERS; i++)
    {
        PORT_MPSET_PUT("health%d=%d\n", (int) i + 1, (int) player_handicap[i]);
    }
    PORT_MPSET_PUT("[gameplay]\n");
    for (i = 0; i < port_sheet_rows_mpopts_count; i++)
    {   /* every Gameplay Options switch, as midas.ini spells it */
        const struct PortSheetRow *r = &port_sheet_rows_mpopts[i];
        const s32 o = (r->kind == SHROW_OPT && r->key != NULL) ? portOptFind(r->key) : -1;
        char val[32];

        if (r->key != NULL && strcmp(r->key, "mp_player_windows") == 0)
        {
            continue;   /* a display choice of this machine, not a match rule */
        }
        if (o >= 0 && portOptValueIni(o, val, sizeof(val)))
        {
            PORT_MPSET_PUT("%s=%s\n", r->key, val);
        }
    }
#undef PORT_MPSET_PUT
    if (len < (s32) sizeof(text))
    {   /* the arena's version and Random's pool (front.c) */
        extern s32 portMpSetExtraWrite(char *out, s32 size);

        len += portMpSetExtraWrite(text + len, (s32) sizeof(text) - len);
    }
    if (len >= (s32) sizeof(text))
    {
        return FALSE;
    }
    *out = text;
    return TRUE;
}

/* Save Settings: the settings in force to Data/MatchSettings/<name>.gemp */
static s32 portMpSetSave(const char *name)
{
    const char *text;

    return portMpSetBuild(name, &text) && portMpSetWrite(name, text);
}

static s32 portMpSetApplyText(const char *name, char *text);


/* Load Settings: put a saved file in force; a key missing or out of range
 * keeps what is in force */
extern void portMpSetExtraBegin(void);   /* front.c: the arena's version and Random's pool in a settings file */
extern s32 portMpSetExtraKey(const char *key, const char *val);
extern void portMpSetExtraEnd(s32 levelset);

s32 portMpSetApply(const char *name)
{
    static char text[4096];

    if (!portMpSetRead(name, text, sizeof(text)))
    {
        return FALSE;
    }
    return portMpSetApplyText(name, text);
}

/* `name` NULL: not a file's (portMpSetCarryIn) - the Load / Save row's name stays */
static s32 portMpSetApplyText(const char *name, char *text)
{
    char wname[24] = "";
    s32 scen = -1, level = -1, teams = -1, wset = -1, wgot = 0, teamcount = -1, teamrandom = 0;
    s32 lim[PORT_LIM_COUNT] = { -1, -1, -1 };
    s32 team[MAX_LOCAL_PLAYERS] = { -1, -1, -1, -1 };
    s32 health[MAX_LOCAL_PLAYERS] = { -1, -1, -1, -1 };
    s32 witems[8];
    char *line, *next;
    s32 i;

    portOptSaveHold(TRUE);   /* one ini write for all the Gameplay Options */
    portMpSetExtraBegin();
    for (line = text; line != NULL && *line != '\0'; line = next)
    {
        char *eq, *val;
        s32 len, v;

        next = strchr(line, '\n');
        if (next != NULL)
        {
            *next++ = '\0';
        }
        len = (s32) strlen(line);
        while (len > 0 && (line[len - 1] == '\r' || line[len - 1] == ' '))
        {
            line[--len] = '\0';
        }
        eq = strchr(line, '=');
        if (eq == NULL || line[0] == '[' || line[0] == ';')
        {
            continue;
        }
        *eq = '\0';
        val = eq + 1;
        v = portMpSetInt(val);
        if (portMpSetExtraKey(line, val))           { }   /* the arena's version, Random's pool (front.c) */
        else if (strcmp(line, "scenario") == 0)     scen = v;
        else if (strcmp(line, "level") == 0)        level = v;
        else if (strcmp(line, "time") == 0)         lim[PORT_LIM_TIME] = v;
        else if (strcmp(line, "kills") == 0)        lim[PORT_LIM_KILLS] = v;
        else if (strcmp(line, "lives") == 0)        lim[PORT_LIM_LIVES] = v;
        else if (strcmp(line, "capture") == 0)      portMpCaptureSet(v);
        else if (strcmp(line, "teams") == 0)        teams = v;
        else if (strcmp(line, "teamcount") == 0)    teamcount = v;
        else if (strcmp(line, "teamrandom") == 0)   teamrandom = v;
        else if (strcmp(line, "weapons") == 0)      wset = v;
        else if (strcmp(line, "weapons_name") == 0) snprintf(wname, sizeof(wname), "%s", val);
        else if (strncmp(line, "team", 4) == 0 && line[4] >= '1' && line[4] <= '4' && line[5] == '\0')
        {
            team[line[4] - '1'] = v;
        }
        else if (strncmp(line, "health", 6) == 0 && line[6] >= '1' && line[6] <= '4' && line[7] == '\0')
        {
            health[line[6] - '1'] = v;
        }
        else if (strncmp(line, "weapon", 6) == 0 && line[6] >= '1' && line[6] <= '8' && line[7] == '\0')
        {
            witems[line[6] - '1'] = v;
            wgot |= 1 << (line[6] - '1');
        }
        else if (strncmp(line, "mp_", 3) == 0 && portOptFind(line) >= 0
                 && strcmp(line, "mp_player_windows") != 0)   /* this machine's windows, not the file's */
        {
            portOptSetIni(portOptFind(line), val);
        }
    }
    portOptSaveHold(FALSE);

    if (scen == SCENARIO_YOLT)
    {   /* a file saved while You Only Live Twice was a scenario: what it was - Normal, two lives, no limits */
        scen = SCENARIO_NORMAL;
        lim[PORT_LIM_TIME] = 0;
        lim[PORT_LIM_KILLS] = 0;
        lim[PORT_LIM_LIVES] = 2;
    }
    if (portScenValid(scen))
    {   /* first: Rare's reset also resets the length and may change the set */
        reset_mp_options_for_scenario(scen);
    }
    if (level >= 0 && level < MP_STAGE_SELECTED_MAX && check_if_mp_stage_unlocked(level))
    {
        MP_stage_selected = level;
    }
    portMpSetExtraEnd(level >= 0);
    for (i = 0; i < PORT_LIM_COUNT; i++)
    {
        if (lim[i] >= 0)
        {
            port_mp_lim[i] = (lim[i] > 999) ? 999 : lim[i];   /* as port_scens.c: minutes * 3600 stays inside an s32 */
        }
    }
    if (teams >= 0)
    {
        port_mp_teams_on = (teams != 0);
    }
    for (i = 0; i < MAX_LOCAL_PLAYERS; i++)
    {
        if (team[i] >= 0)
        {
            port_mp_team[i] = team[i] & (PORT_MP_TEAMS - 1);
        }
        if (i == MAX_LOCAL_PLAYERS - 1)
        {   /* the sides are in: the file's number of teams and Random players, or the sides' own */
            portMpTeamPicksFromSides();
            if (teamcount >= 2)
            {
                portMpTeamPicksSet(teamcount, (u32) teamrandom);
            }
        }
        if (health[i] >= 0 && health[i] <= 10)
        {
            player_handicap[i] = health[i];
        }
    }
    portMpTeamsEnsure();
    if (wset == PORT_MP_WEAPONSET_CUSTOM_IDX && wgot == 0xFF)
    {
        portMpWeaponCustomApply(witems);
        portWsetSetCurrent(wname);
    }
    else if (wset >= 0 && ((wset < PORT_MP_WEAPONSET_CUSTOM_IDX && wset < portMpWeaponSetCount()) || wset == 15 || wset == 16))
    {
        setMPWeaponSet(wset);
        portWsetSetCurrent("");
    }
    if (name != NULL)
    {
        portMpSetSetCurrent(name);
    }
    return TRUE;
}

/* GE_MPSETSAVE=<name> / GE_MPSETLOAD=<name> (harness_launch.c, never midas.ini):
 * the two actions with no clicks, and what a load left in force */
void portMpSetHarness(void)
{
    extern const char *portMpVerSuffix(void);
    extern void portConLogf(const char *fmt, ...);
    const char *s = getenv("GE_MPSETSAVE");
    const char *l = getenv("GE_MPSETLOAD");

    if (s != NULL)
    {
        portConLogf("ge: mp settings: harness save '%s' -> %d\n", s, (int) portMpSetSave(s));
    }
    if (l != NULL)
    {
        const s32 ok = portMpSetApply(l);

        portConLogf("ge: mp settings: harness load '%s' -> %d: level row %d%s\n", l, (int) ok, (int) MP_stage_selected, portMpVerSuffix());
    }
}

static s32 portLimRowGrey(s32 i)
{
    if (port_mp_pick == PORT_MP_PICK_LIMITS)
    {
        return (i < PORT_LIM_TEAMS_ROW) ? portLimFixed(scenario, i + 1)
             : (i == portLimTeamsRow()) ? !portMpTeamsAllowed() : FALSE;   /* Hotseat's row and the sides: never */
    }
    return (i == 0) ? (portMpSetCount() == 0)                  /* Load with nothing saved */
         : (i == 2) ? (portMpSetCurrent()[0] == '\0' || portMpSetBuiltIn(portMpSetCurrent())) : FALSE; /* Delete with no name, or the built-in one */
}

static s32 portLimRowCount(void)
{
    if (port_mp_pick == PORT_MP_PICK_LIMITS)
    {
        return portLimTeamsRow() + 1 + (portMpTeamsPicked() ? portMpTeamPlayers() : 0);
    }
    return PORT_MPSET_ROWS;
}

/* Load / Save Settings: opened from the setup's bottom row */
void portMpSetOpen(void)
{
    portMpSetRescan();
    port_mpset_del_armed = FALSE;
    portMpPickOpen(PORT_MP_PICK_SETTINGS);
}

/* Game Limits and Load / Save Settings: the input */
static void portLimInterface(void)
{
    const s32 press = joyGetButtonsPressedThisFrame(PLAYER_1, START_BUTTON|Z_TRIG|A_BUTTON);
    const s32 back = joyGetButtonsPressedThisFrame(PLAYER_1, B_BUTTON);
    const s32 n = portLimRowCount();
    const s32 hov = port_mp_pick_hover;
    const s32 limits = (port_mp_pick == PORT_MP_PICK_LIMITS);

    portMpTeamsEnsure();   /* a side emptied by fewer players gets the first split */
    viSetFovY(FOV_Y_F);
    viSetAspect(ASPECT_RATIO_SD);
    viSetZRange(100.0f, 10000.0f);
    viSetUseZBuf(FALSE);
    disable_all_switches(walletinst[0]);
    set_item_visibility_in_objinstance(walletinst[0], SW_TABS, 1);
    set_item_visibility_in_objinstance(walletinst[0], SW_PAPER, 1);
    set_item_visibility_in_objinstance(walletinst[0], SW_OHMSS, 1);
    set_item_visibility_in_objinstance(walletinst[0], SW_CLASSIFIED, 1);

    if (port_osk_open)
    {   /* Save Settings: the keyboard owns the input */
        if (portOskTick() && port_osk_done > 0)
        {
            char clean[24];
            const s32 usable = portWsetCleanName(port_osk_text, clean, sizeof(clean));
            s32 exists = FALSE;
            s32 k;

            for (k = 0; usable && k < portMpSetCount(); k++)
            {
                exists |= (strcmp(portMpSetName(k), clean) == 0);
            }
            if (!usable || (exists && (strcmp(clean, portMpSetCurrent()) != 0 || portMpSetBuiltIn(clean))) || (!exists && portMpSetFull()))
            {
                portOskOpen(!usable ? "NAME THESE SETTINGS" : exists ? "NAME IN USE" : "LIST FULL", port_osk_text);
            }
            else if (portMpSetSave(clean))
            {
                portMpSetSetCurrent(clean);
                portMpSetRescan();
            }
        }
        frontUpdateControlStickPosition();
        portOskCursorFollow();
        return;
    }

    if (portWsetListTick())
    {   /* a limit's or Load Settings' drop-down */
        return;
    }

    if (joyGetButtons(PLAYER_1, Z_TRIG|A_BUTTON) == 0)
    {   /* the highlight follows the cursor while nothing is held */
        s32 i;

        tab_prev_highlight = frontCheckCursorOnPreviousTab();
        port_mp_pick_hover = -1;
        for (i = 0; !tab_prev_highlight && i < n; i++)
        {
            s32 x, y;

            portLimRowPos(i, &x, &y);
            if ((s32) cursor_v_pos >= y - 1 && (s32) cursor_v_pos < y - 1 + portLimRowPitch(i)
                && (s32) cursor_h_pos >= x - 4
                && (s32) cursor_h_pos < x + ((limits && i > portLimTeamsRow()) ? PORT_LIM_GRID_COLW - 4 : 0xF0))
            {
                port_mp_pick_hover = i;
            }
        }
        if (limits || port_mp_pick_hover != 2)
        {
            port_mpset_del_armed = FALSE;
        }
    }

    if (limits && hov >= 0)
    {   /* D-pad left / right on a value row */
        const s32 dir = joyGetButtonsPressedThisFrame(PLAYER_1, L_JPAD) ? -1
                      : joyGetButtonsPressedThisFrame(PLAYER_1, R_JPAD) ? 1 : 0;

        if (dir != 0 && !portLimRowGrey(hov))
        {
            if (hov < PORT_LIM_TEAMS_ROW)
            {
                portLimLiveStep(hov, dir);
            }
            else if (hov < portLimTeamsRow())
            {
                portLimHotStep(hov - PORT_LIM_TEAMS_ROW, dir);
            }
            else if (hov == portLimTeamsRow())
            {
                portLimTeamsStep(dir);
            }
            else
            {
                portLimTeamSwap(hov - portLimTeamsRow() - 1);
            }
        }
    }

    if (back || (press && tab_prev_highlight))
    {   /* back to the setup */
        sndPlaySfx(g_musicSfxBufferPtr, DOOR_METAL_CLOSE2_SFX, NULL);
        portMpPickLeave();
        return;
    }
    if (!press || hov < 0)
    {
        frontUpdateControlStickPosition();
        return;
    }
    sndPlaySfx(g_musicSfxBufferPtr, DOOR_METAL_CLOSE2_SFX, NULL);
    if (portLimRowGrey(hov))
    {
        /* nothing to do there */
    }
    else if (limits)
    {
        if (hov < PORT_LIM_TEAMS_ROW)
        {
            portWsetListOpenFor(PORT_LIM_LIST_BASE + hov + 1);   /* rows 0-2 are fields 1-3 */
        }
        else if (hov < portLimTeamsRow())
        {
            portLimHotStep(hov - PORT_LIM_TEAMS_ROW, 1);   /* 2 -> 3 -> 4 -> 2 */
        }
        else if (hov == portLimTeamsRow())
        {
            portLimTeamsStep(1);   /* Off -> 2 -> 3 -> 4 -> Off */
        }
        else
        {
            portLimTeamSwap(hov - portLimTeamsRow() - 1);
        }
    }
    else if (hov == 0)
    {
        portWsetListOpenFor(PORT_MPSET_LIST_LOAD);
    }
    else if (hov == 1)
    {
        portOskOpen("SAVE SETTINGS AS", (portMpSetCurrent()[0] != '\0') ? portMpSetCurrent() : NULL);
    }
    else if (!port_mpset_del_armed)
    {
        port_mpset_del_armed = TRUE;
    }
    else
    {
        portMpSetDelete(portMpSetCurrent());
        port_mpset_del_armed = FALSE;
    }
    frontUpdateControlStickPosition();
}

static Gfx *portLimConstruct(Gfx *DL)
{
    char line[48];
    s32 v[PORT_SCEN_FIELDS];
    s32 x, y, h, w, i;
    const s32 n = portLimRowCount();
    const s32 limits = (port_mp_pick == PORT_MP_PICK_LIMITS);

    DL = viSetFillColor(DL, 0, 0, 0);
    DL = viFillScreen(DL);
    DL = frontSetupMenuBackground(DL);
    DL = microcode_constructor(DL);

    snprintf(line, sizeof(line), "%s\n", limits ? "Game Limits" : "Load / Save Settings");
    x = 0x37;
    y = 0x66;
    DL = frontPrintText(DL, &x, &y, (u8 *) line, ptrFontZurichBoldChars, ptrFontZurichBold, 0xFF, viGetX(), viGetY(), 0, 0);

    portLimLive(v);
    for (i = 0; i < n; i++)
    {
        static const char *const limlabel[PORT_LIM_TEAMS_ROW + 1] = { "Time Limit", "Point Limit", "Lives", "Teams" };
        static const char *const setlabel[PORT_MPSET_ROWS] = { "Load Settings", "Save Settings", "Delete Settings" };
        const s32 alpha = portLimRowGrey(i) ? 0x70 : 0xFF;
        const char *value = NULL;
        u32 valcolour = 0;   /* RGB over alpha: a side's name in its own colour */

        if (limits && i > portLimTeamsRow())
        {   /* a player's side */
            const s32 p = i - portLimTeamsRow() - 1;

            portLimPlayerName(p, line, (s32) sizeof(line));
            {
                static char side[12];

                snprintf(side, sizeof(side), "%s\n", portMpTeamIsRandom(p) ? "Random" : portMpTeamName(port_mp_team[p]));
                value = side;
            }
            valcolour = portMpTeamIsRandom(p) ? 0 : (port_mp_team[p] == 0) ? 0xD0000000 : (portMpTeamRGB(port_mp_team[p], 1) << 8);   /* the radar's colors; Random: the page's ink */
        }
        else if (limits && i >= PORT_LIM_TEAMS_ROW && i < portLimTeamsRow())
        {   /* Hotseat's row */
            snprintf(line, sizeof(line), portLimHotIsDrop(i - PORT_LIM_TEAMS_ROW) ? "Flag Drop\n" : portLimHotIsWeapon(i - PORT_LIM_TEAMS_ROW) ? "Weapon Use\n" : portLimCapture() ? "Capture Time\n" : "Players\n");
            value = portLimHotText(i - PORT_LIM_TEAMS_ROW);
        }
        else if (limits)
        {
            snprintf(line, sizeof(line), "%s\n", limlabel[(i < PORT_LIM_TEAMS_ROW) ? i : PORT_LIM_TEAMS_ROW]);
            value = (i == portLimTeamsRow()) ? portLimTeamsText() : portLimValue(v, i + 1);
        }
        else
        {
            static char named[32];

            snprintf(line, sizeof(line), "%s\n", (i == 2 && port_mpset_del_armed) ? "Confirm Delete" : setlabel[i]);
            if (i > 0 && portMpSetCurrent()[0] != '\0')
            {
                snprintf(named, sizeof(named), "%s\n", portMpSetCurrent());
                value = named;
            }
        }
        textMeasure(&h, &w, (u8 *) line, ptrFontZurichBoldChars, ptrFontZurichBold, 0);
        portLimRowPos(i, &x, &y);
        if (i == port_mp_pick_hover)
        {
            s32 vw = 0;

            if (value != NULL)
            {
                textMeasure(&h, &vw, (u8 *) value, ptrFontZurichBoldChars, ptrFontZurichBold, 0);
                w = portLimValueX(i) - x + vw;
            }
            DL = microcode_constructor_related_to_menus(DL, x - 2, y - 1, x + w + 3, y + 0xE, 0x32);
        }
        DL = frontPrintText(DL, &x, &y, (u8 *) line, ptrFontZurichBoldChars, ptrFontZurichBold, alpha, viGetX(), viGetY(), 0, 0);
        if (value != NULL)
        {
            portLimRowPos(i, &x, &y);
            x = portLimValueX(i);
            DL = frontPrintText(DL, &x, &y, (u8 *) value, ptrFontZurichBoldChars, ptrFontZurichBold, valcolour | alpha, viGetX(), viGetY(), 0, 0);
        }
    }

    DL = frontAddPreviousTabText(DL);
    if (port_wset_list_slot >= 0)
    {
        DL = portWsetListDraw(DL);
    }
    if (port_osk_open)
    {
        DL = portOskDraw(DL);
    }
    DL = frontDrawCursor(DL);
    return DL;
}

/* Rare's team screen leaves to the setup (only demos' and GE_MPSCENARIO's
 * team scenarios reach it now: teams are set on Game Limits) */
void portTeamsLeave(void)
{
    frontChangeMenu(MENU_MP_OPTIONS, FALSE);
}

void portMpPickInterface(void)
{
    const s32 n = portMpPickCount();

    if (port_mp_pick == PORT_MP_PICK_CUSTOM || port_mp_pick == PORT_MP_PICK_EDIT)
    {
        portWsetInterface();
        return;
    }
    if (port_mp_pick >= PORT_MP_PICK_LIMITS)
    {
        portLimInterface();
        return;
    }

    viSetFovY(FOV_Y_F);
    viSetAspect(ASPECT_RATIO_SD);
    viSetZRange(100.0f, 10000.0f);
    viSetUseZBuf(FALSE);

    if (joyGetButtons(PLAYER_1, Z_TRIG|A_BUTTON) == 0)
    {   /* the highlight follows the cursor while nothing is held, as Scenario's does */
        tab_prev_highlight = frontCheckCursorOnPreviousTab();
        port_mp_pick_hover = -1;
        if (!tab_prev_highlight && port_mp_pick == PORT_MP_PICK_WEAPONS && (s32) cursor_v_pos >= PORT_MP_PICK_Y0 - 1)
        {
            s32 v = (s32) cursor_v_pos - (PORT_MP_PICK_Y0 - 1);
            const s32 onrule = (v >= 2 * PORT_MP_WPN_PITCH && v < 2 * PORT_MP_WPN_PITCH + PORT_MP_WPN_RULE_GAP);
            const s32 row = onrule ? 99 : ((v >= 2 * PORT_MP_WPN_PITCH) ? v - PORT_MP_WPN_RULE_GAP : v) / PORT_MP_WPN_PITCH;
            const s32 col = ((s32) cursor_h_pos >= 0x39 + PORT_MP_PICK_COLW - 4) ? 1 : 0;

            port_mp_pick_hover = portMpWpnAt(col, row, n);
        }
        else if (!tab_prev_highlight && (s32) cursor_v_pos >= PORT_MP_PICK_Y0 - 1)
        {
            const s32 row = ((s32) cursor_v_pos - (PORT_MP_PICK_Y0 - 1)) / PORT_MP_PICK_PITCH;
            const s32 col = (n > PORT_MP_PICK_PERCOL && (s32) cursor_h_pos >= 0x39 + PORT_MP_PICK_COLW - 4) ? 1 : 0;
            const s32 i = col * PORT_MP_PICK_PERCOL + row;

            if (row < PORT_MP_PICK_PERCOL && i < n)
            {
                port_mp_pick_hover = i;
            }
        }
    }

    if (joyGetButtonsPressedThisFrame(PLAYER_1, START_BUTTON|Z_TRIG|A_BUTTON))
    {
        sndPlaySfx(g_musicSfxBufferPtr, DOOR_METAL_CLOSE2_SFX, NULL);
        if (tab_prev_highlight)
        {
            portMpPickLeave();
            return;
        }
        if (port_mp_pick_hover == PORT_MP_PICK_CUSTOM_CELL)
        {   /* Custom: the saved sets */
            portWsetListOpen();
            return;
        }
        if (port_mp_pick_hover == PORT_MP_PICK_RANDOM_CELL || port_mp_pick_hover == PORT_MP_PICK_RANDSET_CELL)
        {   /* rolled at every match's stage load (mp_weapon.c portMpWeaponRoll) */
            setMPWeaponSet((port_mp_pick_hover == PORT_MP_PICK_RANDOM_CELL) ? 15 : 16);
            portWsetSetCurrent("");
            portMpPickLeave();
            return;
        }
        if (port_mp_pick_hover >= 0)
        {
            if (port_mp_pick == PORT_MP_PICK_LENGTH)
            {
                game_length = port_mp_pick_hover;
                portMpLimFromLength(game_length);
            }
            else
            {
                setMPWeaponSet(port_mp_pick_hover);
                portWsetSetCurrent("");   /* a built-in set: no custom one in force */
            }
            portMpPickLeave();
            return;
        }
    }
    else if (joyGetButtonsPressedThisFrame(PLAYER_1, B_BUTTON))
    {
        sndPlaySfx(g_musicSfxBufferPtr, DOOR_METAL_CLOSE2_SFX, NULL);
        portMpPickLeave();
        return;
    }

    disable_all_switches(walletinst[0]);
    set_item_visibility_in_objinstance(walletinst[0], SW_TABS, 1);
    set_item_visibility_in_objinstance(walletinst[0], SW_PAPER, 1);
    set_item_visibility_in_objinstance(walletinst[0], SW_OHMSS, 1);
    set_item_visibility_in_objinstance(walletinst[0], SW_CLASSIFIED, 1);
    frontUpdateControlStickPosition();
}

Gfx *portMpPickConstruct(Gfx *DL)
{
    const s32 n = portMpPickCount();

    if (port_mp_pick == PORT_MP_PICK_CUSTOM || port_mp_pick == PORT_MP_PICK_EDIT)
    {
        return portWsetConstruct(DL);
    }
    if (port_mp_pick >= PORT_MP_PICK_LIMITS)
    {
        return portLimConstruct(DL);
    }
    /* the bar sits on the row under the cursor, else on the value in force */
    const s32 lit = (port_mp_pick_hover >= 0) ? port_mp_pick_hover : portMpPickCurrent();
    s32 x;
    s32 y;
    s32 i;
    s32 h;
    s32 w;
    u8 *text;

    DL = viSetFillColor(DL, 0, 0, 0);
    DL = viFillScreen(DL);
    DL = frontSetupMenuBackground(DL);
    DL = microcode_constructor(DL);

    /* two whole getStringID calls: the macro does not parenthesise its slot,
     * so a ?: inside it binds to the bank's + and drops the bank */
    text = langGet((port_mp_pick == PORT_MP_PICK_LENGTH) ? getStringID(LTITLE, TITLE_STR_80_GAMELENGTH)
                                                         : getStringID(LTITLE, TITLE_STR_81_WEAPONS));
    x = 0x37;
    y = 0x66;
    DL = frontPrintText(DL, &x, &y, text, ptrFontZurichBoldChars, ptrFontZurichBold, 0xFF, viGetX(), viGetY(), 0, 0);

    for (i = (port_mp_pick == PORT_MP_PICK_WEAPONS) ? -1 : 0;
         i < n + ((port_mp_pick == PORT_MP_PICK_WEAPONS) ? 2 : 0); i++)
    {
        /* i = -1: the Weapons list's Custom row, lit while a custom set is in force;
         * i = n, n+1: Random and Random Set */
        const s32 cell = (i < 0) ? PORT_MP_PICK_CUSTOM_CELL : (i == n) ? PORT_MP_PICK_RANDOM_CELL
                       : (i == n + 1) ? PORT_MP_PICK_RANDSET_CELL : i;
        const s32 islit = (port_mp_pick == PORT_MP_PICK_WEAPONS)
                        ? ((port_mp_pick_hover >= 0) ? (cell == port_mp_pick_hover)
                                                     : (portMpWeaponIsCustom() ? (cell == PORT_MP_PICK_CUSTOM_CELL)
                                                        : (getMPWeaponSet() == 15) ? (cell == PORT_MP_PICK_RANDOM_CELL)
                                                        : (getMPWeaponSet() == 16) ? (cell == PORT_MP_PICK_RANDSET_CELL)
                                                        : (cell == getMPWeaponSet())))
                        : (i == lit);

        text = (i < 0) ? (u8 *) "Custom\n" : (i == n) ? (u8 *) "Random\n" : (i == n + 1) ? (u8 *) "Random Set\n"
             : portMpPickText(i);
        textMeasure(&h, &w, text, ptrFontZurichBoldChars, ptrFontZurichBold, 0);
        if (port_mp_pick == PORT_MP_PICK_WEAPONS)
        {
            portMpWpnPos(cell, &x, &y);
        }
        else
        {
            portMpPickPos(i, &x, &y);
        }
        if (islit)
        {
            DL = microcode_constructor_related_to_menus(DL, x - 2, y - 1, x + w + 3, y + 0xE, 0x32);
        }
        DL = frontPrintText(DL, &x, &y, text, ptrFontZurichBoldChars, ptrFontZurichBold, 0xFF, viGetX(), viGetY(), 0, 0);
    }

    if (port_mp_pick == PORT_MP_PICK_WEAPONS)
    {   /* the rule between the special cells and Rare's sets */
        const s32 ry = PORT_MP_PICK_Y0 + 2 * PORT_MP_WPN_PITCH + PORT_MP_WPN_RULE_GAP / 2 - 2;

        DL = microcode_constructor_related_to_menus(DL, 0x39, ry, 0x39 + 2 * PORT_MP_PICK_COLW - 0x18, ry + 1, PORT_SHEET_COL_RULE);
    }
    DL = frontAddPreviousTabText(DL);
    DL = frontDrawCursor(DL);
    return DL;
}
