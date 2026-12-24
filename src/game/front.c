#include <os_extension.h>
#include "port_util.h" /* portEnv*: cached environment switches */
#include <stdio.h>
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
#include "menu_internal.h"


/**
 * Each character showing in the display cast screen lasts 3 seconds with a half second cross-fade
 * and the camera velocity is tuned per refresh rate so its decay per second is the
 * same on PAL (0.95 ^ (60/50) = 0.9403). 
 */
#ifdef REFRESH_PAL
#define CAST_INTRO_LEN          (50 * 3)
#define CAST_INTRO_FADE         (50 / 2)
#define CAST_DAMP               0.940299988f
#define CAST_DAMP_COMP          0.0597000122f
#else
#define CAST_INTRO_LEN          (60 * 3)
#define CAST_INTRO_FADE         (60 / 2)
#define CAST_DAMP               0.94999999f
#define CAST_DAMP_COMP          0.050000012f
#endif
#define CAST_INTRO_FADEOUT      (CAST_INTRO_LEN - CAST_INTRO_FADE + 1)
#define CAST_INTRO_LEN_F        ((f32)CAST_INTRO_LEN)
#define CAST_INTRO_FADE_F       ((f32)CAST_INTRO_FADE)

struct BriefingDataSomething
{
    u16 textid;
    u16 enabled_difficulty;
};

struct BriefingData
{
    u16 brief[4];
    struct BriefingDataSomething objective[OBJECTIVES_MAX];
};

// bss
//CODE.bss:800695A0
f32 cast_camera_dist;
//CODE.bss:800695A4
f32 cast_camera_dist_start;
//CODE.bss:800695A8
f32 cast_camera_dist_end;
//CODE.bss:800695AC
f32 cast_camera_angle;
//CODE.bss:800695B0
f32 cast_camera_angle_start;
//CODE.bss:800695B4
f32 cast_camera_angle_end;
//CODE.bss:800695B8
f32 cast_camera_height;
//CODE.bss:800695BC
f32 cast_camera_height_start;
//CODE.bss:800695C0
f32 cast_camera_height_end;
//CODE.bss:800695C4
f32 flt_CODE_bss_800695C4; // unused
//CODE.bss:800695C8
struct coord3d cast_target_smoothed;
//CODE.bss:800695D4
f32 flt_CODE_bss_800695D4; // unused
//CODE.bss:800695D8
struct coord3d cast_target_accumulator;

//CODE.bss:800695E4
bool cast_camera_reset;

//CODE.bss:800695E8
struct coord3d cast_rootpos_smoothed;

//CODE.bss:800695F4
f32 flt_CODE_bss_800695F4;
//CODE.bss:800695F8
struct coord3d cast_rootvel_smoothed;
//CODE.bss:80069604
f32 flt_CODE_bss_80069604;

//CODE.bss:80069608
struct coord3d cast_rootvel_accumulator;


//CODE.bss:80069614
f32 ninLogoRotRate;

/**
 * Address 80069618
 * EU .bss 80068558
*/
f32 ninLogoScale;

//CODE.bss:8006961C
f32 flt_CODE_bss_8006961C;
//CODE.bss:80069620
coord3d folderpositions_camspace[MAX_FOLDER_COUNT];

//CODE.bss:80069650
u8 cheat_available[CHEAT_MAX];

//CODE.bss:800696A0
u8 g_CheatActivated[CHEAT_MAX];

#ifdef VERSION_EU

/**
 * EU .bss 80068630
*/
s32 mp_char_cur_select_player[MAX_PLAYER_COUNT];

/**
 * EU .bss 80068680
*/
s32 mp_char_prev_select_player[MAX_PLAYER_COUNT];

/**
 * EU .bss 80068650
*/
s32 array_favweapon[MAX_PLAYER_COUNT][GUNHANDS];

#else

/**
 * Address 800696F0
*/
s32 array_favweapon[MAX_PLAYER_COUNT][GUNHANDS];

/**
 * Address 80069710
*/
s32 mp_char_cur_select_player[MAX_PLAYER_COUNT];

/**
 * Address 80069720
*/
s32 mp_char_prev_select_player[MAX_PLAYER_COUNT];

#endif


/**
 * Address 80069730
 * EU .bss 80068690
*/
s32 mp_char_select_scroll_offset[MAX_PLAYER_COUNT];

//CODE.bss:80069740
bool player_has_selected_char[MAX_PLAYER_COUNT];

//CODE.bss:80069750
s32 size_mp_select_image_player[MAX_PLAYER_COUNT];
//CODE.bss:80069760
s32 dword_CODE_bss_80069760[MAX_PLAYER_COUNT];
//CODE.bss:80069770
char* g_textPtrTAB1;
//CODE.bss:80069774
char* g_textPtrTAB2;
//CODE.bss:80069778
char* g_textPtrTAB3;
//CODE.bss:8006977C
s32 current_mp_stage_highlighted;
//CODE.bss:80069780
s32 dword_CODE_bss_80069780;
//CODE.bss:80069784
s32 mission_difficulty_highlighted;
//CODE.bss:80069788
s32 teamsize;
//CODE.bss:8006978C
struct BriefingData *ptrbriefingdata;
//CODE.bss:80069790
s32 g_NewCheatUnlocked;
//CODE.bss:80069794
s32 highlight_enemy_reaction;
//CODE.bss:80069798
s32 highlight_enemy_health;
//CODE.bss:8006979C
s32 highlight_enemy_damage;
//CODE.bss:800697A0
s32 highlight_enemy_accuracy;

//CODE.bss:800697A4
s32 dword_CODE_bss_800697A4;

//CODE.bss:800697A8
s32 player_handicap[MAX_PLAYER_COUNT];

//CODE.bss:800697B8
s32 controlstyle_player[MAX_PLAYER_COUNT];

//CODE.bss:800697C8
s32 highlight_players;
//CODE.bss:800697CC
s32 highlight_scenario;
//CODE.bss:800697D0
s32 highlight_gameselect;
//CODE.bss:800697D4
s32 highlight_gamelength;
//CODE.bss:800697D8
s32 highlight_character;
//CODE.bss:800697DC
s32 highlight_weaponselect;
//CODE.bss:800697E0
s32 highlight_health;
//CODE.bss:800697E4
s32 highlight_controlstyle;
//CODE.bss:800697E8
s32 highlight_aimadjustment;
//CODE.bss:800697EC                     .align 4

/**
 * Address 0x800697F0
 * EU .bss 0x80058730
*/
u32 arrayUnlockedCheats[CHEAT_INVALID];


MENU current_menu = MENU_INVALID;
MENU menu_update = MENU_INVALID;
MENU maybe_prev_menu = MENU_INVALID;

s32 g_MenuTimer = 0;

s32 tab_start_selected = FALSE;
s32 tab_next_selected = FALSE;
s32 tab_prev_selected = FALSE;

s32 tab_start_highlight = FALSE;
s32 tab_next_highlight = FALSE;
s32 tab_prev_highlight = FALSE;

//D:8002A8E8
s32 selected_folder_num = FOLDER1;
s32 selected_folder_num_copy = FOLDER1;

GAMEMODE gamemode = GAMEMODE_INTRO;
s32 selected_stage = LEVELID_NONE;
s32 briefingpage = BRIEFING_INVALID;
DIFFICULTY selected_difficulty = DIFFICULTY_MULTI;

s32 g_AppendCheatSinglePlayer = FALSE;
s32 g_AppendCheatMultiPlayer = FALSE;

f32 cursor_h_pos = 220.0;
f32 cursor_v_pos = 165.0;

#ifdef GE_VIDEO
/* While the mouse owns the cursor (it placed it more recently than the stick),
 * menu snap sites do not move it at all, so mouse users never see the cursor
 * jump to an option; any stick deflection hands ownership back and snaps resume
 * (see frontCursorSnapAllowed). */
s32 g_portMenuMouseOwns;
/* While a stage runs, mouse ownership is dropped so the Mission Failed /
 * Complete / MP entry screens can snap the cursor to their first item; the
 * first mouse move afterwards re-seats the pointer onto that snapped cursor. */
static s32 g_portMenuMouseReseat;
static void frontStageRunningMouseReset(void)
{
    g_portMenuMouseOwns = 0;
    g_portMenuMouseReseat = 1;
}
s32 frontCursorSnapAllowed(void)
{
    return !g_portMenuMouseOwns;
}
#else
#define frontCursorSnapAllowed() 1
#endif

s32 final_menu_briefing_page = BRIEFING_M;
s32 current_menu_briefing_page = BRIEFING_TITLE;

s32 folder_selection_screen_option_icon = 0;
s32 folder_selected_for_deletion = FOLDER_INVALID;
s32 folder_selected_for_deletion_choice = FOLDER2;
static s32 port_filesel_erase = -1;   /* the folder the port "Erase file?" dialog is asking about, -1 = none */

s32 mission_failed_or_aborted = FALSE;
s32 g_isBondKIA = FALSE;

s32 is_first_time_on_legal_screen = TRUE;
s32 is_first_time_on_main_menu = TRUE;

s32 prev_keypresses = FALSE;
s32 ge_logo_bool = FALSE;

s32 maybe_is_in_menu = TRUE;

/* Global volumes (midas.ini music_volume / sfx_volume, see options.c
 * portApplyGlobalVolumes): vanilla forced both to full whenever the frontend
 * opened a menu or the actor intro, so these wrappers apply the player's
 * setting instead. */
static s32 portMusicVolumeRawSafe(void)
{

    return portMusicVolumeRaw();
}

static void portApplyGlobalVolumesHere(void)
{

    portApplyGlobalVolumes(portMusicVolumeRawSafe(), portSfxVolumeRaw());
}
s32 screen_size = SCREEN_SIZE_320x240;

s32 spectrum_related_flag = 0;
s32 is_emulating_spectrum = FALSE;

s32 is_cheat_menu_available = FALSE;
/* PORT: Files menu 4th entry "PORT OPTIONS" - its slot (row 3
 * with cheats unlocked, row 2 without; rows are 0-based) and the chosen
 * flag. Kept OUT of `gamemode` (an enum of 3 that indexes downstream).
 * docs/port/port-options-menu.md */

u8 * ptr_logo_and_walletbond_DL = NULL;
s32 ptr_menu_videobuffer = 0;
struct Model *logoinst = NULL;
struct Model * walletinst[] = { NULL, NULL, NULL, NULL};

Lights1 gelogolight = gdSPDefLights1(
    0x96, 0x96, 0x96,
    0xFF, 0xFF, 0xFF,
    77, 77, 46
);

Lights1 ninlogolight = gdSPDefLights1(
    0xFF, 0xFF, 0xFF,
    0x00, 0x00, 0x00,
    0, 0, 0
);


f32 slider_007_mode_reaction = 0.0f;
f32 slider_007_mode_health = 1.0f;
f32 slider_007_mode_damage = 1.0f;
f32 slider_007_mode_accuracy = 1.0f;

/* 0x8002A9B0 */ rgba_u8 textglowR = { 160, 0, 0, 0 };
/* 0x8002A9B4 */ rgba_u8 textglowG = { 150, 0, 0, 0 };
/* 0x8002A9B8 */ rgba_u8 textglowB = { 40, 0, 0, 0 };
/* 0x8002A9BC */ rgba_u8 textglowA = { 140, 0, 0, 0 };

struct coord3d legalpage_pos = {0.0f, 0.0f, 0.0f};

//D:8002A9CC
struct legal_screen_text legalpage_text_array[] = {
    {220,  30, CENTER_ALIGN, CENTER_ALIGN, getStringID(LTITLE, TITLE_STR_07_TWY), 0}, //"TWYCROSS BOARD OF GAME CLASSIFICATION\n"
    { 34,  83, LEFT_ALIGN, CENTER_ALIGN, getStringID(LTITLE, TITLE_STR_08_CERT), 0}, //"This is to certify\n"
    {226,  84, LEFT_ALIGN, CENTER_ALIGN, getStringID(LTITLE, TITLE_STR_09_NINRARE), 0}, //"(c) 1997 Nintendo/Rare\n"
    {226,  97, LEFT_ALIGN, CENTER_ALIGN, getStringID(LTITLE, TITLE_STR_10_DANJAQ), 0}, //"(c) 1962, 1995 Danjaq, LLC. &\n"
    {226, 110, LEFT_ALIGN, CENTER_ALIGN, getStringID(LTITLE, TITLE_STR_11_UAC), 0}, //"U.A.C. All Rights Reserved\n"
    {226, 122, LEFT_ALIGN, CENTER_ALIGN, getStringID(LTITLE, TITLE_STR_12_EON), 0}, //"(c) 1997 Eon Productions\n"
    {227, 134, LEFT_ALIGN, CENTER_ALIGN, getStringID(LTITLE, TITLE_STR_13_MACB), 0}, //"Ltd. & Mac B. Inc.\n"
    {219, 211, LEFT_ALIGN, CENTER_ALIGN, getStringID(LTITLE, TITLE_STR_14_PERSONS), 0}, //"Suitable only for 1-4 persons\n"
    { 60, 169, LEFT_ALIGN, CENTER_ALIGN, getStringID(LTITLE, TITLE_STR_15_PRESIDENT), 0}, //"PRESIDENT\n"
    { 60, 201, LEFT_ALIGN, CENTER_ALIGN, getStringID(LTITLE, TITLE_STR_16_VICE), 0}, //"VICE\n"
    { 99, 266, LEFT_ALIGN, CENTER_ALIGN, getStringID(LTITLE, TITLE_STR_17_NORMAN), 0}, //"James Bond theme by Monty Norman.\n"
    { 80, 280, LEFT_ALIGN, CENTER_ALIGN, getStringID(LTITLE, TITLE_STR_18_EMI), 0}  //"Used by permission of EMI Unart Catalog Inc.\n"
};

/* 0x8002AABC */ ModelRenderData legalscreen_MRD = {NULL,
                                    TRUE,
                                    0x00000003,
                                    NULL,

                                    NULL,
                                    0,
                                    0,
                                    0,

                                    0,
                                    0,
                                    0,
                                    0,

                                    0,
                                    {0, 0, 0, 0},
                                    {0, 0, 0, 0},
                                    CULLMODE_BOTH};


struct coord3d nintendologo_pos = {0};

ModelRenderData       nintendologo_MRD = {NULL,
                                    TRUE,
                                    0x00000003,
                                    NULL,

                                    NULL,
                                    0,
                                    0,
                                    0,

                                    0,
                                    0,
                                    0,
                                    0,

                                    0,
                                    {0, 0, 0, 0},
                                    {0, 0, 0, 0},
                                    CULLMODE_BOTH};


struct coord3d goldeneyelogo_pos = { 0 };

ModelRenderData       goldeneyelogo_MRD = {NULL,
                                    TRUE,
                                    0x00000003,
                                    NULL,

                                    NULL,
                                    0,
                                    0,
                                    0,

                                    0,
                                    0,
                                    0,
                                    0,

                                    0,
                                    {0, 0, 0, 0},
                                    {0, 0, 0, 0},
                                    CULLMODE_BOTH};


struct coord3d folderpositions[] = {
    {-900.0f, 800.0f, 0.0f},
    {1800.0f, 800.0f, 0.0f},
    {-1800.0f, -200.0f, 0.0f},
    {900.0f, -200.0f, 0.0f}
};

struct rectbbox folder_option_COPY_bound = { 0 };
struct rectbbox folder_option_ERASE_bound = { 0 };
/* PORT: the Files screen's bottom bar has four buttons (Copy / Erase / Options
 * / Exit Game) instead of Rare's two (docs/port/files-screen-buttons.md); like
 * the vanilla ones, their hit boxes are rebuilt every frame. */
enum { PORT_FSBTN_COPY, PORT_FSBTN_ERASE, PORT_FSBTN_OPTIONS, PORT_FSBTN_EXIT, PORT_FSBTN_COUNT };
/* The four buttons sit in two rows of two at 0.8 scale, centred on Rare's bar
 * line (y 285), because four in one row only fit at ~0.7. The space between the
 * folders (y ~250) and the letterbox (y ~314) only fits two 26 px rows, so
 * don't go past ~0.85 scale. */
#define PORT_FSBTN_Y_TOP     270   /* Copy, Erase */
#define PORT_FSBTN_Y_BOTTOM  298   /* Options, Exit Game */
#define PORT_FSBTN_X_LEFT    270   /* icon centres of the two columns; "Exit Game" ends at ~419 of 440 */
#define PORT_FSBTN_X_RIGHT   360
#define PORT_FSBTN_SCALE     0.8f  /* of Rare's size: icons AND labels */
#define PORT_FSBTN_LABEL_GAP 4     /* px between an icon's right edge and its label */
#define PORT_FSBTN_HIT_PAD   3     /* the click box is this much bigger than what is drawn, every side */
static struct rectbbox port_filesel_btn_bound[PORT_FSBTN_COUNT];
/* the modal box (defined with the Files screen's exit prompt, further down:
 * that prompt is its first caller and the code came out of it) */
extern s32 portBestTimeText(s32 folder, s32 level, s32 diff, char *out, s32 n);   /* port_save.c */
extern s32 portBestTimeTextCs(s32 folder, s32 level, s32 diff, char *out, s32 n, s32 cs);
extern s32 portPresetTimeGet(s32 folder, s32 level, s32 preset);   /* port_save.c: License to Kill / DLTK */
extern s32 portPresetTimeText(s32 folder, s32 level, s32 preset, char *out, s32 n, s32 cs);
extern s32 portBestTimeHundredths(void);   /* video.c; weak 0 */
s32 portDifficultyPreset(void);
static s32 port_filesel_options_selected = FALSE; /* OPTIONS clicked: menu change at the end of the tick */

//D:8002ABE4
struct mission_folder_setup mission_folder_setup_entries[] = {
  /* string_ptr  folder_text_preset                                                         icon_text_preset                                            stage_id           unknown type             mission_num briefing_name_ptr */
    {"1",        getStringID(LTITLE, TITLE_STR_120_ARK)            /* Arkangelsk */,        0,                                                          LEVELID_NONE,           0, MISSION_HEADER,          -1, 0},
    {"i",        getStringID(LTITLE, TITLE_STR_121_DAM)            /* Dam */,               0,                                                          LEVELID_DAM,            0, MISSION_PART,             0, "UbriefdamZ"},
    {"ii",       getStringID(LTITLE, TITLE_STR_122_FAC)            /* Facility */,          0,                                                          LEVELID_FACILITY,       0, MISSION_PART,             1, "UbriefarkZ"},
    {"iii",      getStringID(LTITLE, TITLE_STR_123_RUN)            /* Runway */,            0,                                                          LEVELID_RUNWAY,         0, MISSION_PART,             2, "UbriefrunZ"},
    {"2",        getStringID(LTITLE, TITLE_STR_124_SEV)            /* Severnaya */,         0,                                                          LEVELID_NONE,           0, MISSION_HEADER,          -1, 0},
    {"i",        getStringID(LTITLE, TITLE_STR_125_SURF)           /* Surface */,           0,                                                          LEVELID_SURFACE,        0, MISSION_PART,             3, "UbriefsevxZ"},
    {"ii",       getStringID(LTITLE, TITLE_STR_126_BUNK)           /* Bunker */,            0,                                                          LEVELID_BUNKER1,        0, MISSION_PART,             4, "UbriefsevbunkerZ"},
    {"3",        getStringID(LTITLE, TITLE_STR_127_KIRG)           /* Kirghizstan */,       0,                                                          LEVELID_NONE,           1, MISSION_HEADER,          -1, 0},
    {"i",        getStringID(LTITLE, TITLE_STR_128_SILO4)          /* Launch Silo #4 */,    getStringID(LTITLE, TITLE_STR_129_SILO)     /* Silo */,     LEVELID_SILO,           1, MISSION_PART,             5, "UbriefsiloZ"},
    {"4",        getStringID(LTITLE, TITLE_STR_130_MONTE)          /* Monte Carlo */,       0,                                                          LEVELID_NONE,           1, MISSION_HEADER,          -1, 0},
    {"i",        getStringID(LTITLE, TITLE_STR_131_FRIG)           /* Frigate */,           0,                                                          LEVELID_FRIGATE,        1, MISSION_PART,             6, "UbriefdestZ"},
    {"5",        getStringID(LTITLE, TITLE_STR_124_SEV)            /* Severnaya */,         0,                                                          LEVELID_NONE,           1, MISSION_HEADER,          -1, 0},
    {"i",        getStringID(LTITLE, TITLE_STR_125_SURF)           /* Surface */,           0,                                                          LEVELID_SURFACE2,       1, MISSION_PART,             7, "UbriefsevxbZ"},
    {"ii",       getStringID(LTITLE, TITLE_STR_126_BUNK)           /* Bunker */,            0,                                                          LEVELID_BUNKER2,        1, MISSION_PART,             8, "UbriefsevbZ"},
    {"6",        getStringID(LTITLE, TITLE_STR_132_STPETER)        /* St. Petersburg */,    0,                                                          LEVELID_NONE,           2, MISSION_HEADER,          -1, 0},
    {"i",        getStringID(LTITLE, TITLE_STR_133_STATPARK)       /* Statue Park */,       getStringID(LTITLE, TITLE_STR_134_STAT)     /* Statue */,   LEVELID_STATUE,         2, MISSION_PART,             9, "UbriefstatueZ"},
    {"ii",       getStringID(LTITLE, TITLE_STR_135_MILARCH)        /* Military Archives */, getStringID(LTITLE, TITLE_STR_136_ARCH)     /* Archives */, LEVELID_ARCHIVES,       2, MISSION_PART,            10, "UbriefarchZ"},
    {"iii",      getStringID(LTITLE, TITLE_STR_137_STREETS)        /* Streets */,           0,                                                          LEVELID_STREETS,        2, MISSION_PART,            11, "UbriefpeteZ"},
    {"iv",       getStringID(LTITLE, TITLE_STR_138_DEPOT)          /* Depot */,             0,                                                          LEVELID_DEPOT,          2, MISSION_PART,            12, "UbriefdepoZ"},
    {"v",        getStringID(LTITLE, TITLE_STR_139_TRAIN)          /* Train */,             0,                                                          LEVELID_TRAIN,          2, MISSION_PART,            13, "UbrieftraZ"},
    {"7",        getStringID(LTITLE, TITLE_STR_140_CUBA)           /* Cuba */,              0,                                                          LEVELID_NONE,           3, MISSION_HEADER,          -1, 0},
    {"i",        getStringID(LTITLE, TITLE_STR_141_JUN)            /* Jungle */,            0,                                                          LEVELID_JUNGLE,         3, MISSION_PART,            14, "UbriefjunZ"},
    {"ii",       getStringID(LTITLE, TITLE_STR_142_CONCENTER)      /* Control Center */,    getStringID(LTITLE, TITLE_STR_143_CON)      /* Control */,  LEVELID_CONTROL,        3, MISSION_PART,            15, "UbriefcontrolZ"},
    {"iii",      getStringID(LTITLE, TITLE_STR_144_WATERCAV)       /* Water Caverns */,     getStringID(LTITLE, TITLE_STR_145_CAV)      /* Caverns */,  LEVELID_CAVERNS,        3, MISSION_PART,            16, "UbriefcaveZ"},
    {"iv",       getStringID(LTITLE, TITLE_STR_146_ANTENNA)        /* Antenna Cradle */,    getStringID(LTITLE, TITLE_STR_147_CRADLE)   /* Cradle */,   LEVELID_CRADLE,         3, MISSION_PART,            17, "UbriefcradZ"},
    {"8",        getStringID(LTITLE, TITLE_STR_148_TEOTIHUACA)     /* Teotihuaca'n */,      0,                                                          LEVELID_NONE,           4, MISSION_HEADER,          -1, 0},
    {"i",        getStringID(LTITLE, TITLE_STR_149_AZTECCOMPLEX)   /* Aztec Complex */,     getStringID(LTITLE, TITLE_STR_150_AZTEC)    /* Aztec */,    LEVELID_AZTEC,          4, MISSION_PART,            18, "UbriefaztZ"},
    {"9",        getStringID(LTITLE, TITLE_STR_151_ELSAGHIRA)      /* el-Saghira */,        0,                                                          LEVELID_NONE,           4, MISSION_HEADER,          -1, 0},
    {"i",        getStringID(LTITLE, TITLE_STR_152_EGYPTIANTEMPLE) /* Egyptian Temple */,   getStringID(LTITLE, TITLE_STR_153_EGYPTIAN) /* Egyptian */, LEVELID_EGYPT,          4, MISSION_PART,            19, "UbriefcrypZ"},
    {NULL,       0,                                                                         0,                                                          LEVELID_NONE,          -1, MISSION_PART,            -1, 0}
};

struct FolderSelectColour unknown_folderselect_constructor = { 0x14, 0x14, 0x14 };
struct FolderSelectColour unknown_folderselect_constructor_0 = { 0x32, 0x32, 0x32 };


ModelRenderData     unknown_folderselect = {NULL,
                                            TRUE,
                                            0x00000003,
                                            NULL,

                                            NULL,
                                            0,
                                            0,
                                            0,

                                            0,
                                            0,
                                            0,
                                            0,

                                            0,
                                            {0, 0, 0, 0},
                                            {0, 0, 0, 0},
                                            CULLMODE_BOTH};

ModelRenderData       D_8002AF84           = {NULL,
                                              TRUE,
                                              0x00000003,
                                              NULL,

                                              NULL,
                                              0,
                                              0,
                                              0,

                                              0,
                                              0,
                                              0,
                                              0,

                                              0,
                                              {0, 0, 0, 0},
                                              {0, 0, 0, 0},
                                              CULLMODE_BOTH};


f32 D_8002AFC4 = 0;
f32 D_8002AFC8 = 190.0;
f32 D_8002AFCC = -3300.0;
s32 cursor_xpos_table_mission_select[] = {73, 142, 212, 282, 352};

#if defined(VERSION_EU)
s32 cursor_ypos_table_mission_select[] = {62, 130, 201, 270};
#else
s32 cursor_ypos_table_mission_select[] = {62, 131, 201, 270};
#endif

//D:8002AFF4
struct MP_game_length_settings multi_game_lengths[] = {
    {getStringID(LTITLE, TITLE_STR_45_UNLIMITED), 0, 0, 0},                    /* unlimited */
    {getStringID(LTITLE, TITLE_STR_46_5MIN), 0, MINS_TO_TIMER60(5), 0},   /* 5 minutes */
    {getStringID(LTITLE, TITLE_STR_47_10MIN), 0, MINS_TO_TIMER60(10), 0},  /* 10 minutes */
    {getStringID(LTITLE, TITLE_STR_48_20MIN), 0, MINS_TO_TIMER60(20), 0},  /* 20 minutes */
    {getStringID(LTITLE, TITLE_STR_49_5PT), 0, 0, 5},                    /* first to 5 points */
    {getStringID(LTITLE, TITLE_STR_50_10PT), 0, 0, 10},                   /* first to 10 points */
    {getStringID(LTITLE, TITLE_STR_51_20PT), 0, 0, 20},                   /* first to 20 points */
    {getStringID(LTITLE, TITLE_STR_52_LASTALIVE), 0, 0, 0}                     /* last person alive wins */
};

//D:8002B054
struct mp_stage_playercount mp_player_counts[] = {
    {getStringID(LTITLE, TITLE_STR_53_NORMAL), 2, 4}, //"Normal"
    {getStringID(LTITLE, TITLE_STR_54_YOLT), 2, 4}, //"You Only Live Twice"
    {getStringID(LTITLE, TITLE_STR_55_FLAGTAG), 2, 4}, //"The Living Daylights [Flag Tag]"
    {getStringID(LTITLE, TITLE_STR_56_GG), 2, 4}, //"The Man With the Golden Gun"
    {getStringID(LTITLE, TITLE_STR_57_LTK), 2, 4}, //"License to Kill"
    {getStringID(LTITLE, TITLE_STR_58_2V2), 4, 4}, //"Team: 2 vs 2"
    {getStringID(LTITLE, TITLE_STR_59_3V1), 4, 4}, //"Team: 3 vs 1"
    {getStringID(LTITLE, TITLE_STR_60_2V1), 3, 3}  //"Team: 2 vs 1"
    ,{0, 2, 4}  // SCENARIO_COOP: no lang string, portScenarioName draws "Co-Operative Mission"
    ,{0, 2, 4}  // SCENARIO_HOTSEAT: no lang string, portScenarioName draws "Hotseat"
    ,{0, 2, 4}  // SCENARIO_SWOPNPOP: no lang string, portScenarioName draws "Swop 'n' Pop"
    ,{0, 2, 4}  // SCENARIO_KOTH: "King of the Hill"
    ,{0, 2, 4}  // SCENARIO_PADS: "Pad Intentions"
    ,{0, 2, 4}  // SCENARIO_CTF: "Capture the Flag"
};

/* PORT: room for a cart's longer arena list (Tournament Edition: 73 rows, read
 * from its ROM by romdata_tables.c portMpStagesServeFromRom); the slots past
 * the compiled rows stay zero (min_player 0 = locked) until a cart fills them.
 * port_mp_stage_count is the live row count every loop and the random pick
 * use; MP_STAGE_SELECTED_MAX stays the compiled count (saved arena numbers). */
s32 port_mp_stage_count = MP_STAGE_SELECTED_MAX;
//D:8002B074
struct mp_stage_setup multi_stage_setups[PORT_MP_STAGES_CAP] = {
    /* unlocked by default */
    {getStringID(LTITLE, TITLE_STR_154_RANDOM), getStringID(LTITLE, TITLE_STR_155_RANDOM2), IMG_MP_RANDOM, LEVELID_NONE, -1, 1, 4},
    {getStringID(LTITLE, TITLE_STR_156_TEMPLE), getStringID(LTITLE, TITLE_STR_157_TEMPLE2), IMG_MP_TEMPLE, LEVELID_TEMPLE, -1, 1, 4},
    {getStringID(LTITLE, TITLE_STR_158_COMPLEX), getStringID(LTITLE, TITLE_STR_159_COMPLEX2), IMG_MP_COMPLEX, LEVELID_COMPLEX, -1, 1, 4},
    {getStringID(LTITLE, TITLE_STR_162_CAVES), getStringID(LTITLE, TITLE_STR_163_CAVES2), IMG_MP_CAVES, LEVELID_CAVES, -1, 1, 4},
    {getStringID(LTITLE, TITLE_STR_160_LIBRARY), getStringID(LTITLE, TITLE_STR_161_LIBRARY2), IMG_MP_BASEMENT, LEVELID_LIBRARY, -1, 1, 4},
    {getStringID(LTITLE, TITLE_STR_269_BASEMENT), getStringID(LTITLE, TITLE_STR_270_BASEMENT2), IMG_MP_BASEMENT, LEVELID_BASEMENT, -1, 1, 4},
    {getStringID(LTITLE, TITLE_STR_271_STACK), getStringID(LTITLE, TITLE_STR_272_STACK2), IMG_MP_BASEMENT, LEVELID_STACK, -1, 1, 4},
    /* unlocked on level progression */
    {getStringID(LTITLE, TITLE_STR_164_FACMP), getStringID(LTITLE, TITLE_STR_165_FACMP22), IMG_MP_FACILITY, LEVELID_FACILITY, SP_LEVEL_FACILITY, 1, 4},
    {getStringID(LTITLE, TITLE_STR_166_SEVERNAYABUNKER), getStringID(LTITLE, TITLE_STR_167_BUNKER), IMG_MP_BUNKER2, LEVELID_BUNKER2, SP_LEVEL_BUNKER2, 1, 3},
    {getStringID(LTITLE, TITLE_STR_168_MILITARYARCHIVES), getStringID(LTITLE, TITLE_STR_169_ARCHIVES), IMG_MP_ARCHIVES, LEVELID_ARCHIVES, SP_LEVEL_ARCHIVES, 1, 3},
    {getStringID(LTITLE, TITLE_STR_170_WATERCAVERNS), getStringID(LTITLE, TITLE_STR_171_CAVERNS), IMG_MP_CAVERNS, LEVELID_CAVERNS, SP_LEVEL_CAVERNS, 1, 3},
    {getStringID(LTITLE, TITLE_STR_172_EGYPTIANTEMPLEMP), getStringID(LTITLE, TITLE_STR_173_EGYPTIANMP), IMG_MP_EGYPT, LEVELID_EGYPT, SP_LEVEL_EGYPT, 1, 2}
    /* PORT: the cut rows below that work (Ump_setupstatueZ / Ump_setupcradZ are
     * in the ROM), named with the solo strings; Rare's MP strings for them are
     * the placeholders "stat" / "crad" */
    ,
    {getStringID(LTITLE, TITLE_STR_134_STAT), getStringID(LTITLE, TITLE_STR_134_STAT), IMG_MP_STATUE, LEVELID_STATUE, SP_LEVEL_STATUE, 1, 2},
    {getStringID(LTITLE, TITLE_STR_147_CRADLE), getStringID(LTITLE, TITLE_STR_147_CRADLE), IMG_MP_CRADLE, LEVELID_CRADLE, SP_LEVEL_CRADLE, 1, 2}
  //{getStringID(LTITLE, TITLE_STR_174_CITADEL), getStringID(LTITLE, TITLE_STR_175_CITADEL2), IMG_MP_RANDOM, LEVELID_CITADEL, -1, 1, 4}, //Citadel (old format setup)
  //{getStringID(LTITLE, TITLE_STR_176_DEST), getStringID(LTITLE, TITLE_STR_177_DEST2), IMG_MP_FRIGATE, LEVELID_FRIGATE, SP_LEVEL_FRIGATE, 1, 4}, //dest (has xbla setup)
  //{getStringID(LTITLE, TITLE_STR_178_STAT), getStringID(LTITLE, TITLE_STR_179_STAT2), IMG_MP_STATUE, LEVELID_STATUE, SP_LEVEL_STATUE, 1, 2}, //stat (works)
  //{getStringID(LTITLE, TITLE_STR_180_CRAD), getStringID(LTITLE, TITLE_STR_181_CRADLE2), IMG_MP_CRADLE, LEVELID_CRADLE, SP_LEVEL_CRADLE, 1, 2}, //crad (works)
  //{getStringID(LTITLE, TITLE_STR_182_AZT), getStringID(LTITLE, TITLE_STR_183_AZT2), IMG_MP_AZTEC, LEVELID_AZTEC, SP_LEVEL_AZTEC, 1, 4}, //azt (needs setup)
  //{getStringID(LTITLE, TITLE_STR_123_RUN), getStringID(LTITLE, TITLE_STR_123_RUN), IMG_MP_RUNWAY, LEVELID_RUNWAY, SP_LEVEL_RUN, 1, 4}, //runway (xbla setup)
  //{getStringID(LTITLE, TITLE_STR_121_DAM), getStringID(LTITLE, TITLE_STR_121_DAM), IMG_MP_DAM, LEVELID_DAM, SP_LEVEL_DAM, 1, 4}, //dam (xbla setup)
  //{getStringID(LTITLE, TITLE_STR_138_DEPOT), getStringID(LTITLE, TITLE_STR_138_DEPOT), IMG_MP_DEPOT, LEVELID_DEPOT, SP_LEVEL_DEPOT, 1, 4}, //depot (xbla setup)
};

/* PORT, hard-coded: every multiplayer character is unlocked regardless of the
 * save, using 0x40, the value the unlock-all code sets (unlock_all_mp_chars),
 * which the character screen's progress check never counts back down. */
s32 num_chars_selectable_mp = PORT_MP_CHAR_COUNT;

#ifdef BUGFIX_R0
//D:8002B198
struct MP_selectable_chars mp_chr_setup[PORT_MP_CHAR_CAP] = {
    {getStringID(LTITLE, TITLE_STR_184_BOND), MALE,   IMG_MPC_BROSNAN, BODY_Brosnan_Tuxedo,                   HEAD_Male_Brosnan_Tuxedo, 1.0},
    {getStringID(LTITLE, TITLE_STR_191_NATALYA), FEMALE, IMG_MPC_NATALYA, BODY_Natalya_Skirt,            HEAD_Male_Brosnan_Tuxedo, 0.96609998},
    {getStringID(LTITLE, TITLE_STR_188_TREVELYAN), MALE,   IMG_MPC_TREVELYAN, BODY_Trevelyan_Janus,          HEAD_Male_Brosnan_Tuxedo, 1.0},
    {getStringID(LTITLE, TITLE_STR_190_XENIA), FEMALE, IMG_MPC_XENIA, BODY_Xenia,                    HEAD_Male_Brosnan_Tuxedo, 1.0},
    {getStringID(LTITLE, TITLE_STR_187_OURUMOV), MALE,   IMG_MPC_OURUMOV, BODY_Ourumov,                  HEAD_Male_Brosnan_Tuxedo, 1.0778},
    {getStringID(LTITLE, TITLE_STR_186_BORIS), MALE,   IMG_MPC_BORIS, BODY_Boris,                    HEAD_Male_Brosnan_Tuxedo, 0.9702},
    {getStringID(LTITLE, TITLE_STR_189_VALENTIN), MALE,   IMG_MPC_VALENTIN, BODY_Valentin_,                HEAD_Male_Brosnan_Tuxedo, 0.93239999},
    {getStringID(LTITLE, TITLE_STR_185_MISHKIN), MALE,   IMG_MPC_MISHKIN, BODY_Siberian_Guard_1_Mishkin, HEAD_Male_Mishkin, 1.0},
    {getStringID(LTITLE, TITLE_STR_194_MAYDAY), FEMALE, IMG_MPC_MAYDAY, BODY_Mayday,                   HEAD_Male_Brosnan_Tuxedo, 1.0},
    {getStringID(LTITLE, TITLE_STR_193_JAWS), MALE,   IMG_MPC_JAWS, BODY_Jaws,                     HEAD_Male_Brosnan_Tuxedo, 1.199},
    {getStringID(LTITLE, TITLE_STR_195_ODDJOB), MALE,   IMG_MPC_ODDJOB, BODY_Oddjob,                   HEAD_Male_Brosnan_Tuxedo,0.78780001},
    {getStringID(LTITLE, TITLE_STR_192_BARONSAMEDI), MALE,   IMG_MPC_BARON, BODY_Baron_Samedi,             HEAD_Male_Brosnan_Tuxedo, 1.0},
    {getStringID(LTITLE, TITLE_STR_253_RUSSIANSOLDIER), MALE,   IMG_MPC_RANDOM, BODY_Russian_Soldier,          HEAD_Male_Mark, 1.0},
    {getStringID(LTITLE, TITLE_STR_252_RUSSIANINFANTRY), MALE,   IMG_MPC_RANDOM, BODY_Russian_Infantry,         HEAD_Male_Karl, 1.0},
    {getStringID(LTITLE, TITLE_STR_263_SCIENTIST), MALE,   IMG_MPC_RANDOM, BODY_Scientist_1_Male,         HEAD_Male_Dave_Dr_Doak, 1.0},
    {getStringID(LTITLE, TITLE_STR_263_SCIENTIST), FEMALE, IMG_MPC_RANDOM, BODY_Scientist_2_Female,       HEAD_Female_Sally, 0.91},
    {getStringID(LTITLE, TITLE_STR_256_RUSSIANCOMMANDANT), MALE,   IMG_MPC_RANDOM, BODY_Russian_Commandant,       HEAD_Male_Martin, 1.0},
    {getStringID(LTITLE, TITLE_STR_254_JANUSMARINE), MALE,   IMG_MPC_RANDOM, BODY_Janus_Marine,             HEAD_Male_Steve_Ellis, 1.0},
    {getStringID(LTITLE, TITLE_STR_257_NAVALOFFICER), MALE,   IMG_MPC_RANDOM, BODY_Naval_Officer,            HEAD_Male_Duncan, 1.0},
    {getStringID(LTITLE, TITLE_STR_262_HELICOPTERPILOT), MALE,   IMG_MPC_RANDOM, BODY_Helicopter_Pilot,         HEAD_Male_Pete, 1.0},
    {getStringID(LTITLE, TITLE_STR_251_STPETERSBURGGUARD), MALE,   IMG_MPC_RANDOM, BODY_St_Petersburg_Guard,      HEAD_Male_Ken, 1.0},
    {getStringID(LTITLE, TITLE_STR_264_CIVILIAN), FEMALE, IMG_MPC_RANDOM, BODY_Civilian_1_Female,        HEAD_Female_Marion_Rosika, 0.9},
    {getStringID(LTITLE, TITLE_STR_264_CIVILIAN), MALE,   IMG_MPC_RANDOM, BODY_Civilian_2,               HEAD_Male_Graeme, 1.0},
    {getStringID(LTITLE, TITLE_STR_264_CIVILIAN), MALE,   IMG_MPC_RANDOM, BODY_Civilian_3,               HEAD_Male_Grant, 1.0},
    {getStringID(LTITLE, TITLE_STR_264_CIVILIAN), MALE,   IMG_MPC_RANDOM, BODY_Civilian_4,               HEAD_Male_Dwayne, 1.0},
    {getStringID(LTITLE, TITLE_STR_258_SIBERIANGUARD), MALE,   IMG_MPC_RANDOM, BODY_Siberian_Guard_1_Mishkin, HEAD_Male_Lee, 1.0},
    {getStringID(LTITLE, TITLE_STR_259_ARCTICCOMMANDO), MALE,   IMG_MPC_RANDOM, BODY_Arctic_Commando,          HEAD_Male_Chris, 1.0},
    {getStringID(LTITLE, TITLE_STR_258_SIBERIANGUARD), MALE,   IMG_MPC_RANDOM, BODY_Siberian_Guard_2,         HEAD_Male_Scott, 1.0},
    {getStringID(LTITLE, TITLE_STR_260_SIBERIANSPECIALFORCES), MALE,   IMG_MPC_RANDOM, BODY_Siberian_Special_Forces,  HEAD_Male_Alan, 1.0},
    {getStringID(LTITLE, TITLE_STR_250_JUNGLECOMMANDO), MALE,   IMG_MPC_RANDOM, BODY_Jungle_Commando,          HEAD_Male_Joel, 1.0},
    {getStringID(LTITLE, TITLE_STR_255_JANUSSPECIALFORCES), MALE,   IMG_MPC_RANDOM, BODY_Janus_Special_Forces,     HEAD_Male_B, 1.0},
    {getStringID(LTITLE, TITLE_STR_261_MOOKRAKERELITE), MALE,   IMG_MPC_RANDOM, BODY_Moonraker_Elite_1_Male,   HEAD_Male_Neil, 1.0},
    {getStringID(LTITLE, TITLE_STR_261_MOOKRAKERELITE), FEMALE, IMG_MPC_RANDOM, BODY_Moonraker_Elite_2_Female, HEAD_Female_Vivien, 0.88},
    {getStringID(LTITLE, TITLE_STR_196_ROSIKA), FEMALE, IMG_MPC_RANDOM, BODY_Rosika,                   HEAD_Female_Marion_Rosika, 0.88529998},
    {getStringID(LTITLE, TITLE_STR_197_KARL), MALE,   IMG_MPC_RANDOM, BODY_Brosnan_Tuxedo,                   HEAD_Male_Karl, 1.0446},
    {getStringID(LTITLE, TITLE_STR_198_MARTIN), MALE,   IMG_MPC_RANDOM, BODY_Brosnan_Tuxedo,                   HEAD_Male_Martin, 1.0446},
    {getStringID(LTITLE, TITLE_STR_199_MARK), MALE,   IMG_MPC_RANDOM, BODY_Brosnan_Tuxedo,                   HEAD_Male_Mark, 1.0446},
    {getStringID(LTITLE, TITLE_STR_200_DAVE), MALE,   IMG_MPC_RANDOM, BODY_Brosnan_Tuxedo,                   HEAD_Male_Dave_Dr_Doak, 1.0446},
    {getStringID(LTITLE, TITLE_STR_201_DUNCAN), MALE,   IMG_MPC_RANDOM, BODY_Brosnan_Tuxedo,                   HEAD_Male_Duncan, 1.0446},
    {getStringID(LTITLE, TITLE_STR_202_B), FEMALE, IMG_MPC_RANDOM, BODY_Brosnan_Tuxedo,                   HEAD_Male_B, 1.0446},
    {getStringID(LTITLE, TITLE_STR_203_STEVEE), MALE,   IMG_MPC_RANDOM, BODY_Brosnan_Tuxedo,                   HEAD_Male_Steve_Ellis, 1.0446},
    {getStringID(LTITLE, TITLE_STR_204_GRANT), MALE,   IMG_MPC_RANDOM, BODY_Brosnan_Tuxedo,                   HEAD_Male_Grant, 1.0446},
    {getStringID(LTITLE, TITLE_STR_205_GRAEME), MALE,   IMG_MPC_RANDOM, BODY_Brosnan_Tuxedo,                   HEAD_Male_Graeme, 1.0446},
    {getStringID(LTITLE, TITLE_STR_206_KEN), MALE,   IMG_MPC_RANDOM, BODY_Brosnan_Tuxedo,                   HEAD_Male_Ken, 1.0446},
    {getStringID(LTITLE, TITLE_STR_207_ALAN), MALE,   IMG_MPC_RANDOM, BODY_Brosnan_Tuxedo,                   HEAD_Male_Alan, 1.0446},
    {getStringID(LTITLE, TITLE_STR_208_PETE), MALE,   IMG_MPC_RANDOM, BODY_Brosnan_Tuxedo,                   HEAD_Male_Pete, 1.0446},
    {getStringID(LTITLE, TITLE_STR_209_SHAUN), MALE,   IMG_MPC_RANDOM, BODY_Brosnan_Tuxedo,                   HEAD_Male_Shaun, 1.0446},
    {getStringID(LTITLE, TITLE_STR_210_DWAYNE), MALE,   IMG_MPC_RANDOM, BODY_Brosnan_Tuxedo,                   HEAD_Male_Dwayne, 1.0446},
    {getStringID(LTITLE, TITLE_STR_211_DES), MALE,   IMG_MPC_RANDOM, BODY_Brosnan_Tuxedo,                   HEAD_Male_Des, 1.0446},
    {getStringID(LTITLE, TITLE_STR_212_CHRIS), MALE,   IMG_MPC_RANDOM, BODY_Brosnan_Tuxedo,                   HEAD_Male_Chris, 1.0446},
    {getStringID(LTITLE, TITLE_STR_213_LEE), MALE,   IMG_MPC_RANDOM, BODY_Brosnan_Tuxedo,                   HEAD_Male_Lee, 1.0446},
    {getStringID(LTITLE, TITLE_STR_214_NEIL), MALE,   IMG_MPC_RANDOM, BODY_Brosnan_Tuxedo,                   HEAD_Male_Neil, 1.0446},
    {getStringID(LTITLE, TITLE_STR_215_JIM), MALE,   IMG_MPC_RANDOM, BODY_Brosnan_Tuxedo,                   HEAD_Male_Jim, 1.0446},
    {getStringID(LTITLE, TITLE_STR_216_ROBIN), MALE,   IMG_MPC_RANDOM, BODY_Brosnan_Tuxedo,                   HEAD_Male_Robin, 1.0446},
    {getStringID(LTITLE, TITLE_STR_217_STEVEH), MALE,   IMG_MPC_RANDOM, BODY_Brosnan_Tuxedo,                   HEAD_Male_Steve_H, 1.0446},
    {getStringID(LTITLE, TITLE_STR_218_TERRORIST), MALE,   IMG_MPC_RANDOM, BODY_Brosnan_Tuxedo,                   HEAD_Male_Terrorist, 1.0446},
    {getStringID(LTITLE, TITLE_STR_219_BIKER), MALE,   IMG_MPC_RANDOM, BODY_Brosnan_Tuxedo,                   HEAD_Male_Biker, 1.0446},
    {getStringID(LTITLE, TITLE_STR_220_JOEL), MALE,   IMG_MPC_RANDOM, BODY_Brosnan_Tuxedo,                   HEAD_Male_Joel, 1.0446},
    {getStringID(LTITLE, TITLE_STR_221_SCOTT), MALE,   IMG_MPC_RANDOM, BODY_Brosnan_Tuxedo,                   HEAD_Male_Scott, 1.0446},
    {getStringID(LTITLE, TITLE_STR_222_JOE), MALE,   IMG_MPC_RANDOM, BODY_Brosnan_Tuxedo,                   HEAD_Male_Joe, 1.0446},
    {getStringID(LTITLE, TITLE_STR_223_SALLY), FEMALE, IMG_MPC_RANDOM, BODY_Brosnan_Tuxedo,                   HEAD_Female_Sally, 1.0446},
    {getStringID(LTITLE, TITLE_STR_224_MARION), FEMALE, IMG_MPC_RANDOM, BODY_Brosnan_Tuxedo,                   HEAD_Female_Marion_Rosika, 1.0446},
    {getStringID(LTITLE, TITLE_STR_225_MANDY), FEMALE, IMG_MPC_RANDOM, BODY_Brosnan_Tuxedo,                   HEAD_Female_Mandy, 1.0446},
    {getStringID(LTITLE, TITLE_STR_226_VIVIEN), FEMALE, IMG_MPC_RANDOM, BODY_Brosnan_Tuxedo,                   HEAD_Female_Vivien, 1.0446}
    /* PORT: the cast's other outfits, appended so saved character numbers
     * keep their meaning. Names come from portMpCharName. */
    ,
    {getStringID(LTITLE, TITLE_STR_184_BOND), MALE,   IMG_MPC_BROSNAN, BODY_Special_Operations_Uniform,       HEAD_Male_Brosnan_Boiler, 1.0},
    {getStringID(LTITLE, TITLE_STR_184_BOND), MALE,   IMG_MPC_BROSNAN, BODY_Formal_Wear,                      HEAD_Male_Brosnan_Default, 1.0},
    {getStringID(LTITLE, TITLE_STR_184_BOND), MALE,   IMG_MPC_BROSNAN, BODY_Jungle_Fatigues,                  HEAD_Male_Brosnan_Jungle, 1.0},
    {getStringID(LTITLE, TITLE_STR_184_BOND), MALE,   IMG_MPC_BROSNAN, BODY_Parka,                            HEAD_Male_Brosnan_Default, 1.0},
    {getStringID(LTITLE, TITLE_STR_188_TREVELYAN), MALE, IMG_MPC_TREVELYAN, BODY_Trevelyan_006,               HEAD_Male_Brosnan_Tuxedo, 1.0},
    {getStringID(LTITLE, TITLE_STR_191_NATALYA), FEMALE, IMG_MPC_NATALYA, BODY_Natalya_Jungle_Fatigues,       HEAD_Male_Brosnan_Tuxedo, 0.96609998}
};
#else
struct MP_selectable_chars mp_chr_setup[PORT_MP_CHAR_CAP] = {
    {getStringID(LTITLE, TITLE_STR_184_BOND), MALE,   IMG_MPC_BROSNAN, BODY_Brosnan_Tuxedo,                   HEAD_Male_Brosnan_Tuxedo, 1.0},
    {getStringID(LTITLE, TITLE_STR_191_NATALYA), FEMALE, IMG_MPC_NATALYA, BODY_Natalya_Skirt,            HEAD_Male_Brosnan_Tuxedo, 0.96609998},
    {getStringID(LTITLE, TITLE_STR_188_TREVELYAN), MALE,   IMG_MPC_TREVELYAN, BODY_Trevelyan_Janus,          HEAD_Male_Brosnan_Tuxedo, 1.0},
    {getStringID(LTITLE, TITLE_STR_190_XENIA), FEMALE, IMG_MPC_XENIA, BODY_Xenia,                    HEAD_Male_Brosnan_Tuxedo, 1.0},
    {getStringID(LTITLE, TITLE_STR_187_OURUMOV), MALE,   IMG_MPC_OURUMOV, BODY_Ourumov,                  HEAD_Male_Brosnan_Tuxedo, 1.0778},
    {getStringID(LTITLE, TITLE_STR_186_BORIS), MALE,   IMG_MPC_BORIS, BODY_Boris,                    HEAD_Male_Brosnan_Tuxedo, 0.9702},
    {getStringID(LTITLE, TITLE_STR_189_VALENTIN), MALE,   IMG_MPC_VALENTIN, BODY_Valentin_,                HEAD_Male_Brosnan_Tuxedo, 0.93239999},
    {getStringID(LTITLE, TITLE_STR_185_MISHKIN), MALE,   IMG_MPC_MISHKIN, BODY_Siberian_Guard_1_Mishkin, HEAD_Male_Mishkin, 1.0},
    {getStringID(LTITLE, TITLE_STR_194_MAYDAY), FEMALE, IMG_MPC_MAYDAY, BODY_Mayday,                   HEAD_Male_Brosnan_Tuxedo, 1.0},
    {getStringID(LTITLE, TITLE_STR_193_JAWS), MALE,   IMG_MPC_JAWS, BODY_Jaws,                     HEAD_Male_Brosnan_Tuxedo, 1.199},
    {getStringID(LTITLE, TITLE_STR_195_ODDJOB), MALE,   IMG_MPC_ODDJOB, BODY_Oddjob,                   HEAD_Male_Brosnan_Tuxedo,0.78780001},
    {getStringID(LTITLE, TITLE_STR_192_BARONSAMEDI), MALE,   IMG_MPC_BARON, BODY_Baron_Samedi,             HEAD_Male_Brosnan_Tuxedo, 1.0},
    {getStringID(LTITLE, TITLE_STR_287_RUSSIANSOLDIER), MALE,   IMG_MPC_RANDOM, BODY_Russian_Soldier,          HEAD_Male_Mark, 1.0},
    {getStringID(LTITLE, TITLE_STR_288_RUSSIANINFANTRY), MALE,   IMG_MPC_RANDOM, BODY_Russian_Infantry,         HEAD_Male_Karl, 1.0},
    {getStringID(LTITLE, TITLE_STR_289_SCIENTIST), MALE,   IMG_MPC_RANDOM, BODY_Scientist_1_Male,         HEAD_Male_Dave_Dr_Doak, 1.0},
    {getStringID(LTITLE, TITLE_STR_289_SCIENTIST), FEMALE, IMG_MPC_RANDOM, BODY_Scientist_2_Female,       HEAD_Female_Sally, 0.91},
    {getStringID(LTITLE, TITLE_STR_290_RUSSIANCOMMANDANT), MALE,   IMG_MPC_RANDOM, BODY_Russian_Commandant,       HEAD_Male_Martin, 1.0},
    {getStringID(LTITLE, TITLE_STR_291_JANUSMARINE), MALE,   IMG_MPC_RANDOM, BODY_Janus_Marine,             HEAD_Male_Steve_Ellis, 1.0},
    {getStringID(LTITLE, TITLE_STR_292_NAVALOFFICER), MALE,   IMG_MPC_RANDOM, BODY_Naval_Officer,            HEAD_Male_Duncan, 1.0},
    {getStringID(LTITLE, TITLE_STR_293_HELICOPTERPILOT), MALE,   IMG_MPC_RANDOM, BODY_Helicopter_Pilot,         HEAD_Male_Pete, 1.0},
    {getStringID(LTITLE, TITLE_STR_294_STPETERSBURGARD), MALE,   IMG_MPC_RANDOM, BODY_St_Petersburg_Guard,      HEAD_Male_Ken, 1.0},
    {getStringID(LTITLE, TITLE_STR_295_CIVILIAN), FEMALE, IMG_MPC_RANDOM, BODY_Civilian_1_Female,        HEAD_Female_Marion_Rosika, 0.9},
    {getStringID(LTITLE, TITLE_STR_295_CIVILIAN), MALE,   IMG_MPC_RANDOM, BODY_Civilian_2,               HEAD_Male_Graeme, 1.0},
    {getStringID(LTITLE, TITLE_STR_295_CIVILIAN), MALE,   IMG_MPC_RANDOM, BODY_Civilian_3,               HEAD_Male_Grant, 1.0},
    {getStringID(LTITLE, TITLE_STR_295_CIVILIAN), MALE,   IMG_MPC_RANDOM, BODY_Civilian_4,               HEAD_Male_Dwayne, 1.0},
    {getStringID(LTITLE, TITLE_STR_296_SIBERIANGUARD), MALE,   IMG_MPC_RANDOM, BODY_Siberian_Guard_1_Mishkin, HEAD_Male_Lee, 1.0},
    {getStringID(LTITLE, TITLE_STR_297_ARCTICCOMMANDO), MALE,   IMG_MPC_RANDOM, BODY_Arctic_Commando,          HEAD_Male_Chris, 1.0},
    {getStringID(LTITLE, TITLE_STR_296_SIBERIANGUARD), MALE,   IMG_MPC_RANDOM, BODY_Siberian_Guard_2,         HEAD_Male_Scott, 1.0},
    {getStringID(LTITLE, TITLE_STR_298_SIBERIANSPECIALFORCES), MALE,   IMG_MPC_RANDOM, BODY_Siberian_Special_Forces,  HEAD_Male_Alan, 1.0},
    {getStringID(LTITLE, TITLE_STR_299_JUNGLECOMMANDO), MALE,   IMG_MPC_RANDOM, BODY_Jungle_Commando,          HEAD_Male_Joel, 1.0},
    {getStringID(LTITLE, TITLE_STR_300_JANUSSPECIALFORCES), MALE,   IMG_MPC_RANDOM, BODY_Janus_Special_Forces,     HEAD_Male_B, 1.0},
    {getStringID(LTITLE, TITLE_STR_301_MOONRAKERELITE), MALE,   IMG_MPC_RANDOM, BODY_Moonraker_Elite_1_Male,   HEAD_Male_Neil, 1.0},
    {getStringID(LTITLE, TITLE_STR_301_MOONRAKERELITE), FEMALE, IMG_MPC_RANDOM, BODY_Moonraker_Elite_2_Female, HEAD_Female_Vivien, 0.88},
    {getStringID(LTITLE, TITLE_STR_196_ROSIKA), FEMALE, IMG_MPC_RANDOM, BODY_Rosika,                   HEAD_Female_Marion_Rosika, 0.88529998},
    {getStringID(LTITLE, TITLE_STR_197_KARL), MALE,   IMG_MPC_RANDOM, BODY_Brosnan_Tuxedo,                   HEAD_Male_Karl, 1.0446},
    {getStringID(LTITLE, TITLE_STR_198_MARTIN), MALE,   IMG_MPC_RANDOM, BODY_Brosnan_Tuxedo,                   HEAD_Male_Martin, 1.0446},
    {getStringID(LTITLE, TITLE_STR_199_MARK), MALE,   IMG_MPC_RANDOM, BODY_Brosnan_Tuxedo,                   HEAD_Male_Mark, 1.0446},
    {getStringID(LTITLE, TITLE_STR_200_DAVE), MALE,   IMG_MPC_RANDOM, BODY_Brosnan_Tuxedo,                   HEAD_Male_Dave_Dr_Doak, 1.0446},
    {getStringID(LTITLE, TITLE_STR_201_DUNCAN), MALE,   IMG_MPC_RANDOM, BODY_Brosnan_Tuxedo,                   HEAD_Male_Duncan, 1.0446},
    {getStringID(LTITLE, TITLE_STR_202_B), FEMALE, IMG_MPC_RANDOM, BODY_Brosnan_Tuxedo,                   HEAD_Male_B, 1.0446},
    {getStringID(LTITLE, TITLE_STR_203_STEVEE), MALE,   IMG_MPC_RANDOM, BODY_Brosnan_Tuxedo,                   HEAD_Male_Steve_Ellis, 1.0446},
    {getStringID(LTITLE, TITLE_STR_204_GRANT), MALE,   IMG_MPC_RANDOM, BODY_Brosnan_Tuxedo,                   HEAD_Male_Grant, 1.0446},
    {getStringID(LTITLE, TITLE_STR_205_GRAEME), MALE,   IMG_MPC_RANDOM, BODY_Brosnan_Tuxedo,                   HEAD_Male_Graeme, 1.0446},
    {getStringID(LTITLE, TITLE_STR_206_KEN), MALE,   IMG_MPC_RANDOM, BODY_Brosnan_Tuxedo,                   HEAD_Male_Ken, 1.0446},
    {getStringID(LTITLE, TITLE_STR_207_ALAN), MALE,   IMG_MPC_RANDOM, BODY_Brosnan_Tuxedo,                   HEAD_Male_Alan, 1.0446},
    {getStringID(LTITLE, TITLE_STR_208_PETE), MALE,   IMG_MPC_RANDOM, BODY_Brosnan_Tuxedo,                   HEAD_Male_Pete, 1.0446},
    {getStringID(LTITLE, TITLE_STR_209_SHAUN), MALE,   IMG_MPC_RANDOM, BODY_Brosnan_Tuxedo,                   HEAD_Male_Shaun, 1.0446},
    {getStringID(LTITLE, TITLE_STR_210_DWAYNE), MALE,   IMG_MPC_RANDOM, BODY_Brosnan_Tuxedo,                   HEAD_Male_Dwayne, 1.0446},
    {getStringID(LTITLE, TITLE_STR_211_DES), MALE,   IMG_MPC_RANDOM, BODY_Brosnan_Tuxedo,                   HEAD_Male_Des, 1.0446},
    {getStringID(LTITLE, TITLE_STR_212_CHRIS), MALE,   IMG_MPC_RANDOM, BODY_Brosnan_Tuxedo,                   HEAD_Male_Chris, 1.0446},
    {getStringID(LTITLE, TITLE_STR_213_LEE), MALE,   IMG_MPC_RANDOM, BODY_Brosnan_Tuxedo,                   HEAD_Male_Lee, 1.0446},
    {getStringID(LTITLE, TITLE_STR_214_NEIL), MALE,   IMG_MPC_RANDOM, BODY_Brosnan_Tuxedo,                   HEAD_Male_Neil, 1.0446},
    {getStringID(LTITLE, TITLE_STR_215_JIM), MALE,   IMG_MPC_RANDOM, BODY_Brosnan_Tuxedo,                   HEAD_Male_Jim, 1.0446},
    {getStringID(LTITLE, TITLE_STR_216_ROBIN), MALE,   IMG_MPC_RANDOM, BODY_Brosnan_Tuxedo,                   HEAD_Male_Robin, 1.0446},
    {getStringID(LTITLE, TITLE_STR_217_STEVEH), MALE,   IMG_MPC_RANDOM, BODY_Brosnan_Tuxedo,                   HEAD_Male_Steve_H, 1.0446},
    {getStringID(LTITLE, TITLE_STR_218_TERRORIST), MALE,   IMG_MPC_RANDOM, BODY_Brosnan_Tuxedo,                   HEAD_Male_Terrorist, 1.0446},
    {getStringID(LTITLE, TITLE_STR_219_BIKER), MALE,   IMG_MPC_RANDOM, BODY_Brosnan_Tuxedo,                   HEAD_Male_Biker, 1.0446},
    {getStringID(LTITLE, TITLE_STR_220_JOEL), MALE,   IMG_MPC_RANDOM, BODY_Brosnan_Tuxedo,                   HEAD_Male_Joel, 1.0446},
    {getStringID(LTITLE, TITLE_STR_221_SCOTT), MALE,   IMG_MPC_RANDOM, BODY_Brosnan_Tuxedo,                   HEAD_Male_Scott, 1.0446},
    {getStringID(LTITLE, TITLE_STR_222_JOE), MALE,   IMG_MPC_RANDOM, BODY_Brosnan_Tuxedo,                   HEAD_Male_Joe, 1.0446},
    {getStringID(LTITLE, TITLE_STR_223_SALLY), FEMALE, IMG_MPC_RANDOM, BODY_Brosnan_Tuxedo,                   HEAD_Female_Sally, 1.0446},
    {getStringID(LTITLE, TITLE_STR_224_MARION), FEMALE, IMG_MPC_RANDOM, BODY_Brosnan_Tuxedo,                   HEAD_Female_Marion_Rosika, 1.0446},
    {getStringID(LTITLE, TITLE_STR_225_MANDY), FEMALE, IMG_MPC_RANDOM, BODY_Brosnan_Tuxedo,                   HEAD_Female_Mandy, 1.0446},
    {getStringID(LTITLE, TITLE_STR_226_VIVIEN), FEMALE, IMG_MPC_RANDOM, BODY_Brosnan_Tuxedo,                   HEAD_Female_Vivien, 1.0446}
    /* PORT: the cast's other outfits, appended so saved character numbers
     * keep their meaning. Names come from portMpCharName. */
    ,
    {getStringID(LTITLE, TITLE_STR_184_BOND), MALE,   IMG_MPC_BROSNAN, BODY_Special_Operations_Uniform,       HEAD_Male_Brosnan_Boiler, 1.0},
    {getStringID(LTITLE, TITLE_STR_184_BOND), MALE,   IMG_MPC_BROSNAN, BODY_Formal_Wear,                      HEAD_Male_Brosnan_Default, 1.0},
    {getStringID(LTITLE, TITLE_STR_184_BOND), MALE,   IMG_MPC_BROSNAN, BODY_Jungle_Fatigues,                  HEAD_Male_Brosnan_Jungle, 1.0},
    {getStringID(LTITLE, TITLE_STR_184_BOND), MALE,   IMG_MPC_BROSNAN, BODY_Parka,                            HEAD_Male_Brosnan_Default, 1.0},
    {getStringID(LTITLE, TITLE_STR_188_TREVELYAN), MALE, IMG_MPC_TREVELYAN, BODY_Trevelyan_006,               HEAD_Male_Brosnan_Tuxedo, 1.0},
    {getStringID(LTITLE, TITLE_STR_191_NATALYA), FEMALE, IMG_MPC_NATALYA, BODY_Natalya_Jungle_Fatigues,       HEAD_Male_Brosnan_Tuxedo, 0.96609998}
};
#endif


//D:8002B498
struct MP_handicap_menu MP_handicap_table[] = {
    {getStringID(LTITLE, TITLE_STR_61_HERO), 0, 10.0},       // "Health -10\n(Hero)"
    {getStringID(LTITLE, TITLE_STR_62_VET4), 0, 2.8560996},  // "Health -4\n(Veteran)"
    {getStringID(LTITLE, TITLE_STR_63_VET3), 0, 2.1969998},  // "Health -3\n(Veteran)"
    {getStringID(LTITLE, TITLE_STR_64_VET2), 0, 1.6899998},  // "Health -2\n(Veteran)"
    {getStringID(LTITLE, TITLE_STR_65_VET1), 0, 1.3},        // "Health -1\n(Veteran)"
    {getStringID(LTITLE, TITLE_STR_66_HEALTH_NORMAL), 0, 1.0},        // "Health +0\n(Normal)"
    {getStringID(LTITLE, TITLE_STR_67_NOVICE1), 0, 0.76923078}, // "Health +1\n(Novice)"
    {getStringID(LTITLE, TITLE_STR_68_NOVICE2), 0, 0.59171599}, // "Health +2\n(Novice)"
    {getStringID(LTITLE, TITLE_STR_69_NOVICE3), 0, 0.45516616}, // "Health +3\n(Novice)"
    {getStringID(LTITLE, TITLE_STR_70_NOVICE4), 0, 0.35012782}, // "Health +4\n(Novice)"
    {getStringID(LTITLE, TITLE_STR_71_ROOKIE), 0, 0.1}         // "Health +10\n(Rookie)"
};

//D:8002B4F0
struct MP_controller_configuration_menu MP_controller_configuration_table[] = {
    {getStringID(LTITLE, TITLE_STR_277_11HONEY), 0, 1}, //1.1 Honey*
    {getStringID(LTITLE, TITLE_STR_278_12SOLITAIRE), 1, 1}, //1.2 Solitaire*
    {getStringID(LTITLE, TITLE_STR_279_13KISSY), 2, 1}, //1.3 Kissy*
    {getStringID(LTITLE, TITLE_STR_280_14GOODNIGHT), 3, 1}, //1.4 Goodnight*
    {getStringID(LTITLE, TITLE_STR_281_21PLENTY), 4, 2}, //2.1 Plenty*
    {getStringID(LTITLE, TITLE_STR_282_22GALORE), 5, 2}, //2.2 Galore*
    {getStringID(LTITLE, TITLE_STR_283_23DOMINO), 6, 2}, //2.3 Domino*
    {getStringID(LTITLE, TITLE_STR_284_24GOODHEAD), 7, 2}  //2.4 Goodhead*
};

//D:8002B510
struct MP_sight_aim_settings mp_sight_adjust_table[] = {
    {getStringID(LTITLE, TITLE_STR_72_SOFFAOFF), 0, 0}, // "Sight OFF, Auto Aim OFF"
    {getStringID(LTITLE, TITLE_STR_73_SONAOFF), 1, 0}, // "Sight ON, Auto Aim OFF"
    {getStringID(LTITLE, TITLE_STR_74_SOFFAON), 0, 1}, // "Sight OFF, Auto Aim ON"
    {getStringID(LTITLE, TITLE_STR_75_SONAON), 1, 1}  // "Sight ON, Auto Aim ON"
};

s32 selected_num_players = 0;
s32 player_char[MAX_PLAYER_COUNT] = { -1, -1, -1, -1,
#if MAX_PLAYER_COUNT > 4
                                       -1, -1, -1, -1   /* PORT: online seats 4-7 */
#endif
};
s32 MP_stage_selected = MP_STAGE_TEMPLE;
s32 game_length = LEN_10MIN; //10minutes
s32 aim_sight_adjustment = 3; //"Sight ON, Auto Aim ON"
s32 scenario = SCENARIO_NORMAL;

s32 unlock_stage_select = TRUE;
s32 unlock_game_length = TRUE;
s32 unlock_chars = TRUE;
s32 unlock_weapon_select = TRUE;
s32 unlock_handicap = TRUE;
s32 unlock_control_style = TRUE;
s32 unlock_aim_sight = TRUE;

u32 D_8002B560 = 0;

//D:8002B564
s16 solo_target_time_array[20][3] = {
    {0, 160, 0}, // Dam
    {0, 0, 125}, // Facility
    {300, 0, 0}, // Runway
    {0, 210, 0}, // Surface 1
    {0, 0, 240}, // Bunker 1
    {180, 0, 0}, // Silo
    {0, 270, 0}, // Frigate
    {0, 0, 255}, // Surface 2
    {90, 0, 0},  // Bunker 2
    {0, 195, 0}, // Statue
    {0, 0, 80},  // Archives
    {105, 0, 0}, // Streets
    {0, 100, 0}, // Depot
    {0, 0, 325}, // Train
    {225, 0, 0}, // Jungle
    {0, 600, 0}, // Control
    {0, 0, 570}, // Caverns
    {135, 0, 0}, // Cradle
    {0, 540, 0}, // Aztec
    {0, 0, 360}  // Egyptian
};

s32 totalunlockedcheats = 0;
s32 cheathighlighted = 0; // 0x8002B5E0


u32 MP_menu_selected_option = 0;
s32 intro_character_index = 0;
u32 randomly_selected_intro_animation = ANIM_idle;
u32 intro_animation_count = 0;
struct Model *cast_model = NULL;
struct Model *cast_model_weapon = NULL;
u32 full_actor_intro = 0;

struct intro_char intro_char_table[] = {
    {BODY_Brosnan_Tuxedo,             HEAD_Male_Brosnan_Tuxedo, getStringID(LTITLE, TITLE_STR_227_LF),            getStringID(LTITLE, TITLE_STR_228_THEACTORS),             getStringID(LTITLE, TITLE_STR_227_LF),               0, 1},
    {BODY_Special_Operations_Uniform, HEAD_Male_Brosnan_Boiler, getStringID(LTITLE, TITLE_STR_229_STARRING),      getStringID(LTITLE, TITLE_STR_232_007),                   getStringID(LTITLE, TITLE_STR_233_JAMESBOND),        0, 0},
    {BODY_Natalya_Skirt,              HEAD_FIXED,               getStringID(LTITLE, TITLE_STR_229_STARRING),      getStringID(LTITLE, TITLE_STR_234_NATALYASIMONOVA),       getStringID(LTITLE, TITLE_STR_227_LF),               0, 0},
    {BODY_Trevelyan_006,              HEAD_FIXED,               getStringID(LTITLE, TITLE_STR_229_STARRING),      getStringID(LTITLE, TITLE_STR_235_006),                   getStringID(LTITLE, TITLE_STR_236_ALECTREVELYAN),    0, 0},
    {BODY_Xenia,                      HEAD_FIXED,               getStringID(LTITLE, TITLE_STR_230_ALSOFEATURING), getStringID(LTITLE, TITLE_STR_237_JANUSOPPERATIVE),       getStringID(LTITLE, TITLE_STR_238_XENIAONPTOPP),     0, 0},
    {BODY_Ourumov,                    HEAD_FIXED,               getStringID(LTITLE, TITLE_STR_230_ALSOFEATURING), getStringID(LTITLE, TITLE_STR_239_GENERAL),               getStringID(LTITLE, TITLE_STR_240_ARKADYOURUMOV),    0, 0},
    {BODY_Boris,                      HEAD_FIXED,               getStringID(LTITLE, TITLE_STR_230_ALSOFEATURING), getStringID(LTITLE, TITLE_STR_241_BORISGRISHENKO),        getStringID(LTITLE, TITLE_STR_227_LF),               0, 0},
    {BODY_Valentin_,                  HEAD_FIXED,               getStringID(LTITLE, TITLE_STR_230_ALSOFEATURING), getStringID(LTITLE, TITLE_STR_242_EXKGBAGENT),            getStringID(LTITLE, TITLE_STR_243_VELENTINZUKOVSKY), 0, 0},
    {BODY_Siberian_Guard_1_Mishkin,   HEAD_Male_Mishkin,        getStringID(LTITLE, TITLE_STR_230_ALSOFEATURING), getStringID(LTITLE, TITLE_STR_244_DEFENSEMINISTER),       getStringID(LTITLE, TITLE_STR_245_DIMITRIMISHKIN),   0, 0},
    {BODY_Russian_Soldier,            HEAD_RANDOM,              getStringID(LTITLE, TITLE_STR_227_LF),            getStringID(LTITLE, TITLE_STR_253_RUSSIANSOLDIER),        getStringID(LTITLE, TITLE_STR_227_LF),               0, 1},
    {BODY_Russian_Infantry,           HEAD_RANDOM,              getStringID(LTITLE, TITLE_STR_227_LF),            getStringID(LTITLE, TITLE_STR_252_RUSSIANINFANTRY),       getStringID(LTITLE, TITLE_STR_227_LF),               0, 1},
    {BODY_Scientist_1_Male,           HEAD_RANDOM,              getStringID(LTITLE, TITLE_STR_227_LF),            getStringID(LTITLE, TITLE_STR_263_SCIENTIST),             getStringID(LTITLE, TITLE_STR_227_LF),               0, 1},
    {BODY_Scientist_2_Female,         HEAD_RANDOM,              getStringID(LTITLE, TITLE_STR_227_LF),            getStringID(LTITLE, TITLE_STR_263_SCIENTIST),             getStringID(LTITLE, TITLE_STR_227_LF),               0, 1},
    {BODY_Russian_Commandant,         HEAD_RANDOM,              getStringID(LTITLE, TITLE_STR_227_LF),            getStringID(LTITLE, TITLE_STR_256_RUSSIANCOMMANDANT),     getStringID(LTITLE, TITLE_STR_227_LF),               0, 1},
    {BODY_Janus_Marine,               HEAD_RANDOM,              getStringID(LTITLE, TITLE_STR_227_LF),            getStringID(LTITLE, TITLE_STR_254_JANUSMARINE),           getStringID(LTITLE, TITLE_STR_227_LF),               0, 1},
    {BODY_Naval_Officer,              HEAD_RANDOM,              getStringID(LTITLE, TITLE_STR_227_LF),            getStringID(LTITLE, TITLE_STR_257_NAVALOFFICER),          getStringID(LTITLE, TITLE_STR_227_LF),               0, 1},
    {BODY_Helicopter_Pilot,           HEAD_FIXED,               getStringID(LTITLE, TITLE_STR_227_LF),            getStringID(LTITLE, TITLE_STR_262_HELICOPTERPILOT),       getStringID(LTITLE, TITLE_STR_227_LF),               0, 1},
    {BODY_St_Petersburg_Guard,        HEAD_RANDOM,              getStringID(LTITLE, TITLE_STR_227_LF),            getStringID(LTITLE, TITLE_STR_251_STPETERSBURGGUARD),     getStringID(LTITLE, TITLE_STR_227_LF),               0, 1},
    {BODY_Civilian_1_Female,          HEAD_RANDOM,              getStringID(LTITLE, TITLE_STR_227_LF),            getStringID(LTITLE, TITLE_STR_264_CIVILIAN),              getStringID(LTITLE, TITLE_STR_227_LF),               0, 1},
    {BODY_Civilian_2,                 HEAD_RANDOM,              getStringID(LTITLE, TITLE_STR_227_LF),            getStringID(LTITLE, TITLE_STR_264_CIVILIAN),              getStringID(LTITLE, TITLE_STR_227_LF),               0, 1},
    {BODY_Civilian_3,                 HEAD_RANDOM,              getStringID(LTITLE, TITLE_STR_227_LF),            getStringID(LTITLE, TITLE_STR_264_CIVILIAN),              getStringID(LTITLE, TITLE_STR_227_LF),               0, 1},
    {BODY_Civilian_4,                 HEAD_RANDOM,              getStringID(LTITLE, TITLE_STR_227_LF),            getStringID(LTITLE, TITLE_STR_264_CIVILIAN),              getStringID(LTITLE, TITLE_STR_227_LF),               0, 1},
    {BODY_Siberian_Guard_1_Mishkin,   HEAD_RANDOM,              getStringID(LTITLE, TITLE_STR_227_LF),            getStringID(LTITLE, TITLE_STR_258_SIBERIANGUARD),         getStringID(LTITLE, TITLE_STR_227_LF),               0, 1},
    {BODY_Arctic_Commando,            HEAD_RANDOM,              getStringID(LTITLE, TITLE_STR_227_LF),            getStringID(LTITLE, TITLE_STR_259_ARCTICCOMMANDO),        getStringID(LTITLE, TITLE_STR_227_LF),               0, 1},
    {BODY_Siberian_Guard_2,           HEAD_RANDOM,              getStringID(LTITLE, TITLE_STR_227_LF),            getStringID(LTITLE, TITLE_STR_258_SIBERIANGUARD),         getStringID(LTITLE, TITLE_STR_227_LF),               0, 1},
    {BODY_Siberian_Special_Forces,    HEAD_FIXED,               getStringID(LTITLE, TITLE_STR_227_LF),            getStringID(LTITLE, TITLE_STR_260_SIBERIANSPECIALFORCES), getStringID(LTITLE, TITLE_STR_227_LF),               0, 1},
    {BODY_Jungle_Commando,            HEAD_RANDOM,              getStringID(LTITLE, TITLE_STR_227_LF),            getStringID(LTITLE, TITLE_STR_250_JUNGLECOMMANDO),        getStringID(LTITLE, TITLE_STR_227_LF),               0, 1},
    {BODY_Janus_Special_Forces,       HEAD_RANDOM,              getStringID(LTITLE, TITLE_STR_227_LF),            getStringID(LTITLE, TITLE_STR_255_JANUSSPECIALFORCES),    getStringID(LTITLE, TITLE_STR_227_LF),               0, 1},
    {BODY_Moonraker_Elite_1_Male,     HEAD_RANDOM,              getStringID(LTITLE, TITLE_STR_227_LF),            getStringID(LTITLE, TITLE_STR_261_MOOKRAKERELITE),        getStringID(LTITLE, TITLE_STR_227_LF),               0, 1},
    {BODY_Moonraker_Elite_2_Female,   HEAD_RANDOM,              getStringID(LTITLE, TITLE_STR_227_LF),            getStringID(LTITLE, TITLE_STR_261_MOOKRAKERELITE),        getStringID(LTITLE, TITLE_STR_227_LF),               0, 1},
    {BODY_Mayday,                     HEAD_FIXED,               getStringID(LTITLE, TITLE_STR_231_GUESTSTAR),     getStringID(LTITLE, TITLE_STR_246_MAYDAY),                getStringID(LTITLE, TITLE_STR_227_LF),               0, 0},
    {BODY_Jaws,                       HEAD_FIXED,               getStringID(LTITLE, TITLE_STR_231_GUESTSTAR),     getStringID(LTITLE, TITLE_STR_247_JAWS),                  getStringID(LTITLE, TITLE_STR_227_LF),               0, 0},
    {BODY_Oddjob,                     HEAD_FIXED,               getStringID(LTITLE, TITLE_STR_231_GUESTSTAR),     getStringID(LTITLE, TITLE_STR_248_ODDJOB),                getStringID(LTITLE, TITLE_STR_227_LF),               0, 0},
    {BODY_Baron_Samedi,               HEAD_FIXED,               getStringID(LTITLE, TITLE_STR_231_GUESTSTAR),     getStringID(LTITLE, TITLE_STR_249_BERONSAMEDI),           getStringID(LTITLE, TITLE_STR_227_LF),               0, 0},
    {0xFFFFFFFF,                      0,                        0,                                                0,                                                        0,                                                   0, 0}
};

/**
 * Serve the cast parade's character list from THIS cart
 * (docs/port/mod-table-indexes.md).
 *
 * Every field in it is an index into another table - the character records
 * for body/head, the title text bank for the three strings - so the compiled
 * copy only means anything on a cart that kept Rare's numbering. Goldfinger
 * did not, and its parade showed Rare's ids resolved against its own
 * renumbered records: Murk's "the cast parade has the wrong model for each
 * character", his "some are missing heads" (an id that now names a body,
 * refused at the attach seam) and his "small model in the intro animation"
 * (an id that now names a HEAD, walked as a whole character). The cart's own
 * table has all three right.
 *
 * Stock address 0x8002B600, found by matching the compiled table's
 * big-endian image inside the cart's own data segment.
 */
void portIntroTableServeFromRom(void)
{
    /* {N64 offset, width, host offset}: no pointers - the same either side
     * (the sizeof check below holds it) */
    static const struct cdataField mapIntro[] = {
        {0x00, 4, 0x00}, {0x04, 4, 0x04},                                   /* body, head */
        {0x08, 2, 0x08}, {0x0A, 2, 0x0A}, {0x0C, 2, 0x0C}, {0x0E, 2, 0x0E}, /* the three text ids + RESERVED */
        {0x10, 4, 0x10},                                                    /* flag */
    };
    u32 count = (u32) (sizeof(intro_char_table) / sizeof(intro_char_table[0]));

    if (!romdataCdataEnabled()) {
        return;
    }
    if (sizeof(struct intro_char) != 0x14) {
        portConLogf("ge: romdata: cdata: intro_char is %u bytes, not 0x14 - cast table NOT served\n",
                    (u32) sizeof(struct intro_char));
        return;
    }

    romdataCdataServe("cast parade (intro_char_table)", 0x8002B600,
                      intro_char_table, sizeof(struct intro_char), sizeof(struct intro_char), count,
                      mapIntro, (u32) (sizeof(mapIntro) / sizeof(mapIntro[0])));
}

struct intro_animation intro_animation_table[] = {
    {ANIM_spotting_bond, 98.0, 1.0, 0},
    {ANIM_fire_standing_draw_one_handed_weapon_fast, 21.0, 1.0, 1},
    {ANIM_fire_standing_draw_one_handed_weapon_slow, 26.0, 1.0, 1},
    {ANIM_fire_step_right_one_handed_weapon, 0.0, 1.0, 1},
    {ANIM_fire_kneel_forward_one_handed_weapon_fast, 0.0, 1.0, 1},
    {ANIM_running_one_handed_weapon, 0.0, 0.91000003, 1},
    {ANIM_draw_one_handed_weapon_and_stand_up, 31.0, 1.0, 1},
    {ANIM_aim_one_handed_weapon_left_right, 0.0, 1.0, 1},
    {ANIM_cock_one_handed_weapon_and_turn_around, 0.0, 1.0, 1},
    {ANIM_cock_one_handed_weapon_turn_around_and_stand_up, 0.0, 1.0, 1},
    {ANIM_draw_one_handed_weapon_and_turn_around, 0.0, 1.0, 1},
    {ANIM_drop_weapon_and_show_fight_stance, 248.0, 1.0, 0},
    {ANIM_laughing_in_disbelief, 150.0, 1.0, 0},
    {ANIM_fire_hip_forward_one_handed_weapon, 0.0, 0.89999998, 1},
    {ANIM_fire_standing_left_one_handed_weapon_fast, 0.0, 0.89999998, 1},
    {ANIM_fire_kneel_left_one_handed_weapon_fast, 0.0, 0.89999998, 1},
    {ANIM_draw_one_handed_weapon_and_look_around, 51.0, 1.0, 1},
    {ANIM_aim_one_handed_weapon_left, 0.0, 0.89999998, 1},
    {ANIM_aim_one_handed_weapon_right, 0.0, 0.89999998, 1},
    {ANIM_conversation, 37.0, 1.0, 2},
    {ANIM_conversation_listener, 300.0, 1.0, 2},
    {ANIM_conversation_cleaned, 120.0, 1.0, 2},
    {0xFFFFFFFF, 0.0, 0.0, 0}
};

struct coord3d zeroCoord = { 0 };

#define INTRO_RANDOM_RIFLE_LEN 6
struct intro_random_rifles
{
    PROP props[INTRO_RANDOM_RIFLE_LEN];
};

struct intro_random_rifles random_rifles_in_intro = {
    PROP_CHRKALASH,
    PROP_CHRM16,
    PROP_CHRFNP90,
    PROP_CHRAUTOSHOT,
    PROP_CHRGRENADELAUNCH,
    PROP_CHRSNIPERRIFLE
};

#define INTRO_RANDOM_PISTO_LEN 10
struct intro_random_pistols
{
    PROP props[INTRO_RANDOM_PISTO_LEN];
};

struct intro_random_pistols random_pistols_in_intro = {
    PROP_CHRWPPK,
    PROP_CHRWPPKSIL,
    PROP_CHRSKORPION,
    PROP_CHRUZI,
    PROP_CHRUZI,
    PROP_CHRTT33,
    PROP_CHRTT33,
    PROP_CHRRUGER,
    PROP_CHRLASER,
    PROP_CHRGOLDEN
};

struct coord3d cast_camera_pos    = { 0.0f, 0.0f, 1.0f }; // campos in constructor_menu18_displaycast is set to this, but is then immediately overwritten, so the values here have no effect.
struct coord3d cast_camera_target = { 0.0f, 0.0f, 0.0f };
struct coord3d cast_camera_up     = { 0.0f, 1.0f, 0.0f }; // Display cast character up vector

ModelRenderData cast_renderdata_default = { NULL,
                                            TRUE,
                                            0x00000003,
                                            NULL,

                                            NULL,
                                            0,
                                            0,
                                            0,

                                            0,
                                            0,
                                            0,
                                            0,

                                            0,
                                           {0, 0, 0, 0},
                                           {0, 0, 0, 0},
                                           CULLMODE_BOTH};


struct coord3d cast_camera_offset = { 0.0f, 40.0f, 25.0f }; // vec in constructor_menu18_displaycast is initialized to this, but then gets overwritten before it's read, so these values don't have any effect.

u32 D_8002BAE8 = 0; // unused
u32 D_8002BAEC = 1; // unused

u16 color_palette_entries_50_percent[] = {1, 0x1F, 0x3C1, 0x3DF, 0x7801, 0x781F, 0x7BC1, 0x7BDF};


// forward declarations

Gfx* frontAddPreviousTabText(Gfx* DL);
s32 check_if_stage_completed_on_difficulty(int stage, DIFFICULTY difficulty);
s32 get_highest_unlocked_difficulty_for_level(s32 arg0);
Gfx *constructor_menu00_legalscreen(Gfx *DL);
Gfx *constructor_menu01_nintendo(Gfx *DL);
Gfx *constructor_menu02_rareware(Gfx *DL);
Gfx *constructor_menu03_eye(Gfx *DL);
Gfx *constructor_menu04_goldeneyelogo(Gfx *DL);
Gfx *constructor_menu05_fileselect(Gfx *DL);
Gfx *constructor_menu06_modesel(Gfx *DL);
Gfx *constructor_menu07_missionsel(Gfx *DL);
Gfx *constructor_menu08_difficulty(Gfx *DL);
Gfx *constructor_menu09_007options(Gfx *DL);
Gfx *constructor_menu0A_briefing(Gfx *DL);
Gfx *constructor_menu0C_missionfailed(Gfx *DL);
Gfx *constructor_menu0D_missioncomplete(Gfx *DL);
Gfx *constructor_menu0E_mpoptions(Gfx *DL);
Gfx *constructor_menu0F_mpcharsel(Gfx *DL);
Gfx *constructor_menu10_mphandicap(Gfx *DL);
Gfx *constructor_menu11_mpcontrol(Gfx *DL);
Gfx *constructor_menu12_mpstage(Gfx *DL);
Gfx *constructor_menu13_mpscenario(Gfx *DL);
Gfx *constructor_menu14_mpteams(Gfx *DL);
Gfx *constructor_menu15_cheat(Gfx *DL);
Gfx *constructor_menu16_nocontrollers(Gfx *DL);
Gfx *constructor_menu17_switchscreens(Gfx *DL);
Gfx *constructor_menu18_displaycast(Gfx *DL);
Gfx *constructor_menu19_spectrum(Gfx *DL);
void disable_all_switches(Model *arg0);
void set_item_visibility_in_objinstance(Model* objinstance, s32 item, s32 mode);
void set_cursor_to_stage_solo(LEVEL_SOLO_SEQUENCE level);
Gfx *display_aligned_white_text_to_screen(Gfx *dl, s32 arg1, s32 arg2, s32 halign, s32 valign, u8 *arg5, s32 arg6, s32 arg7);
void setCursorPOSforMode(int mode);
void set_cursor_pos_difficulty(int difficulty);

extern s32 portOnlineTestBuild(void);   /* port_options.c: GE_ONLINE_TEST, an open test build */
// end forward declarations.


Gfx *frontPrintText(Gfx *gdl, s32 *x, s32 *y, s8 *text, s32 second_font_table, s32 first_font_table, s32 arg6, s32 view_x, s32 view_y, s32 arg9, s32 arga)
{
    if (j_text_trigger != 0)
    {
        gdl = textRenderOutlined(
            gdl,
            x,
            y,
            text,
            second_font_table,
            first_font_table,
            arg6,
            (textglowR.r << 0x18) | (textglowG.r << 0x10) | (textglowB.r << 8) | textglowA.r,
            view_x,
            view_y,
            arg9,
            arga);
    }
    else
    {
        gdl = textRender(
            gdl,
            x,
            y,
            text,
            second_font_table,
            first_font_table,
            arg6,
            view_x,
            view_y,
            arg9,
            arga);
    }

    return gdl;
}


/* PORT: the cart's own answer per cheat (romdata_tables.c
 * cdataCheatUnlocks replays its jump table: a case that is `return 0` gives
 * 0, one that is `li v0,1` gives 1 - Tournament Edition makes its cheats
 * always available that way and hides the ones it has no name for); -1 =
 * the switch below decides, as on N64 */
s8 port_cheat_unlock_rule[128] = { [0 ... 127] = -1 };

s32 frontCheckIfCheatIsUnlocked(s32 cheat)
{
    if ((u32) cheat < 128 && port_cheat_unlock_rule[cheat] >= 0)
    {
        return port_cheat_unlock_rule[cheat];
    }
    switch(cheat)
    {
        case CHEAT_EXTRA_MP_CHARS:
        case CHEAT_MAXAMMO:
        case CHEAT_DEBUG_UNK5:
        case CHEAT_DEACTIVATE_INVINCIBILITY:
        case CHEAT_LINEMODE:
        case CHEAT_2X_HEALTH:
        case CHEAT_2X_ARMOR:
        case CHEAT_EXTRA_WEAPONS:
        case CHEAT_10X_HEALTH:
        case CHEAT_BONDPHASE:
        case CHEAT_DEBUG_POS:
        case CHEAT_UNLOCK_PAINTBALL:
        case CHEAT_UNLOCK_INVINCIBLE:
        case CHEAT_UNLOCK_DKMODE:
        case CHEAT_UNLOCK_2XGL:
        case CHEAT_UNLOCK_2XRL:
        case CHEAT_UNLOCK_TURBO:
        case CHEAT_UNLOCK_NORADAR:
        case CHEAT_UNLOCK_TINY:
        case CHEAT_UNLOCK_2XTKNIFE:
        case CHEAT_UNLOCK_FAST:
        case CHEAT_UNLOCK_INVIS:
        case CHEAT_UNLOCK_ENEMYRL:
        case CHEAT_UNLOCK_SLOW:
        case CHEAT_UNLOCK_SILVERPPK:
        case CHEAT_UNLOCK_2XHKNIFE:
        case CHEAT_UNLOCK_INFAMMO:
        case CHEAT_UNLOCK_2XFNP0:
        case CHEAT_UNLOCK_GOLDPPK:
        case CHEAT_UNLOCK_2XLASER:
        case CHEAT_UNLOCK_ALLGUNS:
        case CHEAT_UNLOCK_DAM:
        case CHEAT_UNLOCK_FACILITY:
        case CHEAT_UNLOCK_RUNWAY:
        case CHEAT_UNLOCK_SURFACE:
        case CHEAT_UNLOCK_BUNKER:
        case CHEAT_UNLOCK_SILO:
        case CHEAT_UNLOCK_FRIGATE:
        case CHEAT_UNLOCK_SURFACE2:
        case CHEAT_UNLOCK_BUNKER2:
        case CHEAT_UNLOCK_STATUE:
        case CHEAT_UNLOCK_ARCHIVES:
        case CHEAT_UNLOCK_STREETS:
        case CHEAT_UNLOCK_DEPOT:
        case CHEAT_UNLOCK_TRAIN:
        case CHEAT_UNLOCK_JUNGLE:
        case CHEAT_UNLOCK_CONTROL:
        case CHEAT_UNLOCK_CAVERNS:
        case CHEAT_UNLOCK_CRADLE:
        case CHEAT_UNLOCK_AZTEK:
        case CHEAT_UNLOCK_EGYPT:
        case CHEAT_PORT_SNIPER_ROCKET:
        case CHEAT_PORT_ENEMY_FF:
        case CHEAT_PORT_UNLOCK_DOORS:
            return 0;

        case CHEAT_INVINCIBILITY:
            return fileGetIsCheatUnlocked( fileGetSaveForFoldernum(selected_folder_num), SP_LEVEL_FACILITY);

        case CHEAT_ALLGUNS:
            return fileGetIsCheatUnlocked( fileGetSaveForFoldernum(selected_folder_num), SP_LEVEL_EGYPT);

        case CHEAT_NO_RADAR_MP:
            return fileGetIsCheatUnlocked( fileGetSaveForFoldernum(selected_folder_num), SP_LEVEL_FRIGATE);

        case CHEAT_FAST_ANIMATION:
            return fileGetIsCheatUnlocked( fileGetSaveForFoldernum(selected_folder_num), SP_LEVEL_STATUE);

        case CHEAT_INVISIBILITY:
            return fileGetIsCheatUnlocked( fileGetSaveForFoldernum(selected_folder_num), SP_LEVEL_ARCHIVES);

        case CHEAT_INFINITE_AMMO:
            return fileGetIsCheatUnlocked( fileGetSaveForFoldernum(selected_folder_num), SP_LEVEL_CONTROL);

        case CHEAT_DK_MODE:
            return fileGetIsCheatUnlocked( fileGetSaveForFoldernum(selected_folder_num), SP_LEVEL_RUNWAY);

        case CHEAT_TINY_BOND:
            return fileGetIsCheatUnlocked( fileGetSaveForFoldernum(selected_folder_num), SP_LEVEL_SURFACE2);

        case CHEAT_SLOW_ANIMATION:
            return fileGetIsCheatUnlocked( fileGetSaveForFoldernum(selected_folder_num), SP_LEVEL_DEPOT);

        case CHEAT_PAINTBALL:
            return fileGetIsCheatUnlocked( fileGetSaveForFoldernum(selected_folder_num), SP_LEVEL_DAM);

        case CHEAT_SILVER_PP7:
            return fileGetIsCheatUnlocked( fileGetSaveForFoldernum(selected_folder_num), SP_LEVEL_TRAIN);

        case CHEAT_GOLD_PP7:
            return fileGetIsCheatUnlocked( fileGetSaveForFoldernum(selected_folder_num), SP_LEVEL_CRADLE);

        case CHEAT_ENEMY_ROCKETS:
            return fileGetIsCheatUnlocked( fileGetSaveForFoldernum(selected_folder_num), SP_LEVEL_STREETS);

        case CHEAT_2X_ROCKET_LAUNCHER:
            return fileGetIsCheatUnlocked( fileGetSaveForFoldernum(selected_folder_num), SP_LEVEL_BUNKER1);

        case CHEAT_2X_GRENADE_LAUNCHER:
            return fileGetIsCheatUnlocked( fileGetSaveForFoldernum(selected_folder_num), SP_LEVEL_SURFACE1);

        case CHEAT_2X_RCP90:
            return fileGetIsCheatUnlocked( fileGetSaveForFoldernum(selected_folder_num), SP_LEVEL_CAVERNS);

        case CHEAT_2X_THROWING_KNIFE:
            return fileGetIsCheatUnlocked( fileGetSaveForFoldernum(selected_folder_num), SP_LEVEL_BUNKER2);

        case CHEAT_2X_HUNTING_KNIFE:
            return fileGetIsCheatUnlocked( fileGetSaveForFoldernum(selected_folder_num), SP_LEVEL_JUNGLE);

        case CHEAT_2X_LASER:
            return fileGetIsCheatUnlocked( fileGetSaveForFoldernum(selected_folder_num), SP_LEVEL_AZTEC);

        case CHEAT_TURBO_MODE:
            return fileGetIsCheatUnlocked( fileGetSaveForFoldernum(selected_folder_num), SP_LEVEL_SILO);

        case CHEAT_MAGNUM:
            return fileIsCradleCompletedForFolder(selected_folder_num);

        case CHEAT_LASER:
            return fileIsAztecCompletedOnSecretOr00ForFolder(selected_folder_num);

        case CHEAT_GOLDEN_GUN:
            return fileIsEgyptCompletedOn00ForFolder(selected_folder_num);

        default:
            do {/* WARNING: Do nothing block with infinite loop */
            } while( 1 );
        }
}


int frontGetPlayersFavoriteWeaponInHand(int player,int hand) {
    return get_ptr_long_watch_text_for_item(array_favweapon[player][hand]);
}


void frontUpdateControlStickPosition(void) {
    s8 stickx = joyGetStickX(PLAYER_1);
    s8 sticky = -joyGetStickY(PLAYER_1);
    {   /* A pad's D-pad does not move the crosshair: on Pro / Standard layouts
         * it arrives as full-deflection digital Move, so that axis is dropped
         * here and steps the open list instead (interface_menu1C_portsheet);
         * the analog stick, keyboard and mouse still point. */
        extern s32 portInputPadDigMoveP1(s32 *dx, s32 *dy) __attribute__((weak)); /* input_pc.c */
        s32 ddx = 0;
        s32 ddy = 0;

        if (portInputPadDigMoveP1 != NULL && portInputPadDigMoveP1(&ddx, &ddy))
        {
            if (ddx != 0) stickx = 0;
            if (ddy != 0) sticky = 0;
        }
    }
    {   /* BOTH STICKS move the crosshair (Murk 2026-11-01): the Look stick
         * too, whichever is pushed further on each axis. Asked with muteC, so
         * in the menus the Look stick stops sending C buttons (which step a
         * value) and only points; the latch lapses once the menus stop asking. */
        s8 lx = 0;
        s8 ly = 0;

        if (portJoyTwinStickRead(PLAYER_1, &lx, &ly, 1, 0))
        {
            const s32 lyc = -(s32) ly;   /* the same flip as the Move stick's above */

            if ((lx < 0 ? -lx : lx) > (stickx < 0 ? -stickx : stickx))
            {
                stickx = lx;
            }
            if ((lyc < 0 ? -lyc : lyc) > (sticky < 0 ? -sticky : sticky))
            {
                sticky = (s8) ((lyc > 127) ? 127 : (lyc < -128) ? -128 : lyc);
            }
        }
    }


    if (stickx < -5) {
        stickx = (stickx + 5);
    }
    else  if (stickx >= 6) {
        stickx = (stickx - 5);
    }
    else {
        stickx = 0;
    }

    if (stickx >= 71) {
        stickx = 70;
    }
    else {
        if (stickx < -70) {
            stickx = -70;
        }
    }

    if (sticky < -5) {
        sticky = (sticky + 5);
    }
    else  if (sticky >= 6) {
        sticky = (sticky - 5);
    }
    else {
        sticky = 0;
    }

    if (sticky >= 71) {
        sticky = 70;
    }
    else {
        if (sticky < -70) {
            sticky = -70;
        }
    }

#ifdef GE_VIDEO
    { /* The mouse drives the menu crosshair (absolute position mapped through
       * the 4:3 band), but only when it moves, so the stick still works. If
       * anything else moved the cursor since the mouse last placed it (a menu
       * snap or the stick), re-seat the pointer onto the cursor and swallow
       * that tick's motion; values are pre-clamped to the cursor's legal box so
       * edge travel doesn't re-seat every tick. */
        static f32 mouse_last_h = 1.0e9f; /* sentinel: first move re-seats */
        static f32 mouse_last_v;
        /* Ownership flips to the stick on any deflection and back to the mouse
         * when it places the cursor (see g_portMenuMouseOwns). The override
         * branch stays as a backstop for any snap site that isn't gated yet. */
        f32 mgx, mgy;
        if (stickx != 0 || sticky != 0)
        {
            g_portMenuMouseOwns = 0;
        }
        if (g_portMenuMouseReseat)
        {
            g_portMenuMouseReseat = 0;
            mouse_last_h = 1.0e9f;   /* force the handoff: the pointer re-seats onto the entry snap */
        }

        if (!portConIsOpen()   /* while the console is open the pointer reads
                                * neutral, as the buttons do */
            && portMouseMenuPos(&mgx, &mgy,
                             getPlayer_c_screenleft(), getPlayer_c_screentop(),
                             getPlayer_c_screenwidth(), getPlayer_c_screenheight()))
        {
            if ((cursor_h_pos != mouse_last_h || cursor_v_pos != mouse_last_v) && !g_portMenuMouseOwns)
            {
                portMouseMenuWarp(cursor_h_pos, cursor_v_pos,
                                  getPlayer_c_screenleft(), getPlayer_c_screentop(),
                                  getPlayer_c_screenwidth(), getPlayer_c_screenheight());
            }
            else
            {
                if (mgx > getPlayer_c_screenleft() + getPlayer_c_screenwidth() - 20.0f) mgx = getPlayer_c_screenleft() + getPlayer_c_screenwidth() - 20.0f;
                if (mgx < getPlayer_c_screenleft() + 20.0f) mgx = getPlayer_c_screenleft() + 20.0f;
                if (mgy > getPlayer_c_screentop() + getPlayer_c_screenheight() - 20.0f) mgy = getPlayer_c_screentop() + getPlayer_c_screenheight() - 20.0f;
                if (mgy < getPlayer_c_screentop() + 20.0f) mgy = getPlayer_c_screentop() + 20.0f;
                cursor_h_pos = mgx;
                cursor_v_pos = mgy;
            }
            mouse_last_h = cursor_h_pos;
            mouse_last_v = cursor_v_pos;
            g_portMenuMouseOwns = 1; /* the mouse owns the cursor again */
        }
    }
#endif

    if (portDlgIsOpen())
    {   /* A QUESTION BOX IS UP (Murk 2026-12-18): the stick answers it (left / right, menu_dialog.c)
         * and does not carry the crosshair off under it; the mouse still points (above) */
        stickx = 0;
        sticky = 0;
    }
    if (stickx > 0) {
        cursor_h_pos += (f32)(( (f32)stickx * 0.075f + 0.5f) * g_GlobalTimerDelta);
    }
    else if (stickx < 0) {
        cursor_h_pos += (f32)(( (f32)stickx * 0.075f - 0.5f) * g_GlobalTimerDelta);
    }

    if ((getPlayer_c_screenleft() + getPlayer_c_screenwidth() - 20.0f) < cursor_h_pos) {
        cursor_h_pos = (getPlayer_c_screenleft() + getPlayer_c_screenwidth() - 20.0f);
    }
    else {
        if (cursor_h_pos < getPlayer_c_screenleft() + 20.0f) {
            cursor_h_pos = getPlayer_c_screenleft() + 20.0f;
        }
    }

    if (sticky > 0) {
        cursor_v_pos += (f32)(( (f32)sticky * 0.075f + 0.5f) * g_GlobalTimerDelta);
    }
    else if (sticky < 0) {
        cursor_v_pos += (f32)(( (f32)sticky * 0.075f - 0.5f) * g_GlobalTimerDelta);
    }

    if ((getPlayer_c_screentop() + getPlayer_c_screenheight() - 20.0f) < cursor_v_pos) {
        cursor_v_pos = (getPlayer_c_screentop() + getPlayer_c_screenheight() - 20.0f);
        return;
    }
    if (cursor_v_pos < (getPlayer_c_screentop() + 20.0f)) {
        cursor_v_pos = (getPlayer_c_screentop() + 20.0f);
    }
}


Gfx *frontDrawCursor(Gfx *DL)
{
    f32 xypos[2];
    f32 halfedxy[2];
    sImageTableEntry *image;
    s32 unused;
    s32 option;

    /* WIDESCREEN: no explicit clear here, because the scene-wide flag
     * self-expires (video.c) and frontend frames fall back to 4:3 on their own.
     * Clearing it here used to break the wide-rendered watch (pause) frames. */

    if (portDlgIsOpen() && frontCursorSnapAllowed())
    {   /* a question box answered by pad: no crosshair (it is frozen, frontUpdateControlStickPosition);
         * a mouse that moved owns it and sees it */
        return DL;
    }
    option = folder_selection_screen_option_icon;
    if (option == 0) {
        image = crosshairimage;
    }
    else if (option == 1) {
        image = mainfolderimages + IMG_COPY; //COPY
    }
    else if (option == 2) {
        image = mainfolderimages + IMG_DEL;
    }

    texSelect(&DL, image, 4, 0, 0);

    xypos[0] = floorFloat(cursor_h_pos + 0.5f);
    xypos[1] = floorFloat(cursor_v_pos + 0.5f);

    halfedxy[0] = image->width * 0.5f;
    halfedxy[1] = image->height * 0.5f;

    if (image == crosshairimage)
    {
        /* The menu cursor is the crosshair sprite, so it follows midas.ini crosshair_color;
         * the copy / delete cursors are their own icons and stay as they are. */
        portDisplayCrosshairImage(&DL, &xypos, &halfedxy, image->width, image->height, 220,
                                  (image->level > 0));
    }
    else
    {
        display_image_at_position(&DL, &xypos, &halfedxy, image->width, image->height, 0, 0, 1, 255, 255, 255, 220, (image->level > 0), 0);
    }

    return DL;
}


//********************************************************************************************************
// TABS
//********************************************************************************************************

Gfx* frontAddStartTabText(Gfx* DL)
{
    s32 v;
    s32 h;

    s32 textWidth;
    s32 textHeight;

    g_textPtrTAB1 = langGet(getStringID(LTITLE, TITLE_STR_04_START));
    setTextSpacingInverted(TRUE);
    textHeight = 0;
    textWidth = 0;
    //text is sideways so textWidth and textHeight are flipped
    textMeasure(&textWidth, &textHeight, g_textPtrTAB1, ptrFontBankGothicChars, ptrFontBankGothic, 0);
    v = STARTTAB_TEXT_TOP;
    h = TABS_RIGHT_EDGE - (textWidth / 2);

    if (tab_start_highlight)
    {
        DL = microcode_constructor_related_to_menus(DL, (h - textWidth) + 1, STARTTAB_TEXT_TOP, h, STARTTAB_TEXT_BOTTOM, 50);
    }

    setTextOrientation(ROT_90CW);

    v = STARTTAB_TEXT_HALF - (textHeight / 2);
    DL = textRender(DL, &v, &h, g_textPtrTAB1, ptrFontBankGothicChars, ptrFontBankGothic, 0xFF, viGetY(), viGetX(), 0, 0);
    setTextOrientation(ROT_NORMAL);
    setTextSpacingInverted(FALSE);
    return DL;
}


s32 frontCheckCursorOnStartTab(void)
{
    if ((TABS_LEFT_EDGE < cursor_h_pos) && (cursor_v_pos <= STARTTAB_TAB_BOTTOM))
    {
        return TRUE;
    }

    return FALSE;
}


Gfx* frontAddPreviousTabText(Gfx* DL)
{
    s32 v;
    s32 h;

    s32 textWidth;
    s32 textHeight;

    g_textPtrTAB3 = langGet(getStringID(LTITLE, TITLE_STR_06_PREVIOUS));
    setTextSpacingInverted(TRUE);
    textHeight = 0;
    textWidth = 0;
    //text is sideways so textWidth and textHeight are flipped
    textMeasure(&textWidth, &textHeight, g_textPtrTAB3, ptrFontBankGothicChars, ptrFontBankGothic, 0);
    v = PREVTAB_TEXT_TOP;
    h = TABS_RIGHT_EDGE - (textWidth / 2);

    if (tab_prev_highlight != 0)
    {
        DL = microcode_constructor_related_to_menus(DL, (h - textWidth) + 1, PREVTAB_TEXT_TOP, h, PREVTAB_TEXT_BOTTOM, 50);
    }

    setTextOrientation(ROT_90CW);

    v = PREVTAB_TEXT_HALF - (textHeight / 2);
    DL = textRender(DL, &v, &h, g_textPtrTAB3, ptrFontBankGothicChars, ptrFontBankGothic, 0xFF, viGetY(), viGetX(), 0, 0);
    setTextOrientation(ROT_NORMAL);
    setTextSpacingInverted(FALSE);

    return DL;
}


/* Port: the three MP screens that wait for every player to confirm soft-lock
 * when midas.ini pads=N forces a missing pad, so an L press or the aim bind
 * (R_TRIG, right mouse) bails out; an on-tab exit label never rendered there,
 * so don't retry one. */
/* Port: TRUE when any of the first numplayers pads pressed L or the aim
 * bind (R_TRIG) this frame. Absent pads return 0 from
 * joyGetButtonsPressedThisFrame, so only a live pad / the mouse can fire it. */
s32 portMpWaitScreenExitPressed(s32 numplayers)
{
    s32 i;

    for (i = 0; i < numplayers; i++)
    {
        if (joyGetButtonsPressedThisFrame(i, L_TRIG | R_TRIG))
        {
            return TRUE;
        }
    }

    return FALSE;
}


u32 frontCheckCursorOnPreviousTab(void)
{
    if ((TABS_LEFT_EDGE < cursor_h_pos) && (PREVTAB_TAB_TOP < cursor_v_pos))
    {
        return 1;
    }
    else
    {
        return 0;
    }
}

void frontSetCursorPositionToNextTab(void)
{
    if (frontCursorSnapAllowed())
    {
        cursor_h_pos = NEXTTAB_CURSOR_HPOS;
        cursor_v_pos = NEXTTAB_CURSOR_VPOS;
    }
}


Gfx* frontAddNextTabText(Gfx* DL)
{
    s32 v;
    s32 h;

    s32 textWidth;
    s32 textHeight;

    g_textPtrTAB2 = langGet(getStringID(LTITLE, TITLE_STR_05_NEXT)); //"NEXT\n"
    setTextSpacingInverted(TRUE);
    textHeight = 0;
    textWidth = 0;
    //text is sideways so textWidth and textHeight are flipped
    textMeasure(&textWidth, &textHeight, g_textPtrTAB2, ptrFontBankGothicChars, ptrFontBankGothic, 0);
    v = NEXTTAB_TEXT_TOP;
    h = TABS_RIGHT_EDGE - (textWidth / 2);

    if (tab_next_highlight != 0)
    {
        DL = microcode_constructor_related_to_menus(DL, (h - textWidth) + 1, NEXTTAB_TEXT_TOP, h, NEXTTAB_TEXT_BOTTOM, 50);
    }

    setTextOrientation(ROT_90CW);

    v = NEXTTAB_TEXT_HALF - (textHeight / 2);
    DL = textRender(DL, &v, &h, g_textPtrTAB2, ptrFontBankGothicChars, ptrFontBankGothic, 0xFF, viGetY(), viGetX(), 0, 0);
    setTextOrientation(ROT_NORMAL);
    setTextSpacingInverted(FALSE);
    return DL;
}


u32 frontCheckCursorOnNextTab(void)
{
    if (((TABS_LEFT_EDGE < cursor_h_pos) && (NEXTTAB_TAB_TOP < cursor_v_pos)) && (cursor_v_pos <= PREVTAB_TAB_TOP))
    {
        return TRUE;
    }

    return FALSE;
}


//********************************************************************************************************
//BEGIN MENU SECTIONS
//********************************************************************************************************

//********************************************************************************************************
//LEGAL SCREEN
//********************************************************************************************************
void init_menu00_legalscreen(void)
{
    s32 padding;
    struct coord3d pos;

    musicTrack1Stop();
    /* the title stage's load puts the tracks back to full (lvlStageLoad) and
     * the menu_init seed runs once per process, so re-apply music_volume here
     * or the music after an attract demo ignores it */
    portApplyGlobalVolumesHere();
    maybe_is_in_menu = TRUE;
    g_MenuTimer = 0;
    pos = legalpage_pos;
    load_object_fill_header(PitemZ_entries[PROP_LEGALPAGE].header, PitemZ_entries[PROP_LEGALPAGE].filename, ptr_logo_and_walletbond_DL, 0x3c000, 0);
    modelCalculateRwDataLen(PitemZ_entries[PROP_LEGALPAGE].header);

    logoinst = modelmgrInstantiateModel(PitemZ_entries[PROP_LEGALPAGE].header);
    #ifdef DEBUG
        assert(logoinst);
    #endif
    modelSetScale(logoinst, 1.0f);
    setsuboffset(logoinst, &pos);
    fileValidateSaves();
}


void update_menu00_legalscreen(void)
{
    is_first_time_on_legal_screen = FALSE;
    clear_model_obj(logoinst);
}


void interface_menu00_legalscreen(void)
{
#ifdef REFRESH_PAL
#define MENU_LEGALSCREEN_MENU_TIMER_MAX (50*4+1)
#else
#define MENU_LEGALSCREEN_MENU_TIMER_MAX (60*4+1)
#endif

    viSetFovY(FOV_Y_F);
    viSetAspect(ASPECT_RATIO_SD);
    viSetZRange(100.0f, 10000.0f);
    viSetUseZBuf(0);
#if defined(ISGOLDFINGER) || defined(USEEXPANSION)
    if (osGetMemSize != 0x00800000)
    {
        frontChangeMenu(MENU_NO_CONTROLLERS, TRUE); //double up as No expansion pak window
        return;
    }
#endif
    g_MenuTimer += g_ClockTimer;

    if (g_MenuTimer >= MENU_LEGALSCREEN_MENU_TIMER_MAX)
    {
        if ((joyGetControllerCount() < 1) && (is_first_time_on_legal_screen))
        {
            frontChangeMenu(MENU_NO_CONTROLLERS, TRUE);
        }
        else if (portSkipIntro())
        {   /* Tweaks' Skip Intro (Murk 2026-12-18): no logos - the folders, as the GoldenEye logo leaves them */
            is_first_time_on_main_menu = FALSE;
            frontChangeMenu(MENU_FILE_SELECT, TRUE);
        }
        else
        {
            frontChangeMenu(MENU_NINTENDO_LOGO, TRUE);
        }
    }
    else if (joyGetButtonsPressedThisFrame(PLAYER_1, ANY_BUTTON) && (!is_first_time_on_legal_screen))
    {
        if (!is_first_time_on_main_menu)
        {
            frontChangeMenu(MENU_FILE_SELECT, TRUE);
        }
        else if (portSkipIntro())
        {   /* Skip Intro: a press past the certificate goes to the folders too */
            is_first_time_on_main_menu = FALSE;
            frontChangeMenu(MENU_FILE_SELECT, TRUE);
        }
        else
        {
            frontChangeMenu(MENU_NINTENDO_LOGO, TRUE);
        }
    }
}


/**
 * Render a string of standard text on the legal screen e.g. "TWYCROSS BOARD OF GAME CLASSIFICATION"
 */
Gfx *display_aligned_white_text_to_screen(Gfx *dl, s32 arg1, s32 arg2, s32 halign, s32 valign, u8 *text, s32 arg6, s32 arg7)
{
    s32 sp4C;
    s32 sp48;
    s32 x;
    s32 y;

    sp48 = 0;
    sp4C = 0;
    textMeasure(&sp4C, &sp48, text, ptrFontZurichBoldChars, ptrFontZurichBold, 0);
    x = arg1 - ((s32) (halign * sp48) / 2);
    y = arg2 - ((s32) (valign * sp4C) / 2);

    return textRender(dl, &x, &y, text, arg6, arg7, -1, viGetX(), viGetY(), 0, 0);
}


Gfx *constructor_menu00_legalscreen(Gfx *DL)
{
    struct legal_screen_text *legal_text_end;
    struct ModelRenderData renderdata;
    Mtxf *temp;
    Mtxf lookatmtx;
    s32 i;
    u8 *txt;
    Mtxf tmpmtx;
    struct legal_screen_text *legal_text_ptr;

    renderdata = legalscreen_MRD;

    DL = clear_framebuffer_black(DL);
    
    /* legal_text_ptr is UNINITIALIZED here (assigned ~27 lines below); the
     * x0.0 made the garbage read harmless on N64 but the deref itself
     * faults on PC. The product is identically 0.0f. */
    matrix_4x4_set_lookat_target(&lookatmtx, 0.0f, 0.0f, 4000.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f);
    
    renderdata.basemtx = &lookatmtx;
    renderdata.mtxlist = (Mtxf *) dynAllocate(logoinst->obj->numMatrices << 6);
    
    matrix_4x4_copy(&lookatmtx, renderdata.mtxlist);
    
    logoinst->render_pos = (union RenderPosView *) renderdata.mtxlist;
    
    modelUpdateNodeRelations(logoinst);
    
    renderdata.flags = 3;
    renderdata.zbufferenabled = 0;
    renderdata.gdl = DL;
    
    subdraw(&renderdata, logoinst);
    
    DL = renderdata.gdl;
    
    for (i = 0; i < logoinst->obj->numMatrices; i++)
    {
        matrix_4x4_copy((Mtxf *)&((s8 *)logoinst->render_pos)[i * 0x40], &tmpmtx);
        matrix_4x4_f32_to_s32(&tmpmtx, &((Mtxf *) logoinst->render_pos)[i]);
    }
    
    DL = microcode_constructor(DL);
    
    legal_text_ptr = legalpage_text_array;
    /* The N64 loop bound was the next global's address (legalscreen_MRD follows
     * the array in IDO's .data), which GCC places elsewhere, so only the first
     * legal line rendered; bound the loop by one past the end of the array
     * instead. */
    legal_text_end = legalpage_text_array +
        (sizeof(legalpage_text_array) / sizeof(legalpage_text_array[0]));

    do
    {
        DL = display_aligned_white_text_to_screen(DL, legal_text_ptr->h_pos, legal_text_ptr->v_pos, legal_text_ptr->halign, legal_text_ptr->valign, langGet(legal_text_ptr->txtID), ptrFontZurichBoldChars, ptrFontZurichBold);
        legal_text_ptr++;
    }
    while (legal_text_ptr < legal_text_end);

    {   /* PORT: the "Project Midas: Build ..." line, centred one line above the
         * heading (16 units, mirroring the old offset below it). The stamp is
         * sysstubs.c's (git commit count + build date), the same string the log
         * prints, so it is not a lang string. */
        char line[96];

        sprintf(line, "Project Midas %s: Build %s\n", portPlatformName(), portBuildString());
        DL = display_aligned_white_text_to_screen(DL, 220, 16, CENTER_ALIGN, CENTER_ALIGN, (u8 *) line,
                                                  (s32) ptrFontZurichBoldChars, (s32) ptrFontZurichBold);
    }

    return DL;
}


void reset_menutimer(void) {
    g_MenuTimer = 0;
}

void dummy7F00AAF8(void) {
    // (function likely stub)
}


//********************************************************************************************************
//SWITCH SCREEN
//********************************************************************************************************
void interface_menu17_switchscreens(void)
{
    viSetFovY(FOV_Y_F);
    viSetAspect(ASPECT_RATIO_SD);
    viSetZRange(100.0f, 10000.0f);
    viSetUseZBuf(0);

    g_MenuTimer++;
    if ((g_MenuTimer >= 4) && (!spectrum_related_flag) && (!is_emulating_spectrum))
    {
        maybe_prev_menu = menu_update;
        menu_update = MENU_INVALID;
    }
}


Gfx * constructor_menu17_switchscreens(Gfx * DL)
{
    return clear_framebuffer_black(DL);
}


//********************************************************************************************************
//NINTENDO LOGO
//********************************************************************************************************
static f32 g_PortLogoModelScale = 1.0f; /* GE_LOGOMODEL radius ratio */

void init_menu01_nintendo(void)
{
    struct coord3d pos;
    s32 logoprop = PROP_NINTENDOLOGO;
    f32 logoscale = 1.0f;

    { /* GE_LOGOMODEL=<prop number> (texture debugging): render any prop model
       * in place of the Nintendo boot logo, spinning, scaled to fill the logo's
       * space and loaded the same way world pickups are (e.g. 187 = chrlaser,
       * 197 = chrfnp90, 24 = cctv). */
        const char *e = getenv("GE_LOGOMODEL");
        if (e != NULL && e[0] >= '0' && e[0] <= '9')
        {
            s32 v = 0;
            s32 k;
            for (k = 0; e[k] >= '0' && e[k] <= '9'; k++)
            {
                v = v * 10 + (e[k] - '0');
            }
            if (v < PROP_MAX && PitemZ_entries[v].header != NULL)
            {
                f32 logor = PitemZ_entries[PROP_NINTENDOLOGO].header->BoundingVolumeRadius;
                f32 modelr = PitemZ_entries[v].header->BoundingVolumeRadius;
                logoprop = v;
                if (modelr > 0.0f)
                {
                    logoscale = logor / modelr;
                }
                printf("ge: logomodel: prop %d radius %f -> scale %f\n",
                       v, modelr, logoscale);
            }
        }
    }

    g_MenuTimer = 0;
    pos = nintendologo_pos;
    if (logoprop != PROP_NINTENDOLOGO)
    {
        /* GE_LOGOMODEL: the vanilla call passes no texpool (the Nintendo
         * logo is untextured) - textured models come out flat white.
         * Split the buffer like the cast screen does: pool first, model
         * data after. */
        static struct texpool logoTexPool;
        texInitPool(&logoTexPool, ptr_logo_and_walletbond_DL, 0x19000);
        load_object_fill_header(PitemZ_entries[logoprop].header,
                                PitemZ_entries[logoprop].filename,
                                ptr_logo_and_walletbond_DL + 0x19000,
                                0x3c000 - 0x19000, &logoTexPool);
    }
    else
    load_object_fill_header(PitemZ_entries[logoprop].header, PitemZ_entries[logoprop].filename, ptr_logo_and_walletbond_DL, 0x3c000, 0);
    modelCalculateRwDataLen(PitemZ_entries[logoprop].header);
    logoinst = modelmgrInstantiateModel(PitemZ_entries[logoprop].header);
    modelSetScale(logoinst, 1.0f);
    /* modelSetScale is not consulted by this screen's hand-built matrix
     * chain - the radius ratio is folded into the constructor's scalar
     * multiply instead */
    g_PortLogoModelScale = logoscale;
    setsuboffset(logoinst, &pos);
    musicTrack1Play(M_INTROSWOOSH);
    maybe_is_in_menu = TRUE;
    ninLogoRotRate = -1.39626348019f;
    ninLogoScale = 0.0183333326131f;

    if (logoprop != PROP_NINTENDOLOGO)
    {
        ninLogoScale = 1.1f; /* GE_LOGOMODEL: skip the zoom-in */
    }
}


void update_menu01_nintendo(void)
{
    clear_model_obj(logoinst);
}


void interface_menu01_nintendo(void)
{
#ifdef REFRESH_PAL
/*~= 8.32 * 50 + 1*/
#define NINTENDO_TIMER_MAX 417
#else
/*~= 8.32 * 60 + 1*/
#define NINTENDO_TIMER_MAX 501
#endif

    viSetFovY(FOV_Y_F);
    viSetAspect(ASPECT_RATIO_SD);
    viSetZRange(100.0f, 10000.0f);
    viSetUseZBuf(0);

    g_MenuTimer += g_ClockTimer;

    { /* GE_LOGOMODEL: hold this screen at full light forever so the
       * swapped-in model can be screenshotted at leisure */
        static s32 hold = -1;
        if (hold < 0)
        {
            const char *e = getenv("GE_LOGOMODEL");
            hold = (e != NULL && e[0] >= '0' && e[0] <= '9');
        }
        if (hold)
        {
            g_MenuTimer = 100;
        }
    }

    if (g_MenuTimer >= NINTENDO_TIMER_MAX)
    {
        frontChangeMenu(MENU_RAREWARE_LOGO, TRUE);
    }
    else if (joyGetButtonsPressedThisFrame(PLAYER_1, ANY_BUTTON))
    {
        if (!is_first_time_on_main_menu)
        {
            frontChangeMenu(MENU_FILE_SELECT, TRUE);
        }
        else
        {
            prev_keypresses = TRUE;
            frontChangeMenu(MENU_RAREWARE_LOGO, TRUE);
        }
    }
}


Gfx *constructor_menu01_nintendo(Gfx *DL)
{
    ModelRenderData ninlogo;
    s32 padding;
    s32 ambiantlight;
    Mtxf ninlogoMtxf;
    s32 i;

    ninlogo = nintendologo_MRD;

    if (g_PortLogoModelScale != 1.0f)
    {
        /* GE_LOGOMODEL: weapon models take their lighting from the fog colour
         * alpha, which is zero on this screen, so render them as an unfogged,
         * fully shaded mission prop so the texture is what's being judged. */
        ninlogo.PropType = 9;
        ninlogo.envcolour.word = 0;
        ninlogo.fogcolour.word = 0xFFFFFFFF;
    }

    DL = clear_framebuffer_black(DL);

    if (g_PortLogoModelScale != 1.0f)
    {
        /* GE_LOGOMODEL: this screen never enables texture-coordinate
         * scaling, so every fetch lands on texel (0,0) and textured
         * models come out one flat colour. Missions set this up in the
         * world render; do it here. */
        gSPTexture(DL++, 0xFFFF, 0xFFFF, 0, G_TX_RENDERTILE, G_ON);
    }

    // Lights macro? These need to be on one line.
    gSPNumLights(DL++, 1); \
    gSPLight(DL++, &ninlogolight.l[0], 1); \
    gSPLight(DL++, &ninlogolight, 2);

#if defined(VERSION_EU)
    // 0x100000000 ? 0xFFFECD34 = 0x132CC (78540 decimal)
    ambiantlight = 0xFF - ((s32) ((g_MenuTimer * 0xFF) + 0xFFFECD34) / 83);
#else
    // 0x100000000 ? 0xFFFE8F72 = 0x1708E (94350 decimal)
    ambiantlight = 0xFF - ((s32) ((g_MenuTimer * 0xFF) + 0xFFFE8F72) / 100);
#endif
    if (ambiantlight >= 0x100)
    {
        ambiantlight = 0xff;
    }
    if (ambiantlight < 0)
    {
        ambiantlight = 0;
    }

    ninlogolight.a.l.colc[2] = ambiantlight;
    ninlogolight.a.l.colc[1] = ambiantlight;
    ninlogolight.a.l.colc[0] = ambiantlight;
    ninlogolight.a.l.col[2] = ambiantlight;
    ninlogolight.a.l.col[1] = ambiantlight;
    ninlogolight.a.l.col[0] = ambiantlight;

#if defined(VERSION_EU)
    ninLogoRotRate += 0.0209439527243f;
#else
    ninLogoRotRate += 0.017453292f;
#endif

    // Not sure if this is actually an `if` block, but the sp90 variable
    // needs to be declared here for the stack to match.
    if(1)
    {
        Mtxf tmpMtx;

        matrix_4x4_set_rotation_around_y(ninLogoRotRate, &tmpMtx);
        matrix_scalar_multiply_3(ninLogoScale, (f32*)&tmpMtx);
        if (g_PortLogoModelScale != 1.0f)
        {
            matrix_scalar_multiply_3(g_PortLogoModelScale, (f32*)&tmpMtx);
        }

#if defined(VERSION_EU)
        ninLogoScale *= 1.09647190571f;
#else
        ninLogoScale *= 1.07977f;
#endif
        if (ninLogoScale > 1.1f)
        {
            ninLogoScale = 1.1f;
        }

        matrix_4x4_set_lookat_target(&ninlogoMtxf, 0.0f, 0.0f, 4000.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f);
        matrix_4x4_multiply_in_place(&ninlogoMtxf, &tmpMtx);
        matrix_4x4_copy(&tmpMtx, &ninlogoMtxf);
    }

    ninlogo.basemtx = &ninlogoMtxf;

    ninlogo.mtxlist = dynAllocate(logoinst->obj->numMatrices << 6);

    matrix_4x4_copy(&ninlogoMtxf, ninlogo.mtxlist);

    logoinst->render_pos = (union RenderPosView*)ninlogo.mtxlist;

    modelUpdateNodeRelations(logoinst);

    ninlogo.flags = 3;
    ninlogo.zbufferenabled = FALSE;
    ninlogo.gdl = DL;

    subdraw(&ninlogo, logoinst);

    DL = ninlogo.gdl;

    for (i=0; i<logoinst->obj->numMatrices; i++)
    {
        Mtxf tmpMtxf;
        s32 padding2;

        // hack: source address steps by sizeof(Mtxf), but can't get that to match
        matrix_4x4_copy(&((s8*)logoinst->render_pos)[i*0x40], &tmpMtxf);
        matrix_4x4_f32_to_s32(&tmpMtxf, &((Mtxf*)logoinst->render_pos)[i]);

        if(i);
    }

    return DL;
}


//********************************************************************************************************
//RARE LOGO
//********************************************************************************************************

/*
 * Address: 0x7F008B58
*/
void init_menu02_rarelogo(void)
{
    setupRarewareLogoData(ptr_logo_and_walletbond_DL, 0x78000);
    sndPlaySfx(g_musicSfxBufferPtr, RARELOGO_SFX, 0);
}

void update_menu02_rareware(void) {
    return;
}

void interface_menu02_rareware(void)
{
    viSetUseZBuf(FALSE);
    if (isGunBarrelInMode2())
    {
        frontChangeMenu(MENU_EYE_INTRO, TRUE);
        return;
    }
    if (joyGetButtonsPressedThisFrame(PLAYER_1, ANY_BUTTON))
    {
        if (!is_first_time_on_main_menu)
        {
            frontChangeMenu(MENU_FILE_SELECT, TRUE);
            return;
        }
        prev_keypresses = TRUE;
        frontChangeMenu(MENU_EYE_INTRO, TRUE);
    }
}

Gfx * constructor_menu02_rareware(Gfx * DL) {
    return retrieve_display_rareware_logo(DL);
}


//********************************************************************************************************
//GUNBARREL
//********************************************************************************************************
void init_menu03_gunbarrel(void) {
    initializeGunBarrelIntro(ptr_logo_and_walletbond_DL, 0x78000);
    musicTrack1Play(M_INTRO);
    maybe_is_in_menu = TRUE;
}

/*
 * Address: 0x7F00920C
*/
void update_menu_03_gunbarrel(void) {
    clearChrGunModelInstances();
}

void interface_menu03_eye(void) {
    viSetUseZBuf(FALSE);
    if (isGunBarrelInMode9()) {
        frontChangeMenu(MENU_GOLDENEYE_LOGO, TRUE);
        return;
    }
    if (joyGetButtonsPressedThisFrame(PLAYER_1, ANY_BUTTON)) {
        if (!is_first_time_on_main_menu) {
            frontChangeMenu(MENU_FILE_SELECT, TRUE);
            return;
        }
        prev_keypresses = TRUE;
        frontChangeMenu(MENU_GOLDENEYE_LOGO, TRUE);
    }
}

Gfx * constructor_menu03_eye(Gfx * DL) {
    return renderGunbarrelEyeIntroSequence (DL);
}


//********************************************************************************************************
//GOLDENEYE LOGO
//********************************************************************************************************
void init_menu04_goldeneyelogo(void)
{
    struct coord3d pos;

    g_MenuTimer = 0;
    pos = goldeneyelogo_pos;
    load_object_fill_header(PitemZ_entries[PROP_GOLDENEYELOGO].header, PitemZ_entries[PROP_GOLDENEYELOGO].filename, ptr_logo_and_walletbond_DL, 0x3c000, 0);
    modelCalculateRwDataLen(PitemZ_entries[PROP_GOLDENEYELOGO].header);
    logoinst = modelmgrInstantiateModel(PitemZ_entries[PROP_GOLDENEYELOGO].header);
    #ifdef DEBUG
        assert(logoinst);
    #endif

    modelSetScale(logoinst, 1.0f);
    setsuboffset(logoinst, &pos);
}


void update_menu04_goldeneye(void) {
    is_first_time_on_main_menu = FALSE;
    clear_model_obj(logoinst);
}

void interface_menu04_goldeneyelogo(void)
{
#ifdef REFRESH_PAL
#define GOLDENEYELOGO_TIMER_1 50*3
#define GOLDENEYELOGO_TIMER_2 (50/2)*3
#else
#define GOLDENEYELOGO_TIMER_1 60*3
#define GOLDENEYELOGO_TIMER_2 (60/2)*3
#endif

    viSetFovY(FOV_Y_F);
    viSetAspect(ASPECT_RATIO_SD);
    viSetZRange(100.0f, 10000.0f);
    viSetUseZBuf(0);
    g_MenuTimer += g_ClockTimer;
    if (((!is_first_time_on_main_menu) || (GOLDENEYELOGO_TIMER_1 < g_MenuTimer)) ||
       ((ge_logo_bool && (GOLDENEYELOGO_TIMER_2 < g_MenuTimer)))) {
        if (g_MenuTimer > GOLDENEYELOGO_TIMER_1) {
            if (prev_keypresses) {
                frontChangeMenu(MENU_FILE_SELECT,TRUE);
            }
            else {
                do_extended_cast_display(FALSE);
                frontChangeMenu(MENU_DISPLAY_CAST,TRUE);
            }
        }
        else {
            if ((joyGetButtonsPressedThisFrame(PLAYER_1,ANY_BUTTON)) || ((is_first_time_on_main_menu && ge_logo_bool))) {
                frontChangeMenu(MENU_FILE_SELECT,TRUE);
            }
        }
    }
    else {
        if (joyGetButtonsPressedThisFrame(PLAYER_1,ANY_BUTTON)) {
            ge_logo_bool = TRUE;
        }
    }
}


Gfx *constructor_menu04_goldeneyelogo(Gfx *DL)
{
    ModelRenderData gelogo;
    s32 padding[2];
    Mtxf logoMatrix;
    s32 i;
    LookAt * logoLookAt;
    Mtxf logoReflectMtx;

    gelogo = goldeneyelogo_MRD;

    DL = viSetFillColor(DL, 0, 0, 0);
    DL = viFillScreen(DL);

    logoLookAt = (LookAt *)dynAllocateLights(2);
    guLookAtReflect(&logoReflectMtx, logoLookAt, 0.0f, 0.0f, 4000.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f);

    // Lights macro? These need to be on one line.
    gSPNumLights(DL++, 1); \
    gSPLight(DL++, &gelogolight.l[0], 1); \
    gSPLight(DL++, &gelogolight, 2);

    // gSPLookAt macro expands to gSPLookAtX + gSPLookAtY
    gSPLookAt(DL++, logoLookAt);

    matrix_4x4_set_lookat_target(&logoMatrix, 0.0f, 0.0f, 3000.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f);
    gelogo.basemtx = &logoMatrix;
    gelogo.mtxlist = dynAllocate(logoinst->obj->numMatrices << 6);

    matrix_scalar_multiply(1.2f, logoMatrix.m[0]);
    matrix_4x4_copy(&logoMatrix, gelogo.mtxlist);
    logoinst->render_pos = (union RenderPosView*)gelogo.mtxlist;

    modelUpdateNodeRelations(logoinst);

    gelogo.flags = 3;
    gelogo.zbufferenabled = FALSE;
    gelogo.gdl = DL;

    subdraw(&gelogo, logoinst);

    DL = gelogo.gdl;

    for (i=0; i<logoinst->obj->numMatrices; i++)
    {
        Mtxf tempMtxf;
        s32 padding2;

        // hack: source address steps by sizeof(Mtxf), but can't get that to match
        matrix_4x4_copy(&((s8*)logoinst->render_pos)[i*0x40], &tempMtxf);
        matrix_4x4_f32_to_s32(&tempMtxf, &((Mtxf*)logoinst->render_pos)[i]);

        if(i);
    }

    return DL;
}


void disable_all_switches(Model *arg0)
{
    s32 i;
    ModelNode *mnode;

    for (i = 0; i < arg0->obj->numSwitches; i++)
    {
        mnode = arg0->obj->Switches[i];

        if (mnode != NULL && (mnode->Opcode & 0xff) == MODELNODE_OPCODE_SWITCH)
        {
            union ModelRwData *unmrd;
            struct ModelRwData_SwitchRecord *srecord;

            unmrd = modelGetNodeRwData(arg0, mnode);
            srecord = (struct ModelRwData_SwitchRecord *)unmrd;
            srecord->visible = 0;
        }
    }
}


void set_item_visibility_in_objinstance(Model* objinstance, s32 item, s32 mode)
{
    if (objinstance->obj->Switches[item] != NULL)
    {
        ModelRwData_SwitchRecord *rwdata = &modelGetNodeRwData(objinstance, objinstance->obj->Switches[item])->Switch;

        rwdata->visible = mode;
    }
}


//********************************************************************************************************
//WALLETINIT
//********************************************************************************************************

void select_load_bond_picture(Model *objinstance, u32 bondID)
{
#ifdef ALL_BONDS
    set_item_visibility_in_objinstance(objinstance, SW_BROSNAN, (bondID == BOND_BROSNAN)); //brosnan picture
    set_item_visibility_in_objinstance(objinstance, SW_CONNERY, (bondID == BOND_CONNERY));
    set_item_visibility_in_objinstance(objinstance, SW_DALTON, (bondID == BOND_DALTON));
    set_item_visibility_in_objinstance(objinstance, SW_MOORE, (bondID == BOND_MOORE));
    set_item_visibility_in_objinstance(objinstance, SW_BROSNANCOVER, (bondID == BOND_BROSNAN)); //bigger brosnan picture
    set_item_visibility_in_objinstance(objinstance, SW_CONNERYCOVER, (bondID == BOND_CONNERY));
    set_item_visibility_in_objinstance(objinstance, SW_DALTONCOVER, (bondID == BOND_DALTON));
    set_item_visibility_in_objinstance(objinstance, SW_MOORECOVER, (bondID == BOND_MOORE));
#else
    set_item_visibility_in_objinstance(objinstance,SW_BROSNAN,TRUE); //brosnan picture
    set_item_visibility_in_objinstance(objinstance,SW_CONNERY,FALSE);
    set_item_visibility_in_objinstance(objinstance,SW_DALTON,FALSE);
    set_item_visibility_in_objinstance(objinstance,SW_MOORE,FALSE);
    set_item_visibility_in_objinstance(objinstance,SW_BROSNANCOVER,TRUE); //bigger brosnan picture
    set_item_visibility_in_objinstance(objinstance,SW_CONNERYCOVER,FALSE);
    set_item_visibility_in_objinstance(objinstance,SW_DALTONCOVER,FALSE);
    set_item_visibility_in_objinstance(objinstance,SW_MOORECOVER,FALSE);
#endif
}


/**
 * Address 0x7F00B8AC NTSC
*/
void load_walletbond(void)
{
    ModelNode *mnode;
    s32 i;

    if (walletinst[0] == NULL)
    {
        load_object_fill_header(
            PitemZ_entries[PROP_WALLETBOND].header,
            (s8*)PitemZ_entries[PROP_WALLETBOND].filename,
            (u8*)ptr_logo_and_walletbond_DL,
            0xA000,
            0);

        modelCalculateRwDataLen(PitemZ_entries[PROP_WALLETBOND].header);

        for (i = FOLDER1; i < MAX_FOLDER_COUNT; i++)
        {
            walletinst[i]  = modelmgrInstantiateModelWithAnim(PitemZ_entries[PROP_WALLETBOND].header);
            #ifdef DEBUG
            assert(walletinst[i]);
            #endif
            modelSetScale(walletinst[i], 1.0f);
        }

        mnode = PitemZ_entries[PROP_WALLETBOND].header->Switches[GFXHIT0_PICS];

        if (mnode != NULL)
        {
            struct ModelRoData_DisplayList_CollisionRecord *srecord;
            struct ModelNode *b;
            Gfx *arg0;

            b = (struct ModelNode *)mnode;
            srecord = b->Data;

            /* Primary already holds the converted host display list
             * (portConvertModelGdl/modelNodeReplaceGdl), so the N64 base+offset
             * reconstruction would mangle a real pointer and crash on the
             * file-select screen. */
            arg0 = srecord->Primary;
            if (arg0 != NULL)
            {
                bgApplyDynamicCCRMLUT(arg0, NULL, CCRMLUT_WALLETBOND);
            }
        }
    }
}


void frontCleanUpWalletBond(void)
{
    s32 i;

    for (i = FOLDER1; i < MAX_FOLDER_COUNT; i++)
    {
        if (walletinst[i] == NULL) { continue; }

        clear_aircraft_model_obj(walletinst[i]);
        walletinst[i] = NULL;
    }
}


//********************************************************************************************************
//FILE SELECT
//********************************************************************************************************
void init_menu05_fileselect(void)
{
    s32 size = 0x6e000;
    Gfx* DL = (s32)(ptr_logo_and_walletbond_DL) + (s32)(4096*10);
    int i;

    prev_keypresses = FALSE;


    if (selected_folder_num < FOLDER1)
    {
        selected_folder_num = FOLDER1;
    }
    tab_next_selected = FALSE;
    tab_prev_selected = FALSE;
    folder_selected_for_deletion = FOLDER_INVALID;
    folder_selected_for_deletion_choice = FOLDER2;
    port_filesel_options_selected = FALSE;
    portDlgClose(); /* an Exit Game box left up by the idle timeout must not come back armed */
    sub_GAME_7F008DE4(&DL, &size);
    load_walletbond();
    if (maybe_is_in_menu){
        musicTrack1Play(M_FOLDERS);
        maybe_is_in_menu = FALSE;
    }
    g_MenuTimer = 0;
    for(i=1;i<CHEAT_INVALID;i++){
        g_CheatActivated[i] = FALSE;
    }
    g_AppendCheatSinglePlayer = FALSE;
    g_AppendCheatMultiPlayer = FALSE;
}


void update_menu05_filesel(void)
{
    if ((menu_update == MENU_LEGAL_SCREEN) || (maybe_prev_menu == MENU_LEGAL_SCREEN))
    {
        frontCleanUpWalletBond();
    }
}


s32 get_chapter_briefing_entry(s32 briefing)
{
    s32 i;

    for (i = briefing; i >= 0; i--)
    {
        if (mission_folder_setup_entries[i].type != MISSION_PART)
        {
            return i;
        }
    }

    return -1;
}


void toggle_deletion_menu_for_folder(int index)
{
  struct coord2d local_8;

  transform3Dto2DCoords(&folderpositions_camspace[index],&local_8);
  if (frontCursorSnapAllowed())
  {
    cursor_h_pos = local_8.x + -1.0f;
    cursor_v_pos = local_8.y + 20.0f;
  }
}


/**
 * Address: 7F00BBCC
 * 
 * Tick function for the file folder select screen. Rebuild's each folder model's render matrix
 * then handles input. Also keeps track of the 30 second idle timeout for going back to the legal screen.
 */
s32 interface_menu05_fileselect(void)
{
    s32 walletnum;
    s32 foldernum;
    Mtxf lookatmtx;
    Mtxf walletmtx;
    struct coord3d *folderpos;


    /**
     *  Accumulate the menu timer if there's been no button inputs and no more than marginal stick input.
     *  The menu timer is checked at the end of this function to determine if we should switch to the legal screen.
     */
    if (((((joyGetButtonsPressedThisFrame(PLAYER_1, ANY_BUTTON) != 0) || (joyGetStickX(0) < -5)) || (joyGetStickX(0) >= 6)) || (joyGetStickY(0) < -5)) || (joyGetStickY(0) >= 6))
    {
        g_MenuTimer = 0;
    }
    else
    {
        g_MenuTimer += g_ClockTimer;
    }

    viSetFovY(FOV_Y_F);
    viSetAspect(ASPECT_RATIO_SD);
    viSetZRange(100.0f, 10000.0f);
    viSetUseZBuf(0);

    for (walletnum = 0; walletnum < MAX_FOLDER_COUNT; walletnum++)
    {
        folderpos = &folderpositions[walletnum];

        matrix_4x4_set_lookat_target(&lookatmtx, 0.0f, 0.0f, 4000.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f);
        matrix_4x4_set_identity_and_position(folderpos, &walletmtx);
        matrix_scalar_multiply(0.37f, (f32*)&walletmtx);
        matrix_4x4_multiply_in_place(&lookatmtx, &walletmtx);

        walletinst[walletnum]->render_pos = dynAllocate(walletinst[walletnum]->obj->numMatrices << 6);
        matrix_4x4_copy(&walletmtx, &walletinst[walletnum]->render_pos->pos);

        folderpositions_camspace[walletnum].f[0] = walletinst[walletnum]->render_pos->pos.m[3][0];
        folderpositions_camspace[walletnum].f[1] = walletinst[walletnum]->render_pos->pos.m[3][1];
        folderpositions_camspace[walletnum].f[2] = walletinst[walletnum]->render_pos->pos.m[3][2];

        disable_all_switches(walletinst[walletnum]);

        select_load_bond_picture(walletinst[walletnum], fileGetBondForFolder(walletnum));
        set_item_visibility_in_objinstance(walletinst[walletnum], 0xE, 1);
        set_item_visibility_in_objinstance(walletinst[walletnum], 0xD, 1);
    }

    if (selected_folder_num >= FOLDER1)
    {
        if (selected_folder_num == RAMROM_FOLDERNUM)
        {
            selected_folder_num = selected_folder_num_copy;
        }

        if ((selected_folder_num < FOLDER1) || (selected_folder_num >= MAX_FOLDER_COUNT))
        {
            selected_folder_num = FOLDER1;
        }

        toggle_deletion_menu_for_folder(selected_folder_num);
        selected_folder_num = -1;
    }

    if (folder_selected_for_deletion >= 0)
    {
        if ((joyGetButtonsPressedThisFrame(PLAYER_1, L_JPAD | L_TRIG | L_CBUTTONS) != 0) && (folder_selected_for_deletion_choice == 0))
        {
            folder_selected_for_deletion_choice = 1;
            sndPlaySfx((struct ALBankAlt_s *) g_musicSfxBufferPtr, OPTION_CLICK2_SFX, NULL);
        }
        else if ((joyGetButtonsPressedThisFrame(PLAYER_1, R_JPAD | R_TRIG | R_CBUTTONS) != 0) && (folder_selected_for_deletion_choice != 0))
        {
            folder_selected_for_deletion_choice = 0;
            sndPlaySfx((struct ALBankAlt_s *) g_musicSfxBufferPtr, OPTION_CLICK2_SFX, NULL);
        }
        if ((joyGetStickX(0) < -0x2D) && (folder_selected_for_deletion_choice == 0))
        {
            folder_selected_for_deletion_choice = 1;
            sndPlaySfx((struct ALBankAlt_s *) g_musicSfxBufferPtr, OPTION_CLICK2_SFX, NULL);
        }
        else if ((joyGetStickX(0) >= 0x2E) && (folder_selected_for_deletion_choice != 0))
        {
            folder_selected_for_deletion_choice = 0;
            sndPlaySfx((struct ALBankAlt_s *) g_musicSfxBufferPtr, OPTION_CLICK2_SFX, NULL);
        }
        if (joyGetButtonsPressedThisFrame(PLAYER_1, A_BUTTON | Z_TRIG | START_BUTTON) != 0)
        {
            if (folder_selected_for_deletion_choice == 0)
            {
                fileDeleteSaveForFolder(folder_selected_for_deletion);
                sndPlaySfx((struct ALBankAlt_s *) g_musicSfxBufferPtr, GUN_M60AMMGUN_3_SFX, NULL);
            }
            else
            {
                sndPlaySfx((struct ALBankAlt_s *) g_musicSfxBufferPtr, GUN_M60AMMGUN_3_SFX, NULL);
            }
            toggle_deletion_menu_for_folder(folder_selected_for_deletion);
            folder_selected_for_deletion = -1;
        }
        else if (joyGetButtonsPressedThisFrame(PLAYER_1, B_BUTTON) != 0)
        {
            toggle_deletion_menu_for_folder(folder_selected_for_deletion);
            folder_selected_for_deletion = -1;
            sndPlaySfx((struct ALBankAlt_s *) g_musicSfxBufferPtr, GUN_M60AMMGUN_3_SFX, NULL);
        }
    }
    else if (portDlgIsOpen() && port_filesel_erase >= 0)
    {   /* ERASE FILE: Cancel / Confirm (answer 1 erases) */
        if (portDlgTick())
        {
            if (portDlgPick() == 1)
            {
                fileDeleteSaveForFolder(port_filesel_erase);
            }
            toggle_deletion_menu_for_folder(port_filesel_erase);
            port_filesel_erase = -1;
        }
    }
    else if (portDlgIsOpen())
    {   /* EXIT GAME "Are you sure?" - Yes / No. The cursor stays live (mouse
         * users click a button), and the box itself owns all of that now. */
        if (portDlgTick() && portDlgSaidYes())
        {
#ifdef GE_VIDEO
            portRequestQuit();
#else
            extern void exit(int);
            exit(0);
#endif
        }
    }
    else
    {
        for (foldernum = FOLDER1; foldernum < MAX_FOLDER_COUNT; foldernum++)
        {
            f32 xmax;
            f32 xmin;
            f32 ymax;
            f32 ymin;

            struct rectbbox folderbbox;

            LEVEL_SOLO_SEQUENCE higheststage;
            DIFFICULTY highestdifficulty;

            modelGetXYExtents(walletinst[foldernum], &xmax, &xmin, &ymax, &ymin);
            /* projectRectCornersTo2D reads coord pairs and writes four floats,
             * and the N64 call relied on IDO's stack/struct layout, which GCC
             * doesn't keep (leaving bbox fields uninitialised); pass explicit
             * pairs and assign them orientation-proof. */
            {
                struct coord2d xpair, ypair, ca, cb;
                xpair.f[0] = xmin;
                xpair.f[1] = xmax;
                ypair.f[0] = ymin;
                ypair.f[1] = ymax;
                projectRectCornersTo2D(&folderpositions_camspace[foldernum], &xpair, &ypair, &ca, &cb);
                folderbbox.right = ca.f[0] < cb.f[0] ? ca.f[0] : cb.f[0];
                folderbbox.left = ca.f[0] < cb.f[0] ? cb.f[0] : ca.f[0];
                folderbbox.down = ca.f[1] < cb.f[1] ? ca.f[1] : cb.f[1];
                folderbbox.up = ca.f[1] < cb.f[1] ? cb.f[1] : ca.f[1];
            }

            if ((folderbbox.right <= cursor_h_pos)
                && (cursor_h_pos <= folderbbox.left)
                && (folderbbox.down <= cursor_v_pos)
                && (cursor_v_pos <= folderbbox.up))
            {
                fileGetHighestStageDifficultyCompletedForFolder(foldernum, &higheststage, &highestdifficulty);
#ifdef DEBUG
                osSyncPrintf("selected file %d\n", foldernum);
#endif

                if (joyGetButtonsPressedThisFrame(PLAYER_1, A_BUTTON | Z_TRIG | START_BUTTON) != 0)
                {
                    if (folder_selection_screen_option_icon == 0)
                    {
                        selected_folder_num = foldernum;
                        sndPlaySfx((struct ALBankAlt_s *) g_musicSfxBufferPtr, PAPER_TURN_SFX, NULL);
                    }
                    else if (folder_selection_screen_option_icon == 1)
                    {
                        fileCopyFolderToFirstFree(foldernum);
                        folder_selection_screen_option_icon = 0;
                        sndPlaySfx((struct ALBankAlt_s *) g_musicSfxBufferPtr, COPY_FILE_SFX, NULL);
                    }
                    else if (folder_selection_screen_option_icon == 2)
                    {
                        if ((higheststage >= SP_LEVEL_DAM) && (highestdifficulty >= DIFFICULTY_AGENT))
                        {
                            /* PORT: Rare's "Erase file?" through the port dialog
                             * (Murk 2026-11-01), so the mouse can pick Cancel or
                             * Confirm; Cancel first, as vanilla starts on it */
                            const char *ans[2];

                            ans[0] = langGet(getStringID(LTITLE, TITLE_STR_24_CANCEL));
                            ans[1] = langGet(getStringID(LTITLE, TITLE_STR_25_CONFIRM));
                            port_filesel_erase = foldernum;
                            portDlgOpenN(langGet(getStringID(LTITLE, TITLE_STR_23_ERASEFILE)), ans, 2, 0);
                        }

                        folder_selection_screen_option_icon = 0;
                        sndPlaySfx((struct ALBankAlt_s *) g_musicSfxBufferPtr, OPTION_CLICK2_SFX, NULL);
                    }

                    break;
                }
            }
        }

        if (joyGetButtonsPressedThisFrame(PLAYER_1, A_BUTTON | Z_TRIG | START_BUTTON) != 0)
        {   /* the four bottom-bar buttons; Copy / Erase arm the cursor icon
             * exactly as Rare's did, the two new ones act on their own */
            s32 hit = -1;
            s32 b;

            for (b = 0; b < PORT_FSBTN_COUNT; b++)
            {
                if ((port_filesel_btn_bound[b].left <= cursor_h_pos)
                    && (cursor_h_pos <= port_filesel_btn_bound[b].right)
                    && (port_filesel_btn_bound[b].up <= cursor_v_pos)
                    && (cursor_v_pos <= port_filesel_btn_bound[b].down))
                {
                    hit = b;
                    break;
                }
            }

            if ((hit == PORT_FSBTN_COPY) || (hit == PORT_FSBTN_ERASE))
            {
                folder_selection_screen_option_icon = (hit == PORT_FSBTN_COPY) ? 1 : 2;
                sndPlaySfx((struct ALBankAlt_s *)g_musicSfxBufferPtr, DOOR_LOCK_SFX, NULL);
            }
            else if (hit == PORT_FSBTN_OPTIONS)
            {
                folder_selection_screen_option_icon = 0;
                port_filesel_options_selected = TRUE;
                sndPlaySfx((struct ALBankAlt_s *)g_musicSfxBufferPtr, DOOR_METAL_CLOSE_SFX, NULL);
            }
            else if (hit == PORT_FSBTN_EXIT)
            {
                folder_selection_screen_option_icon = 0;
                portDlgOpen("Are you sure?\n", "Yes\n", "No\n", 0);
                sndPlaySfx((struct ALBankAlt_s *)g_musicSfxBufferPtr, OPTION_CLICK2_SFX, NULL);
            }
            else if (folder_selection_screen_option_icon != 0)
            {
                folder_selection_screen_option_icon = 0;
                sndPlaySfx((struct ALBankAlt_s *)g_musicSfxBufferPtr, GUN_M60AMMGUN_3_SFX, NULL);
            }
        }
        else if ((joyGetButtonsPressedThisFrame(PLAYER_1, B_BUTTON) != 0)
            && (folder_selection_screen_option_icon != 0))
        {
            folder_selection_screen_option_icon = 0;
            sndPlaySfx((struct ALBankAlt_s *)g_musicSfxBufferPtr, GUN_M60AMMGUN_3_SFX, NULL);
        }

        frontUpdateControlStickPosition();
    }

    if (port_filesel_options_selected)
    {   /* OPTIONS: its page draws folder 1's paper the way the Files menu
         * draws a picked folder's (frontSetupMenuBackground needs a folder) */
        port_filesel_options_selected = FALSE;
        selected_folder_num = FOLDER1;
        frontChangeMenu(MENU_PORT_OPTIONS, FALSE);
        setCursorPOSforMode(0);

        return 0;
    }
    if (selected_folder_num >= FOLDER1)
    {
        frontChangeMenu(MENU_MODE_SELECT, FALSE);
        /* the row this cart starts the cursor on (cartconst.h: a cart with no Solo row starts on Multiplayer) */
        setCursorPOSforMode(CART_K(CK_MODESEL_START_ROW, 0) == CK_NONE ? 0 : CART_K(CK_MODESEL_START_ROW, 0));

        return 0; /* was a bare return in a non-void fn (UB at -O2); sole caller ignores it */
    }

    // Change to the legal screen if 30 seconds of no input have elapsed
#if defined(VERSION_EU)
    if (g_MenuTimer >= 1501) // PAL (50fps): 30 seconds + 1 frame
#else
    if (g_MenuTimer >= 1801) // NTSC (60fps): 30 seconds + 1 frame
#endif
    {
        frontChangeMenu(MENU_LEGAL_SCREEN, TRUE);
    }
}


char* get_ptr_difficulty_name(s32 difficulty)
{
    char* text = NULL;
    switch (difficulty)
    {
    case 0:
        text = langGet(getStringID(LTITLE, TITLE_STR_19_AGENT)); //Agent
        break;
    case 1:
        text = langGet(getStringID(LTITLE, TITLE_STR_20_SECRETAGENT)); //Secret Agent
        break;
    case 2:
        text = langGet(getStringID(LTITLE, TITLE_STR_21_00AGENT)); //00 Agent
        break;
    case 3:
        text = langGet(getStringID(LTITLE, TITLE_STR_22_007)); //007
        break;
    }
    return text;
}


/**
 * Address: 7F00C408
 * 
 * Render the file folder select screen. That includes the background texture, four 3D wallet models, the progress text written on them,
 * the crosshair cursor, and the "SELECT FILE", "Copy", and "Erase" text and icons.
 */
Gfx *constructor_menu05_fileselect(Gfx *DL)
{
    s32 foldernum;
    struct FolderSelectColour topcolour;
    struct FolderSelectColour bottomcolour;
    s32 j;
    s32 i;
    u8 *langp;
    s32 chapterindex;                       // index of the chapter (MISSION_HEADER) row in mission_folder_setup_entries
    ModelRenderData renderdata;
    s32 missionindex;                       // index of the mission (MISSION_PART) row in mission_folder_setup_entries
    Mtxf mtx;
    f32 folderx;
    struct point2d textpos;
    struct point2d textsize;
    LEVEL_SOLO_SEQUENCE higheststage;
    DIFFICULTY highestdifficulty;
    struct coord2d folderpos2d;             // folder position projected to screen space

    topcolour = unknown_folderselect_constructor;
    bottomcolour = unknown_folderselect_constructor_0;

    /** 
     * The background image doesn't fully cover the screen so it's necessary to clear the back framebuffer to opaque black.
     * This creates the impression of the folder menu having a black border.
     */ 
    DL = clear_framebuffer_black(DL);

    gDPSetCombineLERP(DL++, TEXEL0, PRIMITIVE, ENV_ALPHA, PRIMITIVE, 0, 0, 0, PRIMITIVE, TEXEL0, PRIMITIVE, ENV_ALPHA, PRIMITIVE, 0, 0, 0, PRIMITIVE);
    gDPSetEnvColor(DL++, 0xFF, 0xFF, 0xFF, 0x14);

    // Render the gun barrel background image.
    DL = titleRenderFolderMenuBackground(DL, (s32) floorFloat(((f32) viGetX() * -80.0f) / 1280.0f), &topcolour, &bottomcolour);

    gSPDisplayList(DL++, &dlBasicGeometry);
    gSPDisplayList(DL++, &dlFastPipelineSetup);

    for (j = 3; j >= 0; j--)
    {
        // struct copy
        renderdata = unknown_folderselect;

        renderdata.flags = 3;
        renderdata.zbufferenabled = FALSE;
        renderdata.gdl = DL;

        // Render the folder wall model.
        subdraw(&renderdata, walletinst[j]);

        DL = renderdata.gdl;

        for (i=0; i < walletinst[j]->obj->numMatrices; i++)
        {
            matrix_4x4_copy((Mtxf*)&((s8*)walletinst[j]->render_pos)[i * sizeof(Mtxf)], &mtx);
            matrix_4x4_f32_to_s32(&mtx, &((Mtxf*)walletinst[j]->render_pos)[i]);

        }
    }

    DL = microcode_constructor(DL);
    setTextSpacingInverted(0);

    for (foldernum = FOLDER1; foldernum < MAX_FOLDER_COUNT; foldernum++)
    {
        /* [14], not [4]: get_ptr_difficulty_name can return "Secret
         * Agent" (12 chars) or "00 Agent" (8 chars); + strcat's "\n" +
         * null terminator needs 14 for the longest case. The 4-byte
         * buffer overflowed on every strcpy/strcat here except plain
         * "007". */
        char difficultytext[14]; // spD0
        char missiontext[18];   // spBC: "Mission <chapter>.<part>\n"
        s32 padding3;
        struct coord3d * folderworldpos;

        folderworldpos = &folderpositions_camspace[foldernum];

        transform3Dto2DCoords(folderworldpos, &folderpos2d);

        if (foldernum == folder_selected_for_deletion)
        {
            textpos.p[1] = (s32) floorFloat(folderpos2d.f[0]) - 0x31;
            textpos.p[0] = (s32) floorFloat(folderpos2d.f[1]) + 0x19;

            DL = microcode_constructor_related_to_menus(DL, textpos.p[1], textpos.p[0], textpos.p[1] + 0x63, textpos.p[0] + 0x2A, 0x32);

            langp = langGet(getStringID(LTITLE, TITLE_STR_23_ERASEFILE)); /* Erase file? */
            textpos.p[1] = (s32) floorFloat(folderpos2d.f[0]) - 0x2F;
            textpos.p[0] = (s32) floorFloat(folderpos2d.f[1]) + 0x1E;

            DL = textRender(DL, &textpos.p[1], &textpos.p[0], langp, ptrFontZurichBoldChars, ptrFontZurichBold, 0xEBD879FF, viGetX(), viGetY(), 0, 0);

            langp = langGet(getStringID(LTITLE, TITLE_STR_24_CANCEL)); /* cancel */
            textpos.p[1] = (s32) floorFloat(folderpos2d.f[0]) - 0x2F;
            textpos.p[0] = (s32) floorFloat(folderpos2d.f[1]) + 0x32;

            if (folder_selected_for_deletion_choice != 0)
            {
                textsize.p[0] = 0;
                textsize.p[1] = 0;
                textMeasure(&textsize.p[1], &textsize.p[0], langp, ptrFontZurichBoldChars, ptrFontZurichBold, 0);
                DL = microcode_constructor_related_to_menus(DL, textpos.p[1] - 1, textpos.p[0] - 1, textsize.p[0] + textpos.p[1] + 3, textsize.p[1] + textpos.p[0], 0x32);
                DL = textRender(DL, &textpos.p[1], &textpos.p[0], langp, ptrFontZurichBoldChars, ptrFontZurichBold, -1, viGetX(), viGetY(), 0, 0);
            }
            else
            {
                DL = textRender(DL, &textpos.p[1], &textpos.p[0], langp, ptrFontZurichBoldChars, ptrFontZurichBold, 0xEBD879FF, viGetX(), viGetY(), 0, 0);
            }

            langp = langGet(getStringID(LTITLE, TITLE_STR_25_CONFIRM)); /* confirm */

            folderx = floorFloat(folderpos2d.f[0]);
            textpos.p[1] = (((j_text_trigger != 0) ? 0x17 : -1) + (s32) folderx) - 1;
            textpos.p[0] = (s32) floorFloat(folderpos2d.f[1]) + 0x32;

            if (folder_selected_for_deletion_choice != 0)
            {
                DL = textRender(DL, &textpos.p[1], &textpos.p[0], langp, ptrFontZurichBoldChars, ptrFontZurichBold, 0xEBD879FF, viGetX(), viGetY(), 0, 0);
            }
            else
            {
                textsize.p[0] = 0;
                textsize.p[1] = 0;
                textMeasure(&textsize.p[1], &textsize.p[0], langp, ptrFontZurichBoldChars, ptrFontZurichBold, 0);
                DL = microcode_constructor_related_to_menus(DL, textpos.p[1] - 1, textpos.p[0] - 1, textsize.p[0] + textpos.p[1] + 3, textsize.p[1] + textpos.p[0], 0x32);
                DL = textRender(DL, &textpos.p[1], &textpos.p[0], langp, ptrFontZurichBoldChars, ptrFontZurichBold, -1, viGetX(), viGetY(), 0, 0);
            }

        }
        else
        {
            fileGetHighestStageDifficultyCompletedForFolder(foldernum, &higheststage, &highestdifficulty);

            if ((higheststage >= SP_LEVEL_DAM) && (highestdifficulty >= DIFFICULTY_AGENT))
            {
                langp = get_ptr_difficulty_name(highestdifficulty);

                if (langp != NULL)
                {
                    strcpy((char *)&difficultytext, langp);
                    strcat((char *)&difficultytext, "\n");

                    textsize.p[0] = 0;
                    textsize.p[1] = 0;

                    textMeasure(&textsize.p[1], &textsize.p[0], (char *)&difficultytext, ptrFontZurichBoldChars, ptrFontZurichBold, 0);
                    textpos.p[1] = ((s32) floorFloat(folderpos2d.f[0]) - (textsize.p[0] / 2)) - 1;
                    textpos.p[0] = (s32) floorFloat(folderpos2d.f[1]) + 0x15;
                    DL = textRender(DL, &textpos.p[1], &textpos.p[0], (char *)&difficultytext, ptrFontZurichBoldChars, ptrFontZurichBold, 0xEBD879FF, viGetX(), viGetY(), 0, 0);
                }

                if (highestdifficulty != DIFFICULTY_007)
                {
                    chapterindex = -1;

                    strcpy(missiontext, langGet(getStringID(LTITLE, TITLE_STR_26_MISSION))); /* Mission */

                    for (missionindex = 0; mission_folder_setup_entries[missionindex].folder_text_preset != 0; missionindex++)
                    {
                        if (higheststage == mission_folder_setup_entries[missionindex].mission_num)
                        {
                            chapterindex = get_chapter_briefing_entry(missionindex);
                            break;
                        }
                    }

                    if (chapterindex >= 0)
                    {
                        strcat((char *)missiontext, (char *)mission_folder_setup_entries[chapterindex].string_ptr);
                        strcat((char *)missiontext, ".");
                    }

                    strcat((char *)missiontext, (char *)mission_folder_setup_entries[missionindex].string_ptr);
                    strcat((char *)missiontext, "\n");
                    textsize.p[0] = 0;
                    textsize.p[1] = 0;

                    textMeasure(&textsize.p[1], &textsize.p[0], (char *)missiontext, ptrFontZurichBoldChars, ptrFontZurichBold, 0);
                    textpos.p[1] = ((s32) floorFloat(folderpos2d.f[0]) - (textsize.p[0] / 2)) - 1;
                    textpos.p[0] = (s32) floorFloat(folderpos2d.f[1]) + 0x2D;

                    DL = textRender(DL, &textpos.p[1], &textpos.p[0], (char *)missiontext, ptrFontZurichBoldChars, ptrFontZurichBold, 0xEBD879FF, viGetX(), viGetY(), 0, 0);
                }
            }
        }
    }

    {
        // The above for loops makes a lot of compiler temp variables on the stack,
        // These need to be declared sometime after the above for loop.
        struct coord2d selectpos;
        struct coord2d selecthalfsize;

        setTextSpacingInverted(0);

        { /* four buttons, two rows of two: every icon drawn at PORT_FSBTN_SCALE
           * of the Copy icon's height (the X is a smaller texture, so it is
           * scaled to match), its label at the same scale to the right,
           * centred on its row */
            static const s32 btn_x[PORT_FSBTN_COUNT] = { PORT_FSBTN_X_LEFT, PORT_FSBTN_X_RIGHT, PORT_FSBTN_X_LEFT, PORT_FSBTN_X_RIGHT };
            static const s32 btn_y[PORT_FSBTN_COUNT] = { PORT_FSBTN_Y_TOP, PORT_FSBTN_Y_TOP, PORT_FSBTN_Y_BOTTOM, PORT_FSBTN_Y_BOTTOM };
            static const s32 btn_img[PORT_FSBTN_COUNT] = { IMG_COPY, IMG_DEL, IMG_CHECK, IMG_X };
            f32 iconhalfh = (f32) (mainfolderimages + IMG_COPY)->height * 0.5f * PORT_FSBTN_SCALE;
            s32 b;

            for (b = 0; b < PORT_FSBTN_COUNT; b++)
            {
                sImageTableEntry *img = mainfolderimages + btn_img[b];
                struct rectbbox *bound = &port_filesel_btn_bound[b];
                /* EXTERNAL ICONS: Data/Textures/Base/option.bmp
                 * and exitgm.bmp replace the borrowed check and X when present
                 * (port_textures.c, docs/port/external-assets.md). Absent =
                 * the ROM image, as before. */
                sImageTableEntry *ext = (b == PORT_FSBTN_OPTIONS) ? portTexExternal("option")
                                      : (b == PORT_FSBTN_EXIT)    ? portTexExternal("exitgm") : NULL;

                if (ext != NULL)
                {
                    img = ext;
                }
                struct coord2d iconpos;
                struct coord2d iconhalf;
                char *label;

                switch (b)
                {
                case PORT_FSBTN_COPY:    label = langGet(getStringID(LTITLE, TITLE_STR_27_COPY));  break; /* Copy */
                case PORT_FSBTN_ERASE:   label = langGet(getStringID(LTITLE, TITLE_STR_28_ERASE)); break; /* Erase */
                case PORT_FSBTN_OPTIONS: label = "Options\n"; break;
                default:                 label = "Exit Game\n"; break;
                }

                iconpos.f[0] = (f32) btn_x[b];
                iconpos.f[1] = (f32) btn_y[b];
                iconhalf.f[1] = iconhalfh;
                iconhalf.f[0] = iconhalfh * (f32) img->width / (f32) img->height;

                texSelect(&DL, img, 4, 0, 0);
                display_image_at_position(&DL, &iconpos.f[0], &iconhalf.f[0], img->width, img->height, 0, 0, 1, 0xFF, 0xFF, 0xFF, 0xFF, (s32) img->level > 0, 0);

                portTextScale(PORT_FSBTN_SCALE);
                textsize.p[0] = 0;
                textsize.p[1] = 0;
                textMeasure(&textsize.p[1], &textsize.p[0], label, ptrFontZurichBoldChars, ptrFontZurichBold, 0);
                textpos.p[1] = (s32) (iconpos.f[0] + iconhalf.f[0]) + PORT_FSBTN_LABEL_GAP;
                textpos.p[0] = btn_y[b] - (textsize.p[1] / 2);

                /* A BIGGER TARGET THAN THE INK: padded left and right, and half
                 * the row pitch up and down - so the two rows' boxes meet
                 * exactly and can never overlap, which a fixed vertical pad
                 * on 26 px icons 27 px apart would */
                bound->left = iconpos.f[0] - iconhalf.f[0] - (f32) PORT_FSBTN_HIT_PAD;
                bound->right = (f32) (textpos.p[1] + textsize.p[0] + PORT_FSBTN_HIT_PAD);
                bound->up = iconpos.f[1] - (f32) (PORT_FSBTN_Y_BOTTOM - PORT_FSBTN_Y_TOP) * 0.5f;
                bound->down = iconpos.f[1] + (f32) (PORT_FSBTN_Y_BOTTOM - PORT_FSBTN_Y_TOP) * 0.5f;

                DL = microcode_constructor(DL); /* restore the text setup, not the icon's
                                                 * combiner */
                DL = textRender(DL, &textpos.p[1], &textpos.p[0], label, ptrFontZurichBoldChars, ptrFontZurichBold, -1, viGetX(), viGetY(), 0, 0);
                portTextScale(1.0f);
            }
        }

        selectpos.f[0] = 110.0f;
        selectpos.f[1] = 285.0f;

        selecthalfsize.f[0] = (mainfolderimages + IMG_SEL)->width * 0.5f;
        selecthalfsize.f[1] = (mainfolderimages + IMG_SEL)->height * 0.5f;

        texSelect(&DL, mainfolderimages + IMG_SEL, 4, 0, 0);
        display_image_at_position(&DL, &selectpos.f[0], &selecthalfsize.f[0], (mainfolderimages + IMG_SEL)->width, (mainfolderimages + IMG_SEL)->height, 0, 0, 1, 0xFF, 0xFF, 0xFF, 0xFF, (s32) (mainfolderimages + IMG_SEL)->level > 0, 0);
    }

    if (portDlgIsOpen())
    {
        DL = portDlgDraw(DL);
    }

    if (folder_selected_for_deletion < 0)
    {
        DL = frontDrawCursor(DL);
    }

    return DL;
}


//********************************************************************************************************
//MODE SELECT
//********************************************************************************************************
void update_menu15_cheat(void);

/* The watch's live Unlock All row can shrink what is unlocked mid-session,
 * which could leave an unearned cheat stuck on and hidden, so such cheats are
 * dropped at the next frontend screen (a mission that really ran with one on
 * still goes unrecorded). */

static void frontDropUnearnedCheats(void)
{
    s32 i;
    s32 dropped = FALSE;

    for (i = CHEAT_EXTRA_MP_CHARS; i != CHEAT_INVALID; i++)
    {
        if (g_CheatActivated[i] && !frontCheckIfCheatIsUnlocked(i) && !portCheatOnPortTab(i))
        {
            g_CheatActivated[i] = FALSE;
            dropped = TRUE;
        }
    }
    if (dropped)
    {
        update_menu15_cheat();   /* the cheat-run flags, from what is left */
    }
}



void init_menu06_modeselect(void)
{
    frontDropUnearnedCheats();
    gamemode = GAMEMODE_INTRO;
    tab_next_selected = FALSE;
    tab_prev_selected = FALSE;
    load_walletbond();
    fileUpdateBondInCurrentFolder();
}


void update_menu06_modesel(void) 
{
    return;
}


void interface_menu06_modesel(void)
{
    u32 i;

    is_cheat_menu_available = FALSE;
    for (i=CHEAT_EXTRA_MP_CHARS; i != CHEAT_INVALID; i++)
    {
        if (frontCheckIfCheatIsUnlocked(i))
        {
            cheat_available[i] = TRUE;
            is_cheat_menu_available = TRUE;
        }
        else
        {
            cheat_available[i] = FALSE;
        }
    }
    viSetFovY(FOV_Y_F);
    viSetAspect(ASPECT_RATIO_SD);
    viSetZRange(100.0f, 10000.0f);
    viSetUseZBuf(FALSE);

    disable_all_switches(walletinst[0]);
    select_load_bond_picture(walletinst[0], fileGetBondForFolder(selected_folder_num));
    set_item_visibility_in_objinstance(walletinst[0], SW_TABS, 1);
    set_item_visibility_in_objinstance(walletinst[0], SW_PAPER, 1);
    set_item_visibility_in_objinstance(walletinst[0], SW_OHMSS, 1);
    set_item_visibility_in_objinstance(walletinst[0], SW_PHOTOBOND, 1);
    set_item_visibility_in_objinstance(walletinst[0], SW_EYESONLY, 1);
    tab_prev_highlight = FALSE;
    mission_difficulty_highlighted = DIFFICULTY_MULTI;
    /* PORT: the 4th entry, EXTENDED OPTIONS, is gone - its
     * settings live in the watch now (docs/port/watch-settings-pages.md) -
     * so the row block is back at Rare's own y 236/268/300, bands 243/275,
     * cursor base 0xE2. */
    tab_start_highlight = FALSE;
    if (frontCheckCursorOnPreviousTab())
    {
        tab_prev_highlight = TRUE;
        if (joyGetButtonsPressedThisFrame(PLAYER_1, START_BUTTON|Z_TRIG|A_BUTTON))
        {
            tab_prev_selected = TRUE;
            sndPlaySfx(g_musicSfxBufferPtr, DOOR_METAL_CLOSE2_SFX, 0);
        }
    }
    else if ((is_cheat_menu_available) && (275.0f <= cursor_v_pos))
    {
        mission_difficulty_highlighted = DIFFICULTY_00;
        if (joyGetButtonsPressedThisFrame(PLAYER_1, START_BUTTON|Z_TRIG|A_BUTTON))
        {
            gamemode = GAMEMODE_CHEATS;
            sndPlaySfx(g_musicSfxBufferPtr, DOOR_METAL_CLOSE_SFX, 0);
        }
    }
    else if ((portCartNoSolo() || 243.0f <= cursor_v_pos) && (joyGetControllerCount() >= 2))
    {
        mission_difficulty_highlighted = DIFFICULTY_SECRET;
        if (joyGetButtonsPressedThisFrame(PLAYER_1, START_BUTTON|Z_TRIG|A_BUTTON))
        {
            gamemode = GAMEMODE_MULTI;
            sndPlaySfx(g_musicSfxBufferPtr, DOOR_METAL_CLOSE_SFX, 0);
        }
    }
    else if (portCartNoSolo())
    {   /* no Solo row and no second pad (a build without netplay): nothing to pick, as on the cart */
        mission_difficulty_highlighted = DIFFICULTY_MULTI;
    }
    else
    {
        mission_difficulty_highlighted = DIFFICULTY_AGENT;
        if (joyGetButtonsPressedThisFrame(PLAYER_1, START_BUTTON|Z_TRIG|A_BUTTON))
        {
            gamemode = GAMEMODE_SOLO;
            sndPlaySfx(g_musicSfxBufferPtr, DOOR_METAL_CLOSE_SFX, 0);
        }
    }

    if (joyGetButtonsPressedThisFrame(PLAYER_1, B_BUTTON))
    {
        tab_prev_selected = TRUE;
        sndPlaySfx(g_musicSfxBufferPtr, DOOR_METAL_CLOSE2_SFX, 0);
    }
    frontUpdateControlStickPosition();
    if (gamemode == GAMEMODE_SOLO)
    {
        frontChangeMenu(MENU_MISSION_SELECT, FALSE);
        set_cursor_to_stage_solo(0);
        return;
    }
    if (gamemode == GAMEMODE_MULTI)
    {
        frontChangeMenu(MENU_MP_OPTIONS, FALSE);
        return;
    }
    if (gamemode == GAMEMODE_CHEATS)
    {
        frontChangeMenu(MENU_CHEAT, FALSE);
        return;
    }
    if (tab_prev_selected)
    {
        frontChangeMenu(MENU_FILE_SELECT, FALSE);
    }
}


// Address 0x7F00D5E8 NTSC

Gfx *frontSetupMenuBackground(Gfx *DL)
{
    s32 padding;
    f32 temp_f0;
    f32 temp_f2;
    ModelRenderData sp10C;
    s32 i;
    Mtxf spC8;
    Mtxf sp88;
    Mtxf sp48;

    temp_f0 = folderpositions[selected_folder_num].f[0];
    temp_f2 = folderpositions[selected_folder_num].f[1];

    sp10C = D_8002AF84;

    temp_f0 += D_8002AFC4;
    temp_f2 += D_8002AFC8;

    matrix_4x4_set_lookat_target(&spC8, temp_f0, temp_f2, 4000.0f + D_8002AFCC, temp_f0, temp_f2, 0.0f, 0.0f, 1.0f, 0.0f);
    matrix_4x4_set_identity_and_position(&folderpositions[selected_folder_num], &sp88);
    matrix_scalar_multiply(0.25f, sp88.m[0]);
    matrix_4x4_multiply_in_place(&spC8, &sp88);

    sp10C.basemtx = &sp88;

    sp10C.mtxlist = dynAllocate(walletinst[0]->obj->numMatrices << 6);

    matrix_4x4_copy(&sp88, sp10C.mtxlist);

    walletinst[0]->render_pos = (union RenderPosView*)sp10C.mtxlist;

    sp10C.flags = 3;
    sp10C.zbufferenabled = FALSE;
    sp10C.gdl = DL;

    subdraw(&sp10C, walletinst[0]);

    DL = sp10C.gdl;

    for (i=0; i<walletinst[0]->obj->numMatrices; i++)
    {
        // hack: source address steps by sizeof(Mtxf), but can't get that to match
        matrix_4x4_copy(&((s8*)walletinst[0]->render_pos)[i*0x40], &sp48);
        matrix_4x4_f32_to_s32(&sp48, &((Mtxf*)walletinst[0]->render_pos)[i]);
    }


    return DL;
}


void setCursorPOSforMode(int mode)
{
    if (frontCursorSnapAllowed())
    {
        cursor_h_pos = 126.0f;
        cursor_v_pos = mode * 0x20 + 0xe2;
    }
}


Gfx* constructor_menu06_modesel(Gfx* DL)
{
    char *textstring;
    s32 x;
    s32 y;
    s32 y2;
    s32 x2;
    s32 text_color;

    DL = viSetFillColor(DL,0,0,0);
    DL = viFillScreen(DL);
    #ifdef VERSION_EU
    DL = viFillScreen(DL);
    DL = viFillScreen(DL);
    #endif
    DL = frontSetupMenuBackground(DL);
    DL = microcode_constructor(DL);

    if (!portCartNoSolo())   /* a multiplayer-only cart branches over the Solo row (cartconst.h CK_MODESEL_SOLO_LABEL) */
    {
    x = 0x96;
    y = 0xdc;
    DL = frontPrintText(DL, &x, &y, "1.\n", ptrFontZurichBoldChars, ptrFontZurichBold, 0xFF, viGetX(), viGetY(), 0, 0);

    textstring = langGet((g_AppendCheatSinglePlayer != 0) ? getStringID(LTITLE, TITLE_STR_117_CHEATSELECTMISSION) : getStringID(LTITLE, TITLE_STR_29_SELECTMISSION));

    textMeasure(&x2, &y2, textstring, ptrFontZurichBoldChars, ptrFontZurichBold, 0);

    x = 0xAA;
    y = 0xdc;
    if (mission_difficulty_highlighted == 0)
    {
        DL = microcode_constructor_related_to_menus(DL, 0x94, 0xDA, y2 + 0xAF, 0xEA, 0x32);
    }

    DL = frontPrintText(DL, &x, &y, textstring, ptrFontZurichBoldChars, ptrFontZurichBold, 0xFF, viGetX(), viGetY(), 0, 0);
    }

    x = 0x96;
    y = 0xFC;
    if (joyGetControllerCount() >= 2)
    {
        text_color = 0xFF;
    }
    else
    {
        text_color = 0x70;
    }
    DL = frontPrintText(DL, &x, &y, "2.\n", ptrFontZurichBoldChars, ptrFontZurichBold, text_color, viGetX(), viGetY(), 0, 0);

    /* Multiplayer Options sheet cheats are match options now, so they don't count here;
     * only a solo-menu cheat that still reaches MP counts. */
    textstring = langGet((g_AppendCheatMultiPlayer != 0) ? getStringID(LTITLE, TITLE_STR_276_CHEATMULTIPLAYER) : getStringID(LTITLE, TITLE_STR_30_MULTIPLAYER));

    textMeasure(&x2, &y2, textstring, ptrFontZurichBoldChars, ptrFontZurichBold, 0);

    x = 0xAA;
    y = 0xFC;
    if (mission_difficulty_highlighted == 1)
    {
        DL = microcode_constructor_related_to_menus(DL, 0x94, 0xFA, y2 + 0xAF, 0x10A, 0x32);
    }
    DL = frontPrintText(DL, &x, &y, textstring, ptrFontZurichBoldChars, ptrFontZurichBold, text_color, viGetX(), viGetY(), 0, 0);

    if (is_cheat_menu_available != 0)
    {
        x = 0x96;
        y = 0x11C;
        DL = frontPrintText(DL, &x, &y, "3.\n", ptrFontZurichBoldChars, ptrFontZurichBold, 0xFF, viGetX(), viGetY(), 0, 0);
        textstring = langGet(getStringID(LTITLE, TITLE_STR_31_CHEATOPTIONS));

        textMeasure(&x2, &y2, textstring, ptrFontZurichBoldChars, ptrFontZurichBold, 0);

        x = 0xAA;
        y = 0x11C;
        if (mission_difficulty_highlighted == 2)
        {
            DL = microcode_constructor_related_to_menus(DL, 0x94, 0x11A, y2 + 0xAF, 0x12A, 0x32);
        }
        DL = frontPrintText(DL, &x, &y, textstring, ptrFontZurichBoldChars, ptrFontZurichBold, 0xFF, viGetX(), viGetY(), 0, 0);
    }

    DL = frontAddPreviousTabText(DL);
    DL = frontDrawCursor(DL);
    return DL;
}


/* Online: the per-pad MP setup screens (character/handicap/control style)
 * run with ONE row - the host's own; remote seats' choices arrive over
 * the wire and are stamped into the manifest at launch. The stock flow
 * waits for EVERY pad in get_selected_num_players() to confirm, which
 * softlocks a one-pad host whose "other players" are network seats.
 * Offline keeps the stock per-pad flow. */
#define MP_SETUP_MENU_ROWS() get_selected_num_players()


s32 pull_and_display_text_for_folder_a0(s32 arg0)
{
    int i;

    for (i=0; mission_folder_setup_entries[i].folder_text_preset != 0 ; i++)
    {
        if (arg0 == mission_folder_setup_entries[i].mission_num)
        {
            return i;
        }
    }

    return -1;
}


s32 check_if_stage_completed_on_difficulty(int stage, DIFFICULTY difficulty)
{
    s32 num;

    num = mission_folder_setup_entries[stage].mission_num;
    if (num >= 0)
    {
        return fileIsStageUnlockedAtDifficulty(selected_folder_num, num, difficulty);
    }
    return 0;
}


s32 get_highest_unlocked_difficulty_for_level(s32 arg0)
{
    s32 num;
    s32 difficulty;
    s32 temp_v0;

    if (mission_folder_setup_entries[pull_and_display_text_for_folder_a0(arg0)].stage_id >= 0)
    {
        num = DIFFICULTY_00;
        if (fileIs007ModeUnlocked(selected_folder_num) || get_debug_007_unlock_flag())
        {
            num = DIFFICULTY_007;
        }

        for (difficulty=num; difficulty >= 0; difficulty--)
        {
            temp_v0 = fileIsStageUnlockedAtDifficulty(selected_folder_num, arg0, difficulty);
            if (g_AppendCheatSinglePlayer == 0)
            {
                if (temp_v0 != DIFFICULTY_AGENT)
                {
                    return difficulty;
                }
            }
            else if (temp_v0 == DIFFICULTY_007)
            {
                return difficulty;
            }
        }
    }

    return -1;
}


//********************************************************************************************************
//MISSION SELECT
//********************************************************************************************************
void init_menu07_missionselect(void)
{
    frontDropUnearnedCheats();   /* cheats left on by the watch's Unlock All row */
    selected_stage = LEVELID_NONE;
    briefingpage = BRIEFING_INVALID;
    tab_next_selected = FALSE;
    tab_prev_selected = FALSE;
    if (maybe_is_in_menu)
    {
        musicTrack1Play(M_FOLDERS);
        maybe_is_in_menu = FALSE;
    }
    load_walletbond();
}


void update_menu07_missionsel(void) 
{
    return;
}


// Address 0x7F00DEB8 NTSC
void interface_menu07_missionsel(void)
{
    s32 var_s4;
    s32 var_s2;
    struct ModelRwData_DisplayList_CollisionRecord *temp_s1;
    s32 temp_a0;
    s32 i;
    s32 var_s1;
    struct ModelRoData_DisplayList_CollisionRecord *temp_s4;
    ModelNode *mnode;
    s32 padding;

    viSetFovY(FOV_Y_F);
    viSetAspect(ASPECT_RATIO_SD);
    viSetZRange(100.0f, 10000.0f);
    viSetUseZBuf(0);
    disable_all_switches(walletinst[0]);
    set_item_visibility_in_objinstance(walletinst[0], 0, 1);
    set_item_visibility_in_objinstance(walletinst[0], 0x13, 1);
    set_item_visibility_in_objinstance(walletinst[0], 0x14, 1);
    tab_prev_highlight = 0;
    mission_difficulty_highlighted = -1;

    if (frontCheckCursorOnPreviousTab() != 0)
    {
        tab_prev_highlight = 1;
    }
    else
    {
        for (var_s4 = 0; var_s4 < 5; )
        {
            if (var_s4 < 4)
            {
                if(!((cursor_xpos_table_mission_select[var_s4] + cursor_xpos_table_mission_select[var_s4+1]) * 0.5f > cursor_h_pos))
                {
                    var_s4++;
                    continue;
                }
            }

            break;
        }

        for (var_s2 = 0; var_s2 < 4; )
        {
            if (var_s2 < 3)
            {
                if(!((cursor_ypos_table_mission_select[var_s2] + cursor_ypos_table_mission_select[var_s2+1]) * 0.5f > cursor_v_pos))
                {
                    var_s2++;
                    continue;
                }
            }

            break;
        }

        for ( ; var_s2 > 0; var_s2--)
        {
            for (var_s1 = 0; var_s1 < 5; var_s1++)
            {
                if (get_highest_unlocked_difficulty_for_level((var_s2 * 5) + var_s1) >= 0)
                {
                    break;
                }
            }

            if (var_s1 < 5)
            {
                break;
            }

            if (1);
        }

        for ( ; var_s4 >= 0; var_s4--)
        {
            if (get_highest_unlocked_difficulty_for_level((var_s2 * 5) + var_s4) >= 0)
            {
                break;
            }
        }

        if (var_s4 < 0)
        {
            for (var_s4 = 0; var_s4 < 5; var_s4++)
            {
                if (get_highest_unlocked_difficulty_for_level((var_s2 * 5) + var_s4) >= 0)
                {
                    break;
                }
            }
        }

        mission_difficulty_highlighted = (var_s2 * 5) + var_s4;
        if (CARTK(CK_MISSIONSEL_FOLDER) != CK_NONE)
        {   /* this cart's code highlights one folder wherever the cursor is
             * (`li t6, N` over the computation - cartconst.c) */
            mission_difficulty_highlighted = CARTK(CK_MISSIONSEL_FOLDER);
        }
        /* a short campaign's folders past its last mission stay unselectable
         * (the cart's own loop over this store - cartconst.c) */
        {
            static s32 logged = -2;
            const s32 h = portMissionSelClamp(mission_difficulty_highlighted);

            if (h != mission_difficulty_highlighted && mission_difficulty_highlighted != logged)
            {
                portConLogf("ge: missionsel: folder %d -> %d (this cart's clamp)\n", mission_difficulty_highlighted, h);
            }
            logged = mission_difficulty_highlighted;
            mission_difficulty_highlighted = h;
        }
    }

    mnode = walletinst[0]->obj->Switches[0x15];

    if (mnode != NULL)
    {
        temp_s4 = (struct ModelRoData_DisplayList_CollisionRecord *)mnode->Data;

        temp_s1 = (struct ModelRwData_DisplayList_CollisionRecord *)modelGetNodeRwData(walletinst[0], mnode);
        temp_s1->Vertices = dynAllocateVertices(temp_s4->numVertices);

        for (i = 0; i < temp_s4->numVertices; i++)
        {
            // struct copy
            temp_s1->Vertices[i] = temp_s4->Vertices[i];

            temp_a0 = i / 4;

            if (get_highest_unlocked_difficulty_for_level(temp_a0) >= 0)
            {
                if (temp_a0 == mission_difficulty_highlighted)
                {
                    temp_s1->Vertices[i].r = 0xff;
                    temp_s1->Vertices[i].g = 0xff;
                    temp_s1->Vertices[i].b = 0xff;
                    temp_s1->Vertices[i].a = 0xf5;
                }
                else
                {
                    temp_s1->Vertices[i].r = 0x6e;
                    temp_s1->Vertices[i].g = 0x6e;
                    temp_s1->Vertices[i].b = 0x6e;
                    temp_s1->Vertices[i].a = 0xff;
                }
            }
            else
            {
                temp_s1->Vertices[i].r = 0xf;
                temp_s1->Vertices[i].g = 0xf;
                temp_s1->Vertices[i].b = 0xf;
                temp_s1->Vertices[i].a = 0xff;
            }
        }
    }

    if (joyGetButtonsPressedThisFrame(0, A_BUTTON | START_BUTTON | Z_TRIG) != 0)
    {
        if (tab_prev_highlight != 0)
        {
            tab_prev_selected = 1;

            sndPlaySfx((struct ALBankAlt_s *) g_musicSfxBufferPtr, DOOR_METAL_CLOSE2_SFX, NULL);
        }
        else if (mission_difficulty_highlighted >= 0)
        {
            briefingpage = pull_and_display_text_for_folder_a0(mission_difficulty_highlighted);
            selected_stage = mission_folder_setup_entries[briefingpage].stage_id;
            tab_next_selected = 1;

            sndPlaySfx((struct ALBankAlt_s *) g_musicSfxBufferPtr, DOOR_METAL_CLOSE2_SFX, NULL);
        }
    }
    else if (joyGetButtonsPressedThisFrame(0, B_BUTTON) != 0)
    {
        tab_prev_selected = 1;

        sndPlaySfx((struct ALBankAlt_s *) g_musicSfxBufferPtr, DOOR_METAL_CLOSE2_SFX, NULL);
    }

    frontUpdateControlStickPosition();

    if (tab_next_selected != 0)
    {
        frontChangeMenu(MENU_DIFFICULTY, 0);

#if defined(VERSION_JP) || defined(VERSION_EU)
        if (j_text_trigger != 0)
        {
            set_cursor_pos_difficulty(0);
        }
        else
#endif
        {
            set_cursor_pos_difficulty(get_highest_unlocked_difficulty_for_level(mission_folder_setup_entries[briefingpage].mission_num));
        }
    }
    else if (tab_prev_selected != 0)
    {
        if (portCoopActive())
        {   /* Co-Op came here from the multiplayer setup */
            frontChangeMenu(MENU_MP_OPTIONS, 0);
            return;
        }
        frontChangeMenu(MENU_MODE_SELECT, 0);
        setCursorPOSforMode(0);
    }
}


void set_cursor_to_stage_solo(LEVEL_SOLO_SEQUENCE level)
{
    if (frontCursorSnapAllowed())
    {
        cursor_h_pos = cursor_xpos_table_mission_select[level % 5];
        cursor_v_pos = cursor_ypos_table_mission_select[level / 5];
    }
}

// Address 0x7F00E458 NTSC
Gfx *constructor_menu07_missionsel(Gfx *DL)
{
    s32 i;
    s32 spD8;
    s32 padding[3];
    s32 spC8;
    s32 spC4;
    s32 temp_s0;
    s32 var_s5;
    s32 padding2[5];
    u8 sp90[24];
    s32 sp8C;
    s32 sp88;
    s32 temp_v0_3;
    u8 *var_v0;
    s32 var_s3;

    DL = viSetFillColor(DL, 0, 0, 0);
    DL = viFillScreen(DL);
    gDPSetFogColor(DL++, 0xFF, 0xFF, 0xFF, 0xFF);
    DL = frontSetupMenuBackground(DL);
    DL = microcode_constructor(DL);


    for (spD8 = 0; spD8 < 5; spD8++)
    {
        var_s3 = spD8;

        for (i = 0; i < 4 ; i++, var_s3 += 5)
        {
            temp_s0 = pull_and_display_text_for_folder_a0(var_s3);

            if (get_highest_unlocked_difficulty_for_level(var_s3) >= 0)
            {
                var_s5 = 0x96969600;

                if (var_s3 == mission_difficulty_highlighted)
                {
                    var_s5 = -0x100;
                }

                if (mission_folder_setup_entries[temp_s0].icon_text_preset)
                {
                    strcpy(sp90, langGet(mission_folder_setup_entries[temp_s0].icon_text_preset));
                }
                else
                {
                    strcpy(sp90, langGet(mission_folder_setup_entries[temp_s0].folder_text_preset));
                }

                if (j_text_trigger == 0)
                {
                    temp_v0_3 = strlen(sp90) - 1;
                    for (; temp_v0_3 >= 0; temp_v0_3--)
                    {
                        if (sp90[temp_v0_3] >= 'a')
                        {
                            sp90[temp_v0_3] -= 0x20;
                        }
                    }
                }

                strcat(sp90, "\n");

                spC4 = 0;
                spC8 = 0;

                textMeasure(&spC8, &spC4, sp90, ptrFontBankGothicChars, ptrFontBankGothic, 0);

                sp8C = cursor_xpos_table_mission_select[spD8] - 0x1F;
                sp88 = (cursor_ypos_table_mission_select[i] - spC8) + 0x1D;

                DL = microcode_constructor_related_to_menus(DL, sp8C, sp88, sp8C + spC4, sp88 + spC8, 0);
                DL = textRender(DL, &sp8C, &sp88, sp90, ptrFontBankGothicChars, ptrFontBankGothic, var_s5 | 0xFF, viGetX(), viGetY(), 0, 0);

                sp8C = cursor_xpos_table_mission_select[spD8] - 0x1F;
                sp88 = (cursor_ypos_table_mission_select[i] - spC8) + 0x1D;

                DL = textRender(DL, &sp8C, &sp88, sp90, ptrFontBankGothicChars, ptrFontBankGothic, var_s5 | 0x64, viGetX(), viGetY(), 0, 0);

            }
        }
    }

    DL = frontAddPreviousTabText(DL);
    DL = frontDrawCursor(DL);

    return DL;
}


/* ---- LICENSE TO KILL / DLTK (docs/port/difficulty-presets.md) -----------
 * Two rows after 00 Agent on the solo difficulty screen (007 moves below
 * them, portDiffSlot), shown whenever the 007 row
 * is (and not in Co-Op). A preset is NOT a DIFFICULTY: picking one sets
 * selected_difficulty = DIFFICULTY_007 and the 007 sliders to fixed values,
 * and skips the slider screen. Which preset a run is gets derived from those
 * values (portDifficultyPreset), so no new value reaches the wire, a table
 * indexed by difficulty or the vanilla save; the run keeps its own tick and
 * best time in midas.sav (port_save.c portPresetRecord, keys dam.ltk /
 * dam.dltk). A plain 007 run with exactly these sliders counts too: it is the
 * same game. */
#define PORT_PRESET_ROW_Y0    0xB0   /* rows 0-5 at this pitch when the presets show; */
#define PORT_PRESET_ROW_PITCH 22     /* vanilla's 0xB4 + 30 per row ends off the cursor's reach */

static f32 port_preset_stash[4];     /* the player's own 007 sliders, back when 007 is picked */
static s32 port_preset_stashed;
static s32 port_preset_row;          /* the row picked was a preset: skip the slider screen */

/** 1 License to Kill, 2 DLTK, 0 neither: 007 with every slider at the preset. */
s32 portDifficultyPreset(void)
{
    if (selected_difficulty != DIFFICULTY_007 || slider_007_mode_damage != 10.0f
        || slider_007_mode_accuracy != 10.0f || slider_007_mode_reaction != 1.0f)
    {
        return 0;
    }
    if (slider_007_mode_health == 0.0f)
    {
        return 1;
    }
    if (slider_007_mode_health == 10.0f)
    {
        return 2;
    }
    return 0;
}

static const char *portPresetName(s32 preset)
{
    return (preset == 2) ? "Dark LTK" : "License to Kill";
}

static s32 portPresetRowsShown(s32 unlockedDifficulty)
{

    return unlockedDifficulty >= DIFFICULTY_007 && !portCoopActive() && portDifficultyPresetsOn();
}

/* With the presets showing, 007 moves to the bottom (Murk 2026-11-06: "move
 * 007 to the bottom so the times look good, and 007 mode never really saves
 * times"): Agent, Secret Agent, 00 Agent, License to Kill, Dark LTK, 007. Rows are
 * still identified by their mission_difficulty_highlighted value (3 = 007,
 * PORT_PRESET_ROW_LTK, PORT_PRESET_ROW_DLTK); these map value <-> screen slot. */
static s32 portDiffSlot(s32 value, s32 presets)
{
    if (!presets)
    {
        return value;
    }
    return (value == DIFFICULTY_007) ? PORT_PRESET_ROW_DLTK
         : (value >= PORT_PRESET_ROW_LTK) ? value - 1 : value;
}

static s32 portDiffSlotValue(s32 slot)
{
    return (slot == PORT_PRESET_ROW_DLTK) ? DIFFICULTY_007
         : (slot >= DIFFICULTY_007) ? slot + 1 : slot;
}

static s32 portDiffRowY(s32 value, s32 presets)
{
    return presets ? PORT_PRESET_ROW_Y0 + portDiffSlot(value, TRUE) * PORT_PRESET_ROW_PITCH : value * 0x1E + 0xB4;
}

/* the slider screen's own values: 0..10 (health, damage, accuracy), 0..1 reaction */
void portPresetPick(s32 preset)
{
    if (!port_preset_stashed)
    {
        port_preset_stash[0] = slider_007_mode_reaction;
        port_preset_stash[1] = slider_007_mode_health;
        port_preset_stash[2] = slider_007_mode_damage;
        port_preset_stash[3] = slider_007_mode_accuracy;
        port_preset_stashed = TRUE;
    }
    slider_007_mode_reaction = 1.0f;
    slider_007_mode_health = (preset == 2) ? 10.0f : 0.0f;
    slider_007_mode_damage = 10.0f;
    slider_007_mode_accuracy = 10.0f;
}

static void portPresetUnpick(void)
{
    if (port_preset_stashed)
    {
        slider_007_mode_reaction = port_preset_stash[0];
        slider_007_mode_health = port_preset_stash[1];
        slider_007_mode_damage = port_preset_stash[2];
        slider_007_mode_accuracy = port_preset_stash[3];
        port_preset_stashed = FALSE;
    }
}

//********************************************************************************************************
//DIFFICULTY SELECT
//********************************************************************************************************
void init_menu08_difficultyselect(void)
{
    selected_difficulty = DIFFICULTY_MULTI;
    tab_next_selected = FALSE;
    tab_prev_selected = FALSE;
    load_walletbond();
}

void update_menu08_difficulty(void) {
    return;
}


void interface_menu08_difficulty(void)
{
    s32 unlockedDifficulty;

    unlockedDifficulty = get_highest_unlocked_difficulty_for_level(mission_folder_setup_entries[briefingpage].mission_num);
    viSetFovY(FOV_Y_F);
    viSetAspect(ASPECT_RATIO_SD);
    viSetZRange(100.0f, 10000.0f);
    viSetUseZBuf(FALSE);
    disable_all_switches(walletinst[0]);
    set_item_visibility_in_objinstance(walletinst[0], SW_TABS, 1);
    set_item_visibility_in_objinstance(walletinst[0], SW_PAPER, 1);
    set_item_visibility_in_objinstance(walletinst[0], SW_OHMSS, 1);
    set_item_visibility_in_objinstance(walletinst[0], SW_CONFIDENTIAL, 1);
    tab_prev_highlight = FALSE;
    mission_difficulty_highlighted = DIFFICULTY_MULTI;

    if (frontCheckCursorOnPreviousTab())
    {
        tab_prev_highlight = TRUE;
    }
    else if (portPresetRowsShown(unlockedDifficulty))
    {   /* all six rows, at the presets' pitch */
        s32 r;

        mission_difficulty_highlighted = DIFFICULTY_AGENT;
        for (r = PORT_PRESET_ROW_DLTK; r > DIFFICULTY_AGENT; r--)   /* screen slots, bottom up */
        {
            if (cursor_v_pos >= (f32) (PORT_PRESET_ROW_Y0 + r * PORT_PRESET_ROW_PITCH - 3))
            {
                mission_difficulty_highlighted = portDiffSlotValue(r);
                break;
            }
        }
    }
    else if ((unlockedDifficulty >= DIFFICULTY_007) && (cursor_v_pos >= 275.0f))
    {
        mission_difficulty_highlighted = DIFFICULTY_007;
    }
    else if ((unlockedDifficulty >= DIFFICULTY_00) && (cursor_v_pos >= 243.0f))
    {
        mission_difficulty_highlighted = DIFFICULTY_00;
    }
    else if ((unlockedDifficulty > DIFFICULTY_AGENT) && (cursor_v_pos >= 211.0f))
    {
        mission_difficulty_highlighted = DIFFICULTY_SECRET;
    }
    else
    {
        mission_difficulty_highlighted = DIFFICULTY_AGENT;
    }

    if (joyGetButtonsPressedThisFrame(PLAYER_1, START_BUTTON|Z_TRIG|A_BUTTON))
    {
        if (tab_prev_highlight)
        {
            tab_prev_selected = TRUE;

            sndPlaySfx(g_musicSfxBufferPtr, DOOR_METAL_CLOSE2_SFX, NULL);
        }
        else
        {
            if (mission_difficulty_highlighted >= DIFFICULTY_AGENT)
            {
                port_preset_row = (mission_difficulty_highlighted >= PORT_PRESET_ROW_LTK);
                if (port_preset_row)
                {   /* a preset is 007 with fixed sliders, never a DIFFICULTY value */
                    portPresetPick(mission_difficulty_highlighted - PORT_PRESET_ROW_LTK + 1);
                    selected_difficulty = DIFFICULTY_007;
                }
                else
                {
                    if (mission_difficulty_highlighted == DIFFICULTY_007)
                    {
                        portPresetUnpick();   /* the player's own sliders again */
                    }
                    selected_difficulty = mission_difficulty_highlighted;
                }
                tab_next_selected = TRUE;

                sndPlaySfx(g_musicSfxBufferPtr, PAPER_TURN_SFX, NULL);
            }
        }
    }
    else if (joyGetButtonsPressedThisFrame(PLAYER_1, B_BUTTON))
    {
        tab_prev_selected = TRUE;
        sndPlaySfx(g_musicSfxBufferPtr, DOOR_METAL_CLOSE2_SFX, NULL);
    }

    frontUpdateControlStickPosition();

    if (tab_next_selected)
    {
        if (selected_difficulty == DIFFICULTY_007
            && !port_preset_row   /* a preset skips the slider screen */
            )
        {
            frontChangeMenu(MENU_007_OPTIONS, FALSE);
            frontSetCursorPositionToNextTab();

            return;
        }

        frontChangeMenu(MENU_BRIEFING, FALSE);
        frontSetCursorPositionToNextTab();

        return;
    }
    if (tab_prev_selected)
    {
        frontChangeMenu(MENU_MISSION_SELECT, FALSE);
        set_cursor_to_stage_solo(mission_folder_setup_entries[briefingpage].mission_num);
    }
}


Gfx * print_current_solo_briefing_stage_name(Gfx *DL, char *text)
{
    s32 x;
    s32 y;

    int chapter;

    if (selected_difficulty >= DIFFICULTY_AGENT)
    {
        strcpy(text, get_ptr_difficulty_name(selected_difficulty));
        if (portDifficultyPreset() && !portCoopActive() && portDifficultyPresetsOn())
        {   /* the header names a preset only when its rows are shown (a 007 run with
             * matching sliders still records it; Fable review) */
            strcpy(text, portPresetName(portDifficultyPreset()));
        }
        strcat(text, langGet(getStringID(LTITLE, TITLE_STR_32_JB)));
        x = 0x37;
        y = 0x57;
        DL = frontPrintText(DL, &x, &y, text, ptrFontZurichBoldChars, ptrFontZurichBold, 0xff, viGetX(), viGetY(), 0, 0);
    }

    chapter = get_chapter_briefing_entry(briefingpage);
    if (chapter >=0 )
    {
        strcpy(text, langGet(getStringID(LTITLE, TITLE_STR_33_MISSION2)));
        strcat(text, mission_folder_setup_entries[chapter].string_ptr);
        strcat(text, ": ");
        strcat(text, langGet(mission_folder_setup_entries[chapter].folder_text_preset));
        strcat(text, "\n");
        x = 0x37;
        y = 0x67;
        DL = frontPrintText(DL, &x, &y, text, ptrFontZurichBoldChars, ptrFontZurichBold, 0xff, viGetX(), viGetY(), 0, 0);
    }

    strcpy(text, langGet(getStringID(LTITLE, TITLE_STR_34_PART)));
    strcat(text, mission_folder_setup_entries[briefingpage].string_ptr);
    strcat(text, ": ");
    strcat(text, langGet(mission_folder_setup_entries[briefingpage].folder_text_preset));
    strcat(text, "\n");
    x = 0x37;
    y = 0x77;
    DL = frontPrintText(DL, &x, &y, text, ptrFontZurichBoldChars, ptrFontZurichBold, 0xff, viGetX(), viGetY(), 0, 0);
    return DL;
}


void set_cursor_pos_difficulty(int difficulty)
{
    if (frontCursorSnapAllowed())
    {
        cursor_h_pos = 106.0;
        cursor_v_pos = difficulty * 0x1e + 0xba;
        if (portPresetRowsShown(get_highest_unlocked_difficulty_for_level(mission_folder_setup_entries[briefingpage].mission_num)))
        {
            if (difficulty == DIFFICULTY_007 && port_preset_row && portDifficultyPreset())
            {   /* a preset pick is 007 underneath: back on its own row, or A there
                 * would unpick it into the slider screen (Fable review) */
                difficulty = PORT_PRESET_ROW_LTK + portDifficultyPreset() - 1;
            }
            cursor_v_pos = portDiffRowY(difficulty, TRUE) + 6;
        }
    }
}


/**
 * See notes below. Assume this is not in original codebase.
*/
struct MatchHack_front_rodata_3000 { u8 data[0xbb8]; };

/**
 * See notes below. Assume this is not in original codebase.
 * (the struct isn't, but the 3000 character newline string is)
*/
#ifndef VERSION_EU
const struct MatchHack_front_rodata_3000 asc_D_8004F4B4 = { "\n" };
#endif

Gfx *constructor_menu08_difficulty(Gfx *DL)
{
    u8 *text_sp3180;
    s32 unlockedDifficulty; // sp3176
    u8 *text_sp3172;
    s32 x;    // sp3168
    s32 y;    // sp3164 (sp164 + 3000)

    // This should be a `u8 [3000]`, see notes below.
    struct MatchHack_front_rodata_3000 stagename_struct;

    u8 *text_sp160; // sp ??
    s32 sp9C;                         // sp156
    s32 sp98;                         // sp152
    f32 xypos[2];                     // sp144
    f32 halfedxy[2];                  // sp136
    struct sImageTableEntry *image;   // sp ??
    s32 i;
    s32 presets;   /* the License to Kill and DLTK rows show */

    unlockedDifficulty = get_highest_unlocked_difficulty_for_level(mission_folder_setup_entries[briefingpage].mission_num);
    presets = portPresetRowsShown(unlockedDifficulty);

    DL = viSetFillColor(DL, 0, 0, 0);
    DL = viFillScreen(DL);
#ifdef VERSION_EU
    DL = viFillScreen(DL);
    DL = viFillScreen(DL);
#endif
    DL = frontSetupMenuBackground(DL);

#ifndef VERSION_EU
    /**
     * MatchHack notes:
     *
     * There is a chunk of auto generated code that copies 3000 characters
     * into the `stagename` variable. These 3000 characters are .rodata.
     * It would make sense that this is an array initialization spot,
     * but that means this is the start of a basic block which causes
     * problems ... but that might indicate there was a seperate DEBUG
     * difficulty menu. Anyways, a basic block split here messes
     * with the `DL` variable.
     * So that leaves struct copy, which just seems wrong.
     * But at least it matches.
     * -BB Feb 3, 2022
    */
    stagename_struct = asc_D_8004F4B4;
#endif

    DL = microcode_constructor(DL);
    DL = print_current_solo_briefing_stage_name(DL, &stagename_struct);

    //  "DIFFICULTY:\n"
    text_sp3180 = langGet(getStringID(LTITLE, TITLE_STR_35_DIFFICULTY));
    x = 0x37;
    y = 0x8F;
    DL = frontPrintText(DL, &x, &y, text_sp3180, ptrFontZurichBoldChars, ptrFontZurichBold, 0xFF, viGetX(), viGetY(), 0, 0);

    if (mission_difficulty_highlighted >= 0)
    {
        DL = microcode_constructor_related_to_menus(
            DL,
            0x7E - (j_text_trigger ? 0x32 : 0),
            portDiffRowY(mission_difficulty_highlighted, presets) - 2,
            presets ? 0xFC : 0xF0,   /* "License to Kill" ran ~4 units past 0xF0 (Murk); 0xFC pads it like the left, ticks start ~274 */
            portDiffRowY(mission_difficulty_highlighted, presets) + 15,
            0x32);
    }

    /**
     * Draw the list of available difficulties. Each item is
     * prefixed with a number.
    */
    for (i=0; i<(presets ? PORT_PRESET_ROW_DLTK + 1 : DIFFICULTY_MAX); i++)
    {
        if (i == 0 || unlockedDifficulty >= i
            || i >= PORT_PRESET_ROW_LTK   /* only reached with the presets shown */
            )
        {
            if (j_text_trigger)
            {
                switch (portDiffSlot(i, presets))   /* the number follows the screen order */
                {
                    case 0:
                        text_sp160 = langGet(getStringID(LTITLE, TITLE_STR_265_1DOT)); // "1.\n"
                        break;
                    case 1:
                        text_sp160 = langGet(getStringID(LTITLE, TITLE_STR_266_2DOT)); // "2.\n"
                        break;
                    case 2:
                        text_sp160 = langGet(getStringID(LTITLE, TITLE_STR_267_3DOT)); // "3.\n"
                        break;
                    case 3:
                        text_sp160 = langGet(getStringID(LTITLE, TITLE_STR_268_4DOT)); // "4.\n"
                        break;
                    default:   /* the last two rows: "5." and "6." */
                        sprintf(&stagename_struct, "%d.\n", portDiffSlot(i, presets) + 1);
                        text_sp160 = &stagename_struct;
                        break;
                }
            }
            else
            {
                sprintf(&stagename_struct, "%d.\n", portDiffSlot(i, presets) + 1);
                text_sp160 = &stagename_struct;
            }

            textMeasure(&sp98, &sp9C, text_sp160, ptrFontZurichBoldChars, ptrFontZurichBold, 0);

            x = 0x82 - (j_text_trigger ? (sp9C - 0xA) : 0);
            y = portDiffRowY(i, presets);
            DL = frontPrintText(DL, &x, &y, text_sp160, ptrFontZurichBoldChars, ptrFontZurichBold, 0xFF, viGetX(), viGetY(), 0, 0);

            switch (i)
            {
                case 0:
                    text_sp160 = langGet(getStringID(LTITLE, TITLE_STR_36_AGENT2)); // "Agent\n"
                    break;
                case 1:
                    text_sp160 = langGet(getStringID(LTITLE, TITLE_STR_37_SECRETAGENT2)); // "Secret Agent\n"
                    break;
                case 2:
                    text_sp160 = langGet(getStringID(LTITLE, TITLE_STR_38_00AGENT2)); // "00 Agent\n"
                    break;
                case 3:
                    text_sp160 = langGet(getStringID(LTITLE, TITLE_STR_39_0072)); // "007\n"
                    break;
                case PORT_PRESET_ROW_LTK:
                    text_sp160 = (u8 *) "License to Kill\n";
                    break;
                case PORT_PRESET_ROW_DLTK:
                    text_sp160 = (u8 *) "Dark LTK\n";
                    break;
            }

            x = 0x96;
            y = portDiffRowY(i, presets);
            DL = frontPrintText(DL, &x, &y, text_sp160, ptrFontZurichBoldChars, ptrFontZurichBold, 0xFF, viGetX(), viGetY(), 0, 0);
        }
    }

    DL = frontAddPreviousTabText(DL);

    /**
     * Draw the checkmark for completed difficulties.
    */
    for (i=0; i<(presets ? PORT_PRESET_ROW_DLTK + 1 : 3); i++)
    {
        if (i == DIFFICULTY_007)
        {
            continue;   /* 007 is never saved (file.c) */
        }
        if ((i >= PORT_PRESET_ROW_LTK)
            ? (portPresetTimeGet(selected_folder_num, mission_folder_setup_entries[briefingpage].mission_num,
                                 i - PORT_PRESET_ROW_LTK + 1) != 0)
            : ((i == 0 || unlockedDifficulty >= i)
               && (check_if_stage_completed_on_difficulty(briefingpage, i) == 3)))
        {
            image = &mainfolderimages[IMAGE_CHECK];

            xypos[0] = 280.0f;
            xypos[1] = (f32) (portDiffRowY(i, presets) + 6);

            halfedxy[0] = image->width * 0.5f;
            halfedxy[1] = image->height * 0.5f;

            texSelect(&DL, image, 4, 0, 0);
            display_image_at_position(&DL, &xypos, &halfedxy, image->width, image->height, 0, 0, 1, 0xB4, 0, 0, 0xFF, image->level > 0, 0);
            /* CO-OP: the save still records how many players beat it
             * (port_save.c portCoopTicksRecord), but the screen shows one
             * tick, as vanilla (Murk 2026-11-06: "we don't want to see how
             * many players have beaten a level") */
        }
    }

    if (!portCoopActive())
    {   /* BEST TIMES (Murk 2026-11-01): each finished difficulty's best time,
         * after its ticks: mm:ss.cc whenever the hundredths are known (runs
         * from this build on), else mm:ss (port_save.c). Solo only - Co-Op
         * shows no times (Murk 2026-11-06). */
        const s32 mission = mission_folder_setup_entries[briefingpage].mission_num;
        const s32 w = mainfolderimages[IMAGE_CHECK].width;
        s32 drawn = FALSE;

        for (i = 0; i < (presets ? PORT_PRESET_ROW_DLTK + 1 : 3); i++)
        {
            char t[16];

            if (i == DIFFICULTY_007)
            {
                continue;
            }
            if (i >= PORT_PRESET_ROW_LTK)
            {   /* License to Kill / DLTK: their own best time */
                if (!portPresetTimeText(selected_folder_num, mission, i - PORT_PRESET_ROW_LTK + 1, t, (s32) sizeof(t), 1))
                {
                    continue;
                }
            }
            else if (!(i == 0 || unlockedDifficulty >= i)
                || check_if_stage_completed_on_difficulty(briefingpage, i) != 3
                || !portBestTimeTextCs(selected_folder_num, mission, i, t, (s32) sizeof(t), 1))
            {
                continue;
            }
            if (!drawn)
            {
                DL = microcode_constructor(DL);   /* back to text after the tick images */
                drawn = TRUE;
            }
            x = 280 + w / 2 + 6;
            y = portDiffRowY(i, presets);
            DL = frontPrintText(DL, &x, &y, (u8 *) t, ptrFontZurichBoldChars, ptrFontZurichBold, 0xFF,
                                viGetX(), viGetY(), 0, 0);
        }
    }

    DL = frontDrawCursor(DL);

    return DL;
}

//********************************************************************************************************
//007 DIFFICULTY SELECT
//********************************************************************************************************

void init_menu09_007difficultyselect(void)
{
    tab_start_selected = 0;
    tab_next_selected = 0;
    tab_prev_selected = 0;
    tab_prev_highlight = 0;
    tab_next_highlight = 0;
    tab_start_highlight = 0;
    highlight_enemy_reaction = 0;
    highlight_enemy_health = 0;
    highlight_enemy_damage = 0;
    highlight_enemy_accuracy = 0;
    load_walletbond();
}


void update_menu09_007options(void) 
{
    return;
}


void interface_menu09_007options(void)
{
    f32 temp_x;
    s32 temp_y;

    viSetFovY(FOV_Y_F);
    viSetAspect(ASPECT_RATIO_SD);
    viSetZRange(100.0f, 10000.0f);
    viSetUseZBuf(FALSE);
    if (joyGetButtons(PLAYER_1, Z_TRIG|A_BUTTON) == 0)
    {
        tab_prev_highlight = FALSE;
        tab_next_highlight = FALSE;
        tab_start_highlight = FALSE;
        highlight_enemy_reaction = FALSE;
        highlight_enemy_health = FALSE;
        highlight_enemy_damage = FALSE;
        highlight_enemy_accuracy = FALSE;

        if (frontCheckCursorOnPreviousTab())
        {
            tab_prev_highlight = TRUE;
        }
        else if (frontCheckCursorOnNextTab())
        {

            tab_next_highlight = TRUE;
        }
        else if (frontCheckCursorOnStartTab())
        {
            tab_start_highlight = TRUE;
        }
        else
        {
            temp_y = (s32) cursor_v_pos;
            if (temp_y >= 0x107)
            {
                highlight_enemy_reaction = TRUE;
            }
            else if (temp_y >= 0xE6)
            {
                highlight_enemy_accuracy = TRUE;
            }
            else if (temp_y >= 0xC5)
            {
                highlight_enemy_damage = TRUE;
            }
            else if (temp_y >= 0xA4)
            {
                highlight_enemy_health = TRUE;
            }
            else
            {
                tab_next_highlight = TRUE;
            }
        }
    }

    if (joyGetButtonsPressedThisFrame(PLAYER_1, START_BUTTON))
    {
        tab_start_selected = TRUE;
        sndPlaySfx(g_musicSfxBufferPtr, DOOR_METAL_CLOSE2_SFX, NULL);
    }
    else if (joyGetButtonsPressedThisFrame(PLAYER_1, Z_TRIG|A_BUTTON))
    {
        if (tab_next_highlight)
        {
            tab_next_selected = TRUE;
        }
        else if (tab_prev_highlight)
        {
            tab_prev_selected = TRUE;
        }
        else if (tab_start_highlight)
        {
            tab_start_selected = TRUE;
        }
        sndPlaySfx(g_musicSfxBufferPtr, DOOR_METAL_CLOSE2_SFX, NULL);
    }
    else if (joyGetButtonsPressedThisFrame(PLAYER_1, B_BUTTON))
    {
        tab_prev_selected = TRUE;
        sndPlaySfx(g_musicSfxBufferPtr, DOOR_METAL_CLOSE2_SFX, NULL);
    }

    if (joyGetButtons(PLAYER_1, Z_TRIG|A_BUTTON))
    {
        temp_x = (cursor_h_pos - 55.0f) / 300.0f;

        if (temp_x > 1.0f)
        {
            temp_x = 1.0f;
        }

        if (temp_x < 0.0f)
        {
            temp_x = 0.0f;
        }

        if (highlight_enemy_reaction)
        {
            slider_007_mode_reaction = temp_x;
        }
        else if (highlight_enemy_health)
        {
            slider_007_mode_health = (f32) (temp_x * temp_x * 10.0f);
        }
        else if (highlight_enemy_damage)
        {
            slider_007_mode_damage = (f32) (temp_x * temp_x * 10.0f);
        }
        else if (highlight_enemy_accuracy)
        {
            slider_007_mode_accuracy = (f32) (temp_x * temp_x * 10.0f);
        }
    }

    disable_all_switches(walletinst[0]);
    set_item_visibility_in_objinstance(walletinst[0], SW_TABS, 1);
    set_item_visibility_in_objinstance(walletinst[0], SW_PAPER, 1);
    set_item_visibility_in_objinstance(walletinst[0], SW_OHMSS, 1);
    set_item_visibility_in_objinstance(walletinst[0], SW_CLASSIFIED, 1);
    frontUpdateControlStickPosition();

    if (tab_start_selected)
    {
        frontChangeMenu(MENU_RUN_STAGE, TRUE);
        return;
    }

    if (tab_next_selected)
    {
        frontChangeMenu(MENU_BRIEFING, FALSE);
        return;
    }

    if (tab_prev_selected)
    {
        frontChangeMenu(MENU_DIFFICULTY, FALSE);
        set_cursor_pos_difficulty(selected_difficulty);
    }
}


#if !defined(VERSION_EU)
const struct MatchHack_front_rodata_3000 asc_D_80050074 = { "\n" };
#endif

/**
 * Render the 007 Mode options. The slider bars are 300 pixels wide and
 * sit 33 pixels apart vertically.
 */
Gfx *constructor_menu09_007options(Gfx *DL)
{
    u8 *labeltext;
    s32 textx;
    s32 texty;
    struct MatchHack_front_rodata_3000 textbuffer;
    s32 textheight;
    s32 textwidth;
    s32 barwidth;

    DL = viSetFillColor(DL, 0, 0, 0);
    DL = viFillScreen(DL);
#if defined(VERSION_EU)
    DL = viFillScreen(DL);
    DL = viFillScreen(DL);
#endif
    DL = frontSetupMenuBackground(DL);

#if !defined(VERSION_EU)
    textbuffer = asc_D_80050074;
#endif

    DL = microcode_constructor(DL);
    DL = print_current_solo_briefing_stage_name(DL, (char*)&textbuffer);

    labeltext = langGet(getStringID(LTITLE, TITLE_STR_40_SPECOPS)); /* SPECIAL OPTIONS */

    textx = 55;
    texty = 143;

    DL = frontPrintText(DL, &textx, &texty, (s8 *)labeltext, ptrFontZurichBoldChars, ptrFontZurichBold, 0xFF, viGetX(), viGetY(), 0, 0);


    /**
     * ENEMY HEALTH
     */
    labeltext = langGet(getStringID(LTITLE, TITLE_STR_42_HEALTH)); /* Enemy health */

    textx = 57;
    texty = 164;

    // Render the bar background with a black color and an opacity of 50/255.
    DL = microcode_constructor_related_to_menus(DL, 55, 181, 355, 192, 0x00000032);

    barwidth = (sqrtf(slider_007_mode_health / 10.0f)) * 300.0f;

    // Render the filled portion of the bar with a black color and an opacity of 100/255.
    DL = microcode_constructor_related_to_menus(DL, 55, texty + 17, barwidth + 55, texty + 28, 0x00000064);

    if (highlight_enemy_health != 0)
    {
        // Render a black rectangle over the "Enemy health" text to indicate it's highlighted.
        DL = microcode_constructor_related_to_menus(DL, 55, texty - 1, 199, texty + 14, 0x00000032);
    }

    // Render "Enemy health" text.
    DL = frontPrintText(DL, &textx, &texty, (s8 *)labeltext, ptrFontZurichBoldChars, ptrFontZurichBold, 0xFF, viGetX(), viGetY(), 0, 0);

    sprintf((char*)&textbuffer, "%d%%\n", (s32) (slider_007_mode_health * 100.0f));

    textwidth = 0;
    textheight = 0;

    textMeasure(&textheight, &textwidth, (char*)&textbuffer, ptrFontZurichBoldChars, ptrFontZurichBold, 0);

    textx = 285 - textwidth;
    texty = 164;

    // Render enemy health percentage text.
    DL = frontPrintText(DL, &textx, &texty, (s8*)&textbuffer, ptrFontZurichBoldChars, ptrFontZurichBold, 0xFF, viGetX(), viGetY(), 0, 0);


    /**
     * ENEMY DAMAGE
     */
    labeltext = langGet(getStringID(LTITLE, TITLE_STR_43_DAMAGE)); /* Enemy damage */

    textx = 57;
    texty = 197;

    DL = microcode_constructor_related_to_menus(DL, 55, 214, 355, 225, 0x00000032);
    barwidth = (sqrtf(slider_007_mode_damage / 10.0f)) * 300.0f;
    DL = microcode_constructor_related_to_menus(DL, 55, texty + 17, barwidth + 55, texty + 28, 0x00000064);

    if (highlight_enemy_damage != 0)
    {
        DL = microcode_constructor_related_to_menus(DL, 55, texty - 1, 199, texty + 14, 0x00000032);
    }

    DL = frontPrintText(DL, &textx, &texty, (s8*)labeltext, ptrFontZurichBoldChars, ptrFontZurichBold, 0xFF, viGetX(), viGetY(), 0, 0);

    sprintf((char*)&textbuffer, "%d%%\n", (s32) (slider_007_mode_damage * 100.0f));

    textwidth = 0;
    textheight = 0;

    textMeasure(&textheight, &textwidth, (char*)&textbuffer, ptrFontZurichBoldChars, ptrFontZurichBold, 0);

    textx = 285 - textwidth;
    texty = 197;

    // Render enemy damage percentage text.
    DL = frontPrintText(DL, &textx, &texty, (s8*)&textbuffer, ptrFontZurichBoldChars, ptrFontZurichBold, 0xFF, viGetX(), viGetY(), 0, 0);


    /**
     * ENEMY ACCURACY
     */
    labeltext = langGet(getStringID(LTITLE, TITLE_STR_44_ACCURACY)); /* Enemy accuracy */

    textx = 57;
    texty = 230;

    DL = microcode_constructor_related_to_menus(DL, 55, 247, 355, 258, 0x00000032);
    barwidth = (sqrtf(slider_007_mode_accuracy / 10.0f)) * 300.0f;
    DL = microcode_constructor_related_to_menus(DL, 55, texty + 17, barwidth + 55, texty + 28, 0x00000064);

    if (highlight_enemy_accuracy != 0)
    {
        DL = microcode_constructor_related_to_menus(DL, 55, texty - 1, 199, texty + 14, 0x00000032);
    }

    DL = frontPrintText(DL, &textx, &texty, (s8*)labeltext, ptrFontZurichBoldChars, ptrFontZurichBold, 0xFF, viGetX(), viGetY(), 0, 0);

    sprintf((char*)&textbuffer, "%d%%\n", (s32) (slider_007_mode_accuracy * 10.0f));

    textwidth = 0;
    textheight = 0;

    textMeasure(&textheight, &textwidth, (char*)&textbuffer, ptrFontZurichBoldChars, ptrFontZurichBold, 0);

    textx = 285 - textwidth;
    texty = 230;

    // Render enemy accuracy percentage text.
    DL = frontPrintText(DL, &textx, &texty, (s8*)&textbuffer, ptrFontZurichBoldChars, ptrFontZurichBold, 0xFF, viGetX(), viGetY(), 0, 0);


    /**
     * ENEMY REACTION
     */
    labeltext = langGet(getStringID(LTITLE, TITLE_STR_41_REACTION)); /* Enemy reaction speed */

    textx = 57;
    texty = 263;

    DL = microcode_constructor_related_to_menus(DL, 55, 280, 355, 291, 0x00000032);
    DL = microcode_constructor_related_to_menus(DL, 55, texty + 17, (s32) (slider_007_mode_reaction * 300.0f * 1) + 55, texty + 28, 0x00000064);

    if (highlight_enemy_reaction != 0)
    {
        DL = microcode_constructor_related_to_menus(DL, 55, texty - 1, 199, texty + 14, 0x00000032);
    }

    DL = frontPrintText(DL, &textx, &texty, (s8*)labeltext, ptrFontZurichBoldChars, ptrFontZurichBold, 0xFF, viGetX(), viGetY(), 0, 0);

    sprintf((char*)&textbuffer, "%d%%\n", (s32) (slider_007_mode_reaction * 100.0f));

    textwidth = 0;
    textheight = 0;

    textMeasure(&textheight, &textwidth, (char*)&textbuffer, ptrFontZurichBoldChars, ptrFontZurichBold, 0);

    textx = 285 - textwidth;
    texty = 263;

    // Render enemy reaction speed percentage text.
    DL = frontPrintText(DL, &textx, &texty, (s8*)&textbuffer, ptrFontZurichBoldChars, ptrFontZurichBold, 0xFF, viGetX(), viGetY(), 0, 0);

    DL = frontAddStartTabText(DL);
    DL = frontAddPreviousTabText(DL);
    DL = frontAddNextTabText(DL);
    DL = frontDrawCursor(DL);

    return DL;
}


u32 get_player_control_style(s32 playernum)
{
  return controlstyle_player[playernum];
}


/* THE SCENARIO'S ARENAS (Murk 2026-12-13: "grey out all maps that don't support game modes when
 * the game mode is selected ... make it unselectable and if it gets rolled in the random map
 * rotation, just keep rolling"): an arena whose setup lacks the scenario's objects (game_modes.c
 * portModeStageOk) is closed like a locked one - dark on the grid, its name gray, never lit,
 * never in Random's order. A group's frame stays open while any of its arenas is. */
static s32 portMpRowModeOk(s32 row);
static s32 portMpStageTableOpen(s32 stage);
extern s32 portModeStageOk(s32 stage, s32 scen);   /* game_modes.c */

s32 check_if_mp_stage_unlocked(s32 stage)
{
    return portMpStageTableOpen(stage) && portMpRowModeOk(stage);
}

static s32 portMpStageTableOpen(s32 stage)
{
    s32 players;
    if (!multi_stage_setups[stage].min_player && !(stage == 0 && multi_stage_setups[stage].stage_id < 0))
    {   /* (PORT: the Random row is always open - Tournament Edition's has no player count) */
        return FALSE;
    }
    /* PORT, hard-coded: every MP arena the table lists is open for any player
     * count, regardless of save progress, since a PC can draw four views of
     * anything. The table itself (max_player) is untouched, and four players on
     * a two-player arena is safe because the spawn picker is bounded by pad
     * count, not player count. */
    return TRUE;
    players=get_selected_num_players();
    if (multi_stage_setups[stage].max_player < players)
    {
        return FALSE;
    }
    if (multi_stage_setups[stage].unlock_after == -1)
    {
        return TRUE;
    }
    if ( fileIsStageUnlockedAtDifficulty(selected_folder_num, multi_stage_setups[stage].unlock_after, DIFFICULTY_AGENT))
    {
        return TRUE;
    }
    return FALSE;
}


void select_game_length(void)
{
    if (scenario != SCENARIO_TLD)
    {
        game_length = (s32) ((s32) (game_length + 1) % 7);
        return;
    }
    game_length = (s32) ((s32) (game_length + 1) % 4);
}


void copy_aim_settings_to_playerdata(void)
{
    s32 i;
    struct player_data * p;

    {   /* PORT: Rare's four-way "Aim" row is two midas.ini keys now
         * (mp_sight_on_screen, mp_auto_aim, set on the Multiplayer Options
         * sheet). It is derived here, where a match start reads it (lv.c), so
         * it can never disagree with the ini. */

        aim_sight_adjustment = portMpSightAdjust() & 3;
    }
    for (i = 0; i < MAX_PLAYER_COUNT; i++)
    {
        p = &g_playerPlayerData[i];
        p->autoaim = mp_sight_adjust_table[aim_sight_adjustment].autoaim;
        p->sight   = mp_sight_adjust_table[aim_sight_adjustment].sight;
        {   /* mp_auto_aim 0 forces auto-aim off for everyone (the table above already says so);
             * 1 uses each player's own Player Options Auto-Aim, else the global option. */

            if (aim_sight_adjustment & 2)
            {
                const s32 slot = portPlayerSettingsSlot(i);

                p->autoaim = (slot >= 0) ? (portPlayerAutoAim(slot) != 0) : 0;
            }
        }
    }
}


void advance_aim_settings_selection(void)
{
    aim_sight_adjustment = (s32) ((s32) (aim_sight_adjustment + 1) % 4);
    copy_aim_settings_to_playerdata();
}


void unlock_all_mp_chars(void) {
    num_chars_selectable_mp = portMpCharCount();
}

/* Port names for characters that share Rare's name (NULL = Rare's name).
 * They name the STOCK rows: a row this cart changed shows the cart's own
 * text (portMpCharIsStock). */
static const char *const port_mp_char_names[PORT_MP_CHAR_COUNT] = {
    [2]  = "Trevelyan (Janus)\n",
    [14] = "Scientist (M)\n",       [15] = "Scientist (F)\n",
    [21] = "Civilian (F)\n",        [22] = "Civilian (M) 1\n",
    [23] = "Civilian (M) 2\n",      [24] = "Civilian (M) 3\n",
    [25] = "Siberian Guard 1\n",    [27] = "Siberian Guard 2\n",
    [31] = "Moonraker Elite (M)\n", [32] = "Moonraker Elite (F)\n",
    [64] = "Bond (Boiler Suit)\n",  [65] = "Bond (Formal)\n",
    [66] = "Bond (Jungle)\n",       [67] = "Bond (Parka)\n",
    [68] = "Trevelyan (006)\n",     [69] = "Natalya (Jungle)\n",
};

/* The order the character pickers show on the STOCK table, as mp_chr_setup
 * indices. The cast's other outfits are stored at 64..69 so saved character
 * numbers keep their meaning; here they sit after the character they belong
 * to. The pickers' cursors (mp_char_cur / prev_select_player) are positions
 * in this list, and player_char stays a character number. */
static const u8 port_mp_char_order_stock[PORT_MP_CHAR_COUNT] = {
    0, 64, 65, 66, 67,   /* Bond, then his other outfits */
    1, 69,               /* Natalya, then her jungle fatigues */
    2, 68,               /* Trevelyan (Janus), then 006 */
    3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18,
    19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 34,
    35, 36, 37, 38, 39, 40, 41, 42, 43, 44, 45, 46, 47, 48, 49, 50,
    51, 52, 53, 54, 55, 56, 57, 58, 59, 60, 61, 62, 63,
};

/* ==== A CART WITH ITS OWN CHARACTER TABLE ==================================
 * (docs/port/mod-table-indexes.md Round 9)
 *
 * Everything above is keyed by ROW NUMBER and written for Rare's table: the
 * six outfit rows at 64..69 hold Rare's body / head record numbers, the names
 * rename rows 2, 14, 15..., the order hangs the outfits off rows 0, 1 and 2.
 * A cart is free to rewrite the table. Tournament Edition's has 74 rows in
 * its own order (Bond's five outfits first, both Natalyas, both Trevelyans,
 * then the cast) over a renumbered record table - the port showed its row 2,
 * "Bond (Covert)", as "Trevelyan (Janus)", offered "Bond (Boiler Suit)" built
 * from whatever TE keeps in Rare's record slots, and never reached its last
 * ten characters.
 *
 * So, per cart (romdata_tables.c calls these around its serve; a soft reset
 * puts every static here back first, softreset.c):
 *  - the cart's rows are the table, ALL of them (portMpCharsAfterServe's
 *    `rows`: 64, or as far as the cart's table goes on);
 *  - a row is "stock" only while its text, body and head are the compiled
 *    ones - the port's name, the watch's short label and the female-height
 *    fix apply to stock rows only;
 *  - the port's outfits exist only where they mean what they say: a 64-row
 *    table whose rows 0, 1, 2 are stock (their owners) and whose record table
 *    still has Rare's files in the slots the outfits name. Else the count is
 *    the cart's and the picker runs its rows in its order.
 * Stock passes every test: 70 characters, the order above, nothing changed. */
static struct MP_selectable_chars port_mp_chr_stock[PORT_MP_CHAR_COUNT];   /* the compiled table */
static const char *port_mp_outfit_files[PORT_MP_CHAR_COUNT - PORT_MP_CHAR_STOCK][2];   /* the outfits' compiled body / head files */
static s32 port_mp_chr_stock_kept;                        /* 0 = nothing served yet: the table IS the compiled one */
static s32 port_mp_char_count = PORT_MP_CHAR_COUNT;       /* characters on this cart */
static s32 port_mp_char_outfits = TRUE;                   /* the port's rows 64..69 are in play */

/** romdata_tables.c, before it writes a cart's rows: the table is the
 * compiled one here (boot, or a soft reset just put it back). */
void portMpCharsBeforeServe(void)
{
    s32 k;

    memcpy(port_mp_chr_stock, mp_chr_setup, sizeof(port_mp_chr_stock));
    for (k = 0; k < PORT_MP_CHAR_COUNT - PORT_MP_CHAR_STOCK; k++)
    {
        const struct MP_selectable_chars *o = &port_mp_chr_stock[PORT_MP_CHAR_STOCK + k];

        port_mp_outfit_files[k][0] = c_item_entries[o->body].filename;
        port_mp_outfit_files[k][1] = c_item_entries[o->head].filename;
    }
    port_mp_chr_stock_kept = TRUE;
}

/** 1 = row `c` is still the row the port's own name, short label or data fix
 * was written for: Rare's row with its text, body and head unchanged, or one
 * of the port's outfits while they are in play. */
s32 portMpCharIsStock(s32 c)
{
    if (c < 0 || c >= PORT_MP_CHAR_COUNT)
    {
        return FALSE;
    }
    if (!port_mp_chr_stock_kept)
    {
        return TRUE;
    }
    if (c >= PORT_MP_CHAR_STOCK)
    {
        return port_mp_char_outfits;
    }
    return mp_chr_setup[c].text_preset == port_mp_chr_stock[c].text_preset
        && mp_chr_setup[c].body == port_mp_chr_stock[c].body
        && mp_chr_setup[c].head == port_mp_chr_stock[c].head;
}

/** romdata_tables.c, after the cart's table is in mp_chr_setup: `rows` is how
 * many rows it holds (Rare's 64, or more read on from the cart). Decides
 * whether the port's outfits are in play and what the pickers show. */
void portMpCharsAfterServe(s32 rows)
{
    const s32 records = portChrRecordCount();
    const char *why = "";
    s32 outfits, k, changed = 0;

    if (rows < PORT_MP_CHAR_STOCK)
    {
        rows = PORT_MP_CHAR_STOCK;
    }
    if (rows > PORT_MP_CHAR_CAP)
    {
        rows = PORT_MP_CHAR_CAP;
    }
    for (k = 0; k < PORT_MP_CHAR_STOCK; k++)
    {
        changed += !portMpCharIsStock(k);
    }
    outfits = port_mp_chr_stock_kept;
    if (rows != PORT_MP_CHAR_STOCK)
    {
        outfits = FALSE;
        why = "the cart has rows of its own where they sit";
    }
    else if (!portMpCharIsStock(0) || !portMpCharIsStock(1) || !portMpCharIsStock(2))
    {
        outfits = FALSE;
        why = "rows 0-2, the characters they belong to, are not Rare's Bond, Natalya and Trevelyan";
    }
    for (k = 0; outfits && k < PORT_MP_CHAR_COUNT - PORT_MP_CHAR_STOCK; k++)
    {
        const struct MP_selectable_chars *o = &port_mp_chr_stock[PORT_MP_CHAR_STOCK + k];
        const char *body = (o->body < records) ? c_item_entries[o->body].filename : NULL;
        const char *head = (o->head < records) ? c_item_entries[o->head].filename : NULL;

        if (body == NULL || head == NULL || port_mp_outfit_files[k][0] == NULL || port_mp_outfit_files[k][1] == NULL
            || strcmp(body, port_mp_outfit_files[k][0]) != 0 || strcmp(head, port_mp_outfit_files[k][1]) != 0)
        {
            outfits = FALSE;
            why = "the records they name hold other files on this cart";
        }
    }
    port_mp_char_outfits = outfits;
    port_mp_char_count = outfits ? PORT_MP_CHAR_COUNT : rows;
    num_chars_selectable_mp = port_mp_char_count;
    if (!outfits || changed != 0 || getenv("GE_MPCHARDBG") != NULL)   /* stock says nothing unless asked */
    {
        portConLogf("ge: mpchars: this cart's character table: %d rows, %d of Rare's 64 changed; the port's six outfits %s%s; %d characters\n",
                    rows, changed, outfits ? "kept (their owners and files are Rare's)" : "stand down - ", why,
                    port_mp_char_count);
    }
}

/** The multiplayer character's menu name, with "\n". */

char *portMpCharName(s32 c)
{
    if (c < 0 || c >= port_mp_char_count)
    {
        c = 0;
    }
    return (c < PORT_MP_CHAR_COUNT && port_mp_char_names[c] != NULL && portMpCharIsStock(c))
               ? (char *) port_mp_char_names[c]
               : (char *) langGet(mp_chr_setup[c].text_preset);
}

/** How many multiplayer characters this cart has: a character number is
 * valid from 0 to this - 1 (stock: 70, Rare's 64 and the port's outfits). */
s32 portMpCharCount(void)
{
    return port_mp_char_count;
}

/** GE_MPCHARDBG=1 (harness_launch.c, once the menus are up): the picker as
 * this cart has it - position, row, name, body and head files, eye height. */
void portMpCharsDump(void)
{
    s32 pos;

    portConLogf("ge: mpchars: %d characters, the port's outfits %s\n", port_mp_char_count, port_mp_char_outfits ? "in play" : "not in play");
    for (pos = 0; pos < port_mp_char_count; pos++)
    {
        const s32 c = portMpCharAt(pos);
        const struct MP_selectable_chars *r = &mp_chr_setup[c];
        const s32 records = portChrRecordCount();
        const char *name = portMpCharName(c);

        portConLogf("ge: mpchars: pos %2d row %2d %-24.*s body %3d %-20s head %3d %-20s pov %.3f%s\n", pos, c,
                    (int) strcspn(name != NULL ? name : "", "\n"), name != NULL ? name : "", r->body,
                    (r->body < records && c_item_entries[r->body].filename != NULL) ? c_item_entries[r->body].filename : "?",
                    r->head, (r->head < records && c_item_entries[r->head].filename != NULL) ? c_item_entries[r->head].filename : "?",
                    r->pov, portMpCharIsStock(c) ? "" : "  (the cart's own row)");
    }
}

/** The character shown at picker position `pos`: the stock order with the
 * port's outfits in it, else the cart's rows in the cart's order. */
s32 portMpCharAt(s32 pos)
{
    if (pos < 0 || pos >= port_mp_char_count)
    {
        return pos;
    }
    return port_mp_char_outfits ? port_mp_char_order_stock[pos] : pos;
}

/** The picker position of character `c`. */
s32 portMpCharPos(s32 c)
{
    s32 pos;

    for (pos = 0; pos < port_mp_char_count; pos++)
    {
        if (portMpCharAt(pos) == c)
        {
            return pos;
        }
    }
    return c;
}


s32 get_selected_num_players(void)
{
    if (gamemode == GAMEMODE_MULTI)
    {
        return selected_num_players;
    }
    return 1;
}

/* ---- A HEAD OF THE PLAYER'S OWN (Murk 2026-12-09) ---------------------------
 * "can we implement pressing UP on the character select to change the head?
 * With changing the body / character changing the head to that character's
 * default?" - Wreck's Tournament Edition 1.05 gave the named characters heads
 * of their own, so a head can go on another body.
 *
 * A head is named by its CHARACTER RECORD (c_item_entries: Karl 0x2A ... Bond 3
 * 0x4C, Tournament Edition's Brosnan 0x4E and Boris 0x50 ... Dalton 0x5F - every
 * machine in a match is on one cart), stored + 1 so 0 is "the character's own".
 * PROTO 110 (a tester 2026-12-18: "some heads are also missing, such as one of the
 * Joes"): it was the character ROW that owned the head, so a head no row wears
 * (Joe 1, Bond 1-3) could not be picked; picks written before (an old profile_head,
 * a 100-109 recording) are read through portMpHeadFromRowPick. It belongs to one
 * character: player_head_for[]
 * remembers which, so ANY write of player_char[] to another row (a profile
 * load, the online row's step, a manifest) drops it without being told.
 * A body that carries its own head (hasHead) takes none.
 *
 * SUNGLASSES (Murk 2026-12-09: "pressing UP again on the head row to turn them
 * on or off") ride in the same value: bit 7 (MPHEAD_SHADES) over the row + 1 in
 * bits 0-6, so every path the head pick takes (profile-less storage, the
 * settings, SVC_SEAT, the manifest, a recording, Swop'n'Pop) carries them with no
 * layout change. They are the head model's switch parts (makeonebody's
 * `sunglasses`): a head modeled without them shows nothing. */
#define MPHEAD_SHADES 0x80
#define MPHEAD_ROW(h) ((h) & 0x7F)
static s32 player_headp1[MAX_PLAYER_COUNT];
static s32 player_head_for[MAX_PLAYER_COUNT];

/** this row's body takes a separate head (its "head" record really is one) */
static s32 mpRowTakesHead(s32 row)
{
    s32 body;

    if (row < 0 || row >= portMpCharCount())
    {
        return 0;
    }
    body = mp_chr_setup[row].body;
    /* a record past the table: not known here - the model build decides (makeonebody) */
    if (body < 0 || body >= portChrRecordCount())
    {
        return 1;
    }
    return c_item_entries[body].hasHead == 0;
}

/** record `rec` of the cart (NULL = not one) */
static const struct ChrModelFileRecord *mpRowCartRec(s32 rec)
{
    return (rec >= 0 && rec < 0x7F && rec < portChrRecordCount()) ? &c_item_entries[rec] : NULL;
}


/* THE HEADS ON OFFER (2026-12-18): Rare's heads, records 0x2A-0x4C, on every cart (a record
 * there is a head when its model carries one: hasHead), and every head a selectable character
 * row wears (a mod's own). The records past 0x4C are not asked blind: Rare's 0x4D-0x4F are
 * bodies (Bond's Parka, Tuxedo, Natalya's fatigues). set[r] = 1: record r is offered. */
#define MPHEAD_RARE_FIRST 0x2A
#define MPHEAD_RARE_LAST  0x4C
#define MPHEAD_RECS       0x7F   /* a record + 1 fits bits 0-6 */
static void mpHeadSet(u8 *set)
{
    const s32 count = portMpCharCount();
    const s32 n = (num_chars_selectable_mp > 0 && num_chars_selectable_mp < count) ? num_chars_selectable_mp : count;
    s32 r;

    memset(set, 0, MPHEAD_RECS);
    for (r = MPHEAD_RARE_FIRST; r <= MPHEAD_RARE_LAST; r++)
    {
        const struct ChrModelFileRecord *rec = mpRowCartRec(r);

        set[r] = (rec != NULL && rec->header != NULL && rec->hasHead) ? 1 : 0;
    }
    for (r = 0; r < n; r++)
    {
        const s32 row = portMpCharAt(r);
        const s32 h = (row >= 0 && row < count) ? (s32) mp_chr_setup[row].head : -1;

        if (h >= 0 && h < MPHEAD_RECS && mpRowTakesHead(row))
        {
            set[h] = 1;
        }
    }
}

/** record `rec` is a head the picker offers on this cart */
static s32 mpHeadOffered(s32 rec)
{
    u8 set[MPHEAD_RECS];

    if (rec < 0 || rec >= MPHEAD_RECS)
    {
        return 0;
    }
    mpHeadSet(set);
    return set[rec];
}

/* THE HEADS' NAMES: by record. Rare's 0x2A-0x4C are every cart's; any other head takes the name
 * of a row that wears it. */
static const char *const kMpHeadName[MPHEAD_RARE_LAST + 1 - MPHEAD_RARE_FIRST] = {
    "Karl", "Alan", "Pete", "Martin", "Mark", "Duncan", "Shaun", "Dwayne", "B", "Dave", "Grant", "Des",       /* 2A-35 */
    "Chris", "Lee", "Neil", "Jim", "Robin", "Steve H", "Balaclava", "Biker", "Graeme", "Steve E", "Joel",     /* 36-40 */
    "Scott", "Joe 1", "Ken", "Joe 2", "Mishkin", "Sally", "Marion", "Mandy", "Vivien",                       /* 41-49 */
    "Bond 1", "Bond 2", "Bond 3 [Fatigued]",                                                      /* 4A-4C */
};


/** the head's name for the carousel's line (no newline) */
static const char *mpHeadName(s32 rec)
{
    static char buf[40];
    const s32 count = portMpCharCount();
    const char *nm = NULL;
    s32 r;

    if (rec >= MPHEAD_RARE_FIRST && rec <= MPHEAD_RARE_LAST)
    {
        nm = kMpHeadName[rec - MPHEAD_RARE_FIRST];
    }
    for (r = 0; nm == NULL && r < count; r++)
    {
        if ((s32) mp_chr_setup[r].head == rec && portMpCharName(r) != NULL)
        {
            nm = portMpCharName(r);
        }
    }
    if (nm == NULL)
    {
        snprintf(buf, sizeof(buf), "Head %02X", (unsigned) rec);
        return buf;
    }
    snprintf(buf, sizeof(buf), "%.*s", (int) strcspn(nm, "\n"), nm);
    return buf;
}

/** a head pick written before PROTO 110 - the owning ROW + 1, | MPHEAD_SHADES - as the record's
 * (an old [net] profile_head, a 100-109 recording's manifest and seat records) */
s32 portMpHeadFromRowPick(s32 v)
{
    const s32 row = MPHEAD_ROW(v) - 1;

    if (v <= 0 || v > 0xFF)
    {
        return 0;
    }
    if (row < 0 || row >= portMpCharCount() || (s32) mp_chr_setup[row].head + 1 >= MPHEAD_SHADES)
    {
        return v & MPHEAD_SHADES;
    }
    return ((s32) mp_chr_setup[row].head + 1) | (v & MPHEAD_SHADES);
}

/** player's head pick: 0 = the character's own, else the head's record + 1 */

s32 portMpHeadP1(s32 player)
{
    s32 h;

    if (player < 0 || player >= MAX_PLAYER_COUNT)
    {
        return 0;
    }
    h = player_headp1[player];
    if (h <= 0 || player_char[player] < 0 || player_head_for[player] != player_char[player]
        || !mpRowTakesHead(player_char[player]))
    {
        return 0;
    }
    if (MPHEAD_ROW(h) > 0 && !mpHeadOffered(MPHEAD_ROW(h) - 1))
    {
        return h & MPHEAD_SHADES;   /* not a head on this cart: its own, the sunglasses kept */
    }
    return h;   /* the record + 1 (0 = its own), | MPHEAD_SHADES */
}

/** 1 = player's head wears its sunglasses (the model build's argument; MP only) */
s32 portMpSunglasses(s32 player)
{
    return (portMpHeadP1(player) & MPHEAD_SHADES) != 0;
}

/** ...set, for the character the player has NOW (call after player_char[] is written) */
void portMpHeadP1Set(s32 player, s32 headp1)
{
    if (player < 0 || player >= MAX_PLAYER_COUNT)
    {
        return;
    }
    player_headp1[player] = (headp1 > 0 && headp1 <= 0xFF) ? headp1 : 0;   /* checked where it is read (portMpHeadP1) */
    player_head_for[player] = player_char[player];
}

/** The next head for character `chr` from pick `headp1`, in the picker's order
 * (dir +1 / -1): the character's own, then every other head on offer by record
 * (Karl 0x2A ... Dalton 0x5F: a tester's list), then round to its own again. */
s32 portMpHeadStep(s32 chr, s32 headp1, s32 dir)
{
    u8 set[MPHEAD_RECS];
    s32 own;
    s32 cur = (MPHEAD_ROW(headp1) > 0) ? MPHEAD_ROW(headp1) - 1 : -1;
    s32 k;

    if (chr < 0 || chr >= portMpCharCount() || !mpRowTakesHead(chr))
    {
        return 0;
    }
    own = mp_chr_setup[chr].head;
    mpHeadSet(set);
    for (k = 0; k <= MPHEAD_RECS; k++)
    {
        cur += (dir < 0) ? -1 : 1;
        if (cur < -1)
        {
            cur = MPHEAD_RECS - 1;
        }
        if (cur < 0 || cur >= MPHEAD_RECS)
        {
            return 0;   /* round to the character's own */
        }
        if (set[cur] && cur != own)
        {
            return cur + 1;
        }
    }
    return 0;
}

/* THE CAROUSELS' HEAD (the MP setup's, a player panel's, the online PROFILE's -
 * all three run on mp_char_cur_select_player[]): the pick under way for the
 * character in the middle. Sliding to another character drops it. */
static s32 sMpSelHeadP1[MAX_PLAYER_COUNT];
static s32 sMpSelShades[MAX_PLAYER_COUNT];      /* ...and its sunglasses (UP on the head row) */
static s32 sMpSelHeadPos[MAX_PLAYER_COUNT];
static s32 sMpSelHeadStick[MAX_PLAYER_COUNT];   /* the stick's up / down steps once per push */
static s32 sMpSelRow[MAX_PLAYER_COUNT];         /* the cursor: 0 = the characters, 1 = the head row above them */
static s32 sMpSelHeadRepeat[MAX_PLAYER_COUNT];  /* the head row's held-stick repeat, in fields (0 = not held) */

/** the carousel opened for player i (mp_char_cur_select_player[i] is set) */
void portMpSelHeadOpen(s32 i)
{
    if (i < 0 || i >= MAX_PLAYER_COUNT)
    {
        return;
    }
    sMpSelHeadPos[i] = mp_char_cur_select_player[i];
    sMpSelHeadP1[i] = (portMpCharAt(mp_char_cur_select_player[i]) == player_char[i]) ? portMpHeadP1(i) : 0;
    sMpSelShades[i] = (sMpSelHeadP1[i] & MPHEAD_SHADES) != 0;
    sMpSelHeadP1[i] = MPHEAD_ROW(sMpSelHeadP1[i]);
    sMpSelHeadStick[i] = 1;   /* a stick still pushed from the row before must recentre */
    sMpSelRow[i] = 0;
    sMpSelHeadRepeat[i] = 0;
}

/** the head pick for the character player i's carousel shows now */
s32 portMpSelHead(s32 i)
{
    if (i < 0 || i >= MAX_PLAYER_COUNT)
    {
        return 0;
    }
    if (sMpSelHeadPos[i] != mp_char_cur_select_player[i])
    {   /* another character: its own head */
        sMpSelHeadPos[i] = mp_char_cur_select_player[i];
        sMpSelHeadP1[i] = 0;
        sMpSelShades[i] = 0;
    }
    return sMpSelHeadP1[i];
}

/** ...and whether it wears its sunglasses */
s32 portMpSelShades(s32 i)
{
    (void) portMpSelHead(i);
    return i >= 0 && i < MAX_PLAYER_COUNT && sMpSelShades[i];
}

/** player i's character can wear another head, and the carousel is still open:
 * the head row shows above the characters (and takes the title's place) */
s32 portMpSelHeadRowOn(s32 i)
{
    if (i < 0 || i >= MAX_PLAYER_COUNT || player_has_selected_char[i] || size_mp_select_image_player[i] != 0)
    {
        return 0;
    }
    return portMpHeadStep(portMpCharAt(mp_char_cur_select_player[i]), 0, 1) != 0;
}

/** 1 = player i's cursor is on the head row */
s32 portMpSelHeadFocus(s32 i)
{
    return i >= 0 && i < MAX_PLAYER_COUNT && sMpSelRow[i] != 0 && portMpSelHeadRowOn(i);
}

/** A carousel's tick, while player i has not confirmed (Murk 2026-12-09: "pressing
 * up should scroll above the character row and allow the head like a carousel").
 * On the character row UP moves the cursor to the head row; there left / right
 * scroll the heads, DOWN goes back. 1 = the head row took this tick's left /
 * right (the caller's own chain is skipped); A and B always reach the caller,
 * so A confirms the character and the head from either row. */
s32 portMpSelHeadInput(s32 i)
{
    const s32 chr = portMpCharAt(mp_char_cur_select_player[i]);
    const s32 was = portMpSelHead(i);
    const s32 sy = joyGetStickY(i);
    const s32 sx = joyGetStickX(i);
    s32 ud = 0;
    s32 lr = 0;

    if (joyGetButtonsPressedThisFrame(i, U_JPAD | U_CBUTTONS))
    {
        ud = 1;
    }
    else if (joyGetButtonsPressedThisFrame(i, D_JPAD | D_CBUTTONS))
    {
        ud = -1;
    }
    if (sy > -0x20 && sy < 0x20)
    {
        sMpSelHeadStick[i] = 0;
    }
    else if (!sMpSelHeadStick[i] && (sy < -0x2D || sy >= 0x2E))
    {
        sMpSelHeadStick[i] = 1;
        if (ud == 0)
        {
            ud = (sy > 0) ? 1 : -1;
        }
    }
    if (!portMpSelHeadRowOn(i))
    {   /* this character takes no other head: there is no row to go to */
        sMpSelRow[i] = 0;
        return 0;
    }
    if (sMpSelRow[i] == 0)
    {
        if (ud > 0)
        {
            sMpSelRow[i] = 1;
            sMpSelHeadRepeat[i] = 0;
            sndPlaySfx((struct ALBankAlt_s *) g_musicSfxBufferPtr, OPTION_CLICK2_SFX, NULL);
            return 1;
        }
        return 0;
    }
    /* on the head row */
    if (ud > 0)
    {   /* UP again: the sunglasses, on / off */
        sMpSelShades[i] = !sMpSelShades[i];
        sndPlaySfx((struct ALBankAlt_s *) g_musicSfxBufferPtr, OPTION_CLICK2_SFX, NULL);
        return 1;
    }
    if (ud < 0)
    {
        sMpSelRow[i] = 0;
        sndPlaySfx((struct ALBankAlt_s *) g_musicSfxBufferPtr, OPTION_CLICK2_SFX, NULL);
        return 1;
    }
    if (joyGetButtonsPressedThisFrame(i, A_BUTTON | Z_TRIG | START_BUTTON | B_BUTTON))
    {
        return 0;   /* the caller's: confirm / back out */
    }
    if (joyGetButtonsPressedThisFrame(i, L_JPAD | L_CBUTTONS))
    {
        lr = -1;
    }
    else if (joyGetButtonsPressedThisFrame(i, R_JPAD | R_CBUTTONS))
    {
        lr = 1;
    }
    if (sx > -0x20 && sx < 0x20)
    {
        sMpSelHeadRepeat[i] = 0;
    }
    else if (sx < -0x2D || sx >= 0x2E)
    {   /* held: a step at once, the next after 16 fields, then every 8 */
        if (sMpSelHeadRepeat[i] <= 0)
        {
            if (lr == 0)
            {
                lr = (sx < 0) ? -1 : 1;
            }
            sMpSelHeadRepeat[i] = (sMpSelHeadRepeat[i] == 0) ? 16 : 8;
        }
        else
        {
            sMpSelHeadRepeat[i] -= (g_ClockTimer > 0) ? g_ClockTimer : 0;
            if (sMpSelHeadRepeat[i] == 0)
            {
                sMpSelHeadRepeat[i] = -1;   /* due on the next tick (0 means "not held") */
            }
        }
    }
    if (lr != 0)
    {
        sMpSelHeadP1[i] = portMpHeadStep(chr, was, lr);
        if (sMpSelHeadP1[i] != was)
        {
            sndPlaySfx((struct ALBankAlt_s *) g_musicSfxBufferPtr, OPTION_CLICK2_SFX, NULL);
        }
    }
    return 1;
}

/* THE HEAD ROW: the faces of the heads on offer, the pick in the middle, two each
 * side - small crops of the owning characters' photos (the top tile and half of
 * the bottom one). Dim while the cursor is on the characters, lit with a bar
 * under the pick while it is here. Geometry and matrices as
 * frontRenderCharacterPortrait's (y runs up; the photos are stored bottom-up). */
#define MPSEL_HEAD_TW     15   /* a tile's width, height on the 440x330 canvas (the big portrait's are 35, 42) */
#define MPSEL_HEAD_TH     18
#define MPSEL_HEAD_PITCH  36
#define MPSEL_HEAD_SIDE   2

static Gfx *mpCharPictureDraw(Gfx *DL, s32 row, s32 xl, s32 xr, s32 yb, s32 yt, f32 v0, f32 v1, s32 shade, s32 alpha,
                              s32 fadel, s32 fader);

static Gfx *mpSelHeadFace(Gfx *DL, s32 cx, s32 cy, s32 row, s32 shade, s32 alpha)
{
    Vertex *v;
    struct sImageTableEntry *simage = &mpcharselimages[portMpCharPhoto(row) * 4];
    const s32 ybot = (0x14A - cy) - (MPSEL_HEAD_TH * 3) / 4;   /* the crop is 1.5 tiles tall, centred on cy */
    const s32 ymid = ybot + MPSEL_HEAD_TH / 2;
    const s32 ytop = ymid + MPSEL_HEAD_TH;
    const s32 ys[4] = { ybot, ymid, ymid, ytop };
    const s32 ts[4] = { 0x800, 0x1000, 0, 0x1000 };   /* the bottom tile's upper half, then the top tile whole */
    s32 i, j, n = 0;

    {   /* a character picture: the same crop of it, the top 3/4 (Murk 2026-12-18) */
        Gfx *pic = mpCharPictureDraw(DL, row, cx - MPSEL_HEAD_TW, cx + MPSEL_HEAD_TW, ybot, ytop, 0.25f, 1.0f, shade, alpha, 0, 0);

        if (pic != NULL)
        {
            return pic;
        }
    }
    v = dynAllocateVertices(16);
    for (i = 0; i < 4; i++)
    {
        for (j = 0; j < 4; j++)
        {
            const s32 col = (j >= 2) ? j - 1 : j;

            v[n].coord.AsArray[0] = (col - 1) * MPSEL_HEAD_TW + cx;
            v[n].coord.AsArray[1] = ys[i];
            v[n].coord.AsArray[2] = -5;
            v[n].index = 0;
            v[n].s = (j & 1) ? 0x1000 : 0;
            v[n].t = ts[i];
            v[n].r = v[n].g = v[n].b = shade;
            v[n].a = alpha;
            n++;
        }
    }
    gSPVertex(DL++, v, 16, 0);
    texSelect(&DL, simage + 2, 2, 0, 2);
    gSP1Triangle(DL++, 0, 1, 4, 0);
    gSP1Triangle(DL++, 4, 1, 5, 0);
    texSelect(&DL, simage + 3, 2, 0, 2);
    gSP1Triangle(DL++, 2, 3, 6, 0);
    gSP1Triangle(DL++, 6, 3, 7, 0);
    texSelect(&DL, simage + 0, 2, 0, 2);
    gSP1Triangle(DL++, 8, 9, 12, 0);
    gSP1Triangle(DL++, 12, 9, 13, 0);
    texSelect(&DL, simage + 1, 2, 0, 2);
    gSP1Triangle(DL++, 10, 11, 14, 0);
    gSP1Triangle(DL++, 14, 11, 15, 0);
    return DL;
}

/* HEAD PICTURES (Murk 2026-12-17): Data/Textures/Base/Heads/<name>.png (port_textures.c
 * portTexHeadPicture) shows instead of the crop of a portrait. By record (2026-12-18): Rare's
 * heads have their files (kMpHeadPic: Russian Soldier wears Mark's head, so mark.png shows for
 * it; joe.png is Joe 1, joe 2.png the Joe row's); another head takes the file of a row that
 * wears it, the row's name in lower case (boris.png ...). */
static const char *const kMpHeadPic[0x4A - MPHEAD_RARE_FIRST] = {
    "karl", "alan", "pete", "martin", "mark", "duncan", "shaun", "dwayne", "brett", "doak", "grant", "des",   /* 2A-35 */
    "chris", "lee", "neil", "jim", "robin", "steve h", "terrorist", "biker", "graeme", "steve ellis", "joel", /* 36-40 */
    "scott", "joe", "ken", "joe 2", "mishkin", "sally", "rosika", "mandy", "vivien",                         /* 41-49 */
};

static struct sImageTableEntry *mpSelHeadPicture(s32 rec)
{
    extern struct sImageTableEntry *portTexHeadPicture(const char *name);   /* port_textures.c */
    const s32 count = portMpCharCount();
    s32 r;

    if (rec >= MPHEAD_RARE_FIRST && rec < 0x4A)
    {
        return portTexHeadPicture(kMpHeadPic[rec - MPHEAD_RARE_FIRST]);
    }
    for (r = 0; r < count; r++)
    {
        const char *nm;
        char key[24];
        s32 i;
        struct sImageTableEntry *e;

        if ((s32) mp_chr_setup[r].head != rec || (nm = portMpCharName(r)) == NULL)
        {
            continue;
        }
        for (i = 0; i < (s32) sizeof(key) - 1 && nm[i] != '\0' && nm[i] != '\n'; i++)
        {
            key[i] = (nm[i] >= 'A' && nm[i] <= 'Z') ? (char) (nm[i] + 0x20) : nm[i];
        }
        key[i] = '\0';
        if ((e = portTexHeadPicture(key)) != NULL)
        {
            return e;
        }
    }
    return NULL;
}

/* one face of the head row: head record `rec`'s picture, else the portrait crop of `row`
 * (the character's own) or of a row that wears it; Bond 1-3, which no row wears, crop the
 * row wearing Brosnan's head (0x4E); else nothing (the name line still names it) */
static Gfx *mpSelHeadShow(Gfx *DL, s32 cx, s32 cy, s32 rec, s32 row, s32 shade, s32 alpha)
{
    extern Gfx *portHeadPictureDraw(Gfx *gdl, struct sImageTableEntry *e, f32 cx, f32 cy, f32 hgt, u32 shade, u32 alpha);   /* port_textures.c */
    struct sImageTableEntry *e = mpSelHeadPicture(rec);
    const s32 count = portMpCharCount();

    if (e != NULL)
    {
        return portHeadPictureDraw(DL, e, (f32) cx, (f32) cy, (f32) ((MPSEL_HEAD_TH * 3) / 2 + 2), (u32) shade, (u32) alpha);
    }
    if (row < 0)
    {
        const s32 want = (rec >= 0x4A && rec <= MPHEAD_RARE_LAST) ? 0x4E : rec;
        s32 r;

        for (r = 0; r < count && row < 0; r++)
        {
            if ((s32) mp_chr_setup[r].head == want)
            {
                row = r;
            }
        }
    }
    return (row < 0) ? DL : mpSelHeadFace(DL, cx, cy, row, shade, alpha);
}

/** player i's head row, centred on (cx, cy); nothing when it is not on */
Gfx *portMpSelHeadRowDraw(Gfx *DL, s32 i, s32 cx, s32 cy)
{
    const s32 chr = portMpCharAt(mp_char_cur_select_player[i]);
    const s32 focus = portMpSelHeadFocus(i);
    const s32 mid = portMpSelHead(i);
    Mtx *proj;
    Mtx *mv;
    s32 side;
    s32 k;

    if (!portMpSelHeadRowOn(i))
    {
        return DL;
    }
    if (focus)
    {   /* the cursor: a bar under the pick */
        DL = microcode_constructor(DL);
        DL = microcode_constructor_related_to_menus(DL, cx - MPSEL_HEAD_TW - 2, cy + (MPSEL_HEAD_TH * 3) / 4 + 1, cx + MPSEL_HEAD_TW + 2,
                                                    cy + (MPSEL_HEAD_TH * 3) / 4 + 3, 0xFFFFFFC0);
    }
    proj = dynAllocateMatrix();
    mv = dynAllocateMatrix();
    DL = microcode_constructor(DL);
    guOrtho(proj, 0.0f, 440.0f, 0.0f, 330.0f, 1.0f, 10.0f, 1.0f);
    guRotate(mv, 3.1415927f, 1.0f, 0.0f, 0.0f);
    gSPMatrix(DL++, OS_PHYSICAL_TO_K0(proj), G_MTX_NOPUSH | G_MTX_LOAD | G_MTX_PROJECTION);
    gSPMatrix(DL++, OS_PHYSICAL_TO_K0(mv), G_MTX_NOPUSH | G_MTX_LOAD | G_MTX_MODELVIEW);
    DL = mpSelHeadShow(DL, cx, cy, (mid > 0) ? mid - 1 : (s32) mp_chr_setup[chr].head, (mid > 0) ? -1 : chr, focus ? 0xFF : 0x90, 0xFF);
    for (side = -1; side <= 1; side += 2)
    {
        s32 h = mid;

        for (k = 1; k <= MPSEL_HEAD_SIDE; k++)
        {
            h = portMpHeadStep(chr, h, side);
            if (h == mid)
            {
                break;   /* a short list: round to the pick already */
            }
            DL = mpSelHeadShow(DL, cx + side * k * MPSEL_HEAD_PITCH, cy, (h > 0) ? h - 1 : (s32) mp_chr_setup[chr].head, (h > 0) ? -1 : chr,
                               focus ? 0xB0 : 0x60, (k == 1) ? 0xC0 : 0x60);
        }
    }
    return DL;
}

/** player i confirmed (player_char[i] is written): the head goes with it */
void portMpSelHeadCommit(s32 i)
{
    portMpHeadP1Set(i, portMpSelHead(i) | (portMpSelShades(i) ? MPHEAD_SHADES : 0));
}

/** the carousel's name line for player i: the character, and "+ <head>" while the
 * head is not its own (a second line under the name did not fit a 2-player panel) */
const char *portMpSelNameText(s32 i)
{
    static char text[MAX_PLAYER_COUNT][128];
    const char *chr = portMpCharName(portMpCharAt(mp_char_cur_select_player[i]));
    const s32 h = portMpSelHead(i);
    const s32 shades = portMpSelShades(i);
    const char *head;

    if (i < 0 || i >= MAX_PLAYER_COUNT || (h <= 0 && !shades))
    {
        return chr;
    }
    head = (h > 0) ? mpHeadName(h - 1) : NULL;
    snprintf(text[i], sizeof(text[i]), "%.*s%s%.*s%s\n", (int) strcspn(chr != NULL ? chr : "", "\n"), chr != NULL ? chr : "",
             (h > 0) ? " + " : "", (int) strcspn(head != NULL ? head : "", "\n"), head != NULL ? head : "",
             shades ? " + Sunglasses" : "");
    return text[i];
}

u16 get_player_mp_char_head(s32 player)
{
    if (player_char[player] < 0)
    {
        return mp_chr_setup[player].head;
    }
    {   /* a head of the player's own (above): its record */
        const s32 h = portMpHeadP1(player);

        if (MPHEAD_ROW(h) > 0)
        {
            return (u16) (MPHEAD_ROW(h) - 1);
        }
    }
    return mp_chr_setup[player_char[player]].head;
}

u8 get_player_mp_char_gender(s32 player)
{
    if (player_char[player] < 0)
    {
        return mp_chr_setup[player].gender;
    }
    return mp_chr_setup[player_char[player]].gender;
}

u16 get_player_mp_char_body(s32 player)
{
    if (player_char[player] < 0)
    {
        return mp_chr_setup[player].body;
    }
    return mp_chr_setup[player_char[player]].body;
}

f32 get_player_mp_handicap(s32 player)
{
    return MP_handicap_table[player_handicap[player]].damage_modifier;
}

f32 get_player_mp_char_height(s32 player)
{
    if (player_char[player] < 0) {
        return mp_chr_setup[player].pov;
    }
    return mp_chr_setup[player_char[player]].pov;
}


s32 get_mp_timelimit(void) {
  if (get_is_ramrom_flag() == 0)
  {
      const s32 mins = (scenario == SCENARIO_YOLT || scenario == SCENARIO_COOP) ? 0 : port_mp_lim[PORT_LIM_TIME];

      return MINS_TO_TIMER60(mins);
  }
  return multi_game_lengths[game_length].time;
}

s32 get_mp_pointlimit(void) {
  if (get_is_ramrom_flag() == 0)
  {
      return (scenario == SCENARIO_YOLT || scenario == SCENARIO_TLD || scenario == SCENARIO_COOP) ? 0 : port_mp_lim[PORT_LIM_KILLS];
  }
  return multi_game_lengths[game_length].points;
}

static u8 *portScenarioName(s32 i);   /* below get_scenario */
extern s32 portMpWeaponIsPortSet(void);   /* mp_weapon.c: custom / random / random set, 14 and up */
#define portMpWeaponIsCustomSet portMpWeaponIsPortSet

void reset_mp_options_for_scenario(MPSCENARIOS scenarioid)
{
    const s32 oldlength = game_length;
    scenario = scenarioid;

    unlock_stage_select = 1;
    unlock_game_length = 1;
    unlock_chars = 1;
    unlock_weapon_select = 1;
    unlock_handicap = 1;
    unlock_control_style = 1;
    unlock_aim_sight = 1;


    switch(scenario)
    {
    case SCENARIO_NORMAL:
    case SCENARIO_HOTSEAT:   /* PORT: a deathmatch's setup (who plays is nethotseat.c's) */
    case SCENARIO_SWOPNPOP:  /* PORT: a deathmatch's setup (the body swaps are game_swop.c's) */
    case SCENARIO_KOTH:      /* PORT (game_modes.c) */
    case SCENARIO_PADS:
    case SCENARIO_CTF:       /* PORT (game_modes.c): a deathmatch's setup; the sides are forced on below */
    case SCENARIO_2v2:
    case SCENARIO_3v1:
    case SCENARIO_2v1:
        if (6 < game_length)
        {
            game_length = 2;
        }
        if (0xd < getMPWeaponSet()
            && !portMpWeaponIsCustomSet()   /* a custom set is index 14, not out of range */
           )
        {
            setMPWeaponSet(0xd);
        }
        break;
    case SCENARIO_YOLT:
        game_length = 7;

        if (0xd < getMPWeaponSet()
            && !portMpWeaponIsCustomSet()   /* a custom set is index 14, not out of range */
           )
        {
            setMPWeaponSet(0xd);
        }
        unlock_game_length = 0;
        break;
    case SCENARIO_TLD:
        if (3 < game_length)
        {
            game_length = 2;
        }
        if (0xd < getMPWeaponSet()
            && !portMpWeaponIsCustomSet()   /* a custom set is index 14, not out of range */
           )
        {
            setMPWeaponSet(0xd);
        }
        break;
    case SCENARIO_MWTGG:
        if (6 < game_length)
        {
            game_length = 2;
        }
        setMPWeaponSet(0xd);
        unlock_weapon_select = 0;
        break;
    case SCENARIO_LTK:
        if (6 < game_length)
        {
            game_length = 2;
        }
        setMPWeaponSet(1);
        unlock_handicap = 0;
        break;
    case SCENARIO_COOP:
        /* the mission picks the stage and the weapons, and the objectives
         * end it: START goes to the solo mission select instead. Game Limits
         * stays, for its Lives (the time and kill limits are greyed there,
         * portLimFixed; Murk: "The Limits menu is hidden, I cannot set the
         * number of lives per player") */
        game_length = 0;   /* no limits */
        unlock_stage_select = 0;
        unlock_weapon_select = 0;
    }
    if (game_length != oldlength)
    {   /* the scenario moved Game Length: the limits follow it */
        portMpLimFromLength(game_length);
    }
    if (scenario == SCENARIO_CTF)
    {   /* PORT: Capture the Flag is a team game - the Limits page's Teams row comes on with it */
        port_mp_teams_on = TRUE;
    }
    portMpTeamsEnsure();   /* a team scenario starts with real sides */
    return;
}


// Address 0x7F010608 NTSC
void init_mp_options_for_scenario(s32 numplayers)
{
    s32 i;

    if (numplayers < 2)
    {
        numplayers = 2;
    }

    selected_num_players = numplayers;

    for (i=0; i < selected_num_players; i++)
    {
        if (player_char[i] == -1)
        {
            player_char[i] = i;
            {   /* a seat with a profile starts on the profile's character, not the default lineup */
                const s32 c = portProfileCharacter(i);

                if (c >= 0)
                {
                    player_char[i] = c;
                    printf("ge: profiles: player %d starts as character %d (%s)\n", (int) i + 1, (int) c, portProfileActive(i));
                }
            }
            player_handicap[i] = 5;
        }

        if ((numplayers >= 3) && (controlstyle_player[i] >= CONTROLLER_CONFIG_PLENTY)
            /* twin stick (joy_port.c): a 2.x style needs no second pad slot
             * for a player whose own controller has a right stick */
            && !portJoyTwinStickCapable(i)
            )
        {
            controlstyle_player[i] = CONTROLLER_CONFIG_HONEY;
        }
    }

    if ((mp_player_counts[scenario].max < selected_num_players) || (selected_num_players < mp_player_counts[scenario].min))
    {
        reset_mp_options_for_scenario(SCENARIO_NORMAL);

    }

}


//********************************************************************************************************
//MULTIPLAYER OPTIONS
//********************************************************************************************************
static s32 portMpOptOnline(void);   /* below */

void init_menu0E_mpoptions(void)
{
    int numplayers;

    if (scenario == SCENARIO_HOTSEAT && !portMpOptOnline())
    {   /* Hotseat is online only: a setup left on it (the session ended) is Normal's */
        reset_mp_options_for_scenario(SCENARIO_NORMAL);
    }
    if (scenario == SCENARIO_COOP && portOnlineTestBuild())
    {   /* an open test build has no Co-Op: a setup left on it (an older build's, a settings file's) is Normal's */
        reset_mp_options_for_scenario(SCENARIO_NORMAL);
    }
    tab_start_selected = FALSE;
    tab_next_selected = FALSE;
    tab_prev_selected = FALSE;
    tab_prev_highlight = FALSE;
    tab_next_highlight = FALSE;
    tab_start_highlight = FALSE;

    if (maybe_is_in_menu)
    {
        /* GLOBAL VOLUMES: vanilla forced both to full here, so the menus
         * ignored the player's setting - use the stored pair instead (options.c
         * portApplyGlobalVolumes). */
        portApplyGlobalVolumesHere();
        g_musicXTrack1Fade = MUSIC_FADESTATE_UNSET;
        musicTrack1Play(M_FOLDERS);
        maybe_is_in_menu = FALSE;
    }

    if (selected_num_players == 0)
    {
        numplayers = joyGetControllerCount();
        init_mp_options_for_scenario(numplayers);
    }

    if (check_if_mp_stage_unlocked(MP_stage_selected) == FALSE)
    {   /* PORT: ...or Random, when the scenario closes Temple as well */
        MP_stage_selected = check_if_mp_stage_unlocked(MP_STAGE_TEMPLE) ? MP_STAGE_TEMPLE : MP_STAGE_RANDOM;
    }

    highlight_players = FALSE;
    highlight_scenario = FALSE;
    highlight_gameselect = FALSE;
    highlight_gamelength = FALSE;
    highlight_character = FALSE;
    highlight_weaponselect = FALSE;
    highlight_health = FALSE;
    highlight_controlstyle = FALSE;
    highlight_aimadjustment = FALSE;
    load_walletbond();
}

void update_menu0E_mpoptions(void)
{
    return;
}


/* THE SCENARIO LIST (Murk 2026-11-21: "add a HR above the Co-Operative Mission
 * scenario. Add a temp one but grey'd out below called Counter Operative
 * Mission. This will be a much later feature"):
 *
 *     Normal, Flag Tag, Golden Gun, License to Kill     Rare's, without You Only Live
 *                                   Twice (Murk 2026-12-13: "remove the You Only Live Twice
 *                                   scenario and make it an in built saved preset" - Load
 *                                   Settings' first name, port_mpsettings.c; the scenario
 *                                   itself still plays, for recordings and older hosts)
 *     Swop'n'Pop                    game_swop.c
 *     King of the Hill              game_modes.c
 *     Pad Intentions                game_modes.c
 *     Capture the Flag              game_modes.c
 *     Hotseat                       online only (nethotseat.c)
 *     ---------------------------   the rule
 *     Co-Operative Mission
 *     Counter Operative Mission     a placeholder: grayed, never picked
 *
 * Rare's pitch while the rows fit the page (offline); the online list, a row
 * longer, closes up two units a row. */
#define PORT_SCEN_ROW_COUNTER (-2)   /* portScenAtRow: the placeholder row, no scenario */
static const s8 kPortScenRow[] = { SCENARIO_NORMAL, SCENARIO_TLD, SCENARIO_MWTGG, SCENARIO_LTK,
                                   SCENARIO_SWOPNPOP, SCENARIO_KOTH, SCENARIO_PADS, SCENARIO_CTF };
#define PORT_SCEN_FIXED_ROWS ((s32) sizeof(kPortScenRow))
#define PORT_SCEN_DM_ROWS   (PORT_SCEN_FIXED_ROWS + (portMpOptOnline() ? 1 : 0))   /* the rows above the rule */
#define PORT_SCEN_LIST_ROWS (PORT_SCEN_DM_ROWS + 2)
#define portScenAtRow(row) (((row) < PORT_SCEN_FIXED_ROWS) ? (s32) kPortScenRow[row] \
                            : ((row) < PORT_SCEN_DM_ROWS) ? SCENARIO_HOTSEAT \
                            : ((row) == PORT_SCEN_DM_ROWS) ? SCENARIO_COOP : PORT_SCEN_ROW_COUNTER)
#define PORT_SCEN_HR_GAP    8        /* the rule's room between the two groups */
#define PORT_SCEN_PITCH     ((PORT_SCEN_LIST_ROWS > 10) ? 0x10 : (PORT_SCEN_LIST_ROWS > 9) ? 0x12 : (PORT_SCEN_LIST_ROWS > 8) ? 0x14 : 0x16)
#define portScenRowX(row) (0x39)
#define portScenRowY(row) (0x83 + (row) * PORT_SCEN_PITCH + (((row) >= PORT_SCEN_DM_ROWS) ? PORT_SCEN_HR_GAP : 0))
static s32 portMpOptOnline(void);
s32 port_mp_pick = PORT_MP_PICK_SCENARIO;
s32 port_mp_pick_hover = -1;
static s32 port_highlight_mpsettings;   /* the setup's bottom row, Load / Save Settings */

/** The online Multiplayer Options - the host's or a leader's match setup
 * (Murk 2026-11-07: "no OHMSS at the top and MULTIPLAYER OPTIONS ... remove
 * players since it'll always be the number of connected players ... Remove
 * the Health option. This will give us enough room for a player name list
 * horizontally and a chat box"). Health is the player's own now (the Online
 * sheet's Player Options). The rows below Weapons move up into Health's
 * place; the names take the title's and Players' lines, the chat the foot. */
static s32 portMpOptOnline(void)
{
    return FALSE;
}
/* ONLINE, THE BANDS (PORT_NET_BAND_*, as the LOBBY): the header at the
 * sheets' title line, Scenario .. Weapons and Player Options .. Load / Save
 * as the top band's seven rows from 0x35 (Scenario .. Weapons up 0x58 from
 * Rare's lines, the three under Health's gap up 0x6C), the rule, the players
 * band, the chat band. The cursor is read back onto Rare's lines. */
#define PORT_MPOPT_ONLINE_UP  0x6C   /* Player Options, Gameplay Options, Load / Save */
#define PORT_MPOPT_ONLINE_UP3 0x58   /* Scenario, Level, Game Limits, Weapons */
/* no players band here (2026-11-07: the names are the PLAYERS tab's): the
 * Chat row takes its line and the box grows up to it */
/* Murk 2026-11-07: "bring Player Spectator counts to below the HR and make
 * the chat box taller": the counts on the line under the rule, Chat on the
 * next, its box from there down */
/* Murk 2026-12-17: an eighth row, Host Options (ENFORCE OPTIONS, proto 109), above Load / Save
 * ("Flip Enforce options and Load / Save and rename Enforce Options to Host options") - the rule,
 * the counts and Chat one row lower than the LOBBY's band (PORT_NET_BAND_*) */
#define PORT_MPOPT_PRULES_Y   (PORT_SHEET_ROW_Y0 + 6 * PORT_SHEET_ROW_PITCH)
#define PORT_MPOPT_LOADSAVE_Y (PORT_SHEET_ROW_Y0 + 7 * PORT_SHEET_ROW_PITCH)
#define PORT_MPOPT_RULE_Y     (PORT_NET_BAND_RULE_Y + PORT_SHEET_ROW_PITCH)
#define PORT_MPOPT_COUNTS_Y   (PORT_NET_BAND_NAMES_Y + PORT_SHEET_ROW_PITCH)
#define PORT_MPOPT_CHAT_Y     (PORT_NET_BAND_NAMES_Y + 2 * PORT_SHEET_ROW_PITCH)   /* the Chat row */
static s32 port_highlight_mpprules;   /* online: the cursor is on Host Options */
static s32 port_highlight_mpchat;   /* online: the cursor is on Chat */
s32 port_mpopt_leave_ask;    /* online: "Do you want to close the Lobby?" is up */
s32 port_mpopt_note;         /* online: a one-answer note is up (START refused alone) */
s32 port_mpopt_chat_osk;     /* online: a pad's chat keyboard is up */

/** The online Multiplayer Options' chat, each tick before the page's own
 * input: a pad's chat keyboard (OK sends) or the typed line (netchat.c:
 * Return sends, Escape cancels, Backspace edits) owns the tick - no menu
 * press. Else T opens the line here (netChatMenuHere). 1 = owned. */
static s32 portMpOptChatTick(void)
{
    return FALSE;
}


// Address 0x7F010848 NTSC
void interface_menu0E_mpoptions(void)
{
    s32 players_selected = 0;
    s32 scenario_selected = 0;
    s32 gameselect_selected = 0;
    s32 gamelength_selected = 0;
    s32 character_selected = 0;
    s32 weapon_selected = 0;
    s32 health_selected = 0;
    s32 controlstyle_selected = 0;
    s32 aimadjust_selected = 0;

    viSetFovY(FOV_Y_F);
    viSetAspect(ASPECT_RATIO_SD);
    viSetZRange(100.0f, 10000.0f);
    viSetUseZBuf(0);

    if (port_mpopt_note)
    {   /* the note's OK (or B) */
        if (portDlgTick())
        {
            port_mpopt_note = FALSE;
        }
        return;
    }
    if (port_mpopt_leave_ask)
    {   /* LEAVE / B: "Do you want to close the Lobby?" - Yes closes the
         * session (leaves it, a leader) and goes to the ONLINE sheet */
        if (portDlgTick())
        {
            port_mpopt_leave_ask = FALSE;
        }
        return;
    }
    if (portMpOptOnline() && portMpOptChatTick())
    {
        return;
    }
    if (joyGetControllerCount() < 2)
    {
        frontChangeMenu(MENU_MODE_SELECT, 0);
        setCursorPOSforMode(gamemode);
    }

    if (joyGetControllerCount() < selected_num_players)
    {
        init_mp_options_for_scenario(joyGetControllerCount());
    }

    if (joyGetButtons(PLAYER_1, Z_TRIG|A_BUTTON) == 0)
    {
        tab_prev_highlight = 0;
        tab_next_highlight = 0;
        tab_start_highlight = 0;
        highlight_players = 0;
        highlight_scenario = 0;
        highlight_gameselect = 0;
        highlight_gamelength = 0;
        highlight_character = 0;
        highlight_weaponselect = 0;
        highlight_health = 0;
        highlight_controlstyle = 0;
        highlight_aimadjustment = 0;
        port_highlight_mpsettings = 0;
        port_highlight_mpchat = 0;
        port_highlight_mpprules = 0;

        if (frontCheckCursorOnPreviousTab())
        {
            tab_prev_highlight = 1;
        }
        else if (frontCheckCursorOnStartTab())
        {
            tab_start_highlight = 1;
        }
        else if (portMpOptOnline() && frontCheckCursorOnNextTab())
        {   /* online: the PLAYERS tab */
            tab_next_highlight = 1;
        }
        else
        {
            s32 temp_f6 = cursor_v_pos;
            if (portMpOptOnline())
            {   /* online (the bands): the top band's seven rows read as Rare's
                 * lines (no Players, no Health); the players band takes no
                 * cursor; the chat band is Chat */
                static const s32 rare_y[PORT_NET_BAND_TOP_ROWS] = { 0x8D, 0xA1, 0xB5, 0xC9, 0xF1, 0x105, 0x119 };
                const s32 band = temp_f6 - (PORT_SHEET_ROW_Y0 - 1);
                const s32 k = (band >= 0) ? band / PORT_SHEET_ROW_PITCH : -1;
                /* the seventh line is Host Options, the eighth Load / Save (Rare's bottom row, 0x119) */
                const s32 kk = (k == PORT_NET_BAND_TOP_ROWS - 1) ? -1 : (k == PORT_NET_BAND_TOP_ROWS) ? PORT_NET_BAND_TOP_ROWS - 1 : k;

                port_highlight_mpchat = (temp_f6 >= PORT_MPOPT_CHAT_Y - 1);
                port_highlight_mpprules = (k == PORT_NET_BAND_TOP_ROWS - 1);
                temp_f6 = (kk < 0 || kk >= PORT_NET_BAND_TOP_ROWS) ? -1 : rare_y[kk] + (band - k * PORT_SHEET_ROW_PITCH);
            }
            /* PORT: Limits moved onto Game Length, so Health, Player Options
             * and Gameplay Options sit one row higher and LOAD / SAVE SETTINGS
             * takes the bottom row (0x119) */
            if (temp_f6 >= 0x119)
            {
                port_highlight_mpsettings = 1;
            }
            else if ((temp_f6 >= 0x105) && (unlock_aim_sight))
            {
                highlight_aimadjustment = 1;
            }
            else if ((temp_f6 >= 0xF1) && (unlock_control_style))
            {
                highlight_controlstyle = 1;
            }
            else if ((temp_f6 >= 0xDD) && (unlock_handicap))
            {
                highlight_health = 1;
            }
            else if ((temp_f6 >= 0xC9) && (unlock_weapon_select))
            {
                highlight_weaponselect = 1;
            }
            else if ((temp_f6 >= 0xB5) && (unlock_game_length))
            {
                highlight_gamelength = 1;
            }
            else if ((temp_f6 >= 0xA1) && (unlock_stage_select))
            {
                highlight_gameselect = 1;
            }
            else if (temp_f6 >= 0x8D)
            {
                highlight_scenario = 1;
            }
            else
            {
                if (!portMpOptOnline())   /* online the players are whoever is connected */
                highlight_players = 1;
            }
        }
    }

    if (joyGetButtonsPressedThisFrame(PLAYER_1, START_BUTTON))
    {
        tab_start_selected = 1;
        sndPlaySfx((struct ALBankAlt_s *) g_musicSfxBufferPtr, DOOR_METAL_CLOSE2_SFX, NULL);
    }
    else if (joyGetButtonsPressedThisFrame(PLAYER_1, Z_TRIG|A_BUTTON))
    {
        if (tab_prev_highlight)
        {
            tab_prev_selected = 1;
        }

        if (tab_start_highlight)
        {
            tab_start_selected = 1;
        }
        else if (highlight_players)
        {
            players_selected = 1;
        }
        else if (highlight_scenario)
        {
            scenario_selected = 1;
        }
        else if (highlight_gameselect)
        {
            gameselect_selected = 1;
        }
        else if (highlight_gamelength)
        {
            gamelength_selected = 1;
        }
        else if (highlight_character)
        {
            character_selected = 1;
        }
        else if (highlight_weaponselect)
        {
            weapon_selected = 1;
        }
        else if (highlight_health)
        {
            health_selected = 1;
        }
        else if (highlight_controlstyle)
        {
            controlstyle_selected = 1;
        }
        else if (highlight_aimadjustment)
        {
            aimadjust_selected = 1;
        }
        else if (port_highlight_mpsettings)
        {
            sndPlaySfx((struct ALBankAlt_s *) g_musicSfxBufferPtr, DOOR_METAL_CLOSE2_SFX, NULL);
            portMpSetOpen();
            return;
        }
        else if (tab_next_highlight && portMpOptOnline())
        {   /* online: PLAYERS - who is in, each one's section */
            sndPlaySfx((struct ALBankAlt_s *) g_musicSfxBufferPtr, DOOR_METAL_CLOSE_SFX, NULL);
            return;
        }
        else if (port_highlight_mpprules)
        {   /* online: Host Options (ENFORCE OPTIONS, proto 109) */
            sndPlaySfx((struct ALBankAlt_s *) g_musicSfxBufferPtr, DOOR_METAL_CLOSE2_SFX, NULL);
            return;
        }
        else if (port_highlight_mpchat)
        {   /* online: Chat - type a line (a pad: the on-screen keyboard) */
            return;
        }

        sndPlaySfx((struct ALBankAlt_s *) g_musicSfxBufferPtr, DOOR_METAL_CLOSE2_SFX, NULL);
    }
    else if (joyGetButtonsPressedThisFrame(PLAYER_1, B_BUTTON))
    {
        tab_prev_selected = 1;
        sndPlaySfx((struct ALBankAlt_s *) g_musicSfxBufferPtr, DOOR_METAL_CLOSE2_SFX, NULL);
    }

    disable_all_switches(walletinst[0]);
    set_item_visibility_in_objinstance(walletinst[0], SW_TABS, 1);
    if (portMpOptOnline())
    {   /* online: the LOBBY's paper (the sheets'), so the header and the
         * bands sit on the same page as the LOBBY's; no OHMSS */
        set_item_visibility_in_objinstance(walletinst[0], SW_BLANK, 1);
        set_item_visibility_in_objinstance(walletinst[0], SW_CLASSIFIED, 1);
    }
    else
    {
    set_item_visibility_in_objinstance(walletinst[0], SW_PAPER, 1);
    set_item_visibility_in_objinstance(walletinst[0], SW_OHMSS, 1);
    set_item_visibility_in_objinstance(walletinst[0], SW_CONFIDENTIAL2, 1);
    }
    frontUpdateControlStickPosition();

    if (tab_prev_selected)
    {
        frontChangeMenu(MENU_MODE_SELECT, 0);
        setCursorPOSforMode(gamemode);
        return;
    }

    if (tab_start_selected)
    {
        if (portCoopActive())
        {   /* Co-Op: the solo route - mission, difficulty, briefing, run */
            briefingpage = -1;
            frontChangeMenu(MENU_MISSION_SELECT, FALSE);
            set_cursor_to_stage_solo(0);
            return;
        }
        portMpTeamsRoll(get_selected_num_players());   /* PORT: Game Limits' Random players, dealt for this match */
        portMpTeamsEnsure();   /* the flags may have changed since the scenario was picked */
        if (multi_stage_setups[MP_stage_selected].stage_id < 0)
        {
            extern s32 portMpRandomRollStage(void);   /* PORT: Random's pool and versions (the arena grid) */
            selected_stage = portMpRandomRollStage();
        }
        else if (!check_if_mp_stage_unlocked(MP_stage_selected))
        {   /* PORT: the scenario was changed after the arena was picked, and this one lacks it: Random */
            extern s32 portMpRandomRollStage(void);
            selected_stage = portMpRandomRollStage();
        }
        else
        {
            selected_stage = multi_stage_setups[MP_stage_selected].stage_id;
        }

        briefingpage = -1;
        frontChangeMenu(MENU_RUN_STAGE, 1);

        return;
    }

    if (players_selected)
    {
        s32 tmpNumPlayers;

        if (joyGetControllerCount() < selected_num_players + 1)
        {
            tmpNumPlayers = 2;
        }
        else
        {
            tmpNumPlayers = selected_num_players + 1;
        }

        init_mp_options_for_scenario(tmpNumPlayers);

        return;
    }
    if (scenario_selected)
    {
        frontChangeMenu(MENU_MP_SCENARIO_SELECT, 0);
        return;
    }
    if (gameselect_selected)
    {
        frontChangeMenu(MENU_MP_STAGE_SELECT, 0);
        return;
    }
    if (gamelength_selected)
    {
        portMpPickOpen(PORT_MP_PICK_LIMITS);   /* Game Limits: time, kills, lives, teams (no presets) */
        return;
    }
    if (character_selected)
    {
        portMpPickOpen(PORT_MP_PICK_LIMITS);   /* LIMITS: characters are on Player Options now */
        return;
    }
    if (weapon_selected)
    {
        portMpPickOpen(PORT_MP_PICK_WEAPONS);  /* a list, like Scenario */
        return;
    }
    if (health_selected)
    {
        frontChangeMenu(MENU_MP_HANDICAP, 0);
        return;
    }
    if (controlstyle_selected)
    {
        frontChangeMenu(MENU_MP_CONTROL_STYLE, 0);
        return;
    }
    if (aimadjust_selected)
    {
        /* PORT: this row is "Multiplayer Options" - a sheet of the settings
         * multiplayer keeps apart from solo. Rare's four-way Aim value it used
         * to step is its first two rows. */
        port_sheet_kind = PORT_SHEET_MPOPTS;
        frontChangeMenu(MENU_PORT_SHEET, FALSE);
    }
}


Gfx * constructor_menu0E_mpoptions(Gfx *DL)
{
    u8 *text;
    const s32 up3 = portMpOptOnline() ? PORT_MPOPT_ONLINE_UP3 : 0;   /* online: Scenario .. Weapons to the top band */

    char acStack12 [8];

    s32 x;
    s32 y;

    int iStack24;
    int iStack28;
    u32 entry;


  DL = viSetFillColor(DL,0,0,0);
  DL = viFillScreen(DL);
  #if defined(BUGFIX_R2)
  DL = viFillScreen(DL);
  DL = viFillScreen(DL);
  #endif
  DL = frontSetupMenuBackground(DL);
  DL = microcode_constructor(DL);
  if (portMpOptOnline()) {
    /* online (the bands): the header at the sheets' title line, the rule,
     * the players band; the rows are moved up below, the chat band last */
    {   /* the menus' heading: gray title over a rule (Murk 2026-12-17: "needs to adhere to the menu
         * design language with the grey top and horizontal rule") */
        extern Gfx *portSheetDrawHeading(Gfx *DL, const char *title, const char *pagetext);   /* menu_sheet.c */
        DL = portSheetDrawHeading(DL, "MULTIPLAYER OPTIONS\n", NULL);
    }
    DL = microcode_constructor_related_to_menus(DL, PORT_SHEET_LABEL_X - 2, PORT_MPOPT_RULE_Y + 0xE / 2 - 1,
                                                PORT_SHEET_RULE_R, PORT_MPOPT_RULE_Y + 0xE / 2, PORT_SHEET_COL_RULE);
    DL = microcode_constructor(DL);
    /* no names here (the PLAYERS tab has them); the counts, as the LOBBY's,
     * directly above the chat */
  }
  else
  {
  text = langGet(getStringID(LTITLE, TITLE_STR_76_MPOPTIONS));
  x = 0x37;
  y = 0x5f;
  DL = frontPrintText(DL, &x, &y, text, ptrFontZurichBoldChars, ptrFontZurichBold, 0xff, viGetX(), viGetY(), 0, 0);

  text = langGet(getStringID(LTITLE, TITLE_STR_77_PLAYERS));
  textMeasure(&iStack24,&iStack28,text,ptrFontZurichBoldChars,ptrFontZurichBold,0);
  x = 0x39;
  y = 0x79;
  if (highlight_players) {
    DL = microcode_constructor_related_to_menus(DL,0x37,0x78,iStack28 + 0x3c,0x87,0x32);
  }
  DL = frontPrintText(DL,&x,&y,text,ptrFontZurichBoldChars,ptrFontZurichBold,0xff,viGetX(),viGetY(),0,0);

  sprintf(acStack12,"%d",selected_num_players);
  x = 0xa0;
  y = 0x79;
  DL = frontPrintText(DL, &x, &y, acStack12, ptrFontZurichBoldChars, ptrFontZurichBold, 0xff, viGetX(), viGetY(), 0, 0);
  }

  text = langGet(getStringID(LTITLE, TITLE_STR_78_SCENARIO));
  textMeasure(&iStack24,&iStack28,text,ptrFontZurichBoldChars,ptrFontZurichBold,0);
  x = 0x39;
  y = 0x8d - up3;
  if (highlight_scenario) {
    DL = microcode_constructor_related_to_menus(DL,0x37,0x8c - up3,iStack28 + 0x3c,0x9b - up3,0x32);
  }
  DL = frontPrintText(DL,&x,&y,text,ptrFontZurichBoldChars,ptrFontZurichBold,0xff,viGetX(),viGetY(),0,0);

  text = langGet(getStringID(LTITLE, TITLE_STR_79_LEVEL));
  textMeasure(&iStack24,&iStack28,text,ptrFontZurichBoldChars,ptrFontZurichBold,0);
  x = 0x39;
  y = 0xa1 - up3;
  if (highlight_gameselect) {
    DL = microcode_constructor_related_to_menus(DL,0x37,0xa0 - up3,iStack28 + 0x3c,0xaf - up3,0x32);
  }
  if (unlock_stage_select) {
    entry = 0xFF;
  }
  else {
    entry = 0x70;
  }
  DL = frontPrintText(DL,&x,&y,text,ptrFontZurichBoldChars,ptrFontZurichBold,entry,viGetX(),viGetY(),0,0);

  text = (u8 *) "Game Limits:\n";   /* opens Game Limits: time, kills, lives, teams */
  textMeasure(&iStack24,&iStack28,text,ptrFontZurichBoldChars,ptrFontZurichBold,0);
  x = 0x39;
  y = 0xb5 - up3;
  if (highlight_gamelength) {
    DL = microcode_constructor_related_to_menus(DL,0x37,0xb4 - up3,iStack28 + 0x3c,0xc3 - up3,0x32);
  }
  if (unlock_game_length) {
    entry = 0xFF;
  }
  else {
    entry = 0x70;
  }
  DL = frontPrintText(DL,&x,&y,text,ptrFontZurichBoldChars,ptrFontZurichBold,entry,viGetX(),viGetY(),0,0);

  text = langGet(getStringID(LTITLE, TITLE_STR_81_WEAPONS));
  textMeasure(&iStack24,&iStack28,text,ptrFontZurichBoldChars,ptrFontZurichBold,0);
  x = 0x39;
  y = 0xc9 - up3;
  if (highlight_weaponselect) {
    DL = microcode_constructor_related_to_menus(DL,0x37,200 - up3,iStack28 + 0x3c,0xd7 - up3,0x32);
  }
  if (unlock_weapon_select) {
    entry = 0xFF;
  }
  else {
    entry = 0x70;
  }
  DL = frontPrintText(DL,&x,&y,text,ptrFontZurichBoldChars,ptrFontZurichBold,entry,viGetX(),viGetY(),0,0);


#define PORT_MPROW_UP 0x14   /* Health, Player Options and Gameplay Options: one row up */
#define PORT_MPROW_UP2 (portMpOptOnline() ? PORT_MPOPT_ONLINE_UP : 0)   /* online: Health's row is gone */
  if (!portMpOptOnline()) {
  text = langGet(getStringID(LTITLE, TITLE_STR_83_HEALTH));
  textMeasure(&iStack24,&iStack28,text,ptrFontZurichBoldChars,ptrFontZurichBold,0);
  x = 0x39;
  y = 0xf1 - PORT_MPROW_UP;
  if (highlight_health) {
    DL = microcode_constructor_related_to_menus(DL,0x37,0xf0 - PORT_MPROW_UP,iStack28 + 0x3c,0xff - PORT_MPROW_UP,0x32);
  }
  if (unlock_handicap) {
    entry = 0xFF;
  }
  else {
    entry = 0x70;
  }
  DL = frontPrintText(DL,&x,&y,text,ptrFontZurichBoldChars,ptrFontZurichBold,entry,viGetX(),viGetY(),0,0);
  }

  /* PORT: "Control Style" is PLAYER OPTIONS - the same
   * per-player split screen, holding each player's controller, profile and
   * control settings (menu11). The row under it, "Aim", is MULTIPLAYER
   * OPTIONS - a sheet, so it shows no value beside it. */
  text = (u8 *) "Player Options\n";
  textMeasure(&iStack24,&iStack28,text,ptrFontZurichBoldChars,ptrFontZurichBold,0);
  x = 0x39;
  y = 0x105 - PORT_MPROW_UP - PORT_MPROW_UP2;
  if (highlight_controlstyle) {
    DL = microcode_constructor_related_to_menus(DL,0x37,0x104 - PORT_MPROW_UP - PORT_MPROW_UP2,iStack28 + 0x3c,0x113 - PORT_MPROW_UP - PORT_MPROW_UP2,0x32);
  }
  if (unlock_control_style) {
    entry = 0xFF;
  }
  else {
    entry = 0x70;
  }
  DL = frontPrintText(DL,&x,&y,text,ptrFontZurichBoldChars,ptrFontZurichBold,entry,viGetX(),viGetY(),0,0);

  text = (u8 *) "Gameplay Options\n";   /* formerly "Multiplayer Options" */
  textMeasure(&iStack24,&iStack28,text,ptrFontZurichBoldChars,ptrFontZurichBold,0);
  x = 0x39;
  y = 0x119 - PORT_MPROW_UP - PORT_MPROW_UP2;
  if (highlight_aimadjustment) {
    DL = microcode_constructor_related_to_menus(DL,0x37,0x118 - PORT_MPROW_UP - PORT_MPROW_UP2,iStack28 + 0x3c,0x127 - PORT_MPROW_UP - PORT_MPROW_UP2,0x32);
  }
  if (unlock_aim_sight) {
    entry = 0xFF;
  }
  else {
    entry = 0x70;
  }
  DL = frontPrintText(DL,&x,&y,text,ptrFontZurichBoldChars,ptrFontZurichBold,entry,viGetX(),viGetY(),0,0);

  text = (u8 *) "Load / Save Settings\n";   /* where Gameplay Options was */
  textMeasure(&iStack24,&iStack28,text,ptrFontZurichBoldChars,ptrFontZurichBold,0);
  x = 0x39;
  y = portMpOptOnline() ? PORT_MPOPT_LOADSAVE_Y : 0x119;   /* online: under Host Options */
  if (port_highlight_mpsettings) {
    DL = microcode_constructor_related_to_menus(DL,0x37,y - 1,iStack28 + 0x3c,y + 0xE,0x32);
  }
  DL = frontPrintText(DL,&x,&y,text,ptrFontZurichBoldChars,ptrFontZurichBold,0xFF,viGetX(),viGetY(),0,0);
#undef PORT_MPROW_UP
#undef PORT_MPROW_UP2

  text = portScenarioName(scenario);
  x = 0xa0;
  y = 0x8d - up3;
  DL = frontPrintText(DL,&x,&y,text,ptrFontZurichBoldChars,ptrFontZurichBold,0xff,viGetX(),viGetY(),0,0);

  /* Co-Op: START picks a mission, so no arena is in play */
  text = portCoopActive() ? (u8 *) "Mission Select\n" : langGet(multi_stage_setups[MP_stage_selected].folder_text_preset);
  if (!portCoopActive())
  {   /* the arena's version after its name: "Complex (M Bridge)" */
      extern const char *portMpVerSuffix(void);
      static char named[64];
      const char *suffix = portMpVerSuffix();
      s32 len;

      if (MP_stage_selected == MP_STAGE_RANDOM && multi_stage_setups[MP_STAGE_RANDOM].stage_id < 0)
      {   /* Random: named here (a cart's row may have no name), and no version of the last roll */
          text = (u8 *) "Random\n";
          suffix = "";
      }

      if (suffix[0] != '\0')
      {
          len = snprintf(named, sizeof(named) - 24, "%s", (char *) text);
          while (len > 0 && (named[len - 1] == '\n' || named[len - 1] == ' '))
          {
              len--;
          }
          snprintf(named + len, sizeof(named) - len, "%s\n", suffix);
          text = (u8 *) named;
      }
  }
  x = 0xa0;
  y = 0xa1 - up3;
  if (unlock_stage_select) {
    entry = 0xFF;
  }
  else {
    entry = 0x70;
  }
  DL = frontPrintText(DL,&x,&y,text,ptrFontZurichBoldChars,ptrFontZurichBold,entry,viGetX(),viGetY(),0,0);

  text = portMpLengthText();   /* the limits in force, by preset name where one fits */
  x = 0xa0;
  y = 0xb5 - up3;
  if (unlock_game_length) {
    entry = 0xFF;
  }
  else {
    entry = 0x70;
  }
  DL = frontPrintText(DL,&x,&y,text,ptrFontZurichBoldChars,ptrFontZurichBold,entry,viGetX(),viGetY(),0,0);


  text = langGet(*(getPtrMPWeaponSetTextID()));
  {
      if (getMPWeaponSet() >= 14)
      {
          text = portWsetRowText();   /* a port set's own name: the custom set's, Random, Random Set */
      }
  }
  x = 0xa0;
  y = 0xc9 - up3;
  if (unlock_weapon_select) {
    entry = 0xFF;
  }
  else {
    entry = 0x70;
  }
  DL = frontPrintText(DL,&x,&y,text,ptrFontZurichBoldChars,ptrFontZurichBold,entry,viGetX(),viGetY(),0,0);

  if (portMpOptOnline()) {
    DL = portAddPreviousTabTextAs(DL, "LEAVE\n");   /* online: it asks to close the lobby */
  }
  else
  DL = frontAddPreviousTabText(DL);
  DL = frontAddStartTabText(DL);
  if (portDlgIsOpen()) {
    DL = portDlgDraw(DL);   /* online: "Do you want to close the Lobby?" */
  }
  DL = frontDrawCursor(DL);
  return DL;
}


bool get_players_who_have_selected_mp_char(s32 character)
{
    s32 i;
    bool char_is_selected;

    /* SAME CHARACTER ALLOWED: several MP players may pick the same character.
     * Every caller asks this to keep characters unique -
     * the select gate (interface_menu0F), the dimmed portrait and the init
     * reassign - so "never taken" lifts the rule in one place. */
    (void) character;
    return FALSE;
    char_is_selected = FALSE;

    for (i = 0; i < selected_num_players; i++)
    {
        if (player_has_selected_char[i] && character == player_char[i])
        {
            char_is_selected = TRUE;
        }
    }

    return char_is_selected;
}

// Address 0x7F011C3C NTSC
/* a character's photo (4 records of mpcharselimages), bounded by the records
 * THIS cart's table has from the photo array on (port/src/global_images.c:
 * Spy / TND64 / Mario photos past Rare's 16 read on in the cart's table, as
 * on N64); a photo past them = the Random photo */
s32 portMpCharPhoto(s32 c)
{
    s32 photo = mp_chr_setup[c].select_photo;

    if ((photo + 1) * 4 > portMpCharPhotoRecords())
    {
        photo = IMG_MPC_RANDOM;
    }
    return photo;
}

void init_menu0f_mpcharsel(void)
{
    s32 i;

    tab_start_selected = 0;
    tab_next_selected = 0;
    tab_prev_selected = 0;
    tab_prev_highlight = 0;
    tab_next_highlight = 0;
    tab_start_highlight = 0;

    for ( i = 0; i < portMpCharCount(); i += 1)
    {
        s32 selected_photo = portMpCharPhoto(i);

        // Multiplayer character images are composed of 4 textures.

        // upper left
        if (mpcharselimages[selected_photo * 4 + 0].index < (u32)(MAX_TEXTURES - 1))
        {
            texLoadFromTextureNum(mpcharselimages[selected_photo * 4 + 0].index, 0);
        }

        // upper right
        if (mpcharselimages[selected_photo * 4 + 1].index < (u32)(MAX_TEXTURES - 1))
        {
            texLoadFromTextureNum(mpcharselimages[selected_photo * 4 + 1].index, 0);
        }

        // lower left
        if (mpcharselimages[selected_photo * 4 + 2].index < (u32)(MAX_TEXTURES - 1))
        {
            texLoadFromTextureNum(mpcharselimages[selected_photo * 4 + 2].index, 0);
        }

        // lower right
        if (mpcharselimages[selected_photo * 4 + 3].index < (u32)(MAX_TEXTURES - 1))
        {
            texLoadFromTextureNum(mpcharselimages[selected_photo * 4 + 3].index, 0);
        }
    }

    if (num_chars_selectable_mp != portMpCharCount())
    {
        if (fileIsStageUnlockedAtDifficulty(selected_folder_num, SP_LEVEL_CRADLE, DIFFICULTY_AGENT) == STAGESTATUS_COMPLETED)
        {
            num_chars_selectable_mp = 0x21;
        }
        else
        {
            num_chars_selectable_mp = 8;

            for ( i = 0; i < MAX_PLAYER_COUNT; i++)
            {
                if (player_char[i] >= num_chars_selectable_mp)
                {
                    s32 count = 0;

                    while (count < num_chars_selectable_mp)
                    {
                        if (get_players_who_have_selected_mp_char(count) != 0)
                        {
                            count++;
                            continue;
                        }

                        break;
                    }

                    player_char[i] = count;
                }
            }
        }
    }

    for (i = 0; i < MAX_PLAYER_COUNT; i++)
    {
        mp_char_cur_select_player[i] = portMpCharPos(player_char[i]);   /* positions in the shown order */
        mp_char_prev_select_player[i] = portMpCharPos(player_char[i]);
        portMpSelHeadOpen(i);
        mp_char_select_scroll_offset[i] = 0;
        player_has_selected_char[i] = 0;
        size_mp_select_image_player[i] = 0;
    }

    load_walletbond();
}


//********************************************************************************************************
//MULTIPLAYER CHARACTER SELECT
//********************************************************************************************************

void update_menu0F_mpcharsel(void) 
{
    return;
}



// Address 0x7F011ED4 NTSC
void interface_menu0F_mpcharsel(void)
{
    s32 numplayers;
    s32 padding;
    s32 ready_players;
    s32 padding2;
    s32 i;
    s32 temp_v1_3;
    s32 step30 = 1;   /* 1 = the held / animated steps may advance this call */

    numplayers = MP_SETUP_MENU_ROWS();
    ready_players = 0;
    viSetFovY(FOV_Y_F);
    viSetAspect(ASPECT_RATIO_SD);
    viSetZRange(100.0f, 10000.0f);
    viSetUseZBuf(0);

    { /* Run this screen's scroll slide, portrait grow / shrink and stick-held
       * step at 60 Hz whatever the tick rate (g_ClockTimer fields, a stall
       * still counts as one step). Edge presses (D-pad, C, A, B) are not gated,
       * so a press is never lost. */
        step30 = (g_ClockTimer > 0);
    }

    for (i = 0; i < numplayers; i++)
    {
        if (player_has_selected_char[i])
        {
            if (step30 && (size_mp_select_image_player[i] < 0xb) && (mp_char_prev_select_player[i] == mp_char_cur_select_player[i]))
            {
                size_mp_select_image_player[i] = size_mp_select_image_player[i] + 1;
            }

            if (joyGetButtonsPressedThisFrame(i, B_BUTTON))
            {
                player_has_selected_char[i] = 0;
                sndPlaySfx((struct ALBankAlt_s *) g_musicSfxBufferPtr, DOOR_METAL_CLOSE2_SFX, NULL);
            }
        }

        if (player_has_selected_char[i] == 0 && size_mp_select_image_player[i] > 0)
        {
            if (step30)
            {
                size_mp_select_image_player[i] = size_mp_select_image_player[i] - 1;
            }
        }
        else if (player_has_selected_char[i] == 0)
        {
            if (portMpSelHeadInput(i))
            {   /* the head row above the characters has the cursor: left / right were its own */
            }
            else if (joyGetButtonsPressedThisFrame(i, L_JPAD|L_CBUTTONS)) // 0x202
            {
                if (mp_char_cur_select_player[i] > 0)
                {
                    mp_char_cur_select_player[i]--;
                }
            }
            else if (joyGetButtonsPressedThisFrame(i, R_JPAD|R_CBUTTONS)) // 0x101
            {
                if (mp_char_cur_select_player[i] < (num_chars_selectable_mp - 1))
                {
                    mp_char_cur_select_player[i]++;
                }
            }
            else if (joyGetButtonsPressedThisFrame(i, A_BUTTON|Z_TRIG|START_BUTTON)) // 0xb000
            {
                if (get_players_who_have_selected_mp_char(portMpCharAt(mp_char_cur_select_player[i])) == 0)
                {
                    player_char[i] = portMpCharAt(mp_char_cur_select_player[i]);
                    portMpSelHeadCommit(i);
                    size_mp_select_image_player[i] = 1;
                    player_has_selected_char[i] = 1;

                    sndPlaySfx((struct ALBankAlt_s *) g_musicSfxBufferPtr, DOOR_METAL_CLOSE2_SFX, NULL);
                }
            }
            else if (portMpSelHeadFocus(i))
            {   /* (A / B fell through to here from the head row: nothing for the stick) */
            }
            else if (joyGetStickXInRange(i, -2, 1) > 0)
            {
                if (step30 && mp_char_select_scroll_offset[i] == 0 && MPCHARSEL_SLIDE_IDLE(i))
                {
                    if (mp_char_cur_select_player[i] < (num_chars_selectable_mp - 1))
                    {
                        mp_char_cur_select_player[i]++;
                    }
                }
            }
            else if (step30 && (joyGetStickXInRange(i, -2, 1) < -1) && (mp_char_select_scroll_offset[i] == 0) && MPCHARSEL_SLIDE_IDLE(i))
            {
                if (mp_char_cur_select_player[i] > 0)
                {
                    mp_char_cur_select_player[i]--;
                }
            }
        }

        temp_v1_3 = (mp_char_prev_select_player[i] * 0x54) + mp_char_select_scroll_offset[i];

        if (!step30)
        {
            /* between 30 Hz steps: the slide holds where it is */
        }
        else if (mp_char_cur_select_player[i] * 0x54 < temp_v1_3)
        {
            mp_char_select_scroll_offset[i] -= 0xc;
            if (mp_char_select_scroll_offset[i] < 0)
            {
                mp_char_select_scroll_offset[i] += 0x54;
                mp_char_prev_select_player[i]--;
            }
        }
        else if (temp_v1_3 < mp_char_cur_select_player[i] * 0x54)
        {
            mp_char_select_scroll_offset[i] += 0xC;
            if (mp_char_select_scroll_offset[i] >= 0x54)
            {
                mp_char_select_scroll_offset[i] -= 0x54;
                mp_char_prev_select_player[i]++;
            }
        }

        if (player_has_selected_char[i] != 0 && size_mp_select_image_player[i] == 0xb)
        {
            ready_players++;
        }
    }

    disable_all_switches(walletinst[0]);
    set_item_visibility_in_objinstance(walletinst[0], SW_TABS, 1);
    set_item_visibility_in_objinstance(walletinst[0], SW_BLANK, 1);
    frontUpdateControlStickPosition();

    if (portMpWaitScreenExitPressed(numplayers))
    {
        sndPlaySfx((struct ALBankAlt_s *) g_musicSfxBufferPtr, DOOR_METAL_CLOSE2_SFX, NULL);
        frontChangeMenu(MENU_MP_OPTIONS, 0);
    }
    else
    if (ready_players == numplayers)
    {
        frontChangeMenu(MENU_MP_OPTIONS, 0);
    }
}


s32 frontCalculateCharacterImageAlpha(s32 arg0, s32 arg1, s32 arg2)
{
    if ((arg1 >= arg0) || (arg0 >= arg2))
    {
        return 0;
    }

    if (arg0 < (arg1 + 0x28))
    {
        return 0xF - ((arg1 - arg0) * 6);
    }

    if ((arg2 - 0x28) < arg0)
    {
        return 0xF - ((arg0 - arg2) * 6);
    }

    return 0xFF;
}


/* CHARACTER PICTURES (Murk 2026-12-18): Data/Textures/Base/Characters/<name>.png replaces a
 * character's portrait (Characters/HD/ with the Hires MP Images tweak; port_textures.c
 * portTexCharPicture, docs/port/external-assets.md "Character pictures"). The file for row c:
 *  1. the row's name in lower case ("xenia", "russian soldier") - any cart;
 *  2. the name through kAlias: the guard rows whose names say (M) / (F) / 1 / 2, as the port
 *     and Tournament Edition write them, and TE's repeated names ("Civilian (M)" five times,
 *     "Siberian Guard" twice) by their place among the rows of that name - any cart;
 *  3. on the stock cart (TE's lists are overlaid on it), the row's ROM photo: the cast,
 *     whatever their outfit ("bond" for every Brosnan row; TE's 17th photo is Lazenby's).
 * A mod cart gets 1 and 2 only: its photo slots may hold someone else. Body files are no key:
 * TE renames them (C23Z). */
static void mpCharPictureKey(s32 c, char *key, s32 len)
{
    const char *nm = portMpCharName(c);
    s32 i;

    for (i = 0; nm != NULL && i < len - 1 && nm[i] != '\0' && nm[i] != '\n'; i++)
    {
        key[i] = (nm[i] >= 'A' && nm[i] <= 'Z') ? (char) (nm[i] + 0x20) : nm[i];
    }
    key[i] = '\0';
}

static struct sImageTableEntry *mpCharPicture(s32 c, s32 *n)
{
    extern struct sImageTableEntry *portTexCharPicture(const char *name, s32 hd, s32 *n);   /* port_textures.c */
    static const char *const kPhoto[] = {
        [IMG_MPC_BROSNAN] = "bond",  [IMG_MPC_MOORE] = "moore",         [IMG_MPC_DALTON] = "dalton",
        [IMG_MPC_CONNERY] = "connery", [IMG_MPC_BORIS] = "boris",       [IMG_MPC_OURUMOV] = "ourumov",
        [IMG_MPC_TREVELYAN] = "006", [IMG_MPC_VALENTIN] = "valentine",  [IMG_MPC_XENIA] = "xenia",
        [IMG_MPC_NATALYA] = "nat",   [IMG_MPC_BARON] = "baron",         [IMG_MPC_JAWS] = "jaws",
        [IMG_MPC_MAYDAY] = "mayday", [IMG_MPC_ODDJOB] = "oddjob",       [IMG_MPC_RANDOM] = NULL,
        [IMG_MPC_MISHKIN] = "miskin",
        [IMG_MPC_MISHKIN + 1] = "lazenby",   /* Tournament Edition's 17th photo */
    };
    static const struct { const char *name; s32 nth; const char *file; } kAlias[] = {   /* nth 0 = any */
        { "scientist (m)", 0, "scientist (a)" },          { "scientist (f)", 0, "scientist (b)" },
        { "civilian (f)", 0, "civilian (a)" },
        { "civilian (m) 1", 0, "civilian (b)" },          { "civilian (m) 2", 0, "civilian (c)" },
        { "civilian (m) 3", 0, "civilian (d)" },
        { "civilian (m)", 1, "civilian (b)" },            { "civilian (m)", 2, "civilian (c)" },
        { "civilian (m)", 3, "civilian (d)" },
        { "siberian guard 1", 0, "siberian guard (a)" },  { "siberian guard 2", 0, "siberian guard (b)" },
        { "siberian guard", 1, "siberian guard (a)" },    { "siberian guard", 2, "siberian guard (b)" },
        { "moonraker elite (m)", 0, "moonraker elite (a)" }, { "moonraker elite (f)", 0, "moonraker elite (b)" },
    };
    const s32 hd = portMpCharHiRes();
    struct sImageTableEntry *e;
    char key[40];
    s32 i;

    if (c < 0 || c >= portMpCharCount())
    {
        return NULL;
    }
    mpCharPictureKey(c, key, sizeof(key));
    if ((e = portTexCharPicture(key, hd, n)) != NULL)
    {
        return e;
    }
    for (i = 0; i < (s32) (sizeof(kAlias) / sizeof(kAlias[0])); i++)
    {
        if (strcmp(key, kAlias[i].name) == 0)
        {
            s32 nth = 1, r;

            for (r = 0; kAlias[i].nth != 0 && r < c; r++)
            {   /* its place among the rows of this name */
                char other[40];

                mpCharPictureKey(r, other, sizeof(other));
                nth += (strcmp(other, key) == 0);
            }
            if (kAlias[i].nth == 0 || kAlias[i].nth == nth)
            {
                return portTexCharPicture(kAlias[i].file, hd, n);
            }
        }
    }
    {
        const s32 photo = mp_chr_setup[c].select_photo;

        if (photo >= 0 && photo < (s32) (sizeof(kPhoto) / sizeof(kPhoto[0])) && kPhoto[photo] != NULL)
        {
            return portTexCharPicture(kPhoto[photo], hd, n);
        }
    }
    return NULL;
}

/* row c's character picture over x [xl, xr], y [yb, yt] of the portrait's frame (y runs up), the
 * part of the picture from v0 to v1 of its height (0 = the bottom), colour times `shade`, opacity
 * `alpha`, faded out towards fadel / fader as the carousel's portraits are when fadel < fader
 * (frontCalculateCharacterImageAlpha). NULL = no picture: draw the ROM's. */
static Gfx *mpCharPictureDraw(Gfx *DL, s32 row, s32 xl, s32 xr, s32 yb, s32 yt, f32 v0, f32 v1, s32 shade, s32 alpha,
                              s32 fadel, s32 fader)
{
    const s32 step = 63;   /* port_textures.c: tiles of 64 texels share their edge one */
    s32 n = 0, r, c;
    struct sImageTableEntry *tiles = mpCharPicture(row, &n);
    f32 lo, hi;

    if (tiles == NULL || n <= 0 || v1 <= v0)
    {
        return NULL;
    }
    lo = v0 * (f32) (n * step);   /* the crop in texels from the bottom */
    hi = v1 * (f32) (n * step);
    for (r = 0; r < n; r++)
    {
        const f32 t0 = (f32) (r * step) > lo ? (f32) (r * step) : lo;
        const f32 t1 = (f32) ((r + 1) * step) < hi ? (f32) ((r + 1) * step) : hi;
        const s32 ya = yb + (s32) ((t0 - lo) * (f32) (yt - yb) / (hi - lo) + 0.5f);
        const s32 yz = yb + (s32) ((t1 - lo) * (f32) (yt - yb) / (hi - lo) + 0.5f);

        if (t1 <= t0)
        {
            continue;
        }
        for (c = 0; c < n; c++)
        {
            Vertex *v = dynAllocateVertices(4);
            const s32 xa = xl + (xr - xl) * c / n;
            const s32 xz = xl + (xr - xl) * (c + 1) / n;
            s32 k;

            for (k = 0; k < 4; k++)
            {   /* 0 bottom left, 1 bottom right, 2 top left, 3 top right */
                const s32 x = (k & 1) ? xz : xa;

                v[k].coord.AsArray[0] = x;
                v[k].coord.AsArray[1] = (k & 2) ? yz : ya;
                v[k].coord.AsArray[2] = -5;
                v[k].index = 0;
                /* 64 a texel: what Rare's tiles use (0x1000 across 64 steps); 32 showed a quarter */
                v[k].s = (k & 1) ? step * 64 : 0;
                v[k].t = (s16) ((((k & 2) ? t1 : t0) - (f32) (r * step)) * 64.0f + 0.5f);
                v[k].r = v[k].g = v[k].b = shade;
                v[k].a = (fadel < fader) ? frontCalculateCharacterImageAlpha(x, fadel, fader) : alpha;
            }
            gSPVertex(DL++, v, 4, 0);
            texSelect(&DL, &tiles[r * n + c], 2, 0, 0);
            gSP1Triangle(DL++, 0, 1, 2, 0);
            gSP1Triangle(DL++, 2, 1, 3, 0);
        }
    }
    return DL;
}

// Address 0x7F01231C NTSC
Gfx *frontRenderCharacterPortrait(Gfx *DL, s32 arg1, s32 arg2, s32 arg3, s32 arg4, s32 arg5, s32 arg6)
{
    Mtx* spD4;
    Mtx* spD0;
    Vertex* spCC;
    s32 padding[26];
    u32 var_s2;
    u32 var_s3;
    s32 sp58;
    s32 sp54;
    s32 sp50;
    s32 var_v0;
    s32 selected_photo;
    s32 vtx_index;
    struct MP_selectable_chars *mpc;
    struct sImageTableEntry *simage;
    s32 j;
    s32 i;

    spD4 = dynAllocateMatrix();
    spD0 = dynAllocateMatrix();
    spCC = dynAllocateVertices(16);
    DL = microcode_constructor(DL);

    guOrtho(spD4, 0.0f, 440.0f, 0.0f, 330.0f, 1.0f, 10.0f, 1.0f);
    guRotate(spD0, 3.1415927f, 1.0f, 0.0f, 0.0f);

    vtx_index = 0;

    for (i = 0; i < 4; i++)
    {
        sp58 = arg6 + 0x23;
        sp54 = 0x14A - arg4;
        sp50 = arg6 + 0x2a;

        for (j = 0; j < 4; j++)
        {
            var_s3 = (j >= 2) ? j - 1 : j;
            var_s2 = (i >= 2) ? i - 1 : i;

            if ((get_players_who_have_selected_mp_char(arg5)) && (arg6 == 0))
            {
                var_v0 = 0x6E;
            }
            else
            {
                var_v0 = 0xFF;
            }

            spCC[vtx_index].coord.AsArray[0] = ((var_s3 - 1) * sp58) + arg3;
            spCC[vtx_index].coord.AsArray[1] = sp54 + ((var_s2 - 1) * sp50) + arg6;
            spCC[vtx_index].coord.AsArray[2] = -5;
            spCC[vtx_index].index = 0;

            if (j & 1)
            {
                spCC[vtx_index].s = 0x1000;
            }
            else
            {
                spCC[vtx_index].s = 0;
            }

            if (i & 1)
            {
                spCC[vtx_index].t = 0x1000;
            }
            else
            {
                spCC[vtx_index].t = 0;
            }

            spCC[vtx_index].r = var_v0;
            spCC[vtx_index].g = var_v0;
            spCC[vtx_index].b = var_v0;

            if (arg6 == 0)
            {
                spCC[vtx_index].a = frontCalculateCharacterImageAlpha(spCC[vtx_index].coord.AsArray[0], arg1, arg2);
            }
            else
            {
                spCC[vtx_index].a = 0xFF;
            }

            vtx_index++;
        }
    }

    gSPMatrix(DL++, OS_PHYSICAL_TO_K0(spD4), G_MTX_NOPUSH | G_MTX_LOAD | G_MTX_PROJECTION);
    gSPMatrix(DL++, OS_PHYSICAL_TO_K0(spD0), G_MTX_NOPUSH | G_MTX_LOAD | G_MTX_MODELVIEW);

    {   /* PORT: a character picture file draws over the same square instead (Murk 2026-12-18) */
        Gfx *pic = mpCharPictureDraw(DL, arg5, arg3 - sp58, arg3 + sp58, sp54 - sp50 + arg6, sp54 + sp50 + arg6, 0.0f, 1.0f,
                                     (get_players_who_have_selected_mp_char(arg5) && arg6 == 0) ? 0x6E : 0xFF, 0xFF,
                                     (arg6 == 0) ? arg1 : 0, (arg6 == 0) ? arg2 : 0);

        if (pic != NULL)
        {
            return pic;
        }
    }

    gSPVertex(DL++, spCC, 16, 0);

    selected_photo = portMpCharPhoto(arg5) * 4;
    simage = &mpcharselimages[portMpCharPhoto(arg5) * 4];
    texSelect(&DL, simage + 2, 2, 0, 2);
    gSP1Triangle(DL++, 0, 1, 4, 0);
    gSP1Triangle(DL++, 4, 1, 5, 0);

    selected_photo = portMpCharPhoto(arg5) * 4;
    simage = &mpcharselimages[portMpCharPhoto(arg5) * 4];
    texSelect(&DL, simage + 3, 2, 0, 2);
    gSP1Triangle(DL++, 2, 3, 6, 0);
    gSP1Triangle(DL++, 6, 3, 7, 0);

    selected_photo = portMpCharPhoto(arg5) * 4;
    simage = &mpcharselimages[portMpCharPhoto(arg5) * 4];
    texSelect(&DL, simage + 0, 2, 0, 2);
    gSP1Triangle(DL++, 8, 9, 12, 0);
    gSP1Triangle(DL++, 12, 9, 13, 0);

    selected_photo = portMpCharPhoto(arg5) * 4;
    simage = &mpcharselimages[portMpCharPhoto(arg5) * 4];
    texSelect(&DL, simage + 1, 2, 0, 2);
    gSP1Triangle(DL++, 10, 11, 14, 0);
    gSP1Triangle(DL++, 14, 11, 15, 0);

    return DL;
}


Gfx *constructor_menu0F_mpcharsel(Gfx *DL)
{
    s32 numplayers;
    s32 playernum;
    u8 *text;
    s32 panel_left;  // X position where the portraits completely fade out on the left.
    s32 panel_top;   
    s32 panel_width; // Width of the character portrait panel (1 panel per player)
    s32 grid_offset; // Distance between the portrait panels
    s32 stackpad;
    s32 stackpad2;
    s32 portrait_y_base;
    s32 select_char_height;
    s32 select_char_width;
    s32 select_char_x;
    s32 select_char_y;
    s32 panel_center_x;
    s32 name_height;
    s32 name_width;
    s32 name_x;
    s32 name_y;

    numplayers = MP_SETUP_MENU_ROWS();

    DL = viSetFillColor(DL, 0, 0, 0);
    DL = viFillScreen(DL);
    DL = frontSetupMenuBackground(DL);
    DL = microcode_constructor(DL);
    DL = microcode_constructor_related_to_menus(DL, 0x26, 0xA9, 0x184, 0xAB, 0x90);

    if (numplayers >= 3)
    {
        DL = microcode_constructor_related_to_menus(DL, 0xD4, 0x1E, 0xD6, 0x136, 0x80);
    }

    for (playernum = 0; playernum < numplayers; playernum++)
    {
        panel_top = 0;

        if (numplayers == 2)
        {
            panel_left = 0x26;
            panel_width = 0x15E;
            grid_offset = (playernum > 0) ? (0x8C) : (0);
            panel_top = grid_offset + 0x1E;
        }
        else
        {
            panel_width = 0xAF;
            grid_offset = (playernum >= 2) ? (0x8C) : (0);
            panel_top = grid_offset + 0x1E;
            grid_offset = (playernum & 1) ? (0xAF) : (0);
            panel_left = grid_offset + 0x26;
        }
        
        gDPSetScissor(DL++, G_SC_NON_INTERLACE, (panel_left + 6), panel_top + 5, (panel_left + panel_width - 6), (panel_top + 0x8C - 5));

        panel_center_x = (panel_width >> 1) + panel_left;

        if (!portMpSelHeadRowOn(playernum) && ((player_has_selected_char[playernum] == 0) && (size_mp_select_image_player[playernum] == 0)))
        {
            text = langGet(getStringID(LTITLE, TITLE_STR_85_SELECTCHARACTER));
            textMeasure(&select_char_height, &select_char_width, text, ptrFontZurichBoldChars, ptrFontZurichBold, 0);
            select_char_x = panel_center_x - (select_char_width >> 1);
            select_char_y = panel_top + 5;
            DL = microcode_constructor(DL);
            DL = frontPrintText(DL, &select_char_x, &select_char_y, (s8 *) text, ptrFontZurichBoldChars, ptrFontZurichBold, 0xFF, viGetX(), viGetY(), 0, 0);
        }
        
        text = (u8 *) portMpSelNameText(playernum);   /* the character, + the head picked on the row above */
        textMeasure(&name_height, &name_width, text, ptrFontZurichBoldChars, ptrFontZurichBold, 0);
        portrait_y_base = panel_top;
        name_x = panel_center_x - (name_width >> 1);
        name_y = (portrait_y_base + 0x46) + 0x32;
        DL = microcode_constructor(DL);
        DL = frontPrintText(DL, &name_x, &name_y, (s8 *) text, ptrFontZurichBoldChars, ptrFontZurichBold, 0xFF, viGetX(), viGetY(), 0, 0);
        DL = portMpSelHeadRowDraw(DL, playernum, panel_center_x, panel_top + 13);   /* the heads, above the characters */
        DL = frontRenderCharacterPortrait(DL, panel_left + 0xD, (panel_left + panel_width) - 0xE, panel_center_x - mp_char_select_scroll_offset[playernum], portrait_y_base + 0x46, portMpCharAt(mp_char_prev_select_player[playernum]), size_mp_select_image_player[playernum]);

        if (((player_has_selected_char[playernum] == 0) && (size_mp_select_image_player[playernum] == 0)) || (mp_char_prev_select_player[playernum] != mp_char_cur_select_player[playernum]))
        {
            if (mp_char_prev_select_player[playernum] >= 3)
            {
                DL = frontRenderCharacterPortrait(DL, panel_left + 0xD, (panel_left + panel_width) - 0xE, (panel_center_x - mp_char_select_scroll_offset[playernum]) - 0xFC, portrait_y_base + 0x46, portMpCharAt(mp_char_prev_select_player[playernum] - 3), size_mp_select_image_player[playernum]);
            }

            if (mp_char_prev_select_player[playernum] >= 2)
            {
                DL = frontRenderCharacterPortrait(DL, panel_left + 0xD, (panel_left + panel_width) - 0xE, (panel_center_x - mp_char_select_scroll_offset[playernum]) - 0xA8, portrait_y_base + 0x46, portMpCharAt(mp_char_prev_select_player[playernum] - 2), size_mp_select_image_player[playernum]);
            }

            if (mp_char_prev_select_player[playernum] >= 1)
            {
                DL = frontRenderCharacterPortrait(DL, panel_left + 0xD, (panel_left + panel_width) - 0xE, (panel_center_x - mp_char_select_scroll_offset[playernum]) - 0x54, portrait_y_base + 0x46, portMpCharAt(mp_char_prev_select_player[playernum] - 1), size_mp_select_image_player[playernum]);
            }

            if (mp_char_prev_select_player[playernum] < (num_chars_selectable_mp - 1))
            {
                DL = frontRenderCharacterPortrait(DL, panel_left + 0xD, (panel_left + panel_width) - 0xE, (panel_center_x - mp_char_select_scroll_offset[playernum]) + 0x54, portrait_y_base + 0x46, portMpCharAt(mp_char_prev_select_player[playernum] + 1), size_mp_select_image_player[playernum]);
            }

            if (mp_char_prev_select_player[playernum] < (num_chars_selectable_mp - 2))
            {
                DL = frontRenderCharacterPortrait(DL, panel_left + 0xD, (panel_left + panel_width) - 0xE, (panel_center_x - mp_char_select_scroll_offset[playernum]) + 0xA8, portrait_y_base + 0x46, portMpCharAt(mp_char_prev_select_player[playernum] + 2), size_mp_select_image_player[playernum]);
            }

            if (mp_char_prev_select_player[playernum] < (num_chars_selectable_mp - 3))
            {
                DL = frontRenderCharacterPortrait(DL, panel_left + 0xD, (panel_left + panel_width) - 0xE, (panel_center_x - mp_char_select_scroll_offset[playernum]) + 0xFC, portrait_y_base + 0x46, portMpCharAt(mp_char_prev_select_player[playernum] + 3), size_mp_select_image_player[playernum]);
            }
        }
    }

    DL = combiner_bayer_lod_perspective(DL);

    return DL;
}


//********************************************************************************************************
//MULTIPLAYER HANDICAP
//********************************************************************************************************
void init_menu10_mphandicap(void)
{
    s32 i = 0;
    tab_start_selected = FALSE;
    tab_next_selected = FALSE;
    tab_prev_selected = FALSE;
    tab_prev_highlight = FALSE;
    tab_next_highlight = FALSE;
    tab_start_highlight = FALSE;
    for (i = 0; i < MAX_PLAYER_COUNT; i++) {
        player_has_selected_char[i] = FALSE;
        dword_CODE_bss_80069760[i] = 0;
    }
    load_walletbond();
}

void update_menu10_mphandicap(void) 
{
    return;
}


// Address 0x7F012EC4 NTSC
void interface_menu10_mphandicap(void)
{
    s32 sp44;
    s32 i;
    s32 var_fp;

    sp44 = MP_SETUP_MENU_ROWS();
    var_fp = 0;
    viSetFovY(FOV_Y_F);
    viSetAspect(ASPECT_RATIO_SD);
    viSetZRange(100.0f, 10000.0f);
    viSetUseZBuf(0);

    for (i = 0; i < sp44; i++)
    {
        if (player_has_selected_char[i] && joyGetButtonsPressedThisFrame(i, B_BUTTON))
        {
            player_has_selected_char[i] = 0;
            sndPlaySfx((struct ALBankAlt_s *) g_musicSfxBufferPtr, DOOR_METAL_CLOSE2_SFX, NULL);
        }

        if (player_has_selected_char[i] == 0)
        {
            // 0x202
            if (joyGetButtonsPressedThisFrame(i, L_JPAD|L_CBUTTONS) || ((joyGetStickXInRange(i, -2, 1) < -1) && dword_CODE_bss_80069760[i] != 0))
            {
                if (player_handicap[i] > 0)
                {
                    player_handicap[i]--;
                }
            }
            // 0x101
            else if (joyGetButtonsPressedThisFrame(i, R_JPAD|R_CBUTTONS) || ((joyGetStickXInRange(i, -2, 1) > 0) && dword_CODE_bss_80069760[i] != 0))
            {
                if (player_handicap[i] < 0xA)
                {
                    player_handicap[i]++;
                }
            }
            else if (joyGetButtonsPressedThisFrame(i, A_BUTTON|Z_TRIG|START_BUTTON)) // 0xb000
            {
                player_has_selected_char[i] = 1;
                sndPlaySfx((struct ALBankAlt_s *) g_musicSfxBufferPtr, DOOR_METAL_CLOSE2_SFX, NULL);
            }

            if ((joyGetStickXInRange(i, -2, 1) == -1) || (joyGetStickXInRange(i, -2, 1) == 0))
            {
                dword_CODE_bss_80069760[i] = 1;
            }
            else
            {
                dword_CODE_bss_80069760[i] = 0;
            }
        }

        if (player_has_selected_char[i] != 0)
        {
            var_fp++;
        }
    }

    disable_all_switches(walletinst[0]);
    set_item_visibility_in_objinstance(walletinst[0], SW_TABS, 1);
    set_item_visibility_in_objinstance(walletinst[0], SW_BLANK, 1);
    frontUpdateControlStickPosition();

    if (portMpWaitScreenExitPressed(sp44))
    {
        sndPlaySfx((struct ALBankAlt_s *) g_musicSfxBufferPtr, DOOR_METAL_CLOSE2_SFX, NULL);
        frontChangeMenu(MENU_MP_OPTIONS, 0);
    }
    else
    if (var_fp == sp44)
    {
        frontChangeMenu(MENU_MP_OPTIONS, 0);
    }
}


// Address 0x7F01317C NTSC
Gfx * constructor_menu10_mphandicap(Gfx *DL)
{
    s32 spCC;
    s32 i; // spE0
    u8 *text;
    s32 var_s3;
    s32 var_s5;
    s32 var_v1;
    u8 *text2;
    s32 padding4;
    s32 padding1;
    s32 var_s2;
    s32 spA4;
    s32 spA0;
    s32 sp9C;
    s32 sp98;
    s32 padding2;
    s32 sp90;
    s32 sp8C;
    s32 sp88;
    s32 sp84;
    s32 padding5;

    spCC = MP_SETUP_MENU_ROWS();

    DL = viSetFillColor(DL, 0, 0, 0);
    DL = viFillScreen(DL);
    DL = frontSetupMenuBackground(DL);
    DL = microcode_constructor(DL);
    DL = microcode_constructor_related_to_menus(DL, 0x26, 0xA9, 0x184, 0xAB, 0x90);

    if (spCC >= 3)
    {
        DL = microcode_constructor_related_to_menus(DL, 0xD4, 0x1E, 0xD6, 0x136, 0x80);
    }

    for (i = 0; i < spCC; i++)
    {
        padding4 = player_has_selected_char[i];
        padding1 = player_handicap[i];

        var_s2 = 0;

        if (spCC == 2)
        {
            var_s3 = 0x26;
            var_s5 = 0x15E;
            var_v1 = (i > 0) ? 0x8C : 0;
            var_s2 = (var_v1) + 0x1E;
        }
        else
        {
            var_s5 = 0xAF;
            var_v1 = (i >= 2) ? 0x8C : 0;
            var_s2 = (var_v1) + 0x1E;
            var_v1 = (i & 1) ? 0xAF : 0;
            var_s3 = (var_v1) + 0x26;
        }

        gDPSetScissor(DL++, G_SC_NON_INTERLACE, (var_s3 + 6), var_s2 + 5, (var_s3 + var_s5 - 6), (var_s2 + 0x8C - 5));

        padding2 = ((var_s5 >> 1) + var_s3);
        padding5 = var_s2 + 0x46;

        if (player_has_selected_char[i] == 0)
        {
            text = langGet(getStringID(LTITLE, TITLE_STR_86_SELECTHANDICAP));
            textMeasure(&spA4, &spA0, text, ptrFontZurichBoldChars, ptrFontZurichBold, 0);

            sp9C = padding2 - (spA0 >> 1);
            sp98 = padding5 - (spA4 >> 1) - 0xf;

            DL = microcode_constructor(DL);
            DL = frontPrintText(DL, &sp9C, &sp98, (s8*)text, ptrFontZurichBoldChars, ptrFontZurichBold, 0xFF, viGetX(), viGetY(), 0, 0);
        }

        {
            text2 = langGet(MP_handicap_table[player_handicap[i]].text_preset);
            textMeasure(&sp90, &sp8C, text2, ptrFontZurichBoldChars, ptrFontZurichBold, 0);
            sp88 = padding2 - (sp8C >> 1);
            sp84 = padding5 - (sp90 >> 1) + 0xf;

            DL = microcode_constructor(DL);
            DL = frontPrintText(DL, &sp88, &sp84, (s8*)text2, ptrFontZurichBoldChars, ptrFontZurichBold, 0xFF, viGetX(), viGetY(), 0, 0);
        }
    }

    DL = combiner_bayer_lod_perspective(DL);

    return DL;
}


//********************************************************************************************************
//MULTIPLAYER CONTROL OPTIONS
//********************************************************************************************************
void init_menu11_mpcontrol(void)
{
    s32 i;
    tab_start_selected = FALSE;
    tab_next_selected = FALSE;
    tab_prev_selected = FALSE;
    tab_prev_highlight = FALSE;
    tab_next_highlight = FALSE;
    tab_start_highlight = FALSE;

    for (i = 0; i < MAX_PLAYER_COUNT; i++) {
        player_has_selected_char[i] = FALSE;
        dword_CODE_bss_80069760[i] = 0;
    }

    load_walletbond();
    portPpoInit();   /* PORT: this menu is PLAYER OPTIONS - see the block above */
}

void update_menu11_mpcontrols(void) {
    return;
}


// Address 0x7F013608 NTSC
// Address 0x7F013648 NTSC-J
void interface_menu11_mpcontrols(void)
{
    s32 sp44;
    s32 i;
    s32 var_fp;

    sp44 = MP_SETUP_MENU_ROWS();
    var_fp = 0;
    viSetFovY(FOV_Y_F);
    viSetAspect(ASPECT_RATIO_SD);
    viSetZRange(100.0f, 10000.0f);
    viSetUseZBuf(0);

    /* PORT: this menu is PLAYER OPTIONS and Rare's control
     * style picker below is not reached. A player's style is their Style row
     * now - [input] padN_style, which already outranked this screen's
     * controlstyle_player[] (options.c cur_player_get_control_type). */
    portPpoInterface();
    return;

#if defined(BUGFIX_R1)
    #define MAYBE_OR_JOYCOUNT_NOT_4 || joyGetControllerCount() != 4
    #define MAYBE_AND_JOYCOUNT_4 && joyGetControllerCount() == 4
#else
    #define MAYBE_OR_JOYCOUNT_NOT_4
    #define MAYBE_AND_JOYCOUNT_4
#endif


    for (i = 0; i < sp44; i++)
    {
        if (player_has_selected_char[i] && joyGetButtonsPressedThisFrame(i, B_BUTTON))
        {
            player_has_selected_char[i] = 0;
            sndPlaySfx((struct ALBankAlt_s *) g_musicSfxBufferPtr, DOOR_METAL_CLOSE2_SFX, NULL);
        }

        if (player_has_selected_char[i] == 0)
        {
            // 0x202
            if (joyGetButtonsPressedThisFrame(i, L_JPAD|L_CBUTTONS) || ((joyGetStickXInRange(i, -2, 1) < -1) && dword_CODE_bss_80069760[i] != 0))
            {
                // if greater than 0
                if (controlstyle_player[i] > CONTROLLER_CONFIG_HONEY)
                {
                    /* TWIN STICK (joy_port.c portJoyTwinStickCapable): the
                     * N64's 2.x two-pad coupling below exists because a 2.x
                     * player uses a second pad slot. A controller with its own
                     * right stick uses none, so any such player can pick 1.1 ..
                     * 2.4 freely; other pads keep the vanilla rules. */
                    // ... OR PLAYER_1 is 1.x OR controlstyle_player[i] is 1 + 2.x
                    if ((sp44 != 2) || (i != PLAYER_2) MAYBE_OR_JOYCOUNT_NOT_4 || (controlstyle_player[PLAYER_1] < CONTROLLER_CONFIG_PLENTY) || (controlstyle_player[i] >= CONTROLLER_CONFIG_GALORE)
                        || portJoyTwinStickCapable(PLAYER_1) || portJoyTwinStickCapable(i)
                        )
                    {
                        controlstyle_player[i]--;
                    }

                    // ... AND PLAYER_1 is 1.x AND PLAYER_2 is 2.x
                    if ((sp44 == 2) && (i == PLAYER_1) MAYBE_AND_JOYCOUNT_4 && (controlstyle_player[PLAYER_1] < CONTROLLER_CONFIG_PLENTY) && (controlstyle_player[PLAYER_2] >= CONTROLLER_CONFIG_PLENTY)
                        && !portJoyTwinStickCapable(PLAYER_2)
                        )
                    {
                        // PLAYER_2 is 1.1
                        controlstyle_player[PLAYER_2] = CONTROLLER_CONFIG_HONEY;
                    }
                }
            }
            // 0x101
            else if (joyGetButtonsPressedThisFrame(i, R_JPAD|R_CBUTTONS) || ((joyGetStickXInRange(i, -2, 1) > 0) && dword_CODE_bss_80069760[i] != 0))
            {
                // ... controlstyle_player[i] is 2.x
                if (((sp44 == 2) && (i == PLAYER_1) MAYBE_AND_JOYCOUNT_4) || controlstyle_player[i] >= CONTROLLER_CONFIG_PLENTY
                    || portJoyTwinStickCapable(i)
                    )
                {
                    // if controlstyle_player[i] < 2.4
                    if (controlstyle_player[i] < CONTROLLER_CONFIG_GOODHEAD)
                    {
                        controlstyle_player[i]++;

                        // ... AND PLAYER_1 is 2.1 AND PLAYER_2 is 1.x
                        if ((i == PLAYER_1) && (controlstyle_player[PLAYER_1] == CONTROLLER_CONFIG_PLENTY) && (controlstyle_player[PLAYER_2] < CONTROLLER_CONFIG_PLENTY)
                            && !portJoyTwinStickCapable(PLAYER_1)
                            )
                        {
                            // PLAYER_2 is 2.1
                            controlstyle_player[PLAYER_2] = CONTROLLER_CONFIG_PLENTY;
                        }
                    }
                }
                // else if controlstyle_player[i] < 1.45
                else if (controlstyle_player[i] < CONTROLLER_CONFIG_GOODNIGHT)
                {
                    controlstyle_player[i]++;
                }

            }
            else if (joyGetButtonsPressedThisFrame(i, A_BUTTON|Z_TRIG|START_BUTTON)) // 0xb000
            {
                player_has_selected_char[i] = 1;
                sndPlaySfx((struct ALBankAlt_s *) g_musicSfxBufferPtr, DOOR_METAL_CLOSE2_SFX, NULL);
            }

#if defined(VERSION_JP) || defined(VERSION_EU)
            if (joyGetControllerCount() != 4)
            {
                if (controlstyle_player[PLAYER_1] >= CONTROLLER_CONFIG_PLENTY)
                {
                    controlstyle_player[PLAYER_1] = CONTROLLER_CONFIG_HONEY;
                }

                if (controlstyle_player[PLAYER_2] >= CONTROLLER_CONFIG_PLENTY)
                {
                    controlstyle_player[PLAYER_2] = CONTROLLER_CONFIG_HONEY;
                }
            }
#endif

            if ((joyGetStickXInRange(i, -2, 1) == -1) || (joyGetStickXInRange(i, -2, 1) == 0))
            {
                dword_CODE_bss_80069760[i] = 1;
            }
            else
            {
                dword_CODE_bss_80069760[i] = 0;
            }
        }

        if (player_has_selected_char[i] != 0)
        {
            var_fp++;
        }
    }

    disable_all_switches(walletinst[0]);
    set_item_visibility_in_objinstance(walletinst[0], SW_TABS, 1);
    set_item_visibility_in_objinstance(walletinst[0], SW_BLANK, 1);
    frontUpdateControlStickPosition();

    if (portMpWaitScreenExitPressed(sp44))
    {
        sndPlaySfx((struct ALBankAlt_s *) g_musicSfxBufferPtr, DOOR_METAL_CLOSE2_SFX, NULL);
        frontChangeMenu(MENU_MP_OPTIONS, 0);
    }
    else
    if (var_fp == sp44)
    {
        frontChangeMenu(MENU_MP_OPTIONS, 0);
    }

#undef MAYBE_OR_JOYCOUNT_NOT_4
#undef MAYBE_AND_JOYCOUNT_4
}


// Address 0x7F013980 NTSC
Gfx * constructor_menu11_mpcontrol(Gfx *DL)
{
    s32 spCC;
    s32 i; // spE0
    u8 *text;
    s32 var_s3;
    s32 var_s5;
    s32 var_v1;
    u8 *text2;
    s32 padding4;
    s32 padding1;
    s32 var_s2;
    s32 spA4;
    s32 spA0;
    s32 sp9C;
    s32 sp98;
    s32 padding2;
    s32 sp90;
    s32 sp8C;
    s32 sp88;
    s32 sp84;
    s32 padding5;

    spCC = MP_SETUP_MENU_ROWS();

    return portPpoDraw(DL);   /* PORT: PLAYER OPTIONS - see interface_menu11_mpcontrols */

    DL = viSetFillColor(DL, 0, 0, 0);
    DL = viFillScreen(DL);
    DL = frontSetupMenuBackground(DL);
    DL = microcode_constructor(DL);
    DL = microcode_constructor_related_to_menus(DL, 0x26, 0xA9, 0x184, 0xAB, 0x90);

    if (spCC >= 3)
    {
        DL = microcode_constructor_related_to_menus(DL, 0xD4, 0x1E, 0xD6, 0x136, 0x80);
    }

    for (i = 0; i < spCC; i++)
    {
        padding4 = player_has_selected_char[i];
        padding1 = controlstyle_player[i];

        var_s2 = 0;

        if (spCC == 2)
        {
            var_s3 = 0x26;
            var_s5 = 0x15E;
            var_v1 = (i > 0) ? 0x8C : 0;
            var_s2 = (var_v1) + 0x1E;
        }
        else
        {
            var_s5 = 0xAF;
            var_v1 = (i >= 2) ? 0x8C : 0;
            var_s2 = (var_v1) + 0x1E;
            var_v1 = (i & 1) ? 0xAF : 0;
            var_s3 = (var_v1) + 0x26;
        }

        gDPSetScissor(DL++, G_SC_NON_INTERLACE, (var_s3 + 6), var_s2 + 5, (var_s3 + var_s5 - 6), (var_s2 + 0x8C - 5));

        padding2 = ((var_s5 >> 1) + var_s3);
        padding5 = var_s2 + 0x46;

        if (player_has_selected_char[i] == 0)
        {
            text = langGet(getStringID(LTITLE, TITLE_STR_285_SELECTCONTROLSTYLE));
            textMeasure(&spA4, &spA0, text, ptrFontZurichBoldChars, ptrFontZurichBold, 0);

            sp9C = padding2 - (spA0 >> 1);
            sp98 = padding5 - (spA4 >> 1) - 0xf;

            DL = microcode_constructor(DL);
            DL = frontPrintText(DL, &sp9C, &sp98, (s8*)text, ptrFontZurichBoldChars, ptrFontZurichBold, 0xFF, viGetX(), viGetY(), 0, 0);
        }

        {
            text2 = langGet(MP_controller_configuration_table[controlstyle_player[i]].text_preset);
            textMeasure(&sp90, &sp8C, text2, ptrFontZurichBoldChars, ptrFontZurichBold, 0);
            sp88 = padding2 - (sp8C >> 1);
            sp84 = padding5 - (sp90 >> 1) + 0xf;

            DL = microcode_constructor(DL);
            DL = frontPrintText(DL, &sp88, &sp84, (s8*)text2, ptrFontZurichBoldChars, ptrFontZurichBold, 0xFF, viGetX(), viGetY(), 0, 0);
        }
    }

    DL = combiner_bayer_lod_perspective(DL);

    return DL;
}


//********************************************************************************************************
//MULTIPLAYER STAGE SELECT
//********************************************************************************************************
/* PORT: THE ARENA GRID is the solo mission screen's: its film strip
 * (SW_SLIDES, 5 x 4 frames centred on cursor_x/ypos_table_mission_select)
 * with Rare's MP photos drawn in the frames instead of the solo ones
 * (SW_PICS). Both photo sets are 68 x 44, so they fill the frames exactly.
 * Arena n sits in frame n, row by row; the 4 x 3 grid had no room for the cut
 * arenas. A frame past the last arena lights nothing. */
#define PORT_MPSTAGE_COLS 5
#define PORT_MPSTAGE_ROWS 4
#define PORT_MPSTAGE_PAGE (PORT_MPSTAGE_COLS * PORT_MPSTAGE_ROWS)

/* PAGES: a cart with more arenas than one grid holds pages of 20 */
static s32 port_mpstage_page;

/* the frames of the grid, by arena row */
static s16 port_mpvis[128];
static s32 port_mpvis_n;

static s32 portMpStagePages(void)
{
    return (port_mpvis_n + PORT_MPSTAGE_PAGE - 1) / PORT_MPSTAGE_PAGE;
}

/* arena row `row`'s photo, bounded by the photo table this cart has (image_bank.c);
 * out of range = the Random photo */
static struct sImageTableEntry *portMpStagePhoto(s32 row)
{
    s32 photo = multi_stage_setups[row].photo;

    if (photo < 0 || photo >= port_mp_photo_count)
    {
        photo = IMG_MP_RANDOM;
    }
    return &mpstageselimages[photo];
}

/* ---- AN ARENA'S VERSIONS ----
 * Every arena can be played as it is or mirrored: the level is mirrored while it loads
 * (port/src/level_mirror.c). A on an arena greys the grid and opens a strip of the two over it; A on
 * one picks arena and version. The version is a [session] row of port_mpcheats.c. */
extern s32 portMpCheatOptionSet(const char *key, s32 v);
extern s32 portMpCheatOptionGet(const char *key, s32 *out);

static s32 port_mpstage_pop = -1;   /* the arena whose versions are open, -1 = none */
static s32 port_mpstage_pop_hl;     /* the version under the cursor, -1 = none */
static s32 port_mpstage_pop_took;   /* this frame's buttons went to the strip */

struct portMpVer { s32 mirror; const char *label; };

/* arena `idx`'s versions into v[2]; 1 = only itself (no strip) */
static s32 portMpVerList(s32 idx, struct portMpVer v[2])
{
    v[0].mirror = 0;
    v[0].label = "Normal\n";
    v[1].mirror = 1;
    v[1].label = "Mirrored\n";
    return (idx > 0 && idx < port_mp_stage_count && multi_stage_setups[idx].stage_id > 0) ? 2 : 1;
}

static void portMpVerSet(s32 mirror)
{
    portMpCheatOptionSet("mpcheat_cart_mirror", mirror);
}

/** the picked arena's version for the setup screen: "" or " (Mirrored)" */
const char *portMpVerSuffix(void)
{
    s32 mirror = 0;
    struct portMpVer v[2];

    portMpCheatOptionGet("mpcheat_cart_mirror", &mirror);
    return (mirror && portMpVerList(MP_stage_selected, v) > 1) ? " (Mirrored)" : "";
}

/* the arena as it is: no version of another arena's stays on */
static void portMpVerPlain(void)
{
    portMpVerSet(0);
}

/** boss.c: the stage that really loads */
s32 portMpStageVersionLevel(s32 level)
{
    extern s32 portMpCheatOn(s32 id);
    extern s32 portMultiRegime(void);

    extern s32 portCoopActive(void);
    extern s32 g_portLevelMirrorMatch;   /* level_mirror.c: this stage loads mirrored */

    g_portLevelMirrorMatch = 0;
    if (getenv("GE_MPMIRROR") != NULL)
    {   /* test harness: a GE_MP launch with the arena's Mirrored version */
        portMpCheatOptionSet("mpcheat_cart_mirror", atoi(getenv("GE_MPMIRROR")));
    }
    if (gamemode == GAMEMODE_MULTI && !portCoopActive() && portMpCheatOn(206))   /* a Multiplayer arena (the player count is not set this early) */
    {   /* no stage of its own for it: the level is mirrored while it loads. A recording from
         * before proto 98 keeps what its build played (the plain level) */
        s32 old = 0;
        if (!old)
        {
            g_portLevelMirrorMatch = 1;
            portConLogf("ge: mp: arena version: stage %d loads mirrored (level_mirror.c)\n", (int) level);
        }
    }
    return level;
}

/* ---- RANDOM'S POOL ----
 * A on the ? frame picks Random and opens its page, RANDOM ARENAS - a sheet
 * like SOUNDTRACK (menu_sheet.c PORT_SHEET_MPRANDOM): Mirror and Select All,
 * then a toggle for every arena. Mirror On = the roll may give an arena's
 * mirrored version. Kept in Data/Saves/random_arenas.txt, the arenas by stage id
 * and as the ones left OUT, so a new arena starts in. The roll
 * (portMpRandomRollStage) is this machine's: offline, and a host's own. */
static u8 port_mprand_off[128];      /* stage id -> 1 = not in the pool */
static s32 port_mprand_mirror = 1;
static s32 port_mprand_loaded;
static s16 port_mprand_bag[128];   /* the order (below) */
static s32 port_mprand_bagn, port_mprand_bagpos, port_mprand_last = -1;
static s32 port_mpstage_random_open;   /* A on the ? frame this frame: its page opens */
extern const char *portRootPath(const char *rel);

static void portMpRandLoad(void)
{
    FILE *f;
    char line[64];

    if (port_mprand_loaded)
    {
        return;
    }
    port_mprand_loaded = 1;
    f = fopen(portRootPath("Data/Saves/random_arenas.txt"), "r");
    while (f != NULL && fgets(line, sizeof(line), f) != NULL)
    {
        int v = 0;

        if (sscanf(line, "mirror=%d", &v) == 1) { port_mprand_mirror = v != 0; }
        else if (sscanf(line, "off=%d", &v) == 1 && v > 0 && v < 128) { port_mprand_off[v] = 1; }
    }
    if (f != NULL)
    {
        fclose(f);
    }
}

static void portMpRandSave(void)
{
    FILE *f = fopen(portRootPath("Data/Saves/random_arenas.txt"), "w");
    s32 i;

    if (f == NULL)
    {
        return;
    }
    fprintf(f, "mirror=%d\n", (int) port_mprand_mirror);
    for (i = 1; i < 128; i++)
    {
        if (port_mprand_off[i])
        {
            fprintf(f, "off=%d\n", (int) i);
        }
    }
    fclose(f);
}

static s32 portMpRandIn(s32 row)
{
    const s32 lvl = (row > 0 && row < port_mp_stage_count) ? multi_stage_setups[row].stage_id : -1;

    return row > 0 && row < port_mp_stage_count && check_if_mp_stage_unlocked(row) && !(lvl > 0 && lvl < 128 && port_mprand_off[lvl]);
}

static s32 portMpRandCount(void)
{
    s32 row, n = 0;

    for (row = 1; row < port_mp_stage_count; row++)
    {
        n += portMpRandIn(row);
    }
    return n;
}

/* the RANDOM ARENAS sheet's rows (menu_sheet.c): bind -1 Mirror, -3 Select All,
 * else an arena's row of the grid */
s32 portMpRandRows(void)
{
    portMpRandLoad();
    return port_mp_stage_count - 1;
}

const char *portMpRandRowLabel(s32 bind)
{
    static char text[40];
    s32 len;

    if (bind == -1) return "Mirror\n";
    if (bind == -3) return "Select All\n";
    if (bind <= 0 || bind >= port_mp_stage_count)
    {
        return "\n";
    }
    /* the cart's LONG name, in mixed case as the groups' labels above (Wreck 2026-12-09: "Mix of
     * all upper case and not" - this read the grid's short capitals name) */
    len = snprintf(text, sizeof(text) - 2, "%s", (char *) langGet(multi_stage_setups[bind].folder_text_preset));
    while (len > 0 && (text[len - 1] == '\n' || text[len - 1] == ' '))
    {
        len--;
    }
    text[len] = '\n';
    text[len + 1] = '\0';
    return text;
}

const char *portMpRandRowValue(s32 bind, s32 *on)
{
    *on = 0;
    if (bind == -3)
    {
        return "";
    }
    *on = (bind == -1) ? port_mprand_mirror : portMpRandIn(bind);
    return *on ? "ON\n" : "OFF\n";   /* a switch, as every sheet's (Rare's capitals) */
}

void portMpRandRowStep(s32 bind, s32 dir)
{
    s32 row;

    (void) dir;
    if (bind == -1)
    {
        port_mprand_mirror = !port_mprand_mirror;
    }
    else if (bind == -3)
    {   /* every arena in; all in already = every arena out */
        const s32 all = (portMpRandCount() == port_mp_stage_count - 1);

        for (row = 1; row < port_mp_stage_count; row++)
        {
            const s32 lvl = multi_stage_setups[row].stage_id;

            if (lvl > 0 && lvl < 128)
            {
                port_mprand_off[lvl] = (u8) all;
            }
        }
    }
    else if (bind > 0 && bind < port_mp_stage_count)
    {
        const s32 lvl = multi_stage_setups[bind].stage_id;

        if (lvl > 0 && lvl < 128)
        {
            port_mprand_off[lvl] = !port_mprand_off[lvl];
        }
    }
    port_mprand_bagn = 0;   /* the pool changed: the next roll makes a new order */
    portMpRandSave();
}

const char *portMpRandRowHelp(s32 bind)
{
    if (bind == -1) return "Random may pick an arena's mirrored version.";
    if (bind == -3) return "Put every arena in Random's pool, or take them all out.";
    return "On: Random may pick this arena. With none on, it picks from all.";
}

/* THE ORDER (Murk 2026-12-08: "puts the map order into a random order with no
 * repeats"): the pool shuffled; a match takes the next one; at its end a new
 * shuffle, whose first is not the arena just played. OK on the page, and any
 * change to the pool, makes a new order. */

static void portMpRandBagFill(void)
{
    const s32 any = (portMpRandLoad(), portMpRandCount());
    char text[512];
    s32 row, k, len = 0;

    port_mprand_bagn = 0;
    port_mprand_bagpos = 0;
    for (row = 1; row < port_mp_stage_count && port_mprand_bagn < 128; row++)
    {
        if (check_if_mp_stage_unlocked(row) && (any == 0 || portMpRandIn(row)))
        {
            port_mprand_bag[port_mprand_bagn++] = (s16) row;
        }
    }
    for (k = port_mprand_bagn - 1; k > 0; k--)
    {
        const s32 j = (s32) (randomGetNext() % (u32) (k + 1));
        const s16 t = port_mprand_bag[k];

        port_mprand_bag[k] = port_mprand_bag[j];
        port_mprand_bag[j] = t;
    }
    if (port_mprand_bagn > 1 && port_mprand_bag[0] == port_mprand_last)
    {   /* not the arena just played again */
        port_mprand_bag[0] = port_mprand_bag[port_mprand_bagn - 1];
        port_mprand_bag[port_mprand_bagn - 1] = (s16) port_mprand_last;
    }
    text[0] = '\0';
    for (k = 0; k < port_mprand_bagn && len < (s32) sizeof(text) - 8; k++)
    {
        len += snprintf(text + len, sizeof(text) - len, " %d", (int) port_mprand_bag[k]);
    }
    portConLogf("ge: mp: random arena order (%d):%s\n", (int) port_mprand_bagn, text);
}

/** OK on the RANDOM ARENAS page: Random is the arena, in a new order. */
/* ---- Load / Save Settings (menu_mpsetup.c) carries the arena's version and
 * Random's pool too (Murk 2026-12-09). Keys a file lacks: the version goes back
 * to the arena as built when the file names a level (a mirror must not carry
 * over to another arena), the pool stays as it is. ---- */
static s32 port_mpsetx_ver, port_mpsetx_mirror, port_mpsetx_rand;

s32 portMpSetExtraWrite(char *out, s32 size)
{
    s32 mirror = 0, k, len;

    portMpRandLoad();
    portMpCheatOptionGet("mpcheat_cart_mirror", &mirror);
    len = snprintf(out, size, "level_mirror=%d\nrandom_mirror=%d\nrandom_off=", (int) (mirror != 0), (int) port_mprand_mirror);
    for (k = 1; k < 128 && len < size - 8; k++)
    {
        if (port_mprand_off[k])
        {
            len += snprintf(out + len, size - len, "%d,", (int) k);   /* stage ids, as random_arenas.txt */
        }
    }
    len += snprintf(out + len, (len < size) ? size - len : 0, "\n");
    return len;
}

void portMpSetExtraBegin(void)
{
    port_mpsetx_ver = 0;
    port_mpsetx_mirror = 0;
    port_mpsetx_rand = 0;
}

/* 1 = the line was one of these */
s32 portMpSetExtraKey(const char *key, const char *val)
{
    if (strcmp(key, "level_mirror") == 0)
    {
        port_mpsetx_ver = 1;
        port_mpsetx_mirror = (atoi(val) != 0);
        return 1;
    }
    if (strcmp(key, "random_mirror") == 0)
    {
        portMpRandLoad();
        port_mpsetx_rand = 1;
        port_mprand_mirror = (atoi(val) != 0);
        return 1;
    }
    if (strcmp(key, "random_off") == 0)
    {
        portMpRandLoad();
        port_mpsetx_rand = 1;
        memset(port_mprand_off, 0, sizeof(port_mprand_off));
        while (val != NULL && *val >= '0' && *val <= '9')
        {
            const s32 id = atoi(val);

            if (id > 0 && id < 128)
            {
                port_mprand_off[id] = 1;
            }
            val = strchr(val, ',');
            val = (val != NULL) ? val + 1 : NULL;
        }
        return 1;
    }
    return 0;
}

static void portMpRandBagFill(void);

void portMpSetExtraEnd(s32 levelset)
{
    if (port_mpsetx_ver)
    {
        portMpVerSet(port_mpsetx_mirror);
    }
    else if (levelset)
    {
        portMpVerPlain();
    }
    if (port_mpsetx_rand)
    {
        portMpRandSave();
        portMpRandBagFill();   /* a new pool: a new order */
    }
}

void portMpRandConfirm(void)
{
    MP_stage_selected = MP_STAGE_RANDOM;
    portMpVerPlain();
    portMpRandBagFill();
}

/** Random's roll: an arena of the pool (all of them when the pool is empty) and,
 * offline, one of its versions the two switches allow. Returns its stage id. */
s32 portMpRandomRollStage(void)
{
    s32 row;
    const s32 any = (portMpRandLoad(), portMpRandCount());

    s32 tries;

    for (tries = 0; tries < 2 * 128 + 2; tries++)
    {   /* an arena the scenario cannot be played on (the order was made under another scenario): the next one */
        if (port_mprand_bagpos >= port_mprand_bagn)
        {
            portMpRandBagFill();   /* every arena of the order was played: a new order */
        }
        row = port_mprand_bag[port_mprand_bagpos++];
        if (portModeStageOk(multi_stage_setups[row].stage_id, scenario))
        {
            break;
        }
    }
    port_mprand_last = row;
    {
        const s32 mirror = port_mprand_mirror && (randomGetNext() & 1);

        portMpVerSet(mirror);
        portConLogf("ge: mp: random arena: row %d (stage %d) of %d in the pool%s\n", (int) row, (int) multi_stage_setups[row].stage_id,
                    (int) (any > 0 ? any : port_mp_stage_count - 1), mirror ? ", mirrored" : "");
    }
    return multi_stage_setups[row].stage_id;
}

static s32 portMpRowModeOk(s32 row)
{
    extern s32 portModeStageOk(s32 stage, s32 scen);   /* game_modes.c */

    return row <= 0 || row >= port_mp_stage_count || multi_stage_setups[row].stage_id < 0
           || portModeStageOk(multi_stage_setups[row].stage_id, scenario);
}

static void portMpVisBuild(void)
{
    s32 row;

    port_mpvis_n = 0;
    for (row = 0; row < port_mp_stage_count && row < 128; row++)
    {
        port_mpvis[port_mpvis_n++] = (s16) row;
    }
}

/* the frame (0-based, over all pages) that shows `row` */
static s32 portMpVisCell(s32 row)
{
    return (row > 0 && row < port_mpvis_n) ? row : 0;
}

/* RANDOM ARENAS lists the arenas as the grid shows them: the n-th (1-based) arena, 0 = no more */
s32 portMpRandRowAt(s32 n)
{
    return (n > 0 && n < port_mp_stage_count && n < 128) ? n : 0;
}

/* a frame of the grid opens a strip: an arena with versions */
static s32 portMpRowHasStrip(s32 row)
{
    struct portMpVer v[2];

    return row > 0 && row < 128 && portMpVerList(row, v) > 1;
}

/* THE STRIP IS A PIECE OF THE FILM (Murk 2026-12-08: "the same v height as the
 * level, and add the filmstrip texture"): its versions sit in frames of the
 * arena's own row, centred on the arena's column as far as the grid allows, on a strip drawn like the wallet's own -
 * black, a line of sprocket holes along each edge. */
static void portMpVerTilePos(s32 idx, s32 n, s32 k, s32 *x, s32 *y)
{
    const s32 cell = portMpVisCell(idx) % PORT_MPSTAGE_PAGE;
    const s32 col = cell % PORT_MPSTAGE_COLS, row = cell / PORT_MPSTAGE_COLS;
    s32 c0 = col - (n - 1) / 2;

    if (c0 > PORT_MPSTAGE_COLS - n)
    {
        c0 = PORT_MPSTAGE_COLS - n;
    }
    if (c0 < 0)
    {
        c0 = 0;
    }
    *x = cursor_xpos_table_mission_select[(c0 + k < PORT_MPSTAGE_COLS) ? c0 + k : PORT_MPSTAGE_COLS - 1];
    *y = cursor_ypos_table_mission_select[row];   /* the arena's own row (Murk: "on the same row as the level") */
}

/* 1 = the strip took this frame's input */
static s32 portMpVerInterface(void)
{
    struct portMpVer v[2];
    s32 n, k;

    if (port_mpstage_pop < 0)
    {
        return 0;
    }
    n = portMpVerList(port_mpstage_pop, v);
    if (joyGetButtons(PLAYER_1, START_BUTTON|Z_TRIG|A_BUTTON) == 0)
    {
        port_mpstage_pop_hl = -1;
        for (k = 0; k < n; k++)
        {
            s32 x, y;

            portMpVerTilePos(port_mpstage_pop, n, k, &x, &y);
            if ((s32) cursor_h_pos >= x - 0x23 && (s32) cursor_h_pos < x + 0x23
                && (s32) cursor_v_pos >= y - 0x21 && (s32) cursor_v_pos < y + 0x22)
            {
                port_mpstage_pop_hl = k;
            }
        }
    }
    if (joyGetButtonsPressedThisFrame(PLAYER_1, START_BUTTON|Z_TRIG|A_BUTTON))
    {
        sndPlaySfx(g_musicSfxBufferPtr, DOOR_METAL_CLOSE2_SFX, NULL);
        if (port_mpstage_pop_hl >= 0 && port_mpstage_pop_hl < n)
        {
            MP_stage_selected = port_mpstage_pop;
            portMpVerSet(v[port_mpstage_pop_hl].mirror);
            tab_next_selected = TRUE;
        }
        port_mpstage_pop = -1;   /* A off the strip closes it, nothing picked */
    }
    else if (joyGetButtonsPressedThisFrame(PLAYER_1, B_BUTTON))
    {
        sndPlaySfx(g_musicSfxBufferPtr, DOOR_METAL_CLOSE2_SFX, NULL);
        port_mpstage_pop = -1;
    }
    return 1;
}


static Gfx *portMpVerConstruct(Gfx *DL)
{
    struct portMpVer v[2];
    struct coord2d pos, half;
    struct sImageTableEntry *simage;
    s32 n, k, x, y, x0, x1, small = 0;
    static s32 shown = -1;       /* the strip the switch-on last ran for; -2 opening, -3 closing */
    static f32 field, anim;
    static s32 sx0, sx1, sy;     /* the strip's place, kept for the switch-off */
    extern s32 portListAnimStep(f32 *field, f32 *anim, s32 closing);   /* menu_sheet.c */

    if (port_mpstage_pop < 0)
    {   /* gone: the switch-off, as the drop-down lists close (Murk 2026-12-09) */
        if (shown >= 0)
        {
            shown = -3;
            field = 0.0f;
            anim = 2.0f;
        }
        if (shown != -3 || tab_next_selected || portListAnimStep(&field, &anim, 1))
        {
            shown = -1;
            return DL;
        }
    }
    else if (shown != port_mpstage_pop)
    {   /* Murk 2026-12-09: the help box's CRT switch-on, 0..1 a line, 1..2 it opens */
        if (shown != -2)
        {
            shown = -2;
            field = 0.0f;
            anim = 0.0f;
        }
        portListAnimStep(&field, &anim, 0);
        if (getenv("GE_MPVERANIM") != NULL)
        {
            anim = (f32) atof(getenv("GE_MPVERANIM"));   /* the capture harness: held part-way */
        }
        n = portMpVerList(port_mpstage_pop, v);
        portMpVerTilePos(port_mpstage_pop, n, 0, &sx0, &sy);
        portMpVerTilePos(port_mpstage_pop, n, n - 1, &sx1, &sy);
        if (anim >= 2.0f)
        {
            shown = port_mpstage_pop;
        }
    }
    if (shown < 0)
    {   /* opening or closing: the shell only */
        const f32 aw = (anim < 1.0f) ? anim : 1.0f, ah = (anim > 1.0f) ? anim - 1.0f : 0.0f;
        const s32 cx = (sx0 + sx1) / 2;
        const s32 w = (s32) ((f32) (sx1 - sx0 + 0x4A) * aw) / 2;
        s32 h = (s32) (72.0f * ah) / 2;

        if (h < 1)
        {
            h = 1;
        }
        DL = microcode_constructor(DL);
        if (w >= 2)
        {
            DL = microcode_constructor_related_to_menus(DL, cx - w, sy - h, cx + w, sy + h + 1, 0xB4AC84FF);
            DL = microcode_constructor_related_to_menus(DL, cx - w + 1, sy - h + 1, cx + w - 1, sy + h, 0x000000FF);
        }
        return microcode_constructor(DL);
    }
    n = portMpVerList(port_mpstage_pop, v);
    simage = portMpStagePhoto(port_mpstage_pop);
    portMpVerTilePos(port_mpstage_pop, n, 0, &x0, &y);
    portMpVerTilePos(port_mpstage_pop, n, n - 1, &x1, &y);
    DL = microcode_constructor(DL);
    DL = microcode_constructor_related_to_menus(DL, x0 - 0x25, y - 0x23, x1 + 0x25, y + 0x24, 0xB4AC84FF);   /* a paper edge */
    DL = microcode_constructor_related_to_menus(DL, x0 - 0x24, y - 0x22, x1 + 0x24, y + 0x23, 0x000000FF);   /* the film */
    DL = microcode_constructor(DL);
    DL = combiner_bayer_lod_perspective(DL);
    gDPSetTextureFilter(DL++, G_TF_POINT);
    {   /* THE SPROCKET HOLES ARE RARE'S TEXTURE (Murk 2026-12-08: "Use the texture please"):
         * the wallet model's own 16x16 film tile (one hole a tile, it repeats), found in the
         * model's texture list - the grid's strips are that tile on the model's SW_SLIDES part.
         * Its pitch there measures 7.4 menu units a hole. Rects only if the model has no such tile. */
        static struct sImageTableEntry film;
        const ModelFileHeader *wh = (walletinst[0] != NULL) ? walletinst[0]->obj : NULL;
        s32 t, texnum = -1;

        for (t = 0; wh != NULL && texnum < 0 && t < wh->numtextures; t++)
        {
            if (wh->Textures[t].Width == 16 && wh->Textures[t].Height == 16)
            {   /* texLoad left the data address there; the texture's number sits 8 bytes before it */
                const u32 id = wh->Textures[t].TextureID;

                texnum = (id >= (u32) MAX_TEXTURES) ? *(s16 *) ((u8 *) (uintptr_t) id - 8) : (s32) id;
                film.depth = wh->Textures[t].RenderDepth;
                film.format = wh->Textures[t].Type;
            }
        }
        if (texnum > 0)
        {
            const s32 left = x0 - 0x23, right = x1 + 0x23;
            const s32 tiles = (s32) ((f32) (right - left) / 7.4f + 0.5f);
            struct coord2d fpos, fhalf;

            film.index = (u32) texnum;   /* by number each frame: the pool it loads into is not the model's */
            film.width = 16;
            film.height = 16;
            film.level = 0;
            film.flagsS = 0;             /* it repeats */
            film.flagsT = 0;
            texSelect(&DL, &film, 1, 0, 2);
            fpos.f[0] = (f32) (left + right) * 0.5f;
            fhalf.f[0] = (f32) (right - left) * 0.5f;
            fhalf.f[1] = 2.5f;
            fpos.f[1] = (f32) y - 30.0f;
            /* the paper's colour through the holes, as the lit grid's */
            display_image_at_position(&DL, &fpos.f[0], &fhalf.f[0], tiles * 16, 16, 0, 0, 0, 0xB4, 0xAC, 0x84, 0xFF, 0, 0);
            fpos.f[1] = (f32) y + 31.0f;
            display_image_at_position(&DL, &fpos.f[0], &fhalf.f[0], tiles * 16, 16, 0, 0, 0, 0xB4, 0xAC, 0x84, 0xFF, 0, 0);
        }
        else
        {
            DL = microcode_constructor(DL);
            for (x = x0 - 0x21; x + 4 <= x1 + 0x23; x += 7)
            {
                DL = microcode_constructor_related_to_menus(DL, x, y - 0x1F, x + 4, y - 0x1C, 0xB4AC84FF);
                DL = microcode_constructor_related_to_menus(DL, x, y + 0x1D, x + 4, y + 0x20, 0xB4AC84FF);
            }
            DL = microcode_constructor(DL);
            DL = combiner_bayer_lod_perspective(DL);
            gDPSetTextureFilter(DL++, G_TF_POINT);
        }
    }
    half.f[0] = 34.0f;
    half.f[1] = 22.0f;
    for (k = 0; k < n; k++)
    {
        const s32 lit = (k == port_mpstage_pop_hl);
        const s32 grey = 0xA0;

        portMpVerTilePos(port_mpstage_pop, n, k, &x, &y);
        pos.f[0] = (f32) x;
        pos.f[1] = (f32) y;
        texSelect(&DL, simage, 1, 0, 2);
        display_image_at_position(&DL, &pos.f[0], &half.f[0], 0x44, 0x2C, 0, v[k].mirror, 1, lit ? 0xFF : grey, lit ? 0xFF : grey,
                                  lit ? 0xFF : grey, 0xFF, simage->level > 0, 0);
    }
    DL = microcode_constructor(DL);
    for (k = 0; k < n; k++)
    {
        u8 name[20];
        s32 len, h = 0, w = 0;

        snprintf((char *) name, sizeof(name), "%s", v[k].label);
        for (len = 0; name[len] != '\0'; len++)
        {
            if (name[len] >= 'a' && name[len] <= 'z')
            {
                name[len] -= 0x20;
            }
        }
        textMeasure(&h, &w, name, ptrFontBankGothicChars, ptrFontBankGothic, 0);
        small |= (w > 0x3E);
    }
    for (k = 0; k < n; k++)
    {
        u8 name[20];
        s32 len, h = 0, w = 0, tx, ty;
        const s32 colour = (k == port_mpstage_pop_hl) ? -0x100 : 0xB4B4B400;

        snprintf((char *) name, sizeof(name), "%s", v[k].label);
        for (len = 0; name[len] != '\0'; len++)
        {
            if (j_text_trigger == 0 && name[len] >= 'a' && name[len] <= 'z')
            {
                name[len] -= 0x20;
            }
        }
        textMeasure(&h, &w, name, ptrFontBankGothicChars, ptrFontBankGothic, 0);
        if (small)
        {   /* a label wider than its photo in capitals ("FRONTZONE" is 69 of 68): the strip's
             * labels all take the font's small capitals after the first letter */
            snprintf((char *) name, sizeof(name), "%s", v[k].label);
            h = 0;
            w = 0;
            textMeasure(&h, &w, name, ptrFontBankGothicChars, ptrFontBankGothic, 0);
        }
        portMpVerTilePos(port_mpstage_pop, n, k, &x, &y);
        tx = x - 0x1F;   /* along the photo's foot, as the grid's names */
        ty = (y - h) + 0x1D;
        DL = microcode_constructor_related_to_menus(DL, tx, ty, tx + w, ty + h, 0);
        DL = textRender(DL, &tx, &ty, name, ptrFontBankGothicChars, ptrFontBankGothic, colour | 0xFF, viGetX(), viGetY(), 0, 0);
    }
    return DL;
}

static void portMpStageInterface(void)
{
    s32 col, row, idx;
    s32 page_step = 0;

    viSetFovY(FOV_Y_F);
    viSetAspect(ASPECT_RATIO_SD);
    viSetZRange(100.0f, 10000.0f);
    viSetUseZBuf(FALSE);
    if (joyGetButtons(PLAYER_1, START_BUTTON|Z_TRIG|A_BUTTON) == 0)
    {
        tab_prev_highlight = FALSE;
        tab_next_highlight = FALSE;
        tab_start_highlight = FALSE;
        current_mp_stage_highlighted = -1;
    }
    port_mpstage_pop_took = portMpVerInterface();
    if (port_mpstage_pop_took)
    {   /* an arena's versions are open: the strip has the input */
        if (port_mpstage_pop >= 0)
        {
            current_mp_stage_highlighted = port_mpstage_pop;
        }
    }
    else if (joyGetButtons(PLAYER_1, START_BUTTON|Z_TRIG|A_BUTTON) == 0)
    {
        if (frontCheckCursorOnPreviousTab())
        {
            tab_prev_highlight = TRUE;
        }
        else if (port_mpstage_page < portMpStagePages() - 1 && frontCheckCursorOnNextTab())
        {   /* RARE'S TABS (Murk 2026-12-09: "Follow that rule" - the briefing's): NEXT in the
             * middle while a page follows, PREVIOUS a page back and then the menu before.
             * It replaces MORE (top) / BACK (middle) of 2026-12-08. */
            tab_next_highlight = TRUE;
        }
        else
        {   /* the nearest frame, as interface_menu07_missionsel finds it */
            for (col = 0; col < PORT_MPSTAGE_COLS - 1
                 && (cursor_xpos_table_mission_select[col] + cursor_xpos_table_mission_select[col + 1]) * 0.5f <= cursor_h_pos; col++)
            {
            }
            for (row = 0; row < PORT_MPSTAGE_ROWS - 1
                 && (cursor_ypos_table_mission_select[row] + cursor_ypos_table_mission_select[row + 1]) * 0.5f <= cursor_v_pos; row++)
            {
            }
            idx = port_mpstage_page * PORT_MPSTAGE_PAGE + row * PORT_MPSTAGE_COLS + col;
            if (idx < port_mpvis_n && check_if_mp_stage_unlocked(port_mpvis[idx]))
            {
                current_mp_stage_highlighted = port_mpvis[idx];   /* the frame's row (a group's: its first arena) */
            }
        }
    }
    if (port_mpstage_pop_took)
    {
        /* the strip's frame */
    }
    else if (joyGetButtonsPressedThisFrame(PLAYER_1, START_BUTTON|Z_TRIG|A_BUTTON))
    {
        if (tab_prev_highlight)
        {
            if (port_mpstage_page > 0)
            {
                page_step = -1;   /* a page back first, as the briefing's PREVIOUS */
            }
            else
            {
                tab_prev_selected = TRUE;
            }
        }
        else if (tab_next_highlight)
        {
            page_step = 1;
        }
        else if (current_mp_stage_highlighted == MP_STAGE_RANDOM && multi_stage_setups[MP_STAGE_RANDOM].stage_id < 0)
        {   /* Random: its page opens (the pool, Mirror); OK there picks it */
            port_mpstage_random_open = TRUE;
        }
        else if (current_mp_stage_highlighted >= MP_STAGE_RANDOM && !check_if_mp_stage_unlocked(current_mp_stage_highlighted))
        {   /* the frame lit when the grid opened is one the scenario closes: nothing to open or pick */
        }
        else if (current_mp_stage_highlighted >= MP_STAGE_RANDOM && portMpRowHasStrip(current_mp_stage_highlighted))
        {   /* an arena with versions: its strip opens, nothing is picked yet */
            port_mpstage_pop = current_mp_stage_highlighted;
            port_mpstage_pop_hl = -1;
        }
        else if (current_mp_stage_highlighted >= MP_STAGE_RANDOM)
        {
            tab_next_selected = TRUE;
            MP_stage_selected = current_mp_stage_highlighted;
            portMpVerPlain();   /* one version: none of another arena's stays on */
        }
        sndPlaySfx(g_musicSfxBufferPtr, DOOR_METAL_CLOSE2_SFX, NULL);
    }
    else if (portMpStagePages() > 1 && joyGetButtonsPressedThisFrame(PLAYER_1, R_TRIG|R_CBUTTONS))
    {   /* R / C-right page too, for a pad without a cursor habit. They cycle (past the last
         * page is the first) and click as the tabs do (Murk 2026-12-08: "doesn't go back
         * properly ... back and forth with no sound") */
        page_step = 1;
        sndPlaySfx(g_musicSfxBufferPtr, DOOR_METAL_CLOSE2_SFX, NULL);
    }
    else if (portMpStagePages() > 1 && joyGetButtonsPressedThisFrame(PLAYER_1, L_TRIG|L_CBUTTONS))
    {
        page_step = -1;
        sndPlaySfx(g_musicSfxBufferPtr, DOOR_METAL_CLOSE2_SFX, NULL);
    }
    else if (!port_mpstage_pop_took && joyGetButtonsPressedThisFrame(PLAYER_1, B_BUTTON))
    {   /* B as PREVIOUS: a page back, then the menu before */
        sndPlaySfx(g_musicSfxBufferPtr, DOOR_METAL_CLOSE2_SFX, NULL);
        if (port_mpstage_page > 0)
        {
            page_step = -1;
        }
        else
        {
            tab_prev_selected = TRUE;
        }
    }
    if (page_step != 0)
    {
        port_mpstage_page = (port_mpstage_page + page_step + portMpStagePages()) % portMpStagePages();
    }
    disable_all_switches(walletinst[0]);
    set_item_visibility_in_objinstance(walletinst[0], SW_TABS, 1);
    set_item_visibility_in_objinstance(walletinst[0], SW_SLIDES, 1);   /* the film strip, not its solo photos */
    frontUpdateControlStickPosition();
    if (port_mpstage_random_open)
    {
        port_mpstage_random_open = FALSE;
        port_sheet_kind = PORT_SHEET_MPRANDOM;
        frontChangeMenu(MENU_PORT_SHEET, FALSE);
    }
    else if (tab_next_selected || tab_prev_selected)
    {
        frontChangeMenu(MENU_MP_OPTIONS, FALSE);
    }
}

static Gfx *portMpStageConstruct(Gfx *DL)
{
    struct sImageTableEntry *simage;
    struct coord2d pos;
    struct coord2d half;
    s32 i, frame;


    DL = viSetFillColor(DL, 0, 0, 0);
    DL = viFillScreen(DL);
    DL = frontSetupMenuBackground(DL);
    DL = microcode_constructor(DL);
    DL = combiner_bayer_lod_perspective(DL);
    gDPSetTextureFilter(DL++, G_TF_POINT);

    half.f[0] = 34.0f;   /* constructor_menu12_mpstage's photo, 0x44 x 0x2C */
    half.f[1] = 22.0f;
    for (frame = port_mpstage_page * PORT_MPSTAGE_PAGE; frame < port_mpvis_n && frame < (port_mpstage_page + 1) * PORT_MPSTAGE_PAGE; frame++)
    {
        const s32 cell = frame % PORT_MPSTAGE_PAGE;
        i = port_mpvis[frame];
        simage = portMpStagePhoto(i);
        pos.f[0] = (f32) cursor_xpos_table_mission_select[cell % PORT_MPSTAGE_COLS];
        pos.f[1] = (f32) cursor_ypos_table_mission_select[cell / PORT_MPSTAGE_COLS];
        texSelect(&DL, simage, 1, 0, 2);
        if (port_mpstage_pop >= 0 && check_if_mp_stage_unlocked(i))
        {   /* an arena's versions are open: only the photos go dark (Murk: "don't darken the entire screen") */
            display_image_at_position(&DL, &pos.f[0], &half.f[0], 0x44, 0x2C, 0, 0, 1, 0x28, 0x28, 0x28, 0xFF, simage->level > 0, 0);
        }
        else if (i == current_mp_stage_highlighted)
        {
            gDPSetCycleType(DL++, G_CYC_2CYCLE);
            gDPSetFogColor(DL++, 0xff, 0xff, 0xff, 0x0a);
            gDPSetRenderMode(DL++, G_RM_FOG_PRIM_A, G_RM_AA_OPA_SURF2);
            display_image_at_position(&DL, &pos.f[0], &half.f[0], 0x44, 0x2C, 0, 0, 1, 0xFF, 0xFF, 0xFF, 0xFF, simage->level > 0, 1);
        }
        else if (check_if_mp_stage_unlocked(i))
        {
            display_image_at_position(&DL, &pos.f[0], &half.f[0], 0x44, 0x2C, 0, 0, 1, 0x6E, 0x6E, 0x6E, 0xFF, simage->level > 0, 0);
        }
        else
        {
            display_image_at_position(&DL, &pos.f[0], &half.f[0], 0x44, 0x2C, 0, 0, 1, 0xF, 0xF, 0xF, 0xFF, simage->level > 0, 0);
        }
    }

    DL = microcode_constructor(DL);
    for (frame = port_mpstage_page * PORT_MPSTAGE_PAGE; frame < port_mpvis_n && frame < (port_mpstage_page + 1) * PORT_MPSTAGE_PAGE; frame++)
    {   /* the name along the photo's foot, as constructor_menu07_missionsel sets it */
        const s32 cell = frame % PORT_MPSTAGE_PAGE;
        u8 name[32];
        s32 len, h = 0, w = 0, x, y;
        s32 colour;

        i = port_mpvis[frame];
        colour = (port_mpstage_pop >= 0) ? 0x46464600 : (i == current_mp_stage_highlighted) ? -0x100 : 0x96969600;

        if (!check_if_mp_stage_unlocked(i))
        {
            if (!portMpStageTableOpen(i))
            {
                continue;
            }
            colour = 0x46464600;   /* closed by the scenario: its name stays, gray */
        }
        snprintf((char *) name, sizeof(name) - 1, "%s", (char *) langGet(multi_stage_setups[i].select_screen_text_preset));
        if (i == MP_STAGE_RANDOM && multi_stage_setups[i].stage_id < 0)
        {   /* the ? frame is named here (the cart's row may have no name) */
            snprintf((char *) name, sizeof(name) - 1, "%s", "Random");
        }
        for (len = 0; name[len] != '\0' && name[len] != '\n'; len++)
        {
            if (j_text_trigger == 0 && name[len] >= 'a' && name[len] <= 'z')
            {
                name[len] -= 0x20;   /* "Statue" -> "STATUE", like Rare's own MP names */
            }
        }
        name[len] = '\n';
        name[len + 1] = '\0';
        textMeasure(&h, &w, name, ptrFontBankGothicChars, ptrFontBankGothic, 0);
        x = cursor_xpos_table_mission_select[cell % PORT_MPSTAGE_COLS] - 0x1F;
        y = (cursor_ypos_table_mission_select[cell / PORT_MPSTAGE_COLS] - h) + 0x1D;
        DL = microcode_constructor_related_to_menus(DL, x, y, x + w, y + h, 0);
        DL = textRender(DL, &x, &y, name, ptrFontBankGothicChars, ptrFontBankGothic, colour | 0xFF, viGetX(), viGetY(), 0, 0);
        x = cursor_xpos_table_mission_select[cell % PORT_MPSTAGE_COLS] - 0x1F;
        y = (cursor_ypos_table_mission_select[cell / PORT_MPSTAGE_COLS] - h) + 0x1D;
        DL = textRender(DL, &x, &y, name, ptrFontBankGothicChars, ptrFontBankGothic, colour | 0x64, viGetX(), viGetY(), 0, 0);
    }

    DL = microcode_constructor(DL);
    if (port_mpstage_page < portMpStagePages() - 1)
    {
        DL = frontAddNextTabText(DL);   /* Rare's NEXT, only while a page follows */
    }
    DL = frontAddPreviousTabText(DL);
    DL = portMpVerConstruct(DL);   /* an arena's versions, over the greyed grid */
    DL = frontDrawCursor(DL);
    return DL;
}

void init_menu12_mpstage(void)
{
  port_mpstage_pop = -1;
  portMpVisBuild();
  portMpRandLoad();
  port_mpstage_random_open = (getenv("GE_MPRANDOPEN") != NULL);   /* the capture harness: straight to RANDOM ARENAS */
  {   /* GE_MPVERPOP=<arena row>: open on that arena's strip (the capture harness) */
      const char *pop = getenv("GE_MPVERPOP");

      if (pop != NULL && portMpRowHasStrip(atoi(pop)))
      {
          port_mpstage_pop = atoi(pop);
          port_mpstage_pop_hl = (getenv("GE_MPVERHL") != NULL) ? atoi(getenv("GE_MPVERHL")) : -1;
      }
  }
  tab_start_selected = FALSE;
  tab_next_selected = FALSE;
  tab_prev_selected = FALSE;
  tab_prev_highlight = FALSE;
  tab_next_highlight = FALSE;
  tab_start_highlight = FALSE;
  current_mp_stage_highlighted = MP_STAGE_RANDOM;
  /* open on the page holding the current arena; GE_MPPAGE=n forces a page (the test harness) */
  {
      const char *pg = getenv("GE_MPPAGE");
      port_mpstage_page = (MP_stage_selected >= 0 && MP_stage_selected < port_mp_stage_count) ? portMpVisCell(MP_stage_selected) / PORT_MPSTAGE_PAGE : 0;
      if (pg != NULL && pg[0] >= '0' && pg[0] <= '9')
      {
          port_mpstage_page = (pg[0] - '0') % portMpStagePages();
      }
  }
  load_walletbond();
}

void update_menu12_mpstage(void) {
return;
}


void interface_menu12_mpstage(void)
{
    s32 row;
    s32 column;

    portMpStageInterface();   /* PORT: the 5 x 4 arena grid (see portMpStageInterface) */
    return;
    viSetFovY(FOV_Y_F);
    viSetAspect(ASPECT_RATIO_SD);
    viSetZRange(100.0f, 10000.0f);
    viSetUseZBuf(FALSE);
    if (joyGetButtons(PLAYER_1, START_BUTTON|Z_TRIG|A_BUTTON) == 0)
    {
        tab_prev_highlight = FALSE;
        tab_next_highlight = FALSE;
        tab_start_highlight = FALSE;
        if (frontCheckCursorOnPreviousTab())
        {
            tab_prev_highlight = TRUE;
        }
        else
        {
            if ((s32)cursor_v_pos >= 240)
            {
                row = 2;
            }
            else if ((s32)cursor_v_pos >= 170)
            {
              row = 1;
            } else
            {
                row = 0;
            }

            if ((s32) cursor_h_pos >= 292)
            {
                column = 3;
            }
            else if ((s32) cursor_h_pos >= 207)
            {
                column = 2;
            }
            else if ((s32) cursor_h_pos >= 122)
            {
                column = 1;
            }
            else
            {
                column = 0;
            }

            current_mp_stage_highlighted = (row * 4) + column;
            while (check_if_mp_stage_unlocked(current_mp_stage_highlighted) == 0)
            {
                current_mp_stage_highlighted = current_mp_stage_highlighted - 1;
            }
        }
    }
    if (joyGetButtonsPressedThisFrame(PLAYER_1, START_BUTTON|Z_TRIG|A_BUTTON))
    {
        if (tab_prev_highlight)
        {
            tab_prev_selected = TRUE;
        }
        else
        {
            if (current_mp_stage_highlighted >= MP_STAGE_RANDOM)
            {
                tab_next_selected = TRUE;
                MP_stage_selected = current_mp_stage_highlighted;
            }
        }
        sndPlaySfx(g_musicSfxBufferPtr, DOOR_METAL_CLOSE2_SFX, NULL);
    }
    else if (joyGetButtonsPressedThisFrame(PLAYER_1, B_BUTTON))
    {
        tab_prev_selected = TRUE;
        sndPlaySfx(g_musicSfxBufferPtr, DOOR_METAL_CLOSE2_SFX, NULL);
    }
    disable_all_switches(walletinst[0]);
    set_item_visibility_in_objinstance(walletinst[0], SW_TABS,  1);
    set_item_visibility_in_objinstance(walletinst[0], SW_BLANK, 1);
    set_item_visibility_in_objinstance(walletinst[0], SW_OHMSS,  1);
    frontUpdateControlStickPosition();
    if (tab_next_selected)
    {
        frontChangeMenu(MENU_MP_OPTIONS, FALSE);
        return;
    }
    if (tab_prev_selected)
    {
        frontChangeMenu(MENU_MP_OPTIONS, FALSE);
    }
}


// Address 0x7F014050 NTSC
Gfx * constructor_menu12_mpstage(Gfx *DL)
{
    s32 padding5;
    s32 sp130;
    s32 sp12C;
    s32 sp128;
    s32 sp124;
    s32 padding2[7];
    struct coord2d sp100;
    struct coord2d spF8;
    s32 padding4[3];
    s32 i_3;
    s32 i_2;
    s32 i_1;
    struct coord2d spD8;
    struct coord2d spD0;
    s32 var_s6;
    s32 var_s2_2;
    struct sImageTableEntry *simage;
    s32 count;
    s32 count_2;
    s32 padding;
    s32 spB4;

    return portMpStageConstruct(DL);   /* PORT: the 5 x 4 arena grid */

    DL = viSetFillColor(DL, 0, 0, 0);
    DL = viFillScreen(DL);
    DL = frontSetupMenuBackground(DL);
    DL = microcode_constructor(DL);

    for (i_1 = 0; i_1 != 3; i_1++)
    {
        DL = microcode_constructor_related_to_menus(DL, 0x25, 0x6c + (i_1 * 0x46), 0x185, 0xa0 + (i_1 * 0x46), 0x101010FF);
    }

    DL = combiner_bayer_lod_perspective(DL);

    gDPSetTextureFilter(DL++, G_TF_POINT);

    simage = mainfolderimages + 5;
    texSelect(&DL, simage, 1, 0, 2); // IMAGE_DOT

    spF8.f[0] = 176.0f;
    spF8.f[1] = 4.0f;
    sp100.f[0] = spF8.f[0] + 37.0f;
    sp100.f[1] = spF8.f[1] + 100.0f;

    for (i_2 = 0; i_2 < 3; i_2++)
    {
        display_image_at_position(&DL, &sp100.f[0], &spF8.f[0], 0x2F0, 0x12, 0, 0, 1, 0x6B, 0x67, 0x53, 0xFF, simage->level > 0, 0);
        sp100.f[1] += 60.0f;
        display_image_at_position(&DL, &sp100.f[0], &spF8.f[0], 0x2F0, 0x12, 0, 0, 1, 0x6B, 0x67, 0x53, 0xFF, simage->level > 0, 0);
        sp100.f[1] -= 60.0f;
        sp100.f[1] += 70.0f;
    }

    spD0.f[0] = 34.0f;
    spD0.f[1] = 22.0f;
    spD8.f[1] = spD0.f[1] + 108.0f + 4.0f;

    count = 0;

    for (spB4 = 0; spB4 != 3; spB4++)
    {
        spD8.f[0] = 86.0f;

        for (i_3 = 0; i_3 < 4; i_3++)
        {
            if (count < 12)
            {
                simage = &mpstageselimages[multi_stage_setups[count].photo];

                texSelect(&DL, simage, 1, 0, 2);

                if (count == current_mp_stage_highlighted)
                {
                    gDPSetCycleType(DL++, G_CYC_2CYCLE);
                    gDPSetFogColor(DL++, 0xff, 0xff, 0xff, 0x0a);
                    gDPSetRenderMode(DL++, G_RM_FOG_PRIM_A, G_RM_AA_OPA_SURF2);

                    display_image_at_position(&DL, &spD8.f[0], &spD0.f[0], 0x44, 0x2C, 0, 0, 1, 0xFF, 0xFF, 0xFF, 0xFF, simage->level > 0, 1);
                }
                else if (check_if_mp_stage_unlocked(count) != 0)
                {
                    display_image_at_position(&DL, &spD8.f[0], &spD0.f[0], 0x44, 0x2C, 0, 0, 1, 0x6E, 0x6E, 0x6E, 0xFF, simage->level > 0, 0);
                }
                else
                {
                    display_image_at_position(&DL, &spD8.f[0], &spD0.f[0], 0x44, 0x2C, 0, 0, 1, 0xF, 0xF, 0xF, 0xFF, simage->level > 0, 0);
                }
            }

            spD8.f[0] += 85.0f;
            count++;
        }

        spD8.f[1] += 70.0f;
    }

    DL = microcode_constructor(DL);

    count_2 = 0;

    // not sure what's going on here, but this is required to get the stack to match.
    if(1)
    {
        s32 i_4;
        s32 sp9C;
        s32 padding6;
        s32 padding7;
        s32 sp90;
        s32 padding8;

        sp90 = 0x97;

        for (sp9C = 0; sp9C != 3; sp9C++)
        {
            var_s6 = 0x56;

            for (i_4 = 0; i_4 < 4; i_4++)
            {
                if (count_2 < 12 && check_if_mp_stage_unlocked(count_2))
                {
                    var_s2_2 = 0x96969600;

                    if (count_2 == current_mp_stage_highlighted)
                    {
                        var_s2_2 = -0x100;
                    }

                    textMeasure(&sp128, &sp124, langGet(multi_stage_setups[count_2].select_screen_text_preset), ptrFontBankGothicChars, ptrFontBankGothic, 0);

                    sp130 = var_s6 - 0x1F;
                    sp12C = sp90 - sp128;

                    DL = microcode_constructor_related_to_menus(DL, sp130, sp12C, sp130 + sp124, sp12C + sp128, 0);

                    DL = textRender(DL, &sp130, &sp12C, langGet(multi_stage_setups[count_2].select_screen_text_preset), ptrFontBankGothicChars, ptrFontBankGothic, var_s2_2 | 0xFF, viGetX(), viGetY(), 0, 0);

                    sp130 = var_s6 - 0x1F;
                    sp12C = sp90 - sp128;

                    DL = textRender(DL, &sp130, &sp12C, langGet(multi_stage_setups[count_2].select_screen_text_preset), ptrFontBankGothicChars, ptrFontBankGothic, var_s2_2 | 0x64, viGetX(), viGetY(), 0, 0);
                }

                var_s6 += 0x55;
                count_2++;
            }

            sp90 += 0x46;
        }
    }

    DL = microcode_constructor(DL);
    DL = frontAddPreviousTabText(DL);
    DL = frontDrawCursor(DL);

    return DL;
}


MPSCENARIOS get_scenario(void)
{
  return scenario;
}

/* CO-OP (docs/port/coop.md): a multiplayer scenario that plays the solo
 * missions. gamemode stays MULTI the whole way (split screen, respawn and the
 * MP watch come with it); the stage loads the SOLO setup. Every gate that
 * means "multiplayer arena" rather than "more than one player" asks this. */
s32 portCoopActive(void)
{
    return (gamemode == GAMEMODE_MULTI) && (scenario == SCENARIO_COOP);
}

/* CO-OP CHARACTER (Murk: "a profile's character overrides the one that a
 * mission would normally allocate"): the mp_chr_setup index player N plays in
 * a Co-Op mission - their active profile's saved character - or -1, the
 * mission's own Bond in the stage's outfit. */
s32 portCoopPlayerChar(s32 player)
{

    if (portCoopActive())
    {
        s32 c = portProfileCharacter(player);
        {   /* GE_COOPCHARS=a,b,c,d (the harness): each seat's character row, -1 = the mission's Bond */
            static s32 parsed, rows[4] = { -2, -2, -2, -2 };

            if (!parsed)
            {
                const char *e = getenv("GE_COOPCHARS");

                parsed = 1;
                if (e != NULL)
                {
                    sscanf(e, "%d,%d,%d,%d", &rows[0], &rows[1], &rows[2], &rows[3]);
                }
            }
            if (player >= 0 && player < 4 && rows[player] != -2)
            {
                c = rows[player];
            }
        }
        return (c >= 0 && c < num_chars_selectable_mp) ? c : -1;   /* a row this list does not have: the mission's Bond */
    }
    return -1;
}


void portCoopCharModel(s32 c, s32 *body, s32 *head)
{
    const struct MP_selectable_chars *r = &mp_chr_setup[c];

    *body = r->body;
    *head = r->head;
}

/* the eye height: the character's, or solo's 1.0 for the mission's Bond */
f32 portCoopPlayerPov(s32 player)
{
    const s32 c = portCoopPlayerChar(player);

    return (c >= 0) ? mp_chr_setup[c].pov : 1.0f;
}

static u8 *portScenarioName(s32 i)
{
    if (i == SCENARIO_COOP)
    {
        return (u8 *) "Co-Operative Mission\n";   /* Murk 2026-11-21 (was "Co-Op") */
    }
    if (i == SCENARIO_HOTSEAT)
    {
        return (u8 *) "Hotseat\n";
    }
    if (i == SCENARIO_SWOPNPOP)
    {
        return (u8 *) "Swop 'n' Pop\n";
    }
    if (i == SCENARIO_KOTH)
    {
        return (u8 *) "King of the Hill\n";
    }
    if (i == SCENARIO_PADS)
    {
        return (u8 *) "Pad Intentions\n";
    }
    if (i == SCENARIO_CTF)
    {
        return (u8 *) "Capture the Flag\n";
    }
    return (u8 *) langGet(mp_player_counts[i].stage);
}

//********************************************************************************************************
//MULTIPLAYER SCENARIO SELECT
//********************************************************************************************************
void init_menu13_mpscenariosel(void)
{
  if (port_mp_pick == PORT_MP_PICK_SCENARIO)
  {
      port_mp_pick_hover = -1;   /* nothing lit on Scenario's Custom row yet */
  }
  tab_start_selected = FALSE;
  tab_next_selected = FALSE;
  tab_prev_selected = FALSE;
  tab_prev_highlight = FALSE;
  tab_next_highlight = FALSE;
  tab_start_highlight = FALSE;
  load_walletbond();
}

void update_menu13_mpscenario(void) {
    /* a Game Length / Weapons pick ends here, as menu 13 is left, not in
     * portMpPickLeave: that tick's constructor still draws the pick list,
     * where the reset there flashed Rare's Scenario list for a frame */
    port_mp_pick = PORT_MP_PICK_SCENARIO;
    return;
}


// Address 0x7F0147B8 NTSC
void interface_menu13_mpscenario(void)
{
    s32 isTeam;
    s32 scenarioid;
    s32 i;

    if (port_mp_pick != PORT_MP_PICK_SCENARIO)
    {
        portMpPickInterface();   /* Game Length / Weapons list (above) */
        return;
    }
    isTeam = FALSE;
    viSetFovY(FOV_Y_F);
    viSetAspect(ASPECT_RATIO_SD);
    viSetZRange(100.0f, 10000.0f);
    viSetUseZBuf(FALSE);

    if (joyGetButtons(PLAYER_1, Z_TRIG|A_BUTTON) == 0) {
        tab_prev_highlight = FALSE;
        tab_next_highlight = FALSE;
        tab_start_highlight = FALSE;

        if (frontCheckCursorOnPreviousTab())
        {
            tab_prev_highlight = TRUE;
            dword_CODE_bss_80069780 = SCENARIO_NORMAL;
        }
        else
        {
            dword_CODE_bss_80069780 = SCENARIO_NORMAL + 1;   /* the lit row is its scenario + 1 */

            for (i = PORT_SCEN_LIST_ROWS - 1; i != 0; i--)   /* the list, bottom up (THE SCENARIO LIST above) */
            {
                const s32 sc = portScenAtRow(i);

                if (sc == PORT_SCEN_ROW_COUNTER)
                {
                    continue;   /* Counter Operative Mission: not yet a scenario */
                }
                if (sc == SCENARIO_COOP && (portCartNoSolo() || portOnlineTestBuild()))
                {
                    continue;   /* a multiplayer-only cart has no missions to play together; an open test build has no Co-Op */
                }
                /* PORT: online the table's 2-4 players do not apply (8 seats, a solo start), and the
                 * setup's count is the LAST match's - after one with five or more, or one alone, every
                 * row was greyed and A set Normal (Murk 2026-12-06: "cannot change scenario") */
                if ((s32) cursor_v_pos >= portScenRowY(i)
                    && (portMpOptOnline()
                        || ((mp_player_counts[sc].min <= get_selected_num_players())
                            && (get_selected_num_players() <= mp_player_counts[sc].max))))
                {
                    dword_CODE_bss_80069780 = sc + 1;
                    break;
                }
            }
        }
    }

    if (joyGetButtonsPressedThisFrame(PLAYER_1, START_BUTTON|Z_TRIG|A_BUTTON))
    {
        if (tab_prev_highlight)
        {
            tab_prev_selected = TRUE;
        }
        else
        {
            scenarioid = dword_CODE_bss_80069780 - 1;

            if ((scenarioid == SCENARIO_2v2) || (scenarioid == SCENARIO_3v1) || (scenarioid == SCENARIO_2v1))
            {
                reset_mp_options_for_scenario(scenarioid);
                isTeam = TRUE;
            }
            else
            {
                reset_mp_options_for_scenario(scenarioid);
                tab_prev_selected = TRUE;
            }
        }

        sndPlaySfx(g_musicSfxBufferPtr, DOOR_METAL_CLOSE2_SFX, NULL);
    }
    else if (joyGetButtonsPressedThisFrame(PLAYER_1, B_BUTTON))
    {
        tab_prev_selected = TRUE;
        sndPlaySfx(g_musicSfxBufferPtr, DOOR_METAL_CLOSE2_SFX, NULL);
    }

    disable_all_switches(walletinst[0]);
    set_item_visibility_in_objinstance(walletinst[0], SW_TABS, 1);
    set_item_visibility_in_objinstance(walletinst[0], SW_PAPER, 1);
    set_item_visibility_in_objinstance(walletinst[0], SW_OHMSS, 1);
    set_item_visibility_in_objinstance(walletinst[0], SW_CLASSIFIED, 1);
    frontUpdateControlStickPosition();

    if (isTeam)
    {
        frontChangeMenu(MENU_MP_TEAMS, FALSE);
        return;
    }

    if (tab_prev_selected)
    {
        frontChangeMenu(MENU_MP_OPTIONS, FALSE);
    }
}


// Address 0x7F014A48 NTSC
Gfx * constructor_menu13_mpscenario(Gfx *DL)
{
    s32 padding1;
    s32 padding2;
    s32 padding3;
    s32 x; // sp88
    s32 y; // sp84
    s32 i;
    s32 sp7C;
    s32 sp78;

    u8 *text;
    s32 var_s3;

    if (port_mp_pick != PORT_MP_PICK_SCENARIO)
    {
        return portMpPickConstruct(DL);   /* Game Length / Weapons list */
    }

    DL = viSetFillColor(DL,0,0,0);
    DL = viFillScreen(DL);
#ifdef VERSION_EU
    DL = viFillScreen(DL);
    DL = viFillScreen(DL);
#endif
    DL = frontSetupMenuBackground(DL);
    DL = microcode_constructor(DL);

    text = langGet(getStringID(LTITLE, TITLE_STR_87_SCENARIO2));

    x = 0x37;
    y = 0x66;
    DL = frontPrintText(DL, &x, &y, text, ptrFontZurichBoldChars, ptrFontZurichBold, 0xFF, viGetX(), viGetY(), 0, 0);

    for (i = 0; i < PORT_SCEN_LIST_ROWS; i++)   /* THE SCENARIO LIST (above); teams are on Game Limits */
    {
        const s32 sc = portScenAtRow(i);
        var_s3 = 0xff;

        if (i >= PORT_SCEN_DM_ROWS && portOnlineTestBuild())
        {   /* an open test build: no mission scenarios - the rule and its rows are not drawn */
            continue;
        }
        if (i == PORT_SCEN_DM_ROWS)
        {   /* the rule above the mission scenarios (the sheets' rule) */
            const s32 ry = portScenRowY(i) - PORT_SCEN_HR_GAP / 2 - 2;

            DL = microcode_constructor_related_to_menus(DL, 0x37, ry, 0x37 + 0x110, ry + 1, PORT_SHEET_COL_RULE);
        }
        if (sc == PORT_SCEN_ROW_COUNTER)
        {   /* a placeholder for a later feature: grayed, never lit */
            x = portScenRowX(i);
            y = portScenRowY(i);
            DL = frontPrintText(DL, &x, &y, (u8 *) "Counter Operative Mission\n", ptrFontZurichBoldChars, ptrFontZurichBold, 0x70, viGetX(), viGetY(), 0, 0);
            continue;
        }
        if ((!portMpOptOnline()   /* PORT: online the player counts do not apply (the interface above) */
             && (((s32) mp_player_counts[sc].max < get_selected_num_players()) || (get_selected_num_players() < (s32) mp_player_counts[sc].min)))
            || (sc == SCENARIO_COOP && portCartNoSolo()))
        {
            var_s3 = 0x70;
        }

        text = portScenarioName(sc);

        textMeasure(&sp7C, &sp78, text, ptrFontZurichBoldChars, ptrFontZurichBold, 0);

        x = portScenRowX(i);
        y = portScenRowY(i);
        if ((sc + 1) == dword_CODE_bss_80069780)
        {
            DL = microcode_constructor_related_to_menus(DL, x - 2, y - 1, sp78 + x + 3, y + 0xE, 0x32);
        }

        DL = frontPrintText(DL, &x, &y, text, ptrFontZurichBoldChars, ptrFontZurichBold, var_s3, viGetX(), viGetY(), 0, 0);
    }


    DL = frontAddPreviousTabText(DL);
    DL = frontDrawCursor(DL);

    return DL;
}


s32 get_players_team_or_scenario_item_flag(int player)
{
  return g_playerPlayerData[player].have_token_or_goldengun;
}

void set_players_team_or_scenario_item_flag(int player,s32 flag)
{
  g_playerPlayerData[player].have_token_or_goldengun = flag;
}


//********************************************************************************************************
//MULTIPLAYER TEAM SELECT
//********************************************************************************************************

void init_menu14_mpteamsel(void)
{
    tab_start_selected = FALSE;
    tab_next_selected = FALSE;
    tab_prev_selected = FALSE;
    tab_prev_highlight = FALSE;
    tab_next_highlight = FALSE;
    tab_start_highlight = FALSE;

    if (scenario == SCENARIO_2v1) {
        teamsize = 2;
    }
    else {
        teamsize = 3;
    }

    D_8002B560 = 0;
    load_walletbond();
}

void update_menu14_mpteams(void) 
{
    return;
}


// Address 0x7F014D48 NTSC
void interface_menu14_mpteams(void)
{
    s32 i;
    s32 var_a1;

    viSetFovY(FOV_Y_F);
    viSetAspect(ASPECT_RATIO_SD);
    viSetZRange(100.0f, 10000.0f);
    viSetUseZBuf(0);

    D_8002B560 = (s32) (D_8002B560 + 1) % 20;

    /* Port: B backs out of Teams like every other MP screen (vanilla has
     * no back here; needed for the mouse-back B injection in menu_init). */
    if (joyGetButtonsPressedThisFrame(0, B_BUTTON))
    {
        portTeamsLeave();   /* MP setup, or Limits if it came from there */
        sndPlaySfx((struct ALBankAlt_s *) g_musicSfxBufferPtr, DOOR_METAL_CLOSE2_SFX, NULL);
    }
    else
    // 0x101
    if ((joyGetButtonsPressedThisFrame(0, R_JPAD|R_CBUTTONS)) || (joyGetStickXInRange(0, -2, 1) > 0))
    {
        if (scenario == SCENARIO_2v1)
        {
            if (!(teamsize & 1))
            {
                teamsize = 1;
                sndPlaySfx((struct ALBankAlt_s *) g_musicSfxBufferPtr, DOOR_METAL_CLOSE2_SFX, NULL);
            }
        }
        else if (!(teamsize & 1))
        {
            teamsize += 1;
            sndPlaySfx((struct ALBankAlt_s *) g_musicSfxBufferPtr, DOOR_METAL_CLOSE2_SFX, NULL);
        }
    }
    // 0x808
    else if ((joyGetButtonsPressedThisFrame(0, U_JPAD|U_CBUTTONS)) || (joyGetStickYInRange(0, -2, 1) > 0))
    {
        if (scenario == SCENARIO_2v2)
        {
            if (teamsize & 2)
            {
                teamsize = 1;
                sndPlaySfx((struct ALBankAlt_s *) g_musicSfxBufferPtr, DOOR_METAL_CLOSE2_SFX, NULL);
            }
        }
        else if (teamsize & 2)
        {
            teamsize -= 2;
            sndPlaySfx((struct ALBankAlt_s *) g_musicSfxBufferPtr, DOOR_METAL_CLOSE2_SFX, NULL);
        }
    }
    // 0x202
    else if ((joyGetButtonsPressedThisFrame(0, L_JPAD|L_CBUTTONS)) || (joyGetStickXInRange(0, -2, 1) < -1))
    {
        if (scenario == SCENARIO_2v2)
        {
            if (teamsize & 1)
            {
                teamsize = 2;
                sndPlaySfx((struct ALBankAlt_s *) g_musicSfxBufferPtr, DOOR_METAL_CLOSE2_SFX, NULL);
            }
        }
        else if (teamsize & 1)
        {
            teamsize -= 1;
            sndPlaySfx((struct ALBankAlt_s *) g_musicSfxBufferPtr, DOOR_METAL_CLOSE2_SFX, NULL);
        }
    }
    // 0x404
    else if ((joyGetButtonsPressedThisFrame(0, D_JPAD|D_CBUTTONS)) || (joyGetStickYInRange(0, -2, 1) < -1))
    {
        if (scenario == SCENARIO_2v1)
        {
            if (!(teamsize & 2))
            {
                teamsize = 2;
                sndPlaySfx((struct ALBankAlt_s *) g_musicSfxBufferPtr, DOOR_METAL_CLOSE2_SFX, NULL);
            }
        }
        else if (!(teamsize & 2))
        {
            teamsize += 2;
            sndPlaySfx((struct ALBankAlt_s *) g_musicSfxBufferPtr, DOOR_METAL_CLOSE2_SFX, NULL);
        }
    }

    disable_all_switches(walletinst[0]);
    set_item_visibility_in_objinstance(walletinst[0], SW_TABS, 1);
    set_item_visibility_in_objinstance(walletinst[0], SW_BLANK, 1);
    frontUpdateControlStickPosition();

    if (joyGetButtonsPressedThisFrame(0, A_BUTTON|Z_TRIG|START_BUTTON)) // 0xb000
    {
        for (i = 0; i < 4; i++)
        {
            if (scenario == SCENARIO_2v2)
            {

                if (i == 0 || i == teamsize)
                {
                    var_a1 = 0;
                }
                else
                {
                    var_a1 = 1;
                }

                set_players_team_or_scenario_item_flag(i, var_a1);
            }
            else
            {
                if (i != teamsize)
                {
                    var_a1 = 0;
                }
                else
                {
                    var_a1 = 1;
                }

                set_players_team_or_scenario_item_flag(i, var_a1);
            }
        }

        portTeamsLeave();
        sndPlaySfx((struct ALBankAlt_s *) g_musicSfxBufferPtr, DOOR_METAL_CLOSE2_SFX, NULL);
    }
}


/**
 * Address: 7F015138
 */
Gfx *constructor_menu14_mpteams(Gfx *DL)
{
    s32 numPlayers;
    s32 playerIndex;
    s32 layoutOffset;
    s32 titleY;
    s32 rectRightScaled;
    s32 useFirstTeam;
    s32 centerX;
    s32 rowTop;
    char *text;
    s32 textColour;
    s32 titleHeight;
    s32 titleWidth;
    s32 titleX;
    s32 titleYPos;
    s32 padding1;
    s32 textHeight;
    s32 textWidth;
    s32 textX;
    s32 textY;
    char *titleText;

    numPlayers = get_selected_num_players();

    DL = viSetFillColor(DL, 0, 0, 0);
    DL = viFillScreen(DL);
    DL = frontSetupMenuBackground(DL);
    DL = microcode_constructor(DL);
    DL = microcode_constructor_related_to_menus(DL, 0x26, 0xA9, 0x184, 0xAB, 0x90);

    if (numPlayers >= 3)
    {
        DL = microcode_constructor_related_to_menus(DL, 0xD4, 0x1E, 0xD6, 0x136, 0x80);
    }

    for (playerIndex = 0; playerIndex < numPlayers; playerIndex++)
    {
        layoutOffset = (0, (playerIndex >= 2) ? 0x8C : 0);
        rowTop = layoutOffset + 0x1E;
        layoutOffset = ((playerIndex & 1) ? 0xAF : 0) + 0;

        gDPSetScissor(DL++, G_SC_NON_INTERLACE, layoutOffset + 0x2c, rowTop + 5, layoutOffset + 0xcf, rowTop + 0x87);

        centerX = layoutOffset + 0x7d;

        if (playerIndex == 0)
        {
            text = langGet(getStringID(LTITLE, TITLE_STR_88_SELECTTEAMS)); // "Select Teams"
            titleText = text;

            textMeasure(&titleHeight, &titleWidth, titleText, ptrFontZurichBoldChars, ptrFontZurichBold, 0);

            titleYPos = rowTop + 5;
            titleX = centerX - (titleWidth >> 1);

            DL = frontPrintText(DL, &titleX, &titleYPos, titleText, ptrFontZurichBoldChars, ptrFontZurichBold, 0xFF, viGetX(), viGetY(), 0, 0);
        }

        if (scenario == SCENARIO_2v2)
        {
            useFirstTeam = (playerIndex == 0) || (playerIndex == teamsize);
        }
        else
        {
            useFirstTeam = playerIndex != teamsize;
        }

        if (useFirstTeam)
        {
            text = langGet(getStringID(LTITLE, TITLE_STR_89_RED)); // "Red Team"
        }
        else
        {
            text = langGet(getStringID(LTITLE, TITLE_STR_90_BLUE)); // "Blue Team"
        }

        if (useFirstTeam)
        {
            textColour = 0xFF0000FF;
        }
        else
        {
            textColour = 0x0000FFFF;
        }

        textMeasure(&textHeight, &textWidth, text, ptrFontZurichBoldChars, ptrFontZurichBold, 0);

        textX = centerX - (textWidth >> 1);
        textY = (rowTop - (textHeight >> 1)) + 0x46;

        if ((playerIndex != teamsize) || ((playerIndex == teamsize) && (((s32) D_8002B560) < 0xA)))
        {
            DL = frontPrintText(DL, &textX, &textY, text, ptrFontZurichBoldChars, ptrFontZurichBold, textColour, viGetX(), viGetY(), 0, 0);
        }
    }

    DL = combiner_bayer_lod_perspective(DL);

    return DL;
}


void set_briefing_page(WATCH_BRIEFING_PAGE page)
{
    short new_var;

    // could be a dev typo
    if (current_menu_briefing_page = page)
    {
        // maybe previous code was optimized out
    }
}


// Address 0x7F015520 NTSC
void load_briefing_text_for_stage(void)
{
    Gfx *temp_s0;
    s32 argg;

    /* PORT: stages without a folder entry (cuba, or any unmatched direct
     * launch) leave briefingpage invalid - fall back to the first entry
     * rather than indexing off the table (wrong briefing text beats a
     * NULL-filename crash in the fail/complete menus). */
    if (briefingpage < 0)
    {
        briefingpage = 0;
    }

    // what is this
    temp_s0 = (s32)(ptr_logo_and_walletbond_DL) + (s32)(4096*10);

    // alright
    argg = 0x200;
    ptrbriefingdata = _fileNameLoadToAddr(mission_folder_setup_entries[briefingpage].briefing_name_ptr, FILELOADMETHOD_DEFAULT, (u8 *) temp_s0, argg);

    // what is this
    temp_s0 += argg / 8;

    // what is this
    argg *= 879;

    langLoadToBank(langGetLangBankIndexFromStagenum(mission_folder_setup_entries[briefingpage].stage_id), (u8 *)temp_s0, argg);

    // what is this
    for (argg = 0; argg < OBJECTIVES_MAX; argg++)
    {
        if (ptrbriefingdata->objective[argg].textid == 0)
        {
            break;
        }
    }
}

//********************************************************************************************************
//BRIEFING SCREEN
//********************************************************************************************************
void init_menu0A_briefing(void)
{
    tab_next_selected = 0;
    tab_prev_selected = 0;
    final_menu_briefing_page = 5;
    set_briefing_page(0);
    load_walletbond();
    load_briefing_text_for_stage();
}


void update_menu0A_briefing(void)
{
  langClearBank(langGetLangBankIndexFromStagenum(mission_folder_setup_entries[briefingpage].stage_id));
  if (-1 < menu_update) {
    frontCleanUpWalletBond();
  }
}


void interface_menu0A_briefing(void)
{
    viSetFovY(FOV_Y_F);
    viSetAspect(ASPECT_RATIO_SD);
    viSetZRange(100.0f, 10000.0f);
    viSetUseZBuf(FALSE);
    tab_prev_highlight = FALSE;
    tab_next_highlight = FALSE;
    tab_start_highlight = FALSE;
    if (frontCheckCursorOnPreviousTab())
    {
        tab_prev_highlight = TRUE;
    }
    else if ((frontCheckCursorOnNextTab()) && (current_menu_briefing_page < (final_menu_briefing_page - 1)))
    {
        tab_next_highlight = TRUE;
    }
    else if (frontCheckCursorOnStartTab())
    {
        tab_start_highlight = TRUE;
    }
    else if (current_menu_briefing_page < (final_menu_briefing_page - 1))
    {
        tab_next_highlight = TRUE;
    }
    else
    {
        tab_start_highlight = TRUE;
    }
    if (joyGetButtonsPressedThisFrame(PLAYER_1, START_BUTTON))
    {
        tab_next_selected = TRUE;
        sndPlaySfx(g_musicSfxBufferPtr, DOOR_METAL_CLOSE2_SFX, NULL);
    }
    else if (joyGetButtonsPressedThisFrame(PLAYER_1, Z_TRIG|A_BUTTON))
    {
        if (tab_next_highlight)
        {
            set_briefing_page(current_menu_briefing_page + 1);
        }
        else if (tab_prev_highlight)
        {
            if (current_menu_briefing_page > BRIEFING_TITLE)
            {
                set_briefing_page(current_menu_briefing_page - 1);
            }
            else
            {
                tab_prev_selected = TRUE;
            }
        }
        else if (tab_start_highlight)
        {
            tab_next_selected = TRUE;
        }
        sndPlaySfx(g_musicSfxBufferPtr, DOOR_METAL_CLOSE2_SFX, NULL);
    }
    else if (joyGetButtonsPressedThisFrame(PLAYER_1, B_BUTTON) != 0)
    {
        if (current_menu_briefing_page > BRIEFING_TITLE)
        {
            set_briefing_page(current_menu_briefing_page - 1);
        }
        else
        {
            tab_prev_selected = TRUE;
        }
        sndPlaySfx(g_musicSfxBufferPtr, DOOR_METAL_CLOSE2_SFX, NULL);
    }
    disable_all_switches(walletinst[0]);
    set_item_visibility_in_objinstance(walletinst[0], SW_PHOTOBRIEF, current_menu_briefing_page == BRIEFING_TITLE);
    set_item_visibility_in_objinstance(walletinst[0], mission_folder_setup_entries[briefingpage].mission_num + 0x16, current_menu_briefing_page == BRIEFING_TITLE);
    set_item_visibility_in_objinstance(walletinst[0], SW_TABS, 1);
    set_item_visibility_in_objinstance(walletinst[0], SW_PAPER, 1);
    set_item_visibility_in_objinstance(walletinst[0], SW_OHMSS, 1);
    set_item_visibility_in_objinstance(walletinst[0], SW_CLASSIFIED, 1);
    frontUpdateControlStickPosition();
    if (tab_next_selected)
    {
        frontChangeMenu(MENU_RUN_STAGE, TRUE);
        return;
    }
    if (tab_prev_selected)
    {
        frontChangeMenu(MENU_MISSION_SELECT, FALSE);
        set_cursor_to_stage_solo(mission_folder_setup_entries[briefingpage].mission_num);
    }
}


// Address 0x7F015A08 NTSC
Gfx *print_objectives_and_status_to_menu(Gfx *DL, s32 arg1, u8 *arg2, s32 arg3)
{
    s32 i; // sp9C
    s32 sp98;
    s32 sp94;
    s32 sp90;
    s32 sp8C;
    s32 sp88;
    s32 var_s2;
    s32 var_fp;
    u8* text;
    s32 v1;

    sp98 = 0;
    var_fp = 0;
    i = 0;
    v1 = 0;

    for (i = 0; i < OBJECTIVES_MAX; i++)
    {
        if (ptrbriefingdata->objective[i].textid != 0 && selected_difficulty >= ptrbriefingdata->objective[i].enabled_difficulty)
        {
            v1 = ptrbriefingdata->objective[i].textid;
            text = langGet(v1);
            strcpy((u8*)arg2, "a.\n");
            *arg2 = *arg2 + sp98;

            sp94 = 0;
            sp90 = 0;
            textMeasure(&sp94, &sp90, (u8*)arg2, ptrFontZurichBoldChars, ptrFontZurichBold, 0);


            sp8C = 0x37;
            sp88 = (sp94 * var_fp) + arg1 + (i*0);
            DL = frontPrintText(DL, &sp8C, &sp88, (s8*)arg2, ptrFontZurichBoldChars, ptrFontZurichBold, 0xFF, viGetX(), viGetY(), 0, 0);

            sp8C = 0x4B;
            sp88 = (sp94 * var_fp) + arg1 + (i*0);

            if (arg3 != 0)
            {
                setTextWordWrap(2);
                textWrap(0xDC, (s8*)text, (s8*)arg2, ptrFontZurichBoldChars, ptrFontZurichBold);
                setTextWordWrap(0);
            }
            else
            {
                textWrap(0x140, (s8*)text, (s8*)arg2, ptrFontZurichBoldChars, ptrFontZurichBold);
            }

            DL = frontPrintText(DL, &sp8C, &sp88, (s8*)arg2,  ptrFontZurichBoldChars, ptrFontZurichBold, 0xFF, viGetX(), viGetY(), 0, 0);

            if (arg3)
            {
                switch (get_status_of_objective(i))
                {
                    case 1:
                        text   = langGet(getStringID(LTITLE, TITLE_STR_91_COMPLETED));
                        var_s2 = 0xFF;
                        break;
                    default:
                    case 0:
                    case 2:
                        text   = langGet(getStringID(LTITLE, TITLE_STR_92_FAILED));
                        var_s2 = 0x780000FF;
                        break;
                }

                sp8C = 0x136;
                sp88 = (sp94 * var_fp) + arg1 + (i*0);

                DL = frontPrintText(DL, &sp8C, &sp88, (s8*)text, ptrFontZurichBoldChars, ptrFontZurichBold, var_s2, viGetX(), viGetY(), 0, 0);
            }

            var_fp += sub_GAME_7F0AC0E8(arg2);
            sp98++;
        }
    }

    return DL;
}


// Address 0x7F015D74 NTSC
#ifndef VERSION_EU
const struct MatchHack_front_rodata_3000 asc_D_80050C54 = { "\n" };
#endif

Gfx *constructor_menu0A_briefing(Gfx *DL)
{
    u8 *spC0C;
    s32 spC08;
    s32 spC04;
    struct MatchHack_front_rodata_3000 sp4C;

    DL = viSetFillColor(DL,0,0,0);
    DL = viFillScreen(DL);
#ifdef VERSION_EU
    DL = viFillScreen(DL);
    DL = viFillScreen(DL);
#endif
    DL = frontSetupMenuBackground(DL);

#if !defined(VERSION_EU)
    sp4C = asc_D_80050C54;
#endif

    DL = microcode_constructor(DL);
    DL = print_current_solo_briefing_stage_name(DL, (char*)&sp4C);

    switch (current_menu_briefing_page)
    {
        case BRIEFING_TITLE:
            spC0C = langGet(getStringID(LTITLE, TITLE_STR_93_PRIMARYOBJECTIVES ));
            break;

        case BRIEFING_OVERVIEW:
            spC0C = langGet(getStringID(LTITLE, TITLE_STR_94_BACKGROUND));
            break;

        case BRIEFING_M:
            spC0C = langGet(getStringID(LTITLE, TITLE_STR_95_MBRIEFING));
            break;

        case BRIEFING_Q:
            spC0C = langGet(getStringID(LTITLE, TITLE_STR_96_QBRANCH));
            break;

        case BRIEFING_MONEYPENNY:
            spC0C = langGet(getStringID(LTITLE, TITLE_STR_97_MONEYPENNY));
            break;
    }

    spC08 = 0x37;
    spC04 = 0x8F;
    DL = frontPrintText(DL, &spC08, &spC04, (s8*)spC0C, ptrFontZurichBoldChars, ptrFontZurichBold, 0xFF, viGetX(), viGetY(), 0, 0);

    if (current_menu_briefing_page == BRIEFING_TITLE)
    {
        DL = print_objectives_and_status_to_menu(DL, 0xA7, (char*)&sp4C, 0);
    }
    else
    {
        switch (current_menu_briefing_page)
        {
            case BRIEFING_OVERVIEW:
                spC0C = langGet(ptrbriefingdata->brief[0]);
            break;

            case BRIEFING_M:
                spC0C = langGet(ptrbriefingdata->brief[1]);
            break;

            case BRIEFING_Q:
                spC0C = langGet(ptrbriefingdata->brief[2]);
            break;

            case BRIEFING_MONEYPENNY:
                spC0C = langGet(ptrbriefingdata->brief[3]);
            break;
        }

        spC08 = 0x37;
        spC04 = 0xA7;
        textWrap(0x140, (s8*)spC0C, (s8*)&sp4C, ptrFontZurichBoldChars, ptrFontZurichBold);
        setTextOverlapCorrection(8);
        DL = frontPrintText(DL, &spC08, &spC04, (s8*)&sp4C, ptrFontZurichBoldChars, ptrFontZurichBold, 0xFF, viGetX(), viGetY(), 0, 0);
        setTextOverlapCorrection(-1);
    }

    DL = frontAddStartTabText(DL);
    DL = frontAddPreviousTabText(DL);

    if (current_menu_briefing_page < BRIEFING_MONEYPENNY)
    {
        DL = frontAddNextTabText(DL);
    }

    DL = frontDrawCursor(DL);

    return DL;
}


//********************************************************************************************************
//RUN STAGE
//********************************************************************************************************
void init_menu0B_runstage(void)
{
    bossSetLoadedStage(selected_stage);
    lvlSetSelectedDifficulty(selected_difficulty);
}


//********************************************************************************************************
//MISSION FAILED
//********************************************************************************************************
void init_menu0C_missionfailed(void)
{
  tab_next_selected = FALSE;
  tab_prev_selected = FALSE;
  load_walletbond();
  load_briefing_text_for_stage();
  frontSetCursorPositionToNextTab();
  if (maybe_is_in_menu != FALSE) {
    portApplyGlobalVolumesHere(); /* GLOBAL VOLUMES - was a forced 0x7fff pair */
    g_musicXTrack1Fade = MUSIC_FADESTATE_UNSET;
    musicTrack1Play(M_FOLDERS);
    maybe_is_in_menu = FALSE;
  }
}

void update_menu0C_missionfailed(void) {
    return;
}



void interface_menu0C_missionfailed(void)
{
    viSetFovY(FOV_Y_F);
    viSetAspect(ASPECT_RATIO_SD);
    viSetZRange(100.0f, 10000.0f);
    viSetUseZBuf(FALSE);
    tab_next_highlight = FALSE;
    tab_prev_highlight = FALSE;
    if (frontCheckCursorOnPreviousTab())
    {
        tab_prev_highlight = TRUE;
    }
    else
    {
        if (frontCheckCursorOnNextTab())
        {
            tab_next_highlight = TRUE;
        }
        else
        {
            tab_next_highlight = TRUE;
        }
    }
    if (joyGetButtonsPressedThisFrame(PLAYER_1, START_BUTTON|Z_TRIG|A_BUTTON))
    {
        if (tab_prev_highlight)
        {
            tab_prev_selected = TRUE;
            sndPlaySfx(g_musicSfxBufferPtr, DOOR_METAL_CLOSE2_SFX, 0);
        }
        else
        {
            if (tab_next_highlight)
            {
                tab_next_selected = TRUE;
                sndPlaySfx(g_musicSfxBufferPtr, DOOR_METAL_CLOSE2_SFX, 0);
            }
        }
    }
    else
    {
        if (joyGetButtonsPressedThisFrame(PLAYER_1, B_BUTTON))
        {
            tab_prev_selected = TRUE;
            sndPlaySfx(g_musicSfxBufferPtr, DOOR_METAL_CLOSE2_SFX, 0);
        }
    }
    disable_all_switches(walletinst[0]);
    set_item_visibility_in_objinstance(walletinst[0], SW_TABS, 1);
    set_item_visibility_in_objinstance(walletinst[0], SW_PAPER, 1);
    set_item_visibility_in_objinstance(walletinst[0], SW_OHMSS, 1);
    set_item_visibility_in_objinstance(walletinst[0], SW_CLASSIFIED, 1);
    frontUpdateControlStickPosition();
    if (tab_next_selected)
    {
        frontChangeMenu(MENU_MISSION_COMPLETE, FALSE);
        return;
    }
    if (tab_prev_selected)
    {
        frontChangeMenu(MENU_MISSION_SELECT, FALSE);
        set_cursor_to_stage_solo(mission_folder_setup_entries[briefingpage].mission_num);
    }
}


s32 frontCompleteAllObjectivesAliveSuccess(void)
{
    s32 i;

    if (mission_failed_or_aborted || g_isBondKIA)
    {
        return 0;
    }

    for (i=0; i<10; i++)
    {
        if (ptrbriefingdata->objective[i].textid != 0
            && lvlGetSelectedDifficulty() >= ptrbriefingdata->objective[i].enabled_difficulty
            && get_status_of_objective(i) != OBJECTIVESTATUS_COMPLETE)
            {
                return 0;
            }
    }

    return 1;
}


Gfx * constructor_menu0C_missionfailed(Gfx *DL)
{
    s32 x;
    s32 y;

    char stagename[0xbb8];
    char *text;
    s32 phi_v1;

    s32 y2;
    s32 x2;


    DL = viSetFillColor(DL, 0, 0, 0);
    DL = viFillScreen(DL);
    #if defined(BUGFIX_R2)
    DL = viFillScreen(DL);
    DL = viFillScreen(DL);
    #endif
    DL = frontSetupMenuBackground(DL);
    DL = microcode_constructor(DL);
    DL = print_current_solo_briefing_stage_name(DL, &stagename);

    text = langGet(getStringID(LTITLE, TITLE_STR_98_REPORT)); //REPORT:*
    x = 0x37;
    y = 0x8F;
    DL = frontPrintText(DL, &x, &y, text, ptrFontZurichBoldChars, ptrFontZurichBold, 0xFF, viGetX(), viGetY(), 0, 0);

    text = langGet(getStringID(LTITLE, TITLE_STR_99_MISSIONSTATUS)); //Mission status:*
    x2 = 0;
    y2 = 0;
    textMeasure(&y2, &x2, text, ptrFontZurichBoldChars, ptrFontZurichBold, 0);
    x = 0x37;
    y = 0xA7;
    DL = frontPrintText(DL, &x, &y, text, ptrFontZurichBoldChars, ptrFontZurichBold, 0xFF, viGetX(), viGetY(), 0, 0);

    if (g_isBondKIA)
    {
        text = langGet(getStringID(LTITLE, TITLE_STR_100_KIA)); // KILLED IN ACTION*
        phi_v1 = 0x78000000 | 0xFF;
    }
    else if (mission_failed_or_aborted)
    {
        text = langGet(getStringID(LTITLE, TITLE_STR_101_ABORTED)); // ABORTED*
        phi_v1 = 0x78000000 | 0xFF;
    }
    else if (frontCompleteAllObjectivesAliveSuccess())
    {

        text = langGet(getStringID(LTITLE, TITLE_STR_102_COMPLETED)); // Completed*
        phi_v1 = 0xFF;
    }
    else
    {
        text = langGet(getStringID(LTITLE, TITLE_STR_103_FAILED)); // FAILED*
        phi_v1 = 0x78000000 | 0xFF;
    }

    x = x2 + 0x37;
    y = 0xA7;
    DL = frontPrintText(DL, &x, &y, text, ptrFontZurichBoldChars, ptrFontZurichBold, phi_v1, viGetX(), viGetY(), 0, 0);

    DL = print_objectives_and_status_to_menu(DL, 0xBF, &stagename, 1);
    DL = frontAddNextTabText(DL);
    DL = frontAddPreviousTabText(DL);
    DL = frontDrawCursor(DL);
    return DL;
}

//********************************************************************************************************
//MISSION COMPLETE
//********************************************************************************************************
void init_menu0D_missioncomplete(void)
{
    tab_next_selected = 0;
    tab_prev_selected = 0;
    load_walletbond();
    load_briefing_text_for_stage();
    if (g_NewCheatUnlocked)
    {
        sndPlaySfx(g_musicSfxBufferPtr, RARELOGO_SFX, 0);
    }
}

void update_menu0D_missioncomplete(void) {
    return;
}


void interface_menu0D_missioncomplete()
{
    int entry;

    viSetFovY(FOV_Y_F);
    viSetAspect(ASPECT_RATIO_SD);
    viSetZRange(100.0f, 10000.0f);
    viSetUseZBuf(0);
    tab_prev_highlight = FALSE;
    tab_next_highlight = FALSE;

    if (frontCheckCursorOnPreviousTab())
    {
        tab_prev_highlight = 1;
    }
    else
    {
        if (frontCheckCursorOnNextTab())
        {
            tab_next_highlight = 1;
        }
        else
        {
            tab_next_highlight = 1;
        }
    }

    if (joyGetButtonsPressedThisFrame(PLAYER_1, START_BUTTON|Z_TRIG|A_BUTTON))
    {
        if (tab_next_highlight)
        {
            tab_next_selected = 1;
            sndPlaySfx((struct ALBankAlt_s *)g_musicSfxBufferPtr, DOOR_METAL_CLOSE2_SFX, NULL);
        }
        else if (tab_prev_highlight != FALSE)
        {
            tab_prev_selected = 1;
            sndPlaySfx((struct ALBankAlt_s *)g_musicSfxBufferPtr, DOOR_METAL_CLOSE2_SFX, NULL);
        }
    }
    else if (joyGetButtonsPressedThisFrame(PLAYER_1, B_BUTTON))
    {
        tab_prev_selected = 1;
        sndPlaySfx((struct ALBankAlt_s *)g_musicSfxBufferPtr, DOOR_METAL_CLOSE2_SFX, NULL);
    }

    disable_all_switches(walletinst[0]);
    set_item_visibility_in_objinstance(walletinst[0], SW_TABS, 1);
    set_item_visibility_in_objinstance(walletinst[0], SW_PAPER, 1);
    set_item_visibility_in_objinstance(walletinst[0], SW_OHMSS, 1);
    set_item_visibility_in_objinstance(walletinst[0], SW_CLASSIFIED, 1);
    frontUpdateControlStickPosition();

    if (tab_next_selected)
    {
        /* With cheats on the next dossier opens too (murkantor/Project-Midas#23); nothing is
         * saved for the run (end_of_mission_briefing). */
        if (frontCompleteAllObjectivesAliveSuccess())
        {
            /* the credits / last-mission compares: this cart's (cartconst.c) */
            if (mission_folder_setup_entries[briefingpage].mission_num == CART_K(CK_MISSIONEND_CREDITS, SP_LEVEL_CRADLE)
                && !portCoopActive()   /* Cuba is the one-Bond credits stage */
                )
            {
                frontChangeMenu(MENU_RUN_STAGE, TRUE);
                selected_stage = LEVELID_CUBA;
            }
            else if (mission_folder_setup_entries[briefingpage].mission_num >= CART_K(CK_MISSIONEND_LAST, SP_LEVEL_AZTEC))
            {
                frontChangeMenu(MENU_MISSION_SELECT, FALSE);
                set_cursor_to_stage_solo((s32)mission_folder_setup_entries[briefingpage].mission_num);
            }
            else
            {
                entry = briefingpage + 1;
                while (mission_folder_setup_entries[entry].folder_text_preset)
                {
                    if (mission_folder_setup_entries[entry].stage_id >= 0)
                    {
                        break;
                    }

                    entry++;
                }

                if (mission_folder_setup_entries[entry].folder_text_preset
                    /* with cheats, only a mission the folder would let you pick at this difficulty */
                    && (!g_AppendCheatSinglePlayer
                        || get_highest_unlocked_difficulty_for_level(mission_folder_setup_entries[entry].mission_num) >= selected_difficulty)
                    )
                {
                    briefingpage = entry;
                    selected_stage = mission_folder_setup_entries[entry].stage_id;
                }

                frontChangeMenu(MENU_BRIEFING, FALSE);
            }
        }
        else
        {
            frontChangeMenu(MENU_BRIEFING, FALSE);
        }
    }
    else if (tab_prev_selected)
    {
        frontChangeMenu(MENU_MISSION_SELECT, FALSE);
        set_cursor_to_stage_solo((s32)mission_folder_setup_entries[briefingpage].mission_num);
    }

    return;
}

Gfx *constructor_menu0D_missioncomplete(Gfx *DL)
{
    s32 x;
    s32 y;
    u8 stagename[3000];
    char *text;
    s32 y2;
    s32 x2;
    s32 missiontimer;
    s32 killcount;
    s32 shotsfired;
    s32 headshots;
    s32 bodyshots;
    s32 limbshots;
    s32 reg4;
    s32 reg5;
    s32 reg6;
    s32 hitshots;
    s32 allhits;

    s32 missiontime;
    s32 temp;
    s32 besttime;
    s32 targettime;
    s32 difficulty;
    f32 hitPct;


    DL = viSetFillColor(DL, 0,0,0);
    DL = viFillScreen(DL);
    DL = frontSetupMenuBackground(DL);
    DL = microcode_constructor(DL);

    missiontimer = getMissiontimer();
    killcount = get_curplay_killcount();
    shotsfired = get_curplayer_shot_register(0);
    headshots = get_curplayer_shot_register(1);
    bodyshots = get_curplayer_shot_register(2);
    limbshots = get_curplayer_shot_register(3);
    reg4 = get_curplayer_shot_register(4);
    reg5 = get_curplayer_shot_register(5);
    reg6 = get_curplayer_shot_register(6);
    allhits = headshots + bodyshots + limbshots + reg4 + reg5;
    hitshots = allhits + reg6;
    if (allhits <= 0) {
        allhits = 1;
    }
    DL = print_current_solo_briefing_stage_name(DL, stagename);

    text = langGet(getStringID(LTITLE, TITLE_STR_104_STATS)); //STATISTICS:*
    x = 0x37;
    y = 0x8F;
    DL = frontPrintText(DL, &x, &y, text, ptrFontZurichBoldChars, ptrFontZurichBold, 0xFF, viGetX(), viGetY(), 0, 0);

    x2 = 0;
    y2 = 0;
    textMeasure(&y2, &x2, text, ptrFontZurichBoldChars, ptrFontZurichBold, 0);

    text = langGet(getStringID(LTITLE, TITLE_STR_105_TIME)); //Time:*
    x = 0x37;
    y = 0xA7;
    DL = frontPrintText(DL, &x, &y, text, ptrFontZurichBoldChars, ptrFontZurichBold, 0xFF, viGetX(), viGetY(), 0, 0);

    besttime = fileGetSaveStageDifficultyTime( fileGetSaveForFoldernum(selected_folder_num), mission_folder_setup_entries[briefingpage].mission_num, selected_difficulty);
    if (portDifficultyPreset() && !portCoopActive())
    {   /* License to Kill / DLTK: the preset's own best time (007 has none) */
        besttime = portPresetTimeGet(selected_folder_num, mission_folder_setup_entries[briefingpage].mission_num,
                                     portDifficultyPreset());
    }
    if ((besttime == 0) || (besttime > 3599)) {   /* midas.sav keeps up to 59:59 (port_save.h) */
        besttime = -1;
    }
    if (selected_difficulty >= DIFFICULTY_007) {
        difficulty = DIFFICULTY_00;
    }
    else {
        difficulty = selected_difficulty;
    }
    missiontime = missiontimer / 60;
    stagename[0] = '\0';
    targettime = solo_target_time_array[mission_folder_setup_entries[briefingpage].mission_num][difficulty];
    {   /* mission_timer Extended Option ON: the debrief Time: gets the same
         * hundredths as the HUD timer. DISPLAY ONLY - fileUnlockStage...
         * still records whole seconds, the save format is untouched. */

        if (portMissionTimer())
        {
            sprintf(stagename, "%02d:%02d.%02d", missiontime / 60, missiontime % 60, ((missiontimer % 60) * 100) / 60);   /* mm:ss.cc, as the HUD */
        }
        else
        {
            sprintf(stagename, "%02d:%02d", missiontime / 60, missiontime % 60);
        }
    }
    x = 0x82;
    y = 0xA7;
    DL = frontPrintText(DL, &x, &y, stagename, ptrFontZurichBoldChars, ptrFontZurichBold, 0xFF, viGetX(), viGetY(), 0, 0);

    if (g_NewCheatUnlocked) {
        stagename[0] = '\0';
        sprintf(stagename, "     [%s]", langGet(getStringID(LTITLE, TITLE_STR_275_NEWCHEATAVAILABLE))); //New Cheat Available
        DL = frontPrintText(DL, &x, &y, stagename, ptrFontZurichBoldChars, ptrFontZurichBold, 0xA00000FF, viGetX(), viGetY(), 0, 0);
    }


    if ((targettime > 0) && (selected_difficulty != DIFFICULTY_007)) {
        text = langGet(getStringID(LTITLE, TITLE_STR_274_TARGET)); //Target:
        x = 0x37;
        y = y2 + 0xA9;
        DL = frontPrintText(DL, &x, &y, text, ptrFontZurichBoldChars, ptrFontZurichBold, 0xFF, viGetX(), viGetY(), 0, 0);
        stagename[0] = '\0';
        sprintf(stagename, "%02d:%02d", targettime / 60, targettime % 60);
        x = 0x82;
        y = y2 + 0xA9;
        DL = frontPrintText(DL, &x, &y, stagename, ptrFontZurichBoldChars, ptrFontZurichBold, 0xFF, viGetX(), viGetY(), 0, 0);
        if (besttime >= 0) {
            if (besttime < 0x3FF) {
                stagename[0] = '\0';
                if (besttime >= 0) {
                    sprintf(stagename, "     (%s  %02d:%02d)", langGet(getStringID(LTITLE, TITLE_STR_273_BESTTIME)), besttime / 60, besttime % 60); //Best Time:
                    {   /* the same text as the difficulty screen (hundredths when kept) */
                        char bt[16];

                        if (portBestTimeText(selected_folder_num, mission_folder_setup_entries[briefingpage].mission_num,
                                             selected_difficulty, bt, (s32) sizeof(bt)))
                        {
                            sprintf(stagename, "     (%s  %s)", langGet(getStringID(LTITLE, TITLE_STR_273_BESTTIME)), bt);
                        }
                    }
                }
                else {
                    sprintf(stagename, "");
                }
                DL = frontPrintText(DL, &x, &y, stagename, ptrFontZurichBoldChars, ptrFontZurichBold, 0xFF, viGetX(), viGetY(), 0, 0);
            }
        }
    }
    else {
        if (besttime >= 0) {
            if (besttime < 0x3FF) {
                text = langGet(getStringID(LTITLE, TITLE_STR_273_BESTTIME)); //Best Time:
                x = 0x37;
                y = y2 + 0xA9;
                DL = frontPrintText(DL, &x, &y, text, ptrFontZurichBoldChars, ptrFontZurichBold, 0xFF, viGetX(), viGetY(), 0, 0);
                stagename[0] = '\0';
                sprintf(stagename, "%02d:%02d", besttime / 60, besttime % 60);
                {   /* the same text as the difficulty screen (hundredths when kept) */
                    char bt[16];

                    if (portBestTimeText(selected_folder_num, mission_folder_setup_entries[briefingpage].mission_num,
                                         selected_difficulty, bt, (s32) sizeof(bt)))
                    {
                        sprintf(stagename, "%s", bt);
                    }
                    else if (portDifficultyPreset() && !portCoopActive()
                             && portPresetTimeText(selected_folder_num, mission_folder_setup_entries[briefingpage].mission_num,
                                                   portDifficultyPreset(), bt, (s32) sizeof(bt), portBestTimeHundredths()))
                    {
                        sprintf(stagename, "%s", bt);
                    }
                }
                x = 0x82;
                y = y2 + 0xA9;
                DL = frontPrintText(DL, &x, &y, stagename, ptrFontZurichBoldChars, ptrFontZurichBold, 0xFF, viGetX(), viGetY(), 0, 0);
            }
        }
    }


    text = langGet(getStringID(LTITLE, TITLE_STR_106_ACCURACY)); //Accuracy:*
    x = 0x37;
    y = 0xCC;
    DL = frontPrintText(DL, &x, &y, text, ptrFontZurichBoldChars, ptrFontZurichBold, 0xFF, viGetX(), viGetY(), 0, 0);
    if (shotsfired > 0) {
        hitPct = (hitshots * 100.0f) / shotsfired;
    }
    else {
        hitPct = 0.0f;
    }
    sprintf(stagename, "%.1f%%",  hitPct);
    x = 0x82;
    y = 0xCC;
    DL = frontPrintText(DL, &x, &y, stagename, ptrFontZurichBoldChars, ptrFontZurichBold, 0xFF, viGetX(), viGetY(), 0, 0);


    text = langGet(getStringID(LTITLE, TITLE_STR_107_WEAPONOFCHOICE)); //Weapon of choice:*
    x = 0x37;
    y = 0xDC;
    DL = frontPrintText(DL, &x, &y, text, ptrFontZurichBoldChars, ptrFontZurichBold, 0xFF, viGetX(), viGetY(), 0, 0);
    strcpy(stagename, frontGetPlayersFavoriteWeaponInHand(0, 0));
    if ((array_favweapon[0][0] > 0) && (array_favweapon[0][1] == array_favweapon[0][0]))
    {
        temp = strlen(stagename)-1;
        sprintf(&stagename[temp], " x 2\n");
    }
    x = 0xBE;
    y = 0xDC;
    DL = frontPrintText(DL, &x, &y, stagename, ptrFontZurichBoldChars, ptrFontZurichBold, 0xFF, viGetX(), viGetY(), 0, 0);


    text = langGet(getStringID(LTITLE, TITLE_STR_108_SHOTTOTAL)); //Shot total:*
    x = 0x37;
    y = 0xF4;
    DL = frontPrintText(DL, &x, &y, text, ptrFontZurichBoldChars, ptrFontZurichBold, 0xFF, viGetX(), viGetY(), 0, 0);
    sprintf(stagename, "%d", shotsfired);
    x = 0x82;
    y = 0xF4;
    DL = frontPrintText(DL, &x, &y, stagename, ptrFontZurichBoldChars, ptrFontZurichBold, 0xFF, viGetX(), viGetY(), 0, 0);


    text = langGet(getStringID(LTITLE, TITLE_STR_109_HEADHITS)); //Head hits:*
    x = 0xB4;
    y = 0xF4;
    DL = frontPrintText(DL, &x, &y, text, ptrFontZurichBoldChars, ptrFontZurichBold, 0xFF, viGetX(), viGetY(), 0, 0);
    sprintf(stagename, "%d (%d%%)", headshots, (s32)(floorFloat(((headshots * 100.0f) / allhits) + 0.5f)));
    x = 0x12C;
    y = 0xF4;
    DL = frontPrintText(DL, &x, &y, stagename, ptrFontZurichBoldChars, ptrFontZurichBold, 0xFF, viGetX(), viGetY(), 0, 0);


    text = langGet(getStringID(LTITLE, TITLE_STR_110_BODYHITS)); //Body hits:*
    x = 0xB4;
    y = y2 + 0xF4;
    DL = frontPrintText(DL, &x, &y, text, ptrFontZurichBoldChars, ptrFontZurichBold, 0xFF, viGetX(), viGetY(), 0, 0);
    sprintf(stagename, "%d (%d%%)", bodyshots, (s32)floorFloat(((bodyshots * 100.0f) / allhits) + 0.5f));
    x = 0x12C;
    y = y2 + 0xF4;
    DL = frontPrintText(DL, &x, &y, stagename, ptrFontZurichBoldChars, ptrFontZurichBold, 0xFF, viGetX(), viGetY(), 0, 0);


    text = langGet(getStringID(LTITLE, TITLE_STR_111_LIMBHITS)); //Limb hits:*
    x = 0xB4;
    y = (y2 * 2) + 0xF4;
    DL = frontPrintText(DL, &x, &y, text, ptrFontZurichBoldChars, ptrFontZurichBold, 0xFF, viGetX(), viGetY(), 0, 0);
    sprintf(stagename, "%d (%d%%)", limbshots, (s32)floorFloat(((limbshots * 100.0f) / allhits) + 0.5f));
    x = 0x12C;
    y = (y2 * 2) + 0xF4;
    DL = frontPrintText(DL, &x, &y, stagename, ptrFontZurichBoldChars, ptrFontZurichBold, 0xFF, viGetX(), viGetY(), 0, 0);


    text = langGet(getStringID(LTITLE, TITLE_STR_112_OTHER)); //Others:*
    x = 0xB4;
    y = (y2 * 3) + 0xF4;
    temp = reg5 + reg4;
    DL = frontPrintText(DL, &x, &y, text, ptrFontZurichBoldChars, ptrFontZurichBold, 0xFF, viGetX(), viGetY(), 0, 0);
    sprintf(stagename, "%d (%d%%)", temp, (s32)floorFloat(((temp * 100.0f) / allhits) + 0.5f));
    x = 0x12C;
    y = (y2 * 3) + 0xF4;
    DL = frontPrintText(DL, &x, &y, stagename, ptrFontZurichBoldChars, ptrFontZurichBold, 0xFF, viGetX(), viGetY(), 0, 0);


    text = langGet(getStringID(LTITLE, TITLE_STR_113_KILLTOTAL)); //Kill total:*
    x = 0x37;
    y = y2 + 0xF4;
    DL = frontPrintText(DL, &x, &y, text, ptrFontZurichBoldChars, ptrFontZurichBold, 0xFF, viGetX(), viGetY(), 0, 0);
    sprintf(stagename, "%d", killcount);
    x = 0x82;
    y = y2 + 0xF4;
    DL = frontPrintText(DL, &x, &y, stagename, ptrFontZurichBoldChars, ptrFontZurichBold, 0xFF, viGetX(), viGetY(), 0, 0);


    DL = frontAddNextTabText(DL);
    DL = frontAddPreviousTabText(DL);
    DL = frontDrawCursor(DL);

    return DL;
}


//********************************************************************************************************
//CHEAT SCREEN
//********************************************************************************************************


void init_menu15_cheat(void)
{
    int i;

    port_cheat_tab = FALSE;

    tab_start_selected = FALSE;
    tab_next_selected = FALSE;
    tab_prev_selected = FALSE;
    tab_prev_highlight = FALSE;
    tab_next_highlight = FALSE;
    tab_start_highlight = FALSE;
    totalunlockedcheats = 0x0;

    {   /* CHEAT HINTS: the locked cheats too, greyed, in cheat order */
        const s32 hints = portCheatHints();

        portCheatLayoutFromCart();   /* this cart's rows per column / top y */

        for (i = 1; i != CHEAT_INVALID; i++) {
            const s32 lockedrow = hints && !cheat_available[i] && portCheatStageIndex(i) >= 0
                && port_cheat_unlock_rule[i] < 0 && cheatGetMenuTextPointer(i) != NULL;

            if (cheat_available[i] || (lockedrow && totalunlockedcheats < 2 * port_cheat_rows)) {
                port_cheat_row_locked[totalunlockedcheats] = (s8) lockedrow;
                arrayUnlockedCheats[totalunlockedcheats] = i;
                totalunlockedcheats++;
            }
        }
    }
    load_walletbond();
}


void update_menu15_cheat(void)
{
  int i;
  u32 appendsp;
  u32 appendmp;

  appendsp = FALSE;
  appendmp = FALSE;

  for (i = 1; i != CHEAT_INVALID; i++) {
    if (g_CheatActivated[i]) {
        appendsp = TRUE;
        if (cheatCheckIfMPCheat(i)
            /* these six reach MP from the Multiplayer Options sheet,
             * never from this menu (lv.c), so a pick here is no MP cheat */
            && i != CHEAT_INVISIBILITY && i != CHEAT_DK_MODE && i != CHEAT_TINY_BOND
            && i != CHEAT_PAINTBALL && i != CHEAT_NO_RADAR_MP && i != CHEAT_TURBO_MODE
            ) {
            appendmp = TRUE;
        }
    }
  };

  g_AppendCheatSinglePlayer = appendsp;
  g_AppendCheatMultiPlayer = appendmp;
}


// Address 0x7F017C88 NTSC
void interface_menu15_cheat(void)
{
    s32 i;

    viSetFovY(FOV_Y_F);
    viSetAspect(ASPECT_RATIO_SD);
    viSetZRange(100.0f, 10000.0f);
    viSetUseZBuf(0);

    MP_menu_selected_option = 0;

    if (joyGetButtons(PLAYER_1, A_BUTTON|Z_TRIG) == 0)
    {
        tab_prev_highlight = 0;
        tab_next_highlight = 0;
        tab_start_highlight = 0;
        cheathighlighted = 0;

        if (frontCheckCursorOnPreviousTab())
        {
            tab_prev_highlight = 1;
        }
        else if (frontCheckCursorOnStartTab())
        {
            tab_start_highlight = 1;
            cheathighlighted = -1;   /* no row lit under the tab (Rare's draw tests only PREVIOUS) */
        }
        else if (port_cheat_tab)
        {   /* one column, Rare's pitch; above the first row is the first */
            for (i = PORT_CHEAT_COUNT - 1; i >= 0; i--)
            {
                if ((s32) cursor_v_pos >= (i * 0x14) + 0x35)
                {
                    cheathighlighted = i;
                    break;
                }
            }
        }
        else
        {
            if (totalunlockedcheats >= port_cheat_rows + 1)
            {
                i = totalunlockedcheats - (port_cheat_rows + 1);
                if ((s32) cursor_h_pos >= 0xDC)
                {
                    for (; i >= 0; i--)
                    {
                        if ((s32) cursor_v_pos >= (i * 0x14) + port_cheat_y0)
                        {
                            cheathighlighted = i + port_cheat_rows;
                            break;
                        }
                    }
                }
            }

            if (cheathighlighted == 0)
            {
                i = (totalunlockedcheats >= port_cheat_rows + 1)
                    ? port_cheat_rows - 1
                    : totalunlockedcheats - 1;

                for (; i >= 0; i--)
                {
                    if ((s32) cursor_v_pos >= (i * 0x14) + port_cheat_y0)
                    {
                        cheathighlighted = i;
                        break;
                    }
                }
            }
        }
    }

    if (joyGetButtonsPressedThisFrame(PLAYER_1, A_BUTTON|Z_TRIG))
    {
        if (tab_prev_highlight != 0)
        {
            tab_prev_selected = 1;
        }
        else if (tab_start_highlight != 0)
        {
            port_cheat_tab = !port_cheat_tab;
            cheathighlighted = 0;
        }
        else
        {
            MP_menu_selected_option = 1;
        }

        sndPlaySfx((struct ALBankAlt_s *) g_musicSfxBufferPtr, DOOR_METAL_CLOSE2_SFX, NULL);
    }
    else if (joyGetButtonsPressedThisFrame(0, 0x4000U) != 0)
    {
        tab_prev_selected = 1;
        sndPlaySfx((struct ALBankAlt_s *) g_musicSfxBufferPtr, DOOR_METAL_CLOSE2_SFX, NULL);
    }

    disable_all_switches(walletinst[0]);
    set_item_visibility_in_objinstance(walletinst[0], SW_TABS, 1);
    set_item_visibility_in_objinstance(walletinst[0], SW_BLANK, 1);
    set_item_visibility_in_objinstance(walletinst[0], SW_CLASSIFIED, 1);
    frontUpdateControlStickPosition();

    if (tab_prev_selected && port_cheat_tab)
    {   /* backing out of the PORT list returns to Rare's list */
        port_cheat_tab = FALSE;
        tab_prev_selected = FALSE;
        cheathighlighted = 0;
        return;
    }

    if (tab_prev_selected)
    {
        frontChangeMenu(MENU_MODE_SELECT, 0);
        setCursorPOSforMode(gamemode);
        return;
    }

    if (MP_menu_selected_option)
    {
    if (port_cheat_tab)
    {
        i = port_cheat_ids[cheathighlighted];
        g_CheatActivated[i] = 1 - g_CheatActivated[i];
        return;
    }
    i = arrayUnlockedCheats[cheathighlighted];
    if (port_cheat_row_locked[cheathighlighted])
    {
        return;   /* a locked cheat (Cheat Hints) has nothing to switch */
    }
        g_CheatActivated[i] = 1 - g_CheatActivated[i];
    }
}


// Address 0x7F017F5C NTSC
// Address 0x7F017EB8 PAL
Gfx * constructor_menu15_cheat(Gfx *DL)
{
    s32 padding;
    s32 strID;
    s32 var_fp;
    s32 sp88;
    s32 sp84;
    s32 sp80;
    s32 sp7C;
    u8 *temp_v0;
    s32 var_s5;

    DL = viSetFillColor(DL,0,0,0);
    DL = viFillScreen(DL);
#ifdef VERSION_EU
    DL = viFillScreen(DL);
    DL = viFillScreen(DL);
    DL = viFillScreen(DL);
#endif
    DL = frontSetupMenuBackground(DL);
    DL = microcode_constructor(DL);

    if (port_cheat_tab)
    {   /* Rare's first column, as drawn below */
        for (var_fp = 0; var_fp < PORT_CHEAT_COUNT; var_fp++)
        {
            DL = portCheatDrawLine(DL, 0, var_fp, portCheatName(var_fp), g_CheatActivated[port_cheat_ids[var_fp]],
                                   (var_fp == cheathighlighted) && !frontCheckCursorOnPreviousTab() && !frontCheckCursorOnStartTab());
        }
        DL = portSheetDrawHeading(DL, "PORT CHEATS\n", NULL);
        DL = portAddTopTabText(DL, "CHEATS\n");
        DL = frontAddPreviousTabText(DL);
        DL = frontDrawCursor(DL);
        return DL;
    }
    if (port_cheat_y0 >= 0x35)
    {   /* Rare's list from its own line: the title line above it is free (a cart that starts higher keeps it) */
        DL = portSheetDrawHeading(DL, "CHEATS\n", NULL);
    }

    for (var_fp = 0; var_fp < ((totalunlockedcheats >= port_cheat_rows + 1) ? port_cheat_rows : totalunlockedcheats); var_fp++)
    {
        temp_v0 = cheatGetMenuTextPointer(arrayUnlockedCheats[var_fp]);
        if (port_cheat_row_locked[var_fp])
        {   /* CHEAT HINTS: a locked cheat keeps its name hidden (Murk 2026-11-01) */
            temp_v0 = (u8 *) "??????????\n";
        }
        textMeasure(&sp80, &sp7C, temp_v0, ptrFontZurichBoldChars, ptrFontZurichBold, 0);

        sp88 = 0x37;
        sp84 = (var_fp * 0x14) + port_cheat_y0;
        if ((var_fp == cheathighlighted) && (frontCheckCursorOnPreviousTab() == 0))
        {
            DL = microcode_constructor_related_to_menus(DL, sp88 - 2, sp84 - 1, sp88 + sp7C + 5, sp84 + 0xE, 0x32);
        }

        if (port_cheat_row_locked[var_fp])
        {   /* CHEAT HINTS: a locked cheat, greyed, "N/A" for its value */
            DL = frontPrintText(DL, &sp88, &sp84, temp_v0, ptrFontZurichBoldChars, ptrFontZurichBold, 0x80, viGetX(), viGetY(), 0, 0);
            sp88 = 0xB3;
            sp84 = (var_fp * 0x14) + port_cheat_y0;
            DL = frontPrintText(DL, &sp88, &sp84, (u8 *) "N/A\n", ptrFontZurichBoldChars, ptrFontZurichBold, 0x80, viGetX(), viGetY(), 0, 0);
            continue;
        }
        DL = frontPrintText(DL, &sp88, &sp84, temp_v0, ptrFontZurichBoldChars, ptrFontZurichBold, 0xFF, viGetX(), viGetY(), 0, 0);

        strID  = (g_CheatActivated[arrayUnlockedCheats[var_fp]]) ? getStringID(LTITLE, TITLE_STR_115_ON) : getStringID(LTITLE, TITLE_STR_116_OFF);
        temp_v0 = langGet(strID);
        textMeasure(&sp80, &sp7C, temp_v0, ptrFontZurichBoldChars, ptrFontZurichBold, 0);

        sp88 = 0xB3;
        sp84 = (var_fp * 0x14) + port_cheat_y0;

        DL = frontPrintText(DL, &sp88, &sp84, temp_v0, ptrFontZurichBoldChars, ptrFontZurichBold, (g_CheatActivated[arrayUnlockedCheats[var_fp]]) ? 0xA00000FF : 0xFF, viGetX(), viGetY(), 0, 0);
    }

    if (totalunlockedcheats >= port_cheat_rows + 1)
    {
        for (var_fp = 0; var_fp < (totalunlockedcheats - port_cheat_rows); var_fp++)
        {
            temp_v0 = cheatGetMenuTextPointer(arrayUnlockedCheats[var_fp + port_cheat_rows]);
            if (port_cheat_row_locked[var_fp + port_cheat_rows])
            {   /* CHEAT HINTS: a locked cheat keeps its name hidden (Murk 2026-11-01) */
                temp_v0 = (u8 *) "??????????\n";
            }
            textMeasure(&sp80, &sp7C, temp_v0, ptrFontZurichBoldChars, ptrFontZurichBold, 0);

            sp88 = 0xDC;
            sp84 = (var_fp * 0x14) + port_cheat_y0;
            if ((var_fp + port_cheat_rows == cheathighlighted) && (frontCheckCursorOnPreviousTab() == 0))
            {
                DL = microcode_constructor_related_to_menus(DL, sp88 - 2, sp84 - 1, sp88 + sp7C + 5, sp84 + 0xE, 0x32);
            }

            if (port_cheat_row_locked[var_fp + port_cheat_rows])
            {   /* CHEAT HINTS: as the first column */
                DL = frontPrintText(DL, &sp88, &sp84, temp_v0, ptrFontZurichBoldChars, ptrFontZurichBold, 0x80, viGetX(), viGetY(), 0, 0);
                sp88 = 0x158;
                sp84 = (var_fp * 0x14) + port_cheat_y0;
                DL = frontPrintText(DL, &sp88, &sp84, (u8 *) "N/A\n", ptrFontZurichBoldChars, ptrFontZurichBold, 0x80, viGetX(), viGetY(), 0, 0);
                continue;
            }
            DL = frontPrintText(DL, &sp88, &sp84, temp_v0, ptrFontZurichBoldChars, ptrFontZurichBold, 0xFF, viGetX(), viGetY(), 0, 0);

            strID  = (g_CheatActivated[arrayUnlockedCheats[var_fp + port_cheat_rows]]) ? getStringID(LTITLE, TITLE_STR_115_ON) : getStringID(LTITLE, TITLE_STR_116_OFF);
            temp_v0 = langGet(strID);
            textMeasure(&sp80, &sp7C, temp_v0, ptrFontZurichBoldChars, ptrFontZurichBold, 0);

            sp88 = 0x158;
            sp84 = (var_fp * 0x14) + port_cheat_y0;
            strID = (g_CheatActivated[arrayUnlockedCheats[var_fp + port_cheat_rows]]) ? 0xA00000FF : 0xFF;

            DL = frontPrintText(DL, &sp88, &sp84, temp_v0, ptrFontZurichBoldChars, ptrFontZurichBold, strID, viGetX(), viGetY(), 0, 0);
        }
    }

    {   /* CHEAT HINTS: the highlighted cheat's condition in the sheets' help box */
        if (portCheatHints() && cheathighlighted >= 0 && cheathighlighted < totalunlockedcheats
            && !frontCheckCursorOnPreviousTab() && !frontCheckCursorOnStartTab())
        {
            const char *hint = portCheatHint((s32) arrayUnlockedCheats[cheathighlighted],
                                             port_cheat_row_locked[cheathighlighted]);

            if (hint[0] != '\0')
            {
                char line[110];
                s32 x = PORT_SHEET_LABEL_X;
                s32 y = (PORT_SHEET_HELP_Y0 + PORT_SHEET_HELP_Y1) / 2 - 7;

                DL = portSheetDrawPanel(DL, PORT_SHEET_HELP_X0, PORT_SHEET_HELP_Y0, PORT_SHEET_HELP_X1, PORT_SHEET_HELP_Y1, 2.0f);
                snprintf(line, sizeof(line), "%s\n", hint);
                DL = frontPrintText(DL, &x, &y, line, ptrFontZurichBoldChars, ptrFontZurichBold, 0xFF,
                                    viGetX(), viGetY(), 0, 0);
            }
        }
    }
    DL = portAddTopTabText(DL, "PORT\n");
    DL = frontAddPreviousTabText(DL);

    DL = frontDrawCursor(DL);

    return DL;
}


//********************************************************************************************************
//NO CONTROLLER SCREEN
//********************************************************************************************************
void init_menu16_nocontroller(void) {
    return;
}


void update_menu16_nocontrollers(void) {
    return;
}


void interface_menu16_nocontrollers(void) {
    return;
}


Gfx *constructor_menu16_nocontrollers(Gfx *DL)
{
    s32 y2;
    s32 x2;
    s32 x;
    s32 y;
    s32 text;
    s32 conConnected = joyGetConnectedControllers();
    s32 numContCon = 0;

    if ((conConnected & 8)) {
        numContCon++;
    }
    if ((conConnected & 4)) {
        numContCon++;
    }
    if ((conConnected & 2)) {
        numContCon++;
    }
    DL = microcode_constructor(clear_framebuffer_black(DL));


    if ((numContCon == 0) || (numContCon == 1) || (numContCon == 2) || (numContCon == 3)) {
        text = langGet(getStringID(LTITLE, TITLE_STR_118_NOCONT)); //NO CONTROLLER IN CONTROLLER SOCKET 1
    }
    textMeasure(&y2, &x2, text, ptrFontZurichBoldChars, ptrFontZurichBold, 0);
    x = 0xDC - (x2 >> 1);
    y = 0x99 - (y2 >> 1);
#ifdef BUGFIX_R1
    if (j_text_trigger) {
        DL = textRenderOutlined(DL, &x, &y, text, ptrFontZurichBoldChars, ptrFontZurichBold, -1, 0x8000FF, viGetX(), viGetY(), 0, 0);
    }
    else {
#endif
        DL = textRender(DL, &x, &y, text, ptrFontZurichBoldChars, ptrFontZurichBold, -1, viGetX(), viGetY(), 0, 0);
#ifdef BUGFIX_R1
    }
#endif


    if ((numContCon == 0) || (numContCon == 1) || (numContCon == 2) || (numContCon == 3)) {
        text = langGet(getStringID(LTITLE, TITLE_STR_119_ATTACHCONT)); //PLEASE POWER OFF AND ATTACH A CONTROLLER
    }
    textMeasure(&y2, &x2, text, ptrFontZurichBoldChars, ptrFontZurichBold, 0);
    x = 0xDC - (x2 >> 1);
    y = 0xB1 - (y2 >> 1);
#ifdef BUGFIX_R1
    if (j_text_trigger) {
        DL = textRenderOutlined(DL, &x, &y, text, ptrFontZurichBoldChars, ptrFontZurichBold, -1, 0x8000FF, viGetX(), viGetY(), 0, 0);
    }
    else {
#endif
        DL = textRender(DL, &x, &y, text, ptrFontZurichBoldChars, ptrFontZurichBold, -1, viGetX(), viGetY(), 0, 0);
#ifdef BUGFIX_R1
    }
#endif

    return DL;
}


/* PORT: the strings a solo mission folder POINTS at - its numeral ("1",
 * "i", "ii"; Goldfinger renumbers the parts, " 3" / " 5") and its briefing
 * file name. The folder table itself is served (romdata_tables.c), but its
 * pointers keep the compiled strings - and a cart that restructured its
 * folders (Goldfinger, TND, TSWLM) points each entry at other strings.
 * Each entry's two pointers are read off the cart's table (where the code
 * builds its address) and the strings they reach are copied into port
 * buffers when they differ. Called from cartconst.c at every cart load
 * (the table is snapshot-restored by a soft reset first). */
void portFolderStringsServe(void)
{
    static char texts[30][2][32];
    s32 i, k, n = 0;
    int ok = 1;
    const u32 va = romdataCodeLuiAddiu(0x7F00BB2Cu, 0x7F00BB30u, &ok);

    if (!ok)
    {
        return;
    }
    for (i = 0; i < 30 && mission_folder_setup_entries[i].string_ptr != NULL; i++)
    {
        for (k = 0; k < 2; k++)
        {
            void **host = k == 0 ? &mission_folder_setup_entries[i].string_ptr : &mission_folder_setup_entries[i].briefing_name_ptr;
            const char *cart = romdataCdataString(romdataCdataReadU32(va + (u32) i * 28u + (k == 0 ? 0u : 0x18u)));

            if (cart == NULL || (k == 0 && *host == NULL) || (*host != NULL && strcmp(cart, (const char *) *host) == 0) || strlen(cart) >= sizeof(texts[i][k]))
            {
                continue;
            }
            portConLogf("ge: mission folders: entry %d %s \"%s\" on this cart (compiled \"%s\")\n", i, k == 0 ? "numeral" : "briefing file",
                        cart, *host != NULL ? (const char *) *host : "(none)");
            strcpy(texts[i][k], cart);
            *host = texts[i][k];
            n++;
        }
    }
}

void do_extended_cast_display(bool doExtended)
{
    full_actor_intro = doExtended;
    if (doExtended)
    {
        intro_character_index = 0;
        return;
    }
    intro_character_index = CART_K(CK_CAST_SHORT_FIRST, 1);
}


//********************************************************************************************************
//CAST SCREEN
//********************************************************************************************************
void init_menu18_displaycast(void)
{
    u8 *bufferPtr;
    s32 bufferRemaining;
    s32 allocSize;
    struct coord3d subOffset;
    struct texpool texPool;
    enum BODIES body;
    enum HEADS head;
    s32 weaponProp;
    ModelFileHeader *bodyHeader;
    ModelFileHeader *headHeader;
    ModelFileHeader *weaponHeader;
    s32 padding;
    bool flip;
    s32 cameraPreset;
    struct intro_random_rifles rifles;
    struct intro_random_pistols pistols;
    
    bufferPtr = ptr_logo_and_walletbond_DL;
    subOffset = zeroCoord;
    headHeader = NULL;
    flip = randomGetNext() & 1;

    if ((full_actor_intro != 0) && (intro_character_index == 0))
    {
        /* GLOBAL VOLUMES: vanilla played the intro at full volume whatever
         * the music setting; apply it here too. */
        musicTrack1ApplySeqpVol((u16) portMusicVolumeRawSafe());
        g_musicXTrack1Fade = 0;
        musicTrack1Play(M_INTRO);
    }

    for (intro_animation_count = 0; intro_animation_table[intro_animation_count].animID >= 0; intro_animation_count++)
    {
        // empty
    }

    randomly_selected_intro_animation = randomGetNext() % ((u32) intro_animation_count);
    body = intro_char_table[intro_character_index].body;
    head = intro_char_table[intro_character_index].head;
    cameraPreset = intro_animation_table[randomly_selected_intro_animation].camera_preset;
    
    /* The cast's outfit/variant ids below are code constants, and twelve of
     * Murk's carts patch them in their own code (Goldfinger's Bond outfits are
     * 8/9/22/25 with head 74, MarioCharacters compares 122/124/123). Read
     * each from THIS cart's li at the stock address (chr.c portChrCodeLi);
     * the pair is then checked like every other id. */
#define CAST_LI(vaddr, rt, value) portChrCodeLi(vaddr, rt, value, NULL)
#define CAST_CMP(vaddr, value) portChrCodeCmp(vaddr, value)   /* a compare: any constant, a never-match too */
    if (body == CAST_CMP(0x7F0187C4, BODY_Special_Operations_Uniform))
    {
        // Keep the multiple assignments on the same line for matching.
        switch (randomGetNext() % 5U) 
        { 
            case 0: 
                break; 
            case 1: 
                body = CAST_LI(0x7F01881C, 12, BODY_Formal_Wear); head = CAST_LI(0x7F018820, 13, HEAD_Male_Brosnan_Default); 
                break; 
            case 2: 
                body = CAST_LI(0x7F018830, 14, BODY_Jungle_Fatigues); head = CAST_LI(0x7F018834, 8, HEAD_Male_Brosnan_Default); 
                break; 
            case 3: 
                body = CAST_LI(0x7F018844, 25, BODY_Parka); head = CAST_LI(0x7F018848, 15, HEAD_Male_Brosnan_Default);
                break; 
            case 4: 
                body = CAST_LI(0x7F018858, 24, BODY_Brosnan_Tuxedo); head = CAST_LI(0x7F01885C, 9, HEAD_Male_Brosnan_Tuxedo); 
            break; 
        } 
    } 
    else if (body == CAST_CMP(0x7F018870, BODY_Natalya_Skirt)) 
    { 
        if (randomGetNext() & 1) 
        { 
            body = CAST_LI(0x7F018890, 12, BODY_Natalya_Jungle_Fatigues); 
        } 
    } 
    else if ((body == CAST_CMP(0x7F01887C, BODY_Trevelyan_006)) && (randomGetNext() & 1))
    { 
        body = CAST_LI(0x7F0188B8, 8, BODY_Trevelyan_Janus); 
    } 
#undef CAST_LI
#undef CAST_CMP

    if (head == HEAD_RANDOM) 
    { 
        head = get_random_head(body); 
    } 
    body = portChrIdCheck(body, PORT_CHRID_BODY | PORT_CHRID_NAMED, -1, "cast body");
    if (head >= 0)
    {
        head = portChrIdCheck(head, PORT_CHRID_HEAD | PORT_CHRID_NAMED, body, "cast head");
    }

    allocSize = 0x19000; 
    bufferRemaining = 0x18160; 

    if (1);

    bufferRemaining = bufferRemaining + allocSize; 

    zbufSetBuffer(ALIGN64_V2(bufferPtr + bufferRemaining), Z_BUFFER_4_3_WIDTH, Z_BUFFER_4_3_HEIGHT);
    texInitPool(&texPool, bufferPtr, allocSize);

    bufferRemaining -= allocSize;
    bufferPtr += allocSize;
    bodyHeader = c_item_entries[body].header;

    load_object_fill_header(c_item_entries[body].header, c_item_entries[body].filename, bufferPtr, bufferRemaining, &texPool);
    allocSize = ALIGN64_V2(get_pc_buffer_remaining_value(c_item_entries[body].filename));
    bufferRemaining -= allocSize;
    bufferPtr += allocSize;

    if (head >= 0)
    {
        headHeader = c_item_entries[head].header;
        load_object_fill_header(c_item_entries[head].header, c_item_entries[head].filename, bufferPtr, bufferRemaining, &texPool);
        allocSize = ALIGN64_V2(get_pc_buffer_remaining_value(c_item_entries[head].filename));
        bufferRemaining -= allocSize;
        bufferPtr += allocSize;
    }

    cast_model = setup_chr_instance(body, head, bodyHeader, headHeader, 0);
    modelSetScale((Model *) cast_model, 0.1f);

    if (cameraPreset != INTRO_WEAPON_TYPE_NONE)
    {
        if (cameraPreset == INTRO_WEAPON_TYPE_RIFLE)
        {
            rifles = random_rifles_in_intro;
            weaponProp = rifles.props[randomGetNext() % 6];
        }
        else
        {
            pistols = random_pistols_in_intro;
            weaponProp = pistols.props[randomGetNext() % 10];
        }

        // Replace Cougar Magnum with PP7 if Cradle has not been completed on any folder.
        if (weaponProp == PROP_CHRRUGER)
        {
            if (fileIsCradleCompletedAnyFolder() == FALSE)
            {
                weaponProp = PROP_CHRWPPK;
            }
        }

        // Replace Laser with PP7 if Aztec has not been completed on Secret Agent or 00 Agent on any folder.
        if (weaponProp == PROP_CHRLASER)
        {
            if (check_aztec_completed_any_folder_secret_00() == FALSE)
            {
                weaponProp = PROP_CHRWPPK;
            }
        }

        // Replace Golden Gun with PP7 if Egyptian has not been completed on 00 Agent on any folder.
        if (weaponProp == PROP_CHRGOLDEN)
        {
            if (fileIsEgyptCompletedOn00AnyFolder() == FALSE)
            {
                weaponProp = PROP_CHRWPPK;
            }
        }

        weaponHeader = PitemZ_entries[weaponProp].header;
        load_object_fill_header(weaponHeader, PitemZ_entries[weaponProp].filename, bufferPtr, bufferRemaining, &texPool);
        allocSize = ALIGN64_V2(get_pc_buffer_remaining_value(PitemZ_entries[weaponProp].filename));
        bufferRemaining -= allocSize;
        bufferPtr += allocSize;

        modelCalculateRwDataLen(weaponHeader);
        cast_model_weapon = modelmgrInstantiateModel(weaponHeader);
        modelSetScale(cast_model_weapon, 0.1f);
        cast_model_weapon->attachedto = cast_model;
        cast_model_weapon->attachedto_objinst = cast_model->obj->Switches[(flip != FALSE) ? (5) : (3)];
    }
    else
    {
        cast_model_weapon = NULL;
    }

    modelSetAnimTranslationScale(cast_model, 0.1f);
    setsuboffset(cast_model, &subOffset);
    setsubroty(cast_model, 0.0f);

#if defined VERSION_EU
    modelSetAnimPlaySpeed(cast_model, 0.6f, 0);
#else
    modelSetAnimPlaySpeed(cast_model, 0.5f, 0);
#endif
    modelSetAnimation(cast_model, animation_table_ptrs1[intro_animation_table[randomly_selected_intro_animation].animID], flip, intro_animation_table[randomly_selected_intro_animation].startframeoffset, intro_animation_table[randomly_selected_intro_animation].playback_speed, 0.0f);

    g_MenuTimer = 0;
    cast_camera_dist_start = ((((f32) ((u32) randomGetNext())) * (1.0f / U32_MAX)) * 80.0f) + 70.0f;
    cast_camera_dist_end = ((((f32) ((u32) randomGetNext())) * (1.0f / U32_MAX)) * 80.0f) + 70.0f;
    cast_camera_angle_start = ((((f32) ((u32) randomGetNext())) * (1.0f / U32_MAX)) - 0.5f) * M_TAU_F;
    cast_camera_angle_end = ((((f32) ((u32) randomGetNext())) * (1.0f / U32_MAX)) - 0.5f) * 2.5132742f;
    cast_camera_height_start = ((((f32) ((u32) randomGetNext())) * (1.0f / U32_MAX)) * 200.0f) + (-100.0f);
    cast_camera_height_end = ((((f32) ((u32) randomGetNext())) * (1.0f / U32_MAX)) * 200.0f) + (-100.0f);
    cast_camera_dist = cast_camera_dist_start;
    cast_camera_angle = cast_camera_angle_start;
    cast_camera_height = cast_camera_height_start;
    cast_camera_reset = TRUE;
    cast_rootpos_smoothed.f[0] = 0.0f;
    cast_rootpos_smoothed.f[1] = 0.0f;
    cast_rootpos_smoothed.f[2] = 0.0f;
}


void update_menu18_displaycast(void) {
    if (cast_model != 0) {
        clear_aircraft_model_obj(cast_model);
    }
    if (cast_model_weapon != 0) {
        clear_model_obj(cast_model_weapon);
        return;
    }
}


// Address 0x7F018F60 NTSC

s32 g_portCreditsSkipParade; /* bondview2.c: START during the credits - the stage end skips the parade too */

/**
 * Where the extended (post-credits) parade goes when it is over - its last
 * character, START during it, or START during the credits before it
 * (g_portCreditsSkipParade). One copy so the three cannot drift.
 */
static void portCastParadeExit(void)
{
    printf("ge: credits: cast parade over (or skipped) -> %s\n",
           port_credits_roll ? "the CREDITS sheet" : "the mission list");
    g_portCreditsSkipParade = FALSE;
    if (port_credits_roll)
    {   /* the "1997" tab, from the CREDITS sheet: back to the sheet. Rare's arm
         * below lands on the mission list with the cursor on Cradle, which
         * is right for somebody who just FINISHED Cradle and nonsense for
         * somebody who has not picked a folder. */
        port_credits_roll = FALSE;
        full_actor_intro = 0;
        port_sheet_kind = PORT_SHEET_CREDITS;
        if (maybe_is_in_menu)
        {   /* the parade's intro theme off, the folder music back, as Rare's
             * arm gets from init_menu07 */
            musicTrack1Play(M_FOLDERS);
            maybe_is_in_menu = FALSE;
        }
        frontChangeMenu(MENU_PORT_SHEET, 1);
        return;
    }
    frontChangeMenu(MENU_MISSION_SELECT, 1);
    set_cursor_to_stage_solo(CART_K(CK_CAST_END_STAGE, SP_LEVEL_CRADLE)); /* this cart's stage (cartconst.c) */
    full_actor_intro = 0;
}

void interface_menu18_displaycast(void)
{
    s32 f;

    if (full_actor_intro && g_portCreditsSkipParade)
    {   /* START during the credits (bondview2.c): the parade goes too. Tested
         * HERE, not in MENU_RUN_STAGE - that handler runs when the credits
         * stage LAUNCHES and queues the parade then, before START can be
         * pressed. */
        portCastParadeExit();
        return;
    }

    // Unlike all other menu functions, this one uses a FOV of 46.0 degrees instead of 60.0 degrees.
    viSetFovY(46.0f);
    viSetZRange(10.0f, 2000.0f);
    viSetUseZBuf(TRUE);
    { /* WIDESCREEN: the cast parade renders wide like the mission tick
       * (bondview.c), widening only the projection aspect and declaring the
       * frame wide, while the name texrects stay pinned to the 4:3 band (the
       * flag self-expires, so surrounding menus stay 4:3). */
        f32 wf = portWideFactor();

        viSetAspect(ASPECT_RATIO_SD * wf);
        portSetSceneWide(wf > 1.001f);
    }
    set_cur_player_screen_size(440, 330);
    viSetViewSize(440, 330);
    set_cur_player_viewport_size(0, 0);
    viSetViewPosition(0, 0);

    g_MenuTimer += g_ClockTimer;

#if defined(REFRESH_PAL)
#define INTERFACE_MENU18_TIMER 151
#else
#define INTERFACE_MENU18_TIMER 181
#endif

    if (g_MenuTimer >= INTERFACE_MENU18_TIMER)
    {
#undef INTERFACE_MENU18_TIMER
        intro_character_index++;

        while (1)
        {
            if (intro_char_table[intro_character_index].flag && full_actor_intro == 0 && 1)
            {
                intro_character_index++;
                continue;
            }

            /* the unlock gates compare the served cast row with code constants
             * a mod patches (Goldfinger: 153, i.e. never) - the cart's own */
#define CAST_GATE(vaddr, value) portChrCodeCmp(vaddr, value)
            if ((intro_char_table[intro_character_index].body == CAST_GATE(0x7F019068, BODY_Moonraker_Elite_1_Male)) && (check_aztec_completed_any_folder_secret_00()) == 0)
            {
                intro_character_index++;
                continue;
            }

            if ((intro_char_table[intro_character_index].body == CAST_GATE(0x7F019098, BODY_Moonraker_Elite_2_Female)) && (check_aztec_completed_any_folder_secret_00() == 0))
            {
                intro_character_index++;
                continue;
            }

            if ((intro_char_table[intro_character_index].body == CAST_GATE(0x7F0190D8, BODY_Mayday)) && (check_aztec_completed_any_folder_secret_00() == 0 && (randomGetNext() % 0x2710U)))
            {
                intro_character_index++;
                continue;
            }

            if ((intro_char_table[intro_character_index].body == CAST_GATE(0x7F01913C, BODY_Jaws)) && (check_aztec_completed_any_folder_secret_00() == 0 && (randomGetNext() % 0x2710U)))
            {
                intro_character_index++;
                continue;
            }

            if ((intro_char_table[intro_character_index].body == CAST_GATE(0x7F0191A0, BODY_Oddjob)) && (fileIsEgyptCompletedOn00AnyFolder() == 0 && (randomGetNext() % 0x2710U)))
            {
                intro_character_index++;
                continue;
            }

            if ((intro_char_table[intro_character_index].body == CAST_GATE(0x7F019204, BODY_Baron_Samedi)) && (fileIsEgyptCompletedOn00AnyFolder() == 0 && (randomGetNext() % 0x2710U) ))
            {
                intro_character_index++;
                continue;
            }

#undef CAST_GATE
            break;
        }

        f = intro_character_index;

        if (intro_char_table[f].body < 0)
        {
            intro_character_index = 0;
            f = 0;
        }

        if (intro_character_index > 0)
        {
            frontChangeMenu(MENU_DISPLAY_CAST, 1);
        }
        else if (full_actor_intro != 0)
        {
            portCastParadeExit();
        }
        else
        {
            select_ramrom_to_play();
        }
    }

    else if ((joyGetButtonsPressedThisFrame(PLAYER_1, 0xFFFF) != 0) && (!full_actor_intro))
    {
        frontChangeMenu(MENU_FILE_SELECT, TRUE);
    }
    else if (full_actor_intro && joyGetButtonsPressedThisFrame(PLAYER_1, START_BUTTON) != 0)
    {   /* START skips the post-credits parade - straight to
         * where its last character would have taken us. The attract parade
         * above already skips on any button. */
        portCastParadeExit();
    }
}


Gfx *constructor_menu18_displaycast(Gfx *DL)
{
    coord3d campos = cast_camera_pos;
    coord3d tarpos = cast_camera_target;
    coord3d up = cast_camera_up;
    Light *light;
    Mtxf mtx;
    ModelRenderData renderdata = cast_renderdata_default;
    s32 pad1A4;
    s32 pad1A0;
    Mtxf mtx2;
    s32 x;
    s32 y;
    s32 textwidth;
    s32 textheight;
    s32 i;
    f32 menufrac = (f32)g_MenuTimer / CAST_INTRO_LEN_F;
    f32 fade;
    char *text;
    coord3d vec = cast_camera_offset;
    coord3d suboffset;
    s32 pad120;
    s32 pad124;
    Mtx lookatmtx;
    s32 padDC;
 
    if (g_MenuTimer < 0 || g_MenuTimer >= CAST_INTRO_LEN)
    {
        fade = 0.0f;
    }
    else if (g_MenuTimer < CAST_INTRO_FADE)
    {
        fade = (f32)g_MenuTimer / CAST_INTRO_FADE_F;
    }
    else if (g_MenuTimer >= CAST_INTRO_FADEOUT)
    {
        fade = (f32)(CAST_INTRO_LEN - g_MenuTimer) / CAST_INTRO_FADE_F;
    }
    else
    {
        fade = 1.0f;
    }
 
    DL = viFillScreen(viSetFillColor(DL, 0, 0, 0));
 
    cast_camera_dist = (cast_camera_dist_end - cast_camera_dist_start) * menufrac + cast_camera_dist_start;
    cast_camera_angle = (cast_camera_angle_end - cast_camera_angle_start) * menufrac + cast_camera_angle_start;
    cast_camera_height = (cast_camera_height_end - cast_camera_height_start) * menufrac + cast_camera_height_start;
 
    if (cast_camera_angle < 0.0f)
    {
        cast_camera_angle += M_TAU_F;
    }
 
    campos.x = cast_camera_dist * sinf(cast_camera_angle) + cosf(cast_camera_angle) * 0.2f * cast_camera_dist;
    campos.y = cast_camera_height;
    campos.z = cast_camera_dist * cosf(cast_camera_angle) - sinf(cast_camera_angle) * 0.2f * cast_camera_dist;
 
    tarpos.x += cosf(cast_camera_angle) * 0.2f * cast_camera_dist;
    tarpos.z += -sinf(cast_camera_angle) * 0.2f * cast_camera_dist;
 
    light = dynAllocateLights(2);
 
    guLookAtReflect(&lookatmtx, (LookAt *)light, 0.0f, 0.0f, 4000.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f);
 
    gSPNumLights(DL++, 1); \
    gSPLight(DL++, &gelogolight.l[0], 1); \
    gSPLight(DL++, &gelogolight, 2);
 
    gSPLookAt(DL++, light);
 
    modelTickAnim(cast_model, g_ClockTimer, 1);
    modelSetDistanceDisabled(1);
    sub_GAME_7F073FC8(0);
    subcalcpos(cast_model);
 
    if (cast_model_weapon != NULL && cast_model_weapon->obj->Switches[0] != NULL)
    {
        modelGetNodeRwData( cast_model_weapon, cast_model_weapon->obj->Switches[0])->Gunfire.visible = 0;
    }
 
    if (cast_model_weapon != NULL && cast_model_weapon->obj->Switches[2] != NULL)
    {
        modelGetNodeRwData(cast_model_weapon, cast_model_weapon->obj->Switches[2])->Switch.visible = 0;
    }
 
    renderdata.mtxlist = (Mtxf *)dynAllocate(cast_model->obj->numMatrices << 6);
 
    matrix_4x4_set_identity(&mtx);
 
    renderdata.basemtx = &mtx;
 
    subcalcmatrices(&renderdata, cast_model);
    getsuboffset(cast_model, &suboffset);
 
    if (cast_camera_reset)
    {
        cast_rootpos_smoothed.y = suboffset.y;
    }
 
    /* GE_TICKHZ: suboffset comes from modelTickAnim(cast_model, g_ClockTimer,
     * 1), so divide by that integer field count, not the fractional tick delta,
     * or the cast parade walks at double speed at tickhz=120 (skipped on a
     * 0-field sub-tick, which has no new motion). */
    {
        const f32 castdiv = (g_ClockTimer > 0) ? (f32) g_ClockTimer : 1.0f;

        vec.f[0] = (suboffset.x - cast_rootpos_smoothed.x) / castdiv;
        vec.f[1] = (suboffset.y - cast_rootpos_smoothed.y) / castdiv;
        vec.f[2] = (suboffset.z - cast_rootpos_smoothed.z) / castdiv;
    }
 
    if (cast_camera_reset)
    {
        cast_rootvel_accumulator.x = vec.f[0] / CAST_DAMP_COMP;
        cast_rootvel_accumulator.y = vec.f[1] / CAST_DAMP_COMP;
        cast_rootvel_accumulator.z = vec.f[2] / CAST_DAMP_COMP;
    }
 
    for (i = 0; i < g_ClockTimer; i++)
    {
        cast_rootvel_accumulator.x = vec.f[0] + CAST_DAMP * cast_rootvel_accumulator.x;
        cast_rootvel_accumulator.y = vec.f[1] + CAST_DAMP * cast_rootvel_accumulator.y;
        cast_rootvel_accumulator.z = vec.f[2] + CAST_DAMP * cast_rootvel_accumulator.z;
    }
 
    cast_rootvel_smoothed.x = cast_rootvel_accumulator.x * CAST_DAMP_COMP;
    cast_rootvel_smoothed.y = cast_rootvel_accumulator.y * CAST_DAMP_COMP;
    cast_rootvel_smoothed.z = cast_rootvel_accumulator.z * CAST_DAMP_COMP;
 
    cast_rootpos_smoothed.x += cast_rootvel_smoothed.x * g_GlobalTimerDelta;
    cast_rootpos_smoothed.y += cast_rootvel_smoothed.y * g_GlobalTimerDelta;
    cast_rootpos_smoothed.z += cast_rootvel_smoothed.z * g_GlobalTimerDelta;
 
    mtx4TransformVecInPlace(cast_model->render_pos, &vec);
 
    vec.f[0] -= cast_rootpos_smoothed.x;
    vec.f[1] -= cast_rootpos_smoothed.y;
    vec.f[2] -= cast_rootpos_smoothed.z;
 
    if (cast_camera_reset)
    {
        cast_camera_reset = FALSE;

        cast_target_accumulator.x = vec.f[0] / CAST_DAMP_COMP;
        cast_target_accumulator.y = vec.f[1] / CAST_DAMP_COMP;
        cast_target_accumulator.z = vec.f[2] / CAST_DAMP_COMP;
    }
 
    for (i = 0; i < g_ClockTimer; i++)
    {
        cast_target_accumulator.x = vec.f[0] + CAST_DAMP * cast_target_accumulator.x;
        cast_target_accumulator.y = vec.f[1] + CAST_DAMP * cast_target_accumulator.y;
        cast_target_accumulator.z = vec.f[2] + CAST_DAMP * cast_target_accumulator.z;
    }
 
    cast_target_smoothed.x = cast_target_accumulator.x * CAST_DAMP_COMP;
    cast_target_smoothed.y = cast_target_accumulator.y * CAST_DAMP_COMP;
    cast_target_smoothed.z = cast_target_accumulator.z * CAST_DAMP_COMP;
 
    vec.f[0] = cast_rootpos_smoothed.x + cast_target_smoothed.x;
    vec.f[1] = (cast_rootpos_smoothed.y + cast_target_smoothed.y) - 10.0f;
    vec.f[2] = cast_rootpos_smoothed.z + cast_target_smoothed.z;
 
    tarpos.x += vec.f[0];
    tarpos.y += vec.f[1];
    tarpos.z += vec.f[2];
 
    campos.x += cast_rootpos_smoothed.x;
    campos.y += cast_rootpos_smoothed.y + 52.5f;
    campos.z += cast_rootpos_smoothed.z;
 
    matrix_4x4_set_lookat_target(&mtx, campos.x, campos.y, campos.z, tarpos.x, tarpos.y, tarpos.z, up.x, up.y, up.z);
 
    renderdata.basemtx = &mtx;
    renderdata.mtxlist = (Mtxf *)dynAllocate(cast_model->obj->numMatrices << 6);
 
    subcalcmatrices(&renderdata, cast_model);
 
    if (cast_model_weapon != NULL)
    {
        renderdata.basemtx = modelFindNodeMtx(cast_model, cast_model_weapon->attachedto_objinst, 0);
 
        if (cast_model_weapon->attachedto_objinst == cast_model->obj->Switches[5])
        {
            matrix_4x4_set_rotation_around_z(M_PI_F, &mtx2);
            matrix_4x4_multiply_in_place(renderdata.basemtx, &mtx2);
 
            renderdata.basemtx = &mtx2;
        }
 
        renderdata.mtxlist = (Mtxf *)dynAllocate(cast_model_weapon->obj->numMatrices << 6);
 
        instcalcmatrices(&renderdata, cast_model_weapon);
    }
 
    renderdata.PropType = PROP_TYPE_EXPLOSION;
    renderdata.zbufferenabled = TRUE;
    renderdata.gdl = DL;
    renderdata.flags = 3;
 
    subdraw(&renderdata, cast_model);
 
    if (cast_model_weapon != NULL)
    {
        subdraw(&renderdata, cast_model_weapon);
    }
 
    DL = renderdata.gdl;
 
    modelSetDistanceDisabled(0);
 
    for (i = 0; i < cast_model->obj->numMatrices; i++)
    {
        matrix_4x4_copy(&((s8 *)cast_model->render_pos)[i * sizeof(Mtxf)], &mtx2);
        matrix_4x4_f32_to_s32(&mtx2, &((Mtxf *)cast_model->render_pos)[i]);
    }
 
    if (cast_model_weapon != NULL)
    {
        for (i = 0; i < cast_model_weapon->obj->numMatrices; i++)
        {
            matrix_4x4_copy(&((s8 *)cast_model_weapon->render_pos)[i * sizeof(Mtxf)], &mtx2);
 
            matrix_4x4_f32_to_s32(&mtx2, &((Mtxf *)cast_model_weapon->render_pos)[i]);
        }
    }
 
    gDPSetScissor(DL++, G_SC_NON_INTERLACE, 0, 0, 440, 330);
    gDPPipeSync(DL++);
    gDPSetCycleType(DL++, G_CYC_1CYCLE);
    gDPSetColorDither(DL++, G_CD_DISABLE);
    gDPSetTexturePersp(DL++, G_TP_NONE);
    gDPSetAlphaCompare(DL++, G_AC_NONE);
    gDPSetTextureLOD(DL++, G_TL_TILE);
    gDPSetTextureFilter(DL++, G_TF_BILERP);
    gDPSetTextureConvert(DL++, G_TC_FILT);
    gDPSetTextureLUT(DL++, G_TT_NONE);
    gDPSetRenderMode(DL++, G_RM_CLD_SURF, G_RM_CLD_SURF2);
    gDPSetCombineMode(DL++, G_CC_PRIMITIVE, G_CC_PRIMITIVE);
    gDPSetPrimColor(DL++, 0, 0, 0, 0, 0, 0xFF - (s32)(255.0f * fade));
    gDPFillRectangle(DL++, 0, 0, 440, 330);
    gDPPipeSync(DL++);
    gDPSetColorDither(DL++, G_CD_BAYER);
    gDPSetTexturePersp(DL++, G_TP_PERSP);
    gDPSetTextureLOD(DL++, G_TL_LOD);
 
    DL = microcode_constructor(DL);
 
    if (full_actor_intro == FALSE)
    {
        text = langGet( (u16)intro_char_table[intro_character_index].text1);
 
        textMeasure(&textheight, &textwidth, text, ptrFontZurichBoldChars, ptrFontZurichBold, 0);
 
        x = 315 - textwidth / 2;
        y = 108;
 
        DL = microcode_constructor_related_to_menus(DL, x, 108, x + textwidth + 1, textheight + 109, 0);
 
        DL = textRender(DL, &x, &y, text, ptrFontZurichBoldChars, ptrFontZurichBold, (u32)(255.0f * fade) | 0xFFFFFF00, viGetX(), viGetY(), 0, 0);
    }
 
    text = langGet((u16)intro_char_table[intro_character_index].text2);
 
    textMeasure(&textheight, &textwidth, text, ptrFontZurichBoldChars, ptrFontZurichBold, 0);
 
    x = 315 - textwidth / 2;
    y = 152;
 
    DL = microcode_constructor_related_to_menus(DL, x, 152, x + textwidth + 1, textheight + 153, 0);
 
    DL = textRender(DL, &x, &y, text, ptrFontZurichBoldChars, ptrFontZurichBold, (u32)(255.0f * fade) | 0xFFFFFF00, viGetX(), viGetY(), 0, 0);
 
    text = langGet((u16)intro_char_table[intro_character_index].text3);
 
    textMeasure(&textheight, &textwidth, text, ptrFontZurichBoldChars, ptrFontZurichBold, 0);
 
    x = 315 - textwidth / 2;
    y = 174;
 
    DL = microcode_constructor_related_to_menus(DL, x, 174, x + textwidth + 1, textheight + 175, 0);
 
    return textRender(DL, &x, &y, text, ptrFontZurichBoldChars, ptrFontZurichBold, (u32)(255.0f * fade) | 0xFFFFFF00, viGetX(), viGetY(), 0, 0);
}


//********************************************************************************************************
//SPECTRUM EMULATOR
//********************************************************************************************************
void init_menu19_spectrum(void)
{
    #if defined(LEFTOVERSPECTRUM)
    SPECTRUMROMS rom = ROM_SABRE;

    if (!joyGetButtons(2, L_CBUTTONS))
    {
        if (joyGetButtons(2, R_CBUTTONS))
        {
            rom = ROM_ATIC;
        }
        else if (joyGetButtons(2, U_CBUTTONS))
        {
            rom = ROM_JETPAC;
        }
        else if (joyGetButtons(2, D_CBUTTONS))
        {
            rom = ROM_JETMAN;
        }
        else if (joyGetButtons(2, L_JPAD))
        {
            rom = ROM_ALIEN8;
        }
        else if (joyGetButtons(2, R_JPAD))
        {
            rom = ROM_GUNFRIGHT;
        }
        else if (joyGetButtons(2, U_JPAD))
        {
            rom = ROM_UNDER;
        }
        else
        {
            rom = ROM_SABRE;
            if (joyGetButtons(2, D_JPAD))
            {
                rom = ROM_KNIGHTLORE;
            }
        }
    }
    init_spectrum_game(rom);
    #endif
}


void update_menu19_spectrum(void) 
{
    return;
}


void interface_menu19_spectrum(void)
{
    #if defined(LEFTOVERSPECTRUM)
    viSetFovY(FOV_Y_F);
    viSetAspect(ASPECT_RATIO_SD);
    viSetZRange(100.0f, 10000.0f);
    viSetUseZBuf(0);
    run_spectrum_game();
    #endif
}


#if !defined(LEFTOVERSPECTRUM)
Gfx* constructor_menu19_spectrum(Gfx* DL)
{
    return DL;
}
#else
// Address 0x7F01A4E0 NTSC
Gfx * constructor_menu19_spectrum(Gfx * DL)
{
    DL = clear_framebuffer_black(DL);

    gDPSetCycleType(DL++, G_CYC_1CYCLE);
    gDPSetRenderMode(DL++, G_RM_AA_OPA_SURF, G_RM_AA_OPA_SURF2);
    gSPClearGeometryMode(DL++, G_SHADE | G_SHADING_SMOOTH);
    gDPSetCombineMode(DL++, G_CC_DECALRGB, G_CC_DECALRGB);
    gDPSetTextureFilter(DL++, G_TF_POINT);
    gDPSetTextureImage(DL++, G_IM_FMT_CI, G_IM_SIZ_16b, 1, color_palette_entries_50_percent);
    gDPSetTile(DL++, G_IM_FMT_RGBA, G_IM_SIZ_4b, 1, 0x100, G_TX_LOADTILE, 0, G_TX_NOMIRROR | G_TX_WRAP, G_TX_NOMASK, G_TX_NOLOD, G_TX_NOMIRROR | G_TX_WRAP, G_TX_NOMASK, G_TX_NOLOD);
    gDPLoadSync(DL++);
    gDPLoadTLUTCmd2(DL++, G_TX_LOADTILE, 7);
    gDPPipeSync(DL++);
    gDPSetTextureLUT(DL++, G_TT_RGBA16);

    DL = spectrum_draw_screen(DL);

    return DL;
}
#endif


void frontChangeMenu(MENU menu, s32 reload)
{
    if ((menu == MENU_RUN_STAGE) || (menu == MENU_SPECTRUM_EMU))
    {
        is_emulating_spectrum = TRUE;
    }
    if (reload)
    {
        menu_update = menu;
        return;
    }

    maybe_prev_menu = menu;
}


MENU get_currentmenu(void)
{
  return current_menu;
}


/* SMART MOUSE LOCK (bondview2.c portGameplayHasPointer): 1 only while a
 * mission is running; every menu, briefing, file select and the Spectrum
 * emulator return 0, because there the pointer belongs to the player. */
s32 portStageRunning(void)
{
    return current_menu == MENU_RUN_STAGE;
}

/* PAD EXTRAS (input_pc.c): the team whose colour player p's pad light shows,
 * 0 red / 1 blue as the radar draws them, -1 outside a running team match */
s32 portPadLightTeam(s32 p)
{
    if (current_menu != MENU_RUN_STAGE || getPlayerCount() < 2 || p < 0 || p >= getPlayerCount() || !portMpTeamsOn())
    {
        return -1;
    }
    return portMpTeamOf(p);   /* 0 red, 1 blue, 2 green, 3 gold */
}


void menu_init(void)
{
    s32 var_v0;

    { /* Global volumes: seed the running game from midas.ini on the first frontend
       * tick, since the patched force-sites only fire on menus that (re)start
       * music. Not done from the midas.ini parser, which runs before the sound
       * system exists and would dereference NULL. */

        portApplyGlobalVolumesOnce();
        {   /* the six global player options, over the table's boot defaults */

            portPlayerOptsApplyOnce();
        }
    }
    portDirectLaunchTick();
    portDirectLaunchMpTick();
    portDirectLaunchDemoTick();
    {
        if (current_menu != MENU_PORT_SHEET || port_sheet_kind != PORT_SHEET_SOUNDTRACK)
        {   /* the SOUNDTRACK page's preview ends with the page */
            extern void portSoundtrackHover(s32 track);
            portSoundtrackHover(-1);
        }
    }
    portMenuHarnessTick();
#ifdef GE_VIDEO
    { /* A mouse aim press (right button by default) acts as B, the "back",
       * in every frontend menu; pad and keyboard R are untouched. */
        /* The watch's mouse layer mutes mouse-driven L/R while the watch is up;
         * aborting a mission from the watch skipped the reset, leaving it muted
         * in the frontend so mouse-back stopped working. */
        g_portWatchMouseOpen = 0;
        if (portMouseAimPressed())
        {
            portJoyInjectPressed(PLAYER_1, B_BUTTON);
        }
    }
#endif
    { /* Escape = Back (B) in every frontend menu, through the same path as
       * mouse-back; keyboard = player 1. The in-play half (open/close the
       * watch) is in bondview2.c, and the two never run in the same frame, so
       * one latch serves both. */

        if (portEscPressed())
        {
            portJoyInjectPressed(PLAYER_1, B_BUTTON);
        }
    }
    { /* USE = CONFIRM: the Port `use` bind (keyboard =
       * pad 0, a controller's own row = its pad) acts as A in every frontend
       * menu, per pad - the door key confirms. joy_port.c owns the latch. */
        s32 pad;
        for (pad = 0; pad < 4; pad++)
        {
            if (portJoyPortUseMenuPressed(pad))
            {
                portJoyInjectPressed((s8) pad, A_BUTTON);
            }
            /* ... and use held = A held: the 007-mode bars drag on
             * joyGetButtons(A|Z), a level, and on the Xbox layout the pad's A
             * is the use bind, so the press alone left the bars stuck
             * (mouse-left is a real Z). */
            if (portJoyPortUseHeld(pad))
            {
                portJoyInjectHeld((s8) pad, A_BUTTON);
            }
            /* ... and either inventory bind = B (back) */
            if (portJoyPortBackMenuPressed(pad))
            {
                portJoyInjectPressed((s8) pad, B_BUTTON);
            }
        }
    }

    if (current_menu == MENU_SWITCH_SCREENS)
    {
        if (spectrum_related_flag != 0)
        {
            if (viGetFrameBuf2() == (cfb_16[1]))
            {
                screen_size = SCREEN_SIZE_440x330;
                spectrum_related_flag = 0;
            }
        }
        else if ((is_emulating_spectrum != 0) && (viGetFrameBuf2() == cfb_16[0]))
        {
            screen_size = SCREEN_SIZE_320x240;
            is_emulating_spectrum = 0;
        }
    }

#if defined(VERSION_EU)
#define MENU_INIT_ASPECT_440 ASPECT_RATIO_EU_400_330
#define MENU_INIT_ASPECT_320 ASPECT_RATIO_EU_320_272
#else
#define MENU_INIT_ASPECT_440 ASPECT_RATIO
#define MENU_INIT_ASPECT_320 ASPECT_RATIO
#endif

    if (screen_size != SCREEN_SIZE_320x240)
    {
        if (viGetFrameBuf2() == (cfb_16[1]))
        {
            viSetFrameBuf2(ptr_menu_videobuffer);
        }

        viSetAspect(MENU_INIT_ASPECT_440);
        viSetXY(440, 330);
        viSetBuf(440, 330);
        set_cur_player_screen_size(440, 330);
        viSetViewSize(440, 330);
        set_cur_player_viewport_size(0, 0);
        viSetViewPosition(0, 0);
    }
    else
    {
        viSetAspect(MENU_INIT_ASPECT_320);
        viSetXY(320, SCREEN_HEIGHT);
        viSetBuf(320, SCREEN_HEIGHT);
        set_cur_player_screen_size(320, SCREEN_HEIGHT);
        viSetViewSize(320, SCREEN_HEIGHT);
        set_cur_player_viewport_size(0, 0);
        viSetViewPosition(0, 0);
    }

#undef MENU_INIT_ASPECT_440
#undef MENU_INIT_ASPECT_320

    if (
        ((menu_update > MENU_INVALID) || (maybe_prev_menu > MENU_INVALID))
        && (current_menu != MENU_SWITCH_SCREENS))
    {
        switch(current_menu) {
            case MENU_LEGAL_SCREEN:           update_menu00_legalscreen();          break;
            case MENU_NINTENDO_LOGO:          update_menu01_nintendo();             break;
            case MENU_RAREWARE_LOGO:          update_menu02_rareware();             break;
            case MENU_EYE_INTRO:              update_menu_03_gunbarrel();                 break;
            case MENU_GOLDENEYE_LOGO:         update_menu04_goldeneye();            break;
            case MENU_FILE_SELECT:            update_menu05_filesel();              break;
            case MENU_MODE_SELECT:            update_menu06_modesel();              break;
            case MENU_PORT_OPTIONS:           update_menu1B_portoptions();          break;
            case MENU_PORT_SHEET:             update_menu1C_portsheet();            break;
            case MENU_MISSION_SELECT:         update_menu07_missionsel();           break;
            case MENU_DIFFICULTY:             update_menu08_difficulty();           break;
            case MENU_007_OPTIONS:            update_menu09_007options();           break;
            case MENU_BRIEFING:               update_menu0A_briefing();             break;
            case MENU_MISSION_FAILED:         update_menu0C_missionfailed();        break;
            case MENU_MISSION_COMPLETE:       update_menu0D_missioncomplete();      break;
            case MENU_MP_OPTIONS:             update_menu0E_mpoptions();            break;
            case MENU_MP_SCENARIO_SELECT:     update_menu13_mpscenario();           break;
            case MENU_MP_CHAR_SELECT:         update_menu0F_mpcharsel();            break;
            case MENU_MP_TEAMS:               update_menu14_mpteams();              break;
            case MENU_MP_HANDICAP:            update_menu10_mphandicap();           break;
            case MENU_MP_CONTROL_STYLE:       update_menu11_mpcontrols();           break;
            case MENU_MP_STAGE_SELECT:        update_menu12_mpstage();              break;
            case MENU_CHEAT:                  update_menu15_cheat();                break;
            case MENU_NO_CONTROLLERS:         update_menu16_nocontrollers();        break;
            case MENU_DISPLAY_CAST:           update_menu18_displaycast();          break;
            case MENU_SPECTRUM_EMU:           update_menu19_spectrum();             break;
        }

        if (menu_update > MENU_INVALID)
        {
            current_menu = MENU_SWITCH_SCREENS;
            reset_menutimer();
        }
    }

    if (maybe_prev_menu > MENU_INVALID)
    {
        current_menu = maybe_prev_menu;
        maybe_prev_menu = MENU_INVALID;

        { /* EXTERNAL TEXTURES have an Options-only set (port_textures.c):
           * the wallet's stamps and photo are one shared model, so the pool
           * is swapped on the way in and out of the Options folder */

            portTexContextSet(current_menu == MENU_PORT_OPTIONS
                              || (current_menu == MENU_PORT_SHEET && port_sheet_kind != PORT_SHEET_MPOPTS
                                  && !PORT_SHEET_IS_NET(port_sheet_kind))); /* G042: the MP sheet is the MP wallet's */
        }
        switch(current_menu) {
            case MENU_LEGAL_SCREEN:           init_menu00_legalscreen();            break;
            case MENU_NINTENDO_LOGO:          init_menu01_nintendo();               break;
            case MENU_RAREWARE_LOGO:          init_menu02_rarelogo();               break;
            case MENU_EYE_INTRO:              init_menu03_gunbarrel();               break;
            case MENU_GOLDENEYE_LOGO:         init_menu04_goldeneyelogo();          break;
            case MENU_FILE_SELECT:            init_menu05_fileselect();             break;
            case MENU_MODE_SELECT:            init_menu06_modeselect();             break;
            case MENU_PORT_OPTIONS:           init_menu1B_portoptions();            break;
            case MENU_PORT_SHEET:             init_menu1C_portsheet();              break;
            case MENU_MISSION_SELECT:         init_menu07_missionselect();          break;
            case MENU_DIFFICULTY:             init_menu08_difficultyselect();       break;
            case MENU_007_OPTIONS:            init_menu09_007difficultyselect();    break;
            case MENU_BRIEFING:               init_menu0A_briefing();               break;
            case MENU_RUN_STAGE:
#ifdef GE_VIDEO
                frontStageRunningMouseReset();
#endif
                init_menu0B_runstage();
                break;
            case MENU_MISSION_FAILED:         init_menu0C_missionfailed();          break;
            case MENU_MISSION_COMPLETE:       init_menu0D_missioncomplete();        break;
            case MENU_MP_OPTIONS:             init_menu0E_mpoptions();              break;
            case MENU_MP_SCENARIO_SELECT:     init_menu13_mpscenariosel();          break;
            case MENU_MP_CHAR_SELECT:         init_menu0f_mpcharsel();              break;
            case MENU_MP_TEAMS:               init_menu14_mpteamsel();              break;
            case MENU_MP_HANDICAP:            init_menu10_mphandicap();             break;
            case MENU_MP_CONTROL_STYLE:       init_menu11_mpcontrol();              break;
            case MENU_MP_STAGE_SELECT:        init_menu12_mpstage();                break;
            case MENU_CHEAT:                  init_menu15_cheat();                  break;
            case MENU_NO_CONTROLLERS:         init_menu16_nocontroller();           break;
            case MENU_DISPLAY_CAST:           init_menu18_displaycast();            break;
            case MENU_SPECTRUM_EMU:           init_menu19_spectrum();               break;
        }
    }

#ifdef GE_VIDEO
    {   /* Who is player 1 (input_pc.c): keyboard and mouse, unless a pad
         * presses something during the intro screens, which moves that pad to
         * player 1. Called here rather than from the pad poll because the
         * reassign must not run during a controller read. */
        /* The fade between two intro screens still counts as the intro:
         * MENU_SWITCH_SCREENS sorts after MENU_GOLDENEYE_LOGO, which used to
         * close the window at the first switch. The switch state carries the
         * window's last answer instead of giving its own. */
        static s32 intro = TRUE;

        if (current_menu != MENU_SWITCH_SCREENS)
        {
            intro = (current_menu <= MENU_GOLDENEYE_LOGO);
        }
        portInputP1ClaimWindow(intro);
    }
#endif

    {   /* profiles save themselves (port_profiles.c AUTOSAVE): a change that
         * has settled, or everything at once as a stage starts */
        portProfileAutoSave(current_menu == MENU_RUN_STAGE);
    }

    switch(current_menu) {
        case MENU_LEGAL_SCREEN:           interface_menu00_legalscreen();           break;
        case MENU_SWITCH_SCREENS:         interface_menu17_switchscreens();         break;
        case MENU_NINTENDO_LOGO:          interface_menu01_nintendo();              break;
        case MENU_RAREWARE_LOGO:          interface_menu02_rareware();              break;
        case MENU_EYE_INTRO:              interface_menu03_eye();                   break;
        case MENU_GOLDENEYE_LOGO:         interface_menu04_goldeneyelogo();         break;
        case MENU_FILE_SELECT:            interface_menu05_fileselect();            break;
        case MENU_MODE_SELECT:            interface_menu06_modesel();               break;
        case MENU_PORT_OPTIONS:           interface_menu1B_portoptions();           break;
        case MENU_PORT_SHEET:             interface_menu1C_portsheet();             break;
        case MENU_MISSION_SELECT:         interface_menu07_missionsel();            break;
        case MENU_DIFFICULTY:             interface_menu08_difficulty();            break;
        case MENU_007_OPTIONS:            interface_menu09_007options();            break;
        case MENU_BRIEFING:               interface_menu0A_briefing();              break;
        case MENU_MISSION_FAILED:         interface_menu0C_missionfailed();         break;
        case MENU_MISSION_COMPLETE:       interface_menu0D_missioncomplete();       break;
        case MENU_MP_OPTIONS:             interface_menu0E_mpoptions();             break;
        case MENU_MP_SCENARIO_SELECT:     interface_menu13_mpscenario();            break;
        case MENU_MP_CHAR_SELECT:         interface_menu0F_mpcharsel();             break;
        case MENU_MP_TEAMS:               interface_menu14_mpteams();               break;
        case MENU_MP_HANDICAP:            interface_menu10_mphandicap();            break;
        case MENU_MP_CONTROL_STYLE:       interface_menu11_mpcontrols();            break;
        case MENU_MP_STAGE_SELECT:        interface_menu12_mpstage();               break;
        case MENU_CHEAT:                  interface_menu15_cheat();                 break;
        case MENU_NO_CONTROLLERS:         interface_menu16_nocontrollers();         break;
        case MENU_DISPLAY_CAST:           interface_menu18_displaycast();           break;
        case MENU_SPECTRUM_EMU:           interface_menu19_spectrum();              break;
        case MENU_RUN_STAGE:
#ifdef GE_VIDEO
            frontStageRunningMouseReset();   /* the menu after the stage gets its entry snap */
#endif
            if (interface_menu0B_runstage())
            {
                port_credits_roll = FALSE;   /* a credits roll that ended here never reaches the cast parade */
                frontChangeMenu(MENU_LEGAL_SCREEN, 1);
            }
            else if (portCoopActive() && briefingpage >= 0)
            {   /* Co-Op ends on the solo report, before the MULTI test */
                frontChangeMenu(MENU_MISSION_FAILED, 1);
            }
            else if (gamemode == GAMEMODE_MULTI)
            {
                frontChangeMenu(MENU_MP_OPTIONS, 1);
            }
            /**
             * The intro roster only shows main characters. The credits roster shows minor characters like guards.
             */
            else if (selected_stage == LEVELID_CUBA)
            {
                do_extended_cast_display(TRUE);
                frontChangeMenu(MENU_DISPLAY_CAST, 1);
            }
            else
            {
                frontChangeMenu(MENU_MISSION_FAILED, 1);
            }
    }

}


Gfx * menu_jump_constructor_handler(Gfx *DL)
{
    switch(current_menu) {
        case MENU_LEGAL_SCREEN:
            DL = constructor_menu00_legalscreen(DL);
            break;
        case MENU_SWITCH_SCREENS:
            DL = constructor_menu17_switchscreens(DL);
            break;
        case MENU_NINTENDO_LOGO:
            DL = constructor_menu01_nintendo(DL);
            break;
        case MENU_RAREWARE_LOGO:
            DL = constructor_menu02_rareware(DL);
            break;
        case MENU_EYE_INTRO:
            DL = constructor_menu03_eye(DL);
            break;
        case MENU_GOLDENEYE_LOGO:
            DL = constructor_menu04_goldeneyelogo(DL);
            break;
        case MENU_FILE_SELECT:
            DL = constructor_menu05_fileselect(DL);
            break;
        case MENU_MODE_SELECT:
            DL = constructor_menu06_modesel(DL);
            break;
        case MENU_PORT_OPTIONS:
            DL = constructor_menu1B_portoptions(DL);
            break;
        case MENU_PORT_SHEET:
            DL = constructor_menu1C_portsheet(DL);
            break;
        case MENU_MISSION_SELECT:
            DL = constructor_menu07_missionsel(DL);
            break;
        case MENU_DIFFICULTY:
            DL = constructor_menu08_difficulty(DL);
            break;
        case MENU_007_OPTIONS:
            DL = constructor_menu09_007options(DL);
            break;
        case MENU_BRIEFING:
            DL = constructor_menu0A_briefing(DL);
            break;
        case MENU_MISSION_FAILED:
            DL = constructor_menu0C_missionfailed(DL);
            break;
        case MENU_MISSION_COMPLETE:
            DL = constructor_menu0D_missioncomplete(DL);
            break;
        case MENU_MP_OPTIONS:
            DL = constructor_menu0E_mpoptions(DL);
            break;
        case MENU_MP_SCENARIO_SELECT:
            DL = constructor_menu13_mpscenario(DL);
            break;
        case MENU_MP_CHAR_SELECT:
            DL = constructor_menu0F_mpcharsel(DL);
            break;
        case MENU_MP_TEAMS:
            DL = constructor_menu14_mpteams(DL);
            break;
        case MENU_MP_HANDICAP:
            DL = constructor_menu10_mphandicap(DL);
            break;
        case MENU_MP_CONTROL_STYLE:
            DL = constructor_menu11_mpcontrol(DL);
            break;
        case MENU_MP_STAGE_SELECT:
            DL = constructor_menu12_mpstage(DL);
            break;
        case MENU_CHEAT:
            DL = constructor_menu15_cheat(DL);
            break;
        case MENU_NO_CONTROLLERS:
            DL = constructor_menu16_nocontrollers(DL);
            break;
        case MENU_DISPLAY_CAST:
            DL = constructor_menu18_displaycast(DL);
            break;
        case MENU_SPECTRUM_EMU:
            DL = constructor_menu19_spectrum(DL);
            break;
    }

    return DL;
}



