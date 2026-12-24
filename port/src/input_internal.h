/**
 * input_internal.h - what the files of the SDL input layer share with each other
 * (input_pc.c and the input_*.c split out of it). Nothing outside those files
 * includes this; the public API is port_input.h.
 */
#ifndef INPUT_INTERNAL_H
#define INPUT_INTERNAL_H

#include <stdio.h>
#include "port_util.h"
#include <stdlib.h>
#include <stdbool.h>
#include <ultra64.h>
#include "port_input.h"
#include "port_joyport.h"

#include <SDL3/SDL.h>
/* SDL3's SDL_memset / SDL_memmove are the libc calls, which the port's stub
 * <string.h> does not declare (as video.c) */
extern void *memset(void *, int, size_t);
extern void *memmove(void *, const void *, size_t);
#include "port_console.h" /* the tilde console: fixed keys feed it below */
#include "port_specinput.h" /* a seatless machine's raw devices (portInputSpecRead) */

/* ---- constants and types ------------------------------------------------------ */

#define INPUT_MAX_PADS 4

/* port/fast3d (gfx_sdl3.cpp): the game's windows. gfx_sdl_get_window() is the
 * main window itself, NOT SDL_GL_GetCurrentWindow(): that answers for the
 * calling thread's GL context, which is NULL here in render-thread mode. */
extern SDL_Window *gfx_sdl_get_window(void);
extern int gfx_player_windows_active(void);                /* the secondary (Player) windows exist */
extern int gfx_player_windows_focused(void);               /* any of the game's windows has focus */
extern int gfx_player_window_owns_id(uint32_t window_id);
extern void *gfx_player_window_handle(int player);
extern s32 portGameplayHasPointer(void);                   /* bondview2.c */

/* ---- the N64 stick, and where an SDL axis counts as pressed --------------- */
#define N64_STICK_REACH     85      /* a real stick's reach on a cardinal */
#define N64_STICK_DIAG_SUM  130     /* |x| + |y| on the octagon's diagonal faces (65 + 65) */
#define INPUT_AXIS_PRESS    0x4000  /* a stick axis read as a button (C buttons, digital binds) */
#define INPUT_TRIGGER_REST  24000   /* an axis resting beyond this is a trigger, not a stick */

/* Per-slot custom controller map (midas.ini padN_<control>=<token>, from the
 * launcher rebind UI): bN = button, aN+/aN- = axis direction, hNu/d/l/r = hat.
 * Any entry makes the device open raw and the custom map replace the built-in
 * layout wholesale. */
enum
{
    PM_A, PM_B, PM_Z, PM_START, PM_L, PM_R,
    PM_CUP, PM_CDOWN, PM_CLEFT, PM_CRIGHT,
    PM_DUP, PM_DDOWN, PM_DLEFT, PM_DRIGHT,
    PM_STICK_X, PM_STICK_Y,   /* the MOVE stick (launcher label) */
    PM_LOOK_X, PM_LOOK_Y,     /* TWIN STICK: the LOOK stick = the 2.x second pad (default: right stick) */
    /* DIGITAL movement: a button / hat / axis direction that drives the Move or
     * Look vector at full deflection (+/-85), like the keyboard's
     * analog_up/down/left/right. Unbound by default. */
    PM_MOVE_UP, PM_MOVE_DOWN, PM_MOVE_LEFT, PM_MOVE_RIGHT,
    PM_LOOK_UP, PM_LOOK_DOWN, PM_LOOK_LEFT, PM_LOOK_RIGHT,
    /* Port suite actions on this controller: PM_PORT_FIRST + PORTACT_x, one row
     * per action of PORT_ACTIONS (port_joyport.h). Unbound by default, evaluated
     * like buttons. mouse_unlock is never bound on a pad but keeps its row so
     * the order holds; classic_toggle is bindable on a pad as Tab is on the
     * keyboard; a pad's D-pad or Move already steps the watch lists, so
     * watch_up / watch_down ship unbound, like gyro_recenter, screenshot,
     * pause and chat. */
    PM_PORT_FIRST,
    PM_PORT_LAST = PM_PORT_FIRST + PORTACT_COUNT - 1,
    PM_COUNT
};
#define PM_PORT_COUNT (PM_PORT_LAST - PM_PORT_FIRST + 1)
#define PM_UNBOUND_FIRST PM_MOVE_UP /* first entry with no built-in default */
typedef struct
{
    char kind;  /* 0 = unset, 'b' button, 'a' axis, 'h' hat */
    s16 idx;
    s16 dir;    /* axis: +1/-1; hat: SDL_HAT_* mask */
} PadMapEntry;
/* ALTERNATE inputs per control: padN_<control>=tok1,tok2[,tok3,tok4]; the first
 * token is s_PadMap (sticks/look use only it), the rest live here and OR into
 * the digital rows (N64 buttons, digital movement, Port actions). */
#define PM_MAX_ALT 3
/* what the button is called on the pad in your hands: ONE table, defined far
 * below next to the bind list that displays it, used by the launcher probe
 * up here as well - see the block comment on inputPadStyle */
enum { PADSTYLE_XBOX, PADSTYLE_PS, PADSTYLE_NINTENDO };

/* Per-slot stick mode (midas.ini padN_stickmode):
 *   scaled     (default) deadzone-rescale to 85 cardinal - generic pads
 *   raw        1:1 passthrough, axis/256 - raphnet-class N64 adapters report
 *              the real stick in N64 units; no deadzone, diagonals stay true
 *   calibrated the 8-point octagon wizard map (needs padN_calib) */
/* Stick mode is derived from the device, not user-selectable: raphnet-class
 * adapters (VID 0x289B) report true N64 units and run raw 1:1, other pads run
 * scaled, and calibration data selects calibrated. The raw paths clamp so no
 * device can wrap the s8. */
enum { STICKMODE_SCALED, STICKMODE_RAW, STICKMODE_CALIBRATED };

/* ---- state -------------------------------------------------------------- */

/* raphnet.c: the adapter's vendor-HID RAW path (true N64 poll data,
 * bypassing the OS joystick stack + its calibration entirely) */
extern s32 portRaphnetAvailable(void);
extern const char *portRaphnetName(void);
extern s32 portRaphnetPoll(s32 chan, u16 *btn, s8 *x, s8 *y);
extern s32 portRaphnetPeek(s32 chan);   /* the same answer without making the channel hot */
extern void portRaphnetProbeMode(void); /* a launcher probe: never suspend/resume the adapter */

#define INPUT_MAX_DEVICES 32

/* One pad's SDL binding table, indexed by OUTPUT button / axis the way SDL2's
 * SDL_GameControllerGetBindForButton/ForAxis answered (the first binding for an
 * output wins, as there). Half-axis detail ("+righty:b7") stays with
 * inputAxisToken, which reads the mapping string. */
typedef struct
{
    SDL_GamepadBindingType bindType;
    union
    {
        int button;
        int axis;
        struct { int hat; int hat_mask; } hat;
    } value;
} PadBind;

#ifdef _WIN32
/* kernel32 without <windows.h> (its BOOL/u8-class names collide with
 * ultra64.h here). GetModuleHandle loads nothing - a presence test. */
__declspec(dllimport) void *__stdcall GetModuleHandleA(const char *name);
#endif

/* ---- gamecontrollerdefault.txt ------------------------------------------ */
/*
 * gamecontrollerdefault.txt (next to ge.exe) holds every shipped layout so
 * users can add and share their own, one per line:
 *     Name | match terms | key=value; key=value; ...
 * Match terms (comma separated, all must hold): type=xbox|ps|switch|any,
 * name=<exact SDL name>, name~<substring>, noxy (no X/Y buttons). The FIRST
 * layout that matches seeds a new pad (inputOpenController) and is what "ge:
 * padmap" prints; the launcher lists them all. Values are SDL control names (a,
 * leftshoulder, leftx+, righttrigger ...) resolved through THIS pad's mapping,
 * or raw tokens (b8, a4+, h0u); "x,y" = one action on several inputs; unlisted
 * keys are unbound.
 */
#define LAYOUT_MAX 48
/* saved layouts load first, so they must not fill the whole list and push
 * out the shipped presets: they keep LAYOUT_MAX - LAYOUT_USER_MAX for the presets. */
#define LAYOUT_USER_MAX 32
/* the save writes a control's primary plus three alternates by SDL name, up
 * to val[96] - a smaller buffer cuts the fourth item, or "b12" to "b1" */
#define LAYOUT_VAL 96
typedef struct
{
    char name[64];
    char mtype[8];      /* "" / xbox / ps / switch / any */
    char mname[64];     /* exact SDL name, "" = don't care */
    char msub[64];      /* substring of the name, "" = don't care */
    int  noxy;
    /* This pad is an N64 controller or derivative (match term "n64"), declared
     * in the layout file so new derivatives need no rebuild. It decides whether
     * N64 control styles and bindings are offered
     * (docs/port/port-inputs-vs-n64-inputs.md). */
    int  isN64;
    char val[PM_COUNT][LAYOUT_VAL];
} PadLayout;

/* midas.ini spelling for padN_style: index 0 = 1.1 Honey ... 7 = 2.4 Goodhead.
 *
 * 8..11 = "2.1p2" .. "2.4p2": this pad is CONTROLLER 2 of a two-controller
 * style. The console reads the second pad from a fixed port; here a P2 slot can
 * be any slot, and portInputSecondPadIndex hands it to the player whose pad is
 * on the P1 side of the same style. A P2 slot reads as auto in
 * cur_player_get_control_type: it is not a player. */
#define PAD_STYLE_COUNT 12
#define PAD_STYLE_P2_FIRST 8
#define LAYOUT_USER_FILE "gamecontrolleruser.txt"

/* declared here, not included: sys/stat.h drags the C library's string.h in
 * over the port's own (include/string.h) and the build stops */
#ifdef _WIN32
extern int _mkdir(const char *path);
#else
extern int mkdir(const char *path, unsigned int mode);
#endif

/* ---- state: input_pc.c -------------------------------------------------------- */
extern int s_OptMouse;
extern const int s_OptMouseMode;
extern float s_OptMouseSensX;
extern float s_OptMouseSensY;
extern float s_OptMouseSensAim;
extern int s_OptMouseAccel;
extern int s_OptDeadzone;
extern int s_OptDeadzoneLook;
extern int s_OptDeadzoneOuter;
extern int s_OptTrigThreshold;
extern float s_OptStickScale;
extern int s_OptPads;
extern int s_OptRumble;
extern int s_OptShowInput;
extern int s_OptBgInput;
extern int s_OptSmartLock;
extern int s_OptN64Notice;
extern int s_OptP1Hybrid;
extern int s_OptP1View;
extern int s_OptP1ViewKbm;
extern char s_P1SettingsFor[48];
extern int s_OptDInput;
extern int s_PadRumbleOn[INPUT_MAX_PADS];
extern int s_PadSwapOpt[INPUT_MAX_PADS];
extern int s_PadGadgetSwitch[INPUT_MAX_PADS];
extern int s_PadLrClassic[INPUT_MAX_PADS];
extern int s_OptRawInput;
extern char s_OptPadAssign[INPUT_MAX_PADS][48];
extern char s_PadLayoutWant[INPUT_MAX_PADS][64];
extern int s_PadLayoutUser[INPUT_MAX_PADS];
extern const char *sPadMapNames[PM_COUNT];
extern const char *const sPadRawFallback[PM_UNBOUND_FIRST];
extern PadMapEntry s_PadMap[INPUT_MAX_PADS][PM_COUNT];
extern int s_PadMapCustom[INPUT_MAX_PADS];
extern int s_PadSdl3Labels[INPUT_MAX_PADS];
extern PadMapEntry s_PadMapAlt[INPUT_MAX_PADS][PM_COUNT][PM_MAX_ALT];
extern s16 s_PadAxisRest[INPUT_MAX_PADS][32];
extern u32 s_PadAxisRestSeen[INPUT_MAX_PADS];
extern int s_PadMapSeeded[INPUT_MAX_PADS];
extern s16 s_PadCalib[INPUT_MAX_PADS][8][2];
extern int s_PadCalibSet[INPUT_MAX_PADS];
extern int s_PadStickMode[INPUT_MAX_PADS];
extern SDL_Gamepad *s_Pads[INPUT_MAX_PADS];
extern SDL_Joystick *s_Joys[INPUT_MAX_PADS];
extern int s_PadRaphnet[INPUT_MAX_PADS];
extern int s_PadHasRumble[INPUT_MAX_PADS];
extern SDL_JoystickID s_PadInstance[INPUT_MAX_PADS];
extern bool s_InputInitDone;
extern int s_MouseLocked;
extern int s_MouseFreed;
extern int s_ClickIsTouch;
extern SDL_AtomicInt s_WindowFocused;
extern SDL_AtomicInt s_RumbleHushPending;
extern SDL_AtomicInt s_FocusLostPending;
extern int s_WarpPending;
extern int s_WarpFromX, s_WarpFromY, s_WarpToX, s_WarpToY;
extern int s_FreeDelta;
extern int s_FreeLastX, s_FreeLastY, s_FreeLastValid;
extern int s_MouseDX, s_MouseDY;
extern int s_MouseAccDX, s_MouseAccDY;
extern u32 s_MouseButtons;
extern int s_MouseVX, s_MouseVY;
extern int s_MouseMoved;
extern int s_MouseMovedAcc;
extern int s_MouseMovedTick;
extern int s_PollX, s_PollY, s_PollPrevX, s_PollPrevY, s_PollValid;
extern int s_OptHidapi;
extern int s_OptHidapiSteam;
extern int s_OptWgi;
extern int s_OptWgiExplicit;
extern int s_OptXInput;
extern int s_PadNameN64[INPUT_MAX_PADS];

/* ---- state: input_gyro.c ------------------------------------------------------ */
extern int s_GyroHoldDown[INPUT_MAX_PADS];

/* ---- state: input_padfx.c ----------------------------------------------------- */
extern int s_PadRumblePct[INPUT_MAX_PADS];
extern SDL_AtomicInt s_PadBattDirty[INPUT_MAX_PADS];
extern int s_PadBattState[INPUT_MAX_PADS];
extern int s_PadBattPct[INPUT_MAX_PADS];
extern int s_PadBattWarned[INPUT_MAX_PADS];
extern int s_TouchOwnsCursor;
extern int s_TouchCursorOsX, s_TouchCursorOsY;

/* ---- state: input_assign.c ---------------------------------------------------- */
extern unsigned s_RaphnetRecheckAt;
extern int s_RaphnetOpenTries;

/* ---- state: input_kbm.c ------------------------------------------------------- */
extern SDL_Scancode s_ConsoleKeySc;
extern int s_KbdCount;
extern int s_KbdStamped;
extern int s_MouseCount;
extern int s_SlotWantMouse[INPUT_MAX_PADS];
extern int s_SlotMouseDX[INPUT_MAX_PADS], s_SlotMouseDY[INPUT_MAX_PADS];
extern SDL_AtomicInt s_KbmPressKbd;
extern SDL_AtomicInt s_KbmLastKbd;
extern SDL_AtomicInt s_KbmReleaseKbd;
extern SDL_AtomicInt s_KbmArmMs;
extern SDL_AtomicInt s_KbmMovedMouse;
extern SDL_AtomicInt s_KbmWantClick;

/* ---- state: input_layouts.c --------------------------------------------------- */
extern PadLayout s_Layouts[LAYOUT_MAX];
extern int s_PadIsN64[INPUT_MAX_PADS];
extern int s_PadInputMode[INPUT_MAX_PADS];
extern int s_PadStyle[INPUT_MAX_PADS];
extern int s_RaphnetStyle[2];
extern const char *const sPadStyleNames[PAD_STYLE_COUNT];
extern int s_LayoutCount;
extern int s_LayoutIsUser[LAYOUT_MAX];

/* ---- state: input_rebind.c ---------------------------------------------------- */
struct PadCapHold { int slot; PadMapEntry entry; };   /* see s_PadCapHold, input_rebind.c */
extern struct PadCapHold s_PadCapHold;

/* ---- functions: input_pc.c ---------------------------------------------------- */
void inputSwapLog(int slot);
int inputEntryDown(SDL_Joystick *joy, int idx, const PadMapEntry *e);
void inputSetMapList(int slot, int i, const char *value, int markCustom);
int inputControlDown(SDL_Joystick *joy, int idx, int i);
int inputParseMapToken(const char *v, PadMapEntry *e);
int inputJoyList(SDL_JoystickID *ids, int max);
int inputJoyCount(void);
SDL_JoystickID inputJoyIDAt(int idx);
PadBind inputPadBindButton(SDL_Gamepad *gc, SDL_GamepadButton b);
PadBind inputPadBindAxis(SDL_Gamepad *gc, SDL_GamepadAxis a);
int inputSlotBusy(int slot);
int inputAxisTriggerByMapping(int idx, int axis);
int inputDeviceIsRaphnetClass(SDL_JoystickID id);
void inputDeriveStickMode(int slot, int raphnetClass);
int inputSlotForInstance(SDL_JoystickID id);
int inputAllowAnyPad(void);
int inputDeviceIsGameInput(SDL_JoystickID id);
void inputCloseController(int cidx);
void inputOpenDevice(int slot, SDL_JoystickID id);
void inputBackendHints(void);
int inputLoadMappingDb(void);

/* ---- functions: input_gyro.c -------------------------------------------------- */
void inputGyroApply(int slot);
void inputGyroClose(int slot);
void inputGyroSample(const SDL_GamepadSensorEvent *ev);
void inputGyroHoldPoll(int idx);
void inputGyroTickConsume(void);
void inputScreenshotPollTick(void);
void inputGyroPollTick(void);
int inputGyroOptionInt(int slot, const char *sub, s32 *get, const s32 *set);
int inputGyroSetOption(int slot, const char *sub, const char *value);
void inputGyroOptionText(int slot, const char *sub, char *buf, int n);

/* ---- functions: input_padfx.c ------------------------------------------------- */
void inputTouchClear(int slot);
void inputPadFxPollTick(void);
void inputPadFxOpen(int slot);
void inputPadFxClose(int slot);
void inputPadFxAtExit(void);
void inputTouchEvent(const SDL_GamepadTouchpadEvent *ev);
void inputTouchTickConsume(void);
void inputTouchCursorPoll(int *vx, int *vy, int *moved);
int inputPadFxSetOption(int slot, const char *sub, const char *value);
int inputPadFxOptionText(int slot, const char *sub, char *buf, int n);
int inputPadFxOptionInt(int slot, const char *sub, s32 *get, const s32 *set);

/* ---- functions: input_assign.c ------------------------------------------------ */
int inputPinIsAuto(int slot);
void inputP1ClaimPoll(int slot);
void inputAssignSlotsEx(int full);
void inputLogSlots(const char *why);
void inputPadBlankBegin(int idx);
int inputPadBlankHeld(int idx);

/* ---- functions: input_kbm.c --------------------------------------------------- */
s32 inputGrabTogglePressed(void);
int inputKbdIndex(SDL_KeyboardID id);
int inputMouseIndex(SDL_MouseID id);
int inputKbmMouseSplit(void);
#ifdef _WIN32
void inputKbmRawKeyboardHint(int picking);
void inputKbmRawKeyboardApply(void);
#else
#define inputKbmRawKeyboardHint(picking) ((void) (picking))
#define inputKbmRawKeyboardApply() ((void) 0)
#endif
const char *inputKbdName(SDL_KeyboardID id);
void inputKbmRelease(int slot, const char *why);
void inputKbmInit(void);
void inputKbmAssignKeyboard(int slot, SDL_KeyboardID id);
void inputKbmMouseMoved(SDL_MouseID id);
void inputSetRelativeMouseAll(int on);
void inputKbmMouseWaitCapture(int on);
void inputKbmCaptureReleased(void);
int inputKbmWantsMouse(void);
void inputKbmReleaseAll(const char *why);
void inputKbmWantMouseClear(void);
u32 inputKbmUnownedMouseButtons(void);
void inputKbmMousePoll(int locked, float *ux, float *uy);
void inputKbmTickConsume(void);
int inputKbmOtherSlotWantsPointer(void);
void inputDeferDrain(void);
bool inputEventWatch(void *userdata, SDL_Event *event);

/* ---- functions: input_layouts.c ----------------------------------------------- */
void inputBindToken(char *out, size_t outn, PadBind b, int axisdir);
void inputAxisToken(SDL_Gamepad *c, SDL_GamepadAxis a, int dir, char *out, size_t outn);
int inputAxisInverted(SDL_Gamepad *c, SDL_GamepadAxis a);
int inputIsN64Pad(SDL_Gamepad *c);
int inputPadFlipsLabels(SDL_Gamepad *c);
int inputPadLabelSwapEntry(SDL_Gamepad *c, PadMapEntry *e);
int inputPadLabelSwapList(SDL_Gamepad *c, char *list, size_t n);
int *inputStyleCell(int slot);
char *inputTrim(char *s);
const char *inputSwitchLabelToken(SDL_Gamepad *c, const char *nm);
const char *inputDefaultTokensForSlot(int slot, SDL_Gamepad *c, char tok[][16]);
const char *inputDefaultTokens(SDL_Gamepad *c, char tok[][16]);
void inputLayoutTagSlot(int slot);

/* ---- functions: input_tools.c ------------------------------------------------- */
void inputPrintPadNames(int jidx, SDL_JoystickID id);
void inputPrintPadSdl(int jidx, SDL_JoystickID id);
void inputPrintDefaultMap(int jidx, SDL_JoystickID id);

/* ---- functions: input_names.c ------------------------------------------------- */
void inputSlotStyleSet(int slot, int style);
void inputMapTokenText(const PadMapEntry *e, char *buf, int len);
int inputPadStyle(SDL_Gamepad *gc);
const char *inputPadButtonName(int style, SDL_GamepadButton b);
const char *inputPadAxisName(int style, SDL_GamepadAxis a, int dir);
int inputMapEntrySdlName(int slot, const PadMapEntry *e, char *buf, int len);
int inputDigitalRowStick(const char *name, int *stickPm, int *flip);
int inputPmIndex(const char *name);
void inputAxisTokenFlip(char *tok);
int inputRawFallbackLacks(int slot, SDL_Joystick *joy, int i);

/* ---- functions: input_rebind.c ------------------------------------------------ */
int inputPadCaptureBlanks(int slot);
void inputPadWriteVals(int slot, const char *const *in);
void inputPadLabelsMigrate(int slot);
void inputPadWriteAll(int slot, char tok[][16]);
void inputRawFallbackTokens(int slot, char tok[][16]);
SDL_Joystick *inputSlotJoystick(int slot);
int inputCapIsControl(int slot, int pm, const PadMapEntry *e);
s32 inputPadBindSetOne(s32 dev, const char *name, const char *token);
void inputPadBindHarness(void);
void inputPadLayoutHarness(void);

/* ---- functions: input_devrec.c ------------------------------------------------ */
int inputDevRecWritable(void);
const char *inputDevRecPath(const char *id);
void inputDevRecEnsureDir(void);
void inputP1DeviceSettingsCheck(void);

#endif /* INPUT_INTERNAL_H */
