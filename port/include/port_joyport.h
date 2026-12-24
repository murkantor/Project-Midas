/**
 * port_joyport.h - the Port actions (reload, use, weapon step, ...) and twin stick.
 *
 * Every non-static function of port/src/joy_port.c. Include this instead of
 * writing an extern at the call site, so a signature change is a compile
 * error and not a silent mismatch (the build runs with -w).
 */
#ifndef PORT_JOYPORT_H
#define PORT_JOYPORT_H


#include <ultra64.h>

/* ---- the Port actions -------------------------------------------------------
 * One list for the three places that need it: the PORTACT_* enum, joy_port.c's
 * table (ini key, default keys, latched press or held level) and the pad map's
 * padN_<action> rows in the input layer (PM_PORT_FIRST + PORTACT_x).
 *   X(id, midas.ini key, default keys, 1 = latched press / 0 = held level)
 * APPEND ONLY: the launcher's BindDefs and saved pad maps index it by position,
 * and only the first 16 travel in a netplay usercmd. The notes on each action
 * are with the table in joy_port.c. */
#define PORT_ACTIONS(X) \
    X(RELOAD,            "reload",            "R",                 1) \
    X(USE,               "use",               "E",                 1) \
    X(WALK,              "walk",              "Left Shift",        0) \
    X(RUN,               "run",               "",                  0) \
    X(WALK_TOGGLE,       "walk_toggle",       "",                  1) \
    X(PREV_WEAPON,       "prev_weapon",       "Mouse Wheel Up",    1) \
    X(NEXT_WEAPON,       "next_weapon",       "Mouse Wheel Down",  1) \
    X(PREV_INV,          "prev_inventory",    "[",                 1) \
    X(NEXT_INV,          "next_inventory",    "Q",                 1) \
    X(CROUCH_TOGGLE,     "crouch_toggle",     "",                  1) \
    X(CROUCH_HOLD,       "crouch_hold",       "Left Ctrl",         0) \
    X(WATCH_PREV,        "watch_prev",        "Comma",             1) \
    X(WATCH_NEXT,        "watch_next",        ".",                 1) \
    X(WATCH_OBJECTIVES,  "watch_objectives",  "",                  1) \
    X(DETONATE,          "detonate",          "",                  1) \
    X(ZOOM_IN,           "zoom_in",           "",                  0) \
    X(ZOOM_OUT,          "zoom_out",          "",                  0) \
    X(MENU_ACCEPT,       "menu_accept",       "",                  1) \
    X(MENU_BACK,         "menu_back",         "",                  1) \
    X(MOUSE_UNLOCK,      "mouse_unlock",      "F1",                1) \
    X(CLASSIC_TOGGLE,    "classic_toggle",    "Tab",               1) \
    X(WATCH_UP,          "watch_up",          "Up",                1) \
    X(WATCH_DOWN,        "watch_down",        "Down",              1) \
    X(GYRO_RECENTER,     "gyro_recenter",     "",                  1) \
    X(SCREENSHOT,        "screenshot",        "F12",               1) \
    X(PAUSE,             "pause",             "",                  1) \
    X(CHAT,              "chat",              "T",                 1) \
    X(GYRO_HOLD,         "gyro_hold",         "",                  0)

enum
{
#define X(id, name, defkeys, oneshot) PORTACT_##id,
    PORT_ACTIONS(X)
#undef X
    PORTACT_COUNT
};

/* portJoyPortPadOptGet / Set: which of a player's own settings */
enum
{
    PORTJOY_PADOPT_ALWAYS_WALK = 0,
    PORTJOY_PADOPT_DETONATE    = 1,   /* use / reload detonates remote mines */
    PORTJOY_PADOPT_LOOK_UPDOWN = 2,
    PORTJOY_PADOPT_LOOK_AHEAD  = 3,
    PORTJOY_PADOPT_AUTO_AIM    = 4,
    PORTJOY_PADOPT_MINE_SWITCH = 5    /* last remote mine thrown: switch to the detonator on the next trigger press */
};

s32 portJoyPortBindCount(void);
const char *portJoyPortBindName(s32 i);
const char *portJoyPortBindDefault(s32 i);
s32 portJoyPortAlwaysWalk(void);
s32 portJoyPortSetOption(const char *key, const char *value);
s32 portJoyPortDetonateUseReload(void);
s32 portJoyPortMineSwitchOnTrigger(void);
s32 portMineSwitchOnTrigger(void);
s32 portJoyPortShootNextPrev(void);
s32 portJoyPortNoAimCrouch(void);
s32 portJoyPortCutsceneActions(void);
s32 portJoyPortShootChord(s32 held);
s32 portJoyPortPadOptGet(s32 pad, s32 which);
void portJoyPortPadOptSet(s32 pad, s32 which, s32 v);
s32 portJoyPortOptionGet(const char *key, s32 *out);
s32 portJoyPortOptionSet(const char *key, s32 v);
void portJoyPortPoll(const u8 *down);
void portJoyPortPollPad(s32 pad, const u8 *down);
void portJoyPortPadDown(s32 pad, s32 act);
void portJoyPortPollCommit(void);
u16 portJoyPortNetTake(u16 *pressed);
void portJoyPortNetInject(s32 slot, u16 down);
s32 portJoyPortWatchStep(void);
s32 portJoyPortWatchStepUpDown(void);
s32 portJoyPortGyroRecenterTake(s32 pad);
s32 portJoyPortPauseTake(s32 pad);
s32 portJoyPortChatTake(void);
s32 portJoyPortScreenshotTake(s32 pad);
void portJoyPortWatchHeldUpDown(s32 *up, s32 *down);
f32 portJoyPortLevel(s32 act);
s32 portJoyPortActMouseUnlock(void);
s32 portJoyPortActClassicToggle(void);
s32 portJoyPortActChat(void);
s32 portJoyPortClassicTogglePressed(s32 pad);
s32 portJoyPortActZoomIn(void);
s32 portJoyPortActZoomOut(void);
s32 portJoyPortWalkActive(void);
s32 portJoyPortWeaponStep(void);
s32 portJoyPortUseTap(void);
s32 portJoyPortDetonate(s32 minesInHand);
s32 portJoyPortUseMenuPressed(s32 pad);
s32 portJoyPortUseHeld(s32 pad);
s32 portJoyPortBackMenuPressed(s32 pad);
s32 portJoyPortMenuBackPressed(s32 pad);
s32 portJoyPortSkipPressed(s32 pad);
s32 portJoyPortWatchObjectivesPressed(s32 pad);
s32 portJoyPortUseNoReload(void);
s32 portJoyPortCrouchStep(void);
s32 portJoyPortCrouchRelease(void);
s32 portJoyPortInvScrollItem(s32 id);
const char *portJoyPortGadgetHudName(void);
void portJoyPortPlayerTick(void);
s32 portJoyTwinStickCapable(s32 pad);
s32 portJoyTwinStickRead(s32 pad, s8 *x, s8 *y, s32 muteC, s32 lookOnPad1);
s32 portJoyTwinStickAutoStyle(void);


#endif /* PORT_JOYPORT_H */
