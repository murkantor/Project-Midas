/**
 * SDL2 game controller + mouse backend (GE_VIDEO builds only), modeled on PD's port/src/input.c.
 *
 *  - Pads: up to four SDL game controllers map 1:1 onto N64 pad slots 0-3, with hotplug via an
 *    SDL event watch. Slot 0 also merges the keyboard pad video.c builds (buttons OR together;
 *    the controller stick wins when deflected).
 *  - Twin stick: in a 2.x control style, the game's "second controller" read (bondview2.c) comes
 *    from the same pad's right stick via joy_port.c portJoyTwinStickRead, with LT as that pad's Z.
 *    Pads without a right stick fall back to the real second-pad read. While the game uses the
 *    stick as analog, right-stick C emulation is muted (s_PadRightCMute, self-expiring).
 *  - Swap sticks (padN_swap_sticks, per pad, default off): Move and Look sticks trade places at
 *    the axis read, so Move/Look rows, raw/calibrated modes and C emulation all follow together.
 *  - Built-in layout (seeded per device from its SDL bindings, inputDefaultTokens): left stick
 *    move, right stick look, D-pad digital move, RT fire, LT aim, A use/confirm, X reload,
 *    Y/B prev/next gadget, LB/RB prev/next weapon and watch page, LS+RS click crouch toggle,
 *    Start pause. N64 A/B, C buttons and N64 D-pad are unbound (rebindable in the launcher).
 *    The fixed-map code path only serves pads whose SDL bindings failed to seed.
 *  - Analog: deadzone-rescaled (PD inputAxisScale), then scaled to the N64's +/-80 range, NOT
 *    PD's +/-127, because GE tuning constants (e.g. /70 saturation) assume real stick reach.
 *  - Mouse: relative-mode look; click to capture, Escape to release. Deltas are handed to
 *    bondviewProcessInput through portInputMouseLookDelta() with PD's scaling
 *    (sens * raw/3.5 * 0.022). Mouse buttons are bindable from midas.ini ("Mouse Left" etc).
 *  - Split screen: slots 1-3 can own a keyboard and a mouse of their own (SDL3 per-device
 *    events; the MULTIPLE KEYBOARDS AND MICE block), assigned with the Input Device row.
 *  - Rumble: motor_stub.c routes osMotorStart/Stop here; fires on any pad that supports it.
 *
 * Settings arrive via portInputSetOption() from video.c's midas.ini parser.
 */
#include "input_internal.h"

static int inputAxisTriggerHalf(int idx, int axis);
static void inputRumbleHushTick(void);

/* an SDL axis value (+/-32768, already dead-zoned) in N64 stick units */
static s32 inputStickN64(s32 v)
{
    return v * N64_STICK_REACH / 32768;
}

/* ---- settings (midas.ini via portInputSetOption) --------------------------- */

int   s_OptMouse = 1;            /* mouse look master switch */
/* mouse_mode is retired: mouse deltas always move the camera angle directly
 * (like the 1964 GEPD injector) instead of feeding the engine's smoothed turn
 * rate. The key is read and ignored; the old rate path stays behind this
 * constant for manual A/B tests. */
const int s_OptMouseMode = 1;
float s_OptMouseSensX = 2.5f;
float s_OptMouseSensY = 2.5f;
/* Separate sensitivity for the aim-mode crosshair, since dragging a cursor
 * across a fixed screen box wants a different speed than free-look camera
 * rotation. 1.0 = reference rate (full deflection in ~376 counts at
 * mouse_sens_x 2.5); higher is faster. */
float s_OptMouseSensAim = 1.0f;
/* [input] mouse_accel: 0 off (default), 1 low, 2 medium, 3 high - a faster
 * swipe turns further than its counts alone (Murk 2026-11-01) */
int   s_OptMouseAccel = 0;
/* right_stick_c and twin_stick are no longer options: the layout decides
 * whether a mapped pad's right stick is C or Look, and the raw fallback always
 * uses it as C. Both ini keys are still accepted and ignored so older midas.ini
 * files don't log errors. */
int   s_OptDeadzone = 3277;      /* of 32768, 10%: the Move stick ([input] deadzone) */
int   s_OptDeadzoneLook = 3277;  /* of 32768, 10%: the Look stick ([input] deadzone_look) */
/* [input] deadzone_outer, of 32768: the Move stick's last stretch counts as
 * full, so a worn or third-party stick still reaches full walk and strafe
 * speed (Murk 2026-11-01). 6% default; 0 = the old mapping. */
int   s_OptDeadzoneOuter = 1966;
int   s_OptTrigThreshold = 3276; /* trigger "pressed" point: 10% of the pull
                                         * in the menu's own units
                                         * (10 * 32767 / 100, port_options.c PCT) */
float s_OptStickScale = 1.0f;    /* extra stick sensitivity */
int   s_OptPads = 4;             /* N64 pads reported connected */
int   s_OptRumble = 1;
int   s_OptShowInput = 0;        /* on-screen stick X/Y readout */
int   s_OptBgInput = 0;          /* [input] background_input: pads keep working while the
                                         * window is unfocused; keyboard and mouse do not */
int   s_OptN64Notice = 0;        /* [input] n64_bind_notice: the N64 Binding notice was read (menu_sheet.c), never shown again */
int   s_OptSmartLock = 1;        /* [input] smart_mouse_lock: capture the pointer exactly
                                         * while gameplay owns it, instead of click-to-capture */
/* [input] p1_hybrid (default on): player 1 takes keyboard, mouse and pad
 * together, e.g. aim with the mouse and move with a pad. Off stops
 * keyboard/mouse driving player 1 while a pad owns it during gameplay only;
 * menus always take the keyboard so you can get back. */
int   s_OptP1Hybrid = 1;
/* [input] p1_view: which device player 1's settings page shows and binds (0 =
 * mouse and keyboard, 1 = the pad in slot 0), set by pressing a key or button
 * on the page's "input device" row; with p1_hybrid both still drive player 1. */
int   s_OptP1View = 0;
int   s_OptP1ViewKbm = 0;      /* p1_view says "kbm": mouse and keyboard were picked, not just the default */
/* [input] p1_settings_for: whose Devices/ record the pad1_* keys currently
 * belong to ("kbm", a GUID or raphnet<chan>; "" = unknown). It never decides
 * who sits in slot 0, only where settings get saved (see the PER-DEVICE
 * SETTINGS block). */
char  s_P1SettingsFor[48];
int   s_OptDInput = 0;          /* dinput=1 re-enables SDL's DirectInput
                                         * backend (deadlocks under Steam) */
int   s_PadRumbleOn[INPUT_MAX_PADS] = { 1, 1, 1, 1 }; /* padN_rumble:
                                         * per-player "rumble pak inserted" */
int   s_PadSwapOpt[INPUT_MAX_PADS];  /* padN_swap_sticks: this pad's Move and
                                             * Look sticks trade places (default off) */
/* GADGET SWITCH (padN_gadget_switch=1): a real N64 pad has no spare button for
 * "next gadget", so Z pressed while B is held becomes next_inventory and is
 * masked out of the pad word until released (applied in portInputPadGadgetChord
 * for every backend). */
int   s_PadGadgetSwitch[INPUT_MAX_PADS];
/* L+R CLASSIC MODE (padN_lr_classic=1, off by default since R is aim): holding
 * L and R together on an N64-mode pad for PADCHORD_LR_MS raises that slot's
 * classic_toggle action once per hold (portInputPadGadgetChord). */
int   s_PadLrClassic[INPUT_MAX_PADS];
static Uint32 s_PadLrSince[INPUT_MAX_PADS];   /* SDL ticks both went down, 0 = not both */
static int   s_PadLrFired[INPUT_MAX_PADS];    /* this hold already toggled */
#define PADCHORD_LR_MS 500
/* Hotplug diagnostics: every hotplug event logs a slot table (inputLogSlots)
 * and each poll checks for a handle SDL detached without a REMOVED event
 * (s_PadZombieLogged); [input] rawinput=0 (or GE_RAWINPUT=0) leaves Xbox pads
 * to XInput/WGI. */
int   s_OptRawInput = 1;
static int   s_PadZombieLogged[INPUT_MAX_PADS];
static u16   s_ChordPrevBtn[INPUT_MAX_PADS];
static int   s_ChordZMasked[INPUT_MAX_PADS];

/* Per-slot device assignment (midas.ini pad1..pad4): "auto"/"" = connect order,
 * "none" = keep the slot free, else an SDL joystick GUID with optional "#n"
 * picking the n-th identical device; GUIDs are stable per model+connection, so
 * assignments survive replugs. */
char s_OptPadAssign[INPUT_MAX_PADS][48];
/* midas.ini padN_layout=<name>: which layout this slot uses, preferred over "first
 * matching layout" once a controller has several (e.g. Standard and Pro). Empty
 * = no pick yet, so first-match decides (Pro, as the shipped file lists it
 * first). */
char s_PadLayoutWant[INPUT_MAX_PADS][64];
/* midas.ini padN_layout_user: 1 = the name is the player's own saved layout, 0 = a
 * shipped one, -1 = not recorded (older ini). Needed because a user layout can
 * share a shipped layout's name, and the name alone used to resolve to the
 * wrong copy. */
int  s_PadLayoutUser[INPUT_MAX_PADS] = { -1, -1, -1, -1 };
const char *sPadMapNames[PM_COUNT] =
{
    "a", "b", "z", "start", "l", "r",
    "c_up", "c_down", "c_left", "c_right",
    "dpad_up", "dpad_down", "dpad_left", "dpad_right",
    "stick_x", "stick_y",
    "look_x", "look_y",
    "move_up", "move_down", "move_left", "move_right",
    "look_up", "look_down", "look_left", "look_right",
    /* PM_PORT_FIRST on: the Port actions, by their midas.ini keys (port_joyport.h) */
#define X(id, name, defkeys, oneshot) name,
    PORT_ACTIONS(X)
#undef X
};
/* The raw (unmapped DInput) fallback layout of portInputPadMerge expressed as
 * map tokens, so the launcher, first-rebind seed and bind rows can describe it.
 * Keep in step with the merge's fixed reads; from PM_UNBOUND_FIRST on it binds
 * nothing. */
const char *const sPadRawFallback[PM_UNBOUND_FIRST] =
{
    "b0", "b1", "b2", "b3", "b4", "b5",
    "b6", "b7", "b8", "b9",
    "h0u", "h0d", "h0l", "h0r",
    "a0+", "a1-",
    "a2+", "a3-",
};
#define PM_PORT_NEXT_INV PORTACT_NEXT_INV               /* "next gadget", also DEF_PORT(8) below */
#define PM_PORT_CLASSIC_TOGGLE PORTACT_CLASSIC_TOGGLE

/* A port-mode pad's N64-only rows (A, B, L, C buttons, D-pad) press nothing,
 * everywhere including menus, so one button never does both an N64 and a port
 * action; Z, R and START stay because the port's Fire, Aim and Pause rows are
 * those entries. */
static u16 inputPortModeN64Drop(int idx)
{

    if (idx < 0 || idx >= INPUT_MAX_PADS || portInputPadIsN64(idx))
    {
        return 0;
    }
    return (u16) (CONT_A | CONT_B | CONT_L | CONT_E | CONT_D | CONT_C | CONT_F
                  | CONT_UP | CONT_DOWN | CONT_LEFT | CONT_RIGHT);
}
/* ...and the other way (Murk 2026-12-09: "when we swap Port and N64 keybinds, can
 * we ignore the binds from the other input method" - RB kept its other list's
 * job after the switch): an N64-mode pad's Port-only rows press nothing - the
 * digital Look rows and every Port action. What both lists show stays: the
 * Move rows (the N64 list's Stick Up / Down / Left / Right) and Classic Mode.
 * The binds themselves are kept, so switching back brings them back. */
static int inputN64ModePortDrop(int idx, int row)
{
    if (idx < 0 || idx >= INPUT_MAX_PADS || !portInputPadIsN64(idx))
    {
        return 0;
    }
    if (row >= PM_LOOK_UP && row <= PM_LOOK_RIGHT)
    {
        return 1;
    }
    return row >= PM_PORT_FIRST && row <= PM_PORT_LAST && row != PM_PORT_FIRST + PORTACT_CLASSIC_TOGGLE;
}
static const u16 sPadMapMask[PM_STICK_X] =
{
    CONT_A, CONT_B, CONT_G, CONT_START, CONT_L, CONT_R,
    CONT_E, CONT_D, CONT_C, CONT_F,
    CONT_UP, CONT_DOWN, CONT_LEFT, CONT_RIGHT,
};
PadMapEntry s_PadMap[INPUT_MAX_PADS][PM_COUNT];
int s_PadMapCustom[INPUT_MAX_PADS];
/* padN_sdl3_labels=1: the slot's saved map was written with SDL3's raw face
 * button indices (inputPadLabelsMigrate) */
int s_PadSdl3Labels[INPUT_MAX_PADS];
PadMapEntry s_PadMapAlt[INPUT_MAX_PADS][PM_COUNT][PM_MAX_ALT];

/* First value ever polled from a slot's axis = its REST position (see
 * inputEntryDown). Cleared when the slot's device changes. */
s16 s_PadAxisRest[INPUT_MAX_PADS][32];
u32 s_PadAxisRestSeen[INPUT_MAX_PADS];

static void inputAxisRestForget(int idx)
{
    s_PadAxisRestSeen[idx] = 0;
}

static s32 inputAxisRest(int idx, int axis, s32 now)
{
    if (idx < 0 || idx >= INPUT_MAX_PADS || axis < 0 || axis >= 32)
    {
        return 0; /* unknown: behave like a stick */
    }
    if ((s_PadAxisRestSeen[idx] & (1u << axis)) == 0)
    {
        /* Ask the SDL mapping first: a mapped pad knows which axes are
         * triggers, so sticks rest at 0 and triggers at their released end
         * regardless of the first reading (a stick held at first poll was
         * otherwise misfiled as a trigger); the first-poll guess is for
         * unmapped pads. */
        const int trig = inputAxisTriggerByMapping(idx, axis);

        if (trig == 0)
        {
            now = 0;
        }
        else if (trig == 1 && now > -INPUT_TRIGGER_REST && now < INPUT_TRIGGER_REST && !inputAxisTriggerHalf(idx, axis))
        {   /* a half-axis or shared trigger ("+a2" / "-a2") rests at the
             * centre: forcing -32768 read it as half pulled at rest */
            now = -32768;
        }
        s_PadAxisRest[idx][axis] = (s16) now;
        s_PadAxisRestSeen[idx] |= 1u << axis;
        if (now <= -INPUT_TRIGGER_REST || now >= INPUT_TRIGGER_REST)
        {
            /* say so in the run log: which axes the trigger point governs
               is the one thing that cannot be read off the config */
            portConLogf("ge: input: player %d axis %d rests at %d - trigger, "
                            "gates at trigger_threshold %d (%d%% of the pull)\n",
                    idx + 1, axis, now, s_OptTrigThreshold,
                    (s_OptTrigThreshold * 100 + 16383) / 32767);
        }
    }
    return s_PadAxisRest[idx][axis];
}

/* say so in the run log: swap_sticks is an escape hatch, so "did it take?"
 * is the first question asked when the sticks still feel wrong */
void inputSwapLog(int slot)
{
    portConLogf("ge: input: player %d swap_sticks=%d - Move is the %s stick, "
                    "Look (with its C buttons) the %s\n",
            slot + 1, s_PadSwapOpt[slot],
            s_PadSwapOpt[slot] ? "RIGHT" : "left",
            s_PadSwapOpt[slot] ? "LEFT" : "right");
}

/* SWAP STICKS ([input] padN_swap_sticks; the launcher's Controls tab, and the "swap sticks p1"
 * Extended Options row for slot 0): per pad, the Move and Look sticks trade places.
 *
 * Applied at the AXIS READ, not on the finished OSContPad, so one decision
 * moves the Move rows, the Look rows, the raw/calibrated stick modes and the
 * right-stick C emulation together (the C stick must follow the Look stick, or
 * the watch would page-flip from the stick driving its cursor). The
 * control-style swap (s_PadSwapSticks, 2.2 / 2.4) is separate, later, and
 * composes with this.
 *
 * Map path: the swap exchanges axis indices between padN_stick_x/y and
 * padN_look_x/y. A pad with no axis-bound Look stick (raphnet, 8BitDo 64) is
 * left alone; other axes (triggers, hats) pass through. Each row keeps its own
 * direction sign, so an inverted-axis binding stays with its role.
 */
static int inputMapAxis(s32 idx, int axis)
{
    const PadMapEntry *sx;
    const PadMapEntry *sy;
    const PadMapEntry *lx;
    const PadMapEntry *ly;

    if (!s_PadSwapOpt[idx])
    {
        return axis;
    }
    sx = &s_PadMap[idx][PM_STICK_X];
    sy = &s_PadMap[idx][PM_STICK_Y];
    lx = &s_PadMap[idx][PM_LOOK_X];
    ly = &s_PadMap[idx][PM_LOOK_Y];
    if (sx->kind != 'a' || sy->kind != 'a' || lx->kind != 'a' || ly->kind != 'a')
    {
        return axis;
    }
    if (axis == sx->idx) return lx->idx;
    if (axis == lx->idx) return sx->idx;
    if (axis == sy->idx) return ly->idx;
    if (axis == ly->idx) return sy->idx;
    return axis;
}

/* An axis that rests at an extreme is a trigger. For one read in the direction
 * away from its rest end, *pull is how far it is pulled, 0 at rest to 32767 at
 * the far end, and the answer is 1; 0 for a stick or the trigger's other side. */
static int inputTriggerPull(s32 v, s32 rest, int dir, s32 *pull)
{
    if (rest <= -INPUT_TRIGGER_REST && dir > 0)
    {
        *pull = (v - rest) * 32767 / (32767 - rest);
        return 1;
    }
    if (rest >= INPUT_TRIGGER_REST && dir < 0)
    {
        *pull = (rest - v) * 32767 / (rest + 32768);
        return 1;
    }
    return 0;
}

/* One button / axis-direction / hat token held right now? Axes whose first poll
 * sat at an extreme are triggers and gate on trigger_threshold measured from
 * their rest end; sticks and other axes gate at 0x4000. */
int inputEntryDown(SDL_Joystick *joy, int idx, const PadMapEntry *e)
{
    s32 v, rest, pull;
    int ax;
    switch (e->kind)
    {
    case 'b':
        return SDL_GetJoystickButton(joy, e->idx);
    case 'a':
        ax = inputMapAxis(idx, e->idx);   /* swap_sticks */
        v = SDL_GetJoystickAxis(joy, ax);
        rest = inputAxisRest(idx, ax, v);
        if (inputTriggerPull(v, rest, e->dir, &pull))
        {
            return pull > s_OptTrigThreshold;
        }
        return (e->dir > 0) ? (v > INPUT_AXIS_PRESS) : (v < -INPUT_AXIS_PRESS);
    case 'h':
        return (SDL_GetJoystickHat(joy, e->idx) & e->dir) != 0;
    default:
        return 0;
    }
}

/* A mapped SDL controller with no custom map gets s_PadMap seeded from its own
 * SDL bindings (inputDefaultTokens), so the default layout lands on the right
 * physical buttons on any brand; seeded maps are not "custom" and use the same
 * custom-map path. */
int s_PadMapSeeded[INPUT_MAX_PADS];

/* "tok1,tok2,...": first = primary, the rest = alternates; "-" = unbound.
 * markCustom = from midas.ini (the launcher wrote it) vs the built-in seed. */
void inputSetMapList(int slot, int i, const char *value, int markCustom)
{
    char buf[64];
    char *tok;
    char *next;
    int n = 0;
    int a;

    SDL_strlcpy(buf, value, sizeof(buf));
    s_PadMap[slot][i].kind = 0;
    for (a = 0; a < PM_MAX_ALT; a++)
    {
        s_PadMapAlt[slot][i][a].kind = 0;
    }
    for (tok = buf; tok != NULL; tok = next)
    {
        PadMapEntry e;
        next = SDL_strchr(tok, ',');
        if (next != NULL)
        {
            *next++ = '\0';
        }
        while (*tok == ' ') tok++;
        if (*tok == '\0')
        {
            continue;
        }
        if (inputParseMapToken(tok, &e))
        {
            if (n == 0)
            {
                s_PadMap[slot][i] = e;
            }
            else if (n - 1 < PM_MAX_ALT)
            {
                s_PadMapAlt[slot][i][n - 1] = e;
            }
            n++;
            if (markCustom) s_PadMapCustom[slot] = 1;
        }
        else if (tok[0] == '-')
        {
            /* explicitly unbound (launcher Delete / "Unbind all"): still a
             * custom map - an all-"-" slot must NOT fall back to the
             * built-in layout */
            if (markCustom) s_PadMapCustom[slot] = 1;
        }
    }
}

/* the control's primary token OR any of its alternates */
int inputControlDown(SDL_Joystick *joy, int idx, int i)
{
    int a;
    if (inputEntryDown(joy, idx, &s_PadMap[idx][i]))
    {
        return 1;
    }
    for (a = 0; a < PM_MAX_ALT; a++)
    {
        if (inputEntryDown(joy, idx, &s_PadMapAlt[idx][i][a]))
        {
            return 1;
        }
    }
    return 0;
}

/* Per-slot stick calibration (midas.ini padN_calib = 16 ints from the launcher
 * wizard): 8 measured raw full deflections (E,NE,N,NW,W,SW,S,SE) map
 * piecewise-linearly onto the ideal N64 octagon (85 cardinal, 65/65 diagonal),
 * solved per sector. */
s16 s_PadCalib[INPUT_MAX_PADS][8][2];
int s_PadCalibSet[INPUT_MAX_PADS];
int s_PadStickMode[INPUT_MAX_PADS];
static const char *const sStickModeName[] = { "scaled", "raw 1:1", "calibrated" };
static const s16 sCalibIdeal[8][2] =
{
    { 85, 0 }, { 65, 65 }, { 0, 85 }, { -65, 65 },
    { -85, 0 }, { -65, -65 }, { 0, -85 }, { 65, -65 },
};

static void inputCalibApply(int idx, s32 rx, s32 ry, OSContPad *pad)
{
    int i;

    if ((float) rx * rx + (float) ry * ry
        < (float) s_OptDeadzone * s_OptDeadzone)
    {
        return; /* radial deadzone: keep the merged keyboard value */
    }

    for (i = 0; i < 8; i++)
    {
        s32 c1x = s_PadCalib[idx][i][0];
        s32 c1y = s_PadCalib[idx][i][1];
        s32 c2x = s_PadCalib[idx][(i + 1) & 7][0];
        s32 c2y = s_PadCalib[idx][(i + 1) & 7][1];
        float det = (float) c1x * c2y - (float) c1y * c2x;
        float a, b, s;

        if (det > -1.0f && det < 1.0f)
        {
            continue; /* degenerate sector (bad measurement) */
        }
        a = ((float) rx * c2y - (float) ry * c2x) / det;
        b = ((float) ry * c1x - (float) rx * c1y) / det;
        if (a < 0.0f || b < 0.0f)
        {
            continue; /* not this sector */
        }
        s = a + b;
        if (s > 1.0f)
        {
            a /= s;
            b /= s;
        }
        pad->stick_x = (s8)(a * sCalibIdeal[i][0] + b * sCalibIdeal[(i + 1) & 7][0]);
        pad->stick_y = (s8)(a * sCalibIdeal[i][1] + b * sCalibIdeal[(i + 1) & 7][1]);
        return;
    }
}

int inputParseMapToken(const char *v, PadMapEntry *e)
{
    e->kind = 0;
    e->dir = 0;   /* a button has no direction: defined, so the rebind dedupe can compare it */
    if (v[0] == 'b')
    {
        e->kind = 'b';
        e->idx = (s16) SDL_atoi(v + 1);
        return 1;
    }
    if (v[0] == 'a')
    {
        size_t len = SDL_strlen(v);
        e->kind = 'a';
        e->idx = (s16) SDL_atoi(v + 1);
        e->dir = (len > 1 && v[len - 1] == '-') ? -1 : 1;
        return 1;
    }
    if (v[0] == 'h')
    {
        char d = v[SDL_strlen(v) - 1];
        e->kind = 'h';
        e->idx = (s16) SDL_atoi(v + 1);
        e->dir = (d == 'u') ? SDL_HAT_UP : (d == 'd') ? SDL_HAT_DOWN
               : (d == 'l') ? SDL_HAT_LEFT : SDL_HAT_RIGHT;
        return 1;
    }
    return 0;
}

SDL_Gamepad *s_Pads[INPUT_MAX_PADS];
SDL_Joystick *s_Joys[INPUT_MAX_PADS]; /* raw fallback: DInput sticks
                                              * without a controller mapping */
int s_PadRaphnet[INPUT_MAX_PADS];     /* 0 = no, else RAW channel+1 */
int s_PadHasRumble[INPUT_MAX_PADS];
/* Which physical device each slot holds, so hotplug only closes the slot whose
 * device vanished and other players keep their pads mid-match. Valid only while
 * the slot is occupied. */
SDL_JoystickID s_PadInstance[INPUT_MAX_PADS];

/* SDL3 lists joysticks by instance id, not by index. The slot passes and the
 * launcher probes still work positionally (claimed[] bookkeeping, the "ge:
 * pad N" numbers the launcher hands back), so each takes one snapshot:
 * ids[i] is what SDL2's device index i was. */
int inputJoyList(SDL_JoystickID *ids, int max)
{
    int n = 0;
    SDL_JoystickID *list = SDL_GetJoysticks(&n);
    int i;

    if (list == NULL || n < 0)
    {
        n = 0;
    }
    if (n > max)
    {
        n = max;
    }
    for (i = 0; i < n; i++)
    {
        ids[i] = list[i];
    }
    SDL_free(list);
    return n;
}

int inputJoyCount(void)
{
    SDL_JoystickID ids[INPUT_MAX_DEVICES];

    return inputJoyList(ids, INPUT_MAX_DEVICES);
}

/* the launcher names a pad by its position in that list; 0 = no such pad
 * (SDL_OpenJoystick(0) fails the way a bad index did) */
SDL_JoystickID inputJoyIDAt(int idx)
{
    SDL_JoystickID ids[INPUT_MAX_DEVICES];
    const int n = inputJoyList(ids, INPUT_MAX_DEVICES);

    return (idx >= 0 && idx < n) ? ids[idx] : 0;
}

typedef struct
{
    PadBind btn[SDL_GAMEPAD_BUTTON_COUNT];
    PadBind axis[SDL_GAMEPAD_AXIS_COUNT];
} PadBindTable;

static PadBindTable s_PadBinds[INPUT_MAX_PADS];   /* fetched once per pad open */

static void inputPadBindsFetch(SDL_Gamepad *gc, PadBindTable *t)
{
    int n = 0;
    SDL_GamepadBinding **b = (gc != NULL) ? SDL_GetGamepadBindings(gc, &n) : NULL;
    int i;

    SDL_zerop(t);
    for (i = 0; b != NULL && i < n; i++)
    {
        const SDL_GamepadBinding *src = b[i];
        PadBind *d;

        if (src->output_type == SDL_GAMEPAD_BINDTYPE_BUTTON
            && src->output.button >= 0 && src->output.button < SDL_GAMEPAD_BUTTON_COUNT)
        {
            d = &t->btn[src->output.button];
        }
        else if (src->output_type == SDL_GAMEPAD_BINDTYPE_AXIS
                 && src->output.axis.axis >= 0 && src->output.axis.axis < SDL_GAMEPAD_AXIS_COUNT)
        {
            d = &t->axis[src->output.axis.axis];
        }
        else
        {
            continue;
        }
        if (d->bindType != SDL_GAMEPAD_BINDTYPE_NONE)
        {
            continue;   /* first binding for this output wins */
        }
        switch (src->input_type)
        {
        case SDL_GAMEPAD_BINDTYPE_BUTTON:
            d->bindType = SDL_GAMEPAD_BINDTYPE_BUTTON;
            d->value.button = src->input.button;
            break;
        case SDL_GAMEPAD_BINDTYPE_AXIS:
            d->bindType = SDL_GAMEPAD_BINDTYPE_AXIS;
            d->value.axis = src->input.axis.axis;
            break;
        case SDL_GAMEPAD_BINDTYPE_HAT:
            d->bindType = SDL_GAMEPAD_BINDTYPE_HAT;
            d->value.hat.hat = src->input.hat.hat;
            d->value.hat.hat_mask = src->input.hat.hat_mask;
            break;
        default:
            break;
        }
    }
    SDL_free(b);
}

/* The table for a pad: a slot's cached one, else (the launcher probes open
 * pads of their own, single-threaded) fetched for this call. */
static const PadBindTable *inputPadBinds(SDL_Gamepad *gc)
{
    static PadBindTable scratch;
    int slot;

    for (slot = 0; slot < INPUT_MAX_PADS; slot++)
    {
        if (gc != NULL && s_Pads[slot] == gc)
        {
            return &s_PadBinds[slot];
        }
    }
    inputPadBindsFetch(gc, &scratch);
    return &scratch;
}

PadBind inputPadBindButton(SDL_Gamepad *gc, SDL_GamepadButton b)
{
    if (b < 0 || b >= SDL_GAMEPAD_BUTTON_COUNT)
    {
        PadBind none;
        SDL_zero(none);
        return none;
    }
    return inputPadBinds(gc)->btn[b];
}

PadBind inputPadBindAxis(SDL_Gamepad *gc, SDL_GamepadAxis a)
{
    if (a < 0 || a >= SDL_GAMEPAD_AXIS_COUNT)
    {
        PadBind none;
        SDL_zero(none);
        return none;
    }
    return inputPadBinds(gc)->axis[a];
}

int inputSlotBusy(int slot)
{
    return s_Pads[slot] != NULL || s_Joys[slot] != NULL || s_PadRaphnet[slot] != 0;
}

/* inputAxisRest: is raw joystick axis `axis` one of this pad's TRIGGERS
 * according to its SDL mapping? 1 yes, 0 no (a stick or anything else the
 * mapping names), -1 no mapping to ask - a raw joystick, or an axis the
 * mapping does not mention at all. */
int inputAxisTriggerByMapping(int idx, int axis)
{
    SDL_Gamepad *gc = (idx >= 0 && idx < INPUT_MAX_PADS) ? s_Pads[idx] : NULL;
    int a;
    int named = 0;

    if (gc == NULL)
    {
        return -1;
    }
    for (a = 0; a < SDL_GAMEPAD_AXIS_COUNT; a++)
    {
        PadBind b = inputPadBindAxis(gc, (SDL_GamepadAxis) a);

        if (b.bindType == SDL_GAMEPAD_BINDTYPE_AXIS && b.value.axis == axis)
        {
            if (a == SDL_GAMEPAD_AXIS_LEFT_TRIGGER || a == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER)
            {
                return 1;
            }
            named = 1;
        }
    }
    return named ? 0 : -1;
}

/* inputAxisRest: 1 = the mapping puts a trigger on HALF of raw axis `axis`
 * ("lefttrigger:+a2,righttrigger:-a2", one centred axis for both), which
 * rests at 0, not at an end. The bind API carries no half, so ask the
 * mapping string. */
static int inputAxisTriggerHalf(int idx, int axis)
{
    static const char *const keys[2] = { ",lefttrigger:", ",righttrigger:" };
    SDL_Gamepad *gc = (idx >= 0 && idx < INPUT_MAX_PADS) ? s_Pads[idx] : NULL;
    char *map = (gc != NULL) ? SDL_GetGamepadMapping(gc) : NULL;
    int half = 0;
    int k;

    for (k = 0; map != NULL && k < 2 && !half; k++)
    {
        const char *p = SDL_strstr(map, keys[k]);

        if (p != NULL)
        {
            p += SDL_strlen(keys[k]);
            half = (p[0] == '+' || p[0] == '-') && p[1] == 'a' && p[2] >= '0' && p[2] <= '9'
                && SDL_atoi(p + 2) == axis;
        }
    }
    SDL_free(map);
    return half;
}

/* raphnet-class N64 adapter seen through SDL: GUID chars 8-11 = VID 0x289B
 * little-endian (the same test the auto pass uses to skip the RAW path's
 * twin), or a name that says so */
int inputDeviceIsRaphnetClass(SDL_JoystickID id)
{
    char g[40];
    const char *nm = SDL_GetJoystickNameForID(id);

    SDL_GUIDToString(SDL_GetJoystickGUIDForID(id), g, sizeof(g));
    if (SDL_strlen(g) >= 12 && SDL_strncasecmp(g + 8, "9b28", 4) == 0)
    {
        return 1;
    }
    if (nm != NULL)
    {
        char low[128];
        int i;
        SDL_strlcpy(low, nm, sizeof(low));
        for (i = 0; low[i] != '\0'; i++)
        {
            low[i] = (char) SDL_tolower((unsigned char) low[i]);
        }
        if (SDL_strstr(low, "raphnet") != NULL)
        {
            return 1;
        }
    }
    return 0;
}

/* the one place a slot's stick mode is decided (see STICKMODE_*) */
void inputDeriveStickMode(int slot, int raphnetClass)
{
    s_PadStickMode[slot] = s_PadCalibSet[slot] ? STICKMODE_CALIBRATED
                         : raphnetClass        ? STICKMODE_RAW
                                               : STICKMODE_SCALED;
    portConLogf("ge: input: player %d stick mode = %s (%s)\n", slot + 1,
            sStickModeName[s_PadStickMode[slot]],
            s_PadCalibSet[slot] ? "padN_calib present" : raphnetClass ? "raphnet-class adapter" : "generic controller");
}

/* raw 1:1: the adapter reports N64 units x256 across the SDL range - /256
 * recovers them; clamp so a full-range device can never wrap the s8 */
static s8 inputRawUnits(s32 axis)
{
    s32 v = axis / 256;
    if (v > 127) v = 127;
    if (v < -127) v = -127;
    return (s8) v;
}

int inputSlotForInstance(SDL_JoystickID id)
{
    int slot;

    for (slot = 0; slot < INPUT_MAX_PADS; slot++)
    {
        if ((s_Pads[slot] != NULL || s_Joys[slot] != NULL) && s_PadInstance[slot] == id)
        {
            return slot;
        }
    }
    return -1;
}

/* GE_ALLOWANYPAD=1: give a player slot to ANY device SDL lists, as the
 * port originally did (see inputDeviceIsGameInput). */
int inputAllowAnyPad(void)
{
    static int e = -1;

    if (e < 0)
    {
        const char *v = SDL_getenv("GE_ALLOWANYPAD");
        e = (v != NULL && v[0] != '0');
    }
    return e;
}

/* Is this device actually game input? A mapped controller always is, an
 * unmapped one must report a known joystick type (so e.g. Hall-effect keyboards
 * exposing a HID gamepad don't steal a slot); an explicit padN=<guid> pin still
 * forces any device. */
int inputDeviceIsGameInput(SDL_JoystickID id)
{
    if (SDL_IsGamepad(id))
    {
        return 1;
    }
    return SDL_GetJoystickTypeForID(id) != SDL_JOYSTICK_TYPE_UNKNOWN;
}
/* TWIN STICK: the right stick in N64 units, handed to the game's 2.x second-pad
 * read through joy_port.c. The mute and swap latches are time-based deadlines
 * re-armed every tick the game uses the stick, so they expire on their own in
 * menus at any tick rate. */
#define PORT_TWIN_LATCH_MS 150 /* ~9 ticks at 60Hz - the old 8-poll feel */
static s8  s_PadRightX[INPUT_MAX_PADS];    /* the SECOND-PAD stick (Look, or Move when swapped) */
static s8  s_PadRightY[INPUT_MAX_PADS];
static int s_PadHasRight[INPUT_MAX_PADS];  /* 1 = the last merge saw an analog right stick */
static Uint32 s_PadRightCMute[INPUT_MAX_PADS];  /* deadline: C emulation muted until then */
static Uint32 s_PadSwapSticks[INPUT_MAX_PADS];  /* deadline: Look on pad 1 / Move as the second pad (2.2 / 2.4) */

/** 1 while a twin-stick latch deadline is still in the future (0 = never armed). */
static int inputLatchArmed(Uint32 deadline)
{
    return deadline != 0 && (Sint32) (deadline - SDL_GetTicks()) > 0;
}

/* Move / Look in N64 units for one merge; the style swap is applied once,
 * at the end, for every backend (mapped / custom / DInput). */
static void inputTwinCommit(s32 idx, OSContPad *pad, s32 mx, s32 my, s32 lx, s32 ly, int stickWritten)
{
    if (inputLatchArmed(s_PadSwapSticks[idx]))
    {
        s32 t;
        t = mx; mx = lx; lx = t;
        t = my; my = ly; ly = t;
    }
    if (!stickWritten)
    {
        if (mx != 0) pad->stick_x = (s8) mx;
        if (my != 0) pad->stick_y = (s8) my;
    }
    else if (inputLatchArmed(s_PadSwapSticks[idx]))
    {
        /* raw / calibrated Move modes wrote the stick already; the swap
         * still puts the Look stick on pad 1 */
        pad->stick_x = (s8) mx;
        pad->stick_y = (s8) my;
    }
    s_PadRightX[idx] = (s8) lx;
    s_PadRightY[idx] = (s8) ly;
    s_PadHasRight[idx] = 1;
}

bool s_InputInitDone = false;

/* A blanked pad's Look stick reads neutral too, otherwise the last deflection
 * keeps turning Bond for as long as the blank lasts. s_PadHasRight and the
 * latches are left alone, as portInputPadNeutral leaves them. */
static void inputPadBlankNeutral(s32 idx)
{
    s_PadRightX[idx] = 0;
    s_PadRightY[idx] = 0;
    s_GyroHoldDown[idx] = 0;   /* a blanked pad holds no gyro button either */
}
int s_MouseLocked = 0;
int s_MouseFreed = 0;  /* smart lock: Escape handed the pointer back - hold off until a click */
int s_ClickIsTouch = 0; /* the last mouse press was a touch tap */
/* the game window's keyboard focus, from SDL's FOCUS_GAINED / FOCUS_LOST
 * (inputEventWatch); starts at 1 so a run that never gets a focus event is focused */
SDL_AtomicInt s_WindowFocused = { 1 }; /* read by the audio thread (mute_unfocused) */
SDL_AtomicInt s_RumbleHushPending = { 0 }; /* a focus change: every pad's motors stopped at the next poll (inputRumbleHushTick) */
SDL_AtomicInt s_FocusLostPending = { 0 }; /* a FOCUS_LOST with Player Windows on: settled at the next poll (sim thread) */
/* FREE-POINTER WARP CHECK: on platforms that ignore warps of a free pointer
 * (Wayland, gamescope on the Deck) the menu cursor stays pinned at the clamp
 * edge, so detect an ignored warp and drive the free cursor from OS deltas from
 * then on. */
int s_WarpPending = 0;
int s_WarpFromX, s_WarpFromY, s_WarpToX, s_WarpToY;
int s_FreeDelta = 0;   /* 1 = free pointer tracked by deltas (warps ignored here) */
int s_FreeLastX, s_FreeLastY, s_FreeLastValid = 0;
int s_MouseDX, s_MouseDY;     /* motion the CURRENT SIM TICK sees (portInputMouseTickConsume) */
/* Mouse motion accumulated across polls until the next sim tick consumes it,
 * since several polls can land between ticks in render-thread mode and keeping
 * only the last one made the mouse laggy. Nested pumps skip the poll, so loads
 * can't bank a jump. */
int s_MouseAccDX, s_MouseAccDY;
u32 s_MouseButtons;
int s_MouseVX, s_MouseVY;     /* virtual absolute pos, window px:
                                      * OS cursor when free, integrated
                                      * deltas while captured (menus) */
int s_MouseMoved;
int s_MouseMovedAcc;   /* any poll since the last sim tick saw motion */
int s_MouseMovedTick;  /* ...latched for the whole tick, see portInputMouseMovedThisTick */
/* Focus and park gates so the mouse lock isn't too aggressive: losing focus
 * releases capture, free-pointer warps need focus and the pointer over the
 * window, and the band-edge park only fires on movement back toward the band,
 * so the pointer can leave. */
int s_PollX, s_PollY, s_PollPrevX, s_PollPrevY, s_PollValid;

/* ---- controller open/close/hotplug -------------------------------------- */

/* per slot: inputIsN64Pad() of the SDL gamepad the slot holds, answered once at
 * the open like s_PadBinds (it reads the pad's name and that table) */
int s_PadNameN64[INPUT_MAX_PADS];

static void inputOpenController(int cidx, SDL_JoystickID id)
{
    s_Pads[cidx] = SDL_OpenGamepad(id);
    if (s_Pads[cidx] == NULL)
    {
        return;
    }
    s_PadHasRumble[cidx] = SDL_GetBooleanProperty(SDL_GetGamepadProperties(s_Pads[cidx]),
                                                  SDL_PROP_GAMEPAD_CAP_RUMBLE_BOOLEAN, false);
    SDL_SetGamepadPlayerIndex(s_Pads[cidx], cidx);
    s_PadInstance[cidx] = SDL_GetJoystickID(SDL_GetGamepadJoystick(s_Pads[cidx]));
    inputPadBindsFetch(s_Pads[cidx], &s_PadBinds[cidx]);   /* the seed and bind rows read this */
    s_PadNameN64[cidx] = inputIsN64Pad(s_Pads[cidx]);      /* portInputPadIsN64 asks every poll: the name does not change */
    portConLogf("ge: input: controller '%s' -> player %d (rumble %d)\n",
            SDL_GetGamepadName(s_Pads[cidx]), cidx + 1, s_PadHasRumble[cidx]);
    inputGyroApply(cidx);   /* padN_gyro: enable the sensor and start calibrating */
    inputPadFxOpen(cidx);   /* PAD EXTRAS: light, trigger effect and battery at the next poll */

    if (!s_PadMapCustom[cidx])
    {
        /* seed the built-in layout from this device's own SDL bindings */
        char tok[PM_COUNT][16];
        int i;
        inputDefaultTokensForSlot(cidx, s_Pads[cidx], tok);
        for (i = 0; i < PM_COUNT; i++)
        {
            inputSetMapList(cidx, i, tok[i], 0);
        }
        s_PadMapSeeded[cidx] = 1;
    }
    else
    {
        /* a custom map never reaches the seed, so the n64 tag comes from the
         * layout the slot records (padN_layout) - and every applied layout IS
         * a custom map */
        inputLayoutTagSlot(cidx);
        inputPadLabelsMigrate(cidx);   /* once: an SDL2-era map's Switch A/B, X/Y */
    }
}

void inputCloseController(int cidx)
{
    inputAxisRestForget(cidx); /* the next occupant's axes rest where they rest */
    if (s_Pads[cidx] != NULL)
    {
        portConLogf("ge: input: controller removed from player %d\n", cidx + 1);
        inputGyroClose(cidx);
        inputPadFxClose(cidx);   /* a DualSense's trigger is freed while the handle still works */
        SDL_CloseGamepad(s_Pads[cidx]);
        s_Pads[cidx] = NULL;
        s_PadHasRumble[cidx] = 0;
    }
    if (s_PadMapSeeded[cidx])
    {
        /* the seeded layout was this device's; the next occupant reseeds */
        int i;
        for (i = 0; i < PM_COUNT; i++)
        {
            inputSetMapList(cidx, i, "-", 0);
        }
        s_PadMapSeeded[cidx] = 0;
        /* ...and so was the seed's n64 tag: a raw stick opening next never
         * reseeds, and would inherit the last pad's N64 class. A custom
         * map keeps its tag - it stays with the map it describes. */
        s_PadIsN64[cidx] = 0;
    }
    if (s_Joys[cidx] != NULL)
    {
        SDL_CloseJoystick(s_Joys[cidx]);
        s_Joys[cidx] = NULL;
        s_PadHasRumble[cidx] = 0;
        /* as inputPadFxClose: the battery line and low warning are per connection */
        s_PadBattState[cidx] = -2;
        s_PadBattPct[cidx] = 0;
        s_PadBattWarned[cidx] = 0;
        SDL_SetAtomicInt(&s_PadBattDirty[cidx], 0);
    }
    s_PadRaphnet[cidx] = 0;
    s_PadStickMode[cidx] = STICKMODE_SCALED; /* the next occupant derives its own */
}

/* Open device id into slot through the GameController layer when it has a
 * mapping, else as a raw joystick with the fixed fallback layout. A custom map
 * must not force the raw path: shipped layouts and bind-row names are resolved
 * through s_Pads. */
void inputOpenDevice(int slot, SDL_JoystickID id)
{
    inputAxisRestForget(slot);
    inputDeriveStickMode(slot, inputDeviceIsRaphnetClass(id));
    if (SDL_IsGamepad(id))
    {
        inputOpenController(slot, id);
        return;
    }
    s_Joys[slot] = SDL_OpenJoystick(id);
    if (s_Joys[slot] != NULL)
    {
        /* a custom-mapped pad lands here too (raw button/axis tokens) -
         * it still rumbles, through the joystick handle (portInputRumble) */
        s_PadHasRumble[slot] = SDL_GetBooleanProperty(SDL_GetJoystickProperties(s_Joys[slot]),
                                                      SDL_PROP_JOYSTICK_CAP_RUMBLE_BOOLEAN, false);
        s_PadInstance[slot] = SDL_GetJoystickID(s_Joys[slot]);
        /* as inputPadFxOpen: the first poll reads and logs this device's power */
        s_PadBattState[slot] = -2;
        s_PadBattWarned[slot] = 0;
        SDL_SetAtomicInt(&s_PadBattDirty[slot], 1);
        portConLogf("ge: input: raw joystick '%s' -> player %d (rumble %d; %s)\n",
                SDL_GetJoystickName(s_Joys[slot]), slot + 1, s_PadHasRumble[slot],
                s_PadMapCustom[slot] ? "custom layout"
                                     : "no mapping; fallback layout - add it to gamecontrollerdb.txt for full control");
        if (s_PadMapCustom[slot])
        {
            inputLayoutTagSlot(slot);   /* as inputOpenController: the tag an apply
                                         * set survives the restart */
        }
    }
}

/* ---- init --------------------------------------------------------------- */

/* DirectInput is off by default ([input] dinput=1 restores it) because Steam's
 * input hook deadlocks dinput8 at startup, and other backends cover everything
 * we use. Must run BEFORE any SDL joystick init, probes included, so the
 * launcher's list matches. */
/* Per-backend switches for isolating backend hangs (e.g. under Steam Input):
 * midas.ini [input] hidapi / rawinput / wgi / xinput = 0|1, overridden by env
 * GE_HIDAPI / GE_RAWINPUT / GE_WGI / GE_XINPUT, which the launcher passes to
 * probe runs before the ini is parsed. */
int s_OptHidapi = 1;
/* [input] hidapi_steam / GE_HIDAPI_STEAM: SDL's own Steam Controller driver,
 * off by default in SDL (Steam normally owns the pad and hands the game a
 * virtual one). On, with Steam Input off for the game, SDL may read the
 * controller itself: gyro, trackpads and haptics. SDL 3.2 documents it for
 * Bluetooth Steam Controllers. */
int s_OptHidapiSteam = 0;
int s_OptWgi = 1;
int s_OptWgiExplicit = 0;   /* ini wgi= or GE_WGI given: the Steam default-off below yields */
int s_OptXInput = 1;

static int inputEnvOverride(const char *name, int cur)
{
    const char *e = getenv(name);
    return (e != NULL && e[0] != '\0') ? (e[0] != '0') : cur;
}

void inputBackendHints(void)
{
    /* GE_DINPUT=1: the launcher's probe / capture / calibrate / rumble-test
     * runs happen BEFORE main.c parses midas.ini (otherwise e.g. an 8BitDo N64 in
     * DInput mode is invisible to GE Options) - the launcher passes its
     * DirectInput checkbox through the environment instead. */
    {
        const char *e = getenv("GE_DINPUT");
        if (e != NULL && e[0] != '\0' && e[0] != '0')
        {
            s_OptDInput = 1;
        }
    }
    if (!s_OptDInput)
    {
        SDL_SetHint(SDL_HINT_JOYSTICK_DIRECTINPUT, "0");
    }

    /* the other four backends (hidapi = PS4/PS5/Switch class, rawinput =
     * Xbox-class on SDL 2.30, wgi = Windows.Gaming.Input trigger rumble,
     * xinput). Defaults all ON = SDL's own; ini first, env last. */
    s_OptHidapi = inputEnvOverride("GE_HIDAPI", s_OptHidapi);
    s_OptHidapiSteam = inputEnvOverride("GE_HIDAPI_STEAM", s_OptHidapiSteam);
    s_OptRawInput = inputEnvOverride("GE_RAWINPUT", s_OptRawInput);
    if (getenv("GE_WGI") != NULL && getenv("GE_WGI")[0] != '\0')
    {
        s_OptWgiExplicit = 1;
    }
    s_OptWgi = inputEnvOverride("GE_WGI", s_OptWgi);
    s_OptXInput = inputEnvOverride("GE_XINPUT", s_OptXInput);
#ifdef _WIN32
    /* Steam's injected input hook deadlocks Windows.Gaming.Input init, and SDL
     * only uses WGI for Xbox trigger rumble, so WGI defaults OFF when the Steam
     * overlay is loaded; an explicit ini wgi= / GE_WGI wins. */
    if (!s_OptWgiExplicit && s_OptWgi && GetModuleHandleA("gameoverlayrenderer.dll") != NULL)
    {
        static int said;
        s_OptWgi = 0;
        if (!said)
        {
            said = 1;
            portConLogf("ge: input: steam overlay injected - Windows.Gaming.Input OFF (its init deadlocks under Steam's hook, F67; [input] wgi=1 forces it)\n");
        }
    }
#endif
    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI, s_OptHidapi ? "1" : "0");
    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_STEAM, s_OptHidapiSteam ? "1" : "0");
    SDL_SetHint(SDL_HINT_JOYSTICK_RAWINPUT, s_OptRawInput ? "1" : "0");
#ifdef SDL_HINT_JOYSTICK_WGI
    SDL_SetHint(SDL_HINT_JOYSTICK_WGI, s_OptWgi ? "1" : "0");
#endif
    SDL_SetHint(SDL_HINT_XINPUT_ENABLED, s_OptXInput ? "1" : "0");
    /* a DualSense over Bluetooth reports its gyro only in enhanced mode (GYRO AIMING) */
    SDL_SetHint(SDL_HINT_JOYSTICK_ENHANCED_REPORTS, "1");
}

/* SDL_AddGamepadMappingsFromFile decodes its path as UTF-8 but
 * portRootPath is ANSI, so non-ASCII install folders silently loaded nothing;
 * open the file the way midas.ini is opened and hand SDL the bytes (-2 = no file,
 * else SDL's answer, -1 = parse failure). */
int inputLoadMappingDb(void)
{
    extern FILE *portRootFopen(const char *name, const char *mode);
    FILE *f = portRootFopen("gamecontrollerdb.txt", "rb");
    char *buf = NULL;
    long len = 0;
    int n = -1;

    if (f == NULL)
    {
        return -2;
    }
    if (fseek(f, 0, SEEK_END) == 0 && (len = ftell(f)) > 0 && fseek(f, 0, SEEK_SET) == 0)
    {
        buf = (char *) SDL_malloc((size_t) len);
    }
    if (buf != NULL && fread(buf, 1, (size_t) len, f) == (size_t) len)
    {
        n = SDL_AddGamepadMappingsFromIO(SDL_IOFromConstMem(buf, (size_t) len), true);
    }
    SDL_free(buf);
    fclose(f);
    return n;
}

void portInputInit(void)
{
    int i;

    if (s_InputInitDone)
    {
        return;
    }
    s_InputInitDone = true;

    /* the padN_<port action> rows must line up with joy_port.c's action
     * table (PM_PORT_FIRST + i <-> PORTACT i) - shout if someone reorders one */
    for (i = 0; i < PM_PORT_COUNT; i++)
    {
        const char *n = portJoyPortBindName(i);
        if (n == NULL || SDL_strcmp(n, sPadMapNames[PM_PORT_FIRST + i]) != 0)
        {
            portConLogf("ge: input: port action %d is \"%s\" in joy_port.c but \"%s\" in the pad map - fix the order\n",
                    i, n ? n : "(none)", sPadMapNames[PM_PORT_FIRST + i]);
        }
    }

    /* every backend hint (hidapi/rawinput/wgi/xinput/dinput) - one place,
     * shared with the launcher's probe runs */
    inputBackendHints();
    if (!s_OptRawInput)
    {
        portConLogf("ge: input: rawinput=0 - Xbox-class pads via XInput/WGI (hotplug A/B)\n");
    }

    /* Mouse: guarantee unaccelerated deltas - no system speed curve; our own
     * scaling is strictly linear. (SDL3 relative mode is raw input wherever
     * the platform has it, so the old "never warp" hint is gone.) */
    SDL_SetHint(SDL_HINT_MOUSE_RELATIVE_SYSTEM_SCALE, "0");

    if (!SDL_WasInit(SDL_INIT_GAMEPAD))
    {
        inputBackendHints();
        /* boot phase line (see video.c's window/GL pair): names the
         * backends in play so a frozen Steam Input log says which init
         * never returned */
        portConLogf("ge: input: controller backends starting (hidapi=%d hidapi_steam=%d rawinput=%d wgi=%d xinput=%d dinput=%d)\n",
                s_OptHidapi ? 1 : 0, s_OptHidapiSteam ? 1 : 0, s_OptRawInput ? 1 : 0, s_OptWgi ? 1 : 0,
                s_OptXInput ? 1 : 0, s_OptDInput ? 1 : 0);
        if (!SDL_InitSubSystem(SDL_INIT_GAMEPAD))
        {
            portConLogf("ge: input: SDL controller init failed: %s\n", SDL_GetError());
            return;
        }
        portConLogf("ge: input: controller backends up\n");
    }
    /* the device records' first path: moves an old ./Devices under Data/ now,
     * at boot, not whenever player 1's device first changes */
    (void) inputDevRecPath("kbm");

    /* Optional community mapping database next to the exe. */
    {
        int n = inputLoadMappingDb();   /* (UTF-8-safe path, see inputLoadMappingDb) */
        if (n > 0)
        {
            portConLogf("ge: input: %d mappings from gamecontrollerdb.txt\n", n);
        }
        else if (n == -1)
        {
            portConLogf("ge: input: gamecontrollerdb.txt not loaded (%s)\n", SDL_GetError());
        }
    }

    SDL_UpdateGamepads();
    inputAssignSlotsEx(1);

    { /* the focus as it stands now: a window that opens behind another one
       * (a launcher, an alt-tab during the load) gets no FOCUS_LOST, so the
       * watch below would read "focused" until the first focus change */
        extern SDL_Window *gfx_sdl_get_window(void);
        SDL_Window *w = gfx_sdl_get_window();

        if (w != NULL)
        {
            SDL_SetAtomicInt(&s_WindowFocused, (SDL_GetWindowFlags(w) & SDL_WINDOW_INPUT_FOCUS) != 0);
        }
    }
    inputKbmInit();   /* the keyboard and mouse lists, slots 2-4's saved devices */
    SDL_AddEventWatch(inputEventWatch, NULL);
    atexit(inputPadFxAtExit);   /* DualSense triggers go back to free on the way out */
}

/* ---- pad reads ---------------------------------------------------------- */

u32 portInputPadMask(void)
{
    u32 mask = 1;
    int i;
    int forced = s_OptPads;

    if (forced < 1) forced = 1;
    if (forced > INPUT_MAX_PADS) forced = INPUT_MAX_PADS;
    mask = (u32)((1 << forced) - 1);

    for (i = 0; i < INPUT_MAX_PADS; i++)
    {
        if (s_Pads[i] != NULL || s_Joys[i] != NULL || s_PadRaphnet[i] != 0)
        {
            mask |= (u32)(1 << i);
        }
    }
    return mask;
}

/* Round stick onto the N64 octagon: a modern stick's circular housing reaches
 * only ~(60, 60) on a diagonal versus the N64's (65, 65), so each direction's
 * full reach is stretched to the octagon edge (cardinals unchanged, half a push
 * stays half); scaled pads' Move stick only. */
static void inputCircleToOctagon(s32 *x, s32 *y)
{
    const double ax = (*x < 0) ? -(double) *x : (double) *x;
    const double ay = (*y < 0) ? -(double) *y : (double) *y;
    const double r = SDL_sqrt(ax * ax + ay * ay);
    double edge;
    double f;

    if (r < 1.0)
    {
        return;
    }
    edge = (double) N64_STICK_DIAG_SUM * r / (ax + ay);          /* the octagon's diagonal faces */
    f = (double) N64_STICK_REACH * r / ((ax > ay) ? ax : ay);    /* ...and its cardinal faces */
    if (f < edge)
    {
        edge = f;
    }
    f = edge / (double) N64_STICK_REACH;                         /* 1.0 on a cardinal, ~1.08 at 45 deg */
    *x = (s32) ((double) *x * f + ((*x < 0) ? -0.5 : 0.5));
    *y = (s32) ((double) *y * f + ((*y < 0) ? -0.5 : 0.5));
}

/** PD inputAxisScale: deadzone-rescale one raw axis, keep sign, clamp.
 *  `outer`: the last stretch of travel that already counts as full. */
static s32 inputAxisScaleDz(s32 x, s32 dz, s32 outer)
{
    if (abs(x) < dz || dz + outer >= 32768)   /* never divide by zero */
    {
        return 0;
    }
    if (x < 0)
    {
        x += dz;
    }
    else
    {
        x -= dz;
    }
    x = x * 32768 / (32768 - dz - outer);
    x = (s32)(x * s_OptStickScale);
    return (x > 32767) ? 32767 : ((x < -32768) ? -32768 : x);
}

/* the Move stick's deadzone ([input] deadzone), and the Look stick's (deadzone_look) */
static s32 inputAxisScale(s32 x)
{
    return inputAxisScaleDz(x, s_OptDeadzone, s_OptDeadzoneOuter);
}

static s32 inputAxisScaleLook(s32 x)
{
    return inputAxisScaleDz(x, s_OptDeadzoneLook, 0);
}

/* HOW FAR a control is held, 0..1, for a port action that wants a level rather
 * than a switch (e.g. analog zoom on a stick). Button/hat = 0 or 1; axis =
 * deflection past the dead zone, or for a trigger the fraction of the pull past
 * trigger_threshold. */
static f32 inputEntryLevel(SDL_Joystick *joy, int idx, const PadMapEntry *e)
{
    s32 v, rest, s;
    int ax;

    switch (e->kind)
    {
    case 'b':
    case 'h':
        return inputEntryDown(joy, idx, e) ? 1.0f : 0.0f;
    case 'a':
        ax = inputMapAxis(idx, e->idx);
        v = SDL_GetJoystickAxis(joy, ax);
        rest = inputAxisRest(idx, ax, v);
        /* a trigger: the fraction of the pull PAST trigger_threshold, from 0,
         * not jumping straight to the Trigger Point's own fraction */
        if (inputTriggerPull(v, rest, e->dir, &s))
        {
            if (s <= s_OptTrigThreshold)
            {
                return 0.0f;
            }
            return SDL_min((f32) (s - s_OptTrigThreshold) / (f32) (32767 - s_OptTrigThreshold), 1.0f);
        }
        s = inputAxisScale(v);
        if (e->dir < 0)
        {
            s = -s;
        }
        return (s > 0) ? (f32) s / 32767.0f : 0.0f;
    default:
        return 0.0f;
    }
}

/** joy_port.c: the level of port action `act` on pad `slot`, 0..1, over the
 * primary token and every alternate. 0 for a slot with no SDL handle. */
f32 portInputPadActionLevel(s32 slot, s32 act)
{
    SDL_Joystick *joy;
    const int i = PM_PORT_FIRST + act;
    f32 best = 0.0f;
    f32 l;
    int a;

    if (slot < 0 || slot >= INPUT_MAX_PADS || act < 0 || i > PM_PORT_LAST)
    {
        return 0.0f;
    }
    joy = (s_Joys[slot] != NULL) ? s_Joys[slot]
        : (s_Pads[slot] != NULL) ? SDL_GetGamepadJoystick(s_Pads[slot]) : NULL;
    if (joy == NULL)
    {
        return 0.0f;
    }
    best = inputEntryLevel(joy, slot, &s_PadMap[slot][i]);
    for (a = 0; a < PM_MAX_ALT; a++)
    {
        l = inputEntryLevel(joy, slot, &s_PadMapAlt[slot][i][a]);
        if (l > best)
        {
            best = l;
        }
    }
    return best;
}

/**
 * Merge SDL controller `idx` into an already-filled pad (keyboard for slot 0,
 * neutral for 1-3). Buttons OR in; the stick overrides only when deflected,
 * so keyboard analog keys still work with a controller connected.
 */
/* Digital move per slot this poll: -1/0/+1 on x (right) and y (up) from the
 * pad's move_* rows (a D-pad by default). bondviewProcessInput turns these into
 * the C buttons' own digital steps in port mode (see portInputDigitalMove). */
static s8 s_PadDigMove[INPUT_MAX_PADS][2];

/** bondview2.c, the port drive block: this player's digital Move, pad and
 * (player 1) keyboard together. 1 when either axis is pressed. */
s32 portInputDigitalMove(s32 slot, s32 *dx, s32 *dy)
{
    extern void portVideoKbdDigitalMove(s32 *dx, s32 *dy);
    s32 x = 0;
    s32 y = 0;

    if (slot >= 0 && slot < INPUT_MAX_PADS)
    {
        x = s_PadDigMove[slot][0];
        y = s_PadDigMove[slot][1];
    }
    if (slot == 0)
    {
        s32 kx = 0;
        s32 ky = 0;

        portVideoKbdDigitalMove(&kx, &ky);
        x = (x != 0) ? x : kx;
        y = (y != 0) ? y : ky;
        { /* GE_INPUTREC / GE_INPUTPLAY (inputrec.c) */
            extern void portInputRecDigMove(s32 *dx, s32 *dy);
            portInputRecDigMove(&x, &y);
        }
    }
    else if (portInputSlotHasKeyboard(slot))
    {   /* MULTIPLE KEYBOARDS: the slot's own Move keys (video.c) */
        extern void portVideoKbdDigitalMoveFor(s32 slot, s32 *dx, s32 *dy);
        s32 kx = 0;
        s32 ky = 0;

        portVideoKbdDigitalMoveFor(slot, &kx, &ky);
        x = (x != 0) ? x : kx;
        y = (y != 0) ? y : ky;
    }
    *dx = x;
    *dy = y;
    return x != 0 || y != 0;
}

/** front.c menus: player 1's PAD digital Move alone (-1 / 0 / +1, y up), no
  * keyboard. On a Pro / Standard layout that is the D-pad,
 * which the merge also writes into the stick, so menus use this to step lists
 * instead of moving the crosshair. */
/** front.c / options.c drop-downs: player 1's LOOK stick, up/down, in N64
 *  units (+/-85, up positive), used to quick-scroll a box; 0 with no look stick this poll */
s32 portInputPadLookYP1(void)
{
    return s_PadHasRight[0] ? (s32) s_PadRightY[0] : 0;
}

s32 portInputPadDigMoveP1(s32 *dx, s32 *dy)
{
    *dx = s_PadDigMove[0][0];
    *dy = s_PadDigMove[0][1];
    return *dx != 0 || *dy != 0;
}

/**
 * Give a player to any raphnet channel that has a pad on it and no slot,
 * catching pads that pass 1b (hotplug/menu assigns only) missed. Runs about
 * once a second from portInputPollTick and only PEEKS, since reading an empty
 * channel keeps it hot and starves the pad in play. Probes of an unopened
 * adapter are capped (s_RaphnetOpenTries) until the next hotplug ADDED, and
 * 1100 ms sits just past raphnet.c's 1000 ms reopen throttle.
 */
static void inputRaphnetRecheck(void)
{
    const unsigned now = SDL_GetTicks();
    int ev = 0;
    int held = 0;
    int open = 0;
    int c, slot;

    if (s_RaphnetRecheckAt != 0 && (int) (now - s_RaphnetRecheckAt) < 0)
    {
        return;
    }
    s_RaphnetRecheckAt = now + 1100;
    for (slot = 0; slot < INPUT_MAX_PADS; slot++)
    {
        held |= (s_PadRaphnet[slot] != 0);   /* a RAW slot = the adapter is open: looks are cheap */
        open |= (!inputSlotBusy(slot) && inputPinIsAuto(slot));
    }
    ev = held;
    {
        SDL_JoystickID ids[INPUT_MAX_DEVICES];
        const int njoys = inputJoyList(ids, INPUT_MAX_DEVICES);

        for (c = 0; c < njoys && !ev; c++)
        {
            ev = inputDeviceIsRaphnetClass(ids[c]);
        }
    }
    if (!ev || !open || (!held && s_RaphnetOpenTries <= 0))
    {
        return;
    }
    if (!portRaphnetAvailable())
    {
        if (s_RaphnetOpenTries > 0 && --s_RaphnetOpenTries == 0)
        {
            portConLogf("ge: input: raphnet still not answering - next look on the next hotplug or press-to-assign\n");
        }
        return;
    }
    for (c = 0; c < 2; c++)
    {
        int taken = 0;

        for (slot = 0; slot < INPUT_MAX_PADS; slot++)
        {
            taken |= (s_PadRaphnet[slot] == c + 1);
        }
        if (!taken && portRaphnetPeek(c) == 1)
        {
            portConLogf("ge: input: raphnet ch%d has a pad and no player - assigning\n", c);
            inputAssignSlotsEx(0);
            inputLogSlots("raphnet recheck");
            return;
        }
    }
}

/**
 * Once per pad poll, from libultra_shim.c BEFORE the per-pad merges: slot
 * housekeeping that may open a device or rewrite slot settings, so it must not
 * run inside portInputPadMerge (see WHO IS PLAYER 1). Runs even with the
 * console open or GE_NOINPUT.
 */

void portInputPollTick(void)
{
    inputRumbleHushTick();   /* before anything that may start a motor */
    if (SDL_GetAtomicInt(&s_FocusLostPending))
    {   /* every SDL window is ours: focused unless none of them has it */
        SDL_SetAtomicInt(&s_FocusLostPending, 0);
        SDL_SetAtomicInt(&s_WindowFocused, SDL_GetKeyboardFocus() != NULL);
    }
    inputRaphnetRecheck();          /* a raphnet pad with no player gets one */
    inputP1DeviceSettingsCheck();   /* a different device is player 1: its own settings */
    inputGyroPollTick();            /* a finished gyro calibration, a recenter press */
    inputScreenshotPollTick();      /* the screenshot bind */
    inputPadFxPollTick();           /* PAD EXTRAS: lights, trigger effects, shot rumble, battery */
    inputKbmRawKeyboardApply();     /* MULTIPLE KEYBOARDS: the Windows raw keyboard hint, never from the watch */
    inputDeferDrain();              /* key events SDL's raw-input thread pushed */
    {
        extern void inputDevKindPollTick(void);   /* input_names.c: the icon beside player 1's name */
        inputDevKindPollTick();
    }
}

/**
 * GE_MPDRIVE=1 (4-player soak harness): every pad holds run-forward plus
 * clockwise turn, connected or not; pair with GE_MP=temple GE_MPPLAYERS=4
 * for a hands-off MP repro. Real input layers on top for slots that have
 * controllers.
 */
static void inputMergeHarness(s32 idx, OSContPad *pad)
{
    static int mpdrive = -1;
    static int spdrive = -1;
    static int s_SkipIntro = 0;
    if (mpdrive < 0)
    {
        const char *e = getenv("GE_MPDRIVE");
        mpdrive = (e != NULL) && (e[0] != '0');
        /* GE_DRIVE: scripted solo locomotion for hands-off runs
         * (screenshot sweeps, SP soaks). 1 = wander (forward + turn
         * bursts), 2 = pan in place. Slot 0 only, no buttons. */
        e = getenv("GE_DRIVE");
        spdrive = (e != NULL) ? atoi(e) : 0;
        e = getenv("GE_SKIPINTRO");
        s_SkipIntro = (e != NULL) && (e[0] != '0');
    }
    { /* GE_GOTO steering (lv.c portGotoTick) overrides slot-0 sticks */
        extern s32 g_PortGotoActive, g_PortGotoStickX, g_PortGotoStickY;
        if (idx == 0 && g_PortGotoActive)
        {
            pad->stick_x = (s8) g_PortGotoStickX;
            pad->stick_y = (s8) g_PortGotoStickY;
        }
    }
    if (s_SkipIntro && idx == 0)
    {   /* GE_SKIPINTRO=1: tap A through the mission intro cameras
         * (2-tick presses, one per ~2/3s, first 15s only - stops
         * before it could cycle weapons in gameplay) */
        static u32 sitick;
        u32 t = sitick++;
        if (t > 60u && t < 900u && (t % 40u) < 2u)
        {
            pad->button |= CONT_A;
        }
    }
    if (spdrive && idx == 0 && !mpdrive)
    {
        static u32 sptick;
        u32 phase = sptick++ % 300u;
        if (spdrive == 2)
        {
            pad->stick_x = 55;
        }
        else if (spdrive == 3)
        {   /* GE_DRIVE=3: stand still, hold fire 2s of every 3s
             * (GE_DRIVETAP=1: tap it, 6 polls on / 6 off, for a semi-auto gun) */
            static s32 tap = -1;
            portEnvIs1("GE_DRIVETAP", &tap);
            if (phase % 180u < 120u && (!tap || (phase % 12u) < 6u))
            {
                pad->button |= CONT_G;
            }
        }
        else if (spdrive == 6)
        {   /* GE_DRIVE=6: aim sweep (libultra_shim.c's twin) - hold R, the
             * stick walks the crosshair round a square, fire bursts */
            const u32 q = (phase / 75u) & 3u;
            pad->button |= CONT_R;
            pad->stick_x = (q == 0u) ? 60 : (q == 2u) ? -60 : 0;
            pad->stick_y = (q == 1u) ? 60 : (q == 3u) ? -60 : 0;
            if (phase % 60u < 20u)
            {
                pad->button |= CONT_G;
            }
        }
        else if (spdrive == 4)
        {   /* GE_DRIVE=4: stand still, then back straight up (facing kept) -
             * GE_DRIVEBACK="from,len" in polls, default 600,240 */
            static s32 from = -1, len;
            if (from < 0)
            {
                const char *b = getenv("GE_DRIVEBACK");
                from = 600; len = 240;
                if (b != NULL) sscanf(b, "%d,%d", &from, &len);
            }
            if (sptick > (u32) from && sptick <= (u32) (from + len))
            {
                pad->stick_y = -70;
            }
        }
        else
        {
            pad->stick_y = 70;
            pad->stick_x = (phase < 40u) ? 35 : 0;
        }
    }
    if (mpdrive)
    {
        /* Wander: hold forward and let wall-sliding funnel players through
         * doorways, with brief per-pad turn bursts (random direction,
         * deterministic LCG) so players spread out and keep crossing
         * portals. Fire is held for the first 3s of each 5s cycle, and one
         * A tap and one B tap land per 10s cycle (weapon cycling,
         * reload/door churn). */
        static u32 tick[INPUT_MAX_PADS];
        static s8 turndir[INPUT_MAX_PADS];
        static u32 rng = 0x12345675u;
        u32 t = tick[idx]++ + (u32) idx * 137u;
        u32 phase = t % 300u;
        u32 phase10 = t % 600u;
        if (phase == 0u || turndir[idx] == 0)
        {                                           /* new cycle: 50/50 left/right */
            rng = rng * 1664525u + 1013904223u;
            turndir[idx] = ((rng >> 16) & 1u) ? 45 : -45;
        }
        pad->stick_y = 70;                          /* run forward */
        pad->stick_x = (phase < 70u) ? turndir[idx] : 0; /* turn burst */
        if (phase < 180u)
        {
            pad->button |= CONT_G;                  /* Z: hold fire 3s of every 5s */
        }
        if (phase10 < 3u)
        {
            pad->button |= CONT_A;                  /* A tap, once per 10s */
        }
        else if (phase10 >= 300u && phase10 < 303u)
        {
            pad->button |= CONT_B;                  /* B tap, 5s after the A tap */
        }
    }
}

/** portInputPadMerge for a raphnet adapter channel. */
static void inputMergeRaphnet(s32 idx, OSContPad *pad)
{
    /* raphnet RAW: the adapter returns the real N64 poll response (CONT_*
     * button word, signed N64-unit stick), so there is nothing to
     * translate. Calibrated mode may still remap the octagon on top (values
     * x256, same convention as padN_calib). */
    u16 rbtn;
    s8 rx8, ry8;

    if (portRaphnetPoll(s_PadRaphnet[idx] - 1, &rbtn, &rx8, &ry8) == 1)
    {
        pad->button |= rbtn;
        if (s_PadStickMode[idx] == STICKMODE_CALIBRATED && s_PadCalibSet[idx])
        {
            inputCalibApply(idx, (s32) rx8 * 256, (s32) ry8 * 256, pad);
        }
        else
        {
            if (rx8 != 0) pad->stick_x = rx8;
            if (ry8 != 0) pad->stick_y = ry8;
        }
    }
}

/** portInputPadMerge for a slot with a custom or seeded map. */
static void inputMergeMapped(s32 idx, OSContPad *pad)
{
    /* Custom per-slot map (midas.ini padN_* from the launcher), or the
     * built-in layout seeded from the controller's SDL bindings
     * (inputDefaultTokens): evaluated raw through the joystick, and a
     * mapped pad with a custom map reads the same way. */
    SDL_Joystick *joy = (s_Joys[idx] != NULL) ? s_Joys[idx] : SDL_GetGamepadJoystick(s_Pads[idx]);
    u16 jb = 0;
    s32 v;
    int i;
    s32 clx = 0, cly = 0;  /* the Look stick, N64 units */
    int chaslook = 0;
    s32 dmove[2] = { 0, 0 }; /* digital move_* / look_* rows, +/-85 or 0 */
    s32 dlook[2] = { 0, 0 };

    { /* Twin stick: the Look stick is padN_look_x/y (default right stick).
       * An unbound Look stick means "not twin-stick capable", so the N64
       * Controller layout (C stick bound to C buttons) stays a digital-C
       * 1.x pad. */
        PadMapEntry *ex = &s_PadMap[idx][PM_LOOK_X];
        PadMapEntry *ey = &s_PadMap[idx][PM_LOOK_Y];
        /* each axis on its own: unbinding Look Up/Down clears look_y
         * only, and the pair test then lost Turn as well */
        /* ...and only an axis the device HAS: an old launcher wrote the
         * fallback's a2+/a3- for a 2-axis adapter, which then counted as
         * twin-stick and was promoted to 2.2 with nothing to turn */
        if (ex->kind == 'a' && inputMapAxis(idx, ex->idx) < SDL_GetNumJoystickAxes(joy))
        {
            s32 ax = SDL_GetJoystickAxis(joy, inputMapAxis(idx, ex->idx)) * (ex->dir < 0 ? -1 : 1);
            /* captured direction = positive N64: look_x RIGHT, look_y UP */
            clx = inputStickN64(inputAxisScaleLook(ax));
            chaslook = 1;
        }
        if (ey->kind == 'a' && inputMapAxis(idx, ey->idx) < SDL_GetNumJoystickAxes(joy))
        {
            s32 ay = SDL_GetJoystickAxis(joy, inputMapAxis(idx, ey->idx)) * (ey->dir < 0 ? -1 : 1);
            cly = inputStickN64(inputAxisScaleLook(ay));
            chaslook = 1;
        }
    }

    for (i = 0; i < PM_STICK_X; i++)
    {
        PadMapEntry *e = &s_PadMap[idx][i];
        if (inputLatchArmed(s_PadRightCMute[idx]) && i >= PM_CUP && i <= PM_CRIGHT)
        {   /* the game is reading the right stick as analog this tick:
             * no axis entry presses C, primary OR alternate (the
             * raw seed puts the C stick on the C rows as alternates) */
            int a2;
            int down = (e->kind != 'a') && inputEntryDown(joy, idx, e);

            for (a2 = 0; !down && a2 < PM_MAX_ALT; a2++)
            {
                down = (s_PadMapAlt[idx][i][a2].kind != 'a') && inputEntryDown(joy, idx, &s_PadMapAlt[idx][i][a2]);
            }
            if (down)
            {
                jb |= sPadMapMask[i];
            }
            continue;
        }
        if (inputControlDown(joy, idx, i))
        {
            jb |= sPadMapMask[i];
        }
    }
    jb &= (u16) ~inputPortModeN64Drop(idx);   /* port mode: Port binds only */
    pad->button |= jb;

    for (i = PM_MOVE_UP; i <= PM_PORT_LAST; i++)
    { /* digital movement + Port suite actions bound on this controller
       * (primary token or any alternate) */
        if (inputN64ModePortDrop(idx, i) || !inputControlDown(joy, idx, i))
        {
            continue;
        }
        switch (i)
        {
        case PM_MOVE_UP:    dmove[1] = N64_STICK_REACH;  break;
        case PM_MOVE_DOWN:  dmove[1] = -N64_STICK_REACH; break;
        case PM_MOVE_LEFT:  dmove[0] = -N64_STICK_REACH; break;
        case PM_MOVE_RIGHT: dmove[0] = N64_STICK_REACH;  break;
        case PM_LOOK_UP:    dlook[1] = N64_STICK_REACH;  break;
        case PM_LOOK_DOWN:  dlook[1] = -N64_STICK_REACH; break;
        case PM_LOOK_LEFT:  dlook[0] = -N64_STICK_REACH; break;
        case PM_LOOK_RIGHT: dlook[0] = N64_STICK_REACH;  break;
        default:
            if (i >= PM_PORT_FIRST)
            {
                portJoyPortPadDown(idx, i - PM_PORT_FIRST); /* -> joy_port.c, this slot */
            }
            break;
        }
    }
    /* a digital Look press overrides the Look stick on that axis */
    if (dlook[0] != 0 || dlook[1] != 0)
    {
        if (dlook[0] != 0) clx = dlook[0];
        if (dlook[1] != 0) cly = dlook[1];
        chaslook = 1;
    }

    if (s_PadMap[idx][PM_STICK_X].kind == 'a'
        && s_PadMap[idx][PM_STICK_Y].kind == 'a')
    {
        if (s_PadStickMode[idx] == STICKMODE_CALIBRATED && s_PadCalibSet[idx])
        {
            /* calibrated: raw axis pair through the measured octagon -
             * orientation lives in the measurements, tokens pick axes */
            inputCalibApply(idx,
                            SDL_GetJoystickAxis(joy, inputMapAxis(idx, s_PadMap[idx][PM_STICK_X].idx)),
                            SDL_GetJoystickAxis(joy, inputMapAxis(idx, s_PadMap[idx][PM_STICK_Y].idx)),
                            pad);
            if (chaslook)
            {
                inputTwinCommit(idx, pad, pad->stick_x, pad->stick_y, clx, cly, 1);
            }
            return;
        }
        if (s_PadStickMode[idx] == STICKMODE_RAW)
        {
            /* raw 1:1 (raphnet-class): the adapter reports true N64
             * units across the SDL range - /256 recovers them exactly;
             * no deadzone, no reshaping, 45-degree diagonals kept */
            s32 rvx = SDL_GetJoystickAxis(joy, inputMapAxis(idx, s_PadMap[idx][PM_STICK_X].idx));
            s32 rvy = SDL_GetJoystickAxis(joy, inputMapAxis(idx, s_PadMap[idx][PM_STICK_Y].idx));
            if (s_PadMap[idx][PM_STICK_X].dir < 0) rvx = -rvx;
            if (s_PadMap[idx][PM_STICK_Y].dir < 0) rvy = -rvy;
            rvx = inputRawUnits(rvx); /* clamped: -32768 would wrap the s8 */
            rvy = inputRawUnits(rvy);
            if (rvx != 0) pad->stick_x = (s8) rvx;
            if (rvy != 0) pad->stick_y = (s8) rvy;
            if (chaslook)
            {
                inputTwinCommit(idx, pad, rvx, rvy, clx, cly, 1);
            }
            return;
        }
    }

    {
        s32 mv[2] = { 0, 0 }; /* the Move stick, N64 units */
        for (i = PM_STICK_X; i <= PM_STICK_Y; i++)
        {
            PadMapEntry *e = &s_PadMap[idx][i];
            if (e->kind != 'a')
            {
                continue;
            }
            v = SDL_GetJoystickAxis(joy, inputMapAxis(idx, e->idx));
            if (e->dir < 0)
            {
                v = -v; /* captured direction = positive N64 (up/right) */
            }
            mv[i - PM_STICK_X] = inputStickN64(inputAxisScale(v));
        }
        inputCircleToOctagon(&mv[0], &mv[1]);   /* a round stick's full diagonal reaches the N64 corner */
        /* a digital Move press overrides the Move stick on that axis
         * (raw / calibrated stick modes above ignore these rows) */
        if (dmove[0] != 0) mv[0] = dmove[0];
        if (dmove[1] != 0) mv[1] = dmove[1];
        s_PadDigMove[idx][0] = (s8) ((dmove[0] > 0) - (dmove[0] < 0));
        s_PadDigMove[idx][1] = (s8) ((dmove[1] > 0) - (dmove[1] < 0));
        if (chaslook)
        {
            inputTwinCommit(idx, pad, mv[0], mv[1], clx, cly, 0);
        }
        else
        {
            if (mv[0] != 0) pad->stick_x = (s8) mv[0];
            if (mv[1] != 0) pad->stick_y = (s8) mv[1];
        }
    }
}

/** portInputPadMerge for an unmapped joystick with no map: the fixed raw layout. */
static void inputMergeRawJoy(s32 idx, OSContPad *pad)
{
    /* Raw (unmapped DInput) fallback, fixed layout: axes 0/1 = stick, axes
     * 2/3 -> C buttons, hat 0 = D-pad, buttons 0..9 = A B Z Start L R C-up
     * C-down C-left C-right. Keep in step with sPadRawFallback, which
     * spells it out for the readback and seed. */
    SDL_Joystick *joy = s_Joys[idx];
    u16 jb = 0;
    s32 jlx, jly;
    s32 jlookx = 0, jlooky = 0; /* twin stick: axes 2/3 as the Look stick */
    int jhaslook = 0;
    u8 hat;
    int jsw; /* swap_sticks: axes 2/3 are the Move stick, 0/1 the Look stick */

    if (joy == NULL)
    {
        return;
    }
    jsw = (s_PadSwapOpt[idx] && SDL_GetNumJoystickAxes(joy) >= 4);

    if (SDL_GetJoystickButton(joy, 0)) jb |= CONT_A;
    if (SDL_GetJoystickButton(joy, 1)) jb |= CONT_B;
    if (SDL_GetJoystickButton(joy, 2)) jb |= CONT_G;     /* Z: fire */
    if (SDL_GetJoystickButton(joy, 3)) jb |= CONT_START;
    if (SDL_GetJoystickButton(joy, 4)) jb |= CONT_L;
    if (SDL_GetJoystickButton(joy, 5)) jb |= CONT_R;
    if (SDL_GetJoystickButton(joy, 6)) jb |= CONT_E;     /* C up */
    if (SDL_GetJoystickButton(joy, 7)) jb |= CONT_D;     /* C down */
    if (SDL_GetJoystickButton(joy, 8)) jb |= CONT_C;     /* C left */
    if (SDL_GetJoystickButton(joy, 9)) jb |= CONT_F;     /* C right */

    hat = SDL_GetJoystickHat(joy, 0);
    if (hat & SDL_HAT_UP)    jb |= CONT_UP;
    if (hat & SDL_HAT_DOWN)  jb |= CONT_DOWN;
    if (hat & SDL_HAT_LEFT)  jb |= CONT_LEFT;
    if (hat & SDL_HAT_RIGHT) jb |= CONT_RIGHT;

    if (SDL_GetNumJoystickAxes(joy) >= 4)
    {
        s32 jrx = SDL_GetJoystickAxis(joy, jsw ? 0 : 2);
        s32 jry = SDL_GetJoystickAxis(joy, jsw ? 1 : 3);
        /* twin stick: axes 2/3 double as the analog Look stick */
        jlookx = inputStickN64(inputAxisScaleLook(jrx));
        jlooky = inputStickN64(-inputAxisScaleLook(jry));
        jhaslook = 1;
        if (!inputLatchArmed(s_PadRightCMute[idx]))
        {
            if (jrx < -INPUT_AXIS_PRESS) jb |= CONT_C;
            if (jrx > +INPUT_AXIS_PRESS) jb |= CONT_F;
            if (jry < -INPUT_AXIS_PRESS) jb |= CONT_E;
            if (jry > +INPUT_AXIS_PRESS) jb |= CONT_D;
        }
    }

    pad->button |= jb;

    if (s_PadStickMode[idx] == STICKMODE_CALIBRATED && s_PadCalibSet[idx])
    {
        inputCalibApply(idx, SDL_GetJoystickAxis(joy, jsw ? 2 : 0),
                        SDL_GetJoystickAxis(joy, jsw ? 3 : 1), pad);
        return;
    }
    if (s_PadStickMode[idx] == STICKMODE_RAW)
    {
        s32 rvx = inputRawUnits(SDL_GetJoystickAxis(joy, jsw ? 2 : 0));
        s32 rvy = inputRawUnits(-(s32) SDL_GetJoystickAxis(joy, jsw ? 3 : 1));
        if (rvx != 0) pad->stick_x = (s8) rvx;
        if (rvy != 0) pad->stick_y = (s8) rvy;
        return;
    }

    jlx = inputAxisScale(SDL_GetJoystickAxis(joy, jsw ? 2 : 0));
    jly = inputAxisScale(SDL_GetJoystickAxis(joy, jsw ? 3 : 1));
    {   /* round stick -> N64 octagon, as the seeded-map path does: the
         * same push walked diagonals ~8% slower until any rebind */
        s32 mx = inputStickN64(jlx);
        s32 my = inputStickN64(-jly);

        inputCircleToOctagon(&mx, &my);
        if (jhaslook)
        {
            inputTwinCommit(idx, pad, mx, my, jlookx, jlooky, 0);
        }
        else
        {
            if (mx != 0)
            {
                pad->stick_x = (s8) mx;
            }
            if (my != 0)
            {
                pad->stick_y = (s8) my;
            }
        }
    }
}

/**
 * portInputPadMerge for an SDL gamepad with neither a custom nor a seeded map:
 * the fixed N64-flavoured map (see file header).
 */
static void inputMergeGamepadFixed(s32 idx, OSContPad *pad)
{
    SDL_Gamepad *ctrl;
    u16 buttons = 0;
    s32 lx, ly, rx, ry;
    SDL_GamepadAxis mvx, mvy, lkx, lky; /* swap_sticks: which physical stick is Move / Look */

    ctrl = s_Pads[idx];

    /* buttons: fixed N64-flavored map (see file header) */
    if (SDL_GetGamepadButton(ctrl, SDL_GAMEPAD_BUTTON_SOUTH))             buttons |= CONT_A;
    if (SDL_GetGamepadButton(ctrl, SDL_GAMEPAD_BUTTON_WEST))             buttons |= CONT_A;
    if (SDL_GetGamepadButton(ctrl, SDL_GAMEPAD_BUTTON_EAST))             buttons |= CONT_B;
    if (SDL_GetGamepadButton(ctrl, SDL_GAMEPAD_BUTTON_NORTH))             buttons |= CONT_B;
    if (SDL_GetGamepadButton(ctrl, SDL_GAMEPAD_BUTTON_START))         buttons |= CONT_START;
    if (SDL_GetGamepadButton(ctrl, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER))  buttons |= CONT_L;
    if (SDL_GetGamepadButton(ctrl, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER)) buttons |= CONT_R;
    if (SDL_GetGamepadButton(ctrl, SDL_GAMEPAD_BUTTON_DPAD_UP))       buttons |= CONT_UP;
    if (SDL_GetGamepadButton(ctrl, SDL_GAMEPAD_BUTTON_DPAD_DOWN))     buttons |= CONT_DOWN;
    if (SDL_GetGamepadButton(ctrl, SDL_GAMEPAD_BUTTON_DPAD_LEFT))     buttons |= CONT_LEFT;
    if (SDL_GetGamepadButton(ctrl, SDL_GAMEPAD_BUTTON_DPAD_RIGHT))    buttons |= CONT_RIGHT;

    if (SDL_GetGamepadAxis(ctrl, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) > s_OptTrigThreshold) buttons |= CONT_G; /* Z: fire */
    if (SDL_GetGamepadAxis(ctrl, SDL_GAMEPAD_AXIS_LEFT_TRIGGER)  > s_OptTrigThreshold) buttons |= CONT_R; /* aim */

    /* swap_sticks: the Move stick becomes the right one and the Look stick -
     * with the C emulation that rides on it - the left one */
    mvx = s_PadSwapOpt[idx] ? SDL_GAMEPAD_AXIS_RIGHTX : SDL_GAMEPAD_AXIS_LEFTX;
    mvy = s_PadSwapOpt[idx] ? SDL_GAMEPAD_AXIS_RIGHTY : SDL_GAMEPAD_AXIS_LEFTY;
    lkx = s_PadSwapOpt[idx] ? SDL_GAMEPAD_AXIS_LEFTX  : SDL_GAMEPAD_AXIS_RIGHTX;
    lky = s_PadSwapOpt[idx] ? SDL_GAMEPAD_AXIS_LEFTY  : SDL_GAMEPAD_AXIS_RIGHTY;

    lx = inputAxisScale(SDL_GetGamepadAxis(ctrl, mvx));
    ly = inputAxisScale(SDL_GetGamepadAxis(ctrl, mvy));
    rx = SDL_GetGamepadAxis(ctrl, lkx);
    ry = SDL_GetGamepadAxis(ctrl, lky);

    if (!inputLatchArmed(s_PadRightCMute[idx]))
    {
        if (rx < -INPUT_AXIS_PRESS) buttons |= CONT_C;  /* C left */
        if (rx > +INPUT_AXIS_PRESS) buttons |= CONT_F;  /* C right */
        if (ry < -INPUT_AXIS_PRESS) buttons |= CONT_E;  /* C up */
        if (ry > +INPUT_AXIS_PRESS) buttons |= CONT_D;  /* C down */
    }

    pad->button |= buttons;

    if (s_PadStickMode[idx] == STICKMODE_RAW)
    {
        /* raw 1:1 (raphnet-class adapter that happens to be mapped) */
        s32 rvx = inputRawUnits(SDL_GetGamepadAxis(ctrl, mvx));
        s32 rvy = inputRawUnits(-(s32) SDL_GetGamepadAxis(ctrl, mvy));
        if (rvx != 0) pad->stick_x = (s8) rvx;
        if (rvy != 0) pad->stick_y = (s8) rvy;
        inputTwinCommit(idx, pad, rvx, rvy,
                        inputStickN64(inputAxisScaleLook(rx)), inputStickN64(-inputAxisScaleLook(ry)), 1);
        return;
    }

    /* Scale 32767 to the N64's +/-85 cardinal reach (SDL Y+ is down);
     * portInputStickGate bounds diagonals afterwards. Move is the left stick,
     * Look the right stick; the style swap happens in inputTwinCommit. */
    {
        s32 mx = inputStickN64(lx);
        s32 my = inputStickN64(-ly);

        inputCircleToOctagon(&mx, &my);   /* a round stick's full diagonal reaches the N64 corner */
        inputTwinCommit(idx, pad, mx, my,
                        inputStickN64(inputAxisScaleLook(rx)), inputStickN64(-inputAxisScaleLook(ry)), 0);
    }
}

void portInputPadMerge(s32 idx, OSContPad *pad)
{
    if (idx >= 0 && idx < INPUT_MAX_PADS)
    {
        s_PadDigMove[idx][0] = 0;   /* this poll's answer, set below if a move row is down */
        s_PadDigMove[idx][1] = 0;
    }

    if (idx < 0 || idx >= INPUT_MAX_PADS || pad == NULL)
    {
        return;
    }
    {   /* A stall (window drag, Alt+Enter, GPU hitch) must not expire the twin
         * latches, since the tick that re-arms them never ran. A latch live at
         * the last merge ages at most 50 ms per merge, never beyond one fresh
         * arm. */
        static Uint32 s_LastMerge[INPUT_MAX_PADS];
        const Uint32 now = SDL_GetTicks();

        if (s_LastMerge[idx] != 0 && (Sint32) (now - s_LastMerge[idx]) > 50)
        {
            Uint32 *const latch[2] = { &s_PadRightCMute[idx], &s_PadSwapSticks[idx] };
            const Uint32 slip = now - s_LastMerge[idx] - 50;
            int k;

            for (k = 0; k < 2; k++)
            {
                if (*latch[k] != 0 && (Sint32) (*latch[k] - s_LastMerge[idx]) > 0)
                {
                    *latch[k] += slip;
                    if ((Sint32) (*latch[k] - now) > PORT_TWIN_LATCH_MS)
                    {
                        *latch[k] = now + PORT_TWIN_LATCH_MS;
                    }
                }
            }
        }
        s_LastMerge[idx] = now;
    }
    inputP1ClaimPoll(idx);   /* intro only, and it records rather than acts */
    if (idx == 0)
    {
        inputPadBindHarness();     /* GE_PADBIND, a no-op without it */
        inputPadLayoutHarness();   /* GE_PADLAYOUT, likewise */
    }

    if (inputPadCaptureBlanks(idx) || portInputAssignActive())
    {   /* While rebinding this pad, or while any player is being assigned a
         * device by a button press, it drives nothing, or the button being
         * captured would also confirm the menu row underneath. */
        inputPadBlankBegin(idx);
        inputPadBlankNeutral(idx);
        return;
    }
    {   /* ...and for a moment AFTER, because the button or trigger that was
         * just bound is still held and now means what it was bound to. A
         * trigger held through the capture would otherwise fire its new
         * action on every poll. */
        extern s32 portBindCooldownActive(void);

        if (portBindCooldownActive())
        {
            inputPadBlankBegin(idx);
            inputPadBlankNeutral(idx);
            return;
        }
    }
    if (inputPadBlankHeld(idx))
    {
        inputPadBlankNeutral(idx);
        return;
    }
    if (s_PadCapHold.slot == idx)
    {   /* After a rebind capture, nothing from this pad reaches the game until
         * the captured control reads up. Otherwise a held trigger becomes
         * Fire/menu-confirm, re-arms the same row, and its release gets bound
         * as a second binding. */
        SDL_Joystick *hj = (s_Joys[idx] != NULL) ? s_Joys[idx]
                         : (s_Pads[idx] != NULL) ? SDL_GetGamepadJoystick(s_Pads[idx]) : NULL;

        if (hj != NULL && inputEntryDown(hj, idx, &s_PadCapHold.entry))
        {
            inputPadBlankNeutral(idx);
            return;
        }
        s_PadCapHold.slot = -1;
    }
    inputGyroHoldPoll(idx);   /* padN_gyro=hold: the button, read like any mapped control */
    { /* hotplug hunt (see s_OptRawInput): a handle SDL considers gone while
       * we still hold it means a device left WITHOUT a REMOVED event
       * reaching us - the slot reads neutral forever. Say so once. */
        int dead = (s_Pads[idx] != NULL && !SDL_GamepadConnected(s_Pads[idx]))
                || (s_Joys[idx] != NULL && !SDL_JoystickConnected(s_Joys[idx]));
        if (dead && !s_PadZombieLogged[idx])
        {
            s_PadZombieLogged[idx] = 1;
            portConLogf("ge: input: player %d handle DETACHED with no REMOVED event - slot is dead until a hotplug\n", idx + 1);
        }
        else if (!dead)
        {
            s_PadZombieLogged[idx] = 0;
        }
    }
    s_PadHasRight[idx] = 0; /* set again below by whichever path has a right stick */
    /* the twin-stick latches are time-based deadlines now - nothing to
     * decrement per poll (see PORT_TWIN_LATCH_MS) */

    inputMergeHarness(idx, pad);   /* GE_MPDRIVE / GE_DRIVE / GE_SKIPINTRO / GE_GOTO, a no-op without them */

    if (s_PadRaphnet[idx] != 0)
    {
        inputMergeRaphnet(idx, pad);
        return;
    }

    if ((s_PadMapCustom[idx] || s_PadMapSeeded[idx])
        && (s_Joys[idx] != NULL || s_Pads[idx] != NULL))
    {
        inputMergeMapped(idx, pad);
        return;
    }

    if (s_Pads[idx] == NULL)
    {
        inputMergeRawJoy(idx, pad);
        return;
    }
    inputMergeGamepadFixed(idx, pad);
}

/**
 * GADGET SWITCH chord (see s_PadGadgetSwitch): called for every slot right
 * after portInputPadMerge and before the joy_port commit, on the merged pad
 * word, so it covers every backend and the next_inventory press latches on this
 * poll.
 */
void portInputPadGadgetChord(s32 idx, OSContPad *pad)
{
    u16 b, prev;

    if (idx < 0 || idx >= INPUT_MAX_PADS || pad == NULL)
    {
        return;
    }
    b = pad->button;
    prev = s_ChordPrevBtn[idx];
    s_ChordPrevBtn[idx] = b;
    if (s_PadLrClassic[idx] && portInputPadIsN64(idx))
    {   /* L+R held half a second = classic_toggle, once per hold (see
         * s_PadLrClassic); the buttons themselves still reach the game */
        if ((b & CONT_L) && (b & CONT_R))
        {
            if (s_PadLrSince[idx] == 0)
            {
                s_PadLrSince[idx] = SDL_GetTicks() | 1u;
                s_PadLrFired[idx] = 0;
            }
            else if (!s_PadLrFired[idx] && (Sint32) (SDL_GetTicks() - s_PadLrSince[idx]) >= PADCHORD_LR_MS)
            {
                s_PadLrFired[idx] = 1;
                portJoyPortPadDown(idx, PM_PORT_CLASSIC_TOGGLE);
            }
        }
        else
        {
            s_PadLrSince[idx] = 0;
        }
    }
    /* the same gate the menus use to show the row: in Port mode it is hidden,
     * so it must not act either - B+Z ate the shot with no way to turn it
     * off in game */
    if (!s_PadGadgetSwitch[idx] || !portInputPadIsN64(idx))
    {
        s_ChordZMasked[idx] = 0;
        return;
    }
    if (s_ChordZMasked[idx])
    {
        /* the Z that switched stays swallowed until it comes back up */
        if (b & CONT_G)
        {
            pad->button &= ~CONT_G;
        }
        else
        {
            s_ChordZMasked[idx] = 0;
        }
        return;
    }
    if ((b & CONT_B) && (b & CONT_G) && !(prev & CONT_G))
    {
        /* B held, Z just landed: next gadget, no shot */
        s_ChordZMasked[idx] = 1;
        pad->button &= ~CONT_G;
        portJoyPortPadDown(idx, PM_PORT_NEXT_INV);
    }
}

/* ---- twin stick (joy_port.c portJoyTwinStick*) ------------------------- */

/** 1 = pad idx has an analog right stick and twin_stick=1 (raphnet / absent pads: 0). */
s32 portInputPadTwinStickCapable(s32 idx)
{
    if (idx < 0 || idx >= INPUT_MAX_PADS)
    {
        return 0;
    }
    /* A pad with a right stick is always twin-stick capable. What that means is
     * the mode's call: the Look stick in port mode, or the control-style row
     * deciding whether 1.x is promoted to 2.2 in n64 mode. */
    return s_PadHasRight[idx];
}

/**
 * The right stick of pad idx in N64 units (+/-85, up/right positive) as the 2.x
 * "second controller" stick. muteC = 1 while the game consumes it as analog; it
 * holds right-stick C emulation off and expires on its own once the game stops
 * asking.
 */
s32 portInputPadTwinStick(s32 idx, s8 *x, s8 *y, s32 muteC, s32 lookOnPad1)
{
    if (!portInputPadTwinStickCapable(idx))
    {
        return 0;
    }
    *x = s_PadRightX[idx];
    *y = s_PadRightY[idx];
    if (muteC)
    {
        s_PadRightCMute[idx] = SDL_GetTicks() + PORT_TWIN_LATCH_MS; /* time-based: poll budgets broke at uncapped tick/fps */
        if (lookOnPad1)
        {
            /* 2.2 / 2.4: pad 1 is the LOOK pad - feed its stick from the Look
             * stick and hand the Move stick back as the second pad (next
             * merge; same self-expiring deadline, so menus keep Move on pad 1) */
            s_PadSwapSticks[idx] = SDL_GetTicks() + PORT_TWIN_LATCH_MS;
        }
    }
    return 1;
}

/**
 * Console open (osContGetReadData skips portInputPadMerge): zero the caches the
 * game reads beside the pad (second-pad/Look stick, digital Move) so the last
 * deflection doesn't keep steering Bond. The swap/C-mute latches are held as
 * they stood.
 */
void portInputPadNeutral(s32 idx)
{
    if (idx < 0 || idx >= INPUT_MAX_PADS)
    {
        return;
    }
    /* the console is a blank like the others: a button held across the
     * close must read let go before it counts, or it lands as a fresh
     * press - player 2's held START opened their pause menu */
    inputPadBlankBegin(idx);
    s_PadRightX[idx] = 0;
    s_PadRightY[idx] = 0;
    s_PadDigMove[idx][0] = 0;
    s_PadDigMove[idx][1] = 0;
    /* Hold the twin latches as they stood when the prompt opened, since nothing
     * re-arms them while the console is up and an expired swap would put Move
     * on the Look pad. One that had already run out stays out. */
    if (inputLatchArmed(s_PadRightCMute[idx])) s_PadRightCMute[idx] = SDL_GetTicks() + PORT_TWIN_LATCH_MS;
    if (inputLatchArmed(s_PadSwapSticks[idx])) s_PadSwapSticks[idx] = SDL_GetTicks() + PORT_TWIN_LATCH_MS;
}

/**
 * N64 stick gate: a real N64 stick tops out at 85 on cardinals and 65 per axis
 * on diagonals, while PC sources are square-gate (keyboard corners hit 85,85).
 * Clamps each axis to +/-85, then scales the vector so |x|+|y| <= 130 (the
 * diagonal vertex 65,65). Applied to the final merged pad in osContGetReadData;
 * demo playback bypasses it because recorded N64 data is already gate-shaped.
 */
void portInputStickGate(OSContPad *pad, s32 slot)
{
    s32 x = pad->stick_x;

    /* raw and calibrated slots bypass the gate: raw IS the real stick
     * (clipping it would defeat the point), calibrated output is already
     * inside the ideal octagon by construction. */
    if (slot >= 0 && slot < INPUT_MAX_PADS
        && s_PadStickMode[slot] != STICKMODE_SCALED)
    {
        return;
    }

    s32 y = pad->stick_y;
    s32 ax = (x < 0) ? -x : x;
    s32 ay = (y < 0) ? -y : y;
    s32 sum;

    if (ax > N64_STICK_REACH)
    {
        x = (x < 0) ? -N64_STICK_REACH : N64_STICK_REACH;
        ax = N64_STICK_REACH;
    }
    if (ay > N64_STICK_REACH)
    {
        y = (y < 0) ? -N64_STICK_REACH : N64_STICK_REACH;
        ay = N64_STICK_REACH;
    }

    sum = ax + ay;
    if (sum > N64_STICK_DIAG_SUM)
    {
        x = x * N64_STICK_DIAG_SUM / sum;
        y = y * N64_STICK_DIAG_SUM / sum;
    }

    pad->stick_x = (s8) x;
    pad->stick_y = (s8) y;
}

/* ---- rumble (motor_stub.c routes here) ---------------------------------- */

/** Per-slot "rumble pak inserted" (midas.ini padN_rumble, launcher checkbox):
 * the shim reports CONT_CARD_ON from this, which is what arms joy.c's
 * rumble state machine for that player. */
s32 portInputPakPresent(s32 slot)
{
    if (slot < 0 || slot >= INPUT_MAX_PADS)
    {
        return 0;
    }
    return s_OptRumble && s_PadRumbleOn[slot];
}

/* RUMBLE ACROSS A FOCUS CHANGE (Murk 2026-11-08: "when I alt tab back into
 * the game the controllers all vibrate"). The game never starts a motor on a
 * focus change; Windows does: the XInput / Windows.Gaming.Input driver hands
 * vibration to the foreground app only, drops a stop sent while the game is
 * in the background, and replays the last level it was given when the game
 * gets the focus back. So on every focus change each open pad gets an
 * explicit all-off (body motors and triggers) from the sim thread, and the
 * game's own Rumble Pak state is forgotten so its next start is sent afresh.
 * GE_RUMBLELOG=1 logs the focus changes and every motor start / stop. */
static s32 inputRumbleLog(void)
{
    static s32 v = -1;

    return portEnvTruthy("GE_RUMBLELOG", &v);
}

/* THE STUCK MOTOR (Murk 2026-12-14: pads rumble across an alt-tab "until I alt tab back in and
 * cause the controller to rumble using an in game method"). Read from SDL 3.4.18's sources:
 *  - its RAWINPUT driver (an Xbox pad's default on Windows) sends BODY rumble through XInput,
 *    but through Windows.Gaming.Input while a TRIGGER rumble runs, and trigger rumble always
 *    through WGI - as one {left, right, left trigger, right trigger} set that carries the body
 *    levels saved from the last body call (SDL_rawinputjoystick.c RAWINPUT_JoystickRumble*);
 *  - so a shot = body start (XInput), trigger pulse start (WGI: body ON + trigger), the pulse
 *    ends (WGI: body still ON), body stop (XInput only). The motors stop, but WGI is left
 *    holding "body ON" for this app, and Windows applies an app's WGI vibration by focus;
 *  - SDL_RumbleJoystick skips a call that repeats the levels it last sent, so every later
 *    stop of ours (the focus hush below too) never reached a driver: only a fresh start and
 *    stop - an in-game rumble - did.
 * The cure: once a body stop has gone out with no trigger pulse running, WGI's set is written
 * as zeros - a trigger level of 1 / 65535 (not felt) then 0, two calls SDL cannot skip. */
extern Uint64 s_PadTrigRumbleEnd[INPUT_MAX_PADS];   /* input_padfx.c */
extern int inputPadHasTrigRumble(int slot);

static void inputRumbleWgiFlush(int slot)
{
    if (slot < 0 || slot >= INPUT_MAX_PADS || s_Pads[slot] == NULL || !inputPadHasTrigRumble(slot)
        || SDL_GetTicks() < s_PadTrigRumbleEnd[slot])
    {
        return;   /* (a pulse still running: SDL sends the body stop through WGI itself, and the pulse's end zeroes the set) */
    }
    (void) SDL_RumbleGamepadTriggers(s_Pads[slot], 1, 1, 0);
    (void) SDL_RumbleGamepadTriggers(s_Pads[slot], 0, 0, 0);
}

static void inputRumbleHushTick(void)
{
    const int why = SDL_GetAtomicInt(&s_RumbleHushPending);
    int slot;

    if (why == 0)
    {
        return;
    }
    SDL_SetAtomicInt(&s_RumbleHushPending, 0);
    for (slot = 0; slot < INPUT_MAX_PADS; slot++)
    {
        if (s_Pads[slot] != NULL)
        {
            /* a level SDL has not just sent, then off: the stop reaches the driver whatever
             * SDL believes (it skips a repeat), and the WGI set is zeroed with it */
            (void) SDL_RumbleGamepad(s_Pads[slot], 1, 1, 0);
            (void) SDL_RumbleGamepad(s_Pads[slot], 0, 0, 0);
            s_PadTrigRumbleEnd[slot] = 0;
            inputRumbleWgiFlush(slot);
        }
        else if (s_Joys[slot] != NULL)
        {
            (void) SDL_RumbleJoystick(s_Joys[slot], 0, 0, 0);
        }
    }
    {   /* joy.c: a motor it thinks is running is not, so its next start goes out */
        extern void joyRumbleForget(void);
        joyRumbleForget();
    }
    if (inputRumbleLog())
    {
        portConLogf("ge: rumble: focus %s - every pad's motors off\n", (why == 2) ? "gained" : "lost");
    }
}

void portInputRumble(s32 channel, s32 on)
{
    if (inputRumbleLog())
    {
        portConLogf("ge: rumble: player %d %s\n", channel + 1, on ? "start" : "stop");
    }
    if (channel < 0 || channel >= INPUT_MAX_PADS || !s_OptRumble
        || !s_PadRumbleOn[channel])
    {
        return;
    }
    if (on && channel == 0 && s_OptP1View == 0 && s_OptP1ViewKbm)
    {   /* player 1 picked mouse and keyboard: the pad left in slot 1 for
         * p1_hybrid is not what they hold, so it stays still */
        return;
    }
    {
        extern int inputP1OnKbm(void);   /* input_names.c */

        if (on && channel == 0 && inputP1OnKbm())
        {   /* the shot (or the hit) came while player 1 was on the mouse and keyboard */
            if (inputRumbleLog())
            {
                portConLogf("ge: rumble: player 1's last press was the mouse or a key - pad kept still\n");
            }
            return;
        }
    }
    if (s_PadRaphnet[channel] != 0)
    {
        /* raphnet RAW: drive the REAL Rumble Pak in the controller - the
         * adapter's SET_VIBRATION command does the pak writes in firmware,
         * and the game's own start/stop pulses become the authentic pak
         * waveform. */
        extern s32 portRaphnetRumble(s32 chan, s32 rumble_on);
        portRaphnetRumble(s_PadRaphnet[channel] - 1, on);
        return;
    }
    if (!s_PadHasRumble[channel])
    {
        return;
    }
    /* GE pulses start/stop for intensity; a generous burst per start, cut off
     * by stop, reproduces the N64 pak feel. A custom-mapped pad is opened as a
     * raw joystick, so rumble through whichever handle the slot holds. */
    if (s_Pads[channel] != NULL)
    {
        const Uint16 m = on ? (Uint16) (0xFFFF * SDL_clamp(s_PadRumblePct[channel], 0, 100) / 100) : 0;
        (void) SDL_RumbleGamepad(s_Pads[channel], m, m, on ? 500 : 0);
        if (!on)
        {
            inputRumbleWgiFlush(channel);   /* see THE STUCK MOTOR above */
        }
    }
    else if (s_Joys[channel] != NULL)
    {
        const Uint16 m = on ? (Uint16) (0xFFFF * SDL_clamp(s_PadRumblePct[channel], 0, 100) / 100) : 0;
        (void) SDL_RumbleJoystick(s_Joys[channel], m, m, on ? 500 : 0);
    }
}
