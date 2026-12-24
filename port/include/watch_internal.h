#ifndef WATCH_INTERNAL_H
#define WATCH_INTERNAL_H

/* What the port's watch pages share: the pages themselves (menu_watch.c),
 * the mouse layer over the watch (menu_watchmouse.c), the GE_WATCHPAGE harness
 * (harness_watch.c) and the hooks left in Rare's watch code in
 * src/game/options.c. Included after options.c's own includes. */

#include "port_watchpages.h" /* the port watch pages */
/* PORT: these declare functions this file called undeclared (implicit int on 64-bit) */
#include "bondinv.h"
#include "debugmenu_handler.h"
#include "lv.h"
#include "mp_music.h"
#include "objective_status.h"
#include <string.h>
/* gun.h / gunfire.c - gun.h itself clashes here (both define WatchContButtonPositions) */
Gfx *gunDrawWatchAmmoDisplay(Gfx *gdl);
Gfx *set_enviro_fog_for_items_in_solo_watch_menu(Gfx *gdl, ITEM_IDS itemid, Mtxf *mtx, s32 arg3, s32 arg4);
Gfx *watchRenderController(Gfx *gdl, Mtxf *basemtx, s32 envcolour, bool animatebuttons, struct WatchContButtonPositions *buttonpositions, s8 *contpadnum);
Gfx *watchRenderControllerOpaque(Gfx *gdl, Mtxf *basemtx, bool animatebuttons, struct WatchContButtonPositions *buttonpositions, s8 *contpadnum);
ITEM_IDS getCurrentPlayerWeaponId(GUNHAND hand);
void currentPlayerUnEquipWeaponWrapper(enum GUNHAND hand, enum ITEM_IDS weapid);
/* Defined further down, next to the vanilla page drawer they replace; the
 * watch MOUSE layer needs them a few thousand lines earlier. */
extern s32 g_portWatchPage;
Gfx *portWatchDrawRows(Gfx *gdl);
void portWatchRowNavigate(void);
void portWatchResetPage(void);
void portWatchGotoSubPage(s32 page);
void portWatchStepRow(s32 row, s32 dir);
s32  portWatchActivateRow(void);
void watch_play_beep_sound(void);   /* vanilla, defined below: a bind row's key-text click runs the same A/Z fallback */
s32  portWatchCurrentRow(void);
s32  portWatchRowsOnPage(void);
s32  portWatchIndexLimit(void);
s32  portWatchIndexFirst(void);
void portWatchHarnessTick(void);

s32  portWatchValuesFitPublic(s32 page, s32 row, s32 count);
s32  portWatchRowDropdown(s32 page, s32 row);
extern s32 portReturnStartThisTick(void); /* video.c: START came from Return alone; weak 0 headless */
s32  portWatchValueColumnHit(s32 page, s32 row, s32 count, f32 mx);
f32  portWatchValueSplitX(s32 page, s32 row);
s32  portWatchRowY0(void);
s32  portWatchRowSlots(void);

/* MUSIC / FX bar position in watch-model z, moved down onto each bar's own
 * label (Rare drew it a line above). Shared by the drawers and the mouse hit
 * box, so keep it as the single definition. */
#define PORTWATCH_BAR_MUSIC_Z (-253.0f)
#define PORTWATCH_BAR_FX_Z    (-183.0f)
#define PORTWATCH_BAR_H       20.0f
/* The bar starts to the right of its label instead of running through the label
 * text. The right edge stays where Rare had it (-167 + 468 = 301). */
#define PORTWATCH_BAR_X       (-167.0f)
#define PORTWATCH_BAR_W       468.0f
s32  portWatchVisibleRows(void);
s32  portWatchScrollOffset(void);
void portWatchScrollFollow(void);
s32  portWatchWheelScroll(s32 notches); /* 1 = the wheel was used to scroll the view */
void portWatchEnterControllerTab(void);
s32  portWatchRaphnetView(void);
/* the Control tab's "input" row: press a button on the device (further down) */
void portWatchAssignBegin(void);
s32  portWatchAssignTick(void);
s32  portWatchAssignSwallowing(void);
void portWatchAssignSwallowPoll(void);
s32  portWatchModalBack(void);
void portInputAssignCancel(void); /* input_pc.c - used above its extern further down */
Gfx *portWatchDrawDeviceRow(Gfx *gdl);
s32  portWatchRaphnetDeviceRowFocused(void);
void portWatchDeviceRowNavigate(void);
void portWatchRaphnetNavigate(void);
/* Set when the mouse (hover or click) placed the highlight this frame, so
 * portWatchScrollFollow must not scroll rows out from under a resting pointer.
 * Declared here, outside the GE_VIDEO mouse block, because
 * portWatchScrollFollow also builds without it. */

/* The input row asks you to press a button on the device (input_pc.c
 * portInputAssign*, shared with the folder), pinning it to this player's slot
 * (padN= in midas.ini). While armed it owns the Control tab's tick like a bind
 * capture; it times out, and leaving the page cancels it. */
extern void portInputAssignCancel(void);

extern s32 portWatchMenuField(void);

extern s32 sPortWatchHarnessDraw;
extern s32 sPortWatchIndexByMouse;
extern u32 watch_screen_index ;
extern u32 controller_options_index ;
extern u32 game_options_index ;
extern s32 mission_brief_index ;
extern s32 D_800409A4 ;
extern s32 watch_item_is_actively_selected ;
extern s32 g_curWatchItemIndex ;
extern f32 watch_inventory_cursor_pos ;
extern s32 D_800409C4 ;
extern s32 D_800409D8 ;
extern s32 g_WatchBackgroundGreen ;
#ifdef GE_VIDEO
extern s32 g_portWatchHoverTab ;
extern s32 g_portWatchInvTextWidth ;
extern s32 sPortWatchAteClick;
extern s32 sPortWatchDrag;
#endif
extern s32 g_portWatchPage ;

void portWatchGotoPage(s32 page);
#ifdef GE_VIDEO
s32 portWatchDbg(void);
void portWatchSliderBox(s32 row, f32 *l, f32 *t, f32 *r, f32 *b);
void portWatchSliderTrack(s32 row, f32 *x0, f32 *x1);
f32 portWatchBarFill(f32 t);
s32 portWatchTakeClick(void);
void portWatchMouseTick(void);
Gfx *portWatchMouseDraw(Gfx *gdl);
#endif
void watch_play_beep_sound(void);
void reset_watch_item_is_actively_selected(void);
void set_controlstick_lr_disabled(void);
s32 sub_GAME_7F0A4FB0(void);
s32 sub_GAME_7F0A4FEC(void);
void disable_watch_stick_y_nav_ready(void);
s32 sub_GAME_7F0A5088(void);
s32 sub_GAME_7F0A50C4(void);
Gfx *draw_options_labels(Gfx *gdl, s32 x, s32 y, char *text, u32 colour, s32 outlined, u32 outlinecolour, s32 centre, s32 drawbg, u32 bgcolour, s32 rightalign);
void game_option_select_value(u32 *param_1, u32 param_2);
Gfx *draw_toggle_option_values(Gfx *gdl, s32 y, s32 option_index, u32 state);
s32 portWatchRowsOnPage(void);
s32 portWatchRowY0(void);
s32 portWatchRowSlots(void);
s32 portWatchVisibleRows(void);
s32 portWatchScrollOffset(void);
s32 portWatchWheelScroll(s32 notches);
void portWatchScrollFollow(void);
s32 portWatchIndexLimit(void);
s32 portWatchIndexFirst(void);
s32 portWatchCurrentRow(void);
void portWatchGotoSubPage(s32 page);
void portWatchResetPage(void);
s32 portWatchModalBack(void);
s32 portWatchActivateRow(void);
void portWatchStepRow(s32 row, s32 dir);
s32 portWatchRowDropdown(s32 page, s32 row);
void portWatchDropAnchor(s32 row);
s32 portWatchDropVisible(void);
void portWatchDropBox(s32 rowy, s32 *x0, s32 *y0, s32 *w, s32 *vis);
s32 portWatchValueColumnHit(s32 page, s32 row, s32 count, f32 mx);
f32 portWatchValueSplitX(s32 page, s32 row);
Gfx *portWatchDrawRows(Gfx *gdl);
void portWatchEnterControllerTab(void);
void portWatchAssignBegin(void);
s32 portWatchAssignSwallowing(void);
void portWatchAssignSwallowPoll(void);
s32 portWatchAssignTick(void);
s32 portWatchRaphnetView(void);
Gfx *portWatchDrawDeviceRow(Gfx *gdl);
s32 portWatchRaphnetDeviceRowFocused(void);
void portWatchDeviceRowNavigate(void);
void portWatchRaphnetNavigate(void);
void portWatchHarnessTick(void);
void portWatchRowNavigate(void);

#endif /* WATCH_INTERNAL_H */
