/**
 * video_kbm.c - the keyboard and mouse as N64 pads: bind tables and their file
 * (Data/Devices/kbm.gedevice), bind capture, the wheel, videoGetPad
 *
 * Split out of video.c (which was 7,400 lines); the code is unchanged. What
 * the video files share is declared in video_internal.h. GE_VIDEO builds only.
 */
#ifdef GE_VIDEO
#include "video_internal.h"

/* ==== keyboard -> N64 pad (midas.ini) =======================================
 *
 * Bindings live in midas.ini next to the exe, section [controls]: one line per
 * N64 control, value = up to 4 comma-separated SDL key names (the strings
 * SDL_GetScancodeName returns: "W", "Up", "Space", "Return", "Keypad Enter",
 * "Left Shift"...; the comma key is "Comma" / "Keypad Comma", sSepKeyNames).
 * Scancodes, not keycodes - WASD stays the same physical
 * cluster on any keyboard layout. A missing midas.ini is written out with the
 * defaults below so the user has a file to edit; a present-but-empty value
 * unbinds that control. Mouse left button is always START (bring-up remote
 * control; not configurable yet).
 *
 * The analog stick is 4 digital slots at full deflection +/-80 (hardware
 * OEM sticks max out around there); opposite directions cancel to 0.
 */

/* Mouse buttons ride in the scancode bind slots at codes SDL will never
 * produce: SDL_SCANCODE_COUNT + button index. midas.ini names them "Mouse Left",
 * "Mouse Right", "Mouse Middle", "Mouse X1", "Mouse X2". */
#define BIND_MOUSE_BASE  SDL_SCANCODE_COUNT
/* midas.ini stores mouse binds as BIND_MOUSE_BASE + index (512.. since SDL2), so
 * the SDL3 constant must keep that value or every saved mouse bind moves. */
_Static_assert(SDL_SCANCODE_COUNT == 512, "BIND_MOUSE_BASE changed: saved mouse binds would shift");
#define BIND_MOUSE_COUNT 7
#define BIND_MOUSE_BUTTONS 5   /* the first five are held buttons */
#define BIND_WHEEL_UP   5      /* "Mouse Wheel Up"/"Down": one-poll pulses */
#define BIND_WHEEL_DOWN 6
static const char *sMouseBindNames[BIND_MOUSE_COUNT] = {
    "Mouse Left", "Mouse Middle", "Mouse Right", "Mouse X1", "Mouse X2",
    "Mouse Wheel Up", "Mouse Wheel Down"
}; /* index order matches SDL_BUTTON_LEFT..X2 (1..5), then the wheel */

/* The two SDL key names containing the midas.ini list separator ("," and "Keypad ,") are spelled out
 * instead; videoBindToText writes them and videoParseBindValue reads them
 * (any key-name list elsewhere must match). */
static const struct { SDL_Scancode sc; const char *name; } sSepKeyNames[] = {
    { SDL_SCANCODE_COMMA,    "Comma" },
    { SDL_SCANCODE_KP_COMMA, "Keypad Comma" },
    /* keys SDL2 leaves UNNAMED (SDL_GetScancodeName gives ""), so a
     * capture of one read as the Escape cancel and no spelling existed: the
     * ISO key left of Z, and the JIS / Korean / ABNT extra keys */
#ifndef GE_XBOX /* no keyboard on the console */
    { SDL_SCANCODE_NONUSBACKSLASH, "NonUS Backslash" },
    { SDL_SCANCODE_INTERNATIONAL1, "International1" },
    { SDL_SCANCODE_INTERNATIONAL2, "International2" },
    { SDL_SCANCODE_INTERNATIONAL3, "International3" },
    { SDL_SCANCODE_INTERNATIONAL4, "International4" },
    { SDL_SCANCODE_INTERNATIONAL5, "International5" },
    { SDL_SCANCODE_INTERNATIONAL6, "International6" },
    { SDL_SCANCODE_INTERNATIONAL7, "International7" },
    { SDL_SCANCODE_INTERNATIONAL8, "International8" },
    { SDL_SCANCODE_INTERNATIONAL9, "International9" },
    { SDL_SCANCODE_LANG1, "Lang1" },
    { SDL_SCANCODE_LANG2, "Lang2" },
    { SDL_SCANCODE_LANG3, "Lang3" },
    { SDL_SCANCODE_LANG4, "Lang4" },
    { SDL_SCANCODE_LANG5, "Lang5" },
    { SDL_SCANCODE_LANG6, "Lang6" },
    { SDL_SCANCODE_LANG7, "Lang7" },
    { SDL_SCANCODE_LANG8, "Lang8" },
    { SDL_SCANCODE_LANG9, "Lang9" },
#endif
};
#define BIND_SEPKEY_COUNT ((int) (sizeof(sSepKeyNames) / sizeof(sSepKeyNames[0])))

/* Wheel notches arrive as SDL_EVENT_MOUSE_WHEEL events (input_pc.c's event watch
 * forwards them here); each notch is "down" for exactly ONE pad poll so
 * the game sees a clean press edge (joyGetButtonsPressedThisFrame) - two
 * quick notches = two presses on two polls. */
static int sWheelUpNotches, sWheelDownNotches;
static int sWheelUpNow, sWheelDownNow;
static int sWheelUpPrev, sWheelDownPrev; /* last poll's Now: a notch queue must ALTERNATE to make edges */
static int sMouseAimPrev, sMouseAimLatched; /* portMouseAimPressed */
static int sMouseClickPrev, sMouseClickLatched, sMouseClickHeld; /* portMouseClick* (raw left button) */
static int sWheelLatch; /* portMouseWheelSteps: +up / -down notches since last read */
static u16 sMouseBindMask; /* pad buttons this poll that came from MOUSE codes (portMouseBindMask) */
static int sReturnStartPolled; /* a poll since the last tick consume saw START held by Return ALONE */
static int sReturnStartTick;   /* ...frozen for the tick now running (portReturnStartThisTick) */

void videoMouseWheel(int dy)
{
    if (dy > 0) sWheelUpNotches++;
    else if (dy < 0) sWheelDownNotches++;
}

/* Port suite binds (joy_port.c owns names/defaults/semantics; this file
 * only parses the key names and reports "down" per action each poll). */
/* Bigger than PORTACT_COUNT with room to append; the poll loop silently clips to it, so
 * videoBindCountCheck below complains if it is ever too small. */
SDL_Scancode sPortBindings[PORT_BIND_MAX][BIND_MAX_KEYS];

/* [controls] mouse_unlock (default F1): the key that frees / re-grabs the
 * pointer. Edge taken in videoGetPad's bind poll. */
static int sMouseUnlockPrev;
static volatile int sMouseUnlockLatched;

/** 1 once per press of the mouse unlock key; consumed by the reader (input_pc.c). */
s32 portVideoMouseUnlockPressed(void)
{
    const s32 r = sMouseUnlockLatched;

    sMouseUnlockLatched = 0;
    return r;
}

/* [controls] classic_toggle (default Tab): flips Classic Mode in play. Edge
 * taken in videoGetPad's bind poll beside mouse_unlock; bondview2.c consumes. */
static int sClassicTogglePrev;
static volatile int sClassicToggleLatched;

/** 1 once per press of the classic mode toggle key; consumed by the reader. */
s32 portVideoClassicTogglePressed(void)
{
    const s32 r = sClassicToggleLatched;

    sClassicToggleLatched = 0;
    return r;
}

/** 1 = the mouse unlock bind has at least one key, so F1 is NOT a fixed key. */
s32 portVideoMouseUnlockBound(void)
{
    extern s32 portJoyPortActMouseUnlock(void);
    const int mu = (int) portJoyPortActMouseUnlock();
    int k;

    if (mu < 0 || mu >= PORT_BIND_MAX)
    {
        return 0;
    }
    for (k = 0; k < BIND_MAX_KEYS; k++)
    {
        if (sPortBindings[mu][k] != 0)
        {
            return 1;
        }
    }
    return 0;
}
extern s32 portJoyPortBindCount(void);

/** Say so LOUDLY if the action table has outgrown the bind array. */
void videoBindCountCheck(void)
{
    static int done;

    if (!done && portJoyPortBindCount() > PORT_BIND_MAX)
    {
        done = 1;
        portConLogf("ge: input: %d port actions but PORT_BIND_MAX is %d - the last %d CANNOT be bound "
                "to a key; raise PORT_BIND_MAX in video.c\n",
                (int) portJoyPortBindCount(), (int) PORT_BIND_MAX,
                (int) (portJoyPortBindCount() - PORT_BIND_MAX));
    }
}
extern const char *portJoyPortBindName(s32 i);
extern const char *portJoyPortBindDefault(s32 i);
extern s32 portJoyPortSetOption(const char *key, const char *value);
extern s32 portInputOptionGet(const char *key, s32 *out);
extern s32 portJoyPortOptionGet(const char *key, s32 *out);
extern s32 portJoyPortAlwaysWalk(void);
extern void portJoyPortPoll(const u8 *down);
extern s32 portConIsOpen(void); /* port_console.c - the tilde console */
extern s32 portInputP1KbmMuted(void); /* input_pc.c - p1_hybrid off, a pad owns player 1 */

/* the keyboard's Look keys, as a stick in N64 units. Zero unless the player
 * bound them - the mouse is the default way a keyboard looks around. */
static s32 s_LookDigitalX;
static s32 s_LookDigitalY;

/* MULTIPLE KEYBOARDS (input_pc.c): a player above 1 with a keyboard of its
 * own reads these, the keyboard's tables (sBindings, below) as the default with the
 * slot's kbm<N>.gedevice [binds] over them (portVideoKbmSlotBindsLoad). */
static s32 s_SlotLookDigitalX[VIDEO_KBM_SLOTS], s_SlotLookDigitalY[VIDEO_KBM_SLOTS];   /* that slot's Look keys */
static int s_SlotKbdDigX[VIDEO_KBM_SLOTS], s_SlotKbdDigY[VIDEO_KBM_SLOTS];             /* ...and Move keys as steps */


s32 portVideoLookDigital(s32 *x, s32 *y)
{
    if (x != NULL) *x = s_LookDigitalX;
    if (y != NULL) *y = s_LookDigitalY;
    return (s_LookDigitalX != 0) || (s_LookDigitalY != 0);
}

/** bondview2.c: the Look keys of the keyboard player `slot` reads (0 = player 1's). */
s32 portVideoLookDigitalFor(s32 slot, s32 *x, s32 *y)
{
    extern s32 portInputSlotHasKeyboard(s32 slot);   /* input_pc.c */

    if (slot == 0)
    {
        return portVideoLookDigital(x, y);
    }
    if (x != NULL) *x = 0;
    if (y != NULL) *y = 0;
    if (slot < 0 || slot >= VIDEO_KBM_SLOTS || !portInputSlotHasKeyboard(slot))
    {
        return 0;
    }
    if (x != NULL) *x = s_SlotLookDigitalX[slot];
    if (y != NULL) *y = s_SlotLookDigitalY[slot];
    return (s_SlotLookDigitalX[slot] != 0) || (s_SlotLookDigitalY[slot] != 0);
}

/** input_pc.c portInputDigitalMove: the Move keys of slot's own keyboard as steps. */
void portVideoKbdDigitalMoveFor(s32 slot, s32 *dx, s32 *dy)
{
    *dx = (slot > 0 && slot < VIDEO_KBM_SLOTS) ? s_SlotKbdDigX[slot] : 0;
    *dy = (slot > 0 && slot < VIDEO_KBM_SLOTS) ? s_SlotKbdDigY[slot] : 0;
}

/* Blackout after a bind capture: the captured input is usually still held, so
 * it would fire at once (and repeat on a trigger or auto-repeating key). 120 ms
 * is about seven frames - long enough to let go, too short to feel like lag. */
#define PORT_BIND_COOLDOWN_MS 120
static Uint64 s_BindCooldownStart; /* start + flag, compared as a difference (SDL3 ticks are 64-bit) */
static int    s_BindCooldownOn;
/* what was down while the keyboard and mouse were blanked, kept blanked until
 * it is let go - videoGetPad, "A BLANK MUST NOT END IN A PRESS" */
bool sHeldOverKeys[SDL_SCANCODE_COUNT]; /* SDL3 key state is bool[] */
static const bool sNoKeys[SDL_SCANCODE_COUNT]; /* no key down: what a blanked keyboard reads as */
static bool sFiltKeys[SDL_SCANCODE_COUNT];
static u32 sHeldOverMouse;
int sHeldOverAny;
/* the same, per slot, for the keyboards of players above 1 (videoGetPadKbm) */
static bool sSlotHeldKeys[VIDEO_KBM_SLOTS][SDL_SCANCODE_COUNT];
static int sSlotHeldAny[VIDEO_KBM_SLOTS];

/** keep one key blanked until it is let go - gfx_sdl3.cpp's Alt+Enter,
 * whose Return is the shortcut's, not START / confirm. Marked for every
 * keyboard: a slot whose key is not down drops the entry on its next poll. */
void portVideoHoldOverKey(s32 sc)
{
    int s;

    if (sc > 0 && sc < SDL_SCANCODE_COUNT)
    {
        sHeldOverKeys[sc] = true;
        sHeldOverAny = 1;
        for (s = 1; s < VIDEO_KBM_SLOTS; s++)
        {
            sSlotHeldKeys[s][sc] = true;
            sSlotHeldAny[s] = 1;
        }
    }
}

void portBindCooldownStart(void)
{
    s_BindCooldownStart = SDL_GetTicks();
    s_BindCooldownOn = 1;
}

s32 portBindCooldownActive(void)
{
    if (s_BindCooldownOn && (SDL_GetTicks() - s_BindCooldownStart) >= PORT_BIND_COOLDOWN_MS)
    {
        s_BindCooldownOn = 0;
    }
    return s_BindCooldownOn;
}
extern s32 portBondControlsLive(void); /* gameplay owns the input (not a menu, not the watch) */
extern s32 portP1ControlsLive(void);   /* ...asked about player 1 - the poll runs
                                        * outside any player's tick */
extern s32 portStageRunning(void);     /* front.c: the title stage's player 1
                                        * reads "live" over the menus */

/* one bind code held this poll? (keys = SDL keyboard state, mbuttons = mouse) */
static int videoCodeDown(SDL_Scancode sc, const bool *keys, u32 mbuttons)
{
    if (sc == SDL_SCANCODE_UNKNOWN) return 0;
    if (sc >= BIND_MOUSE_BASE)
    {
        int m = (int) sc - BIND_MOUSE_BASE;
        if (m < BIND_MOUSE_BUTTONS) return (mbuttons & SDL_BUTTON_MASK(m + 1)) != 0;
        if (m == BIND_WHEEL_UP) return sWheelUpNow;
        if (m == BIND_WHEEL_DOWN) return sWheelDownNow;
        return 0;
    }
    return keys[sc] != 0;
}

/* Menu "mouse back": TRUE once per press of a MOUSE code
 * bound to the aim action (BIND_R, "Mouse Right" by default). Latched in
 * videoGetPad, cleared on read. Keyboard/pad R never set it - the frontend
 * turns this into a B press (front.c menu_init), the pad's own R is untouched. */
s32 portMouseAimPressed(void)
{
    s32 r = sMouseAimLatched;
    sMouseAimLatched = 0;
    return r;
}

/* Watch-menu mouse: raw LEFT button edge / level and the wheel notches, independent of
 * the midas.ini binds (the same click still lands as its bound button - the
 * watch layer in options.c eats the Z|A it would otherwise toggle). */
s32 portMouseClickPressed(void)
{
    s32 r = sMouseClickLatched;
    sMouseClickLatched = 0;
    return r;
}

s32 portMouseClickHeld(void)
{
    return sMouseClickHeld;
}

s32 portMouseWheelSteps(void)
{
    s32 r = sWheelLatch;
    sWheelLatch = 0;
    return r;
}

/* Pad button bits of the LAST poll that were driven by a mouse code (left /
 * right / middle / X1 / X2 / wheel binds). The watch mouse layer masks these
 * out of joyGetButtonsPressedThisFrame to detect pad/keyboard presses. */
u16 portMouseBindMask(void)
{
    return sMouseBindMask;
}

/* spec 6: Return keeps its start bind (confirm everywhere) but the two solo
 * watch toggles drop a START that Return alone produced. ORed over the same
 * poll window joyConsumeSamples ORs into buttonspressed, frozen once per tick
 * by joy.c joyConsumeSamplesWrapper. */
void portReturnStartTickConsume(void)
{
    sReturnStartTick = sReturnStartPolled;
    sReturnStartPolled = 0;
}

/** 1 = some sample of this tick had START held by the Return key alone. */
s32 portReturnStartThisTick(void)
{
    return sReturnStartTick;
}

/* [controls] marker - this file has been through the one-time Move-stick
 * upgrade (videoLoadConfig), so four empty analog_* are the player's choice */
#define VIDEO_MOVE_UPGRADE_KEY "move_stick_upgraded"


const struct VideoBindInfo sBindInfo[BIND_COUNT] = {
    /* defaults: A and B unbound in
     * favour of the Port suite (wheel = weapons, E = use), mouse fires/aims,
     * WASD on the C buttons (style 1.2 = digital movement), stick unbound
     * (mouse look). Port suite defaults live in joy_port.c sPortActs. */
    [BIND_A]            = { "a",            CONT_A,     "" },
    [BIND_B]            = { "b",            CONT_B,     "" },
    [BIND_Z]            = { "z",            CONT_G,     "Mouse Left" },
    [BIND_L]            = { "l",            CONT_L,     "" },
    [BIND_R]            = { "r",            CONT_R,     "Mouse Right" },
    [BIND_START]        = { "start",        CONT_START, "Return" },
    [BIND_C_UP]         = { "c_up",         CONT_E,     "W" },
    [BIND_C_DOWN]       = { "c_down",       CONT_D,     "S" },
    [BIND_C_LEFT]       = { "c_left",       CONT_C,     "A" },
    [BIND_C_RIGHT]      = { "c_right",      CONT_F,     "D" },
    [BIND_DPAD_UP]      = { "dpad_up",      CONT_UP,    "" },
    [BIND_DPAD_DOWN]    = { "dpad_down",    CONT_DOWN,  "" },
    [BIND_DPAD_LEFT]    = { "dpad_left",    CONT_LEFT,  "" },
    [BIND_DPAD_RIGHT]   = { "dpad_right",   CONT_RIGHT, "" },
    /* Movement is the Move stick: WASD reaches it directly
     * (bondviewProcessInput reads it for any non-N64 device), so movement works
     * on every control style. They stay on the C buttons too, because aim mode
     * still uses C buttons to lean and zoom; the port block clears their
     * movement and pitch outside aim mode so nothing counts twice. */
    [BIND_ANALOG_UP]    = { "analog_up",    0,          "W" },
    [BIND_ANALOG_DOWN]  = { "analog_down",  0,          "S" },
    [BIND_ANALOG_LEFT]  = { "analog_left",  0,          "A" },
    [BIND_ANALOG_RIGHT] = { "analog_right", 0,          "D" },
    /* Unbound by default: the mouse is how a keyboard player looks, and these
     * let someone look with the arrow keys without taking WASD. */
    [BIND_LOOK_UP]      = { "look_up",      0,          "" },
    [BIND_LOOK_DOWN]    = { "look_down",    0,          "" },
    [BIND_LOOK_LEFT]    = { "look_left",    0,          "" },
    [BIND_LOOK_RIGHT]   = { "look_right",   0,          "" },
};

SDL_Scancode sBindings[BIND_COUNT][BIND_MAX_KEYS];
/* MULTIPLE KEYBOARDS: slots 1-3's own tables (see s_SlotLookDigitalX) */
static SDL_Scancode sSlotBindings[VIDEO_KBM_SLOTS][BIND_COUNT][BIND_MAX_KEYS];
static SDL_Scancode sSlotPortBindings[VIDEO_KBM_SLOTS][PORT_BIND_MAX][BIND_MAX_KEYS];

/* 1 = the key is one of the Move keys (analog_up / down / left / right) */
static int videoKeyIsMoveKey(SDL_Scancode sc)
{
    int b, k;

    if (sc == SDL_SCANCODE_UNKNOWN)
    {
        return 0;
    }
    for (b = BIND_ANALOG_UP; b <= BIND_ANALOG_RIGHT; b++)
    {
        for (k = 0; k < BIND_MAX_KEYS; k++)
        {
            if (sBindings[b][k] == sc)
            {
                return 1;
            }
        }
    }
    return 0;
}

/* trim leading/trailing spaces and tabs in place, return start */
char *iniTrim(char *s)
{
    char *end;
    while (*s == ' ' || *s == '\t') s++;
    end = s + SDL_strlen(s);
    while (end > s && (end[-1] == ' ' || end[-1] == '\t' ||
                       end[-1] == '\r' || end[-1] == '\n')) end--;
    *end = '\0';
    return s;
}

/* "Return,Keypad Enter" -> up to BIND_MAX_KEYS scancodes (bindname = for the warning).
 * Returns how many names it could not read (the console's `set` refuses on >0). */
int videoParseBindValue(char *value, SDL_Scancode *out, const char *bindname)
{
    int nkeys = 0;
    int nbad = 0;
    int blanks = 0; /* empty fields in a row: an old "," key name splits into TWO */
    char *tok = value;

    SDL_memset(out, 0, sizeof(SDL_Scancode) * BIND_MAX_KEYS); /* UNKNOWN = 0 */

    while (tok != NULL && nkeys < BIND_MAX_KEYS)
    {
        char *comma = SDL_strchr(tok, ',');
        char *name;
        if (comma != NULL) *comma = '\0';
        name = iniTrim(tok);
        if (name[0] == '\0')
        {   /* LEGACY: the comma key written as "," (every midas.ini's old
             * watch_prev=, default, launcher captures, "W,," from the watch)
             * always leaves exactly two empty fields side by side; a stray
             * single comma leaves one and still binds nothing. */
            if (++blanks == 2)
            {
                out[nkeys++] = SDL_SCANCODE_COMMA;
                blanks = 0;
            }
        }
        else
        {
            blanks = 0;
        }
        if (SDL_strcmp(name, "(unbound)") == 0)
        {   /* Self-healing: "(unbound)" is menu display text that an old bug
             * appended to real binds (e.g. analog_up=(unbound),W); skip it
             * silently, the next write drops it. */
            name[0] = '\0';
        }
        if (name[0] != '\0')
        {
            SDL_Scancode sc = SDL_SCANCODE_UNKNOWN;
            int m;
            for (m = 0; m < BIND_MOUSE_COUNT; m++)
            {
                if (SDL_strcasecmp(name, sMouseBindNames[m]) == 0)
                {
                    sc = (SDL_Scancode)(BIND_MOUSE_BASE + m);
                    break;
                }
            }
            if (sc == SDL_SCANCODE_UNKNOWN)
            {
                for (m = 0; m < BIND_SEPKEY_COUNT; m++)
                {
                    if (SDL_strcasecmp(name, sSepKeyNames[m].name) == 0)
                    {
                        sc = sSepKeyNames[m].sc;
                        break;
                    }
                }
            }
            if (sc == SDL_SCANCODE_UNKNOWN)
            {
                sc = SDL_GetScancodeFromName(name);
            }
            if (sc == SDL_SCANCODE_UNKNOWN)
            {
#ifndef GE_XBOX /* no keyboard on the console: every key name is unknown, by design */
                nbad++;
                portConLogf("ge: midas.ini: unknown key name \"%s\" for %s\n",
                        name, bindname);
#endif
            }
            else if (sc == SDL_SCANCODE_ESCAPE || sc == SDL_SCANCODE_GRAVE
                     || (s32) sc == portInputConsoleScancode())   /* [input] console_key */
            {
                /* Esc and the console key cannot be bound, since a bind would
                 * fire alongside their fixed job. Counted bad so the console's
                 * set refuses them too. */
                nbad++;
                portConLogf("ge: midas.ini: \"%s\" is a fixed PC key and cannot be bound (%s), ignored\n",
                        name, bindname);
            }
            else if ((sc == (SDL_Scancode) (BIND_MOUSE_BASE + BIND_WHEEL_UP)
                      || sc == (SDL_Scancode) (BIND_MOUSE_BASE + BIND_WHEEL_DOWN))
                     && bindname != NULL
                     && (SDL_strcasecmp(bindname, "zoom_in") == 0 || SDL_strcasecmp(bindname, "zoom_out") == 0
                         || SDL_strcasecmp(bindname, "walk") == 0 || SDL_strcasecmp(bindname, "crouch_hold") == 0))
            {
                /* A wheel notch is down for one poll, but these actions are
                 * held (joy_port.c sPortActs oneshot 0), so they would do
                 * nothing useful; refused like the fixed keys, so the capture
                 * and console set refuse too. */
                nbad++;
                portConLogf("ge: midas.ini: the mouse wheel cannot hold %s (one-poll pulse), ignored\n", bindname);
            }
            else
            {
                out[nkeys++] = sc;
            }
        }
        tok = (comma != NULL) ? comma + 1 : NULL;
    }
    return nbad;
}

/* "Return,Keypad Enter" -> scancodes for one N64 control slot */
void iniParseKeys(int bind, char *value)
{
    videoParseBindValue(value, sBindings[bind], sBindInfo[bind].name);
}
/* ---- Keyboard and mouse binds: Data/Devices/kbm.gedevice [binds] ----------
 *
 * The keyboard's binds live in its device record, like a pad's, so midas.ini
 * holds settings only. The [binds] section is written whole from the live
 * tables; the record's other sections belong to input_pc.c, whose own rewrite
 * of the record appends this section too (portVideoKbmBindsAppend). An older
 * midas.ini [controls] section is moved here once (videoLoadConfig). */
extern const char *portInputKbmRecPath(void);               /* input_pc.c */
extern void portInputDevRecHeader(FILE *f, const char *id); /* input_pc.c */

#define VIDEO_KBM_MAX_LINES 256

/* Port actions whose line was in the loaded binds (videoApplyBindLine), so an
 * action added since the file was written can be told from one the player set. */
u8 sPortBindSeen[PORT_BIND_MAX];

void portVideoKbmBindsAppend(FILE *f)
{
    char buf[256];
    int i;

    fprintf(f, "[binds]\n");
    for (i = 0; i < BIND_COUNT; i++)
    {
        videoBindToText(sBindings[i], buf, (int) sizeof(buf));
        fprintf(f, "%s=%s\n", sBindInfo[i].name, buf);
    }
    for (i = 0; i < portJoyPortBindCount() && i < PORT_BIND_MAX; i++)
    {
        videoBindToText(sPortBindings[i], buf, (int) sizeof(buf));
        fprintf(f, "%s=%s\n", portJoyPortBindName(i), buf);
    }
    fprintf(f, "%s=1\n", VIDEO_MOVE_UPGRADE_KEY);
}

/** Rewrites the record's [binds] section from the live binds, keeping every
 * other line; a missing record is started with its [device] header. 1 = the
 * binds are on disk. */
int videoKbmBindsSave(void)
{
    char path[1200];
    char line[256];
    char *lines[VIDEO_KBM_MAX_LINES];
    int nlines = 0;
    int inbinds = 0;
    int i;
    FILE *f;

    if (!videoIniSaveAllowed())
    {
        return 0; /* a harness run leaves the user's files alone */
    }
    SDL_strlcpy(path, portInputKbmRecPath(), sizeof(path));
    f = fopen(path, "r");
    if (f != NULL)
    {
        while (fgets(line, sizeof(line), f) != NULL)
        {
            const char *s = line;

            while (*s == ' ' || *s == '\t') s++;
            if (s[0] == '[')
            {
                inbinds = (SDL_strncasecmp(s, "[binds]", 7) == 0);
            }
            if (inbinds)
            {
                continue;
            }
            if (nlines >= VIDEO_KBM_MAX_LINES)
            {
                portConLogf("ge: devices: %s is too long, binds not saved\n", path);
                fclose(f);
                for (i = 0; i < nlines; i++) SDL_free(lines[i]);
                return 0;
            }
            lines[nlines++] = SDL_strdup(line);
        }
        fclose(f);
    }
    f = fopen(path, "w");
    if (f == NULL)
    {
        portConLogf("ge: devices: cannot write %s\n", path);
        for (i = 0; i < nlines; i++) SDL_free(lines[i]);
        return 0;
    }
    if (nlines == 0)
    {
        portInputDevRecHeader(f, "kbm");
    }
    for (i = 0; i < nlines; i++)
    {
        fputs(lines[i], f);
        SDL_free(lines[i]);
    }
    portVideoKbmBindsAppend(f);
    if (ferror(f) | fclose(f))
    {
        portConLogf("ge: devices: writing %s failed\n", path);
        return 0;
    }
    return 1;
}

/** Applies one bind line (an N64 control or a Port action) to a pair of
 * tables; 0 = not a bind. The move-upgrade marker counts as a bind line. */
static int videoApplyBindLineTo(const char *key, char *value, int *moveUpgraded,
                                SDL_Scancode (*binds)[BIND_MAX_KEYS], SDL_Scancode (*pbinds)[BIND_MAX_KEYS])
{
    int i;

    if (SDL_strcasecmp(key, VIDEO_MOVE_UPGRADE_KEY) == 0)
    {
        *moveUpgraded = 1;
        return 1;
    }
    for (i = 0; i < BIND_COUNT; i++)
    {
        if (SDL_strcasecmp(key, sBindInfo[i].name) == 0)
        {
            videoParseBindValue(value, binds[i], sBindInfo[i].name);
            return 1;
        }
    }
    for (i = 0; i < portJoyPortBindCount() && i < PORT_BIND_MAX; i++)
    {
        if (SDL_strcasecmp(key, portJoyPortBindName(i)) == 0)
        {
            videoParseBindValue(value, pbinds[i], portJoyPortBindName(i));
            if (pbinds == sPortBindings)
            {
                sPortBindSeen[i] = 1;
            }
            return 1;
        }
    }
    return 0;
}

/* the keyboard's (player 1's) tables */
int videoApplyBindLine(const char *key, char *value, int *moveUpgraded)
{
    return videoApplyBindLineTo(key, value, moveUpgraded, sBindings, sPortBindings);
}

/**
 * input_pc.c, when slot (1-3) gets a keyboard of its own: its binds are the
 * keyboard's (above), with the slot's own record's [binds] lines over them.
 * Hand-edited only: the Control tab's rows bind player 1's keyboard.
 */
void portVideoKbmSlotBindsLoad(s32 slot)
{
    extern const char *portInputKbmSlotRecPath(s32 slot);
    const char *path;
    char line[256];
    int inbinds = 0;
    int n = 0;
    int moveUpgraded = 0;
    FILE *f;

    if (slot <= 0 || slot >= VIDEO_KBM_SLOTS)
    {
        return;
    }
    SDL_memcpy(sSlotBindings[slot], sBindings, sizeof(sBindings));
    SDL_memcpy(sSlotPortBindings[slot], sPortBindings, sizeof(sPortBindings));
    path = portInputKbmSlotRecPath(slot);
    f = (path != NULL) ? fopen(path, "r") : NULL;
    if (f == NULL)
    {
        return;
    }
    while (fgets(line, sizeof(line), f) != NULL)
    {
        char *s = iniTrim(line);
        char *eq;

        if (s[0] == '[')
        {
            inbinds = (SDL_strncasecmp(s, "[binds]", 7) == 0);
            continue;
        }
        if (!inbinds || (eq = SDL_strchr(s, '=')) == NULL)
        {
            continue;
        }
        *eq = '\0';
        n += videoApplyBindLineTo(iniTrim(s), eq + 1, &moveUpgraded, sSlotBindings[slot], sSlotPortBindings[slot]);
    }
    fclose(f);
    if (n > 0)
    {
        portConLogf("ge: devices: player %d's keyboard binds: %d of its own from kbm%d.gedevice\n", slot + 1, n, slot + 1);
    }
}

/** Reads the record's [binds] section over the live binds. 1 = it had one. */
int videoKbmBindsLoad(int *moveUpgraded)
{
    char path[1200];
    char line[256];
    int inbinds = 0;
    int found = 0;
    FILE *f;

    SDL_strlcpy(path, portInputKbmRecPath(), sizeof(path));
    f = fopen(path, "r");
    if (f == NULL)
    {
        return 0;
    }
    while (fgets(line, sizeof(line), f) != NULL)
    {
        char *s = iniTrim(line);
        char *eq;

        if (s[0] == '[')
        {
            inbinds = (SDL_strncasecmp(s, "[binds]", 7) == 0);
            found |= inbinds;
            continue;
        }
        if (!inbinds || (eq = SDL_strchr(s, '=')) == NULL)
        {
            continue;
        }
        *eq = '\0';
        videoApplyBindLine(iniTrim(s), eq + 1, moveUpgraded);
    }
    fclose(f);
    return found;
}

/** A Port action missing from the loaded binds (added since they were saved)
 * keeps its default keys, except a key the player already has on another bind:
 * that key is dropped, so a new default never doubles up a custom bind.
 * 1 = something was dropped. */
int videoPortBindNewDefaults(void)
{
    int changed = 0;
    int i, j, k, m;

    for (i = 0; i < portJoyPortBindCount() && i < PORT_BIND_MAX; i++)
    {
        if (sPortBindSeen[i])
        {
            continue;
        }
        for (k = 0; k < BIND_MAX_KEYS; k++)
        {
            const SDL_Scancode sc = sPortBindings[i][k];
            const char *other = NULL;

            if (sc == SDL_SCANCODE_UNKNOWN)
            {
                continue;
            }
            for (j = 0; j < BIND_COUNT && other == NULL; j++)
            {
                for (m = 0; m < BIND_MAX_KEYS; m++)
                {
                    if (sBindings[j][m] == sc)
                    {
                        other = sBindInfo[j].name;
                        break;
                    }
                }
            }
            for (j = 0; j < portJoyPortBindCount() && j < PORT_BIND_MAX && other == NULL; j++)
            {
                for (m = 0; j != i && m < BIND_MAX_KEYS; m++)
                {
                    if (sPortBindings[j][m] == sc)
                    {
                        other = portJoyPortBindName(j);
                        break;
                    }
                }
            }
            if (other != NULL)
            {
                SDL_Scancode one[BIND_MAX_KEYS] = { 0 };
                char name[64];

                one[0] = sc;
                videoBindToText(one, name, (int) sizeof(name));
                portConLogf("ge: input: new bind %s left without its default %s, already on %s\n",
                        portJoyPortBindName(i), name, other);
                for (m = k; m + 1 < BIND_MAX_KEYS; m++)
                {
                    sPortBindings[i][m] = sPortBindings[i][m + 1];
                }
                sPortBindings[i][BIND_MAX_KEYS - 1] = SDL_SCANCODE_UNKNOWN;
                k--;
                changed = 1;
            }
        }
    }
    return changed;
}
/* ---- ini key bridge for the tilde console (spec section 7) --------------- */

/** The console's set/get over the keys that are not option-table rows - the N64
  * keyboard binds and Port action binds.
 * Table rows go through port_options.c (portOptSetIni); dispatch order matches
 * videoLoadConfig: N64 binds, Port binds, then the three option setters.
 * Returns 1 = applied and saved, 0 = unknown key, -1 = a bind value naming a
 * key SDL does not know (refused whole). */

/** Join one bind slot's scancodes back into midas.ini text ("W,Up"). */
void videoBindToText(const SDL_Scancode *codes, char *buf, int len)
{
    int k;
    int used = 0;

    buf[0] = '\0';
    for (k = 0; k < BIND_MAX_KEYS; k++)
    {
        const char *name;

        if (codes[k] == SDL_SCANCODE_UNKNOWN)
        {
            continue;
        }
        if (codes[k] >= BIND_MOUSE_BASE)
        {
            int m = (int) codes[k] - BIND_MOUSE_BASE;
            name = (m >= 0 && m < BIND_MOUSE_COUNT) ? sMouseBindNames[m] : NULL;
        }
        else
        {
            int a;
            name = SDL_GetScancodeName(codes[k]);
            for (a = 0; a < BIND_SEPKEY_COUNT; a++)
            {
                if (codes[k] == sSepKeyNames[a].sc)
                {
                    name = sSepKeyNames[a].name; /* SDL's own name contains the ',' separator */
                    break;
                }
            }
        }
        if (name == NULL || name[0] == '\0')
        {
            continue;
        }
        used += SDL_snprintf(buf + used, (size_t) (len - used), "%s%s", used ? "," : "", name);
        if (used >= len - 1)
        {
            break;
        }
    }
}

/* ---- Rebinding from the watch: capture the next key or mouse button ----
 *
 * Arm it, and the next key or mouse button that goes down is latched and handed
 * back as the midas.ini spelling the bind tables use ("W", "Space", "Mouse Left").
 * It watches the SDL keyboard state edge in videoPollPad because that is where
 * the port already reads the keyboard, so there is one definition of "down".
 *
 * Refused keys: the fixed PC keys of spec section 6 are not bindable, and
 * Escape cancels the capture. Binding the console key away would leave no way
 * to open the console, and binding Escape away no way to cancel, so they are
 * refused here once. */
static int s_BindCapArmed;
static SDL_Scancode s_BindCapCode;
static bool s_BindCapPrev[SDL_SCANCODE_COUNT];
static u32 s_BindCapPrevMouse;
/* a modifier edge waits for its own release (focused, nothing else
 * pressed meanwhile) - Alt+Tab / Alt+F4 / Alt+Enter / the Windows key start
 * with a modifier that reaches SDL before the window goes */
static SDL_Scancode s_BindCapPendingMod;

static int videoBindCaptureRefused(SDL_Scancode sc)
{
    /* F1 is not refused: it is the mouse_unlock default, an ordinary key (but
     * with mouse_unlock unbound it is the fixed grab toggle, so
     * portVideoIniSetKey refuses it then). Return is allowed too, since it is
     * START's default and would otherwise be impossible to restore. */
    return sc == SDL_SCANCODE_ESCAPE || sc == SDL_SCANCODE_GRAVE
        || (s32) sc == portInputConsoleScancode();   /* [input] console_key */
}

static int videoBindCapIsModifier(int sc)
{
    return sc >= SDL_SCANCODE_LCTRL && sc <= SDL_SCANCODE_RGUI;
}

/** 1 = the game window has keyboard focus. */
static int videoHasFocus(void)
{
#ifdef GE_XBOX
    return 1;
#else
    return SDL_GetKeyboardFocus() != NULL;
#endif
}

/** A Delete-key press edge, latched so one press is reported once. It is read
  * on the row, not inside a capture, so it never competes with binding Delete
  * itself. */
static int s_DelPrev;
static int s_DelEdge;

s32 portVideoDeleteEdge(void)
{
    const s32 e = s_DelEdge;

    s_DelEdge = 0;
    return e;
}

static void videoDeleteScan(const bool *keys)
{
    const int down = keys[SDL_SCANCODE_DELETE] != 0;

    if (down && !s_DelPrev)
    {
        s_DelEdge = 1;
    }
    s_DelPrev = down;
}

/** Arm the capture. The key held when it is armed does not count. */
void portVideoBindCaptureBegin(void)
{
    const bool *keys = SDL_GetKeyboardState(NULL);

    s_BindCapArmed = 1;
    s_BindCapCode = SDL_SCANCODE_UNKNOWN;
    s_BindCapPendingMod = SDL_SCANCODE_UNKNOWN;
    if (keys != NULL)
    {
        SDL_memcpy(s_BindCapPrev, keys, sizeof(s_BindCapPrev));
    }
    else
    {
        SDL_memset(s_BindCapPrev, 0, sizeof(s_BindCapPrev));
    }
    { /* and neither does the mouse button that opened the row */
        extern u32 portInputMouseButtons(void);
        s_BindCapPrevMouse = portInputMouseButtons();
    }
    /* ...nor wheel notches still queued from BEFORE arming: the wheel drain releases a
     * flick one notch per two polls (videoWheelDrain), so the tail of the scroll that reached
     * this row would otherwise be captured the instant it is armed */
    sWheelUpNotches = 0;
    sWheelDownNotches = 0;
}

void portVideoBindCaptureCancel(void)
{
    s_BindCapArmed = 0;
    s_BindCapCode = SDL_SCANCODE_UNKNOWN;
    s_BindCapPendingMod = SDL_SCANCODE_UNKNOWN;
}

s32 portVideoBindCaptureArmed(void)
{
    return s_BindCapArmed;
}

/** 1 when something was captured, with its midas.ini name in `out`; disarms. An
  * empty `out` means Escape: cancel, do not bind. */
s32 portVideoBindCaptureTake(char *out, s32 len)
{
    SDL_Scancode codes[BIND_MAX_KEYS];
    s32 i;

    if (!s_BindCapArmed || s_BindCapCode == SDL_SCANCODE_UNKNOWN)
    {
        return 0;
    }
    if (s_BindCapCode == SDL_SCANCODE_ESCAPE)
    {
        portVideoBindCaptureCancel();
        if (len > 0)
        {
            out[0] = '\0';
        }
        return 1;
    }
    for (i = 0; i < BIND_MAX_KEYS; i++)
    {
        codes[i] = SDL_SCANCODE_UNKNOWN;
    }
    codes[0] = s_BindCapCode;
    videoBindToText(codes, out, (int) len);
    portVideoBindCaptureCancel();
    return 1;
}

/** Called from videoPollPad while armed: latch the first new press. */
static void videoBindCaptureScan(const bool *keys, u32 mbuttons)
{
    int i;

    if (!s_BindCapArmed || s_BindCapCode != SDL_SCANCODE_UNKNOWN)
    {
        return;
    }
    for (i = 0; i < SDL_SCANCODE_COUNT; i++)
    {
        if (keys[i] && !s_BindCapPrev[i])
        {
            if (i == SDL_SCANCODE_ESCAPE)
            {
                s_BindCapCode = SDL_SCANCODE_ESCAPE;   /* the cancel */
                return;
            }
            if (videoBindCapIsModifier(i))
            {   /* not yet - see after the loop */
                if (s_BindCapPendingMod == SDL_SCANCODE_UNKNOWN)
                {
                    s_BindCapPendingMod = (SDL_Scancode) i;
                }
                continue;
            }
            s_BindCapPendingMod = SDL_SCANCODE_UNKNOWN; /* a chord: the modifier was not the answer */
            if (keys[SDL_SCANCODE_LALT] || keys[SDL_SCANCODE_RALT]
                || keys[SDL_SCANCODE_LGUI] || keys[SDL_SCANCODE_RGUI])
            {
                continue;   /* Alt+Enter / Alt+F4 / Win+x are shortcuts, not binds */
            }
            if (!videoBindCaptureRefused((SDL_Scancode) i))
            {
                s_BindCapCode = (SDL_Scancode) i;
                return;
            }
        }
    }
    if (s_BindCapPendingMod != SDL_SCANCODE_UNKNOWN && !keys[s_BindCapPendingMod])
    {   /* a modifier pressed and let go on its own, with the window
         * still focused, is the answer; one released by a focus loss
         * (SDL_ResetKeyboard after Alt+Tab / the Windows key) is not */
        const SDL_Scancode m = s_BindCapPendingMod;

        s_BindCapPendingMod = SDL_SCANCODE_UNKNOWN;
        if (videoHasFocus())
        {
            s_BindCapCode = m;
            return;
        }
    }
    /* SDL mask bit i = SDL button i+1: bits 0..4 are Left..X2 (the held bind
     * codes); bits 5+ are X11 side buttons, never the wheel, which
     * videoBindCaptureWheel captures. */
    for (i = 0; i < BIND_MOUSE_BUTTONS; i++)
    {
        const u32 bit = 1u << i;
        if ((mbuttons & bit) && !(s_BindCapPrevMouse & bit))
        {
            s_BindCapCode = (SDL_Scancode) (BIND_MOUSE_BASE + i);
            return;
        }
    }
    SDL_memcpy(s_BindCapPrev, keys, sizeof(s_BindCapPrev));
    s_BindCapPrevMouse = mbuttons;
}

/** Called from videoGetPad after the wheel drain, while armed: a notch is
  * captured as "Mouse Wheel Up"/"Down" and consumed with the rest
 * of its flick, so it neither moves the watch highlight nor fires the old wheel bind. */
static void videoBindCaptureWheel(void)
{
    if (!s_BindCapArmed || s_BindCapCode != SDL_SCANCODE_UNKNOWN)
    {
        return;
    }
    if (!sWheelUpNow && !sWheelDownNow)
    {
        return;
    }
    s_BindCapCode = (SDL_Scancode) (BIND_MOUSE_BASE
                                    + (sWheelUpNow ? BIND_WHEEL_UP : BIND_WHEEL_DOWN));
    sWheelUpNow = 0;
    sWheelDownNow = 0;
    sWheelUpNotches = 0;
    sWheelDownNotches = 0;
}

/** -1 = not a bind name; else the slot, with *isport saying which table. */
int videoFindBindSlot(const char *key, int *isport)
{
    int i;

    for (i = 0; i < BIND_COUNT; i++)
    {
        if (SDL_strcasecmp(key, sBindInfo[i].name) == 0)
        {
            *isport = 0;
            return i;
        }
    }
    for (i = 0; i < portJoyPortBindCount() && i < PORT_BIND_MAX; i++)
    {
        if (SDL_strcasecmp(key, portJoyPortBindName(i)) == 0)
        {
            *isport = 1;
            return i;
        }
    }
    return -1;
}
/**
 * Fill pad `slot` from a keyboard map + mouse (left button = START, so menus
 * can be advanced remotely). Slot 0 is player 1's: SDL_GetKeyboardState /
 * SDL_GetMouseState, the merged state the frame pump caches - or, once another
 * slot owns a keyboard or a mouse, the unowned devices (input_pc.c
 * portInputKbmKeys). Slots 1-3 read their own keyboard and mouse
 * (videoGetPadKbm): the event-built arrays, the slot's own bind tables.
 */
/* Wheel notch queue -> per-poll levels (sWheelUpNow/DownNow). Shared by the
 * live poll and the GE_NOINPUT harness path. */
static void videoWheelDrain(void)
{
    /* Wheel: one notch is down for one poll only. A flick queues several
     * notches, so a notch is emitted only when the previous poll was up, giving
     * N edges over 2N polls instead of one held press. */
    { /* Diagnostics only: GE_AUTOWHEEL=n,poll queues n wheel-down notches on
       * that poll, and GE_WHEELALT=0 drains one notch per poll. */
        static long awn = -1, awpoll, awalt = 1;
        static u32 awpolls;
        if (awn < 0)
        {
            const char *e = getenv("GE_AUTOWHEEL");
            const char *a = getenv("GE_WHEELALT");
            awn = 0;
            if (e != NULL && sscanf(e, "%ld,%ld", &awn, &awpoll) != 2) awn = 0;
            if (a != NULL && a[0] == '0') awalt = 0;
        }
        awpolls++;
        if (awn > 0 && awpolls == (u32) awpoll)
        {
            long i;
            for (i = 0; i < awn; i++) videoMouseWheel(-1);
        }
        if (!awalt)
        {
            sWheelUpPrev = 0;
            sWheelDownPrev = 0;
        }
    }
    sWheelUpNow = (sWheelUpNotches > 0) && !sWheelUpPrev;
    sWheelDownNow = (sWheelDownNotches > 0) && !sWheelDownPrev;
    sWheelUpPrev = sWheelUpNow;
    sWheelDownPrev = sWheelDownNow;
    if (sWheelUpNow) sWheelUpNotches--;
    if (sWheelDownNow) sWheelDownNotches--;
}

/* a bind code of a split-screen keyboard: its keys and its mouse's buttons;
 * the wheel is one shared queue and stays player 1's */
static int videoCodeDownSlot(SDL_Scancode sc, const bool *keys, u32 mbuttons)
{
    if (sc >= BIND_MOUSE_BASE + BIND_MOUSE_BUTTONS)
    {
        return 0;
    }
    return videoCodeDown(sc, keys, mbuttons);
}

/* MULTIPLE KEYBOARDS (input_pc.c): the pad of a player above 1 that owns a
 * keyboard, from its own keys and mouse buttons through its own tables. The
 * same blanks as player 1's (console, a bind capture and its cooldown, the
 * on-screen keyboard, a device assign); no wheel, no mouse_unlock (one
 * capture, player 1's key), no inputrec. */
static void videoGetPadKbm(s32 slot, OSContPad *pad)
{
    extern const bool *portInputKbmKeys(s32 slot);
    extern u32 portInputSlotMouseButtons(s32 slot);
    extern s32 portInputAssignActive(void);
    extern void portJoyPortPollPad(s32 pad, const u8 *down);
    /* held over a blank, per slot (sSlotHeldKeys / sSlotHeldAny at file
     * scope, so Alt+Enter can mark them): player 1's sHeldOverKeys rule (below) */
    static bool sSlotFiltKeys[VIDEO_KBM_SLOTS][SDL_SCANCODE_COUNT];
    static u32 sSlotHeldMouse[VIDEO_KBM_SLOTS];
    const bool *keys;
    const SDL_Scancode (*binds)[BIND_MAX_KEYS];
    const SDL_Scancode (*pbinds)[BIND_MAX_KEYS];
    u32 mbuttons;
    u16 buttons = 0;
    int stickx = 0, sticky = 0;
    s32 lx = 0, ly = 0;
    int i, k;

    if (slot <= 0 || slot >= VIDEO_KBM_SLOTS || pad == NULL)
    {
        return;
    }
    s_SlotLookDigitalX[slot] = s_SlotLookDigitalY[slot] = 0;
    s_SlotKbdDigX[slot] = s_SlotKbdDigY[slot] = 0;
    keys = portInputKbmKeys(slot);
    if (keys == NULL)
    {
        return;   /* no keyboard of its own now */
    }
    mbuttons = portInputSlotMouseButtons(slot);
    if (portConIsOpen() || s_BindCapArmed || portBindCooldownActive() || portInputAssignActive() || s_TextActive
        || !videoHasFocus())   /* keyboard and mouse never work in the background */
    {   /* what is down now is held over when the blank lifts: a blank must
         * not end in a press (the key that assigned this keyboard is still
         * down when the cooldown ends) */
        SDL_memcpy(sSlotHeldKeys[slot], keys, sizeof(sSlotHeldKeys[slot]));
        sSlotHeldMouse[slot] = mbuttons;
        sSlotHeldAny[slot] = 1;
        keys = sNoKeys;
        mbuttons = 0;
    }
    else if (sSlotHeldAny[slot])
    {
        int any = 0;

        for (i = 0; i < SDL_SCANCODE_COUNT; i++)
        {
            if (sSlotHeldKeys[slot][i])
            {
                if (keys[i]) any = 1;
                else sSlotHeldKeys[slot][i] = 0;
            }
        }
        sSlotHeldMouse[slot] &= mbuttons;
        if (sSlotHeldMouse[slot] != 0) any = 1;
        if (any)
        {
            for (i = 0; i < SDL_SCANCODE_COUNT; i++)
            {
                sSlotFiltKeys[slot][i] = (keys[i] && !sSlotHeldKeys[slot][i]);
            }
            keys = sSlotFiltKeys[slot];
            mbuttons &= ~sSlotHeldMouse[slot];
        }
        else
        {
            sSlotHeldAny[slot] = 0;
        }
    }
    binds = sSlotBindings[slot];
    pbinds = sSlotPortBindings[slot];

    { /* Port suite (joy_port.c): one "down" per action, into this pad */
        extern s32 portJoyPortActMouseUnlock(void);
        extern s32 portJoyPortActClassicToggle(void);
        u8 pdown[PORT_BIND_MAX];
        int n = portJoyPortBindCount();
        const int mu = (int) portJoyPortActMouseUnlock();
        const int ct = (int) portJoyPortActClassicToggle();

        if (n > PORT_BIND_MAX) n = PORT_BIND_MAX;
        SDL_memset(pdown, 0, sizeof(pdown));
        for (i = 0; i < n; i++)
        {
            for (k = 0; k < BIND_MAX_KEYS; k++)
            {
                if (videoCodeDownSlot(pbinds[i][k], keys, mbuttons))
                {
                    pdown[i] = 1;
                    break;
                }
            }
        }
        if (mu >= 0 && mu < n) pdown[mu] = 0;   /* player 1's grab key, player 1's latch */
        if (ct >= 0 && ct < n) pdown[ct] = 0;   /* likewise the classic toggle's edge */
        portJoyPortPollPad(slot, pdown);
    }
    for (i = 0; i < BIND_COUNT; i++)
    {
        int down = 0;

        for (k = 0; k < BIND_MAX_KEYS; k++)
        {
            if (videoCodeDownSlot(binds[i][k], keys, mbuttons))
            {
                down = 1;
                break;
            }
        }
        if (!down)
        {
            continue;
        }
        if (sBindInfo[i].mask != 0)
        {
            buttons |= sBindInfo[i].mask;
        }
        else
        {
            switch (i)
            {
            case BIND_ANALOG_UP:    sticky += 85; break;
            case BIND_ANALOG_DOWN:  sticky -= 85; break;
            case BIND_ANALOG_LEFT:  stickx -= 85; break;
            case BIND_ANALOG_RIGHT: if (stickx >= 0) { stickx += 85; } break;
            case BIND_LOOK_UP:      ly += 85; break;
            case BIND_LOOK_DOWN:    ly -= 85; break;
            case BIND_LOOK_LEFT:    lx -= 85; break;
            case BIND_LOOK_RIGHT:   lx += 85; break;
            }
        }
    }
    s_SlotKbdDigX[slot] = (stickx > 0) - (stickx < 0);
    s_SlotKbdDigY[slot] = (sticky > 0) - (sticky < 0);
    s_SlotLookDigitalX[slot] = lx;
    s_SlotLookDigitalY[slot] = ly;
    pad->button |= buttons;
    if (stickx != 0) pad->stick_x = (s8) stickx;
    if (sticky != 0) pad->stick_y = (s8) sticky;
}

/* ---- player 1's poll: the test harness's own input ------------------------
 * Nothing here does anything unless its environment variable is set. Both are
 * called from videoGetPad at the places their code used to sit in it. */

static void videoHarnessClassicSpam(void)
{
    /* GE_CLASSICSPAM=<n> (stress harness): flip Classic Mode every n
         * player-1 polls in ANY state - menus, loads, intros, play - faster
         * than a player can, to shake out the crash reported for toggling it
         * during a level load. Logs each flip. Never set in midas.ini. */
        extern void portClassicToggle(void);   /* port_options.c */
        static int spam = -1;
        static unsigned int polls = 0;
        static unsigned int flips = 0;

        if (spam < 0)
        {
            const char *e = getenv("GE_CLASSICSPAM");
            spam = (e != NULL) ? SDL_atoi(e) : 0;
        }
        if (spam > 0 && (++polls % (unsigned int) spam) == 0)
        {
            portClassicToggle();
            flips++;
            if ((flips % 50u) == 1u)
            {
                portConLogf("ge: classicspam: flip %u (poll %u, classic now %d)\n", flips, polls, s_CfgN64Aa);
            }
        }
}

/* GE_AUTOSTART / GE_AUTOFIRE / GE_AUTOLOOK / GE_XHAIRAT / GE_AUTOSTICK /
 * GE_AUTOBTN / GE_AUTOBTN2: scripted presses laid over what the devices gave. */
static void videoHarnessDrive(OSContPad *pad, u16 *buttonsp)
{
    u16 buttons = *buttonsp;

        /* GE_AUTOSTART=1 (bring-up): press START for 10 polls every 120
         * (START confirms every screen through to mission start), so a headless
         * run follows the human path to the Dam load.
         * GE_AUTOSTART_AFTER=n / GE_AUTOSTART_UNTIL=n bound the spam to a
         * poll window - AFTER lets the attract demo play first (reproduces
         * the second stage load of a manual run), UNTIL stops the
         * in-mission pause cycling so GE_AUTOFIRE=n (hold Z in bursts from
         * poll n) can exercise the gunfire path. */
        static int autostart = -1;
        static long startafter, startuntil, fireafter, startperiod = 120; /* GE_AUTOSTART_PERIOD=n: press cadence (pause-spam tests) */
        static u32 polls;
        if (autostart < 0)
        {
            const char *e;
            autostart = getenv("GE_AUTOSTART") != NULL;
            e = getenv("GE_AUTOSTART_AFTER");
            startafter = (e != NULL) ? atol(e) : 0;
            e = getenv("GE_AUTOSTART_UNTIL");
            startuntil = (e != NULL) ? atol(e) : 0x7FFFFFFF;
            e = getenv("GE_AUTOFIRE");
            fireafter = (e != NULL) ? atol(e) : 0;
            e = getenv("GE_AUTOSTART_PERIOD");
            if (e != NULL && atol(e) >= 12) { startperiod = atol(e); }
        }
        polls++;
        if (autostart && polls >= (u32) startafter && polls <= (u32) startuntil)
        {
            if ((polls % (u32) startperiod) == (u32) startperiod - 1)
            {
                /* capture what this menu shows one frame before START lands */
                extern int ge_shot_force;
                ge_shot_force = 1;
            }
            if ((polls % (u32) startperiod) < 10)
            {
                buttons |= CONT_START;
            }
        }
        if (fireafter > 0 && polls >= (u32) fireafter && (polls % 120) < 30)
        {
            buttons |= CONT_G; /* Z trigger: fire */
        }
        {
            /* GE_AUTOLOOK=n: hold full stick-down (look up in GE's default
             * control style) from poll n - reproduces sky-overhead views in
             * automated runs. Negative n = stick-up instead. */
            static long lookafter = -12345;
            if (lookafter == -12345)
            {
                const char *e = getenv("GE_AUTOLOOK");
                lookafter = (e != NULL) ? atol(e) : 0;
            }
            if (lookafter > 0 && polls >= (u32) lookafter)
            {
                pad->stick_y = -80;
            }
            else if (lookafter < 0 && polls >= (u32) (-lookafter))
            {
                pad->stick_y = 80;
            }
        }
        {
            /* GE_XHAIRAT=poll:value - set crosshair_color ONCE at that poll,
             * live, no ini write (GE_CONCMD fires before the sprite is loaded). */
            static long xpoll = -1;
            static char xval[16];

            if (xpoll == -1)
            {
                const char *e = getenv("GE_XHAIRAT");

                xpoll = 0;
                if (e != NULL && sscanf(e, "%ld:%15s", &xpoll, xval) != 2)
                {
                    xpoll = 0;
                }
            }
            if (xpoll > 0 && polls == (u32) xpoll)
            {
                portConLogf("ge: xhairat: crosshair_color=%s at poll %ld\n", xval, xpoll);
                videoSetDisplayOption("crosshair_color", xval);
            }
        }
        {
            /* GE_AUTOSTICK=x,y,after,until: hold stick (x,y) for polls
             * [after, until] - drives menus/cursor synthetically at the
             * exact point keyboard analog lands, for automated repros of
             * stick-value handling (menu-reversal hunt). */
            static long asx, asy, asafter = -1, asuntil;
            if (asafter == -1)
            {
                const char *e = getenv("GE_AUTOSTICK");
                asafter = 0;
                if (e != NULL)
                {
                    if (sscanf(e, "%ld,%ld,%ld,%ld", &asx, &asy, &asafter, &asuntil) != 4)
                    {
                        asafter = 0;
                    }
                }
            }
            if (asafter > 0 && polls >= (u32) asafter && polls <= (u32) asuntil)
            {
                pad->stick_x = (s8) asx;
                pad->stick_y = (s8) asy;
            }
        }
        {
            /* GE_AUTOBTN=mask,after,until[,pulse]: OR a button mask (strtol
             * base 0, so 0x10 = R trigger) into the pad for polls
             * [after, until] - the button-side companion to GE_AUTOSTICK
             * (built for the F6.3 lean-snap repro). pulse=1 taps the mask
             * (8 polls on / 8 off) for edge-triggered actions like B
             * skipping intro cameras. GE_AUTOBTN2 = an independent second
             * phase with the same syntax. */
            static long abmask[2], abafter[2] = {-1, -1}, abuntil[2], abpulse[2];
            int abi;
            for (abi = 0; abi < 2; abi++)
            {
                if (abafter[abi] == -1)
                {
                    const char *e = getenv(abi ? "GE_AUTOBTN2" : "GE_AUTOBTN");
                    abafter[abi] = 0;
                    if (e != NULL)
                    {
                        char *end;
                        abmask[abi] = strtol(e, &end, 0);
                        if (sscanf(end, ",%ld,%ld,%ld", &abafter[abi], &abuntil[abi], &abpulse[abi]) < 2)
                        {
                            abafter[abi] = 0;
                        }
                    }
                }
                if (abafter[abi] > 0 && polls >= (u32) abafter[abi] && polls <= (u32) abuntil[abi]
                    && (!abpulse[abi] || (polls % 16) < 8))
                {
                    buttons |= (u16) abmask[abi];
                }
            }
        }
    *buttonsp = buttons;
}

void videoGetPad(s32 slot, OSContPad *pad)
{
    /* GE_NOINPUT=1: automated capture runs must not pick up stray clicks
     * (they steer the attract into menus mid-capture). */
    static int noinput = -1;
    u16 buttons = 0;

    if (slot != 0)
    {
        videoGetPadKbm(slot, pad);   /* a split-screen player's own keyboard */
        return;
    }
    videoHarnessClassicSpam();
    if (noinput < 0)
    {
        noinput = getenv("GE_NOINPUT") != NULL;
    }

    if (s_VideoInitDone && noinput)
    {
        u8 pdown[PORT_BIND_MAX];
        SDL_memset(pdown, 0, sizeof(pdown));
        static int autowheel = -1;   /* harness only */

        if (portEnvSet("GE_AUTOWHEEL", &autowheel))
        {
            /* Wheel-flick test harness under GE_NOINPUT: run the wheel drain (synthetic
             * notches only - no SDL wheel events reach a headless run) and
             * scan just the WHEEL codes of the Port binds, so the flick
             * repro works while real keys/buttons stay ignored. */
            int i, k;
            int n = portJoyPortBindCount();
            if (n > PORT_BIND_MAX) n = PORT_BIND_MAX;
            videoWheelDrain();
            for (i = 0; i < n; i++)
            {
                for (k = 0; k < BIND_MAX_KEYS; k++)
                {
                    SDL_Scancode m = sPortBindings[i][k];
                    /* wheel codes only (mbuttons 0, keys never read for them) */
                    if (m >= BIND_MOUSE_BASE && videoCodeDown(m, NULL, 0))
                    {
                        pdown[i] = 1;
                        break;
                    }
                }
            }
        }
        portJoyPortPoll(pdown); /* nothing held; GE_JOYPORT_AUTO still fires */
    }
    static int fakemouse = -1;   /* harness only */

    if (s_VideoInitDone && noinput && portEnvSet("GE_FAKEMOUSE", &fakemouse))
    {
        /* GE_NOINPUT + GE_FAKEMOUSE: keep the synthetic mouse alive (it lives
         * in portInputMouseUpdate) while real keys/buttons stay ignored - a
         * headless run on a desktop where someone else is typing. */
        extern void portInputMouseUpdate(void);
        portInputMouseUpdate();
    }
    if (s_VideoInitDone && !noinput)
    {
        extern void portInputMouseUpdate(void);
        extern u32 portInputMouseButtons(void);
        extern const bool *portInputKbmKeys(s32 slot);   /* MULTIPLE KEYBOARDS: NULL = the merged state, as always */
        const bool *keys = portInputKbmKeys(0);
        u32 mbuttons;
        int stickx = 0;
        int sticky = 0;
        int slotN64 = 0; /* player 1's slot is N64-driven: analog_* stay off the stick */
        int i, k;
        const bool *rawKeys;         /* unblanked, for the mouse unlock bind */
        u32 rawMb;
        int kbmOnly;                 /* blanked by p1_hybrid=0 alone */

        if (keys == NULL)
        {
            keys = SDL_GetKeyboardState(NULL);
        }
        rawKeys = keys;
        portInputMouseUpdate(); /* capture/release + sample look delta */
        mbuttons = portInputMouseButtons();
        rawMb = mbuttons;
        { /* Watch/sheet rebinding (when armed) and its Delete unbind. While the
           * console is open the keyboard and mouse are the prompt's, so these
           * scanners only copy the real state into their previous-state
           * snapshots (also on the poll after close), and an armed capture
           * takes the first new press after. */
            static int sConWasOpen;
            static int sFocusWas = 1;
            const int conNow = portConIsOpen() != 0;
            const int focusNow = videoHasFocus();

            /* nor while the window is unfocused, and not on the first
             * poll back - the click that returns to the game is not a bind */
            if (conNow || sConWasOpen || !focusNow || !sFocusWas)
            {
                SDL_memcpy(s_BindCapPrev, keys, sizeof(s_BindCapPrev));
                s_BindCapPrevMouse = mbuttons;
                s_DelPrev = keys[SDL_SCANCODE_DELETE] != 0;
                if (!focusNow)
                {
                    s_BindCapPendingMod = SDL_SCANCODE_UNKNOWN; /* its release is the focus loss's */
                }
            }
            else
            {
                videoBindCaptureScan(keys, mbuttons); /* watch rebinding, when armed */
                videoDeleteScan(keys);                /* ...and its unbind key */
            }
            sConWasOpen = conNow;
            sFocusWas = focusNow;
        }
        kbmOnly = !portConIsOpen() && !s_BindCapArmed && !portBindCooldownActive()
                  && portInputP1KbmMuted() && portStageRunning() && portP1ControlsLive();
        if (portConIsOpen() || (portInputP1KbmMuted() && portStageRunning() && portP1ControlsLive())
            || s_BindCapArmed || portBindCooldownActive())
        {
            /* Armed, or just finished: the keyboard belongs to the capture.
             * videoBindCaptureScan has already seen the real keys, so the bind
             * still lands; everything else those keys would do is blocked (e.g.
             * WASD moving the watch highlight).
             *
             * Also zeroed with P1 hybrid off (a pad owns player 1 alone,
             * input_pc.c portInputP1KbmMuted; gated on controls being live so
             * the frontend keeps the keyboard) and while the console is open
             * (the sources are zeroed rather than skipping the block, so the
             * wheel still drains and portInputMouseUpdate, F1 and window focus
             * keep working). */
            /* WHAT IS DOWN NOW IS HELD OVER when the blank lifts - see below */
            SDL_memcpy(sHeldOverKeys, keys, sizeof(sHeldOverKeys));
            sHeldOverMouse = mbuttons;
            sHeldOverAny = 1;
            keys = sNoKeys;
            mbuttons = 0;
            s_LookDigitalX = 0;
            s_LookDigitalY = 0;
        }
        else if (s_TextActive)
        {   /* Typing on the on-screen keyboard (front.c portOskTick): keys are
             * text, reaching the name through SDL_EVENT_TEXT_INPUT and the pump's
             * Backspace/Return/Escape latch, never the binds (else WASD would
             * walk the grid and Return add a character). Keys only: the mouse
             * still clicks cells, and keys are held over like the arm above so
             * nothing still down when typing stops lands as a press. */
            SDL_memcpy(sHeldOverKeys, keys, sizeof(sHeldOverKeys));
            sHeldOverAny = 1;
            keys = sNoKeys;
            sHeldOverMouse &= mbuttons;
            mbuttons &= ~sHeldOverMouse;
        }
        else if (sHeldOverAny)
        {   /* A blank must not end in a press: the blank above zeroes keyboard
             * and mouse (bind-capture blackout, console, p1_hybrid off), so a
             * button still down when it lifted looked like a fresh press and
             * confirmed menus under it. Whatever was down during the blank
             * stays blanked until really released (the pad's s_PadCapHold rule,
             * input_pc.c). */
            int any = 0;

            for (i = 0; i < SDL_SCANCODE_COUNT; i++)
            {
                if (sHeldOverKeys[i])
                {
                    if (keys[i]) any = 1;
                    else sHeldOverKeys[i] = 0;
                }
            }
            sHeldOverMouse &= mbuttons;
            if (sHeldOverMouse != 0) any = 1;
            if (any)
            {
                for (i = 0; i < SDL_SCANCODE_COUNT; i++)
                {
                    sFiltKeys[i] = (keys[i] && !sHeldOverKeys[i]);
                }
                keys = sFiltKeys;
                mbuttons &= ~sHeldOverMouse;
            }
            else
            {
                sHeldOverAny = 0;
            }
        }
        if (keys[SDL_SCANCODE_F1] && !portVideoMouseUnlockBound())
        {   /* mouse_unlock EMPTY: F1 is the fixed grab toggle again
             * (input_pc.c inputFixedKeyDown), so a bind elsewhere must not
             * fire alongside it. Bound, F1 is an ordinary key and stays. */
            if (keys != sFiltKeys)
            {
                SDL_memcpy(sFiltKeys, keys, sizeof(sFiltKeys));
            }
            sFiltKeys[SDL_SCANCODE_F1] = 0;
            keys = sFiltKeys;
        }
        { /* `moved` is per poll and several polls can run between one tick and the next mouse
           * report, so latch it until the watch layer reads it (else the
           * crosshair shows only after a click). */
            extern void portInputMouseWindowPos(s32 *x, s32 *y, s32 *moved);
            s32 mv;
            portInputMouseWindowPos(NULL, NULL, &mv);
            if (mv) sMouseMovedLatch = 1;
        }

        videoWheelDrain(); /* one EDGE per notch (helper above) */
        if (portConIsOpen() || (portInputP1KbmMuted() && portStageRunning() && portP1ControlsLive()))
        {
            /* the notch is drained (never banked) but nothing sees it: the
             * wheel levels are what videoCodeDown reads for the WHEEL bind
             * codes, which keys/mbuttons cannot mask. p1_hybrid=0 with a pad
             * as player 1 mutes it in play like the keys */
            sWheelUpNow = 0;
            sWheelDownNow = 0;
        }
        videoBindCaptureWheel();              /* watch rebinding: the wheel, when armed */
        if (s_BindCapArmed || portBindCooldownActive())
        {   /* the blackout covers the wheel too - the rest of a flick
             * after a wheel capture must not fire the bind just made */
            sWheelUpNow = 0;
            sWheelDownNow = 0;
        }
        if (sWheelUpNow) sWheelLatch++;       /* portMouseWheelSteps */
        if (sWheelDownNow) sWheelLatch--;
        { /* raw left button edge/level -> portMouseClick* */
            int down = (mbuttons & SDL_BUTTON_LMASK) != 0;
            if (down && !sMouseClickPrev) sMouseClickLatched = 1;
            sMouseClickPrev = down;
            sMouseClickHeld = down;
        }

        { /* Port suite (joy_port.c): one "down" per action, then its poll */
            u8 pdown[PORT_BIND_MAX];
            int n = portJoyPortBindCount();
            if (n > PORT_BIND_MAX) n = PORT_BIND_MAX;
            SDL_memset(pdown, 0, sizeof(pdown));
            for (i = 0; i < n; i++)
            {
                for (k = 0; k < BIND_MAX_KEYS; k++)
                {
                    if (videoCodeDown(sPortBindings[i][k], keys, mbuttons))
                    {
                        pdown[i] = 1;
                        break;
                    }
                }
            }
            {   /* Mouse unlock: a press edge straight off the key (not
                 * joy_port's per-player latch) so it toggles the grab on every
                 * menu, via portVideoMouseUnlockPressed (joy_port.c
                 * PORTACT_MOUSE_UNLOCK). */
                extern s32 portJoyPortActMouseUnlock(void);
                const int mu = (int) portJoyPortActMouseUnlock();
                int down = (mu >= 0 && mu < n) ? pdown[mu] : 0;

                if (kbmOnly && mu >= 0 && mu < n)
                {   /* p1_hybrid=0 blanks the keyboard for the whole of
                     * play, but the pointer stays grabbed - the key that frees
                     * it must still work, so read it off the real state */
                    for (k = 0; k < BIND_MAX_KEYS && !down; k++)
                    {
                        down = videoCodeDown(sPortBindings[mu][k], rawKeys, rawMb) != 0;
                    }
                }

                if (down && !sMouseUnlockPrev)
                {
                    sMouseUnlockLatched = 1;
                }
                sMouseUnlockPrev = down;
                if (mu >= 0 && mu < n)
                {
                    pdown[mu] = 0;   /* nothing in joy_port consumes it: do not leave a press latched there */
                }
            }
            if (kbmOnly)
            {   /* CHAT (joy_port.c PORTACT_CHAT, netchat.c): p1_hybrid=0 blanks
                 * the keyboard for the whole of play, but a pad player still
                 * types chat on it - the key is read off the real state, as
                 * mouse_unlock's above */
                extern s32 portJoyPortActChat(void);
                const int ch = (int) portJoyPortActChat();

                for (k = 0; ch >= 0 && ch < n && k < BIND_MAX_KEYS && !pdown[ch]; k++)
                {
                    pdown[ch] = videoCodeDown(sPortBindings[ch][k], rawKeys, rawMb) != 0;
                }
            }
            {   /* CLASSIC MODE TOGGLE: the same straight-off-the-key edge
                 * (joy_port.c PORTACT_CLASSIC_TOGGLE); keys are already blank
                 * here with the console open or during a bind capture */
                extern s32 portJoyPortActClassicToggle(void);
                const int ct = (int) portJoyPortActClassicToggle();
                const int down = (ct >= 0 && ct < n) ? pdown[ct] : 0;

                if (down && !sClassicTogglePrev && portStageRunning())
                {   /* in a stage only: a press on a menu must not wait in the
                     * latch and flip it at the next mission start */
                    sClassicToggleLatched = 1;
                }
                sClassicTogglePrev = down;
                if (ct >= 0 && ct < n)
                {
                    pdown[ct] = 0;
                }
            }
            portJoyPortPoll(pdown);
        }

        { /* mouse-originated aim edge -> portMouseAimPressed() */
            int now = 0;
            for (k = 0; k < BIND_MAX_KEYS; k++)
            {
                if (sBindings[BIND_R][k] >= BIND_MOUSE_BASE
                    && videoCodeDown(sBindings[BIND_R][k], keys, mbuttons))
                {
                    now = 1;
                    break;
                }
            }
            if (now && !sMouseAimPrev) sMouseAimLatched = 1;
            sMouseAimPrev = now;
        }

        { /* spec section 6: is this poll's START held by Return ALONE? Another
           * key on the start bind still toggles the watch (a deliberate
           * rebind); keys is the blanked table while the console is open. */
            int viaret = 0;
            int viaother = 0;
            for (k = 0; k < BIND_MAX_KEYS; k++)
            {
                if (videoCodeDown(sBindings[BIND_START][k], keys, mbuttons))
                {
                    if (sBindings[BIND_START][k] == SDL_SCANCODE_RETURN) viaret = 1;
                    else viaother = 1;
                }
            }
            if (viaret && !viaother)
            {
                sReturnStartPolled = 1;
            }
        }

        sMouseBindMask = 0;
        /* The keyboard shares player 1's slot, and the game judges that slot by
         * the pad's input mode. With pad1_inputmode=n64 the port block that
         * cancels WASD's C-button half never runs, so in n64 mode the analog_*
         * binds stay off the stick. */
        {
            extern s32 portInputPadIsN64(s32 slot);
            slotN64 = portInputPadIsN64(0);
        }
        for (i = 0; i < BIND_COUNT; i++)
        {
            int down = 0;
            int viamouse = 0;
            for (k = 0; k < BIND_MAX_KEYS; k++)
            {
                if (videoCodeDown(sBindings[i][k], keys, mbuttons))
                {
                    down = 1;
                    if (sBindings[i][k] >= BIND_MOUSE_BASE)
                    {
                        viamouse = 1;
                    }
                    break;
                }
            }
            if (!down)
            {
                continue;
            }
            { /* watch (pause) menu up: a MOUSE-driven L / R (aim = right
               * click) must not flip pages or the abort choice - the mouse
               * layer owns those; the watch_prev/watch_next Port binds carry
               * the trigger role (joy_port.c). Keyboard/pad L / R untouched. */
                extern s32 g_portWatchMouseOpen;
                if (viamouse && g_portWatchMouseOpen && (i == BIND_L || i == BIND_R))
                {
                    continue;
                }
            }
            if (sBindInfo[i].mask != 0)
            {
                if (slotN64 && i >= BIND_C_UP && i <= BIND_C_RIGHT && videoKeyIsMoveKey(sBindings[i][k]))
                {   /* G081: a raphnet (or pad1_inputmode=n64) as player 1 made W
                     * also C-up, which tilts the view on 1.1 / 1.3; the key walks
                     * instead (bondview2.c reads it through portVideoKbdDigitalMove) */
                    continue;
                }
                buttons |= sBindInfo[i].mask;
                if (viamouse)
                {
                    sMouseBindMask |= sBindInfo[i].mask;
                }
            }
            else
            {
                switch (i)
                {
                case BIND_ANALOG_UP:    sticky += 85; break;
                case BIND_ANALOG_DOWN:  sticky -= 85; break;
                case BIND_ANALOG_LEFT:  stickx -= 85; break;
                /* Left and right held together: left wins, as Rare's C-left /
                 * C-right steps do on 1.2. LEFT is read first (bind order). */
                case BIND_ANALOG_RIGHT: if (stickx >= 0) { stickx += 85; } break;
                }
            }
        }
        /* the same keys as DIGITAL steps for the port drive block
         * (portVideoKbdDigitalMove): stickx / sticky only ever hold the
         * analog_* keys' +-85, so their signs are the key state */
        s_KbdDigX = (stickx > 0) - (stickx < 0);
        s_KbdDigY = (sticky > 0) - (sticky < 0);
        if (slotN64 && portStageRunning() && portP1ControlsLive())
        {   /* an N64 slot reads the stick by Rare's styles (turn / look on
             * 1.2 / 1.4): the Move keys reach the game only as steps.
             * Only in live play: in the menus, the watch and the MP pause menu
             * the Move keys are the menu's directions (A / D pick left / right
             * on the abort confirm), which those screens read from the stick. */
            stickx = 0;
            sticky = 0;
        }
        pad->stick_x = (s8) stickx;
        pad->stick_y = (s8) sticky;
        s_KbdStickDown = (stickx != 0 || sticky != 0);   /* portVideoKbdStickDown */

        {   /* the LOOK keys are not N64 controls and must not touch the pad -
             * bondviewProcessInput reads them through portVideoLookDigital */
            s32 lx = 0;
            s32 ly = 0;
            s32 b;

            for (b = BIND_LOOK_UP; b <= BIND_LOOK_RIGHT; b++)
            {
                for (k = 0; k < BIND_MAX_KEYS; k++)
                {
                    if (videoCodeDown(sBindings[b][k], keys, mbuttons))
                    {
                        if (b == BIND_LOOK_UP)         ly += 85;
                        else if (b == BIND_LOOK_DOWN)  ly -= 85;
                        else if (b == BIND_LOOK_LEFT)  lx -= 85;
                        else                           lx += 85;
                        break;
                    }
                }
            }
            s_LookDigitalX = lx;
            s_LookDigitalY = ly;
        }

        { /* GE_DUMP_BOND: 1Hz input probe - names the dead link when keys
           * fail on a platform (raw scancode states vs mapped buttons). */
            static int dump = -1;
            static u32 probepolls;
            if (dump < 0) dump = getenv("GE_DUMP_BOND") != NULL;
            probepolls++;
            if (dump && (probepolls % 60) == 0)
            {
                fprintf(stderr, "in: btn=%04x sx=%d sy=%d raw q=%d e=%d spc=%d ret=%d up=%d mouse=%d\n",
                        buttons, stickx, sticky,
                        keys[SDL_SCANCODE_Q], keys[SDL_SCANCODE_E], keys[SDL_SCANCODE_SPACE],
                        keys[SDL_SCANCODE_RETURN], keys[SDL_SCANCODE_UP],
                        (int)(SDL_GetMouseState(NULL, NULL) & SDL_BUTTON_LMASK));
                fflush(stderr);
            }
        }
    }

    videoHarnessDrive(pad, &buttons);
    pad->button = buttons;
}

#endif /* GE_VIDEO */
