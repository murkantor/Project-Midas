/* The on-screen keyboard the sheets open for names and chat.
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

/* ---- THE ON-SCREEN KEYBOARD ----------------------------------------------
 *
 * Adapted from Perfect Dark (menuitemKeyboardRender / menuitemKeyboardTick,
 * g_KeyboardKeys). The grid is ten columns wide: four rows of characters, a row
 * of four wide buttons inside the same ten columns, then the port's own "type
 * with keyboard" row.
 *
 *    0 1 2 3 4 5 6 7 8 9
 *    A B C D E F G H I J
 *    K L M N O P Q R S T
 *    U V W X Y Z _ ? ! .          _ = space
 *    [ DEL ][ CAPS ][CANCEL][ OK ]   spans 0-1, 2-4, 5-7, 8-9
 *    [      TYPE WITH KEYBOARD     ]
 *
 * Kept from PD:
 *   - the wide row uses the same ten columns, and sideways movement loops
 *     until the column is a button start, instead of a second coordinate system;
 *   - OK refuses an empty or all-spaces name, CANCEL does not;
 *   - while a real keyboard is typing, CAPS follows the real shift / caps
 *     state, so the letter shown is the letter the key would produce.
 *
 * Port-specific: it is drawn as a sheet overlay with the same paper panel and
 * CRT switch-on as the drop-down list, and while it is open the crosshair is
 * pinned and the sheet underneath takes no input.
 */
/* The keyboard font and cell size: GE_OSKFONT=small uses the watch's small font
 * (for split-screen sized panels), and the cells shrink with it. 18 units is
 * the wide default, since 16 was too narrow for the "TYPE WITH KEYBOARD" label. */
s32 portOskSmallFont(void)
{
    static s32 v = -1;

    if (v < 0)
    {   /* The small font is the default; the panel is the same width either
         * way, and the name field always uses the frontend font because the
         * small font has no lowercase (GE_OSKFONT=large forces the old grid for
         * comparison). */
        const char *e = getenv("GE_OSKFONT");
        v = (e == NULL || (e[0] != 'l' && e[0] != 'L'));
    }
    return v;
}

/**
 * Return the y to draw text at so its ink sits in the middle of a box, using
 * the glyph's own metrics, since frontPrintText's y is the top of the line.
 * `sample` is a representative character (the capitals and digits used here
 * share a baseline).
 */
s32 portOskInkY(s32 boxTop, s32 boxH, char sample)
{
    const struct fontchar *fc = &PORT_OSK_CHARS[sample - 0x21];

    return boxTop + ((boxH - fc->height) / 2) - fc->baseline;
}
#define PORT_OSK_X0       0x37   /* the sheet's own label column */
#define PORT_OSK_Y0       0x52   /* room above for the title AND the name */

static const char port_osk_keys[PORT_OSK_CHARROWS][PORT_OSK_COLS] = {
    { '0','1','2','3','4','5','6','7','8','9' },
    { 'A','B','C','D','E','F','G','H','I','J' },
    { 'K','L','M','N','O','P','Q','R','S','T' },
    { 'U','V','W','X','Y','Z',' ','?','!','.' },
};
/* where each wide button starts, and how many columns it covers */
static const s32 port_osk_wide_col[4] = { 0, 2, 5, 8 };
static const s32 port_osk_wide_span[4] = { 2, 3, 3, 2 };
/* four characters each at most, so the wide buttons stay the same shape
 * whatever font draws them (hence BACK, not CANCEL) */
static const char *const port_osk_wide_text[4] = { "DEL\n", "CAPS\n", "BACK\n", "OK\n" };

/* THE NUMBER PAD (portOskOpenNumeric, Murk 2026-11-03: "a new keyboard that is
 * just the numbers and a decimal with a back space"): for an address. The
 * phone layout in three columns, with '.' and ':' beside 0 (join_addr is ip
 * or ip:port); DEL, BACK and OK one cell each, no CAPS. The same panel,
 * selector, stick / D-pad / mouse handling and TYPE WITH KEYBOARD row as the
 * full keyboard - a real keyboard types anything there, so a host name still
 * works. The cells are wider so an ip:port fits the field. */
#define PORT_OSK_NUM_COLS   3
#define PORT_OSK_NUM_CELL_W 50
static const char port_osk_num_keys[PORT_OSK_CHARROWS][PORT_OSK_NUM_COLS] = {
    { '1','2','3' },
    { '4','5','6' },
    { '7','8','9' },
    { '.','0',':' },
};
static const s32 port_osk_num_wide_act[3] = { 0, 2, 3 };   /* DEL, BACK, OK: port_osk_wide_text's */
static s32 port_osk_numeric;         /* the number pad is up, not the full keyboard */
#define PORT_OSK_NCOLS (port_osk_numeric ? PORT_OSK_NUM_COLS : PORT_OSK_COLS)
#define PORT_OSK_CW    (port_osk_numeric ? PORT_OSK_NUM_CELL_W : PORT_OSK_CELL_W)

/* the wide row's buttons: b = 0..portOskWideCount()-1, left to right */
static s32 portOskWideCount(void) { return port_osk_numeric ? 3 : 4; }
static s32 portOskWideCol(s32 b)  { return port_osk_numeric ? b : port_osk_wide_col[b]; }
static s32 portOskWideSpan(s32 b) { return port_osk_numeric ? 1 : port_osk_wide_span[b]; }
/** what button b does: 0 DEL, 1 CAPS, 2 BACK, 3 OK (port_osk_wide_text's order) */
static s32 portOskWideAct(s32 b)  { return port_osk_numeric ? port_osk_num_wide_act[b] : b; }
/** the character cell (r, c) types */
static char portOskKeyAt(s32 r, s32 c)
{
    return port_osk_numeric ? port_osk_num_keys[r][c] : port_osk_keys[r][c];
}


/**
 * The step the stick is asking for this tick: 0 none, else 1 right, 2 left,
 * 3 down, 4 up. One axis only - a diagonal picks the axis it is pushed
 * hardest on, so a sloppy push never moves the selector twice.
 */
static s32 port_osk_stick_dir;       /* 0 none, else 1 right 2 left 3 down 4 up */
static f32 port_osk_stick_wait;      /* seconds until this held push steps again */

/**
 * Which way a player's stick is pushed right now (0 = deadzone, else 1 right 2
 * left 3 down 4 up). A button step marks the push as already seen, because W A
 * S D are bound to both the C buttons and the stick, and one key press would
 * otherwise step two or three times.
 */
s32 portNavStickDir(s32 player)
{
    const s32 rawX = joyGetStickX(player);
    const s32 rawY = joyGetStickY(player);
    const s32 magX = (rawX < 0) ? -rawX : rawX;
    const s32 magY = (rawY < 0) ? -rawY : rawY;

    if (((magX < magY) ? magY : magX) <= PORT_OSK_STICK_DEAD)
    {
        return 0;
    }
    return (magX < magY) ? ((rawY > 0) ? 4 : 3) : ((rawX > 0) ? 1 : 2);
}

static s32 portOskStickStep(void)
{
    const s32 rawX = joyGetStickX(PLAYER_1);
    const s32 rawY = joyGetStickY(PLAYER_1);
    const s32 magX = (rawX < 0) ? -rawX : rawX;
    const s32 magY = (rawY < 0) ? -rawY : rawY;
    s32 dir;
    s32 mag;
    f32 t;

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
    {   /* released: the next push steps at once rather than waiting */
        port_osk_stick_dir = 0;
        port_osk_stick_wait = 0.0f;
        return 0;
    }
    if (dir != port_osk_stick_dir)
    {   /* a NEW push, or one that changed direction: step now */
        port_osk_stick_dir = dir;
        port_osk_stick_wait = PORT_OSK_REPEAT_FIRST;
        return dir;
    }
    port_osk_stick_wait -= (f32) g_GlobalTimerDelta / 60.0f;   /* delta is in 60Hz FIELDS */
    if (port_osk_stick_wait > 0.0f)
    {
        return 0;
    }
    if (mag > PORT_OSK_STICK_FULL)
    {
        mag = PORT_OSK_STICK_FULL;
    }
    t = (f32) (mag - PORT_OSK_STICK_DEAD) / (f32) (PORT_OSK_STICK_FULL - PORT_OSK_STICK_DEAD);
    port_osk_stick_wait = PORT_OSK_REPEAT_SLOW + (PORT_OSK_REPEAT_FAST - PORT_OSK_REPEAT_SLOW) * t;
    return dir;
}

s32 port_osk_open;
static s32 port_osk_row;
static s32 port_osk_col;
s32 port_osk_caps = 1;
s32 port_osk_typing;          /* a real keyboard owns it */
static f32 port_osk_cursor_h;        /* the cursor at the last tick: hover picks only on MOTION */
static f32 port_osk_cursor_v;
/* Murk 2026-11-07: "When we open the on screen keyboard can we please not
 * hide the mouse crosshair." The crosshair stays drawn over the keyboard and
 * follows the MOUSE only (port_osk_cursor_*, which portOskTick moves on mouse
 * motion): the pad that types still cannot steer it off the panel - the
 * reason it was pinned - and the mouse's hover / click on the keys
 * (portOskTick) is where the crosshair shows. Each keyboard's owner calls
 * this after frontUpdateControlStickPosition, where it used to pin. */
void portOskCursorFollow(void)
{
    cursor_h_pos = port_osk_cursor_h;
    cursor_v_pos = port_osk_cursor_v;
}
s32 port_osk_done;            /* 1 = OK, -1 = cancelled, 0 = still going */
char port_osk_text[PORT_OSK_BUF];
static s32 port_osk_maxlen = PORT_OSK_MAXLEN;   /* this open's cap, terminator included */
static char port_osk_title[32];


void portOskClose(void)
{
    if (port_osk_typing)
    {
        portTextInputStop();
        port_osk_typing = FALSE;
    }
    port_osk_open = FALSE;
}

/** Open it with `start` already in the field (NULL = empty). */
void portOskOpen(const char *title, const char *start)
{
    portOskClose();
    port_osk_open = TRUE;
    port_osk_done = 0;
    port_osk_row = 1;
    port_osk_col = 0;
    port_osk_caps = 1;
    port_osk_stick_dir = 0;
    port_osk_stick_wait = 0.0f;
    port_osk_cursor_h = cursor_h_pos;
    port_osk_cursor_v = cursor_v_pos;
    {   /* the click that opened it must not press a cell */
        (void) portMouseClickPressed();
    }
    snprintf(port_osk_title, sizeof(port_osk_title), "%s", (title != NULL) ? title : "NAME");
    port_osk_maxlen = PORT_OSK_MAXLEN;   /* names, addresses, passwords: 21 characters */
    snprintf(port_osk_text, (size_t) port_osk_maxlen, "%s", (start != NULL) ? start : "");
    port_osk_numeric = FALSE;
}

/** The keyboard with a longer cap (a chat line: up to maxlen - 1 characters). */
void portOskOpenLong(const char *title, const char *start, s32 maxlen)
{
    portOskOpen(title, NULL);
    port_osk_maxlen = (maxlen > PORT_OSK_BUF) ? PORT_OSK_BUF : (maxlen < 2) ? 2 : maxlen;
    snprintf(port_osk_text, (size_t) port_osk_maxlen, "%s", (start != NULL) ? start : "");
}

/** The number pad, for an address: opens on '1'. */
void portOskOpenNumeric(const char *title, const char *start)
{
    portOskOpen(title, start);
    port_osk_numeric = TRUE;
    port_osk_row = 0;
    port_osk_col = 0;
}

/** PD's rule: OK is refused on nothing, or on nothing but spaces. */
static s32 portOskTextUsable(void)
{
    s32 i;

    for (i = 0; port_osk_text[i] != '\0'; i++)
    {
        if (port_osk_text[i] != ' ')
        {
            return TRUE;
        }
    }
    return FALSE;
}

static void portOskAppend(char c)
{
    const s32 n = (s32) strlen(port_osk_text);

    if (n < port_osk_maxlen - 1)
    {
        port_osk_text[n] = c;
        port_osk_text[n + 1] = '\0';
    }
}

static void portOskBackspace(void)
{
    const s32 n = (s32) strlen(port_osk_text);

    if (n > 0)
    {
        port_osk_text[n - 1] = '\0';
    }
}

/** The wide button under a column, 0..3. */
static s32 portOskWideAt(s32 col)
{
    s32 i;

    for (i = portOskWideCount() - 1; i >= 0; i--)
    {
        if (col >= portOskWideCol(i))
        {
            return i;
        }
    }
    return 0;
}

/** Press whatever the cursor is on. */
static void portOskPress(void)
{
    if (port_osk_row < PORT_OSK_CHARROWS)
    {
        char c = portOskKeyAt(port_osk_row, port_osk_col);

        /* The small font has only one case, so the name field is drawn in the frontend font
         * and CAPS gets a lit background, keeping the case always visible. */
        if (!port_osk_caps && c >= 'A' && c <= 'Z')
        {
            c = (char) (c - 'A' + 'a');
        }
        portOskAppend(c);
        sndPlaySfx((struct ALBankAlt_s *) g_musicSfxBufferPtr, OPTION_CLICK2_SFX, NULL);
        return;
    }
    if (port_osk_row == PORT_OSK_ROW_TYPE)
    {
        port_osk_typing = !port_osk_typing;
        if (port_osk_typing)
        {
            portTextInputStart();
        }
        else
        {
            portTextInputStop();
        }
        sndPlaySfx((struct ALBankAlt_s *) g_musicSfxBufferPtr, DOOR_METAL_CLOSE2_SFX, NULL);
        return;
    }
    switch (portOskWideAct(portOskWideAt(port_osk_col)))
    {
    case 0:
        portOskBackspace();
        sndPlaySfx((struct ALBankAlt_s *) g_musicSfxBufferPtr, OPTION_CLICK2_SFX, NULL);
        break;
    case 1:
        port_osk_caps = !port_osk_caps;
        sndPlaySfx((struct ALBankAlt_s *) g_musicSfxBufferPtr, OPTION_CLICK2_SFX, NULL);
        break;
    case 2:
        port_osk_done = -1;
        sndPlaySfx((struct ALBankAlt_s *) g_musicSfxBufferPtr, GUN_M60AMMGUN_3_SFX, NULL);
        break;
    default:
        if (portOskTextUsable())
        {
            port_osk_done = 1;
            sndPlaySfx((struct ALBankAlt_s *) g_musicSfxBufferPtr, DOOR_METAL_CLOSE2_SFX, NULL);
        }
        break;
    }
}

/** Screen box of a cell. */
static void portOskCellBox(s32 row, s32 col, s32 *x0, s32 *y0, s32 *w)
{
    s32 span = 1;

    if (row == PORT_OSK_ROW_WIDE)
    {
        const s32 b = portOskWideAt(col);
        col = portOskWideCol(b);
        span = portOskWideSpan(b);
    }
    else if (row == PORT_OSK_ROW_TYPE)
    {
        col = 0;
        span = PORT_OSK_NCOLS;
    }
    *x0 = PORT_OSK_X0 + col * PORT_OSK_CW;
    *y0 = PORT_OSK_Y0 + row * PORT_OSK_CELL_H;
    *w = span * PORT_OSK_CW;
}

/** One frame. Returns 1 when it has closed; the caller then reads the text. */
s32 portOskTick(void)
{
#ifdef GE_VIDEO
    /* the mouse's own buttons are the click path below; taken as Z as well
     * (Mouse Left's default bind) they pressed the cell a second time */
    const s32 press = joyGetButtonsPressedThisFrame(PLAYER_1, START_BUTTON|Z_TRIG|A_BUTTON) & ~portMouseBindMask();
#else
    const s32 press = joyGetButtonsPressedThisFrame(PLAYER_1, START_BUTTON|Z_TRIG|A_BUTTON);
#endif
    s32 moved = 0;

    if (!port_osk_open)
    {
        return 0;
    }

    if (port_osk_typing)
    {   /* a real keyboard owns the text; the grid still shows where it is */
        char c = 0;
        s32 key = 0;

        port_osk_caps = portVideoCapsState();
        portTextInputPoll(&c, &key);
        /* not '|' (the layout file's separator, the save refuses it),
         * '<' (PORT_OSK_MORE's mark) or a leading '#' (a comment line to the
         * loader) - the grid cannot type them either */
        if (c != 0 && c != '|' && c != '<' && !(c == '#' && port_osk_text[0] == '\0'))
        {
            portOskAppend(c);
        }
        if (key == PORTTEXT_BACKSPACE)
        {
            portOskBackspace();
        }
        else if (key == PORTTEXT_ACCEPT && portOskTextUsable())
        {
            port_osk_done = 1;
        }
        else if (key == PORTTEXT_CANCEL)
        {
            port_osk_done = -1;
        }
    }

    {   /* D-pad and C buttons step once per press; the stick repeats while
         * held. Buttons win a tie so a resting stick cannot swallow a press. */
        s32 step = 0;

        if (joyGetButtonsPressedThisFrame(PLAYER_1, R_JPAD | R_CBUTTONS))
        {
            step = 1;
        }
        else if (joyGetButtonsPressedThisFrame(PLAYER_1, L_JPAD | L_CBUTTONS))
        {
            step = 2;
        }
        else if (joyGetButtonsPressedThisFrame(PLAYER_1, D_JPAD | D_CBUTTONS))
        {
            step = 3;
        }
        else if (joyGetButtonsPressedThisFrame(PLAYER_1, U_JPAD | U_CBUTTONS))
        {
            step = 4;
        }
        if (step != 0)
        {   /* the stick's push, if there is one, is ALREADY SEEN - it is very
             * likely this same key (portNavStickDir). This used to disarm the
             * stick instead (dir = 0), which made a held W a new push on the
             * next tick: two steps a press, three if held. */
            port_osk_stick_dir = portNavStickDir(PLAYER_1);
            port_osk_stick_wait = PORT_OSK_REPEAT_FIRST;
        }
        else
        {
            step = portOskStickStep();
        }
        switch (step)
        {
        case 1:
            if (port_osk_row == PORT_OSK_ROW_WIDE)
            {   /* the NEXT button's start: col + 1 is still inside this
                 * button, and the snap below took it straight back */
                const s32 b = portOskWideAt(port_osk_col);

                port_osk_col = portOskWideCol(b) + portOskWideSpan(b);
            }
            else
            {
                port_osk_col++;
            }
            moved = 1;
            break;
        case 2: port_osk_col--; moved = 1; break;
        case 3: port_osk_row = (port_osk_row + 1) % PORT_OSK_ROWS; moved = 1; break;
        case 4: port_osk_row = (port_osk_row + PORT_OSK_ROWS - 1) % PORT_OSK_ROWS; moved = 1; break;
        default: break;
        }
    }
    if (port_osk_col < 0) port_osk_col = PORT_OSK_NCOLS - 1;
    if (port_osk_col >= PORT_OSK_NCOLS) port_osk_col = 0;
    if (port_osk_row == PORT_OSK_ROW_WIDE)
    {   /* PD's rule: land on a button START, whichever way we came */
        port_osk_col = portOskWideCol(portOskWideAt(port_osk_col));
    }
    else if (port_osk_row == PORT_OSK_ROW_TYPE)
    {
        port_osk_col = 0;
    }
    if (moved)
    {
        sndPlaySfx((struct ALBankAlt_s *) g_musicSfxBufferPtr, OPTION_CLICK2_SFX, NULL);
    }

    {   /* The mouse points and clicks on the keyboard, hit-tested against the
         * mouse's own position (portMouseMenuPos), since the cursor is pinned.
         * Hover only follows mouse motion so a resting pointer never overrides
         * the pad, while clicks are read every tick and always press the cell
         * under the pointer. */
        const s32 clicked = portMouseClickPressed();
        s32 stirred = 0;
        f32 mgx = 0.0f;
        f32 mgy = 0.0f;
        s32 r, c, x0, y0, w;


        if (!portConIsOpen()   /* console open = neutral pointer */
            && portMouseMenuPos(&mgx, &mgy, getPlayer_c_screenleft(), getPlayer_c_screentop(),
                             getPlayer_c_screenwidth(), getPlayer_c_screenheight()))
        {
            stirred = (mgx != port_osk_cursor_h) || (mgy != port_osk_cursor_v);
            port_osk_cursor_h = mgx;
            port_osk_cursor_v = mgy;
        }
        mgx = port_osk_cursor_h;
        mgy = port_osk_cursor_v;
        for (r = 0; (stirred || clicked) && r < PORT_OSK_ROWS; r++)
        {
            for (c = 0; c < PORT_OSK_NCOLS; c++)
            {
                portOskCellBox(r, c, &x0, &y0, &w);
                if (mgx >= (f32) x0 && mgx < (f32) (x0 + w)
                    && mgy >= (f32) y0 && mgy < (f32) (y0 + PORT_OSK_CELL_H))
                {
                    port_osk_row = r;
                    port_osk_col = (r == PORT_OSK_ROW_WIDE) ? portOskWideCol(portOskWideAt(c))
                                 : (r == PORT_OSK_ROW_TYPE) ? 0 : c;
                    if (clicked)
                    {
                        portOskPress();
                        sndPlaySfx((struct ALBankAlt_s *) g_musicSfxBufferPtr, OPTION_CLICK2_SFX, NULL);
                    }
                    /* ONE hit: a wide button's box is the same for every
                     * column it spans, so DEL deleted two and CAPS flipped
                     * back */
                    r = PORT_OSK_ROWS;
                    break;
                }
            }
        }
    }

    if (press)
    {
        portOskPress();
    }
    else if (joyGetButtonsPressedThisFrame(PLAYER_1, B_BUTTON))
    {
        port_osk_done = -1;
        sndPlaySfx((struct ALBankAlt_s *) g_musicSfxBufferPtr, GUN_M60AMMGUN_3_SFX, NULL);
    }

    if (port_osk_done != 0)
    {
        portOskClose();
        return 1;
    }
    return 0;
}

Gfx *portOskDraw(Gfx *DL)
{
    s32 x0, y0, w;
    s32 r, c;
    s32 x, y, th, tw;
    char label[8];

    /* the panel: the sheet's own paper with a dark edge, like the drop-down */
    DL = microcode_constructor_related_to_menus(DL, PORT_OSK_X0 - PORT_OSK_PAD, PORT_OSK_Y0 - PORT_OSK_HEAD,
            PORT_OSK_X0 + PORT_OSK_NCOLS * PORT_OSK_CW + PORT_OSK_PAD,
            PORT_OSK_Y0 + PORT_OSK_ROWS * PORT_OSK_CELL_H + 3, PORT_SHEET_COL_LIST_EDGE);
    DL = microcode_constructor_related_to_menus(DL, PORT_OSK_X0 - PORT_OSK_PAD + 1, PORT_OSK_Y0 - PORT_OSK_HEAD + 1,
            PORT_OSK_X0 + PORT_OSK_NCOLS * PORT_OSK_CW + PORT_OSK_PAD - 1,
            PORT_OSK_Y0 + PORT_OSK_ROWS * PORT_OSK_CELL_H + 2, PORT_SHEET_COL_LIST_BG);
    DL = microcode_constructor(DL);

    /* title on one line, the name being typed on its own below it - they
     * collided when the name sat beside a title of any length */
    x = PORT_OSK_X0;
    y = PORT_OSK_Y0 - PORT_OSK_HEAD + 3;
    DL = frontPrintText(DL, &x, &y, port_osk_title, PORT_OSK_CHARS, PORT_OSK_FONT, 0xFF, viGetX(), viGetY(), 0, 0);
    {
        char field[PORT_OSK_BUF + 8];   /* the name, the caret, the marker, the newline */
        const s32 fy = PORT_OSK_Y0 - (PORT_OSK_HEAD / 2) + 1;

        /* Always the frontend font, so the name reads back with its real
         * capitalisation; when it is too long the field shows the tail (keeping
         * the caret visible) with a marker on the left, whose width is reserved
         * before trimming so it never pushes the caret out. */
        {
            const s32 room = PORT_OSK_NCOLS * PORT_OSK_CW - 8;
            char raw[PORT_OSK_BUF + 3];
            char *shown = raw;
            s32 fh, fw;

            sprintf(raw, "%s_\n", port_osk_text);   /* _ is the caret */
            textMeasure(&fh, &fw, shown, ptrFontZurichBoldChars, ptrFontZurichBold, 0);
            if (fw <= room)
            {
                sprintf(field, "%s", raw);
            }
            else
            {
                s32 mh, mw;

                textMeasure(&mh, &mw, PORT_OSK_MORE "\n", ptrFontZurichBoldChars, ptrFontZurichBold, 0);
                while ((mw + fw) > room && shown[0] != '\0' && shown[1] != '\0')
                {
                    shown++;
                    textMeasure(&fh, &fw, shown, ptrFontZurichBoldChars, ptrFontZurichBold, 0);
                }
                sprintf(field, "%s%s", PORT_OSK_MORE, shown);
            }
        }
        DL = microcode_constructor_related_to_menus(DL, PORT_OSK_X0, fy - 2,
                PORT_OSK_X0 + PORT_OSK_NCOLS * PORT_OSK_CW - 2, fy + 14, 0x00000040);
        x = PORT_OSK_X0 + 3;
        y = fy - 2 + (((16) - ptrFontZurichBoldChars['A' - 0x21].height) / 2)
          - ptrFontZurichBoldChars['A' - 0x21].baseline;   /* ink centred, as the cells are */
        DL = frontPrintText(DL, &x, &y, field, ptrFontZurichBoldChars, ptrFontZurichBold, -1, viGetX(), viGetY(), 0, 0);
    }

    for (r = 0; r < PORT_OSK_ROWS; r++)
    {
        for (c = 0; c < PORT_OSK_NCOLS; c++)
        {
            const s32 hot = (r == port_osk_row)
                && ((r == PORT_OSK_ROW_WIDE) ? (portOskWideAt(c) == portOskWideAt(port_osk_col))
                  : (r == PORT_OSK_ROW_TYPE) ? 1 : (c == port_osk_col));
            char *text = label;

            if (r == PORT_OSK_ROW_WIDE)
            {
                if (c != portOskWideCol(portOskWideAt(c)))
                {
                    continue;   /* a wide button is drawn once, at its start */
                }
                text = (char *) port_osk_wide_text[portOskWideAct(portOskWideAt(c))];
            }
            else if (r == PORT_OSK_ROW_TYPE)
            {
                if (c != 0)
                {
                    continue;
                }
                text = port_osk_typing ? "TYPING - PRESS TO STOP\n" : "TYPE WITH KEYBOARD\n";
            }
            else
            {
                label[0] = portOskKeyAt(r, c);
                if (!port_osk_caps && label[0] >= 'A' && label[0] <= 'Z')
                {
                    label[0] = (char) (label[0] - 'A' + 'a');
                }
                label[1] = '\n';
                label[2] = '\0';
            }

            {   /* CAPS (lit red) and TYPE WITH KEYBOARD stay lit while on,
                 * since in the small font the letters can't show the case; a
                 * brighter shade marks the cell also under the cursor. */
                const s32 caps_lit = (r == PORT_OSK_ROW_WIDE && portOskWideAct(portOskWideAt(c)) == 1 && port_osk_caps);
                const s32 type_lit = (r == PORT_OSK_ROW_TYPE && port_osk_typing);
                /* the flag is separate from the colour ON PURPOSE: a colour with the
                 * red byte set does not fit in an s32 as a positive number, so a
                 * "band < 0 means none" sentinel silently swallowed every red one */
                u32 band = 0;
                s32 banded = TRUE;

                if (caps_lit)
                {
                    band = hot ? PORT_OSK_COL_CAPS_HOT : PORT_OSK_COL_CAPS;
                }
                else if (hot)
                {
                    band = PORT_SHEET_COL_LIST_HOT;
                }
                else if (type_lit)
                {
                    band = 0x00000070;
                }
                else
                {
                    banded = FALSE;
                }

                portOskCellBox(r, c, &x0, &y0, &w);
                if (banded)
                {
                    DL = microcode_constructor_related_to_menus(DL, x0, y0 - 1, x0 + w - 2,
                            y0 + PORT_OSK_CELL_H - 2, band);
                }
                textMeasure(&th, &tw, text, PORT_OSK_CHARS, PORT_OSK_FONT, 0);
                x = x0 + ((w - 2 - tw) / 2);
                y = portOskInkY(y0 - 1, PORT_OSK_CELL_H - 1, 'A');
                DL = frontPrintText(DL, &x, &y, text, PORT_OSK_CHARS, PORT_OSK_FONT,
                        banded ? -1 : 0xFF, viGetX(), viGetY(), 0, 0);
            }
        }
    }
    DL = microcode_constructor(DL);
    return DL;
}

/* ---- the list ---- */
