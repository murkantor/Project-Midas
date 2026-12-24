/* The Options folder: the OPTIONS page (menu 1B) and the sheets under it
 * (menu 1C) - rows, drop-down lists, deferred video picks, help, credits.
 * Moved out of src/game/front.c. */

#include "port_soundtrack.h"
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

//********************************************************************************************************
//OPTIONS (menu1B) + CREDITS (menu1C) - PORT, docs/port/files-screen-buttons.md
//
// The Files screen's OPTIONS button. Drawn like the Files menu (menu06): a
// folder's paper, three numbered rows at the Files menu's own row coordinates
// (y 0xDC / 0xFC / 0x11C, cursor bands 243 / 275) and the PREVIOUS tab; the top
// tab (Rare's START slot) reads CREDITS. The rows open the option sheets
// (menu1C, below) and the tab opens the Credits sheet. B, right click or
// PREVIOUS go back a page, returning the cursor to the row / tab that opened
// it.
//********************************************************************************************************
/* CONTROL is a submenu:
 *
 *   CONTROL  -> player 1..4
 *     PLAYER -> input device, rebind controller, everything else
 *       BINDS -> the bind list for that player's device
 *
 * New sheet kinds are appended; the folder maps its rows through
 * port_options_row_kind, so the folder's order is that table's order. */
/* The Options folder's rows, top to bottom, at the Files menu's own row
 * coordinates (y 0xDC, pitch 0x20). Each is a submenu:
 *
 *   DISPLAY  -> VIDEO, AUDIO, GRAPHICS
 *   GAMEPLAY -> GENERAL SETTINGS, HUD
 *   CONTROL  -> PLAYER n -> MOUSE AND KEYBOARD or CONTROLLER (whichever the
 *               device is), GENERAL CONTROL OPTIONS
 */
#define PORT_OPTIONS_ROWS 3
#define PORT_OPTIONS_ROW_Y0    0xDC
#define PORT_OPTIONS_ROW_PITCH 0x20
static const s32 port_options_row_kind[PORT_OPTIONS_ROWS] = {
    PORT_SHEET_GAMEPLAY, PORT_SHEET_CONTROL, PORT_SHEET_DISPLAY,
};
/* Rare's Files menu rows are ALL CAPS ("SELECT MISSION"), so are these */
/* the DISPLAY sheet is titled AUDIO VISUAL */
const char *const port_sheet_title[PORT_SHEET_COUNT] = { "GAMEPLAY\n", "CONTROL\n", "AUDIO VISUAL\n",
        "CREDITS\n", "PLAYER\n", "REBIND\n", "VIDEO\n", "AUDIO\n", "GRAPHICS\n",
        "GENERAL SETTINGS\n", "HUD\n",
        "MOUSE AND KEYBOARD\n", "CONTROLLER\n", "GENERAL CONTROL OPTIONS\n", "PORT OPTIONS\n",
        "GAMEPLAY OPTIONS\n",
        "CLASSIC\n", "GYRO AIMING\n", "CHEATS\n", "HAPTICS AND LIGHTS\n",
        "RENDERER\n", "HD\n", "TWEAKS\n", "FIXES\n",
        "MUSIC\n",
        "RANDOM ARENAS\n",
};
static s32 port_options_row_highlighted = -1; /* row under the cursor, -1 = on a tab */
/* The folder's hubs: GAMEPLAY and AUDIO VISUAL reuse this folder screen to list
 * their pages, numbered; -1 means the folder's own three rows. A page's
 * PREVIOUS / B returns to its hub (portSheetLeave(TRUE) sets
 * port_options_keep_hub across init_menu1B). */
static s32 port_options_hub = -1;
static s32 port_options_keep_hub = FALSE;
static const s32 port_sheet_gameplay_pages[];
static const s32 port_sheet_display_pages[];
static s32 portOptionsRowCount(void);
static s32 portOptionsRowKind(s32 r);
s32 port_sheet_kind = PORT_SHEET_CREDITS; /* which placeholder sheet menu1C shows / was asked for */
/* Where Back goes: a sheet opened from another sheet returns to it, and one
 * opened from the Options folder returns to the folder. The tree is only two
 * deep; the extra slot is cheap insurance. */
#define PORT_SHEET_DEPTH_MAX 4
static s32 port_sheet_parent[PORT_SHEET_DEPTH_MAX];
s32 port_sheet_depth;
/* which player the CONTROL branch is editing, 0..3 */
static s32 port_sheet_player;
static s32 port_sheet_selected = FALSE;

/* GE_MENU harness: pick the sheet from the word's first two letters (gameplay,
 * general, graphics, hud, control, credits, display, video, audio, mouse, pad,
 * cgeneral, aiming, binds); gameplay and display open the hub pickers, the rest
 * open a page directly. */
/* SHROW_SOUNDTRACK rows belong to the page that built them: SOUNDTRACK's tracks
 * (port_soundtrack.c) or RANDOM ARENAS' pool (front.c) */
extern s32 portMpRandRows(void);
extern s32 portMpRandRowAt(s32 n);
extern const char *portMpRandRowLabel(s32 bind);
extern const char *portMpRandRowValue(s32 bind, s32 *on);
extern void portMpRandRowStep(s32 bind, s32 dir);
extern const char *portMpRandRowHelp(s32 bind);

static void portSheetPoolRowStep(s32 bind, s32 dir)
{
    if (port_sheet_kind == PORT_SHEET_MPRANDOM) { portMpRandRowStep(bind, dir); } else { portSoundtrackRowStep(bind, dir); }
}

static const char *portSheetPoolRowValue(s32 bind, s32 *on)
{
    return (port_sheet_kind == PORT_SHEET_MPRANDOM) ? portMpRandRowValue(bind, on) : portSoundtrackRowValue(bind, on);
}

static const char *portSheetPoolRowLabel(s32 bind)
{
    return (port_sheet_kind == PORT_SHEET_MPRANDOM) ? portMpRandRowLabel(bind) : portSoundtrackRowLabel(bind);
}

static const char *portSheetPoolRowHelp(s32 bind)
{
    return (port_sheet_kind == PORT_SHEET_MPRANDOM) ? portMpRandRowHelp(bind) : portSoundtrackRowHelp(bind);
}

s32 portMenuHarnessSheet(char first, char second)
{
    if (first == 's' && second == 'o') { port_sheet_kind = PORT_SHEET_SOUNDTRACK; return port_sheet_kind; }   /* GE_MENU=soundtrack */
    if (first == 'g') port_sheet_kind = (second == 'r') ? PORT_SHEET_GRAPHICS
                                      : (second == 'e') ? PORT_SHEET_GENERAL
                                      : (second == 'y') ? PORT_SHEET_GYRO : PORT_SHEET_GAMEPLAY;
    else if (first == 'h' && second == 'a') port_sheet_kind = PORT_SHEET_HAPTICS;   /* GE_MENU=haptics */
    else if (first == 'h' && second == 'd') port_sheet_kind = PORT_SHEET_HD;   /* GE_MENU=hd */
    else if (first == 'h') port_sheet_kind = PORT_SHEET_HUD;
    else if (first == 'd') port_sheet_kind = PORT_SHEET_DISPLAY;
    else if (first == 'a') port_sheet_kind = PORT_SHEET_AUDIO;   /* the aiming page was removed */
    else if (first == 'v') port_sheet_kind = PORT_SHEET_VIDEO;
    else if (first == 'r' && second == 'e') port_sheet_kind = PORT_SHEET_RENDERER;   /* GE_MENU=renderer */
    else if (first == 't' && second == 'w') port_sheet_kind = PORT_SHEET_TWEAKS;     /* GE_MENU=tweaks */
    else if (first == 'm') port_sheet_kind = PORT_SHEET_MOUSEKB;
    else if (first == 'c' && second == 'g') port_sheet_kind = PORT_SHEET_CTLGENERAL;   /* GE_MENU=cgeneral */
    else if (first == 'c' && second == 'l') port_sheet_kind = PORT_SHEET_CLASSIC;      /* GE_MENU=classic */
    else if (first == 'c' && second == 'h') port_sheet_kind = PORT_SHEET_MPCHEATS;     /* GE_MENU=cheats */
    else if (first == 'p' && second == 'a') port_sheet_kind = PORT_SHEET_PAD;
    else if (first == 'p' && second == 'o') port_sheet_kind = PORT_SHEET_PORTOPTS;   /* GE_MENU=portopts */
    else if (first == 'p')
    {   /* GE_MENU=player[1-4]: straight to a player's page, which is two
         * A presses in and was otherwise unreachable headlessly - the input
         * mode and control style rows both live there */
        port_sheet_kind = PORT_SHEET_PLAYER;
        port_sheet_player = (second >= '1' && second <= '4') ? (second - '1') : 0;
    }
    else if (first == 'b' && second == 'u') port_sheet_kind = PORT_SHEET_FIXES;   /* GE_MENU=bugfixes ('f' is files) */
    else if (first == 'b') port_sheet_kind = PORT_SHEET_BINDS;   /* GE_MENU=binds: player 1's rebind page */
    else if (second == 'r') port_sheet_kind = PORT_SHEET_CREDITS;
    else port_sheet_kind = PORT_SHEET_CONTROL;
    return port_sheet_kind;
}

/* the top tab with its own string: frontAddStartTabText's drawing (Rare's
 * START tab slot, STARTTAB_* geometry, tab_start_highlight). CREDITS on
 * the Options folder, OPTIONS on every sheet (where it backs out to the Options
 * folder) */
/* The Credits sheet's top tab reads "1997" and plays the in-game credits
 * with the cast parade. The Video sheet's middle tab reads "CLASSIC" and opens
 * the CLASSIC sheet; keep a middle tab label under eight letters, since the
 * middle tab is the shortest (drawn with frontAddNextTabText's geometry and our
 * own string). */
#define PORT_CREDITS_TAB_TEXT "1997\n"
#define PORT_CLASSIC_TAB_TEXT "CLASSIC\n"

/* one sideways tab label at the right edge, with its highlight bar: the row
 * is given by its top, bottom and middle (the STARTTAB_ / NEXTTAB_ constants) */
static Gfx *portAddTabTextRow(Gfx *DL, char *text, s32 highlight, s32 top, s32 bottom, s32 half)
{
    s32 v;
    s32 h;
    s32 textWidth;
    s32 textHeight;

    setTextSpacingInverted(TRUE);
    textHeight = 0;
    textWidth = 0;
    //text is sideways so textWidth and textHeight are flipped
    textMeasure(&textWidth, &textHeight, text, ptrFontBankGothicChars, ptrFontBankGothic, 0);
    h = TABS_RIGHT_EDGE - (textWidth / 2);

    if (highlight)
    {
        DL = microcode_constructor_related_to_menus(DL, (h - textWidth) + 1, top, h, bottom, 50);
    }

    setTextOrientation(ROT_90CW);

    v = half - (textHeight / 2);
    DL = textRender(DL, &v, &h, text, ptrFontBankGothicChars, ptrFontBankGothic, 0xFF, viGetY(), viGetX(), 0, 0);
    setTextOrientation(ROT_NORMAL);
    setTextSpacingInverted(FALSE);
    return DL;
}

Gfx *portAddMiddleTabText(Gfx *DL, char *text)
{
    return portAddTabTextRow(DL, text, tab_next_highlight, NEXTTAB_TEXT_TOP, NEXTTAB_TEXT_BOTTOM, NEXTTAB_TEXT_HALF);
}

/** the bottom (PREVIOUS) tab with another word - the online Multiplayer
 * Options' LEAVE (frontAddPreviousTabText's drawing) */
Gfx *portAddPreviousTabTextAs(Gfx *DL, char *text)
{
    s32 v;
    s32 h;
    s32 textWidth;
    s32 textHeight;

    setTextSpacingInverted(TRUE);
    textHeight = 0;
    textWidth = 0;
    textMeasure(&textWidth, &textHeight, text, ptrFontBankGothicChars, ptrFontBankGothic, 0);
    h = TABS_RIGHT_EDGE - (textWidth / 2);
    if (tab_prev_highlight != 0)
    {
        DL = microcode_constructor_related_to_menus(DL, (h - textWidth) + 1, PREVTAB_TEXT_TOP, h, PREVTAB_TEXT_BOTTOM, 50);
    }
    setTextOrientation(ROT_90CW);
    v = PREVTAB_TEXT_HALF - (textHeight / 2);
    DL = textRender(DL, &v, &h, text, ptrFontBankGothicChars, ptrFontBankGothic, 0xFF, viGetY(), viGetX(), 0, 0);
    setTextOrientation(ROT_NORMAL);
    setTextSpacingInverted(FALSE);
    return DL;
}

/* 1 while the end credits were started from the CREDITS sheet rather than
 * earned: the cast parade then comes back to the sheet, not to a mission list
 * for a folder nobody chose (interface_menu18_displaycast). */
s32 port_credits_roll;

/**
 * Play the game's own ending: the credits stage (LEVELID_CUBA) followed by the
 * extended cast parade, exactly as finishing Cradle does. Folder 1 is just a
 * placeholder for the launch; the credits stage writes nothing to a save
 * (boss.c skips it).
 */
static void portCreditsRoll(void)
{
    g_portCreditsSkipParade = FALSE;
    port_credits_roll = TRUE;
    selected_folder_num = FOLDER1;
    set_selected_difficulty(DIFFICULTY_AGENT);
    set_solo_and_ptr_briefing(LEVELID_CUBA);
    frontChangeMenu(MENU_RUN_STAGE, TRUE);
}

Gfx *portAddTopTabText(Gfx *DL, char *text)
{
    return portAddTabTextRow(DL, text, tab_start_highlight, STARTTAB_TEXT_TOP, STARTTAB_TEXT_BOTTOM, STARTTAB_TEXT_HALF);
}

/* The Port Options page's top tab. "RESET ALL" is longer than the tab labels
 * Rare used, so it falls back to "RESET" if the font measures it past the
 * tab's text area. */
static char *portResetAllTabText(void)
{
    static char *text = NULL;

    if (text == NULL)
    {
        s32 textWidth = 0;
        s32 textHeight = 0;

        setTextSpacingInverted(TRUE);
        //text is sideways so textHeight is its length along the tab
        textMeasure(&textWidth, &textHeight, "RESET ALL\n", ptrFontBankGothicChars, ptrFontBankGothic, 0);
        setTextSpacingInverted(FALSE);
        text = (textHeight <= STARTTAB_TEXT_BOTTOM - STARTTAB_TEXT_TOP) ? "RESET ALL\n" : "RESET\n";
    }
    return text;
}

void init_menu1B_portoptions(void)
{
    tab_next_selected = FALSE;
    tab_prev_selected = FALSE;
    tab_prev_highlight = FALSE;
    tab_start_highlight = FALSE;
    port_options_row_highlighted = -1;
    if (!port_options_keep_hub)
    {
        port_options_hub = -1;
    }
    port_options_keep_hub = FALSE;
    port_sheet_selected = FALSE;
    load_walletbond();
    fileUpdateBondInCurrentFolder();
}

void update_menu1B_portoptions(void)
{
    return;
}

void interface_menu1B_portoptions(void)
{
    viSetFovY(FOV_Y_F);
    viSetAspect(ASPECT_RATIO_SD);
    viSetZRange(100.0f, 10000.0f);
    viSetUseZBuf(FALSE);

    /* the Multiplayer folder's background, shared with the Options menu:
     * interface_menu0E_mpoptions' four switches, no Bond photo */
    disable_all_switches(walletinst[0]);
    set_item_visibility_in_objinstance(walletinst[0], SW_TABS, 1);
    set_item_visibility_in_objinstance(walletinst[0], SW_PAPER, 1);
    set_item_visibility_in_objinstance(walletinst[0], SW_OHMSS, 1);
    set_item_visibility_in_objinstance(walletinst[0], SW_CONFIDENTIAL2, 1);
    tab_prev_highlight = FALSE;
    tab_start_highlight = FALSE;
    port_options_row_highlighted = -1;

    if (frontCheckCursorOnPreviousTab())
    {
        tab_prev_highlight = TRUE;
        if (joyGetButtonsPressedThisFrame(PLAYER_1, START_BUTTON|Z_TRIG|A_BUTTON))
        {
            tab_prev_selected = TRUE;
            sndPlaySfx(g_musicSfxBufferPtr, DOOR_METAL_CLOSE2_SFX, 0);
        }
    }
    else if (frontCheckCursorOnStartTab())
    {   /* the top tab: CREDITS */
        tab_start_highlight = TRUE;
        if (joyGetButtonsPressedThisFrame(PLAYER_1, START_BUTTON|Z_TRIG|A_BUTTON))
        {
            port_sheet_kind = PORT_SHEET_CREDITS;
            port_sheet_selected = TRUE;
            sndPlaySfx(g_musicSfxBufferPtr, DOOR_METAL_CLOSE_SFX, 0);
        }
    }
    else
    {   /* one cursor band per row, each starting where the row's highlight
         * box does (y - 2), so the band and the box are the same shape. Above
         * the first row still means the first, as the Files menu has it. */
        s32 r;

        port_options_row_highlighted = 0;
        for (r = 1; r < portOptionsRowCount(); r++)
        {
            if ((f32) (PORT_OPTIONS_ROW_Y0 + r * PORT_OPTIONS_ROW_PITCH - 2) <= cursor_v_pos)
            {
                port_options_row_highlighted = r;
            }
        }
        if (joyGetButtonsPressedThisFrame(PLAYER_1, START_BUTTON|Z_TRIG|A_BUTTON))
        {
            const s32 kind = portOptionsRowKind(port_options_row_highlighted);

            if (port_options_hub < 0 && (kind == PORT_SHEET_GAMEPLAY || kind == PORT_SHEET_DISPLAY))
            {   /* a hub: the same screen, its pages numbered */
                port_options_hub = kind;
                if (frontCursorSnapAllowed())
                {
                    cursor_h_pos = 126.0f;
                    cursor_v_pos = (f32) (PORT_OPTIONS_ROW_Y0 + 6);
                }
            }
            else
            {
                port_sheet_kind = kind;
                port_sheet_selected = TRUE;
            }
            sndPlaySfx(g_musicSfxBufferPtr, DOOR_METAL_CLOSE_SFX, 0);
        }
    }

    if (joyGetButtonsPressedThisFrame(PLAYER_1, B_BUTTON))
    {
        tab_prev_selected = TRUE;
        sndPlaySfx(g_musicSfxBufferPtr, DOOR_METAL_CLOSE2_SFX, 0);
    }
    frontUpdateControlStickPosition();

    if (port_sheet_selected)
    {
        frontChangeMenu(MENU_PORT_SHEET, FALSE);
        return;
    }
    if (tab_prev_selected && port_options_hub >= 0)
    {   /* out of a hub: back to the folder's rows, onto the hub's own */
        s32 r;

        for (r = 0; r < PORT_OPTIONS_ROWS && port_options_row_kind[r] != port_options_hub; r++)
        {
        }
        port_options_hub = -1;
        tab_prev_selected = FALSE;
        if (r < PORT_OPTIONS_ROWS && frontCursorSnapAllowed())
        {
            cursor_h_pos = 126.0f;
            cursor_v_pos = (f32) (PORT_OPTIONS_ROW_Y0 + r * PORT_OPTIONS_ROW_PITCH + 6);
        }
        return;
    }
    if (tab_prev_selected)
    {
        frontChangeMenu(MENU_FILE_SELECT, FALSE);
    }
}

Gfx *constructor_menu1B_portoptions(Gfx *DL)
{
    char *textstring;
    char number[4];
    s32 i;
    s32 x;
    s32 y;
    s32 y2;
    s32 x2;

    DL = viSetFillColor(DL,0,0,0);
    DL = viFillScreen(DL);
    DL = frontSetupMenuBackground(DL);
    DL = microcode_constructor(DL);

    for (i = 0; i < portOptionsRowCount(); i++)
    {   /* row i starts at the Files menu's first row (y 0xDC); band y-2 .. y+14 */
        s32 row_y = PORT_OPTIONS_ROW_Y0 + (i * PORT_OPTIONS_ROW_PITCH);

        sprintf(number, "%d.\n", i + 1);
        x = 0x96;
        y = row_y;
        DL = frontPrintText(DL, &x, &y, number, ptrFontZurichBoldChars, ptrFontZurichBold, 0xFF, viGetX(), viGetY(), 0, 0);

        textstring = (char *) port_sheet_title[portOptionsRowKind(i)];
        textMeasure(&x2, &y2, textstring, ptrFontZurichBoldChars, ptrFontZurichBold, 0);

        x = 0xAA;
        y = row_y;
        if (port_options_row_highlighted == i)
        {
            DL = microcode_constructor_related_to_menus(DL, 0x94, row_y - 2, y2 + 0xAF, row_y + 14, 0x32);
        }
        DL = frontPrintText(DL, &x, &y, textstring, ptrFontZurichBoldChars, ptrFontZurichBold, 0xFF, viGetX(), viGetY(), 0, 0);
    }

    DL = portAddTopTabText(DL, "CREDITS\n");
    DL = frontAddPreviousTabText(DL);
    DL = frontDrawCursor(DL);
    return DL;
}

//---- OPTION SHEETS (menu1C): the cheat page's sheet (TABS + BLANK + CLASSIFIED) ----
//
// port_sheet_kind picks the page. Option pages are driven by the port_options.c
// table (docs/port/ini-options-placement.md says which key went where).
//
// Layout: label at x 0x37, value at x 0xBE, first row at y 0x35, Rare's own
// cheat-page pitch (0x14) and thirteen rows a page (tighter spacing read as
// cramped). A page that would run past Rare's last line (y 293: thirteen rows
// plus APPLY) closes its pitch up instead. Longer pages turn over: NEXT (Rare's middle tab) goes a page on,
// PREVIOUS a page back, and PREVIOUS (or B) on the first page returns to the
// Options folder.
//
// Input: the cursor picks a row; A toggles a two-value row, steps a number, or
// opens the drop-down list for a row with more values; D-pad / C left-right and
// the wheel step any row. The list is the watch's drop-down redrawn for the
// paper: it hangs off the value column, shows as many entries as the sheet is
// tall (thirteen lines) and scrolls beyond that. Hovering highlights an entry,
// A picks, B closes without picking; it opens and closes with the watch's CRT
// switch-on animation, advanced on the 60 Hz menu field.
//
// DISPLAY has deferred rows: a pick only changes what the row shows (in red)
// until APPLY CHANGES is pressed. That row is pinned to the bottom slot of
// every DISPLAY page; turning a page keeps a pending pick, but leaving the
// sheet discards it, so nobody is stranded in a mode the monitor can't show.

/* THE ONLINE BANDS (Murk 2026-11-07: "keep the game info, the settings, and
 * the players and chat consistent between all windows so they don't shift up
 * and down"). The client's LOBBY, the host's LOBBY and the online
 * Multiplayer Options put the same things at the same heights - the sheet's
 * own grid (title 0x21, rows from 0x35 every 0x14):
 *   title   0x21                 LOBBY / MULTIPLAYER OPTIONS
 *   top     slots 0-6 (0x35-0xAD) a client's game info + its rows; the host's
 *                                 rows; Scenario .. Load / Save
 *   rule    slot 7 (0xC1)
 *   players slots 8-9 (0xD5, 0xE9) "Players (n)" and the names, four a line
 *   chat    slot 10 (0xFD)        "Chat", its box 0xFB-0x122 from x 0x70
 * The LOBBY pads its top band to seven rows (NETROW_BANDPAD) so the rest
 * never moves, and stays within eleven slots, so its pitch never shrinks. */

extern s32 portOptIsToggle(s32 i);
extern s32 portOptToggleShownOn(s32 i);
extern const char *portOptValueText(s32 i);
extern s32 portOptValueCount(s32 i);
extern const char *portOptValueTextAt(s32 i, s32 idx);
extern s32 portOptValueIndex(s32 i);
extern s32 portOptValueIndexNear(s32 i, s32 dir);
extern s32 portOptSetValue(s32 i, s32 v);
extern s32 portOptSetIndex(s32 i, s32 idx);
extern void portOptStep(s32 i, s32 dir);
extern s32 portOptIsRanged(s32 i);
extern s32 portOptAvailable(s32 i);
extern s32 portVideoResCount(void);
extern s32 portVideoResGet(s32 i, s32 *w, s32 *h);
extern s32 portVideoResCurrent(void);
extern s32 portVideoResLocked(void);
extern s32 portVideoResApply(s32 i);
s32 portMenuLookActive(void);          /* below: the look stick is quick-scrolling an open list */
s32 portMenuLookSteps(void);


/* Rebinding from the Options menu, so a player can fix their bindings before
 * starting a mission (the watch was the only bind screen). Everything
 * underneath is shared with the watch (port_watchpages.c); only the arm state
 * is separate, since the two screens are never up at once. */
extern s32         portBindCount(s32 dev);
extern const char *portBindLabel(s32 dev, s32 i);
extern const char *portBindValueText(s32 dev, s32 i);
extern s32         portBindModeIsN64(s32 dev);
extern s32         portBindModeCanN64(s32 dev);
extern void        portBindModeToggle(s32 dev);
static s32 port_sheet_n64note;   /* the N64 Binding notice is up (portSheetStep opens it, portSheetTickDialog takes its OK) */
extern s32         portBindCaptureBegin(s32 dev, s32 i);
extern s32         portBindCaptureActive(void);
extern s32         portBindCapturingRow(s32 i);
extern s32         portBindCaptureTick(void);
extern void        portBindCaptureCancel(void);
extern s32         portBindUnbind(s32 dev, s32 i);
extern s32         portInputDeviceIniKey(s32 dev, const char *name, char *buf, s32 len);

/* Which device each player is being set up with (0 = keyboard and mouse), kept
 * per player so one player's pages never edit another's bindings. Seeded player
 * N -> device N where that device exists, and changed from the page's own
 * input-device row. */
static s32 port_sheet_bind_dev_p[4];
#define port_sheet_bind_dev (port_sheet_bind_dev_p[port_sheet_player])
/* 60Hz FIELDS of held B that unbind a row - g_GlobalTimerDelta is in fields,
 * not ticks, so this is about half a second however fast the game runs */
#define PORT_SHEET_UNBIND_FIELDS 30

/* The pad layout rows on the CONTROL sheet, front end for input_pc.c's layout
 * presets (docs/port/input-and-display.md). They act on the page's own device,
 * never a hard-coded player 1, and are hidden for device 0 (the keyboard has no
 * layout). */
#define PORT_SHEET_LAYOUT_DEV port_sheet_bind_dev
extern s32 portInputLayoutIsUser(s32 i);
extern s32 portInputLayoutSaveCurrent(s32 dev, const char *name);
extern const char *portInputLayoutActive(s32 dev);
extern s32 portInputLayoutDelete(s32 i);
extern s32 portInputDeviceCount(void);

/* Crosshair colour: midas.ini crosshair_color is a string ("default" or RRGGBB),
 * so it gets its own row kind rather than a port_options.c entry; -1 is Rare's
 * red. There is no separate "red" entry, because tinting the sprite red
 * reproduces the ROM's own texels, making it identical to "default". */
const s32 port_xhair_rgb[] = {
    -1, 0xFFFFFF, 0xFF8000, 0xFFFF00, 0x00FF00, 0x00FFFF, 0x0080FF, 0xA500FF, 0xFF00FF, 0x808080,
};
/* Purple (A500FF). The ini holds the hex, never the index,
 * so a colour can go anywhere in the list. */
const char *const port_xhair_name[] = {
    "Default\n", "White\n", "Orange\n", "Yellow\n", "Green\n", "Cyan\n", "Blue\n", "Purple\n", "Magenta\n", "Gray\n",
};

extern s32 portVideoIniSetKey(const char *key, const char *value);
extern s32 portInputDeviceStyleGet(s32 dev);

/* THE SAME LIST FOR THE WATCH: port_watchpages.c's PWROW_XHAIR row reads and sets it
 * through these, so the folder and the watch cannot offer different colours
 * or write the key two ways. */
s32 portXhairCount(void)
{
    return PORT_XHAIR_COUNT;
}

const char *portXhairName(s32 i)
{
    return (i >= 0 && i < PORT_XHAIR_COUNT) ? port_xhair_name[i] : "Custom\n";
}

/** The list index of the colour in force; -1 = a hex the list has no name for. */
s32 portXhairIndex(void)
{
    const s32 rgb = portCrosshairColor();
    s32 i;

    if (rgb == 0xFF0000)
    {
        return 0;   /* an older ini's "red": the same texels as default */
    }
    for (i = 0; i < PORT_XHAIR_COUNT; i++)
    {
        if (port_xhair_rgb[i] == rgb)
        {
            return i;
        }
    }
    return -1;
}

/** Apply list entry `i` - live, through the ini setter (video.c recolours the sprite). */
void portXhairApply(s32 i)
{
    char hex[12];

    if (i < 0 || i >= PORT_XHAIR_COUNT)
    {
        return;
    }
    if (port_xhair_rgb[i] < 0)
    {
        portVideoIniSetKey("crosshair_color", "default");
    }
    else
    {
        sprintf(hex, "%06X", (unsigned) port_xhair_rgb[i]);
        portVideoIniSetKey("crosshair_color", hex);
    }
}

/* which keys live on which page - docs/port/ini-options-placement.md */

/* GAMEPLAY's two pages. Six rows (look up/down, auto-aim, aim control, look
 * ahead, sight on screen, ammo on screen) are Rare's per-save options, made
 * global midas.ini keys (video.c s_CfgPlayerOpt) laid over the save by options.c
 * portPlayerOptsApply, since this folder is reached before any save is picked. */
static const struct PortSheetRow port_sheet_rows_general[] = {
    /* GENERAL SETTINGS = the watch's own rows, minus the ones the CONTROL and
     * DISPLAY menus already carry. Sight and ammo on
     * screen are on HUD. */
    { SHROW_OPT, "look_updown" }, { SHROW_OPT, "auto_aim" }, { SHROW_OPT, "aim_control" },
    { SHROW_OPT, "look_ahead" },
    /* the view's three, moved here from HUD */
    { SHROW_OPT, "aim_lock" }, { SHROW_OPT, "scope_steady" }, { SHROW_OPT, "head_roll" },
};
/* PORT OPTIONS: the port's own switches. The gameplay ones are split over two
 * sub-pages (Murk 2026-11-01): TWEAKS go beyond the original game, FIXES
 * correct Rare's bugs. p1 ends match and play as ssf character are ini-only. */
static const struct PortSheetRow port_sheet_rows_portopts[] = {
    { SHROW_OPT, "unlock_all" },   /* first */
    { SHROW_OPT, "setting_help" },   /* the help box under the folder sheets, default ON */
    { SHROW_GOSHEET, NULL, NULL, PORT_SHEET_TWEAKS },
    { SHROW_GOSHEET, NULL, NULL, PORT_SHEET_FIXES },
};
/* TWEAKS: changes beyond the original game */
static const struct PortSheetRow port_sheet_rows_tweaks[] = {
    { SHROW_OPT, "unlimited_explosions" },   /* default ON */
    { SHROW_OPT, "more_bullet_holes" },      /* 1000, not Rare's 100; from the next stage */
    { SHROW_OPT, "pickup_any_pitch" },       /* solo; off = Rare's 45-degree rule */
    { SHROW_OPT, "more_guard_heads" },       /* 25 heads, not Rare's 4 (a Footsteps cart's 8) */
    { SHROW_OPT, "cheat_hints" },            /* locked cheats greyed in the cheat list */
    { SHROW_OPT, "mp_char_hires" },          /* the character select's pictures unfiltered (Characters/HD) */
    { SHROW_OPT, "skip_intro" },             /* the legal screen goes straight to the folders */
    { SHROW_OPT, "difficulty_presets" },     /* License to Kill / Dark LTK rows, default OFF */
    { SHROW_OPT, "outro_hold" },             /* dark pause before the results (boss.c) */
    { SHROW_OPT, "distance_fading" },
    { SHROW_OPT, "high_lod", "High Detail Models\n" },   /* moved from GRAPHICS */
    { SHROW_OPT, "watch_static" },           /* the watch's fuzz, default ON (vanilla) */
    { SHROW_OPT, "fast_pause" },             /* the watch at Rare's top speed, default OFF */
    { SHROW_OPT, "mouse_auto_aim" },         /* off: no Auto-Aim on the mouse, above every other Auto-Aim setting */
    { SHROW_OPT, "random_blood" },           /* PR #114: random blood colours; needs the Paintball cheat */
};
/* FIXES: corrections to Rare's own bugs */
static const struct PortSheetRow port_sheet_rows_fixes[] = {
    { SHROW_OPT, "fix_shootthrough" },       /* default OFF, the original (Murk 2026-11-01) */
    { SHROW_OPT, "true_enemy_rockets" },
    { SHROW_OPT, "fix_xenia_time" },         /* the US Train bomb script as PAL / JP; from the next load */
    { SHROW_OPT, "fix_cradle_trevelyan" },   /* Wreck's Trevelyan patch; from the next load */
    { SHROW_OPT, "fix_body_height" },        /* Co-Op teammates' bodies at their real height (bondview2.c); default OFF */
};
static const struct PortSheetRow port_sheet_rows_hud[] = {
    { SHROW_OPT, "sight_on_screen" }, { SHROW_OPT, "always_crosshair" },
    { SHROW_XHAIR, NULL },   /* under Always Crosshair */
    { SHROW_OPT, "ammo_on_screen" }, { SHROW_OPT, "mission_timer" },
    /* center mission timer goes here - no such option exists yet */
    { SHROW_OPT, "pause_pillars" },
    /* aim lock, stamina sway and steady scope moved to General Settings */
    /* the watch's last two (the HUD and Health options), here too */
    { SHROW_OPT, "hud_wide" }, { SHROW_OPT, "health_wide" },
    { SHROW_OPT, "hud_scale" },   /* the HUD on a 640x480 canvas */
    { SHROW_OPT, "show_fps" },   /* the corner counter (bondview2.c portDrawFpsCounter) */
    { SHROW_OPT, "armor_hud" },   /* the arcs on a body armour pickup */
};
/* MULTIPLAYER OPTIONS: settings kept separate from single player; every key is
 * multiplayer's own copy (mp_*, video.c), and the solo keys of the same name
 * are never read with two or more players (the first two split Rare's four-way
 * "Aim" row). */
const struct PortSheetRow port_sheet_rows_mpopts[] = {
    /* SORTED (Murk 2026-12-09): the left column is the match's rules, the right
     * one what a player sees; each under its heading. The .gemp writer
     * (menu_mpsetup.c) stores by key, so the order is free. */
    { SHROW_HEADING, NULL, "Rules\n" },
    { SHROW_OPT, "mp_no_auto_aim" }, { SHROW_OPT, "mp_aim_lock" }, { SHROW_OPT, "mp_fix_shootthrough" },
    { SHROW_OPT, "mp_spawn_weapon" }, { SHROW_OPT, "mp_random_spawns" }, { SHROW_OPT, "mp_head_roll" },
    { SHROW_OPT, "mp_unlimited_explosions" }, { SHROW_OPT, "mp_ltk_health" }, { SHROW_OPT, "mp_no_armor" },
    { SHROW_OPT, "mp_friendly_fire" },
    { SHROW_OPT, "mpcheat_highlight" },   /* Highlight Teams (chr.c portHighlightShade) */
    { SHROW_OPT, "mpcheat_fix_body_height" },   /* Body Height Fix (bondview2.c "REAL BODY HEIGHT"); the match's Fixes row is Co-Op's */
    { SHROW_COLBREAK, NULL },
    { SHROW_HEADING, NULL, "Display\n" },   /* was "Screen" (2026-12-17: online's Screen row sits below it) */
    { SHROW_OPT, "mp_sight_on_screen" }, { SHROW_OPT, "mp_always_crosshair" },
    /* each player's name in the corner of their own viewport (gunfire.c) */
    { SHROW_OPT, "mp_show_names" },
    /* Murk: "a gameplay option, put it onto the right side, show names" (overhead_names.c) */
    { SHROW_OPT, "mp_overhead_names" },
    /* Murk: "show height on the Radar ... Make this a MP option" (radar.c) */
    { SHROW_OPT, "mp_radar_height" },
    /* MP's own HUD Layout (the watch's "hud" row is solo's) */
    { SHROW_OPT, "mp_hud_wide" },
    /* a centred 4:3 with black side bars, any window (video.c portPillarboxFrame) */
    { SHROW_OPT, "mp_pillarbox" },
    /* a window of their own for players 2..N (video.c portPlayerWindowsTick) */
    { SHROW_OPT, "mp_player_windows" },
    /* Murk: "player 1 takes up the top two slots and players 2 and 3 get the bottom two" (player.c portSplitCell) */
    { SHROW_OPT, "mp_3p_wide_top" },
};
const s32 port_sheet_rows_mpopts_count = (s32) (sizeof(port_sheet_rows_mpopts) / sizeof(port_sheet_rows_mpopts[0]));
/* MULTIPLAYER CHEATS: every solo cheat, for 2+ players (lv.c, port_mpcheats.c).
 * Session only, like the solo cheat menu: not in midas.ini or a .gemp preset
 * (that writer stores port_sheet_rows_mpopts only). Players first, then
 * weapons, then the world. */
static const struct PortSheetRow port_sheet_rows_mpcheats[] = {
    { SHROW_OPT, "mpcheat_invincibility" },
    { SHROW_OPT, "mpcheat_2x_health" },
    { SHROW_OPT, "mpcheat_2x_armor" },
    { SHROW_OPT, "mpcheat_10x_health" },
    { SHROW_OPT, "mpcheat_invisibility" },
    { SHROW_OPT, "mpcheat_all_guns" },
    { SHROW_OPT, "mpcheat_max_ammo" },
    { SHROW_OPT, "mpcheat_infinite_ammo" },
    { SHROW_OPT, "mpcheat_extra_weapons" },
    { SHROW_OPT, "mpcheat_magnum" },
    { SHROW_OPT, "mpcheat_laser" },
    { SHROW_OPT, "mpcheat_golden_gun" },
    { SHROW_OPT, "mpcheat_silver_pp7" },
    { SHROW_OPT, "mpcheat_gold_pp7" },
    { SHROW_OPT, "mpcheat_2x_rocket" },
    { SHROW_OPT, "mpcheat_2x_grenade" },
    { SHROW_OPT, "mpcheat_2x_rcp90" },
    { SHROW_OPT, "mpcheat_2x_throw_knife" },
    { SHROW_OPT, "mpcheat_2x_hunt_knife" },
    { SHROW_OPT, "mpcheat_2x_laser" },
    { SHROW_OPT, "mpcheat_sniper_rocket" },
    { SHROW_OPT, "mpcheat_dk_mode" },
    { SHROW_OPT, "mpcheat_tiny" },
    { SHROW_OPT, "mpcheat_paintball" },
    { SHROW_OPT, "mpcheat_turbo" },
    { SHROW_OPT, "mpcheat_no_radar" },
    { SHROW_OPT, "mpcheat_fast_anim" },
    { SHROW_OPT, "mpcheat_slow_anim" },
    { SHROW_OPT, "mpcheat_line_mode" },
    { SHROW_OPT, "mpcheat_enemy_rockets" },
    { SHROW_OPT, "mpcheat_enemy_ff" },
    { SHROW_OPT, "mpcheat_unlock_doors" },
    /* slots only a cart names: on the first list where the cart lists them, else on neither */
    { SHROW_OPT, "mpcheat_slot_1" },
    { SHROW_OPT, "mpcheat_slot_5" },
    { SHROW_OPT, "mpcheat_slot_6" },
    { SHROW_OPT, "mpcheat_slot_22" },
    { SHROW_OPT, "mpcheat_slot_25" },
};
/* THE PLAYER PAGE: input device and rebind first, then
 * everything else. The bind list itself is a page further in. */
static const struct PortSheetRow port_sheet_rows_player[] = {
    /* The player's pages: device, rebind page, then that device's own page
     * (Mouse and Keyboard for device 0, Controller for a pad). Input mode,
     * control style and layout rows live on the rebind page. */
    { SHROW_BINDDEV, NULL },
    /* the input device name on its own line below "Input", truncated to fit */
    { SHROW_DEVNAME, NULL },
    { SHROW_GOBINDS, NULL },
    { SHROW_GOSHEET, NULL, NULL, PORT_SHEET_MOUSEKB },
    { SHROW_GOSHEET, NULL, NULL, PORT_SHEET_PAD },
    { SHROW_GOSHEET, NULL, NULL, PORT_SHEET_HAPTICS },
    { SHROW_GOSHEET, NULL, NULL, PORT_SHEET_GYRO },
    { SHROW_GOSHEET, NULL, NULL, PORT_SHEET_CTLGENERAL },
};
/* The player's control pages; a row may appear on two pages (the sensitivities
 * repeat on AIMING), and it is the same option either way. There is no
 * "controller sensitivity x / y": Look-stick rates are constants in bondview2.c
 * (PORT_PADLOOK_YAW_DEG_PER_SEC), and stick_scale is a Move-stick multiplier. */
static const struct PortSheetRow port_sheet_rows_mousekb[] = {
    /* mouse_mode retired (direct only) */
    { SHROW_OPT, "mouse" }, { SHROW_OPT, "smart_mouse_lock" },
    /* a deliberate gap here */
    { SHROW_OPT, "mouse_sens_x" }, { SHROW_OPT, "mouse_sens_y" }, { SHROW_OPT, "mouse_sens_aim" },
    { SHROW_OPT, "mouse_accel" },
    /* not on his list; it is the keyboard-and-mouse's relationship to the
     * pad, so it waits here */
    { SHROW_OPT, "p1_hybrid" },
    /* aim inversion: General Settings' own look_updown row, here too (murkantor/Project-Midas#35) */
    { SHROW_OPT, "look_updown" },
};
static const struct PortSheetRow port_sheet_rows_pad[] = {
    /* twin_stick and right_stick_c removed - see port_options.c */
    { SHROW_OPT, "deadzone" }, { SHROW_OPT, "deadzone_look" }, { SHROW_OPT, "deadzone_outer" },
    { SHROW_OPT, "trigger_threshold" },
    /* controller sensitivity x, controller sensitivity y go here */
    /* not on his list: the rest of the old pad rows */
    { SHROW_OPT, "stick_scale" },
    { SHROW_OPT, "pad1_gadget_switch" },   /* swap sticks: ini-only */
    { SHROW_OPT, "pad1_lr_classic" },      /* L+R held = Classic Mode (N64 pads) */
    /* rumble, triggers, light and touchpad: the Haptics and Lights page */
    { SHROW_OPT, "smart_mouse_lock" },     /* every device's page: the pointer is
                                            * released outside missions whatever you
                                            * play with */
};
/* GYRO (input_pc.c): mode first, then how fast and which way. The page's
 * own rows only exist for a pad with a gyro (portInputDeviceFeature). */
static const struct PortSheetRow port_sheet_rows_gyro[] = {
    { SHROW_OPT, "pad1_gyro" },
    { SHROW_OPT, "pad1_gyro_sens_x" }, { SHROW_OPT, "pad1_gyro_sens_y" },
    { SHROW_OPT, "pad1_gyro_invert_y" },
    { SHROW_OPT, "pad1_gyro_space" },
    { SHROW_OPT, "pad1_gyro_deadzone" },
};
/* HAPTICS AND LIGHTS (input_pc.c PAD EXTRAS): every row for every pad; one
 * its pad lacks is dimmed (portSheetRowDisabled), not hidden */
static const struct PortSheetRow port_sheet_rows_haptics[] = {
    { SHROW_OPT, "rumble" }, { SHROW_OPT, "pad1_rumble_strength" },
    { SHROW_OPT, "pad1_trigger_rumble" },
    { SHROW_OPT, "pad1_adaptive_triggers" }, { SHROW_OPT, "pad1_adaptive_strength" },
    { SHROW_OPT, "pad1_led" }, { SHROW_OPT, "pad1_led_color" },
    { SHROW_OPT, "pad1_touchpad" }, { SHROW_OPT, "pad1_touch_sens" },
};
static const struct PortSheetRow port_sheet_rows_ctlgeneral[] = {
    { SHROW_OPT, "detonate_use_reload" },   /* always_walk removed (Walk is a bind) */
    { SHROW_OPT, "mine_switch_on_trigger" }, /* last remote mine: detonator now or on the next trigger (gunfire.c) */
    { SHROW_OPT, "shoot_next_prev" },
    { SHROW_OPT, "no_aim_crouch" },          /* aim + down does not crouch (bondview2.c) */
    { SHROW_OPT, "cutscene_actions" },       /* shoot / use in the intro, as 2.x (bondview2.c) */
    { SHROW_OPT, "background_input" },       /* pads work while the window is unfocused */
    { SHROW_OPT, "hidapi_steam" },           /* read a Steam Controller directly (next start) */
};
/* AIMING page removed: every row on it was a repeat of the
 * Mouse and Keyboard or Controller page. */
/* THE TWO PICKERS: each folder row that is a submenu, and its pages top to
 * bottom. A SHROW_GOSHEET row carries the page it opens in port_sheet_row_bind. */
static const s32 port_sheet_gameplay_pages[] = { PORT_SHEET_GENERAL, PORT_SHEET_HUD, PORT_SHEET_PORTOPTS };
static const s32 port_sheet_display_pages[] = { PORT_SHEET_VIDEO, PORT_SHEET_AUDIO };   /* GRAPHICS is empty */

/** The Options folder screen's rows: its own three, or a hub's pages. */
static s32 portOptionsRowCount(void)
{
    if (port_options_hub == PORT_SHEET_GAMEPLAY)
    {
        return (s32) (sizeof(port_sheet_gameplay_pages) / sizeof(port_sheet_gameplay_pages[0]));
    }
    if (port_options_hub == PORT_SHEET_DISPLAY)
    {
        return (s32) (sizeof(port_sheet_display_pages) / sizeof(port_sheet_display_pages[0]));
    }
    return PORT_OPTIONS_ROWS;
}

static s32 portOptionsRowKind(s32 r)
{
    if (port_options_hub == PORT_SHEET_GAMEPLAY)
    {
        return port_sheet_gameplay_pages[r];
    }
    if (port_options_hub == PORT_SHEET_DISPLAY)
    {
        return port_sheet_display_pages[r];
    }
    return port_options_row_kind[r];
}

/** A picker row's text: the page's name in the sheets' lowercase. */
static const char *portSheetPageLabel(s32 kind)
{
    switch (kind)
    {
        case PORT_SHEET_GENERAL:  return "General Settings\n";
        case PORT_SHEET_HUD:      return "HUD\n";
        case PORT_SHEET_PORTOPTS: return "Port Options\n";
        case PORT_SHEET_VIDEO:    return "Video\n";
        case PORT_SHEET_AUDIO:    return "Audio\n";
        case PORT_SHEET_GRAPHICS: return "Graphics\n";
        case PORT_SHEET_MOUSEKB:    return "Mouse and Keyboard\n";
        case PORT_SHEET_PAD:        return "Controller\n";
        case PORT_SHEET_CTLGENERAL: return "General Control Options\n";
        case PORT_SHEET_GYRO:       return "Gyro Aiming\n";
        case PORT_SHEET_MPCHEATS:   return "Cheats\n";
        case PORT_SHEET_HAPTICS:    return "Haptics and Lights\n";
        case PORT_SHEET_RENDERER:   return "Renderer\n";   /* Murk 2026-12-09: was "Advanced Settings" */
        case PORT_SHEET_HD:         return "HD\n";
        case PORT_SHEET_TWEAKS:     return "Tweaks\n";
        case PORT_SHEET_FIXES:      return "Fixes\n";
    }
    return "?\n";
}

/* VIDEO / AUDIO / GRAPHICS rows. Requested rows with no option behind them yet
 * (folder music, crosshair style / sway, explosion shake) are
 * left out rather than added as dead rows, and go in at the marked positions
 * once they exist. */
static const struct PortSheetRow port_sheet_rows_video[] = {
    /* the whole sheet is DEFERRED to APPLY CHANGES (portSheetDeferred).
     * widescreen, msaa, classic mode (n64_aa), mipmaps and 2d filtering moved
     * here from GRAPHICS. */
    { SHROW_OPT, "fullscreen" }, { SHROW_RES, NULL },
    /* Widescreen is on ADVANCED SETTINGS. Classic Mode has no row here
     * (Murk 2026-11-01): the CLASSIC tab sets its parts, the watch and the
     * classic_toggle key switch it. The classic keys below are still greyed
     * while it is on (portSheetRowDisabled). */
    /* FIELD OF VIEW above 3D resolution. Not a classic key, so Classic
     * Mode leaves it live (portSheetRowDisabled goes by key) */
    { SHROW_OPT, "hfov_wide" },
    { SHROW_OPT, "weapon_fov" },   /* beside Field of View; not a classic key */
    { SHROW_OPT, "low_res" },
    { SHROW_OPT, "filtering" }, { SHROW_OPT, "anisotropy" }, { SHROW_OPT, "msaa" },
    { SHROW_OPT, "filter_2d" },   /* no Mipmaps row: part of Classic Mode */
    { SHROW_OPT, "maxfps" },
    { SHROW_OPT, "vsync" },   /* back from ADVANCED SETTINGS */
    /* show_fps: on HUD. Widescreen, GPU Sync, renderer and HDR: ADVANCED
     * SETTINGS (PORT_SHEET_RENDERER). Not a classic key */
    { SHROW_GOSHEET, NULL, NULL, PORT_SHEET_HD },
    { SHROW_GOSHEET, NULL, NULL, PORT_SHEET_RENDERER },
};
/* HD: the player's own files in place of the cart's art; deferred like VIDEO. Not classic keys */
static const struct PortSheetRow port_sheet_rows_hd[] = {
    { SHROW_OPT, "hd_font" },     /* port_fonts.c */
};
/* RENDERER: deferred to APPLY CHANGES like VIDEO (portSheetDeferred) */
static const struct PortSheetRow port_sheet_rows_renderer[] = {
    { SHROW_OPT, "widescreen" },     /* from VIDEO (Murk 2026-11-01) */
    { SHROW_OPT, "gpu_sync" },       /* the CPU waits for the GPU each frame (gfx_sdl3.cpp) */
#ifdef GE_GPU
    /* SDL_GPU builds: next-start renderer and HDR */
    { SHROW_OPT, "renderer" }, { SHROW_OPT, "hdr" }, { SHROW_OPT, "hdr_paper_white" },
#endif
};
/* CLASSIC: one On/Off per part of Classic Mode, live (not deferred). A part
 * switched off is left at the player's own setting while Classic Mode is on,
 * and its VIDEO row stays editable (port_options.c portClassicOwns). */
static const struct PortSheetRow port_sheet_rows_classic[] = {
    { SHROW_OPT, "classic_res" }, { SHROW_OPT, "classic_filter" }, { SHROW_OPT, "classic_aniso" },
    { SHROW_OPT, "classic_pacing" }, { SHROW_OPT, "classic_msaa" }, { SHROW_OPT, "classic_mipmaps" },
    { SHROW_OPT, "classic_filter2d" }, { SHROW_OPT, "classic_pillars" }, { SHROW_OPT, "classic_hitches" },
    { SHROW_OPT, "classic_mono" },
    { SHROW_OPT, "classic_n64aa" }, { SHROW_OPT, "classic_composite" },
};
static const struct PortSheetRow port_sheet_rows_audio[] = {
    { SHROW_OPT, "music_volume", "Music\n" },
    /* folder music goes here */
    { SHROW_OPT, "sfx_volume", "FX\n" },
    { SHROW_OPT, "mp_death_music" },   /* MP / Co-Op only: the solo death music always plays */
    /* not one of the requested rows, but it is audio, so it lives here */
    { SHROW_OPT, "stereo_pan" },
    { SHROW_OPT, "mute_unfocused" },   /* silence while the window has no focus */
};
static const struct PortSheetRow port_sheet_rows_graphics[] = {
    /* EMPTY: FOV went to VIDEO, High Detail Models to PORT
     * OPTIONS; the page is off AUDIO VISUAL's list until it has rows */
    /* swap crosshair style, crosshair sway, explosion shake go here (gun fov is on VIDEO, beside FOV) */
    /* shadow_alpha: ini-only */
};

s32 port_sheet_rows;                          /* rows on the current sheet (0 = a placeholder page) */
s32 port_sheet_row_kind[PORT_SHEET_ROWS_MAX];
s32 port_sheet_row_opt[PORT_SHEET_ROWS_MAX];  /* port_options.c index, -1 for RES */
const char *port_sheet_row_label[PORT_SHEET_ROWS_MAX]; /* this sheet's own wording, NULL = the table's */
static s32 port_sheet_has_apply;                     /* DISPLAY: the pinned APPLY CHANGES slot */
/* 1 = the sheet's last row is the net progress lines (NETROW_PROGRESS) and it
 * would have been alone on a page of its own - a NEXT tab to a blank page, and
 * the steps out of sight while the server starts (HOST GAME on Windows: 13
 * rows, then it). It takes the last page's APPLY slot instead of a page. */
static s32 port_sheet_tail_row;
s32 port_sheet_page;                          /* 0-based */
s32 port_sheet_pages;
s32 port_sheet_highlighted = -1;              /* the SLOT under the cursor, -1 = none */
static s32 port_sheet_opt_fullscreen = -1;           /* the display-mode row's option index */
static s32 portSheetResLocked(void);   /* below: the Resolution lock as the sheet shows the mode */
/* Every row on the Video sheet is deferred: a pick is stored per row as an
 * index into its value list, drawn red, and applied by APPLY CHANGES (-1 = no
 * pick). */
static s32 port_sheet_pending[PORT_SHEET_ROWS_MAX];
/* resolution candidate, kept as a SIZE: video.c rebuilds its list when
 * the window moves, so an index picked earlier could name another mode by
 * APPLY. 0 = no pick. */
static s32 port_sheet_pending_resw;
static s32 port_sheet_pending_resh;

/** Where the picked size sits in the list NOW; -1 = no pick, or it is gone. */
static s32 portSheetPendingResIdx(void)
{
    s32 i, w, h;

    for (i = 0; port_sheet_pending_resw > 0 && i < portVideoResCount(); i++)
    {
        if (portVideoResGet(i, &w, &h) && w == port_sheet_pending_resw && h == port_sheet_pending_resh)
        {
            return i;
        }
    }
    return -1;
}

static void portSheetPendingClear(void)
{
    s32 r;

    for (r = 0; r < PORT_SHEET_ROWS_MAX; r++)
    {
        port_sheet_pending[r] = -1;
    }
    port_sheet_pending_resw = 0;
    port_sheet_pending_resh = 0;
}
/* the list */
static s32 port_sheet_list_row = -1;                 /* ROW whose list is up, -1 = none */
static s32 port_sheet_list_slot;                     /* its slot on the page */
static s32 port_sheet_list_idx;                      /* the entry under the highlight */
static s32 port_sheet_list_scroll;                   /* first visible entry */
static s32 port_sheet_list_top;                      /* screen y of the first visible entry, fixed at open */
static s32 port_sheet_list_vis;                      /* entries shown at once */
static f32 port_sheet_list_anim;                     /* 0..2: line, then open */
static s32 port_sheet_list_closing;

/* Two-column sheets lay out toggles like Rare's cheat page: slots 0..11 down
 * the left, 12..23 in a second column at x 0xDC, 24 rows a page, no APPLY slot.
 * Values are right-aligned to their column's edge because the port's labels run
 * longer than Rare's cheat names. */
static s32 port_sheet_twocol;
/* THE HEAD (Murk 2026-12-08, the SOUNDTRACK page: "push the three options across
 * the top two rows and columns, with the page number being in column 2 row 1.
 * Put a HR below that and leave that header across all pages"): the sheet's
 * first three rows sit on lines 0-1 of EVERY page - row 0 left of the page
 * number, rows 1 and 2 side by side - above a rule; the other rows page under
 * it, PORT_SHEET_HEAD_BODY to a page. 0 = no head. */
static s32 port_sheet_head;
#define PORT_SHEET_HEAD_LINES 2
#define PORT_SHEET_HEAD_GAP   5   /* the rule's room */
#define PORT_SHEET_HEAD_BODY  (2 * (PORT_SHEET_TWOCOL_ROWS - PORT_SHEET_HEAD_LINES))
static s32 port_sheet_twocol_split = 12; /* rows in the left column (an SHROW_COLBREAK sets it) */


/** 1 = the help box is on ([display] setting_help) */
static s32 portSheetHelpOn(void)
{
    static s32 opt = -2;

    if (opt == -2)
    {
        opt = portOptFind("setting_help");
    }
    return opt >= 0 && portOptGet(opt) != 0;
}

/** The row pitch: Rare's, or less on a page whose rows would pass y 293 or reach the help box. */
static s32 portSheetPitch(void)
{
    const s32 y0 = (port_sheet_twocol ? PORT_SHEET_TWOCOL_Y0 : PORT_SHEET_ROW_Y0) + (port_sheet_head ? PORT_SHEET_HEAD_GAP : 0);
    const s32 nslots = port_sheet_twocol ? 2 * PORT_SHEET_TWOCOL_ROWS : PORT_SHEET_SLOTS;
    s32 last = 0;
    s32 slot;
    s32 p;

    for (slot = 0; slot < nslots; slot++)
    {
        const s32 line = port_sheet_twocol ? slot % PORT_SHEET_TWOCOL_ROWS : slot;

        if (line > last && portSheetSlotRow(slot) != -2)
        {
            last = line;
        }
    }
    if (!portSheetHelpOn())
    {   /* thirteen rows and APPLY: close up to end on Rare's last line */
        return (last == 0 || y0 + last * PORT_SHEET_ROW_PITCH <= PORT_SHEET_LAST_Y) ? PORT_SHEET_ROW_PITCH
                                                                                   : (PORT_SHEET_LAST_Y - y0) / last;
    }
    if (last == 0 || y0 + last * PORT_SHEET_ROW_PITCH + 0xE < PORT_SHEET_HELP_Y0 - 2)
    {
        return PORT_SHEET_ROW_PITCH;
    }
    p = (PORT_SHEET_HELP_Y0 - 2 - 0xE - y0) / last;
    return (p < PORT_SHEET_HELP_PITCH_MIN) ? PORT_SHEET_HELP_PITCH_MIN : p;
}

s32 portSheetSlotY(s32 slot)
{
    if (port_sheet_head)
    {   /* the rule's room under the head's lines */
        const s32 line = slot % PORT_SHEET_TWOCOL_ROWS;

        return PORT_SHEET_TWOCOL_Y0 + line * portSheetPitch() + ((line >= PORT_SHEET_HEAD_LINES) ? PORT_SHEET_HEAD_GAP : 0);
    }
    return port_sheet_twocol ? PORT_SHEET_TWOCOL_Y0 + (slot % PORT_SHEET_TWOCOL_ROWS) * portSheetPitch()
                             : PORT_SHEET_ROW_Y0 + slot * portSheetPitch();
}

/** the slot's label x */
static s32 portSheetSlotLabelX(s32 slot)
{
    if (port_sheet_twocol)
    {
        return (slot >= PORT_SHEET_TWOCOL_ROWS) ? PORT_SHEET_COL2_LABEL_X : PORT_SHEET_COL1_LABEL_X;
    }
    return PORT_SHEET_LABEL_X;
}

/** how many slots a page has: 14 (13 rows + APPLY), or 28 in two columns */
static s32 portSheetSlotCount(void)
{
    return port_sheet_twocol ? 2 * PORT_SHEET_TWOCOL_ROWS : PORT_SHEET_SLOTS;
}

/** rows a page holds */
static s32 portSheetPageCap(void)
{
    if (port_sheet_head)
    {
        return PORT_SHEET_HEAD_BODY;   /* (the head's rows are on every page: see port_sheet_pages) */
    }
    return port_sheet_twocol ? 2 * PORT_SHEET_TWOCOL_ROWS : PORT_SHEET_PAGE_ROWS;
}

/** 1 = the cursor at (cx, cy) is in this slot's band - and, in two columns, its column */
static s32 portSheetSlotHit(s32 slot, s32 cx, s32 cy)
{
    const s32 sy = portSheetSlotY(slot);

    if (cy < sy - 1 || cy >= sy - 1 + portSheetPitch())
    {
        return FALSE;
    }
    if (port_sheet_twocol)
    {
        return (slot >= PORT_SHEET_TWOCOL_ROWS) == (cx >= PORT_SHEET_COL2_LABEL_X - 4);
    }
    return TRUE;
}

/** rows on the current page (slots 0..n-1) */
static s32 portSheetPageRows(void)
{
    s32 n = port_sheet_rows - port_sheet_page * portSheetPageCap();

    if (n > portSheetPageCap()) n = portSheetPageCap();
    if (n < 0) n = 0;
    return n;
}

/** slot -> row index; -1 = the APPLY slot; -2 = an empty slot */
s32 portSheetSlotRow(s32 slot)
{
    if (slot == PORT_SHEET_APPLY_SLOT && !port_sheet_twocol)
    {
        if (port_sheet_tail_row && port_sheet_page == port_sheet_pages - 1)
        {
            return port_sheet_rows - 1;   /* the progress lines, under a full last page */
        }
        return port_sheet_has_apply ? -1 : -2;
    }
    if (port_sheet_head)
    {   /* THE HEAD (port_sheet_head) on lines 0-1, the page's own rows under it */
        const s32 col = slot / PORT_SHEET_TWOCOL_ROWS;
        const s32 line = slot % PORT_SHEET_TWOCOL_ROWS;
        s32 row;

        if (slot < 0 || slot >= 2 * PORT_SHEET_TWOCOL_ROWS)
        {
            return -2;
        }
        if (line < PORT_SHEET_HEAD_LINES)
        {
            return (line == 0) ? (col == 0 ? 0 : -2) : 1 + col;   /* (line 0's right half: the page number) */
        }
        row = port_sheet_head + port_sheet_page * PORT_SHEET_HEAD_BODY
            + col * (PORT_SHEET_TWOCOL_ROWS - PORT_SHEET_HEAD_LINES) + (line - PORT_SHEET_HEAD_LINES);
        return (row < port_sheet_rows) ? row : -2;
    }
    if (port_sheet_twocol && port_sheet_page == 0)
    {   /* the left column holds the rows before the break, the right the rest */
        const s32 split = (port_sheet_twocol_split < PORT_SHEET_TWOCOL_ROWS) ? port_sheet_twocol_split : PORT_SHEET_TWOCOL_ROWS;
        const s32 row = (slot < PORT_SHEET_TWOCOL_ROWS) ? ((slot < split) ? slot : -2)
                                                       : split + (slot - PORT_SHEET_TWOCOL_ROWS);

        return (slot >= 0 && slot < 2 * PORT_SHEET_TWOCOL_ROWS && row >= 0 && row < port_sheet_rows) ? row : -2;
    }
    if (slot < 0 || slot >= portSheetPageRows())
    {
        return -2;
    }
    return port_sheet_page * portSheetPageCap() + slot;
}


/** 1 = nothing on this slot takes the cursor: no row, or a text line (SHROW_DEVNAME) */
static s32 portSheetSlotInert(s32 slot)
{
    const s32 row = portSheetSlotRow(slot);

    return row == -2 || (row >= 0 && (port_sheet_row_kind[row] == SHROW_DEVNAME
                                      || port_sheet_row_kind[row] == SHROW_HEADING));
}


/** text as is when it fits in maxw, else cut at a character with "..." on (a static copy) */
const char *portSheetFitText(const char *text, s32 maxw)
{
    static char out[64];
    s32 h = 0, w = 0;
    s32 n;

    textMeasure(&h, &w, (char *) text, ptrFontZurichBoldChars, ptrFontZurichBold, 0);
    if (w <= maxw)
    {
        return text;
    }
    for (n = (s32) strlen(text); n > 0; n--)
    {
        if (text[n - 1] == '\n')
        {
            continue;
        }
        snprintf(out, sizeof(out), "%.*s...\n", (int) ((n < (s32) sizeof(out) - 5) ? n : (s32) sizeof(out) - 5), text);
        textMeasure(&h, &w, out, ptrFontZurichBoldChars, ptrFontZurichBold, 0);
        if (w <= maxw)
        {
            return out;
        }
    }
    return text;
}

/** Build the sheet's row list from its key table; unknown keys are skipped (and named on stderr). */
s32 port_sheet_row_bind[PORT_SHEET_ROWS_MAX]; /* SHROW_BIND: index into the shared list */

static void portSheetClassicPreset(void);
/* The Cheats page (PORT_SHEET_MPCHEATS) is drawn and driven as Rare's solo
 * cheat menu, not as a sheet: its tick and draw sit with menu15's, below. */
s32 port_mpcheat_tab;        /* 1 = the PORT list (menu_mpcheats.c), 0 = Rare's */
s32 port_mpcheat_hl = -1;    /* the row under the cursor, -1 = none */

/** Go one level IN, remembering where from. */
/** the page this chain of pages started from (ONLINE for any page under it) */
s32 portSheetRootKind(void)
{
    return (port_sheet_depth > 0) ? port_sheet_parent[0] : port_sheet_kind;
}

/** player p's control pages, as a page under this one (online PLAYER OPTIONS' Controls) */
void portSheetOpenPlayer(s32 p)
{
    port_sheet_player = p;
    portSheetOpen(PORT_SHEET_PLAYER);
}

void portSheetOpen(s32 kind)
{
    if (port_sheet_depth < PORT_SHEET_DEPTH_MAX)
    {
        port_sheet_parent[port_sheet_depth] = port_sheet_kind;
        port_sheet_depth++;
    }
    port_sheet_kind = kind;
    portSheetBuild(kind);
}

/** 1 = went one level OUT. 0 = this sheet came from the folder, so leave. */
s32 portSheetUp(void)
{
    if (port_sheet_depth <= 0)
    {
        return 0;
    }
    port_sheet_depth--;
    port_sheet_kind = port_sheet_parent[port_sheet_depth];
    /* a picked-but-not-applied display mode or resolution belongs to the page
     * being left; portSheetLeave has always thrown it away, and VIDEO now backs
     * out through here instead */
    portSheetPendingClear();
    portSheetBuild(port_sheet_kind);
    return 1;
}

void portSheetBuild(s32 kind)
{
    const struct PortSheetRow *src = NULL;
    s32 n = 0;
    s32 i;

    port_sheet_rows = 0;
    port_sheet_has_apply = (kind == PORT_SHEET_VIDEO || kind == PORT_SHEET_RENDERER || kind == PORT_SHEET_HD);
    port_sheet_twocol = (kind == PORT_SHEET_MPOPTS || kind == PORT_SHEET_SOUNDTRACK || kind == PORT_SHEET_MPRANDOM);   /* all toggles, the cheat page's two columns; the track list (Murk 2026-12-08) */
    port_sheet_opt_fullscreen = portOptFind("fullscreen");
    if (kind == PORT_SHEET_GENERAL)  { src = port_sheet_rows_general;  n = sizeof(port_sheet_rows_general)  / sizeof(port_sheet_rows_general[0]);  }
    if (kind == PORT_SHEET_HUD)      { src = port_sheet_rows_hud;      n = sizeof(port_sheet_rows_hud)      / sizeof(port_sheet_rows_hud[0]);      }
    if (kind == PORT_SHEET_PORTOPTS) { src = port_sheet_rows_portopts; n = sizeof(port_sheet_rows_portopts) / sizeof(port_sheet_rows_portopts[0]); }
    if (kind == PORT_SHEET_MPOPTS)   { src = port_sheet_rows_mpopts;   n = sizeof(port_sheet_rows_mpopts)   / sizeof(port_sheet_rows_mpopts[0]);   }
    if (kind == PORT_SHEET_MOUSEKB)    { src = port_sheet_rows_mousekb;    n = sizeof(port_sheet_rows_mousekb)    / sizeof(port_sheet_rows_mousekb[0]);    }
    if (kind == PORT_SHEET_PAD)        { src = port_sheet_rows_pad;        n = sizeof(port_sheet_rows_pad)        / sizeof(port_sheet_rows_pad[0]);        }
    if (kind == PORT_SHEET_CTLGENERAL) { src = port_sheet_rows_ctlgeneral; n = sizeof(port_sheet_rows_ctlgeneral) / sizeof(port_sheet_rows_ctlgeneral[0]); }
    if (kind == PORT_SHEET_GYRO)       { src = port_sheet_rows_gyro;       n = sizeof(port_sheet_rows_gyro)       / sizeof(port_sheet_rows_gyro[0]);       }
    if (kind == PORT_SHEET_MPCHEATS)   { src = port_sheet_rows_mpcheats;   n = sizeof(port_sheet_rows_mpcheats)   / sizeof(port_sheet_rows_mpcheats[0]);   }
    if (kind == PORT_SHEET_HAPTICS)    { src = port_sheet_rows_haptics;    n = sizeof(port_sheet_rows_haptics)    / sizeof(port_sheet_rows_haptics[0]);    }
    if (kind == PORT_SHEET_PLAYER)   { src = port_sheet_rows_player;   n = sizeof(port_sheet_rows_player)   / sizeof(port_sheet_rows_player[0]);   }
    if (kind == PORT_SHEET_VIDEO)    { src = port_sheet_rows_video;    n = sizeof(port_sheet_rows_video)    / sizeof(port_sheet_rows_video[0]);    }
    if (kind == PORT_SHEET_RENDERER) { src = port_sheet_rows_renderer; n = sizeof(port_sheet_rows_renderer) / sizeof(port_sheet_rows_renderer[0]); }
    if (kind == PORT_SHEET_HD)       { src = port_sheet_rows_hd;       n = sizeof(port_sheet_rows_hd)       / sizeof(port_sheet_rows_hd[0]);       }
    if (kind == PORT_SHEET_TWEAKS)   { src = port_sheet_rows_tweaks;   n = sizeof(port_sheet_rows_tweaks)   / sizeof(port_sheet_rows_tweaks[0]);   }
    if (kind == PORT_SHEET_FIXES)    { src = port_sheet_rows_fixes;    n = sizeof(port_sheet_rows_fixes)    / sizeof(port_sheet_rows_fixes[0]);    }
    if (kind == PORT_SHEET_CLASSIC)  { src = port_sheet_rows_classic;  n = sizeof(port_sheet_rows_classic)  / sizeof(port_sheet_rows_classic[0]);  }
    if (kind == PORT_SHEET_AUDIO)    { src = port_sheet_rows_audio;    n = sizeof(port_sheet_rows_audio)    / sizeof(port_sheet_rows_audio[0]);    }
    if (kind == PORT_SHEET_GRAPHICS) { src = port_sheet_rows_graphics; n = sizeof(port_sheet_rows_graphics) / sizeof(port_sheet_rows_graphics[0]); }
    port_sheet_twocol_split = PORT_SHEET_TWOCOL_ROWS;
    if (kind == PORT_SHEET_MPCHEATS)
    {   /* the Cheats page opens at the top of its list */
        port_mpcheat_tab = (getenv("GE_CHEATTAB") != NULL);   /* GE_CHEATTAB=1 (harness): open on the PORT list, for a capture */
        port_mpcheat_hl = -1;
    }
    for (i = 0; i < n && port_sheet_rows < PORT_SHEET_ROWS_MAX; i++)
    {
        if (src[i].kind == SHROW_COLBREAK)
        {
            port_sheet_twocol_split = port_sheet_rows;
            continue;
        }
        s32 opt = -1;

        if (src[i].kind == SHROW_CTRLSTYLE && !portBindModeCanN64(port_sheet_bind_dev))
        {   /* device 0 has no style of its own (it follows slot 0); for a
             * pad the row stays and is greyed in port mode instead */
            continue;
        }
        if (src[i].kind == SHROW_BINDMODE && !portBindModeCanN64(port_sheet_bind_dev))
        {   /* device 0's mode is player 1's slot's; the row changed nothing */
            continue;
        }
        if (src[i].kind == SHROW_OPT && src[i].key != NULL
            && (strcmp(src[i].key, "pad1_gadget_switch") == 0 || strcmp(src[i].key, "pad1_lr_classic") == 0)
            && !portBindModeIsN64(port_sheet_bind_dev))
        {   /* B then Z exists for a real N64 pad; in port mode next_inventory
             * is bindable and the Pro layouts have no B. L+R Classic Mode the
             * same: a port-mode pad binds classic_toggle instead */
            continue;
        }
        if ((src[i].kind == SHROW_LAYOUT || src[i].kind == SHROW_SAVELAYOUT
             || src[i].kind == SHROW_DELLAYOUT || src[i].kind == SHROW_MANAGELAYOUT)
            && port_sheet_bind_dev == 0)
        {   /* layouts are a PAD's; the keyboard (device 0) has none, and now
             * that these rows follow the page's device they would do nothing */
            continue;
        }
        if (src[i].kind == SHROW_GOSHEET
            && ((src[i].page == PORT_SHEET_MOUSEKB && port_sheet_bind_dev != 0)
                || (src[i].page == PORT_SHEET_PAD && port_sheet_bind_dev == 0)))
        {   /* the device's own page only: no Controller
             * page under the keyboard, no Mouse and Keyboard under a pad */
            continue;
        }
        if (src[i].kind == SHROW_GOSHEET && (src[i].page == PORT_SHEET_GYRO || src[i].page == PORT_SHEET_HAPTICS)
            && port_sheet_bind_dev == 0)
        {   /* a pad's pages; listed for every pad, and rows its pad cannot use
             * are dimmed there (portSheetRowDisabled), so they can be found */
            continue;
        }
        if (src[i].kind == SHROW_OPT && kind == PORT_SHEET_MPOPTS && src[i].key != NULL
            && strcmp(src[i].key, "mpcheat_fix_body_height") == 0 && portCoopActive())
        {   /* Body Height Fix: Co-Op plays the Fixes page's (port_mpcheats.c portFixBodyHeight) */
            continue;
        }
        if (src[i].kind == SHROW_OPT)   /* the other kinds carry no ini key here */
        {
            if (port_sheet_bind_dev != 0 && src[i].key != NULL && strncmp(src[i].key, "pad1_", 5) == 0)
            {   /* PER-PAD ROWS: the table names pad1; a pad's page edits ITS
                 * slot's key (padN_gadget_switch is per device - the same rule
                 * as PORT_SHEET_LAYOUT_DEV). No slot behind the device = no
                 * row, never pad 1. */
                char padKey[32];

                if (!portInputDeviceIniKey(port_sheet_bind_dev, src[i].key + 5, padKey, (s32) sizeof(padKey)))
                {
                    continue;
                }
                if (!portInputDeviceFeature(port_sheet_bind_dev, src[i].key + 5)
                    && kind != PORT_SHEET_GYRO && kind != PORT_SHEET_HAPTICS)
                {   /* a light, trigger or touchpad row for a pad without one;
                     * the Gyro and Haptics pages keep it, dimmed */
                    continue;
                }
                opt = portOptFind(padKey);
            }
            else
            {
                opt = portOptFind(src[i].key);
            }
            if (opt < 0)
            {
                fprintf(stderr, "ge: options sheet: no such key '%s', row skipped\n", src[i].key);
                continue;
            }
        }
        port_sheet_row_kind[port_sheet_rows] = src[i].kind;
        port_sheet_row_opt[port_sheet_rows] = opt;
        port_sheet_row_label[port_sheet_rows] = src[i].label;
        port_sheet_row_bind[port_sheet_rows] = (src[i].kind == SHROW_GOSHEET
                                                ) ? src[i].page : -1;
        port_sheet_rows++;
    }
    if (kind == PORT_SHEET_CONTROL)
    {   /* just the four players */
        s32 k;

        for (k = 0; k < 4 && port_sheet_rows < PORT_SHEET_ROWS_MAX; k++)
        {
            port_sheet_row_kind[port_sheet_rows] = SHROW_PLAYERPICK;
            port_sheet_row_opt[port_sheet_rows] = -1;
            port_sheet_row_bind[port_sheet_rows] = k;
            port_sheet_rows++;
            if (port_sheet_rows < PORT_SHEET_ROWS_MAX)
            {   /* the player's device on the line under the name */
                port_sheet_row_kind[port_sheet_rows] = SHROW_DEVNAME;
                port_sheet_row_opt[port_sheet_rows] = -1;
                port_sheet_row_bind[port_sheet_rows] = k;
                port_sheet_rows++;
            }
        }
    }
    if (kind == PORT_SHEET_DISPLAY || kind == PORT_SHEET_GAMEPLAY)
    {   /* a picker: just its pages */
        const s32 *pages = (kind == PORT_SHEET_DISPLAY) ? port_sheet_display_pages : port_sheet_gameplay_pages;
        const s32 np = (kind == PORT_SHEET_DISPLAY)
                     ? (s32) (sizeof(port_sheet_display_pages) / sizeof(port_sheet_display_pages[0]))
                     : (s32) (sizeof(port_sheet_gameplay_pages) / sizeof(port_sheet_gameplay_pages[0]));
        s32 k;

        for (k = 0; k < np && port_sheet_rows < PORT_SHEET_ROWS_MAX; k++)
        {
            port_sheet_row_kind[port_sheet_rows] = SHROW_GOSHEET;
            port_sheet_row_opt[port_sheet_rows] = -1;
            port_sheet_row_bind[port_sheet_rows] = pages[k];
            port_sheet_rows++;
        }
    }
    if (kind == PORT_SHEET_BINDS)
    {   /* the bind list, rebuilt every time because its LENGTH follows the
         * device and the Port / N64 mode */
        /* A RAPHNET gets this page for its CONTROL STYLE alone:
         * it cannot be rebound and has no layouts, but the style row is the
         * one place its raphnet<chan>_style (Auto, 1.x, 2.x P1 / P2) is set */
        const s32 raph = portInputDeviceIsRaphnet(port_sheet_bind_dev);
        const s32 nb = raph ? 0 : portBindCount(port_sheet_bind_dev);
        s32 k;

        if (port_sheet_rows < PORT_SHEET_ROWS_MAX && !raph)
        {   /* RESET TO DEFAULT is the first bind row, pushing everything down */
            port_sheet_row_kind[port_sheet_rows] = SHROW_RESETBINDS;
            port_sheet_row_opt[port_sheet_rows] = -1;
            port_sheet_row_bind[port_sheet_rows] = -1;
            port_sheet_rows++;
        }
        if (port_sheet_rows < PORT_SHEET_ROWS_MAX && portBindModeCanN64(port_sheet_bind_dev) && !raph)
        {   /* not for device 0: the keyboard follows player 1's slot */
            port_sheet_row_kind[port_sheet_rows] = SHROW_BINDMODE;
            port_sheet_row_opt[port_sheet_rows] = -1;
            port_sheet_row_bind[port_sheet_rows] = -1;
            port_sheet_rows++;
        }
        if (port_sheet_bind_dev != 0 && !raph)
        {   /* THE PAD'S CONFIG, here rather than on the player page:
             * "bind config" is the layout row renamed, showing
             * the loaded one; "manage config" pops save / delete / cancel */
            if (port_sheet_rows < PORT_SHEET_ROWS_MAX)
            {
                port_sheet_row_kind[port_sheet_rows] = SHROW_LAYOUT;
                port_sheet_row_opt[port_sheet_rows] = -1;
                port_sheet_row_bind[port_sheet_rows] = -1;
                port_sheet_rows++;
            }
            if (port_sheet_rows < PORT_SHEET_ROWS_MAX)
            {
                port_sheet_row_kind[port_sheet_rows] = SHROW_MANAGELAYOUT;
                port_sheet_row_opt[port_sheet_rows] = -1;
                port_sheet_row_bind[port_sheet_rows] = -1;
                port_sheet_rows++;
            }
        }
        if (port_sheet_rows < PORT_SHEET_ROWS_MAX && portBindModeCanN64(port_sheet_bind_dev))
        {   /* ALWAYS THERE for a pad, greyed out in port mode so the menu
             * doesn't shift up and down a line - portSheetRowDisabled */
            port_sheet_row_kind[port_sheet_rows] = SHROW_CTRLSTYLE;
            port_sheet_row_opt[port_sheet_rows] = -1;
            port_sheet_row_bind[port_sheet_rows] = -1;
            port_sheet_rows++;
        }
        for (k = 0; k < nb && port_sheet_rows < PORT_SHEET_ROWS_MAX; k++)
        {
            port_sheet_row_kind[port_sheet_rows] = SHROW_BIND;
            port_sheet_row_opt[port_sheet_rows] = -1;
            port_sheet_row_bind[port_sheet_rows] = k;
            port_sheet_rows++;
        }
    }
    if (kind == PORT_SHEET_SOUNDTRACK)
    {   /* the mode, the two pool buttons, then every track of the set a deathmatch plays */
        extern void portSoundtrackLogList(void);
        s32 k;

        portSoundtrackLogList();

        for (k = -3; k <= portSoundtrackTracks() && port_sheet_rows < PORT_SHEET_ROWS_MAX - 1; k++)
        {
            extern s32 portSoundtrackOrderNth(s32 n);   /* port_soundtrack.c: the tracks in the list's order */
            const s32 track = (k > 0) ? portSoundtrackOrderNth(k - 1) : 0;

            if (k == 0)
            {
                continue;
            }
            if (k > 0 && track == 0)
            {
                break;
            }
            port_sheet_row_kind[port_sheet_rows] = SHROW_SOUNDTRACK;
            port_sheet_row_opt[port_sheet_rows] = -1;
            port_sheet_row_label[port_sheet_rows] = NULL;
            port_sheet_row_bind[port_sheet_rows] = (k < 0) ? -4 - k : track;   /* -1 mode, -2 Select All, -3 Randomize */
            port_sheet_rows++;
        }
    }
    if (kind == PORT_SHEET_MPRANDOM)
    {   /* Mirror, Select All, then every arena of the grid (front.c) */
        s32 k;

        for (k = -3; k <= portMpRandRows() && port_sheet_rows < PORT_SHEET_ROWS_MAX; k++)
        {
            if (k == 0 || k == -2)   /* -2: no such switch */
            {
                continue;
            }
            port_sheet_row_kind[port_sheet_rows] = SHROW_SOUNDTRACK;   /* the same kind of row: a toggle a page serves */
            port_sheet_row_opt[port_sheet_rows] = -1;
            port_sheet_row_label[port_sheet_rows] = NULL;
            port_sheet_row_bind[port_sheet_rows] = (k < 0) ? -4 - k : portMpRandRowAt(k);   /* -1 Mirror, -2 Tweaked, -3 Select All; arenas in the grid's order */
            port_sheet_rows++;
        }
    }
    port_sheet_head = ((kind == PORT_SHEET_SOUNDTRACK || kind == PORT_SHEET_MPRANDOM) && port_sheet_rows >= 3) ? 3 : 0;
    port_sheet_tail_row = 0;
    port_sheet_pages = (port_sheet_rows - port_sheet_head - port_sheet_tail_row + portSheetPageCap() - 1) / portSheetPageCap();
    if (port_sheet_pages < 1) port_sheet_pages = 1;
    port_sheet_page = 0;
    { /* GE_SHEETPAGE=n: open on that page, so a capture can photograph a row
       * that is four pages in without driving the NEXT tab there. Never set
       * in midas.ini. */
        const char *e = getenv("GE_SHEETPAGE");

        if (e != NULL && e[0] >= '0' && e[0] <= '9')
        {
            port_sheet_page = e[0] - '0';
            if (port_sheet_page >= port_sheet_pages)
            {
                port_sheet_page = port_sheet_pages - 1;
            }
        }
    }
    if (kind == PORT_SHEET_VIDEO)
    {   /* Classic Mode is on but its locked rows are not at the forced values
         * (an older or hand-edited ini). Re-pick the preset as pending so APPLY
         * CHANGES lands it; rows already correct get no pick. */

        if (portOptFind("n64_aa") >= 0 && portOptGet(portOptFind("n64_aa")) != 0)
        {
            portSheetClassicPreset();
        }
    }
}

/** The active layout's index if the player made it, else -1 (nothing to delete). */
static s32 portSheetDelLayoutIdx(void)
{
    const char *active = portInputLayoutActive(PORT_SHEET_LAYOUT_DEV);
    s32 i;

    for (i = 0; active != NULL && active[0] != '\0' && i < portInputLayoutCount(); i++)
    {
        if (strcmp(portInputLayoutName(i), active) == 0)
        {
            return portInputLayoutIsUser(i) ? i : -1;
        }
    }
    return -1;
}

/* Which layout the open question is about. The list can move under a dialog
 * - a save on another frame reorders it - so the answer acts on the index
 * that was asked about, not on whatever is active when it is answered. */
static s32 port_sheet_del_idx = -1;
static s32 port_sheet_reset_open;   /* the dialog up is Reset to Default's */
/* Reset All on the Port Options page: 1 = the first question is up, 2 = the
 * second ("Are you sure?"); only a second Yes resets. */
static s32 port_sheet_resetall_step;
/* the open dialog is the "manage config" popup (save / delete / cancel),
 * not a plain yes/no; its answer is read by index */
static s32 port_sheet_manage_open = FALSE;
/* a device assign just finished: ignore confirms until the answering
 * control is released (see interface_menu1C_portsheet) */
static s32 port_sheet_swallow_press = FALSE;



/** How many entries the row's list has: 0 = the row steps instead. */
static s32 portSheetListCount(s32 row)
{
    s32 n = 0;

    if (row < 0 || row >= port_sheet_rows)
    {
        return 0;
    }
    if (port_sheet_row_kind[row] == SHROW_SOUNDTRACK)
    {
        return 0;   /* A / left / right step it in place */
    }
    if (port_sheet_row_kind[row] == SHROW_SAVELAYOUT)
    {
        return 0;   /* not a list: A opens the keyboard */
    }
    if (port_sheet_row_kind[row] == SHROW_DELLAYOUT || port_sheet_row_kind[row] == SHROW_MANAGELAYOUT)
    {
        return 0;   /* not a list: A asks the question */
    }
    if (port_sheet_row_kind[row] == SHROW_BIND
        || port_sheet_row_kind[row] == SHROW_BINDDEV
        || port_sheet_row_kind[row] == SHROW_BINDMODE
        || port_sheet_row_kind[row] == SHROW_CTRLSTYLE
        || port_sheet_row_kind[row] == SHROW_PLAYERPICK
        || port_sheet_row_kind[row] == SHROW_GOBINDS
        || port_sheet_row_kind[row] == SHROW_GOSHEET
        || port_sheet_row_kind[row] == SHROW_DEVNAME || port_sheet_row_kind[row] == SHROW_HEADING
        || port_sheet_row_kind[row] == SHROW_RESETBINDS)
    {
        return 0;   /* A arms a capture / steps the device / opens a page */
    }
    if (port_sheet_row_kind[row] == SHROW_LAYOUT)
    {   /* a layout is only ever PICKED from the list (portSheetStep
         * never steps one), so any count lists - 1, 2 or past the cap */
        return portInputLayoutCount();
    }
    else if (port_sheet_row_kind[row] == SHROW_XHAIR)
    {
        n = PORT_XHAIR_COUNT;
    }
    else if (port_sheet_row_kind[row] == SHROW_RES)
    {
        n = portSheetResLocked() ? 0 : portVideoResCount();
    }
    else
    {
        if (portOptIsRanged(port_sheet_row_opt[row])
            && (port_sheet_kind == PORT_SHEET_MPOPTS || port_sheet_kind == PORT_SHEET_MPCHEATS))
        {   /* Multiplayer's sheets keep the locked edit for a number on a scale */
            return 0;
        }
        /* Every other sheet picks a number from a drop-down too (Murk
         * 2026-11-01), so A opens the list and the locked edit is not used */
        n = portOptValueCount(port_sheet_row_opt[row]);
    }
    return (n > 2 && n <= PORT_SHEET_LIST_MAX) ? n : 0;
}

static const char *portSheetResText(s32 i)
{
    static char text[24];
    s32 w = 0, h = 0;

    if (i < 0 || !portVideoResGet(i, &w, &h))
    {
        return "?\n";
    }
    sprintf(text, "%dx%d\n", (int) w, (int) h);
    return text;
}

static const char *portSheetListTextAt(s32 row, s32 i)
{
    if (port_sheet_row_kind[row] == SHROW_LAYOUT)
    {
        static char text[72];

        sprintf(text, "%s%s\n", portInputLayoutName(i), portInputLayoutIsUser(i) ? " *" : "");
        return text;
    }
    if (port_sheet_row_kind[row] == SHROW_XHAIR)
    {
        return (i >= 0 && i < PORT_XHAIR_COUNT) ? port_xhair_name[i] : "?\n";
    }
    if (port_sheet_row_kind[row] == SHROW_RES)
    {
        return portSheetResText(i);
    }
    return portOptValueTextAt(port_sheet_row_opt[row], i);
}

/** The entry in use (the applied one, not a pending pick); -1 = off-list. */
static s32 portSheetListLive(s32 row)
{
    if (port_sheet_row_kind[row] == SHROW_LAYOUT)
    {
        const char *active = portInputLayoutActive(PORT_SHEET_LAYOUT_DEV);
        s32 i;

        for (i = 0; active[0] != '\0' && i < portInputLayoutCount(); i++)
        {
            if (strcmp(portInputLayoutName(i), active) == 0)
            {
                return i;
            }
        }
        {   /* nobody has chosen: the pad is on whatever matched first - name
             * THAT one, not the list's first entry (else NSO N64 (BT) lit for
             * an Xbox pad); -1 when nothing matches */
            return portInputLayoutInUse(PORT_SHEET_LAYOUT_DEV);
        }
    }
    if (port_sheet_row_kind[row] == SHROW_XHAIR)
    {   /* -1 = a hex the list has no name for: the row reads "custom" */
        const s32 rgb = portCrosshairColor();
        s32 i;

        if (rgb == 0xFF0000)
        {
            return 0;   /* an older ini's "red": the same texels as default now */
        }
        for (i = 0; i < PORT_XHAIR_COUNT; i++)
        {
            if (port_xhair_rgb[i] == rgb)
            {
                return i;
            }
        }
        return -1;
    }
    if (port_sheet_row_kind[row] == SHROW_RES)
    {
        return portVideoResCurrent();
    }
    return portOptValueIndex(port_sheet_row_opt[row]);
}

/** Deferred = remembered until APPLY CHANGES: every row on the VIDEO sheet. */
static s32 portSheetDeferred(s32 row)
{
    return row >= 0 && row < port_sheet_rows
        && (port_sheet_row_kind[row] == SHROW_RES
            || (port_sheet_row_kind[row] == SHROW_OPT
                && (port_sheet_kind == PORT_SHEET_VIDEO || port_sheet_kind == PORT_SHEET_RENDERER || port_sheet_kind == PORT_SHEET_HD)));
}

/** The row's pending pick, or -1. */
static s32 portSheetPending(s32 row)
{
    if (row < 0 || row >= port_sheet_rows)
    {
        return -1;
    }
    if (port_sheet_row_kind[row] == SHROW_RES)
    {
        return portSheetPendingResIdx();
    }
    if (portSheetDeferred(row))
    {
        return port_sheet_pending[row];
    }
    return -1;
}

static s32 portSheetAnyPending(void)
{
    s32 r;

    if (portSheetPendingResIdx() >= 0)
    {
        return TRUE;
    }
    for (r = 0; r < port_sheet_rows; r++)
    {
        if (port_sheet_pending[r] >= 0)
        {
            return TRUE;
        }
    }
    return FALSE;
}

/* Classic Mode (the n64_aa key): turning it ON also picks hardware 3D
 * resolution, 3-point filtering, 8x anisotropy and hardware max fps as pending
 * picks for APPLY CHANGES to land together; turning it OFF only turns off the
 * AA here. */
static void portSheetPendSetKey(const char *key, s32 value)
{
    const s32 opt = portOptFind(key);
    s32 r;

    for (r = 0; opt >= 0 && r < port_sheet_rows; r++)
    {
        if (port_sheet_row_kind[r] == SHROW_OPT && port_sheet_row_opt[r] == opt)
        {
            const s32 idx = portOptIndexOfValue(opt, value);

            port_sheet_pending[r] = (idx < 0 || idx == portOptValueIndex(opt)) ? -1 : idx;
            return;
        }
    }
}

/* What classic mode owns, and the value it forces on each: port_options.c
 * ("classic mode"), ONE table shared with the watch, which sets them live
 * where this sheet pends them. PORT_SHEET_CLASSIC_KEYS only sizes the local
 * buffers; the count that is walked is portClassicCount(). */
extern s32         portClassicCount(void);
extern const char *portClassicKey(s32 i);
extern s32         portClassicVal(s32 i);
extern s32         portClassicOwns(const char *key);
extern s32         portClassicPartOn(s32 i);
#define PORT_SHEET_CLASSIC_KEYS 16

static void portSheetClassicPreset(void)
{
    s32 i;

    for (i = 0; i < portClassicCount(); i++)
    {
        if (portClassicPartOn(i))   /* a part switched off on the CLASSIC sheet is not forced */
        {
            portSheetPendSetKey(portClassicKey(i), portClassicVal(i));
        }
    }
}

/** Is classic mode ON as this sheet shows it - the pending pick if there is one, else live? */
static s32 portSheetClassicShownOn(void)
{
    const s32 aa = portOptFind("n64_aa");
    s32 r;

    if (aa < 0 || port_sheet_kind != PORT_SHEET_VIDEO)
    {
        return FALSE;
    }
    for (r = 0; r < port_sheet_rows; r++)
    {
        if (port_sheet_row_kind[r] == SHROW_OPT && port_sheet_row_opt[r] == aa && port_sheet_pending[r] >= 0)
        {
            return port_sheet_pending[r] == 1;
        }
    }
    return portOptGet(aa) != 0;
}

/** The display mode as this sheet shows it - the pending pick if there is one, else
 * live (0 windowed, 1 borderless, 2 fullscreen; the row's index is its value). */
static s32 portSheetDisplayModeShown(void)
{
    s32 r;

    if (port_sheet_opt_fullscreen < 0)
    {
        return -1;
    }
    for (r = 0; r < port_sheet_rows; r++)
    {
        if (port_sheet_row_kind[r] == SHROW_OPT && port_sheet_row_opt[r] == port_sheet_opt_fullscreen
            && port_sheet_pending[r] >= 0)
        {
            return port_sheet_pending[r];
        }
    }
    return portOptGet(port_sheet_opt_fullscreen);
}

/** Resolution has no choice ("Display") only in borderless, as the sheet shows the
 * mode: picking Windowed or Fullscreen opens it before APPLY CHANGES, which sets
 * the mode first and the size after (portSheetApply). */
static s32 portSheetResLocked(void)
{
    const s32 mode = portSheetDisplayModeShown();

    return (mode >= 0) ? (mode == 1) : portVideoResLocked();
}

/* Turning Classic Mode OFF restores the four forced settings to what they were
 * before (snapshot kept in the ini as classic_saved, taken by portSheetApply),
 * as pending picks the player sees in red and APPLY lands. */
static void portSheetClassicRevert(void)
{
    s32 v[PORT_SHEET_CLASSIC_KEYS];
    s32 n;
    s32 i, r;

    /* the ON pick's own forced picks go first, or OFF before APPLY leaves
     * them pending red on rows that just unlocked */
    for (r = 0; r < port_sheet_rows; r++)
    {
        if (port_sheet_row_kind[r] == SHROW_OPT && port_sheet_row_opt[r] >= 0
            && portClassicOwns(portOptKey(port_sheet_row_opt[r])))
        {
            port_sheet_pending[r] = -1;
        }
    }
    if (portOptGet(portOptFind("n64_aa")) == 0)
    {   /* never applied: live already holds what they were before, and a
         * snapshot here could only be an OLD cycle's */
        return;
    }
    n = portVideoClassicSavedGet(v);   /* 4 from an older ini: only those go back */
    for (i = 0; i < n && i < portClassicCount(); i++)
    {
        if (portClassicPartOn(i))   /* only what Classic Mode forced goes back */
        {
            portSheetPendSetKey(portClassicKey(i), v[i]);
        }
    }
}

/** Live n64_aa 0 -> pending 1 on this apply? Then remember the four first. */
static void portSheetClassicSnapshot(void)
{
    const s32 aa = portOptFind("n64_aa");
    s32 v[PORT_SHEET_CLASSIC_KEYS];
    s32 r, i;


    /* ALREADY ON with nothing remembered (n64_aa=1 from the launcher's AA
     * box, the console or an old ini): the repair picks portSheetOpen pended
     * are about to replace the player's own values, so remember those
     * unless this apply turns it off */
    if (aa >= 0 && portOptGet(aa) != 0 && portSheetClassicShownOn() && portVideoClassicSavedGet(v) == 0)
    {
        for (i = 0; i < portClassicCount() && i < PORT_SHEET_CLASSIC_KEYS; i++)
        {
            v[i] = portOptGet(portOptFind(portClassicKey(i)));
        }
        portVideoClassicSavedSet(v);
        return;
    }
    for (r = 0; aa >= 0 && r < port_sheet_rows; r++)
    {
        if (port_sheet_row_kind[r] == SHROW_OPT && port_sheet_row_opt[r] == aa
            && port_sheet_pending[r] == 1 && portOptGet(aa) == 0)
        {
            for (i = 0; i < portClassicCount() && i < PORT_SHEET_CLASSIC_KEYS; i++)
            {
                v[i] = portOptGet(portOptFind(portClassicKey(i)));
            }
            portVideoClassicSavedSet(v);
            return;
        }
    }
}

/** Take entry idx for the row: a deferred row only remembers it, any other applies it now. */
static void portSheetPick(s32 row, s32 idx)
{
    if (port_sheet_row_kind[row] == SHROW_LAYOUT)
    {
        portInputLayoutApply(PORT_SHEET_LAYOUT_DEV, idx);
        return;
    }
    if (port_sheet_row_kind[row] == SHROW_XHAIR)
    {   /* live AND saved in one call: portVideoIniSetKey routes the string
         * through the same setter midas.ini does and rewrites the key in place */
        char hex[12];

        if (idx < 0 || idx >= PORT_XHAIR_COUNT)
        {
            return;
        }
        if (port_xhair_rgb[idx] < 0)
        {
            portVideoIniSetKey("crosshair_color", "default");
        }
        else
        {
            sprintf(hex, "%06X", (unsigned) port_xhair_rgb[idx]);
            portVideoIniSetKey("crosshair_color", hex);
        }
        return;
    }
    if (port_sheet_row_kind[row] == SHROW_RES)
    {
        const s32 modeSame = portSheetDisplayModeShown() == portOptGet(port_sheet_opt_fullscreen);

        /* the live size is "no change" only while the mode stays: leaving
         * borderless, the desktop size is a real pick for the new window */
        if ((idx == portVideoResCurrent() && modeSame)
            || !portVideoResGet(idx, &port_sheet_pending_resw, &port_sheet_pending_resh))
        {
            port_sheet_pending_resw = 0;
            port_sheet_pending_resh = 0;
        }
    }
    else if (portSheetDeferred(row))
    {
        const s32 opt = port_sheet_row_opt[row];

        port_sheet_pending[row] = (idx == portOptValueIndex(opt)) ? -1 : idx;
        if (opt == port_sheet_opt_fullscreen && portSheetResLocked())
        {   /* borderless takes no size: a size picked first is dropped, not left red */
            port_sheet_pending_resw = 0;
            port_sheet_pending_resh = 0;
        }
        if (strcmp(portOptKey(opt), "n64_aa") == 0)
        {
            if (idx == 1)
            {
                portSheetClassicPreset();
            }
            else
            {
                portSheetClassicRevert();
            }
        }
    }
    else
    {
        portOptSetIndex(port_sheet_row_opt[row], idx);
    }
}

/** Left / right on a row: a deferred row moves its pick, any other steps live. */
void portSheetStep(s32 row, s32 dir)
{
    if (port_sheet_row_kind[row] == SHROW_SOUNDTRACK)
    {
        portSheetPoolRowStep(port_sheet_row_bind[row], dir);
        return;
    }
    if (port_sheet_row_kind[row] == SHROW_LAYOUT || port_sheet_row_kind[row] == SHROW_SAVELAYOUT
        || port_sheet_row_kind[row] == SHROW_DELLAYOUT || port_sheet_row_kind[row] == SHROW_BIND
        || port_sheet_row_kind[row] == SHROW_PLAYERPICK || port_sheet_row_kind[row] == SHROW_GOBINDS
        || port_sheet_row_kind[row] == SHROW_GOSHEET || port_sheet_row_kind[row] == SHROW_DEVNAME
        || port_sheet_row_kind[row] == SHROW_HEADING
        || port_sheet_row_kind[row] == SHROW_RESETBINDS)
    {
        return;   /* a layout is picked from the list, not stepped past */
    }
    if (port_sheet_row_kind[row] == SHROW_BINDDEV)
    {   /* NOT a stepper: A arms the assign, and the player presses a
         * button on the device instead of cycling (see
         * interface_menu1C_portsheet). Left / right do nothing here. */
        (void) dir;
        return;
    }
    if (port_sheet_row_kind[row] == SHROW_BINDMODE)
    {
        if (portBindModeCanN64(port_sheet_bind_dev))
        {
            portBindModeToggle(port_sheet_bind_dev);
            portSheetBuild(port_sheet_kind);   /* n64 mode adds the style row */
            {   /* THE N64 BINDING NOTICE (Murk 2026-12-09): the first time a pad is
                 * put on N64, once ever ([input] n64_bind_notice) - OK only, and not
                 * for 15 seconds (portDlgHold) */
                static const char *const ok[1] = { "OK\n" };
                s32 seen = 0;

                portInputOptionGet("n64_bind_notice", &seen);
                if (!seen && portBindModeIsN64(port_sheet_bind_dev) && !portDlgIsOpen())
                {
                    port_sheet_n64note = TRUE;
                    portDlgOpenN("N64 Binding\n", ok, 1, 0);
                    portDlgNote("N64 Binding is intended for N64 controllers and N64 style\n"
                                "controllers. It is not recommended to use this binding\n"
                                "for any other controller.\n");
                    portDlgHold(15);
                }
            }
        }
        return;
    }
    if (port_sheet_row_kind[row] == SHROW_CTRLSTYLE)
    {   /* auto, 1.1 .. 1.4, then each 2.x as P1 and P2 -
         * 13 entries, wrapping; portSheetStyleMenu / portSheetStyleCode map
         * the menu position to the stored code */
        s32 v = portSheetStyleMenu(portInputDeviceStyleGet(port_sheet_bind_dev));

        v += (dir > 0) ? 1 : -1;
        if (v > 12) v = 0;
        if (v < 0) v = 12;
        portInputDeviceStyleSet(port_sheet_bind_dev, portSheetStyleCode(v));
        return;
    }
    if (port_sheet_row_kind[row] == SHROW_XHAIR)
    {
        s32 i = portSheetListLive(row);

        if (i < 0)
        {
            i = 0;   /* a custom hex enters the list at its start */
        }
        i += (dir > 0) ? 1 : -1;
        if (i >= PORT_XHAIR_COUNT) i = 0;
        if (i < 0) i = PORT_XHAIR_COUNT - 1;
        portSheetPick(row, i);
        return;
    }
    if (portSheetDeferred(row))
    {
        s32 n = (port_sheet_row_kind[row] == SHROW_RES) ? (portSheetResLocked() ? 0 : portVideoResCount())
                                                        : portOptValueCount(port_sheet_row_opt[row]);
        s32 i = portSheetPending(row);

        if (n <= 0)
        {
            return;
        }
        if (i < 0)
        {
            i = portSheetListLive(row);
            if (i < 0 && port_sheet_row_kind[row] == SHROW_OPT)
            {   /* an off-list Max FPS (100) steps to its neighbour
                 * (120 / 60), not from entry 0 to Uncapped / 240. -1 .. n,
                 * which the step and the wrap below bring into the list */
                i = portOptValueIndexNear(port_sheet_row_opt[row], (dir > 0) ? 1 : -1);
            }
            else if (i < 0)
            {
                i = 0;
            }
        }
        i += (dir > 0) ? 1 : -1;
        if (i >= n) i = 0;
        if (i < 0) i = n - 1;
        portSheetPick(row, i);
    }
    else
    {
        portOptStep(port_sheet_row_opt[row], dir);
    }
}

/* ---- THE ANALOG RAMP ------------------------------------------------------
 *
 * On ranged rows (a number on a scale: sensitivities, deadzone, trigger point,
 * stick scale, field of view, shadow strength) holding the stick left/right
 * changes the value, slowly for a gentle push and quickly for a full one.
 * portOptIsRanged decides which rows qualify, so the set follows the table.
 *
 * The rate is proportional to deflection, capped at PORT_SHEET_RAMP_PER_SEC of
 * the row's whole range per second, so long scales move in proportion. The
 * deadzone and full-deflection clamp match the frontend cursor's (5 and 70 in
 * frontUpdateControlStickPosition), so the stick feels the same everywhere.
 *
 * Unlike a held button, this:
 *   - banks the fraction between frames, so a gentle hold still advances;
 *   - runs on g_GlobalTimerDelta, so the speed is the same at any tickhz;
 *   - clamps at the ends instead of wrapping (portOptStep wraps by design for
 *     a press), which is why it sets an index rather than stepping.
 *
 * It only runs inside the locked edit below, where the crosshair is pinned, so
 * the stick dragging the value cannot also walk the crosshair off the row.
 */
#define PORT_SHEET_RAMP_PER_SEC 0.20f /* of the row's range, at full deflection */
#define PORT_SHEET_RAMP_DEAD    5     /* the frontend cursor's own stick deadzone */
#define PORT_SHEET_RAMP_FULL    70    /* and its own full-deflection clamp */
#define PORT_SHEET_RAMP_CLICK   4     /* steps between tick sounds: every one is a machine gun */

static s32 port_sheet_ramp_row = -1;  /* the row it is banking for, -1 = not ramping */
static f32 port_sheet_ramp_bank;      /* part of a step, carried between frames */
static s32 port_sheet_ramp_click;
static f32 port_sheet_ramp_fields;    /* GE_RAMPDBG: 60Hz fields this push has run for */
static s32 port_sheet_ramp_steps;     /* GE_RAMPDBG: steps it has applied */

/* GE_RAMPDBG=1: log one line per stick push, showing the share of the row's
 * range moved per second of game time (what PORT_SHEET_RAMP_PER_SEC asks for).
 * Measure by summing g_GlobalTimerDelta, not by counting input polls, since a
 * poll can cover anywhere from 1 to 8 fields. */
static void portSheetRampReport(void)
{
    static s32 dbg = -1;

    portEnvSet("GE_RAMPDBG", &dbg);
    if (dbg && port_sheet_ramp_fields > 0.0f && port_sheet_ramp_row >= 0)
    {
        const s32 count = portOptValueCount(port_sheet_row_opt[port_sheet_ramp_row]);
        const f32 secs = port_sheet_ramp_fields / 60.0f;

        fprintf(stderr, "ge: ramp: %d steps of %d over %.2fs = %.1f%% of range per sec\n",
                (int) port_sheet_ramp_steps, (int) count, secs,
                (count > 0 && secs > 0.0f) ? (f32) port_sheet_ramp_steps * 100.0f / ((f32) count * secs) : 0.0f);
    }
    port_sheet_ramp_fields = 0.0f;
    port_sheet_ramp_steps = 0;
}

/** Stop ramping. The ini hold belongs to the EDIT that contains it, not here. */
static void portSheetRampEnd(void)
{
    portSheetRampReport();
    port_sheet_ramp_row = -1;
    port_sheet_ramp_bank = 0.0f;
}

/** Move a ranged row by whole steps, CLAMPED at both ends (a press wraps; a drag must not). */
static void portSheetRampApply(s32 row, s32 steps)
{
    const s32 opt = port_sheet_row_opt[row];
    const s32 count = portOptValueCount(opt);
    /* An off-grid ini value starts from its grid neighbour on the far side of
     * the push, matching portOptStep's first move;
     * -1 / count for a value outside the scale, which the clamp below brings back in. */
    s32 idx = portOptValueIndexNear(opt, steps);

    if (count < 2)
    {
        return;
    }
    idx += steps;
    if (idx >= count)
    {
        idx = count - 1;
    }
    if (idx < 0)
    {
        idx = 0;
    }
    portOptSetIndex(opt, idx);
}

/** Run the ramp for the highlighted row. TRUE while it owns the horizontal stick. */
static s32 portSheetRampTick(s32 row)
{
    s32 raw;
    s32 mag;
    s32 count;
    s32 whole;
    f32 t;

    if (row < 0 || port_sheet_row_kind[row] != SHROW_OPT
        || !portOptIsRanged(port_sheet_row_opt[row]))
    {
        portSheetRampEnd();
        return FALSE;
    }
    raw = joyGetStickX(PLAYER_1);
    mag = (raw < 0) ? -raw : raw;
    count = portOptValueCount(port_sheet_row_opt[row]);
    if (mag <= PORT_SHEET_RAMP_DEAD || count < 2)
    {
        portSheetRampEnd();
        return FALSE;
    }
    if (port_sheet_ramp_row != row)
    {   /* A new push: seed the bank with one whole step so any push past the
         * deadzone moves the value at once, otherwise a gentle nudge looks
         * dead; after that the proportional rate takes over. */
        portSheetRampEnd();
        port_sheet_ramp_row = row;
        port_sheet_ramp_click = 0;
        port_sheet_ramp_bank = 1.0f;
    }
    if (mag > PORT_SHEET_RAMP_FULL)
    {
        mag = PORT_SHEET_RAMP_FULL;
    }
    t = (f32) (mag - PORT_SHEET_RAMP_DEAD) / (f32) (PORT_SHEET_RAMP_FULL - PORT_SHEET_RAMP_DEAD);
    port_sheet_ramp_bank += (f32) count * PORT_SHEET_RAMP_PER_SEC * t * g_GlobalTimerDelta / 60.0f;
    port_sheet_ramp_fields += g_GlobalTimerDelta;

    whole = (s32) port_sheet_ramp_bank;
    if (whole > 0)
    {
        port_sheet_ramp_bank -= (f32) whole;
        port_sheet_ramp_steps += whole;
        portSheetRampApply(row, (raw > 0) ? whole : -whole);
        if (port_sheet_ramp_click <= 0)
        {
            sndPlaySfx((struct ALBankAlt_s *) g_musicSfxBufferPtr, OPTION_CLICK2_SFX, NULL);
            port_sheet_ramp_click = PORT_SHEET_RAMP_CLICK;
        }
        port_sheet_ramp_click -= whole;
    }
    return TRUE;
}

/* ---- THE LOCKED EDIT ------------------------------------------------------
 *
 * A ranged row is not changed by hovering it. A opens an edit: the crosshair is
 * pinned, the stick ramps the number, the D-pad / C buttons and the wheel step
 * it, and the edit ends on A (keep) or B (restore the value it had when the
 * edit opened). Nothing else on the sheet takes input meanwhile, since the
 * stick dragging the number would otherwise also move the crosshair off it.
 *
 * The whole edit is one ini write however it ends (portOptSaveHold), however
 * many times the value changes in between.
 */
s32 port_sheet_edit_row = -1;   /* the row being edited, -1 = none */
static s32 port_sheet_edit_undo;       /* its RAW value when the edit opened; B restores it exactly (an off-grid 13% deadzone has no index) */
static f32 port_sheet_edit_cx;         /* where the crosshair is pinned for the edit */
static f32 port_sheet_edit_cy;

static void portSheetEditBegin(s32 row)
{
    port_sheet_edit_row = row;
    port_sheet_edit_undo = portOptGet(port_sheet_row_opt[row]);
    port_sheet_edit_cx = cursor_h_pos;
    port_sheet_edit_cy = cursor_v_pos;
    portSheetRampEnd();
    portOptSaveHold(TRUE);
}

/** End the edit: keep what is on screen, or put back what was there when it opened. */
static void portSheetEditEnd(s32 keep)
{
    if (port_sheet_edit_row < 0)
    {
        return;
    }
    if (!keep)
    {
        portOptSetValue(port_sheet_row_opt[port_sheet_edit_row], port_sheet_edit_undo);
    }
    port_sheet_edit_row = -1;
    portSheetRampEnd();
    portOptSaveHold(FALSE);   /* one write for the whole edit */
}

/** APPLY CHANGES: every pending row in sheet order - the display mode is
 * first on the sheet, and it decides whether a resolution may be picked -
 * then the resolution. */
static void portSheetApply(void)
{
    s32 r;
    s32 resW = 0, resH = 0;
    /* The resolution pick is an index into video.c's list, which is rebuilt
     * when the window size changes (as the display mode below can do), so
     * remember its size now and find it again afterwards, or a windowed <->
     * exclusive switch lands one entry off. */
    const s32 haveRes = (portSheetPendingResIdx() >= 0) && portVideoResGet(portSheetPendingResIdx(), &resW, &resH);
    /* CLASSIC MODE OFF on this apply: a saved value the row's list does not
     * name (a launcher Max FPS of 165) could not be pended as a pick, so it
     * is put back raw after the picks land, as the watch does. Only
     * on rows the player left without a pick of their own. */
    const s32 aaOpt = portOptFind("n64_aa");
    s32 classicOff = 0;
    s32 classicRaw[PORT_SHEET_CLASSIC_KEYS];
    s32 classicUse[PORT_SHEET_CLASSIC_KEYS] = { 0 };
    s32 classicRawN = 0;
    s32 i;

    for (r = 0; aaOpt >= 0 && r < port_sheet_rows; r++)
    {
        if (port_sheet_row_kind[r] == SHROW_OPT && port_sheet_row_opt[r] == aaOpt)
        {
            classicOff = (port_sheet_pending[r] == 0) && (portOptGet(aaOpt) != 0);
        }
    }
    if (classicOff)
    {
        classicRawN = portVideoClassicSavedGet(classicRaw);
        for (i = 0; i < classicRawN && i < portClassicCount(); i++)
        {
            const s32 opt = portOptFind(portClassicKey(i));

            if (opt < 0 || !portClassicPartOn(i) || portOptIndexOfValue(opt, classicRaw[i]) >= 0)
            {
                continue;   /* on the list: the pick did it */
            }
            classicUse[i] = 1;
            for (r = 0; r < port_sheet_rows; r++)
            {
                if (port_sheet_row_kind[r] == SHROW_OPT && port_sheet_row_opt[r] == opt
                    && port_sheet_pending[r] >= 0)
                {
                    classicUse[i] = 0;   /* the player picked something */
                }
            }
        }
    }

    portSheetClassicSnapshot();   /* before anything lands: the values being replaced */
    for (r = 0; r < port_sheet_rows; r++)
    {
        if (port_sheet_pending[r] >= 0 && port_sheet_row_kind[r] == SHROW_OPT)
        {
            portOptSetIndex(port_sheet_row_opt[r], port_sheet_pending[r]);
        }
    }
    for (i = 0; i < classicRawN && i < portClassicCount(); i++)
    {
        if (classicUse[i])
        {
            portOptSetValue(portOptFind(portClassicKey(i)), classicRaw[i]);
        }
    }
    if (haveRes)
    {
        const s32 n = portVideoResCount();

        for (r = 0; r < n; r++)
        {
            s32 w = 0, h = 0;

            if (portVideoResGet(r, &w, &h) && w == resW && h == resH)
            {
                portVideoResApply(r);
                break;
            }
        }
    }
    portSheetPendingClear();
}

/* THE STYLE ROW'S 13 POSITIONS <-> input_pc.c's stored code: -1 auto,
 * 0..3 = 1.1 .. 1.4, 4..7 = 2.1 .. 2.4 as controller 1, 8..11 = the same as
 * controller 2 ("2.1p2"). Menu: 0 auto, 1..4 the 1.x, then 5 = 2.1 p1,
 * 6 = 2.1 p2, 7 = 2.2 p1 ... 12 = 2.4 p2. */
s32 portSheetStyleMenu(s32 code)
{
    if (code < 0) return 0;
    if (code < 4) return code + 1;
    if (code < 8) return 5 + (code - 4) * 2;
    if (code < 12) return 6 + (code - 8) * 2;
    return 0;
}

s32 portSheetStyleCode(s32 menu)
{
    if (menu <= 0) return -1;
    if (menu <= 4) return menu - 1;
    return ((menu - 5) & 1) ? 8 + (menu - 6) / 2 : 4 + (menu - 5) / 2;
}

/** 1 = the row is drawn dim and takes no input: the x.x style while the
 * port is driving the pad (the styles are not what is running then). */
s32 portSheetRowDisabled(s32 row)
{
    s32 kind;

    if (row < 0 || row >= port_sheet_rows)
    {
        return 0;
    }
    kind = port_sheet_row_kind[row];
    if (kind == SHROW_SOUNDTRACK && port_sheet_kind == PORT_SHEET_SOUNDTRACK)
    {   /* Music OFF: the tracks and the pool buttons */
        return portSoundtrackRowDisabled(port_sheet_row_bind[row]);
    }
    if (kind == SHROW_CTRLSTYLE && !portBindModeIsN64(port_sheet_bind_dev))
    {
        return 1;
    }
    if (kind == SHROW_OPT && port_sheet_row_opt[row] >= 0
        && (strcmp(portOptKey(port_sheet_row_opt[row]), "hdr") == 0
            || strcmp(portOptKey(port_sheet_row_opt[row]), "hdr_paper_white") == 0)
        && !portOptAvailable(port_sheet_row_opt[row]))
    {   /* no HDR display (portVideoHdrDisplay): nothing to set */
        return 1;
    }
    if (kind == SHROW_OPT && port_sheet_row_opt[row] >= 0
        && (port_sheet_kind == PORT_SHEET_GYRO || port_sheet_kind == PORT_SHEET_HAPTICS))
    {   /* a gyro, light, trigger or touchpad row for a pad without one */
        const char *k = portOptKey(port_sheet_row_opt[row]);

        if (strncmp(k, "pad", 3) == 0 && k[3] >= '1' && k[3] <= '4' && k[4] == '_'
            && !portInputDeviceFeature(port_sheet_bind_dev, k + 5))
        {
            return 1;
        }
    }
    if (kind == SHROW_OPT && port_sheet_row_opt[row] >= 0 && portSheetClassicShownOn())
    {   /* Classic Mode greys out the rows it forces, from the moment it is
         * picked (while the forced values are still pending), so they can't be
         * edited out from under the preset before APPLY CHANGES. */
        if (portClassicOwns(portOptKey(port_sheet_row_opt[row])))
        {
            return 1;
        }
    }
    if (portInputDeviceIsRaphnet(port_sheet_bind_dev))
    {   /* A raphnet raw slot passes true N64 poll data through 1:1
         * (STICKMODE_RAW in input_pc.c), so it cannot be rebound or deadzoned
         * and these rows are dimmed rather than hidden; Rebind Controller stays
         * available but only shows the Control Style row. General Control Options is NOT one of
         * them (Murk 2026-12-18): Mine Auto-Switch, No Aim+Dn Crouch, Cutscene Actions and
         * Background Input are the game's and apply to an N64 pad too, as on the watch. */
        if (kind == SHROW_OPT && port_sheet_row_opt[row] >= 0)
        {
            const char *k = portOptKey(port_sheet_row_opt[row]);

            if (strcmp(k, "deadzone") == 0 || strcmp(k, "deadzone_look") == 0 || strcmp(k, "deadzone_outer") == 0
                || strcmp(k, "trigger_threshold") == 0
                || strcmp(k, "stick_scale") == 0)
            {
                return 1;
            }
        }
    }
    return 0;
}

/** The value column: the pending pick (red) if there is one, else what is live. */
const char *portSheetValueText(s32 row, s32 *colour)
{
    s32 pend = portSheetPending(row);

    *colour = 0xFF;
    if (portSheetRowDisabled(row))
    {
        *colour = PORT_SHEET_COL_DIM;
    }
    if (pend >= 0)
    {
        *colour = PORT_SHEET_COL_PENDING;
        return portSheetListTextAt(row, pend);
    }
    if (port_sheet_row_kind[row] == SHROW_SAVELAYOUT)
    {
        return (portInputDeviceCount() > 1) ? "Press A\n" : "No Pad\n";
    }
    if (port_sheet_row_kind[row] == SHROW_MANAGELAYOUT)
    {
        return "\n";   /* an action, not a value */
    }
    if (port_sheet_row_kind[row] == SHROW_PLAYERPICK)
    {   /* the device is the line under it (SHROW_DEVNAME) */
        return "\n";
    }
    if (port_sheet_row_kind[row] == SHROW_GOBINDS || port_sheet_row_kind[row] == SHROW_GOSHEET
        || port_sheet_row_kind[row] == SHROW_DEVNAME || port_sheet_row_kind[row] == SHROW_RESETBINDS
        || port_sheet_row_kind[row] == SHROW_HEADING)
    {
        return "\n";   /* a page, not a value, so no "press A" text */
    }
    if (port_sheet_row_kind[row] == SHROW_BINDDEV)
    {

        /* the name (or the prompt) is the line under it, SHROW_DEVNAME; the
         * value column carries the pad's power (Battery 60%, Charging, Wired) */
        return portInputAssignActive() ? "\n" : portInputDeviceBatteryText(port_sheet_bind_dev);
    }
    if (port_sheet_row_kind[row] == SHROW_BINDMODE)
    {   /* no longer gated on what the device looks like - see
         * portBindModeCanN64 in port_watchpages.c */
        return portBindModeIsN64(port_sheet_bind_dev) ? "N64\n" : "Port\n";
    }
    if (port_sheet_row_kind[row] == SHROW_CTRLSTYLE)
    {   /* Rare's own control style names; the 2.x styles appear twice, where P1 / P2 says whether
         * this pad is controller 1 or controller 2 of the pair. */
        static const char *const name[13] = {
            "Auto\n",
            "1.1 Honey\n", "1.2 Solitaire\n", "1.3 Kissy\n", "1.4 Goodnight\n",
            "2.1 Plenty P1\n", "2.1 Plenty P2\n", "2.2 Galore P1\n", "2.2 Galore P2\n",
            "2.3 Domino P1\n", "2.3 Domino P2\n", "2.4 Goodhead P1\n", "2.4 Goodhead P2\n"
        };
        const s32 v = portSheetStyleMenu(portInputDeviceStyleGet(port_sheet_bind_dev));

        return name[(v >= 0 && v <= 12) ? v : 0];
    }
    if (port_sheet_row_kind[row] == SHROW_BIND)
    {
        if (portBindCapturingRow(port_sheet_row_bind[row]))
        {
            *colour = PORT_SHEET_COL_PENDING;
            return "Press a Key\n";
        }
        return portBindValueText(port_sheet_bind_dev, port_sheet_row_bind[row]);
    }
    if (port_sheet_row_kind[row] == SHROW_DELLAYOUT)
    {   /* only one a player made: the shipped layouts are ours, and deleting
         * the one a pad is using would strand it on nothing */
        const s32 i = portSheetDelLayoutIdx();

        if (portInputDeviceCount() <= 1)
        {
            return "No Pad\n";
        }
        if (i < 0)
        {
            *colour = PORT_SHEET_COL_DIM;
            return "Built In\n";
        }
        return "Press A\n";
    }
    if (port_sheet_row_kind[row] == SHROW_SOUNDTRACK)
    {
        s32 on = 0;
        const char *v = portSheetPoolRowValue(port_sheet_row_bind[row], &on);

        if (on && !portSheetRowDisabled(row))
        {
            *colour = PORT_SHEET_COL_PENDING;
        }
        return v;
    }
    if (port_sheet_row_kind[row] == SHROW_LAYOUT)
    {
        static char text[72];
        const s32 i = portSheetListLive(row);

        if (portInputDeviceCount() <= 1)
        {
            return "No Pad\n";
        }
        sprintf(text, "%s\n", (i >= 0) ? portInputLayoutName(i) : "Default");
        return text;
    }
    if (port_sheet_row_kind[row] == SHROW_XHAIR)
    {
        const s32 i = portSheetListLive(row);

        return (i >= 0) ? port_xhair_name[i] : "Custom\n";
    }
    if (port_sheet_row_kind[row] == SHROW_RES)
    {
        return portSheetResLocked() ? "Display\n" : portSheetResText(portVideoResCurrent());
    }
    if (!portOptAvailable(port_sheet_row_opt[row]))
    {
        *colour = PORT_SHEET_COL_DIM;
    }
    return portOptValueText(port_sheet_row_opt[row]);
}

const char *portSheetLabel(s32 row)
{
    if (port_sheet_row_kind[row] == SHROW_HEADING) return port_sheet_row_label[row];
    if (port_sheet_row_kind[row] == SHROW_SOUNDTRACK) return portSheetPoolRowLabel(port_sheet_row_bind[row]);
    if (port_sheet_row_kind[row] == SHROW_LAYOUT) return "Bind Config\n";
    if (port_sheet_row_kind[row] == SHROW_SAVELAYOUT) return "Save This Layout\n";
    if (port_sheet_row_kind[row] == SHROW_DELLAYOUT) return "Delete This Layout\n";
    if (port_sheet_row_kind[row] == SHROW_MANAGELAYOUT) return "Manage Config\n";
    if (port_sheet_row_kind[row] == SHROW_PLAYERPICK)
    {
        static char text[16];
        sprintf(text, "P%d\n", (s32) (port_sheet_row_bind[row] + 1));
        return text;
    }
    if (port_sheet_row_kind[row] == SHROW_GOBINDS)
    {   /* the keyboard is not a controller */
        return (port_sheet_bind_dev == 0) ? "Rebind Inputs\n" : "Rebind Controller\n";
    }
    if (port_sheet_row_kind[row] == SHROW_GOSHEET) return portSheetPageLabel(port_sheet_row_bind[row]);
    if (port_sheet_row_kind[row] == SHROW_BINDDEV) return "Input Device\n";
    if (port_sheet_row_kind[row] == SHROW_RESETBINDS) return "Reset to Default\n";
    if (port_sheet_row_kind[row] == SHROW_DEVNAME)
    {   /* the device, or the assign prompt while one is armed; cut to the tabs.
         * bind = the player it names on the Control sheet, -1 = the page's own */
        const s32 q = port_sheet_row_bind[row];


        if (q >= 0)
        {   /* the Control sheet: each player's own device (the prompt is on the player's page) */
            if (q > 0 && portInputSlotDevice(q) <= 0)
            {   /* NO INPUT: players 2-4 have only the pad in
                 * their own slot; the keyboard is player 1's, so an empty slot
                 * is no input, not "Mouse and Keyboard" */
                return "No Input\n";
            }
            return portSheetFitText(portInputDeviceLabel((q < 4) ? port_sheet_bind_dev_p[q] : 0), PORT_SHEET_DEVNAME_MAXW);
        }
        if (!portInputAssignActive() && port_sheet_player > 0 && portInputSlotDevice(port_sheet_player) <= 0)
        {
            return "No Input\n";   /* as on the Control sheet */
        }
        return portSheetFitText(portInputAssignActive() ? "Press a Button on the Device\n"
                                                        : portInputDeviceLabel(port_sheet_bind_dev),
                                PORT_SHEET_DEVNAME_MAXW);
    }
    if (port_sheet_row_kind[row] == SHROW_BINDMODE) return "Input Mode\n";
    if (port_sheet_row_kind[row] == SHROW_CTRLSTYLE) return "Control Style\n";
    if (port_sheet_row_kind[row] == SHROW_BIND) return portBindLabel(port_sheet_bind_dev, port_sheet_row_bind[row]);
    if (port_sheet_row_kind[row] == SHROW_XHAIR) return "Crosshair Color\n";
    if (port_sheet_row_kind[row] == SHROW_RES) return "Resolution\n";
    if (port_sheet_row_kind[row] == SHROW_OPT && port_sheet_row_label[row] != NULL) return port_sheet_row_label[row];
    return portOptLabel(port_sheet_row_opt[row]);
}


/* The watch's scroll rule (portWatchDropScrollFollow, PORTWATCH_DROP_MARGIN):
 * keep two entries visible on either side of the highlight, so it stops on the
 * third row from an edge and the list scrolls under it (pad and keys only; the
 * mouse hovers and the wheel scrolls directly). */
#define PORT_SHEET_LIST_MARGIN 2

static void portSheetListScrollFollow(void)
{
    const s32 count = portSheetListCount(port_sheet_list_row);
    /* a window too short to hold a margin both sides and a row between them
     * (it never is today - a list only scrolls past thirteen) gets a smaller one */
    const s32 margin = (port_sheet_list_vis > PORT_SHEET_LIST_MARGIN * 2) ? PORT_SHEET_LIST_MARGIN
                                                                        : (port_sheet_list_vis - 1) / 2;

    if (port_sheet_list_idx - margin < port_sheet_list_scroll)
    {
        port_sheet_list_scroll = port_sheet_list_idx - margin;
    }
    else if (port_sheet_list_idx + margin >= port_sheet_list_scroll + port_sheet_list_vis)
    {
        port_sheet_list_scroll = port_sheet_list_idx + margin - port_sheet_list_vis + 1;
    }
    if (port_sheet_list_scroll > count - port_sheet_list_vis) port_sheet_list_scroll = count - port_sheet_list_vis;
    if (port_sheet_list_scroll < 0) port_sheet_list_scroll = 0;
}

/**
 * Open the row's list. The window is as tall as the sheet allows (every
 * slot line, thirteen), and it is parked so the entry in use lands on the
 * row's own line where it can - the watch's anchor rule - scrolling the
 * contents rather than moving the window.
 */
static void portSheetListOpen(s32 row, s32 slot)
{
    const s32 count = portSheetListCount(row);
    const s32 rowy = portSheetSlotY(slot);
    const s32 ymax = PORT_SHEET_LAST_Y; /* the sheet's last line, either layout */
    s32 live;
    s32 top;
    s32 at;

    if (count <= 0)
    {
        return;
    }
    portSheetRampEnd();
    live = portSheetPending(row);
    if (live < 0) live = portSheetListLive(row);
    if (live < 0 && port_sheet_row_kind[row] == SHROW_OPT)
    {
        live = portOptValueIndexNear(port_sheet_row_opt[row], 0);   /* 165 opens on 180, never on Hardware */
    }
    if (live < 0) live = 0;
    port_sheet_list_row = row;
    port_sheet_list_slot = slot;
    port_sheet_list_vis = (count < PORT_SHEET_LIST_LINES) ? count : PORT_SHEET_LIST_LINES;
    port_sheet_list_idx = live;
    top = rowy - live * PORT_SHEET_ROW_PITCH;
    if (top > ymax - (port_sheet_list_vis - 1) * PORT_SHEET_ROW_PITCH)
    {
        top = ymax - (port_sheet_list_vis - 1) * PORT_SHEET_ROW_PITCH;
    }
    if (top < PORT_SHEET_ROW_Y0)
    {
        top = PORT_SHEET_ROW_Y0;
    }
    at = (rowy - top) / PORT_SHEET_ROW_PITCH;
    if (at < 0) at = 0;
    if (at > port_sheet_list_vis - 1) at = port_sheet_list_vis - 1;
    port_sheet_list_scroll = live - at;
    port_sheet_list_top = top;
    portSheetListScrollFollow();
    port_sheet_list_anim = 0.0f;
    port_sheet_list_closing = FALSE;
}

static void portSheetListClose(void)
{
    if (port_sheet_list_row >= 0)
    {
        port_sheet_list_closing = TRUE;
    }
}

/** the row whose list is up, -1 = none (menu_net.c: RECORDINGS' heading keeps
 * the column its list was opened on) */
s32 portSheetListOpenRow(void)
{
    return port_sheet_list_row;
}

void portSheetListCloseNow(void)
{
    port_sheet_list_row = -1;
    port_sheet_list_closing = FALSE;
    port_sheet_list_anim = 0.0f;
}

/** The CRT switch-on, advanced once per 60 Hz field banked here from
  * portTickDelta; closing runs it back down and then the list is gone.
 * Not portWatchMenuField(): only MoveBond advances that, so in the frontend it
 * is often stale (0), and the list would never draw yet still own the sheet's
 * input. */
/* One tick of a drop-down list's open / close animation (`anim` runs 0..2:
 * the line, then the box). `field` is the caller's own bank of fields, the
 * bondview2.c accumulator's rule: EVERY whole field banked is spent, since at
 * Max FPS 30 a tick carries two and spending one per tick ran the animation
 * at half speed. Returns 1 when a closing list has just finished closing. */
s32 portListAnimStep(f32 *field, f32 *anim, s32 closing)
{
    *field += portTickDelta;
    if (*field > 4.0f) *field = 4.0f;
    while (*field >= 1.0f)
    {
        *field -= 1.0f;
        if (!closing)
        {
            *anim += (*anim < 1.0f) ? PORT_SHEET_ANIM_W : PORT_SHEET_ANIM_H;
            if (*anim > 2.0f) *anim = 2.0f;
        }
        else
        {
            *anim -= (*anim > 1.0f) ? PORT_SHEET_ANIM_H : PORT_SHEET_ANIM_W;
            if (*anim <= 0.0f)
            {
                *field = 0.0f;
                return 1;
            }
        }
    }
    return 0;
}

static void portSheetListAnimTick(void)
{
    static f32 field;

    if (port_sheet_list_row < 0)
    {
        return;
    }
    if (portListAnimStep(&field, &port_sheet_list_anim, port_sheet_list_closing))
    {
        portSheetListCloseNow();
    }
}

/** The open list's box: x0/y0 of its first entry, its width, entries shown. */
static void portSheetListBox(s32 *x0, s32 *y0, s32 *w, s32 *vis)
{
    const s32 count = portSheetListCount(port_sheet_list_row);
    s32 wid = 0;
    s32 i;

    for (i = 0; i < count; i++)
    {
        s32 th = 0, tw = 0;
        textMeasure(&th, &tw, (char *) portSheetListTextAt(port_sheet_list_row, i), ptrFontZurichBoldChars, ptrFontZurichBold, 0);
        if (tw > wid) wid = tw;
    }
    wid += PORT_SHEET_LIST_PAD * 2;
    if (count > port_sheet_list_vis)
    {
        wid += 8; /* a gutter for the more-above / more-below marks */
    }
    *x0 = PORT_SHEET_VALUE_X - PORT_SHEET_LIST_PAD;
    *y0 = port_sheet_list_top;
    *w = wid;
    *vis = port_sheet_list_vis;
}

/** A PAGE'S HEADING (Murk 2026-12-09, after Gameplay Options' columns: "I love
 * this layout with the slightly transparent text at the top and the HR ...
 * moving the page counter to the top right"): the title in mixed case and dim
 * on the title line, a pencil rule under it, and `pagetext` (NULL = none)
 * against the rule's right end. Titles are stored in Rare's capitals (the
 * folder's rows print them so); they are set in mixed case here. */
Gfx *portSheetDrawHeading(Gfx *DL, const char *title, const char *pagetext)
{
    char text[104];   /* (97 of the title + the line break, and room for a leading "...") */
    s32 x = PORT_SHEET_LABEL_X, y = PORT_SHEET_TITLE_Y;
    s32 i, start = 1, caps = 1;

    for (i = 0; title[i] != '\0' && title[i] != '\n'; i++)
    {
        if (title[i] >= 'a' && title[i] <= 'z')
        {
            caps = 0;   /* a mod's name, a player's: as written */
        }
    }
    for (i = 0; i < 98 && title[i] != '\0' && title[i] != '\n'; i++)
    {
        char c = title[i];

        if (caps && c >= 'A' && c <= 'Z')
        {
            const s32 hud = start && strncmp(&title[i], "HUD", 3) == 0 && (title[i + 3] < 'A' || title[i + 3] > 'Z');
            const s32 hd = start && strncmp(&title[i], "HD", 2) == 0 && (title[i + 2] < 'A' || title[i + 2] > 'Z');
            const s32 isand = start && strncmp(&title[i], "AND ", 4) == 0;
            s32 digit = 0, k;

            for (k = i; start && title[k] != '\0' && title[k] != ' ' && title[k] != '\n'; k++)
            {   /* a word with a digit in it is a name ("P2P HOST"): it stays in capitals */
                digit |= (title[k] >= '0' && title[k] <= '9');
            }
            if (digit)
            {
                for (; i < k && i < 98; i++)
                {
                    text[i] = title[i];
                }
                i--;
                start = 0;
                continue;
            }
            if (hud)
            {   /* an abbreviation stays in capitals */
                text[i] = 'H'; text[i + 1] = 'U'; text[i + 2] = 'D';
                i += 2;
                start = 0;
                continue;
            }
            if (hd)
            {
                text[i] = 'H'; text[i + 1] = 'D';
                i += 1;
                start = 0;
                continue;
            }
            if (!start || isand)
            {
                c += 0x20;
            }
        }
        text[i] = c;
        start = (c == ' ');
    }
    text[i] = '\n';
    text[i + 1] = '\0';
    {   /* A heading wider than its line loses its START, under "..." (Murk 2026-12-18: "put a ...
         * at the start of the string for all text that overflows" - a path's end is where you are) */
        s32 room = PORT_SHEET_RULE_R - PORT_SHEET_LABEL_X, th = 0, tw = 0, cut;

        if (pagetext != NULL)
        {
            s32 ph = 0, pw = 0;

            textMeasure(&ph, &pw, (char *) pagetext, ptrFontZurichBoldChars, ptrFontZurichBold, 0);
            room -= pw + 8;
        }
        textMeasure(&th, &tw, text, ptrFontZurichBoldChars, ptrFontZurichBold, 0);
        for (cut = 1; tw > room && cut < i - 1; cut++)
        {
            char clip[104];

            snprintf(clip, sizeof(clip), "...%s", text + cut);
            th = 0;
            tw = 0;
            textMeasure(&th, &tw, clip, ptrFontZurichBoldChars, ptrFontZurichBold, 0);
            if (tw <= room)
            {
                memmove(text + 3, text + cut, strlen(text + cut) + 1);
                memcpy(text, "...", 3);
            }
        }
    }
    DL = frontPrintText(DL, &x, &y, text, ptrFontZurichBoldChars, ptrFontZurichBold, PORT_SHEET_COL_DIM, viGetX(), viGetY(), 0, 0);
    DL = microcode_constructor_related_to_menus(DL, PORT_SHEET_LABEL_X - 2, PORT_SHEET_TITLE_Y + 0xE, PORT_SHEET_RULE_R,
                                                PORT_SHEET_TITLE_Y + 0xF, PORT_SHEET_COL_RULE);
    DL = microcode_constructor(DL);
    if (pagetext != NULL)
    {
        s32 ph = 0, pw = 0;

        textMeasure(&ph, &pw, (char *) pagetext, ptrFontZurichBoldChars, ptrFontZurichBold, 0);
        x = PORT_SHEET_RULE_R - pw;
        y = PORT_SHEET_TITLE_Y;
        DL = frontPrintText(DL, &x, &y, (char *) pagetext, ptrFontZurichBoldChars, ptrFontZurichBold, PORT_SHEET_COL_DIM, viGetX(), viGetY(), 0, 0);
    }
    return DL;
}

/** The heading. The two CONTROL sub-pages say WHOSE controls they are - one
 * "PLAYER" on four identical-looking pages would be a good way to rebind the
 * wrong pad. */
static const char *portSheetTitle(void)
{
    static char text[24];

    if (port_sheet_kind == PORT_SHEET_PLAYER)
    {
        sprintf(text, "P%d\n", (s32) (port_sheet_player + 1));
        return text;
    }
    if (port_sheet_kind == PORT_SHEET_BINDS)
    {
        sprintf(text, "P%d REBIND\n", (s32) (port_sheet_player + 1));
        return text;
    }
    return port_sheet_title[port_sheet_kind];
}

/** THE HEADING'S PATH (Murk 2026-12-09: "adding the menu path to it too"): the
 * pages above this one and its own title, "AUDIO VISUAL > VIDEO > CLASSIC" -
 * the folder's hub (Gameplay / Audio Visual), then the chain PREVIOUS walks
 * (port_sheet_parent), so a page two players' pages list shows the way in.
 * "Options" is left off: every page is under it. In Rare's capitals;
 * portSheetDrawHeading sets it in mixed case. */
static const char *portSheetPath(void)
{
    static char text[96];
    s32 chain[PORT_SHEET_DEPTH_MAX + 2];
    s32 n = 0, i, o = 0;

    if (port_options_hub >= 0)
    {
        chain[n++] = port_options_hub;
    }
    for (i = 0; i < port_sheet_depth && i < PORT_SHEET_DEPTH_MAX; i++)
    {
        chain[n++] = port_sheet_parent[i];
    }
    {   /* GE_SHEETPATH=<kind>,<kind> (capture harness, never midas.ini): the pages above, as if walked */
        const char *e = getenv("GE_SHEETPATH");

        while (e != NULL && *e >= '0' && *e <= '9' && n < PORT_SHEET_DEPTH_MAX + 1)
        {
            chain[n++] = atoi(e);
            e = strchr(e, ',');
            e = (e != NULL) ? e + 1 : NULL;
        }
    }
    text[0] = '\0';
    for (i = 0; i < n; i++)
    {
        const s32 k = chain[i];

        if (k < 0 || k >= PORT_SHEET_COUNT || (i > 0 && k == chain[i - 1]))
        {
            continue;
        }
        if (k == PORT_SHEET_PLAYER)
        {
            o += snprintf(text + o, sizeof(text) - o, "P%d > ", (int) (port_sheet_player + 1));
        }
        else
        {
            o += snprintf(text + o, sizeof(text) - o, "%.*s > ", (int) strcspn(port_sheet_title[k], "\n"), port_sheet_title[k]);
        }
        if (o > (s32) sizeof(text) - 40)
        {
            break;
        }
    }
    if (port_sheet_kind == PORT_SHEET_BINDS && o > 0)
    {
        snprintf(text + o, sizeof(text) - o, "REBIND\n");   /* the player is in the path */
    }
    else
    {
        const char *t = portSheetTitle();

        snprintf(text + o, sizeof(text) - o, "%.*s\n", (int) strcspn(t, "\n"), t);
    }
    return text;
}

/** Back to the Options folder, pending picks thrown away, the pad cursor on the row (or the tab) that opened this sheet.
 * tohub: PREVIOUS / B off a page that a hub opened goes back to that hub; the OPTIONS tab (FALSE) goes to the folder's rows. */
void portSheetLeave(s32 tohub)
{
    s32 root;

    portOskClose();
    portSheetEditEnd(TRUE);
    portSheetPendingClear();
    portSheetListCloseNow();
    /* the OPTIONS tab leaves from any depth: the folder row is the chain's
     * ROOT, not this sub-sheet */
    root = (port_sheet_depth > 0) ? port_sheet_parent[0] : port_sheet_kind;
    if (root == PORT_SHEET_MPRANDOM)
    {   /* RANDOM ARENAS: PREVIOUS = the arena grid, nothing picked (OK, the top tab, picks Random) */
        frontChangeMenu(MENU_MP_STAGE_SELECT, FALSE);
        return;
    }
    if (root == PORT_SHEET_MPOPTS)
    {   /* opened from the MP setup screen, not the folder: back there, onto
         * the row that opened it (its band starts at 0x105) */
        frontChangeMenu(MENU_MP_OPTIONS, FALSE);
        if (frontCursorSnapAllowed())
        {
            cursor_h_pos = 126.0f;
            cursor_v_pos = (f32) (0x105 + 6);
        }
        return;
    }
    if (port_options_hub >= 0 && tohub)
    {
        port_options_keep_hub = TRUE;   /* init_menu1B keeps the hub */
    }
    else if (port_options_hub >= 0)
    {
        root = port_options_hub;        /* the folder row is the hub's own */
        port_options_hub = -1;
    }
    frontChangeMenu(MENU_PORT_OPTIONS, FALSE);
    {   /* back onto the folder row that opened this sheet. Not
         * setCursorPOSforMode: that is the Files menu's 0x20 pitch. */
        s32 r;

        for (r = 0; r < portOptionsRowCount() && portOptionsRowKind(r) != root; r++)
        {
        }
        if (r < portOptionsRowCount())
        {
            if (frontCursorSnapAllowed())
            {
                cursor_h_pos = 126.0f;
                cursor_v_pos = (f32) (PORT_OPTIONS_ROW_Y0 + r * PORT_OPTIONS_ROW_PITCH + 6);
            }
            return;
        }
    }
    if (frontCursorSnapAllowed())
    {
        cursor_h_pos = NEXTTAB_CURSOR_HPOS;
        cursor_v_pos = STARTTAB_TEXT_HALF;
    }
}


/* B went down on a bind row: the page backs out on release, so a hold can
 * unbind instead. Cleared whenever a capture, dialog or keyboard took the
 * tick in between, and when the page opens, so a stale wait never backs
 * out later. */
static s32 port_sheet_bwait;
static s32 port_sheet_bunbound;     /* ...and the hold unbound, so no back */
static s32 port_sheet_bwait_live;   /* the previous tick reached the B check */

void init_menu1C_portsheet(void)
{
    /* the box itself, and the folder sheets' own question flags, for the same
     * reason: a client in a lobby can be on Port Options' Reset All Settings?
     * when the host's START takes it away; the flag alone would make a later
     * Yes (a layout's Delete) count as Reset All's first answer */
    portDlgClose();
    port_sheet_resetall_step = 0;
    port_sheet_reset_open = FALSE;
    port_sheet_manage_open = FALSE;
    port_sheet_del_idx = -1;
    port_sheet_bwait = FALSE;
    port_sheet_bwait_live = FALSE;
    tab_next_selected = FALSE;
    tab_prev_selected = FALSE;
    tab_prev_highlight = FALSE;
    tab_next_highlight = FALSE;
    tab_start_highlight = FALSE;
    port_sheet_highlighted = -1;
    portSheetPendingClear();
    portOskClose();
    portSheetEditEnd(TRUE);
    portSheetListCloseNow();
    {   /* a Delete pressed before the sheet showed is not for its rows */
        (void) portVideoDeleteEdge();
    }
    /* nor are wheel notches banked in a match or on the MP setup screen: the
     * first tick stepped (and saved) whatever row the cursor sat on */
    (void) portMouseWheelSteps();
    port_sheet_depth = 0;   /* opened from the folder: nothing above this one */
    portSheetSeedDevices();
    portSheetBuild(port_sheet_kind);
    {   /* GE_OSK=1: open the on-screen keyboard as the CONTROL sheet opens, so a
         * capture run can photograph it without steering to the row first.
         * Never set in midas.ini. */
        const char *e = getenv("GE_OSK");

        if (e != NULL && e[0] != '0' && port_sheet_kind == PORT_SHEET_CONTROL)
        {   /* GE_OSKTEXT seeds the field, so a capture can photograph a full
             * name without driving twelve key presses to get one */
            const char *seed = getenv("GE_OSKTEXT");

            portOskOpen("SAVE LAYOUT AS", (seed != NULL) ? seed : "");
            if (e[0] == 'l')
            {
                port_osk_caps = FALSE;   /* GE_OSK=lower: open with caps off */
            }
        }
    }
    load_walletbond();
}

/* Seed each player's device by slot (player 1 the keyboard, the rest their own
 * pad if plugged in), not by device number, which only lines up when every
 * lower slot is busy. Player 1 shows its pad only once the player picks it
 * (p1_view), and this is re-run after an assign since a pad can move between
 * slots. */
void portSheetSeedDevices(void)
{
    const s32 ndev = portInputDeviceCount();
    s32 q, d;

    for (q = 0; q < 4; q++)
    {
        port_sheet_bind_dev_p[q] = 0;
        for (d = 1; (q > 0 || portInputP1ViewPad()) && d < ndev; d++)
        {
            if (portInputDeviceSlot(d) == q)
            {
                port_sheet_bind_dev_p[q] = d;
                break;
            }
        }
    }
}

void update_menu1C_portsheet(void)
{
    return;
}

/* A pad's D-pad navigates the sheet: on Pro / Standard layouts it arrives as
 * digital Move and no longer moves the crosshair. Once a tick, returns -1 / 0 /
 * +1 per axis (y up): a step on the press, then repeats while held (0.4 s, then
 * every 0.1 s, in 60 Hz fields). */
static void portSheetDpadStep(s32 *sx, s32 *sy)
{
    extern s32 portInputPadDigMoveP1(s32 *dx, s32 *dy) __attribute__((weak)); /* input_pc.c */
    static s32 prev[2];
    static f32 held[2];
    s32 d[2] = { 0, 0 };
    s32 out[2] = { 0, 0 };
    s32 a;

    if (portInputPadDigMoveP1 != NULL)
    {
        portInputPadDigMoveP1(&d[0], &d[1]);
    }
    for (a = 0; a < 2; a++)
    {
        if (d[a] != 0 && d[a] != prev[a])
        {
            out[a] = d[a];
            held[a] = 0.0f;
        }
        else if (d[a] != 0)
        {
            if (portHoldRepeatStep(&held[a], g_GlobalTimerDelta))
            {
                out[a] = d[a];
            }
        }
        prev[a] = d[a];
    }
    *sx = out[0];
    *sy = out[1];
}

/* ---- SETTING HELP: the box along the sheet's foot ---------------------- */
extern const char *portOptHelp(const char *key);   /* port_option_help.c */
static f32 port_sheet_help_anim;   /* the list's CRT switch-on, 0..2, restarted when the box appears */

/** The key port_option_help.c files a row under; row -1 is APPLY CHANGES. */
static const char *portSheetHelpKey(s32 row)
{
    if (row == -1)
    {
        return "@apply";
    }
    switch (port_sheet_row_kind[row])
    {
        case SHROW_OPT:          return portOptKey(port_sheet_row_opt[row]);
        case SHROW_RES:          return "@resolution";
        case SHROW_XHAIR:        return "crosshair_color";
        case SHROW_BINDDEV:      return "@input_device";
        case SHROW_GOBINDS:      return "@rebind";
        case SHROW_PLAYERPICK:   return "@player";
        case SHROW_BINDMODE:     return "@bind_mode";
        case SHROW_CTRLSTYLE:    return "@control_style";
        case SHROW_LAYOUT:       return "@bind_config";
        case SHROW_MANAGELAYOUT: return "@manage_config";
        case SHROW_RESETBINDS:   return "@reset_binds";
        case SHROW_BIND:         return "@bind";
        case SHROW_GOSHEET:
            switch (port_sheet_row_bind[row])
            {
                case PORT_SHEET_MOUSEKB:    return "@page_mousekb";
                case PORT_SHEET_PAD:        return "@page_pad";
                case PORT_SHEET_CTLGENERAL: return "@page_ctlgeneral";
                case PORT_SHEET_GYRO:       return "@page_gyro";
                case PORT_SHEET_MPCHEATS:   return "@page_mpcheats";
                case PORT_SHEET_HAPTICS:    return "@page_haptics";
                case PORT_SHEET_RENDERER:   return "@page_renderer";
                case PORT_SHEET_HD:         return "@page_hd";
                case PORT_SHEET_TWEAKS:     return "@page_tweaks";
                case PORT_SHEET_FIXES:      return "@page_fixes";
                case PORT_SHEET_GENERAL:    return "@page_general";
                case PORT_SHEET_HUD:        return "@page_hud";
                case PORT_SHEET_PORTOPTS:   return "@page_portopts";
                case PORT_SHEET_VIDEO:      return "@page_video";
                case PORT_SHEET_AUDIO:      return "@page_audio";
            }
            break;
    }
    return NULL;
}

/** The highlighted row's help line, NULL = no box: the row the open list or
 * edit belongs to, else the one under the cursor (never a tab). */
static const char *portSheetHelpText(void)
{
    s32 row;

    if (!portSheetHelpOn() || port_sheet_kind == PORT_SHEET_CREDITS
        || port_osk_open || portDlgIsOpen()
        || portBindCaptureActive())
    {
        return NULL;
    }
    if (port_sheet_list_row >= 0)
    {
        row = port_sheet_list_row;
    }
    else if (port_sheet_edit_row >= 0)
    {
        row = port_sheet_edit_row;
    }
    else if (port_sheet_highlighted >= 0 && !tab_prev_highlight && !tab_next_highlight && !tab_start_highlight)
    {
        row = portSheetSlotRow(port_sheet_highlighted);
    }
    else
    {
        return NULL;
    }
    if (row == -2)
    {
        return NULL;
    }
    {   /* GE_HELPTEXT=<text>: capture harness, never midas.ini - a long line to show the small font */
        const char *e = getenv("GE_HELPTEXT");

        if (e != NULL && e[0] != '\0')
        {
            return e;
        }
    }
    if (row >= 0 && port_sheet_row_kind[row] == SHROW_SOUNDTRACK)
    {
        return portSheetPoolRowHelp(port_sheet_row_bind[row]);
    }
    return portOptHelp(portSheetHelpKey(row));
}

/** The box's switch-on, in 60 Hz fields like the list's; it restarts each time the box appears. */
static void portSheetHelpTick(void)
{
    static f32 field;

    if (portSheetHelpText() == NULL)
    {
        port_sheet_help_anim = 0.0f;
        field = 0.0f;
        return;
    }
    field += portTickDelta;
    if (field > 4.0f) field = 4.0f;
    while (field >= 1.0f)
    {
        field -= 1.0f;
        port_sheet_help_anim += (port_sheet_help_anim < 1.0f) ? PORT_SHEET_ANIM_W : PORT_SHEET_ANIM_H;
        if (port_sheet_help_anim > 2.0f) port_sheet_help_anim = 2.0f;
    }
}

/**
 * The drop-down list's panel: a dark edge round opaque paper, and its CRT
 * switch-on (anim 0..1 a line grows from the centre, 1..2 it opens).
 * Fill rects are lower-right exclusive.
 */
Gfx *portSheetDrawPanel(Gfx *DL, s32 bx0, s32 by0, s32 bx1, s32 by1, f32 anim)
{
    const f32 aw = (anim < 1.0f) ? anim : 1.0f;
    const f32 ah = (anim > 1.0f) ? anim - 1.0f : 0.0f;
    const s32 cx = (bx0 + bx1) / 2;
    const s32 cy = (by0 + by1) / 2;

    {   /* the animated size as a WIDTH placed about the centre, not two
         * halves: at full size it is exactly the box above, odd or even */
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
    return DL;
}

#define PORT_SHEET_HELP_LINE 80
/** Word-wrap `text` to the box in one font; returns the lines it needs (more
 * than `maxlines` = it does not fit, and only the first `maxlines` are kept). */
static s32 portSheetHelpWrap(const char *text, s32 small, s32 maxlines, char out[][PORT_SHEET_HELP_LINE])
{
    const s32 maxw = PORT_SHEET_HELP_X1 - 1 - PORT_SHEET_LIST_PAD - PORT_SHEET_LABEL_X;
    struct fontchar *chars = small ? ptrFontBankGothicChars : ptrFontZurichBoldChars;
    struct font *font = small ? ptrFontBankGothic : ptrFontZurichBold;
    char cur[PORT_SHEET_HELP_LINE];
    char cand[PORT_SHEET_HELP_LINE + 2];
    s32 n = 0;

    cur[0] = '\0';
    while (*text != '\0')
    {
        s32 len = 0;
        s32 h = 0, w = 0;

        while (*text == ' ') text++;
        if (*text == '\n')
        {   /* a line of its own (SOUNDTRACK's Game / Artist) */
            if (n < maxlines)
            {
                snprintf(out[n], PORT_SHEET_HELP_LINE - 1, "%s", cur);
            }
            n++;
            cur[0] = '\0';
            text++;
            continue;
        }
        while (text[len] != '\0' && text[len] != ' ' && text[len] != '\n') len++;
        if (len == 0)
        {
            break;
        }
        snprintf(cand, sizeof(cand) - 1, "%s%s%.*s", cur, (cur[0] != '\0') ? " " : "", (int) len, text);
        strcat(cand, "\n");
        textMeasure(&h, &w, cand, chars, font, 0);
        if (w <= maxw || cur[0] == '\0')
        {
            cand[strlen(cand) - 1] = '\0';
            snprintf(cur, sizeof(cur), "%s", cand);
        }
        else
        {
            if (n < maxlines)
            {
                snprintf(out[n], PORT_SHEET_HELP_LINE - 1, "%s", cur);
            }
            n++;
            snprintf(cur, sizeof(cur), "%.*s", (int) len, text);
        }
        text += len;
    }
    if (cur[0] != '\0')
    {
        if (n < maxlines)
        {
            snprintf(out[n], PORT_SHEET_HELP_LINE - 1, "%s", cur);
        }
        n++;
    }
    return n;
}

/** The help box: the highlighted row's line, in the list's panel, on every folder sheet. */
static Gfx *portSheetDrawHelp(Gfx *DL)
{
    char lines[PORT_SHEET_HELP_SMALL_LINES][PORT_SHEET_HELP_LINE];
    const char *text = portSheetHelpText();
    s32 small = FALSE;
    s32 n, pitch, i, y;

    {   /* GE_HELPAUDIT=1 (dev): once, every help line through the sheet
         * font's wrap; the ones that would need the small font are logged */
        static s32 audited = -1;

        if (audited < 0)
        {
            audited = (getenv("GE_HELPAUDIT") != NULL) ? 0 : 1;
        }
        if (audited == 0)
        {
            s32 k, bad = 0;

            audited = 1;
            for (k = 0; k < portOptHelpCount(); k++)
            {
                const char *key = "";
                const char *t = portOptHelpAt(k, &key);

                if (t != NULL && portSheetHelpWrap(t, FALSE, PORT_SHEET_HELP_LINES, lines) > PORT_SHEET_HELP_LINES)
                {
                    printf("ge: helpaudit: SMALL %s | %s\n", key, t);
                    bad++;
                }
            }
            printf("ge: helpaudit: %d of %d lines need the small font\n", (int) bad, (int) portOptHelpCount());
        }
    }
    if (text == NULL)
    {
        return DL;
    }
    DL = portSheetDrawPanel(DL, PORT_SHEET_HELP_X0, PORT_SHEET_HELP_Y0, PORT_SHEET_HELP_X1, PORT_SHEET_HELP_Y1,
                            port_sheet_help_anim);
    if (port_sheet_help_anim < 2.0f)
    {
        return DL;   /* still switching on: the shell only */
    }
    n = portSheetHelpWrap(text, FALSE, PORT_SHEET_HELP_LINES, lines);
    pitch = PORT_SHEET_HELP_PITCH;
    if (n > PORT_SHEET_HELP_LINES)
    {   /* too long for the sheet's font: the watch's small one */
        small = TRUE;
        n = portSheetHelpWrap(text, TRUE, PORT_SHEET_HELP_SMALL_LINES, lines);
        pitch = PORT_SHEET_HELP_SMALL_PITCH;
        if (n > PORT_SHEET_HELP_SMALL_LINES)
        {   /* still too long: cut the last line */
            char *last = lines[PORT_SHEET_HELP_SMALL_LINES - 1];
            s32 len = (s32) strlen(last);

            n = PORT_SHEET_HELP_SMALL_LINES;
            for (; len > 0; len--)
            {
                char cut[PORT_SHEET_HELP_LINE + 8];
                s32 h = 0, w = 0;

                snprintf(cut, sizeof(cut), "%.*s...\n", (int) len, last);
                textMeasure(&h, &w, cut, ptrFontBankGothicChars, ptrFontBankGothic, 0);
                if (w <= PORT_SHEET_HELP_X1 - 1 - PORT_SHEET_LIST_PAD - PORT_SHEET_LABEL_X)
                {
                    snprintf(last, PORT_SHEET_HELP_LINE - 1, "%.*s...", (int) len, cut);
                    break;
                }
            }
        }
    }
    y = (PORT_SHEET_HELP_Y0 + PORT_SHEET_HELP_Y1) / 2 - (n * pitch) / 2;
    for (i = 0; i < n; i++)
    {
        s32 x = PORT_SHEET_LABEL_X;
        s32 ly = y + i * pitch;

        strcat(lines[i], "\n");
        DL = frontPrintText(DL, &x, &ly, lines[i], small ? ptrFontBankGothicChars : ptrFontZurichBoldChars,
                            small ? ptrFontBankGothic : ptrFontZurichBold, 0xFF, viGetX(), viGetY(), 0, 0);
    }
    return DL;
}

/** interface_menu1C_portsheet: an open value edit (a held ramp row) owns the tick.
 *  Returns 1 when it owns the tick (the caller returns). */
static s32 portSheetTickEdit(s32 press, s32 wheel)
{
    if (port_sheet_edit_row >= 0)
    {   /* THE EDIT OWNS THE TICK: the crosshair is pinned and only this row moves */
        const s32 erow = port_sheet_edit_row;

        if (press)
        {
            portSheetEditEnd(TRUE);
            sndPlaySfx((struct ALBankAlt_s *) g_musicSfxBufferPtr, DOOR_METAL_CLOSE2_SFX, NULL);
        }
        else if (joyGetButtonsPressedThisFrame(PLAYER_1, B_BUTTON))
        {
            portSheetEditEnd(FALSE);
            sndPlaySfx((struct ALBankAlt_s *) g_musicSfxBufferPtr, GUN_M60AMMGUN_3_SFX, NULL);
        }
        else
        {
            s32 stepped = 0;

            if (joyGetButtonsPressedThisFrame(PLAYER_1, R_JPAD | R_CBUTTONS))
            {
                portSheetStep(erow, 1);
                sndPlaySfx((struct ALBankAlt_s *) g_musicSfxBufferPtr, OPTION_CLICK2_SFX, NULL);
                stepped = 1;
            }
            else if (joyGetButtonsPressedThisFrame(PLAYER_1, L_JPAD | L_CBUTTONS))
            {
                portSheetStep(erow, -1);
                sndPlaySfx((struct ALBankAlt_s *) g_musicSfxBufferPtr, OPTION_CLICK2_SFX, NULL);
                stepped = 1;
            }
            if (stepped)
            {   /* the push is ALREADY SEEN: a keyboard A / D is the C button
                 * and the stick at once (portNavStickDir), and the ramp's
                 * new-push step made every tap two notches. A held key
                 * still ramps on at the proportional rate. */
                port_sheet_ramp_row = erow;
                port_sheet_ramp_bank = 0.0f;
                port_sheet_ramp_click = PORT_SHEET_RAMP_CLICK;
            }
            else if (wheel != 0)
            {
                portSheetStep(erow, (wheel > 0) ? 1 : -1);
                sndPlaySfx((struct ALBankAlt_s *) g_musicSfxBufferPtr, OPTION_CLICK2_SFX, NULL);
            }
            portSheetRampTick(erow);
        }
        /* PINNED, BOTH AXES: written after everything else has had its say, so
         * neither the stick nor the mouse can move it while the edit is open. */
        cursor_h_pos = port_sheet_edit_cx;
        cursor_v_pos = port_sheet_edit_cy;
        return 1;
    }
    return 0;
}

/** interface_menu1C_portsheet: an open drop-down list owns the tick.
 *  Returns 1 when it owns the tick (the caller returns). */
static s32 portSheetTickList(s32 press, s32 wheel, s32 dpy)
{
    if (port_sheet_list_row >= 0)
    {   /* THE LIST OWNS THE INPUT while it is up (and takes none while it animates shut) */
        if (!port_sheet_list_closing)
        {
            const s32 count = portSheetListCount(port_sheet_list_row);
            s32 x0, y0, w, n, e;
            s32 was = port_sheet_list_idx;

            portSheetListBox(&x0, &y0, &w, &n);
            /* Hover picks only on cursor motion (the on-screen keyboard's rule, port_osk_cursor_h);
             * otherwise a crosshair parked on the list re-picks its entry
             * before every button step. */
            static f32 listh = -1.0f, listv = -1.0f;
            const s32 cursormoved = (cursor_h_pos != listh || cursor_v_pos != listv);

            listh = cursor_h_pos;
            listv = cursor_v_pos;
            if (port_sheet_list_anim >= 2.0f && cursormoved)
            {   /* hover: an entry under the cursor is the highlight; elsewhere leaves it alone */
                for (e = 0; e < n; e++)
                {
                    const s32 ey = y0 + e * PORT_SHEET_ROW_PITCH;
                    if (cursor_h_pos >= (f32) x0 && cursor_h_pos <= (f32) (x0 + w)
                        && cursor_v_pos >= (f32) (ey - 1) && cursor_v_pos < (f32) (ey - 1 + PORT_SHEET_ROW_PITCH))
                    {
                        port_sheet_list_idx = port_sheet_list_scroll + e;
                    }
                }
            }
            /* a pad's D-pad steps the list too (portSheetDpadStep): it is
             * digital Move, so the button checks never saw it */
            const s32 dstep = dpy;
            const s32 look = portMenuLookSteps();                       /* the look stick's quick scroll */
            const u16 cup = portMenuLookActive() ? 0 : U_CBUTTONS;    /* ...not its C-button echo too */
            const u16 cdn = portMenuLookActive() ? 0 : D_CBUTTONS;

            if (look != 0)
            {
                port_sheet_list_idx += look;
                if (port_sheet_list_idx < 0) port_sheet_list_idx = 0;
                if (port_sheet_list_idx > count - 1) port_sheet_list_idx = count - 1;
                portSheetListScrollFollow();
            }
            else if ((joyGetButtonsPressedThisFrame(PLAYER_1, U_JPAD | cup) || dstep > 0) && port_sheet_list_idx > 0)
            {
                port_sheet_list_idx--;
                portSheetListScrollFollow();
            }
            else if ((joyGetButtonsPressedThisFrame(PLAYER_1, D_JPAD | cdn) || dstep < 0) && port_sheet_list_idx < count - 1)
            {
                port_sheet_list_idx++;
                portSheetListScrollFollow();
            }
            else if (wheel != 0 && count > n)
            {   /* the wheel scrolls the window, not the highlight (the watch's rule) */
                port_sheet_list_scroll -= wheel;
                if (port_sheet_list_scroll > count - n) port_sheet_list_scroll = count - n;
                if (port_sheet_list_scroll < 0) port_sheet_list_scroll = 0;
            }
            if (port_sheet_list_idx != was)
            {
                sndPlaySfx((struct ALBankAlt_s *) g_musicSfxBufferPtr, OPTION_CLICK2_SFX, NULL);
            }
            if (press)
            {   /* A picks the highlight WHEREVER the cursor is: a pad's cursor never left the label */
                portSheetPick(port_sheet_list_row, port_sheet_list_idx);
                portSheetListClose();
                sndPlaySfx((struct ALBankAlt_s *) g_musicSfxBufferPtr, DOOR_METAL_CLOSE2_SFX, NULL);
            }
            else if (joyGetButtonsPressedThisFrame(PLAYER_1, B_BUTTON))
            {
                portSheetListClose();
                sndPlaySfx((struct ALBankAlt_s *) g_musicSfxBufferPtr, GUN_M60AMMGUN_3_SFX, NULL);
            }
        }
        {   /* A key that also drives the stick (W A S D, see portNavStickDir)
             * doesn't drag the crosshair down the list, so one press steps
             * exactly one entry; a real thumbstick and the mouse still point. */
            const f32 lx = cursor_h_pos;
            const f32 ly = cursor_v_pos;

            frontUpdateControlStickPosition();
            if (portVideoKbdStickDown())
            {
                cursor_h_pos = lx;
                cursor_v_pos = ly;
            }
        }
        return 1;
    }
    return 0;
}

/** interface_menu1C_portsheet: the on-screen keyboard owns the tick.
 *  Returns 1 when it owns the tick (the caller returns). */
static s32 portSheetTickOsk(void)
{
    if (port_osk_open)
    {   /* THE KEYBOARD OWNS THE TICK, and the crosshair is pinned under it the
         * way the locked edit pins it - the pad that is typing is the pad that
         * would otherwise be moving the cursor off the panel. The mouse still
         * moves it (portOskCursorFollow). */
        const s32 wasTyping = port_osk_typing;

        if (portOskTick())
        {
            if (port_osk_done > 0 && !portInputLayoutSaveCurrent(PORT_SHEET_LAYOUT_DEV, port_osk_text))
            {   /* The save refused the name (or failed): keep the keyboard open
                 * with it, and keep SDL text input running so a typing physical
                 * keyboard keeps typing instead of Enter falling through to
                 * binds. */
                port_osk_open = TRUE;
                port_osk_done = 0;
                if (wasTyping)
                {
                    port_osk_typing = TRUE;
                    portTextInputStart();
                }
            }
        }
        frontUpdateControlStickPosition();
        portOskCursorFollow();
        return 1;
    }
    return 0;
}

/** interface_menu1C_portsheet: an open question box owns the tick; its answer
 *   is acted on here.
 *  Returns 1 when it owns the tick (the caller returns). */
static s32 portSheetTickDialog(void)
{
    if (portDlgIsOpen())
    {   /* THE QUESTION OWNS THE TICK. Nothing under it moves - that is what
         * makes it worth asking - so the sheet takes no input at all here. */
        if (portDlgTick())
        {
            if (port_sheet_n64note)
            {   /* read (OK or B, once the hold ran out): never again */
                port_sheet_n64note = FALSE;
                portInputOptionSet("n64_bind_notice", 1);
                portVideoIniSetKey("n64_bind_notice", "1");
                return 1;
            }
            if (port_sheet_manage_open)
            {   /* save / delete / cancel, by index; a two-answer box (no
                 * user layout to delete) is save / cancel */
                const s32 pick = portDlgPick();

                port_sheet_manage_open = FALSE;
                if (pick == 0)
                {   /* seeded only with the player's OWN layout - a
                     * shipped name would be cut to the field and saved as a
                     * same-named user copy */
                    portOskOpen("SAVE CONFIG AS", (portSheetDelLayoutIdx() >= 0) ? portInputLayoutActive(PORT_SHEET_LAYOUT_DEV) : NULL);
                }
                else if (pick == 1 && port_sheet_del_idx >= 0)
                {
                    portInputLayoutDelete(port_sheet_del_idx);
                    portSheetBuild(port_sheet_kind);   /* the bind config row's list changed */
                }
            }
            else if (port_sheet_resetall_step != 0)
            {

                if (!portDlgSaidYes())
                {
                    port_sheet_resetall_step = 0;
                }
                else if (port_sheet_resetall_step == 1)
                {   /* asked twice: it puts back every setting on every page */
                    port_sheet_resetall_step = 2;
                    portDlgOpen("Are you sure?\n", "Yes\n", "No\n", 0);
                }
                else
                {
                    port_sheet_resetall_step = 0;
                    portOptResetDefaults();
                    portSheetBuild(port_sheet_kind);   /* the rows read the defaults */
                }
            }
            else if (port_sheet_reset_open)
            {

                port_sheet_reset_open = FALSE;
                if (portDlgSaidYes())
                {
                    portBindResetDefaults(port_sheet_bind_dev);
                    portSheetBuild(port_sheet_kind);   /* the bind rows read the new binds */
                }
            }
            else if (portDlgSaidYes() && port_sheet_del_idx >= 0)
            {
                portInputLayoutDelete(port_sheet_del_idx);
            }
            port_sheet_del_idx = -1;
        }
        return 1;
    }
    return 0;
}

/** interface_menu1C_portsheet: an armed device assign owns the tick.
 *  Returns 1 when it owns the tick (the caller returns). */
static s32 portSheetTickAssign(void)
{
    {   /* AN ARMED DEVICE ASSIGN OWNS THE TICK, like a bind capture: every
         * pad is blanked while we listen, and the press that answers must
         * not also confirm the row. The crosshair is pinned for the same
         * reason. */

        if (portInputAssignActive())
        {
            const f32 hx = cursor_h_pos;
            const f32 hy = cursor_v_pos;

            if (portInputAssignTick())
            {
                const s32 dev = portInputAssignTake();

                portSheetSeedDevices();   /* a pad may have moved between players */
                port_sheet_swallow_press = TRUE;
                if (dev >= 0)
                {
                    port_sheet_bind_dev = dev;
                    sndPlaySfx((struct ALBankAlt_s *) g_musicSfxBufferPtr, GUN_M60AMMGUN_3_SFX, NULL);
                }
                portSheetBuild(port_sheet_kind);   /* the device's own pages and list */
            }
            frontUpdateControlStickPosition();
            cursor_h_pos = hx;
            cursor_v_pos = hy;
            return 1;
        }
    }
    return 0;
}

static f32 caphold;   /* player 1's hold while another pad's capture is armed */

/** interface_menu1C_portsheet: an armed bind capture owns the tick.
 *  Returns 1 when it owns the tick (the caller returns). */
static s32 portSheetTickBindCapture(s32 del)
{
    if (portBindCaptureActive())
    {   /* An armed capture owns the tick, so the input being bound can't also
         * confirm the row or steer the cursor off it. B cancels. */
        const f32 hx = cursor_h_pos;
        const f32 hy = cursor_v_pos;

        if (del)
        {   /* Delete while armed: unbind the row being bound */
            const s32 r = (port_sheet_highlighted >= 0) ? portSheetSlotRow(port_sheet_highlighted) : -2;

            portBindCaptureCancel();
            if (r >= 0 && port_sheet_row_kind[r] == SHROW_BIND
                && portBindUnbind(port_sheet_bind_dev, port_sheet_row_bind[r]))
            {
                sndPlaySfx((struct ALBankAlt_s *) g_musicSfxBufferPtr, GUN_M60AMMGUN_3_SFX, NULL);
            }
        }
        else if (joyGetButtonsPressedThisFrame(PLAYER_1, B_BUTTON))
        {
            portBindCaptureCancel();
            sndPlaySfx((struct ALBankAlt_s *) g_musicSfxBufferPtr, GUN_M60AMMGUN_3_SFX, NULL); /* every other B on the sheet makes a sound
                                                                                                * too */
        }
        else
        {   /* When the capture listens to another pad, player 1's held button
             * (the A that armed it, or the mouse) is counted here, since the
             * engine only times the captured pad; on player 1's own pad this
             * reads 0 and the engine's count is used. */
            if (joyGetButtons(PLAYER_1, 0xFFFF))
            {
                caphold += g_GlobalTimerDelta;
            }
            else
            {
                caphold = 0.0f;
            }
            if (caphold >= 180.0f)
            {
                const s32 r = (port_sheet_highlighted >= 0) ? portSheetSlotRow(port_sheet_highlighted) : -2;

                caphold = 0.0f;
                portBindCaptureCancel();
                if (r >= 0 && port_sheet_row_kind[r] == SHROW_BIND
                    && portBindUnbind(port_sheet_bind_dev, port_sheet_row_bind[r]))
                {
                    sndPlaySfx((struct ALBankAlt_s *) g_musicSfxBufferPtr, GUN_M60AMMGUN_3_SFX, NULL);
                }
                port_sheet_swallow_press = TRUE;   /* the held button must not arm it again */
            }
            else
            {
                portBindCaptureTick();
            }
        }
        frontUpdateControlStickPosition();
        cursor_h_pos = hx;
        cursor_v_pos = hy;
        return 1;
    }
    return 0;
}

void interface_menu1C_portsheet(void)
{
    const s32 bwaitlive = port_sheet_bwait_live;   /* before any early return */
    s32 slot;
    s32 row;
    s32 press;
    s32 wheel;
    s32 del;
    s32 page_back = FALSE;
    s32 page_on = FALSE;
    s32 leave = FALSE;
    s32 dpx;
    s32 dpy;

    viSetFovY(FOV_Y_F);
    viSetAspect(ASPECT_RATIO_SD);
    viSetZRange(100.0f, 10000.0f);
    viSetUseZBuf(FALSE);

    disable_all_switches(walletinst[0]);
    set_item_visibility_in_objinstance(walletinst[0], SW_TABS, 1);
    set_item_visibility_in_objinstance(walletinst[0], SW_BLANK, 1);
    set_item_visibility_in_objinstance(walletinst[0], SW_CLASSIFIED, 1);

    portSheetListAnimTick();
    portSheetHelpTick();
    press = joyGetButtonsPressedThisFrame(PLAYER_1, START_BUTTON|Z_TRIG|A_BUTTON);
    wheel = portMouseWheelSteps();
    portSheetDpadStep(&dpx, &dpy);   /* every tick, before any early return: it tracks the press edge */
    port_sheet_bwait_live = FALSE;   /* set again only if this tick reaches the B check */
    /* the Delete edge is read ONCE, here, every tick and before any early
     * return: a press made while an assign, a dialog, the on-screen keyboard
     * or a list owns the tick, or over a row that is not a bind, is spent
     * now - never banked for the next bind row the cursor crosses */
    del = portVideoDeleteEdge();
    if (port_sheet_kind == PORT_SHEET_MPCHEATS)
    {   /* Rare's cheat menu, not a sheet (with menu15's, below) */
        portMpCheatsTick(press, wheel, dpx, dpy);
        return;
    }
    {   /* Hotplug under a device page: the page holds a device index, and a
         * plug or unplug in a lower slot puts another player's pad behind it.
         * When the slot behind an unchanged index moves, drop anything armed
         * for the old pad and re-derive every player's device. */
        static s32 lastDev = -1;
        static s32 lastSlot = -2;
        const s32 devpage = port_sheet_kind == PORT_SHEET_PLAYER || port_sheet_kind == PORT_SHEET_BINDS
                         || port_sheet_kind == PORT_SHEET_PAD || port_sheet_kind == PORT_SHEET_MOUSEKB
                         || port_sheet_kind == PORT_SHEET_GYRO || port_sheet_kind == PORT_SHEET_HAPTICS
                         || port_sheet_kind == PORT_SHEET_CTLGENERAL;

        if (devpage && port_sheet_bind_dev == lastDev && portInputDeviceSlot(port_sheet_bind_dev) != lastSlot
            && !portInputAssignActive())
        {
            portBindCaptureCancel();
            portSheetListCloseNow();
            portOskClose();
            portSheetSeedDevices();
            portSheetBuild(port_sheet_kind);
        }
        lastDev = port_sheet_bind_dev;
        lastSlot = portInputDeviceSlot(port_sheet_bind_dev);
    }
    if (port_sheet_swallow_press)
    {   /* the key or button that just answered a device assign is still
         * down: it must not confirm the row it was pressed over (which
         * would arm the assign again). Swallow until everything is up. */
        if (joyGetButtons(PLAYER_1, START_BUTTON|Z_TRIG|A_BUTTON))
        {
            press = 0;
        }
        else
        {
            port_sheet_swallow_press = FALSE;
        }
    }

    if (portSheetTickBindCapture(del))
    {
        return;
    }
    caphold = 0.0f;

    if (portSheetTickAssign())
    {
        return;
    }

    if (portSheetTickDialog())
    {
        return;
    }


    if (portSheetTickOsk())
    {
        return;
    }

    if (portSheetTickList(press, wheel, dpy))
    {
        return;
    }

    if (portSheetTickEdit(press, wheel))
    {
        return;
    }

    if (dpy != 0)
    {   /* D-pad up / down jumps the crosshair to the middle of the next row's
         * band in that direction, from anywhere including a tab;
         * A and every other gesture then work on it unchanged. */
        s32 cur = -1;
        s32 best = -1;
        s32 s;

        for (s = 0; s < portSheetSlotCount(); s++)
        {
            if (!portSheetSlotInert(s) && portSheetSlotHit(s, (s32) cursor_h_pos, (s32) cursor_v_pos))
            {
                cur = s;
            }
        }
        if (port_sheet_twocol)
        {   /* TWO COLUMNS: walk the slots in order - down the left column,
             * on into the right - and take the crosshair to that column */
            const s32 step = (dpy < 0) ? 1 : -1;

            best = (cur >= 0) ? cur + step : ((dpy < 0) ? 0 : portSheetSlotCount() - 1);
            while (best >= 0 && best < portSheetSlotCount() && portSheetSlotInert(best))
            {
                best += step;   /* over the empty end of the left column */
            }
            if (best < 0 || best >= portSheetSlotCount())
            {
                best = -1;
            }
            if (best >= 0)
            {
                cursor_h_pos = (f32) (portSheetSlotLabelX(best) + 8);
            }
        }
        for (s = 0; s < PORT_SHEET_SLOTS && !port_sheet_twocol; s++)
        {
            const s32 sy = portSheetSlotY(s);
            if (portSheetSlotInert(s))
            {
                continue;
            }
            if (dpy < 0 && ((cur >= 0) ? sy > portSheetSlotY(cur) : sy > (s32) cursor_v_pos)
                && (best < 0 || sy < portSheetSlotY(best)))
            {
                best = s;   /* the nearest row below */
            }
            if (dpy > 0 && ((cur >= 0) ? sy < portSheetSlotY(cur) : sy < (s32) cursor_v_pos)
                && (best < 0 || sy > portSheetSlotY(best)))
            {
                best = s;   /* the nearest row above */
            }
        }
        if (best >= 0)
        {
            cursor_v_pos = (f32) (portSheetSlotY(best) - 1 + portSheetPitch() / 2);
            if (cursor_h_pos > TABS_LEFT_EDGE)
            {   /* the tabs are the whole right-hand column: off them, onto the value */
                cursor_h_pos = (f32) PORT_SHEET_VALUE_X;
            }
            sndPlaySfx((struct ALBankAlt_s *) g_musicSfxBufferPtr, OPTION_CLICK2_SFX, NULL);
        }
    }

    tab_prev_highlight = FALSE;
    tab_next_highlight = FALSE;
    tab_start_highlight = FALSE;
    port_sheet_highlighted = -1;
    if (frontCheckCursorOnPreviousTab())
    {
        tab_prev_highlight = TRUE;
        if (press)
        {
            page_back = TRUE;
        }
    }
    else if (port_sheet_kind == PORT_SHEET_PORTOPTS && frontCheckCursorOnStartTab())
    {   /* the RESET ALL tab: every setting back to its default (binds are kept),
         * after two questions that both start on No */
        tab_start_highlight = TRUE;
        if (press)
        {
            port_sheet_resetall_step = 1;
            portDlgOpen("Reset All Settings?\n", "Yes\n", "No\n", 0);
        }
    }
    else if (port_sheet_kind == PORT_SHEET_MPRANDOM && frontCheckCursorOnStartTab())
    {   /* OK: Random is the arena, its order shuffled anew; on to the setup screen */
        tab_start_highlight = TRUE;
        if (press)
        {
            extern void portMpRandConfirm(void);

            sndPlaySfx((struct ALBankAlt_s *) g_musicSfxBufferPtr, DOOR_METAL_CLOSE_SFX, NULL);
            portMpRandConfirm();
            frontChangeMenu(MENU_MP_OPTIONS, FALSE);
            return;
        }
    }
    else if (port_sheet_kind == PORT_SHEET_MPOPTS && frontCheckCursorOnStartTab())
    {   /* SOUNDTRACK: a deathmatch's music (Murk 2026-12-07) */
        tab_start_highlight = TRUE;
        if (press)
        {
            sndPlaySfx((struct ALBankAlt_s *) g_musicSfxBufferPtr, DOOR_METAL_CLOSE_SFX, NULL);
            portSheetOpen(PORT_SHEET_SOUNDTRACK);
            return;
        }
    }
    else if (!port_sheet_twocol && port_sheet_kind != PORT_SHEET_CREDITS && !PORT_SHEET_IS_NET(port_sheet_kind)
             && port_sheet_kind != PORT_SHEET_VIDEO   /* its top tab is CLASSIC, below */
             && frontCheckCursorOnStartTab())
    {   /* the OPTIONS tab: straight back to the folder from any page (Gameplay Options and ONLINE have none) */
        tab_start_highlight = TRUE;
        if (press)
        {
            leave = TRUE;
        }
    }
    else if (port_sheet_kind == PORT_SHEET_CREDITS && frontCheckCursorOnStartTab())
    {   /* the "1997" tab (top): the end credits and the cast parade */
        tab_start_highlight = TRUE;
        if (press)
        {
            sndPlaySfx((struct ALBankAlt_s *) g_musicSfxBufferPtr, DOOR_METAL_CLOSE_SFX, NULL);
            portCreditsRoll();
            return;
        }
    }
    else if (port_sheet_kind == PORT_SHEET_MPOPTS && frontCheckCursorOnNextTab())
    {   /* the CHEATS tab (middle): every solo cheat for this match */
        tab_next_highlight = TRUE;
        if (press)
        {
            sndPlaySfx((struct ALBankAlt_s *) g_musicSfxBufferPtr, DOOR_METAL_CLOSE_SFX, NULL);
            portSheetOpen(PORT_SHEET_MPCHEATS);
            return;
        }
    }
    else if (port_sheet_kind == PORT_SHEET_VIDEO && frontCheckCursorOnStartTab())
    {   /* the CLASSIC tab: which parts Classic Mode applies. Picks not yet
         * applied here are dropped, as leaving the page does. On the TOP tab
         * (Murk 2026-12-09, Rare's rule: the middle tab is NEXT and nothing
         * else), in place of this page's OPTIONS. */
        tab_start_highlight = TRUE;
        if (press)
        {
            sndPlaySfx((struct ALBankAlt_s *) g_musicSfxBufferPtr, DOOR_METAL_CLOSE_SFX, NULL);
            portSheetPendingClear();
            portSheetOpen(PORT_SHEET_CLASSIC);
            return;
        }
    }
    else if (port_sheet_page < port_sheet_pages - 1 && frontCheckCursorOnNextTab())
    {
        tab_next_highlight = TRUE;
        if (press)
        {
            page_on = TRUE;
        }
    }
    else
    {   /* the slot whose band (its line, one above to the next line) holds the cursor */
        for (slot = 0; slot < portSheetSlotCount(); slot++)
        {
            if (!portSheetSlotInert(slot) && portSheetSlotHit(slot, (s32) cursor_h_pos, (s32) cursor_v_pos))
            {
                port_sheet_highlighted = slot;
                break;
            }
        }
    }

    slot = port_sheet_highlighted;
    if (port_sheet_kind == PORT_SHEET_SOUNDTRACK)
    {   /* the track under the cursor plays after half a second (port_soundtrack.c) */
        const s32 r = (slot >= 0) ? portSheetSlotRow(slot) : -1;

        portSoundtrackHover((r >= 0 && port_sheet_row_kind[r] == SHROW_SOUNDTRACK && port_sheet_row_bind[r] > 0 && !portSheetRowDisabled(r)) ? port_sheet_row_bind[r] : 0);
    }
    { /* Unbind on a bind row: Delete, or any button held two seconds (120
       * fields); a hold that began as the A that armed a capture is counted by
       * the capture engine instead (portInputPadCaptureHoldLong). Use a float
       * accumulator: g_GlobalTimerDelta hovers around 1.0 and (s32)0.9999 is
       * zero. */
        const s32 r = (slot >= 0) ? portSheetSlotRow(slot) : -2;
        const s32 onbind = (r >= 0 && port_sheet_row_kind[r] == SHROW_BIND);

        /* On a bind row, B backs out on release, so a two-second hold can unbind instead.
         * Injected B (right mouse button, Escape, Menu Back) is an edge with no
         * level, so it still backs out at once. */
        if (!bwaitlive)
        {
            port_sheet_bwait = FALSE;
        }
        port_sheet_bwait_live = TRUE;
        if (port_sheet_bwait)
        {
            if (!joyGetButtons(PLAYER_1, B_BUTTON))
            {
                port_sheet_bwait = FALSE;
                if (!port_sheet_bunbound)
                {
                    page_back = TRUE;
                }
            }
        }
        else if (joyGetButtonsPressedThisFrame(PLAYER_1, B_BUTTON))
        {
            if (onbind && joyGetButtons(PLAYER_1, B_BUTTON))
            {
                port_sheet_bwait = TRUE;
                port_sheet_bunbound = FALSE;
            }
            else
            {
                page_back = TRUE;
            }
        }
        {
            static f32 holdany;
            static s32 firedany;
            /* a hold belongs to the row it was PRESSED on (the watch's
             * rule): -1 = nothing held, -2 = spent (began off a bind row, or
             * the row, page or sheet changed under it) */
            static s32 holdkey = -1;
            const s32 key = onbind ? (port_sheet_kind * 4096 + port_sheet_page * 64 + r) : -2;

            if (!joyGetButtons(PLAYER_1, 0xFFFF))
            {
                holdkey = -1;
            }
            else if (holdkey == -1)
            {
                holdkey = key;
            }
            else if (holdkey != key)
            {
                holdkey = -2;
            }
            if (onbind && del)
            {
                if (portBindUnbind(port_sheet_bind_dev, port_sheet_row_bind[r]))
                {
                    sndPlaySfx((struct ALBankAlt_s *) g_musicSfxBufferPtr, GUN_M60AMMGUN_3_SFX, NULL);
                }
            }
            if (onbind && joyGetButtons(PLAYER_1, 0xFFFF) && holdkey == key)
            {
                holdany += g_GlobalTimerDelta;
                if (holdany >= 120.0f && !firedany)   /* two seconds */
                {
                    firedany = TRUE;
                    port_sheet_bunbound = TRUE;   /* a held B's release must not back out now */
                    if (portBindUnbind(port_sheet_bind_dev, port_sheet_row_bind[r]))
                    {
                        sndPlaySfx((struct ALBankAlt_s *) g_musicSfxBufferPtr, GUN_M60AMMGUN_3_SFX, NULL);
                    }
                }
            }
            else
            {
                holdany = 0.0f;
                firedany = FALSE;
            }
        }
    }

    row = (slot >= 0) ? portSheetSlotRow(slot) : -2;
    if (row != -2 && !page_back && !page_on && !leave && !portSheetRowDisabled(row))
    {
        if (press)
        {
            if (row == -1)
            {
                portSheetApply();
            }
            else if (portSheetListCount(row) > 0)
            {
                portSheetListOpen(row, slot);
            }
            else if (port_sheet_row_kind[row] == SHROW_SOUNDTRACK)
            {
                portSheetPoolRowStep(port_sheet_row_bind[row], 1);
            }
            else if (port_sheet_row_kind[row] == SHROW_SAVELAYOUT)
            {
                if (portInputDeviceCount() > 1)
                {
                    portOskOpen("SAVE LAYOUT AS", (portSheetDelLayoutIdx() >= 0) ? portInputLayoutActive(PORT_SHEET_LAYOUT_DEV) : NULL); /* seeded only with the player's own layout
                                                                                                                                          * name */
                }
            }
            else if (port_sheet_row_kind[row] == SHROW_PLAYERPICK)
            {
                port_sheet_player = port_sheet_row_bind[row];
                portSheetOpen(PORT_SHEET_PLAYER);
            }
            else if (port_sheet_row_kind[row] == SHROW_GOBINDS)
            {
                portSheetOpen(PORT_SHEET_BINDS);
            }
            else if (port_sheet_row_kind[row] == SHROW_RESETBINDS)
            {   /* the Exit prompt's window; starts on No - it throws away every bind */
                port_sheet_reset_open = TRUE;
                portDlgOpen("Reset All Binds?\n", "Yes\n", "No\n", 0);
            }
            else if (port_sheet_row_kind[row] == SHROW_GOSHEET)
            {
                if (port_sheet_has_apply)
                {   /* VIDEO -> RENDERER: unapplied picks are kept by row number,
                     * so they are dropped, as the CLASSIC tab and Back do */
                    portSheetPendingClear();
                }
                portSheetOpen(port_sheet_row_bind[row]);
            }
            else if (port_sheet_row_kind[row] == SHROW_BIND)
            {   /* ADDS to the binding rather than replacing it, so one action can
                 * have several inputs; UNBIND is its own gesture, below. */
                portBindCaptureBegin(port_sheet_bind_dev, port_sheet_row_bind[row]);
            }
            else if (port_sheet_row_kind[row] == SHROW_BINDDEV)
            {   /* "press a button on the device": the pad
                 * that answers is pinned to this player's slot */

                portInputAssignBegin(port_sheet_player);
            }
            else if (port_sheet_row_kind[row] == SHROW_BINDMODE
                     || port_sheet_row_kind[row] == SHROW_CTRLSTYLE)
            {
                portSheetStep(row, 1);
            }
            else if (port_sheet_row_kind[row] == SHROW_MANAGELAYOUT)
            {   /* save / delete / cancel, starting on cancel so a stray press never deletes;
                 * Delete is only offered for a layout the player made. */
                static const char *const three[3] = { "Save\n", "Delete\n", "Cancel\n" };
                static const char *const two[2] = { "Save\n", "Cancel\n" };

                port_sheet_del_idx = portSheetDelLayoutIdx();
                port_sheet_manage_open = TRUE;
                if (port_sheet_del_idx >= 0)
                {
                    portDlgOpenN("Manage Config\n", three, 3, 2);
                }
                else
                {
                    portDlgOpenN("Manage Config\n", two, 2, 1);
                }
            }
            else if (port_sheet_row_kind[row] == SHROW_DELLAYOUT)
            {   /* the dialog's second caller. Default answer is NO - this one
                 * throws away something the player made. */
                port_sheet_del_idx = portSheetDelLayoutIdx();
                if (port_sheet_del_idx >= 0)
                {   /* snprintf, not sprintf: the name comes out of a layout
                     * FILE, and a downloaded or hand-edited one never went
                     * through the keyboard's 12-character cap */
                    char q[96];

                    snprintf(q, sizeof(q), "Delete %s?\n", portInputLayoutName(port_sheet_del_idx));
                    portDlgOpen(q, "Yes\n", "No\n", 0);
                }
            }
            else if (port_sheet_row_kind[row] == SHROW_OPT
                     && portOptIsRanged(port_sheet_row_opt[row]))
            {
                portSheetEditBegin(row);
            }
            else
            {
                portSheetStep(row, 1);   /* a toggle: A is the whole interaction */
            }
            sndPlaySfx((struct ALBankAlt_s *) g_musicSfxBufferPtr, DOOR_METAL_CLOSE2_SFX, NULL);
        }
        else if (row >= 0 && (joyGetButtonsPressedThisFrame(PLAYER_1, R_JPAD | R_CBUTTONS) || dpx > 0))
        {   /* a pad's D-pad left / right changes the value too (portSheetDpadStep) */
            portSheetStep(row, 1);
            sndPlaySfx((struct ALBankAlt_s *) g_musicSfxBufferPtr, OPTION_CLICK2_SFX, NULL);
        }
        else if (row >= 0 && (joyGetButtonsPressedThisFrame(PLAYER_1, L_JPAD | L_CBUTTONS) || dpx < 0))
        {
            portSheetStep(row, -1);
            sndPlaySfx((struct ALBankAlt_s *) g_musicSfxBufferPtr, OPTION_CLICK2_SFX, NULL);
        }
        else if (row >= 0 && wheel != 0)
        {
            portSheetStep(row, (wheel > 0) ? 1 : -1);
            sndPlaySfx((struct ALBankAlt_s *) g_musicSfxBufferPtr, OPTION_CLICK2_SFX, NULL);
        }
    }
    frontUpdateControlStickPosition();

    if (leave)
    {
        sndPlaySfx(g_musicSfxBufferPtr, DOOR_METAL_CLOSE2_SFX, 0);
        portSheetLeave(FALSE);
    }
    else if (page_on)
    {
        port_sheet_page++;
        sndPlaySfx(g_musicSfxBufferPtr, DOOR_METAL_CLOSE_SFX, 0);
    }
    else if (page_back)
    {
        sndPlaySfx(g_musicSfxBufferPtr, DOOR_METAL_CLOSE2_SFX, 0);
        if (port_sheet_page > 0)
        {
            port_sheet_page--;   /* a page back keeps a pending pick */
        }
        else if (!portSheetUp())
        {
            portSheetLeave(TRUE);   /* nothing above this one: out to the folder (or the hub that opened it) */
        }
    }
}

static Gfx *portSheetDrawList(Gfx *DL)
{
    const s32 count = portSheetListCount(port_sheet_list_row);
    const s32 live = portSheetListLive(port_sheet_list_row);
    s32 x0, y0, w, n, e;

    portSheetListBox(&x0, &y0, &w, &n);

    /* THE CRT SWITCH-ON (portSheetDrawPanel). Leave one pixel of paper between
     * the edge and the bands on all four sides: the box is x0-1 .. x0+w+1 and
     * y0-3 .. last+16. */
    DL = portSheetDrawPanel(DL, x0 - 1, y0 - 3, x0 + w + 1, y0 + (n - 1) * PORT_SHEET_ROW_PITCH + 16, port_sheet_list_anim);
    if (port_sheet_list_anim < 2.0f)
    {
        return DL; /* still opening or closing: the shell only */
    }

    /* the value in use gets a band, drawn before the text so the text sits on top */
    if (live >= port_sheet_list_scroll && live < port_sheet_list_scroll + n)
    {
        const s32 ly = y0 + (live - port_sheet_list_scroll) * PORT_SHEET_ROW_PITCH;
        DL = microcode_constructor_related_to_menus(DL, x0 + 1, ly - 1, x0 + w - 1, ly + 0xE, PORT_SHEET_COL_LIST_LIVE);
    }
    for (e = 0; e < n; e++)
    {
        const s32 idx = port_sheet_list_scroll + e;
        const s32 ey = y0 + e * PORT_SHEET_ROW_PITCH;
        char *text = (char *) portSheetListTextAt(port_sheet_list_row, idx);
        s32 x = x0 + PORT_SHEET_LIST_PAD;
        s32 y = ey;

        if (idx == port_sheet_list_idx)
        {
            DL = microcode_constructor_related_to_menus(DL, x0 + 1, ey - 1, x0 + w - 1, ey + 0xE, PORT_SHEET_COL_LIST_HOT);
            DL = frontPrintText(DL, &x, &y, text, ptrFontZurichBoldChars, ptrFontZurichBold, -1, viGetX(), viGetY(), 0, 0);
        }
        else
        {
            DL = frontPrintText(DL, &x, &y, text, ptrFontZurichBoldChars, ptrFontZurichBold, 0xFF, viGetX(), viGetY(), 0, 0);
        }
    }
    /* more above / more below: three stacked bars narrowing away from the list */
    {
        const s32 ax = x0 + w - 7;
        s32 k;

        if (port_sheet_list_scroll > 0)
        {
            for (k = 0; k < 3; k++)
            {
                DL = microcode_constructor_related_to_menus(DL, ax + k, y0 + k, ax + 6 - k, y0 + k + 1, 0x000000FF);
            }
        }
        if (port_sheet_list_scroll + n < count)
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

/* ---- the CREDITS sheet ------------------------------------------------------
 *
 * One string per paragraph, wrapped here to the paper's width, so editing the
 * credits never means re-breaking lines by hand; "" is a blank line. The second
 * line is built, not typed: the platform name and build stamp come from
 * sysstubs.c, the same ones the legal screen shows.
 *
 * The credits use their own pitch: 15 units for a line of text and 6 for a
 * blank one, ending at y ~305, just inside the picture (the frontend is
 * letterboxed below ~314). Do not go under 15: the underscore in "ben_GEDepot"
 * sits low enough to overlap the next line at a smaller pitch. If the text
 * grows past the paper, narrow the gaps or split it over two pages. */
#define PORT_CREDITS_WIDTH      318   /* label x 0x37 to just short of the tabs */
#define PORT_CREDITS_PITCH      15
#define PORT_CREDITS_GAP        6

static const char *const port_credits_text[] = {
    "Project Midas",
    NULL,   /* "<platform> Build <stamp>" - see portSheetDrawCredits */
    "",
    "James Bond has returned August 17th 2026.",
    "",
    "A port based on the GoldenEye 007 decompilation by kholdfuzion.",
    "With contributions by Luchador, Trevor, AXDOOMER and many others.",
    "",
    "",
    "",
    "Developed by Murk17 and AXDOOMER.",
    "Tournament Edition by Wreck.",   /* Murk 2026-12-17 */
    "",
    "",   /* an extra line break below Developed by */
    "Project Midas logos and additional textures by Redvox57.",
    "",
    "Alpha tested by AdzyIn3D, Al, ben_GEDepot, EternallyAries, Graslu00, Paracusia, Raf, Redvox57, Scott, TH126, ShootersForever and ZKA.",
};


/* lines[] word-wrapped down the paper from PORT_SHEET_ROW_Y0 at the credits'
 * own pitch; a NULL line prints nullText, an empty one is a gap. */
static Gfx *portDrawCreditsLines(Gfx *DL, const char *const *lines, s32 n, const char *nullText)
{
    s32 y = PORT_SHEET_ROW_Y0;
    s32 p;

    for (p = 0; p < n; p++)
    {
        const char *src = (lines[p] != NULL) ? lines[p] : nullText;
        char line[160];
        s32 len = 0;

        if (src[0] == '\0')
        {
            y += PORT_CREDITS_GAP;
            continue;
        }
        line[0] = '\0';
        while (*src != '\0')
        {   /* one word at a time: keep it if the line still fits, else flush */
            char trial[160];
            s32 wl = 0;
            s32 th = 0, tw = 0;

            while (src[wl] != '\0' && src[wl] != ' ')
            {
                wl++;
            }
            if (len + wl + 3 >= (s32) sizeof(trial))
            {
                break;
            }
            sprintf(trial, "%s%s%.*s\n", line, (len > 0) ? " " : "", (int) wl, src);
            textMeasure(&th, &tw, trial, ptrFontZurichBoldChars, ptrFontZurichBold, 0);
            if (tw > PORT_CREDITS_WIDTH && len > 0)
            {
                s32 x = PORT_SHEET_LABEL_X;
                s32 ly = y;

                strcat(line, "\n");
                DL = frontPrintText(DL, &x, &ly, line, ptrFontZurichBoldChars, ptrFontZurichBold, 0xFF, viGetX(), viGetY(), 0, 0);
                y += PORT_CREDITS_PITCH;
                line[0] = '\0';
                len = 0;
                continue;   /* the same word again, on the new line */
            }
            trial[strlen(trial) - 1] = '\0';   /* drop the measuring newline */
            strcpy(line, trial);
            len = (s32) strlen(line);
            src += wl;
            while (*src == ' ')
            {
                src++;
            }
        }
        if (len > 0)
        {
            s32 x = PORT_SHEET_LABEL_X;
            s32 ly = y;

            strcat(line, "\n");
            DL = frontPrintText(DL, &x, &ly, line, ptrFontZurichBoldChars, ptrFontZurichBold, 0xFF, viGetX(), viGetY(), 0, 0);
            y += PORT_CREDITS_PITCH;
        }
    }
    return DL;
}

static Gfx *portSheetDrawCredits(Gfx *DL)
{
    char built[96];

    sprintf(built, "%s Build %s", portPlatformName(), portBuildString());
    return portDrawCreditsLines(DL, port_credits_text, (s32) (sizeof(port_credits_text) / sizeof(port_credits_text[0])), built);
}

Gfx *constructor_menu1C_portsheet(Gfx *DL)
{
    s32 slot;
    s32 x;
    s32 y;
    s32 th;
    s32 tw;

    DL = viSetFillColor(DL,0,0,0);
    DL = viFillScreen(DL);
    DL = frontSetupMenuBackground(DL);
    DL = microcode_constructor(DL);

    if (port_sheet_kind == PORT_SHEET_MPCHEATS)
    {   /* Rare's cheat menu, not a sheet (with menu15's, below) */
        return portMpCheatsDraw(DL);
    }

    /* the title where the old Extended Options page put its own; "2/2" beside it on a turned page */
    x = port_sheet_twocol ? PORT_SHEET_COL1_LABEL_X : PORT_SHEET_LABEL_X;
    y = PORT_SHEET_TITLE_Y;
    if (!port_sheet_twocol
        && port_sheet_kind != PORT_SHEET_CREDITS && port_sheet_kind != PORT_SHEET_MPCHEATS)
    {   /* the port's own settings pages: the dim heading over a rule, the page number top right (portSheetDrawHeading) */
        char pagetext[12];

        sprintf(pagetext, "%d/%d\n", (int) port_sheet_page + 1, (int) port_sheet_pages);
        DL = portSheetDrawHeading(DL, portSheetPath(), (port_sheet_pages > 1) ? pagetext : NULL);
    }
    else
    {
    if (!port_sheet_twocol)   /* the two-column sheet has no heading: its rows start on its line */
    {
        DL = frontPrintText(DL, &x, &y, (char *) portSheetTitle(), ptrFontZurichBoldChars, ptrFontZurichBold, 0xFF, viGetX(), viGetY(), 0, 0);
    }
    if (port_sheet_pages > 1 && !port_sheet_twocol)
    {
        char pagetext[12];
        sprintf(pagetext, "%d/%d\n", (int) port_sheet_page + 1, (int) port_sheet_pages);
        x = PORT_SHEET_VALUE_X;
        y = PORT_SHEET_TITLE_Y;
        DL = frontPrintText(DL, &x, &y, pagetext, ptrFontZurichBoldChars, ptrFontZurichBold, 0xFF, viGetX(), viGetY(), 0, 0);
    }
    }

    if (port_sheet_kind == PORT_SHEET_CREDITS)
    {
        DL = portSheetDrawCredits(DL);
    }
    else if (port_sheet_rows == 0)
    {   /* a page with nothing on it yet */
        x = PORT_SHEET_LABEL_X;
        y = PORT_SHEET_ROW_Y0;
        DL = frontPrintText(DL, &x, &y, "Placeholder\n", ptrFontZurichBoldChars, ptrFontZurichBold, 0xFF, viGetX(), viGetY(), 0, 0);
    }

    for (slot = 0; slot < portSheetSlotCount(); slot++)
    {
        const s32 row = portSheetSlotRow(slot);
        char *label;
        char *value;
        s32 colour = 0xFF;
        s32 lcolour = 0xFF;
        s32 hot;

        if (row == -2)
        {
            continue;
        }
        if (row == -1)
        {   /* the pinned APPLY CHANGES row */
            label = "Apply Changes\n";
            value = portSheetAnyPending() ? "Pending\n" : "";
            if (portSheetAnyPending())
            {
                colour = PORT_SHEET_COL_PENDING;
                lcolour = PORT_SHEET_COL_PENDING;
            }
        }
        else
        {
            label = (char *) portSheetLabel(row);
            value = (char *) portSheetValueText(row, &colour);
            if ((port_sheet_row_kind[row] == SHROW_OPT && !portOptAvailable(port_sheet_row_opt[row]))
                || portSheetRowDisabled(row))
            {
                lcolour = PORT_SHEET_COL_DIM;
            }
            else if (port_sheet_row_kind[row] == SHROW_OPT
                     && portOptToggleShownOn(port_sheet_row_opt[row]))
            {   /* A toggle that is on draws its value (not the label) in red,
                 * the same 0xA00000FF the cheats page uses for active cheats.
                 * Only toggles: on the deferred display rows (never toggles)
                 * the same red means "picked, not yet applied". */
                colour = PORT_SHEET_COL_PENDING;
            }
        }
        hot = (slot == port_sheet_highlighted && !tab_prev_highlight && !tab_next_highlight && !tab_start_highlight)
            || (port_sheet_list_row >= 0 && slot == port_sheet_list_slot)
            || (row >= 0 && row == port_sheet_edit_row);

        if (row >= 0 && port_sheet_row_kind[row] == SHROW_HEADING)
        {   /* a column's heading: its words over a pencil rule the column wide */
            const s32 hx = portSheetSlotLabelX(slot);
            const s32 ry = portSheetSlotY(slot) + 0xE;

            if (label == NULL || label[0] == '\n')
            {
                continue;   /* an empty line */
            }

            x = hx;
            y = portSheetSlotY(slot);
            DL = frontPrintText(DL, &x, &y, label, ptrFontZurichBoldChars, ptrFontZurichBold, PORT_SHEET_COL_DIM, viGetX(), viGetY(), 0, 0);
            DL = microcode_constructor_related_to_menus(DL, hx - 2, ry, (hx == PORT_SHEET_COL2_LABEL_X) ? PORT_SHEET_COL2_VALUE_R : PORT_SHEET_COL1_VALUE_R,
                                                        ry + 1, PORT_SHEET_COL_RULE);
            DL = microcode_constructor(DL);
            continue;
        }
        if (row >= 0 && port_sheet_row_kind[row] == SHROW_DEVNAME)
        {   /* indented under Input Device; the assign prompt in the pending red */
            x = portSheetSlotLabelX(slot) + PORT_SHEET_DEVNAME_INDENT;
            y = portSheetSlotY(slot);
            DL = frontPrintText(DL, &x, &y, label, ptrFontZurichBoldChars, ptrFontZurichBold,
                                (portInputAssignActive() && port_sheet_row_bind[row] < 0) ? PORT_SHEET_COL_PENDING : lcolour,
                                viGetX(), viGetY(), 0, 0);
            if (port_sheet_row_bind[row] < 0)
            {   /* the player page: the same rule under its device, at
                 * the height the Control sheet draws its rules between players */
                const s32 ry = portSheetSlotY(slot) + portSheetPitch() - (portSheetPitch() - 0xE) / 2 - 1;

                DL = microcode_constructor_related_to_menus(DL, portSheetSlotLabelX(slot) - 2, ry,
                                                            PORT_SHEET_RULE_R, ry + 1, PORT_SHEET_COL_RULE);
                DL = microcode_constructor(DL);
            }
            continue;
        }
        if (row > 0 && port_sheet_row_kind[row] == SHROW_PLAYERPICK)
        {   /* A RULE BETWEEN PLAYERS, for clarity: a hairline half way
             * between the last player's device line and this name */
            const s32 ry = portSheetSlotY(slot) - (portSheetPitch() - 0xE) / 2 - 1;

            DL = microcode_constructor_related_to_menus(DL, portSheetSlotLabelX(slot) - 2, ry,
                                                        PORT_SHEET_RULE_R, ry + 1, PORT_SHEET_COL_RULE);
            DL = microcode_constructor(DL);
        }
        textMeasure(&th, &tw, label, ptrFontZurichBoldChars, ptrFontZurichBold, 0);
        x = portSheetSlotLabelX(slot);
        y = portSheetSlotY(slot);
        if (hot)
        {
            DL = microcode_constructor_related_to_menus(DL, x - 2, y - 1, x + tw + 5, y + 0xE, 0x32);
        }
        DL = frontPrintText(DL, &x, &y, label, ptrFontZurichBoldChars, ptrFontZurichBold, lcolour, viGetX(), viGetY(), 0, 0);

        if (value[0] != '\0')
        {
            x = PORT_SHEET_VALUE_X;
            if (port_sheet_twocol)
            {   /* right-aligned to the column's edge (see port_sheet_twocol) */
                s32 vh = 0, vw = 0;

                textMeasure(&vh, &vw, value, ptrFontZurichBoldChars, ptrFontZurichBold, 0);
                x = ((slot >= PORT_SHEET_TWOCOL_ROWS) ? PORT_SHEET_COL2_VALUE_R : PORT_SHEET_COL1_VALUE_R) - vw;
            }
            {   /* GE_LABELAUDIT=1 (dev): a label that runs into its value
                 * (or, two-column, into a right-aligned "OFF"), once per label */
                static s32 audit = -1;
                static char seen[64][40];
                static s32 nseen;

                if (audit < 0)
                {
                    audit = getenv("GE_LABELAUDIT") != NULL;
                }
                if (audit)
                {
                    s32 lh = 0, lw = 0, oh = 0, ow = 0, vx = x, k;

                    textMeasure(&lh, &lw, label, ptrFontZurichBoldChars, ptrFontZurichBold, 0);
                    if (port_sheet_twocol)
                    {
                        textMeasure(&oh, &ow, "OFF\n", ptrFontZurichBoldChars, ptrFontZurichBold, 0);
                        k = ((slot >= PORT_SHEET_TWOCOL_ROWS) ? PORT_SHEET_COL2_VALUE_R : PORT_SHEET_COL1_VALUE_R) - ow;
                        vx = (k < vx) ? k : vx;
                    }
                    if (portSheetSlotLabelX(slot) + lw + 4 > vx)
                    {
                        for (k = 0; k < nseen && strncmp(seen[k], label, sizeof(seen[k]) - 1) != 0; k++) { }
                        if (k == nseen && nseen < 64)
                        {
                            strncpy(seen[nseen++], label, sizeof(seen[0]) - 1);
                            printf("ge: labelaudit: sheet %d: \"%.*s\" ends at %d, value \"%.*s\" starts at %d (%d over)\n",
                                   (int) port_sheet_kind, (int) strcspn(label, "\n"), label,
                                   (int) (portSheetSlotLabelX(slot) + lw), (int) strcspn(value, "\n"), value, (int) vx,
                                   (int) (portSheetSlotLabelX(slot) + lw + 4 - vx));
                        }
                    }
                }
            }
            y = portSheetSlotY(slot);
            if (row >= 0 && row == port_sheet_edit_row)
            {   /* being edited: the value on a dark band, the way the open
                 * list marks the entry under the cursor - the crosshair is
                 * pinned, so the band is the only thing saying where input
                 * is going */
                textMeasure(&th, &tw, value, ptrFontZurichBoldChars, ptrFontZurichBold, 0);
                DL = microcode_constructor_related_to_menus(DL, x - 3, y - 1, x + tw + 3, y + 0xE, PORT_SHEET_COL_LIST_HOT);
                DL = frontPrintText(DL, &x, &y, value, ptrFontZurichBoldChars, ptrFontZurichBold, -1, viGetX(), viGetY(), 0, 0);
            }
            else
            {
                DL = frontPrintText(DL, &x, &y, value, ptrFontZurichBoldChars, ptrFontZurichBold, colour, viGetX(), viGetY(), 0, 0);
            }
        }
    }

    DL = portSheetDrawHelp(DL);   /* under the list, which may reach down over it */
    if (port_sheet_head)
    {   /* THE HEAD: the page number in column 2 of line 0, and the rule under line 1 */
        char pagetext[12];
        s32 ph = 0, pw = 0;
        const s32 ry = portSheetSlotY(PORT_SHEET_HEAD_LINES) - PORT_SHEET_HEAD_GAP / 2 - 2;

        sprintf(pagetext, "%d/%d\n", (int) port_sheet_page + 1, (int) port_sheet_pages);
        textMeasure(&ph, &pw, pagetext, ptrFontZurichBoldChars, ptrFontZurichBold, 0);
        x = PORT_SHEET_COL2_VALUE_R - pw;
        y = portSheetSlotY(PORT_SHEET_TWOCOL_ROWS);
        DL = microcode_constructor_related_to_menus(DL, PORT_SHEET_COL1_LABEL_X, ry, PORT_SHEET_COL2_VALUE_R, ry + 1, PORT_SHEET_COL_RULE);
        DL = frontPrintText(DL, &x, &y, pagetext, ptrFontZurichBoldChars, ptrFontZurichBold, 0xFF, viGetX(), viGetY(), 0, 0);
    }
    if (port_sheet_list_row >= 0)
    {
        DL = portSheetDrawList(DL); /* last, so it sits over the rows it covers */
    }
    if (portBindCaptureActive())
    {   /* REBIND: the capture says what it wants and how to
         * unbind, in the Exit prompt's window - Delete, or any button held
         * two seconds (the unbind at the top of the sheet tick) */
        DL = portDlgDrawNote(DL, (port_sheet_bind_dev == 0) ? "Press a Key\n" : "Press a Button\n",
                             "Del or Hold to Unbind\n");
    }
    if (port_osk_open)
    {
        DL = portOskDraw(DL);
    }
    if (portDlgIsOpen())
    {
        DL = portDlgDraw(DL);   /* over the keyboard too, if one is somehow up */
    }

    if (port_sheet_kind == PORT_SHEET_MPOPTS)
    {   /* the SOUNDTRACK tab (top) */
        DL = portAddTopTabText(DL, "MUSIC\n");
    }
    else if (port_sheet_kind == PORT_SHEET_MPRANDOM)
    {   /* OK picks Random; PREVIOUS is the arena grid */
        DL = portAddTopTabText(DL, "OK\n");
    }
    else if (port_sheet_kind == PORT_SHEET_PORTOPTS)
    {
        DL = portAddTopTabText(DL, portResetAllTabText());
    }
    else if (port_sheet_kind == PORT_SHEET_CREDITS)
    {   /* Credits has "1997" on top instead of OPTIONS */
        DL = portAddTopTabText(DL, PORT_CREDITS_TAB_TEXT);
    }
    else if (port_sheet_kind == PORT_SHEET_VIDEO)
    {   /* CLASSIC on top, in place of OPTIONS */
        DL = portAddTopTabText(DL, PORT_CLASSIC_TAB_TEXT);
    }
    else if (!port_sheet_twocol && !PORT_SHEET_IS_NET(port_sheet_kind))
    {   /* no OPTIONS tab on Gameplay Options, nor on ONLINE (not the folder's) */
        DL = portAddTopTabText(DL, "OPTIONS\n");
    }
    if (port_sheet_kind == PORT_SHEET_MPOPTS)
    {   /* the CHEATS tab (middle): the Multiplayer Cheats page */
        DL = portAddMiddleTabText(DL, "CHEATS\n");
    }
    else if (port_sheet_page < port_sheet_pages - 1)
    {
        DL = frontAddNextTabText(DL);
    }
    DL = frontAddPreviousTabText(DL);
    DL = frontDrawCursor(DL);   /* over the keyboard too (portOskCursorFollow) */
    return DL;
}
