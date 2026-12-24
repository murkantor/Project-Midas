/* Where each player's view sits in the window: the netplay solo view, split
 * screen cells and their animation, Co-Op full views.
 * Moved out of src/game/player.c. */

#include <ultra64.h>
#include <memp.h>
#include <fr.h>
#include <random.h>
#include "player.h"
#include "unk_092E50.h"
#include "bondview.h"
#include "lv.h"
/* PORT: these declare functions this file called undeclared (implicit int on 64-bit) */
#include "boss.h"
#include "gun.h"
#include "propobj.h"
#include "port_game.h"
#include "game_internal.h"


/** getPlayerCount(), or under team Split the current pass's team's cell count
 * (the depth clear's and z address's count: offline exactly as before) */
s32 portViewSlotCount(void)
{
    return getPlayerCount();
}

/** The current pass's place in the split layout: its player number, or under
 * team Split (net.c netTeamSplitCell) its rank in its own team's cells. The
 * layout code (viewport corners, dividers, the depth clear) asks this where
 * it asked get_cur_playernum() for a cell */
s32 portViewSlot(void)
{
    return get_cur_playernum();
}

/* CO-OP CUTSCENES (docs/port/coop.md; Murk: "make the end cutscene and intro
 * cutscenes full screen and play. The intro we swirl into Player 1's
 * viewport"). While one runs (bondview2.c portCoopCutsceneActive) only its
 * owner is ticked and drawn, full screen: the layout code - viewport size and
 * place, the split dividers, the per-player tick and render loops - asks this
 * instead of getPlayerCount(), which stays the truth for the game. */
s32 portViewPlayerCount(void)
{
    {   /* GE_ORTHO map captures (harness_ortho.c): one full-screen view; the
         * MP harness launches 2 players at least, and a split drew the map
         * twice, half height each */
        extern s32 portOrthoActive(void);

        if (portOrthoActive())
        {
            return 1;
        }
    }

    return (portCoopCutsceneActive() || portCoopFullViews()) ? 1 : getPlayerCount();
}

/** How many player passes a frame ticks and draws: the owner alone in a
 * Co-Op exit cinematic, else everyone (boss.c, lv.c). The mission intro is
 * every player's (bondview2.c portCoopOwnerCutscene). */
s32 portPassPlayerCount(void)
{
    return portCoopOwnerCutscene() ? 1 : getPlayerCount();
}

/* CO-OP FULL VIEWS (Murk: "each player gets a full vertical res as if they
 * were single player ... in 3p and 4p each player has the same res as a 1p
 * window so text boxes don't get clamped off"). In Co-Op every player's pass
 * is laid out as ONE full screen - portViewPlayerCount() is 1 for the
 * viewport, dividers and HUD - and lv.c's G_SUBSCREEN_EXT marker has the
 * renderer draw that whole frame into the player's part of the window (2P
 * halves letterboxed, 3P/4P quadrants). The game still knows how many play. */
s32 portCoopFullViews(void)
{
    {   /* GE_WATCHFAKE=n:full (screenshots only, mpmenu.c): an offline MP
         * match draws whole 1P frames, as an online seat's solo screen */
        static s32 fakefull = -1;

        if (fakefull < 0)
        {
            const char *e = getenv("GE_WATCHFAKE");

            fakefull = (e != NULL && e[0] != '\0' && e[1] == ':') ? 1 : 0;
        }
        if (fakefull && getPlayerCount() >= 2 && bossGetStageNum() != LEVELID_TITLE)
        {
            return 1;
        }
    }
    return portCoopActive() && getPlayerCount() >= 2 && bossGetStageNum() != LEVELID_TITLE;
}

/* SPLIT LAYOUT (Murk: "In all MP split screen can we have it so player 1
 * takes up the top two slots and players 2 and 3 get the bottom two slots.
 * This is a gameplay option. In Coop, when a player is out and no lives let's
 * make it so their screen gets absorbed by the other players"). One rule for
 * both kinds of split: the players on screen, in player order, on a 2x2 grid -
 *   1  the whole screen          2  the top half, the bottom half
 *   3  Rare's quadrants (the fourth blank), or with [display] mp_3p_wide_top
 *      the first across the top and the other two side by side below -
 *      always so when one of four has gone out (no black quadrant)
 *   4  the quadrants
 * Multiplayer has everyone on screen (only 3P changes, by the option; its
 * viewports follow this in bondview2.c and fr.c). In Co-Op a player out of
 * lives who has finished dying leaves the screen and the rest take it over -
 * lv.c hands the renderer each pass's cell (G_SUBSCREEN_EXT). */

/** Co-Op: player i has no lives left and has finished dying (lv.c CO-OP LIVES). */
s32 portCoopPlayerOut(s32 i)
{
    struct player *p = g_playerPointers[i];
    s32 deaths = 0;
    s32 j;

    if (!portCoopActive() || portMpLives() <= 0 || p == NULL || !p->bonddead)
    {
        return FALSE;
    }
    for (j = 0; j < portSeatTotal(); j++)   /* every seat's kills on it, a departed higher seat's too */
    {
        deaths += g_playerPlayerData[j].kill_counts[i];
    }
    return deaths >= portMpLives() && p->redbloodfinished && p->deathanimfinished && p->colourfadetimemax60 < 0.0f;
}


/** Player `player`'s cell on the 2x2 grid: its corner (x, y: 0 or 1, from the
 * top left) and size (w, h: 1 or 2). FALSE = not on screen (Co-Op, out). */
s32 portSplitCell(s32 player, s32 *x, s32 *y, s32 *w, s32 *h)
{
    s32 n = 0;
    s32 rank = -1;
    s32 i;

    for (i = 0; i < getPlayerCount(); i++)
    {
        if (!portCoopPlayerOut(i))
        {
            if (i == player)
            {
                rank = n;
            }
            n++;
        }
    }
    if (n == 0)
    {   /* everyone out: the mission is ending - leave Rare's layout */
        n = getPlayerCount();
        rank = player;
    }
    if (rank < 0)
    {
        return FALSE;
    }
    *x = 0;
    *y = 0;
    *w = 1;
    *h = 1;
    if (n == 1)
    {
        *w = 2;
        *h = 2;
    }
    else if (n == 2)
    {
        *w = 2;
        *y = rank;
    }
    else if (n == 3 && (portMp3pWideTop() || n < getPlayerCount()))
    {   /* three left of four (Co-Op, one out): wide top whatever the option -
         * Rare's quadrants would leave the out player's quadrant black (Murk:
         * "We should have doubled player 1 / 2 to take over both top quadrants") */
        if (rank == 0)
        {
            *w = 2;
        }
        else
        {
            *x = rank - 1;
            *y = 1;
        }
    }
    else
    {
        *x = rank & 1;
        *y = rank >> 1;
    }
    return TRUE;
}

/* SPLIT SLIDE (Murk: "animate the transitions the exact same way we do the
 * pause pillars? So it doesn't snap but slides in"). In Co-Op every player's
 * part is a rectangle on the grid (x, y, w, h; 0..2) that eases from where it
 * was to its cell over half a second on the pillars' curve (bondview2.c
 * portPillarEase, portTickDelta / 30); a player who goes out shrinks to
 * nothing about their part's centre while the rest grow over it. A new target
 * mid-slide starts from wherever the parts are. A new mission or a different
 * player count snaps. lv.c ticks it once a frame, before the passes. */
static f32 s_SplitFrom[4][4];
static f32 s_SplitTo[4][4];
static f32 s_SplitNow[4][4];
static f32 s_SplitP = 1.0f;
static s32 s_SplitStage = -1;
static s32 s_SplitCount = -1;

void portSplitAnimTick(void)
{
    f32 to[4][4];
    s32 moved = FALSE;
    s32 i;
    s32 k;

    for (i = 0; i < getPlayerCount() && i < 4; i++)
    {
        s32 x, y, w, h;

        if (portSplitCell(i, &x, &y, &w, &h))
        {
            to[i][0] = (f32) x;
            to[i][1] = (f32) y;
            to[i][2] = (f32) w;
            to[i][3] = (f32) h;
        }
        else
        {   /* out: to nothing about the part's centre */
            to[i][0] = s_SplitTo[i][0] + s_SplitTo[i][2] * 0.5f;
            to[i][1] = s_SplitTo[i][1] + s_SplitTo[i][3] * 0.5f;
            to[i][2] = 0.0f;
            to[i][3] = 0.0f;
        }
        for (k = 0; k < 4; k++)
        {
            moved |= (to[i][k] != s_SplitTo[i][k]);
        }
    }
    if (s_SplitStage != bossGetStageNum() || s_SplitCount != getPlayerCount())
    {   /* a new mission: in place at once */
        s_SplitStage = bossGetStageNum();
        s_SplitCount = getPlayerCount();
        bcopy(to, s_SplitTo, sizeof(to));
        bcopy(to, s_SplitNow, sizeof(to));
        s_SplitP = 1.0f;
        return;
    }
    if (moved)
    {
        bcopy(s_SplitNow, s_SplitFrom, sizeof(s_SplitNow));
        bcopy(to, s_SplitTo, sizeof(to));
        s_SplitP = 0.0f;
    }
    if (s_SplitP < 1.0f)
    {
        f32 e;

        s_SplitP += portTickDelta / 30.0f;   /* half a second, as the pillars */
        if (s_SplitP > 1.0f)
        {
            s_SplitP = 1.0f;
        }
        e = portPillarEase(s_SplitP);
        for (i = 0; i < getPlayerCount() && i < 4; i++)
        {
            for (k = 0; k < 4; k++)
            {
                s_SplitNow[i][k] = s_SplitFrom[i][k] + (s_SplitTo[i][k] - s_SplitFrom[i][k]) * e;
            }
        }
    }
}

/** Player `player`'s part right now (x, y, w, h on the 2x2 grid, sliding);
 * FALSE when it has shrunk to nothing. */
s32 portSplitRect(s32 player, f32 r[4])
{
    if (player < 0 || player >= 4)
    {
        return FALSE;
    }
    r[0] = s_SplitNow[player][0];
    r[1] = s_SplitNow[player][1];
    r[2] = s_SplitNow[player][2];
    r[3] = s_SplitNow[player][3];
    return r[2] > 0.01f && r[3] > 0.01f;
}

/** Co-Op, this pass: the player's part as a share of the window's shape - its
 * width over its height (2 = a full-width half, 1 = a quadrant or the whole
 * window, in between while it slides); video.c portWideFactor widens the 3D
 * by it. */
f32 portCoopPartShape(void)
{
    f32 r[4];

    if (!portCoopFullViews() || portCoopOwnerCutscene() || !portSplitRect(get_cur_playernum(), r))
    {
        return 1.0f;
    }
    return r[2] / r[3];
}

/** Co-Op outside a cutscene: this player's frame is a full-width half of the
 * window (2P, or player 1 across the top of a 3P wide-top split), so its 3D
 * is twice as wide as the window's and its HUD is drawn larger. */
s32 portCoopWidePart(void)
{
    return portCoopPartShape() > 1.5f;
}

/** Co-Op 2P outside a cutscene: the HUD's corner elements are drawn larger
 * (options.h PORT_HUD_SCALE; the top text boxes and the pause menu are not). */
s32 portCoopHudScaleOn(void)
{
    return portCoopWidePart();   /* a full-width half (2P, or the top of a wide-top 3P) */
}

/** The x a scaled corner element grows from. A 2P view is the window's full
 * width at half its height, so its 4:3 band is half as wide as solo's; scaling
 * by 2 about the band's centre puts every element where solo has it across the
 * window (Murk: "make the hud resemble the SP hud placement ... horizontally").
 * Under HUD Centering Wide the element is pinned to the view's edge, as solo
 * pins it to the window's, so it grows from that edge instead. */
s32 portCoopHudPivotX(s32 right)
{

    if (hudLayoutWide())
    {
        return right ? (viGetViewLeft() + viGetViewWidth()) : viGetViewLeft();
    }
    return viGetViewLeft() + (viGetViewWidth() / 2);
}

/** boss.c, after the per-frame shuffle: the cutscene's owner goes first, so
 * the one pass that runs is the world's tick (get_player_position_in_shuffled 0). */
void portCoopCutsceneOwnerFirst(void)
{
    s32 i;

    if (!portCoopOwnerCutscene())
    {
        return;
    }
    for (i = 0; i < MAX_PLAYER_COUNT; i++)
    {
        if (array_PLAYER_IDs[i] == g_PortCoopCutOwner)
        {
            array_PLAYER_IDs[i] = array_PLAYER_IDs[0];
            array_PLAYER_IDs[0] = g_PortCoopCutOwner;
            return;
        }
    }
}
