/**
 * input_kbm.c - the fixed PC keys, multiple keyboards and mice (split screen), the SDL event watch.
 * Split out of input_pc.c; the shared state and helpers are in input_internal.h.
 */
#include "input_internal.h"

static int inputKbdOwnerSlot(SDL_KeyboardID id);
static void inputWheelEvent(const SDL_Event *event);
static void inputKeyEventRun(const SDL_Event *event);

/* ---- fixed PC keys (docs/port/menu-overhaul-spec.md 6) ------------------- */

/* Fixed PC keys: not remappable and never in the bind tables. Handled on the EVENT side because
 * they are edge-triggered (a held key polled at pad rate would fire many times).
 *
 *   Esc  in play: open the watch; watch up: close it; frontend: back (B). Read once per tick
 *        via portEscPressed() by src/game/front.c (menu_init) and src/game/bondview2.c.
 *   F1   mouse grab on/off - only the DEFAULT of [controls] mouse_unlock: wired here only while
 *        that bind is empty, or while the console / on-screen keyboard is typing
 *        (see inputFixedKeyDown).
 *   `    console open/close (port/src/port_console.c).
 */

static volatile s32 sEscLatched;
static volatile s32 sEscLatchedSlot[INPUT_MAX_PADS];   /* MULTIPLE KEYBOARDS: an Escape on a player 2-4 keyboard: SDL_GetTicks|1, 0 = none */
#define ESC_SLOT_LATCH_MS 250   /* only a running MP stage reads the latch: a press anywhere else expires, like joy_port's */
static volatile s32 sGrabToggleLatched;
/* The console key types a character too (see inputFixedKeyDown). Only
 * inputEventWatch touches these, on the one thread that pumps SDL events. */
static s32 sConSwallowAny;         /* 1 = no other key since the grave press: the next text is its own */
static SDL_Keycode sConSwallowKey; /* that key's unshifted ASCII char on this layout, 0 = off */

/** TRUE once per Escape press; consumed by the reader. */
s32 portEscPressed(void)
{
    s32 r = sEscLatched;
    sEscLatched = 0;
    return r;
}

/** bondview2.c: TRUE once per Escape press on the keyboard slot (1-3) owns. */
s32 portEscPressedSlot(s32 slot)
{
    s32 r;

    if (slot <= 0 || slot >= INPUT_MAX_PADS)
    {
        return 0;
    }
    r = sEscLatchedSlot[slot];
    sEscLatchedSlot[slot] = 0;
    return r != 0 && (Uint32) SDL_GetTicks() - (Uint32) r < ESC_SLOT_LATCH_MS;
}

s32 inputGrabTogglePressed(void)
{
    /* the player's own key ([controls] mouse_unlock, default F1 - video.c), OR
     * the hard-wired F1 that only exists while that bind is empty, the
     * console is open or the on-screen keyboard is typing */
    extern s32 portVideoMouseUnlockPressed(void);
    s32 r = sGrabToggleLatched;

    sGrabToggleLatched = 0;
    if (portVideoMouseUnlockPressed())
    {
        r = 1;
    }
    return r;
}

/** Console open/close, including the SDL text-input session it needs. */
/* [input] console_key: the key that opens the console, by SDL key name (default
 * Grave). Macs and some layouts have no grave key (Murk 2026-11-01). Like
 * Grave before it, it is a fixed key: it can't also be bound. */
SDL_Scancode s_ConsoleKeySc = SDL_SCANCODE_GRAVE;

s32 portInputConsoleScancode(void)
{
    return (s32) s_ConsoleKeySc;
}

static void inputConsoleToggle(void)
{
    extern void portTextSdlAllWindows(s32 on);   /* video.c: text input is per window in SDL3 */

    portConToggle();
    portTextSdlAllWindows(portConIsOpen() ? 1 : 0);
}

/** 1 = the event was a fixed key and must not travel any further. */
static int inputFixedKeyDown(const SDL_KeyboardEvent *key)
{
    const SDL_Scancode sc = key->scancode;
    const int repeat = key->repeat ? 1 : 0;
    const int owner = inputKbdOwnerSlot(key->which);

    if (owner > 0)
    {   /* MULTIPLE KEYBOARDS: a player 2-4 keyboard has no console, no grab
         * key; its Escape is that player's START / B (bondview2.c) */
        if (sc == SDL_SCANCODE_ESCAPE && !repeat && !portConIsOpen() && !portInputAssignActive())
        {
            sEscLatchedSlot[owner] = (s32) ((Uint32) SDL_GetTicks() | 1u);
        }
        return sc == SDL_SCANCODE_ESCAPE;
    }
    if (sc == s_ConsoleKeySc)
    {
        {   /* Where this key types a digit or letter (Hungarian layout) it
             * only opens the console, so it can still be typed, and Escape
             * closes it. It never opens over the on-screen keyboard. */
            extern s32 portTextInputActive(void);   /* video.c */
            const SDL_Keycode gk = SDL_GetKeyFromScancode(s_ConsoleKeySc, SDL_KMOD_NONE, false);
            const int typesChar = (gk >= '0' && gk <= '9') || (gk >= 'a' && gk <= 'z');

            if (typesChar && portConIsOpen())
            {
                sConSwallowAny = 0;
                sConSwallowKey = 0;
                return 1;
            }
            if (typesChar && portTextInputActive())
            {
                sConSwallowAny = 0;
                return 0;
            }
        }
        /* Grave key only: the ISO key left of Z is an ordinary bindable key on
         * those layouts, so stealing it would break binds. A layout with no
         * grave key has no console; that is the lesser harm. */
        if (!repeat)
        {
            inputConsoleToggle();
        }
        /* Its character follows as the next SDL_EVENT_TEXT_INPUT ('`' US, '\' Italian,
         * '^' German, dead keys with the key after it), so swallow this key's
         * own text rather than a US character; repeats re-arm. */
        if (portConIsOpen())
        {
            const SDL_Keycode k = SDL_GetKeyFromScancode(s_ConsoleKeySc, SDL_KMOD_NONE, false);
            sConSwallowAny = 1;
            sConSwallowKey = (k > 0x20 && k < 0x7f) ? k : 0; /* non-ASCII: portConTextChar drops it anyway */
        }
        return 1;
    }
    sConSwallowAny = 0; /* another key went down: the next text is that key's */

    if (portConIsOpen())
    {
        switch (sc)
        {
        case SDL_SCANCODE_ESCAPE:    inputConsoleToggle();                return 1;
        case SDL_SCANCODE_RETURN:
        case SDL_SCANCODE_KP_ENTER:  portConKey(PORTCON_KEY_ENTER);       return 1;
        case SDL_SCANCODE_BACKSPACE: portConKey(PORTCON_KEY_BACKSPACE);   return 1;
        case SDL_SCANCODE_PAGEUP:    portConKey(PORTCON_KEY_PAGEUP);      return 1;
        case SDL_SCANCODE_PAGEDOWN:  portConKey(PORTCON_KEY_PAGEDOWN);    return 1;
        case SDL_SCANCODE_HOME:      portConKey(PORTCON_KEY_HOME);        return 1;
        case SDL_SCANCODE_END:       portConKey(PORTCON_KEY_END);         return 1;
        case SDL_SCANCODE_UP:        portConKey(PORTCON_KEY_UP);          return 1;
        case SDL_SCANCODE_DOWN:      portConKey(PORTCON_KEY_DOWN);        return 1;
        case SDL_SCANCODE_F1:
            /* F1 frees / re-grabs the pointer with the console up whatever
             * [controls] mouse_unlock holds, because that bind's keys are
             * blanked with the keyboard while typing and F1 types nothing */
            if (!repeat)
            {
                sGrabToggleLatched = 1;
            }
            return 1;
        default: break;
        }
        return 1; /* console open: the keyboard is the prompt's, not the game's */
    }

    if (sc == SDL_SCANCODE_F1)
    {
        /* F1 is only the default mouse-unlock key: while [controls]
         * mouse_unlock holds a key, F1 is an ordinary bindable key. With that
         * bind empty F1 stays wired, so there is always a way to free the
         * pointer. */
        extern s32 portVideoMouseUnlockBound(void);
        extern s32 portTextInputActive(void);   /* video.c: the on-screen keyboard is typing */

        /* ...EXCEPT while the on-screen keyboard types: videoGetPad blanks the
         * keys then, this bind's with them, so F1 is the fixed toggle again -
         * the console-open rule above (F1 types nothing) */
        if (portVideoMouseUnlockBound() && !portTextInputActive())
        {
            return 0;
        }
        if (!repeat)
        {
            sGrabToggleLatched = 1;
        }
        return 1;
    }
    if (sc == SDL_SCANCODE_ESCAPE)
    {
        if (!repeat)
        {
            sEscLatched = 1;
        }
        return 1;
    }
    return 0;
}

/* ---- MULTIPLE KEYBOARDS AND MICE (split screen) ---------------------------
 *
 * docs/port/sdl3-x64-migration.md 3.2. SDL3 stamps every key, motion and
 * button event with its device (key.which / motion.which) and lists the
 * devices (SDL_GetKeyboards / SDL_GetMice); the polled SDL_GetKeyboardState /
 * SDL_GetRelativeMouseState stay the MERGED state of all of them. So:
 *
 *  - Player 1 (slot 0) keeps reading the merged state, exactly as before,
 *    while no other slot owns a keyboard or a mouse: a laptop or a Wayland
 *    user (one seat, one keyboard, one pointer) loses nothing. Once another
 *    slot owns a device, slot 0 reads the OR of the UNOWNED keyboards and the
 *    sum of the UNOWNED mice, built here from the events.
 *  - Slots 1-3 own a keyboard (and a mouse) through the Input Device row's
 *    press-to-assign (portInputAssignTick): the key names its keyboard, and
 *    the next mouse that moves is that slot's mouse. Each keyboard's keys are
 *    kept in a per-device bool array on the event-pump thread; each mouse's
 *    relative motion is banked per device and read per poll, with the
 *    "drop the pre-lock jump" and "overwrite, not accumulate" rules of the
 *    merged path applied per device.
 *  - Relative mode stays one process-wide capture (one OS cursor): the lock
 *    predicate is ORed over the slots that own a mouse, and the menu's
 *    virtual cursor stays on slot 0's (merged) mouse.
 *  - Persisted by NAME in Data/Devices/kbm<N>.gedevice (N = slot + 1, so
 *    kbm2 is player 2); SDL3 gives names, not GUIDs, and ids are per
 *    session, so a boot re-matches by name and falls back to list order
 *    (two identical keyboards get list order). The same record's [binds]
 *    section overrides the keyboard's [controls] binds for that slot
 *    (video.c portVideoKbmSlotBindsLoad).
 *  - Platform truth: Windows is per device (the mouse through raw input,
 *    the keyboard only with SDL_HINT_WINDOWS_RAW_KEYBOARD=1, set here while a
 *    second keyboard is assigned or being assigned - the hint may be set at
 *    any time, SDL_hints.h); Linux X11 is per device for MICE only (SDL 3.2
 *    selects XInput2 key events only under USE_XINPUT2_KEYBOARD, which its
 *    build never defines, so every key carries keyboard id 0); Wayland
 *    (gamescope on the Deck included) merges everything into one seat. A
 *    platform whose keys carry no id never splits keyboards (s_KbdStamped):
 *    a saved record is kept but idle, and slot 0 stays the merged state.
 */
#define KBM_MAX_DEVS 32   /* Windows lists every raw-input collection, X11 every slave */
#define KBM_NAME_MAX 256   /* Windows builds a name from the HID strings: a long one must still match */

static SDL_KeyboardID s_KbdIds[KBM_MAX_DEVS];
int            s_KbdCount;
static int            s_KbmOverflow;   /* SDL listed more than KBM_MAX_DEVS: no split, every device is player 1's */
int            s_KbdStamped;    /* a key event carried its keyboard id: this platform tells keyboards apart */
static bool           s_KbdKeys[KBM_MAX_DEVS][SDL_SCANCODE_COUNT];   /* event-built, pump thread */
static int            s_KbdSeen[KBM_MAX_DEVS];     /* the keyboard has produced a key event */
static SDL_MouseID    s_MouseIds[KBM_MAX_DEVS];
int            s_MouseCount;
static float          s_MouseDevAccX[KBM_MAX_DEVS], s_MouseDevAccY[KBM_MAX_DEVS]; /* motion since the last poll */
static u32            s_MouseDevButtons[KBM_MAX_DEVS];
static SDL_SpinLock   s_KbmLock;   /* the arrays above: pump thread writes, sim thread reads */

/* per slot (slot 0 never owns: it is the merged state) */
static SDL_KeyboardID s_SlotKbd[INPUT_MAX_PADS];
static SDL_MouseID    s_SlotMouse[INPUT_MAX_PADS];
static char           s_SlotKbdName[INPUT_MAX_PADS][KBM_NAME_MAX];   /* the record's match terms */
static char           s_SlotMouseName[INPUT_MAX_PADS][KBM_NAME_MAX];
static int            s_SlotKbdIndex[INPUT_MAX_PADS] = { -1, -1, -1, -1 };   /* list order at the assign, the fallback */
static int            s_SlotMouseIndex[INPUT_MAX_PADS] = { -1, -1, -1, -1 };
int            s_SlotWantMouse[INPUT_MAX_PADS];   /* 1 = the next mouse that moves is this slot's */
static int            s_SlotMouseAccDX[INPUT_MAX_PADS], s_SlotMouseAccDY[INPUT_MAX_PADS]; /* polls since the last tick */
int            s_SlotMouseDX[INPUT_MAX_PADS], s_SlotMouseDY[INPUT_MAX_PADS];       /* this sim tick */
static float          s_SlotMouseFracX[INPUT_MAX_PADS], s_SlotMouseFracY[INPUT_MAX_PADS]; /* sub-count remainder */
static bool           s_SlotKeysSnap[INPUT_MAX_PADS][SDL_SCANCODE_COUNT];   /* the poll's copy, per slot */
/* the picker's latches: the last fresh key-down, which keyboard; the keyboard
 * of the last key event of any kind; the first key-up since the arm (player
 * 1 letting go of the key that armed the row); the mouse that moved (pump
 * thread sets, the sim-side tick takes) */
SDL_AtomicInt  s_KbmPressKbd;
SDL_AtomicInt  s_KbmLastKbd;
SDL_AtomicInt  s_KbmReleaseKbd;
SDL_AtomicInt  s_KbmArmMs;       /* SDL_GetTicks at the arm: the release counts in its first second */
SDL_AtomicInt  s_KbmMovedMouse;
SDL_AtomicInt  s_KbmWantClick;   /* 1 = the wait takes a button press, not motion (no keyboard id to pick by) */

/* SDL_KeyboardID and SDL_MouseID are both Uint32, so the keyboard and the
 * mouse tables go through the same two lookups. */
static int inputIdIndex(const Uint32 *ids, int count, Uint32 id)
{
    int i;

    for (i = 0; id != 0 && i < count; i++)
    {
        if (ids[i] == id)
        {
            return i;
        }
    }
    return -1;
}

static int inputIdOwnedElsewhere(const Uint32 *slots, Uint32 id, int self)
{
    int s;

    for (s = 1; s < INPUT_MAX_PADS; s++)
    {
        if (s != self && id != 0 && slots[s] == id)
        {
            return 1;
        }
    }
    return 0;
}

int inputKbdIndex(SDL_KeyboardID id)
{
    return inputIdIndex(s_KbdIds, s_KbdCount, id);
}

int inputMouseIndex(SDL_MouseID id)
{
    return inputIdIndex(s_MouseIds, s_MouseCount, id);
}

/* 1 = some slot other than `self` owns keyboard `id` */
static int inputKbdOwnedElsewhere(SDL_KeyboardID id, int self)
{
    return inputIdOwnedElsewhere(s_SlotKbd, id, self);
}

static int inputMouseOwnedElsewhere(SDL_MouseID id, int self)
{
    return inputIdOwnedElsewhere(s_SlotMouse, id, self);
}

/* the slot (1-3) that owns keyboard `id`, 0 = none (or no id) */
static int inputKbdOwnerSlot(SDL_KeyboardID id)
{
    int s;

    for (s = 1; s < INPUT_MAX_PADS; s++)
    {
        if (id != 0 && s_SlotKbd[s] == id)
        {
            return s;
        }
    }
    return 0;
}

/* 1 = a slot other than 0 owns a keyboard that is present (Windows then
 * wants raw keyboard input, whether or not a key has been stamped yet) */
static int inputKbmKbdOwned(void)
{
    int s;

    for (s = 1; s < INPUT_MAX_PADS; s++)
    {
        if (inputKbdIndex(s_SlotKbd[s]) >= 0)
        {
            return 1;
        }
    }
    return 0;
}

/* 1 = a slot other than 0 owns a keyboard / a mouse that is present, and the
 * events can tell the devices apart: slot 0 must then read the unowned
 * devices from the events, not the merged state. A platform whose keys carry
 * no keyboard id (X11, Wayland) or a list past the cap never splits keys. */
static int inputKbmKbdSplit(void)
{
    return s_KbdStamped && !s_KbmOverflow && inputKbmKbdOwned();
}

int inputKbmMouseSplit(void)
{
    int s;

    if (s_KbmOverflow)
    {
        return 0;
    }
    for (s = 1; s < INPUT_MAX_PADS; s++)
    {
        if (inputMouseIndex(s_SlotMouse[s]) >= 0)
        {
            return 1;
        }
    }
    return 0;
}

#ifdef _WIN32
/* Windows reports every keyboard as one unless raw keyboard input is on; on
 * while a second keyboard is assigned, or while the picker could assign one.
 * SDL_hints.h: the hint "can be set anytime" (a hint callback flips the raw
 * input registration), so it is not needed before SDL_Init. Decided
 * wherever the state changes (the event watch included), APPLIED only from
 * the poll (portInputPollTick): the hint callback waits up to 3 s for SDL's
 * raw-input thread, which is itself waiting for the watch lock the watch
 * holds, so setting it from the watch stalls the game. */
static SDL_AtomicInt s_KbmRawWant;

void inputKbmRawKeyboardHint(int picking)
{
    SDL_SetAtomicInt(&s_KbmRawWant, picking || inputKbmKbdOwned());
}

void inputKbmRawKeyboardApply(void)
{
    static int on = -1;
    const int want = SDL_GetAtomicInt(&s_KbmRawWant);

    if (want != on)
    {
        on = want;
        SDL_SetHint(SDL_HINT_WINDOWS_RAW_KEYBOARD, want ? "1" : "0");
        portConLogf("ge: input: raw keyboard input %s (per-keyboard events)\n", want ? "on" : "off");
    }
}
#endif

/* the lists as SDL sees them now; arrays of devices that stayed are kept */
static void inputKbmRescan(void)
{
    SDL_KeyboardID *kb;
    SDL_MouseID *mi;
    SDL_KeyboardID newK[KBM_MAX_DEVS];
    SDL_MouseID newM[KBM_MAX_DEVS];
    static bool keys[KBM_MAX_DEVS][SDL_SCANCODE_COUNT];   /* pump thread only; too big for its stack */
    int seen[KBM_MAX_DEVS];
    float ax[KBM_MAX_DEVS], ay[KBM_MAX_DEVS];
    u32 mb[KBM_MAX_DEVS];
    int n = 0, i, j;
    int nk = 0, nm = 0;
    int over = 0;

    kb = SDL_GetKeyboards(&n);
    for (i = 0; kb != NULL && i < n; i++)
    {
        if (nk < KBM_MAX_DEVS) newK[nk++] = kb[i];
        else                   over = 1;
    }
    SDL_free(kb);
    mi = SDL_GetMice(&n);
    for (i = 0; mi != NULL && i < n; i++)
    {
        if (nm < KBM_MAX_DEVS) newM[nm++] = mi[i];
        else                   over = 1;
    }
    SDL_free(mi);
    if (over && !s_KbmOverflow)
    {
        portConLogf("ge: input: more than %d keyboards or mice listed - split-screen keyboards and mice are off, "
                    "every device is player 1's\n", KBM_MAX_DEVS);
    }

    SDL_LockSpinlock(&s_KbmLock);
    s_KbmOverflow = over;
    for (i = 0; i < nk; i++)
    {
        j = inputKbdIndex(newK[i]);
        if (j >= 0) SDL_memcpy(keys[i], s_KbdKeys[j], sizeof(keys[i]));
        else        SDL_memset(keys[i], 0, sizeof(keys[i]));
        seen[i] = (j >= 0) ? s_KbdSeen[j] : 0;
    }
    for (i = 0; i < nm; i++)
    {
        j = inputMouseIndex(newM[i]);
        ax[i] = (j >= 0) ? s_MouseDevAccX[j] : 0.0f;
        ay[i] = (j >= 0) ? s_MouseDevAccY[j] : 0.0f;
        mb[i] = (j >= 0) ? s_MouseDevButtons[j] : 0;
    }
    s_KbdCount = nk;
    s_MouseCount = nm;
    for (i = 0; i < nk; i++)
    {
        s_KbdIds[i] = newK[i];
        SDL_memcpy(s_KbdKeys[i], keys[i], sizeof(keys[i]));
        s_KbdSeen[i] = seen[i];
    }
    for (i = 0; i < nm; i++)
    {
        s_MouseIds[i] = newM[i];
        s_MouseDevAccX[i] = ax[i];
        s_MouseDevAccY[i] = ay[i];
        s_MouseDevButtons[i] = mb[i];
    }
    SDL_UnlockSpinlock(&s_KbmLock);
}

const char *inputKbdName(SDL_KeyboardID id)
{
    const char *n = (id != 0) ? SDL_GetKeyboardNameForID(id) : NULL;
    return (n != NULL) ? n : "";
}

static const char *inputMouseName(SDL_MouseID id)
{
    const char *n = (id != 0) ? SDL_GetMouseNameForID(id) : NULL;
    return (n != NULL) ? n : "";
}

/* Data/Devices/kbm<N>.gedevice (N = slot + 1; kbm.gedevice is player 1's) */
static const char *inputKbmSlotRecId(int slot, char *buf, int n)
{
    SDL_snprintf(buf, (size_t) n, "kbm%d", slot + 1);
    return buf;
}

/** video.c: the record whose [binds] section overrides the slot's keyboard binds. */
const char *portInputKbmSlotRecPath(s32 slot)
{
    char id[16];

    if (slot <= 0 || slot >= INPUT_MAX_PADS)
    {
        return NULL;
    }
    return inputDevRecPath(inputKbmSlotRecId(slot, id, sizeof(id)));
}

/* Rewrite the record's [kbm] section from the slot's names, keeping every
 * other line (the [binds] section is video.c's); a missing record starts
 * with its [device] header. */
#define KBMREC_MAX_LINES 256   /* video.c's VIDEO_KBM_MAX_LINES: the two rewrite the same record */
static void inputKbmRecSave(int slot)
{
    char id[16];
    char path[1200];
    char line[512];
    char *lines[KBMREC_MAX_LINES];
    int nlines = 0;
    int inkbm = 0;
    int i;
    FILE *f;

    if (!inputDevRecWritable())
    {
        return;
    }
    inputDevRecEnsureDir();
    SDL_strlcpy(path, inputDevRecPath(inputKbmSlotRecId(slot, id, sizeof(id))), sizeof(path));
    f = fopen(path, "r");
    if (f != NULL)
    {
        while (fgets(line, sizeof(line), f) != NULL)
        {
            if (nlines >= KBMREC_MAX_LINES)
            {   /* as video.c's videoKbmBindsSave: refuse, never rewrite the record short */
                fclose(f);
                portConLogf("ge: devices: %s is too long - not saved\n", path);
                for (i = 0; i < nlines; i++) SDL_free(lines[i]);
                return;
            }
            const char *s = line;

            while (*s == ' ' || *s == '\t') s++;
            if (s[0] == '[')
            {
                inkbm = (SDL_strncasecmp(s, "[kbm]", 5) == 0);
            }
            if (!inkbm)
            {
                lines[nlines++] = SDL_strdup(line);
            }
        }
        fclose(f);
    }
    f = fopen(path, "w");
    if (f == NULL)
    {
        portConLogf("ge: devices: cannot write %s\n", path);
        for (i = 0; i < nlines; i++) SDL_free(lines[i]);
        return;
    }
    if (nlines == 0)
    {
        portInputDevRecHeader(f, id);
    }
    for (i = 0; i < nlines; i++)
    {
        const size_t n = SDL_strlen(lines[i]);

        fputs(lines[i], f);
        if (i == nlines - 1 && (n == 0 || lines[i][n - 1] != '\n'))
        {
            fputc('\n', f);   /* a hand-edited last line (Notepad) may have none: "[kbm]" must not glue onto it */
        }
        SDL_free(lines[i]);
    }
    fprintf(f, "[kbm]\nkeyboard=%s\nkeyboard_index=%d\nmouse=%s\nmouse_index=%d\n",
            s_SlotKbdName[slot], s_SlotKbdIndex[slot], s_SlotMouseName[slot], s_SlotMouseIndex[slot]);
    fclose(f);
    portConLogf("ge: devices: saved player %d's keyboard and mouse as %s\n", slot + 1, id);
}

/* the record's names and list positions (not the ids: those are per session) */
static void inputKbmRecLoad(int slot)
{
    char id[16];
    char line[512];
    int inkbm = 0;
    FILE *f = fopen(inputDevRecPath(inputKbmSlotRecId(slot, id, sizeof(id))), "r");

    if (f == NULL)
    {
        return;
    }
    while (fgets(line, sizeof(line), f) != NULL)
    {
        char *s = line;
        char *eq;
        size_t n;

        while (*s == ' ' || *s == '\t') s++;
        n = SDL_strlen(s);
        while (n > 0 && (s[n - 1] == '\n' || s[n - 1] == '\r')) s[--n] = '\0';
        if (s[0] == '[')
        {
            inkbm = (SDL_strncasecmp(s, "[kbm]", 5) == 0);
            continue;
        }
        if (!inkbm || (eq = SDL_strchr(s, '=')) == NULL)
        {
            continue;
        }
        *eq = '\0';
        if (SDL_strcmp(s, "keyboard") == 0)            SDL_strlcpy(s_SlotKbdName[slot], eq + 1, KBM_NAME_MAX);
        else if (SDL_strcmp(s, "keyboard_index") == 0) s_SlotKbdIndex[slot] = SDL_atoi(eq + 1);
        else if (SDL_strcmp(s, "mouse") == 0)          SDL_strlcpy(s_SlotMouseName[slot], eq + 1, KBM_NAME_MAX);
        else if (SDL_strcmp(s, "mouse_index") == 0)    s_SlotMouseIndex[slot] = SDL_atoi(eq + 1);
    }
    fclose(f);
}

static void inputKbmLogSlots(const char *why)
{
    int s;

    for (s = 1; s < INPUT_MAX_PADS; s++)
    {
        if (s_SlotKbd[s] != 0 || s_SlotMouse[s] != 0 || s_SlotKbdName[s][0] != '\0')
        {
            portConLogf("ge: input: %s: player %d keyboard '%s' (%s) mouse '%s' (%s)\n", why, s + 1,
                        s_SlotKbdName[s], inputKbdIndex(s_SlotKbd[s]) >= 0 ? "present" : "absent",
                        s_SlotMouseName[s], inputMouseIndex(s_SlotMouse[s]) >= 0 ? "present" : "absent");
        }
    }
}

/* A name matches only while it leaves one device for player 1: more
 * present keyboards (mice) with that name than slots claiming it, otherwise
 * an absent player's record would take player 1's own (slot 0 owns nothing,
 * so its device always reads as unowned). */
static int inputKbmNameSpare(const char *name, int kbd)
{
    int present = 0, claimed = 0;
    int i;

    for (i = 0; i < (kbd ? s_KbdCount : s_MouseCount); i++)
    {
        if (SDL_strcmp(kbd ? inputKbdName(s_KbdIds[i]) : inputMouseName(s_MouseIds[i]), name) == 0)
        {
            present++;
        }
    }
    for (i = 1; i < INPUT_MAX_PADS; i++)
    {
        if (SDL_strcmp(kbd ? s_SlotKbdName[i] : s_SlotMouseName[i], name) == 0)
        {
            claimed++;
        }
    }
    return present > claimed;
}

/* The keyboard with the slot's saved name: the one at the saved list
 * position when it carries that name (two identical keyboards), else the
 * first unowned one with it. A device with another name never matches:
 * the slot waits for its own. */
/* the slot's keyboard (kbd = 1) or mouse (0), found again by name: the one at
 * the list position it was assigned from if that still matches, else the
 * first unowned device of that name; 0 = none */
static Uint32 inputKbmFind(int s, int kbd)
{
    const Uint32 *ids = kbd ? s_KbdIds : s_MouseIds;
    const Uint32 *slots = kbd ? s_SlotKbd : s_SlotMouse;
    const int count = kbd ? s_KbdCount : s_MouseCount;
    const char *want = kbd ? s_SlotKbdName[s] : s_SlotMouseName[s];
    const int at = kbd ? s_SlotKbdIndex[s] : s_SlotMouseIndex[s];
    int i;

    if (want[0] == '\0' || !inputKbmNameSpare(want, kbd))
    {
        return 0;
    }
    if (at >= 0 && at < count && SDL_strcmp(kbd ? inputKbdName(ids[at]) : inputMouseName(ids[at]), want) == 0
        && !inputIdOwnedElsewhere(slots, ids[at], s))
    {
        return ids[at];
    }
    for (i = 0; i < count; i++)
    {
        if (SDL_strcmp(kbd ? inputKbdName(ids[i]) : inputMouseName(ids[i]), want) == 0 && !inputIdOwnedElsewhere(slots, ids[i], s))
        {
            return ids[i];
        }
    }
    return 0;
}

static SDL_KeyboardID inputKbmFindKbd(int s)
{
    return inputKbmFind(s, 1);
}

static SDL_MouseID inputKbmFindMouse(int s)
{
    return inputKbmFind(s, 0);
}

/* Re-match every slot's saved names against the lists as they stand
 * (inputKbmFindKbd / inputKbmFindMouse). Runs at boot and on every keyboard
 * / mouse hotplug. */
static void inputKbmRematch(void)
{
    extern void portVideoKbmSlotBindsLoad(s32 slot);   /* video.c: the slot's binds, from its record */
    int s;

    for (s = 1; s < INPUT_MAX_PADS; s++)
    {
        const SDL_KeyboardID hadK = s_SlotKbd[s];

        if (inputKbdIndex(s_SlotKbd[s]) < 0)
        {
            s_SlotKbd[s] = inputKbmFindKbd(s);
            if (s_SlotKbd[s] != 0 && hadK == 0)
            {
                portVideoKbmSlotBindsLoad(s);
            }
        }
        if (inputMouseIndex(s_SlotMouse[s]) < 0)
        {
            s_SlotMouse[s] = inputKbmFindMouse(s);
        }
    }
    inputKbmRawKeyboardHint(0);
}

/* The slot gives its keyboard and mouse back to player 1 (the merged state):
 * a pad took the slot, or player 1 took the keyboard back. The record is
 * rewritten so the next boot does not re-match them. */
void inputKbmRelease(int slot, const char *why)
{
    if (slot <= 0 || slot >= INPUT_MAX_PADS
        || (s_SlotKbd[slot] == 0 && s_SlotMouse[slot] == 0 && s_SlotKbdName[slot][0] == '\0' && s_SlotMouseName[slot][0] == '\0'))
    {
        return;
    }
    s_SlotKbd[slot] = 0;
    s_SlotMouse[slot] = 0;
    s_SlotKbdName[slot][0] = '\0';
    s_SlotMouseName[slot][0] = '\0';
    s_SlotKbdIndex[slot] = -1;
    s_SlotMouseIndex[slot] = -1;
    s_SlotWantMouse[slot] = 0;
    inputKbmRecSave(slot);
    inputKbmRawKeyboardHint(0);
    portConLogf("ge: input: player %d's keyboard and mouse released (%s) - they are player 1's again\n", slot + 1, why);
}

/* boot: the lists, then every slot's record */
void inputKbmInit(void)
{
    int s;

    inputKbmRescan();
    for (s = 1; s < INPUT_MAX_PADS; s++)
    {
        inputKbmRecLoad(s);
    }
    inputKbmRematch();
    inputKbmRawKeyboardApply();
    portConLogf("ge: input: %d keyboard(s), %d mouse(mice) listed (%s)\n", s_KbdCount, s_MouseCount,
                SDL_GetCurrentVideoDriver() ? SDL_GetCurrentVideoDriver() : "?");
    if (SDL_GetCurrentVideoDriver() != NULL && SDL_strcmp(SDL_GetCurrentVideoDriver(), "wayland") == 0)
    {
        portConLogf("ge: input: wayland merges every keyboard and mouse into one seat - split-screen mice need [display] video_driver=x11 (keyboards stay player 1's on Linux)\n");
    }
    else if (SDL_GetCurrentVideoDriver() != NULL && SDL_strcmp(SDL_GetCurrentVideoDriver(), "x11") == 0)
    {
        portConLogf("ge: input: x11 tells mice apart, not keyboards (SDL's key events carry no keyboard id) - split-screen mice only\n");
    }
    inputKbmLogSlots("boot");
}

/* the picker: keyboard `id` (its list position `idx`) becomes slot's, and the
 * next mouse that moves (when there is more than one) */
void inputKbmAssignKeyboard(int slot, SDL_KeyboardID id)
{
    extern void portVideoKbmSlotBindsLoad(s32 slot);
    int s;

    for (s = 1; s < INPUT_MAX_PADS; s++)
    {
        if (s != slot && s_SlotKbd[s] == id)
        {   /* one keyboard, one player */
            s_SlotKbd[s] = 0;
            s_SlotKbdName[s][0] = '\0';
            s_SlotKbdIndex[s] = -1;
            inputKbmRecSave(s);
        }
    }
    s_SlotKbd[slot] = id;
    SDL_strlcpy(s_SlotKbdName[slot], inputKbdName(id), KBM_NAME_MAX);
    s_SlotKbdIndex[slot] = inputKbdIndex(id);
    s_SlotWantMouse[slot] = (s_MouseCount > 1);
    if (!s_SlotWantMouse[slot])
    {   /* one mouse: it stays player 1's (the merged pointer) */
        s_SlotMouse[slot] = 0;
        s_SlotMouseName[slot][0] = '\0';
        s_SlotMouseIndex[slot] = -1;
    }
    portVideoKbmSlotBindsLoad(slot);
    inputKbmRecSave(slot);
    inputKbmRawKeyboardHint(0);
    SDL_SetAtomicInt(&s_KbmMovedMouse, 0);
    portConLogf("ge: input: player %d <- keyboard '%s' (assigned by pressing a key on it)%s\n", slot + 1,
                s_SlotKbdName[slot], s_SlotWantMouse[slot] ? " - now move its mouse" : "");
}

/* portInputAssignTick: the first mouse that moved (s_KbmMovedMouse, set on
 * the pump thread) while a slot waits for one is that slot's. The record
 * write and the slot state stay on the sim side. */
void inputKbmMouseMoved(SDL_MouseID id)
{
    int s;

    for (s = 1; s < INPUT_MAX_PADS; s++)
    {
        if (s_SlotWantMouse[s])
        {
            int o;

            s_SlotWantMouse[s] = 0;
            for (o = 1; o < INPUT_MAX_PADS; o++)
            {
                if (o != s && s_SlotMouse[o] == id)
                {
                    s_SlotMouse[o] = 0;
                    s_SlotMouseName[o][0] = '\0';
                    s_SlotMouseIndex[o] = -1;
                    inputKbmRecSave(o);
                }
            }
            s_SlotMouse[s] = id;
            SDL_strlcpy(s_SlotMouseName[s], inputMouseName(id), KBM_NAME_MAX);
            s_SlotMouseIndex[s] = inputMouseIndex(id);
            inputKbmRecSave(s);
            portConLogf("ge: input: player %d <- mouse '%s' (the first to %s while the row waited)\n", s + 1,
                        s_SlotMouseName[s], SDL_GetAtomicInt(&s_KbmWantClick) ? "click" : "move");
            return;
        }
    }
}

/* SDL stamps motion and buttons with their mouse only in relative mode
 * (SDL_mouse.c: anything else is the global mouse), so the "now move its
 * mouse" wait captures the pointer and lets go after, unless the game holds
 * the capture itself. */
/* Relative mode is per window in SDL3. With Player Windows on (video.c
 * gfx_player_windows_set) every window is the game's, so the lock goes on and
 * off all of them; a secondary window's motion still routes by device id. */
void inputSetRelativeMouseAll(int on)
{
    extern SDL_Window *gfx_sdl_get_window(void);
    extern int gfx_player_windows_active(void);   /* port/fast3d: the secondary windows exist */
    SDL_Window *wnd = gfx_sdl_get_window();

    if (gfx_player_windows_active() >= 2)
    {
        int n = 0, i;
        SDL_Window **ws = SDL_GetWindows(&n);

        if (ws != NULL)
        {
            for (i = 0; i < n; i++)
            {
                SDL_SetWindowRelativeMouseMode(ws[i], on ? true : false);
            }
            SDL_free(ws);
            return;
        }
    }
    if (wnd != NULL)
    {
        SDL_SetWindowRelativeMouseMode(wnd, on ? true : false);
    }
}

void inputKbmMouseWaitCapture(int on)
{
    extern SDL_Window *gfx_sdl_get_window(void);
    SDL_Window *w = gfx_sdl_get_window();

    if (w == NULL)
    {
        return;
    }
    if (on)
    {
        inputSetRelativeMouseAll(1);
    }
    else if (!s_MouseLocked)
    {
        inputSetRelativeMouseAll(0);
    }
}

/* portMouseApplyCapture(0): a button held at the release gets its UP with no
 * device, so let go of every per-mouse button here */
void inputKbmCaptureReleased(void)
{
    SDL_LockSpinlock(&s_KbmLock);
    SDL_memset(s_MouseDevButtons, 0, sizeof(s_MouseDevButtons));
    SDL_UnlockSpinlock(&s_KbmLock);
}

/* 1 = some slot still waits for its mouse (the picker stays armed for it) */
int inputKbmWantsMouse(void)
{
    int s;

    for (s = 1; s < INPUT_MAX_PADS; s++)
    {
        if (s_SlotWantMouse[s])
        {
            return 1;
        }
    }
    return 0;
}

/* player 1 picks "keyboard": every split-screen keyboard and mouse comes back
 * (the one way out of a wrong pick) */
void inputKbmReleaseAll(const char *why)
{
    int s;

    for (s = 1; s < INPUT_MAX_PADS; s++)
    {
        inputKbmRelease(s, why);
    }
}

void inputKbmWantMouseClear(void)
{
    int s;

    for (s = 1; s < INPUT_MAX_PADS; s++)
    {
        s_SlotWantMouse[s] = 0;
    }
}

/** 1 = slot (1-3) owns a keyboard that is present: videoGetPad builds its pad. */
s32 portInputSlotHasKeyboard(s32 slot)
{
    return slot > 0 && slot < INPUT_MAX_PADS && inputKbmKbdSplit() && inputKbdIndex(s_SlotKbd[slot]) >= 0;
}

/**
 * 1 = this player's tick reads mouse look (bondview2.c): slot 0 is the merged
 * mouse, as always; a slot above it needs a mouse of its own.
 */
s32 portInputSlotHasMouse(s32 slot)
{
    if (slot == 0)
    {
        return 1;
    }
    return slot > 0 && slot < INPUT_MAX_PADS && inputMouseIndex(s_SlotMouse[slot]) >= 0;
}

/**
 * The key state video.c reads for a slot. Slot 0: NULL while no other slot
 * owns a keyboard (read the merged SDL_GetKeyboardState as always), else the
 * OR of the unowned keyboards. Slots 1-3: the owning keyboard's keys, or
 * NULL without one. A per-poll snapshot, stable until the next call.
 */
/* SDL drops a key-up that finds its ONE merged state already up (two
 * keyboards holding the same scancode, the other let go first), so that
 * keyboard's bit would stick: a scancode SDL reads as up is up on every
 * keyboard. A keyboard still holding it posts a fresh down on its next
 * typematic repeat, which puts the bit back. */
static void inputKbmKeysReconcile(void)
{
    const bool *merged = SDL_GetKeyboardState(NULL);
    int i, k;

    SDL_LockSpinlock(&s_KbmLock);
    for (k = 0; k < SDL_SCANCODE_COUNT; k++)
    {
        if (merged[k])
        {
            continue;
        }
        for (i = 0; i < s_KbdCount; i++)
        {
            s_KbdKeys[i][k] = false;
        }
    }
    SDL_UnlockSpinlock(&s_KbmLock);
}

const bool *portInputKbmKeys(s32 slot)
{
    int i, k;

    if (slot < 0 || slot >= INPUT_MAX_PADS)
    {
        return NULL;
    }
    if (slot == 0)
    {
        if (!inputKbmKbdSplit())
        {
            return NULL;
        }
        inputKbmKeysReconcile();   /* slot 0 is read first each poll */
        SDL_memset(s_SlotKeysSnap[0], 0, sizeof(s_SlotKeysSnap[0]));
        SDL_LockSpinlock(&s_KbmLock);
        for (i = 0; i < s_KbdCount; i++)
        {
            if (inputKbdOwnedElsewhere(s_KbdIds[i], 0))
            {
                continue;
            }
            for (k = 0; k < SDL_SCANCODE_COUNT; k++)
            {
                s_SlotKeysSnap[0][k] |= s_KbdKeys[i][k];
            }
        }
        SDL_UnlockSpinlock(&s_KbmLock);
        return s_SlotKeysSnap[0];
    }
    i = inputKbdIndex(s_SlotKbd[slot]);
    if (i < 0 || !inputKbmKbdSplit())
    {
        return NULL;
    }
    SDL_LockSpinlock(&s_KbmLock);
    SDL_memcpy(s_SlotKeysSnap[slot], s_KbdKeys[i], sizeof(s_SlotKeysSnap[slot]));
    SDL_UnlockSpinlock(&s_KbmLock);
    return s_SlotKeysSnap[slot];
}

/** The owned mouse's buttons (slots 1-3), event-built. Slot 0 reads portInputMouseButtons. */
u32 portInputSlotMouseButtons(s32 slot)
{
    int i;
    u32 b;

    if (slot <= 0 || slot >= INPUT_MAX_PADS || s_KbmOverflow || (i = inputMouseIndex(s_SlotMouse[slot])) < 0)
    {
        return 0;
    }
    SDL_LockSpinlock(&s_KbmLock);
    b = s_MouseDevButtons[i];
    SDL_UnlockSpinlock(&s_KbmLock);
    return b;
}

/* slot 0's buttons while the mice are split and captured: the OR of the
 * unowned mice's, event-built (SDL_GetMouseState is every mouse's OR, so
 * masking the owned mice's bits off it would drop a button both players hold) */
u32 inputKbmUnownedMouseButtons(void)
{
    u32 b = 0;
    int i;

    SDL_LockSpinlock(&s_KbmLock);
    for (i = 0; i < s_MouseCount; i++)
    {
        if (!inputMouseOwnedElsewhere(s_MouseIds[i], 0))
        {
            b |= s_MouseDevButtons[i];
        }
    }
    SDL_UnlockSpinlock(&s_KbmLock);
    return b;
}

/* Per poll, from portInputMouseUpdate. Captured: every owning slot banks its
 * mouse's motion since the last poll (whole counts, remainder kept), and slot
 * 0's unowned sum is handed back through *ux / *uy when the mice are split.
 * Free: every device's pending motion is dropped (the pre-lock jump rule, per
 * device). */
void inputKbmMousePoll(int locked, float *ux, float *uy)
{
    int s, i;

    *ux = *uy = 0.0f;
    SDL_LockSpinlock(&s_KbmLock);
    for (s = 1; s < INPUT_MAX_PADS; s++)
    {
        i = inputMouseIndex(s_SlotMouse[s]);
        if (i < 0)
        {
            s_SlotMouseAccDX[s] = s_SlotMouseAccDY[s] = 0;
            s_SlotMouseFracX[s] = s_SlotMouseFracY[s] = 0.0f;
            continue;
        }
        if (locked)
        {
            const float fx = s_MouseDevAccX[i] + s_SlotMouseFracX[s];
            const float fy = s_MouseDevAccY[i] + s_SlotMouseFracY[s];
            const int dx = (int) SDL_lroundf(fx);
            const int dy = (int) SDL_lroundf(fy);

            s_SlotMouseAccDX[s] += dx;
            s_SlotMouseAccDY[s] += dy;
            s_SlotMouseFracX[s] = fx - (float) dx;
            s_SlotMouseFracY[s] = fy - (float) dy;
        }
        else
        {
            s_SlotMouseFracX[s] = s_SlotMouseFracY[s] = 0.0f;
        }
    }
    for (i = 0; i < s_MouseCount; i++)
    {
        if (locked && !inputMouseOwnedElsewhere(s_MouseIds[i], 0))
        {
            *ux += s_MouseDevAccX[i];
            *uy += s_MouseDevAccY[i];
        }
        s_MouseDevAccX[i] = s_MouseDevAccY[i] = 0.0f;
    }
    SDL_UnlockSpinlock(&s_KbmLock);
}

/* once per sim tick (portInputMouseTickConsume): the owning slots' windows */
void inputKbmTickConsume(void)
{
    int s;

    for (s = 1; s < INPUT_MAX_PADS; s++)
    {
        s_SlotMouseDX[s] = s_SlotMouseAccDX[s];
        s_SlotMouseDY[s] = s_SlotMouseAccDY[s];
        s_SlotMouseAccDX[s] = s_SlotMouseAccDY[s] = 0;
    }
}

/* 1 = a slot above 0 that owns a mouse is in play: the lock predicate is
 * ORed over these (bondview2.c portPlayerControlsLive) */
int inputKbmOtherSlotWantsPointer(void)
{
    extern s32 portPlayerControlsLive(s32 player);   /* bondview2.c */
    extern s32 portStageRunning(void);
    int s;

    if (!portStageRunning())
    {
        return 0;
    }
    for (s = 1; s < INPUT_MAX_PADS; s++)
    {
        if (portInputSlotHasMouse(s) && portPlayerControlsLive(s))
        {
            return 1;
        }
    }
    return 0;
}

/* the event watch's share: device lists, per-keyboard keys, per-mouse motion
 * and buttons. Pump thread. */
static void inputKbmEvent(const SDL_Event *event)
{
    int i;

    switch (event->type)
    {
    case SDL_EVENT_KEYBOARD_ADDED:
    case SDL_EVENT_KEYBOARD_REMOVED:
    case SDL_EVENT_MOUSE_ADDED:
    case SDL_EVENT_MOUSE_REMOVED:
        inputKbmRescan();
        inputKbmRematch();
        inputKbmLogSlots(event->type == SDL_EVENT_KEYBOARD_ADDED ? "keyboard ADDED"
                       : event->type == SDL_EVENT_KEYBOARD_REMOVED ? "keyboard REMOVED"
                       : event->type == SDL_EVENT_MOUSE_ADDED ? "mouse ADDED" : "mouse REMOVED");
        break;
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP:
        if (event->key.which != 0 && event->key.scancode > 0 && event->key.scancode < SDL_SCANCODE_COUNT)
        {
            SDL_LockSpinlock(&s_KbmLock);
            i = inputKbdIndex(event->key.which);
            if (i >= 0)
            {
                s_KbdKeys[i][event->key.scancode] = event->key.down;
                s_KbdSeen[i] = 1;
                s_KbdStamped = 1;
            }
            SDL_UnlockSpinlock(&s_KbmLock);
            if (i >= 0)
            {
                SDL_SetAtomicInt(&s_KbmLastKbd, (int) event->key.which);
                if (!event->key.down && (Uint32) SDL_GetTicks() - (Uint32) SDL_GetAtomicInt(&s_KbmArmMs) < 1000)
                {
                    SDL_CompareAndSwapAtomicInt(&s_KbmReleaseKbd, 0, (int) event->key.which);
                }
                /* the picker's latch; the fixed keys (console, Escape, F1) never pick */
                if (event->key.down && !event->key.repeat && event->key.scancode != SDL_SCANCODE_ESCAPE
                    && event->key.scancode != s_ConsoleKeySc && event->key.scancode != SDL_SCANCODE_F1)
                {
                    SDL_SetAtomicInt(&s_KbmPressKbd, (int) event->key.which);
                }
            }
        }
        break;
    case SDL_EVENT_MOUSE_MOTION:
        if (event->motion.which != 0 && event->motion.which != SDL_TOUCH_MOUSEID)
        {
            SDL_LockSpinlock(&s_KbmLock);
            i = inputMouseIndex(event->motion.which);
            if (i >= 0)
            {
                s_MouseDevAccX[i] += event->motion.xrel;
                s_MouseDevAccY[i] += event->motion.yrel;
            }
            SDL_UnlockSpinlock(&s_KbmLock);
            if (i >= 0 && (event->motion.xrel != 0.0f || event->motion.yrel != 0.0f) && inputKbmWantsMouse()
                && !SDL_GetAtomicInt(&s_KbmWantClick))
            {
                SDL_CompareAndSwapAtomicInt(&s_KbmMovedMouse, 0, (int) event->motion.which);   /* the tick assigns it */
            }
        }
        break;
    case SDL_EVENT_WINDOW_FOCUS_LOST:
        /* SDL's own key-up sweep on a focus loss is stamped with no device,
         * so let go of everything here or a key held across an alt-tab sticks */
        SDL_LockSpinlock(&s_KbmLock);
        SDL_memset(s_KbdKeys, 0, sizeof(s_KbdKeys));
        SDL_memset(s_MouseDevButtons, 0, sizeof(s_MouseDevButtons));
        SDL_UnlockSpinlock(&s_KbmLock);
        break;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP:
        if (event->button.which != 0 && event->button.which != SDL_TOUCH_MOUSEID)
        {
            SDL_LockSpinlock(&s_KbmLock);
            i = inputMouseIndex(event->button.which);
            if (i >= 0)
            {
                const u32 m = SDL_BUTTON_MASK(event->button.button);

                if (event->button.down) s_MouseDevButtons[i] |= m;
                else                    s_MouseDevButtons[i] &= ~m;
            }
            SDL_UnlockSpinlock(&s_KbmLock);
            if (i >= 0 && event->button.down && inputKbmWantsMouse() && SDL_GetAtomicInt(&s_KbmWantClick))
            {   /* the click-to-pick wait: the mouse that armed the row cannot be told apart, a click can */
                SDL_CompareAndSwapAtomicInt(&s_KbmMovedMouse, 0, (int) event->button.which);
            }
        }
        break;
    default:
        break;
    }
}

/* The console and the fixed keys (inputFixedKeyDown, the text input) run on
 * the thread that pumps SDL events. With Windows raw keyboard input on
 * (MULTIPLE KEYBOARDS) SDL's raw-input thread pushes the key events itself,
 * and a watch runs on the pushing thread: such an event is queued here and
 * run, in order, from the next pump-thread event or poll (inputDeferDrain). */
#define DEFER_MAX 32
static SDL_Event    s_DeferEv[DEFER_MAX];
static int          s_DeferHead, s_DeferTail;   /* under s_DeferLock */
static SDL_SpinLock s_DeferLock;

static void inputDeferPush(const SDL_Event *event)
{
    SDL_LockSpinlock(&s_DeferLock);
    if (s_DeferTail - s_DeferHead < DEFER_MAX)
    {
        s_DeferEv[s_DeferTail++ % DEFER_MAX] = *event;
    }
    SDL_UnlockSpinlock(&s_DeferLock);
}

void inputDeferDrain(void)
{
    for (;;)
    {
        SDL_Event ev;

        SDL_LockSpinlock(&s_DeferLock);
        if (s_DeferHead == s_DeferTail)
        {
            SDL_UnlockSpinlock(&s_DeferLock);
            return;
        }
        ev = s_DeferEv[s_DeferHead++ % DEFER_MAX];
        SDL_UnlockSpinlock(&s_DeferLock);
        inputKeyEventRun(&ev);
    }
}

/**
 * Hotplug: the fast3d frame pump (gfx_sdl_handle_events -> SDL_PollEvent)
 * generates these; a watch sees every event before that loop eats them.
 */
bool inputEventWatch(void *userdata, SDL_Event *event)
{
    (void)userdata;
    inputKbmEvent(event);   /* MULTIPLE KEYBOARDS AND MICE: lists, per-device keys and motion */
    if ((event->type == SDL_EVENT_KEY_DOWN || event->type == SDL_EVENT_MOUSE_WHEEL) && !SDL_IsMainThread())
    {   /* SDL's raw-input thread (Windows, relative mode): the pump thread
         * runs it, so the wheel notch counters video.c polls are never
         * stepped from two threads at once */
        inputDeferPush(event);
        return true;
    }
    if (event->type == SDL_EVENT_KEY_DOWN || event->type == SDL_EVENT_TEXT_INPUT)
    {   /* a queued key goes first, so the console sees the grave key before
         * its own text (text.text is temporary memory: never queued) */
        inputDeferDrain();
        inputKeyEventRun(event);
        return true;
    }

    /* JOYDEVICE* fires for every stick (CONTROLLERDEVICE* only for mapped
     * ones), so it drives the slot reassign. ADDED also fires for devices
     * present at init; the reassign is idempotent,
     * so that is harmless. */
    switch (event->type)
    {
    case SDL_EVENT_JOYSTICK_ADDED:
        /* fill EMPTY slots only - a device arriving (or waking) must never
         * renumber players already in a match */
        {
            const char *nm = SDL_GetJoystickNameForID(event->jdevice.which); /* an instance id, as REMOVED */
            portConLogf("ge: input: hotplug ADDED instance %d '%s'\n", (int) event->jdevice.which, nm ? nm : "?");
        }
        s_RaphnetOpenTries = 5;   /* new hardware: the recheck may probe again */
        inputAssignSlotsEx(0);
        inputLogSlots("ADDED");
        break;
    case SDL_EVENT_JOYSTICK_REMOVED:
        { /* jdevice.which is the INSTANCE id here: close just that slot,
           * then let an unclaimed device fill the hole it left */
            int gone = inputSlotForInstance((SDL_JoystickID) event->jdevice.which);

            portConLogf("ge: input: hotplug REMOVED instance %d -> %s\n", (int) event->jdevice.which,
                    gone >= 0 ? "player slot below" : "no slot held it");
            if (gone >= 0)
            {
                inputCloseController(gone);
            }
            inputAssignSlotsEx(0);
            inputLogSlots("REMOVED");
        }
        break;
    case SDL_EVENT_GAMEPAD_SENSOR_UPDATE:
        inputGyroSample(&event->gsensor);   /* GYRO AIMING: integrate on the pump thread */
        break;
    case SDL_EVENT_GAMEPAD_TOUCHPAD_DOWN:
    case SDL_EVENT_GAMEPAD_TOUCHPAD_MOTION:
    case SDL_EVENT_GAMEPAD_TOUCHPAD_UP:
        inputTouchEvent(&event->gtouchpad);   /* PAD EXTRAS: padN_touchpad */
        break;
    case SDL_EVENT_JOYSTICK_BATTERY_UPDATED:
        {   /* PAD EXTRAS: the poll reads it, reports a change and warns on a low battery */
            const int bslot = inputSlotForInstance(event->jbattery.which);

            if (bslot >= 0)
            {
                SDL_SetAtomicInt(&s_PadBattDirty[bslot], 1);
            }
        }
        break;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
        /* a tap is a left press SDL synthesises with no motion, and in
         * relative mode it never moves the cursor - so a tap must not capture
         * the pointer (portInputMouseUpdate). Whichever device pressed last. */
        s_ClickIsTouch = (event->button.which == SDL_TOUCH_MOUSEID);
        break;
    case SDL_EVENT_WINDOW_FOCUS_GAINED:
        SDL_SetAtomicInt(&s_WindowFocused, 1);
        SDL_SetAtomicInt(&s_FocusLostPending, 0);
        SDL_SetAtomicInt(&s_RumbleHushPending, 2);   /* 2 = gained */
        break;
    case SDL_EVENT_WINDOW_FOCUS_LOST:
        { /* Player Windows: the game is focused while ANY of its windows is,
           * and SDL sends this before the GAINED of the window taking over, so
           * settle it at the next poll (SDL_GetKeyboardFocus) rather than here */
            extern int gfx_player_windows_active(void);   /* port/fast3d */
            int t;

            SDL_SetAtomicInt(&s_RumbleHushPending, 1);   /* 1 = lost */
            if (gfx_player_windows_active() >= 2)
            {
                SDL_SetAtomicInt(&s_FocusLostPending, 1);
            }
            else
            {
                SDL_SetAtomicInt(&s_WindowFocused, 0);
            }
            for (t = 0; t < INPUT_MAX_PADS; t++)
            {
                inputTouchClear(t);   /* a finger resting on the pad must not drag on return */
            }
        }
        break;
    case SDL_EVENT_MOUSE_WHEEL:
        inputWheelEvent(event);
        break;
    default:
        break;
    }
    return true;
}

/* a wheel event, on the pump thread only (deferred from any other, as a key) */
static void inputWheelEvent(const SDL_Event *event)
{
    /* "Mouse Wheel Up/Down" binds (video.c). SDL3 reports fractional
     * notches (high-resolution wheels): bank them and hand over whole
     * notches only, so a slow scroll still arrives. */
    extern void videoMouseWheel(int dy);
    static float acc;
    int notches;

    if (s_OptBgInput && !SDL_GetAtomicInt(&s_WindowFocused))
    {
        return;   /* background_input: a wheel over the unfocused window is not ours */
    }
    acc += event->wheel.y;
    notches = (int) acc;   /* toward zero: the fraction stays banked */
    if (notches != 0)
    {
        acc -= (float) notches;
        videoMouseWheel(notches);
    }
}

/* a key-down, text or wheel event, on the pump thread (see inputDeferPush) */
static void inputKeyEventRun(const SDL_Event *event)
{
    switch (event->type)
    {
    case SDL_EVENT_KEY_DOWN:
        inputFixedKeyDown(&event->key);
        break;
    case SDL_EVENT_MOUSE_WHEEL:
        inputWheelEvent(event);
        break;
    case SDL_EVENT_TEXT_INPUT:
        if (portConIsOpen())
        {
            const char *t = event->text.text;
            if (sConSwallowAny)
            {
                t = ""; /* the grave key's own text, whatever the layout or modifier */
                sConSwallowAny = 0;
            }
            /* a dead grave key (German '^') types its char with the next key,
             * or twice on a quick close/reopen: drop it until another char */
            while (sConSwallowKey != 0 && *t != '\0')
            {
                if ((unsigned char) *t != sConSwallowKey)
                {
                    sConSwallowKey = 0;
                    break;
                }
                t++;
            }
            while (*t != '\0')
            {
                portConTextChar((unsigned char) *t++);
            }
        }
        break;
    default:
        break;
    }
}
