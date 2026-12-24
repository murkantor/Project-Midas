/**
 * input_options.c - the [input] settings of midas.ini (portInputSetOption) and the Port Options bridge.
 * Split out of input_pc.c; the shared state and helpers are in input_internal.h.
 */
#include "input_internal.h"

/** 1 = the game window has keyboard focus (SDL window focus events). */
s32 portInputWindowFocused(void)
{
    return SDL_GetAtomicInt(&s_WindowFocused);
}

/* SDL drops joystick events while no window of ours has focus unless this hint
 * is set; its callback applies a change at once, before or after SDL_Init. */
static void inputSetBgInput(int on)
{
    if (s_OptBgInput != (on != 0))
    {
        portConLogf("ge: input: background_input %s\n", on ? "on - pads read while unfocused" : "off");
    }
    s_OptBgInput = on != 0;
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, s_OptBgInput ? "1" : "0");
}

/* ---- the [input] scalars: one row per key -----------------------------------
 *
 * A setting arrives two ways: as ini text (portInputSetOption: midas.ini, a
 * device record, the console) and as the menus' integer (portInputOptionGet /
 * Set, see the Port Options bridge below). The two paths do NOT store a number
 * the same way for every key (the ini keeps `mouse=2` as 2, the menu stores
 * 0/1), and each row says how each path does it so that stays visible.
 */
enum { OPT_INT, OPT_FLOAT, OPT_RETIRED };            /* RETIRED: accepted and ignored (old inis) */
enum { INI_RAW, INI_BOOL, INI_CLAMP };               /* the ini number: as is / != 0 / clamped to iniLo..iniHi */
enum { MENU_NONE, MENU_RAW, MENU_BOOL, MENU_CLAMP }; /* the menus' integer: no menu view / as is / != 0 / clamped */

typedef struct InputOpt
{
    const char *key;
    u8 type, ini, menu;
    void *ptr;              /* int * (OPT_INT) or float * (OPT_FLOAT) */
    s32 iniLo, iniHi;       /* INI_CLAMP */
    s32 menuLo, menuHi;     /* MENU_CLAMP */
    s32 scale;              /* OPT_FLOAT: the menus' integer is the value times this (tenths, hundredths) */
    void (*apply)(int v);   /* stores the value itself (both paths), where a plain store is not enough */
} InputOpt;

static const InputOpt sInputOpts[] = {
    /* key                  type         ini        menu        where                 ini clamp    menu clamp  scale */
    { "mouse",              OPT_INT,     INI_RAW,   MENU_BOOL,  &s_OptMouse },
    { "mouse_mode",         OPT_RETIRED },                       /* direct only now */
    { "smart_mouse_lock",   OPT_INT,     INI_RAW,   MENU_BOOL,  &s_OptSmartLock },
    { "n64_bind_notice",    OPT_INT,     INI_BOOL,  MENU_BOOL,  &s_OptN64Notice },   /* 1 = the N64 Binding notice was read */
    { "p1_hybrid",          OPT_INT,     INI_RAW,   MENU_BOOL,  &s_OptP1Hybrid },
    { "mouse_sens_x",       OPT_FLOAT,   INI_RAW,   MENU_RAW,   &s_OptMouseSensX,     0, 0,        0, 0,       100 },   /* 0.25 steps */
    { "mouse_sens_y",       OPT_FLOAT,   INI_RAW,   MENU_RAW,   &s_OptMouseSensY,     0, 0,        0, 0,       100 },
    { "mouse_sens_aim",     OPT_FLOAT,   INI_RAW,   MENU_RAW,   &s_OptMouseSensAim,   0, 0,        0, 0,       10 },
    { "mouse_accel",        OPT_INT,     INI_CLAMP, MENU_CLAMP, &s_OptMouseAccel,     0, 3,        0, 3 },
    { "right_stick_c",      OPT_RETIRED },
    { "deadzone",           OPT_INT,     INI_CLAMP, MENU_CLAMP, &s_OptDeadzone,       0, 32767,    0, 32767 },   /* 32768 would divide by zero */
    { "deadzone_look",      OPT_INT,     INI_CLAMP, MENU_CLAMP, &s_OptDeadzoneLook,   0, 32767,    0, 32767 },
    { "deadzone_outer",     OPT_INT,     INI_CLAMP, MENU_CLAMP, &s_OptDeadzoneOuter,  0, 16384,    0, 16384 },
    { "trigger_threshold",  OPT_INT,     INI_RAW,   MENU_RAW,   &s_OptTrigThreshold },
    { "stick_scale",        OPT_FLOAT,   INI_RAW,   MENU_RAW,   &s_OptStickScale,     0, 0,        0, 0,       10 },
    { "twin_stick",         OPT_RETIRED },
    { "pads",               OPT_INT,     INI_RAW,   MENU_CLAMP, &s_OptPads,           0, 0,        1, 4 },
    { "rawinput",           OPT_INT,     INI_BOOL,  MENU_NONE,  &s_OptRawInput },
    { "hidapi",             OPT_INT,     INI_BOOL,  MENU_NONE,  &s_OptHidapi },
    { "hidapi_steam",       OPT_INT,     INI_BOOL,  MENU_BOOL,  &s_OptHidapiSteam },  /* read at the next start */
    { "xinput",             OPT_INT,     INI_BOOL,  MENU_NONE,  &s_OptXInput },
    { "rumble",             OPT_INT,     INI_RAW,   MENU_BOOL,  &s_OptRumble },
    { "show_input",         OPT_INT,     INI_RAW,   MENU_BOOL,  &s_OptShowInput },
    { "background_input",   OPT_INT,     INI_RAW,   MENU_RAW,   &s_OptBgInput,        0, 0,        0, 0,       0, inputSetBgInput },
    { "dinput",             OPT_INT,     INI_RAW,   MENU_NONE,  &s_OptDInput },
};

static const InputOpt *inputOptFind(const char *key)
{
    size_t i;

    for (i = 0; i < SDL_arraysize(sInputOpts); i++)
    {
        if (SDL_strcmp(key, sInputOpts[i].key) == 0)
        {
            return &sInputOpts[i];
        }
    }
    return NULL;
}

static void inputOptStore(const InputOpt *o, int v)
{
    if (o->apply != NULL)
    {
        o->apply(v);
    }
    else
    {
        *(int *) o->ptr = v;
    }
}

/* The per-pad on/off settings, padN_<sub>: one int per slot. */
static void inputPadOptSwapChanged(int slot, int fromIni)
{
    (void) fromIni;
    inputSwapLog(slot);
}

static void inputPadOptGadgetChanged(int slot, int fromIni)
{
    if (fromIni && s_PadGadgetSwitch[slot])
    {
        portConLogf("ge: input: player %d gadget_switch=1 - B then Z = next gadget\n", slot + 1);
    }
}

typedef struct InputPadOpt
{
    const char *sub;
    int *slots;                                 /* [INPUT_MAX_PADS] */
    u8 ini, menu;                               /* as InputOpt (INI_RAW / INI_BOOL, MENU_NONE / MENU_BOOL) */
    void (*changed)(int slot, int fromIni);     /* after the store */
} InputPadOpt;

static const InputPadOpt sInputPadOpts[] = {
    { "rumble",        s_PadRumbleOn,     INI_RAW,  MENU_NONE },   /* the player's "rumble pak inserted" */
    { "swap_sticks",   s_PadSwapOpt,      INI_BOOL, MENU_BOOL, inputPadOptSwapChanged },
    { "lr_classic",    s_PadLrClassic,    INI_BOOL, MENU_BOOL },
    { "gadget_switch", s_PadGadgetSwitch, INI_BOOL, MENU_BOOL, inputPadOptGadgetChanged },
    { "sdl3_labels",   s_PadSdl3Labels,   INI_BOOL, MENU_NONE },   /* the saved map's Switch face buttons are SDL3 raw indices */
};

static const InputPadOpt *inputPadOptFind(const char *sub)
{
    size_t i;

    for (i = 0; i < SDL_arraysize(sInputPadOpts); i++)
    {
        if (SDL_strcmp(sub, sInputPadOpts[i].sub) == 0)
        {
            return &sInputPadOpts[i];
        }
    }
    return NULL;
}

/* "padN_<sub>" (N = 1..4): the slot, 0-based, and <sub>. NULL for any other key. */
static const char *inputPadKey(const char *key, int *slot)
{
    if (SDL_strncmp(key, "pad", 3) == 0 && key[3] >= '1' && key[3] <= '4' && key[4] == '_')
    {
        *slot = key[3] - '1';
        return key + 5;
    }
    return NULL;
}

/* ---- midas.ini settings ---------------------------------------------------- */

/**
 * video.c's ini parser hands unrecognized [controls]/[input] keys here.
 * Returns 1 if the key was consumed.
 */
s32 portInputSetOption(const char *key, const char *value)
{
    const InputOpt *o = inputOptFind(key);
    const char *sub;
    int slot;

    if (o != NULL)
    {
        int v;

        if (o->type == OPT_RETIRED)
        {
            return 1;
        }
        if (o->type == OPT_FLOAT)
        {
            *(float *) o->ptr = (float) SDL_atof(value);
            return 1;
        }
        v = SDL_atoi(value);
        if (o->ini == INI_BOOL)
        {
            v = v != 0;
        }
        else if (o->ini == INI_CLAMP)
        {
            v = SDL_clamp(v, o->iniLo, o->iniHi);
        }
        inputOptStore(o, v);
        return 1;
    }
    if (SDL_strcmp(key, "p1_view") == 0)
    {
        s_OptP1View = (SDL_strcasecmp(value, "pad") == 0);
        s_OptP1ViewKbm = (SDL_strcasecmp(value, "kbm") == 0);
        return 1;
    }
    if (SDL_strcmp(key, "p1_settings_for") == 0)    { SDL_strlcpy(s_P1SettingsFor, value, sizeof(s_P1SettingsFor)); return 1; }
    if (SDL_strcmp(key, "console_key") == 0)
    {   /* an SDL key name ("Grave", "F2", "Right Ctrl"); unknown keeps Grave */
        const SDL_Scancode sc = SDL_GetScancodeFromName(value);

        s_ConsoleKeySc = (sc != SDL_SCANCODE_UNKNOWN) ? sc : SDL_SCANCODE_GRAVE;
        return 1;
    }
    if (SDL_strcmp(key, "wgi") == 0)                { s_OptWgi = SDL_atoi(value) != 0; s_OptWgiExplicit = 1; return 1; }
    if (SDL_strncmp(key, "raphnet", 7) == 0 && (key[7] == '0' || key[7] == '1')
        && SDL_strcmp(key + 8, "_style") == 0)
    {   /* raphnet<chan>_style: auto, 1.1 .. 2.4, 2.1p2 .. 2.4p2 (see s_RaphnetStyle) */
        int st;

        s_RaphnetStyle[key[7] - '0'] = -1;
        for (st = 0; st < PAD_STYLE_COUNT; st++)
        {
            if (SDL_strcasecmp(value, sPadStyleNames[st]) == 0)
            {
                s_RaphnetStyle[key[7] - '0'] = st;
                break;
            }
        }
        return 1;
    }
    if (SDL_strncmp(key, "pad", 3) == 0 && key[3] >= '1' && key[3] <= '4' && key[4] == '\0')
    {
        SDL_strlcpy(s_OptPadAssign[key[3] - '1'], value, sizeof(s_OptPadAssign[0]));
        if (SDL_strlen(value) >= 12 && SDL_strncasecmp(value + 8, "9b28", 4) == 0)
        {   /* a pin to the raphnet's plain joystick face (VID 0x289B): that
                     * always means the RAW path, channel 0 unless the ini says
                     * raphnet<n> itself */
            SDL_strlcpy(s_OptPadAssign[key[3] - '1'], "raphnet0", sizeof(s_OptPadAssign[0]));
            portConLogf("ge: input: %s=%s is a raphnet's joystick face - taken as raphnet0 (the RAW path)\n", key, value);
        }
        return 1;
    }
    sub = inputPadKey(key, &slot);
    if (sub != NULL)
    {
        const InputPadOpt *p = inputPadOptFind(sub);
        int i;

        if (p != NULL)
        {
            p->slots[slot] = (p->ini == INI_BOOL) ? (SDL_atoi(value) != 0) : SDL_atoi(value);
            if (p->changed != NULL)
            {
                p->changed(slot, 1);
            }
            return 1;
        }
        if (SDL_strncmp(sub, "gyro", 4) == 0 && inputGyroSetOption(slot, sub, value))
        {
            return 1;   /* padN_gyro* (GYRO AIMING) */
        }
        if (inputPadFxSetOption(slot, sub, value))
        {
            return 1;   /* padN_led, _trigger_rumble, _adaptive_triggers, _touchpad, _touch_sens (PAD EXTRAS) */
        }
        if (SDL_strcmp(sub, "stickmode") == 0)
        {
            /* accepted and IGNORED (old inis): the mode is derived from the
             * device now - see STICKMODE_*; calibration = padN_calib */
            if (SDL_strcasecmp(value, "calibrated") != 0)
            {
                portConLogf("ge: input: pad%d_stickmode=%s ignored - raphnet-class adapters are raw 1:1, "
                                "every other controller is scaled (padN_calib = calibrated)\n", slot + 1, value);
            }
            return 1;
        }
        if (SDL_strcmp(sub, "calib") == 0)
        {
            const char *p = value;
            for (i = 0; i < 16 && *p != '\0'; i++)
            {
                s_PadCalib[slot][i / 2][i & 1] = (s16) SDL_atoi(p);
                p = SDL_strchr(p, ',');
                if (p == NULL)
                {
                    break;
                }
                p++;
            }
            /* i counts the values before the last one read: 15 = the 16th was
             * read with no comma after it. (A 15-value line ending in a comma
             * also stopped at 15: p must still stand on a value.) */
            s_PadCalibSet[slot] = (i >= 16 || (i == 15 && p == NULL)); /* all 16 values present -> calibrated (inputDeriveStickMode) */
            return 1;
        }
        if (SDL_strcmp(sub, "style") == 0)
        {   /* auto, or 1.1 .. 2.4, or 2.1p2 .. 2.4p2 */
            s_PadStyle[slot] = -1;
            for (i = 0; i < PAD_STYLE_COUNT; i++)
            {
                if (SDL_strcasecmp(value, sPadStyleNames[i]) == 0)
                {
                    s_PadStyle[slot] = i;
                    break;
                }
            }
            return 1;
        }
        if (SDL_strcmp(sub, "inputmode") == 0)
        {   /* auto (guess from the hardware) / port / n64 */
            s_PadInputMode[slot] = (SDL_strcasecmp(value, "port") == 0) ? 1
                                 : (SDL_strcasecmp(value, "n64") == 0) ? 2 : 0;
            return 1;
        }
        if (SDL_strcmp(sub, "layout") == 0)
        {   /* which of the layouts that match this pad it is on */
            SDL_strlcpy(s_PadLayoutWant[slot], value, sizeof(s_PadLayoutWant[0]));
            return 1;
        }
        if (SDL_strcmp(sub, "layout_user") == 0)
        {   /* which copy of that name: 1 the player's, 0 shipped, -1 unknown */
            s_PadLayoutUser[slot] = (value[0] == '\0') ? -1 : SDL_atoi(value);
            return 1;
        }
        for (i = 0; i < PM_COUNT; i++)
        {
            if (SDL_strcmp(sub, sPadMapNames[i]) == 0)
            {
                inputSetMapList(slot, i, value, 1);
                return 1;
            }
        }
        return 0;
    }
    return 0;
}

/* ---- Port Options bridge (port_options.c, in-game menus) ---------------
 *
 * Integer view of the [input] scalars: floats travel as TENTHS (2.5 -> 25);
 * deadzone / trigger_threshold stay in RAW ini units (the menu shows them as a
 * percent of 32768 / 32767), because the launcher and parser expect the raw
 * number. Each is read per poll, so a set is live. Pad assignment / binds /
 * dinput are launcher-only and not listed.
 */
s32 portInputOptionGet(const char *key, s32 *out)
{
    const InputOpt *o = inputOptFind(key);
    const char *sub;
    int slot;

    if (o != NULL)
    {
        if (o->menu == MENU_NONE)
        {
            return 0;
        }
        *out = (o->type == OPT_FLOAT) ? (s32) (*(float *) o->ptr * (float) o->scale + 0.5f) : *(int *) o->ptr;
        return 1;
    }
    sub = inputPadKey(key, &slot);
    if (sub != NULL)
    {
        const InputPadOpt *p = inputPadOptFind(sub);

        if (p != NULL && p->menu != MENU_NONE)
        {
            *out = p->slots[slot];
            return 1;
        }
        if (inputPadFxOptionInt(slot, sub, out, NULL))
        {
            return 1;   /* PAD EXTRAS rows */
        }
        if (inputGyroOptionInt(slot, sub, out, NULL))
        {
            return 1;   /* Gyro page rows */
        }
    }
    return 0;
}

s32 portInputOptionSet(const char *key, s32 v)
{
    const InputOpt *o = inputOptFind(key);
    const char *sub;
    int slot;

    if (o != NULL)
    {
        switch (o->menu)
        {
        case MENU_NONE:
            return 0;
        case MENU_BOOL:
            v = v != 0;
            break;
        case MENU_CLAMP:
            v = SDL_clamp(v, o->menuLo, o->menuHi);
            break;
        default:
            break;
        }
        if (o->type == OPT_FLOAT)
        {
            *(float *) o->ptr = (float) v / (float) o->scale;
        }
        else
        {
            inputOptStore(o, v);
        }
        return 1;
    }
    sub = inputPadKey(key, &slot);
    if (sub != NULL)
    {
        const InputPadOpt *p = inputPadOptFind(sub);

        if (p != NULL && p->menu != MENU_NONE)
        {
            p->slots[slot] = v != 0;
            if (p->changed != NULL)
            {
                p->changed(slot, 0);
            }
            return 1;
        }
        if (inputPadFxOptionInt(slot, sub, NULL, &v))
        {
            return 1;   /* PAD EXTRAS rows */
        }
        if (inputGyroOptionInt(slot, sub, NULL, &v))
        {
            return 1;   /* Gyro page rows */
        }
    }
    return 0;
}
