/* PLAYER OPTIONS: what MENU_MP_CONTROL_STYLE is on the port, one panel per
 * player. Moved out of src/game/front.c. */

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
#include "port_input.h"   /* PORT_DEV_* */
#include "port_mpstats.h" /* the Player Options Stats page */
#include "menu_internal.h"

//********************************************************************************************************
//PLAYER OPTIONS (port) - what MENU_MP_CONTROL_STYLE is on the port
//********************************************************************************************************
/* Player Options replaces Rare's Control Style screen: each player assigns
 * their controller, then manages their profile and control settings.
 *
 * The screen keeps Rare's split (the same quadrants as the control style,
 * character and handicap screens), and each player drives their own panel with
 * their own controller. That is why it doesn't use the sheet system, which is
 * one page, one crosshair and player 1's buttons. A panel is a row list stepped
 * with that player's stick, D-pad or C buttons, with no crosshair.
 *
 * TWO PHASES:
 *   SEATING  players 2..n in turn press a button on the pad that is theirs
 *            (input_pc.c portInputAssignBeginEx). A pad already seated this
 *            pass cannot be taken again. Player 1 is never asked: if the press
 *            that opened this screen came from slot 0's pad, that pad is
 *            player 1's and is protected too; if it came from the keyboard or
 *            mouse, slot 0's pad is fair game for somebody else. Player 1
 *            skips a player with any button / key / click; an arm also gives
 *            up by itself after ten seconds. Skipped = that player keeps
 *            whatever they had.
 *   PANELS   every player at once: Profile, Style, Config, Always Walk,
 *            Detonate, Done. When everyone is Done the screen returns to the
 *            MP setup. B on a Done panel takes it back. L / R leaves at once
 *            (the wait screens' exit, portMpWaitScreenExitPressed).
 *
 * THE SETTINGS ARE EACH PLAYER'S OWN [input] padN_* keys, written as they
 * change; a PROFILE (port/src/port_profiles.c) is a named file of them.
 * docs/port/mp-player-options.md. */
extern s32 portInputAssignBeginEx(s32 slot, s32 excludeMask);
extern void portInputAssignCancel(void);
extern s32 portInputStyleRaw(s32 slot);
extern const char *portInputStyleName(s32 code);
extern s32 portInputDeviceModeIsN64(s32 dev);
extern s32 portInputLayoutFitsSlot(s32 slot, s32 i);
extern s32 portProfileSeatOf(const char *name);
#include "port_mpstats.h" /* the Player Options Stats page */
extern void portProfileClear(s32 player);
extern s32 portProfileDelete(s32 player, const char *name);
extern s32 portProfileNameMax(void);
extern void portInputDeviceModeSet(s32 dev, s32 isN64);
extern void portPlayerCrosshairSet(s32 player, s32 rgb);
extern s32 portPlayerCrosshairOwn(s32 player);   /* video.c: -2 none, -1 red, else 0xRRGGBB */

/* The row's colour is the player's own, else the global; not portPlayerCrosshairColor,
 * whose in-match rule always answers the global in the front end, so left /
 * right would never move it. */
static s32 portPpoXhairColor(s32 i)
{
    const s32 own = portPlayerCrosshairOwn(i);

    return (own >= -1) ? own : portCrosshairColor();
}

enum { PORT_PPO_SEATING, PORT_PPO_PANELS };
/* no Always Walk row - Walk is a held bind and nothing else */
enum { PORT_PPO_ROW_PROFILE,
       PORT_PPO_ROW_CHAR,      /* the player's MP character (was the Character screen) */
       PORT_PPO_ROW_STYLE, PORT_PPO_ROW_CONFIG, PORT_PPO_ROW_LOOK,
       PORT_PPO_ROW_LOOKAHEAD, /* Look Ahead */
       PORT_PPO_ROW_AUTOAIM,   /* read when Force Auto Aim is PP */
       PORT_PPO_ROW_XHAIR,     /* crosshair colour (replaced the detonate row) */
       PORT_PPO_ROW_DONE, PORT_PPO_ROW_COUNT };
enum { PORT_PPO_VIEW_ROWS, PORT_PPO_VIEW_LIST, PORT_PPO_VIEW_KEYS,
       PORT_PPO_VIEW_STATS,    /* lifetime MP stats, Player Options only */
       PORT_PPO_VIEW_CHAR };   /* Rare's character carousel, in this panel only */
#define PORT_PPO_STATS_PAGES 3   /* Record, Shooting, Awards */
#define PORT_PPO_STATS_LINES 8   /* lines a page shows; Awards scrolls through its nineteen */

#define PORT_PPO_PANEL_H    0x8C   /* Rare's quadrant, as menu11 / 0F / 10 draw it */
#define PORT_PPO_HEAD_Y     7      /* from the panel's top */
/* EIGHT ROWS: at a pitch of 15 the four-way capture clipped "Done" at the
 * quadrant's foot, so the panel rows close up to 14 (the last row's text ends ~132). */
#define PORT_PPO_ROW_Y0     22
#define PORT_PPO_ROW_PITCH  14
/* the main rows only: nine of them fit the quadrant at this pitch */
#define PORT_PPO_MAIN_Y0    18
#define PORT_PPO_MAIN_PITCH 13
#define PORT_PPO_LIST_LINES 6
#define PORT_PPO_PAD_X      10     /* panel edge to the text */
#define PORT_PPO_KEY_COLS   10
#define PORT_PPO_KEY_ROWS   5      /* four of characters + DEL / OK */
#define PORT_PPO_KEY_W      14     /* ten of them fit the four-way quadrant */
#define PORT_PPO_KEY_H      13
#define PORT_PPO_KEY_Y0     46
#define PORT_PPO_NAME_BUF   16

/* Characters allowed in a profile name, which is also its file name, so '?' is
 * excluded (it can't appear in a Windows file name). Mixed case is allowed; the
 * keys can't show case in the small font, so CAPS stays lit red while on and
 * the name field shows exactly what was typed. */
static const char port_ppo_keys[4][PORT_PPO_KEY_COLS] = {
    { '0','1','2','3','4','5','6','7','8','9' },
    { 'A','B','C','D','E','F','G','H','I','J' },
    { 'K','L','M','N','O','P','Q','R','S','T' },
    { 'U','V','W','X','Y','Z',' ','-','!','.' },
};
/* row 4's three wide buttons: where each starts, how many columns it covers */
enum { PORT_PPO_WIDE_DEL, PORT_PPO_WIDE_CAPS, PORT_PPO_WIDE_OK, PORT_PPO_WIDE_COUNT };
static const s32 port_ppo_wide_col[PORT_PPO_WIDE_COUNT]  = { 0, 3, 7 };
static const s32 port_ppo_wide_span[PORT_PPO_WIDE_COUNT] = { 3, 4, 3 };
static const char *const port_ppo_wide_text[PORT_PPO_WIDE_COUNT] = { "DEL\n", "CAPS\n", "OK\n" };

static s32 portPpoWideAt(s32 col)
{
    return (col < 3) ? PORT_PPO_WIDE_DEL : (col < 7) ? PORT_PPO_WIDE_CAPS : PORT_PPO_WIDE_OK;
}

struct PortPpoPanel {
    s32 view;
    s32 row;
    s32 done;
    s32 armed;          /* FALSE until every button has been let go once: the press that seated the player, or opened the screen, is not a pick */
    s32 listPick;
    s32 listTop;
    s32 listN;          /* profiles in the list when listPick was set */
    char listName[48];  /* the profile listPick named, if it named one */
    s32 keyRow;
    s32 keyCol;
    s32 caps;
    s32 stickDir;       /* portPpoNav: the held push, 0 none */
    f32 stickWait;
    char text[PORT_PPO_NAME_BUF];
    s32 listMode;                   /* PORT_PPO_LIST_*: the menu, Load, "Delete Which?", "Delete NAME?" */
    char delName[48];               /* PORT_PPO_LIST_DELSURE: the profile to go */
    char keyMsg[24];                /* the keyboard's OK was refused: why, in the heading */
    unsigned long long keyMsgUntil; /* portProfNow() it shows until */
    s32 statsPage;                  /* PORT_PPO_VIEW_STATS: 0 record, 1 shooting, 2 awards */
    s32 statsScroll;                /* the Awards page's first line */
    s32 stats[PORT_MPSTAT_COUNT];   /* the profile's totals, read as the page opened */
};
static struct PortPpoPanel port_ppo[MAX_LOCAL_PLAYERS];
static s32 port_ppo_phase;
static s32 port_ppo_seat;      /* SEATING: the player being asked, 1..n-1 */
static s32 port_ppo_exclude;   /* SEATING: slots whose pad is spoken for */
static s32 port_ppo_p1pad;     /* player 1 is on slot 0's pad (else keyboard and mouse) */

static void portPpoPanelRect(s32 i, s32 n, s32 *px, s32 *py, s32 *pw)
{
    if (n == 2)
    {
        *px = 0x26;
        *pw = 0x15E;
        *py = ((i > 0) ? PORT_PPO_PANEL_H : 0) + 0x1E;
    }
    else
    {
        *px = ((i & 1) ? 0xAF : 0) + 0x26;
        *pw = 0xAF;
        *py = ((i >= 2) ? PORT_PPO_PANEL_H : 0) + 0x1E;
    }
}

static void portPpoBeginPanels(s32 n)
{
    s32 i;

    port_ppo_phase = PORT_PPO_PANELS;
    for (i = 0; i < MAX_LOCAL_PLAYERS; i++)
    {
        memset(&port_ppo[i], 0, sizeof(port_ppo[i]));
    }
    (void) n;
}

static void portPpoSeatNext(s32 n)
{
    for (;;)
    {
        port_ppo_seat++;
        if (port_ppo_seat >= n)
        {
            portPpoBeginPanels(n);
            return;
        }
        if (portInputAssignBeginEx(port_ppo_seat, port_ppo_exclude))
        {
            return;
        }
    }
}


void portPpoInit(void)
{
    const char *e = getenv("GE_PPO");   /* capture harness, never midas.ini: rows | list | keys = skip the seating, open on that view */
    const s32 n = get_selected_num_players();
    s32 i;

    portInputAssignCancel();
    /* the press that chose "Player Options" is still down: whose was it? */
    port_ppo_p1pad = portInputSlotAnyButtonDown(PLAYER_1) != 0;
    port_ppo_exclude = port_ppo_p1pad ? 1 : 0;
    port_ppo_phase = PORT_PPO_SEATING;
    port_ppo_seat = 0;
    if (e != NULL && e[0] != '\0')
    {
        portPpoBeginPanels(n);
        for (i = 0; i < MAX_LOCAL_PLAYERS; i++)
        {
            port_ppo[i].view = (e[0] == 'l') ? PORT_PPO_VIEW_LIST : (e[0] == 'k') ? PORT_PPO_VIEW_KEYS
                             : (e[0] == 's') ? PORT_PPO_VIEW_STATS : PORT_PPO_VIEW_ROWS;
            portMpStatsLoad(portProfileActive(i), port_ppo[i].stats);   /* GE_PPO=stats[2]: page 2 */
            port_ppo[i].statsPage = (e[0] == 's' && e[1] && e[2] && e[3] && e[4]) ? ((e[5] == '2') ? 1 : (e[5] == '3') ? 2 : 0) : 0;
            port_ppo[i].statsScroll = 0;
            port_ppo[i].listN = portProfileCount();   /* the list as it opens */
            port_ppo[i].keyRow = 1;
            port_ppo[i].caps = (e[1] != 'l');   /* GE_PPO=klower: open with caps off */
            snprintf(port_ppo[i].text, sizeof(port_ppo[i].text), "%s", (e[0] == 'k') ? "BOND" : "");
        }
        if (e[0] == 'c')
        {   /* GE_PPO=char: player 1's carousel, the other panels on their rows */
            portPpoCharOpen(PLAYER_1);
        }
        return;
    }
    portPpoSeatNext(n);
}

/* This player's step this tick: 0 none, else 1 right, 2 left, 3 down, 4 up.
 * D-pad and C buttons step once a press; the stick steps at once and then
 * repeats while held - the on-screen keyboard's feel (portOskStickStep), kept
 * per player here because four people are steering at once. */
static s32 portPpoNav(s32 i)
{
    struct PortPpoPanel *p = &port_ppo[i];
    const s32 rawX = joyGetStickX(i);
    const s32 rawY = joyGetStickY(i);
    const s32 magX = (rawX < 0) ? -rawX : rawX;
    const s32 magY = (rawY < 0) ? -rawY : rawY;
    s32 dir;
    s32 mag;
    f32 t;

    dir = joyGetButtonsPressedThisFrame(i, R_JPAD | R_CBUTTONS) ? 1
        : joyGetButtonsPressedThisFrame(i, L_JPAD | L_CBUTTONS) ? 2
        : joyGetButtonsPressedThisFrame(i, D_JPAD | D_CBUTTONS) ? 3
        : joyGetButtonsPressedThisFrame(i, U_JPAD | U_CBUTTONS) ? 4 : 0;
    if (dir != 0)
    {   /* ONE KEY IS OFTEN BOTH a C button and the stick (W A S D): the push
         * is already seen, or the next tick steps again - portNavStickDir */
        p->stickDir = portNavStickDir(i);
        p->stickWait = PORT_OSK_REPEAT_FIRST;
        return dir;
    }

    if (magX < magY)
    {
        mag = magY;
        dir = (rawY > 0) ? 4 : 3;   /* N64 stick Y is positive UP */
    }
    else
    {
        mag = magX;
        dir = (rawX > 0) ? 1 : 2;
    }
    if (mag <= PORT_OSK_STICK_DEAD)
    {
        p->stickDir = 0;
        p->stickWait = 0.0f;
        return 0;
    }
    if (dir != p->stickDir)
    {
        p->stickDir = dir;
        p->stickWait = PORT_OSK_REPEAT_FIRST;
        return dir;
    }
    p->stickWait -= (f32) g_GlobalTimerDelta / 60.0f;   /* delta is in 60Hz FIELDS */
    if (p->stickWait > 0.0f)
    {
        return 0;
    }
    if (mag > PORT_OSK_STICK_FULL)
    {
        mag = PORT_OSK_STICK_FULL;
    }
    t = (f32) (mag - PORT_OSK_STICK_DEAD) / (f32) (PORT_OSK_STICK_FULL - PORT_OSK_STICK_DEAD);
    p->stickWait = PORT_OSK_REPEAT_SLOW + (PORT_OSK_REPEAT_FAST - PORT_OSK_REPEAT_SLOW) * t;
    return dir;
}

/* the pad this player's Style and Config rows act on, or -1: an empty slot,
 * or player 1 on the keyboard (slot 0's pad, if any, is not what they hold) */
static s32 portPpoDevice(s32 i)
{
    if (i == PLAYER_1 && !port_ppo_p1pad)
    {
        return -1;
    }
    return portInputSlotDevice(i);
}

static s32 portPpoConfigFits(s32 i)
{
    s32 c;

    for (c = 0; c < portInputLayoutCount(); c++)
    {
        if (portInputLayoutFitsSlot(i, c))
        {
            return TRUE;
        }
    }
    return FALSE;
}

static s32 portPpoRowDisabled(s32 i, s32 row)
{
    const s32 dev = portPpoDevice(i);

    if (row == PORT_PPO_ROW_STYLE)
    {   /* any pad: the row is the input mode AND the style (portPpoRowStep) */
        return dev < 0;
    }
    if (row == PORT_PPO_ROW_CONFIG)
    {
        return dev < 0 || !portPpoConfigFits(i);
    }
    return FALSE;
}

static const char *portPpoRowLabel(s32 row)
{
    static const char *const label[PORT_PPO_ROW_COUNT] = {
        "Profile\n", "Character\n", "Style\n", "Config\n", "Look Up/Down\n", "Look Ahead\n", "Auto-Aim\n", "Crosshair\n", "Done\n",
    };

    return label[row];
}

static const char *portPpoRowValue(s32 i, s32 row)
{
    static char text[MAX_PLAYER_COUNT][48];
    const s32 dev = portPpoDevice(i);

    text[i][0] = '\0';
    switch (row)
    {
        case PORT_PPO_ROW_PROFILE:
            /* no value: the panel's heading already names the profile */
            break;
        case PORT_PPO_ROW_CHAR:
            /* no value: A opens the carousel, which shows the pick */
            break;
        case PORT_PPO_ROW_STYLE:
        {
            const s32 code = portInputStyleRaw(i);

            /* One list: "Port" (the port drives the pad directly), then the
             * N64 styles 1.1 .. 2.4. "Auto" is shown, never offered, for an
             * N64-mode pad with no style picked. */
            /* Player 1 on keyboard and mouse shows "KBM": it has no style and no bind config,
             * so both rows are grey (portPpoDevice answers -1). */
            snprintf(text[i], sizeof(text[i]), "%s\n", (i == PLAYER_1 && !port_ppo_p1pad) ? "KBM"
                     : (dev < 0) ? "-"
                     : !portInputDeviceModeIsN64(dev) ? "Port"
                     : (code < 0) ? "Auto" : portInputStyleName(code));
            break;
        }
        case PORT_PPO_ROW_LOOK:
            /* Rare's own names for look inversion, as the General Settings
             * sheet and the watch spell them; Reverse (Rare's default) =
             * inverted. */
            snprintf(text[i], sizeof(text[i]), "%s\n", portPlayerLookUpright(i) ? "Upright" : "Reverse");
            break;
        case PORT_PPO_ROW_LOOKAHEAD:
            /* Rare's own option, its own words (the GENERAL SETTINGS sheet's On / Off) */
            snprintf(text[i], sizeof(text[i]), "%s\n", portPlayerLookAhead(i) ? "On" : "Off");
            break;
        case PORT_PPO_ROW_AUTOAIM:
            snprintf(text[i], sizeof(text[i]), "%s\n", portPlayerAutoAim(i) ? "On" : "Off");
            break;
        case PORT_PPO_ROW_CONFIG:
        {
            /* a fresh install has picked no config: name the one the pad is on */
            const char *a = (dev < 0) ? "-" : portInputLayoutShown(dev);

            snprintf(text[i], sizeof(text[i]), "%s\n", (a != NULL && a[0] != '\0') ? a : "None");
            break;
        }
        case PORT_PPO_ROW_XHAIR:
        {   /* the colour in force for this player: their own, else the global */
            const s32 rgb = portPpoXhairColor(i);
            s32 k;
            const char *name = "Custom\n";

            for (k = 0; k < PORT_XHAIR_COUNT; k++)
            {
                if (port_xhair_rgb[k] == rgb)
                {
                    name = port_xhair_name[k];
                }
            }
            snprintf(text[i], sizeof(text[i]), "%s", name);
            break;
        }
        default:
            break;
    }
    return text[i];
}

static void portPpoRowStep(s32 i, s32 row, s32 dir)
{
    const s32 dev = portPpoDevice(i);

    if (portPpoRowDisabled(i, row))
    {
        return;
    }
    if (row == PORT_PPO_ROW_STYLE)
    {   /* Position 0 is Port mode, 1..8 the styles; picking a style also sets
         * N64 mode (padN_inputmode), while picking Port keeps the stored style
         * for next time. From "Auto" or a "2.x P2" code, right goes to 1.1 and
         * left to Port. */
        const s32 code = portInputStyleRaw(i);
        const s32 cur = !portInputDeviceModeIsN64(dev) ? 0 : (code >= 0 && code <= 7) ? code + 1 : -1;
        /* a raphnet is always N64 - the mode setter refuses Port - so
         * its row cycles the eight styles only, 2.4 wrapping to 1.1 */
        const s32 next = portInputDeviceIsRaphnet(dev)
                       ? ((cur < 0) ? ((dir > 0) ? 1 : 8) : ((cur - 1 + dir + 8) % 8) + 1)
                       : (cur < 0) ? ((dir > 0) ? 1 : 0) : (cur + dir + 9) % 9;

        if (next == 0)
        {
            portInputDeviceModeSet(dev, FALSE);
        }
        else
        {
            if (!portInputDeviceModeIsN64(dev))
            {
                portInputDeviceModeSet(dev, TRUE);
            }
            portInputDeviceStyleSet(dev, next - 1);
        }
    }
    else if (row == PORT_PPO_ROW_LOOK)
    {
        portJoyPortPadOptSet(i, 2, !portPlayerLookUpright(i));
    }
    else if (row == PORT_PPO_ROW_LOOKAHEAD)
    {
        portJoyPortPadOptSet(i, 3, !portPlayerLookAhead(i));
    }
    else if (row == PORT_PPO_ROW_AUTOAIM)
    {
        portJoyPortPadOptSet(i, 4, !portPlayerAutoAim(i));
    }
    else if (row == PORT_PPO_ROW_CONFIG)
    {   /* the next bind config MADE FOR THIS PAD (portInputLayoutFitsSlot),
         * stepping from the one in use when none was picked */
        const char *active = portInputLayoutShown(dev);
        const s32 n = portInputLayoutCount();
        s32 cur = -1;
        s32 c, k;

        for (c = 0; c < n; c++)
        {
            if (active != NULL && strcmp(portInputLayoutName(c), active) == 0)
            {
                cur = c;
                break;
            }
        }
        for (k = 1; k <= n; k++)
        {
            c = (((cur < 0 && dir < 0) ? 0 : cur) + dir * k) % n;
            if (c < 0)
            {
                c += n;
            }
            if (portInputLayoutFitsSlot(i, c))
            {
                if (c != cur)
                {
                    portInputLayoutApply(dev, c);
                }
                break;
            }
        }
    }
    else if (row == PORT_PPO_ROW_XHAIR)
    {   /* the folder's colour list, from the colour in force, wrapping */
        const s32 rgb = portPpoXhairColor(i);
        s32 k = 0;
        s32 at;

        for (at = 0; at < PORT_XHAIR_COUNT; at++)
        {
            if (port_xhair_rgb[at] == rgb)
            {
                k = at;
                break;
            }
        }
        k = (k + ((dir < 0) ? PORT_XHAIR_COUNT - 1 : 1)) % PORT_XHAIR_COUNT;
        portPlayerCrosshairSet(i, port_xhair_rgb[k]);
    }
}

/* THE PROFILE MENU: the Profile row opens four entries:
 *
 *   New      the name keyboard (New Profile)
 *   Load     "Load Profile": every file in Data/Profiles, then - for a player
 *            who has one loaded - No Profile (unload)
 *   Delete   "Delete Which?" (the profiles), then "Delete NAME?" No / Yes
 *   Stats    the loaded profile's Stats page
 *
 * Load / Delete are greyed with no profiles on disk, Stats with none loaded. B
 * steps back one level. A profile loaded by another player is listed greyed as
 * "NAME (P2)" and cannot be picked (one player per profile). There is no Save
 * entry: a loaded profile saves itself (port_profiles.c AUTOSAVE). */
enum { PORT_PPO_LIST_TOP, PORT_PPO_LIST_LOAD, PORT_PPO_LIST_DELWHICH, PORT_PPO_LIST_DELSURE };
enum { PORT_PPO_PICK_LOAD, PORT_PPO_PICK_NEW, PORT_PPO_PICK_DELETE, PORT_PPO_PICK_STATS, PORT_PPO_PICK_NONE,
       PORT_PPO_PICK_DEL_NO, PORT_PPO_PICK_DEL_YES, PORT_PPO_PICK_OPENLOAD };

static s32 portPpoListCount(s32 i)
{
    switch (port_ppo[i].listMode)
    {
        case PORT_PPO_LIST_TOP:      return 4;
        case PORT_PPO_LIST_LOAD:     return portProfileCount() + ((portProfileActive(i)[0] != '\0') ? 1 : 0);
        case PORT_PPO_LIST_DELWHICH: return portProfileCount();
        default:                     return 2;
    }
}

static s32 portPpoListKind(s32 i, s32 idx)
{
    switch (port_ppo[i].listMode)
    {
        case PORT_PPO_LIST_TOP:
            return (idx == 0) ? PORT_PPO_PICK_NEW : (idx == 1) ? PORT_PPO_PICK_OPENLOAD
                 : (idx == 2) ? PORT_PPO_PICK_DELETE : PORT_PPO_PICK_STATS;
        case PORT_PPO_LIST_LOAD:
            return (idx < portProfileCount()) ? PORT_PPO_PICK_LOAD : PORT_PPO_PICK_NONE;
        case PORT_PPO_LIST_DELWHICH:
            return PORT_PPO_PICK_LOAD;   /* a profile - the pick deletes rather than loads */
        default:
            return (idx == 0) ? PORT_PPO_PICK_DEL_NO : PORT_PPO_PICK_DEL_YES;
    }
}

/* list entry idx is a profile sitting in ANOTHER seat */
static s32 portPpoListTaken(s32 i, s32 idx)
{
    s32 seat;

    if (portPpoListKind(i, idx) != PORT_PPO_PICK_LOAD)
    {
        return FALSE;
    }
    seat = portProfileSeatOf(portProfileName(idx));
    return seat >= 0 && seat != i;
}

/* greyed and not a pick: another seat's profile, or a menu entry with nothing behind it */
static s32 portPpoListGrey(s32 i, s32 idx)
{
    switch (portPpoListKind(i, idx))
    {
        case PORT_PPO_PICK_OPENLOAD:
        case PORT_PPO_PICK_DELETE:   return portProfileCount() == 0;
        case PORT_PPO_PICK_STATS:    return portProfileActive(i)[0] == '\0';
        default:                     return portPpoListTaken(i, idx);
    }
}

static const char *portPpoListText(s32 i, s32 idx)
{
    static char text[MAX_PLAYER_COUNT][48];

    switch (portPpoListKind(i, idx))
    {
        case PORT_PPO_PICK_LOAD:
            if (portPpoListTaken(i, idx))
            {
                snprintf(text[i], sizeof(text[i]), "%s (P%d)\n", portProfileName(idx),
                         (int) portProfileSeatOf(portProfileName(idx)) + 1);
            }
            else
            {
                snprintf(text[i], sizeof(text[i]), "%s\n", portProfileName(idx));
            }
            break;
        case PORT_PPO_PICK_NEW:      snprintf(text[i], sizeof(text[i]), "New\n"); break;
        case PORT_PPO_PICK_OPENLOAD: snprintf(text[i], sizeof(text[i]), "Load\n"); break;
        case PORT_PPO_PICK_DELETE:   snprintf(text[i], sizeof(text[i]), "Delete\n"); break;
        case PORT_PPO_PICK_STATS:    snprintf(text[i], sizeof(text[i]), "Stats\n"); break;
        case PORT_PPO_PICK_DEL_NO:   snprintf(text[i], sizeof(text[i]), "No\n"); break;
        case PORT_PPO_PICK_DEL_YES:  snprintf(text[i], sizeof(text[i]), "Yes, Delete\n"); break;
        default:                     snprintf(text[i], sizeof(text[i]), "No Profile\n"); break;
    }
    return text[i];
}

/* switch the list to `mode`, the highlight on `pick` */
static void portPpoListMode(s32 i, s32 mode, s32 pick)
{
    struct PortPpoPanel *p = &port_ppo[i];

    p->listMode = mode;
    p->listPick = pick;
    p->listTop = (pick >= PORT_PPO_LIST_LINES) ? pick - PORT_PPO_LIST_LINES + 1 : 0;
    p->listN = portProfileCount();
    p->listName[0] = '\0';
}

static void portPpoListOpen(s32 i)
{
    struct PortPpoPanel *p = &port_ppo[i];

    portProfileRescan();   /* somebody else may have saved one a moment ago */
    p->view = PORT_PPO_VIEW_LIST;
    portPpoListMode(i, PORT_PPO_LIST_TOP, 0);
}

static void portPpoKeysOpen(s32 i)
{
    struct PortPpoPanel *p = &port_ppo[i];

    p->view = PORT_PPO_VIEW_KEYS;
    p->keyRow = 1;
    p->keyCol = 0;
    p->caps = TRUE;
    p->text[0] = '\0';
}

/* The Character row's A: Rare's carousel in this player's panel only, on
 * Rare's own per-player state (mp_char_*_select_player and friends), so the
 * other panels carry on. init_menu0f_mpcharsel's texture loads come first;
 * texLoad keeps what the pool already holds. */
void portPpoCharOpen(s32 i)
{
    const s32 cur = (player_char[i] >= 0) ? player_char[i] : i;
    s32 c;

    for (c = 0; c < portMpCharCount(); c++)
    {
        s32 k;

        for (k = 0; k < 4; k++)
        {
            if (mpcharselimages[portMpCharPhoto(c) * 4 + k].index < (u32)(MAX_TEXTURES - 1))
            {
                texLoadFromTextureNum(mpcharselimages[portMpCharPhoto(c) * 4 + k].index, 0);
            }
        }
    }
    mp_char_cur_select_player[i] = portMpCharPos(cur);   /* positions in the shown order */
    mp_char_prev_select_player[i] = portMpCharPos(cur);
    portMpSelHeadOpen(i);
    mp_char_select_scroll_offset[i] = 0;
    player_has_selected_char[i] = 0;
    size_mp_select_image_player[i] = 0;
    port_ppo[i].view = PORT_PPO_VIEW_CHAR;
}

/* interface_menu0F_mpcharsel's loop body for one player. A picks (the portrait
 * grows, then the panel goes back to its rows); B backs out with the character
 * as it was. */
void portPpoCharTick(s32 i)
{
    const s32 step30 = (g_ClockTimer > 0);
    s32 at;

    /* the head row above the characters (front.c): while it has the cursor, left /
     * right are its own; A and B come through */
    const s32 headrow = !player_has_selected_char[i] && portMpSelHeadInput(i);

    if (player_has_selected_char[i])
    {
        if (step30 && (size_mp_select_image_player[i] < 0xb) && MPCHARSEL_SLIDE_IDLE(i))
        {
            size_mp_select_image_player[i]++;
        }
        if (size_mp_select_image_player[i] >= 0xb)
        {
            port_ppo[i].view = PORT_PPO_VIEW_ROWS;
            return;
        }
    }
    else if (joyGetButtonsPressedThisFrame(i, B_BUTTON))
    {
        port_ppo[i].view = PORT_PPO_VIEW_ROWS;
        sndPlaySfx((struct ALBankAlt_s *) g_musicSfxBufferPtr, DOOR_METAL_CLOSE2_SFX, NULL);
        return;
    }
    else if (headrow)
    {
    }
    else if (joyGetButtonsPressedThisFrame(i, L_JPAD | L_CBUTTONS))
    {
        if (mp_char_cur_select_player[i] > 0)
        {
            mp_char_cur_select_player[i]--;
        }
    }
    else if (joyGetButtonsPressedThisFrame(i, R_JPAD | R_CBUTTONS))
    {
        if (mp_char_cur_select_player[i] < (num_chars_selectable_mp - 1))
        {
            mp_char_cur_select_player[i]++;
        }
    }
    else if (joyGetButtonsPressedThisFrame(i, A_BUTTON | Z_TRIG | START_BUTTON))
    {
        player_char[i] = portMpCharAt(mp_char_cur_select_player[i]);
        portMpSelHeadCommit(i);
        size_mp_select_image_player[i] = 1;
        player_has_selected_char[i] = 1;
        sndPlaySfx((struct ALBankAlt_s *) g_musicSfxBufferPtr, DOOR_METAL_CLOSE2_SFX, NULL);
    }
    else if (portMpSelHeadFocus(i))
    {   /* (A / B came through from the head row: nothing for the stick) */
    }
    else if (joyGetStickXInRange(i, -2, 1) > 0)
    {
        if (step30 && mp_char_select_scroll_offset[i] == 0 && MPCHARSEL_SLIDE_IDLE(i)
            && mp_char_cur_select_player[i] < (num_chars_selectable_mp - 1))
        {
            mp_char_cur_select_player[i]++;
        }
    }
    else if (step30 && (joyGetStickXInRange(i, -2, 1) < -1) && (mp_char_select_scroll_offset[i] == 0) && MPCHARSEL_SLIDE_IDLE(i))
    {
        if (mp_char_cur_select_player[i] > 0)
        {
            mp_char_cur_select_player[i]--;
        }
    }

    /* the slide toward the current pick, 0xC a step */
    at = (mp_char_prev_select_player[i] * 0x54) + mp_char_select_scroll_offset[i];
    if (!step30)
    {
        /* between 30 Hz steps: the slide holds where it is */
    }
    else if (mp_char_cur_select_player[i] * 0x54 < at)
    {
        mp_char_select_scroll_offset[i] -= 0xC;
        if (mp_char_select_scroll_offset[i] < 0)
        {
            mp_char_select_scroll_offset[i] += 0x54;
            mp_char_prev_select_player[i]--;
        }
    }
    else if (at < mp_char_cur_select_player[i] * 0x54)
    {
        mp_char_select_scroll_offset[i] += 0xC;
        if (mp_char_select_scroll_offset[i] >= 0x54)
        {
            mp_char_select_scroll_offset[i] -= 0x54;
            mp_char_prev_select_player[i]++;
        }
    }
}

s32 portPpoNameUsable(const char *s)
{
    for (; *s != '\0'; s++)
    {
        if (*s != ' ' && *s != '.')
        {
            return TRUE;
        }
    }
    return FALSE;
}

static void portPpoPanelTick(s32 i)
{
    struct PortPpoPanel *p = &port_ppo[i];
    const s32 accept = joyGetButtonsPressedThisFrame(i, A_BUTTON | Z_TRIG);
    const s32 back = joyGetButtonsPressedThisFrame(i, B_BUTTON);
    const s32 start = joyGetButtonsPressedThisFrame(i, START_BUTTON);
    s32 nav;

    if (!p->armed)
    {
        if (joyGetButtons(i, A_BUTTON | Z_TRIG | B_BUTTON | START_BUTTON) == 0)
        {
            p->armed = TRUE;
        }
        return;
    }
    if (p->done)
    {
        if (back)
        {
            p->done = FALSE;
            sndPlaySfx((struct ALBankAlt_s *) g_musicSfxBufferPtr, DOOR_METAL_CLOSE2_SFX, NULL);
        }
        return;
    }
    if (p->view == PORT_PPO_VIEW_CHAR)
    {   /* Rare's carousel reads the pad itself */
        portPpoCharTick(i);
        return;
    }
    nav = portPpoNav(i);

    if (p->view == PORT_PPO_VIEW_ROWS)
    {
        if (nav == 3) p->row = (p->row + 1) % PORT_PPO_ROW_COUNT;
        if (nav == 4) p->row = (p->row + PORT_PPO_ROW_COUNT - 1) % PORT_PPO_ROW_COUNT;
        if (nav == 1 || nav == 2)
        {
            portPpoRowStep(i, p->row, (nav == 1) ? 1 : -1);
        }
        if (start)
        {   /* START = "I am done", from any row */
            p->done = TRUE;
            sndPlaySfx((struct ALBankAlt_s *) g_musicSfxBufferPtr, DOOR_METAL_CLOSE2_SFX, NULL);
        }
        else if (accept)
        {
            if (p->row == PORT_PPO_ROW_PROFILE)
            {
                portPpoListOpen(i);
            }
            else if (p->row == PORT_PPO_ROW_CHAR)
            {
                portPpoCharOpen(i);
            }
            else if (p->row == PORT_PPO_ROW_DONE)
            {
                p->done = TRUE;
            }
            else
            {
                portPpoRowStep(i, p->row, 1);
            }
            sndPlaySfx((struct ALBankAlt_s *) g_musicSfxBufferPtr, DOOR_METAL_CLOSE2_SFX, NULL);
        }
        return;
    }

    if (p->view == PORT_PPO_VIEW_LIST)
    {
        const s32 m = portProfileCount();
        s32 n;

        if (m != p->listN && (p->listMode == PORT_PPO_LIST_TOP || p->listMode == PORT_PPO_LIST_DELSURE))
        {
            p->listN = m;   /* fixed entries; "Delete NAME?" holds the name by value */
        }
        if (m != p->listN)
        {   /* another panel saved a profile and the list re-sorted under
             * this one. The pick follows what it NAMED: the same profile by
             * name, or No Profile by its place after the list. */
            if (p->listPick >= p->listN)
            {
                p->listPick += m - p->listN;
            }
            else
            {
                s32 k;

                for (k = 0; k < m && strcmp(portProfileName(k), p->listName) != 0; k++)
                {
                }
                p->listPick = (k < m) ? k : 0;
            }
            p->listN = m;
        }
        n = portPpoListCount(i);
        if (n <= 0)
        {   /* Load / Delete Which? with nothing left (another panel deleted the last) */
            portPpoListMode(i, PORT_PPO_LIST_TOP, 0);
            n = portPpoListCount(i);
        }
        if (p->listPick >= n) p->listPick = n - 1;
        if (p->listPick < 0) p->listPick = 0;
        if (nav == 3) p->listPick = (p->listPick + 1) % n;
        if (nav == 4) p->listPick = (p->listPick + n - 1) % n;
        if (portPpoListKind(i, p->listPick) == PORT_PPO_PICK_LOAD)
        {
            snprintf(p->listName, sizeof(p->listName), "%s", portProfileName(p->listPick));
        }
        if (p->listPick < p->listTop) p->listTop = p->listPick;
        if (p->listPick >= p->listTop + PORT_PPO_LIST_LINES) p->listTop = p->listPick - PORT_PPO_LIST_LINES + 1;
        if (back)
        {   /* one level back: Delete NAME? -> Delete Which? -> the menu -> the rows */
            if (p->listMode == PORT_PPO_LIST_DELSURE)
            {
                portPpoListMode(i, PORT_PPO_LIST_DELWHICH, 0);
            }
            else if (p->listMode == PORT_PPO_LIST_DELWHICH)
            {
                portPpoListMode(i, PORT_PPO_LIST_TOP, 2);
            }
            else if (p->listMode == PORT_PPO_LIST_LOAD)
            {
                portPpoListMode(i, PORT_PPO_LIST_TOP, 1);
            }
            else
            {
                p->view = PORT_PPO_VIEW_ROWS;
            }
        }
        else if (accept && portPpoListGrey(i, p->listPick))
        {
            /* greyed: another seat's profile, or an entry with nothing behind it */
        }
        else if (accept && p->listMode == PORT_PPO_LIST_DELWHICH)
        {   /* this one: ask first, No highlighted */
            snprintf(p->delName, sizeof(p->delName), "%s", portProfileName(p->listPick));
            portPpoListMode(i, PORT_PPO_LIST_DELSURE, 0);
            sndPlaySfx((struct ALBankAlt_s *) g_musicSfxBufferPtr, DOOR_METAL_CLOSE2_SFX, NULL);
        }
        else if (accept)
        {
            switch (portPpoListKind(i, p->listPick))
            {
                case PORT_PPO_PICK_NEW:
                    portPpoKeysOpen(i);
                    break;
                case PORT_PPO_PICK_OPENLOAD:
                    portPpoListMode(i, PORT_PPO_LIST_LOAD, 0);
                    break;
                case PORT_PPO_PICK_DELETE:
                    portPpoListMode(i, PORT_PPO_LIST_DELWHICH, 0);
                    break;
                case PORT_PPO_PICK_STATS:
                    p->view = PORT_PPO_VIEW_STATS;
                    p->statsPage = 0;
                    p->statsScroll = 0;
                    portMpStatsLoad(portProfileActive(i), p->stats);
                    break;
                case PORT_PPO_PICK_LOAD:
                    portProfileLoad(i, p->listPick);
                    p->view = PORT_PPO_VIEW_ROWS;
                    break;
                case PORT_PPO_PICK_DEL_NO:
                    portPpoListMode(i, PORT_PPO_LIST_DELWHICH, 0);
                    break;
                case PORT_PPO_PICK_DEL_YES:
                    portProfileDelete(i, p->delName);
                    portProfileRescan();
                    portPpoListMode(i, PORT_PPO_LIST_TOP, 2);   /* back on the menu, on Delete */
                    break;
                default:   /* No Profile */
                    portProfileClear(i);
                    p->view = PORT_PPO_VIEW_ROWS;
                    break;
            }
            sndPlaySfx((struct ALBankAlt_s *) g_musicSfxBufferPtr, DOOR_METAL_CLOSE2_SFX, NULL);
        }
        return;
    }

    if (p->view == PORT_PPO_VIEW_STATS)
    {   /* left / right turn the page; A, B or START go back to the profile menu, on Stats */
        if (nav == 1) { p->statsPage = (p->statsPage + 1) % PORT_PPO_STATS_PAGES; p->statsScroll = 0; }
        if (nav == 2) { p->statsPage = (p->statsPage + PORT_PPO_STATS_PAGES - 1) % PORT_PPO_STATS_PAGES; p->statsScroll = 0; }
        if (p->statsPage == 2)
        {   /* up / down scroll the Awards page's nineteen lines */
            const s32 maxscroll = 2 + PORT_MPSTAT_AWARDS - PORT_PPO_STATS_LINES;

            if (nav == 3 && p->statsScroll < maxscroll) p->statsScroll++;
            if (nav == 4 && p->statsScroll > 0) p->statsScroll--;
        }
        if (back || accept || start)
        {
            p->view = PORT_PPO_VIEW_LIST;
            portPpoListMode(i, PORT_PPO_LIST_TOP, 3);
            sndPlaySfx((struct ALBankAlt_s *) g_musicSfxBufferPtr, DOOR_METAL_CLOSE2_SFX, NULL);
        }
        return;
    }

    {   /* The keyboard: row 4 is three wide buttons, DEL / CAPS / OK (port_ppo_wide_*).
         * B deletes a character or backs out of an empty field, and START = OK. */
        s32 len = (s32) strlen(p->text);
        s32 ok = FALSE;

        if (p->keyRow == 4 && (nav == 1 || nav == 2))
        {   /* button to button, landing on the next one's first column */
            const s32 w = (portPpoWideAt(p->keyCol) + ((nav == 1) ? 1 : PORT_PPO_WIDE_COUNT - 1)) % PORT_PPO_WIDE_COUNT;

            p->keyCol = port_ppo_wide_col[w];
        }
        else if (nav == 1) p->keyCol = (p->keyCol + 1) % PORT_PPO_KEY_COLS;
        else if (nav == 2) p->keyCol = (p->keyCol + PORT_PPO_KEY_COLS - 1) % PORT_PPO_KEY_COLS;
        if (nav == 3) p->keyRow = (p->keyRow + 1) % PORT_PPO_KEY_ROWS;
        if (nav == 4) p->keyRow = (p->keyRow + PORT_PPO_KEY_ROWS - 1) % PORT_PPO_KEY_ROWS;

        if (back)
        {
            if (len > 0)
            {
                p->text[len - 1] = '\0';
            }
            else
            {
                portPpoListOpen(i);
            }
        }
        else if (start)
        {
            ok = TRUE;
        }
        else if (accept)
        {
            if (p->keyRow < 4)
            {
                if (len < portProfileNameMax() && len < PORT_PPO_NAME_BUF - 1)
                {
                    char ch = port_ppo_keys[p->keyRow][p->keyCol];

                    if (!p->caps && ch >= 'A' && ch <= 'Z')
                    {
                        ch = (char) (ch - 'A' + 'a');
                    }
                    p->text[len] = ch;
                    p->text[len + 1] = '\0';
                }
            }
            else if (portPpoWideAt(p->keyCol) == PORT_PPO_WIDE_DEL)
            {
                if (len > 0)
                {
                    p->text[len - 1] = '\0';
                }
            }
            else if (portPpoWideAt(p->keyCol) == PORT_PPO_WIDE_CAPS)
            {
                p->caps = !p->caps;
            }
            else
            {
                ok = TRUE;
            }
            sndPlaySfx((struct ALBankAlt_s *) g_musicSfxBufferPtr, DOOR_METAL_CLOSE2_SFX, NULL);
        }
        if (ok && portPpoNameUsable(p->text) && portProfileSave(i, p->text))
        {
            p->view = PORT_PPO_VIEW_ROWS;
        }
        else if (ok)
        {   /* refused: say why for two seconds, in place of the heading */
            const s32 seat = portProfileSeatOf(p->text);

            if (!portPpoNameUsable(p->text))
            {
                snprintf(p->keyMsg, sizeof(p->keyMsg), "Type a Name");
            }
            else if (seat >= 0 && seat != i)
            {
                snprintf(p->keyMsg, sizeof(p->keyMsg), "In Use by P%d", (int) seat + 1);
            }
            else
            {
                snprintf(p->keyMsg, sizeof(p->keyMsg), "Could Not Save");
            }
            p->keyMsgUntil = portProfNow() + 2000000ull;
        }
    }
}

void portPpoInterface(void)
{
    const s32 n = get_selected_num_players();
    s32 ndone = 0;
    s32 i;

    disable_all_switches(walletinst[0]);
    set_item_visibility_in_objinstance(walletinst[0], SW_TABS, 1);
    set_item_visibility_in_objinstance(walletinst[0], SW_BLANK, 1);
    frontUpdateControlStickPosition();

    if (port_ppo_phase == PORT_PPO_SEATING)
    {   /* an armed seat OWNS the tick: every pad is blanked while it listens */
        if (portInputAssignTick())
        {
            portInputAssignTake();   /* a pad, a skip or a timeout: all move on */
            port_ppo_exclude |= (1 << port_ppo_seat);   /* whatever they hold now is theirs */
            sndPlaySfx((struct ALBankAlt_s *) g_musicSfxBufferPtr, DOOR_METAL_CLOSE2_SFX, NULL);
            portPpoSeatNext(n);
        }
        return;
    }

    for (i = 0; i < n; i++)
    {
        portPpoPanelTick(i);
        if (port_ppo[i].done)
        {
            ndone++;
        }
    }
    if (portMpWaitScreenExitPressed(n))
    {
        sndPlaySfx((struct ALBankAlt_s *) g_musicSfxBufferPtr, DOOR_METAL_CLOSE2_SFX, NULL);
        frontChangeMenu(MENU_MP_OPTIONS, 0);
    }
    else if (ndone == n)
    {
        frontChangeMenu(MENU_MP_OPTIONS, 0);
    }
}

/* text centred on cx; the frontend font */
static Gfx *portPpoPrintCentred(Gfx *DL, s32 cx, s32 y, const char *text, s32 alpha)
{
    s32 th, tw;
    s32 x;

    textMeasure(&th, &tw, (u8 *) text, ptrFontZurichBoldChars, ptrFontZurichBold, 0);
    x = cx - (tw >> 1);
    DL = microcode_constructor(DL);
    return frontPrintText(DL, &x, &y, (s8 *) text, ptrFontZurichBoldChars, ptrFontZurichBold, alpha, viGetX(), viGetY(), 0, 0);
}

static Gfx *portPpoDrawRows(Gfx *DL, s32 i, s32 px, s32 py, s32 pw)
{
    const struct PortPpoPanel *p = &port_ppo[i];
    s32 row;

    for (row = 0; row < PORT_PPO_ROW_COUNT; row++)
    {
        const s32 y0 = py + PORT_PPO_MAIN_Y0 + row * PORT_PPO_MAIN_PITCH;
        const s32 grey = p->done || portPpoRowDisabled(i, row);
        const char *label = (row == PORT_PPO_ROW_DONE && p->done) ? "Ready\n" : portPpoRowLabel(row);
        const char *value = portPpoRowValue(i, row);
        s32 th, lw, vw;
        s32 x, y;

        if (row == p->row && !p->done)
        {
            DL = microcode_constructor_related_to_menus(DL, px + 7, y0 - 1, px + pw - 7, y0 + PORT_PPO_MAIN_PITCH - 1, 0x32);
        }
        textMeasure(&th, &lw, (u8 *) label, ptrFontZurichBoldChars, ptrFontZurichBold, 0);
        x = px + PORT_PPO_PAD_X;
        y = y0;
        DL = microcode_constructor(DL);
        DL = frontPrintText(DL, &x, &y, (s8 *) label, ptrFontZurichBoldChars, ptrFontZurichBold, grey ? 0x70 : 0xFF, viGetX(), viGetY(), 0, 0);
        if (value[0] != '\0')
        {   /* RIGHT-ALIGNED, and never over its label: a long bind config
             * name starts just past the label and runs off the panel's edge
             * (the panel's scissor cuts it) rather than being drawn on top */
            textMeasure(&th, &vw, (u8 *) value, ptrFontZurichBoldChars, ptrFontZurichBold, 0);
            x = px + pw - PORT_PPO_PAD_X - vw;
            if (x < px + PORT_PPO_PAD_X + lw + 8)
            {
                x = px + PORT_PPO_PAD_X + lw + 8;
            }
            y = y0;
            DL = microcode_constructor(DL);
            DL = frontPrintText(DL, &x, &y, (s8 *) value, ptrFontZurichBoldChars, ptrFontZurichBold, grey ? 0x70 : 0xFF, viGetX(), viGetY(), 0, 0);
        }
    }
    return DL;
}

static Gfx *portPpoDrawList(Gfx *DL, s32 i, s32 px, s32 py, s32 pw)
{
    const struct PortPpoPanel *p = &port_ppo[i];
    const s32 n = portPpoListCount(i);
    s32 line;

    for (line = 0; line < PORT_PPO_LIST_LINES && p->listTop + line < n; line++)
    {
        const s32 idx = p->listTop + line;
        const s32 y0 = py + PORT_PPO_ROW_Y0 + line * PORT_PPO_ROW_PITCH;
        s32 x = px + PORT_PPO_PAD_X;
        s32 y = y0;

        if (idx == p->listPick)
        {
            DL = microcode_constructor_related_to_menus(DL, px + 7, y0 - 1, px + pw - 7, y0 + PORT_PPO_ROW_PITCH - 1, 0x32);
        }
        DL = microcode_constructor(DL);
        DL = frontPrintText(DL, &x, &y, (s8 *) portPpoListText(i, idx), ptrFontZurichBoldChars, ptrFontZurichBold,
                            portPpoListGrey(i, idx) ? 0x70 : 0xFF, viGetX(), viGetY(), 0, 0);
    }
    return DL;
}

/* "1h 05m" / "4m 09s" */
static void portPpoStatsTime(char *out, size_t n, s32 secs)
{
    if (secs >= 3600)
    {
        snprintf(out, n, "%dh %02dm\n", (int) (secs / 3600), (int) ((secs / 60) % 60));
    }
    else
    {
        snprintf(out, n, "%dm %02ds\n", (int) (secs / 60), (int) (secs % 60));
    }
}

/* n * 100 / d as "42%", "-" when there is nothing to divide by */
static void portPpoStatsPct(char *out, size_t n, s32 num, s32 den)
{
    if (den <= 0)
    {
        snprintf(out, n, "-\n");
        return;
    }
    num = (num > den) ? den : num;   /* shotgun pellets: hits can outnumber trigger pulls */
    snprintf(out, n, "%d%%\n", (int) ((num * 100 + den / 2) / den));
}

/* THE STATS PAGE: eight label / value lines in the rows' places, two pages */
static Gfx *portPpoDrawStats(Gfx *DL, s32 i, s32 px, s32 py, s32 pw)
{
    const struct PortPpoPanel *p = &port_ppo[i];
    const s32 *v = p->stats;
    const s32 hits = v[PORT_MPSTAT_HEAD] + v[PORT_MPSTAT_BODY] + v[PORT_MPSTAT_LIMB] + v[PORT_MPSTAT_OTHER];
    const s32 finished = v[PORT_MPSTAT_MATCHES] - v[PORT_MPSTAT_ABANDONED];
    char val[8][24];
    const char *label[8];
    s32 line;

    if (p->statsPage == 0)
    {
        label[0] = "Matches\n";     snprintf(val[0], sizeof(val[0]), "%d\n", (int) v[PORT_MPSTAT_MATCHES]);
        label[1] = "Wins\n";        snprintf(val[1], sizeof(val[1]), "%d\n", (int) v[PORT_MPSTAT_WINS]);
        label[2] = "Win Rate\n";    portPpoStatsPct(val[2], sizeof(val[2]), v[PORT_MPSTAT_WINS], finished);
        label[3] = "Abandoned\n";   snprintf(val[3], sizeof(val[3]), "%d\n", (int) v[PORT_MPSTAT_ABANDONED]);
        label[4] = "Points\n";      snprintf(val[4], sizeof(val[4]), "%d\n", (int) v[PORT_MPSTAT_KILLS]);
        label[5] = "Losses\n";      snprintf(val[5], sizeof(val[5]), "%d\n", (int) v[PORT_MPSTAT_DEATHS]);
        label[6] = "Points/Losses\n";   /* the cart's words (LmpmenuE "LOSSES"; Murk 2026-11-07) */
        if (v[PORT_MPSTAT_DEATHS] > 0)
        {
            snprintf(val[6], sizeof(val[6]), "%.2f\n", (double) v[PORT_MPSTAT_KILLS] / (double) v[PORT_MPSTAT_DEATHS]);
        }
        else
        {
            snprintf(val[6], sizeof(val[6]), (v[PORT_MPSTAT_KILLS] > 0) ? "%d.00\n" : "-\n", (int) v[PORT_MPSTAT_KILLS]);
        }
        label[7] = "Time Played\n"; portPpoStatsTime(val[7], sizeof(val[7]), v[PORT_MPSTAT_SECONDS]);
    }
    else if (p->statsPage == 2)
    {   /* AWARDS: damage dealt / taken, then every award, nineteen lines through an
         * eight-line window (up / down scroll). The names are Rare's endscreen
         * strings (LmpmenuE), in its AWARD_* bit order. */
        static const char *const awardName[PORT_MPSTAT_AWARDS] = {
            "Lemming Award\n", "Where's the Ammo?\n", "Where's the Armor?\n", "AC -10 Award\n",
            "Marksmanship Award\n", "Most Professional\n", "Most Deadly\n", "Mostly Harmless\n",
            "Most Cowardly\n", "Most Frantic\n", "Most Honorable\n", "Most Dishonorable\n",
            "Shortest Innings\n", "Longest Innings\n", "Double Kill\n", "Triple Kill\n", "Quad Kill (Doh!)\n",
        };

        for (line = 0; line < 8; line++)
        {
            const s32 e = p->statsScroll + line;

            if (e == 0)
            {
                label[line] = "Damage Dealt\n";
                snprintf(val[line], sizeof(val[line]), "%d\n", (int) v[PORT_MPSTAT_DMG_DEALT]);
            }
            else if (e == 1)
            {
                label[line] = "Damage Taken\n";
                snprintf(val[line], sizeof(val[line]), "%d\n", (int) v[PORT_MPSTAT_DMG_TAKEN]);
            }
            else if (e - 2 < PORT_MPSTAT_AWARDS)
            {
                label[line] = awardName[e - 2];
                snprintf(val[line], sizeof(val[line]), "%d\n", (int) v[PORT_MPSTAT_AWARD0 + e - 2]);
            }
            else
            {
                label[line] = "\n";
                val[line][0] = '\n';
                val[line][1] = '\0';
            }
        }
        if (p->statsScroll > 0 || p->statsScroll + 8 < 2 + PORT_MPSTAT_AWARDS)
        {   /* more above / below: the drop-down's three narrowing bars, at the panel's right */
            const s32 ax = px + pw - 7;   /* right of the values (they end PORT_PPO_PAD_X in) */
            const s32 y0 = py + PORT_PPO_ROW_Y0;
            const s32 y1 = py + PORT_PPO_ROW_Y0 + 7 * PORT_PPO_ROW_PITCH + 10;
            s32 k;

            for (k = 0; k < 3; k++)
            {
                if (p->statsScroll > 0)
                {
                    DL = microcode_constructor_related_to_menus(DL, ax + k, y0 - 4 + k, ax + 6 - k, y0 - 3 + k, 0x000000FF);
                }
                if (p->statsScroll + 8 < 2 + PORT_MPSTAT_AWARDS)
                {
                    DL = microcode_constructor_related_to_menus(DL, ax + k, y1 + 2 - k, ax + 6 - k, y1 + 3 - k, 0x000000FF);
                }
            }
            DL = microcode_constructor(DL);
        }
    }
    else
    {
        label[0] = "Suicides\n";     snprintf(val[0], sizeof(val[0]), "%d\n", (int) v[PORT_MPSTAT_SUICIDES]);
        label[1] = "Shots\n";        snprintf(val[1], sizeof(val[1]), "%d\n", (int) v[PORT_MPSTAT_SHOTS]);
        label[2] = "Accuracy\n";     portPpoStatsPct(val[2], sizeof(val[2]), hits, v[PORT_MPSTAT_SHOTS]);
        label[3] = "Head Hits\n";    portPpoStatsPct(val[3], sizeof(val[3]), v[PORT_MPSTAT_HEAD], hits);
        label[4] = "Body Hits\n";    portPpoStatsPct(val[4], sizeof(val[4]), v[PORT_MPSTAT_BODY], hits);
        label[5] = "Limb Hits\n";    portPpoStatsPct(val[5], sizeof(val[5]), v[PORT_MPSTAT_LIMB], hits);
        label[6] = "Best Streak\n";  snprintf(val[6], sizeof(val[6]), "%d\n", (int) v[PORT_MPSTAT_STREAK]);
        label[7] = "Longest Life\n"; portPpoStatsTime(val[7], sizeof(val[7]), v[PORT_MPSTAT_LONGESTLIFE]);
    }
    for (line = 0; line < 8; line++)
    {
        const s32 y0 = py + PORT_PPO_ROW_Y0 + line * PORT_PPO_ROW_PITCH;
        s32 th, vw;
        s32 x = px + PORT_PPO_PAD_X;
        s32 y = y0;

        DL = microcode_constructor(DL);
        DL = frontPrintText(DL, &x, &y, (s8 *) label[line], ptrFontZurichBoldChars, ptrFontZurichBold, 0xFF, viGetX(), viGetY(), 0, 0);
        textMeasure(&th, &vw, (u8 *) val[line], ptrFontZurichBoldChars, ptrFontZurichBold, 0);
        x = px + pw - PORT_PPO_PAD_X - vw;
        y = y0;
        DL = microcode_constructor(DL);
        DL = frontPrintText(DL, &x, &y, (s8 *) val[line], ptrFontZurichBoldChars, ptrFontZurichBold, 0xFF, viGetX(), viGetY(), 0, 0);
    }
    return DL;
}

static Gfx *portPpoDrawKeys(Gfx *DL, s32 i, s32 px, s32 py, s32 pw)
{
    const struct PortPpoPanel *p = &port_ppo[i];
    const s32 gx = px + (pw >> 1) - ((PORT_PPO_KEY_COLS * PORT_PPO_KEY_W) >> 1);
    const s32 gy = py + PORT_PPO_KEY_Y0;
    char field[PORT_PPO_NAME_BUF + 4];
    s32 r, c;

    /* the name so far, with its caret, in a darker well over the keys */
    DL = microcode_constructor_related_to_menus(DL, gx, py + PORT_PPO_ROW_Y0 - 1, gx + PORT_PPO_KEY_COLS * PORT_PPO_KEY_W,
            py + PORT_PPO_ROW_Y0 + 15, 0x00000040);
    snprintf(field, sizeof(field), "%s_\n", p->text);
    {
        s32 x = gx + 3;
        s32 y = py + PORT_PPO_ROW_Y0;

        DL = microcode_constructor(DL);
        DL = frontPrintText(DL, &x, &y, (s8 *) field, ptrFontZurichBoldChars, ptrFontZurichBold, 0xFF, viGetX(), viGetY(), 0, 0);
    }
    for (r = 0; r < PORT_PPO_KEY_ROWS; r++)
    {
        for (c = 0; c < PORT_PPO_KEY_COLS; c++)
        {
            const s32 wide = (r == 4);
            const s32 span = wide ? port_ppo_wide_span[portPpoWideAt(c)] : 1;
            const s32 x0 = gx + c * PORT_PPO_KEY_W;
            const s32 y0 = gy + r * PORT_PPO_KEY_H;
            const s32 hot = (r == p->keyRow) && (wide ? (portPpoWideAt(c) == portPpoWideAt(p->keyCol)) : (c == p->keyCol));
            /* CAPS stays lit RED while it is on, brighter under the selector:
             * the small-font keys cannot show their case, so the button is
             * the only thing that can (the save-config keyboard's rule) */
            const s32 capslit = wide && portPpoWideAt(c) == PORT_PPO_WIDE_CAPS && p->caps;
            char label[8];
            s32 th, tw;
            s32 x, y;

            if (wide && c != port_ppo_wide_col[portPpoWideAt(c)])
            {
                continue;   /* a wide button is drawn once, at its start */
            }
            if (wide)
            {
                snprintf(label, sizeof(label), "%s", port_ppo_wide_text[portPpoWideAt(c)]);
            }
            else if (port_ppo_keys[r][c] == ' ')
            {
                snprintf(label, sizeof(label), "SP\n");   /* a blank cell reads as a gap in the grid, not as a key */
            }
            else
            {   /* caps off: the small font draws a lower-case letter as a
                 * SMALLER capital, so the grid does shrink to say so */
                char ch = port_ppo_keys[r][c];

                if (!p->caps && ch >= 'A' && ch <= 'Z')
                {
                    ch = (char) (ch - 'A' + 'a');
                }
                snprintf(label, sizeof(label), "%c\n", ch);
            }
            if (hot || capslit)
            {
                DL = microcode_constructor_related_to_menus(DL, x0, y0 - 1, x0 + span * PORT_PPO_KEY_W - 2,
                        y0 + PORT_PPO_KEY_H - 2,
                        capslit ? (hot ? PORT_OSK_COL_CAPS_HOT : PORT_OSK_COL_CAPS) : PORT_SHEET_COL_LIST_HOT);
            }
            /* the small font, as the save-config keyboard uses (PORT_OSK_CHARS):
             * its glyphs fit a 14-wide cell, the frontend font's W does not */
            textMeasure(&th, &tw, (u8 *) label, PORT_OSK_CHARS, PORT_OSK_FONT, 0);
            x = x0 + ((span * PORT_PPO_KEY_W - 2 - tw) >> 1);
            y = portOskInkY(y0 - 1, PORT_PPO_KEY_H - 1, (label[0] == ' ') ? 'A' : label[0]);
            DL = microcode_constructor(DL);
            DL = frontPrintText(DL, &x, &y, (s8 *) label, PORT_OSK_CHARS, PORT_OSK_FONT, (hot || capslit) ? -1 : 0xFF, viGetX(), viGetY(), 0, 0);
        }
    }
    return DL;
}

/* constructor_menu0F_mpcharsel's body for one player, in that player's panel
 * (the rectangles are the same ones). */
Gfx *portPpoDrawChar(Gfx *DL, s32 i, s32 px, s32 py, s32 pw)
{
    const s32 cx = px + (pw >> 1);
    const s32 prev = mp_char_prev_select_player[i];
    const s32 slide = cx - mp_char_select_scroll_offset[i];
    const s32 size = size_mp_select_image_player[i];
    s32 k;

    if (player_has_selected_char[i] == 0 && size == 0 && !portMpSelHeadRowOn(i))
    {
        DL = portPpoPrintCentred(DL, cx, py + 5, (const char *) langGet(getStringID(LTITLE, TITLE_STR_85_SELECTCHARACTER)), 0xFF);
    }
    DL = portMpSelHeadRowDraw(DL, i, cx, py + 13);   /* the heads, above the characters (in the title's place) */
    DL = portPpoPrintCentred(DL, cx, py + 0x46 + 0x32, portMpSelNameText(i), 0xFF);   /* the character, + the head picked on the row above */
    DL = frontRenderCharacterPortrait(DL, px + 0xD, (px + pw) - 0xE, slide, py + 0x46, portMpCharAt(prev), size);
    if ((player_has_selected_char[i] == 0 && size == 0) || prev != mp_char_cur_select_player[i])
    {   /* the neighbours, three each side */
        for (k = -3; k <= 3; k++)
        {
            if (k != 0 && prev + k >= 0 && prev + k < num_chars_selectable_mp)
            {
                DL = frontRenderCharacterPortrait(DL, px + 0xD, (px + pw) - 0xE, slide + k * 0x54, py + 0x46, portMpCharAt(prev + k), size);
            }
        }
    }
    return DL;
}

Gfx *portPpoDraw(Gfx *DL)
{
    const s32 n = get_selected_num_players();
    s32 i;

    DL = viSetFillColor(DL, 0, 0, 0);
    DL = viFillScreen(DL);
    DL = frontSetupMenuBackground(DL);
    DL = microcode_constructor(DL);
    /* Rare's dividers, as the control style screen drew them */
    DL = microcode_constructor_related_to_menus(DL, 0x26, 0xA9, 0x184, 0xAB, 0x90);
    if (n >= 3)
    {
        DL = microcode_constructor_related_to_menus(DL, 0xD4, 0x1E, 0xD6, 0x136, 0x80);
    }

    for (i = 0; i < n; i++)
    {
        const struct PortPpoPanel *p = &port_ppo[i];
        char head[48];
        s32 px, py, pw;
        s32 cx;

        portPpoPanelRect(i, n, &px, &py, &pw);
        cx = px + (pw >> 1);
        gDPSetScissor(DL++, G_SC_NON_INTERLACE, px + 6, py + 5, px + pw - 6, py + PORT_PPO_PANEL_H - 5);

        if (port_ppo_phase == PORT_PPO_SEATING)
        {
            const s32 dev = portInputSlotDevice(i);

            snprintf(head, sizeof(head), "P%d\n", (int) i + 1);
            DL = portPpoPrintCentred(DL, cx, py + PORT_PPO_HEAD_Y, head, 0xFF);
            if (i == port_ppo_seat)
            {
                DL = portPpoPrintCentred(DL, cx, py + 46, "Press a Button\n", 0xFF);
                DL = portPpoPrintCentred(DL, cx, py + 62, "on Your Controller\n", 0xFF);
                DL = portPpoPrintCentred(DL, cx, py + 92, "P1 Skips\n", 0x70);
            }
            else if (i == PLAYER_1)
            {
                DL = portPpoPrintCentred(DL, cx, py + 54,
                        (port_ppo_p1pad && dev > 0) ? portInputDeviceLabel(dev) : "Keyboard and Mouse\n", 0x70);
            }
            else if (i < port_ppo_seat)
            {
                DL = portPpoPrintCentred(DL, cx, py + 54, (dev > 0) ? portInputDeviceLabel(dev) : "No Input\n", 0x70);   /* "No Input", the folder's word */
            }
            else
            {
                DL = portPpoPrintCentred(DL, cx, py + 54, "Waiting\n", 0x70);
            }
            continue;
        }

        if (p->view == PORT_PPO_VIEW_CHAR)
        {   /* the carousel has its own heading */
            DL = portPpoDrawChar(DL, i, px, py, pw);
            continue;
        }
        if (p->view == PORT_PPO_VIEW_KEYS)
        {
            if (p->keyMsg[0] != '\0' && portProfNow() < p->keyMsgUntil)
            {
                snprintf(head, sizeof(head), "%s\n", p->keyMsg);
            }
            else
            {
                snprintf(head, sizeof(head), "P%d Name\n", (int) i + 1);
            }
        }
        else if (p->view == PORT_PPO_VIEW_LIST && p->listMode == PORT_PPO_LIST_LOAD)
        {
            snprintf(head, sizeof(head), "Load Profile\n");
        }
        else if (p->view == PORT_PPO_VIEW_LIST && p->listMode == PORT_PPO_LIST_DELWHICH)
        {
            snprintf(head, sizeof(head), "Delete Which?\n");
        }
        else if (p->view == PORT_PPO_VIEW_LIST && p->listMode == PORT_PPO_LIST_DELSURE)
        {
            snprintf(head, sizeof(head), "Delete %s?\n", p->delName);
        }
        else if (p->view == PORT_PPO_VIEW_LIST)
        {
            snprintf(head, sizeof(head), "P%d Profile\n", (int) i + 1);
        }
        else if (p->view == PORT_PPO_VIEW_STATS)
        {
            /* no name in 3P / 4P: a quadrant has no room for it */
            snprintf(head, sizeof(head), "%s%s%s %d/%d\n",
                     (get_selected_num_players() >= 3) ? "" : portProfileActive(i),
                     (get_selected_num_players() >= 3) ? "" : " ",
                     (p->statsPage == 0) ? "Record" : (p->statsPage == 1) ? "Shooting" : "Awards",
                     (int) p->statsPage + 1, PORT_PPO_STATS_PAGES);
        }
        else if (portProfileActive(i)[0] != '\0')
        {
            snprintf(head, sizeof(head), "%s\n", portProfileActive(i));
        }
        else
        {
            snprintf(head, sizeof(head), "P%d\n", (int) i + 1);
        }
        {   /* what the player plays on, left of the heading (port_textures.c; the Style row's own rule) */
            const s32 dev = portPpoDevice(i);
            const s32 kind = (i == PLAYER_1 && !port_ppo_p1pad) ? PORT_DEV_KBM : (dev < 0) ? 0
                           : portInputDeviceModeIsN64(dev) ? PORT_DEV_N64 : PORT_DEV_CON;
            s32 th = 0, tw = 0;

            if (kind != 0)
            {
                textMeasure(&th, &tw, (u8 *) head, ptrFontZurichBoldChars, ptrFontZurichBold, 0);
                DL = portDeviceIconDraw(DL, kind, (f32) (cx - (tw >> 1)) - portDeviceIconWidth(kind, 10.0f) - 4.0f,
                                        (f32) (py + PORT_PPO_HEAD_Y + 1), 10.0f, 0x000000C0u);
            }
        }
        DL = portPpoPrintCentred(DL, cx, py + PORT_PPO_HEAD_Y, head, 0xFF);
        if (p->view == PORT_PPO_VIEW_KEYS)
        {
            DL = portPpoDrawKeys(DL, i, px, py, pw);
        }
        else if (p->view == PORT_PPO_VIEW_LIST)
        {
            DL = portPpoDrawList(DL, i, px, py, pw);
        }
        else if (p->view == PORT_PPO_VIEW_STATS)
        {
            DL = portPpoDrawStats(DL, i, px, py, pw);
        }
        else
        {
            DL = portPpoDrawRows(DL, i, px, py, pw);
        }
    }

    DL = combiner_bayer_lod_perspective(DL);
    return DL;
}
