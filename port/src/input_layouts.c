/**
 * input_layouts.c - pad layouts: the default tokens, gamecontrollerdefault.txt, the saved-bindings side.
 * Split out of input_pc.c; the shared state and helpers are in input_internal.h.
 */
#include "input_internal.h"

static void inputLoadLayoutFile(const char *path, int isUser);

/* Token for an SDL controller bind; axisdir picks the half for axis binds. */
void inputBindToken(char *out, size_t outn, PadBind b, int axisdir)
{
    switch (b.bindType)
    {
    case SDL_GAMEPAD_BINDTYPE_BUTTON:
        SDL_snprintf(out, outn, "b%d", b.value.button);
        break;
    case SDL_GAMEPAD_BINDTYPE_AXIS:
        SDL_snprintf(out, outn, "a%d%c", b.value.axis, (axisdir < 0) ? '-' : '+');
        break;
    case SDL_GAMEPAD_BINDTYPE_HAT:
        SDL_snprintf(out, outn, "h%d%c", b.value.hat.hat,
                     (b.value.hat.hat_mask & SDL_HAT_UP) ? 'u'
                     : (b.value.hat.hat_mask & SDL_HAT_DOWN) ? 'd'
                     : (b.value.hat.hat_mask & SDL_HAT_LEFT) ? 'l' : 'r');
        break;
    default:
        SDL_strlcpy(out, "-", outn);
        break;
    }
}

/* Token for ONE DIRECTION of an SDL axis, read from the mapping string because
 * the binding table loses half-axis ("+righty:b7,-righty:b6")
 * and inversion ("lefty:a1~") info; falls back to the bind when the string says
 * nothing more. */
void inputAxisToken(SDL_Gamepad *c, SDL_GamepadAxis a, int dir, char *out, size_t outn)
{
    const char *an = SDL_GetGamepadStringForAxis(a);
    char *map = (an != NULL) ? SDL_GetGamepadMapping(c) : NULL;
    const char *p = NULL;
    char key[24];
    int half = 0;

    if (map != NULL)
    {
        SDL_snprintf(key, sizeof(key), ",%c%s:", (dir < 0) ? '-' : '+', an);
        p = SDL_strstr(map, key);
        half = (p != NULL);
        if (p == NULL)
        {
            SDL_snprintf(key, sizeof(key), ",%s:", an);
            p = SDL_strstr(map, key);
        }
    }
    if (p != NULL)
    {
        p += SDL_strlen(key);
        if (p[1] < '0' || p[1] > '9')
        {
            p = NULL;   /* "+a2" / "-a2" half inputs etc.: the bind's answer */
        }
        else if (half && p[0] == 'b')
        {
            SDL_snprintf(out, outn, "b%d", SDL_atoi(p + 1));
        }
        else if (half && p[0] == 'h' && SDL_strchr(p, '.') != NULL)
        {
            const int m = SDL_atoi(SDL_strchr(p, '.') + 1);

            SDL_snprintf(out, outn, "h%d%c", SDL_atoi(p + 1),
                         (m & SDL_HAT_UP) ? 'u' : (m & SDL_HAT_DOWN) ? 'd' : (m & SDL_HAT_LEFT) ? 'l' : 'r');
        }
        else if (!half && p[0] == 'a')
        {
            const char *q = p + 1;

            while (*q >= '0' && *q <= '9')
            {
                q++;
            }
            /* '~' = the raw axis runs the other way round */
            SDL_snprintf(out, outn, "a%d%c", SDL_atoi(p + 1), ((dir < 0) != (*q == '~')) ? '-' : '+');
        }
        else
        {
            p = NULL;
        }
    }
    if (p == NULL)
    {
        inputBindToken(out, outn, inputPadBindAxis(c, a), dir);
    }
    SDL_free(map);
}

/* 1 = SDL output axis `a` is a full raw axis marked '~' (inverted) in this
 * pad's mapping, e.g. "lefty:a1~". Reverse lookups (raw token -> SDL name) must
 * flip direction for it, or a saved "lefty+" re-applies as the other end. */
int inputAxisInverted(SDL_Gamepad *c, SDL_GamepadAxis a)
{
    const char *an = SDL_GetGamepadStringForAxis(a);
    char *map = (an != NULL) ? SDL_GetGamepadMapping(c) : NULL;
    char key[24];
    const char *p;
    int inv = 0;

    if (map == NULL)
    {
        return 0;
    }
    SDL_snprintf(key, sizeof(key), ",%s:", an);
    p = SDL_strstr(map, key);
    if (p != NULL)
    {
        p += SDL_strlen(key);
        if (p[0] == 'a' && p[1] >= '0' && p[1] <= '9')
        {
            p++;
            while (*p >= '0' && *p <= '9')
            {
                p++;
            }
            inv = (*p == '~');
        }
    }
    SDL_free(map);
    return inv;
}

/**
 * THE BUILT-IN LAYOUT for every mapped non-N64 SDL controller, as raw tokens of
 * THIS device's own SDL bindings, so DualSense, 8BitDo, Switch Pro etc. get the
 * same roles on their A/B/X/Y equivalents:
 *   Move = left stick, Look = right stick, D-pad = digital move, RT fire, LT
 *   aim, Y previous gadget,
 *   B next gadget, X reload, A use (= confirm in menus), Start pause, LB / RB
 *   previous / next weapon
 *   and watch page, LS + RS click crouch toggle.
 *   Unbound: N64 A and B, the C buttons, the N64 D-pad, L, walk / run / toggle,
 *   crouch hold, look_* buttons.
 *   (N64 A and B would double-act with the gadget buttons, e.g. stepping back a
 *   gadget would also cycle the gun.)
 */
/* An N64-shaped pad (8BitDo 64, USB N64 adapters: "64" in the name and no X/Y
 * face buttons) gets the N64 pass-through layout, same as the launcher's "N64
 * Controller" preset: A/B, Z on either trigger, L/R, C stick = C buttons,
 * D-pad, stick, no Port actions. */
int inputIsN64Pad(SDL_Gamepad *c)
{
    const char *name = SDL_GetGamepadName(c);
    int hasXY = inputPadBindButton(c, SDL_GAMEPAD_BUTTON_WEST).bindType != SDL_GAMEPAD_BINDTYPE_NONE
             || inputPadBindButton(c, SDL_GAMEPAD_BUTTON_NORTH).bindType != SDL_GAMEPAD_BINDTYPE_NONE;
    if (name == NULL)
    {
        return 0;
    }
    /* "N64" in the name is decisive (the NSO "Nintendo N64 Controller" has
     * X/Y in SDL's table - its C buttons - and would otherwise be seeded Xbox);
     * a bare "64" only counts without X/Y (8BitDo 64) */
    if (SDL_strstr(name, "N64") != NULL)
    {
        return 1;
    }
    return !hasXY && SDL_strstr(name, "64") != NULL;
}

/* SDL3 reports the Switch Pro and Joy-Cons' face buttons by POSITION where
 * SDL2's HIDAPI driver reported them by LABEL (SDL_HINT_GAMECONTROLLER_
 * USE_BUTTON_LABELS, on by default): SOUTH is now the button printed B, WEST
 * the one printed Y. Only the HIDAPI driver ('h' in the GUID) changed, and the
 * NSO classic pads still report by label and are not PADSTYLE_NINTENDO. */
int inputPadFlipsLabels(SDL_Gamepad *c)
{
    return c != NULL && inputPadStyle(c) == PADSTYLE_NINTENDO
        && SDL_GetJoystickGUID(SDL_GetGamepadJoystick(c)).data[14] == 'h';
}

/* the button in the SDL2 position of b: A<->B, X<->Y on a pad that flips */
static SDL_GamepadButton inputPadLabelButton(SDL_Gamepad *c, SDL_GamepadButton b)
{
    if (inputPadFlipsLabels(c))
    {
        switch (b)
        {
        case SDL_GAMEPAD_BUTTON_SOUTH: return SDL_GAMEPAD_BUTTON_EAST;
        case SDL_GAMEPAD_BUTTON_EAST:  return SDL_GAMEPAD_BUTTON_SOUTH;
        case SDL_GAMEPAD_BUTTON_WEST:  return SDL_GAMEPAD_BUTTON_NORTH;
        case SDL_GAMEPAD_BUTTON_NORTH: return SDL_GAMEPAD_BUTTON_WEST;
        default: break;
        }
    }
    return b;
}

/* a saved raw button entry from the SDL2 index to the SDL3 one; 1 if it moved */
int inputPadLabelSwapEntry(SDL_Gamepad *c, PadMapEntry *e)
{
    static const SDL_GamepadButton pos[4] = { SDL_GAMEPAD_BUTTON_SOUTH, SDL_GAMEPAD_BUTTON_EAST,
                                              SDL_GAMEPAD_BUTTON_WEST, SDL_GAMEPAD_BUTTON_NORTH };
    int i;

    if (e->kind != 'b')
    {
        return 0;
    }
    for (i = 0; i < 4; i++)
    {
        const PadBind from = inputPadBindButton(c, pos[i]);
        const PadBind to = inputPadBindButton(c, inputPadLabelButton(c, pos[i]));

        if (from.bindType == SDL_GAMEPAD_BINDTYPE_BUTTON && to.bindType == SDL_GAMEPAD_BINDTYPE_BUTTON
            && e->idx == from.value.button && from.value.button != to.value.button)
        {
            e->idx = to.value.button;
            return 1;
        }
    }
    return 0;
}

/* the same on a "tok1,tok2" list in place (a device record's bind_ line) */
int inputPadLabelSwapList(SDL_Gamepad *c, char *list, size_t n)
{
    char buf[64];
    char *tok, *next;
    int moved = 0;

    SDL_strlcpy(buf, list, sizeof(buf));
    list[0] = '\0';
    for (tok = buf; tok != NULL; tok = next)
    {
        PadMapEntry e;
        char one[16];

        next = SDL_strchr(tok, ',');
        if (next != NULL) *next++ = '\0';
        while (*tok == ' ') tok++;
        if (*tok == '\0') continue;
        if (inputParseMapToken(tok, &e) && inputPadLabelSwapEntry(c, &e))
        {
            inputMapTokenText(&e, one, sizeof(one));
            moved++;
        }
        else
        {
            SDL_strlcpy(one, tok, sizeof(one));
        }
        if (list[0] != '\0') SDL_strlcat(list, ",", n);
        SDL_strlcat(list, one, n);
    }
    return moved;
}

/* COMPILED FALLBACK, used only when gamecontrollerdefault.txt is missing
 * (the file next to ge.exe is the real source of every layout now - see
 * inputDefaultTokens below). */
static void inputDefaultTokensBuiltin(SDL_Gamepad *c, char tok[][16])
{
    char t2[16];
    int i;

    for (i = 0; i < PM_COUNT; i++)
    {
        SDL_strlcpy(tok[i], "-", 16);
    }
#define DEF_BTN(pm, b)    inputBindToken(tok[pm], 16, inputPadBindButton(c, inputPadLabelButton(c, b)), 1)
#define DEF_AXS(pm, a, d) inputAxisToken(c, a, d, tok[pm], 16)
#define DEF_PORT(act)     (PM_PORT_FIRST + (act)) /* a PORTACT_* (port_joyport.h) */
    if (inputIsN64Pad(c))
    {
        DEF_BTN(PM_A, SDL_GAMEPAD_BUTTON_SOUTH);
        DEF_BTN(PM_B, SDL_GAMEPAD_BUTTON_EAST);
        DEF_AXS(PM_Z, SDL_GAMEPAD_AXIS_LEFT_TRIGGER, 1);
        inputAxisToken(c, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, 1, t2, 16);
        if (t2[0] != '-')
        {
            if (tok[PM_Z][0] == '-') SDL_strlcpy(tok[PM_Z], t2, 16);
            else { SDL_strlcat(tok[PM_Z], ",", 16); SDL_strlcat(tok[PM_Z], t2, 16); }
        }
        DEF_BTN(PM_START, SDL_GAMEPAD_BUTTON_START);
        DEF_BTN(PM_L, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER);
        DEF_BTN(PM_R, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER);
        DEF_AXS(PM_CUP, SDL_GAMEPAD_AXIS_RIGHTY, -1);
        DEF_AXS(PM_CDOWN, SDL_GAMEPAD_AXIS_RIGHTY, 1);
        DEF_AXS(PM_CLEFT, SDL_GAMEPAD_AXIS_RIGHTX, -1);
        DEF_AXS(PM_CRIGHT, SDL_GAMEPAD_AXIS_RIGHTX, 1);
        if (SDL_strcmp(SDL_GetGamepadName(c), "Nintendo N64 Controller") == 0)
        {
            /* NSO N64 pad over Bluetooth (SDL HIDAPI): SDL puts C-Down on the RIGHT
             * trigger axis, so Z is the left trigger only; C-Up = Y, C-Left =
             * X, C-Right = the Back button. */
            DEF_AXS(PM_Z, SDL_GAMEPAD_AXIS_LEFT_TRIGGER, 1);
            DEF_BTN(PM_CUP, SDL_GAMEPAD_BUTTON_NORTH);
            DEF_AXS(PM_CDOWN, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, 1);
            DEF_BTN(PM_CLEFT, SDL_GAMEPAD_BUTTON_WEST);
            DEF_BTN(PM_CRIGHT, SDL_GAMEPAD_BUTTON_BACK);
        }
        else if (SDL_strcmp(SDL_GetGamepadName(c), "8BitDo 64") == 0)
        {
            /* 8BitDo N64 defaults: its C buttons are raw buttons 15/16/18/19 in
             * DInput mode, which the SDL mapping does not name (it only maps
             * the C stick as right-stick axes), so use the buttons */
            SDL_strlcpy(tok[PM_CUP], "b15", 16);
            SDL_strlcpy(tok[PM_CDOWN], "b16", 16);
            SDL_strlcpy(tok[PM_CLEFT], "b18", 16);
            SDL_strlcpy(tok[PM_CRIGHT], "b19", 16);
        }
        DEF_BTN(PM_DUP, SDL_GAMEPAD_BUTTON_DPAD_UP);
        DEF_BTN(PM_DDOWN, SDL_GAMEPAD_BUTTON_DPAD_DOWN);
        DEF_BTN(PM_DLEFT, SDL_GAMEPAD_BUTTON_DPAD_LEFT);
        DEF_BTN(PM_DRIGHT, SDL_GAMEPAD_BUTTON_DPAD_RIGHT);
        DEF_AXS(PM_STICK_X, SDL_GAMEPAD_AXIS_LEFTX, 1);
        DEF_AXS(PM_STICK_Y, SDL_GAMEPAD_AXIS_LEFTY, -1);
        return;
    }
    {
        /* PlayStation pads: same as the Xbox map except Pause-to-Objectives on
         * Share (Back). This compiled fallback, used only when
         * gamecontrollerdefault.txt is missing, doesn't follow that file (which
         * puts it on Back for both). */
        SDL_GamepadType t = SDL_GetGamepadType(c);
        int ps = (t == SDL_GAMEPAD_TYPE_PS3 || t == SDL_GAMEPAD_TYPE_PS4 || t == SDL_GAMEPAD_TYPE_PS5);

        if (ps)
        {
            DEF_BTN(DEF_PORT(PORTACT_WATCH_OBJECTIVES), SDL_GAMEPAD_BUTTON_BACK); /* watch_objectives = Share */
        }
    }
    /* N64 B, the C buttons and the N64 D-pad stay UNBOUND: B would double-act
     * with next gadget, the C stick is the Look stick, the hat is digital move. */
    DEF_AXS(PM_Z, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, 1); /* fire */
    DEF_BTN(PM_START, SDL_GAMEPAD_BUTTON_START);
    DEF_AXS(PM_R, SDL_GAMEPAD_AXIS_LEFT_TRIGGER, 1);  /* aim */
    DEF_AXS(PM_STICK_X, SDL_GAMEPAD_AXIS_LEFTX, 1);
    DEF_AXS(PM_STICK_Y, SDL_GAMEPAD_AXIS_LEFTY, -1);
    DEF_AXS(PM_LOOK_X, SDL_GAMEPAD_AXIS_RIGHTX, 1);
    DEF_AXS(PM_LOOK_Y, SDL_GAMEPAD_AXIS_RIGHTY, -1);
    DEF_BTN(PM_MOVE_UP, SDL_GAMEPAD_BUTTON_DPAD_UP);
    DEF_BTN(PM_MOVE_DOWN, SDL_GAMEPAD_BUTTON_DPAD_DOWN);
    DEF_BTN(PM_MOVE_LEFT, SDL_GAMEPAD_BUTTON_DPAD_LEFT);
    DEF_BTN(PM_MOVE_RIGHT, SDL_GAMEPAD_BUTTON_DPAD_RIGHT);
    DEF_BTN(DEF_PORT(PORTACT_RELOAD), SDL_GAMEPAD_BUTTON_WEST);             /* reload */
    DEF_BTN(DEF_PORT(PORTACT_USE), SDL_GAMEPAD_BUTTON_SOUTH);             /* use */
    DEF_BTN(DEF_PORT(PORTACT_PREV_WEAPON), SDL_GAMEPAD_BUTTON_LEFT_SHOULDER);  /* prev weapon */
    DEF_BTN(DEF_PORT(PORTACT_NEXT_WEAPON), SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER); /* next weapon */
    DEF_BTN(DEF_PORT(PORTACT_PREV_INV), SDL_GAMEPAD_BUTTON_NORTH);             /* prev gadget */
    DEF_BTN(DEF_PORT(PORTACT_NEXT_INV), SDL_GAMEPAD_BUTTON_EAST);             /* next gadget */
    DEF_BTN(DEF_PORT(PORTACT_CROUCH_TOGGLE), SDL_GAMEPAD_BUTTON_LEFT_STICK);     /* crouch toggle: LS click ... */
    inputBindToken(t2, 16, inputPadBindButton(c, SDL_GAMEPAD_BUTTON_RIGHT_STICK), 1);
    if (t2[0] != '-')                                          /* ... or RS click */
    {
        if (tok[DEF_PORT(PORTACT_CROUCH_TOGGLE)][0] == '-')
        {
            SDL_strlcpy(tok[DEF_PORT(PORTACT_CROUCH_TOGGLE)], t2, 16);
        }
        else
        {
            SDL_strlcat(tok[DEF_PORT(PORTACT_CROUCH_TOGGLE)], ",", 16);
            SDL_strlcat(tok[DEF_PORT(PORTACT_CROUCH_TOGGLE)], t2, 16);
        }
    }
    DEF_BTN(DEF_PORT(PORTACT_WATCH_PREV), SDL_GAMEPAD_BUTTON_LEFT_SHOULDER);  /* watch prev page */
    DEF_BTN(DEF_PORT(PORTACT_WATCH_NEXT), SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER); /* watch next page */
    {   /* zoom in / out = Move stick up / down and the D-pad, as the shipped
             * Xbox Pro line: a port-driven pad zooms through these rows only,
             * so without the file it could not zoom at all */
        static const struct { int port; int dir; SDL_GamepadButton dp; } zoom[2] = {
            { PORTACT_ZOOM_IN,  -1, SDL_GAMEPAD_BUTTON_DPAD_UP },
            { PORTACT_ZOOM_OUT,  1, SDL_GAMEPAD_BUTTON_DPAD_DOWN },
        };

        for (i = 0; i < 2; i++)
        {
            DEF_AXS(DEF_PORT(zoom[i].port), SDL_GAMEPAD_AXIS_LEFTY, zoom[i].dir);
            inputBindToken(t2, 16, inputPadBindButton(c, zoom[i].dp), 1);
            if (t2[0] != '-')
            {
                if (tok[DEF_PORT(zoom[i].port)][0] == '-')
                {
                    SDL_strlcpy(tok[DEF_PORT(zoom[i].port)], t2, 16);
                }
                else
                {
                    SDL_strlcat(tok[DEF_PORT(zoom[i].port)], ",", 16);
                    SDL_strlcat(tok[DEF_PORT(zoom[i].port)], t2, 16);
                }
            }
        }
    }
#undef DEF_BTN
#undef DEF_AXS
#undef DEF_PORT
}
PadLayout s_Layouts[LAYOUT_MAX];
/* per slot: the layout this slot is on declared "n64" - set by the seed, by
 * portInputLayoutApply, and from padN_layout on a custom map */
int s_PadIsN64[INPUT_MAX_PADS];
/* [input] padN_inputmode - who decides how this player's device is driven:
 *
 *   0 auto  guess from the hardware (the default)
 *   1 port  the port drives it: Move stick strafes and walks, Look stick
 *           turns and pitches, movement is bound per direction
 *   2 n64   the vanilla control styles (1.1 Honey ... 2.4 Goodhead)
 *
 * An explicit choice always wins over the guess, so devices the sniff misses (a
 * raphnet opened as a plain joystick, an 8BitDo, a ModRetro M64) can still be
 * set; the Options > CONTROL > player page carries the row. */
int s_PadInputMode[INPUT_MAX_PADS];
/* [input] padN_style - which x.x control style this player is on, -1 = auto (no
 * change: saved style and twin-stick promotion apply as before), so e.g. a
 * raphnet player can pick 1.1 Honey ... 2.4 Goodhead from Options before
 * starting. A chosen style overrides both in cur_player_get_control_type(); it
 * is port-side only and must never rewrite the save file. */
int s_PadStyle[INPUT_MAX_PADS] = { -1, -1, -1, -1 };
/* [input] raphnet<chan>_style: a raphnet's style is keyed by adapter channel,
 * not slot, so a style picked by another pad in that slot doesn't leak onto the
 * N64 pad. Every style read and write goes through inputStyleCell. */
int s_RaphnetStyle[2] = { -1, -1 };

int *inputStyleCell(int slot)
{
    static int none = -1;

    if (slot < 0 || slot >= INPUT_MAX_PADS)
    {
        none = -1;
        return &none;
    }
    if (s_PadRaphnet[slot] >= 1 && s_PadRaphnet[slot] <= 2)
    {
        return &s_RaphnetStyle[s_PadRaphnet[slot] - 1];
    }
    return &s_PadStyle[slot];
}
const char *const sPadStyleNames[PAD_STYLE_COUNT] = {
    "1.1", "1.2", "1.3", "1.4", "2.1", "2.2", "2.3", "2.4",
    "2.1p2", "2.2p2", "2.3p2", "2.4p2"
};
int s_LayoutCount = -1; /* -1 = not loaded yet */
/* 1 = this one came from gamecontrolleruser.txt, so it may be overwritten or
 * deleted from the menu; a shipped layout may only be applied. */
int s_LayoutIsUser[LAYOUT_MAX];

char *inputTrim(char *s)
{
    char *e;
    while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n') s++;
    e = s + SDL_strlen(s);
    while (e > s && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r' || e[-1] == '\n')) *--e = '\0';
    return s;
}

/*
 * Saved bindings and layout presets are the same thing - a named set of
 * bindings applied to a device - so they share this format, list and resolver;
 * the only difference is which file a line came from, and so whether the player
 * may overwrite it.
 *
 * User layouts are read FIRST, and the first match seeds a new pad, so a layout
 * saved for your own controller beats the shipped default. Deleting it brings
 * the shipped one back.
 */

static void inputLoadLayouts(void)
{
    extern const char *portRootPath(const char *name);

    s_LayoutCount = 0;
    inputLoadLayoutFile(portRootPath(LAYOUT_USER_FILE), 1);
    if (s_LayoutCount >= LAYOUT_USER_MAX)
    {
        portConLogf("ge: input: %s: only the first %d saved layouts are loaded\n", LAYOUT_USER_FILE, LAYOUT_USER_MAX);
    }
    inputLoadLayoutFile(portRootPath("gamecontrollerdefault.txt"), 0);
    portConLogf("ge: input: %d layout(s) available\n", s_LayoutCount);
}

static void inputLoadLayoutFile(const char *path, int isUser)
{
    FILE *f;
    char line[1024];

    f = fopen(path, "r");
    if (f == NULL)
    {
        if (!isUser)
        {
            portConLogf("ge: input: no gamecontrollerdefault.txt next to the exe - built-in Xbox layout only\n");
        }
        return;
    }
    while (fgets(line, sizeof(line), f) != NULL && s_LayoutCount < (isUser ? LAYOUT_USER_MAX : LAYOUT_MAX))
    {
        PadLayout *L = &s_Layouts[s_LayoutCount];
        char *p = inputTrim(line);

        s_LayoutIsUser[s_LayoutCount] = isUser;
        char *bar1, *bar2, *term, *kv, *next;

        if (*p == '#' || *p == '\0')
        {
            continue;
        }
        bar1 = SDL_strchr(p, '|');
        if (bar1 == NULL) continue;
        *bar1++ = '\0';
        bar2 = SDL_strchr(bar1, '|');
        if (bar2 == NULL) continue;
        *bar2++ = '\0';
        SDL_memset(L, 0, sizeof(*L));
        SDL_strlcpy(L->name, inputTrim(p), sizeof(L->name));
        for (term = bar1; term != NULL; term = next)
        {
            next = SDL_strchr(term, ',');
            if (next != NULL) *next++ = '\0';
            term = inputTrim(term);
            if (*term == '\0') continue;
            if (SDL_strncmp(term, "type=", 5) == 0)      SDL_strlcpy(L->mtype, term + 5, sizeof(L->mtype));
            else if (SDL_strncmp(term, "name=", 5) == 0) SDL_strlcpy(L->mname, term + 5, sizeof(L->mname));
            else if (SDL_strncmp(term, "name~", 5) == 0) SDL_strlcpy(L->msub, term + 5, sizeof(L->msub));
            else if (SDL_strcmp(term, "noxy") == 0)      L->noxy = 1;
            else if (SDL_strcmp(term, "n64") == 0)       L->isN64 = 1;
            else if (SDL_strcmp(term, "any") == 0)       SDL_strlcpy(L->mtype, "any", sizeof(L->mtype));
            else portConLogf("ge: input: gamecontrollerdefault.txt \"%s\": unknown match term \"%s\"\n", L->name, term);
        }
        for (kv = bar2; kv != NULL; kv = next)
        {
            char *eq;
            int i;
            next = SDL_strchr(kv, ';');
            if (next != NULL) *next++ = '\0';
            kv = inputTrim(kv);
            eq = SDL_strchr(kv, '=');
            if (*kv == '\0' || eq == NULL) continue;
            *eq++ = '\0';
            kv = inputTrim(kv);
            eq = inputTrim(eq);
            for (i = 0; i < PM_COUNT; i++)
            {
                if (SDL_strcmp(kv, sPadMapNames[i]) == 0)
                {
                    SDL_strlcpy(L->val[i], eq, LAYOUT_VAL);
                    break;
                }
            }
            if (i == PM_COUNT)
            {
                portConLogf("ge: input: gamecontrollerdefault.txt \"%s\": unknown key \"%s\"\n", L->name, kv);
            }
        }
        s_LayoutCount++;
    }
    fclose(f);
}

static int inputLayoutMatches(const PadLayout *L, SDL_Gamepad *c)
{
    const char *name = SDL_GetGamepadName(c);
    if (name == NULL) name = "";
    if (L->mname[0] != '\0' && SDL_strcasecmp(L->mname, name) != 0) return 0;
    if (L->msub[0] != '\0' && SDL_strstr(name, L->msub) == NULL) return 0;
    if (L->noxy
        && (inputPadBindButton(c, SDL_GAMEPAD_BUTTON_WEST).bindType != SDL_GAMEPAD_BINDTYPE_NONE
            || inputPadBindButton(c, SDL_GAMEPAD_BUTTON_NORTH).bindType != SDL_GAMEPAD_BINDTYPE_NONE))
    {
        return 0;
    }
    if (L->mtype[0] != '\0' && SDL_strcmp(L->mtype, "any") != 0)
    {
        const char *tn = "other";
        switch (SDL_GetGamepadType(c))
        {
        case SDL_GAMEPAD_TYPE_XBOX360:
        case SDL_GAMEPAD_TYPE_XBOXONE:
        case SDL_GAMEPAD_TYPE_STEAM:               tn = "xbox"; break;   /* SDL 3.4: A/B/X/Y in Xbox positions */
        case SDL_GAMEPAD_TYPE_PS3:
        case SDL_GAMEPAD_TYPE_PS4:
        case SDL_GAMEPAD_TYPE_PS5:                 tn = "ps"; break;
        case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO: tn = "switch"; break;
        default: break;
        }
        if (SDL_strcmp(L->mtype, tn) != 0) return 0;
    }
    return 1;
}

/* The a/b/x/y tokens in the layout files name Switch buttons by their LABEL
 * (SDL2's HIDAPI Switch driver reported them that way), but SDL3 reports the
 * Pro and Joy-Cons by position: swap A<->B and X<->Y both ways for those. */
const char *inputSwitchLabelToken(SDL_Gamepad *c, const char *nm)
{
    if (nm[1] != '\0' || inputPadStyle(c) != PADSTYLE_NINTENDO)
    {
        return nm;
    }
    switch (nm[0])
    {
    case 'a': return "b";
    case 'b': return "a";
    case 'x': return "y";
    case 'y': return "x";
    default:  return nm;
    }
}

/* one layout value ("leftshoulder", "leftx+", "b15", "leftstick,rightstick")
 * -> raw token list for THIS pad; "-" when nothing resolves */
static void inputLayoutResolve(SDL_Gamepad *c, const char *val, char *out, size_t outn)
{
    char buf[LAYOUT_VAL];
    char *item, *next;

    out[0] = '\0';
    SDL_strlcpy(buf, val, sizeof(buf));
    for (item = buf; item != NULL; item = next)
    {
        char tok[16];
        char nm[32];
        size_t len;
        int dir = 1;
        SDL_GamepadButton b;
        SDL_GamepadAxis a;

        next = SDL_strchr(item, ',');
        if (next != NULL) *next++ = '\0';
        item = inputTrim(item);
        if (*item == '\0') continue;
        tok[0] = '-';
        tok[1] = '\0';
        SDL_strlcpy(nm, item, sizeof(nm));
        len = SDL_strlen(nm);
        if (len > 1 && (nm[len - 1] == '+' || nm[len - 1] == '-'))
        {
            dir = (nm[len - 1] == '-') ? -1 : 1;
            nm[len - 1] = '\0';
        }
        b = SDL_GetGamepadButtonFromString(inputSwitchLabelToken(c, item));
        a = SDL_GetGamepadAxisFromString(nm);
        if (b != SDL_GAMEPAD_BUTTON_INVALID)
        {
            inputBindToken(tok, sizeof(tok), inputPadBindButton(c, b), 1);
        }
        else if (a != SDL_GAMEPAD_AXIS_INVALID)
        {
            inputAxisToken(c, a, dir, tok, sizeof(tok));
        }
        else if ((item[0] == 'b' || item[0] == 'a' || item[0] == 'h') && item[1] >= '0' && item[1] <= '9')
        {
            SDL_strlcpy(tok, item, sizeof(tok)); /* raw token, as written */
        }
        if (tok[0] == '-') continue;
        if (out[0] != '\0') SDL_strlcat(out, ",", outn);
        SDL_strlcat(out, tok, outn);
    }
    if (out[0] == '\0')
    {
        SDL_strlcpy(out, "-", outn);
    }
}

/* The layout entry padN_layout means: by name, and among same-named entries
 * the shipped or user copy padN_layout_user recorded. Not recorded = the first
 * of that name. -1 = no layout of that name. */
static int inputLayoutWantIndex(int slot)
{
    int first = -1;
    int k;

    for (k = 0; k < s_LayoutCount; k++)
    {
        if (SDL_strcasecmp(s_Layouts[k].name, s_PadLayoutWant[slot]) != 0)
        {
            continue;
        }
        if (s_PadLayoutUser[slot] < 0 || s_LayoutIsUser[k] == s_PadLayoutUser[slot])
        {
            return k;
        }
        if (first < 0)
        {
            first = k;
        }
    }
    return first;
}

/* The layout that seeds this pad: the slot's padN_layout, else the first match
 * in the layout files, else the compiled Xbox fallback. Returns the layout
 * name; `slot` < 0 means no slot, so no preference. */
const char *inputDefaultTokensForSlot(int slot, SDL_Gamepad *c, char tok[][16])
{
    int i, k;
    int want = -1;

    if (s_LayoutCount < 0)
    {
        inputLoadLayouts();
    }
    if (slot >= 0 && slot < INPUT_MAX_PADS && s_PadLayoutWant[slot][0] != '\0')
    {
        want = inputLayoutWantIndex(slot);
        if (want < 0)
        {
            portConLogf("ge: input: player %d asked for layout '%s' and there is no such layout - using the first match\n",
                    slot + 1, s_PadLayoutWant[slot]);
        }
    }
    for (k = (want >= 0) ? want : 0; k < s_LayoutCount; k++)
    {
        if (want < 0 && !inputLayoutMatches(&s_Layouts[k], c))
        {
            continue;
        }
        for (i = 0; i < PM_COUNT; i++)
        {
            if (s_Layouts[k].val[i][0] != '\0')
            {
                inputLayoutResolve(c, s_Layouts[k].val[i], tok[i], 16);
            }
            else
            {
                SDL_strlcpy(tok[i], "-", 16);
            }
        }
        if (slot >= 0 && slot < INPUT_MAX_PADS)
        {
            s_PadIsN64[slot] = s_Layouts[k].isN64;
        }
        return s_Layouts[k].name;
    }
    if (slot >= 0 && slot < INPUT_MAX_PADS)
    {
        s_PadIsN64[slot] = 0;   /* the compiled Xbox fallback is never N64 */
    }
    inputDefaultTokensBuiltin(c, tok);
    return "built-in Xbox layout";
}

const char *inputDefaultTokens(SDL_Gamepad *c, char tok[][16])
{
    return inputDefaultTokensForSlot(-1, c, tok);
}

/* The n64 tag for a slot with a CUSTOM map (the seed never runs), read from the
 * slot's padN_layout, since applying a layout writes a custom map; without it
 * an Xbox pad on "Xbox Standard" booted port-driven. Nothing recorded = leave
 * the tag alone. */
void inputLayoutTagSlot(int slot)
{
    int k;

    if (s_PadLayoutWant[slot][0] == '\0')
    {
        return;
    }
    if (s_LayoutCount < 0)
    {
        inputLoadLayouts();
    }
    k = inputLayoutWantIndex(slot);
    /* a recorded name that no longer exists declares nothing */
    s_PadIsN64[slot] = (k >= 0) ? s_Layouts[k].isN64 : 0;
}

/* ---- LAYOUTS: the saved-bindings side ------------------------------------
 *
 * The list, and applying / saving / deleting one. See the block comment on
 * inputLoadLayouts for why saved bindings and shipped presets are one thing.
 */

s32 portInputLayoutCount(void)
{
    if (s_LayoutCount < 0)
    {
        inputLoadLayouts();
    }
    return s_LayoutCount;
}

const char *portInputLayoutName(s32 i)
{
    if (i < 0 || i >= portInputLayoutCount())
    {
        return "";
    }
    return s_Layouts[i].name;
}

/** 1 = the player saved this one, so it may be overwritten or deleted. */
s32 portInputLayoutIsUser(s32 i)
{
    return (i >= 0 && i < portInputLayoutCount()) ? s_LayoutIsUser[i] : 0;
}

/* An explicit port mode plus a layout with no Look stick can never turn, so
 * when a layout is applied (or a profile loaded) hand the class back to the
 * layout's n64 tag; a mode row picked afterwards still sticks. */
static void inputLayoutReconcileMode(int slot)
{
    extern s32 portVideoIniSetKey(const char *key, const char *value);
    char key[24];

    if (s_PadIsN64[slot] && s_PadInputMode[slot] == 1 && s_PadRaphnet[slot] == 0)
    {
        s_PadInputMode[slot] = 0;
        SDL_snprintf(key, sizeof(key), "pad%d_inputmode", (int) slot + 1);
        portVideoIniSetKey(key, "auto");
    }
}

/** port_profiles.c, after a profile load: the same reconcile. */
void portInputLayoutReconcileMode(s32 dev)
{
    const s32 slot = portInputDeviceSlot(dev);

    if (slot >= 0)
    {
        inputLayoutReconcileMode(slot);
    }
}

/** Put layout `i` on device `dev`: every control at once, live and saved. */
s32 portInputLayoutApply(s32 dev, s32 i)
{
    char tok[PM_COUNT][16];
    s32 slot = portInputDeviceSlot(dev);
    int c;

    if (slot < 0 || i < 0 || i >= portInputLayoutCount())
    {
        return 0;
    }
    for (c = 0; c < PM_COUNT; c++)
    {
        if (s_Layouts[i].val[c][0] == '\0')
        {
            SDL_strlcpy(tok[c], "-", 16);   /* unlisted = unbound, as the file's own rule says */
        }
        else if (s_Pads[slot] != NULL)
        {
            inputLayoutResolve(s_Pads[slot], s_Layouts[i].val[c], tok[c], 16);
        }
        else
        {   /* no SDL mapping to resolve through: only raw tokens can land.
             * STRICTLY raw - the parser reads "a" as axis 0 and "b" / "back"
             * as button 0, so an SDL name copied through here does not
             * unbind, it binds the wrong control. */
            const char *v = s_Layouts[i].val[c];

            if ((v[0] == 'b' || v[0] == 'a' || v[0] == 'h') && v[1] >= '0' && v[1] <= '9')
            {
                SDL_strlcpy(tok[c], v, 16);
            }
            else
            {
                SDL_strlcpy(tok[c], "-", 16);
            }
        }
    }
    inputPadWriteAll(slot, tok);
    {   /* remember WHICH one, so the menu can say so and a later reseed agrees */
        extern s32 portVideoIniSetKey(const char *key, const char *value);
        char key[24];

        SDL_strlcpy(s_PadLayoutWant[slot], s_Layouts[i].name, sizeof(s_PadLayoutWant[0]));
        /* and its CLASS: Standard (n64) plays the N64 styles, Pro the port
         * block. Without this, picking Standard left the pad port-driven with
         * no Look stick to turn with */
        s_PadIsN64[slot] = s_Layouts[i].isN64;
        inputLayoutReconcileMode(slot);
        SDL_snprintf(key, sizeof(key), "pad%d_layout", (int) slot + 1);
        portVideoIniSetKey(key, s_Layouts[i].name);
        /* and WHICH copy of that name, or a same-named user layout shadows
         * a shipped one after a restart */
        s_PadLayoutUser[slot] = s_LayoutIsUser[i];
        SDL_snprintf(key, sizeof(key), "pad%d_layout_user", (int) slot + 1);
        portVideoIniSetKey(key, s_LayoutIsUser[i] ? "1" : "0");
    }
    portConLogf("ge: input: layout '%s' applied to player %d\n", s_Layouts[i].name, (int) slot + 1);
    return 1;
}

/**
 * 1 = layout i is written for the pad in this slot (its match terms accept it).
 * MP setup only offers these so a wrong-family layout can't strand a player;
 * the CONTROL sheet offers all. Raw joysticks fit nothing.
 */
s32 portInputLayoutFitsSlot(s32 slot, s32 i)
{
    if (slot < 0 || slot >= INPUT_MAX_PADS || i < 0 || i >= portInputLayoutCount() || s_Pads[slot] == NULL)
    {
        return 0;
    }
    return inputLayoutMatches(&s_Layouts[i], s_Pads[slot]);
}

/** The layout this device is on, or "" when nobody has picked one. */
const char *portInputLayoutActive(s32 dev)
{
    s32 slot = portInputDeviceSlot(dev);

    return (slot >= 0) ? s_PadLayoutWant[slot] : "";
}

/** The bind config's name as a menu shows it: the one picked, else the one the pad
 * was seeded with (a fresh install has picked none), else "". */
const char *portInputLayoutShown(s32 dev)
{
    s32 portInputLayoutInUse(s32 dev);
    const char *a = portInputLayoutActive(dev);
    s32 k;

    if (a != NULL && a[0] != '\0')
    {
        return a;
    }
    k = portInputLayoutInUse(dev);
    return (k >= 0) ? portInputLayoutName(k) : "";
}

/**
 * The INDEX of the layout device `dev` is on, for the Bind Config list's
 * highlight: the one padN_layout / padN_layout_user name (as the seed picks
 * it), else the first matching layout, else -1 (no device, a raw joystick, or
 * nothing matches).
 */
s32 portInputLayoutInUse(s32 dev)
{
    s32 slot = portInputDeviceSlot(dev);
    int k;

    if (slot < 0 || slot >= INPUT_MAX_PADS)
    {
        return -1;
    }
    if (s_LayoutCount < 0)
    {
        inputLoadLayouts();
    }
    if (s_PadLayoutWant[slot][0] != '\0')
    {
        k = inputLayoutWantIndex(slot);
        if (k >= 0)
        {
            return k;
        }
    }
    for (k = 0; s_Pads[slot] != NULL && k < s_LayoutCount; k++)
    {
        if (inputLayoutMatches(&s_Layouts[k], s_Pads[slot]))
        {
            return k;
        }
    }
    return -1;
}
