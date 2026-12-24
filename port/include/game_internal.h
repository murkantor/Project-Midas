#ifndef GAME_INTERNAL_H
#define GAME_INTERNAL_H

/* What the port features moved out of src/game into port/src/game_*.c and
 * port/src/menu_coopwatch.c share with the decomp files they came from:
 * prototypes for the statics that crossed a file boundary, and the constants
 * both sides read. */


extern s32 g_pausedFlag;
extern s32 who_paused;
extern const char ascii_MP_watch_menu_left_chevron[2] ;
extern const char ascii_MP_watch_menu_right_chevron[2] ;

s32 mpwatchIsPlayerPressingRight(s32 player);
s32 mpwatchIsPlayerPressingLeft(s32 player);
void mpwatchPlayBeep(void);
void portCoopWatchArmStep(s32 pn);
s32 portModernWatchActive(void);
s32 portCoopWatchUp(void);
void portCoopWatchTick(s32 pn);
Gfx *portCoopWatchDraw(Gfx *gdl);
Gfx *portCoopPausedBanner(Gfx *gdl);

#define MONSRV_WORDS 0x2000
#define MONSRV_RUNS  256
#define MONSRV_IDS   256
#define MONSRV_TODO  1024
#define MONSRV_FN    0x7F049C98u   /* monitorSetImageByNum */
#define MONSRV_FNEND 0x7F049F48u
#define MONSRV_SAVE  0x7F049C8Cu   /* save_ptr_monitor_ani_code_to_obj_ani_slot */

extern u32 monAnim00Bond[35] ;
extern u32 monAnim03ThreeWavePattern[53] ;
extern u32 monAnim04WavePattern[23] ;
extern u32 monAnim05GreenTextUp[31] ;
extern u32 monAnim06RedTextDown[39] ;
extern u32 monAnim07GreenTextDown[36] ;
extern u32 monAnim08RedBarGraph[11] ;
extern u32 monAnim09BlueBarGraph[11] ;
extern u32 monAnim0AGreenBarGraph[11] ;
extern u32 monAnimRadarSub1[5] ;
extern u32 monAnimRadarSub2[5] ;
extern u32 monAnimRadarSub3[11] ;
extern u32 monAnim0BRadar[7] ;
extern u32 monAnim11KarlYelling[24] ;
extern u32 monAnim15RandomSeven[25] ;
extern u32 monAnim16RandomFour[13] ;
extern u32 monAnim17RandImageEffect[33] ;
extern u32 monRandEffectChanceSHUTTLE1[7] ;
extern u32 monRandEffectChanceSHUTTLE2[7] ;
extern u32 monRandEffectChanceEARTHFULL1[7] ;
extern u32 monRandEffectChanceEARTHFULL2[7] ;
extern u32 monRandEffectChanceBLUESTARS[7] ;
extern u32 monRandEffectChanceGALAXY1[7] ;
extern u32 monRandEffectChanceGALAXY2[7] ;
extern u32 monRandEffectChanceEARTHTEXT[7] ;
extern u32 monRandEffectChanceTARGETEARTH[7] ;
extern u32 monRandEffectChanceGALAXY3[7] ;
extern u32 monRandChanceScrollOrZoomRandRGBN[14] ;
extern u32 monRandChanceScrollOrZoomRed[5] ;
extern u32 monRandChanceScrollOrZoomGreen[5] ;
extern u32 monRandChanceScrollOrZoomBlue[5] ;
extern u32 monRandChanceScrollOrZoom[21] ;
extern u32 monAnim27RandomEffectScrollRight[7] ;
extern u32 monAnim28RandomEffectScrollUpFast[7] ;
extern u32 monAnim29RandomEffectScrollUp[7] ;
extern u32 monAnim2ARandEffectScrollZoom1[30] ;
extern u32 monAnim2ARandEffectScrollZoom2[44] ;
extern u32 monAnim2CRandEffectWaitRoute[10] ;
extern u32 monAnim2DRandEffectFlash[20] ;
extern u32 monAnim33BlackSolid[6] ;
extern u32 monAnim34[17] ;
extern u32 monAnim35Taser[35] ;
extern u32 sMonSrv[MONSRV_WORDS];
extern u32 *sMonSrvRoot[MONSRV_IDS];
extern u32 *sMonSrvDefault;
extern s32 sMonSrvCount;
extern s32 sMonSrvOn;
extern s32 sMonSrvLogged;

void portMonAnimFixup(void);
s32 portMonitorImageCount(void);
void portMonAnimRedirect(MonitorRecord *screen);


void portSndApplyPan(ALSoundState *state, coord3d *pos);



extern s32 g_PortForceMoveSeat;   /* bondview2.c: the player AI_BondSetLockedVelocity walks */

extern PadRecord      *g_CameraLookAtBondPad;
extern CutsceneRecord *gBondViewCutscene;
extern enum CAMERAMODE dword_CODE_bss_80079A18;
extern s32             dword_CODE_bss_80079A1C;
extern vec3d           g_ForceBondMoveOffset;
extern f32             flt_CODE_bss_80079A00;
extern f32             flt_CODE_bss_80079A04;
extern f32             flt_CODE_bss_80079A08;
extern f32             flt_CODE_bss_80079A0C;
extern f32             flt_CODE_bss_80079A10;
extern s32             dword_CODE_bss_80079A14;

void portCoopBodyHoldItem(s32 item);

#endif /* GAME_INTERNAL_H */
