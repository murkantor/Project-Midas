/**
 * port_input.h - the SDL input layer (pads, keyboards, mice, rebinding).
 *
 * Every non-static function of port/src/input_pc.c. Include this instead of
 * writing an extern at the call site, so a signature change is a compile
 * error and not a silent mismatch (the build runs with -w).
 */
#ifndef PORT_INPUT_H
#define PORT_INPUT_H


#include <stdio.h>
#include <ultra64.h>

s32 portInputGyroLookDeltaDeg(s32 slot, f32 *dxdeg, f32 *dydeg, s32 *aimOnly);
s32 portInputSlotHasDirectAim(s32 slot);
void portInputGyroAimFed(s32 slot, s32 fed);
s32 portInputTouchLookDeltaDeg(s32 slot, f32 *dxdeg, f32 *dydeg);
void portInputWeaponFired(s32 slot, s32 feel);
const char *portInputDeviceBatteryText(s32 dev);
s32 portInputDeviceFeature(s32 dev, const char *name);
s32 portInputP1Device(void);
s32 portInputP1KbmMuted(void);
void portInputP1ClaimWindow(s32 open);
s32 portEscPressed(void);
s32 portEscPressedSlot(s32 slot);
s32 portInputConsoleScancode(void);
const char *portInputKbmSlotRecPath(s32 slot);
s32 portInputSlotHasKeyboard(s32 slot);
/* what local player `slot` plays on, for the icon beside a name (Murk 2026-12-13: "show KBM for all
 * keyboard and mouse input, show N64 if the user is using N64 controls, and show con for all Port
 * inputs"); 0 = nothing there */
#define PORT_DEV_KBM 1
#define PORT_DEV_CON 2
#define PORT_DEV_N64 3
s32 portInputSlotKind(s32 slot);
s32 portInputSlotHasMouse(s32 slot);
const _Bool *portInputKbmKeys(s32 slot);   /* SDL keyboard state; _Bool so no <stdbool.h> is forced on game code */
u32 portInputSlotMouseButtons(s32 slot);
void portInputInit(void);
void portInputListPadsAndExit(void);
void portInputCapturePadAndExit(const char *arg);
void portInputCalibratePadAndExit(const char *arg);
s32 portInputWindowFocused(void);
s32 portInputSetOption(const char *key, const char *value);
s32 portInputDeviceSlot(s32 dev);
s32 portInputDeviceCount(void);
const char *portInputDeviceLabel(s32 dev);
s32 portInputDeviceIsRaphnet(s32 dev);
s32 portInputPadIsN64(s32 slot);
s32 portInputStyleGet(s32 slot);
s32 portInputStyleRaw(s32 slot);
s32 portInputSecondPadIndex(s32 playernum, s32 fam);
const char *portInputStyleName(s32 code);
s32 portInputStyleCode(const char *name);
s32 portInputSlotDevice(s32 slot);
s32 portInputDeviceStyleGet(s32 dev);
void portInputDeviceStyleSet(s32 dev, s32 style);
s32 portInputDeviceModeIsN64(s32 dev);
s32 portInputDeviceModeRaw(s32 dev);
void portInputDeviceModeSet(s32 dev, s32 isN64);
s32 portInputDeviceBindText(s32 dev, const char *name, char *buf, s32 len);
s32 portInputPadCaptureHoldLong(void);
void portInputPadCaptureCancel(void);
s32 portInputPadSeedMap(s32 dev);
s32 portInputPadSeedForKey(const char *key);
s32 portInputLayoutCount(void);
const char *portInputLayoutName(s32 i);
s32 portInputLayoutIsUser(s32 i);
void portInputLayoutReconcileMode(s32 dev);
s32 portInputLayoutApply(s32 dev, s32 i);
s32 portInputLayoutFitsSlot(s32 slot, s32 i);
const char *portInputLayoutActive(s32 dev);
const char *portInputLayoutShown(s32 dev);
s32 portInputLayoutInUse(s32 dev);
const char *portInputKbmRecPath(void);
void portInputDevRecHeader(FILE *f, const char *id);
s32 portInputPadResetDefaults(s32 dev);
void portInputDevRecSaveP1(void);
s32 portInputLayoutSaveCurrent(s32 dev, const char *name);
s32 portInputLayoutDelete(s32 i);
s32 portInputPadCaptureBegin(s32 dev);
s32 portInputPadCaptureTick(void);
s32 portInputPadCaptureTake(char *out, s32 len);
s32 portInputP1ViewPad(void);
void portInputAssignCancel(void);
s32 portInputAssignActive(void);
s32 portInputAssignBegin(s32 slot);
s32 portInputAssignBeginEx(s32 slot, s32 excludeMask);
s32 portInputSlotAnyButtonDown(s32 slot);
s32 portInputAnyHeld(void);
s32 portInputAssignTick(void);
s32 portInputAssignTake(void);
s32 portInputPadBindSet(s32 dev, const char *name, const char *token);
s32 portInputDeviceIniKey(s32 dev, const char *name, char *buf, s32 len);
s32 portInputOptionGet(const char *key, s32 *out);
s32 portInputOptionSet(const char *key, s32 v);
s32 portInputPadDevice(s32 slot);
u32 portInputPadMask(void);
f32 portInputPadActionLevel(s32 slot, s32 act);
s32 portInputDigitalMove(s32 slot, s32 *dx, s32 *dy);
s32 portInputPadLookYP1(void);
s32 portInputPadDigMoveP1(s32 *dx, s32 *dy);
void portInputPollTick(void);
void portInputPadMerge(s32 idx, OSContPad *pad);
void portInputPadGadgetChord(s32 idx, OSContPad *pad);
s32 portInputPadTwinStickCapable(s32 idx);
s32 portInputPadTwinStick(s32 idx, s8 *x, s8 *y, s32 muteC, s32 lookOnPad1);
void portInputPadNeutral(s32 idx);
void portInputStickGate(OSContPad *pad, s32 slot);
void portInputMouseUpdate(void);
void portInputMouseTickConsume(void);
s32 portInputMouseMovedThisTick(void);
void portInputMouseWindowPos(s32 *x, s32 *y, s32 *moved);
void portInputMouseWarp(s32 x, s32 y);
void portInputMousePark(s32 x, s32 y, s32 axes);
void portInputSpecRead(u32 *pad, f32 axes[6], u32 *keys, f32 *mdx, f32 *mdy);
s32 portInputShowInput(void);
u32 portInputMouseButtons(void);
void portInputMouseLookDelta(s32 slot, f32 *dx, f32 *dy);
void portInputMouseLookDeltaDeg(s32 slot, f32 *dxdeg, f32 *dydeg);
s32 portInputMouseDirectMode(void);
f32 portInputMouseAimScale(void);
void portInputRumbleTestAndExit(const char *arg);
s32 portInputPakPresent(s32 slot);
void portInputRumble(s32 channel, s32 on);
s32 portInputPadTokenCode(const char *tok);
s32 portInputPadCodeDown(s32 slot, s32 code);


#endif /* PORT_INPUT_H */
