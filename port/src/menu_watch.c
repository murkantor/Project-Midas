/* The port's watch pages: rows, value columns, drop-downs, the device row,
 * navigation. Moved out of src/game/options.c. */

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

#include <stdio.h>   /* the GE_WATCHNAVDBG line; GE_VIDEO builds already have it */
/*
 * PORT WATCH PAGES
 *
 * The Game Options tab used to be two volume sliders and Rare's eight
 * per-player toggles. It is now two volume sliders and eight port rows, two of
 * which open sub-pages (Display, Gameplay) that reuse the same grid.
 * port/src/port_watchpages.c defines the rows; this block draws them and feeds
 * them input (see docs/port/menu-overhaul-spec.md).
 *
 * Everything follows the vanilla eight-row grid (YOFFSET_1 + YINC*i, i < 8) and
 * colour scheme, so the page still looks like GoldenEye. The one new idea is
 * that a row with more than three values draws one value between < > arrows
 * instead of laying every value across the line.
 */

/* which sub-page of the Game Options tab is showing */
s32 g_portWatchPage = PORTWATCH_GENERAL;

#define PORTWATCH_COL_VALUE_OFF 0x00800080
#define PORTWATCH_COL_VALUE_ON  WATCHCOL(0x00FF00B0)
#define PORTWATCH_COL_SELECTED  WATCHCOL(0xA0FFA0F0)
#define PORTWATCH_COL_LABEL     WATCHCOL(0xFF00B0)
#define PORTWATCH_COL_OUTLINE   0x7000A0
#define PORTWATCH_COL_BG        0x3000B0
/* the button plate: the same dark-green family as the vanilla label plate,
 * twice as strong, so "display options" reads as something you press */
#define PORTWATCH_COL_BUTTON    0x6000C0
/* the drop-down panel: 0xRRGGBBAA like every colour here (r is 0 - this face
 * is green). Dark and nearly opaque so the rows it covers do not read through
 * it, with a brighter edge so it looks like something that OPENED rather than
 * text floating on the face. */
#define PORTWATCH_COL_DROP_BG   0x00200AF0
#define PORTWATCH_COL_DROP_EDGE 0x009030F0
/* the band behind the value currently IN USE */
#define PORTWATCH_COL_DROP_LIVE 0x00501AF0
/* the more-above / more-below arrows */
#define PORTWATCH_COL_DROP_ARROW 0x00FF40FF

s32 portWatchRowsOnPage(void)
{
    return portWatchPageRows(g_portWatchPage);
}

/* Scrolling for port pages that don't fit the grid (mainly the Controller
 * page): the grid shows a PORTWATCH_VISROWS window that follows the highlight.
 * Reset on every page change, so a page always opens at its top. */
/* the scroll marks: WHITE, because the watch face behind them is dark */
#define PORTWATCH_SCROLLMARK_COL 0xFFFFFFFF
#define PORTWATCH_RULE_COL       0x00FF0070   /* the Controller page's rule: the label green, faint */
static s32 sPortWatchScroll;
/* the index the window last centred on, so the follow can tell a real
 * selection move from the same selection sitting still */
static s32 sPortWatchFollowIndex = -1;
/* Set when a tab or page is (re)entered, so the next rows-draw re-seeds the
 * clunk tracker instead of comparing against the previous visit. Sim thread
 * only (watch tick + DL build). */
static s32 sPortWatchHiliteReseed;
static s32 sPortWatchHoldUnbound;   /* the bind-row hold unbound: a held B's
                                     * release does not back out */

/** Where the first row is drawn and how many fit: General keeps Rare's YOFFSET_1
 * under the volume bars, other pages start at YOFFSET_8 and fit eleven rows.
 * Eleven rows put the last at y 187, just above the tab strip (~207), so
 * measure before raising it. */
s32 portWatchRowY0(void)
{
    return (g_portWatchPage == PORTWATCH_GENERAL) ? YOFFSET_1 : YOFFSET_8;
}

s32 portWatchRowSlots(void)
{
    return (g_portWatchPage == PORTWATCH_GENERAL) ? PORTWATCH_GENERAL_ROWS : PORTWATCH_VISROWS;
}

s32 portWatchVisibleRows(void)
{
    const s32 rows = portWatchRowsOnPage();
    const s32 slots = portWatchRowSlots();

    return (rows > slots) ? slots : rows;
}

s32 portWatchScrollOffset(void)
{
    return sPortWatchScroll;
}

/** The mouse wheel on a page longer than its window scrolls the view, and pulls
 * the highlight onto the nearest visible row when the view leaves it. That
 * keeps them in step so A never acts on a hidden row. */
s32 portWatchWheelScroll(s32 notches)
{
    const s32 rows = portWatchRowsOnPage();
    const s32 vis = portWatchVisibleRows();
    s32 max = rows - vis;

    if (notches == 0 || max <= 0)
    {
        return 0;   /* nothing hidden: leave the wheel to whatever else wants it */
    }
    sPortWatchScroll -= notches;   /* wheel up = earlier rows */
    if (sPortWatchScroll > max)
    {
        sPortWatchScroll = max;
    }
    if (sPortWatchScroll < 0)
    {
        sPortWatchScroll = 0;
    }
    {   /* the highlight comes along onto the nearest visible row, so A,
         * Enter and Delete never act on a row scrolled out of sight. Marked as
         * followed, or portWatchScrollFollow would snap the view back to it. */
        const s32 row = (s32) game_options_index - PORTWATCH_ROW_BASE;

        if (row >= 0 && (row < sPortWatchScroll || row >= sPortWatchScroll + vis))
        {
            game_options_index = PORTWATCH_ROW_BASE + ((row < sPortWatchScroll) ? sPortWatchScroll : sPortWatchScroll + vis - 1);
            sPortWatchFollowIndex = (s32) game_options_index;
        }
    }
    return 1;
}

/** Keep the highlighted row inside the window, and the window inside the page. */
void portWatchScrollFollow(void)
{
    const s32 rows = portWatchRowsOnPage();
    const s32 vis = portWatchVisibleRows();
    const s32 row = (s32) game_options_index - PORTWATCH_ROW_BASE;
    s32 max = rows - vis;

    if (max < 0)
    {
        max = 0;
    }
    /* Only re-centre when the selection actually moved, since this runs every
     * frame and would otherwise undo every wheel scroll. Keyboard and pad
     * navigation change the index, so they still pull the window along. */
    if (row >= 0 && (s32) game_options_index != sPortWatchFollowIndex)
    {
        /* Keep two rows of margin either side of the highlight (like
         * PORTWATCH_DROP_MARGIN), so on long pages the view scrolls before the
         * highlight reaches the edge. Not for a pointer-placed highlight, which
         * would make the page scroll under the mouse in a loop. */
        const s32 margin = sPortWatchIndexByMouse ? 0 : (vis > 4) ? 2 : (vis - 1) / 2;

        sPortWatchFollowIndex = (s32) game_options_index;
        if (row - margin < sPortWatchScroll)
        {
            sPortWatchScroll = row - margin;
        }
        else if (row + margin >= sPortWatchScroll + vis)
        {
            sPortWatchScroll = row + margin - vis + 1;
        }
    }
    sPortWatchIndexByMouse = 0;
    if (sPortWatchScroll > max)
    {
        sPortWatchScroll = max;
    }
    if (sPortWatchScroll < 0)
    {
        sPortWatchScroll = 0;
    }
}

/** Highest game_options_index on this page, exclusive. */
s32 portWatchIndexLimit(void)
{
    return PORTWATCH_ROW_BASE + portWatchRowsOnPage();
}

/** Lowest focusable index: the sliders exist on General only. */
s32 portWatchIndexFirst(void)
{
    return (g_portWatchPage == PORTWATCH_GENERAL) ? GAME_OPTIONS_INDEX_MUSIC : PORTWATCH_ROW_BASE;
}

/** The row the highlight is on, or -1 when it is on a volume slider. */
s32 portWatchCurrentRow(void)
{
    s32 row = (s32) game_options_index - PORTWATCH_ROW_BASE;

    return (row >= 0 && row < portWatchRowsOnPage()) ? row : -1;
}

/**
 * Go to a page. The highlight lands on the first row, never on a slider that
 * the sub-page does not draw, and nothing stays "selected" across the move.
 */
/* Back remembers where you were: a page's highlight and scroll are saved when
 * entering a sub-page and restored when backing out. Going deeper starts at the
 * top; closing the watch or leaving the tab forgets (-1 = none). */
static s32 sPortWatchPageRow[PORTWATCH_PAGES];
static s32 sPortWatchPageScroll[PORTWATCH_PAGES];
static s32 sPortWatchPageRowInit;

static void portWatchPageMemoryClear(void)
{
    s32 i;

    for (i = 0; i < PORTWATCH_PAGES; i++)
    {
        sPortWatchPageRow[i] = -1;
        sPortWatchPageScroll[i] = 0;
    }
    sPortWatchPageRowInit = 1;
}

void portWatchGotoSubPage(s32 page)
{
    const s32 from = g_portWatchPage;
    s32 back;

    if (!sPortWatchPageRowInit)
    {
        portWatchPageMemoryClear();
    }
    portInputAssignCancel();
    portWatchResCancel();
    portWatchDeferCancel();
    portWatchDropCloseNow();
    portWatchBindCaptureCancel();
    (void) portVideoDeleteEdge(); /* a Delete pressed before this page showed is not for its rows */
    if (page < 0 || page >= PORTWATCH_PAGES)
    {
        page = PORTWATCH_GENERAL;
    }
    back = (from >= 0 && from < PORTWATCH_PAGES && from != page && portWatchParentPage(from) == page);
    if (from >= 0 && from < PORTWATCH_PAGES && !back)
    {   /* going deeper: keep this page's place for the way back */
        sPortWatchPageRow[from] = (s32) game_options_index;
        sPortWatchPageScroll[from] = sPortWatchScroll;
    }
    g_portWatchPage = page;
    game_options_index = PORTWATCH_ROW_BASE;
    sPortWatchScroll = 0;
    reset_watch_item_is_actively_selected();
    portWatchPageEntered(page);   /* VIDEO: classic mode's forced rows, if they drifted */
    if (back && sPortWatchPageRow[page] >= PORTWATCH_ROW_BASE)
    {   /* backing out: the row it was left from, if the page still has it */
        const s32 r = sPortWatchPageRow[page] - PORTWATCH_ROW_BASE;

        if (r < portWatchRowsOnPage())
        {
            game_options_index = sPortWatchPageRow[page];
            sPortWatchScroll = sPortWatchPageScroll[page];
        }
        sPortWatchPageRow[page] = -1;
    }
    sndPlaySfx(g_musicSfxBufferPtr, OPTION_CHOOSE_SFX, NULL);
}

/**
 * Called whenever the watch leaves this tab (or closes): a sub-page must
 * never be what greets the player next time, and the highlight must be
 * somewhere the page actually draws.
 */
void portWatchResetPage(void)
{
    portInputAssignCancel();
    portWatchResCancel();
    portWatchDeferCancel();
    portWatchDropCloseNow();
    portWatchBindCaptureCancel();
    (void) portVideoDeleteEdge(); /* a Delete pressed before this page showed is not for its rows */
    g_portWatchPage = PORTWATCH_GENERAL;
    sPortWatchScroll = 0;
    sPortWatchHiliteReseed = 1;
    portWatchPageMemoryClear();   /* a new visit starts at the top of every page */
}

/** A / Z on a button row acts instead of toggling "selected". 1 = handled. */
/** A back press (B, the Back/watch_objectives bind, or Escape) while a drop-down
 * or key capture is open; returns 1 if consumed so the caller (e.g. bondview2.c
 * closing the watch) ignores it. Nothing is applied: the list only writes via
 * portWatchDropChoose, so the old value stays live. */
s32 portWatchModalBack(void)
{
    if (portWatchDropIsOpen())
    {
        portWatchDropClose();
        sndPlaySfx(g_musicSfxBufferPtr, CAMERA_BEEP1_SFX, NULL);
        return 1;
    }
    if (portWatchBindCaptureActive())
    {
        portWatchBindCaptureCancel();
        sndPlaySfx(g_musicSfxBufferPtr, CAMERA_BEEP1_SFX, NULL);
        return 1;
    }
    if (portInputAssignActive())
    {   /* "press a button" is modal the same way: Escape cancelled it in
         * input_pc.c AND closed the whole watch */
        portInputAssignCancel();
        sndPlaySfx(g_musicSfxBufferPtr, CAMERA_BEEP1_SFX, NULL);
        return 1;
    }
    return 0;
}

s32 portWatchActivateRow(void)
{
    s32 row = portWatchCurrentRow();
    s32 kind;

    if (row < 0)
    {
        return 0;
    }
    kind = portWatchRowKind(g_portWatchPage, row);
    if (kind == PWROW_DEVICE)
    {
        portWatchAssignBegin();   /* "press a button" - see portWatchAssignTick */
        return 1;
    }
    if (kind == PWROW_BIND)
    {
        /* Arm the key capture. Returns 0 for a PAD bind, which this
         * cannot capture yet - the vanilla Z|A toggle then runs and the row
         * behaves as it did before, rather than arming something that will
         * never fire. */
        if (portWatchBindCaptureActive())
        {
            portWatchBindCaptureCancel();   /* a second press backs out */
            sndPlaySfx(g_musicSfxBufferPtr, CAMERA_BEEP1_SFX, NULL);   /* a cancel sounds like one */
            return 1;
        }
        if (portWatchBindCaptureBegin(g_portWatchPage, row))
        {
            sndPlaySfx(g_musicSfxBufferPtr, OPTION_CHOOSE_SFX, NULL);
            return 1;
        }
        return 0;
    }
    if (portWatchDropIsOpen())
    {
        /* the list is the edit mode: A / Z on it is the CONFIRM. Returns 1 so
         * the vanilla Z|A toggle never runs - the row must not also drop into
         * the old arrows mode underneath. */
        portWatchDropChoose();
        reset_watch_item_is_actively_selected();
        sndPlaySfx(g_musicSfxBufferPtr, OPTION_CHOOSE_SFX, NULL);
        return 1;
    }
    if (portWatchRowLocked(g_portWatchPage, row))
    {
        return 1;   /* greyed by Classic Mode - A is swallowed silently, no beep and no edit mode */
    }
    if (portWatchRowDropdown(g_portWatchPage, row))
    {
        /* Opening the list plays the beep, like pressing A on vsync.
         * watch_play_beep_sound is skipped for this row because we return 1, so
         * play it here. */
        portWatchDropOpen(g_portWatchPage, row);
        portWatchDropAnchor(row);
        sndPlaySfx(g_musicSfxBufferPtr, CAMERA_BEEP1_SFX, NULL);
        return 1;
    }
    if (portWatchRowDeferred(g_portWatchPage, row))
    {
        /* exactly the resolution row's contract, for an ordinary ini row
         * (display mode). Returns 0 so the vanilla Z|A toggle still runs and
         * the row comes in and out of edit mode with it. */
        if (watch_item_is_actively_selected)
        {
            portWatchDeferCommit();
        }
        else
        {
            portWatchDeferBegin(g_portWatchPage, row);
        }
        return 0;
    }
    if (kind == PWROW_RESOLUTION)
    {
        /* A / Z is the Accept. Entering the row seeds the candidate, leaving
         * it applies - and this deliberately returns 0 so the vanilla toggle
         * still runs and the row comes out of edit mode. */
        if (watch_item_is_actively_selected)
        {
            portWatchResCommit();
        }
        else
        {
            portWatchResBegin();
        }
        return 0;
    }
    if (kind == PWROW_SUBSCREEN)
    {
        portWatchGotoSubPage(portWatchRowSubPage(g_portWatchPage, row));
        return 1;
    }
    if (kind == PWROW_ACTION)
    {   /* Reset to Default: arm, then do (port_watchpages.c) */
        portWatchRowAction(g_portWatchPage, row);
        sndPlaySfx(g_musicSfxBufferPtr, OPTION_CHOOSE_SFX, NULL);
        return 1;
    }
    if (kind == PWROW_BACK)
    {
        portWatchGotoSubPage(portWatchParentPage(g_portWatchPage));
        return 1;
    }
    return 0;
}

/** Step the highlighted row, with the vanilla click and stick-latch. */
void portWatchStepRow(s32 row, s32 dir)
{
    if (row < 0 || dir == 0)
    {
        return;
    }
    if (portWatchRowLocked(g_portWatchPage, row))
    {
        return;   /* the step is refused, so no click */
    }
    portWatchRowStep(g_portWatchPage, row, dir);
    set_controlstick_lr_disabled();
    sndPlaySfx(g_musicSfxBufferPtr, OPTION_CHOOSE_SFX, NULL);
}

/**
 * Left / right on a selected row. Mirrors game_option_toggle_input exactly -
 * same buttons, same stick edge predicates, same "only while selected" gate -
 * so a port row and a Rare row feel identical.
 */
static void portWatchRowInput(s32 row)
{
    s32 dir = 0;

    if (!watch_item_is_actively_selected)
    {
        return;
    }
    if (joyGetButtonsPressedThisFrame(PLAYER_1, L_CBUTTONS | L_TRIG | L_JPAD) || sub_GAME_7F0A4FB0())
    {
        dir = -1;
    }
    else if (joyGetButtonsPressedThisFrame(PLAYER_1, R_CBUTTONS | R_TRIG | R_JPAD) || sub_GAME_7F0A4FEC())
    {
        dir = 1;
    }
    portWatchStepRow(row, dir);
}

/** One value of a row, centred on x (a vanilla column). Not draw_options_labels,
 * whose clip box is too tight and drops descender glyphs like Q entirely, which
 * matters for the bind list's key names. */
static Gfx *portWatchDrawValueAt(Gfx *gdl, s32 x, s32 y, const char *text, u32 colour)
{
    s32 h = 0;
    s32 w = 0;
    s32 tx;
    s32 ty = y;

    if (text == NULL || text[0] == '\0')
    {
        return gdl;
    }
    textMeasure(&h, &w, (char *) text, ptrFontBankGothicChars, ptrFontBankGothic, 10);
    tx = x - w / 2;

    if (g_WatchBackgroundGreen < 0xe0)
    {
        /* the watch's fuzzy-static effect, as draw_options_labels does it */
        gDPSetRenderMode(gdl++, G_RM_AA_PCL_SURF, G_RM_AA_PCL_SURF2);
    }
    else
    {
        gDPSetRenderMode(gdl++, G_RM_AA_XLU_SURF, G_RM_AA_XLU_SURF2);
    }
    return textRender(gdl, &tx, &ty, (char *) text, ptrFontBankGothicChars, ptrFontBankGothic,
                      colour, w, h + 8, 0, 10);
}

static s32 portWatchTextWidth(const char *text)
{
    s32 h = 0;
    s32 w = 0;

    textMeasure(&h, &w, (char *) text, ptrFontBankGothicChars, ptrFontBankGothic, 10);
    return w;
}

/* the face's usable width from XOFFSET_1 ("press a button" on the Input line ends near x 272) */
#define PORTWATCH_HINT_MAXW 204

/** text as is when it fits in maxw, else cut at a character with "..." on (a static copy) */
static char *portWatchFitText(const char *text, s32 maxw)
{
    static char out[64];
    s32 n;

    if (portWatchTextWidth(text) <= maxw)
    {
        return (char *) text;
    }
    for (n = (s32) strlen(text); n > 0; n--)
    {
        if (text[n - 1] == '\n')
        {
            continue;
        }
        snprintf(out, sizeof(out), "%.*s...\n", (int) ((n < (s32) sizeof(out) - 5) ? n : (s32) sizeof(out) - 5), text);
        if (portWatchTextWidth(out) <= maxw)
        {
            return out;
        }
    }
    return (char *) text;
}

/** Checks whether laying every value across the line fits; Rare sized the
 * columns for short words, and port values like "nintendo 64 2x" overlapped.
 * Measures rather than relying on short words, falling back to one value with
 * arrows. */
/** Lays out a row's value columns, returning how many were placed (0 = use one
 * value with arrows) and their centres in x[]; columns slide right for long
 * labels, and two-value rows may close up. The drawer and mouse hit test both
 * call this, so they always agree. */
static s32 portWatchValueColumns(s32 page, s32 row, s32 count, s32 *x)
{
    const s32 rightedge = PORT_WATCH_ROW_RIGHT;
    const s32 mingap = (count == 2) ? 6 : 4;
    const char *label;
    s32 leftedge;
    s32 w[3];
    s32 shift;
    s32 i;

    if (count < 2 || count > 3)
    {
        return 0;
    }
    label = portWatchRowLabel(page, row);
    if (label == NULL)
    {
        s32 playeropt = portWatchRowPlayerOption(page, row);
        label = (playeropt >= 0) ? (const char *) langGet(game_options_entries[playeropt].text[0]) : "";
    }
    leftedge = XOFFSET_1 + portWatchTextWidth(label) + 8;

    x[0] = (count == 3) ? PORTWATCH_VAL3_X1 : PORTWATCH_VAL2_X1;
    x[1] = (count == 3) ? PORTWATCH_VAL3_X2 : PORTWATCH_VAL2_X2;
    x[2] = PORTWATCH_VAL3_X3;
    for (i = 0; i < count; i++)
    {
        w[i] = portWatchTextWidth(portWatchRowValueTextAt(page, row, i));
    }

    /* slide the whole group right until the label is clear... */
    shift = leftedge - (x[0] - w[0] / 2);
    if (shift < 0)
    {
        shift = 0;
    }
    /* ...but never past the right edge; give back whatever does not fit */
    {
        s32 over = (x[count - 1] + shift + w[count - 1] / 2) - rightedge;
        if (over > 0)
        {
            shift -= over;
            if (shift < 0)
            {
                shift = 0;
            }
        }
    }
    for (i = 0; i < count; i++)
    {
        x[i] += shift;
    }

    /* still overlapping the label? a two-value row may close its own gap
     * before giving up, since both words are short */
    if (x[0] - w[0] / 2 < leftedge && count == 2)
    {
        s32 room = (x[1] - w[1] / 2) - (x[0] + w[0] / 2) - mingap;
        s32 pull = leftedge - (x[0] - w[0] / 2);

        if (pull > room)
        {
            pull = room;
        }
        if (pull > 0)
        {
            x[0] += pull;
        }
    }

    if (x[0] - w[0] / 2 < leftedge || x[count - 1] + w[count - 1] / 2 > rightedge)
    {
        return 0;
    }
    for (i = 1; i < count; i++)
    {
        if (x[i - 1] + w[i - 1] / 2 + mingap > x[i] - w[i] / 2)
        {
            return 0;
        }
    }
    return count;
}

static s32 portWatchValuesFit(s32 page, s32 row, s32 count)
{
    s32 x[3];

    return portWatchValueColumns(page, row, count, x) > 0;
}

/** A row opens a drop-down list instead of < > arrows exactly when its values
 * don't all fit across the line (portWatchValuesFit). To widen it to any row
 * with more than two values, drop that call. */
s32 portWatchRowDropdown(s32 page, s32 row)
{
    const s32 kind = portWatchRowKind(page, row);
    const s32 count = portWatchRowValueCount(page, row);

    if (count < 3)
    {
        return 0;
    }
    if (kind == PWROW_RESOLUTION || kind == PWROW_XHAIR || kind == PWROW_LAYOUT)
    {
        return 1;   /* 25 modes / 9 colours / long layout names: the list is the sane way to pick one */
    }
    if (kind != PWROW_OPT)
    {
        return 0;
    }
    return !portWatchValuesFit(page, row, count);
}

/* Drop-down geometry: the list hangs off its row, left edge under the first
 * value column, clamped to the face so a low row opens upward. portWatchDropBox
 * is the single source the input also reads. */
#define PORTWATCH_DROP_VIS   7      /* max visible entries: 7 * YINC = 105 px, inside the face */
#define PORTWATCH_DROP_PAD   4
/* The box stays between the topmost and bottommost option slots of the full
 * grid (portWatchRowSlots, not portWatchVisibleRows), so a long list can use
 * the whole face even on a short page. Derived from the row grid so it can't
 * drift from the layout. */
#define PORTWATCH_DROP_TOP   (portWatchRowY0())
#define PORTWATCH_DROP_BOT   (portWatchRowY0() + YINC * portWatchRowSlots())
/* the glass is an oval, so a panel may not use the full text width that a
 * single LINE of text can - it is tall and would run onto the bezel */
#define PORTWATCH_DROP_RIGHT 288

/** Parks the list's window at open so the entry in use lands on the row's own
 * line, scrolling (with "more above" arrows) when clamping the panel to the
 * face makes that impossible. Called once at open, like Perfect Dark's
 * menuitemDropdownInit; normal follow-the-highlight scrolling takes over after. */

void portWatchDropAnchor(s32 row)
{
    const s32 rowy = portWatchRowY0() + YINC * (row - portWatchScrollOffset());
    const s32 n = portWatchDropVisible();
    const s32 count = portWatchDropCount();
    const s32 livei = portWatchDropLiveIndex();
    const s32 live = (livei >= 0) ? livei : portWatchDropIndex();   /* off-grid: the nearest entry the open seeded */
    s32 top = rowy - YINC * live;
    s32 slot;

    if (n <= 0)
    {
        return;
    }
    if (top + n * YINC > PORTWATCH_DROP_BOT)
    {
        top = PORTWATCH_DROP_BOT - n * YINC;
    }
    if (top < PORTWATCH_DROP_TOP)
    {
        top = PORTWATCH_DROP_TOP;
    }
    slot = (rowy - top) / YINC;
    if (slot < 0) slot = 0;
    if (slot > n - 1) slot = n - 1;
    portWatchDropSetScroll((live - slot > count - n) ? count - n : live - slot);
    portWatchDropSetTop(top);   /* and it does not move again while it is open */
    /* settle the window through the SAME margin rule the navigation uses, so
     * the list does not jump a row the first time the highlight moves. On a
     * list short enough not to scroll this does nothing, which is why the
     * live entry still lands exactly on its row line there. */
    portWatchDropScrollFollow(n);
}

/** How many entries this list shows at once. */
s32 portWatchDropVisible(void)
{
    const s32 n = portWatchDropCount();

    return (n < PORTWATCH_DROP_VIS) ? n : PORTWATCH_DROP_VIS;
}

/**
 * Where the open list sits: x0/y0 of its first entry, and its width.
 * `rowy` is the screen y of the row the list belongs to.
 */
void portWatchDropBox(s32 rowy, s32 *x0, s32 *y0, s32 *w, s32 *vis)
{
    const s32 n = portWatchDropVisible();
    const s32 count = portWatchDropCount();
    s32 wid = 0;
    s32 i;
    s32 top;

    for (i = 0; i < count; i++)
    {
        const s32 tw = portWatchTextWidth(portWatchDropTextAt(i));
        if (tw > wid)
        {
            wid = tw;
        }
    }
    wid += PORTWATCH_DROP_PAD * 2;
    if (count > n)
    {
        wid += 8;   /* a gutter for the more-above / more-below arrows, so they
                     * never sit on top of a value (they did at first) */
    }

    /* The panel's top is fixed once by portWatchDropAnchor when the list opens,
     * so the box doesn't slide around as the list scrolls. `rowy` is only a
     * fallback for a list that was never anchored. */
    top = portWatchDropTop();
    if (top <= 0)
    {
        top = rowy;
    }
    if (top + n * YINC > PORTWATCH_DROP_BOT)
    {
        top = PORTWATCH_DROP_BOT - n * YINC;
    }
    if (top < PORTWATCH_DROP_TOP)
    {
        top = PORTWATCH_DROP_TOP;
    }

    /* Centred on the value column, where the single value it replaces was
     * drawn. Not right-aligned to PORT_WATCH_ROW_RIGHT, because the watch glass
     * is an oval and that would put the panel over the bezel. */
    *x0 = PORTWATCH_VAL3_X2 - wid / 2;
    if (*x0 + wid > PORTWATCH_DROP_RIGHT)
    {
        *x0 = PORTWATCH_DROP_RIGHT - wid;
    }
    if (*x0 < XOFFSET_1)
    {
        *x0 = XOFFSET_1;   /* a list wider than the face starts at the label */
    }
    *y0 = top;
    *w = wid;
    *vis = n;
}

/**
 * Which value column a click at `mx` landed on, or -1 if this row is not
 * drawn as columns. Splits on the MIDPOINTS of the columns the drawer
 * actually used, so a row whose columns slid right is still clickable.
 */
s32 portWatchValueColumnHit(s32 page, s32 row, s32 count, f32 mx)
{
    s32 col[3];
    s32 cols = portWatchValueColumns(page, row, count, col);
    s32 i;

    if (cols <= 0)
    {
        return -1;
    }
    for (i = 0; i < cols - 1; i++)
    {
        if (mx < (f32) ((col[i] + col[i + 1]) / 2))
        {
            return i;
        }
    }
    return cols - 1;
}

/** Where a row's value half starts, for the mouse: Rare's rows split at x 165,
 * while port rows split halfway into the gap before their (possibly slid-right)
 * columns. Otherwise a click on the end of a long label would hit a value
 * column instead of focusing the row. */
f32 portWatchValueSplitX(s32 page, s32 row)
{
    const char *label = portWatchRowLabel(page, row);
    s32 x;

    if (label == NULL)
    {
        return 165.0f;   /* PWROW_PLAYEROPT: Rare's fixed columns */
    }
    x = XOFFSET_1 + portWatchTextWidth(label) + 4;
    return (f32) ((x > 165) ? x : 165);
}

/** Draws the value half of a row (state 0 = plain, 1 = highlighted, 2 =
 * highlighted and selected). Rows with two or three values show every value
 * with the live one lit; wider or ranged rows show the live value alone between
 * arrows. */
static Gfx *portWatchDrawRowValue(Gfx *gdl, s32 y, s32 row, s32 state)
{
    const s32 page = g_portWatchPage;
    const s32 kind = portWatchRowKind(page, row);
    const s32 count = portWatchRowValueCount(page, row);
    const s32 live = portWatchRowValueIndex(page, row);
    const u32 activeColour = (state == 2) ? PORTWATCH_COL_SELECTED : PORTWATCH_COL_VALUE_ON;

    if (kind == PWROW_SUBSCREEN || PWROW_BACK == kind || kind == PWROW_ACTION)
    {
        return gdl; /* buttons carry no value; the label is the whole row */
    }

    {
        s32 col[3];
        s32 cols = portWatchValueColumns(page, row, count, col);
        s32 i;

        for (i = 0; i < cols; i++)
        {
            const u32 colour = (i == live) ? activeColour : PORTWATCH_COL_VALUE_OFF;

            gdl = portWatchDrawValueAt(gdl, col[i], y, portWatchRowValueTextAt(page, row, i), colour);
        }
        if (cols > 0)
        {
            return gdl;
        }
    }

    /* one value, centred on the middle column, with arrows hugging it while
     * the row is selected so it is obvious that left/right does something */
    {
        const char *text = (count >= 2 && live >= 0) ? portWatchRowValueTextAt(page, row, live)
                                                     : portWatchRowValueText(page, row);
        const s32 half = portWatchTextWidth(text) / 2;

        gdl = portWatchDrawValueAt(gdl, PORTWATCH_VAL3_X2, y, text, activeColour);
        if (state == 2)
        {
            /* NOT the dim value colour: it is the same green as the watch
             * face and the arrows simply vanished into it */
            /* TRAP: the trailing newline is load-bearing, because textMeasure
             * only counts height on '\n' and a zero-height clip box makes the
             * glyph vanish. The colour matters too, since the dim value green
             * matches the watch face and hid the arrows. */
            gdl = portWatchDrawValueAt(gdl, PORTWATCH_VAL3_X2 - half - 8, y, "<\n", PORTWATCH_COL_VALUE_ON);
            gdl = portWatchDrawValueAt(gdl, PORTWATCH_VAL3_X2 + half + 8, y, ">\n", PORTWATCH_COL_VALUE_ON);
        }
    }
    return gdl;
}

/**
 * The eight rows of the current page. Replaces the vanilla draw_toggle_options
 * body; a PWROW_PLAYEROPT row is handed straight back to Rare's own drawer,
 * which also carries that row's input, so auto-aim and sight-on-screen behave
 * exactly as they always did wherever they now live.
 */
/** Plays the clunk (OPTION_CHOOSE_SFX) when the highlight lands somewhere new,
 * tracked in one place so no movement path is missed or double-fired.
 * Deliberately silent on page changes and list open/close, which have their own
 * sounds. */
static void portWatchHighlightSound(void)
{
    static s32 lastIndex = -1;
    static s32 lastEntry = -1;
    static s32 lastOpen = -1;
    static s32 lastPage = -1;
    const s32 index = (s32) game_options_index;
    const s32 open = portWatchDropIsOpen() ? 1 : 0;
    const s32 entry = open ? portWatchDropIndex() : -1;
    const s32 page = g_portWatchPage;

    if (sPortWatchHiliteReseed)
    { /* first rows-draw since the tab/page was (re)entered: the statics hold
       * the last visit, not last frame. Seed silently. */
        sPortWatchHiliteReseed = 0;
        lastIndex = -1;
    }
    if (lastIndex >= 0 && lastPage == page && lastOpen == open
        && !check_watch_page_transistion_running()   /* a tab change has its own */
        && (index != lastIndex || entry != lastEntry))
    {
        /* Silent by request: no click when the highlight moves. The tracker
         * stays for its debug line. */
#ifdef GE_VIDEO /* portWatchDbg lives in the watch-mouse block */
        if (portWatchDbg())
        {
            fprintf(stderr, "ge: watchclunk: row %d->%d entry %d->%d\n",
                    (int) lastIndex, (int) index, (int) lastEntry, (int) entry);
        }
#endif
    }
    lastIndex = index;
    lastEntry = entry;
    lastOpen = open;
    lastPage = page;
}

Gfx *portWatchDrawRows(Gfx *gdl)
{
    portWatchHighlightSound();
    /* GE_WATCHPAGE debug harness: re-assert the forced page at draw time too,
     * because the "selected" flag doesn't survive from tick to draw in a
     * GE_NOINPUT run. One cached env lookup per frame. */
    sPortWatchHarnessDraw = 1;
    portWatchHarnessTick();
    sPortWatchHarnessDraw = 0;
#ifdef GE_VIDEO /* the slider helpers live in the watch-mouse block */
    if (portWatchDbg())
    { /* GE_WATCHMOUSEDBG: the volume bars' drag geometry, once. bbox = what
       * portWatchSliderBox's four projected corners span, track = the two ends
       * of the midline the fill edge actually travels along. */
        static s32 once;
        if (!once && g_portWatchPage == PORTWATCH_GENERAL)
        {
            s32 i;
            once = 1;
            for (i = 0; i < 2; i++)
            {
                f32 bl, bt, br, bb, tx0, tx1;
                portWatchSliderBox(i, &bl, &bt, &br, &bb);
                portWatchSliderTrack(i, &tx0, &tx1);
                fprintf(stderr, "ge: watchbar %d: bbox %.2f..%.2f (w %.2f)  track %.2f..%.2f (w %.2f)  left err %+.2f px  right err %+.2f px\n",
                        (int) i, bl, br, br - bl, tx0, tx1, tx1 - tx0, tx0 - bl, tx1 - br);
            }
            { /* where the drawn fade band lands against the crosshair for a
               * click at t along the bar. This is the gate on portWatchBarFill:
               * the band must STRADDLE the cursor, not sit right of it. */
                f32 tx0, tx1, ppu;
                s32 k;
                portWatchSliderTrack(0, &tx0, &tx1);
                ppu = (tx1 - tx0) / PORTWATCH_BAR_W;
                for (k = 1; k <= 3; k++)
                {
                    const f32 t = 0.25f * (f32) k;
                    const f32 cur = tx0 + t * (tx1 - tx0);   /* the crosshair */
                    const f32 f = portWatchBarFill(t);
                    const f32 tw = 30.0f * (1.2f - f);
                    const f32 cen = tx0 + ((PORTWATCH_BAR_W + tw) * f) * ppu;

                    fprintf(stderr, "ge: watchbar fill t=%.2f: f=%.4f band %.2f..%.2f (%.2f px left of the cursor, %.2f right) centre err %+.2f px\n",
                            (double) t, (double) f,
                            (double) (cen - tw * ppu), (double) (cen + tw * ppu),
                            (double) (cur - (cen - tw * ppu)), (double) ((cen + tw * ppu) - cur),
                            (double) (cen - cur));
                }
            }
        }
    }
#endif
    {
    const s32 page = g_portWatchPage;
    const s32 vis = portWatchVisibleRows();
    s32 v;
    s32 y = portWatchRowY0();

    portWatchScrollFollow();
    gdl = microcode_constructor(gdl);

    for (v = 0; v < vis; v++, y += YINC)
    {
        const s32 i = sPortWatchScroll + v;
        const s32 kind = portWatchRowKind(page, i);
        const s32 playeropt = portWatchRowPlayerOption(page, i);
        const char *label = portWatchRowLabel(page, i);
        const s32 selected = ((s32) game_options_index - PORTWATCH_ROW_BASE) == i;
        const s32 state = selected ? (watch_item_is_actively_selected ? 2 : 1) : 0;
        const s32 button = (kind == PWROW_SUBSCREEN || kind == PWROW_BACK || kind == PWROW_ACTION);
        char *text;

        if (kind == PWROW_PLAYEROPT)
        {
            /* Rare's row, Rare's drawer: label, values AND the left/right
             * handling (draw_toggle_option_values calls game_option_toggle_input
             * for the selected row). Do not reimplement it here. */
            if (state == 2)
            {
                gdl = draw_toggle_option_values(
                    draw_options_labels(gdl, XOFFSET_1, y, (char *) langGet(game_options_entries[playeropt].text[0]),
                                        -1, 1, PORTWATCH_COL_OUTLINE, 0, 0, PORTWATCH_COL_BG, 0),
                    y, playeropt, 2);
            }
            else
            {
                gdl = draw_toggle_option_values(
                    draw_options_labels(gdl, XOFFSET_1, y, (char *) langGet(game_options_entries[playeropt].text[0]),
                                        (state == 1) ? PORTWATCH_COL_SELECTED : PORTWATCH_COL_LABEL,
                                        0, -1, 0, 0, PORTWATCH_COL_BG, 0),
                    y, playeropt, state);
            }
            continue;
        }

        text = (char *) ((label != NULL) ? label : "?\n");
        if (kind == PWROW_HINT)
        {   /* a hint wider than the face is cut with "..." (the device name
             * under Input) */
            text = portWatchFitText(text, PORTWATCH_HINT_MAXW);
        }

        if (button)
        {
            /* Draws these rows as visible buttons (a filled plate behind the
             * label), left-aligned with every other row's label. */
            gdl = draw_options_labels(gdl, XOFFSET_1, y, text,
                                      (state == 0) ? PORTWATCH_COL_LABEL : PORTWATCH_COL_SELECTED,
                                      (state == 2), PORTWATCH_COL_OUTLINE, 0, 1, PORTWATCH_COL_BUTTON, 0);
            continue;
        }

        if (!portWatchRowAvailable(page, i))
        {
            /* no renderer linked for this key: show it, dimmed, rather than
             * leaving a hole in the grid */
            gdl = draw_options_labels(gdl, XOFFSET_1, y, text, PORTWATCH_COL_VALUE_OFF, 0, -1, 0, 0,
                                      PORTWATCH_COL_BG, 0);
            gdl = portWatchDrawValueAt(gdl, PORTWATCH_VAL3_X2, y, "n/a\n", PORTWATCH_COL_VALUE_OFF);
            continue;
        }

        if (portWatchRowLocked(page, i))
        {
            /* Classic mode owns this row: show its forced value dimmed and take
             * no input (port_watchpages.c refuses the step, pick and list), but
             * still highlight the label so the cursor isn't lost. A press must
             * not leave the row selected, since nothing here would ever release
             * it. */
            if (state == 2)
            {
                reset_watch_item_is_actively_selected();
            }
            gdl = draw_options_labels(gdl, XOFFSET_1, y, text,
                                      (state != 0) ? PORTWATCH_COL_SELECTED : PORTWATCH_COL_VALUE_OFF,
                                      0, -1, 0, 0, PORTWATCH_COL_BG, 0);
            gdl = portWatchDrawValueAt(gdl, PORTWATCH_VAL3_X2, y, (char *) portWatchRowValueText(page, i),
                                       PORTWATCH_COL_VALUE_OFF);
            continue;
        }

        if (state == 2)
        {
            gdl = draw_options_labels(gdl, XOFFSET_1, y, text, -1, 1, PORTWATCH_COL_OUTLINE, 0, 0,
                                      PORTWATCH_COL_BG, 0);
            portWatchRowInput(i); /* where the vanilla drawer takes its input too */
        }
        else
        {
            gdl = draw_options_labels(gdl, XOFFSET_1, y, text,
                                      (state == 1) ? PORTWATCH_COL_SELECTED : PORTWATCH_COL_LABEL,
                                      0, -1, 0, 0, PORTWATCH_COL_BG, 0);
        }

        gdl = portWatchDrawRowValue(gdl, y, i, state);
    }

    if (page == PORTWATCH_CONTROLLER)
    {   /* Draws a hairline under the input device-name line (the hint after the
         * Input row), from the labels to the face's edge, like the folder's
         * Control sheet has between players. */
        s32 v;

        for (v = 0; v < vis; v++)
        {
            const s32 i = sPortWatchScroll + v;

            if (i > 0 && portWatchRowKind(page, i) == PWROW_HINT && portWatchRowKind(page, i - 1) == PWROW_DEVICE)
            {
                const s32 ry = portWatchRowY0() + YINC * v + YINC - 3;

                gdl = microcode_constructor_related_to_menus(gdl, XOFFSET_1 - 2, ry,
                        XOFFSET_1 + PORTWATCH_HINT_MAXW, ry + 1, PORTWATCH_RULE_COL);
            }
        }
    }
    if (page == PORTWATCH_GENERAL)
    {   /* A RULE BETWEEN RARE'S ROWS AND THE PORT'S PICKERS (below Screen,
         * above Gameplay): above the first sub-page button
         * that follows a player-option row */
        s32 v;

        for (v = 0; v < vis; v++)
        {
            const s32 i = sPortWatchScroll + v;

            if (i > 0 && portWatchRowKind(page, i) == PWROW_SUBSCREEN && portWatchRowKind(page, i - 1) == PWROW_PLAYEROPT)
            {
                const s32 ry = portWatchRowY0() + YINC * v - 3;

                gdl = microcode_constructor_related_to_menus(gdl, XOFFSET_1 - 2, ry,
                        XOFFSET_1 + PORTWATCH_HINT_MAXW, ry + 1, PORTWATCH_RULE_COL);
            }
        }
    }

    {   /* More above / more below markers: three stacked bars in the gutter
         * left of the labels, the same mark the frontend sheets use on scrolled
         * drop-downs. Drawn only when rows are hidden, so a page that fits
         * looks unchanged. */
        const s32 rows = portWatchRowsOnPage();
        const s32 ax = XOFFSET_1 - 9;
        s32 k;

        /* A bar is drawn from ax+k to ax+6-k, so k = 0 is the wide end: an up
         * arrow needs its wide end last, a down arrow first. White, because the
         * watch face is dark. */
        if (sPortWatchScroll > 0)
        {   /* MORE ABOVE: an arrow pointing UP, narrow end at the top */
            const s32 ay = portWatchRowY0() - PORT_WATCH_ROW_ABOVE;

            for (k = 0; k < 3; k++)
            {
                gdl = microcode_constructor_related_to_menus(gdl, ax + 2 - k, ay + k,
                        ax + 4 + k, ay + k + 1, PORTWATCH_SCROLLMARK_COL);
            }
        }
        if (sPortWatchScroll + vis < rows)
        {   /* MORE BELOW: an arrow pointing DOWN, wide end at the top */
            const s32 ay = portWatchRowY0() + YINC * (vis - 1) + PORT_WATCH_ROW_BELOW;

            for (k = 0; k < 3; k++)
            {
                gdl = microcode_constructor_related_to_menus(gdl, ax + k, ay + k,
                        ax + 6 - k, ay + k + 1, PORTWATCH_SCROLLMARK_COL);
            }
        }
    }

    /* the open list goes LAST so it sits over the rows it covers */
    if (portWatchDropIsVisible() && portWatchDropPage() == page)
    {
        const s32 slot = portWatchDropRow() - portWatchScrollOffset();

        if (slot >= 0 && slot < vis)
        {
            const s32 rowy = portWatchRowY0() + YINC * slot;
            const s32 live = portWatchDropLiveIndex();
            s32 x0, y0, w, n, e;

            const f32 aw = portWatchDropAnimW();
            const f32 ah = portWatchDropAnimH();
            s32 bx0, by0, bx1, by1, cx, cy;

            /* No portWatchDropScrollFollow here: the window may only move when
             * the highlight moves, never from the draw. The draw also runs
             * during mouse hover, and chasing the hovered entry causes the
             * turbo-scroll loop. */
            portWatchDropBox(rowy, &x0, &y0, &w, &n);

            /* CRT switch-on animation over the panel's full extent: a
             * horizontal line grows from the centre (aw), then opens vertically
             * (ah). Closing runs the same values back down. */
            bx0 = x0 - 2;
            bx1 = x0 + w + 2;
            by0 = y0 - PORT_WATCH_ROW_ABOVE - 2;
            by1 = y0 + n * YINC + 1;
            cx = (bx0 + bx1) / 2;
            cy = (by0 + by1) / 2;
            {
                const s32 halfw = (s32) (((f32) (bx1 - bx0) * 0.5f) * aw);
                s32 halfh = (s32) (((f32) (by1 - by0) * 0.5f) * ah);

                if (halfh < 1)
                {
                    halfh = 1;   /* the scan line itself, before it opens */
                }
                bx0 = cx - halfw;
                bx1 = cx + halfw;
                by0 = cy - halfh;
                by1 = cy + halfh;
            }
            if (bx1 - bx0 < 2)
            {
                return gdl;   /* nothing of it on screen yet */
            }

            /* a border drawn as a slightly larger rectangle behind the panel:
             * without it the list reads as text floating on the face rather
             * than as something that opened on top of it */
            gdl = microcode_constructor_related_to_menus(gdl, bx0, by0, bx1, by1, PORTWATCH_COL_DROP_EDGE);
            if (bx1 - bx0 > 4 && by1 - by0 > 4)
            {
                gdl = microcode_constructor_related_to_menus(gdl, bx0 + 2, by0 + 2, bx1 - 2, by1 - 2,
                                                             PORTWATCH_COL_DROP_BG);
            }
            gdl = microcode_constructor(gdl);

            if (!portWatchDropAnimDone())
            {
                return gdl;   /* still opening or closing: the shell only */
            }

            /* The value in use gets a band behind it, drawn before the entries
             * so the text sits on top, because PORTWATCH_COL_VALUE_ON and
             * PORTWATCH_COL_LABEL are the same green. As in Perfect Dark, the
             * highlighted entry and the applied value are shown independently. */
            if (live >= portWatchDropScroll() && live < portWatchDropScroll() + n)
            {
                const s32 ly = y0 + YINC * (live - portWatchDropScroll());

                gdl = microcode_constructor_related_to_menus(gdl, x0 + 1, ly - PORT_WATCH_ROW_ABOVE + 1,
                                                             x0 + w - 1, ly + YINC - PORT_WATCH_ROW_ABOVE,
                                                             PORTWATCH_COL_DROP_LIVE);
                gdl = microcode_constructor(gdl);
            }

            for (e = 0; e < n; e++)
            {
                const s32 idx = portWatchDropScroll() + e;
                const s32 ey = y0 + YINC * e;
                const s32 hot = (idx == portWatchDropIndex());
                char *etext = (char *) portWatchDropTextAt(idx);

                if (hot)
                {
                    gdl = draw_options_labels(gdl, x0 + PORTWATCH_DROP_PAD, ey, etext, -1, 1,
                                              PORTWATCH_COL_OUTLINE, 0, 0, PORTWATCH_COL_BG, 0);
                }
                else
                {
                    gdl = draw_options_labels(gdl, x0 + PORTWATCH_DROP_PAD, ey, etext,
                                              PORTWATCH_COL_LABEL, 0, -1, 0, 0, PORTWATCH_COL_BG, 0);
                }
            }

            /* More above / more below arrows on the box, drawn as stacked
             * rectangles because the watch font has no up or down arrow glyph. */
            {
                const s32 ax = x0 + w - 7;
                s32 k;

                if (portWatchDropScroll() > 0)
                {
                    for (k = 0; k < 3; k++)
                    {
                        gdl = microcode_constructor_related_to_menus(gdl, ax + (2 - k), y0 - 1 + k,
                                                                     ax + 4 + k, y0 + k,
                                                                     PORTWATCH_COL_DROP_ARROW);
                    }
                }
                if (portWatchDropScroll() + n < portWatchDropCount())
                {
                    const s32 ay = y0 + n * YINC - 6;
                    for (k = 0; k < 3; k++)
                    {
                        gdl = microcode_constructor_related_to_menus(gdl, ax + k, ay + k,
                                                                     ax + 6 - k, ay + 1 + k,
                                                                     PORTWATCH_COL_DROP_ARROW);
                    }
                }
                gdl = microcode_constructor(gdl);
            }
        }
    }
    }

    return gdl;
}

/* The Control Options tab is the port page unless the device is a raphnet
 * adapter, which keeps the vanilla N64 page plus one port row (the device
 * picker, middle of the three). Without that row, choosing raphnet would be a
 * one-way door out of the port page. */
/* a third value for controller_options_index (the vanilla enum has two).
 * Kept here rather than in options.h: it is a port row, and the vanilla
 * enum is a decompiled contract. */
#define PORTWATCH_CTL_INDEX_DEVICE 2

void portWatchEnterControllerTab(void)
{
    /* every way INTO this tab starts clean - including the drawer's
     * derive-from-the-tab guard: anything still open belongs to a page the
     * player has left (what portWatchResetPage cancels, less the assign,
     * which cannot be armed on the way in) */
    portWatchResCancel();
    portWatchDeferCancel();
    portWatchDropCloseNow();
    portWatchBindCaptureCancel();
    { /* Open the tab on this player's own device: the pad in their slot, or
       * mouse and keyboard when there is none. Player 1 follows p1_view like
       * the folder's sheet (front.c portSheetSeedDevices), since keyboard and a
       * pad share slot 1, and this re-runs when an assign completes. */
        const s32 pn = get_cur_playernum();
        const s32 dev = (pn == 0 && !portInputP1ViewPad()) ? 0 : portInputSlotDevice(pn);

        portWatchDeviceSet((dev > 0) ? dev : 0);
    }
    portWatchDeviceValidate();
    (void) portVideoDeleteEdge(); /* same: arriving at the device page starts with no stale Delete */
    g_portWatchPage = PORTWATCH_CONTROLLER;
    game_options_index = PORTWATCH_ROW_BASE;
    sPortWatchScroll = 0;
    sPortWatchHiliteReseed = 1;
    reset_watch_item_is_actively_selected();
}


void portWatchAssignBegin(void)
{
    portWatchDropCloseNow();
    portWatchBindCaptureCancel();
    reset_watch_item_is_actively_selected();
    if (portInputAssignBegin(get_cur_playernum()))
    {
        sndPlaySfx(g_musicSfxBufferPtr, CAMERA_BEEP1_SFX, NULL);
    }
}

/* The press that answered must not also confirm: once input_pc.c stops blanking
 * pads, a still-held A would re-arm the assign forever. Held until A and Z are
 * both up, like the folder's port_sheet_swallow_press. */
static s32 sPortWatchAssignSwallow;

s32 portWatchAssignSwallowing(void)
{
    return sPortWatchAssignSwallow;
}

void portWatchAssignSwallowPoll(void)
{
    if (sPortWatchAssignSwallow && !portInputAssignActive() && !joyGetButtons(PLAYER_1, A_BUTTON | Z_TRIG))
    {
        sPortWatchAssignSwallow = 0;
    }
}

/** 1 = an armed assign owns this tick. */
s32 portWatchAssignTick(void)
{
    if (!portInputAssignActive())
    {
        if (sPortWatchAssignSwallow && !joyGetButtons(PLAYER_1, A_BUTTON | Z_TRIG))
        {
            sPortWatchAssignSwallow = 0;
        }
        return 0;
    }
    if (portInputAssignTick())
    {
        const s32 dev = portInputAssignTake();   /* -1 = timed out / Escape: nothing changed */

        sPortWatchAssignSwallow = 1;
        if (dev >= 0)
        {
            portWatchDeviceSet(dev);
            sndPlaySfx(g_musicSfxBufferPtr, OPTION_CHOOSE_SFX, NULL);
        }
        /* the device may have swapped this whole page (raphnet <-> port), so
         * land on the top of whichever one it is now */
        portWatchDeviceValidate();
        g_portWatchPage = PORTWATCH_CONTROLLER;
        game_options_index = PORTWATCH_ROW_BASE;
        sPortWatchScroll = 0;
        reset_controller_options_index();
        reset_watch_item_is_actively_selected();
    }
    disable_watch_stick_y_nav_ready();
    return 1;
}

/** 1 = show the vanilla page (picture + control styles) instead of the port one. */
s32 portWatchRaphnetView(void)
{
    /* EXCEPT on general control options: that page is the
     * port's row grid for every device, the raphnet adapter included - its
     * third row opens it, and "back" returns here to the picture. */
    /* every Control-tab path asks this first, every tick: an unplug while the
     * tab is open must not leave the picker past the end of the device list
     * (tab entry was the only check - see portWatchDeviceStep's promise) */
    static s32 lastDev = -1;
    static s32 lastId = -100;   /* -100 = nothing seen yet (an id is >= -2) */
    const s32 pre = portWatchDevice();

    portWatchDeviceValidate();
    {   /* A hotplug under the tab can leave the picker's device index naming a
         * different pad, so the page, lists or pending edits would act on the
         * wrong device. When the device behind an unchanged index changes,
         * reset to the top of the tab as an assign does. */
        const s32 dev = portWatchDevice();
        const s32 id = portInputDeviceSlot(dev) * 2 + (portWatchDeviceIsRaphnet(dev) ? 1 : 0);

        if ((dev != pre || (dev == lastDev && id != lastId && lastId != -100)) && !portInputAssignActive())
        {
            portWatchDropCloseNow();
            portWatchDeferCancel();
            portWatchBindCaptureCancel();
            g_portWatchPage = PORTWATCH_CONTROLLER;
            game_options_index = PORTWATCH_ROW_BASE;
            sPortWatchScroll = 0;
            reset_controller_options_index();
            reset_watch_item_is_actively_selected();
        }
        lastDev = dev;
        lastId = id;
    }
    return portWatchDeviceIsRaphnet(portWatchDevice()) && g_portWatchPage != PORTWATCH_CTLGENERAL;
}

/** The port device row drawn on top of the vanilla raphnet page. */
Gfx *portWatchDrawDeviceRow(Gfx *gdl)
{
    const s32 focused = (controller_options_index == PORTWATCH_CTL_INDEX_DEVICE);
    const s32 selected = focused && watch_item_is_actively_selected;
    const s32 y = PORTWATCH_DEVROW_Y;

    /* "input", not "controller": Rare's own "controller" row is right under it */
    gdl = draw_options_labels(gdl, XOFFSET_1, y, "input\n",
                              selected ? (u32) -1 : focused ? PORTWATCH_COL_SELECTED : PORTWATCH_COL_LABEL,
                              selected, PORTWATCH_COL_OUTLINE, 0, 0, PORTWATCH_COL_BG, 0);
    {   /* LEFT-ALIGNED UNDER THE CONTROL STYLE'S NAME.
         * draw_controller_style_text starts
         * "1.2 Solitaire" at x 0xAA; portWatchDrawValueAt CENTRES on its x, so
         * hand it the text's own middle. */
        const char *dev = portInputAssignActive() ? "PRESS A BUTTON\n" : portWatchFitText(portWatchDeviceText(), 300 - 0xAA);
        s32 th = 0;
        s32 tw = 0;

        textMeasure(&th, &tw, (char *) dev, ptrFontBankGothicChars, ptrFontBankGothic, 10);
        gdl = portWatchDrawValueAt(gdl, 0xAA + tw / 2, y, dev,
                                   selected ? PORTWATCH_COL_SELECTED : PORTWATCH_COL_VALUE_ON);
    }
    return gdl;
}

s32 portWatchRaphnetDeviceRowFocused(void)
{
    return controller_options_index == PORTWATCH_CTL_INDEX_DEVICE;
}

/** Left/right step the device while the device row is selected. */
void portWatchDeviceRowNavigate(void)
{
    if (!watch_item_is_actively_selected)
    {
        return;
    }
    if (joyGetButtonsPressedThisFrame(PLAYER_1, L_CBUTTONS | L_TRIG | L_JPAD) || sub_GAME_7F0A4FB0())
    {
        portWatchDeviceStep(-1);
        set_controlstick_lr_disabled();
        sndPlaySfx(g_musicSfxBufferPtr, OPTION_CHOOSE_SFX, NULL);
    }
    else if (joyGetButtonsPressedThisFrame(PLAYER_1, R_CBUTTONS | R_TRIG | R_JPAD) || sub_GAME_7F0A4FEC())
    {
        portWatchDeviceStep(1);
        set_controlstick_lr_disabled();
        sndPlaySfx(g_musicSfxBufferPtr, OPTION_CHOOSE_SFX, NULL);
    }
}

/** Up/down over the raphnet page's three rows (control style, input,
 * controller), wrapping like the vanilla pair. It owns the whole walk with one
 * input read and one move, because bolting a row onto Rare's two-row handler
 * double-moved in the same frame. */
void portWatchRaphnetNavigate(void)
{
    static const s32 order[3] = {   /* as drawn: control style, input, controller */
        CONTROLLER_OPTIONS_INDEX_STYLE, PORTWATCH_CTL_INDEX_DEVICE, CONTROLLER_OPTIONS_INDEX_INPUTS,
    };
    s32 dir = 0;
    s32 at;

    if (watch_item_is_actively_selected)
    { /* a selected row owns the input: the style list and the picture are
       * vanilla's, the device row is ours */
        if (portWatchRaphnetDeviceRowFocused())
        {
            portWatchDeviceRowNavigate();
        }
        return;
    }
    if (joyGetButtonsPressedThisFrame(PLAYER_1, U_CBUTTONS | U_JPAD) || sub_GAME_7F0A5088())
    {
        dir = -1;
    }
    else if (joyGetButtonsPressedThisFrame(PLAYER_1, D_CBUTTONS | D_JPAD) || sub_GAME_7F0A50C4())
    {
        dir = 1;
    }
    if (dir == 0)
    {
        return;
    }
    for (at = 0; at < 2 && order[at] != (s32) controller_options_index; at++)
    {
    }
    controller_options_index = order[(at + dir + 3) % 3];
    disable_watch_stick_y_nav_ready();
}


/**
 * Up / down over the current page. Replaces sub_GAME_7F0A5998's hard-coded
 * wrap at 10 (2 sliders + 8 toggles), which is wrong the moment a page has a
 * different number of rows.
 */
void portWatchRowNavigate(void)
{
    s32 idx;
    s32 dir = 1;
    const s32 first = portWatchIndexFirst();
    const s32 limit = portWatchIndexLimit();
    const s32 before = (s32) game_options_index;

    portWatchDropAnimTick();
    { /* Unbind: hold any controller button for two seconds on a bind row, or
       * press Delete; runs before the capture branch so it works armed or not,
       * but not for buttons the capture blanks (a known gap on the Mouse and
       * Keyboard page). Counted in 60 Hz menu fields, so two seconds holds at
       * any tick rate. */
        static s32 held;
        static s32 fired;
        const s32 brow = portWatchCurrentRow();
        const s32 isbind = (brow >= 0)
                        && portWatchRowKind(g_portWatchPage, brow) == PWROW_BIND;
        /* spent EVERY tick, not behind `isbind &&`: a Delete pressed off a
         * bind row is thrown away here, never banked for the next bind row
         * the highlight reaches */
        const s32 del = portVideoDeleteEdge();
        /* while a capture is armed only ITS row may be unbound. Nothing moves
         * the highlight off it any more (the mouse layer yields), but refusing
         * beats wiping an action the player never armed */
        const s32 ontarget = !portWatchBindCaptureActive()
                          || portWatchBindCapturing(g_portWatchPage, brow);
        const s32 down = joyGetButtons(PLAYER_1, 0xFFFF) != 0;
        static s32 holdRow = -2;   /* the row this hold was PRESSED on: -2 = nothing held, -3 = spent */
        static s32 holdPage = -1;
        static s32 lastRow = -2;   /* where the highlight was on the previous call */
        static s32 lastPage = -1;

        /* A hold belongs to the row it was pressed on: it only counts if the
         * highlight was already on this row when it began, and is spent once
         * the highlight leaves. Otherwise a held key that moved the highlight
         * would unbind the row it landed on. */
        if (!down)
        {
            holdRow = -2;
        }
        else if (holdRow == -2)
        {
            holdRow = (brow == lastRow && g_portWatchPage == lastPage) ? brow : -3;
            holdPage = g_portWatchPage;
        }
        else if (holdRow != brow || holdPage != g_portWatchPage)
        {
            holdRow = -3;
        }
        lastRow = brow;
        lastPage = g_portWatchPage;

        if (isbind && down && holdRow == brow && holdPage == g_portWatchPage)
        {
            if (portWatchMenuField())
            {
                held++;
            }
            if (held >= PORTWATCH_UNBIND_FIELDS && !fired && ontarget)
            {
                fired = 1;   /* once per hold, not once per field */
                sPortWatchHoldUnbound = 1;
                portWatchBindCaptureCancel();
                if (portWatchBindUnbind(g_portWatchPage, brow))
                {
                    sndPlaySfx(g_musicSfxBufferPtr, OPTION_CHOOSE_SFX, NULL);
                }
            }
        }
        else
        {
            held = 0;
            fired = 0;
        }
        if (isbind && del && ontarget)
        {
            portWatchBindCaptureCancel();
            if (portWatchBindUnbind(g_portWatchPage, brow))
            {
                sndPlaySfx(g_musicSfxBufferPtr, OPTION_CHOOSE_SFX, NULL);
            }
        }
    }
    if (portWatchBindCaptureActive())
    { /* an armed capture swallows navigation: every key belongs to it, which
       * is the whole point. It ends itself when something is pressed, and
       * Escape inside it cancels (video.c refuses to bind Escape). */
        portWatchBindCaptureTick();
        if (joyGetButtonsPressedThisFrame(PLAYER_1, B_BUTTON))
        {
            if (portWatchBindCaptureActive())
            {
                sndPlaySfx(g_musicSfxBufferPtr, CAMERA_BEEP1_SFX, NULL);   /* the cancel sounds as Escape's does */
            }
            portWatchBindCaptureCancel();
        }
        disable_watch_stick_y_nav_ready();
        return;
    }
    if (portWatchDropIsOpen())
    { /* the list owns up/down while it is open, and the highlight does not
       * move off the row underneath it. B closes without applying - nothing
       * WAS applied, so there is nothing to undo. */
        if (joyGetButtonsPressedThisFrame(PLAYER_1, B_BUTTON))
        {
            portWatchDropClose();   /* animated: B is a cancel, not a page change */
            sndPlaySfx(g_musicSfxBufferPtr, CAMERA_BEEP1_SFX, NULL);   /* as Escape's close */
            disable_watch_stick_y_nav_ready();
            return;
        }
        {   /* LOOK-STICK QUICK SCROLL (as front.c portMenuLookSteps) */
            const s32 look = portMenuLookSteps();
            const u16 cup = portMenuLookActive() ? 0 : U_CBUTTONS;   /* not its C-button echo too */
            const u16 cdn = portMenuLookActive() ? 0 : D_CBUTTONS;

            if (look != 0)
            {
                s32 k;

                for (k = 0; k < ((look < 0) ? -look : look); k++)
                {
                    portWatchDropMove((look < 0) ? -1 : 1);
                }
                portWatchDropScrollFollow(portWatchDropVisible());
                disable_watch_stick_y_nav_ready();
            }
            else if (joyGetButtonsPressedThisFrame(PLAYER_1, cup | U_JPAD) || sub_GAME_7F0A5088())
            {
                portWatchDropMove(-1);
                portWatchDropScrollFollow(portWatchDropVisible());
                disable_watch_stick_y_nav_ready();
            }
            else if (joyGetButtonsPressedThisFrame(PLAYER_1, cdn | D_JPAD) || sub_GAME_7F0A50C4())
            {
                portWatchDropMove(1);
                portWatchDropScrollFollow(portWatchDropVisible());
                disable_watch_stick_y_nav_ready();
            }
        }
        /* No unconditional follow here: run every tick it combined with
         * portWatchMouseTick's hover to run the list to its end. The window
         * moves only when the pad moves the highlight. */
        { /* The resolution list can shrink while open (window resized or moved
           * to another monitor), so keep the window inside it or the last slot
           * draws blank and a click applies a stale entry. This never chases
           * the highlight, so it can't cause the loop above. */
            const s32 maxs = portWatchDropCount() - portWatchDropVisible();

            if (portWatchDropScroll() > maxs)
            {
                portWatchDropSetScroll(maxs);
            }
        }
        return;
    }

    /* B backs out of a port sub-page, exactly like its Back row; the Menu Back
     * bind and a raphnet's B both arrive as B. Tab roots stay inert as in
     * vanilla, and an open capture or list already took its B above. */
    {   /* HOLD B TO UNBIND TOO (as the folder): on a bind
         * row B's back waits for the release - a tap backs out, a two-second
         * hold unbinds (above) and does not. An injected B (right-click,
         * Escape, Menu Back) has no level and backs out at once. */
        static s32 bwait;
        const s32 subpage = g_portWatchPage != PORTWATCH_GENERAL && g_portWatchPage != PORTWATCH_CONTROLLER;
        s32 goback = 0;

        if (bwait)
        {
            if (!joyGetButtons(PLAYER_1, B_BUTTON))
            {
                bwait = 0;
                goback = !sPortWatchHoldUnbound;
            }
        }
        else if (joyGetButtonsPressedThisFrame(PLAYER_1, B_BUTTON) && subpage)
        {
            const s32 brow = portWatchCurrentRow();

            if (brow >= 0 && portWatchRowKind(g_portWatchPage, brow) == PWROW_BIND && joyGetButtons(PLAYER_1, B_BUTTON))
            {
                bwait = 1;
                sPortWatchHoldUnbound = 0;
            }
            else
            {
                goback = 1;
            }
        }
        if (goback && subpage)
        {
            portWatchGotoSubPage(portWatchParentPage(g_portWatchPage)); /* plays the click itself */
            disable_watch_stick_y_nav_ready();
            return;
        }
    }

    if (joyGetButtonsPressedThisFrame(PLAYER_1, U_CBUTTONS | U_JPAD) || sub_GAME_7F0A5088())
    {
        game_options_index = game_options_index - 1;
        dir = -1;
        disable_watch_stick_y_nav_ready();
        reset_watch_item_is_actively_selected();
    }
    else if (joyGetButtonsPressedThisFrame(PLAYER_1, D_CBUTTONS | D_JPAD) || sub_GAME_7F0A50C4())
    {
        game_options_index = game_options_index + 1;
        disable_watch_stick_y_nav_ready();
        reset_watch_item_is_actively_selected();
    }

    /* game_options_index is unsigned, so "went below first" shows up as a
     * huge value - test it as signed, the way the vanilla code could not */
    idx = (s32) game_options_index;
    if (idx >= limit)
    {
        game_options_index = first;
    }
    else if (idx < first)
    {
        game_options_index = limit - 1;
    }

    if ((s32) game_options_index != before)
    {
        /* the highlight moved off whatever it was on: an unaccepted
         * resolution or display mode is discarded. Compare against the value
         * from BEFORE the up/down above - `idx` is the post-move one and would
         * only ever catch the wrap. */
        portWatchResCancel();
        portWatchDeferCancel();
    portWatchDropCloseNow();
    portWatchBindCaptureCancel();
    }

    { /* Skip hint rows in the direction of travel, bounded so a page of only
       * hints can't spin forever. `dir` comes from the key pressed, since
       * comparing indexes before and after the wrap got the direction wrong. */
        s32 guard = limit - first + 1;

        while (guard-- > 0
               && (s32) game_options_index >= PORTWATCH_ROW_BASE
               && !portWatchRowSelectable(g_portWatchPage, (s32) game_options_index - PORTWATCH_ROW_BASE))
        {
            s32 next = (s32) game_options_index + dir;
            if (next >= limit)
            {
                next = first;
            }
            else if (next < first)
            {
                next = limit - 1;
            }
            game_options_index = next;
        }
    }
    portWatchScrollFollow();
    { /* GE_WATCHNAVDBG=1: every move of the highlight, with the page's own
       * bounds. This is the gate on "the last row is navigable": walk the
       * page with a pulsed D_JPAD and the log must wrap, not stop. */
        static s32 dbg = -1;
        if (dbg < 0)
        {
            dbg = getenv("GE_WATCHNAVDBG") != NULL;
        }
        if (dbg && (s32) game_options_index != before)
        {
            fprintf(stderr, "ge: watchnav: page %d row %d -> %d (first %d limit %d)\n",
                    (int) g_portWatchPage, (int) before, (int) game_options_index, (int) first, (int) limit);
        }
    }
}
