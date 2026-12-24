/**
 * port_video.h - what video.c provides to the rest of the port and to the game
 *
 * Every function here is defined in the file named above its block, which
 * includes this header, so a prototype cannot drift from its definition. The
 * weak / headless stand-ins include it too.
 */
#ifndef PORT_VIDEO_H
#define PORT_VIDEO_H

#include <stdio.h>
#include <ultra64.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---- video.c ---- */
void portVideoKbdDigitalMove(s32 *dx, s32 *dy);
s32 portVideoKbdStickDown(void);
f32 portFovDefault(void);
s32 portVideoMuteUnfocused(void);
s32 portWatchStatic(void);
s32 portFastPause(void);
s32 portArmorHud(void);
s32 portWeaponFov(void);
void portConsoleSpace(s32 *w, s32 *h);
s32 portVideoHfovWideTrueTenths(void);
void portSetSceneWide(s32 wide);
void portSetSceneMp(s32 mp);
void portSetScenePillar(s32 on);
s32 portPillarboxFrame(void);
s32 portHighLod(void);
s32 portFixShootThrough(void);
s32 portMpCheatSetting(s32 which);
s32 portMpHudWide(void);
s32 portDistanceFadingEnabled(void);
s32 portTrueEnemyRocketsEnabled(void);
s32 portVideoShowFps(void);
f32 portFrameWideFactor(void);
s32 portMpPinActive(void);
f32 portWideFactor(void);
s32 portMouseMenuPos(f32 *gx, f32 *gy, f32 left, f32 top, f32 width, f32 height);
s32 portMouseWatchPos(f32 *nx, f32 *ny, s32 *moved);
void portMouseMenuWarp(f32 gx, f32 gy, f32 left, f32 top, f32 width, f32 height);
void portMouseMenuPark(f32 gx, f32 gy, f32 cx, f32 cy, f32 left, f32 top, f32 width, f32 height);
s32 portClassicPart(s32 i);
s32 portClassicHitches(void);
s32 portVideoClassicSavedGet(s32 *v);
void portVideoClassicSavedSet(const s32 *v);
s32 portVideoOptionSetSession(const char *key, s32 v);
s32 portVideoOptionGet(const char *key, s32 *out);
s32 portVideoOptionSet(const char *key, s32 value);
void videoMouseWheel(int dy);
s32 portVideoMouseUnlockPressed(void);
s32 portVideoClassicTogglePressed(void);
s32 portVideoMouseUnlockBound(void);
s32 portVideoLookDigital(s32 *x, s32 *y);
s32 portVideoLookDigitalFor(s32 slot, s32 *x, s32 *y);
void portVideoKbdDigitalMoveFor(s32 slot, s32 *dx, s32 *dy);
void portVideoHoldOverKey(s32 sc);
void portBindCooldownStart(void);
s32 portBindCooldownActive(void);
s32 portMouseAimPressed(void);
s32 portMouseClickPressed(void);
s32 portMouseClickHeld(void);
s32 portMouseWheelSteps(void);
u16 portMouseBindMask(void);
void portReturnStartTickConsume(void);
s32 portReturnStartThisTick(void);
void portTextSdlAllWindows(s32 on);
s32 portVideoCapsState(void);
void portTextInputStart(void);
void portTextInputStop(void);
s32 portTextInputActive(void);
s32 portTextEndKeyHeld(void);
void portTextInputPushChar(char c);
void portTextInputPushKey(s32 which);
void portTextInputPoll(char *chr, s32 *key);
void portShowErrorBox(const char *title, const char *text);
s32 portImageLoadPng(const char *path, s32 *w, s32 *h, u8 **rgba);
s32 portRomPickFile(char *out, s32 outlen);
void portRequestQuit(void);
s32 portVideoIniFresh(void);
s32 portIniWriteStrs(const char *section, const char *const *keys, const char *const *vals, s32 n);
void portVideoKbmBindsAppend(FILE *f);
void portVideoKbmSlotBindsLoad(s32 slot);
void portPlayerWindowsTick(void);
s32 portPlayerWindowsActive(void);
void portPlayerViewRectSet(s32 player, s32 x, s32 y, s32 w, s32 h);
f32 portPlayerWindowWideFactor(s32 player, f32 base);
s32 portVideoResCount(void);
s32 portVideoResGet(s32 i, s32 *w, s32 *h);
s32 portVideoResCurrent(void);
s32 portVideoResLocked(void);
s32 portVideoResApply(s32 i);
s32 portVideoDeleteEdge(void);
void portVideoBindCaptureBegin(void);
void portVideoBindCaptureCancel(void);
s32 portVideoBindCaptureArmed(void);
s32 portVideoBindCaptureTake(char *out, s32 len);
s32 portVideoIniGetKey(const char *key, char *buf, s32 n);
void portVideoBindsResetDefaults(void);
s32 portVideoIniSetKey(const char *key, const char *value);
void videoGetPad(s32 slot, OSContPad *pad);
s32 videoInit(void);
void videoStartFrame(void);
void videoSubmitCommands(Gfx *cmds);
void videoEndFrame(void);
s32 portRenderAsyncActive(void);
void videoSubmitAsync(Gfx *cmds);
s32 portRenderDrainCompletions(void);
s32 portRenderCanWaitCompletion(void);
s32 portRenderWaitCompletion(u32 ms);
void portRenderThreadStopForExit(void);
void portRenderThreadFollowTick(void);
void portVideoSoftResetBefore(void);
void portVideoSoftResetAfter(void);
s32 portAdzyMode(void);
s32 portUnlockAll(void);
s32 portMouseBlocksAutoAim(s32 player);
s32 portHealthWide(void);
s32 portHudScaleActive(void);
s32 portPausePillars(void);
s32 portClassicPillars(void);
s32 portAlwaysCrosshair(void);
s32 portShadowAlphaPct(void);
s32 portMissionTimer(void);
s32 portStereoPan(void);
s32 portCrosshairColor(void);
s32 portPlayerCrosshairOwn(s32 player);
s32 portPlayerCrosshairColor(s32 player);
void portPlayerCrosshairSet(s32 player, s32 rgb);
s32 portHudWideCfg(void);
void portHudWideAdopt(s32 wide);
s32 portPlayerOptCfg(s32 which);
void portPlayerOptsAdopt(const s32 *vals, s32 fromload);
s32 portMusicVolumeRaw(void);
s32 portSfxVolumeRaw(void);
void portAdoptSaveVolumes(s32 musicraw, s32 sfxraw, s32 fromload);
s32 portAimLock(void);
s32 portMpAimLock(void);
s32 portMpShowNames(void);
s32 portMpRadarHeight(void);
s32 portMpOverheadNames(void);
s32 portMp3pWideTop(void);
s32 portMpSightAdjust(void);
s32 portNoHeadRoll(void);
void portOutroHoldArm(void);
f32 portOutroHoldTakeMs(void);
int portGpuSync(void);
s32 portBestTimeHundredths(void);
s32 portCheatHints(void);
s32 portDifficultyPresetsOn(void);
s32 portFixXeniaTime(void);
s32 portFixCradleTrev(void);
s32 portFixBodyHeightCoop(void);
s32 portRandomHeadSpan(void);
s32 portPickupAnyPitch(void);
s32 portBulletHoleLimit(void);
s32 portExplosionCap(void);
s32 portMpFriendlyFireOff(void);
s32 portMpLtkHealthActive(void);
s32 portMpNoArmorActive(void);
s32 portMpSpawnWeapon(void);
s32 portMpRandomSpawns(void);
s32 portMpP1EndsMatch(void);
s32 portVideoScopeSteady(void);
s32 portRandomBlood(void);

#ifdef __cplusplus
}
#endif

#endif /* PORT_VIDEO_H */
