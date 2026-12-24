/* Launch harness: GE_STAGE / GE_MENU / GE_MP / GE_DEMO jump straight to a
 * mission, a menu, a multiplayer match or a demo. Moved out of src/game/front.c. */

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

/* GE_STAGE=<name|LEVELID> [GE_DIFF=0..3]: debug launch straight into a solo
 * mission, skipping every menu (e.g. GE_STAGE=frigate). Uses the ramrom demo
 * launch recipe (folder + difficulty + briefing + jump to MENU_RUN_STAGE),
 * fired once after the first menus settle. */
void portDirectLaunchTick(void)
{
    static const struct { const char *name; s32 id; } stages[] = {
        { "dam", LEVELID_DAM },           { "facility", LEVELID_FACILITY },
        { "runway", LEVELID_RUNWAY },     { "surface", LEVELID_SURFACE },
        { "bunker1", LEVELID_BUNKER1 },   { "silo", LEVELID_SILO },
        { "frigate", LEVELID_FRIGATE },   { "surface2", LEVELID_SURFACE2 },
        { "bunker2", LEVELID_BUNKER2 },   { "statue", LEVELID_STATUE },
        { "archives", LEVELID_ARCHIVES }, { "streets", LEVELID_STREETS },
        { "depot", LEVELID_DEPOT },       { "train", LEVELID_TRAIN },
        { "jungle", LEVELID_JUNGLE },     { "control", LEVELID_CONTROL },
        { "caverns", LEVELID_CAVERNS },   { "cradle", LEVELID_CRADLE },
        { "aztec", LEVELID_AZTEC },       { "egypt", LEVELID_EGYPT },
        { "citadel", LEVELID_CITADEL },   { "complex", LEVELID_COMPLEX },
        { "temple", LEVELID_TEMPLE },     { "cuba", LEVELID_CUBA },
    };
    static s32 state; /* 0 = unparsed, 1 = armed, 2 = done/disabled */
    static s32 stage;
    static s32 calls;
    s32 i;

    if (state == 2)
    {
        return;
    }

    if (state == 0)
    {
        const char *e = getenv("GE_STAGE");
        state = 2;
        if (e != NULL && e[0] != '\0')
        {
            if (e[0] >= '0' && e[0] <= '9')
            {
                stage = 0;
                for (i = 0; e[i] >= '0' && e[i] <= '9'; i++)
                {
                    stage = stage * 10 + (e[i] - '0');
                }
                state = 1;
            }
            else
            {
                for (i = 0; i < (s32) (sizeof(stages) / sizeof(stages[0])); i++)
                {
                    s32 j = 0;
                    while (stages[i].name[j] != '\0' &&
                           (e[j] | 0x20) == stages[i].name[j])
                    {
                        j++;
                    }
                    if (stages[i].name[j] == '\0' && e[j] == '\0')
                    {
                        stage = stages[i].id;
                        state = 1;
                        break;
                    }
                }
            }
            if (state != 1)
            {
                printf("ge: GE_STAGE=%s not recognized\n", e);
            }
        }
        return;
    }

    /* GE_STAGE_AFTER=<ticks> delays the launch (default 120 = ~2s, enough for
     * the boot menus to settle). A long delay lets the harness sit in the menus
     * first, which some stage-load crashes need to reproduce. */
    {
        static s32 after = -1;

        if (after < 0)
        {
            const char *a = getenv("GE_STAGE_AFTER");

            after = 120;

            if (a != NULL && a[0] >= '0' && a[0] <= '9')
            {
                s32 v = 0;

                for (i = 0; a[i] >= '0' && a[i] <= '9'; i++)
                {
                    v = v * 10 + (a[i] - '0');
                }

                after = v;
            }
        }

        if (++calls < after)
        {
            return; /* let the boot menus settle before hijacking */
        }
    }

    {
        const char *d = getenv("GE_DIFF");
        s32 diff = (d != NULL) ? (d[0] - '0') : 0;
        s32 preset = 0;

        if (diff == PORT_PRESET_ROW_LTK || diff == PORT_PRESET_ROW_DLTK)
        {   /* GE_DIFF=4 License to Kill, 5 DLTK: 007 with the preset sliders */
            preset = diff - PORT_PRESET_ROW_LTK + 1;
            diff = DIFFICULTY_007;
        }
        if (diff < DIFFICULTY_AGENT || diff >= DIFFICULTY_MAX)
        {
            diff = DIFFICULTY_AGENT;
        }
        selected_folder_num = FOLDER1;
        set_selected_difficulty(diff);
        if (preset)
        {
            portPresetPick(preset);
        }
        set_solo_and_ptr_briefing(stage);
        {   /* GE_COOP=2..4: the same mission as the Co-Op scenario with that
             * many players (docs/port/coop.md) */
            const char *c = getenv("GE_COOP");

            if (c != NULL && c[0] >= '2' && c[0] <= '4')
            {
                gamemode = GAMEMODE_MULTI;
                selected_num_players = c[0] - '0';
                reset_mp_options_for_scenario(SCENARIO_COOP);
                {   /* GE_COOPLIVES=n: Game Limits' Lives (0 = unlimited) */
                    const char *l = getenv("GE_COOPLIVES");

                    if (l != NULL)
                    {
                        port_mp_lim[PORT_LIM_LIVES] = atoi(l);
                    }
                }
                printf("ge: GE_COOP: %d players\n", selected_num_players);
            }
        }
        frontChangeMenu(MENU_RUN_STAGE, TRUE);
        printf("ge: GE_STAGE direct launch: levelid=%d diff=%d\n", stage, diff);
    }
    {   /* GE_STAGE_AGAIN=n: launch it n more times, each when the menus are back (the
         * mission ended): what one load of a stage leaves behind for the next */
        static s32 again = -1;

        if (again < 0)
        {
            const char *a = getenv("GE_STAGE_AGAIN");

            again = (a != NULL) ? atoi(a) : 0;
        }
        if (again > 0)
        {
            again--;
            calls = 0;
            state = 1;
            return;
        }
    }
    state = 2;
}

/* GE_MENU=files|select|options|gameplay|control|display|credits[,after]: frontend
 * test harness. After `after` menu ticks (default 120, boot menus settled) it
 * jumps to the Files folder menu (MENU_MODE_SELECT, folder 1), the Files screen
 * (MENU_FILE_SELECT), its Options page (MENU_PORT_OPTIONS) or one of the
 * Options folder's sheets (MENU_PORT_SHEET), so GE_SHOT can capture layouts
 * unattended.
 *
 * Related knobs:
 *   GE_AUTOSTICK=x,y,after,until  holds a stick (used to measure the analog ramp).
 *   GE_CURSOR=x,y[,ticks]         parks the menu crosshair (hover / click tests
 *                                 with GE_AUTOBTN; GE_NOINPUT skips the mouse so
 *                                 it stays put). Without `ticks` it parks forever,
 *                                 for layout captures; with it, it lets go after
 *                                 that many ticks so a test can watch where the
 *                                 game itself moves the cursor. */
void portMenuHarnessTick(void)
{
    static s32 state;
    static s32 calls;
    static s32 after = 120;
    static s32 target;
    static f32 cx = -1.0f, cy = -1.0f;
    static s32 chold = -1;   /* ticks to keep parking for, -1 = forever */
    static s32 cheld;

    if (state == 0)
    {
        const char *e = getenv("GE_MENU");
        const char *c = getenv("GE_CURSOR");
        s32 i;

        state = 2;
        if (c != NULL)
        {
            f32 v = 0.0f;
            for (i = 0; c[i] >= '0' && c[i] <= '9'; i++) v = v * 10.0f + (c[i] - '0');
            cx = v;
            if (c[i] == ',')
            {
                v = 0.0f;
                for (i++; c[i] >= '0' && c[i] <= '9'; i++) v = v * 10.0f + (c[i] - '0');
                cy = v;
            }
            if (c[i] == ',')
            {
                v = 0.0f;
                for (i++; c[i] >= '0' && c[i] <= '9'; i++) v = v * 10.0f + (c[i] - '0');
                chold = (s32) v;
            }
        }
        if (e != NULL && e[0] != '\0')
        {
            if (e[0] == 'f') target = MENU_MODE_SELECT;
            else if (e[0] == 'k') { target = MENU_DIFFICULTY; briefingpage = 1; }   /* GE_MENU=kticks: Dam's difficulty select (the Co-Op ticks) */
            else if (e[0] == 'i') target = MENU_MISSION_SELECT;   /* GE_MENU=imissions: the solo mission grid */
            else if (e[0] == 'w' && e[1] == 'b') { target = MENU_BRIEFING; briefingpage = 1; }   /* GE_MENU=wbrief: Dam's briefing folder (its photo) */
            else if (e[0] == 's' && e[1] != 'o') target = MENU_FILE_SELECT;  /* GE_MENU=select: the Files screen (=soundtrack is below) */
            else if (e[0] == 'o' && e[1] != 'n') target = MENU_PORT_OPTIONS; /* GE_MENU=options: the OPTIONS page (=online is below) */
            else if (e[0] == 'x')
            {   /* Multiplayer setup: GE_MENU=xsetup[2-4], xplayers[2-4] or
                 * xoptions, where the digit is the player count (default 2). */
                const char *z = e;
                s32 np = 2;

                while (*z != '\0' && *z != ',') z++;
                if (z > e + 1 && z[-1] >= '2' && z[-1] <= '4')
                {
                    np = z[-1] - '0';
                }
                gamemode = GAMEMODE_MULTI;   /* what mode select sets on the way here; get_selected_num_players says 1 without it */
                init_mp_options_for_scenario(np);
                extern char *strstr(const char *, const char *);   /* include/string.h has none: implicit int cuts the pointer on x64 */
                if (strstr(e, "coop") != NULL)
                {   /* "coop" anywhere in the word (=xsetupcoop, =xmlimitscoop): the Co-Op scenario */
                    reset_mp_options_for_scenario(SCENARIO_COOP);
                }
                else if (getenv("GE_MPSCENARIO") != NULL)
                {   /* GE_MPSCENARIO=n with an x menu: that scenario picked (=xmlimits + 2: Flag Tag's limits) */
                    reset_mp_options_for_scenario(atoi(getenv("GE_MPSCENARIO")));
                }
                if (getenv("GE_MPVERSET") != NULL)
                {   /* GE_MPVERSET=<arena row>,<mpcheat key>,..: that arena picked with those version rows on
                     * (=2,cart_mirror,cart_bridge: Complex, M Bridge) - the setup screen's arena name */
                    extern s32 portMpCheatOptionSet(const char *key, s32 v);
                    extern s32 MP_stage_selected;
                    const char *v = getenv("GE_MPVERSET");

                    MP_stage_selected = atoi(v);
                    while ((v = strchr(v, ',')) != NULL)
                    {
                        char key[64];
                        size_t n = strcspn(++v, ",");

                        if (n > 0 && n < sizeof(key) - 8)
                        {
                            memcpy(key, "mpcheat_", 8);
                            memcpy(key + 8, v, n);
                            key[8 + n] = '\0';
                            portMpCheatOptionSet(key, 1);
                        }
                    }
                }
                if (getenv("GE_MPTEAMS") != NULL)
                {   /* GE_MPTEAMS=rbgy with an x menu: Teams on with those sides (=xmlimits4: the player rows) */
                    const char *t = getenv("GE_MPTEAMS");
                    s32 k;

                    port_mp_teams_on = TRUE;
                    for (k = 0; k < MAX_PLAYER_COUNT && t[k] != '\0'; k++)
                    {
                        port_mp_team[k] = (t[k] == 'b' || t[k] == '1') ? 1 : (t[k] == 'g' || t[k] == '2') ? 2 : (t[k] == 'y' || t[k] == '3') ? 3 : 0;
                    }
                    portMpTeamPicksFromSides();
                    for (k = 0; k < MAX_PLAYER_COUNT && t[k] != '\0'; k++)
                    {   /* '?' = Random; GE_MPTEAMCOUNT=n: the Teams row's number */
                        port_mp_team_random[k] = (t[k] == '?');
                    }
                    if (getenv("GE_MPTEAMCOUNT") != NULL)
                    {
                        port_mp_team_count = atoi(getenv("GE_MPTEAMCOUNT"));
                    }
                }
                {   /* GE_MPSETSAVE=<name> / GE_MPSETLOAD=<name>: Save / Load Settings with no clicks (menu_mpsetup.c) */
                    extern void portMpSetHarness(void);

                    portMpSetHarness();
                }
                if (e[1] == 'h')
                {   /* =xheads: the MP setup's character carousel (its head row: GE_AUTOBTN 0x0800 = UP) */
                    target = MENU_MP_CHAR_SELECT;
                }
                else if (e[1] == 'p')
                {
                    target = MENU_MP_CONTROL_STYLE;
                }
                else if (e[1] == 'o')
                {
                    port_sheet_kind = PORT_SHEET_MPOPTS;
                    target = MENU_PORT_SHEET;
                }
                else if (e[1] == 'c' && e[2] == 'o')
                {   /* =xcoop: the Scenario list with Co-Op picked */
                    reset_mp_options_for_scenario(SCENARIO_COOP);
                    port_mp_pick = PORT_MP_PICK_SCENARIO;
                    target = MENU_MP_SCENARIO_SELECT;
                }
                else if (e[1] == 'c' || e[1] == 'e' || e[1] == 'n' || e[1] == 'l')
                {   /* =xcustom: the Weapons list's Custom sets; =xedit: the first saved set's
                     * editor; =xnew: a New Set draft; =xload: Custom with Load Set's list up */
                    port_mp_pick = PORT_MP_PICK_WEAPONS;
                    if (e[1] == 'n')
                    {
                        portWsetEditOpen("");
                    }
                    else if (e[1] == 'l')
                    {
                        portWsetListOpen();
                        portWsetListOpenFor(PORT_WSET_LIST_LOAD);
                    }
                    else if (e[1] == 'c' || portWsetCount() == 0)
                    {
                        portWsetListOpen();
                    }
                    else
                    {
                        portWsetEditOpen(portWsetName(0));
                    }
                    target = MENU_MP_SCENARIO_SELECT;
                }
                else if (e[1] == 's' && e[2] == 't')
                {   /* =xstage[2-4]: the arena grid */
                    target = MENU_MP_STAGE_SELECT;
                }
                else if (e[1] == 'm')
                {   /* =xmlimits: the Game Limits screen; =xmlives: with Lives' drop-down up;
                     * =xmsettings: Load / Save Settings */
                    port_mp_pick = (e[2] == 's') ? PORT_MP_PICK_SETTINGS : PORT_MP_PICK_LIMITS;
                    port_mp_pick_hover = -1;
                    portMpSetRescan();
                    if (e[2] == 'l' && e[3] == 'i' && e[4] == 'v')
                    {
                        portWsetListOpenFor(PORT_LIM_LIST_BASE + PORT_SCEN_LIVES);
                    }
                    target = MENU_MP_SCENARIO_SELECT;
                }
                else if (e[1] == 'l' || e[1] == 'w')
                {   /* =xlength / =xweapons: the Game Length / Weapons lists */
                    port_mp_pick = (e[1] == 'l') ? PORT_MP_PICK_LENGTH : PORT_MP_PICK_WEAPONS;
                    port_mp_pick_hover = -1;
                    target = MENU_MP_SCENARIO_SELECT;
                }
                else
                {
                    target = MENU_MP_OPTIONS;
                }
            }
            else if (e[0] == 'g' || e[0] == 'd' || e[0] == 'c' || e[0] == 'p' || e[0] == 'a' || e[0] == 'v'
                     || e[0] == 'h' || e[0] == 'm' || e[0] == 'l' || e[0] == 'b' || (e[0] == 'r' && e[1] == 'e')
                     || (e[0] == 't' && e[1] == 'w') || (e[0] == 't' && e[1] == 'e') || (e[0] == 's' && e[1] == 'o'))
            {   /* GE_MENU=gameplay|general|hud|graphics|control|display|video|renderer|audio|credits|player[1-4]
                 * |mouse|pad|cgeneral|aiming (the last four are a player's control pages) |loadmod */
                const char *z = e;
                char sec = e[1];

                while (*z != '\0' && *z != ',') z++;   /* to the terminator or the ',N' tick
                                                        * suffix */
                if (z > e + 1 && z[-1] >= '1' && z[-1] <= '4')
                {   /* GE_MENU=player2 - the player number is the LAST
                     * character, not e[1] ('l'), which quietly gave
                     * player 1 every time */
                    sec = z[-1];
                }
                target = MENU_PORT_SHEET;
                portMenuHarnessSheet(e[0], sec);
            }
            /* GE_MENU=port is gone with the Extended Options menu;
             * the settings live in the watch now and
             * GE_WATCHPAGE parks it on a page - docs/port/watch-settings-pages.md */
            for (i = 0; e[i] != '\0' && e[i] != ','; i++) { }
            if (e[i] == ',')
            {
                after = 0;
                for (i++; e[i] >= '0' && e[i] <= '9'; i++) after = after * 10 + (e[i] - '0');
            }
            if (target != 0) state = 1;
        }
    }
    if (cx >= 0.0f && cy >= 0.0f && (chold < 0 || cheld < chold))
    {
        cursor_h_pos = cx;
        cursor_v_pos = cy;
        if (state == 2)
        {
            cheld++;   /* count only once the menu we asked for is up */
        }
    }
    if (state != 1)
    {
        return;
    }
    if (++calls < after)
    {
        return;
    }
    selected_folder_num = FOLDER1;
    frontChangeMenu(target, FALSE);
    printf("ge: GE_MENU harness: menu=%d\n", target);
    state = 2;
}

/* GE_MP=<arena> [GE_MPSCENARIO=0..7] [GE_MPPLAYERS=2..4]: direct multiplayer
 * launch. MP arenas need an MP setup (stage table index + scenario + player
 * count), not a solo difficulty; this mirrors the MP start-tab handler (the
 * multi_stage_setups lookup + briefingpage=-1).
 *
 * Scenarios: 0 Normal, 1 YOLT, 2 Flag Tag, 3 Golden Gun, 4 LTK, 5 2v2, 6 3v1, 7
 * 2v1. GE_MPCHARS=a,b,c,d picks the characters (see the parser below) and
 * GE_MPLENGTH=0..7 the game length (default LEN_10MIN); the weapon set stays at
 * its default. */
void portDirectLaunchMpTick(void)
{
    static const struct { const char *name; s32 index; } arenas[] = {
        { "temple", 1 },   { "complex", 2 },  { "caves", 3 },
        { "library", 4 },  { "basement", 5 }, { "stack", 6 },
        { "facility", 7 }, { "bunker", 8 },   { "archives", 9 },
        { "caverns", 10 }, { "egypt", 11 },
        { "statue", MP_STAGE_STATUE }, { "cradle", MP_STAGE_CRADLE },
    };
    static s32 state;
    static s32 mpindex;
    static s32 calls;
    s32 i;

    if (state == 2)
    {
        return;
    }

    if (state == 0)
    {
        const char *e = getenv("GE_MP");
        state = 2;
        if (e != NULL && e[0] == '#')
        {   /* GE_MP=#n: arena row n of the live list (a cart's own arenas, e.g. Tournament Edition's 73) */
            mpindex = 0;
            for (i = 1; e[i] >= '0' && e[i] <= '9'; i++) mpindex = mpindex * 10 + (e[i] - '0');
            if (mpindex < port_mp_stage_count)
            {
                state = 1;
            }
            else
            {
                printf("ge: GE_MP=%s: the arena list has %d rows\n", e, port_mp_stage_count);
            }
        }
        else if (e != NULL && e[0] != '\0')
        {
            for (i = 0; i < (s32) (sizeof(arenas) / sizeof(arenas[0])); i++)
            {
                s32 j = 0;
                while (arenas[i].name[j] != '\0' && (e[j] | 0x20) == arenas[i].name[j])
                {
                    j++;
                }
                if (arenas[i].name[j] == '\0' && e[j] == '\0')
                {
                    mpindex = arenas[i].index;
                    state = 1;
                    break;
                }
            }
            if (state != 1)
            {
                printf("ge: GE_MP=%s not recognized\n", e);
            }
        }
        return;
    }

    if (++calls < 120)
    {
        return;
    }

    {
        const char *s = getenv("GE_MPSCENARIO");
        const char *p = getenv("GE_MPPLAYERS");
        const char *gl = getenv("GE_MPLENGTH");
        s32 scen = (s != NULL) ? atoi(s) : SCENARIO_NORMAL;   /* (two digits: 10 = Swop'n'Pop) */
        s32 players = (p != NULL) ? (p[0] - '0') : 2;
        if (scen < SCENARIO_NORMAL || scen >= MPSCENARIOS_MAX)
        {
            scen = SCENARIO_NORMAL;
        }
        if (players < 2 || players > 4)
        {
            players = 2;
        }
        /* GE_MPCHARS=a,b,c,d picks each player's MP character by index into
         * mp_chr_setup (0 Bond, 1 Natalya, 2 Trevelyan, 3 Xenia, 4 Ourumov,
         * 5 Boris, 6 Valentin, 7 Mishkin, 8 Mayday, 9 Jaws, 10 Oddjob, 11 Baron
         * Samedi, 12+ unlockable extras); -1 in a slot keeps that player's
         * default. */
        if (getenv("GE_MPCHARDBG") != NULL)
        {   /* the character picker as this cart has it (front.c) */
            extern void portMpCharsDump(void);
            portMpCharsDump();
        }
        {
            const char *c = getenv("GE_MPCHARS");

            if (c != NULL && c[0] != '\0')
            {
                s32 slot = 0;
                s32 k = 0;

                while (c[k] != '\0' && slot < MAX_PLAYER_COUNT)
                {
                    s32 neg = 0;
                    s32 v = 0;
                    s32 digits = 0;

                    if (c[k] == '-')
                    {
                        neg = 1;
                        k++;
                    }
                    while (c[k] >= '0' && c[k] <= '9')
                    {
                        v = v * 10 + (c[k] - '0');
                        k++;
                        digits++;
                    }
                    if (digits > 0)
                    {
                        player_char[slot] = neg ? -1 : v;
                        printf("ge: GE_MPCHARS: player %d = char %d\n", slot + 1, player_char[slot]);
                    }
                    slot++;
                    if (c[k] == ',')
                    {
                        k++;
                    }
                    else if (c[k] != '\0')
                    {
                        break; /* unparsable tail - keep what we have */
                    }
                }
            }
        }
        portHarnessHeadDump("menus");
        {   /* GE_MPHEADS=a,b,c,d (after GE_MPCHARS): each player's head, by its character
             * record (proto 110: 66 = 0x42 Joe 1); -1 = the character's own (front.c portMpHeadP1Set) */
            const char *h = getenv("GE_MPHEADS");
            int v[4] = { -1, -1, -1, -1 };
            s32 k;

            if (h != NULL && h[0] != '\0')
            {
                extern u16 get_player_mp_char_head(s32 player);
                extern u16 get_player_mp_char_body(s32 player);

                sscanf(h, "%d,%d,%d,%d", &v[0], &v[1], &v[2], &v[3]);
                for (k = 0; k < players && k < 4; k++)
                {
                    portMpHeadP1Set(k, v[k] + 1);
                    printf("ge: GE_MPHEADS: player %d char %d asks head record %d -> pick %d, body record %d head record %d\n", (int) k + 1,
                           (int) player_char[k], v[k] & 0x7F, (int) (portMpHeadP1(k) & 0x7F) - 1 + 1000 * ((portMpHeadP1(k) & 0x80) != 0), (int) get_player_mp_char_body(k),   /* + 128 on a GE_MPHEADS number = with sunglasses (127 = its own head with them); the pick prints + 1000 */
                           (int) get_player_mp_char_head(k));
                }
            }
        }

        /* GE_MPLENGTH=0..7 picks the game length (0 unlimited, 1 5min, 2 10min,
         * 3 20min, 4/5/6 first to 5/10/20 points, 7 last alive; default
         * LEN_10MIN). A time limit is the only hands-off way to reach the end
         * screen headless. */
        if (gl != NULL && gl[0] >= '0' && gl[0] <= '7')
        {
            game_length = gl[0] - '0';
            portMpLimFromLength(game_length);   /* the limits read on the port */
            printf("ge: GE_MPLENGTH: game_length=%d\n", game_length);
        }
        {   /* GE_MPWSET=<NAME>: play Data/WeaponSets/<NAME>.gewset; =random / =randomset the rolled sets */
            const char *ws = getenv("GE_MPWSET");
            s32 items[8];

            if (ws != NULL && (strcmp(ws, "random") == 0 || strcmp(ws, "randomset") == 0 || strcmp(ws, "terandom") == 0))
            {   /* =random / =randomset / =terandom: the rolled sets (mp_weapon.c portMpWeaponRoll) */
                setMPWeaponSet((ws[0] == 't') ? 17 : (ws[6] == '\0') ? 15 : 16);
                printf("ge: GE_MPWSET: %s\n", ws);
            }
            else if (ws != NULL && ws[0] != '\0' && portWsetLoad(ws, items))
            {
                portMpWeaponCustomApply(items);
                portWsetSetCurrent(ws);
                printf("ge: GE_MPWSET: custom weapon set %s\n", ws);
            }
        }

        selected_folder_num = FOLDER1;
        gamemode = GAMEMODE_MULTI;
        selected_num_players = players; /* human count - boss.c gates on >= 2 */
        scenario = scen;
        {   /* GE_MPTEAMS=rbrb: Game Limits' sides, one letter a player (r red, b blue) */
            const char *t = getenv("GE_MPTEAMS");

            if (t != NULL && t[0] != '\0')
            {
                s32 k;

                port_mp_teams_on = TRUE;
                for (k = 0; k < MAX_PLAYER_COUNT && t[k] != '\0'; k++)
                {
                    port_mp_team[k] = (t[k] == 'b' || t[k] == 'B' || t[k] == '1') ? 1 : (t[k] == 'g' || t[k] == 'G' || t[k] == '2') ? 2 : (t[k] == 'y' || t[k] == 'Y' || t[k] == '3') ? 3 : 0;   /* r b g y(gold) */
                }
                portMpTeamPicksFromSides();
                for (k = 0; k < MAX_PLAYER_COUNT && t[k] != '\0'; k++)
                {   /* '?' = Random; GE_MPTEAMCOUNT=n: the Teams row's number */
                    port_mp_team_random[k] = (t[k] == '?');
                }
                if (getenv("GE_MPTEAMCOUNT") != NULL)
                {
                    port_mp_team_count = atoi(getenv("GE_MPTEAMCOUNT"));
                }
                printf("ge: GE_MPTEAMS: %s\n", t);
            }
        }
        {   /* GE_MPSET=<NAME>: Data/MatchSettings/<NAME>.gemp in force (its arena too) */
            const char *ms = getenv("GE_MPSET");

            if (ms != NULL && ms[0] != '\0')
            {
                printf("ge: GE_MPSET: %s %s\n", ms, portMpSetApply(ms) ? "loaded" : "NOT FOUND");
                scen = scenario;
                mpindex = MP_stage_selected;
            }
        }
        portMpTeamsRoll(get_selected_num_players());   /* Game Limits' Random players */
        portMpTeamsEnsure();
        MP_stage_selected = mpindex;
        selected_stage = multi_stage_setups[mpindex].stage_id;
        if (selected_stage < 0)
        {   /* GE_MP=#0: the Random row - its roll, as START makes it (front.c: the pool and the versions) */
            extern s32 portMpRandomRollStage(void);
            selected_stage = portMpRandomRollStage();
        }
        briefingpage = -1;
        frontChangeMenu(MENU_RUN_STAGE, TRUE);
        printf("ge: GE_MP direct launch: arena=%d levelid=%d scenario=%d players=%d\n",
               mpindex, selected_stage, scen, players);
    }
    state = 2;
}

/* GE_DEMO=<name|0-13>: play one of the 14 attract recordings immediately
 * (dam1 dam2 facility1 facility2 facility3 runway1 runway2 bunker1 bunker2
 * silo1 silo2 frigate1 frigate2 train - ramrom_table order, ramromreplay.c).
 *
 * The recordings are the real N64 input streams (port/src/ramrom_data.c). Any
 * keypress ends playback, and a sim divergence trips the per-block
 * randseed/checksum guards (ramrom_replay_handler); both fade back to the title
 * by design. Don't combine with GE_STAGE/GE_MP: all of them would fire and the
 * last frontChangeMenu wins. */
void portDirectLaunchDemoTick(void)
{
    static const char *const demos[] = {
        "dam1", "dam2", "facility1", "facility2", "facility3",
        "runway1", "runway2", "bunker1", "bunker2", "silo1",
        "silo2", "frigate1", "frigate2", "train",
    };
    static s32 state; /* 0 = unparsed, 1 = armed, 2 = done/disabled */
    static s32 demoidx;
    static s32 calls;
    s32 i;

    if (state == 2)
    {
        return;
    }

    if (state == 0)
    {
        const char *e = getenv("GE_DEMO");
        state = 2;
        if (e != NULL && e[0] != '\0')
        {
            if (e[0] >= '0' && e[0] <= '9')
            {
                demoidx = 0;
                for (i = 0; e[i] >= '0' && e[i] <= '9'; i++)
                {
                    demoidx = demoidx * 10 + (e[i] - '0');
                }
                if (demoidx < (s32) (sizeof(demos) / sizeof(demos[0])))
                {
                    state = 1;
                }
            }
            else
            {
                for (i = 0; i < (s32) (sizeof(demos) / sizeof(demos[0])); i++)
                {
                    s32 j = 0;
                    while (demos[i][j] != '\0' && (e[j] | 0x20) == demos[i][j])
                    {
                        j++;
                    }
                    if (demos[i][j] == '\0' && e[j] == '\0')
                    {
                        demoidx = i;
                        state = 1;
                        break;
                    }
                }
            }
            if (state != 1)
            {
                printf("ge: GE_DEMO=%s not recognized\n", e);
            }
        }
        return;
    }

    if (++calls < 120)
    {
        return; /* let the boot menus settle (~2s) before hijacking */
    }

    portPlayRamromDemo(demoidx);
    printf("ge: GE_DEMO direct playback: %s (index %d)\n", demos[demoidx], demoidx);
    state = 2;
}

/* GE_MPHEADDUMP=1: every character row of this cart as the head picker sees it */
void portHarnessHeadDump(const char *when)
{
    if (getenv("GE_MPHEADDUMP") == NULL)
    {
        return;
    }
    {
        extern char *portMpCharName(s32 c);
        extern s32 portMpCharCount(void);
        extern s32 portChrRecordCount(void);
        extern s32 portMpHeadStep(s32 chr, s32 headp1, s32 dir);
        extern s32 num_chars_selectable_mp;
        s32 r, h, n;

        printf("ge: headdump %s: %d rows, %d selectable, %d chr records\n", when, (int) portMpCharCount(), (int) num_chars_selectable_mp, (int) portChrRecordCount());
        for (r = 0; r < portMpCharCount(); r++)
        {
            s32 body = -1, head = -1;
            s32 bok, hok;
            char nm[40];

            portCoopCharModel(r, &body, &head);
            bok = body >= 0 && body < portChrRecordCount();
            hok = head >= 0 && head < portChrRecordCount();
            snprintf(nm, sizeof(nm), "%s", portMpCharName(r) != NULL ? portMpCharName(r) : "?");
            nm[strcspn(nm, "\n")] = '\0';
            for (h = 0, n = 0; n < 200 && (h = portMpHeadStep(r, h, 1)) != 0; n++) { }
            printf("ge: headdump %s: row %2d %-22s body %3d %-14s hasHead %d | head %3d %-14s hasHead %d | picker offers %d heads\n", when, (int) r, nm,
                   (int) body, bok ? (const char *) c_item_entries[body].filename : "(past table)", bok ? (int) c_item_entries[body].hasHead : -1,
                   (int) head, hok ? (const char *) c_item_entries[head].filename : "(past table)", hok ? (int) c_item_entries[head].hasHead : -1, (int) n);
        }
        for (h = 0, n = 0; n < 200 && (h = portMpHeadStep(0, h, 1)) != 0; n++)
        {
            printf("ge: headdump %s: row 0's head list %2d: row %d (head %d)\n", when, (int) n, (int) h - 1, 0);
        }
    }
}

