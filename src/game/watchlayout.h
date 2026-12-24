#ifndef _WATCHLAYOUT_H_
#define _WATCHLAYOUT_H_

/* Watch page positions and steps that more than one file reads: options.c
 * (Rare's pages and the hooks in them) and the port's watch pages and mouse
 * layer (port/src/menu_watch*.c). Plain constants, no dependencies. */

#define WATCH_VOL_ADJUST_STEP 1024

/* Right edge of a settings row in virtual px, shared by portWatchValueColumns
 * and the mouse hit test. Keep them the same: a gap let clicks fall through to
 * portWatchMouseTail, which flipped the watch to the next page. */
#define PORT_WATCH_ROW_RIGHT 305
/* game_options_index 0 and 1 are the volume sliders and the rows start at 2;
 * sub-pages keep that base and never focus the sliders, so one index serves all
 * three pages. Defined up here because the mouse layer needs it too. */
#define PORTWATCH_ROW_BASE 2
/* Raphnet page rows top to bottom: Rare's control style, the port's input
 * device picker, then Rare's controller row one row lower. Shared here by the
 * mouse layer, debug boxes, drawer and device row. */
#define PORTWATCH_STYLEROW_Y 0x1A
#define PORTWATCH_DEVROW_Y   0x2B
#define PORTWATCH_CTLROW_Y   0x3C
/* two seconds at the 60 Hz menu field: how long ANY controller button must
 * be held on a bind row to clear it */
#define PORTWATCH_UNBIND_FIELDS 120   /* two seconds of 60 Hz fields */
/* Value columns copied from the vanilla drawer so port rows line up with
 * Rare's; the mouse layer also uses them to decide which value was clicked.
 * Kept outside the GE_VIDEO guard because the drawer is built in any non-N64
 * build, including ones with no renderer. */
#define PORTWATCH_VAL3_X1 0xB4
#define PORTWATCH_VAL3_X2 0xE1
#define PORTWATCH_VAL3_X3 0x10E
#define PORTWATCH_VAL2_X1 0xC8
#define PORTWATCH_VAL2_X2 0xFA
/* a text row's hit band around its authored y; the drop-down drawer and the
 * scroll arrows (outside GE_VIDEO, like the columns above) line up on it too */
#define PORT_WATCH_ROW_ABOVE 3
#define PORT_WATCH_ROW_BELOW 11

#endif /* _WATCHLAYOUT_H_ */
