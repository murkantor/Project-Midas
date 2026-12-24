/* Temporary: stand-ins for features the next commits of this series add. They do nothing, so that
 * every commit links and runs. The commit that adds a feature takes its stand-ins out. */
#include "input_internal.h"

/* port/src/input_devrec.c */
const char * inputDevRecPath(const char *id) { return (void *) ""; }
const char * portInputKbmRecPath(void) { return (void *) ""; }
int inputDevRecWritable(void) { return 0; }
s32 portInputLayoutDelete(s32 i) { return 0; }
s32 portInputLayoutSaveCurrent(s32 dev, const char *name) { return 0; }
s32 portInputPadResetDefaults(s32 dev) { return 0; }
void inputDevRecEnsureDir(void) { }
void inputP1DeviceSettingsCheck(void) { }
void portInputDevRecHeader(FILE *f, const char *id) { }
void portInputDevRecSaveP1(void) { }

/* port/src/input_gyro.c */
int inputGyroOptionInt(int slot, const char *sub, s32 *get, const s32 *set) { return 0; }
int inputGyroSetOption(int slot, const char *sub, const char *value) { return 0; }
s32 portInputGyroLookDeltaDeg(s32 slot, f32 *dxdeg, f32 *dydeg, s32 *aimOnly) { return 0; }
s32 portInputSlotHasDirectAim(s32 slot) { return 0; }
void inputGyroApply(int slot) { }
void inputGyroClose(int slot) { }
void inputGyroHoldPoll(int idx) { }
void inputGyroSample(const SDL_GamepadSensorEvent *ev) { }
void inputGyroTickConsume(void) { }
void portInputGyroAimFed(s32 slot, s32 fed) { }

/* port/src/input_padfx.c */
SDL_AtomicInt s_PadBattDirty[INPUT_MAX_PADS];
Uint64 s_PadTrigRumbleEnd[INPUT_MAX_PADS];
int   s_PadBattState[INPUT_MAX_PADS];
int   s_PadBattWarned[INPUT_MAX_PADS];
int   s_PadRumblePct[INPUT_MAX_PADS];
int   s_TouchOwnsCursor;
int inputPadFxOptionInt(int slot, const char *sub, s32 *get, const s32 *set) { return 0; }
int inputPadFxSetOption(int slot, const char *sub, const char *value) { return 0; }
int inputPadHasTrigRumble(int slot) { return 0; }
int s_TouchCursorOsX, s_TouchCursorOsY;
int s_TouchCursorOsX, s_TouchCursorOsY;
s32 portInputTouchLookDeltaDeg(s32 slot, f32 *dxdeg, f32 *dydeg) { return 0; }
void inputPadFxAtExit(void) { }
void inputPadFxClose(int slot) { }
void inputPadFxOpen(int slot) { }
void inputTouchClear(int slot) { }
void inputTouchCursorPoll(int *vx, int *vy, int *moved) { }
void inputTouchEvent(const SDL_GamepadTouchpadEvent *ev) { }
void inputTouchTickConsume(void) { }
void portInputWeaponFired(s32 slot, s32 feel) { }
