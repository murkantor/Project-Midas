/**
 * input_rebind.c - rebinding a pad in game: the capture, writing a bind, seeding a map; the bind harnesses.
 * Split out of input_pc.c; the shared state and helpers are in input_internal.h.
 */
#include "input_internal.h"

/* ---- REBINDING A PAD, IN GAME ------------------------------------------
 *
 * The launcher is a dev tool that doesn't ship, so the game rebinds pads itself. Three pieces:
 *
 * 1. SEEDING. Any padN_<control> key makes the slot's custom map replace the
 * built-in layout wholesale, so writing ONE key
 *    would silently unbind everything else. portInputPadSeedMap copies the
 *    device's default map first, and every write goes
 *    through it - get this wrong and "I rebound one button and the pad went dead".
 *
 * 2. CAPTURE. Same rules as portInputCapturePadAndExit (the CLI probe): a
 * button or hat in a poll beats an axis in that poll,
 *    and an axis jumping straight to an endpoint from a zero baseline is a
 *    first report, so it re-baselines. Unlike the probe,
 *    this runs one poll a frame on the slot's already-open device and keeps its
 *    baseline between frames.
 *
 * 3. BLANKING. While a capture is armed the slot contributes NOTHING to pad
 * data (portInputPadMerge returns early), or the
 *    button being captured would also confirm the menu row underneath it.
 */
/* WALL CLOCK, not calls: the Options folder's sheet ticks this at tickhz,
 * so a frame count would time out at different speeds per tick rate */
#define PADCAP_SETTLE_MS  100    /* for the first reports to land before the baseline */
#define PADCAP_TIMEOUT_MS 10000  /* then it gives up like the probe does */
#define PADCAP_AXIS    16000  /* an axis has to move this far to count as a push */

static struct {
    int  slot;                /* -1 = not armed */
    int  settle;
    Uint32 armedAt;           /* SDL ticks at the arm */
    int  done;                /* 1 = finished this arm (token may be empty = nothing) */
    char token[16];
    s16  baseAxis[32];
    s16  gcBase[SDL_GAMEPAD_AXIS_COUNT];
    u8   baseBtn[64];
    u8   baseHat[8];
    int  nb, na, nh;
    int  anyBaseDown;         /* a button that was down at the baseline still is */
    Uint32 holdSince;         /* SDL ticks when that hold began, 0 = no hold */
    int  pendBtn;             /* a fresh button press waiting for its release (capture) or a long hold (cancel); -1 none */
    Uint32 pendSince;
} s_PadCap = { -1 };
#define PADCAP_HOLD_MS 2000   /* hold a button this long while armed = unbind */
/* (PADCAP_CANCEL_HOLD_MS is retired: a NEW button held is an unbind
 * too, at PADCAP_HOLD_MS like the arming button; the popup says "Del or Hold to
 * Unbind") */

/* The control a capture just took (or the button a hold-unbind was done
 * with), which the merge keeps off the game until it reads up (see
 * portInputPadMerge). slot -1 = nothing held over. */
struct PadCapHold s_PadCapHold = { -1, { 0, 0, 0 } };

/**
 * 1 once a button that was down when the capture armed (in practice the A that
 * armed it) has stayed down for PADCAP_HOLD_MS; the caller unbinds the row and
 * cancels. The button is then held over like a captured one, or the blackout
 * would lift under the still-down A and re-arm the row it just cleared.
 */
s32 portInputPadCaptureHoldLong(void)
{
    int i;

    if (s_PadCap.slot >= 0 && !s_PadCap.done && s_PadCap.pendBtn >= 0
        && (Sint32) (SDL_GetTicks() - s_PadCap.pendSince) >= PADCAP_HOLD_MS)
    {   /* A NEW BUTTON HELD = UNBIND. It is still down
             * (portInputPadCaptureTick takes it, and clears pendBtn, on its
             * release); its release is kept off the game like the arming
             * button's. */
        s_PadCapHold.slot = s_PadCap.slot;
        s_PadCapHold.entry.kind = 'b';
        s_PadCapHold.entry.idx = (s16) s_PadCap.pendBtn;
        s_PadCapHold.entry.dir = 0;
        return 1;
    }

    if (!(s_PadCap.slot >= 0 && !s_PadCap.done && s_PadCap.holdSince != 0
          && (Sint32) (SDL_GetTicks() - s_PadCap.holdSince) >= PADCAP_HOLD_MS))
    {
        return 0;
    }
    for (i = 0; i < s_PadCap.nb; i++)
    {
        if (s_PadCap.baseBtn[i])
        {
            s_PadCapHold.slot = s_PadCap.slot;
            s_PadCapHold.entry.kind = 'b';
            s_PadCapHold.entry.idx = (s16) i;
            s_PadCapHold.entry.dir = 0;
            break;
        }
    }
    return 1;
}

/** 1 = this slot is mid-capture, so its input must not reach the game. */
int inputPadCaptureBlanks(int slot)
{
    return s_PadCap.slot == slot && !s_PadCap.done;
}

void portInputPadCaptureCancel(void)
{
    s_PadCap.slot = -1;
    s_PadCap.done = 0;
    s_PadCap.token[0] = '\0';
}

/**
 * Write every control of this slot into midas.ini as it stands now, unless the
 * slot already has a custom map; without this the first rebind unbinds
 * everything else on the pad (see point 1 of the block comment). One ini write
 * for the lot.
 */
/**
 * Write a whole map to a slot: live, and into midas.ini in ONE pass rather than
 * forty-one in-place rewrites. Shared by the seed below and by applying a
 * layout, because they are the same operation with different values.
 */
void inputPadWriteVals(int slot, const char *const *in)
{
    extern s32 portIniWriteStrs(const char *section, const char *const *keys, const char *const *vals, s32 n);
    static char keybuf[PM_COUNT + 1][24];
    static char valbuf[PM_COUNT][64];
    const char *keys[PM_COUNT + 1];
    const char *vals[PM_COUNT + 1];
    int i;

    for (i = 0; i < PM_COUNT; i++)
    {
        SDL_snprintf(keybuf[i], sizeof(keybuf[i]), "pad%d_%s", slot + 1, sPadMapNames[i]);
        SDL_strlcpy(valbuf[i], (in[i] != NULL && in[i][0] != '\0') ? in[i] : "-", sizeof(valbuf[i]));
        keys[i] = keybuf[i];
        vals[i] = valbuf[i];
        inputSetMapList(slot, i, valbuf[i], 1);
    }
    /* The map now belongs to the ini, not the seed: leaving the seeded flag set
     * let inputCloseController wipe every row on a hotplug drop, and the reopen
     * skips seeding a custom map, leaving the pad with nothing bound. */
    s_PadMapSeeded[slot] = 0;
    /* ...and it is written with SDL3's raw indices (inputPadLabelsMigrate) */
    s_PadSdl3Labels[slot] = 1;
    SDL_snprintf(keybuf[PM_COUNT], sizeof(keybuf[0]), "pad%d_sdl3_labels", slot + 1);
    keys[PM_COUNT] = keybuf[PM_COUNT];
    vals[PM_COUNT] = "1";
    portIniWriteStrs("[input]", keys, vals, PM_COUNT + 1);
}

/* ONE swap per saved map: midas.ini's padN_* were written by the SDL2 build
 * when padN_sdl3_labels is missing, so a Switch pad that flips (above) would
 * otherwise play with A and B, X and Y traded. Marked, swapped or not, so the
 * map is not swapped again by the next pad in the slot. */
void inputPadLabelsMigrate(int slot)
{
    extern s32 portVideoIniSetKey(const char *key, const char *value);
    SDL_Gamepad *c = s_Pads[slot];
    char key[24];

    if (s_PadSdl3Labels[slot] || !s_PadMapCustom[slot])
    {
        return;
    }
    if (inputPadFlipsLabels(c))
    {
        static char live[PM_COUNT][64];
        const char *vals[PM_COUNT];
        char one[16];
        int moved = 0;
        int i, a;

        for (i = 0; i < PM_COUNT; i++)
        {
            moved += inputPadLabelSwapEntry(c, &s_PadMap[slot][i]);
            inputMapTokenText(&s_PadMap[slot][i], live[i], sizeof(live[i]));
            for (a = 0; a < PM_MAX_ALT && s_PadMapAlt[slot][i][a].kind != 0; a++)
            {
                moved += inputPadLabelSwapEntry(c, &s_PadMapAlt[slot][i][a]);
                inputMapTokenText(&s_PadMapAlt[slot][i][a], one, sizeof(one));
                SDL_strlcat(live[i], ",", sizeof(live[i]));
                SDL_strlcat(live[i], one, sizeof(live[i]));
            }
            vals[i] = live[i];
        }
        inputPadWriteVals(slot, vals);   /* marks the slot too */
        portConLogf("ge: input: player %d: %d saved Switch face button bind(s) moved from SDL2's labels to SDL3's positions\n",
                slot + 1, moved);
        return;
    }
    SDL_snprintf(key, sizeof(key), "pad%d_sdl3_labels", slot + 1);
    portVideoIniSetKey(key, "1");
}

void inputPadWriteAll(int slot, char tok[][16])
{
    const char *vals[PM_COUNT];
    int i;

    for (i = 0; i < PM_COUNT; i++)
    {
        vals[i] = tok[i];
    }
    inputPadWriteVals(slot, vals);
}

/* raw device: the tokens that spell out what inputPrintDefaultMap calls the
 * fallback, less what this device cannot deliver (as the readback shows it).
 * The seed writes them out, and a save of a never-rebound raw pad stores them. */
void inputRawFallbackTokens(int slot, char tok[][16])
{
    int i;

    for (i = 0; i < PM_UNBOUND_FIRST; i++)
    {
        SDL_strlcpy(tok[i], (s_Joys[slot] != NULL && inputRawFallbackLacks(slot, s_Joys[slot], i)) ? "-" : sPadRawFallback[i], 16);
    }
    for (i = PM_UNBOUND_FIRST; i < PM_COUNT; i++) SDL_strlcpy(tok[i], "-", 16);
    if (s_Joys[slot] != NULL && SDL_GetNumJoystickAxes(s_Joys[slot]) >= 4)
    {   /* the fallback ALSO presses C from axes 2/3 (portInputPadMerge);
             * without these the first rebind would cost the C stick its C buttons */
        static const char *const cAxis[4] = { "a3-", "a3+", "a2-", "a2+" };

        for (i = 0; i < 4; i++)
        {
            if (tok[PM_CUP + i][0] == '-')
            {
                SDL_strlcpy(tok[PM_CUP + i], cAxis[i], 16);
            }
            else
            {
                SDL_strlcat(tok[PM_CUP + i], ",", 16);
                SDL_strlcat(tok[PM_CUP + i], cAxis[i], 16);
            }
        }
    }
}

s32 portInputPadSeedMap(s32 dev)
{
    char tok[PM_COUNT][16];
    s32 slot = portInputDeviceSlot(dev);
    int i;

    if (slot < 0)
    {
        return 0;
    }
    if (s_PadMapCustom[slot])
    {
        return 1;   /* already every key's own master: nothing to protect */
    }
    if (s_Pads[slot] != NULL && s_PadMapSeeded[slot])
    {   /* the LIVE seeded map, as it stands: re-resolving would pick whatever
             * layout matches first NOW (maybe another player's same-model save)
             * and rewrite this pad from it, n64 class and all */
        static char live[PM_COUNT][64];
        const char *vals[PM_COUNT];
        int a;

        for (i = 0; i < PM_COUNT; i++)
        {
            inputMapTokenText(&s_PadMap[slot][i], live[i], sizeof(live[i]));
            for (a = 0; a < PM_MAX_ALT; a++)
            {
                char one[16];

                if (s_PadMapAlt[slot][i][a].kind == 0)
                {
                    continue;
                }
                inputMapTokenText(&s_PadMapAlt[slot][i][a], one, sizeof(one));
                if (SDL_strcmp(live[i], "-") == 0)
                {
                    SDL_strlcpy(live[i], one, sizeof(live[i]));
                }
                else
                {
                    SDL_strlcat(live[i], ",", sizeof(live[i]));
                    SDL_strlcat(live[i], one, sizeof(live[i]));
                }
            }
            vals[i] = live[i];
        }
        inputPadWriteVals(slot, vals);
        portConLogf("ge: input: player %d had the built-in layout; wrote it out as %d keys so a rebind cannot unbind the rest\n",
                (int) slot + 1, (int) PM_COUNT);
        return 1;
    }
    if (s_Pads[slot] != NULL)
    {   /* ForSlot, NOT the slot-less one: this is the path that WRITES midas.ini, so
         * using the plain lookup here quietly ignored padN_layout and seeded the
         * first match instead of the layout the player had chosen. */
        inputDefaultTokensForSlot(slot, s_Pads[slot], tok);
    }
    else
    {
        inputRawFallbackTokens(slot, tok);
    }
    inputPadWriteAll(slot, tok);
    portConLogf("ge: input: player %d had the built-in layout; wrote it out as %d keys so a rebind cannot unbind the rest\n",
            (int) slot + 1, (int) PM_COUNT);
    return 1;
}

/**
 * Called by video.c's live setter (e.g. the console's `set`) BEFORE writing one
 * padN_<control> key, so an occupied slot is seeded first like an in-game
 * rebind instead of going custom with that key alone. Never from the boot ini
 * parse; 0 = not a pad-control key or no pad.
 */
s32 portInputPadSeedForKey(const char *key)
{
    int slot;
    int i;

    if (key == NULL || SDL_strncmp(key, "pad", 3) != 0 || key[3] < '1' || key[3] > '0' + INPUT_MAX_PADS
        || key[4] != '_')
    {
        return 0;
    }
    slot = key[3] - '1';
    for (i = 0; i < PM_COUNT; i++)
    {
        if (SDL_strcmp(key + 5, sPadMapNames[i]) == 0)
        {
            const s32 dev = portInputSlotDevice(slot);

            return (dev > 0) ? portInputPadSeedMap(dev) : 0;
        }
    }
    return 0;
}

/** Arm a capture on this device. 0 = it has no device to listen to. */
s32 portInputPadCaptureBegin(s32 dev)
{
    s32 slot = portInputDeviceSlot(dev);
    int i;

    portInputPadCaptureCancel();
    if (slot < 0 || (s_Pads[slot] == NULL && s_Joys[slot] == NULL))
    {
        return 0;
    }
    s_PadCap.slot = slot;
    s_PadCap.anyBaseDown = 0;
    s_PadCap.holdSince = 0;
    s_PadCap.settle = 1;
    s_PadCap.armedAt = SDL_GetTicks();
    s_PadCap.pendBtn = -1;
    s_PadCap.done = 0;
    s_PadCap.token[0] = '\0';
    for (i = 0; i < SDL_GAMEPAD_AXIS_COUNT; i++)
    {
        s_PadCap.gcBase[i] = 0;
    }
    return 1;
}

/** The joystick handle behind a slot, mapped or raw. */
SDL_Joystick *inputSlotJoystick(int slot)
{
    if (s_Pads[slot] != NULL)
    {
        return SDL_GetGamepadJoystick(s_Pads[slot]);
    }
    return s_Joys[slot];
}

/* 1 = button/hat entry e is what control pm of this slot answers to now:
 * the live map (primary or alternate), or the raw fallback on an unmapped
 * pad that has no map of its own */
int inputCapIsControl(int slot, int pm, const PadMapEntry *e)
{
    PadMapEntry fb;
    int a;

    if (s_PadMap[slot][pm].kind == e->kind && s_PadMap[slot][pm].idx == e->idx
        && (e->kind != 'h' || (s_PadMap[slot][pm].dir & e->dir) != 0))
    {
        return 1;
    }
    for (a = 0; a < PM_MAX_ALT; a++)
    {
        const PadMapEntry *x = &s_PadMapAlt[slot][pm][a];

        if (x->kind == e->kind && x->idx == e->idx && (e->kind != 'h' || (x->dir & e->dir) != 0))
        {
            return 1;
        }
    }
    if (s_Pads[slot] == NULL && !s_PadMapCustom[slot] && pm < PM_UNBOUND_FIRST
        && inputParseMapToken(sPadRawFallback[pm], &fb))
    {
        return fb.kind == e->kind && fb.idx == e->idx && (e->kind != 'h' || (fb.dir & e->dir) != 0);
    }
    return 0;
}

/**
 * One frame of an armed capture. 1 when it has finished, after which
 * portInputPadCaptureTake hands over the token ("" = gave up).
 */
s32 portInputPadCaptureTick(void)
{
    SDL_Joystick *joy;
    int slot = s_PadCap.slot;
    int btnHit = -1, hatHit = -1, hatVal = 0;
    int i;

    if (slot < 0 || s_PadCap.done)
    {
        return s_PadCap.slot >= 0 && s_PadCap.done;
    }
    joy = inputSlotJoystick(slot);
    if (joy == NULL)
    {
        s_PadCap.done = 1;   /* device went away mid-capture */
        return 1;
    }
    if (s_PadCap.settle > 0)
    {
        if ((Sint32) (SDL_GetTicks() - s_PadCap.armedAt) >= PADCAP_SETTLE_MS)
        {   /* take the at-rest baseline once the pad has reported something */
            s_PadCap.settle = 0;
            s_PadCap.nb = SDL_GetNumJoystickButtons(joy); if (s_PadCap.nb > 64) s_PadCap.nb = 64;
            s_PadCap.na = SDL_GetNumJoystickAxes(joy);    if (s_PadCap.na > 32) s_PadCap.na = 32;
            s_PadCap.nh = SDL_GetNumJoystickHats(joy);    if (s_PadCap.nh > 8)  s_PadCap.nh = 8;
            for (i = 0; i < s_PadCap.nb; i++) s_PadCap.baseBtn[i] = SDL_GetJoystickButton(joy, i);
            for (i = 0; i < s_PadCap.na; i++) s_PadCap.baseAxis[i] = SDL_GetJoystickAxis(joy, i);
            for (i = 0; i < s_PadCap.nh; i++) s_PadCap.baseHat[i] = SDL_GetJoystickHat(joy, i);
            for (i = 0; i < SDL_GAMEPAD_AXIS_COUNT; i++)
            {
                s_PadCap.gcBase[i] = s_Pads[slot] ? SDL_GetGamepadAxis(s_Pads[slot], (SDL_GamepadAxis) i) : 0;
            }
        }
        return 0;
    }
    if ((Sint32) (SDL_GetTicks() - s_PadCap.armedAt) > PADCAP_TIMEOUT_MS)
    {
        s_PadCap.done = 1;
        s_PadCap.token[0] = '\0';
        return 1;
    }

    /* The baseline follows a release: the A that armed the row is in the
     * baseline so it isn't captured, but once seen UP it is struck out, so
     * pressing A again captures it (hats too); a baseline button still held
     * long enough is hold-to-unbind (portInputPadCaptureHoldLong). */
    s_PadCap.anyBaseDown = 0;
    for (i = 0; i < s_PadCap.nb; i++)
    {
        if (s_PadCap.baseBtn[i])
        {
            if (!SDL_GetJoystickButton(joy, i))
            {
                s_PadCap.baseBtn[i] = 0;
            }
            else
            {
                s_PadCap.anyBaseDown = 1;
            }
        }
    }
    for (i = 0; i < s_PadCap.nh; i++)
    {
        if (s_PadCap.baseHat[i] != SDL_HAT_CENTERED && SDL_GetJoystickHat(joy, i) == SDL_HAT_CENTERED)
        {
            s_PadCap.baseHat[i] = SDL_HAT_CENTERED;
        }
    }
    if (!s_PadCap.anyBaseDown)
    {
        s_PadCap.holdSince = 0;
    }
    else if (s_PadCap.holdSince == 0)
    {
        s_PadCap.holdSince = SDL_GetTicks();
    }

    /* A button is captured on its RELEASE, and a hold to PADCAP_HOLD_MS unbinds
     * instead, so no button is reserved as "cancel" and every button is
     * bindable. Hats and axes still capture on the push. */
    if (s_PadCap.pendBtn >= 0)
    {
        if (SDL_GetJoystickButton(joy, s_PadCap.pendBtn))
        {
            return 0;
        }
        SDL_snprintf(s_PadCap.token, sizeof(s_PadCap.token), "b%d", s_PadCap.pendBtn);
        s_PadCap.done = 1;
        portConLogf("ge: input: captured %s on player %d\n", s_PadCap.token, slot + 1);
        return 1;
    }

    /* BUTTONS AND HATS FIRST: a pad whose first report arrives with the press
     * moves its trigger axes in the same poll, and the button is what the
     * player meant (probe rule 1). */
    for (i = 0; i < s_PadCap.nb; i++)
    {
        if (!s_PadCap.baseBtn[i] && SDL_GetJoystickButton(joy, i))
        {
            btnHit = i;
            break;
        }
    }
    if (btnHit >= 0)
    {
        s_PadCap.pendBtn = btnHit;   /* see above: decided on release / after a hold */
        s_PadCap.pendSince = SDL_GetTicks();
        return 0;
    }
    for (i = 0; btnHit < 0 && i < s_PadCap.nh; i++)
    {
        u8 h = SDL_GetJoystickHat(joy, i);

        if (h != s_PadCap.baseHat[i] && h != SDL_HAT_CENTERED)
        {
            hatHit = i;
            hatVal = h;
            break;
        }
    }
    if (btnHit >= 0)
    {
        SDL_snprintf(s_PadCap.token, sizeof(s_PadCap.token), "b%d", btnHit);
    }
    else if (hatHit >= 0)
    {
        const char d = (hatVal & SDL_HAT_UP) ? 'u' : (hatVal & SDL_HAT_DOWN) ? 'd'
                     : (hatVal & SDL_HAT_LEFT) ? 'l' : 'r';
        SDL_snprintf(s_PadCap.token, sizeof(s_PadCap.token), "h%d%c", hatHit, d);
    }
    else if (s_Pads[slot] != NULL)
    {
        /* MAPPED pad: read axes through the GameController API, where a
         * trigger rests at 0, and turn the SDL axis back into a raw token
         * through the device's own mapping (probe's note). */
        for (i = 0; i < SDL_GAMEPAD_AXIS_COUNT; i++)
        {
            s32 v = SDL_GetGamepadAxis(s_Pads[slot], (SDL_GamepadAxis) i);
            s32 d = v - s_PadCap.gcBase[i];

            /* A release is not a press: every axis rests at 0 through this API,
             * so a move ending nearer 0 than it started is the control being
             * let go (e.g. a trigger held at arm time). Re-baseline and keep
             * waiting for a real push. */
            if ((d > PADCAP_AXIS || d < -PADCAP_AXIS) && SDL_abs(v) < SDL_abs(s_PadCap.gcBase[i]))
            {
                s_PadCap.gcBase[i] = v;
                continue;
            }
            if (d > PADCAP_AXIS || d < -PADCAP_AXIS)
            {
                inputAxisToken(s_Pads[slot], (SDL_GamepadAxis) i, (d < 0) ? -1 : 1,
                        s_PadCap.token, sizeof(s_PadCap.token));
                if (s_PadCap.token[0] == '-')
                {
                    s_PadCap.token[0] = '\0';   /* SDL names it but the device cannot spell it */
                }
                break;
            }
        }
    }
    else
    {
        /* RAW device: an axis that lands exactly on an endpoint from a zero
         * baseline is the first report, not a push - re-baseline (probe rule 2) */
        for (i = 0; i < s_PadCap.na; i++)
        {
            s16 v = SDL_GetJoystickAxis(joy, i);
            s32 d = (s32) v - (s32) s_PadCap.baseAxis[i];

            if (d <= PADCAP_AXIS && d >= -PADCAP_AXIS)
            {
                continue;
            }
            if (s_PadCap.baseAxis[i] == 0 && (v == -32768 || v == 32767))
            {
                s_PadCap.baseAxis[i] = v;
                continue;
            }
            {   /* A RELEASE IS NOT A PRESS here either (the mapped rule above):
                             * a trigger pulled when the row armed would bind
                             * its release, which then reads held at rest and
                             * the hold-over never lets go */
                const s32 seen = (i < 32 && (s_PadAxisRestSeen[slot] & (1u << i)) != 0);
                const s32 rest = seen ? s_PadAxisRest[slot][i] : 0;

                /* only with the rest LEARNED: with 0 assumed for a never-read
                 * raw trigger, its first light squeeze would look like a
                 * release and bind the let-go direction */
                if (seen && SDL_abs((s32) v - rest) < SDL_abs((s32) s_PadCap.baseAxis[i] - rest))
                {
                    s_PadCap.baseAxis[i] = v;
                    continue;
                }
            }
            SDL_snprintf(s_PadCap.token, sizeof(s_PadCap.token), "a%d%c", i, (d < 0) ? '-' : '+');
            break;
        }
    }

    if (s_PadCap.token[0] != '\0')
    {
        s_PadCap.done = 1;
        portConLogf("ge: input: captured %s on player %d\n", s_PadCap.token, slot + 1);
        return 1;
    }
    return 0;
}

/** The captured token, or "" when the capture gave up. Ends the arm. */
s32 portInputPadCaptureTake(char *out, s32 len)
{
    const int got = (s_PadCap.slot >= 0 && s_PadCap.done && s_PadCap.token[0] != '\0');

    if (out != NULL && len > 0)
    {
        SDL_strlcpy(out, got ? s_PadCap.token : "", (size_t) len);
    }
    if (got && inputParseMapToken(s_PadCap.token, &s_PadCapHold.entry))
    {
        s_PadCapHold.slot = s_PadCap.slot;
    }
    portInputPadCaptureCancel();
    return got;
}

/**
 * Bind (or with token NULL / "-", unbind) one control on a pad. Seeds the
 * slot's map first - see point 1 above - then writes the key live and to
 * midas.ini through the ordinary setter.
 */

/* One pad control's bind, from every menu (folder, watch) and the console.
 * Player 1's device record is saved at once after it (portInputDevRecSaveP1). */
s32 portInputPadBindSet(s32 dev, const char *name, const char *token)
{
    const s32 r = inputPadBindSetOne(dev, name, token);

    if (r && portInputDeviceSlot(dev) == 0)
    {
        portInputDevRecSaveP1();
    }
    return r;
}

s32 inputPadBindSetOne(s32 dev, const char *name, const char *token)
{
    extern s32 portVideoIniSetKey(const char *key, const char *value);
    char key[32];

    if (name == NULL || !portInputDeviceIniKey(dev, name, key, (s32) sizeof(key)))
    {
        return 0;
    }
    if (!portInputPadSeedMap(dev))
    {
        return 0;
    }
    {   /* an AXIS on a movement / look row is the stick, not a button - see
         * inputDigitalRowStick. The digital row is cleared only if it held
         * an axis itself (the old on/off binding); a d-pad on it stays. */
        int spm, flip;
        const s32 slot = portInputDeviceSlot(dev);
        int trig = 0;

        if (token != NULL && token[0] == 'a' && token[1] >= '0' && token[1] <= '9' && slot >= 0)
        {   /* NOT a trigger: it rests at one end, and as the Move stick it
                     * would walk Bond backwards non-stop. A trigger stays a
                     * digital row (gated on trigger_threshold from its rest). */
            const int ax = SDL_atoi(token + 1);

            trig = inputAxisTriggerByMapping(slot, ax);
            if (trig < 0)
            {   /* raw pad: its learned rest, if it has one */
                trig = (ax < 32 && (s_PadAxisRestSeen[slot] & (1u << ax)) != 0
                        && (s_PadAxisRest[slot][ax] <= -INPUT_TRIGGER_REST || s_PadAxisRest[slot][ax] >= INPUT_TRIGGER_REST));
            }
        }
        if (token != NULL && token[0] == 'a' && token[1] >= '0' && token[1] <= '9'
            && slot >= 0 && !trig && inputDigitalRowStick(name, &spm, &flip))
        {
            char stok[16];
            char skey[32];

            SDL_strlcpy(stok, token, sizeof(stok));
            if (flip)
            {
                inputAxisTokenFlip(stok);
            }
            {
                const int dpm = inputPmIndex(name);
                char keep[96];
                int dropped = 0;
                int a2;

                /* EVERY axis on the row goes, primary or alternate (an older
                 * capture could ADD "h0u,a1-"), and its d-pad entries stay */
                keep[0] = '\0';
                for (a2 = -1; dpm >= 0 && a2 < PM_MAX_ALT; a2++)
                {
                    const PadMapEntry *de = (a2 < 0) ? &s_PadMap[slot][dpm] : &s_PadMapAlt[slot][dpm][a2];
                    char t[16];

                    if (de->kind == 'a')
                    {
                        dropped = 1;
                    }
                    if (de->kind == 0 || de->kind == 'a')
                    {
                        continue;
                    }
                    inputMapTokenText(de, t, sizeof(t));
                    if (keep[0] != '\0')
                    {
                        SDL_strlcat(keep, ",", sizeof(keep));
                    }
                    SDL_strlcat(keep, t, sizeof(keep));
                }
                if (dropped)
                {
                    portVideoIniSetKey(key, (keep[0] != '\0') ? keep : "-");
                }
            }
            if (!portInputDeviceIniKey(dev, sPadMapNames[spm], skey, (s32) sizeof(skey)))
            {
                return 0;
            }
            return portVideoIniSetKey(skey, stok);
        }
        /* UNBINDING a row that is showing the stick: the stick is what the
         * player is looking at, so that is what goes */
        if ((token == NULL || token[0] == '\0' || token[0] == '-')
            && slot >= 0 && inputDigitalRowStick(name, &spm, &flip))
        {
            const int dpm = inputPmIndex(name);

            if (dpm >= 0 && s_PadMap[slot][dpm].kind == 0 && s_PadMap[slot][spm].kind == 'a')
            {
                char skey[32];

                if (portInputDeviceIniKey(dev, sPadMapNames[spm], skey, (s32) sizeof(skey)))
                {
                    portVideoIniSetKey(skey, "-");
                }
            }
        }
    }
    if (token != NULL && token[0] != '\0' && token[0] != '-')
    {   /* A capture ADDS to the row like the keyboard's (e.g. zoom on both
         * D-pad and stick): primary plus up to PM_MAX_ALT
             * alternates, oldest dropped when full, no duplicates. Unbinding
             * (the "-" path below) still clears the whole row. */
        const s32 slot = portInputDeviceSlot(dev);
        const int pm = inputPmIndex(name);
        PadMapEntry cur[1 + PM_MAX_ALT];
        PadMapEntry add;
        char list[96];
        int n = 0;
        int a, k;

        if (slot >= 0 && pm >= 0 && inputParseMapToken(token, &add))
        {
            if (s_PadMap[slot][pm].kind != 0)
            {
                cur[n++] = s_PadMap[slot][pm];
            }
            for (a = 0; a < PM_MAX_ALT; a++)
            {
                if (s_PadMapAlt[slot][pm][a].kind != 0)
                {
                    cur[n++] = s_PadMapAlt[slot][pm][a];
                }
            }
            for (k = 0; k < n; k++)
            {
                if (cur[k].kind == add.kind && cur[k].idx == add.idx && cur[k].dir == add.dir)
                {
                    return 1;   /* already on the row */
                }
            }
            if (n == 1 + PM_MAX_ALT)
            {   /* full: the oldest goes */
                for (k = 1; k < n; k++)
                {
                    cur[k - 1] = cur[k];
                }
                n--;
            }
            cur[n++] = add;
            list[0] = '\0';
            for (k = 0; k < n; k++)
            {
                char t[16];

                inputMapTokenText(&cur[k], t, sizeof(t));
                if (k > 0)
                {
                    SDL_strlcat(list, ",", sizeof(list));
                }
                SDL_strlcat(list, t, sizeof(list));
            }
            return portVideoIniSetKey(key, list);
        }
    }
    return portVideoIniSetKey(key, (token != NULL && token[0] != '\0') ? token : "-");
}

/**
 * GE_PADBIND=<control>=<token>: bind it on player 1 once, a few polls in. A
 * headless test of everything after a capture (seed before write, live + midas.ini
 * write, readback naming) without needing a finger. Never set in midas.ini.
 */
void inputPadBindHarness(void)
{
    static int state = -1;
    static u32 polls;
    static char ctl[32], tok[16];

    if (state == 0)
    {
        return;
    }
    if (state < 0)
    {
        const char *e = getenv("GE_PADBIND");
        const char *eq = (e != NULL) ? SDL_strchr(e, '=') : NULL;

        state = 0;
        if (eq == NULL || eq == e)
        {
            return;
        }
        SDL_strlcpy(ctl, e, (size_t) ((eq - e) + 1 > (int) sizeof(ctl) ? (int) sizeof(ctl) : (eq - e) + 1));
        SDL_strlcpy(tok, eq + 1, sizeof(tok));
        state = 1;
        polls = 0;
        return;
    }
    if (++polls < 30)
    {
        return;   /* let the slots settle first */
    }
    state = 0;
    if (!inputSlotBusy(0))
    {   /* device 1 is the first OCCUPIED slot, player 1 only when slot 0
             * holds a pad */
        portConLogf("ge: input: GE_PADBIND refused (no pad in player 1)\n");
        return;
    }
    portConLogf("ge: input: GE_PADBIND %s = %s on player 1\n", ctl, tok);
    if (!portInputPadBindSet(1, ctl, tok))
    {
        portConLogf("ge: input: GE_PADBIND refused (no pad in player 1, or no such control)\n");
        return;
    }
    {
        char text[64];

        if (portInputDeviceBindText(1, ctl, text, (s32) sizeof(text)))
        {
            portConLogf("ge: input: %s now reads '%s'\n", ctl, text);
        }
    }
}

/**
 * GE_PADLAYOUT=list | save | apply=<name> | delete=<name>: do it once on player
 * 1, a few polls in, to test whole named layouts the way the bind harness above
 * tests one control. Never set in midas.ini.
 */
void inputPadLayoutHarness(void)
{
    static int state = -1;
    static u32 polls;
    static char op[16], arg[64];
    int i;

    if (state == 0)
    {
        return;
    }
    if (state < 0)
    {
        const char *e = getenv("GE_PADLAYOUT");
        const char *eq;

        state = 0;
        if (e == NULL || e[0] == '\0')
        {
            return;
        }
        eq = SDL_strchr(e, '=');
        if (eq != NULL)
        {
            int n = (int) (eq - e) + 1;
            SDL_strlcpy(op, e, (size_t) (n > (int) sizeof(op) ? (int) sizeof(op) : n));
            SDL_strlcpy(arg, eq + 1, sizeof(arg));
        }
        else
        {
            SDL_strlcpy(op, e, sizeof(op));
            arg[0] = '\0';
        }
        state = 1;
        polls = 0;
        return;
    }
    if (++polls < 40)
    {
        return;   /* after the bind harness, so save sees a rebound pad */
    }
    state = 0;
    if (SDL_strcasecmp(op, "list") == 0)
    {
        for (i = 0; i < portInputLayoutCount(); i++)
        {
            portConLogf("ge: input: layout %d '%s'%s\n", i, portInputLayoutName(i),
                    portInputLayoutIsUser(i) ? " (saved)" : "");
        }
        return;
    }
    if ((SDL_strcasecmp(op, "save") == 0 || SDL_strcasecmp(op, "apply") == 0) && !inputSlotBusy(0))
    {   /* device 1 is the first OCCUPIED slot: with player 1 on the keyboard
             * it is player 2's pad */
        portConLogf("ge: input: GE_PADLAYOUT %s refused (no pad in player 1)\n", op);
        return;
    }
    if (SDL_strcasecmp(op, "save") == 0)
    {
        portInputLayoutSaveCurrent(1, (arg[0] != '\0') ? arg : NULL);
        return;
    }
    for (i = 0; i < portInputLayoutCount(); i++)
    {
        if (SDL_strcasecmp(portInputLayoutName(i), arg) != 0)
        {
            continue;
        }
        if (SDL_strcasecmp(op, "apply") == 0)
        {
            portInputLayoutApply(1, i);
        }
        else if (SDL_strcasecmp(op, "delete") == 0)
        {
            portInputLayoutDelete(i);
        }
        return;
    }
    portConLogf("ge: input: GE_PADLAYOUT: no layout called '%s'\n", arg);
}

/** midas.ini key for a device's control: "padN_<name>". 0 = not a pad device. */
s32 portInputDeviceIniKey(s32 dev, const char *name, char *buf, s32 len)
{
    s32 slot = portInputDeviceSlot(dev);

    if (slot < 0 || name == NULL || buf == NULL || len <= 0)
    {
        return 0;
    }
    SDL_snprintf(buf, (size_t) len, "pad%d_%s", slot + 1, name);
    return 1;
}
