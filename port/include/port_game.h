#ifndef PORT_GAME_H
#define PORT_GAME_H

/* Prototypes for what the port-era code inside src/ calls: the port layer
 * (port/src, port/fast3d), port additions that live in src/, and the decomp
 * functions and globals that have no header of their own. Game files include
 * this once instead of declaring each one with a
 * block-scope extern. Each section names the defining file (no extension).
 * The netplay layer's half is net_game.h. */

#include <ultra64.h>
#include "bondconstants.h"
#include "bondtypes.h"

#include "port_gbiex.h"
#include "port_util.h"

/* An environment switch tested in place, read once: each use owns its cache.
 * PORT_ENV_SET(name) = the variable exists; PORT_ENV_IS0(name) = it starts
 * with '0'. For per-frame and per-event paths, where a bare getenv() walked
 * the environment every time. */
#define PORT_ENV_SET(name) ({ static int portEnvCache_ = -1; portEnvSet((name), &portEnvCache_); })
#define PORT_ENV_IS0(name) ({ static int portEnvCache_ = -1; !portEnvNot0((name), &portEnvCache_); })

struct tex;
struct texpool;

/* libc, declared rather than included: <stdlib.h> and <stdio.h> collide with
 * the decomp's own exit(), strchr() and friends */
extern char *getenv(const char *);
extern int atoi(const char *);
extern double atof(const char *);
extern long strtol(const char *, char **, int);
extern int printf(const char *, ...);
extern int sprintf(char *, const char *, ...);
extern float powf(float, float);
extern float sinf(float);
extern float cosf(float);
extern float tanf(float);
extern float atanf(float);
extern float atan2f(float, float);

/* The menus' hold-to-repeat: a held direction steps again after 0.4 s, then
 * every 0.1 s (in 60 Hz fields). Add this tick's time to `held`; returns 1
 * when a repeat is due. The caller owns the press's own first step and the
 * reset of `held` on release. */
#define PORT_HOLD_REPEAT_AFTER 24.0f
#define PORT_HOLD_REPEAT_EVERY 6.0f
static inline s32 portHoldRepeatStep(f32 *held, f32 dt)
{
    *held += dt;
    if (*held >= PORT_HOLD_REPEAT_AFTER)
    {
        *held -= PORT_HOLD_REPEAT_EVERY;
        return 1;
    }
    return 0;
}

/* The hit tests' "which texture is this triangle drawn with" on the port
 * (bg.c and propobj.c, G_TRI1 and G_TRI4 each): walk back from `cmd` to the
 * G_SETTIMG before it, not past `start`, and read the texture number. A
 * promoted G_SETTIMG's w1 is a host pointer whose id halfword sits 8 bytes
 * before the pixel data (no K0 mapping on PC); textures overridden at draw
 * time (glass) and unpromoted stragglers keep a raw segment word or an
 * IMAGESEG tag (0xABCDxxxx) instead, and those give -1, as does finding none. */
static inline s32 portDlTexnumBefore(const Gfx *start, const Gfx *cmd)
{
    const Gfx *tcmd = cmd;
    u32 timg;

    if (((cmd->words.w0 >> 24) != G_SETTIMG) && (start < cmd))
    {
        do
        {
            tcmd--;
            if ((tcmd->words.w0 >> 24) == G_SETTIMG)
            {
                break;
            }
        }
        while (start < tcmd);
    }
    if (tcmd == start || (tcmd->words.w0 >> 24) != G_SETTIMG)
    {
        return -1;
    }
    timg = tcmd->words.w1;
    if (timg >= 0x10000000u && (timg >> 16) != 0xABCDu)
    {
        return *((u16 *) (uintptr_t) (timg - 8));
    }
    return -1;
}

/* port/src/animdata */
extern u32 portAnimDataSize(void);
extern void *portAnimDataHome(void);

/* port/src/audio_pc / port/src/headless_stubs */
extern s32 portAudioWaitFrames(u32 n);
extern void portAudioThreadStart(void);

/* port/src/cartcode */
extern s32 portCartCodeWordsChanged(u32 vaddr, u32 len);
extern u32 portCartCodeCartWord(u32 vaddr);
extern u32 portCartCodeStockWord(u32 vaddr);

/* port/src/cartconst */
extern s32 portCartPropForItem(s32 item, s32 *prop);
extern s32 portStageMemFloor(const char *key, s32 bytes);


/* port/src/discord */


/* port/src/game_sndpan (GE_SNDTRACE) */
extern s32 portSndTraceOn(void);
extern void portSndTraceStart(s32 sfx, const void *state, const char *why);
extern void portSndTracePost(const void *state, s32 type, s32 val);

/* port/src/global_images */
extern s32 portMpCharPhotoRecords(void);
extern struct sImageTableEntry *portGlobalImageAt(u32 segaddr);
extern void portGlobalImagesPoint(void);
extern void portGlobalImagesServe(void);

/* port/src/headless_stubs / port/src/input_pc */
extern const char *portInputDeviceBatteryText(s32 dev);   /* input_pc.c: "\n" = unknown */
extern f32 portInputMouseAimScale(void);
extern s32 portInputDeviceFeature(s32 dev, const char *name);
extern s32 portInputLayoutInUse(s32 dev);
extern void portInputWeaponFired(s32 slot, s32 feel);   /* input_pc.c: trigger rumble */

/* port/src/headless_stubs / port/src/video */
extern s32 portAdzyMode(void);   /* video.c: midas.ini [display] adzy - used twice in solo_char_load */
extern s32 portDistanceFadingEnabled(void);
extern s32 portFixShootThrough(void);
extern s32 portHudWideCfg(void);
extern s32 portMpDeathMusic(void);   /* video.c / port_weak_defaults.c: [display] mp_death_music */
extern s32 portPlayerCrosshairColor(s32 player);   /* video.c: own (2+ players) or the global; -1 = red */
extern s32 portRandomBlood(void);
extern s32 portTrueEnemyRocketsEnabled(void);
extern s32 portVideoScopeSteady(void);
extern void portHudWideAdopt(s32 wide);

/* port/src/hitchlog */
extern void portHitchNote(int cat, unsigned long long us);

/* port/src/input_pc */
extern s32 portInputGyroLookDeltaDeg(s32 slot, f32 *dxdeg, f32 *dydeg, s32 *aimOnly);
extern s32 portInputMouseDirectMode(void);
extern s32 portInputSlotHasMouse(s32 slot);
extern s32 portInputTouchLookDeltaDeg(s32 slot, f32 *dxdeg, f32 *dydeg);   /* padN_touchpad=look */
extern void portInputGyroAimFed(s32 slot, s32 fed);   /* input_pc.c: the Auto-Aim rule follows what is fed */
extern void portInputMouseLookDelta(s32 slot, f32 *dx, f32 *dy);
extern void portInputMouseLookDeltaDeg(s32 slot, f32 *dxdeg, f32 *dydeg);
extern void portInputP1ClaimWindow(s32 open);

/* port/src/input_pc / port/src/libultra_shim */
extern s32 portEscPressed(void);   /* input_pc.c; weak 0 headless */
extern s32 portEscPressedSlot(s32 slot);
extern s32 portInputAnyHeld(void);   /* input_pc.c: any pad / key / mouse button */
extern s32 portInputAssignActive(void);
extern s32 portInputAssignBegin(s32 slot);
extern s32 portInputAssignTake(void);
extern s32 portInputAssignTick(void);
extern s32 portInputDeviceIsRaphnet(s32 dev);
extern s32 portInputDeviceSlot(s32 dev);
extern s32 portInputDigitalMove(s32 slot, s32 *dx, s32 *dy);
extern s32 portInputP1ViewPad(void);
extern s32 portInputPadIsN64(s32 slot);
extern s32 portInputPadLookYP1(void);   /* input_pc.c; weak 0 headless */
extern s32 portInputSecondPadIndex(s32 playernum, s32 fam);
extern s32 portInputShowInput(void);   /* input_pc.c; weak 0 headless */
extern s32 portInputSlotAnyButtonDown(s32 slot);
extern s32 portInputSlotDevice(s32 slot);   /* input_pc.c: -1 = nothing in that slot */
extern s32 portInputStyleGet(s32 slot);
extern void portInputDeviceStyleSet(s32 dev, s32 style);
extern void portInputMouseTickConsume(void);

/* port/src/inputrec */
extern void portInputRecCheck(f32 theta, f32 x, f32 y, f32 z);
extern void portInputRecMouse(f32 *dx, f32 *dy, s32 *direct, f32 *yawdeg, f32 *pitchdeg);

/* port/src/joy_port */
extern const char *portJoyPortGadgetHudName(void);
extern f32 portJoyPortLevel(s32 act);
extern s32 portJoyPortActZoomIn(void);
extern s32 portJoyPortActZoomOut(void);
extern s32 portJoyPortBackMenuPressed(s32 pad);
extern s32 portJoyPortClassicTogglePressed(s32 pad);   /* joy_port.c: a pad's bound control */
extern s32 portJoyPortCrouchRelease(void);
extern s32 portJoyPortCrouchStep(void);
extern s32 portJoyPortCutsceneActions(void);
extern s32 portJoyPortDetonate(s32 minesInHand);
extern s32 portJoyPortHeld(s32 act);
extern s32 portJoyPortInvScrollItem(s32 id);
extern s32 portJoyPortMenuBackPressed(s32 pad);
extern s32 portJoyPortNoAimCrouch(void);
extern s32 portMineSwitchOnTrigger(void);   /* joy_port.c: last remote mine thrown -> detonator on the next trigger press */
extern s32 portJoyPortPadOptGet(s32 pad, s32 which);
extern s32 portJoyPortPauseTake(s32 pad);
extern s32 portJoyPortShootChord(s32 held);
extern s32 portJoyPortSkipPressed(s32 pad);
extern s32 portJoyPortUseHeld(s32 pad);
extern s32 portJoyPortUseMenuPressed(s32 pad);
extern s32 portJoyPortUseNoReload(void);
extern s32 portJoyPortUseTap(void);
extern s32 portJoyPortWalkActive(void);
extern s32 portJoyPortWatchObjectivesPressed(s32 pad);
extern s32 portJoyPortWatchStep(void);
extern s32 portJoyPortWatchStepUpDown(void);
extern s32 portJoyPortWeaponStep(void);
extern s32 portJoyTwinStickAutoStyle(void);
extern s32 portJoyTwinStickCapable(s32 pad);   /* joy_port.c: twin stick, see the style-select rules below */
extern s32 portJoyTwinStickRead(s32 pad, s8 *x, s8 *y, s32 muteC, s32 lookOnPad1);
extern void portJoyPortPlayerTick(void);

/* port/src/libultra_shim / port/src/video */
extern f32 portFrameWideFactor(void);
extern f32 portOutroHoldTakeMs(void);   /* video.c: the Outro Hold Tweak */
extern f32 portPlayerWindowWideFactor(s32 player, f32 base);   /* weak 0 headless */
extern f32 portWideFactor(void);   /* windowAspect/(4:3), video.c; weak 1.0 headless */
extern s32 portAlwaysCrosshair(void);   /* video.c: midas.ini [display] always_crosshair; weak 0 headless */
extern s32 portAnalogStrafeRun(void);   /* video.c; weak 0 */
extern s32 portBulletHoleLimit(void);   /* video.c; weak 100 */
extern s32 portCheatHints(void);   /* video.c [display] cheat_hints; weak 0 */
extern s32 portSkipIntro(void);    /* video.c [display] skip_intro; weak 0 */
extern s32 portMpCharHiRes(void);  /* video.c [display] mp_char_hires; weak 0 */
extern s32 portClassicPillars(void);   /* video.c; weak 0 headless */
extern s32 portCrosshairColor(void);   /* video.c; weak -1 headless */
extern s32 portDifficultyPresetsOn(void);   /* video.c [display] difficulty_presets (Tweaks); weak 0 */
extern s32 portFastPause(void);
extern s32 portFixBodyHeight(void);   /* port_mpcheats.c: Body Height Fix (Fixes in Co-Op, Gameplay Options in a match) */
extern s32 portFixCradleTrev(void);   /* video.c; weak 0 */
extern s32 portFixGuardShootThrough(void);   /* video.c; weak 0 */
extern s32 portFixXeniaTime(void);   /* video.c; weak 0 */
extern s32 portHighLod(void);
extern s32 portHudScaleActive(void);   /* video.c; weak 0 headless */
extern s32 portMissionTimer(void);   /* video.c: midas.ini [display] mission_timer; weak 1 headless */
extern s32 portMouseBlocksAutoAim(s32 player);   /* video.c: no Auto-Aim on the mouse unless Port Options says so */
extern s32 portMouseClickPressed(void);
extern s32 portMouseMenuPos(f32 *gx, f32 *gy, f32 left, f32 top, f32 width, f32 height);
extern s32 portMp3pWideTop(void);   /* video.c: 3P with player 1 across the top */
extern s32 portMpFriendlyFireOff(void);
extern s32 portMpLtkHealthActive(void);   /* video.c: Multiplayer Options LTK Health */
extern s32 portMpNoArmorActive(void);
extern s32 portMpP1EndsMatch(void);   /* video.c; weak 1 headless */
extern s32 portMpPinActive(void);
extern s32 portMpRandomSpawns(void);   /* video.c; weak 0 headless */
extern s32 portMpShowNames(void);   /* video.c; weak 0 headless */
extern s32 portMpSightAdjust(void);   /* video.c; weak 3 headless */
extern s32 portMpSpawnWeapon(void);   /* video.c; weak 0 headless */
extern s32 portMusicVolumeRaw(void);   /* video.c; weak full-volume headless */
extern s32 portNoHeadRoll(void);   /* video.c: midas.ini [display] no_head_roll; weak 0 headless */
extern s32 portPausePillars(void);   /* video.c: midas.ini [display] pause_pillars; weak 1 headless */
extern s32 portPlayerOptCfg(s32 which);
extern s32 portPlayerWindowsActive(void);   /* video.c: players 2..N in windows of their own; weak 0 headless */
extern s32 portRandomHeadSpan(void);
extern s32 portSfxVolumeRaw(void);
extern s32 portShadowAlphaPct(void);
extern s32 portUnlockAll(void);   /* runtime twin of GE_UNLOCK_ALL: midas.ini [display] unlock_all */
extern s32 portVideoClassicSavedGet(s32 *v);
extern s32 portVideoClassicTogglePressed(void);   /* video.c; weak 0 headless */
extern s32 portVideoDeleteEdge(void);   /* the Delete key, edge-latched */
extern s32 portVideoKbdStickDown(void);   /* video.c; weak 0 headless */
extern s32 portVideoLookDigitalFor(s32 slot, s32 *x, s32 *y);
extern s32 portVideoShowFps(void);   /* video.c; weak 0 headless */
extern s32 portWatchStatic(void);   /* video.c; weak 1 headless */
extern void portAdoptSaveVolumes(s32 musicraw, s32 sfxraw, s32 fromload);
extern void portOutroHoldArm(void);   /* video.c: the Outro Hold Tweak */
extern void portPlayerOptsAdopt(const s32 *vals, s32 fromload);
extern void portPlayerViewRectSet(s32 player, s32 x, s32 y, s32 w, s32 h);
extern void portReturnStartTickConsume(void);   /* video.c; weak no-op headless */
extern void portSetSceneMp(s32 mp);
extern void portSetScenePillar(s32 on);
extern void portSetSceneWide(s32 wide);   /* this frame renders a wide 3D view */
extern void portVideoClassicSavedSet(const s32 *v);

/* port/src/main */
extern void ge_dbg_gfxdump(const char *tag, void *gdl, int count);
extern void ge_dbg_vec(const char *tag, const f32 *v, s32 n);

/* port/src/model_audit */
extern int portPtrLooksBad(const void *);
extern void portModelAuditReport(const char *, const void *, const void *, const void *);
extern void portModelAuditWalk(const void *, const void *);

/* port/src/pcsched */
extern unsigned int g_PortFramesPumped;
extern unsigned long long portProfNow(void);
extern void *portAllocHigh(u32 size);
extern void *portGetMempArena(u32 *outsize);
extern void portTickSleepCounts(u32 counts);

/* port/src/port_console */
extern Gfx *portConRender(Gfx *gdl);
extern s32 portConIsOpen(void);   /* port_console.c - always linked */
extern void portConLogf(const char *fmt, ...);

/* port/src/port_mpcheats */
extern s32 portMpCheatOn(s32 id);
extern s32 portScriptRandomOnline(const void *list, s32 offset, u8 *out);   /* game_mpweapon.c: a map script's random number, the same on every machine of a deathmatch */
extern void portFlagTimeText(char *out, s32 size, s32 ticks);   /* mpmenu.c: Flag Tag's time held, "1:05" */
extern s32 portCheatPageSlotOn(s32 slot);   /* cheat.c: the Cheats page as the playing cart's slots, resolved at the stage load */
extern s32 portMpCheatDmOff(s32 id);   /* port_mpcheats.c: a 2x weapon cheat outside Co-Op */
extern void portMpCheatLogLine(char *buf, s32 n);

/* port/src/port_mpstats */
extern void portMpStatsDamage(s32 victim, s32 attacker, f32 bars);
extern void portMpStatsStageStart(void);

/* port/src/port_option_help */
extern const char *portOptHelpAt(s32 i, const char **key);
extern s32 portOptHelpCount(void);

/* port/src/port_options */
extern s32 portOptFind(const char *key);
extern s32 portOptGet(s32 i);
extern s32 portOptIndexOfValue(s32 i, s32 v);
extern void portClassicToggle(void);
extern void portOptResetDefaults(void);

/* port/src/port_profiles */
extern const char *portProfileActive(s32 player);
extern const char *portProfilePlayerLabel(s32 player);   /* port_profiles.c; NULL = none */
extern s32 portProfileCharacter(s32 player);
extern void portProfileAutoSave(s32 flush);

/* port/src/port_save */
extern void portCoopTicksRecord(s32 folder, s32 mission, s32 difficulty, s32 players);
extern void portPresetRecord(s32 folder, s32 level, s32 preset, s32 ticks);
extern void portSaveCentisRecord(s32 folder, s32 level, s32 diff, s32 ticks);

/* port/src/port_textures */
extern const void *portTexCrosshairCopyFor(s32 rgb);
extern s32 portTexCrosshairTinted(void);
extern s32 portTexReplaceRom(struct tex *t, u8 *data, s32 bytes);
extern struct sImageTableEntry *portTexExternal(const char *name);
/* game_modes.c: a taken pickup's wait, shorter past 4 players; the flag's knife is not dropped */
extern s32 portMpRegenTicks(s32 ticks);
extern s32 portModeCtfKnifeLent(void);
extern s32 portModeKeepsObj(const void *obj);
extern s32 portPropForItemPlain(s32 item);
extern s32 portModeFlagMark(s32 seat, u32 *rgb);   /* ...and this seat holds a flag: its mark's colour */
extern s32 portModeCtfFlagSwing(void);   /* the current player's knife is Capture the Flag's flag: the fist's sounds */
extern s32 portModeFlagWeapon(void);   /* Game Limits' Allow Weapons is on (Capture the Flag / Flag Tag) */

/* port_textures.c: the input device icon beside a player's name (PORT_DEV_*, port_input.h) */
extern f32 portDeviceIconWidth(s32 kind, f32 size);
extern Gfx *portDeviceIconDraw(Gfx *gdl, s32 kind, f32 x, f32 y, f32 size, u32 rgba);
extern s32 portSeatDeviceKind(s32 seat);
extern void portTexContextSet(s32 options);
extern void portTexCrosshairForget(const void *lo, const void *hi);
extern void portTexCrosshairLoaded(struct tex *t, u8 *data, s32 bytes);

/* port/src/port_watchpages */
extern const char *portWatchDeviceText(void);
extern s32 portWatchDropOpens(void);
extern void portBindResetDefaults(s32 dev);

/* port/src/port_wsets */
extern const char *portWsetName(s32 i);
extern s32 portWsetCount(void);
extern s32 portWsetLoad(const char *name, s32 items[8]);

/* port/src/roc_hooks */
extern Gfx *portRoomCacheEmit(Gfx *gdl, s32 room);
extern void portPartCacheStageLoaded(s32 stage);
extern void portPartCacheVerticesFreed(const void *vtx);
extern void portRoomCacheRoomFreed(s32 room);

/* port/src/romdata */
extern const u8 *romdataCdata(u32 *size);
extern const u8 *romdataFileCompiled(s32 index);
extern const u8 *romdataRom(u32 *size);
extern f32 romdataCodeLuiF32(u32 vaddr, u32 rt, f32 lo, f32 hi, f32 fallback);
extern s32 romdataCodeAluImm(u32 vaddr, u32 stockWord, s32 x);
extern s32 romdataCodeLi(u32 vaddr, u32 rt, s32 lo, s32 hi, s32 fallback);
extern s32 romdataCodeLwImm(u32 vaddr, u32 rt, u32 rs, s32 fallback);
extern s32 romdataFileServed(s32 index);
extern u32 romdataCdataVaddr(void);
extern u32 romdataCodeLuiAddiu(u32 luiVaddr, u32 addiuVaddr, int *ok);
extern u32 romdataTextureCount(void);

/* port/src/romdata_cdata */
extern const char *romdataCdataString(u32 vaddr);
extern const u8 *romdataCdataPristine(const void *host, u32 *size);   /* the compiled header, when the ROM's was served (romdata.md 12e) */
extern s32 romdataCdataEnabled(void);
extern s32 romdataCdataRestorePristine(void *host);
extern s32 romdataCdataVerbose(void);
extern u32 romdataCdataReadU32(u32 vaddr);
extern void romdataCdataAliasPristine(const void *copy, const void *original);

/* port/src/romdata_tables */
extern s32 port_text_remap_count;
extern u16 port_text_remap_from[], port_text_remap_to[];

/* port/src/romfile_bg */
extern s32 romfileBgConvert(u8 *data, u32 size, const char *name);

/* port/src/romfile_model */
extern s32 romfileModelWiden(u8 *data, u32 size, s32 numSwitches, s32 numtextures, const char *name, s32 fileidx, struct ModelNode **rootOut, struct ModelNode ***switchesOut);
extern s32 romfileModelConvert(u8 *data, u32 size, s32 numSwitches, s32 numtextures, const char *name, const u8 *compiled, u32 compiledRoot);

/* port/src/romfile_setup */
extern s32 romfileSetupHostWords(u32 type);
extern void *romfileSetupWiden(u8 *data, u32 size, const char *name, s32 fileidx);

/* port/src/romfile_stan */
extern void *romfileStanHostPrefix(void *image);

/* port/src/romfile_widen */
extern void portWidenReleaseRange(const void *lo, const void *hi);   /* 64-bit model/stan copies */

/* port/src/segments */
extern void portFontBuildSegments(void);
extern void portRarewareLogoFixTexels(void);

/* port/src/softreset */
extern void portSoftResetPoint(void);
extern s32 portSoftResetPending(void);   /* a reset asked for and not left yet: boss.c starts no new frame */

/* port/src/sysstubs */
extern const char *portBuildString(void);
extern const char *portPlatformName(void);   /* the git branch, else "PC-Port" (sysstubs.c) */

/* port/src/video */
extern s32 portMouseAimPressed(void);   /* video.c: the right-click (aim-bound mouse code) edge - B in the watch */
extern u16 portMouseBindMask(void);
extern void portMouseMenuWarp(f32 gx, f32 gy, f32 left, f32 top, f32 width, f32 height);
extern void portRequestQuit(void);   /* video.c: SDL_QUIT, the close box's path (ini saved by the atexit hook) */

/* port/fast3d/gfx_pc */
extern void gfx_set_line_mode(s32 on);

/* port/fast3d/gfx_pc / port/src/headless_stubs */
extern u32 ge_sky_push(s32 n, const f32 *x, const f32 *y, const f32 *s, const f32 *t, const f32 *iw, const f32 *r, const f32 *g, const f32 *b, const f32 *a, f32 stmul);
extern u32 ge_dbg0;
extern u32 ge_dbg1;
extern u32 ge_dbg2;
extern void gfx_texture_cache_clear_c(void);
extern void gfx_texture_cache_delete(const u8 *orig_addr);

/* port/fast3d/gfx_sdl3 / port/src/headless_stubs */
extern int ge_shot_force;   /* gfx_sdl2.cpp: a screenshot of THIS frame */

/* src/boss */
extern u32 g_PortTicksAdmitted;

/* src/game/bg */
extern s32 bgRectIntersect(struct bbox2d *a, struct bbox2d *b);
extern s32 getMaxNumRooms(void);
extern s32 portRoomAuditEnabled(void);
extern u32 portRoomAuditGetFrame(void);
extern void bgLoadRoomModelData(s32 roomID);
extern void portBgCalcLevelFloor(void);
extern void portPortalAdjInvalidate(void);
extern void portRoomAuditOnHeapReset(void);

/* src/game/bgroomtrans */
extern void portRoomMtxAuditScan(u32 frame);
extern void portRoomMtxDrawnFlush(u32 frame);

/* src/game/blood_animation */
extern s32 portBloodFrameDue(u32 *stamp);   /* blood_animation.c: 30fps */

/* src/game/bondview */
extern CAMERAMODE g_CameraMode;
extern f32 g_bondviewSceneWideFactor;
extern f32 getPlayer_c_lodscalez(void);
extern Mtxf *camGetWorldToScreenMtxf(void);
extern s32 g_PortIntroSwirlCount;   /* bondview.c: swirl records in a row at g_IntroSwirl */
extern void portStartpadVisibilityUpdate(void);

/* src/game/bondview2 */
extern coord3d *bondviewGetCurrentPlayersPosition(void);
extern coord3d portLastGoodPos[MAX_PLAYER_COUNT];
extern f32 g_portWatchFovy, g_portWatchAspect;
extern f32 portAimReachX(void);
extern f32 portClassicPillarsProgress(void);
extern f32 portPillarEase(f32 p);
extern Mtxf g_portWatchHandMtx;
extern PropRecord *getCurrentPlayerProp(void);
extern s32 bond_pressed_reload_activate(void);
extern s32 g_PortCoopCutOwner;
extern s32 g_PortHudMsgQuiet;   /* bondview2.c hudmsgBottomShow */
extern s32 g_portMouseDirect;
extern s32 portBondControlsLive(void);
extern s32 portCoopCutsceneActive(void);
extern s32 portCoopOwnerCutscene(void);
extern s32 portCutsceneActionsLive(void);   /* bondview2.c: Cutscene Actions */
extern s32 portCutsceneFireHarness(void);
extern s32 portExitDbgOn(void);
extern s32 portFullHeightActive(void);
extern s32 portMpSpawnWithWeapon(void);
extern s32 portPlayerControlsLive(s32 p);
extern s32 portSecondRumbleIndex(s32 pn);
extern s32 portWatchMenuUp(void);
extern StandTile *portLastGoodTile[MAX_PLAYER_COUNT];
extern u32 bondviewGetCameraMode(void);
extern void bondviewSetVisibleToGuardsFlag(s32);
extern void portCoopWatchHoldRoot(Model *model, union ModelRwData *rw);
extern f32 portPlayerBodyGround(const ChrRecord *chr, f32 ground);   /* bondview2.c: REAL BODY HEIGHT */
extern f32 portModelRootLift(const Model *model, f32 rooty);
extern void portDeathOrdSet(s32 seat, u8 ord);
extern void portExitDbgNote(s32 kind, s32 a, s32 b);
extern void portSceneWideRestore(void);
extern void portTankSeatSwap(s32 from, s32 to);
extern void record_damage_kills(f32 damage_amount, f32 vectorx, f32 vectorz, s32 playerid, s32 affects_armor);

/* src/game/bondview_r */
extern void portCoopRespawnAtStart(struct coord3d *pos, StandTile **stan, s32 pad);
extern void portMpSpawnShare(struct coord3d *pos, StandTile **stan, s32 pad);

/* src/game/bondwalk2 */
extern Gfx *portRectPreciseTag(Gfx *gdl, f32 ulx, f32 uly, f32 lrx, f32 lry, s32 iulx, s32 iuly, s32 ilrx, s32 ilry);
extern s32 g_portRectPrecise;   /* bondwalk2.c: sub-10.2 sight */

/* src/game/chathud */
extern Gfx *portChatRender(Gfx *gdl);
extern Gfx *portHotseatHudRender(Gfx *gdl);   /* game_hotseat.c: Hotseat's queue line, over the whole window */
/* game_swop.c: Swop'n'Pop - the players rotate bodies every 10-25 s */
extern s32 portSwopActive(void);
extern void portSwopStageStart(void);
extern void portSwopTick(void);
extern void portCartChainStageTick(void);   /* harness_launch.c: GE_CARTCHAIN ends the stage it launched */
extern u32 portSwopWord(void);
extern void portSwopApply(u32 word);
/* game_modes.c: King of the Hill / Pad Intentions (docs/port/hill-pads.md) */
extern s32 portModeActive(void);
extern s32 portModePoints(s32 seat);
extern void portModeStageStart(void);
extern void portModeTick(void);
#define PORT_MODE_WORDS 16   /* netgamestate.mode: 4 since protocol 97, 16 since 108 (Capture the Flag's dropped flags) */
extern void portModeWords(u32 w[PORT_MODE_WORDS]);
extern void portModeApply(const u32 w[PORT_MODE_WORDS]);
extern Gfx *portModeRender(Gfx *gdl);

/* src/game/cheat */
extern s32 g_PortMpCheatPass;
extern void cheatButtonHandleCheatsTurnedOn(CHEAT_ID cheat_id);

/* src/game/chr */
extern s32 g_PortStrayHitByModel;
extern s32 portChrStrayHitPart(PropRecord *prop, coord3d *from, coord3d *dir);
extern void chrCoopNoteGadgetUse(ObjectRecord *obj);

/* src/game/chrai */

/* src/game/chraidata */
extern s32 port_setup_name_count;   /* chraidata.c: the cart's count */

/* src/game/chrprop */
extern PropRecord *g_FreeProps;
extern void chraiGetPropRoomIds(PropRecord *self, s32 *roomids);

/* src/game/debugmenu_handler */
extern void set_debug_testingmanpos_flag(s32 flag);

/* src/game/dyn */
extern u8 *g_GfxBuffers[3];
extern void portDynAuditFrameEnd(Gfx *gdlEnd);

/* src/game/explosion */
extern s32 g_NumParticleEntries;
extern s32 g_PortExplodeItemNext;
extern s32 g_PortExplosionPastSix;   /* explosion.c's once-per-stage log */
extern s32 g_PortFlyingParticlesLive;

/* src/game/file */
extern void portMissionEndLog(s32 stage, s32 allcomplete);

/* src/game/frametiming */
extern f32 portHwTakeStageLoadMs(void);
extern f32 portRenderFieldPhase(void);
extern f32 portTickDelta;   /* frametiming.c: this tick's true field delta (0.5 at tickhz 120) */
extern f32 portTickFieldPhase(void);
extern s32 portPaceDue(u32 *stamp, u32 counts);
extern s32 portSmoothOn(void);
extern s32 portTickHwPace(void);
extern u32 g_PortHwChrsLast;
extern void portHwLoadStageBegin(void);
extern void portHwLoadStageLoaded(void);
extern void portHwLoadSuppress(s32 on);
extern void portHwNoteBgHeader(s32 bgidx);
extern void portHwNoteLoad(u32 romBytes, s32 compressed);
extern void portHwNotePropdef(s32 type);
extern void portHwNoteTexture(s32 texnum, u32 romBytes);

/* src/game/front */
extern s32 g_AppendCheatSinglePlayer;
extern s32 g_isBondKIA;
extern s32 g_portCreditsHeldL;
extern s32 g_portCreditsSkipParade;
extern s32 get_selected_num_players(void);
extern s32 player_char[];
extern s32 portCoopActive(void);
extern s32 portDifficultyPreset(void);
extern s32 portMenuHarnessSheet(char first, char second);
extern s32 portMenuLookActive(void);
extern s32 portMenuLookSteps(void);
extern s32 portMpColourSide(s32 player);
extern s32 portMpLives(void);
extern s32 portMpTeamOf(s32 player);          /* 0 red, 1 blue, 2 green, 3 gold */
#define PORT_MP_TEAMS 4
extern u32 portMpTeamRGB(s32 team, s32 kind);  /* menu_mpsetup.c: 0 light, 1 strong, 2 pure */
extern const char *portMpTeamName(s32 team);
extern s32 portMpTeamScenario(void);
extern s32 portMpTeamsOn(void);
extern s32 portStageRunning(void);   /* front.c: current_menu == MENU_RUN_STAGE */
extern u8 g_CheatActivated[];
extern void portOnlineSheetGo(s32 pending);

/* src/game/glass */
extern s32 g_PortShardsLive;

/* src/game/gobjdata2 */
extern ModelFileHeader ak47_header;
extern ModelFileHeader fnp90_header;
extern ModelFileHeader grenadelaunch_header;
extern ModelFileHeader laser_header;
extern ModelFileHeader m16_header;
extern ModelFileHeader wppk_header;

/* src/game/gun */
extern s32 gunPortHandModelStale(GUNHAND hand);

/* src/game/gunfire */
extern f32 g_portAimGyroOffX;
extern f32 g_portAimGyroOffY;
extern f32 gunWeaponFovY(f32 fovy);
extern s32 g_portAimCrosshairSnap;
extern s32 g_portAimGyroOn;
extern s32 get_ammo_count_for_weapon(ITEM_IDS weapon);
extern s32 get_ammo_type_for_weapon(ITEM_IDS weapon);
extern s32 get_max_ammo_for_type(s32 type);
extern s32 portGadgetUseDefer(void);
extern s32 portWeaponFeel(s32 item);
extern void give_cur_player_ammo(s32 ammo_type, s32 ammo_amount);
extern void portGadgetUseNow(void);
extern void portGadgetUsePass(void);

/* src/game/image */
extern s32 portTexLodLookup(s32 texturenum, s32 lod, s32 wantheight);
extern struct tex *texFindInPool(s32 texturenum, struct texpool *pool);
extern u32 portTexRomBytes(s32 texnum);
extern void portTexAudit(void);
extern void portTexAuditRun(s32 force, const char *why);

/* src/game/image_bank */
extern s32 port_mp_photo_count;

/* src/game/initunk_005520 */

extern Gfx *portLagometerRender(Gfx *gdl);   /* game_lagometer.c: [net] d3_model item 7 */

/* src/game/language */
extern s32 j_text_trigger;

/* src/game/lv */
extern f32 g_GlobalTimerDelta;
extern s32 g_ClockTimer;
extern s32 g_GlobalTickCount;
extern s32 g_GlobalTimer;
extern s32 g_PortTickSerial;
extern s32 lvlGetControlsLockedFlag(void);
extern s32 lvlGetSelectedDifficulty(void);

/* src/game/matrixmath */
extern void matrix_4x4_set_basis_and_position(Mtxf *m, f32 px, f32 py, f32 pz, f32 lx, f32 ly, f32 lz, f32 ux, f32 uy, f32 uz);
extern void matrix_4x4_set_lookat(Mtxf *m, f32 px, f32 py, f32 pz, f32 lx, f32 ly, f32 lz, f32 ux, f32 uy, f32 uz);

/* src/game/model */
extern f32 getinstsize(Model *);
extern f32 getsubroty(Model *model);
extern u32 portPromoteBase, portPromoteSize, portPromoteOutOfRange;
extern void portShadowIntensityIntro(s32 arg0);

/* src/game/mp_music */
extern s32 music_slot_active_0[];

/* src/game/mp_weapon */
extern s32 portMpWeaponIsCustom(void);
extern void portMpWeaponRoll(void);

/* src/game/mpmenu */
extern f32 g_portCoopWatchArm[];
extern s32 checkGamePaused(void);
extern void portCoopMissionLost(void);

/* src/game/ob */
extern u32 obGetFileRomSize(s32 index);
extern u8 *obGetBGFileData(u8 *bgname);
extern void fileSetSize(s32 filenum, u8 *ptr, u32 size, s32 reallocate);

/* src/game/objecthandler */
extern s32 g_PortModelHitDryLogged;

/* src/game/objecthandler_2 */
extern struct texpool *portModelTexPool(void);

/* src/game/objective_status */
extern s32 get_difficulty_for_objective(s32 objectiveIndex);
extern s32 objectiveGetCount(void);
extern void portObjectiveSnapshot(void);
extern void portObjectiveSnapshotForget(void);

/* src/game/options */
extern Gfx *portHudScaleBegin(Gfx *gdl, f32 x, f32 y);
extern Gfx *portHudScaleEnd(Gfx *gdl);
extern Gfx *portWatchMouseDraw(Gfx *gdl);
extern s32 g_portWatchMouseOpen;
extern s32 hudLayoutWide(void);
extern s32 portPlayerAutoAim(s32 player);   /* options.c: 1 on, 0 off */
extern s32 portPlayerPadIsN64(s32 pn);   /* options.c: online the local seat's slot 0 / a remote owner's */
extern s32 portPlayerSettingsSlot(s32 pn);   /* options.c: online the local seat is slot 0, a remote seat -1 */
extern s32 portSeatCrosshairColor(s32 pn);   /* options.c: video.c portPlayerCrosshairColor for the seat (online: its owner's) */
extern s32 portWatchModalBack(void);
extern void portApplyGlobalVolumes(s32 musicraw, s32 sfxraw);
extern void portApplyGlobalVolumesOnce(void);
extern void portApplyStoredVolumes(void);
extern void portPlayerOptsAdoptLive(s32 fromload);
extern void portPlayerOptsApply(void);
extern void portPlayerOptsApplyOnce(void);
extern void portWatchMouseReset(void);
extern void portWatchRequestPage(s32 page);

/* src/game/overhead_names */
extern Gfx *portOverheadNamesRender(Gfx *gdl);

/* src/game/player */
extern s32 get_cur_playernum(void);
extern s32 getPlayerCount(void);
extern s32 portCoopPlayerOut(s32 i);
extern s32 portMpPlayerOut(s32 i);     /* game_viewlayout.c: an online deathmatch seat out of lives */
extern s32 portSplitCell(s32 player, s32 *x, s32 *y, s32 *w, s32 *h);
extern s32 portSplitRect(s32 player, f32 r[4]);
extern void portSplitAnimTick(void);
extern void set_cur_player(s32 playernum);

/* src/game/prop */
extern s32 g_PortNotPositioned;
extern void portDbgCheckWp(const char *tag);

/* src/game/propobj */
extern f32 chrobjFogVisRangeRelated(PropRecord *, f32);
extern f32 clock_time;
extern ObjectRecord *create_new_item_instance_of_model(PROP modelnum, s32 weaponid);
extern s32 clock_enable;
extern s32 g_portApplySpeedFieldPaced;
extern s32 portClockHiddenSeat(s32 p);
extern void portAutogunCoopReset(void);
extern void portClockSeatReset(void);   /* propobj.c: Co-Op per-player countdown reasons */
extern void portMonitorGdlAudit(void);
extern void portVehicleCarryReset(void);

/* src/game/ramromreplay */
extern s32 g_ramromPlayBackFlag;   /* demo launch pending */
extern s32 g_ramromRecordFlag;
extern s32 get_is_ramrom_flag(void);   /* a demo replays an N64 pad */
extern s32 get_recording_ramrom_flag(void);
extern s32 is_ramrom_flag;   /* live "replaying now" state */
extern s32 recording_ramrom_flag;
extern void portPlayRamromDemo(s32 index);
extern void portRamromEscapeExit(const char *reason);

/* src/game/specmenu */
extern f32 specmenuFarScale(void);   /* a spectator's FREE CAM: no fog, far sight (specmenu.c) */
extern Gfx *specmenuRender(Gfx *gdl);
extern Gfx *specmenuVitalsRender(Gfx *gdl);   /* a spectator's view: its player's HP / armor bars, left edge */
extern s32 specmenuBarShown(void);
extern s32 specmenuCarrierBody(s32 seat);
extern s32 specmenuDeadSpectate(void);   /* a Co-Op seat out of lives: the teammate it watches is the ear */
extern s32 specmenuEarDistance(coord3d *src, f32 *dist);   /* a spectator's ear (specmenu.c) */
extern s32 specmenuEarPass(void);   /* a spectator: the followed seat / the free camera is the ear */
extern s32 specmenuFreeGunBegin(void);
extern s32 specmenuFreePass(void);   /* a spectator's FREE CAM: every room it might see */
extern s32 specmenuFreeShotNoProps(void);
extern s32 specmenuPartRect(s32 seat, f32 r[4]);
extern s32 specmenuWantsPointer(void);
extern void specmenuBodyLog(s32 seat, s32 drawn);
extern void specmenuFreeGunEnd(void);
extern void specmenuFreeGunFov(f32 fovy);

/* src/game/specvis */
extern Gfx *specvisRender(Gfx *gdl);
extern s32 specvisAllProps(void);
extern s32 specvisMemaScale(void);
extern s32 specvisTagsActive(void);
extern s32 specvisXrayBody(PropRecord *prop);   /* XRAY at any range */
extern void specvisChrDrawn(PropRecord *prop, Gfx *start, Gfx *end);
extern void specvisRoomsHook(void);

/* src/game/stan */
extern f32 g_portBlockFloor;
extern f32 g_portBlockTop, g_portBlockBot, g_portBlockLo, g_portBlockHi;
extern f32 g_portBlockTop;
extern f32 g_portBlockTX, g_portBlockTZ;
extern f32 getShortest2dDispToInfTileEdgeUnscaled(StandTile *tile, int index, f32 x, f32 z);
extern PropRecord *g_portBlockProp;
extern s32 D_800413BC;
extern s32 g_portBlockGate;
extern s32 g_portBlockRooms[24]; extern s32 g_portBlockRoomCount;
extern s32 g_portBlockSrc;
extern s32 g_portBlockTick;
extern s32 g_portStanFromRom;
extern s32 getTileRoom(StandTile *tile);
extern s32 isPointInsideTriStandTileUnscaled_Maybe(StandTile *tile, f32 p_x, f32 p_z);
extern s32 stanSavedColl_pointI;
extern struct coord2d stanSavedColl_pntA;
extern struct coord2d stanSavedColl_pntB;
extern struct StandTile *stanSavedColl_tile;
extern void *g_portBlockTileUsed;
extern void stanPackId(char *id, u16 *hi, u8 *lo);

/* src/game/title */
extern u8 gunbarrel_mode;

/* src/joy */
extern s32 ge_joy_calls, ge_joy_reads, ge_joy_disables, ge_joy_enables;
extern void portJoyInjectHeld(s8 contpadnum, u16 mask);

/* src/snd */
extern void sndFlushDeferredVolumes(void);

/* assets/font_dl */
extern void portStaticDlFixup(Gfx *dl, void *const *ptrs, s32 n, const char *what);

/* assets/rarewarelogo */
extern void portRarewareLogoFixPtrs(void);

#endif /* PORT_GAME_H */
