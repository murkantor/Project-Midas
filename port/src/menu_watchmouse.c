/* The mouse on the watch: hover, click, wheel and drag over Rare's pages and
 * the port's. Moved out of src/game/options.c. */

#include <ultra64.h>
#include "port_util.h" /* portEnv*: cached environment switches */
#include "cartconst.h" /* WATCHCOL: this cart's watch text colours (cartconst.c) */
#include <bondconstants.h>
#include <boss.h>
#include <fr.h>
#include <joy.h> /* Must be included: joyGetStickX/Y return s8, and without the
                  * prototype the PC ABI zero-extends the char, which reversed
                  * every negative stick direction in the watch menu. */
#include <music.h>
#include <os_extension.h>
#include <snd.h>
#include <random.h>
#include "options.h"
#include "watchlayout.h" /* row and column positions the watch pages and their mouse layer share */
#include "bondview.h"
#include "dyn.h"
#include "file.h"
#include "front.h"
#include "language.h"
#include "player.h"
#include "textrelated.h"
#include "glass.h"
#include "frametiming.h"
#include "assets/obseg/text/LoptionE.h"
#include "port_game.h"
#include "port_watchpages.h" /* the port watch pages */
#include "bondinv.h"
#include "debugmenu_handler.h"
#include "lv.h"
#include "mp_music.h"
#include "objective_status.h"
#include <string.h>
#ifdef GE_VIDEO
#include <stdio.h>
#endif
#ifdef GE_VIDEO
#include "image_bank.h"
#endif
#ifdef GE_VIDEO
#include "othermodemicrocode.h"
#endif
#ifdef GE_VIDEO
#include "bondwalk2.h"
#endif
#include <stdio.h>   /* the GE_WATCHNAVDBG line; GE_VIDEO builds already have it */
#include "watch_internal.h"

#ifdef GE_VIDEO
#include <stdio.h>
#include "image_bank.h"
#include "othermodemicrocode.h"
#include "bondwalk2.h"
/*
 * WATCH MENU MOUSE: full mouse control of the pause watch.
 *
 * The crosshair follows the mouse in native 320x240 band space, the same
 * mapping as the frontend cursor. Page tabs and the Music/FX bars are 3D
 * watch-face quads, so bondview2.c portWatchProjectFace projects their model
 * rects through the frame's hand matrix and perspective, and the hit boxes
 * track every zoom level. Text rows are hit-tested in 2D at their authored y.
 *
 * Clicks come from the raw left button (video.c). The same click also arrives
 * as the bound Z, so anything the mouse layer consumes sets sPortWatchAteClick
 * and draw_watch_current_page skips its Z|A toggle once. GE_WATCHMOUSEDBG=1
 * overlays the computed hit boxes.
 */
extern s32 portMouseWatchPos(f32 *nx, f32 *ny, s32 *moved);
extern s32 portMouseClickHeld(void);
extern s32 portMouseWheelSteps(void);
extern void portWatchProjectFace(f32 mx, f32 mz, f32 *nx, f32 *ny);
extern void portMouseMenuPark(f32 gx, f32 gy, f32 cx, f32 cy, f32 left, f32 top, f32 width, f32 height);

s32 g_portWatchHoverTab = -1;        /* tab under the crosshair, -1 none (set_page_rectangle_colors) */
s32 g_portWatchMouseOpen;            /* watch menu taking mouse input (video.c mutes mouse-driven L/R) */
s32 g_portWatchInvTextWidth = 100;   /* inventory list width measured by the draw */
static f32 sPortWatchMouseX = 160.0f, sPortWatchMouseY = 120.0f;
static s32 sPortWatchCursorShown;    /* crosshair visible: set by mouse activity, cleared by pad/keyboard input */
static s32 sPortWatchArmed;          /* first tick of this pause done (cursor centred) */
s32 sPortWatchAteClick;       /* this frame's click consumed: skip the Z|A toggle once */
s32 sPortWatchDrag;           /* 0 none, 1 music bar, 2 fx bar */
static s32 sPortWatchDbg = -1;

#define PORT_WATCH_TAB_Z0 0x136
#define PORT_WATCH_TAB_Z1 (0x136 + 0x14)

s32 portWatchDbg(void)
{
    if (sPortWatchDbg < 0)
    {
        sPortWatchDbg = getenv("GE_WATCHMOUSEDBG") != NULL;
    }
    return sPortWatchDbg;
}

/* bounding box (native px) of the watch-face model rect x0..x1, z0..z1 */
static void portWatchFaceBox(f32 x0, f32 z0, f32 x1, f32 z1, f32 *l, f32 *t, f32 *r, f32 *b)
{
    f32 px[4], py[4];
    s32 i;
    portWatchProjectFace(x0, z0, &px[0], &py[0]);
    portWatchProjectFace(x1, z0, &px[1], &py[1]);
    portWatchProjectFace(x0, z1, &px[2], &py[2]);
    portWatchProjectFace(x1, z1, &px[3], &py[3]);
    *l = *r = px[0];
    *t = *b = py[0];
    for (i = 1; i < 4; i++)
    {
        if (px[i] < *l) *l = px[i];
        if (px[i] > *r) *r = px[i];
        if (py[i] < *t) *t = py[i];
        if (py[i] > *b) *b = py[i];
    }
}

static void portWatchTabBox(s32 n, f32 *l, f32 *t, f32 *r, f32 *b)
{
    f32 x0 = (f32) (WATCH_SCREEN_SELECT_RECTANGLE_MIN_X + n * WATCH_SCREEN_SELECT_RECTANGLE_HSTEP);
    portWatchFaceBox(x0, (f32) PORT_WATCH_TAB_Z0, x0 + (f32) WATCH_SCREEN_SELECT_RECTANGLE_WIDTH, (f32) PORT_WATCH_TAB_Z1, l, t, r, b);
}

/* row = 0 music (z -275..-255), 1 fx (z -205..-185); authored in the slider drawers */
void portWatchSliderBox(s32 row, f32 *l, f32 *t, f32 *r, f32 *b)
{
    f32 z0 = row ? PORTWATCH_BAR_FX_Z : PORTWATCH_BAR_MUSIC_Z;
    portWatchFaceBox(PORTWATCH_BAR_X, z0, PORTWATCH_BAR_X + PORTWATCH_BAR_W, z0 + PORTWATCH_BAR_H, l, t, r, b);
    *t -= 3.0f;   /* a little slack above/below the 20-unit bar */
    *b += 3.0f;
}

/** Where the bar's fill edge travels on screen: the two ends of its midline. At
 * the current zoom this equals portWatchSliderBox's bounding box, but it stays
 * correct if the page's zoom or hand angle changes. */
void portWatchSliderTrack(s32 row, f32 *x0, f32 *x1)
{
    f32 z = (row ? PORTWATCH_BAR_FX_Z : PORTWATCH_BAR_MUSIC_Z) + PORTWATCH_BAR_H * 0.5f;
    f32 y0, y1;

    portWatchProjectFace(PORTWATCH_BAR_X, z, x0, &y0);
    portWatchProjectFace(PORTWATCH_BAR_X + PORTWATCH_BAR_W, z, x1, &y1);
}

/**
 * Converts a click position along the bar (0..1) into the fill amount to store.
 *
 * This is not the identity, because update_volume_slider_verts does not draw
 * the fill edge at W * f. It fades the fill over a transition band of width tw
 * = 30 * (1.2 - f), placed so its left end is at (W + tw) * f - tw, its centre
 * C at (W + tw) * f, and its right end at (W + tw) * f + tw. Left uncorrected,
 * the lit part of the bar sat to the right of the crosshair.
 *
 * So solve C(f) = t * C(1) for f, which gives 30f^2 - (W + 36)f + t(W + 6) = 0.
 * Normalising by C(1) rather than W keeps both ends exact (dragging to either
 * end still gives silence and full volume) and leaves under a pixel of error in
 * the middle.
 */
f32 portWatchBarFill(f32 t)
{
    const f32 a = 30.0f;                        /* the transition's own scale */
    const f32 b = PORTWATCH_BAR_W + 36.0f;      /* 30 * 1.2 */
    const f32 c = PORTWATCH_BAR_W + 6.0f;       /* C(1) */
    f32 disc;

    if (t <= 0.0f)
    {
        return 0.0f;
    }
    if (t >= 1.0f)
    {
        return 1.0f;
    }
    disc = b * b - 4.0f * a * c * t;
    if (disc < 0.0f)
    {
        disc = 0.0f;
    }
    return (b - sqrtf(disc)) / (2.0f * a);
}

static s32 portWatchInside(f32 x, f32 y, f32 l, f32 t, f32 r, f32 b)
{
    return x >= l && x <= r && y >= t && y <= b;
}

/* sub_GAME_7F0A8378 for an explicit index (inventory row click) */
static void portWatchEquipIndex(s32 idx)
{
    if (idx < 0 || idx >= bondinvCountTotalItemsInInv())
    {
        return;
    }
    watch_inventory_cursor_pos = (f32) idx;
    g_curWatchItemIndex = idx;
    if (getCurrentPlayerWeaponId(0) == bondinvGetTextbyInvIndex(idx))
    {
        return;
    }
    currentPlayerUnEquipWeaponWrapper(0, bondinvGetTextbyInvIndex(idx));
    currentPlayerUnEquipWeaponWrapper(1, 0);
    bondinvSetCurEquippedItem(idx);
    D_800409C4 = 10;
    sndPlaySfx(g_musicSfxBufferPtr, CAMERA_BEEP1_SFX, 0);
}

static void portWatchSetVolume(s32 row, f32 t)
{
    u16 v;
    if (t < 0.0f) t = 0.0f;
    if (t > 1.0f) t = 1.0f;
    v = (u16) (t * (f32) VOLUME_MAX + 0.5f);
    if (row == 0)
    {
        set_mTrack2Vol(v);
    }
    else
    {
        sndApplyVolumeAllSfxSlot(v);
    }
}

/* bondview2.c portPauseBoxTick, watch state 0: forget this pause's state */
void portWatchMouseReset(void)
{
    (void) portMouseAimPressed();   /* a right-click aim in play must not arrive as the watch's first back */
    sPortWatchArmed = 0;
    sPortWatchCursorShown = 0;
    g_portWatchMouseOpen = 0;
    sPortWatchDrag = 0;
    sPortWatchAteClick = 0;
    g_portWatchHoverTab = -1;
}

/* draw_watch_current_page: TRUE once when the mouse layer consumed the click */
s32 portWatchTakeClick(void)
{
    s32 r = sPortWatchAteClick;
    sPortWatchAteClick = 0;
    return r;
}

/* sub_GAME_7F0A6A80 (watch state 5), after the START check */
/* forward: the two halves of portWatchMouseTick that the switch calls */
static void portWatchMouseControlVanilla(f32 mx, f32 my, s32 click, s32 wheel);
static void portWatchMouseTail(f32 mx, s32 click, s32 hittab);

void portWatchMouseTick(void)
{
    f32 mx, my;
    s32 moved, click, held, wheel, i;
    s32 hittab;   /* tab under the crosshair INCLUDING the current one (g_portWatchHoverTab skips it) */
    f32 l, t, r, b;

    if (!portMouseWatchPos(&mx, &my, &moved))
    {
        return;
    }
    g_portWatchMouseOpen = 1;
    if (portInputAssignActive() || portWatchAssignSwallowing())
    {
        /* While a bind row is listening, a click is the key being bound, so no
         * row, tab or slider may act on it. The one-shot latches are still
         * drained here and on the next tick, or the click would replay and
         * re-arm the prompt. */

        (void) portMouseClickPressed();
        (void) portMouseWheelSteps();
        (void) portJoyPortUseMenuPressed(PLAYER_1);
        (void) portJoyPortMenuBackPressed(PLAYER_1);
        (void) portMouseAimPressed();
        return;
    }
    { /* watch_prev / watch_next Port binds = the D-pad left/right edge (accepted
       * on every page without the L/R-trigger debug gate) */
        s32 step = portJoyPortWatchStep();
        if (step > 0) portJoyInjectPressed(PLAYER_1, R_JPAD);
        else if (step < 0) portJoyInjectPressed(PLAYER_1, L_JPAD);
    }
    { /* watch_up / watch_down = the D-pad up/down edge, one step per press;
       * holding them repeats through portWatchHoldRepeatTick */
        s32 step = portJoyPortWatchStepUpDown();
        if (step > 0) portJoyInjectPressed(PLAYER_1, D_JPAD);
        else if (step < 0) portJoyInjectPressed(PLAYER_1, U_JPAD);
    }
    { /* USE = CONFIRM: the Port use bind is A in the watch
       * too (front.c menu_init does the same for the frontend menus) */
        if (portJoyPortUseMenuPressed(PLAYER_1))
        {
            portJoyInjectPressed(PLAYER_1, A_BUTTON);
        }
    }
    { /* MENU BACK = B here too. Only that bind: the gadget buttons back out
       * of the frontend but have never done so in the watch. */
        if (portJoyPortMenuBackPressed(PLAYER_1))
        {
            portJoyInjectPressed(PLAYER_1, B_BUTTON);
        }
    }
    { /* Right-click acts as B, like the folder menus: it closes an open list or
       * steps a sub-page back, but never closes the watch (START does). Not
       * while a bind capture is armed, where the right button is the key being
       * bound. */
        if (portMouseAimPressed() && !portWatchBindCaptureActive())
        {
            portJoyInjectPressed(PLAYER_1, B_BUTTON);
        }
    }
    {   /* When the console is open the pointer is ignored too, not just buttons
         * and wheel, so hover can't move the highlight underneath it. The
         * crosshair stays put and the one-shot latches are drained. */

        if (portConIsOpen())
        {
            (void) portMouseClickPressed();
            (void) portMouseWheelSteps();
            g_portWatchHoverTab = -1;
            return;
        }
    }
    {   /* With mouse look off ([input] mouse=0) input_pc.c stops sampling the
         * pointer, so its position is frozen and hit tests would land in the
         * wrong place. No pointer means no crosshair and no hit tests; the
         * keyboard and pad binds still work. */
        const s32 mo = portOptFind("mouse");

        if (mo >= 0 && portOptGet(mo) == 0)
        {
            (void) portMouseClickPressed();
            (void) portMouseWheelSteps();
            sPortWatchCursorShown = 0;
            g_portWatchHoverTab = -1;
            sPortWatchDrag = 0;
            return;
        }
    }
    if (!sPortWatchArmed)
    {
        /* gameplay mouse-look leaves the virtual pointer wherever it drifted
         * (usually clamped at an edge): start every pause centred */
        sPortWatchArmed = 1;
        portMouseMenuWarp(160.0f, 120.0f, 0.0f, 0.0f, 320.0f, 240.0f);
        portMouseWatchPos(&mx, &my, &moved);
        moved = 0;
        sPortWatchCursorShown = 0;
        (void) portMouseClickPressed();
        (void) portMouseWheelSteps();
    }
    { /* Clamp the crosshair to the 4:3 band (12 px inset) and park the OS
       * pointer at the clamp when it turns back, so reversing responds
       * immediately. A pointer moving outward or resting is left alone so it
       * can leave the window (see portMouseMenuPark in input_pc.c). */
        f32 cx = mx, cy = my;
        if (cx < 12.0f) cx = 12.0f;
        if (cx > 308.0f) cx = 308.0f;
        if (cy < 12.0f) cy = 12.0f;
        if (cy > 228.0f) cy = 228.0f;
        if (cx != mx || cy != my)
        {
            portMouseMenuPark(mx, my, cx, cy, 0.0f, 0.0f, 320.0f, 240.0f);
            mx = cx;
            my = cy;
        }
    }
    sPortWatchMouseX = mx;
    sPortWatchMouseY = my;
    click = portMouseClickPressed();
    held = portMouseClickHeld();
    wheel = portMouseWheelSteps();
    { /* Debug: GE_WATCHWHEEL=n[,poll] injects n wheel notches once at that poll
       * (default 2100) to test the wheel handler below. */
        static s32 parsed = -1;
        static s32 wn, wpoll = 2100;
        static u32 calls;
        if (parsed < 0)
        {
            const char *e = getenv("GE_WATCHWHEEL");
            parsed = 0;
            if (e != NULL && sscanf(e, "%d,%d", &wn, &wpoll) >= 1)
            {
                parsed = 1;
            }
        }
        calls++;
        if (parsed && calls == (u32) wpoll)
        {
            wheel += wn;
            fprintf(stderr, "ge: watchwheel: injected %d notches\n", (int) wn);
        }
    }
    /* The crosshair appears on any mouse activity and is dropped the
     * moment the pad / keyboard is used (button edge not driven by a mouse
     * bind, or the stick past the menu deadzone) */
    if (moved || click || wheel)
    {
        sPortWatchCursorShown = 1;
    }
    {
        u16 nonmouse = joyGetButtonsPressedThisFrame(PLAYER_1, 0xFFFF) & (u16) ~portMouseBindMask();
        s32 sx = joyGetStickX(PLAYER_1);
        s32 sy = joyGetStickY(PLAYER_1);
        if (nonmouse != 0 || sx > 20 || sx < -20 || sy > 20 || sy < -20)
        {
            if (sPortWatchCursorShown)
            { /* Logs (rate-limited) when the cursor is dropped because of pad
               * input, so a drifting stick or stuck button that hides the pause
               * cursor shows up in the run log. */
                static u32 lastlog;
                if ((u32) g_GlobalTimer - lastlog >= 60u)
                {
                    lastlog = (u32) g_GlobalTimer;
                    fprintf(stderr, "ge: watch: mouse cursor dropped - pad/keyboard activity (buttons=0x%04x stick=%d,%d)\n",
                            (unsigned) nonmouse, (int) sx, (int) sy);
                }
            }
            sPortWatchCursorShown = 0;
        }
    }
    if (!sPortWatchCursorShown)
    {
        /* Pad/keyboard driving the menu - the parked pointer must not
         * keep re-selecting the row under it. No hover, click, wheel or
         * drag handling until the mouse moves, scrolls or clicks again. */
        g_portWatchHoverTab = -1;
        sPortWatchDrag = 0;
        return;
    }
    if (!held)
    {
        sPortWatchDrag = 0;
    }

    /* page tabs: hover highlight, click switches (any page, even while a
     * widget has focus - the click drops the focus first) */
    g_portWatchHoverTab = -1;
    hittab = -1;
    for (i = 0; i < WATCH_NUMBER_SCREENS; i++)
    {
        portWatchTabBox(i, &l, &t, &r, &b);
        if (portWatchInside(mx, my, l, t, r, b))
        {
            hittab = i;
            if (i != (s32) watch_screen_index)
            {
                g_portWatchHoverTab = i;
            }
            break;
        }
    }
    if (check_watch_page_transistion_running())
    {
        if (click)
        {
            sPortWatchAteClick = 1; /* its Mouse-Left Z must not activate a row
                                     * on the hidden page */
        }
        return; /* content hidden while the face re-zooms; the tabs still hover */
    }
    if (click && hittab == (s32) watch_screen_index
        && watch_screen_index == WATCH_INDEX_GAME_OPTIONS
        && g_portWatchPage != PORTWATCH_GENERAL)
    {
        /* Clicking the tab you're already on jumps straight back to Watch
         * General from any sub-page. The click is eaten so its Z doesn't also
         * activate General's first row. */
        portWatchGotoSubPage(PORTWATCH_GENERAL);
        sPortWatchAteClick = 1;
        return;
    }
    if (click && g_portWatchHoverTab >= 0)
    {
        portWatchGotoPage(g_portWatchHoverTab);
        g_portWatchHoverTab = -1;
        sPortWatchAteClick = 1;
        return;
    }
    switch (watch_screen_index)
    {
        case WATCH_INDEX_INVENTORY:
        {
            s32 lh = j_text_trigger ? 14 : 12;
            s32 base = 0x8C;
            s32 count = bondinvCountTotalItemsInInv();
            if (wheel != 0 && watch_item_is_actively_selected == 0)
            {
                /* Uses the live cursor (not g_curWatchItemIndex) so every notch
                 * of a fast spin counts, and truncates like the game, since the
                 * settle code parks the cursor at index + ~0.5. The new cursor
                 * is parked at its rest value so the settle has nothing to do. */
                s32 idx = (s32) watch_inventory_cursor_pos - wheel; /* wheel up = previous */
                if (idx < 0) idx = 0;
                if (idx > count - 1) idx = count - 1;
                watch_inventory_cursor_pos = (f32) idx + 0.5f;
                g_curWatchItemIndex = idx;
            }
            if (click && mx >= 0x4B && mx <= (f32) (g_portWatchInvTextWidth + 0x52)
                && my >= (f32) base && my < (f32) (base + lh * 5))
            {
                s32 k = ((s32) my - base) / lh;              /* visible row 0..4, highlight is row 2 */
                s32 idx = g_curWatchItemIndex + (k - 2);
                if (idx >= 0 && idx < count)
                {
                    portWatchEquipIndex(idx);
                }
                sPortWatchAteClick = 1;
            }
            break;
        }
        case WATCH_INDEX_CONTROL_OPTIONS:
            if (portWatchRaphnetView())
            {
                portWatchMouseControlVanilla(mx, my, click, wheel);
                break;
            }
            /* the port Controller page is the same row grid as Game Options -
             * same drawer, same columns, same hit test. Fall through rather
             * than keeping a second copy of it that can drift. */
            /* fallthrough */
        case WATCH_INDEX_GAME_OPTIONS:
        {
            s32 row = -1;
            const s32 pagerows = portWatchVisibleRows();

            if (portWatchDropIsVisible() && !portWatchDropIsOpen() && portWatchDropPage() == g_portWatchPage)
            {   /* the list is animating shut and its panel is still drawn
                 * over the rows: no hover or click reaches the rows under it
                 * (the second click of a double-click on an entry) */
                if (click)
                {
                    sPortWatchAteClick = 1;
                }
                break;
            }
            if (portWatchDropIsOpen() && portWatchDropPage() == g_portWatchPage)
            { /* THE LIST OWNS THE MOUSE while it is open. Without this the
               * wheel would scroll the rows BEHIND the panel (the row is not
               * "selected" any more - the list replaced that mode), and a
               * click would land on whatever the panel is covering. */
                const s32 drow = portWatchDropRow();
                const s32 rowy = portWatchRowY0() + YINC * (drow - portWatchScrollOffset());
                s32 dx0, dy0, dw, dn;
                /* The pointer must move before hover can change an open list's
                 * highlight, because a resting pointer often sits on a
                 * neighbour of the live entry and a second click would apply
                 * the wrong value. Until the pointer or wheel moves, a click
                 * just closes the list. */
                static s32 dropSeen = -1;
                static s32 dropMoved;

                if (portWatchDropOpens() != dropSeen)
                {
                    dropSeen = portWatchDropOpens();
                    dropMoved = 0;
                }
                if ((moved || wheel != 0) && portWatchDropAnimDone())
                {
                    dropMoved = 1;
                }

                portWatchDropBox(rowy, &dx0, &dy0, &dw, &dn);

                if (wheel != 0)
                {
                    /* Scroll the view and let hover pick whatever lands under
                     * the cursor, rather than moving the highlight and calling
                     * scrollFollow, which would feed back with the pointer (see
                     * portWatchDropScrollBy). This makes the wheel feel like
                     * scrolling a list. */
                    if (portWatchDropCount() > dn)
                    {
                        portWatchDropScrollBy(-wheel, dn);   /* wheel up = earlier entries */
                    }
                    else
                    {
                        /* nothing to scroll, so there is no loop to have:
                         * move the highlight instead of doing nothing */
                        s32 k = (wheel > 0) ? wheel : -wheel;
                        while (k-- > 0)
                        {
                            portWatchDropMove((wheel > 0) ? -1 : 1);
                        }
                    }
                    portWatchDropBox(rowy, &dx0, &dy0, &dw, &dn);
                }
                if (mx >= (f32) dx0 && mx <= (f32) (dx0 + dw)
                    && my >= (f32) (dy0 - PORT_WATCH_ROW_ABOVE) && my < (f32) (dy0 - PORT_WATCH_ROW_ABOVE + dn * YINC))
                {   /* the band ends where the last drawn slot ends (entry e is
                     * y0 - ROW_ABOVE + YINC*e ..); the panel's padding below it
                     * used to pick the hidden entry past the window */
                    s32 e = ((s32) my - (dy0 - PORT_WATCH_ROW_ABOVE)) / YINC;

                    if (e > dn - 1) e = dn - 1;   /* never an entry outside the visible window */
                    /* A scrolling list keeps hover every tick, since its wheel
                     * moved the view and hover picks the entry. A short list's
                     * wheel moves the highlight itself, so there hover waits
                     * for the pointer to move or a click, otherwise it would
                     * snap the highlight straight back. */
                    if (!dropMoved)
                    {
                        if (click)
                        {   /* a click in place keeps the live value */
                            portWatchDropClose();
                            sndPlaySfx(g_musicSfxBufferPtr, CAMERA_BEEP1_SFX, NULL);   /* a close, as B / Escape */
                            sPortWatchAteClick = 1;
                        }
                    }
                    else
                    {
                        if (click || portWatchDropCount() > dn || (moved && wheel == 0))
                        {
                            portWatchDropSetIndex(portWatchDropScroll() + e);
                        }
                        if (click)
                        {
                            portWatchDropChoose();
                            sndPlaySfx(g_musicSfxBufferPtr, OPTION_CHOOSE_SFX, NULL);   /* as A's confirm */
                            sPortWatchAteClick = 1;
                        }
                    }
                }
                else if (click)
                {
                    /* a click anywhere else shuts the list without applying -
                     * the same as B, and what every drop-down does */
                    portWatchDropClose();
                    sndPlaySfx(g_musicSfxBufferPtr, CAMERA_BEEP1_SFX, NULL);   /* as B / Escape */
                    sPortWatchAteClick = 1;
                }
                break;
            }
            if (portWatchBindCaptureActive())
            { /* While a bind row reads "Press a Key" the capture owns the
               * mouse, so hover and the wheel can't move the highlight and make
               * Delete or the hold-to-unbind hit the wrong row. Return rather
               * than break, because portWatchMouseTail would read a click at
               * the band edge as a page flip. */
                return;
            }
            const s32 indexfirst = portWatchIndexFirst();
            const s32 indexlimit = portWatchIndexLimit();

            if (wheel != 0 && watch_item_is_actively_selected == 0
                && portWatchWheelScroll(wheel))
            {   /* When the page is longer than its window the wheel scrolls the
                 * view and the row handler below must not also move the
                 * highlight. On a page that fits this returns 0 and the wheel
                 * walks the rows as before. */
                wheel = 0;
            }
            /* row 0/1 = music/fx labels+bars (General only), 2.. = the page's
             * own rows at YOFFSET_1 + YINC*i */
            if (g_portWatchPage == PORTWATCH_GENERAL
                && my >= (f32) (YOFFSET_8 - PORT_WATCH_ROW_ABOVE) && my <= (f32) (YOFFSET_8 + PORT_WATCH_ROW_BELOW)) row = 0;
            else if (g_portWatchPage == PORTWATCH_GENERAL
                && my >= (f32) (YOFFSET_9 - PORT_WATCH_ROW_ABOVE) && my <= (f32) (YOFFSET_9 + PORT_WATCH_ROW_BELOW)) row = 1;
            else
            {
                for (i = 0; i < pagerows; i++)   /* pagerows = the VISIBLE window */
                {
                    s32 y = portWatchRowY0() + YINC * i;
                    if (my >= (f32) (y - PORT_WATCH_ROW_ABOVE) && my <= (f32) (y + PORT_WATCH_ROW_BELOW))
                    {
                        row = portWatchScrollOffset() + i + 2;
                        break;
                    }
                }
            }
            /* the bars themselves (3D), a bit taller than the label rows */
            for (i = 0; g_portWatchPage == PORTWATCH_GENERAL && i < 2; i++)
            {
                portWatchSliderBox(i, &l, &t, &r, &b);
                if ((click && portWatchInside(mx, my, l, t, r, b)) || (held && sPortWatchDrag == i + 1))
                {
                    if (click)
                    {
                        sPortWatchDrag = i + 1;
                        sPortWatchAteClick = 1;
                    }
                    reset_watch_item_is_actively_selected();
                    game_options_index = i;
                    {
                        f32 tx0, tx1;
                        portWatchSliderTrack(i, &tx0, &tx1);
                        if (tx1 - tx0 > 1.0f)
                        {
                            portWatchSetVolume(i, portWatchBarFill((mx - tx0) / (tx1 - tx0)));
                        }
                    }
                    return;
                }
            }
            if (wheel != 0 && watch_item_is_actively_selected == 0)
            {
                /* wrap over THIS page's rows, not a constant 10 (spec Q8) */
                s32 span = indexlimit - indexfirst;
                s32 n = (s32) game_options_index - wheel;
                if (span > 0)
                {
                    while (n < indexfirst) n += span;
                    while (n >= indexlimit) n -= span;
                    game_options_index = n;
                }
            }
            else if (wheel != 0)
            {
                /* When the row is selected the wheel changes its value instead
                 * of moving the highlight; wheel up equals pressing right
                 * ("more"), matching the resolution ordering in video.c. */
                const s32 prow = (s32) game_options_index - PORTWATCH_ROW_BASE;
                const s32 dir = (wheel > 0) ? 1 : -1;
                s32 n = (wheel > 0) ? wheel : -wheel;

                if (n > 32)
                {
                    n = 32;   /* a flick is notches, not a mandate */
                }
                if (prow >= 0 && !portWatchRowLocked(g_portWatchPage, prow))   /* a greyed row takes no step and makes no
                                                                                * sound */
                {
                    const s32 playeropt = portWatchRowPlayerOption(g_portWatchPage, prow);

                    if (playeropt >= 0)
                    {
                        /* Rare's own rows (auto-aim, aim control, ...) keep
                         * their value in their own table and are stepped by
                         * game_option_toggle_input, which only reads the pad.
                         * Without this the wheel would work on every row except
                         * these. */
                        struct game_options *entry = &game_options_entries[playeropt];
                        const s32 cnt = entry->text[3] ? 3 : 2;
                        s32 v = (s32) entry->current_value + dir * n;

                        while (v < 0) v += cnt;
                        while (v >= cnt) v -= cnt;
                        if (v != (s32) entry->current_value)
                        {
                            game_option_select_value(&entry->current_value, (u32) v);
                        }
                    }
                    else
                    {
                        /* portWatchRowStep, not portWatchStepRow: the latter
                         * beeps per step, and a twelve-notch flick firing
                         * twelve sounds is not a menu, it is an alarm. One
                         * beep for the whole wheel event. */
                        s32 k = n;
                        while (k-- > 0)
                        {
                            portWatchRowStep(g_portWatchPage, prow, dir);
                        }
                        set_controlstick_lr_disabled();
                        sndPlaySfx(g_musicSfxBufferPtr, OPTION_CHOOSE_SFX, NULL);
                    }
                }
                else if (g_portWatchPage == PORTWATCH_GENERAL)
                {
                    /* the volume bars are options too, and a wheel that moved
                     * every row on the page except these two would read as
                     * broken. Same step the D-pad takes. */
                    const s32 barrow = (s32) game_options_index;
                    const s32 vol = barrow ? (s32) sndGetSfxSlotFirstNaturalVolume()
                                           : (s32) get_mTrack2Vol();
                    s32 adj = vol + dir * n * WATCH_VOL_ADJUST_STEP;

                    if (adj < 0) adj = 0;
                    if (adj > VOLUME_MAX) adj = VOLUME_MAX;
                    portWatchSetVolume(barrow, (f32) adj / (f32) VOLUME_MAX);
                }
            }
            if (row >= 0 && mx >= (f32) (XOFFSET_1 - 8) && mx <= (f32) PORT_WATCH_ROW_RIGHT)
            {
                sPortWatchIndexByMouse = 1;   /* whatever sets the index in here, the pointer did it */
                /* A page longer than its window keeps hover every tick, since
                 * the wheel scrolled the view and hover picks the row under the
                 * pointer. On a page that fits the wheel moves the highlight,
                 * so hover waits for the pointer to move or a click, otherwise
                 * it would undo the wheel in the same tick. */
                if (watch_item_is_actively_selected == 0
                    && (click || portWatchRowsOnPage() > pagerows || (moved && wheel == 0)))
                {
                    game_options_index = row;   /* hover moves the highlight */
                }
                if (click && row >= 2 && portWatchRowKind(g_portWatchPage, row - 2) == PWROW_SUBSCREEN)
                {
                    reset_watch_item_is_actively_selected();
                    game_options_index = row;
                    portWatchGotoSubPage(portWatchRowSubPage(g_portWatchPage, row - 2));
                    sPortWatchAteClick = 1;
                }
                else if (click && row >= 2 && portWatchRowKind(g_portWatchPage, row - 2) == PWROW_BACK)
                {
                    portWatchGotoSubPage(portWatchParentPage(g_portWatchPage));
                    sPortWatchAteClick = 1;
                }
                else if (click && row >= 2 && portWatchRowLocked(g_portWatchPage, row - 2))
                {   /* a row greyed by Classic Mode - no list, no value,
                     * so no open beep or change click either */
                    reset_watch_item_is_actively_selected();
                    game_options_index = row;
                    sPortWatchAteClick = 1;
                }
                else if (click && row >= 2 && portWatchRowDropdown(g_portWatchPage, row - 2)
                         && mx >= portWatchValueSplitX(g_portWatchPage, row - 2))
                {
                    /* the value half of a drop-down row: open the list rather
                     * than stepping it blind, which is the whole point */
                    reset_watch_item_is_actively_selected();
                    game_options_index = row;
                    portWatchDropOpen(g_portWatchPage, row - 2);
                    portWatchDropAnchor(row - 2);
                    sndPlaySfx(g_musicSfxBufferPtr, CAMERA_BEEP1_SFX, NULL);
                    sPortWatchAteClick = 1;
                }
                else if (click && row >= 2 && portWatchRowKind(g_portWatchPage, row - 2) == PWROW_DEVICE)
                {
                    /* the "input" row: label or value, a click arms "press a button" */
                    game_options_index = row;
                    portWatchAssignBegin();
                    sPortWatchAteClick = 1;
                }
                else if (click && row >= 2 && mx >= portWatchValueSplitX(g_portWatchPage, row - 2)
                         && portWatchRowKind(g_portWatchPage, row - 2) == PWROW_BIND)
                {
                    /* Clicking a bind row's key text does what A/Z does (arm
                     * the capture, or the vanilla focus toggle if this device
                     * has nothing to bind) instead of stepping a value. Eat the
                     * click, or portWatchMouseTail reads it as a page flip. */
                    if (game_options_index != (u32) row)
                    {
                        reset_watch_item_is_actively_selected();   /* another row had focus */
                        game_options_index = row;
                    }
                    if (!portWatchActivateRow())
                    {
                        watch_play_beep_sound();   /* nothing to bind here: the vanilla Z|A toggle */
                    }
                    sPortWatchAteClick = 1;
                }
                else if (click && row >= 2 && mx >= portWatchValueSplitX(g_portWatchPage, row - 2))
                {
                    /* Clicking a value column sets it directly, using the same
                     * columns portWatchDrawRowValue draws. Rows with 2-3 values
                     * pick the clicked one; wider or ranged rows and the preset
                     * step toward the clicked arrow. */
                    const s32 prow = row - 2;
                    const s32 count = portWatchRowValueCount(g_portWatchPage, prow);
                    const s32 playeropt = portWatchRowPlayerOption(g_portWatchPage, prow);

                    reset_watch_item_is_actively_selected();
                    game_options_index = row;
                    if (playeropt >= 0)
                    {
                        /* Rare's own row: its value lives in its own table */
                        struct game_options *entry = &game_options_entries[playeropt];
                        u32 col = entry->text[3] ? ((mx < 202.0f) ? 0 : (mx < 247.0f) ? 1 : 2)
                                                 : ((mx < 225.0f) ? 0 : 1);
                        if (entry->current_value != col)
                        {
                            game_option_select_value(&entry->current_value, col);
                        }
                    }
                    else if (portWatchValueColumnHit(g_portWatchPage, prow, count, mx) >= 0)
                    {
                        /* Beep on a real change, as Rare's rows do via
                         * game_option_select_value, so port rows don't answer a
                         * click silently. */
                        const s32 pick = portWatchValueColumnHit(g_portWatchPage, prow, count, mx);

                        if (pick != portWatchRowValueIndex(g_portWatchPage, prow))
                        {
                            portWatchRowSetIndex(g_portWatchPage, prow, pick);
                            set_controlstick_lr_disabled();
                            sndPlaySfx(g_musicSfxBufferPtr, OPTION_CHOOSE_SFX, NULL);
                        }
                    }
                    else
                    {
                        /* A row drawn as one value between < > arrows splits
                         * its click halves at the value's centre, so a click on
                         * the back arrow never steps forward. */
                        portWatchStepRow(prow, (mx < (f32) PORTWATCH_VAL3_X2) ? -1 : 1);
                    }
                    sPortWatchAteClick = 1;
                }
                else if (click && watch_item_is_actively_selected && game_options_index != (u32) row)
                {
                    /* clicking another row while one has focus: just move */
                    reset_watch_item_is_actively_selected();
                    game_options_index = row;
                    sPortWatchAteClick = 1;
                }
                /* else: label click = the vanilla Z|A focus toggle */
            }
            break;
        }
        case WATCH_INDEX_MISSION_STATUS:
        {
            /* abort widget (after the click that focuses it): hover picks
             * CANCEL (x 0x88) / CONFIRM (x 0xBD) at y 0x4C - only on mouse
             * activity so a pad user can still steer it; the click itself is
             * the vanilla Z (CONFIRM -> abort, CANCEL -> unfocus). */
            if (watch_item_is_actively_selected && (moved || click)
                && my >= (f32) (0x4C - PORT_WATCH_ROW_ABOVE) && my <= (f32) (0x4C + PORT_WATCH_ROW_BELOW)
                && mx >= 128.0f && mx <= 252.0f)
            {
                D_800409A4 = (mx >= 187.0f) ? 1 : 0;
            }
            break;
        }
        case WATCH_INDEX_MISSION_BRIEFING:
        {
            /* wheel walks the briefing pages in the vanilla down order
             * OBJECTIVES -> BACKGROUND -> M -> Q -> MONEYPENNY (enum values
             * 4,0,1,2,3 = +1 mod 5); wheel up = the up order */
            if (wheel != 0)
            {
                s32 idx = (s32) mission_brief_index;
                s32 n = wheel > 0 ? wheel : -wheel;
                while (n-- > 0)
                {
                    idx = (wheel > 0) ? (idx + 4) % 5 : (idx + 1) % 5;
                }
                mission_brief_index = idx;
                disable_watch_stick_y_nav_ready();
                reset_watch_item_is_actively_selected();
            }
            break;
        }
        default:
            break;
    }
    portWatchMouseTail(mx, click, hittab);
}

/* The vanilla Control Options mouse handling (control-style list + the two
 * rows). Only reached when a raphnet adapter is the selected device; every
 * other device gets the port page's grid. */
static void portWatchMouseControlVanilla(f32 mx, f32 my, s32 click, s32 wheel)
{
    (void) click;
    {
            /* The port's device row (index 2, PORTWATCH_CTL_INDEX_DEVICE) above
             * the two vanilla rows, so a mouse user who picks raphnet can
             * switch back. The wheel steps it from a hover, and a click steps
             * it by the side clicked and disarms it. */
            if ((watch_item_is_actively_selected == 0 || controller_options_index == 2)
                && mx >= (f32) (XOFFSET_1 - 8) && mx <= 300.0f
                && my >= (f32) (PORTWATCH_DEVROW_Y - PORT_WATCH_ROW_ABOVE) && my <= (f32) (PORTWATCH_DEVROW_Y + PORT_WATCH_ROW_BELOW))
            {
                /* Superseded: the row is now "press a button"
                 * (portWatchAssignBegin), as on the port page, so a click arms
                 * it and the wheel does nothing. Pressing any key then selects
                 * the keyboard, which gives keyboard-only players a way back. */
                (void) wheel;
                controller_options_index = 2;
                if (click)
                {
                    portWatchAssignBegin();
                    sPortWatchAteClick = 1;
                }
                return;
            }
            if (wheel != 0 && (watch_item_is_actively_selected == 0 || controller_options_index == CONTROLLER_OPTIONS_INDEX_STYLE))
            {
                /* The wheel scrolls the control style list (1.1, 1.2, ...) by
                 * focusing the style row as A does and moving its cursor; the
                 * vanilla scroller (sub_GAME_7F0A611C) eases the text and
                 * applies cur_player_control_type_0. */
                s32 idx = (s32) g_CurrentPlayer->cur_player_control_type_2 - wheel; /* truncate: rests at index + ~0.5 */
                f32 pos;
                if (idx < 0) idx = 0;
                if (idx > D_800409D8 - 1) idx = D_800409D8 - 1;
                pos = (f32) idx + 0.5f;
                if (watch_item_is_actively_selected == 0)
                {
                    controller_options_index = CONTROLLER_OPTIONS_INDEX_STYLE;
                    watch_item_is_actively_selected = 1;
                    sndPlaySfx(g_musicSfxBufferPtr, CAMERA_BEEP1_SFX, 0);
                }
                g_CurrentPlayer->cur_player_control_type_2 = pos;
            }
            if (watch_item_is_actively_selected == 0 && mx >= (f32) (XOFFSET_1 - 8) && mx <= 300.0f)
            {
                if (my >= (f32) (PORTWATCH_STYLEROW_Y - PORT_WATCH_ROW_ABOVE) && my <= (f32) (PORTWATCH_STYLEROW_Y + PORT_WATCH_ROW_BELOW))
                {
                    controller_options_index = CONTROLLER_OPTIONS_INDEX_STYLE;
                }
                else if (my >= (f32) (PORTWATCH_CTLROW_Y - PORT_WATCH_ROW_ABOVE) && my <= (f32) (PORTWATCH_CTLROW_Y + PORT_WATCH_ROW_BELOW))
                {
                    controller_options_index = CONTROLLER_OPTIONS_INDEX_INPUTS;
                }
            }
    }
}

/* Anything no page handler claimed: a click on the tab you are already on is
 * swallowed, a click outside the tab strip flips the page. Runs last, for
 * every page. */
static void portWatchMouseTail(f32 mx, s32 click, s32 hittab)
{
    f32 l, t, r, b;

    if (click && !sPortWatchAteClick && hittab == (s32) watch_screen_index)
    {
        /* Clicking the tab you're already on does nothing; eat the click, or
         * its Z reaches draw_watch_current_page and acts on whatever row is
         * highlighted. It sits after the switch so an open drop-down is still
         * closed by the click and an armed pad capture still sees it. */
        sPortWatchAteClick = 1;
        return;
    }
    if (click && !sPortWatchAteClick)
    {
        /* A click at the far left or right of the face (health/armour bars,
         * bezel, band edge) flips to the previous/next page, wrapping, but only
         * if nothing above claimed it. The zone is 6 px outside the tab row and
         * follows the zoom. */
        f32 l0, r4, t0, b0;
        (void) t;
        (void) r;
        portWatchTabBox(0, &l0, &t0, &r4, &b0);
        portWatchTabBox(WATCH_NUMBER_SCREENS - 1, &l, &t, &r4, &b);
        if (mx < l0 - 6.0f || mx > r4 + 6.0f)
        {
            s32 page = (s32) watch_screen_index + ((mx < l0) ? -1 : 1);
            if (page < 0) page = WATCH_NUMBER_SCREENS - 1;
            if (page >= WATCH_NUMBER_SCREENS) page = 0;
            portWatchGotoPage(page);
            sPortWatchAteClick = 1;
        }
    }
}

/* end of draw_watch_current_page (menu open): crosshair + GE_WATCHMOUSEDBG boxes */
Gfx *portWatchMouseDraw(Gfx *gdl)
{
    s32 x = (s32) sPortWatchMouseX;
    s32 y = (s32) sPortWatchMouseY;
    s32 i;
    f32 l, t, r, b;

    if (!sPortWatchArmed)
    {
        return gdl;
    }
    if (portWatchDbg())
    {
        static u32 calls;
        gdl = microcode_constructor(gdl);
        for (i = 0; i < WATCH_NUMBER_SCREENS; i++)
        {
            portWatchTabBox(i, &l, &t, &r, &b);
            gdl = microcode_constructor_related_to_menus(gdl, (s32) l, (s32) t, (s32) r, (s32) b, 0xFF000060);
            if ((calls % 120) == 0)
            {
                fprintf(stderr, "ge: watchmouse: tab %d box %.1f,%.1f - %.1f,%.1f (page %d fovy %.2f)\n", i, l, t, r, b, (int) watch_screen_index, g_CurrentPlayer->zoominfovy);
            }
        }
        { /* the 2D row boxes of the current page */
            s32 lh = j_text_trigger ? 14 : 12;
            if (watch_screen_index == WATCH_INDEX_INVENTORY)
            {
                for (i = 0; i < 5; i++)
                {
                    gdl = microcode_constructor_related_to_menus(gdl, 0x4B, 0x8C + lh * i, g_portWatchInvTextWidth + 0x52, 0x8C + lh * (i + 1) - 1, (i & 1) ? 0xFFFF0040 : 0x00FFFF40);
                }
            }
            else if (watch_screen_index == WATCH_INDEX_GAME_OPTIONS)
            {
                gdl = microcode_constructor_related_to_menus(gdl, XOFFSET_1 - 8, YOFFSET_8 - PORT_WATCH_ROW_ABOVE, 300, YOFFSET_8 + PORT_WATCH_ROW_BELOW, 0xFFFF0040);
                gdl = microcode_constructor_related_to_menus(gdl, XOFFSET_1 - 8, YOFFSET_9 - PORT_WATCH_ROW_ABOVE, 300, YOFFSET_9 + PORT_WATCH_ROW_BELOW, 0x00FFFF40);
                for (i = 0; i < 8; i++)
                {
                    s32 y = YOFFSET_1 + YINC * i;
                    gdl = microcode_constructor_related_to_menus(gdl, XOFFSET_1 - 8, y - PORT_WATCH_ROW_ABOVE, 300, y + PORT_WATCH_ROW_BELOW, (i & 1) ? 0xFFFF0040 : 0x00FFFF40);
                }
                gdl = microcode_constructor_related_to_menus(gdl, 165, YOFFSET_1 - 6, 166, YOFFSET_1 + YINC * 8, 0xFFFFFFA0);
                gdl = microcode_constructor_related_to_menus(gdl, 202, YOFFSET_1 - 6, 203, YOFFSET_1 + YINC * 8, 0xFFFFFFA0);
                gdl = microcode_constructor_related_to_menus(gdl, 225, YOFFSET_1 - 6, 226, YOFFSET_1 + YINC * 8, 0xFFFF00A0);
                gdl = microcode_constructor_related_to_menus(gdl, 247, YOFFSET_1 - 6, 248, YOFFSET_1 + YINC * 8, 0xFFFFFFA0);
            }
            else if (watch_screen_index == WATCH_INDEX_CONTROL_OPTIONS)
            {
                gdl = microcode_constructor_related_to_menus(gdl, XOFFSET_1 - 8, PORTWATCH_STYLEROW_Y - PORT_WATCH_ROW_ABOVE, 300, PORTWATCH_STYLEROW_Y + PORT_WATCH_ROW_BELOW, 0xFFFF0040);
                gdl = microcode_constructor_related_to_menus(gdl, XOFFSET_1 - 8, PORTWATCH_CTLROW_Y - PORT_WATCH_ROW_ABOVE, 300, PORTWATCH_CTLROW_Y + PORT_WATCH_ROW_BELOW, 0x00FFFF40);
            }
        }
        for (i = 0; i < 2; i++)
        {
            portWatchSliderBox(i, &l, &t, &r, &b);
            gdl = microcode_constructor_related_to_menus(gdl, (s32) l, (s32) t, (s32) r, (s32) b, 0x0000FF60);
            if ((calls % 120) == 0)
            {
                fprintf(stderr, "ge: watchmouse: slider %d box %.1f,%.1f - %.1f,%.1f\n", i, l, t, r, b);
            }
        }
        if ((calls % 120) == 0)
        {
            f32 *m = &g_portWatchHandMtx.m[0][0];
            f32 px0, py0;
            portWatchProjectFace(-299.0f, 310.0f, &px0, &py0);
            fprintf(stderr, "ge: watchmouse: hand [%g %g %g %g | %g %g %g %g | %g %g %g %g | %g %g %g %g] fovy %g asp %g scale %g pos %g cot %g pi %g proj(-299,310)=%g,%g\n",
                    m[0], m[1], m[2], m[3], m[4], m[5], m[6], m[7], m[8], m[9], m[10], m[11], m[12], m[13], m[14], m[15],
                    g_portWatchFovy, g_portWatchAspect, g_CurrentPlayer->watch_scale_destination, g_CurrentPlayer->pause_watch_position, cosf(g_portWatchFovy * (M_PI_F / 360.0f)) / sinf(g_portWatchFovy * (M_PI_F / 360.0f)), (f64) M_PI_F, (f64) px0, (f64) py0);
            fprintf(stderr, "ge: watchmouse: mouse %.1f,%.1f shown %d hover %d\n", sPortWatchMouseX, sPortWatchMouseY, sPortWatchCursorShown, g_portWatchHoverTab);
            fflush(stderr);
        }
        calls++;
    }
    if (!sPortWatchCursorShown && !portWatchDbg())
    {
        return gdl; /* no mouse activity yet, or the pad/keyboard took over */
    }
    { /* Draw the main-menu crosshair sprite (frontDrawCursor) at the same size
       * and alpha. Call microcode_constructor first, because the page's last 3D
       * draw may have left a z-buffered pipe that culls a texrect. */
        f32 xypos[2];
        f32 halfedxy[2];
        gdl = microcode_constructor(gdl);
        texSelect(&gdl, crosshairimage, 4, 0, 0);
        xypos[0] = (f32) x;
        xypos[1] = (f32) y;
        /* Quarter size: half the frontend cursor's extents each way, so the 32
         * px sprite draws as a 16 px cross on the watch face. The whole texture
         * is still mapped, not cropped. */
        halfedxy[0] = crosshairimage->width * 0.25f;
        halfedxy[1] = crosshairimage->height * 0.25f;
        /* CROSSHAIR COLOUR (midas.ini crosshair_color): same sprite, same setting */
        portDisplayCrosshairImage(&gdl, xypos, halfedxy, crosshairimage->width, crosshairimage->height,
                                  220, (crosshairimage->level > 0));
    }
    return gdl;
}
#endif /* GE_VIDEO */
