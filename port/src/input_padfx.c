/**
 * input_padfx.c - pad extras: lights, trigger rumble, adaptive triggers, battery, touchpad.
 * Split out of input_pc.c; the shared state and helpers are in input_internal.h.
 */
#include "input_internal.h"

/* ---- PAD EXTRAS: lights, trigger rumble, adaptive triggers, battery, touchpad
 *
 * docs/port/input-and-display.md "Pad extras". Every SDL call here runs on the
 * poll thread (portInputPollTick, the thread that opens and closes the pads);
 * the event watch and the game's fire hook only record. Each feature is gated
 * on what SDL says the pad can do (SDL_PROP_GAMEPAD_CAP_*, the gamepad type,
 * the touchpad count), so a pad without it is simply left alone.
 *
 * GE_PADFX=1 logs every per-slot decision (light colour, trigger effect,
 * trigger rumble, battery), pad or no pad, so a GE_MPDRIVE run shows them.
 */
enum { PADLED_OFF, PADLED_AUTO, PADLED_HEALTH, PADLED_CUSTOM };   /* padN_led */
enum { TOUCH_OFF, TOUCH_LOOK, TOUCH_CURSOR };     /* padN_touchpad */
/* how a gun feels on the trigger: gunfire.c portWeaponFeel's numbers */
enum { PADFEEL_NONE, PADFEEL_SEMI, PADFEEL_SINGLE, PADFEEL_AUTO, PADFEEL_HEAVY, PADFEEL_COUNT };
static const char *const sPadLedNames[]   = { "off", "auto", "health", "custom" };
/* padN_led_color (padN_led=custom): the first four are the player colours */
static const char *const sPadLedColorNames[] = { "blue", "red", "green", "yellow", "white", "purple", "cyan",
                                                 "orange", "pink" };
static const Uint32 sPadLedColorRgb[] = { 0x0040FFu, 0xFF1010u, 0x10E010u, 0xFFC000u, 0xFFFFFFu, 0x8000FFu,
                                          0x00E0E0u, 0xFF6000u, 0xFF40A0u };
#define PADLED_COLORS ((int) (sizeof(sPadLedColorRgb) / sizeof(sPadLedColorRgb[0])))
static const char *const sTouchModeNames[] = { "off", "look", "cursor" };
static const char *const sPadFeelNames[]  = { "none", "semi", "single", "auto", "heavy" };
#define TOUCH_LOOK_DEG 120.0f   /* degrees for one full-width swipe at padN_touch_sens 1 */
#define TOUCH_Y_ASPECT 0.5f     /* the pads' touch surfaces are about twice as wide as tall */

static int   s_PadLedOpt[INPUT_MAX_PADS]        = { PADLED_AUTO, PADLED_AUTO, PADLED_AUTO, PADLED_AUTO };
static int   s_PadTrigRumblePct[INPUT_MAX_PADS] = { 60, 60, 60, 60 };
/* padN_rumble_strength: percent of the motors' range; 75 is the 0xC000 every
 * pad used before the row existed */
int   s_PadRumblePct[INPUT_MAX_PADS]     = { 75, 75, 75, 75 };
/* padN_adaptive_strength: scales each DualSense effect's force byte */
static int   s_PadAdaptivePct[INPUT_MAX_PADS]   = { 100, 100, 100, 100 };
static int   s_PadLedColor[INPUT_MAX_PADS]      = { 0, 1, 2, 3 };   /* padN_led_color index */
static int   s_PadAdaptiveOpt[INPUT_MAX_PADS]   = { 1, 1, 1, 1 };
static int   s_PadTouchMode[INPUT_MAX_PADS];
static float s_PadTouchSens[INPUT_MAX_PADS]     = { 1.0f, 1.0f, 1.0f, 1.0f };
/* what was last sent (or decided, with no pad), -1 / 0xFFFFFFFF = nothing yet */
static Uint32 s_PadLedSent[INPUT_MAX_PADS]      = { 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu };
static int   s_PadIdxSent[INPUT_MAX_PADS]       = { -2, -2, -2, -2 };
static int   s_PadFxSent[INPUT_MAX_PADS]        = { -1, -1, -1, -1 };
static int   s_PadFxFailLogged[INPUT_MAX_PADS];
/* the fire hook's latch (portInputWeaponFired), taken by the poll */
static int   s_PadShotFeel[INPUT_MAX_PADS];
static int   s_PadShotPending[INPUT_MAX_PADS];
static Uint32 s_PadShotLogged[INPUT_MAX_PADS];
/* battery: the event watch marks a slot, the poll reads and reports it */
SDL_AtomicInt s_PadBattDirty[INPUT_MAX_PADS];
int   s_PadBattState[INPUT_MAX_PADS]     = { -2, -2, -2, -2 };
int   s_PadBattPct[INPUT_MAX_PADS];
int   s_PadBattWarned[INPUT_MAX_PADS];
/* touchpad, finger 0 of touchpad 0: event-watch state under s_TouchLock */
static SDL_SpinLock s_TouchLock[INPUT_MAX_PADS];
static int   s_TouchDown[INPUT_MAX_PADS];
static float s_TouchLastX[INPUT_MAX_PADS], s_TouchLastY[INPUT_MAX_PADS];
static float s_TouchAccX[INPUT_MAX_PADS], s_TouchAccY[INPUT_MAX_PADS];   /* pad widths since the last take */
static float s_TouchTickX[INPUT_MAX_PADS], s_TouchTickY[INPUT_MAX_PADS]; /* this sim tick's look degrees */
int   s_TouchOwnsCursor;          /* the free cursor sits where the touchpad put it */
int   s_TouchCursorOsX, s_TouchCursorOsY;   /* ...while the OS pointer stays here */

/*
 * DualSense trigger effects: the 11 bytes of DS5EffectsState_t's
 * rgucRightTriggerEffect / rgucLeftTriggerEffect (SDL_hidapi_ps5.c), sent with
 * ucEnableBits1 0x04 (right) | 0x08 (left). Byte 0 is the mode:
 *   0x05 off       no effect
 *   0x01 feedback  resistance from position [1] (0-255 of the pull) at force [2]
 *   0x02 weapon    resistance from [1] to [2] at force [3], then it gives way (a click)
 *   0x06 vibration buzz at [1] Hz with amplitude [2] once pulled past [3]
 * 0x01 / 0x05 / 0x06 are the modes SDL's own test/testcontroller.c sends.
 */
static const Uint8 sDs5TriggerFx[PADFEEL_COUNT][11] = {
    { 0x05 },                      /* none: menus, pause, death, no gun */
    { 0x02, 0x40, 0x58, 0x60 },    /* semi-auto pistols: a light short break at the shot */
    { 0x02, 0x40, 0xA0, 0xC0 },    /* single shot (sniper, Golden Gun): a break, then the shot */
    { 0x06, 0x0C, 0x50, 0x30 },    /* automatics: a machine-gun buzz */
    { 0x02, 0x30, 0xB0, 0xB0 },    /* heavy (shotguns, launchers): the hardest break */
};
/* inputPadAdaptiveSend rewrites the zone bytes ([1]/[2] of 0x02, [3] of 0x06)
 * from trigger_threshold; the values above are only placeholders for them */
#define DS5_EFFECT_SIZE   47       /* sizeof(DS5EffectsState_t) */
#define DS5_RIGHT_TRIGGER 10
#define DS5_LEFT_TRIGGER  21

/* Impulse-trigger rumble per shot (SDL_RumbleGamepadTriggers, right trigger),
 * before padN_trigger_rumble scales it. A repeat at the same strength only
 * extends SDL's timer, so an automatic's shots run together into a hum. */
static const struct { Uint16 strength; Uint32 ms; } sTrigRumble[PADFEEL_COUNT] = {
    { 0, 0 },
    { 0x9000, 60 },     /* pistol: a short tap */
    { 0xB000, 90 },
    { 0x5000, 110 },    /* automatic: sustained and low */
    { 0xFFFF, 220 },    /* explosive / shotgun: strong */
};

static int inputPadFxLog(void)
{
    static int on = -1;

    return portEnvTruthy("GE_PADFX", &on);
}

static int inputPadCap(int slot, const char *prop)
{
    return s_Pads[slot] != NULL && SDL_GetBooleanProperty(SDL_GetGamepadProperties(s_Pads[slot]), prop, false);
}

static int inputPadIsPs5(int slot)
{
    return s_Pads[slot] != NULL && SDL_GetGamepadType(s_Pads[slot]) == SDL_GAMEPAD_TYPE_PS5;
}

/* player 1 picked mouse and keyboard: the pad left in slot 0 for p1_hybrid is
 * not what they hold (portInputRumble's rule) */
static int inputPadP1NotHeld(int slot)
{
    extern int inputP1OnKbm(void);   /* input_names.c */

    return slot == 0 && ((s_OptP1View == 0 && s_OptP1ViewKbm) || inputP1OnKbm());
}

void inputTouchClear(int slot)
{
    SDL_LockSpinlock(&s_TouchLock[slot]);
    s_TouchDown[slot] = 0;
    s_TouchAccX[slot] = s_TouchAccY[slot] = 0.0f;
    SDL_UnlockSpinlock(&s_TouchLock[slot]);
    s_TouchTickX[slot] = s_TouchTickY[slot] = 0.0f;
}

/* the light: player colour, the team's in a team match, a quarter as bright
 * while that player is not in live play (pause, death, cutscene) */
static Uint32 inputPadLedWant(int slot, const char **why)
{
    extern s32 portStageRunning(void);              /* front.c */
    extern s32 portPadLightTeam(s32 player);        /* front.c: 0 red, 1 blue, 2 green, 3 gold, -1 no teams */
    extern s32 portPlayerControlsLive(s32 p);       /* bondview2.c */
    /* 1 blue, 2 red, 3 green, 4 yellow, as PS4 / Switch number their players */
    static const Uint32 player[INPUT_MAX_PADS] = { 0x0040FFu, 0xFF1010u, 0x10E010u, 0xFFC000u };
    Uint32 c = player[slot];
    const s32 team = portPadLightTeam(slot);

    *why = "player";
    if (s_PadLedOpt[slot] == PADLED_OFF)
    {
        *why = "off";
        return 0;
    }
    if (s_PadLedOpt[slot] == PADLED_CUSTOM)
    {
        c = sPadLedColorRgb[SDL_clamp(s_PadLedColor[slot], 0, PADLED_COLORS - 1)];
        *why = "custom";
    }
    else if (s_PadLedOpt[slot] == PADLED_HEALTH && portStageRunning())
    {   /* green at full health through yellow to red, in 16 steps so a hit
         * sends one colour, not one per frame; while any body armour is
         * left, teal (dim to bright cyan in 8 steps) instead */
        extern f32 portPlayerHealthFrac(s32 p);   /* bondview2.c: -1 = no such player */
        extern f32 portPlayerArmourFrac(s32 p);   /* bondview2.c: -1 = no such player */
        const f32 h = portPlayerHealthFrac(slot);
        const f32 a = portPlayerArmourFrac(slot);

        if (a > 0.0f)
        {
            const int q = SDL_clamp((int) (a * 7.0f + 0.5f), 1, 7);
            c = ((Uint32) (0x50 + q * 0x90 / 7) << 8) | (Uint32) (0x40 + q * 0x80 / 7);
            *why = "armour";
        }
        else if (h >= 0.0f)
        {
            const int q = SDL_clamp((int) (h * 15.0f + 0.5f), 0, 15);
            const Uint32 r = (q >= 8) ? (Uint32) ((15 - q) * 255 / 7) : 255u;
            const Uint32 g = (q >= 8) ? 224u : (Uint32) (q * 224 / 8);
            c = (r << 16) | (g << 8) | 0x10u;
            *why = "health";
        }
    }
    else if (team >= 0)
    {   /* the radar's red and blue */
        c = (team == 1) ? 0x2828FFu : (team == 2) ? 0x00E000u : (team == 3) ? 0xFFC000u : 0xFF0000u;
        *why = (team == 1) ? "team blue" : (team == 2) ? "team green" : (team == 3) ? "team gold" : "team red";
    }
    if (portStageRunning() && !portPlayerControlsLive(slot))
    {
        c = (c >> 2) & 0x3F3F3Fu;
        *why = (team >= 0) ? "team, dim (not in play)" : "player, dim (not in play)";
    }
    return c;
}

static void inputPadLedTick(int slot)
{
    const char *why;
    const Uint32 want = inputPadLedWant(slot, &why);
    const int idx = (s_PadLedOpt[slot] == PADLED_OFF) ? -1 : slot;
    int rgb, pled;

    if (want == s_PadLedSent[slot] && idx == s_PadIdxSent[slot])
    {
        return;
    }
    rgb = inputPadCap(slot, SDL_PROP_GAMEPAD_CAP_RGB_LED_BOOLEAN);
    pled = inputPadCap(slot, SDL_PROP_GAMEPAD_CAP_PLAYER_LED_BOOLEAN);
    if (s_Pads[slot] != NULL && idx != s_PadIdxSent[slot])
    {   /* first: on a DualSense the index also repaints the bar, which the colour below then sets */
        SDL_SetGamepadPlayerIndex(s_Pads[slot], idx);
    }
    if (rgb)
    {
        (void) SDL_SetGamepadLED(s_Pads[slot], (Uint8) (want >> 16), (Uint8) (want >> 8), (Uint8) want);
    }
    s_PadLedSent[slot] = want;
    s_PadIdxSent[slot] = idx;
    if (inputPadFxLog())
    {
        portConLogf("ge: padfx: slot %d led #%06X (%s) player_index %d -> %s\n", slot + 1, (unsigned) want, why, idx,
                    (s_Pads[slot] == NULL) ? "no pad" : (rgb || pled) ? (rgb ? "rgb led" : "player led") : "no led cap");
    }
}

static void inputPadAdaptiveSend(int slot, int feel)
{
    Uint8 fx[DS5_EFFECT_SIZE];

    SDL_zeroa(fx);
    fx[0] = 0x04 | 0x08;   /* ucEnableBits1: right and left trigger effects */
    SDL_memcpy(&fx[DS5_RIGHT_TRIGGER], sDs5TriggerFx[feel], 11);
    {   /* The zones come from the fire point (trigger_threshold, 0-255 of the
         * pull), never fixed bytes (Discord 2026-11-19: a sniper fired long
         * before its break, and with a raised Trigger Point pistols and
         * shotguns had to be forced through resistance to fire). A break
         * (0x02) gives way just past the fire point, so click and shot
         * coincide; the buzz (0x06) starts at it.
         * padN_adaptive_strength scales the resistance force (0x02 [3]) only;
         * the buzz amplitude (0x06 [2]) follows padN_rumble_strength, so
         * Trigger Resistance and Rumble Strength stay two separate rows. */
        Uint8 *e = &fx[DS5_RIGHT_TRIGGER];
        const int thr = SDL_clamp(s_OptTrigThreshold * 255 / 32767, 4, 0xF0);

        if (e[0] == 0x02)
        {
            const int span = (feel == PADFEEL_SEMI) ? 0x18 : 0x30;   /* how far before the shot it firms up */
            e[1] = (Uint8) SDL_max(thr - span, 0);
            e[2] = (Uint8) SDL_min(thr + 6, 0xFE);
            e[3] = (Uint8) (e[3] * SDL_clamp(s_PadAdaptivePct[slot], 0, 100) / 100);
        }
        else if (e[0] == 0x06)
        {
            e[2] = (Uint8) (e[2] * SDL_clamp(s_PadRumblePct[slot], 0, 100) / 75);   /* 75 = the row's default */
            e[3] = (Uint8) thr;
        }
    }
    SDL_memcpy(&fx[DS5_LEFT_TRIGGER], sDs5TriggerFx[PADFEEL_NONE], 11);   /* left (aim) stays free */
    if (!SDL_SendGamepadEffect(s_Pads[slot], fx, (int) sizeof(fx)) && !s_PadFxFailLogged[slot])
    {   /* not the hidapi driver (DirectInput, a Steam Input virtual pad): no effects */
        s_PadFxFailLogged[slot] = 1;
        portConLogf("ge: input: player %d adaptive triggers not accepted: %s\n", slot + 1, SDL_GetError());
    }
}

static void inputPadAdaptiveTick(int slot)
{
    extern s32 portPlayerWeaponFeel(s32 p);   /* bondview2.c: 0 unless the player is in live play */
    const int ps5 = inputPadIsPs5(slot);
    int want = PADFEEL_NONE;

    if (!ps5 && !inputPadFxLog())
    {
        return;
    }
    if (s_PadAdaptiveOpt[slot])
    {
        want = portPlayerWeaponFeel(slot);
        if (want < 0 || want >= PADFEEL_COUNT) want = PADFEEL_NONE;
    }
    {   /* the effect bytes follow trigger_threshold and padN_rumble_strength:
         * a change to either re-sends it */
        static int s_FxKeySent[INPUT_MAX_PADS] = { -1, -1, -1, -1 };
        const int key = s_OptTrigThreshold * 128 + SDL_clamp(s_PadRumblePct[slot], 0, 127);
        if (key != s_FxKeySent[slot])
        {
            s_FxKeySent[slot] = key;
            s_PadFxSent[slot] = -1;
        }
    }
    if (want == s_PadFxSent[slot])
    {
        return;
    }
    s_PadFxSent[slot] = want;
    if (ps5)
    {
        inputPadAdaptiveSend(slot, want);
    }
    if (inputPadFxLog())
    {
        portConLogf("ge: padfx: slot %d adaptive trigger %s (mode 0x%02X) -> %s\n", slot + 1, sPadFeelNames[want],
                    sDs5TriggerFx[want][0], ps5 ? "dualsense" : (s_Pads[slot] == NULL) ? "no pad" : "not a dualsense");
    }
}

Uint64 s_PadTrigRumbleEnd[INPUT_MAX_PADS];   /* SDL ticks at which the slot's last trigger pulse ends */

/* input_pc.c: the slot's pad has impulse triggers (the Xbox pads SDL drives through Windows.Gaming.Input) */
int inputPadHasTrigRumble(int slot)
{
    return inputPadCap(slot, SDL_PROP_GAMEPAD_CAP_TRIGGER_RUMBLE_BOOLEAN);
}

static void inputPadTrigRumbleTick(int slot)
{
    const int feel = s_PadShotFeel[slot];
    int allowed, cap;
    Uint16 right;

    if (!s_PadShotPending[slot])
    {
        return;
    }
    s_PadShotPending[slot] = 0;
    allowed = s_OptRumble && s_PadRumbleOn[slot] && s_PadTrigRumblePct[slot] > 0 && !inputPadP1NotHeld(slot);
    cap = inputPadCap(slot, SDL_PROP_GAMEPAD_CAP_TRIGGER_RUMBLE_BOOLEAN);
    right = (Uint16) ((Uint32) sTrigRumble[feel].strength * (Uint32) s_PadTrigRumblePct[slot] / 100u);
    if (allowed && cap && right != 0)
    {
        (void) SDL_RumbleGamepadTriggers(s_Pads[slot], 0, right, sTrigRumble[feel].ms);
        s_PadTrigRumbleEnd[slot] = SDL_GetTicks() + sTrigRumble[feel].ms;   /* input_pc.c inputRumbleWgiFlush */
    }
    if (inputPadFxLog() && (s_PadShotLogged[slot] < 16 || s_PadShotLogged[slot] % 100 == 0))
    {   /* the first shots, then one in a hundred */
        portConLogf("ge: padfx: slot %d shot %u: %s, trigger rumble %u for %u ms -> %s\n", slot + 1,
                    (unsigned) s_PadShotLogged[slot] + 1, sPadFeelNames[feel], (unsigned) right,
                    (unsigned) sTrigRumble[feel].ms,
                    !allowed ? "rumble off" : (s_Pads[slot] == NULL) ? "no pad" : cap ? "sent" : "no trigger rumble cap");
    }
    s_PadShotLogged[slot]++;
}

/* SDL's answer for what powers the slot's device */
static SDL_PowerState inputSlotPower(int slot, int *pct)
{
    *pct = -1;
    if (s_Pads[slot] != NULL)
    {
        return SDL_GetGamepadPowerInfo(s_Pads[slot], pct);
    }
    if (s_Joys[slot] != NULL)
    {
        return SDL_GetJoystickPowerInfo(s_Joys[slot], pct);
    }
    return SDL_POWERSTATE_UNKNOWN;
}

/* a state change is logged, a low battery (<= 10%, on battery) warned once per connection */
static void inputPadBatteryTick(int slot)
{
    int pct;
    SDL_PowerState st;

    if (s_Pads[slot] == NULL && s_Joys[slot] == NULL)
    {
        return;
    }
    if (!SDL_GetAtomicInt(&s_PadBattDirty[slot]) && s_PadBattState[slot] != -2)
    {
        return;
    }
    SDL_SetAtomicInt(&s_PadBattDirty[slot], 0);
    st = inputSlotPower(slot, &pct);
    if ((int) st != s_PadBattState[slot] || pct / 10 != s_PadBattPct[slot] / 10)
    {
        portConLogf("ge: input: player %d power: %s, level %d%% (-1 = not reported)\n", slot + 1,
                    (st == SDL_POWERSTATE_ON_BATTERY) ? "on battery" : (st == SDL_POWERSTATE_CHARGING) ? "charging"
                    : (st == SDL_POWERSTATE_CHARGED) ? "charged" : (st == SDL_POWERSTATE_NO_BATTERY) ? "wired" : "unknown",
                    pct);
    }
    s_PadBattState[slot] = (int) st;
    s_PadBattPct[slot] = pct;
    if (st == SDL_POWERSTATE_ON_BATTERY && pct >= 0 && pct <= 10 && !s_PadBattWarned[slot])
    {
        s_PadBattWarned[slot] = 1;
        portConLogf("ge: input: player %d controller battery low (%d%%)\n", slot + 1, pct);
        portConPrintf(1, "P%d controller battery low (%d%%)\n", slot + 1, pct);   /* the on-screen line */
    }
}

/* Once per poll: each slot's light, trigger effect, shot rumble and battery. */
void inputPadFxPollTick(void)
{
    int slot;

    for (slot = 0; slot < INPUT_MAX_PADS; slot++)
    {
        if (s_Pads[slot] == NULL && !inputPadFxLog())
        {
            s_PadShotPending[slot] = 0;
            inputPadBatteryTick(slot);   /* a raw joystick still reports power */
            continue;
        }
        inputPadLedTick(slot);
        inputPadAdaptiveTick(slot);
        inputPadTrigRumbleTick(slot);
        inputPadBatteryTick(slot);
    }
}

/* a pad just opened in `slot`: everything is sent afresh at the next poll */
void inputPadFxOpen(int slot)
{
    s_PadLedSent[slot] = 0xFFFFFFFFu;
    s_PadIdxSent[slot] = slot;   /* inputOpenController set it */
    s_PadFxSent[slot] = -1;      /* a DualSense gets "off" first: a crashed run may have left an effect */
    s_PadFxFailLogged[slot] = 0;
    s_PadShotPending[slot] = 0;
    s_PadBattState[slot] = -2;
    s_PadBattWarned[slot] = 0;
    SDL_SetAtomicInt(&s_PadBattDirty[slot], 1);
    inputTouchClear(slot);
    portConLogf("ge: input: player %d extras: rgb led %d, player led %d, trigger rumble %d, adaptive triggers %d, touchpads %d, gyro %d\n",
                slot + 1, inputPadCap(slot, SDL_PROP_GAMEPAD_CAP_RGB_LED_BOOLEAN),
                inputPadCap(slot, SDL_PROP_GAMEPAD_CAP_PLAYER_LED_BOOLEAN),
                inputPadCap(slot, SDL_PROP_GAMEPAD_CAP_TRIGGER_RUMBLE_BOOLEAN), inputPadIsPs5(slot),
                SDL_GetNumGamepadTouchpads(s_Pads[slot]), SDL_GamepadHasSensor(s_Pads[slot], SDL_SENSOR_GYRO) ? 1 : 0);
    {   /* what the pad really is. A Steam Input pad (Steam owns the real
         * controller and hands the game a virtual one) has a Steam handle and
         * passes rumble only: its gyro and trackpads stay with Steam. */
        const SDL_GamepadType type = SDL_GetGamepadType(s_Pads[slot]);
        const Uint64 steam = SDL_GetGamepadSteamHandle(s_Pads[slot]);
        const char *tname = SDL_GetGamepadStringForType(type);

        portConLogf("ge: input: player %d pad: type %s, vid %04x pid %04x%s\n", slot + 1,
                    (tname != NULL && tname[0] != '\0') ? tname : "unknown",
                    (unsigned) SDL_GetGamepadVendor(s_Pads[slot]), (unsigned) SDL_GetGamepadProduct(s_Pads[slot]),
                    (steam != 0) ? ", Steam Input virtual pad (gyro and trackpads stay with Steam; turn Steam Input off "
                                   "for the game and set [input] hidapi_steam=1 to try reading it directly)"
                                 : "");
    }
}

/* the slot's pad is closing (unplug, reassign, exit): its trigger is freed while the handle lives */
void inputPadFxClose(int slot)
{
    if (inputPadIsPs5(slot) && s_PadFxSent[slot] > PADFEEL_NONE && SDL_GamepadConnected(s_Pads[slot]))
    {   /* an unplugged pad cannot take the "off": sending would only log a spurious failure */
        inputPadAdaptiveSend(slot, PADFEEL_NONE);
    }
    s_PadFxSent[slot] = -1;
    s_PadLedSent[slot] = 0xFFFFFFFFu;
    s_PadIdxSent[slot] = -2;
    s_PadShotPending[slot] = 0;
    s_PadBattState[slot] = -2;
    s_PadBattWarned[slot] = 0;
    inputTouchClear(slot);
}

void inputPadFxAtExit(void)
{
    int slot;

    for (slot = 0; slot < INPUT_MAX_PADS; slot++)
    {
        if (s_Pads[slot] != NULL)
        {
            inputPadFxClose(slot);
            /* the "off" effect is only queued to hidapi's rumble thread, which
             * _exit kills: closing waits for the pending report to be written */
            SDL_CloseGamepad(s_Pads[slot]);
            s_Pads[slot] = NULL;
        }
    }
}

/* SDL_EVENT_GAMEPAD_TOUCHPAD_*, on the event-pump thread: finger 0 of the
 * first touchpad, as deltas in pad widths (y scaled to the same physical unit) */
void inputTouchEvent(const SDL_GamepadTouchpadEvent *ev)
{
    const int slot = inputSlotForInstance(ev->which);

    if (slot < 0 || s_PadTouchMode[slot] == TOUCH_OFF || ev->touchpad != 0 || ev->finger != 0)
    {
        return;
    }
    SDL_LockSpinlock(&s_TouchLock[slot]);
    if (ev->type == SDL_EVENT_GAMEPAD_TOUCHPAD_UP)
    {
        s_TouchDown[slot] = 0;
    }
    else
    {
        if (ev->type == SDL_EVENT_GAMEPAD_TOUCHPAD_MOTION && s_TouchDown[slot])
        {
            s_TouchAccX[slot] += ev->x - s_TouchLastX[slot];
            s_TouchAccY[slot] += (ev->y - s_TouchLastY[slot]) * TOUCH_Y_ASPECT;
        }
        s_TouchDown[slot] = 1;   /* a MOTION with no DOWN (focus regained mid-touch) only sets the anchor */
        s_TouchLastX[slot] = ev->x;
        s_TouchLastY[slot] = ev->y;
    }
    SDL_UnlockSpinlock(&s_TouchLock[slot]);
}

static void inputTouchTake(int slot, float *x, float *y)
{
    SDL_LockSpinlock(&s_TouchLock[slot]);
    *x = s_TouchAccX[slot];
    *y = s_TouchAccY[slot];
    s_TouchAccX[slot] = s_TouchAccY[slot] = 0.0f;
    SDL_UnlockSpinlock(&s_TouchLock[slot]);
}

/* Once per sim tick (portInputMouseTickConsume): padN_touchpad=look sums
 * become this tick's degrees, dropped while the player is not in live play. */
void inputTouchTickConsume(void)
{
    extern s32 portPlayerControlsLive(s32 p);   /* bondview2.c */
    static int noinput = -1;
    int slot;

    if (noinput < 0)
    {
        noinput = getenv("GE_NOINPUT") != NULL;
    }
    for (slot = 0; slot < INPUT_MAX_PADS; slot++)
    {
        float x, y;

        s_TouchTickX[slot] = s_TouchTickY[slot] = 0.0f;
        if (s_PadTouchMode[slot] != TOUCH_LOOK || s_Pads[slot] == NULL)
        {
            continue;
        }
        inputTouchTake(slot, &x, &y);
        if (noinput || !portPlayerControlsLive(slot))
        {
            continue;
        }
        s_TouchTickX[slot] = x * TOUCH_LOOK_DEG * s_PadTouchSens[slot];
        s_TouchTickY[slot] = y * TOUCH_LOOK_DEG * s_PadTouchSens[slot];
    }
}

/* padN_touchpad=cursor, player 1 only: the touch moves the free menu cursor
 * (window px; a full-width swipe crosses the window at padN_touch_sens 1).
 * Called at the end of portInputMouseUpdate. */
void inputTouchCursorPoll(int *vx, int *vy, int *moved)
{
    extern SDL_Window *gfx_sdl_get_window(void);
    int ww = 0, wh = 0;
    float x, y;

    if (s_PadTouchMode[0] != TOUCH_CURSOR || s_Pads[0] == NULL)
    {
        s_TouchOwnsCursor = 0;
        return;
    }
    inputTouchTake(0, &x, &y);
    if (x == 0.0f && y == 0.0f)
    {
        return;
    }
    SDL_GetWindowSize(gfx_sdl_get_window(), &ww, &wh);
    *vx += (int) SDL_lroundf(x * (float) ww * s_PadTouchSens[0]);
    *vy += (int) SDL_lroundf(y * (float) ww * s_PadTouchSens[0]);
    if (*vx < 0) *vx = 0;
    if (*vy < 0) *vy = 0;
    if (ww > 0 && *vx >= ww) *vx = ww - 1;
    if (wh > 0 && *vy >= wh) *vy = wh - 1;
    *moved = 1;
}

/** This tick's touchpad look degrees for `slot`, in the mouse's units and
 * sign (bondview2.c portGyroAddDeg adds them). 0 = none this tick. */
s32 portInputTouchLookDeltaDeg(s32 slot, f32 *dxdeg, f32 *dydeg)
{
    if (dxdeg) *dxdeg = 0.0f;
    if (dydeg) *dydeg = 0.0f;
    if (slot < 0 || slot >= INPUT_MAX_PADS || (s_TouchTickX[slot] == 0.0f && s_TouchTickY[slot] == 0.0f))
    {
        return 0;
    }
    if (dxdeg) *dxdeg = s_TouchTickX[slot];
    if (dydeg) *dydeg = s_TouchTickY[slot];
    return 1;
}

/** gunfire.c, per shot: player `slot`'s gun of class `feel` (PADFEEL_*) fired.
 * Only the player's own pad: the poll sends the trigger rumble. */
void portInputWeaponFired(s32 slot, s32 feel)
{
    if (slot < 0 || slot >= INPUT_MAX_PADS || feel <= PADFEEL_NONE || feel >= PADFEEL_COUNT)
    {
        return;
    }
    s_PadShotFeel[slot] = feel;
    s_PadShotPending[slot] = 1;
}

/** What powers menu device `dev`, for its page: "Battery 60%", "Charging",
 * "Wired"... or "\n" when SDL does not know (or it is not a pad). */
const char *portInputDeviceBatteryText(s32 dev)
{
    static char text[32];
    const s32 slot = portInputDeviceSlot(dev);
    SDL_PowerState st;
    int pct;

    if (slot < 0 || s_PadRaphnet[slot] != 0)
    {
        return "\n";
    }
    st = inputSlotPower(slot, &pct);
    switch (st)
    {
    case SDL_POWERSTATE_ON_BATTERY:
        if (pct >= 0) SDL_snprintf(text, sizeof(text), "Battery %d%%\n", pct);
        else          SDL_strlcpy(text, "On Battery\n", sizeof(text));
        return text;
    case SDL_POWERSTATE_CHARGING:
        if (pct >= 0) SDL_snprintf(text, sizeof(text), "Charging %d%%\n", pct);
        else          SDL_strlcpy(text, "Charging\n", sizeof(text));
        return text;
    case SDL_POWERSTATE_CHARGED:    return "Charged\n";
    case SDL_POWERSTATE_NO_BATTERY: return "Wired\n";
    default:                        return "\n";
    }
}

/** 1 = menu device `dev` can use the pad extra `name` (led, trigger_rumble,
 * adaptive_triggers, touchpad, touch_sens, gyro*), so its row is worth showing. */
s32 portInputDeviceFeature(s32 dev, const char *name)
{
    const s32 slot = portInputDeviceSlot(dev);

    if (name == NULL || (SDL_strcmp(name, "led") != 0 && SDL_strcmp(name, "trigger_rumble") != 0
                         && SDL_strcmp(name, "adaptive_triggers") != 0 && SDL_strncmp(name, "touch", 5) != 0
                         && SDL_strncmp(name, "gyro", 4) != 0 && SDL_strcmp(name, "led_color") != 0
                         && SDL_strcmp(name, "rumble_strength") != 0 && SDL_strcmp(name, "adaptive_strength") != 0))
    {
        return 1;   /* not a pad extra: no say over the row */
    }
    if (slot < 0 || s_Pads[slot] == NULL)
    {
        return 0;
    }
    if (SDL_strncmp(name, "gyro", 4) == 0)
    {
        return SDL_GamepadHasSensor(s_Pads[slot], SDL_SENSOR_GYRO);
    }
    if (SDL_strcmp(name, "rumble_strength") == 0)
    {
        return s_PadHasRumble[slot];
    }
    if (SDL_strcmp(name, "adaptive_strength") == 0)
    {
        return inputPadIsPs5(slot);
    }
    if (SDL_strcmp(name, "led_color") == 0)
    {
        return inputPadCap(slot, SDL_PROP_GAMEPAD_CAP_RGB_LED_BOOLEAN);   /* a colour needs an RGB light */
    }
    if (SDL_strcmp(name, "led") == 0)
    {
        return inputPadCap(slot, SDL_PROP_GAMEPAD_CAP_RGB_LED_BOOLEAN) || inputPadCap(slot, SDL_PROP_GAMEPAD_CAP_PLAYER_LED_BOOLEAN);
    }
    if (SDL_strcmp(name, "trigger_rumble") == 0)    return inputPadCap(slot, SDL_PROP_GAMEPAD_CAP_TRIGGER_RUMBLE_BOOLEAN);
    if (SDL_strcmp(name, "adaptive_triggers") == 0) return inputPadIsPs5(slot);
    return SDL_GetNumGamepadTouchpads(s_Pads[slot]) > 0;   /* touchpad, touch_sens */
}

/* padN_led / _trigger_rumble / _adaptive_triggers / _touchpad / _touch_sens
 * from midas.ini or the device record (portInputSetOption); 1 = taken */
int inputPadFxSetOption(int slot, const char *sub, const char *value)
{
    int i;

    if (SDL_strcmp(sub, "led") == 0)
    {
        s_PadLedOpt[slot] = PADLED_AUTO;
        if (SDL_strcasecmp(value, "off") == 0 || SDL_strcasecmp(value, "false") == 0 || SDL_strcasecmp(value, "no") == 0
            || SDL_strcmp(value, "0") == 0)
        {
            s_PadLedOpt[slot] = PADLED_OFF;
        }
        else if (SDL_strcasecmp(value, "health") == 0 || SDL_strcmp(value, "2") == 0)
        {
            s_PadLedOpt[slot] = PADLED_HEALTH;
        }
        else if (SDL_strcasecmp(value, "custom") == 0 || SDL_strcmp(value, "3") == 0)
        {
            s_PadLedOpt[slot] = PADLED_CUSTOM;
        }
        else if (SDL_strcasecmp(value, "auto") != 0 && SDL_strcasecmp(value, "on") != 0 && SDL_strcmp(value, "1") != 0)
        {
            portConLogf("ge: input: pad%d_led=%s is not auto / off / health / custom - using auto\n", slot + 1, value);
        }
        s_PadLedSent[slot] = 0xFFFFFFFFu;
        return 1;
    }
    if (SDL_strcmp(sub, "led_color") == 0)
    {
        s_PadLedColor[slot] = slot;   /* empty or unknown: the player's own colour */
        for (i = 0; i < PADLED_COLORS; i++)
        {
            if (SDL_strcasecmp(value, sPadLedColorNames[i]) == 0) s_PadLedColor[slot] = i;
        }
        s_PadLedSent[slot] = 0xFFFFFFFFu;
        return 1;
    }
    if (SDL_strcmp(sub, "rumble_strength") == 0)
    {
        s_PadRumblePct[slot] = SDL_clamp(SDL_atoi(value), 0, 100);
        return 1;
    }
    if (SDL_strcmp(sub, "adaptive_strength") == 0)
    {
        s_PadAdaptivePct[slot] = SDL_clamp(SDL_atoi(value), 0, 100);
        s_PadFxSent[slot] = -1;
        return 1;
    }
    if (SDL_strcmp(sub, "trigger_rumble") == 0)
    {
        s_PadTrigRumblePct[slot] = SDL_clamp(SDL_atoi(value), 0, 100);
        return 1;
    }
    if (SDL_strcmp(sub, "adaptive_triggers") == 0)
    {
        s_PadAdaptiveOpt[slot] = SDL_atoi(value) != 0 || SDL_strcasecmp(value, "on") == 0;
        return 1;
    }
    if (SDL_strcmp(sub, "touchpad") == 0)
    {
        int mode = -1;

        for (i = 0; i < 3; i++)
        {
            if (SDL_strcasecmp(value, sTouchModeNames[i]) == 0) mode = i;
        }
        if (mode < 0 && value[0] >= '0' && value[0] <= '2' && value[1] == '\0')
        {
            mode = value[0] - '0';   /* the menu's number */
        }
        if (mode < 0)
        {
            portConLogf("ge: input: pad%d_touchpad=%s is not off / look / cursor - using off\n", slot + 1, value);
            mode = TOUCH_OFF;
        }
        if (mode == TOUCH_CURSOR && slot != 0)
        {
            portConLogf("ge: input: pad%d_touchpad=cursor - only player 1 drives the menu cursor, kept but unused\n", slot + 1);
        }
        s_PadTouchMode[slot] = mode;
        inputTouchClear(slot);
        return 1;
    }
    if (SDL_strcmp(sub, "touch_sens") == 0)
    {
        s_PadTouchSens[slot] = (float) SDL_atof(value);
        return 1;
    }
    return 0;
}

/* the record's spelling of each key (inputDevRecPadGet); 1 = one of ours */
int inputPadFxOptionText(int slot, const char *sub, char *buf, int n)
{
    if (SDL_strcmp(sub, "led") == 0)                    SDL_strlcpy(buf, sPadLedNames[s_PadLedOpt[slot]], (size_t) n);
    else if (SDL_strcmp(sub, "trigger_rumble") == 0)    SDL_snprintf(buf, (size_t) n, "%d", s_PadTrigRumblePct[slot]);
    else if (SDL_strcmp(sub, "adaptive_triggers") == 0) SDL_snprintf(buf, (size_t) n, "%d", s_PadAdaptiveOpt[slot]);
    else if (SDL_strcmp(sub, "touchpad") == 0)          SDL_strlcpy(buf, sTouchModeNames[s_PadTouchMode[slot]], (size_t) n);
    else if (SDL_strcmp(sub, "touch_sens") == 0)        SDL_snprintf(buf, (size_t) n, "%g", (double) s_PadTouchSens[slot]);
    else if (SDL_strcmp(sub, "led_color") == 0)         SDL_strlcpy(buf, sPadLedColorNames[SDL_clamp(s_PadLedColor[slot], 0, PADLED_COLORS - 1)], (size_t) n);
    else if (SDL_strcmp(sub, "rumble_strength") == 0)   SDL_snprintf(buf, (size_t) n, "%d", s_PadRumblePct[slot]);
    else if (SDL_strcmp(sub, "adaptive_strength") == 0) SDL_snprintf(buf, (size_t) n, "%d", s_PadAdaptivePct[slot]);
    else return 0;
    return 1;
}

/* the menu's integer view (portInputOptionGet / Set): led 0 off / 1 auto,
 * touchpad 0..2, trigger_rumble the percent; 1 = one of ours */
int inputPadFxOptionInt(int slot, const char *sub, s32 *get, const s32 *set)
{
    int *field = NULL;

    if (SDL_strcmp(sub, "touch_sens") == 0)
    {   /* TENTHS */
        if (get != NULL) *get = (s32) (s_PadTouchSens[slot] * 10.0f + 0.5f);
        if (set != NULL) s_PadTouchSens[slot] = (float) *set / 10.0f;
        return 1;
    }
    if (SDL_strcmp(sub, "led") == 0)                    field = &s_PadLedOpt[slot];
    else if (SDL_strcmp(sub, "trigger_rumble") == 0)    field = &s_PadTrigRumblePct[slot];
    else if (SDL_strcmp(sub, "adaptive_triggers") == 0) field = &s_PadAdaptiveOpt[slot];
    else if (SDL_strcmp(sub, "touchpad") == 0)          field = &s_PadTouchMode[slot];
    else if (SDL_strcmp(sub, "led_color") == 0)         field = &s_PadLedColor[slot];
    else if (SDL_strcmp(sub, "rumble_strength") == 0)   field = &s_PadRumblePct[slot];
    else if (SDL_strcmp(sub, "adaptive_strength") == 0) field = &s_PadAdaptivePct[slot];
    if (field == NULL)
    {
        return 0;
    }
    if (get != NULL)
    {
        *get = *field;
    }
    if (set != NULL)
    {
        if (field == &s_PadTrigRumblePct[slot] || field == &s_PadRumblePct[slot]) *field = SDL_clamp(*set, 0, 100);
        else if (field == &s_PadAdaptivePct[slot]) { *field = SDL_clamp(*set, 0, 100); s_PadFxSent[slot] = -1; }
        else if (field == &s_PadTouchMode[slot])   { *field = SDL_clamp(*set, 0, 2); inputTouchClear(slot); }
        else if (field == &s_PadLedOpt[slot])      { *field = SDL_clamp(*set, PADLED_OFF, PADLED_CUSTOM); s_PadLedSent[slot] = 0xFFFFFFFFu; }
        else if (field == &s_PadLedColor[slot])    { *field = SDL_clamp(*set, 0, PADLED_COLORS - 1); s_PadLedSent[slot] = 0xFFFFFFFFu; }
        else                                       *field = *set != 0;
    }
    return 1;
}
