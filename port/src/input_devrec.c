/**
 * input_devrec.c - per-device settings records (Data/Devices/*.gedevice), layout save and delete.
 * Split out of input_pc.c; the shared state and helpers are in input_internal.h.
 */
#include "input_internal.h"

/* ---- PER-DEVICE SETTINGS (player 1) --------------------------------------
 *
 * Remembers player 1's settings per input device, so swapping controllers loads
 * the right binds, stick tuning and look up/down. The menus key everything by
 * SLOT (padN_*), so without this a new pad in slot 0 inherited the last pad's
 * binds.
 *
 * midas.ini holds the LIVE state for the device [input] p1_settings_for names.
 * When a different device becomes player 1, the live settings are saved to the
 * OUTGOING device's record and the incoming device's record is loaded through
 * the ordinary setters; a never-seen device gets defaults (its own layout
 * seeded, style and mode auto, toggles off, shared values kept).
 *
 *     Data/Devices/<id>.gedevice  id = kbm, raphnet<chan>, or the SDL GUID
 *                                 (old ./Devices records are moved here on first use)
 *
 * Checked once per poll (portInputPollTick, main thread), which covers every
 * way slot 0 changes (hotplug, intro claim, press-to-assign, raphnet passes).
 * The outgoing values are still in the slot arrays then: a close only wipes a
 * SEEDED map, which the record writes as "binds=seeded" anyway.
 *
 * Limits: player 1 only (MP has profiles); two pads of one model share a GUID
 * and so a record. See docs/port/per-device-settings.md.
 */
#define DEVREC_DIR     "Data/Devices"   /* under Data, with the saves and profiles */
#define DEVREC_DIR_OLD "Devices"
#define DEVREC_EXT     ".gedevice"
#define DEVREC_VERSION 8   /* 2: layout_user, n64tag; 3: lr_classic; 4: auto_aim, deadzone_look; 5: gyro*;
                            * 6: bind_ raw face buttons are SDL3 positions (inputPadFlipsLabels);
                            * 7: led, trigger_rumble, adaptive_triggers, touchpad, touch_sens;
                            * 8: rumble_strength, adaptive_strength, led_color, led=health|custom */

static const char *const sDevRecShared[] = { "look_updown", "auto_aim", "deadzone", "deadzone_look", "trigger_threshold", "stick_scale" };
#define DEVREC_SHARED ((int) (sizeof(sDevRecShared) / sizeof(sDevRecShared[0])))

/* the scalar pad keys a record carries, without their padN_ */
static const char *const sDevRecPadKeys[] = { "swap_sticks", "gadget_switch", "rumble", "calib", "lr_classic",
    "gyro", "gyro_button", "gyro_sens_x", "gyro_sens_y", "gyro_invert_y", "gyro_space", "gyro_deadzone", "gyro_bias",
    "led", "trigger_rumble", "adaptive_triggers", "touchpad", "touch_sens",
    "rumble_strength", "adaptive_strength", "led_color" };
/* a key the record lacks loads as this (inputDevRecLoad) */
static const char *inputDevRecPadKeyDefault(const char *key)
{
    if (SDL_strcmp(key, "rumble") == 0)        return "1";
    if (SDL_strcmp(key, "calib") == 0)         return "";
    if (SDL_strcmp(key, "gyro") == 0)          return "off";
    if (SDL_strcmp(key, "gyro_button") == 0)   return "";
    if (SDL_strcmp(key, "gyro_sens_x") == 0)   return "2";
    if (SDL_strcmp(key, "gyro_sens_y") == 0)   return "2";
    if (SDL_strcmp(key, "gyro_space") == 0)    return "yaw";
    if (SDL_strcmp(key, "gyro_deadzone") == 0) return "1.5";
    if (SDL_strcmp(key, "gyro_bias") == 0)     return "";
    if (SDL_strcmp(key, "led") == 0)           return "auto";
    if (SDL_strcmp(key, "trigger_rumble") == 0) return "60";
    if (SDL_strcmp(key, "adaptive_triggers") == 0) return "1";
    if (SDL_strcmp(key, "touchpad") == 0)      return "off";
    if (SDL_strcmp(key, "touch_sens") == 0)    return "1";
    if (SDL_strcmp(key, "rumble_strength") == 0) return "75";
    if (SDL_strcmp(key, "adaptive_strength") == 0) return "100";
    if (SDL_strcmp(key, "led_color") == 0)     return "";
    return "0";
}
#define DEVREC_PADKEYS ((int) (sizeof(sDevRecPadKeys) / sizeof(sDevRecPadKeys[0])))

int inputDevRecWritable(void)
{   /* the same gate as portIniWriteStrs: a harness run leaves the user's files alone */
    return getenv("GE_WINDOW") == NULL && getenv("GE_NOINISAVE") == NULL;
}

const char *inputDevRecPath(const char *id)
{
    extern const char *portRootPath(const char *path);
    extern s32 portDataMigrate(const char *olddir, const char *newdir, const char *ext1, const char *ext2);
    static int s_Migrated;
    char rel[96];

    if (!s_Migrated)
    {   /* the old ./Devices records move under Data/ before the first read (port_profiles.c) */
        s_Migrated = 1;
        portDataMigrate(DEVREC_DIR_OLD, DEVREC_DIR, DEVREC_EXT, NULL);
    }

    SDL_snprintf(rel, sizeof(rel), DEVREC_DIR "/%s" DEVREC_EXT, id);
    return portRootPath(rel);
}

/* 1 = the slot holds a device, id and name filled; 0 = it is empty, and
 * player 1 is the keyboard and mouse (id "kbm") */
static int inputSlotDeviceId(int slot, char *id, int n, const char **name)
{
    SDL_Joystick *j = (s_Pads[slot] != NULL) ? SDL_GetGamepadJoystick(s_Pads[slot]) : s_Joys[slot];

    if (s_PadRaphnet[slot] != 0)
    {
        SDL_snprintf(id, (size_t) n, "raphnet%d", s_PadRaphnet[slot] - 1);
        *name = portRaphnetName();
        return 1;
    }
    if (j == NULL)
    {
        SDL_strlcpy(id, "kbm", (size_t) n);
        *name = "keyboard and mouse";
        return 0;
    }
    SDL_GUIDToString(SDL_GetJoystickGUID(j), id, n);
    *name = SDL_GetJoystickName(j);
    return 1;
}

static void inputDevRecSharedGet(const char *key, char *buf, int n)
{
    extern s32 portVideoIniGetKey(const char *key, char *buf, s32 n);

    if (SDL_strcmp(key, "look_updown") == 0)
    {   /* Only record look-reverse if a value was actually set:
         * portVideoIniGetKey returns the table default while none is
             * established, and recording that would later impose an inversion
             * the player never chose. */
        extern s32 portPlayerOptCfg(s32 which); /* video.c: -1 = none established */
        const s32 v = portPlayerOptCfg(0);      /* PLAYER_OPTION_LOOK */

        if (v >= 0) SDL_snprintf(buf, (size_t) n, "%d", (int) v);
        else        buf[0] = '\0';
    }
    else if (SDL_strcmp(key, "auto_aim") == 0)
    {   /* as look_updown: only a value that was actually set */
        extern s32 portPlayerOptCfg(s32 which); /* video.c: -1 = none established */
        const s32 v = portPlayerOptCfg(1);      /* PLAYER_OPTION_AUTOAIM */

        if (v >= 0) SDL_snprintf(buf, (size_t) n, "%d", (int) v);
        else        buf[0] = '\0';
    }
    else if (SDL_strcmp(key, "deadzone") == 0)          SDL_snprintf(buf, (size_t) n, "%d", s_OptDeadzone);
    else if (SDL_strcmp(key, "deadzone_look") == 0)     SDL_snprintf(buf, (size_t) n, "%d", s_OptDeadzoneLook);
    else if (SDL_strcmp(key, "trigger_threshold") == 0) SDL_snprintf(buf, (size_t) n, "%d", s_OptTrigThreshold);
    else if (SDL_strcmp(key, "stick_scale") == 0)       SDL_snprintf(buf, (size_t) n, "%g", (double) s_OptStickScale);
    else if (!portVideoIniGetKey(key, buf, n))          buf[0] = '\0';
}

static void inputDevRecPadGet(int slot, const char *key, char *buf, int n)
{
    int i;

    buf[0] = '\0';
    if (SDL_strcmp(key, "swap_sticks") == 0)        SDL_snprintf(buf, (size_t) n, "%d", s_PadSwapOpt[slot]);
    else if (SDL_strcmp(key, "gadget_switch") == 0) SDL_snprintf(buf, (size_t) n, "%d", s_PadGadgetSwitch[slot]);
    else if (SDL_strcmp(key, "lr_classic") == 0)    SDL_snprintf(buf, (size_t) n, "%d", s_PadLrClassic[slot]);
    else if (SDL_strcmp(key, "rumble") == 0)        SDL_snprintf(buf, (size_t) n, "%d", s_PadRumbleOn[slot]);
    else if (SDL_strncmp(key, "gyro", 4) == 0)      inputGyroOptionText(slot, key, buf, n);
    else if (inputPadFxOptionText(slot, key, buf, n)) { /* PAD EXTRAS */ }
    else if (SDL_strcmp(key, "calib") == 0 && s_PadCalibSet[slot])
    {   /* as padN_calib spells it: 16 values, [i / 2][i & 1] */
        for (i = 0; i < 16; i++)
        {
            const size_t len = SDL_strlen(buf);

            SDL_snprintf(buf + len, (size_t) n - len, (i == 0) ? "%d" : ",%d", (int) s_PadCalib[slot][i / 2][i & 1]);
        }
    }
}

void inputDevRecEnsureDir(void)
{   /* fails harmlessly once it exists, so it says so only the first time */
    extern const char *portRootPath(const char *path);
    const char *path;

#ifdef _WIN32
    _mkdir(portRootPath("Data"));
#else
    mkdir(portRootPath("Data"), 0755);
#endif
    path = portRootPath(DEVREC_DIR);
#ifdef _WIN32
    if (_mkdir(path) == 0)
#else
    if (mkdir(path, 0755) == 0)
#endif
    {
        portConLogf("ge: devices: created %s\n", path);
    }
}

/* Write the live settings as device `id`'s record. Called for the OUTGOING
 * device, so the slot's current occupant does not decide what is written:
 * isPad and raphnet come from the id. */
static void inputDevRecSave(int slot, const char *id)
{
    const int isPad = SDL_strcmp(id, "kbm") != 0;
    const int raph = SDL_strncmp(id, "raphnet", 7) == 0;
    char val[160];
    FILE *f;
    int i, a;

    if (!inputDevRecWritable())
    {
        return;
    }
    inputDevRecEnsureDir();
    f = fopen(inputDevRecPath(id), "w");
    if (f == NULL)
    {
        portConLogf("ge: devices: cannot write %s\n", inputDevRecPath(id));
        return;
    }
    fprintf(f, "[device]\nid=%s\nversion=%d\n", id, DEVREC_VERSION);
    fprintf(f, "[shared]\n");
    for (i = 0; i < DEVREC_SHARED; i++)
    {
        inputDevRecSharedGet(sDevRecShared[i], val, sizeof(val));
        if (val[0] != '\0')
        {
            fprintf(f, "%s=%s\n", sDevRecShared[i], val);
        }
    }
    if (isPad)
    {
        fprintf(f, "[pad]\n");
        /* the style cell by the id, not by the slot: a raphnet arriving has
         * already pointed the slot's cell at its own channel */
        fprintf(f, "style=%s\n", portInputStyleName(raph ? s_RaphnetStyle[(id[7] == '1') ? 1 : 0] : s_PadStyle[slot]));
        for (i = 0; i < DEVREC_PADKEYS; i++)
        {
            inputDevRecPadGet(slot, sDevRecPadKeys[i], val, sizeof(val));
            fprintf(f, "%s=%s\n", sDevRecPadKeys[i], val);
        }
        if (!raph)
        {   /* a raphnet is always N64 and reads no SDL map */
            fprintf(f, "inputmode=%s\n", (s_PadInputMode[slot] == 1) ? "port" : (s_PadInputMode[slot] == 2) ? "n64" : "auto");
            fprintf(f, "layout=%s\n", s_PadLayoutWant[slot]);
            fprintf(f, "layout_user=%d\n", s_PadLayoutUser[slot]);
            fprintf(f, "n64tag=%d\n", s_PadIsN64[slot]);   /* a custom map's class */
            fprintf(f, "binds=%s\n", s_PadMapCustom[slot] ? "custom" : "seeded");
            for (i = 0; s_PadMapCustom[slot] && i < PM_COUNT; i++)
            {
                inputMapTokenText(&s_PadMap[slot][i], val, sizeof(val));
                for (a = 0; a < PM_MAX_ALT && s_PadMapAlt[slot][i][a].kind != 0; a++)
                {
                    const size_t len = SDL_strlen(val);

                    val[len] = ',';
                    inputMapTokenText(&s_PadMapAlt[slot][i][a], val + len + 1, (int) (sizeof(val) - len - 1));
                }
                fprintf(f, "bind_%s=%s\n", sPadMapNames[i], val);
            }
        }
    }
    else
    {   /* the keyboard's record also holds the keyboard and mouse binds
         * (video.c), which this rewrite must not lose */
        extern void portVideoKbmBindsAppend(FILE *f);

        portVideoKbmBindsAppend(f);
    }
    fclose(f);
    portConLogf("ge: devices: saved player 1's settings as %s\n", id);
}

/* For video.c, which keeps the keyboard and mouse binds in the keyboard's
 * record: the record's path (moving an old ./Devices folder first) with the
 * folder made, and the header a new record starts with. */
const char *portInputKbmRecPath(void)
{
    (void) inputDevRecPath("kbm");   /* runs the old-folder move first */
    inputDevRecEnsureDir();
    return inputDevRecPath("kbm");   /* last: both share portRootPath's buffer */
}

void portInputDevRecHeader(FILE *f, const char *id)
{
    fprintf(f, "[device]\nid=%s\nversion=%d\n", id, DEVREC_VERSION);
}

/* the slot's own map again, from its layout (or the first that matches):
 * spelled out into midas.ini, so the file holds this device's map and not the
 * last one's */
static void inputDevRecReseed(int slot)
{
    const s32 dev = portInputSlotDevice(slot);

    s_PadMapCustom[slot] = 0;
    /* ...and not seeded either, as Reset to Default does: with the flag left
     * set, portInputPadSeedMap wrote out the LIVE map, which was seeded from
     * the previous device's layout, so a player-1 device switch handed the new
     * pad the old pad's layout and n64 class (bug-sweep M6) */
    s_PadMapSeeded[slot] = 0;
    if (dev > 0)
    {
        portInputPadSeedMap(dev);
    }
}

/** RESET TO DEFAULT for a pad: re-derive the slot's map from its layout
  * (padN_layout, else the first match), live and in midas.ini,
 *  never copying the live map. Not for a raphnet, which can't be rebound; 1 = reset. */
s32 portInputPadResetDefaults(s32 dev)
{
    const s32 slot = portInputDeviceSlot(dev);

    if (slot < 0 || slot >= INPUT_MAX_PADS || s_PadRaphnet[slot])
    {
        return 0;
    }
    s_PadMapCustom[slot] = 0;
    s_PadMapSeeded[slot] = 0;
    portInputPadSeedMap(dev);
    if (slot == 0)
    {
        portInputDevRecSaveP1();   /* the reset is kept, as a rebind is */
    }
    return 1;
}

/* the stick mode reads the calibration: derive it again after a load */
static void inputDevRecRederive(int slot)
{
    int raphClass = s_PadRaphnet[slot] != 0;
    SDL_JoystickID ids[INPUT_MAX_DEVICES];
    const int njoys = inputJoyList(ids, INPUT_MAX_DEVICES);
    int jidx;

    for (jidx = 0; !raphClass && jidx < njoys; jidx++)
    {
        if (ids[jidx] == s_PadInstance[slot])
        {
            raphClass = inputDeviceIsRaphnetClass(ids[jidx]);
        }
    }
    inputDeriveStickMode(slot, raphClass);
}

/**
 * Put device `id`'s settings into the slot (no record = the defaults, see the
 * block comment), live and in midas.ini at once via portVideoIniSetKey. Returns 1
 * when a record was read.
 */
static int inputDevRecLoad(int slot, const char *id, int isPad)
{
    extern s32 portVideoIniSetKey(const char *key, const char *value);
    static char binds[PM_COUNT][64];
    const char *bindv[PM_COUNT];
    const int raph = s_PadRaphnet[slot] != 0;
    char layout[64] = "";
    int layoutUser = -1;
    int n64tag = 0;
    int version = 0;
    char key[48];
    char line[256];
    int custom = 0;
    int found;
    int i;
    FILE *f = fopen(inputDevRecPath(id), "r");

    found = (f != NULL);
    for (i = 0; i < PM_COUNT; i++)
    {
        binds[i][0] = '\0';
        bindv[i] = binds[i];
    }
    if (isPad)
    {   /* the defaults first: a key the record lacks (an older file) is the
         * default, never the last device's value */
        inputSlotStyleSet(slot, -1);
        for (i = 0; i < DEVREC_PADKEYS; i++)
        {
            SDL_snprintf(key, sizeof(key), "pad%d_%s", slot + 1, sDevRecPadKeys[i]);
            portVideoIniSetKey(key, inputDevRecPadKeyDefault(sDevRecPadKeys[i]));
        }
        if (!raph)
        {
            SDL_snprintf(key, sizeof(key), "pad%d_inputmode", slot + 1);
            portVideoIniSetKey(key, "auto");
        }
    }
    while (found && fgets(line, sizeof(line), f) != NULL)
    {
        char *eq;
        char *val;
        size_t n = SDL_strlen(line);

        while (n > 0 && (line[n - 1] == '\n' || line[n - 1] == '\r'))
        {
            line[--n] = '\0';
        }
        if (line[0] == ';' || line[0] == '[' || (eq = SDL_strchr(line, '=')) == NULL)
        {
            continue;
        }
        *eq = '\0';
        val = eq + 1;
        for (i = 0; i < DEVREC_SHARED; i++)
        {
            if (SDL_strcmp(line, sDevRecShared[i]) == 0 && val[0] != '\0')
            {
                portVideoIniSetKey(line, val);
            }
        }
        if (!isPad)
        {
            continue;
        }
        for (i = 0; i < DEVREC_PADKEYS; i++)
        {
            if (SDL_strcmp(line, sDevRecPadKeys[i]) == 0)
            {
                SDL_snprintf(key, sizeof(key), "pad%d_%s", slot + 1, line);
                portVideoIniSetKey(key, val);
            }
        }
        if (SDL_strcmp(line, "style") == 0)
        {
            inputSlotStyleSet(slot, portInputStyleCode(val));
        }
        else if (SDL_strcmp(line, "inputmode") == 0 && !raph)
        {
            SDL_snprintf(key, sizeof(key), "pad%d_inputmode", slot + 1);
            portVideoIniSetKey(key, val);
        }
        else if (SDL_strcmp(line, "layout") == 0)
        {
            SDL_strlcpy(layout, val, sizeof(layout));
        }
        else if (SDL_strcmp(line, "layout_user") == 0)
        {
            layoutUser = SDL_atoi(val);
        }
        else if (SDL_strcmp(line, "n64tag") == 0)
        {
            n64tag = SDL_atoi(val) != 0;
        }
        else if (SDL_strcmp(line, "version") == 0)
        {
            version = SDL_atoi(val);
        }
        else if (SDL_strcmp(line, "binds") == 0)
        {
            custom = SDL_strcmp(val, "custom") == 0;
        }
        else if (SDL_strncmp(line, "bind_", 5) == 0)
        {
            for (i = 0; i < PM_COUNT; i++)
            {
                if (SDL_strcmp(line + 5, sPadMapNames[i]) == 0)
                {
                    SDL_strlcpy(binds[i], val, sizeof(binds[i]));
                }
            }
        }
    }
    if (f != NULL)
    {
        fclose(f);
    }
    if (!found)
    {   /* a never-seen device: Auto-Aim by its kind (Murk 2026-10-15), on for a
         * pad, off for the keyboard and mouse; look up/down stays shared */
        portVideoIniSetKey("auto_aim", isPad ? "1" : "0");
    }
    if (isPad && !raph)
    {
        const int sameLayout = SDL_strcmp(layout, s_PadLayoutWant[slot]) == 0
                            && layoutUser == s_PadLayoutUser[slot];

        SDL_snprintf(key, sizeof(key), "pad%d_layout", slot + 1);
        portVideoIniSetKey(key, layout);
        SDL_snprintf(key, sizeof(key), "pad%d_layout_user", slot + 1);
        SDL_snprintf(line, sizeof(line), "%d", layoutUser);
        portVideoIniSetKey(key, (layoutUser < 0) ? "" : line);
        if (custom)
        {
            int moved = 0;

            if (version < 6 && inputPadFlipsLabels(s_Pads[slot]))
            {   /* an SDL2-era record: its raw face buttons by label (inputPadLabelsMigrate) */
                for (i = 0; i < PM_COUNT; i++)
                {
                    moved += inputPadLabelSwapList(s_Pads[slot], binds[i], sizeof(binds[i]));
                }
            }
            inputPadWriteVals(slot, bindv);
            s_PadIsN64[slot] = n64tag;   /* the map's own class, not the last pad's */
            inputLayoutTagSlot(slot);    /* a named layout still decides */
            if (moved)
            {   /* rewritten as version 6 now, so the swap runs once */
                portConLogf("ge: devices: %s: %d Switch face button bind(s) moved from SDL2's labels to SDL3's positions\n", id, moved);
                inputDevRecSave(slot, id);
            }
        }
        else if (s_PadMapCustom[slot] || !sameLayout)
        {   /* a seeded map that is already this device's own is left alone */
            s_PadIsN64[slot] = 0;        /* the seed sets it again; a raw stick's fallback is never N64 */
            inputDevRecReseed(slot);
        }
    }
    if (isPad)
    {
        inputDevRecRederive(slot);
    }
    return found;
}

static void inputP1SettingsForSet(const char *id)
{
    extern s32 portVideoIniSetKey(const char *key, const char *value);

    SDL_strlcpy(s_P1SettingsFor, id, sizeof(s_P1SettingsFor));
    portVideoIniSetKey("p1_settings_for", id);
}

/** Once per poll, sim thread: has a different device become player 1? */
void inputP1DeviceSettingsCheck(void)
{
    extern s32 portVideoIniFresh(void);   /* video.c: no midas.ini at boot */
    static SDL_JoystickID lastInst = -2;
    static int lastRaph = -1;
    const SDL_JoystickID inst = (s_Pads[0] != NULL || s_Joys[0] != NULL) ? s_PadInstance[0] : -1;
    const char *name = "";
    char id[48];
    int isPad;
    int loaded;

    if (inst == lastInst && s_PadRaphnet[0] == lastRaph)
    {
        return;
    }
    lastInst = inst;
    lastRaph = s_PadRaphnet[0];
    isPad = inputSlotDeviceId(0, id, sizeof(id), &name);
    if (SDL_strcasecmp(id, s_P1SettingsFor) == 0)
    {
        return;
    }
    if (s_P1SettingsFor[0] == '\0' && portVideoIniFresh())
    {   /* a fresh install: player 1's device starts its record now, with the
         * defaults for its kind, so the next device (a pad plugged in later)
         * gets its own instead of inheriting these */
        extern s32 portVideoIniSetKey(const char *key, const char *value);

        portVideoIniSetKey("auto_aim", isPad ? "1" : "0");
        inputP1SettingsForSet(id);
        portConLogf("ge: devices: fresh install, player 1 starts as %s ('%s')\n", id, name ? name : "?");
        return;
    }
    if (s_P1SettingsFor[0] == '\0')
    {   /* an ini from before the records: what it holds is the first PAD's -
         * the keyboard alone has no pad keys to own, so wait for one */
        if (isPad)
        {
            portConLogf("ge: devices: player 1's settings in midas.ini are taken as %s's ('%s')\n", id, name ? name : "?");
            inputP1SettingsForSet(id);
        }
        return;
    }
    inputDevRecSave(0, s_P1SettingsFor);
    loaded = inputDevRecLoad(0, id, isPad);
    inputP1SettingsForSet(id);
    portConLogf("ge: devices: player 1 is now %s ('%s') - %s\n", id, name ? name : "?",
                loaded ? "its saved settings loaded" : isPad ? "first time seen, defaults" : "shared settings kept");
}

/* A pad rebind on player 1's device saves that device's record at once
 * (Murk 2026-11-01): a record used to be written only when its device stopped
 * being player 1, so a bind made and then closed with the game could come
 * back as the record's older binds. Only while slot 0 still is the device the
 * settings belong to. */
void portInputDevRecSaveP1(void)
{
    const char *name = "";
    char id[48];

    if (s_P1SettingsFor[0] == '\0')
    {
        return;
    }
    (void) inputSlotDeviceId(0, id, sizeof(id), &name);
    if (SDL_strcasecmp(id, s_P1SettingsFor) != 0)
    {
        return;
    }
    inputDevRecSave(0, s_P1SettingsFor);
}

/**
 * Save what device `dev` is bound to now as a user layout.
 *
 * Written as SDL control names wherever possible, so it applies to other pads
 * of the same family (raw tokens only for inputs SDL can't name). The match
 * term is this device's exact SDL name, plus "n64" when saved from an
 * N64-driven pad.
 *
 * `name` NULL uses the device's own name, with a number appended if taken
 * (there is no text entry in the frontend yet). Saving over a USER layout of
 * the same name replaces it; a shipped layout is never touched.
 */
s32 portInputLayoutSaveCurrent(s32 dev, const char *name)
{
    extern const char *portRootPath(const char *path);
    char want[64];
    char line[1024];
    s32 slot = portInputDeviceSlot(dev);
    const char *devname;
    FILE *f;
    int c, used, n;
    u8 wanted[INPUT_MAX_PADS] = {0};

    if (slot < 0)
    {
        return 0;
    }
    devname = (s_Pads[slot] != NULL) ? SDL_GetGamepadName(s_Pads[slot])
            : (s_Joys[slot] != NULL) ? SDL_GetJoystickName(s_Joys[slot]) : NULL;
    if (devname == NULL)
    {
        devname = "controller";
    }
    if (name != NULL && name[0] != '\0')
    {
        SDL_strlcpy(want, name, sizeof(want));
    }
    else
    {
        SDL_strlcpy(want, devname, sizeof(want));
        for (n = 2; n < 100; n++)
        {
            int taken = 0;
            for (c = 0; c < portInputLayoutCount(); c++)
            {
                if (SDL_strcasecmp(s_Layouts[c].name, want) == 0) { taken = 1; break; }
            }
            if (!taken)
            {
                break;
            }
            SDL_snprintf(want, sizeof(want), "%s %d", devname, n);
        }
    }
    {   /* the bar is the format's own separator, and a leading '#' makes the
             * line a comment: refuse both, or the save is lost or invisible */
        char *p;
        char *s = want;

        for (p = want; *p != '\0'; p++)
        {
            if (*p == '|')
            {
                *p = '/';
            }
        }
        while (*s == ' ' || *s == '\t' || *s == '#')
        {
            s++;
        }
        SDL_memmove(want, s, SDL_strlen(s) + 1);
        if (want[0] == '\0')
        {
            return 0;
        }
    }
    {   /* a NEW name with the saved layouts' share of the list already full
             * would be written but never loaded: refuse it and say so */
        int users = 0;
        int same = 0;

        for (c = 0; c < portInputLayoutCount(); c++)
        {
            users += s_LayoutIsUser[c];
            same |= (s_LayoutIsUser[c] && SDL_strcasecmp(s_Layouts[c].name, want) == 0);
        }
        if (!same && users >= LAYOUT_USER_MAX)
        {
            portConLogf("ge: input: %d saved layouts already - delete one before saving '%s'\n", users, want);
            return 0;
        }
    }
    for (c = 0; c < portInputLayoutCount(); c++)
    {
        if (s_LayoutIsUser[c] && SDL_strcasecmp(s_Layouts[c].name, want) == 0)
        {
            /* a REPLACE, not a delete: the slots on it stay on it (a delete
             * clears their padN_layout, so saving over your own config with the
             * offered name would lose the record) */
            for (n = 0; n < INPUT_MAX_PADS; n++)
            {
                wanted[n] = (SDL_strcasecmp(s_PadLayoutWant[n], want) == 0);
            }
            portInputLayoutDelete(c);
            break;
        }
    }

    /* the drive mode decided which list was bound (N64 or Port), so the copy
     * carries the class too - an untagged copy of Standard cannot turn */
    used = SDL_snprintf(line, sizeof(line), "%s | name=%s%s | ", want, devname, portInputPadIsN64(slot) ? ", n64" : "");
    {   /* a raw pad never rebound has an EMPTY s_PadMap - the merge drives it
         * through its fixed fallback, and the rows show that: save that, not
         * nothing (applying an empty save would unbind every control) */
        static char fbtok[PM_COUNT][16];
        const int fallback = s_PadRaphnet[slot] == 0 && s_Pads[slot] == NULL && s_Joys[slot] != NULL
                          && !s_PadMapCustom[slot];

        if (fallback)
        {
            inputRawFallbackTokens(slot, fbtok);
        }
        for (c = 0; fallback && c < PM_COUNT && used < (int) sizeof(line) - 64; c++)
        {
            if (SDL_strcmp(fbtok[c], "-") != 0)
            {
                used += SDL_snprintf(line + used, sizeof(line) - used, "%s=%s; ", sPadMapNames[c], fbtok[c]);
            }
        }
        c = fallback ? PM_COUNT : 0;   /* fallback: skip the s_PadMap walk below */
    }
    for (; c < PM_COUNT && used < (int) sizeof(line) - 64; c++)
    {
        char val[96];
        char one[32];
        int vused = 0;
        int a;

        val[0] = '\0';
        if (s_PadMap[slot][c].kind != 0)
        {
            if (!inputMapEntrySdlName(slot, &s_PadMap[slot][c], one, sizeof(one)))
            {
                inputMapTokenText(&s_PadMap[slot][c], one, sizeof(one));
            }
            vused += SDL_snprintf(val + vused, sizeof(val) - vused, "%s", one);
        }
        for (a = 0; a < PM_MAX_ALT && vused < (int) sizeof(val) - 32; a++)
        {
            if (s_PadMapAlt[slot][c][a].kind == 0)
            {
                continue;
            }
            if (!inputMapEntrySdlName(slot, &s_PadMapAlt[slot][c][a], one, sizeof(one)))
            {
                inputMapTokenText(&s_PadMapAlt[slot][c][a], one, sizeof(one));
            }
            vused += SDL_snprintf(val + vused, sizeof(val) - vused, "%s%s", (vused > 0) ? "," : "", one);
        }
        if (val[0] == '\0' || SDL_strcmp(val, "-") == 0)
        {
            continue;   /* unlisted IS unbound in this format */
        }
        used += SDL_snprintf(line + used, sizeof(line) - used, "%s=%s; ", sPadMapNames[c], val);
    }

    {   /* a hand-edited file whose last line has no newline would have this
             * record glued onto it, losing it and giving its bindings to that line */
        int last = '\n';

        f = fopen(portRootPath(LAYOUT_USER_FILE), "rb");
        if (f != NULL)
        {
            if (fseek(f, -1, SEEK_END) == 0)
            {
                last = fgetc(f);
            }
            fclose(f);
        }
        f = fopen(portRootPath(LAYOUT_USER_FILE), "a");
        if (f == NULL)
        {
            portConLogf("ge: input: could not write %s\n", LAYOUT_USER_FILE);
            return 0;
        }
        if (last != '\n' && last != EOF)
        {
            fputc('\n', f);
        }
    }
    fprintf(f, "%s\n", line);
    fclose(f);
    s_LayoutCount = -1;   /* reload: the new one has to appear in the list */
    {   /* the saver is ON the layout it just saved, as after an apply, and
             * any slot that was on a replaced one still is */
        extern s32 portVideoIniSetKey(const char *key, const char *value);
        char key[24];

        wanted[slot] = 1;
        for (n = 0; n < INPUT_MAX_PADS; n++)
        {
            if (!wanted[n])
            {
                continue;
            }
            SDL_strlcpy(s_PadLayoutWant[n], want, sizeof(s_PadLayoutWant[0]));
            SDL_snprintf(key, sizeof(key), "pad%d_layout", n + 1);
            portVideoIniSetKey(key, want);
            s_PadLayoutUser[n] = 1;   /* the player's own copy */
            SDL_snprintf(key, sizeof(key), "pad%d_layout_user", n + 1);
            portVideoIniSetKey(key, "1");
        }
    }
    portConLogf("ge: input: saved layout '%s' from player %d\n", want, (int) slot + 1);
    return 1;
}

/**
 * Remove user layout `i` (a shipped one is refused; i < 0 is a no-op, used by
 * the save path before checking for a name clash). Rewrites the whole file
 * without that line rather than editing in place, so other layouts can't be
 * lost.
 */
s32 portInputLayoutDelete(s32 i)
{
    extern const char *portRootPath(const char *path);
    char want[64];
    char *buf = NULL;
    char *line;
    char *next;
    long len = 0;
    FILE *f;

    if (i < 0 || i >= portInputLayoutCount() || !s_LayoutIsUser[i])
    {
        return 0;
    }
    SDL_strlcpy(want, s_Layouts[i].name, sizeof(want));
    /* the WHOLE file, comments and blank lines included: a fixed-size line
     * buffer would count those too and drop every layout after them */
    f = fopen(portRootPath(LAYOUT_USER_FILE), "rb");
    if (f == NULL)
    {
        return 0;
    }
    if (fseek(f, 0, SEEK_END) == 0 && (len = ftell(f)) >= 0 && fseek(f, 0, SEEK_SET) == 0)
    {
        buf = (char *) SDL_malloc((size_t) len + 1);
    }
    if (buf == NULL || fread(buf, 1, (size_t) len, f) != (size_t) len)
    {
        SDL_free(buf);
        fclose(f);
        return 0;
    }
    buf[len] = '\0';
    fclose(f);
    f = fopen(portRootPath(LAYOUT_USER_FILE), "wb");
    if (f == NULL)
    {
        SDL_free(buf);
        return 0;
    }
    for (line = buf; *line != '\0'; line = next)
    {
        char copy[1024];
        char *bar;

        next = SDL_strchr(line, '\n');
        next = (next != NULL) ? next + 1 : line + SDL_strlen(line);
        SDL_strlcpy(copy, line, ((size_t) (next - line) < sizeof(copy)) ? (size_t) (next - line) + 1 : sizeof(copy));
        bar = SDL_strchr(copy, '|');
        if (bar != NULL)
        {
            *bar = '\0';
            if (SDL_strcasecmp(inputTrim(copy), want) == 0)
            {
                continue;   /* this is the one going */
            }
        }
        fwrite(line, 1, (size_t) (next - line), f);
    }
    fclose(f);
    SDL_free(buf);
    s_LayoutCount = -1;
    {   /* Any slot that wanted this layout now wants nothing, so midas.ini doesn't
         * keep naming a deleted layout
             * (which the CONTROL sheet would read back as the pad's active layout). */
        extern s32 portVideoIniSetKey(const char *key, const char *value);
        s32 slot;

        for (slot = 0; slot < INPUT_MAX_PADS; slot++)
        {
            if (SDL_strcasecmp(s_PadLayoutWant[slot], want) == 0)
            {
                char key[24];

                s_PadLayoutWant[slot][0] = '\0';
                SDL_snprintf(key, sizeof(key), "pad%d_layout", (int) slot + 1);
                portVideoIniSetKey(key, "");
            }
        }
    }
    portConLogf("ge: input: deleted saved layout '%s'\n", want);
    return 1;
}
