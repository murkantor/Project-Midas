#ifndef MENU_INTERNAL_H
#define MENU_INTERNAL_H

/* What the port's frontend menus share: the options sheets (menu_sheet.c),
 * the online screens (menu_net.c), the on-screen keyboard (menu_osk.c), the mod
 * browser (menu_mods.c), the per-player options panel (menu_ppo.c), the
 * multiplayer setup lists (menu_mpsetup.c, menu_mpcheats.c), the modal box
 * (menu_dialog.c), the launch harness (harness_launch.c) and the hooks left in
 * Rare's menus in src/game/front.c. Included after front.c's own includes. */

#define PORT_DLG_W        140   /* a MINIMUM: a long question widens the box */
#define PORT_DLG_PAD      12    /* clear space either side of the question */
#define PORT_DLG_H        52
#define PORT_DLG_T        135
#define PORT_DLG_ROW2     27    /* answers, down from the box top */
#define PORT_DLG_SHEET    0x000000B4 /* black @ ~70%: the erase popup's 20% was hard to read over the wallets */
#define PORT_DLG_PICK     0xFFFFFF60 /* the picked answer: white @ ~38% - a black box vanished on the dark sheet */
#define PORT_DLG_TEXT     0xEBD879FF


extern void portVideoBindCaptureCancel(void);
extern s32 portVideoBindCaptureTake(char *out, s32 len);

extern s32 portInputPadCaptureTick(void);
extern s32 portInputPadCaptureTake(char *out, s32 len);
extern s32 portInputPadCaptureHoldLong(void);
extern void portInputPadCaptureCancel(void);

enum { PORT_SHEET_GAMEPLAY, PORT_SHEET_CONTROL, PORT_SHEET_DISPLAY, PORT_SHEET_CREDITS,
       PORT_SHEET_PLAYER, PORT_SHEET_BINDS, PORT_SHEET_VIDEO, PORT_SHEET_AUDIO, PORT_SHEET_GRAPHICS,
       PORT_SHEET_GENERAL, PORT_SHEET_HUD,
       PORT_SHEET_MOUSEKB, PORT_SHEET_PAD, PORT_SHEET_CTLGENERAL, PORT_SHEET_PORTOPTS,
       /* MULTIPLAYER OPTIONS: opened from the MP setup
        * screen's last row, NOT from the Options folder - portSheetLeave sends
        * it back there. The settings multiplayer keeps apart from solo. */
       PORT_SHEET_MPOPTS,
       /* CLASSIC: which parts Classic Mode applies, opened from VIDEO's middle tab */
       PORT_SHEET_CLASSIC,
       /* GYRO: a pad's gyro aiming, opened from the player's page (a pad with a gyro only) */
       PORT_SHEET_GYRO,
       /* MP CHEATS: every solo cheat for multiplayer, opened from Gameplay Options */
       PORT_SHEET_MPCHEATS,
       /* HAPTICS AND LIGHTS: a pad's rumble, triggers, light and touchpad */
       PORT_SHEET_HAPTICS,
       /* RENDERER: Power Preset, VSync and the next-start renderer / HDR rows,
        * opened from VIDEO's last row (VIDEO had outgrown its one page, and its
        * middle tab is CLASSIC, so it has no NEXT) */
       PORT_SHEET_RENDERER,
       /* HD: HD Font, HD Models - opened from VIDEO beside RENDERER (Murk 2026-12-22) */
       PORT_SHEET_HD,
       /* TWEAKS and FIXES: Port Options' two sub-pages (Murk 2026-11-01). TWEAKS
        * changes the game beyond the original; FIXES corrects Rare's bugs. */
       PORT_SHEET_TWEAKS, PORT_SHEET_FIXES,
       /* SOUNDTRACK: Gameplay Options' top tab (Murk 2026-12-07, Perfect Dark's
        * Soundtrack menu) - a deathmatch's music and a preview of each track
        * (port_soundtrack.c). Before ONLINE: it is the folder's, not a netplay sheet. */
       PORT_SHEET_SOUNDTRACK,
       /* RANDOM ARENAS: Random's pool and its Mirror / Tweaked switches, opened by the ? frame of
        * the arena grid (front.c "RANDOM'S POOL"); rows are SHROW_SOUNDTRACK's, served by front.c */
       PORT_SHEET_MPRANDOM,
       PORT_SHEET_COUNT };

        /* GAMEPLAY OPTIONS is not drawn: the two-column sheet has no heading.
         * One title per sheet kind, in enum order: a missing one is a NULL
         * string and crashes the page's first draw. */
#define PORT_SHEET_IS_NET(k) 0

#define PORT_SHEET_LABEL_X    0x37
#define PORT_SHEET_VALUE_X    0xBE
#define PORT_SHEET_TITLE_Y    0x21
#define PORT_SHEET_ROW_Y0     0x35
#define PORT_SHEET_ROW_PITCH  0x14  /* Rare's cheat page */
#define PORT_SHEET_PAGE_ROWS  13    /* Rare's cheat page shows twelve; VIDEO needs thirteen */
/* Two-column sheets (Gameplay Options) have no APPLY row and no heading,
 * so each column also uses the heading's and APPLY's lines: 14 rows. */
#define PORT_SHEET_TWOCOL_ROWS 14
#define PORT_SHEET_TWOCOL_Y0   (PORT_SHEET_ROW_Y0 - PORT_SHEET_ROW_PITCH)
#define PORT_SHEET_APPLY_SLOT 13    /* the pinned APPLY CHANGES row, after the page's rows */
#define PORT_SHEET_SLOTS      14    /* slots 0..12 are rows, 13 is APPLY */
#define PORT_SHEET_LAST_Y     (PORT_SHEET_ROW_Y0 + 12 * PORT_SHEET_ROW_PITCH)   /* 293: Rare's last line; no row goes lower */
#define PORT_SHEET_LIST_LINES 13    /* a drop-down list's window: the slot lines from the first row to y 293 */
#define PORT_SHEET_ROWS_MAX   1280 /* the CONTROL page carries the whole bind list; MODS every mod (1024) + a heading a page */
#define PORT_SHEET_LIST_MAX   128   /* a row with more values than this steps instead of listing (gyro speed: 100) */
#define PORT_SHEET_LIST_PAD   4
#define PORT_SHEET_COL_PENDING 0xA00000FF /* a picked-but-not-applied value, and APPLY while one waits */
#define PORT_SHEET_COL_DIM     0x70       /* an unavailable row */
#define PORT_SHEET_COL_LIST_EDGE 0x000000C0
#define PORT_SHEET_COL_LIST_BG   0xEDE4C4FF /* opaque paper, so the rows under the list do not show through */
#define PORT_SHEET_COL_LIST_LIVE 0x00000032 /* the value in use: the folder's own highlight band */
#define PORT_SHEET_COL_LIST_HOT  0x000000A0 /* the entry under the cursor: white text on a dark band */
#define PORT_SHEET_ANIM_W 0.30f
#define PORT_SHEET_ANIM_H 0.22f
/* SETTING HELP ([display] setting_help): the highlighted row's line from
 * port_option_help.c, in the drop-down list's panel along the sheet's foot.
 * Two lines of the sheet's font, else three of the watch's small font. */
#define PORT_SHEET_HELP_X0     (PORT_SHEET_LABEL_X - PORT_SHEET_LIST_PAD - 1)
#define PORT_SHEET_HELP_X1     0x178   /* clear of the tabs (390) */
#define PORT_SHEET_HELP_Y0     0x124   /* rows on a page must end above this */
#define PORT_SHEET_HELP_Y1     0x147   /* the frontend picture ends at 330 */
#define PORT_SHEET_HELP_LINES  2
#define PORT_SHEET_HELP_PITCH  14
#define PORT_SHEET_HELP_SMALL_LINES 3
#define PORT_SHEET_HELP_SMALL_PITCH 10
#define PORT_SHEET_HELP_PITCH_MIN 16   /* rows never closer than this to make room */

#define PORT_NET_BAND_TOP_ROWS 7
#define PORT_NET_BAND_RULE_Y   (PORT_SHEET_ROW_Y0 + 7 * PORT_SHEET_ROW_PITCH)
#define PORT_NET_BAND_NAMES_Y  (PORT_SHEET_ROW_Y0 + 8 * PORT_SHEET_ROW_PITCH)
#define PORT_NET_BAND_CHAT_Y   (PORT_SHEET_ROW_Y0 + 10 * PORT_SHEET_ROW_PITCH)
#define PORT_NET_BAND_CHAT_X   0x70
#define PORT_NET_BAND_CHAT_Y0  (PORT_NET_BAND_CHAT_Y - 2)
#define PORT_NET_BAND_CHAT_Y1  (PORT_SHEET_HELP_Y0 - 2)
#define PORT_NET_BAND_X1       0x178
#define PORT_NET_BAND_NAMES_PER_LINE 4

extern const char *portOptKey(s32 i);

extern const char *portOptLabel(s32 i);

extern void portOptSaveHold(s32 on);

#ifdef GE_VIDEO
extern s32 portMouseWheelSteps(void);
#else
#define portMouseWheelSteps() 0
#endif

enum { SHROW_OPT, SHROW_RES, SHROW_XHAIR, SHROW_LAYOUT, SHROW_SAVELAYOUT, SHROW_DELLAYOUT,
       SHROW_MANAGELAYOUT, /* save / delete / cancel popup */
       SHROW_BINDDEV, SHROW_BINDMODE, SHROW_CTRLSTYLE, SHROW_BIND, SHROW_PLAYERPICK,
       SHROW_GOBINDS, SHROW_GOSHEET,
       SHROW_DEVNAME, /* the device's name, on the line under Input Device - text, takes no input */
       SHROW_RESETBINDS, /* the rebind page's Reset to Default */
       SHROW_COLBREAK, /* two-column sheets: the rows after it start the right column (no row of its own) */
       SHROW_SOUNDTRACK, /* SOUNDTRACK: bind -1 the mode, -2 Select All, -3 Randomize, else a track number (port_soundtrack.h) */
       SHROW_HEADING /* a column's heading (Gameplay Options): its label over a rule, takes no input */ };

extern const char *portInputDeviceLabel(s32 dev);

extern int         strncmp(const char *str1, const char *str2, size_t n); /* src/str.h */

extern s32 portInputLayoutCount(void);
extern const char *portInputLayoutName(s32 i);

extern s32 portInputLayoutApply(s32 dev, s32 i);

extern const char *portInputLayoutShown(s32 dev);   /* input_pc.c: picked, else the seeded one */

#define PORT_XHAIR_COUNT ((s32)(sizeof(port_xhair_rgb) / sizeof(port_xhair_rgb[0])))

/* `label` overrides the option table's own row text on this sheet only - the
 * watch shares that table and keeps its wording (NULL = the table's).
 * `page` is what a SHROW_GOSHEET row opens; the other kinds leave it 0. */
struct PortSheetRow { s32 kind; const char *key; const char *label; s32 page; };

/* measured on the capture: the longest left label ("Shoot-Through Fix") ends
 * at x 174, the longest right one ("Spawn with Weapon") at 352, OFF is 26 wide */
/* The long labels go in the left column and the cheats in the right, so the
 * column split sits further right, and the whole block is shifted 5 units left. */
#define PORT_SHEET_TWOCOL_SHIFT  5
#define PORT_SHEET_COL1_LABEL_X  (PORT_SHEET_LABEL_X - PORT_SHEET_TWOCOL_SHIFT)
/* Two EQUAL columns (Murk 2026-11-19), 8 apart, over the same span as before:
 * left 50..210, right 218..379. GE_LABELAUDIT=1 measured the left labels
 * against it; only "Spawn with Weapon" ran over (renamed "Start Armed"). */
#define PORT_SHEET_COL1_VALUE_R  ((PORT_SHEET_COL1_LABEL_X + PORT_SHEET_COL2_VALUE_R - 8) / 2)   /* right edge of a left-column value */
#define PORT_SHEET_COL2_LABEL_X  (PORT_SHEET_COL1_VALUE_R + 8)   /* 8 past the left column's values */
#define PORT_SHEET_COL2_VALUE_R  (0x180 - PORT_SHEET_TWOCOL_SHIFT)  /* clear of the tabs (390) */

#define PORT_SHEET_DEVNAME_INDENT 0x0C
#define PORT_SHEET_RULE_R         0x170        /* the Control sheet's player rules end clear of the tabs */
#define PORT_SHEET_COL_RULE       0x00000070   /* black @ ~44%: a pencil line on the paper */
#define PORT_SHEET_DEVNAME_MAXW   (0x170 - PORT_SHEET_LABEL_X - PORT_SHEET_DEVNAME_INDENT)   /* clear of the tabs */



















#define PORT_OSK_COLS     10
#define PORT_OSK_CHARROWS 4
#define PORT_OSK_ROWS     6      /* 4 character rows + the wide row + "type with keyboard" */
#define PORT_OSK_ROW_WIDE 4
#define PORT_OSK_ROW_TYPE 5
/* Names are capped at 21 characters (+ terminator), deliberately more than the
 * field shows (about twelve of the widest glyph), so the field scrolls and
 * marks the overflow instead. */
#define PORT_OSK_MAXLEN   22
/* ...but a chat line is longer (Murk: the pad's chat was cut at 22): the
 * buffer holds the chat limit, and each open says its own cap
 * (port_osk_maxlen; portOskOpenLong). The field scrolls as it always did. */
#define PORT_OSK_BUF      (80 + 2)   /* NET_CHAT_MAX + the terminator, + 1 spare */
/* What the field shows when the head of the name has scrolled off. The
 * keyboard cannot type '<' - its charset is 0-9 A-Z space ? ! . - so this can
 * never be mistaken for part of the name, which a leading "..." could be. */
#define PORT_OSK_MORE     "<"

#define PORT_OSK_CHARS (portOskSmallFont() ? ptrFontBankGothicChars : ptrFontZurichBoldChars)
#define PORT_OSK_FONT  (portOskSmallFont() ? ptrFontBankGothic : ptrFontZurichBold)
/* The cell is 20 wide in both fonts, so the name field (always drawn in the
 * frontend font) has room for twelve of the widest glyph. Only the width is
 * shared; the small font keeps its shorter cells so the panel fits a
 * split-screen viewport. */
#define PORT_OSK_CELL_W 20
#define PORT_OSK_CELL_H (portOskSmallFont() ? 11 : 15)
/* the head holds the title and the name field, and the FIELD IS ALWAYS THE
 * FRONTEND FONT, so there has to be room for that font even when the grid
 * is drawn in the small one */
#define PORT_OSK_HEAD   (portOskSmallFont() ? 32 : 36)
#define PORT_OSK_PAD    8   /* panel edge to the first cell */
#define PORT_OSK_COL_CAPS     0xA00000A0  /* caps is on */
#define PORT_OSK_COL_CAPS_HOT 0xD00000E0  /* ...and pointed at */

/* The analog stick drives the keyboard selector in discrete steps (the
 * crosshair stays pinned), since most players reach for the stick, not the
 * D-pad. Its deadzone is much larger than the number ramp's so a resting thumb
 * never types a wrong character; a held push repeats faster the further it is
 * pushed. */
#define PORT_OSK_STICK_DEAD   18   /* of 70: a deliberate push, not a lean */
#define PORT_OSK_STICK_FULL   70
#define PORT_OSK_REPEAT_FIRST 0.34f /* held: the pause before it starts repeating */
#define PORT_OSK_REPEAT_SLOW  0.24f /* a push just past the deadzone */
#define PORT_OSK_REPEAT_FAST  0.07f /* a push to the rim */

#ifdef GE_VIDEO
extern void portTextInputStart(void);
extern void portTextInputStop(void);
extern void portTextInputPoll(char *chr, s32 *key);
extern s32 portVideoCapsState(void);   /* 1 = shift or caps is on right now */
#define PORTTEXT_BACKSPACE 1
#define PORTTEXT_ACCEPT    2
#define PORTTEXT_CANCEL    3
#else
#define portTextInputStart()
#define portTextInputStop()
#define portTextInputPoll(c, k) do { if (c) *(c) = 0; if (k) *(k) = 0; } while (0)
#define portVideoCapsState() 0
#define PORTTEXT_BACKSPACE 1
#define PORTTEXT_ACCEPT    2
#define PORTTEXT_CANCEL    3
#endif

#define PORT_PRESET_ROW_LTK   4      /* mission_difficulty_highlighted for the rows (this screen only) */
#define PORT_PRESET_ROW_DLTK  5

/* LIMITS (the MP setup's Limits screen, which replaced the Character row): the
 * time limit in minutes, the kill limit and the lives, 0 = none for each.
 * Game Length's presets write the first two. YOLT keeps Rare's two lives and
 * no limits, and flag tag has no kill limit. Demo playback uses Rare's
 * game_length, which the demo records. */
enum { PORT_LIM_TIME, PORT_LIM_KILLS, PORT_LIM_LIVES, PORT_LIM_COUNT };

/* menu 13's pick mode - the Game Length / Weapons lists (see portMpPickOpen) */
enum { PORT_MP_PICK_SCENARIO, PORT_MP_PICK_LENGTH, PORT_MP_PICK_WEAPONS,
       PORT_MP_PICK_CUSTOM, PORT_MP_PICK_EDIT,     /* the Weapons list's CUSTOM tab (portWset*) */
       PORT_MP_PICK_LIMITS,                        /* the Game Limits screen (portLim*) */
       PORT_MP_PICK_SETTINGS };                    /* Load / Save Settings (portMpSet*) */
#define PORT_SCEN_LISTED SCENARIO_2v2   /* Scenario's list: Rare's first five (teams are on Game Limits) */

/* The stick-held step waits for the slide to settle (prev == cur), not just for
 * its offset to be 0, since a keyboard A / D is both a C-button edge and a full
 * stick push and would otherwise step two portraits a tap; held-stick pacing is
 * unchanged. */
#define MPCHARSEL_SLIDE_IDLE(i) (mp_char_prev_select_player[i] == mp_char_cur_select_player[i])

extern const char *portInputDeviceLabel(s32 dev);

extern void portJoyPortPadOptSet(s32 pad, s32 which, s32 v);
extern s32 portProfileCount(void);
extern void portProfileRescan(void);
extern const char *portProfileName(s32 i);

extern s32 portProfileLoad(s32 player, s32 i);
extern s32 portProfileSave(s32 player, const char *name);

extern s32 portPlayerLookUpright(s32 player);   /* options.c: 1 upright, 0 reverse */
extern s32 portPlayerLookAhead(s32 player);     /* options.c: 1 on, 0 off */

extern void portMpWeaponCustomApply(const s32 items[8]);

extern void portWsetSetCurrent(const char *name);

#define PORT_WSET_LIST_LOAD 8          /* port_wset_list_slot: Load Set's list of saved sets, not a slot's */
#define PORT_MPSET_LIST_LOAD 9         /* ...Load Settings' list of saved settings */
#define PORT_LIM_LIST_BASE  10         /* ...+ field (time / kills / lives): a limit's values, on Game Limits */
#define PORT_LIM_VALUE_X  (0x39 + 0x5C)   /* the Game Limits screen's value column */
#define PORT_MPSET_VALUE_X (0x39 + 0x78)  /* Load / Save Settings' value column (the name) */
#define PORT_MP_WEAPONSET_CUSTOM_IDX 14   /* mp_weapon.c PORT_MP_WEAPONSET_CUSTOM */

extern void portMpSetRescan(void);

enum { PORT_SCEN_BASE, PORT_SCEN_TIME, PORT_SCEN_KILLS, PORT_SCEN_LIVES, PORT_SCEN_FIELDS };

#define PORT_CHEAT_COUNT ((s32)(sizeof(port_cheat_ids) / sizeof(port_cheat_ids[0])))

/* Rare's tables in front.c */
extern struct mp_stage_setup multi_stage_setups[PORT_MP_STAGES_CAP];
extern s32 num_chars_selectable_mp;
/* the mouse owns the menu crosshair: no snapping it to a row (front.c; always allowed without a window) */
#ifdef GE_VIDEO
s32 frontCursorSnapAllowed(void);
#else
#define frontCursorSnapAllowed() 1
#endif

extern struct MP_game_length_settings multi_game_lengths[8] ;
extern struct mp_stage_playercount mp_player_counts[MPSCENARIOS_MAX];   /* a row a scenario (a fixed 9 here silently cut front.c's table to nine rows) */
extern const char *const port_sheet_title[PORT_SHEET_COUNT] ;
extern s32 port_sheet_kind ;
extern s32 port_sheet_depth;
extern s32 port_credits_roll;
extern const s32 port_xhair_rgb[10] ;
extern const char *const port_xhair_name[10] ;
extern const struct PortSheetRow port_sheet_rows_mpopts[];   /* unsized: a fixed size here cut the table's tail (2026-12-17) */
extern const s32 port_sheet_rows_mpopts_count;
extern s32 port_sheet_rows;
extern s32 port_sheet_row_kind[PORT_SHEET_ROWS_MAX];
extern s32 port_sheet_row_opt[PORT_SHEET_ROWS_MAX];
extern const char *port_sheet_row_label[PORT_SHEET_ROWS_MAX];
extern s32 port_sheet_page;
extern s32 port_sheet_pages;
extern s32 port_sheet_highlighted ;
extern s32 port_sheet_row_bind[PORT_SHEET_ROWS_MAX];
extern s32 port_mpcheat_tab;
extern s32 port_mpcheat_hl ;
extern s32 port_sheet_edit_row ;
extern s32 port_osk_open;
extern s32 port_osk_caps ;
extern s32 port_osk_typing;
extern s32 port_osk_done;
extern char port_osk_text[PORT_OSK_BUF];
extern s32 port_mp_lim[PORT_LIM_COUNT] ;
extern s32 port_mp_teams_on;
extern s32 port_mp_team[MAX_PLAYER_COUNT] ;
extern s32 port_mp_team_count;                          /* Game Limits' number of teams, 2-4 */
extern s32 port_mp_team_random[MAX_PLAYER_COUNT];       /* a player's row says Random */
void portMpTeamsRoll(s32 present);                      /* a match's start: the Random players dealt */
void portMpTeamPicksFromSides(void);
extern s32 port_mp_pick ;
extern s32 port_mp_pick_hover ;
extern s32 port_mpopt_leave_ask;
extern s32 port_mpopt_note;
extern s32 port_mpopt_chat_osk;
extern const s32 port_cheat_ids[4] ;
extern s32 port_cheat_tab;
extern s8 port_cheat_row_locked[CHEAT_INVALID];
extern s32 port_cheat_rows ;
extern s32 port_cheat_y0 ;
extern s32 g_portCreditsSkipParade;

Gfx *frontPrintText(Gfx *gdl, s32 *x, s32 *y, s8 *text, s32 second_font_table, s32 first_font_table, s32 arg6, s32 view_x, s32 view_y, s32 arg9, s32 arga);
void frontUpdateControlStickPosition(void);
Gfx *frontDrawCursor(Gfx *DL);
s32 frontCheckCursorOnStartTab(void);
Gfx* frontAddPreviousTabText(Gfx* DL);
s32 portMpWaitScreenExitPressed(s32 numplayers);
u32 frontCheckCursorOnPreviousTab(void);
Gfx* frontAddNextTabText(Gfx* DL);
u32 frontCheckCursorOnNextTab(void);
void disable_all_switches(Model *arg0);
void set_item_visibility_in_objinstance(Model* objinstance, s32 item, s32 mode);
void load_walletbond(void);
void portDlgOpenN(const char *title, const char *const *answers, s32 n, s32 def);
void portDlgOpen(const char *title, const char *yes, const char *no, s32 def);
void portDlgNote(const char *note);
void portDlgHold(s32 seconds);   /* the open box takes no answer for this long (its first answer counts down) */
s32 portDlgIsOpen(void);
void portDlgClose(void);
s32 portDlgTick(void);
s32 portDlgSaidYes(void);
s32 portDlgPick(void);
Gfx *portDlgDrawNote(Gfx *DL, const char *title, const char *note);
Gfx *portDlgDraw(Gfx *DL);
Gfx *frontSetupMenuBackground(Gfx *DL);
void setCursorPOSforMode(int mode);
s32 portMenuHarnessSheet(char first, char second);
Gfx *portAddMiddleTabText(Gfx *DL, char *text);
Gfx *portAddPreviousTabTextAs(Gfx *DL, char *text);
Gfx *portAddTopTabText(Gfx *DL, char *text);
Gfx *portAddMiddleTabText(Gfx *DL, char *text);
void init_menu1B_portoptions(void);
void update_menu1B_portoptions(void);
void interface_menu1B_portoptions(void);
Gfx *constructor_menu1B_portoptions(Gfx *DL);
s32 portSheetSlotY(s32 slot);
s32 portSheetSlotRow(s32 slot);
const char *portSheetFitText(const char *text, s32 maxw);
void portSheetOpen(s32 kind);
s32 portSheetUp(void);
void portSheetBuild(s32 kind);
void portSheetStep(s32 row, s32 dir);
s32 portSheetStyleMenu(s32 code);
s32 portSheetStyleCode(s32 menu);
s32 portSheetRowDisabled(s32 row);
const char *portSheetValueText(s32 row, s32 *colour);
const char *portSheetLabel(s32 row);
s32 portOskSmallFont(void);
s32 portOskInkY(s32 boxTop, s32 boxH, char sample);
s32 portNavStickDir(s32 player);
void portOskCursorFollow(void);
void portOskClose(void);
void portOskOpen(const char *title, const char *start);
void portOskOpenLong(const char *title, const char *start, s32 maxlen);
void portOskOpenNumeric(const char *title, const char *start);
s32 portOskTick(void);
Gfx *portOskDraw(Gfx *DL);
void portSheetListCloseNow(void);
s32 portSheetListOpenRow(void);
s32 portListAnimStep(f32 *field, f32 *anim, s32 closing);
void portSheetLeave(s32 tohub);
void init_menu1C_portsheet(void);
void portSheetSeedDevices(void);
void update_menu1C_portsheet(void);
Gfx *portSheetDrawPanel(Gfx *DL, s32 bx0, s32 by0, s32 bx1, s32 by1, f32 anim);
void interface_menu1C_portsheet(void);
Gfx *constructor_menu1C_portsheet(Gfx *DL);
void portPresetPick(s32 preset);
s32 check_if_mp_stage_unlocked(s32 stage);
s32 portMpCharAt(s32 pos);
s32 portMpCharPos(s32 c);
void portMpLimFromLength(s32 i);
s32 portMpTeamsOn(void);
s32 portMpTeamOf(s32 player);
void portMpTeamsEnsure(void);
void init_mp_options_for_scenario(s32 numplayers);
s32 portMpCharPhoto(s32 c);
Gfx *frontRenderCharacterPortrait(Gfx *DL, s32 arg1, s32 arg2, s32 arg3, s32 arg4, s32 arg5, s32 arg6);
void portPpoInit(void);
void portPpoCharOpen(s32 i);
void portPpoCharTick(s32 i);
s32 portPpoNameUsable(const char *s);
void portPpoInterface(void);
Gfx *portPpoDrawChar(Gfx *DL, s32 i, s32 px, s32 py, s32 pw);
Gfx *portPpoDraw(Gfx *DL);
void portMpPickOpen(s32 kind);
u8 *portWsetRowText(void);
void portWsetListOpen(void);
void portWsetEditOpen(const char *name);
s32 portMenuLookActive(void);
s32 portMenuLookSteps(void);
void portWsetListOpenFor(s32 slot);
u8 *portMpLengthText(void);
s32 portMpSetApply(const char *name);
void portMpSetOpen(void);
void portTeamsLeave(void);
void portMpPickInterface(void);
Gfx *portMpPickConstruct(Gfx *DL);
s32 get_players_team_or_scenario_item_flag(int player);
void set_players_team_or_scenario_item_flag(int player,s32 flag);
s32 portCheatOnPortTab(s32 cheat);
char *portCheatName(s32 k);
s32 portCheatStageIndex(s32 cheat);
const char *portCheatHint(s32 cheat, s32 locked);
void portCheatLayoutFromCart(void);
Gfx *portCheatDrawLine(Gfx *DL, s32 col, s32 line, char *name, s32 on, s32 lit);
Gfx *portSheetDrawHeading(Gfx *DL, const char *title, const char *pagetext);   /* menu_sheet.c: a page's dim title over a rule */
void portMpCheatsTick(s32 press, s32 wheel, s32 dpx, s32 dpy);
Gfx *portMpCheatsDraw(Gfx *DL);
void portDirectLaunchTick(void);
void portMenuHarnessTick(void);
void portDirectLaunchMpTick(void);
void portDirectLaunchDemoTick(void);

#endif /* MENU_INTERNAL_H */
