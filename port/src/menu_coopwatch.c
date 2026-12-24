/* The Co-Op pause menu: objectives, inventory and options pages on the
 * multiplayer watch. Moved out of src/game/mpmenu.c. */

#include <ultra64.h>
#include "cartconst.h" /* WATCHCOL: this cart's watch text colours (cartconst.c) */
#include <stdio.h> /* snprintf for the profile-name rank lines */
#include <string.h> /* strlen: the Co-Op page word wrap */
#include <music.h>
#include <bondgame.h>
#include <bondinv.h>
#include <bondconstants.h>
#include <boss.h>
#include <joy.h>
#include <random.h>
#include "textrelated.h"
#include "frametiming.h"
#include "player.h"
#include "mpmenu.h"
#include "gun.h"
#include "front.h"
#include "lv.h"
#include "language.h"
#include "mp_music.h"
#include "file.h"
#include "assets/obseg/text/LmpmenuE.h"
/* PORT: these declare functions this file called undeclared (implicit int on 64-bit) */
#include "bg.h"
#include "fr.h"
#include "port_game.h"
#include <string.h> /* memset */
#include "port_mpstats.h"
#include "game_internal.h"

/* CO-OP PAUSE MENU (docs/port/coop.md; Murk: "mirror the SP layout closely but
 * not exact. First menu show our objectives being passed or failed with a way
 * to abort and pause for all players. 2nd page is our inventory we can scroll,
 * no need for a 3d model in the background. No need for other pages. We don't
 * care for kills and that in Coop").
 *
 * Multiplayer's watch, re-dressed: START opens it per player (mpmenuon, so the
 * player's own actions stop and the gauges show, as in MP); two pages,
 * left / right between them.
 *   OBJECTIVES - the solo watch's "mission status:", every objective of the
 *     difficulty with its verdict, then PAUSE (MP's: the whole game holds,
 *     only the one who paused lets go) and ABORT: (the solo watch's confirm /
 *     cancel; the mission ends ABORTED on the report, no awards screen).
 *   INVENTORY  - the player's own items, scrolled up / down; A equips, as the
 *     solo watch does. No model.
 * B or START closes (B first backs out of the abort question). While the game
 * is paused, every view without the menu up says PAUSED. */
#include "assets/obseg/text/LoptionE.h"
#include "assets/obseg/text/LmiscE.h"
#include "objective_status.h"

extern u8 *get_text_for_objective(int objectiveIndex);
extern u16 *bondinvGetNameByIndex(s32 index);
extern s32 bondinvGetTextbyInvIndex(s32 index);
extern void bondinvSetCurEquippedItem(int current_item);
extern void bondinvDetermineEquippedItem(void);
extern InvItem *bondinvGetItemByIndex(s32 index);
extern int bondinvGetCurEquippedItem(void);

#define COOP_PAGE_OBJECTIVES 0
#define COOP_PAGE_INVENTORY  1
#define COOP_ACT_CANCEL      0   /* the objectives page's action row (A opens it) */
#define COOP_ACT_PAUSE       1
#define COOP_ACT_ABORT       2
#define COOP_PAGE_PLAYERS    2   /* the Modern Watch's player list: MP's first page, Co-Op's left of OBJECTIVES */

static s32 s_CoopPage[MAX_PLAYER_COUNT];
static s32 s_CoopActOn[MAX_PLAYER_COUNT];     /* the action row is up: left / right pick, A acts */
static s32 s_CoopAct[MAX_PLAYER_COUNT];
/* THE PLAYERS PAGE'S CURSOR (Murk 2026-12-18): up / down walks the list (-1 = none: the own row
 * lit as before); online a host - or a dedicated host's leader - presses A on another player for
 * KICK <name>? (A yes, B no: netfront.c netfrontSeatKickId / netfrontPlayerKick). The list's
 * order is the last drawn one (most points first), kept here for the tick. */
static s32 s_WatchListSel[MAX_PLAYER_COUNT];
static s32 s_WatchListN[MAX_PLAYER_COUNT];
static s32 s_WatchListSeat[MAX_PLAYER_COUNT][MAX_PLAYER_COUNT];
static s32 s_WatchKickAsk[MAX_PLAYER_COUNT];   /* seat + 1 asked about (0 = no question up) */
static s32 s_CoopObjTop[MAX_PLAYER_COUNT];    /* first objective shown (up / down scroll) */
static s32 s_CoopObjMore[MAX_PLAYER_COUNT];   /* the last draw left objectives below the page */
static s32 s_CoopInvSel[MAX_PLAYER_COUNT];
static s32 s_CoopInvTop[MAX_PLAYER_COUNT];
static s32 s_CoopYWasCentre[MAX_PLAYER_COUNT];

/* CO-OP WATCH ARM (Murk: "make the 3rd person model play the 2D animation, and
 * reverse it when unpaused"): the frame of ANIM 0x2D (bond_watch, the solo
 * watch's arm) on each player's body as the others see it. It climbs to 20 (the
 * wrist up, where the solo arm stops) while the menu is up and runs back to 0
 * once it closes; playerTick (bondview2.c) poses the body by it. Stepped once a
 * player a frame here, as playerTick runs once a viewport. */
#define COOP_ARM_TOP   PORT_COOP_ARM_TOP
#define COOP_ARM_SPEED 1.5f    /* frames a tick: 3x the anim's own pace (Murk: "a third of its current length") */

f32 g_portCoopWatchArm[MAX_PLAYER_COUNT];

void portCoopWatchArmStep(s32 pn)
{
    if (g_CurrentPlayer->mpmenuon)
    {
        g_portCoopWatchArm[pn] += g_GlobalTimerDelta * COOP_ARM_SPEED;
        if (g_portCoopWatchArm[pn] > COOP_ARM_TOP)
        {
            g_portCoopWatchArm[pn] = COOP_ARM_TOP;
        }
    }
    else if (g_portCoopWatchArm[pn] > 0.0f)
    {
        g_portCoopWatchArm[pn] -= g_GlobalTimerDelta * COOP_ARM_SPEED;
        if (g_portCoopWatchArm[pn] < 0.0f)
        {
            g_portCoopWatchArm[pn] = 0.0f;
        }
    }
}

/* GE_WATCHFAKE=n (screenshots only): an offline match plays the Modern Watch,
 * its player list n made-up seats (s_WatchFakeRows, below) */
static s32 portWatchFake(void)
{
    static s32 fake = -1;

    if (fake < 0)
    {
        const char *e = getenv("GE_WATCHFAKE");

        fake = (e != NULL && e[0] >= '1' && e[0] <= '8') ? (e[0] - '0') : 0;
    }
    return fake;
}

/** MODERN WATCH (proto 69, docs/port/netplay.md "Modern Watch"): Co-Op's watch
 * is the menu - always in Co-Op; in an online deathmatch whose host's Watch
 * rule is Modern (net.c netModernWatch) until the match is over (the endscreen
 * stays Rare's). Offline MP keeps Rare's watch. */
s32 portModernWatchActive(void)
{
    if (portCoopActive())
    {
        return 1;
    }
    if (g_gameOverFlag)
    {
        return 0;
    }
    return portWatchFake() > 0 && getPlayerCount() > 1;
}

/** the current view's watch is on screen: open, or still going up / down */
s32 portCoopWatchUp(void)
{
    return portModernWatchActive() && (g_CurrentPlayer->mpmenuon || g_portCoopWatchArm[get_cur_playernum()] > 0.0f);
}

/** CO-OP WATCH (Murk: "the green background and the health and armour huds
 * to 'open' from the centre like the SP watch ... open from the middle
 * horizontally. Kind of like the CRT opening animation ... don't expand it
 * horizontally, just vertically", at "the same speed as the current sped up 3rd
 * person animation"): the green face's and the arcs' scale up / down on the arm
 * counter, from a thin line across the middle to full (eased); closing runs it
 * back. *sx stays 1 (full width throughout). 1, 1 when no watch is up, so the
 * damage arcs draw as ever. */
void portCoopWatchOpen(f32 *sx, f32 *sy)
{
    f32 t;

    *sx = 1.0f;
    *sy = 1.0f;
    if (!portCoopWatchUp())
    {
        return;
    }
    t = 1.0f - g_portCoopWatchArm[get_cur_playernum()] / COOP_ARM_TOP;
    *sy = 0.02f + 0.98f * (1.0f - t * t);   /* 0.02: the line it opens from */
}

static void portCoopWatchClose(s32 pn)
{
    g_CurrentPlayer->mpmenuon = FALSE;
    g_CurrentPlayer->healthdisplaytime = 0;   /* MP's leaves the arcs up; Co-Op's go down with the watch */
    s_CoopActOn[pn] = 0;

    if (g_pausedFlag && who_paused == pn)
    {
        g_pausedFlag = 0;
        lvlSetControlsLockedFlag(0);
    }
}

static void portCoopAbort(void)
{
    s32 i;

    for (i = 0; i < getPlayerCount(); i++)
    {
        g_playerPointers[i]->mpmenuon = FALSE;
    }
    g_pausedFlag = 0;
    lvlSetControlsLockedFlag(0);
    mission_failed_or_aborted = TRUE;
    set_missionstate(MISSION_STATE_0);
    bossRunTitleStage();   /* the solo watch's abort: the report says ABORTED */
}


/* CO-OP LIVES (lv.c): every player is out of lives and down - the mission
 * ends as a solo death does, KILLED IN ACTION on the report, and is played
 * again from the menus. Once: g_isBondKIA is set on the first call and only
 * a new mission clears it (a single Co-Op death leaves it alone). */
void portCoopMissionLost(void)
{
    s32 i;

    if (g_isBondKIA)
    {
        return;
    }
    for (i = 0; i < getPlayerCount(); i++)
    {
        g_playerPointers[i]->mpmenuon = FALSE;
    }
    g_pausedFlag = 0;
    lvlSetControlsLockedFlag(0);
    g_isBondKIA = TRUE;
    set_missionstate(MISSION_STATE_0);
    bossRunTitleStage();
}

/** the page beside `page` (dir -1 left, +1 right), -1 = none: Co-Op PLAYERS <
 * OBJECTIVES > INVENTORY (Murk: "the new player list to be to the left on the
 * Coop watch menu"), MP's Modern Watch PLAYERS > INVENTORY */
static s32 portCoopPageStep(s32 page, s32 dir)
{
    static const s32 coop[] = { COOP_PAGE_PLAYERS, COOP_PAGE_OBJECTIVES, COOP_PAGE_INVENTORY };
    static const s32 mp[] = { COOP_PAGE_PLAYERS, COOP_PAGE_INVENTORY };
    const s32 *order = portCoopActive() ? coop : mp;
    const s32 count = portCoopActive() ? 3 : 2;
    s32 i;

    for (i = 0; i < count; i++)
    {
        if (order[i] == page)
        {
            return (i + dir >= 0 && i + dir < count) ? order[i + dir] : -1;
        }
    }
    return -1;
}

/** the page whose A brings up the action row */
static s32 portCoopActPage(void)
{
    return portCoopActive() ? COOP_PAGE_OBJECTIVES : COOP_PAGE_PLAYERS;
}


/** the Modern Watch in MP has no PAUSE (online nothing pauses: the MP watch
 * skips its PAUSE page too) - online its slot is SPECTATE */
static s32 portModernActSkip(s32 act)
{
    return act == COOP_ACT_PAUSE && !portCoopActive();
}

static void portCoopOpen(s32 pn, s32 page)
{
    g_CurrentPlayer->mpmenuon = TRUE;
    g_CurrentPlayer->mpmenumode = MENU_PAUSE;
    g_CurrentPlayer->mpjoywascentre = 1;
    g_CurrentPlayer->apparenthealth = g_CurrentPlayer->bondhealth;
    g_CurrentPlayer->apparentarmour = g_CurrentPlayer->bondarmour;
    s_CoopPage[pn] = page;
    s_CoopActOn[pn] = 0;
    s_WatchListSel[pn] = -1;
    s_WatchKickAsk[pn] = 0;
    s_CoopAct[pn] = portModernActSkip(COOP_ACT_PAUSE) ? COOP_ACT_CANCEL : COOP_ACT_PAUSE;
    s_CoopObjTop[pn] = 0;
    s_CoopYWasCentre[pn] = 1;
    bondinvDetermineEquippedItem();   /* the inventory opens on what is in hand */
    s_CoopInvSel[pn] = bondinvGetCurEquippedItem();
    if (s_CoopInvSel[pn] < 0)
    {
        s_CoopInvSel[pn] = 0;
    }
}

/** up = -1, down = +1, else 0: d-pad, C buttons, or a fresh stick push */
static s32 portCoopWatchUpDown(s32 pn)
{
    const s32 y = joyGetStickYInRange(pn, -2, 1);
    s32 d = 0;

    if (joyGetButtonsPressedThisFrame(pn, U_JPAD | U_CBUTTONS) || (y >= 1 && s_CoopYWasCentre[pn]))
    {
        d = -1;
    }
    else if (joyGetButtonsPressedThisFrame(pn, D_JPAD | D_CBUTTONS) || (y < -1 && s_CoopYWasCentre[pn]))
    {
        d = 1;
    }
    s_CoopYWasCentre[pn] = (y == 0) || (y == -1);
    return d;
}

/** Equip inventory row `index` the way the weapon cycle does: the gun in hand
 * goes down and the new one comes up (gunRequestHandWeaponChange) - not
 * dropped into the hand and then reloaded. */
static void portCoopEquip(s32 index)
{
    InvItem *item = bondinvGetItemByIndex(index);
    s32 right = bondinvGetTextbyInvIndex(index);
    s32 left = ITEM_UNARMED;

    if (item != NULL && item->type == INV_ITEM_DUAL)
    {
        right = item->type_inv_item.type_dual.weapon_right;
        left = item->type_inv_item.type_dual.weapon_left;
    }
    gunRequestHandWeaponChange(GUNRIGHT, right, 1);
    gunRequestHandWeaponChange(GUNLEFT, left, 1);
}

void portCoopWatchTick(s32 pn)
{
    const s32 x_centered = joyGetStickXInRange(pn, -2, 1);
    s32 ud;

    if (g_CurrentPlayer->bonddead)
    {
        if (g_CurrentPlayer->mpmenuon)
        {
            portCoopWatchClose(pn);
        }
        return;
    }

    if (!g_CurrentPlayer->mpmenuon)
    {
        static s32 harness = -1;   /* GE_COOPMENU=0|1|2: open player 1's on that page ~5 s into play (headless shots) */

        if (portCoopCutsceneActive())
        {
            return;   /* START is the intro's skip; the menu waits for play */
        }
        if (harness == -1)
        {
            const char *e = getenv("GE_COOPMENU");

            harness = (e != NULL && e[0] >= '0' && e[0] <= '2') ? (e[0] - '0') : -2;
        }
        if (harness >= 0 && pn == 0 && getMissiontimer() > 300)
        {
            portCoopOpen(pn, harness);
            if (harness == portCoopActPage())
            {
                s_CoopActOn[pn] = 1;   /* the shot shows the action row lit */
            }
            harness = -2;
            return;
        }
        if (joyGetButtonsPressedThisFrame(pn, START_BUTTON))
        {
            mpwatchPlayBeep();
            portCoopOpen(pn, portCoopActive() ? COOP_PAGE_OBJECTIVES : COOP_PAGE_PLAYERS);   /* MP: the player list first */
        }
        return;
    }

    ud = portCoopWatchUpDown(pn);

    if (s_CoopPage[pn] == COOP_PAGE_PLAYERS && !s_CoopActOn[pn] && s_WatchListSel[pn] >= 0
        && joyGetButtonsPressedThisFrame(pn, B_BUTTON))
    {   /* B lets go of the cursor first */
        mpwatchPlayBeep();
        s_WatchListSel[pn] = -1;
        return;
    }

    if (joyGetButtonsPressedThisFrame(pn, START_BUTTON)
        || (joyGetButtonsPressedThisFrame(pn, B_BUTTON) && !s_CoopActOn[pn]))
    {
        mpwatchPlayBeep();
        portCoopWatchClose(pn);
        return;
    }

    if (s_CoopActOn[pn])
    {   /* CANCEL  PAUSE  ABORT */
        if (joyGetButtonsPressedThisFrame(pn, B_BUTTON))
        {
            mpwatchPlayBeep();
            s_CoopActOn[pn] = 0;
        }
        else if (mpwatchIsPlayerPressingRight(pn) && s_CoopAct[pn] < COOP_ACT_ABORT)
        {
            mpwatchPlayBeep();
            s_CoopAct[pn]++;
            if (portModernActSkip(s_CoopAct[pn]))
            {
                s_CoopAct[pn]++;
            }
        }
        else if (mpwatchIsPlayerPressingLeft(pn) && s_CoopAct[pn] > COOP_ACT_CANCEL)
        {
            mpwatchPlayBeep();
            s_CoopAct[pn]--;
            if (portModernActSkip(s_CoopAct[pn]))
            {
                s_CoopAct[pn]--;
            }
        }
        else if (joyGetButtonsPressedThisFrame(pn, A_BUTTON | Z_TRIG))
        {
            mpwatchPlayBeep();
            if (s_CoopAct[pn] == COOP_ACT_ABORT)
            {
                if (!portCoopActive())
                {   /* the Modern Watch in MP: Rare's EXIT, confirmed - the match
                     * ends here (the host's: for everyone, its endscreen) */
                    portCoopWatchClose(pn);
                    portMpStatsAbandoned();   /* played and abandoned, as Rare's quit */
                    mpCalculateAwards(FALSE);
                    return;
                }
                portCoopAbort();
                return;
            }
            if (s_CoopAct[pn] == COOP_ACT_CANCEL)
            {   /* RESUME: closes the watch, and lets go of this player's PAUSE (Murk 2026-12-16; local Co-Op
                 * too, tester the same day) */
                portCoopWatchClose(pn);
                return;
            }
            if (s_CoopAct[pn] == COOP_ACT_PAUSE)
            {
                if (!g_pausedFlag)
                {
                    g_pausedFlag = 1;
                    who_paused = pn;
                    lvlSetControlsLockedFlag(1);
                }
                else if (who_paused == pn)
                {
                    g_pausedFlag = 0;
                    lvlSetControlsLockedFlag(0);
                }
            }
            s_CoopActOn[pn] = 0;
        }
    }
    else if (mpwatchIsPlayerPressingRight(pn) && portCoopPageStep(s_CoopPage[pn], 1) >= 0)
    {
        mpwatchPlayBeep();
        s_CoopPage[pn] = portCoopPageStep(s_CoopPage[pn], 1);
    }
    else if (mpwatchIsPlayerPressingLeft(pn) && portCoopPageStep(s_CoopPage[pn], -1) >= 0)
    {
        mpwatchPlayBeep();
        s_CoopPage[pn] = portCoopPageStep(s_CoopPage[pn], -1);
    }
    else if (s_CoopPage[pn] == COOP_PAGE_PLAYERS)
    {
        const s32 n = s_WatchListN[pn];

        if (ud != 0 && n > 0)
        {   /* the cursor: down from none is the top row, up from none the bottom */
            mpwatchPlayBeep();
            s_WatchListSel[pn] = (s_WatchListSel[pn] < 0) ? ((ud > 0) ? 0 : n - 1) : (s_WatchListSel[pn] + ud + n) % n;
        }
        else if (portCoopActPage() == COOP_PAGE_PLAYERS && joyGetButtonsPressedThisFrame(pn, A_BUTTON | Z_TRIG))
        {   /* MP: RESUME  EXIT under the list */
            mpwatchPlayBeep();
            s_CoopActOn[pn] = 1;
            s_CoopAct[pn] = COOP_ACT_CANCEL;
        }
    }
    else if (s_CoopPage[pn] == COOP_PAGE_OBJECTIVES)
    {
        if (ud < 0 && s_CoopObjTop[pn] > 0)
        {
            mpwatchPlayBeep();
            s_CoopObjTop[pn]--;
        }
        else if (ud > 0 && s_CoopObjMore[pn])
        {
            mpwatchPlayBeep();
            s_CoopObjTop[pn]++;
        }
        else if (joyGetButtonsPressedThisFrame(pn, A_BUTTON | Z_TRIG))
        {
            mpwatchPlayBeep();
            s_CoopActOn[pn] = 1;
            s_CoopAct[pn] = COOP_ACT_PAUSE;
        }
    }
    else
    {
        const s32 n = bondinvCountTotalItemsInInv();

        if (n > 0)
        {
            if (ud != 0)
            {
                s_CoopInvSel[pn] = (s_CoopInvSel[pn] + ud + n) % n;
                mpwatchPlayBeep();
            }
            else if (joyGetButtonsPressedThisFrame(pn, A_BUTTON | Z_TRIG))
            {
                portCoopEquip(s_CoopInvSel[pn]);
                mpwatchPlayBeep();
            }
        }
    }

    g_CurrentPlayer->mpjoywascentre = (x_centered == 0) || (x_centered == -1);
}

#define COOP_GREEN    0x00ff00b0
#define COOP_LIT      0xc0ffc0ff
#define COOP_RED      0xff4040c0
#define COOP_DIM      0x00a000a0
#define COOP_SCALE    0.62f   /* Bank Gothic, smaller: a full view is drawn at 1P resolution */
#define COOP_PITCH    9       /* line pitch at that scale, native units */
#define COOP_HALFW    62      /* the page sits inside the health / armour ring, */
#define COOP_TOP      43      /* like the solo watch's face: a box this wide either */
#define COOP_BOTTOM   43      /* side of the view's centre, this far in from top / bottom */

/* every page string: Bank Gothic at COOP_SCALE; a lit row is a bar and a
 * brighter green - the scale is plain textRender's only */
static Gfx *portCoopText(Gfx *gdl, s32 x, s32 y, const char *text, u32 colour)
{
    portTextScale(COOP_SCALE);
    gdl = textRender(gdl, &x, &y, (char *) text, ptrFontBankGothicChars, ptrFontBankGothic, colour, viGetX(), viGetY(), 0, 0);
    portTextScale(1.0f);
    return gdl;
}

static s32 portCoopTextWidth(const char *text)
{
    s32 w = 0;
    s32 h = 0;

    portTextScale(COOP_SCALE);
    textMeasure(&h, &w, (char *) text, ptrFontBankGothicChars, ptrFontBankGothic, 0);
    portTextScale(1.0f);
    return w;
}

static Gfx *portCoopBar(Gfx *gdl, s32 x0, s32 y, s32 x1)
{
    return microcode_constructor_related_to_menus(gdl, x0 - 2, y - 1, x1 + 2, y + COOP_PITCH - 1, 0x00A03070);   /* RGBA: a green bar */
}

/** Split `text` into lines no wider than `w`: up to `max` lines of `out`;
 * returns the count. */
static s32 portCoopWrapLines(const char *text, s32 w, char out[][96], s32 max)
{
    char word[64];
    s32 n = 0;
    s32 i = 0;

    out[0][0] = '\0';
    for (;;)
    {
        s32 wn = 0;

        while (text[i] == ' ')
        {
            i++;
        }
        while (text[i] != '\0' && text[i] != ' ' && text[i] != '\n' && wn < (s32) sizeof(word) - 2)
        {
            word[wn++] = text[i++];
        }
        word[wn] = '\0';
        if (wn > 0)
        {
            char trial[100];

            snprintf(trial, sizeof(trial), "%s%s%s\n", out[n], out[n][0] ? " " : "", word);
            if (out[n][0] && portCoopTextWidth(trial) > w && n + 1 < max)
            {
                n++;
                snprintf(out[n], 96, "%s", word);
            }
            else
            {
                snprintf(out[n], 96, "%s", trial);
                out[n][strlen(out[n]) - 1] = '\0';   /* the probe's own newline */
            }
        }
        if (text[i] == '\0' || text[i] == '\n')
        {
            break;
        }
    }
    return out[n][0] ? n + 1 : n;
}

/** a seat's kills and deaths as the Modern Watch's player list shows them
 * (and GE_NETBOARDLOG logs them): MP - the kill matrix, as Rare's KILLS /
 * LOSSES pages and the stats tracker count (deaths include suicides); Co-Op -
 * the guards it killed (kill_count, the mission report's) and its deaths (its
 * own column: every Co-Op death lands there, bondview2.c). Online every
 * machine reads the host's (the snapshot game block). */
void portWatchSeatKD(s32 seat, s32 *kills, s32 *deaths)
{
    const s32 n = portSeatTotal();   /* every loaded seat's rows: a departed higher seat's kills too */
    s32 a;

    *kills = 0;
    *deaths = 0;
    if (seat < 0 || seat >= MAX_PLAYER_COUNT)
    {
        return;
    }
    for (a = 0; a < n && a < MAX_PLAYER_COUNT; a++)
    {
        *deaths += g_playerPlayerData[a].kill_counts[seat];
        if (a != seat)
        {
            *kills += g_playerPlayerData[seat].kill_counts[a];
        }
    }
    if (portCoopActive())
    {
        *kills = g_playerPlayerData[seat].kill_count;
    }
}

/** the action row: RESUME  PAUSE  ABORT - A brings it up, left / right, A
 * again. The Modern Watch in MP: RESUME  EXIT (Rare's EXIT; online nothing
 * pauses, portModernActSkip) */
static Gfx *portCoopActRowDraw(Gfx *gdl, s32 pn, s32 x0, s32 x1, s32 rows_y)
{
    const char *texts[3];
    s32 widths[3];
    s32 total = 0;
    s32 gaps = 0;
    s32 ax;
    s32 k;

    texts[COOP_ACT_CANCEL] = "RESUME\n";   /* (was the cart's CANCEL) */
    texts[COOP_ACT_PAUSE] = (const char *) langGet(g_pausedFlag ? getStringID(LMPMENU, MPMENU_STR_18_PAUSED)
                                                                : getStringID(LMPMENU, MPMENU_STR_19_PAUSE));
    {   /* the solo watch's "abort:", without its colon - here it is a choice
         * (MP: Rare's "EXIT", given its newline) */
        static char abortword[32];
        const char *src = (const char *) langGet(portCoopActive() ? getStringID(LOPTIONS, OPTION_STR_24_ABORT_LF)
                                                                  : getStringID(LMPMENU, MPMENU_STR_1A_EXIT));
        s32 n = 0;

        while (src[n] != '\0' && src[n] != ':' && src[n] != '\n' && n < (s32) sizeof(abortword) - 2)
        {
            abortword[n] = src[n];
            n++;
        }
        abortword[n] = '\n';
        abortword[n + 1] = '\0';
        texts[COOP_ACT_ABORT] = abortword;
    }
    for (k = 0; k < 3; k++)
    {
        widths[k] = portModernActSkip(k) ? 0 : portCoopTextWidth(texts[k]);
        total += widths[k];
        gaps += (k > 0 && !portModernActSkip(k)) ? 1 : 0;
    }
    ax = x0;
    for (k = 0; k < 3; k++)
    {
        const s32 lit = s_CoopActOn[pn] && s_CoopAct[pn] == k;

        if (portModernActSkip(k))
        {
            continue;
        }
        if (lit)
        {
            gdl = portCoopBar(gdl, ax, rows_y, ax + widths[k]);
        }
        gdl = portCoopText(gdl, ax, rows_y, texts[k],
                           lit ? COOP_LIT : (s_CoopActOn[pn] ? COOP_GREEN : COOP_DIM));
        ax += widths[k] + ((x1 - x0) - total) / gaps;   /* spread across the page */
    }
    return gdl;
}

/* MODERN WATCH, the PLAYERS page (Murk 2026-11-06: "the first screen show
 * each player name and their kills, deaths, and ping" + "show each player's
 * CHARACTER too ... shorten it to a few characters depending on how much room
 * we have. So Siberian Special Forces may need to be SSF"): every seat, most
 * kills first (then fewest deaths, then seat), this view's own row lit. Wider
 * than the other pages - the watch's dark bezel is behind it. */
#define WATCH_LIST_HALFW 90   /* the face at its widest (the list sits on its middle) */

/* a character's label when its whole name does not fit (Murk tweaks these);
 * NULL = its initials. Indices are mp_chr_setup's (front.c) on the STOCK
 * table: a row a cart changed gets its initials (portMpCharIsStock). */
static const char *const s_WatchCharShort[PORT_MP_CHAR_COUNT] = {
    [2]  = "Trevelyan",            /* Trevelyan (Janus) */
    [11] = "Samedi",               /* Baron Samedi */
    [12] = "RS",  [13] = "RI",     /* Russian Soldier / Infantry */
    [14] = "Sci M", [15] = "Sci F",
    [16] = "RC",                   /* Russian Commandant */
    [17] = "JM",                   /* Janus Marine */
    [18] = "NO",                   /* Naval Officer */
    [19] = "HP",                   /* Helicopter Pilot */
    [20] = "SPG",                  /* St. Petersburg Guard */
    [21] = "Civ F", [22] = "Civ 1", [23] = "Civ 2", [24] = "Civ 3",
    [25] = "SG 1", [27] = "SG 2",  /* Siberian Guard */
    [26] = "AC",                   /* Arctic Commando */
    [28] = "SSF",                  /* Siberian Special Forces */
    [29] = "JC",                   /* Jungle Commando */
    [30] = "JSF",                  /* Janus Special Forces */
    [31] = "ME M", [32] = "ME F",  /* Moonraker Elite */
    [64] = "Bond B", [65] = "Bond F", [66] = "Bond J", [67] = "Bond P",   /* Boiler Suit / Formal / Jungle / Parka */
    [68] = "006",                  /* Trevelyan (006) */
    [69] = "Nat J",                /* Natalya (Jungle) */
};

/* GE_WATCHFAKE=n rows (screenshots): name, character, kills, deaths, ping */
static const struct { const char *name; s32 chr; s32 kills; s32 deaths; s32 ping; } s_WatchFakeRows[8] = {   /* 8 initialisers whatever MAX_PLAYER_COUNT is (GE_NETPLAY=OFF: 4); loops clamp */
    { "Murk", 0, 12, 4, 0 },        { "Kai", 28, 15, 6, 48 },
    { "Natalie", 1, 9, 9, 112 },    { "Brandon", 11, 7, 11, 63 },
    { "Goldfinger64", 30, 7, 8, 231 }, { "Steve", 10, 4, 12, 87 },
    { "Boris", 32, 3, 10, 301 },    { "Rocket", 67, 1, 13, -1 },
};

/** `text` (with its newline) cut until it is no wider than `w` */
static const char *portWatchFit(const char *text, s32 w)
{
    static char out[2][48];
    static s32 which;
    char *o = out[which ^= 1];
    s32 n = 0;

    while (text[n] != '\0' && text[n] != '\n' && n < (s32) sizeof(out[0]) - 2)
    {
        o[n] = text[n];
        n++;
    }
    o[n] = '\n';
    o[n + 1] = '\0';
    while (n > 1 && portCoopTextWidth(o) > w)
    {
        n--;
        o[n] = '\n';
        o[n + 1] = '\0';
    }
    return o;
}

/** a character's name if it fits `w`, else its short label, else its initials */
static const char *portWatchCharLabel(s32 c, s32 w)
{
    static char initials[12];
    const char *full;
    s32 i;
    s32 n = 0;

    if (c < 0 || c >= portMpCharCount())
    {
        c = 0;   /* Co-Op's -1: the mission's own Bond */
    }
    full = portMpCharName(c);
    if (portCoopTextWidth(full) <= w)
    {
        return full;
    }
    if (portMpCharIsStock(c) && s_WatchCharShort[c] != NULL)
    {
        return portWatchFit(s_WatchCharShort[c], w);
    }
    for (i = 0; full[i] != '\0' && full[i] != '\n' && n < (s32) sizeof(initials) - 2; i++)
    {
        if (full[i] >= 'A' && full[i] <= 'Z' && (i == 0 || full[i - 1] == ' '))
        {
            initials[n++] = full[i];
        }
    }
    initials[n] = '\0';
    return portWatchFit(initials, w);
}

static Gfx *portWatchNumber(Gfx *gdl, s32 right, s32 y, s32 v, u32 colour)
{
    char num[16];

    if (v < 0)
    {
        snprintf(num, sizeof(num), "-\n");
    }
    else
    {
        snprintf(num, sizeof(num), "%d\n", (int) v);
    }
    return portCoopText(gdl, right - portCoopTextWidth(num), y, num, colour);
}

static Gfx *portWatchPlayersDraw(Gfx *gdl, s32 pn, s32 cx, s32 cy, s32 y, s32 ybot)
{
    const s32 fake = portWatchFake();
    const s32 n = fake ? fake : getPlayerCount();
    /* a quarter view (Split with 3-4 seats) is narrower than the list */
    const s32 halfw = (viGetViewWidth() / 2 - 6 < WATCH_LIST_HALFW) ? viGetViewWidth() / 2 - 6 : WATCH_LIST_HALFW;
    const s32 x0 = cx - halfw;
    const s32 x1 = cx + halfw;
    const s32 rows_y = portCoopActive() ? ybot : ybot - COOP_PITCH;   /* MP: the action row under it */
    s32 showping = fake > 0;
    s32 order[MAX_PLAYER_COUNT];
    s32 kills[MAX_PLAYER_COUNT];
    s32 deaths[MAX_PLAYER_COUNT];
    s32 pingR, dR, kR, charL, charW;
    s32 i, j;
    const s32 flagtag = !fake && !portCoopActive() && get_scenario() == SCENARIO_TLD;   /* Flag Tag: the time the token was held, not the kills */
    const char *const khead = portCoopActive() ? "K\n" : flagtag ? "TIME\n" : "PTS\n";
    const char *const dhead = portCoopActive() ? "D\n" : "LOSS\n";

    pingR = x1;
    dR = showping ? x1 - portCoopTextWidth("PING\n") - 6 : x1;
    /* MP: POINTS / LOSSES, the cart's words (LmpmenuE "LOSSES"; Murk
     * 2026-11-07), short; Co-Op: guards killed / deaths (K / D) */
    {
        const s32 kw = portCoopTextWidth(khead);
        const s32 dw = portCoopTextWidth(dhead);
        const s32 nw = portCoopTextWidth("00\n");

        kR = dR - ((dw > nw) ? dw : nw) - 4;
        charW = (halfw >= WATCH_LIST_HALFW) ? 52 : 26;   /* narrow: the short labels */
        charL = kR - ((kw > nw) ? kw : nw) - 6 - charW;
    }

    for (i = 0; i < n && i < MAX_PLAYER_COUNT; i++)
    {
        if (fake)
        {
            kills[i] = s_WatchFakeRows[i].kills;
            deaths[i] = s_WatchFakeRows[i].deaths;
        }
        else
        {
            portWatchSeatKD(i, &kills[i], &deaths[i]);
            if (flagtag)
            {
                kills[i] = g_playerPlayerData[i].flag_counter;
            }
        }
        /* most kills first, then fewest deaths, then the seat */
        for (j = i; j > 0 && (kills[order[j - 1]] < kills[i]
                              || (kills[order[j - 1]] == kills[i] && deaths[order[j - 1]] > deaths[i])); j--)
        {
            order[j] = order[j - 1];
        }
        order[j] = i;
    }

    {   /* the block on the middle of the face, where it is widest (the
         * arcs crowd its top corners) */
        const s32 rows = (n < MAX_PLAYER_COUNT) ? n : MAX_PLAYER_COUNT;
        const s32 mid = cy - (COOP_PITCH + 2 + rows * COOP_PITCH) / 2;

        if (mid > y)
        {
            y = mid;
        }
    }
    s_WatchListN[pn] = (n < MAX_PLAYER_COUNT) ? n : MAX_PLAYER_COUNT;
    for (i = 0; i < s_WatchListN[pn]; i++)
    {
        s_WatchListSeat[pn][i] = order[i];
    }
    if (s_WatchListSel[pn] >= s_WatchListN[pn])
    {
        s_WatchListSel[pn] = s_WatchListN[pn] - 1;   /* someone left */
    }
    gdl = portCoopText(gdl, x0, y, "NAME\n", COOP_DIM);
    gdl = portCoopText(gdl, charL, y, (charW >= 52) ? "CHARACTER\n" : "CHAR\n", COOP_DIM);
    gdl = portCoopText(gdl, kR - portCoopTextWidth(khead), y, khead, COOP_DIM);
    gdl = portCoopText(gdl, dR - portCoopTextWidth(dhead), y, dhead, COOP_DIM);
    if (showping)
    {
        gdl = portCoopText(gdl, pingR - portCoopTextWidth("PING\n"), y, "PING\n", COOP_DIM);
    }
    y += COOP_PITCH + 2;

    for (i = 0; i < n && i < MAX_PLAYER_COUNT && y + COOP_PITCH <= rows_y; i++)
    {
        const s32 s = order[i];
        const s32 own = (s == pn);
        const u32 col = own ? COOP_LIT : COOP_GREEN;
        const char *name;
        char pbuf[8];
        s32 chr;
        s32 ping;

        if (fake)
        {
            name = s_WatchFakeRows[s].name;
            chr = s_WatchFakeRows[s].chr;
            ping = s_WatchFakeRows[s].ping;
        }
        else
        {
            name = portProfilePlayerLabel(s);
            if (name == NULL)
            {
                snprintf(pbuf, sizeof(pbuf), "P%d", (int) s + 1);
                name = pbuf;
            }
            chr = portCoopActive() ? portCoopPlayerChar(s) : player_char[s];
            ping = -1;
        }
        if ((s_WatchListSel[pn] < 0) ? own : (i == s_WatchListSel[pn]))
        {   /* the cursor's row (none: the own row, as before) */
            gdl = portCoopBar(gdl, x0, y, x1);
        }
        {   /* what the player plays on, before the name (port_textures.c) */
            const s32 kind = portSeatDeviceKind(s);
            const s32 iw = (s32) (6.0f + 2.5f);   /* a column of its own: every name starts at the same x */

            if (kind != 0)
            {
                gdl = portDeviceIconDraw(gdl, kind, (f32) x0 + (6.0f - portDeviceIconWidth(kind, 6.0f)) * 0.5f, (f32) y, 6.0f, col);
            }
            gdl = portCoopText(gdl, x0 + iw, y, portWatchFit(name, charL - x0 - 4 - iw), col);
        }
        gdl = portCoopText(gdl, charL, y, portWatchCharLabel(chr, kR - portCoopTextWidth(flagtag ? "00:00\n" : "00\n") - 6 - charL), col);
        if (flagtag)
        {
            char held[16];

            portFlagTimeText(held, sizeof(held) - 1, kills[s]);
            strcat(held, "\n");
            gdl = portCoopText(gdl, kR - portCoopTextWidth(held), y, held, col);
        }
        else
        gdl = portWatchNumber(gdl, kR, y, kills[s], col);
        gdl = portWatchNumber(gdl, dR, y, deaths[s], col);
        if (showping)
        {
            gdl = portWatchNumber(gdl, pingR, y, ping, (ping >= 200) ? COOP_RED : col);
        }
        y += COOP_PITCH;
    }
    if (!portCoopActive())
    {
        gdl = portCoopActRowDraw(gdl, pn, cx - COOP_HALFW, cx + COOP_HALFW, ybot - COOP_PITCH);
    }
    return gdl;
}

Gfx *portCoopWatchDraw(Gfx *gdl)
{
    const s32 pn = get_cur_playernum();
    const s32 L = viGetViewLeft();
    const s32 T = viGetViewTop();
    const s32 W = viGetViewWidth();
    const s32 H = viGetViewHeight();
    const s32 cx = L + (W >> 1);
    const s32 x0 = cx - COOP_HALFW;
    const s32 x1 = cx + COOP_HALFW;
    /* a split view (online MP's Screen = Split: half height) keeps the
     * margins' share of the view - Co-Op's views are always whole 1P frames */
    const s32 ytop = T + ((H < 160) ? (COOP_TOP * H) / 220 : COOP_TOP);
    const s32 ybot = T + H - ((H < 160) ? (COOP_BOTTOM * H) / 220 : COOP_BOTTOM);
    const char *title = (s_CoopPage[pn] == COOP_PAGE_OBJECTIVES) ? "OBJECTIVES\n"
                      : (s_CoopPage[pn] == COOP_PAGE_PLAYERS)    ? "PLAYERS\n" : "INVENTORY\n";
    s32 y = ytop;
    s32 i;

    if (g_portCoopWatchArm[pn] < COOP_ARM_TOP)
    {
        return gdl;   /* the page shows once the watch is up */
    }

    /* no box: the page sits on the watch face (bondview2.c portCoopWatchDisc) */
    {   /* the page name, with MP's chevron toward the other page */
        const s32 tw = portCoopTextWidth(title);

        gdl = portCoopText(gdl, cx - (tw >> 1), y, title, COOP_LIT);
        if (portCoopPageStep(s_CoopPage[pn], -1) >= 0)
        {
            gdl = portCoopText(gdl, x0, y, "<\n", COOP_GREEN);
        }
        if (portCoopPageStep(s_CoopPage[pn], 1) >= 0)
        {
            gdl = portCoopText(gdl, x1 - portCoopTextWidth(">\n"), y, ">\n", COOP_GREEN);
        }
    }
    y += COOP_PITCH + 4;

    if (s_CoopPage[pn] == COOP_PAGE_PLAYERS)
    {
        gdl = portWatchPlayersDraw(gdl, pn, cx, T + (H >> 1), y, ybot);
    }
    else if (s_CoopPage[pn] == COOP_PAGE_OBJECTIVES)
    {
        const char *st = (const char *) langGet(getStringID(LOPTIONS, OPTION_STR_27_MISSIONSTATUS_LF));
        const s32 done = objectiveIsAllComplete();
        const char *dt = (const char *) langGet(done ? getStringID(LOPTIONS, OPTION_STR_28_COMPLETE_LF)
                                                     : getStringID(LOPTIONS, OPTION_STR_29_INCOMPLETE_LF));
        const s32 rows_y = ybot - COOP_PITCH;   /* the action row */
        s32 letter = 0;
        s32 shown = 0;

        gdl = portCoopText(gdl, x0, y, st, COOP_GREEN);
        gdl = portCoopText(gdl, x0 + portCoopTextWidth(st) + 3, y, dt, done ? COOP_GREEN : COOP_RED);
        y += COOP_PITCH + 3;

        if (s_CoopObjTop[pn] > 0)
        {
            gdl = portCoopText(gdl, x1 - 6, y - COOP_PITCH - 3, "^\n", COOP_DIM);
        }
        s_CoopObjMore[pn] = 0;
        for (i = 0; i < objectiveGetCount(); i++)
        {
            if (get_difficulty_for_objective(i) <= lvlGetSelectedDifficulty())
            {
                if (letter >= s_CoopObjTop[pn])
                {
                    const s32 status = get_status_of_objective(i);
                    const u8 *otext = get_text_for_objective(i);
                    const char *vtext = (const char *) langGet((status == OBJECTIVESTATUS_COMPLETE) ? getStringID(LMISC, MISC_STR_2D_COMPLETED_LF)
                                                             : (status == OBJECTIVESTATUS_FAILED)   ? getStringID(LMISC, MISC_STR_2F_FAILED_LF)
                                                                                                    : getStringID(LMISC, MISC_STR_2E_INCOMPLETE_LF));
                    const u32 vcol = (status == OBJECTIVESTATUS_COMPLETE) ? COOP_GREEN
                                   : (status == OBJECTIVESTATUS_FAILED)   ? COOP_RED : COOP_DIM;
                    char lines[4][96];
                    char tag[8];
                    s32 tw;
                    s32 nl;
                    s32 k;

                    snprintf(tag, sizeof(tag), "%c.\n", 'a' + letter);
                    tw = portCoopTextWidth(tag) + 3;
                    nl = portCoopWrapLines((otext != NULL) ? (const char *) otext : "", (x1 - x0) - tw, lines, 4);
                    /* the whole objective (its lines and its verdict below) or none of it */
                    if (shown > 0 && y + (nl + 1) * COOP_PITCH > rows_y - 2)
                    {
                        s_CoopObjMore[pn] = 1;
                        break;
                    }
                    gdl = portCoopText(gdl, x0, y, tag, COOP_GREEN);
                    for (k = 0; k < nl; k++)
                    {
                        char out[100];

                        snprintf(out, sizeof(out), "%s\n", lines[k]);
                        gdl = portCoopText(gdl, x0 + tw, y, out, COOP_GREEN);
                        y += COOP_PITCH;
                    }
                    gdl = portCoopText(gdl, x0 + tw, y, vtext, vcol);   /* one line below the objective */
                    y += COOP_PITCH + 3;
                    shown++;
                }
                letter++;
            }
        }
        if (s_CoopObjMore[pn])
        {
            gdl = portCoopText(gdl, x1 - 6, rows_y - COOP_PITCH, "v\n", COOP_DIM);
        }

        gdl = portCoopActRowDraw(gdl, pn, x0, x1, rows_y);
    }
    else
    {
        const s32 n = bondinvCountTotalItemsInInv();
        const s32 rows = (ybot - y) / COOP_PITCH;
        s32 inhand;

        bondinvDetermineEquippedItem();
        inhand = bondinvGetCurEquippedItem();
        if (s_CoopInvSel[pn] >= n)
        {
            s_CoopInvSel[pn] = (n > 0) ? n - 1 : 0;
        }
        if (s_CoopInvSel[pn] < s_CoopInvTop[pn])
        {
            s_CoopInvTop[pn] = s_CoopInvSel[pn];
        }
        if (rows > 0 && s_CoopInvSel[pn] >= s_CoopInvTop[pn] + rows)
        {
            s_CoopInvTop[pn] = s_CoopInvSel[pn] - rows + 1;
        }
        for (i = s_CoopInvTop[pn]; i < n && i < s_CoopInvTop[pn] + rows; i++)
        {
            const char *name = (const char *) bondinvGetNameByIndex(i);

            if (name == NULL)
            {
                continue;
            }
            if (i == s_CoopInvSel[pn])
            {
                gdl = portCoopBar(gdl, x0, y, x1);
            }
            gdl = portCoopText(gdl, x0 + 6, y, name, (i == s_CoopInvSel[pn] || i == inhand) ? COOP_LIT : COOP_GREEN);
            if (i == inhand)
            {
                gdl = portCoopText(gdl, x0, y, "*\n", COOP_LIT);   /* in hand */
            }
            y += COOP_PITCH;
        }
        if (s_CoopInvTop[pn] > 0)
        {
            gdl = portCoopText(gdl, x1 - 6, ytop + COOP_PITCH + 4, "^\n", COOP_DIM);
        }
        if (s_CoopInvTop[pn] + rows < n)
        {
            gdl = portCoopText(gdl, x1 - 6, ybot - COOP_PITCH, "v\n", COOP_DIM);
        }
    }

    return gdl;
}

/** every view without the menu up, while the game is held */
Gfx *portCoopPausedBanner(Gfx *gdl)
{
    const char *text = (const char *) langGet(getStringID(LMPMENU, MPMENU_STR_18_PAUSED));
    const s32 tw = portCoopTextWidth(text);

    gdl = microcode_constructor(gdl);
    gdl = portCoopText(gdl, viGetViewLeft() + (viGetViewWidth() >> 1) - (tw >> 1),
                       viGetViewTop() + (viGetViewHeight() >> 1) - 4, text, COOP_LIT);
    gdl = combiner_bayer_lod_perspective(gdl);
    return gdl;
}
