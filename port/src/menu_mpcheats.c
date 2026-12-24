/* The Cheats folder's PORT tab and the multiplayer cheat list.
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

/* The Cheats folder's top tab flips to a second, always-available PORT list
 * (Line Mode, Sniper/Rocket, Enemy FF, Unlock Doors). They are ordinary
 * g_CheatActivated cheats that frontCheckIfCheatIsUnlocked never reports as
 * earned, so they stay off Rare's list and a mission run with one on goes
 * unrecorded. */
const s32 port_cheat_ids[] = { CHEAT_LINEMODE, CHEAT_PORT_SNIPER_ROCKET, CHEAT_PORT_ENEMY_FF, CHEAT_PORT_UNLOCK_DOORS };
static const char *const port_cheat_names[] = { NULL /* Rare's string */, "Sniper/Rocket\n", "Enemy FF\n", "Unlock Doors\n" };
s32 port_cheat_tab;   /* the sheet shows the PORT list */

s32 portCheatOnPortTab(s32 cheat)
{
    s32 k;

    for (k = 0; k < PORT_CHEAT_COUNT; k++)
    {
        if (port_cheat_ids[k] == cheat)
        {
            return TRUE;
        }
    }
    return FALSE;
}

char *portCheatName(s32 k)
{
    return (port_cheat_names[k] != NULL) ? (char *) port_cheat_names[k]
                                         : (char *) cheatGetMenuTextPointer(port_cheat_ids[k]);
}

/* A cheat's name on the menu: Rare's string, or the PORT tab's own for the
 * port cheats (which have no lang string) */
static char *portCheatMenuName(s32 cheat)
{
    s32 k;

    for (k = 0; k < PORT_CHEAT_COUNT; k++)
    {
        if (port_cheat_ids[k] == cheat)
        {
            return portCheatName(k);
        }
    }
    return (char *) cheatGetMenuTextPointer(cheat);
}

/* ---- CHEAT HINTS (Tweak, [display] cheat_hints; Murk 2026-11-01) ----
 * Rare's cheat list also shows the cheats this folder has not earned, greyed
 * with "Locked" for a value, and a help box under it gives the highlighted
 * cheat's condition (level, difficulty, target time - solo_target_time_array,
 * only one difficulty a stage has a time). The stage per cheat is
 * frontCheckIfCheatIsUnlocked's own switch, written out. The 23 cheats with a
 * condition fit Rare's two columns of twelve. A cart that rules its own
 * cheats (port_cheat_unlock_rule) adds no locked rows. */
static const struct { s16 cheat; s16 stage; } port_cheat_stage[] = {
    { CHEAT_INVINCIBILITY, SP_LEVEL_FACILITY },   { CHEAT_ALLGUNS, SP_LEVEL_EGYPT },
    { CHEAT_NO_RADAR_MP, SP_LEVEL_FRIGATE },      { CHEAT_FAST_ANIMATION, SP_LEVEL_STATUE },
    { CHEAT_INVISIBILITY, SP_LEVEL_ARCHIVES },    { CHEAT_INFINITE_AMMO, SP_LEVEL_CONTROL },
    { CHEAT_DK_MODE, SP_LEVEL_RUNWAY },           { CHEAT_TINY_BOND, SP_LEVEL_SURFACE2 },
    { CHEAT_SLOW_ANIMATION, SP_LEVEL_DEPOT },     { CHEAT_PAINTBALL, SP_LEVEL_DAM },
    { CHEAT_SILVER_PP7, SP_LEVEL_TRAIN },         { CHEAT_GOLD_PP7, SP_LEVEL_CRADLE },
    { CHEAT_ENEMY_ROCKETS, SP_LEVEL_STREETS },    { CHEAT_2X_ROCKET_LAUNCHER, SP_LEVEL_BUNKER1 },
    { CHEAT_2X_GRENADE_LAUNCHER, SP_LEVEL_SURFACE1 }, { CHEAT_2X_RCP90, SP_LEVEL_CAVERNS },
    { CHEAT_2X_THROWING_KNIFE, SP_LEVEL_BUNKER2 }, { CHEAT_2X_HUNTING_KNIFE, SP_LEVEL_JUNGLE },
    { CHEAT_2X_LASER, SP_LEVEL_AZTEC },           { CHEAT_TURBO_MODE, SP_LEVEL_SILO },
    /* the three earned by finishing a level, not by a time */
    { CHEAT_MAGNUM, -1 }, { CHEAT_LASER, -2 }, { CHEAT_GOLDEN_GUN, -3 },
};
#define PORT_CHEAT_STAGE_COUNT ((s32) (sizeof(port_cheat_stage) / sizeof(port_cheat_stage[0])))
static const char *const port_cheat_stage_name[20] = {
    "Dam", "Facility", "Runway", "Surface 1", "Bunker 1", "Silo", "Frigate", "Surface 2", "Bunker 2",
    "Statue", "Archives", "Streets", "Depot", "Train", "Jungle", "Control", "Caverns", "Cradle",
    "Aztec", "Egyptian",
};
static const char *const port_cheat_diff_name[3] = { "Agent", "Secret Agent", "00 Agent" };
s8 port_cheat_row_locked[CHEAT_INVALID];   /* Rare's list row i is a locked cheat (Cheat Hints) */

/** port_cheat_stage's entry for a cheat, -1 = none (no unlock condition). */
s32 portCheatStageIndex(s32 cheat)
{
    s32 k;

    for (k = 0; k < PORT_CHEAT_STAGE_COUNT; k++)
    {
        if (port_cheat_stage[k].cheat == cheat)
        {
            return k;
        }
    }
    return -1;
}

/** A cheat's condition as one short line ("Facility on 00 Agent in 2:05",
 *  Murk 2026-11-01); "" for a cheat with no condition. The same whether the
 *  cheat is locked or earned. */
const char *portCheatHint(s32 cheat, s32 locked)
{
    static char text[100];
    const s32 k = portCheatStageIndex(cheat);
    const s32 st = (k >= 0) ? port_cheat_stage[k].stage : -9;
    s32 d;

    (void) locked;
    switch (st)
    {
        case -1: return "Complete Cradle";
        case -2: return "Complete Aztec on Secret Agent or 00 Agent";
        case -3: return "Complete Egyptian on 00 Agent";
        case -9: return "";
    }
    for (d = 0; d < 3; d++)
    {
        const s32 t = solo_target_time_array[st][d];

        if (t > 0)
        {
            snprintf(text, sizeof(text), "%s on %s in %d:%02d",
                     port_cheat_stage_name[st], port_cheat_diff_name[d], t / 60, t % 60);
            return text;
        }
    }
    snprintf(text, sizeof(text), "%s", port_cheat_stage_name[st]);
    return text;
}

/* RARE'S CHEAT LIST LAYOUT, AS THIS CART'S CODE HAS IT. Rare draws two
 * columns of 12 rows from y 0x35; a cart can re-lay it by editing the
 * constants of interface_menu15_cheat / constructor_menu15_cheat (Wreck's
 * NextStep: 14 rows from y 0x28, so its extra cheats fit). The port's menu is
 * its own C (rule 2: the port's version wins), so the VALUES are read off the
 * cart: each of the 15 sites must still be the stock instruction with only
 * its immediate changed, and they must agree with each other (thresholds =
 * rows + 1, the second column's index = rows, its array field = rows * 4, one
 * top y). Anything else keeps Rare's layout. Nothing here names a mod. */
s32 port_cheat_rows = 12;
s32 port_cheat_y0 = 0x35;

void portCheatLayoutFromCart(void)
{
    static const struct { u32 va; s8 rel; } sites[] = {
        /* rel: 1 = rows + 1, 0 = rows, -1 = rows - 1, 4 = rows * 4, 9 = the top y */
        { 0x7F017D24u, 1 }, { 0x7F017DA0u, 1 }, { 0x7F017FC0u, 1 }, { 0x7F0181C8u, 1 }, { 0x7F0181F8u, 1 },
        { 0x7F017D80u, 0 }, { 0x7F017FD0u, 0 }, { 0x7F0181DCu, 0 }, { 0x7F018258u, 0 },
        { 0x7F017DB8u, -1 }, { 0x7F018224u, 4 },
        { 0x7F017D6Cu, 9 }, { 0x7F017DD8u, 9 }, { 0x7F018000u, 9 }, { 0x7F01821Cu, 9 },
    };
    static u32 loggedFor = 0xFFFFFFFFu;
    const u32 rowsw = portCartCodeCartWord(0x7F017FD0u), yw = portCartCodeCartWord(0x7F018000u);
    const s32 rows = (s32) (s16) (rowsw & 0xFFFFu), y0 = (s32) (s16) (yw & 0xFFFFu);
    u32 k, changed = 0, ok = rows >= 1 && rows <= 16 && y0 >= 0x10 && y0 <= 0x60;

    port_cheat_rows = 12;
    port_cheat_y0 = 0x35;
    if (portCartCodeStockWord(0x7F017FD0u) == 0)
    {
        return;   /* no stock cart to read the edits against: Rare's layout */
    }
    for (k = 0; k < sizeof(sites) / sizeof(sites[0]); k++)
    {
        const u32 s = portCartCodeStockWord(sites[k].va), c = portCartCodeCartWord(sites[k].va);
        const s32 v = (s32) (s16) (c & 0xFFFFu);
        const s32 want = sites[k].rel == 9 ? y0 : sites[k].rel == 4 ? rows * 4 : rows + sites[k].rel;

        if (s == 0 || (s >> 16) != (c >> 16) || v != want)
        {
            ok = 0;
        }
        changed |= s != c;
    }
    if (ok && changed)
    {
        port_cheat_rows = rows;
        port_cheat_y0 = y0;
    }
    if (changed && loggedFor != (rowsw ^ (yw << 1) ^ ok))
    {
        loggedFor = rowsw ^ (yw << 1) ^ ok;
        portConLogf("ge: cheat menu: this cart's code lays Rare's list out %s: %d rows per column from y 0x%X (stock 12 from 0x35)%s\n",
                    ok ? "its own way" : "in a way the 15 sites do not agree on", ok ? rows : 12, ok ? y0 : 0x35,
                    ok ? " - applied to the port's menu" : " - Rare's layout kept");
    }
}

/* One line of Rare's cheat list, as constructor_menu15_cheat draws it: the
 * name at 0x37 (0xDC in the second column) with the highlight box behind it
 * when lit, then ON / OFF at 0xB3 (0x158), red when on; lines 0x14 apart
 * from 0x35. The PORT tab and the Multiplayer Cheats page draw with it. */
Gfx *portCheatDrawLine(Gfx *DL, s32 col, s32 line, char *name, s32 on, s32 lit)
{
    s32 x = col ? 0xDC : 0x37;
    s32 y = (line * 0x14) + 0x35;
    s32 th;
    s32 tw;

    textMeasure(&th, &tw, name, ptrFontZurichBoldChars, ptrFontZurichBold, 0);
    if (lit)
    {
        DL = microcode_constructor_related_to_menus(DL, x - 2, y - 1, x + tw + 5, y + 0xE, 0x32);
    }
    DL = frontPrintText(DL, &x, &y, name, ptrFontZurichBoldChars, ptrFontZurichBold, 0xFF, viGetX(), viGetY(), 0, 0);

    x = col ? 0x158 : 0xB3;
    y = (line * 0x14) + 0x35;
    DL = frontPrintText(DL, &x, &y, langGet(on ? getStringID(LTITLE, TITLE_STR_115_ON) : getStringID(LTITLE, TITLE_STR_116_OFF)),
                        ptrFontZurichBoldChars, ptrFontZurichBold, on ? 0xA00000FF : 0xFF, viGetX(), viGetY(), 0, 0);
    return DL;
}

/* Rare's line rule (interface_menu15_cheat): the last of lines 0..last whose
 * top the cursor is at or below; above the first line is the first */
static s32 portCheatLineAt(s32 last)
{
    s32 i;

    for (i = last; i > 0; i--)
    {
        if ((s32) cursor_v_pos >= (i * 0x14) + 0x35)
        {
            return i;
        }
    }
    return 0;
}

/* ---- MULTIPLAYER CHEATS: Rare's cheat menu over the mpcheat_* options ----
 * The rows are still the sheet's (port_sheet_rows_mpcheats, built by
 * portSheetBuild), so the data is the session-only mpcheat_* options and A
 * toggles one through portSheetStep. It looks like the solo Cheats folder
 * (Murk 2026-11-19: it scrolled, and Rare's unnamed cheats read NO NAME):
 * the first list is the cheats Rare's solo list holds (the 23 with an unlock
 * condition), in cheat order, in Rare's two columns of 12 with no scrolling;
 * the top tab (PORT) flips to one column of the rest (Rare's unnamed 2x / 10x
 * Health, 2x Armor, Max Ammo, Extra Weapons, and the port's own cheats), named
 * by the menu's own labels, and back (CHEATS), as the solo folder's does. */
#define PORT_CHEAT_LINES 12
extern s32 portMpCheatIdOf(const char *key);   /* port_mpcheats.c */

/** The list a cheat's row is on: 1 the first (the cheat list), 0 the PORT list,
 *  -1 neither. On Rare's cart the 23 cheats with an unlock condition are the
 *  first list and the rest the PORT list. A cart's own unlock rule
 *  (port_cheat_unlock_rule, romdata_tables.c: the jump table, and what the
 *  cart's code stores into it) moves a row: a cheat the cart ALWAYS lists is on
 *  the first list under the cart's name - Tournament Edition's "No
 *  Anti-Aliasing" is Rare's unnamed 2x Health slot, which sat on the PORT list
 *  as "2x Health" - and one of Rare's 23 the cart never lists is on neither.
 *  (A slot Rare never listed keeps its PORT row: "never" is its stock rule.)
 *  The slots nobody but a cart names (the mpcheat_slot_ rows: 1, 5, 6, 22, 25)
 *  are on the first list where the cart always lists them and on neither
 *  otherwise - Rare's cart shows none of them. */
static s32 portMpCheatsListOf(s32 cheat)
{
    extern s8 port_cheat_unlock_rule[128];   /* front.c: -1 Rare's condition, 0 never listed, 1 always listed */
    extern s32 portMpCheatCartSlot(s32 id);  /* port_mpcheats.c */
    const s32 rule = (cheat > 0 && cheat < 128) ? port_cheat_unlock_rule[cheat] : -1;

    if (portMpCheatDmOff(cheat))
    {
        return -1;   /* the 2x weapon cheats: Co-Op only, as lv.c applies them */
    }
    if (rule == 1)
    {
        return 1;
    }
    if (cheat > 0 && portCheatStageIndex(cheat) >= 0)
    {
        return (rule == 0) ? -1 : 1;
    }
    if (portMpCheatCartSlot(cheat))
    {
        return -1;
    }
    return 0;
}

/** This tab's rows (sheet rows), in the order shown; the count. */

static s32 portMpCheatsList(s32 *rows)
{
    s32 n = 0;
    s32 r;

    if (!port_mpcheat_tab)
    {   /* Rare's list: cheat order, as init_menu15_cheat walks it */
        s32 cheat;

        for (cheat = 1; cheat < CHEAT_INVALID && n < 2 * PORT_CHEAT_LINES; cheat++)
        {
            if (portMpCheatsListOf(cheat) != 1)
            {
                continue;
            }
            for (r = 0; r < port_sheet_rows; r++)
            {
                const s32 opt = port_sheet_row_opt[r];

                if (opt >= 0 && portMpCheatIdOf(portOptKey(opt)) == cheat)
                {
                    rows[n++] = r;
                    break;
                }
            }
        }
        return n;
    }
    for (r = 0; r < port_sheet_rows && n < PORT_CHEAT_LINES; r++)
    {   /* the rest, in the sheet's order */
        const s32 opt = port_sheet_row_opt[r];
        const s32 cheat = (opt >= 0) ? portMpCheatIdOf(portOptKey(opt)) : -1;

        if (opt >= 0 && portMpCheatsListOf(cheat) == 0)
        {
            rows[n++] = r;
        }
    }
    return n;
}

/** A row's name: Rare's string on the first list, on the PORT list the solo
 *  PORT tab's name for the port's cheats and the menu's label for the rest */
static char *portMpCheatsName(s32 row)
{
    const s32 opt = port_sheet_row_opt[row];
    const s32 cheat = portMpCheatIdOf(portOptKey(opt));

    if (cheat > 0 && (!port_mpcheat_tab || portCheatOnPortTab(cheat)))
    {
        return portCheatMenuName(cheat);
    }
    return (char *) portOptLabel(opt);
}

void portMpCheatsTick(s32 press, s32 wheel, s32 dpx, s32 dpy)
{
    s32 rows[2 * PORT_CHEAT_LINES];
    const s32 n = portMpCheatsList(rows);
    const s32 onlist = cursor_h_pos < TABS_LEFT_EDGE;
    s32 back = FALSE;

    (void) wheel;   /* nothing scrolls */
    {   /* once: what the first list holds, by name (the page cannot be seen with no window) */
        static s32 said;

        if (!said && !port_mpcheat_tab)
        {
            char line[900];
            s32 k, o = 0;

            said = TRUE;
            line[0] = '\0';
            for (k = 0; k < n && o < (s32) sizeof(line) - 48; k++)
            {
                const char *nm = portMpCheatsName(rows[k]);
                s32 c;

                o += snprintf(line + o, sizeof(line) - o, "%s", k ? ", " : "");
                for (c = 0; nm[c] != '\0' && nm[c] != '\n' && c < 40; c++)
                {
                    line[o++] = nm[c];
                }
                line[o] = '\0';
            }
            portConLogf("ge: mp cheats page: %d on the first list: %s\n", (int) n, line);
        }
    }
    tab_prev_highlight = FALSE;
    tab_next_highlight = FALSE;
    tab_start_highlight = FALSE;
    port_sheet_highlighted = -1;

    if (onlist && dpy != 0)
    {   /* up / down: the next line, held at the ends */
        s32 line = portCheatLineAt(PORT_CHEAT_LINES - 1) - dpy;   /* dpy > 0 is up */

        line = (line < 0) ? 0 : (line >= PORT_CHEAT_LINES) ? PORT_CHEAT_LINES - 1 : line;
        cursor_v_pos = (f32) ((line * 0x14) + 0x35 + 6);
        sndPlaySfx((struct ALBankAlt_s *) g_musicSfxBufferPtr, OPTION_CLICK2_SFX, NULL);
    }
    if (onlist && dpx != 0 && !port_mpcheat_tab)
    {   /* left / right: the other column, same line */
        cursor_h_pos = (f32) ((dpx > 0) ? 0xDC + 0x10 : 0x37 + 0x10);
        sndPlaySfx((struct ALBankAlt_s *) g_musicSfxBufferPtr, OPTION_CLICK2_SFX, NULL);
    }

    /* the highlight, as Rare's: held still while A / Z is down, column 2 from
     * x 0xDC, past a column's last cheat is its last */
    if (frontCheckCursorOnPreviousTab())
    {
        tab_prev_highlight = TRUE;
    }
    else if (frontCheckCursorOnStartTab())
    {
        tab_start_highlight = TRUE;
    }
    if (joyGetButtons(PLAYER_1, A_BUTTON|Z_TRIG) == 0)
    {
        port_mpcheat_hl = -1;
        if (!tab_prev_highlight && !tab_start_highlight && onlist)
        {
            const s32 col = !port_mpcheat_tab && (s32) cursor_h_pos >= 0xDC;
            const s32 first = col ? PORT_CHEAT_LINES : 0;
            const s32 end = col ? n : ((n < PORT_CHEAT_LINES) ? n : PORT_CHEAT_LINES);
            s32 i = first + portCheatLineAt(PORT_CHEAT_LINES - 1);

            if (i >= end)
            {
                i = end - 1;
            }
            port_mpcheat_hl = (i >= first) ? rows[i] : -1;
        }
    }

    if (press)
    {
        if (tab_prev_highlight)
        {
            back = TRUE;
        }
        else if (tab_start_highlight)
        {   /* the top tab: Rare's list <-> the PORT list */
            port_mpcheat_tab = !port_mpcheat_tab;
            port_mpcheat_hl = -1;
            sndPlaySfx((struct ALBankAlt_s *) g_musicSfxBufferPtr, DOOR_METAL_CLOSE2_SFX, NULL);
        }
        else if (port_mpcheat_hl >= 0 && port_mpcheat_hl < port_sheet_rows)
        {
            portSheetStep(port_mpcheat_hl, 1);   /* a toggle: A is the whole interaction */
            sndPlaySfx((struct ALBankAlt_s *) g_musicSfxBufferPtr, DOOR_METAL_CLOSE2_SFX, NULL);
        }
    }
    else if (joyGetButtonsPressedThisFrame(PLAYER_1, B_BUTTON))
    {
        back = TRUE;
    }
    frontUpdateControlStickPosition();

    if (back && port_mpcheat_tab)
    {   /* backing out of the PORT list returns to Rare's list, as solo */
        port_mpcheat_tab = FALSE;
        port_mpcheat_hl = -1;
        sndPlaySfx(g_musicSfxBufferPtr, DOOR_METAL_CLOSE2_SFX, 0);
        return;
    }
    if (back)
    {   /* PREVIOUS / B: back to Multiplayer Options, which opened this page */
        sndPlaySfx(g_musicSfxBufferPtr, DOOR_METAL_CLOSE2_SFX, 0);
        if (!portSheetUp())
        {
            portSheetLeave(TRUE);
        }
    }
}

Gfx *portMpCheatsDraw(Gfx *DL)
{
    static s32 logged;
    s32 rows[2 * PORT_CHEAT_LINES];
    const s32 n = portMpCheatsList(rows);
    const s32 lit = !frontCheckCursorOnPreviousTab() && !frontCheckCursorOnStartTab();
    s32 i;

    if (!logged)
    {
        logged = TRUE;
        fprintf(stderr, "ge: mp cheats page: %d cheats on Rare's list, the rest on the PORT tab\n", (int) n);
    }
    for (i = 0; i < n; i++)
    {
        const s32 row = rows[i];

        DL = portCheatDrawLine(DL, i / PORT_CHEAT_LINES, i % PORT_CHEAT_LINES, portMpCheatsName(row),
                               portOptGet(port_sheet_row_opt[row]) != 0, lit && row == port_mpcheat_hl);
    }
    DL = microcode_constructor(DL);
    DL = portSheetDrawHeading(DL, port_mpcheat_tab ? "PORT CHEATS\n" : "CHEATS\n", NULL);   /* these lines start at 0x35: the title line is free */
    DL = portAddTopTabText(DL, port_mpcheat_tab ? "CHEATS\n" : "PORT\n");
    DL = frontAddPreviousTabText(DL);
    DL = frontDrawCursor(DL);
    return DL;
}

