/* GE_WATCHPAGE: parks the open watch on one page so a headless run can
 * photograph it. Moved out of src/game/options.c. */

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

/** Debug: GE_WATCHPAGE="tab[,subpage[,row[,selected]]]" parks the open watch on
 * one page every tick so headless captures can photograph it (open the watch
 * first, e.g. with GE_JOYPORT_AUTO="watch_objectives:<poll>"). Never set in
 * midas.ini. */
void portWatchHarnessTick(void)
{
    static s32 shown = 0;   /* a draw has shown the stepped (pending) value */
    static s32 parsed = -1;
    static s32 tab = -1;
    static s32 sub = PORTWATCH_GENERAL;
    static s32 row = -1;
    static s32 sel = 0;
    /* 5th/6th fields: step the selected row n times, then Accept it on the
     * NEXT tick. The resolution row applies only on Accept, and there is no
     * other way to exercise that without a keyboard. */
    static s32 step = 0;
    static s32 accept = 0;
    static s32 stepped = 0;

    if (parsed < 0)
    {
        const char *e = getenv("GE_WATCHPAGE");

        parsed = 0;
        if (e != NULL && e[0] != 0)
        {
            parsed = 1;
            sscanf(e, "%d,%d,%d,%d,%d,%d", &tab, &sub, &row, &sel, &step, &accept);
        }
    }
    if (!parsed)
    {
        return;
    }
    { /* Debug: GE_WATCHDEV=raphnet puts the Control tab's device picker on the
       * raphnet adapter so the vanilla page can be photographed headlessly.
       * Needs the adapter plugged in; otherwise the picker is left alone. */
        static s32 devdone;
        const char *d = getenv("GE_WATCHDEV");

        /* Re-asserted every tick while a raphnet device exists, because
         * entering the Control tab resets the picker to the player's own
         * device. With no raphnet it's left alone. */
        if (d != NULL && d[0] == 'r' && !portWatchDeviceIsRaphnet(portWatchDevice()))
        {
            s32 k;
            s32 have = 0;

            for (k = 1; k < portInputDeviceCount(); k++)
            {
                have |= portInputDeviceIsRaphnet(k);
            }
            for (k = 0; have && k < 8 && !portWatchDeviceIsRaphnet(portWatchDevice()); k++)
            {
                portWatchDeviceStep(1);
            }
            if (!devdone && !portWatchDeviceIsRaphnet(portWatchDevice()))
            {
                portWatchDeviceValidate();
            }
            devdone = 1;
        }
    }
    if (tab >= 0 && tab < WATCH_NUMBER_SCREENS)
    {
        /* Go through the L/R page-flip routine rather than assigning the index,
         * because each page has its own watch zoom. Forcing the index alone
         * gives the right page at the wrong zoom, with the volume bars off
         * their labels. */
        portWatchGotoPage(tab);
    }
    /* both tabs the port pages own; the Control tab's pages are
     * PORTWATCH_CONTROLLER and PORTWATCH_CONTROLLER_MORE */
    if (watch_screen_index != WATCH_INDEX_GAME_OPTIONS
        && watch_screen_index != WATCH_INDEX_CONTROL_OPTIONS)
    {
        return;
    }
    if (sub >= 0 && sub < PORTWATCH_PAGES)
    {
        g_portWatchPage = sub;
        portWatchPageEntered(sub);   /* parked, not opened: do what opening it does (idempotent) */
    }
    if (row >= 0)
    {
        game_options_index = PORTWATCH_ROW_BASE + row;
    }
    watch_item_is_actively_selected = sel ? 1 : 0;

    { /* On a row with a drop-down, `sel` opens the list (as A now does), `step`
       * moves inside it and `accept` picks. Same three fields, so existing
       * recipes still work. */
        const s32 hrow = (s32) game_options_index - PORTWATCH_ROW_BASE;

        if (sel && hrow >= 0 && portWatchRowDropdown(g_portWatchPage, hrow)
            && !portWatchDropIsOpen())
        {
            portWatchDropOpen(g_portWatchPage, hrow);
            portWatchDropAnchor(hrow);
        }
        /* `sel` on a BIND row arms the key capture, the way A does - so
         * GE_WATCHBINDKEY has something to be captured into */
        if (sel && hrow >= 0 && !portWatchBindCaptureActive()
            && portWatchRowKind(g_portWatchPage, hrow) == PWROW_BIND)
        {
            portWatchBindCaptureBegin(g_portWatchPage, hrow);
        }
        if (portWatchDropIsOpen())
        {
            watch_item_is_actively_selected = 0; /* the list IS the edit mode */
        }
    }

    if (step != 0 && !stepped)
    {
        const s32 dir = (step > 0) ? 1 : -1;
        s32 k = (step > 0) ? step : -step;

        while (k-- > 0)
        {
            if (portWatchDropIsOpen())
            {
                portWatchDropMove(dir);
                portWatchDropScrollFollow(portWatchDropVisible());
            }
            else
            {
                portWatchRowStep(g_portWatchPage, (s32) game_options_index - PORTWATCH_ROW_BASE, dir);
            }
        }
        stepped = 1;
        return; /* let one frame draw the PENDING value before accepting */
    }
    if (accept && stepped)
    {   /* the accept is the first TICK after a draw showed the
         * pending value - the same frame's draw call used to commit it */
        if (sPortWatchHarnessDraw)
        {
            shown = 1;
            return;
        }
        if (!shown)
        {
            return;
        }
        accept = 0;
        if (portWatchDropIsOpen())
        {
            portWatchDropChoose();
        }
        else if (portWatchRowKind(g_portWatchPage, (s32) game_options_index - PORTWATCH_ROW_BASE) == PWROW_DEVICE)
        {
            portWatchAssignBegin();   /* the "input" row: photograph "press a button" */
        }
        else
        {
            portWatchResCommit();
            portWatchDeferCommit();
        }
    }
}
