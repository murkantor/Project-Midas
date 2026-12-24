/**
 * input_tools.c - the launcher's utilities that run and exit: list pads, capture, calibrate, rumble test
 * (main.c calls them before any window opens).
 * Split out of input_pc.c; the shared state and helpers are in input_internal.h.
 */
#include "input_internal.h"

/**
 * GE_LISTPADS=1: prints every joystick SDL can see
 * (index, GUID, mapped/raw, name), then exits before any window opens. Called
 * from main() once the root dir is known, since the mappings DB lives next to
 * the exe.
 */

void portInputListPadsAndExit(void)
{
    SDL_JoystickID ids[INPUT_MAX_DEVICES];
    int jidx;
    int n;

    portRaphnetProbeMode();   /* a running game shares the adapter */
    inputBackendHints();
    if (!SDL_InitSubSystem(SDL_INIT_GAMEPAD))
    {
        printf("ge: pads 0 (SDL: %s)\n", SDL_GetError());
        exit(0);
    }
    inputLoadMappingDb();   /* (UTF-8-safe path, see inputLoadMappingDb) */
    SDL_UpdateGamepads();

    n = inputJoyList(ids, INPUT_MAX_DEVICES);
    printf("ge: pads %d\n", n);
    for (jidx = 0; jidx < n; jidx++)
    {
        char g[40];
        const char *name;

        SDL_GUIDToString(SDL_GetJoystickGUIDForID(ids[jidx]), g, sizeof(g));
        name = SDL_IsGamepad(ids[jidx]) ? SDL_GetGamepadNameForID(ids[jidx])
                                        : SDL_GetJoystickNameForID(ids[jidx]);
        printf("ge: pad %d guid=%s %s name=%s\n",
               jidx, g, SDL_IsGamepad(ids[jidx]) ? "mapped" : "raw",
               (name != NULL) ? name : "?");
        inputPrintDefaultMap(jidx, ids[jidx]);
        inputPrintPadNames(jidx, ids[jidx]);
        inputPrintPadSdl(jidx, ids[jidx]);
    }
    if (portRaphnetAvailable())
    {
        int chan;
        for (chan = 0; chan < 2; chan++)
        {
            s32 r = portRaphnetPoll(chan, NULL, NULL, NULL);
            printf("ge: rpad %d %s name=%s\n", chan,
                   (r == 1) ? "present" : "empty", portRaphnetName());
        }
    }
    fflush(stdout);
    exit(0);
}

/**
 * "ge: padnames <jidx> b0=A|b1=B|a4+=LT|h0u=D-Pad Up|...": the device's raw
 * tokens named through its SDL mapping, so the launcher shows real button names
 * instead of "button 3". Names follow the controller type (PlayStation: Cross,
 * Circle, L1, Share...), else Xbox-style; '|' separates pairs because names
 * contain spaces.
 */
void inputPrintPadNames(int jidx, SDL_JoystickID id)
{
    SDL_Gamepad *c;
    char tok[16];
    int ps = 0;
    int b;
    int a;

    if (!SDL_IsGamepad(id))
    {
        return;
    }
    c = SDL_OpenGamepad(id);
    if (c == NULL)
    {
        return;
    }
    {
        SDL_GamepadType t = SDL_GetGamepadType(c);
        ps = (t == SDL_GAMEPAD_TYPE_PS3 || t == SDL_GAMEPAD_TYPE_PS4 || t == SDL_GAMEPAD_TYPE_PS5);
    }
    printf("ge: padnames %d", jidx);
    for (b = 0; b < SDL_GAMEPAD_BUTTON_COUNT; b++)
    {
        const char *nm;
        inputBindToken(tok, sizeof(tok), inputPadBindButton(c, (SDL_GamepadButton) b), 1);
        if (tok[0] == '-')
        {
            continue;
        }
        nm = inputPadButtonName(ps ? PADSTYLE_PS : inputPadStyle(c), (SDL_GamepadButton) b);
        if (nm == NULL)
        {
            continue;
        }
        printf("|%s=%s", tok, nm);
    }
    for (a = 0; a < SDL_GAMEPAD_AXIS_COUNT; a++)
    {
        if (a <= SDL_GAMEPAD_AXIS_RIGHTY)
        {
            int d;
            for (d = -1; d <= 1; d += 2)
            {
                inputAxisToken(c, (SDL_GamepadAxis) a, d, tok, sizeof(tok));
                if (tok[0] != '-')
                {
                    printf("|%s=%s", tok, inputPadAxisName(ps ? PADSTYLE_PS : inputPadStyle(c), (SDL_GamepadAxis) a, d));
                }
            }
        }
        else
        {
            inputAxisToken(c, (SDL_GamepadAxis) a, 1, tok, sizeof(tok));
            if (tok[0] != '-')
            {
                printf("|%s=%s", tok, inputPadAxisName(ps ? PADSTYLE_PS : inputPadStyle(c), (SDL_GamepadAxis) a, 1));
            }
        }
    }
    printf("\n");
    SDL_CloseGamepad(c);
}

/**
 * "ge: padsdl <jidx> a=b0 b=b1 ... dpup=h0u leftx-=a0- ... righttrigger=a5+":
 * the device's SDL control names -> raw tokens. The launcher's layout presets
 * are written in these names, so one preset applies to any mapped pad.
 */
void inputPrintPadSdl(int jidx, SDL_JoystickID id)
{
    SDL_Gamepad *c;
    char tok[16];
    int b;
    int a;

    if (!SDL_IsGamepad(id))
    {
        return;
    }
    c = SDL_OpenGamepad(id);
    if (c == NULL)
    {
        return;
    }
    printf("ge: padsdl %d", jidx);
    for (b = 0; b < SDL_GAMEPAD_BUTTON_COUNT; b++)
    {
        const char *nm = SDL_GetGamepadStringForButton((SDL_GamepadButton) b);
        inputBindToken(tok, sizeof(tok), inputPadBindButton(c, (SDL_GamepadButton) b), 1);
        if (nm != NULL && tok[0] != '-')
        {
            /* the label-based a/b/x/y the layout files and the launcher use */
            printf(" %s=%s", inputSwitchLabelToken(c, nm), tok);
        }
    }
    for (a = 0; a < SDL_GAMEPAD_AXIS_COUNT; a++)
    {
        const char *nm = SDL_GetGamepadStringForAxis((SDL_GamepadAxis) a);
        if (nm == NULL)
        {
            continue;
        }
        if (a <= SDL_GAMEPAD_AXIS_RIGHTY)
        {
            inputAxisToken(c, (SDL_GamepadAxis) a, -1, tok, sizeof(tok));
            if (tok[0] != '-') printf(" %s-=%s", nm, tok);
            inputAxisToken(c, (SDL_GamepadAxis) a, 1, tok, sizeof(tok));
            if (tok[0] != '-') printf(" %s+=%s", nm, tok);
        }
        else
        {
            inputAxisToken(c, (SDL_GamepadAxis) a, 1, tok, sizeof(tok));
            if (tok[0] != '-') printf(" %s=%s", nm, tok);
        }
    }
    printf("\n");
    SDL_CloseGamepad(c);
}

/**
 * "ge: padmap <jidx> a=b0 z=a5+ ... stick_y=a1-": the device's DEFAULT
 * layout as raw tokens - the launcher seeds its rebind rows from this so
 * a custom map starts as a faithful copy of what the port would do.
 */
void inputPrintDefaultMap(int jidx, SDL_JoystickID id)
{
    char tok[PM_COUNT][16];
    int i;

    if (SDL_IsGamepad(id))
    {
        SDL_Gamepad *c = SDL_OpenGamepad(id);
        if (c == NULL)
        {
            return;
        }
        const char *layout = inputDefaultTokens(c, tok);
        printf("ge: padlayout %d %s\n", jidx, layout); /* which gamecontrollerdefault.txt line seeds it */
        SDL_CloseGamepad(c);
    }
    else
    {
        /* the raw fallback layout, spelled out */
        for (i = 0; i < PM_UNBOUND_FIRST; i++)
        {
            SDL_strlcpy(tok[i], sPadRawFallback[i], 16);
        }
        for (i = PM_UNBOUND_FIRST; i < PM_COUNT; i++)
        {
            SDL_strlcpy(tok[i], "-", 16); /* raw fallback: digital movement + Port actions unbound */
        }
    }

    printf("ge: padmap %d", jidx);
    for (i = 0; i < PM_COUNT; i++)
    {
        printf(" %s=%s", sPadMapNames[i], tok[i]);
    }
    printf("\n");
}

/**
 * GE_CAPTUREPAD=<jidx> (a rebind tool): open device jidx, wait up to
 * 10s for a button press / axis push / hat direction relative to the
 * at-rest baseline, print "ge: capture <token>" (or "none") and exit.
 */
void portInputCapturePadAndExit(const char *arg)
{
    SDL_Joystick *joy;
    SDL_Gamepad *gc = NULL;
    s16 baseAxis[32];
    s16 gcBase[SDL_GAMEPAD_AXIS_COUNT];
    u8 baseBtn[64];
    u8 baseHat[8];
    int nb, na, nh;
    int i;
    int waited;

    inputBackendHints();
    /* SDL on Windows drives XInput-class pads through RawInput, whose reports
     * arrive as window messages, so a joystick-only init never sees them: init
     * video too (no window) and pump every iteration, falling back to
     * joystick-only if video refuses. */
    if (!SDL_InitSubSystem(SDL_INIT_VIDEO | SDL_INIT_JOYSTICK | SDL_INIT_GAMEPAD)
        && !SDL_InitSubSystem(SDL_INIT_JOYSTICK | SDL_INIT_GAMEPAD))
    {
        printf("ge: capture none\n");
        exit(0);
    }
    inputLoadMappingDb();   /* (UTF-8-safe path, see inputLoadMappingDb) */
    SDL_PumpEvents();
    SDL_UpdateJoysticks();
    joy = SDL_OpenJoystick(inputJoyIDAt(SDL_atoi(arg)));
    if (joy == NULL)
    {
        printf("ge: capture none\n");
        fflush(stdout);
        exit(0);
    }
    /* Mapped pads: read AXES through the GameController API, which rests
     * triggers at 0 and sticks at centre, so a delta is always a real push (raw
     * trigger axes "move" on a pad's first report). Buttons / hats stay raw so
     * buttons SDL doesn't name still capture. */
    if (SDL_IsGamepad(inputJoyIDAt(SDL_atoi(arg))))
    {
        gc = SDL_OpenGamepad(inputJoyIDAt(SDL_atoi(arg)));
    }

    /* let the first reports land before the at-rest baseline is taken
     * (an XInput trigger sits at -32768 once reported, 0 before) */
    for (i = 0; i < 10; i++)
    {
        SDL_PumpEvents();
        SDL_UpdateJoysticks();
        SDL_Delay(10);
    }
    nb = SDL_GetNumJoystickButtons(joy); if (nb > 64) nb = 64;
    na = SDL_GetNumJoystickAxes(joy);    if (na > 32) na = 32;
    nh = SDL_GetNumJoystickHats(joy);    if (nh > 8)  nh = 8;
    for (i = 0; i < nb; i++) baseBtn[i] = SDL_GetJoystickButton(joy, i);
    for (i = 0; i < na; i++) baseAxis[i] = SDL_GetJoystickAxis(joy, i);
    for (i = 0; i < nh; i++) baseHat[i] = SDL_GetJoystickHat(joy, i);
    for (i = 0; i < SDL_GAMEPAD_AXIS_COUNT; i++) gcBase[i] = gc ? SDL_GetGamepadAxis(gc, (SDL_GamepadAxis) i) : 0;
    portConLogf("ge: capture: device %s: %d buttons %d axes %d hats%s, waiting\n",
            SDL_GetJoystickName(joy), nb, na, nh, gc ? " (mapped: axes via GameController)" : "");

    /* Some pads send no report until pressed, so the first report can make a
     * trigger axis "move" alongside the real button. So a button/hat change
     * beats axes in the same poll, endpoint jumps from a zero baseline (or
     * several axes at once) re-baseline, and every change is logged to stderr. */
    for (waited = 0; waited < 10000; waited += 10)
    {
        int btnHit = -1, hatHit = -1, axisHit = -1, axisDir = 0;
        int axisMoved = 0, axisEndpoint = 0;

        SDL_PumpEvents();
        SDL_UpdateJoysticks();
        for (i = 0; i < nb; i++)
        {
            if (!baseBtn[i] && SDL_GetJoystickButton(joy, i))
            {
                if (btnHit < 0) btnHit = i;
                portConLogf("ge: capture: button %d down\n", i);
            }
        }
        for (i = 0; i < nh; i++)
        {
            u8 h = SDL_GetJoystickHat(joy, i);
            if (h != baseHat[i] && h != SDL_HAT_CENTERED)
            {
                if (hatHit < 0) hatHit = i;
                portConLogf("ge: capture: hat %d = %d\n", i, h);
            }
        }
        if (gc != NULL)
        {
            /* mapped: SDL axes (triggers rest at 0 here) -> raw token via the mapping */
            for (i = 0; i < SDL_GAMEPAD_AXIS_COUNT; i++)
            {
                s32 v = SDL_GetGamepadAxis(gc, (SDL_GamepadAxis) i);
                s32 d = v - gcBase[i];
                if (d > 16000 || d < -16000)
                {
                    char tok[16];
                    portConLogf("ge: capture: sdl axis %s %d -> %d\n",
                            SDL_GetGamepadStringForAxis((SDL_GamepadAxis) i), gcBase[i], v);
                    inputAxisToken(gc, (SDL_GamepadAxis) i, (d < 0) ? -1 : 1, tok, sizeof(tok));
                    if (tok[0] != '-' && btnHit < 0 && hatHit < 0)
                    {
                        printf("ge: capture %s\n", tok);
                        fflush(stdout);
                        exit(0);
                    }
                }
            }
        }
        else
        for (i = 0; i < na; i++)
        {
            s32 v = SDL_GetJoystickAxis(joy, i);
            s32 d = v - baseAxis[i];
            if (d > 16000 || d < -16000)
            {
                portConLogf("ge: capture: axis %d %d -> %d\n", i, baseAxis[i], v);
                axisMoved++;
                if (baseAxis[i] == 0 && (v == -32768 || v == 32767))
                {
                    axisEndpoint++;
                }
                if (axisHit < 0)
                {
                    axisHit = i;
                    axisDir = (d < 0) ? -1 : 1;
                }
            }
        }
        if (btnHit >= 0)
        {
            printf("ge: capture b%d\n", btnHit);
            fflush(stdout);
            exit(0);
        }
        if (hatHit >= 0)
        {
            u8 h = SDL_GetJoystickHat(joy, hatHit);
            printf("ge: capture h%d%c\n", hatHit,
                   (h & SDL_HAT_UP) ? 'u' : (h & SDL_HAT_DOWN) ? 'd'
                   : (h & SDL_HAT_LEFT) ? 'l' : 'r');
            fflush(stdout);
            exit(0);
        }
        if (axisMoved > 0)
        {
            if (axisMoved >= 2 || axisEndpoint > 0)
            {
                /* first report / trigger settling, not a press: re-baseline */
                portConLogf("ge: capture: %d axes settled - re-baselining, keep waiting\n", axisMoved);
                for (i = 0; i < nb; i++) baseBtn[i] = SDL_GetJoystickButton(joy, i);
                for (i = 0; i < na; i++) baseAxis[i] = SDL_GetJoystickAxis(joy, i);
                for (i = 0; i < nh; i++) baseHat[i] = SDL_GetJoystickHat(joy, i);
            }
            else
            {
                printf("ge: capture a%d%c\n", axisHit, (axisDir < 0) ? '-' : '+');
                fflush(stdout);
                exit(0);
            }
        }
        SDL_Delay(10);
    }
    printf("ge: capture none\n");
    fflush(stdout);
    exit(0);
}

/**
 * GE_CALIBRATE=<jidx> (launcher raphnet wizard): guide the user through the 8
 * stick extremes, each confirmed by any button (60s per step, else "ge:
 * calibrate none"). Samples axes 0/1 and prints "ge:
 * calibrate step <n> <NAME>", "ge: calibrate got ..." per sample, then "ge:
 * calibrate done <16 csv ints>" in padN_calib order E,NE,N,NW,W,SW,S,SE.
 */
void portInputCalibratePadAndExit(const char *arg)
{
    static const char *stepname[8] =
    {
        "RIGHT", "UP-RIGHT", "UP", "UP-LEFT",
        "LEFT", "DOWN-LEFT", "DOWN", "DOWN-RIGHT",
    };
    SDL_Joystick *joy;
    s16 vals[8][2];
    int nb;
    int step;
    int i;

    if (arg[0] == 'r')
    {
        /* raphnet RAW calibration (GE_CALIBRATE=r<chan>): sample the true N64
         * stick through the vendor HID path, stored x256 so padN_calib and the
         * deadzone share one scale across backends; approval = any N64 button
         * with the stick deflected. */
        int chan = SDL_atoi(arg + 1);
        s16 rvals[8][2];
        int rstep;
        static const char *rname[8] =
        {
            "RIGHT", "UP-RIGHT", "UP", "UP-LEFT",
            "LEFT", "DOWN-LEFT", "DOWN", "DOWN-RIGHT",
        };

        portRaphnetProbeMode();   /* a running game shares the adapter */
        if (!portRaphnetAvailable())
        {
            printf("ge: calibrate none\n");
            fflush(stdout);
            exit(0);
        }
        for (rstep = 0; rstep < 8; rstep++)
        {
            int waited;
            int prevheld = 1; /* require a release before each approve */

            printf("ge: calibrate step %d %s\n", rstep, rname[rstep]);
            fflush(stdout);
            for (waited = 0; waited < 60000; waited += 10)
            {
                u16 rb;
                s8 rx8, ry8;

                if (portRaphnetPoll(chan, &rb, &rx8, &ry8) == 1)
                {
                    int held = (rb != 0);
                    if (!held)
                    {
                        prevheld = 0;
                    }
                    else if (!prevheld
                             && (rx8 > 15 || rx8 < -15 || ry8 > 15 || ry8 < -15))
                    {
                        rvals[rstep][0] = (s16)(rx8 * 256);
                        rvals[rstep][1] = (s16)(ry8 * 256);
                        printf("ge: calibrate got %d %d %d\n", rstep,
                               rvals[rstep][0], rvals[rstep][1]);
                        fflush(stdout);
                        break;
                    }
                }
                SDL_Delay(10);
            }
            if (waited >= 60000)
            {
                printf("ge: calibrate none\n");
                fflush(stdout);
                exit(0);
            }
        }
        printf("ge: calibrate done ");
        for (rstep = 0; rstep < 8; rstep++)
        {
            printf("%d,%d%s", rvals[rstep][0], rvals[rstep][1], (rstep < 7) ? "," : "\n");
        }
        fflush(stdout);
        exit(0);
    }

    inputBackendHints();
    if (!SDL_InitSubSystem(SDL_INIT_VIDEO | SDL_INIT_JOYSTICK) && !SDL_InitSubSystem(SDL_INIT_JOYSTICK))
    {
        printf("ge: calibrate none\n");
        exit(0);
    }
    SDL_PumpEvents(); SDL_UpdateJoysticks();
    joy = SDL_OpenJoystick(inputJoyIDAt(SDL_atoi(arg)));
    if (joy == NULL)
    {
        printf("ge: calibrate none\n");
        fflush(stdout);
        exit(0);
    }
    nb = SDL_GetNumJoystickButtons(joy);
    if (nb > 64)
    {
        nb = 64;
    }

    for (step = 0; step < 8; step++)
    {
        int waited;
        int pressed;

        printf("ge: calibrate step %d %s\n", step, stepname[step]);
        fflush(stdout);

        /* wait for all buttons released, then a press with the stick
         * meaningfully deflected (>= ~20%% so a stray tap at centre
         * can't record a dead point) */
        for (waited = 0; waited < 60000; waited += 10)
        {
            SDL_PumpEvents(); SDL_UpdateJoysticks();
            pressed = 0;
            for (i = 0; i < nb; i++)
            {
                if (SDL_GetJoystickButton(joy, i))
                {
                    pressed = 1;
                    break;
                }
            }
            if (!pressed)
            {
                break;
            }
            SDL_Delay(10);
        }
        for (; waited < 60000; waited += 10)
        {
            s32 x, y;

            SDL_PumpEvents(); SDL_UpdateJoysticks();
            x = SDL_GetJoystickAxis(joy, 0);
            y = SDL_GetJoystickAxis(joy, 1);
            pressed = 0;
            for (i = 0; i < nb; i++)
            {
                if (SDL_GetJoystickButton(joy, i))
                {
                    pressed = 1;
                    break;
                }
            }
            if (pressed && ((x > 6000 || x < -6000) || (y > 6000 || y < -6000)))
            {
                vals[step][0] = (s16) x;
                vals[step][1] = (s16) y;
                printf("ge: calibrate got %d %d %d\n", step, x, y);
                fflush(stdout);
                break;
            }
            SDL_Delay(10);
        }
        if (waited >= 60000)
        {
            printf("ge: calibrate none\n");
            fflush(stdout);
            exit(0);
        }
    }

    printf("ge: calibrate done ");
    for (step = 0; step < 8; step++)
    {
        printf("%d,%d%s", vals[step][0], vals[step][1], (step < 7) ? "," : "\n");
    }
    fflush(stdout);
    exit(0);
}

/**
 * GE_RUMBLETEST=<sdl index> | r<chan> (the launcher's "Test rumble"): buzzes
 * the pad 1s on / off, twice, printing each step. r<chan> arms the Rumble Pak
 * through the raphnet RAW path; a plain index rumbles an SDL pad.
 */
void portInputRumbleTestAndExit(const char *arg)
{
    extern s32 portRaphnetRumble(s32 chan, s32 rumble_on);
    int chan = (arg[0] == 'r') ? SDL_atoi(arg + 1) : SDL_atoi(arg);
    int i;

    if (arg[0] != 'r')
    {
        /* SDL flavor: rumble the pad at the launcher's device index (same as
         * the GE_LISTPADS probe). SDL's Windows RawInput driver refuses rumble
         * until the pad is correlated with an XInput slot (needs a button
         * press), so re-init with RawInput off, which brings the same device up
         * on the XInput driver, and find it again by VID/PID (indices can
         * shift). */
        SDL_Joystick *j;
        SDL_JoystickID ids[INPUT_MAX_DEVICES];
        Uint16 want_vid = 0, want_pid = 0;
        int pick = chan;
        int n;

        inputBackendHints();
        if (!SDL_InitSubSystem(SDL_INIT_GAMEPAD))
        {
            printf("ge: rumbletest: SDL init failed: %s\n", SDL_GetError());
            fflush(stdout);
            exit(0);
        }
        n = inputJoyList(ids, INPUT_MAX_DEVICES);
        if (chan >= 0 && chan < n)
        {
            SDL_GetJoystickGUIDInfo(SDL_GetJoystickGUIDForID(ids[chan]), &want_vid, &want_pid, NULL, NULL);
        }
        SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
        SDL_SetHint(SDL_HINT_JOYSTICK_RAWINPUT, "0");
        if (!SDL_InitSubSystem(SDL_INIT_GAMEPAD))
        {
            printf("ge: rumbletest: SDL re-init failed: %s\n", SDL_GetError());
            fflush(stdout);
            exit(0);
        }
        n = inputJoyList(ids, INPUT_MAX_DEVICES);
        if (want_vid != 0 || want_pid != 0)
        {
            Uint16 vid, pid;

            /* the launcher's index first, so two identical pads keep
             * their order; then the first VID/PID match anywhere */
            pick = -1;
            for (i = -1; i < n && pick < 0; i++)
            {
                int cand = (i < 0) ? chan : i;
                if (cand < 0 || cand >= n || (i >= 0 && cand == chan))
                {
                    continue;
                }
                SDL_GetJoystickGUIDInfo(SDL_GetJoystickGUIDForID(ids[cand]), &vid, &pid, NULL, NULL);
                if (vid == want_vid && pid == want_pid)
                {
                    pick = cand;
                }
            }
            if (pick < 0)
            {
                printf("ge: rumbletest: pad %d (vid %04x pid %04x) not found with RawInput off - using index\n",
                       chan, want_vid, want_pid);
                pick = chan;
            }
        }
        if ((j = SDL_OpenJoystick((pick >= 0 && pick < n) ? ids[pick] : 0)) == NULL)
        {
            printf("ge: rumbletest: no controller at index %d (%s)\n", pick, SDL_GetError());
            fflush(stdout);
            exit(0);
        }
        {
            char g[40];
            SDL_GUIDToString(SDL_GetJoystickGUID(j), g, sizeof(g));
            printf("ge: rumbletest: pad %d '%s' guid=%s\n", pick, SDL_GetJoystickName(j), g);
        }
        for (i = 0; i < 2; i++)
        {
            int r = SDL_RumbleJoystick(j, 0xC000, 0xC000, 1100) ? 0 : -1;   /* 0 = sent, as before */
            printf("ge: rumbletest: ON  -> %d%s%s\n", r, r ? " " : "", r ? SDL_GetError() : "");
            fflush(stdout);
            SDL_Delay(1000);
            SDL_RumbleJoystick(j, 0, 0, 0);
            printf("ge: rumbletest: OFF\n");
            fflush(stdout);
            SDL_Delay(400);
        }
        printf("ge: rumbletest: done\n");
        fflush(stdout);
        exit(0);
    }

    if (!portRaphnetAvailable())
    {
        printf("ge: rumbletest: no raphnet adapter\n");
        exit(0);
    }
    /* the threaded poller writes rumble only on channels the game has read:
     * one poll makes this one active, or the motor was never asked */
    portRaphnetPoll(chan, NULL, NULL, NULL);
    for (i = 0; i < 2; i++)
    {
        printf("ge: rumbletest: ON  -> %d\n", portRaphnetRumble(chan, 1));
        fflush(stdout);
        SDL_Delay(1000);
        printf("ge: rumbletest: OFF -> %d\n", portRaphnetRumble(chan, 0));
        fflush(stdout);
        SDL_Delay(400);
    }
    printf("ge: rumbletest: done (0 = sent, or queued for the poller; -1 = no pak/error)\n");
    fflush(stdout);
    exit(0);
}
