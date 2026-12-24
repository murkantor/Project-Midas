/* The frontend's modal box (portDlg*): one confirm dialog for any screen.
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

/* ---- A MODAL BOX, FOR ANY SCREEN ------------------------------------------
 *
 * A reusable confirm dialog, lifted out of the Files screen's Exit Game prompt
 * so anything that needs confirming (deleting a saved layout, resetting a pad's
 * bindings, discarding an edit) can use it.
 *
 * It is modal: while one is open the screen underneath takes no input, so a
 * caller runs portDlgTick() first and does nothing else on a frame where it
 * returns 0.
 *
 * The answer is a pick, so it works on both pad and mouse: D-pad or C
 * left/right move the pick, moving the cursor over an answer picks it (a
 * resting cursor never overrides the pad), A acts on the pick and B cancels.
 * The caller chooses the starting pick; for a destructive question it should be
 * the harmless answer, so a stray press never deletes anything.
 */
/* The box is 140x52 at y 135 on the frontend's 440x330, where the exit prompt always sat.
 * It is deliberately not centred, so it doesn't overlap the Files screen's
 * photographs, which draw on top. */

#define PORT_DLG_MAX_ANSWERS 3
static s32 port_dlg_open;
static s32 port_dlg_stick_held;    /* the stick's left / right steps once per push */
static s32 port_dlg_pick;
static s32 port_dlg_done;          /* 0 = running, 1 = answered, -1 = cancelled */
static s32 port_dlg_n;             /* answers, drawn left to right in index order */
static char port_dlg_title[48];
static char port_dlg_note[320];    /* dimmer lines under the question, "" = none (portDlgNote); '\n' between lines */
#define PORT_DLG_NOTE_H   14       /* the box grows by this for the note */
static const char *port_dlg_answer[PORT_DLG_MAX_ANSWERS];
static struct rectbbox port_dlg_bound[PORT_DLG_MAX_ANSWERS];
static f32 port_dlg_hold;          /* seconds the answers stay shut (portDlgHold): the box cannot be answered or cancelled */
static f32 port_dlg_cursor_h;      /* hover picks only on MOTION */
static f32 port_dlg_cursor_v;

/**
 * Any number of answers up to three, left to right (e.g. the "manage config"
 * popup: save / delete / cancel). `def` is the index the
 * pick starts on - the harmless one.
 */
void portDlgOpenN(const char *title, const char *const *answers, s32 n, s32 def)
{
    s32 i;

    snprintf(port_dlg_title, sizeof(port_dlg_title), "%s", title);
    port_dlg_note[0] = '\0';
    port_dlg_n = (n < 1) ? 1 : (n > PORT_DLG_MAX_ANSWERS) ? PORT_DLG_MAX_ANSWERS : n;
    for (i = 0; i < port_dlg_n; i++)
    {
        port_dlg_answer[i] = answers[i];
    }
    port_dlg_pick = (def < 0 || def >= port_dlg_n) ? port_dlg_n - 1 : def;
    port_dlg_done = 0;
    port_dlg_hold = 0.0f;
    port_dlg_open = TRUE;
    port_dlg_stick_held = TRUE;   /* a stick still pushed from before the box must recentre first */
    port_dlg_cursor_h = cursor_h_pos;
    port_dlg_cursor_v = cursor_v_pos;
}

/** The yes / no form: YES sits left as the exit prompt always had it. `def`
 * nonzero starts on yes. */
void portDlgOpen(const char *title, const char *yes, const char *no, s32 def)
{
    const char *a[2];

    a[0] = (yes != NULL) ? yes : "Yes\n";
    a[1] = (no != NULL) ? no : "No\n";
    portDlgOpenN(title, a, 2, def ? 0 : 1);
}

/** A note under the open box's question ("\n"-ended), set after opening it. */
void portDlgNote(const char *note)
{
    snprintf(port_dlg_note, sizeof(port_dlg_note), "%s", (note != NULL) ? note : "");
}

/** The open box takes no answer (A, B, a click) for `seconds`, set after
 * opening it: its first answer counts the seconds down beside itself
 * (the N64 Binding notice, Murk 2026-12-09). */
void portDlgHold(s32 seconds)
{
    port_dlg_hold = (seconds > 0) ? (f32) seconds : 0.0f;
}

s32 portDlgIsOpen(void)
{
    return port_dlg_open;
}

void portDlgClose(void)
{
    port_dlg_open = FALSE;
    port_dlg_done = 0;
}

/** 1 = it closed this frame; portDlgSaidYes() says which way. */
s32 portDlgTick(void)
{
    s32 pick = port_dlg_pick;
    s32 moved;
    s32 i;

    if (!port_dlg_open)
    {
        return 0;
    }
    moved = (cursor_h_pos != port_dlg_cursor_h) || (cursor_v_pos != port_dlg_cursor_v);
    port_dlg_cursor_h = cursor_h_pos;
    port_dlg_cursor_v = cursor_v_pos;

    {   /* LEFT / RIGHT: the D-pad and C, the triggers (as Rare's erase box),
         * and the stick once per push with vanilla's thresholds, which also
         * carries the keyboard's A / D (video.c) */
        const s32 sx = joyGetStickX(PLAYER_1);
        s32 dir = 0;

        if (joyGetButtonsPressedThisFrame(PLAYER_1, L_JPAD | L_CBUTTONS | L_TRIG) != 0)
        {
            dir = -1;
        }
        else if (joyGetButtonsPressedThisFrame(PLAYER_1, R_JPAD | R_CBUTTONS | R_TRIG) != 0)
        {
            dir = 1;
        }
        if (sx > -0x20 && sx < 0x20)
        {
            port_dlg_stick_held = FALSE;
        }
        else if (!port_dlg_stick_held && (sx < -0x2D || sx >= 0x2E))
        {
            port_dlg_stick_held = TRUE;
            dir = (sx < 0) ? -1 : 1;
        }
        if (dir < 0)
        {
            pick = (pick > 0) ? pick - 1 : 0;
        }
        else if (dir > 0)
        {
            pick = (pick < port_dlg_n - 1) ? pick + 1 : port_dlg_n - 1;
        }
    }
    for (i = 0; moved && i < port_dlg_n; i++)
    {
        if ((port_dlg_bound[i].left <= cursor_h_pos) && (cursor_h_pos <= port_dlg_bound[i].right)
            && (port_dlg_bound[i].up <= cursor_v_pos) && (cursor_v_pos <= port_dlg_bound[i].down))
        {
            pick = i;
        }
    }
    if (pick != port_dlg_pick)
    {
        port_dlg_pick = pick;
        sndPlaySfx((struct ALBankAlt_s *) g_musicSfxBufferPtr, OPTION_CLICK2_SFX, NULL);
    }

    if (port_dlg_hold > 0.0f)
    {   /* held: the presses are read and dropped */
        port_dlg_hold -= portTickDelta / 60.0f;
    }
    else if (joyGetButtonsPressedThisFrame(PLAYER_1, A_BUTTON | Z_TRIG | START_BUTTON) != 0)
    {
        port_dlg_done = 1;
    }
    else if (joyGetButtonsPressedThisFrame(PLAYER_1, B_BUTTON) != 0)
    {
        port_dlg_done = -1;
    }
    frontUpdateControlStickPosition();
    if (port_dlg_done != 0)
    {
        port_dlg_open = FALSE;
        sndPlaySfx((struct ALBankAlt_s *) g_musicSfxBufferPtr, GUN_M60AMMGUN_3_SFX, NULL);
        return 1;
    }
    return 0;
}

/** 1 = they picked YES (the first answer) and meant it. Cancel is never a yes. */
s32 portDlgSaidYes(void)
{
    return port_dlg_done > 0 && port_dlg_pick == 0;
}

/** The answer they picked, by index; -1 = cancelled with B. */
s32 portDlgPick(void)
{
    return (port_dlg_done > 0) ? port_dlg_pick : -1;
}

/** The same window with no answers: a title and a dimmer note under it,
 *  drawn while something else owns the input (the rebind capture). */
Gfx *portDlgDrawNote(Gfx *DL, const char *title, const char *note)
{
    const s32 t = PORT_DLG_T;
    s32 th = 0, tw = 0, nh = 0, nw = 0;
    s32 w, l, x, y;

    textMeasure(&th, &tw, (char *) title, ptrFontZurichBoldChars, ptrFontZurichBold, 0);
    textMeasure(&nh, &nw, (char *) note, ptrFontZurichBoldChars, ptrFontZurichBold, 0);
    w = ((tw > nw) ? tw : nw) + (PORT_DLG_PAD * 2);
    if (w < PORT_DLG_W)
    {
        w = PORT_DLG_W;
    }
    l = (440 - w) / 2;
    DL = microcode_constructor_related_to_menus(DL, l, t, l + w, t + PORT_DLG_H, PORT_DLG_SHEET);
    x = l + (w / 2) - (tw / 2);
    y = t + 6;
    DL = textRender(DL, &x, &y, (char *) title, ptrFontZurichBoldChars, ptrFontZurichBold,
                    PORT_DLG_TEXT, viGetX(), viGetY(), 0, 0);
    x = l + (w / 2) - (nw / 2);
    y = t + PORT_DLG_ROW2;
    DL = textRender(DL, &x, &y, (char *) note, ptrFontZurichBoldChars, ptrFontZurichBold,
                    0xFFFFFFB0, viGetX(), viGetY(), 0, 0);
    return DL;
}

/** Draw it over whatever is underneath, rebuilding the hit boxes as it goes. */
Gfx *portDlgDraw(Gfx *DL)
{
    const s32 t = PORT_DLG_T;
    struct point2d textpos;
    struct point2d textsize;
    s32 w;
    s32 l;
    s32 i;
    s32 noteh = 0;   /* the note's height (0 = none) */

    /* Measure the question first: the box grows to fit long caller strings and stays centred,
     * while a short question still gets the exit prompt's exact 140x52 at x 150. */
    textsize.p[0] = 0;
    textsize.p[1] = 0;
    textMeasure(&textsize.p[1], &textsize.p[0], port_dlg_title, ptrFontZurichBoldChars, ptrFontZurichBold, 0);
    w = textsize.p[0] + (PORT_DLG_PAD * 2);
    if (port_dlg_note[0] != '\0')
    {   /* the note's own width and height, in the small font - several lines
         * grow the box (the match log notice, Murk 2026-11-20) */
        s32 nh = 0, nw = 0;

        textMeasure(&nh, &nw, port_dlg_note, ptrFontBankGothicChars, ptrFontBankGothic, 0);
        if (nw + PORT_DLG_PAD * 2 > w)
        {
            w = nw + PORT_DLG_PAD * 2;
        }
        noteh = (nh + 4 > PORT_DLG_NOTE_H) ? nh + 4 : PORT_DLG_NOTE_H;
    }
    if (w < PORT_DLG_W)
    {
        w = PORT_DLG_W;
    }
    if (port_dlg_n > 2 && w < PORT_DLG_W * 3 / 2)
    {
        w = PORT_DLG_W * 3 / 2;   /* three answers need the room */
    }
    l = (440 - w) / 2;

    DL = microcode_constructor_related_to_menus(DL, l, t, l + w,
                                                t + PORT_DLG_H + noteh, PORT_DLG_SHEET);

    textpos.p[1] = l + (w / 2) - (textsize.p[0] / 2);
    textpos.p[0] = t + 6;
    DL = textRender(DL, &textpos.p[1], &textpos.p[0], port_dlg_title, ptrFontZurichBoldChars, ptrFontZurichBold,
            PORT_DLG_TEXT, viGetX(), viGetY(), 0, 0);
    if (port_dlg_note[0] != '\0')
    {
        s32 nh = 0, nw = 0;

        textMeasure(&nh, &nw, port_dlg_note, ptrFontBankGothicChars, ptrFontBankGothic, 0);
        textpos.p[1] = l + (w / 2) - (nw / 2);
        textpos.p[0] = t + 6 + PORT_DLG_NOTE_H + 2;
        DL = textRender(DL, &textpos.p[1], &textpos.p[0], port_dlg_note, ptrFontBankGothicChars, ptrFontBankGothic,
                        0xFFFFFFB0, viGetX(), viGetY(), 0, 0);
    }

    for (i = 0; i < port_dlg_n; i++)
    {   /* index order, left to right: YES sits left, as the exit prompt has
         * always had it; a three-way box spreads evenly */
        char *text = (char *) port_dlg_answer[i];
        const s32 cx = l + (w * (2 * i + 1)) / (2 * port_dlg_n);
        char held[40];

        if (port_dlg_hold > 0.0f && i == 0)
        {   /* "OK (12)": the seconds until the box can be answered */
            s32 k = snprintf(held, sizeof(held) - 8, "%s", text);

            k = (k > (s32) sizeof(held) - 9) ? (s32) sizeof(held) - 9 : k;
            while (k > 0 && held[k - 1] == '\n')
            {
                k--;
            }
            snprintf(held + k, sizeof(held) - (size_t) k, " (%d)\n", (int) (port_dlg_hold + 0.999f));
            text = held;
        }

        textsize.p[0] = 0;
        textsize.p[1] = 0;
        textMeasure(&textsize.p[1], &textsize.p[0], text, ptrFontZurichBoldChars, ptrFontZurichBold, 0);
        textpos.p[1] = cx - (textsize.p[0] / 2);
        textpos.p[0] = t + PORT_DLG_ROW2 + noteh;

        port_dlg_bound[i].left = (f32) (textpos.p[1] - 6);
        port_dlg_bound[i].right = (f32) (textpos.p[1] + textsize.p[0] + 6);
        port_dlg_bound[i].up = (f32) (textpos.p[0] - 4);
        port_dlg_bound[i].down = (f32) (textpos.p[0] + textsize.p[1] + 4);

        if (port_dlg_pick == i && port_dlg_hold <= 0.0f)
        {
            DL = microcode_constructor_related_to_menus(DL, textpos.p[1] - 1, textpos.p[0] - 1,
                    textsize.p[0] + textpos.p[1] + 3, textsize.p[1] + textpos.p[0], PORT_DLG_PICK);
            DL = textRender(DL, &textpos.p[1], &textpos.p[0], text, ptrFontZurichBoldChars, ptrFontZurichBold,
                    -1, viGetX(), viGetY(), 0, 0);
        }
        else
        {
            DL = textRender(DL, &textpos.p[1], &textpos.p[0], text, ptrFontZurichBoldChars, ptrFontZurichBold,
                    PORT_DLG_TEXT, viGetX(), viGetY(), 0, 0);
        }
    }
    return DL;
}
