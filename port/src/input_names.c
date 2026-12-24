/**
 * input_names.c - the device picker, bind readback, and what a button is called on the pad in your hands.
 * Split out of input_pc.c; the shared state and helpers are in input_internal.h.
 */
#include "input_internal.h"

/* ---- device picker + bind readback -------------------------------------
 *
 * The watch's Control Options tab starts with "controller: <device>" and lists
 * what that device's actions are bound to; these functions expose the per-slot
 * map, raphnet flag and SDL handles to the game side.
 *
 * Device numbering, as the menu sees it:
 *   0            mouse and keyboard (the midas.ini [controls] binds, video.c)
 *   1 .. n       the CONNECTED pad slots, in slot order
 * So a device index is a position in a list that shrinks when a pad is
 * unplugged; the menu must not index by slot, since pad slots are deliberately
 * never renumbered mid-match (see inputAssignSlotsEx).
 */

/** Pad slot behind menu device `dev` (dev >= 1), or -1. */
s32 portInputDeviceSlot(s32 dev)
{
    int slot;
    int seen = 0;

    if (dev <= 0)
    {
        return -1;
    }
    for (slot = 0; slot < INPUT_MAX_PADS; slot++)
    {
        if (inputSlotBusy(slot))
        {
            seen++;
            if (seen == dev)
            {
                return slot;
            }
        }
    }
    return -1;
}

/** 1 (mouse and keyboard) plus every connected pad. */
s32 portInputDeviceCount(void)
{
    int slot;
    s32 n = 1;

    for (slot = 0; slot < INPUT_MAX_PADS; slot++)
    {
        if (inputSlotBusy(slot))
        {
            n++;
        }
    }
    return n;
}

/** What the device row shows. Never NULL. */
const char *portInputDeviceLabel(s32 dev)
{
    static char label[64];
    s32 slot;

    if (dev <= 0)
    {
        return "Mouse and Keyboard\n";
    }
    slot = portInputDeviceSlot(dev);
    if (slot < 0)
    {
        return "?\n";
    }
    if (s_PadRaphnet[slot] != 0)
    {
        SDL_snprintf(label, sizeof(label), "Raphnet Ch%d\n", s_PadRaphnet[slot]);
        return label;
    }
    if (s_Pads[slot] != NULL)
    {
        SDL_snprintf(label, sizeof(label), "%s\n", SDL_GetGamepadName(s_Pads[slot]));
    }
    else if (s_Joys[slot] != NULL)
    {
        SDL_snprintf(label, sizeof(label), "%s\n", SDL_GetJoystickName(s_Joys[slot]));
    }
    else
    {
        SDL_snprintf(label, sizeof(label), "P%d\n", slot + 1);
    }
    {   /* ASCII only: the font draws nothing for UTF-8 but measures
             * it wide, which clipped the name off the watch row. One '?' per
             * character, and the '\n' kept even when a long name was cut. */
        char *r = label;
        char *w = label;

        for (; *r != '\0' && *r != '\n'; r++)
        {
            const unsigned char ch = (unsigned char) *r;

            if (ch >= 0x80 && ch < 0xC0)
            {
                continue;   /* a continuation byte: its lead already became '?' */
            }
            *w++ = (ch >= 0x80) ? '?' : (char) ch;
        }
        if (w > label + sizeof(label) - 2)
        {
            w = label + sizeof(label) - 2;
        }
        *w++ = '\n';
        *w = '\0';
    }
    return label;
}

/** Raphnet adapters cannot be remapped; they keep the N64 control styles. */
s32 portInputDeviceIsRaphnet(s32 dev)
{
    s32 slot = portInputDeviceSlot(dev);

    return (slot >= 0) && (s_PadRaphnet[slot] != 0);
}

/**
 * 1 = this device is an N64 controller or derivative, so the N64 control styles
 * and bindings mean something on it.
 *
 * A raphnet adapter always is. Anything else must say so with the "n64" match
 * term on its layout line (shipped for NSO N64, 8BitDo 64, ModRetro M64 and the
 * two Standard layouts, whose C buttons sit on the right stick with no Look
 * stick). Last resort is inputIsN64Pad's name test, so an untagged pad that
 * calls itself N64 isn't mis-classed. Device 0 (keyboard and mouse) is never
 * N64. See docs/port/port-inputs-vs-n64-inputs.md.
 */
/* Can port mode turn this MAPPED pad at all? Port mode turns only from the Look
 * stick's X or the look_left / look_right rows, so a pad with no right stick
 * (single Joy-Con, SNES-style) would be unable to turn if the auto guess made
 * it port-driven. */
static int inputSlotCanTurn(int slot)
{
    return s_PadMap[slot][PM_LOOK_X].kind == 'a'
        || s_PadMap[slot][PM_LOOK_LEFT].kind != 0 || s_PadMap[slot][PM_LOOK_RIGHT].kind != 0;
}

/** The same question by PAD SLOT, which is what the game side has. */
s32 portInputPadIsN64(s32 slot)
{
    s32 why;

    if (slot < 0 || slot >= INPUT_MAX_PADS)
    {
        return 0;
    }
    /* An explicit n64 counts only while something occupies the slot (a leftover
     * setting must not make a keyboard-only player an N64 pad), and a raphnet
     * RAW slot is ALWAYS N64 regardless of padN_inputmode; saved values are
     * kept for the next device in the slot. */
    why = (s_PadRaphnet[slot] != 0) ? 1
        : (s_PadInputMode[slot] == 1) ? 4
        : (s_PadInputMode[slot] == 2 && inputSlotBusy(slot)) ? 5
        : (s_PadIsN64[slot] != 0 && inputSlotBusy(slot)) ? 2   /* the same occupancy rule: the tag
                                                                * outlives an unplug */
        : ((s_Pads[slot] != NULL) && s_PadNameN64[slot]) ? 3
        : ((s_Pads[slot] != NULL) && !inputSlotCanTurn(slot)) ? 6 : 0;

    { /* Log once per slot, with the reason, whether this pad is N64-styled or
       * port-driven: the routes (raphnet pin, "n64" layout tag, name test) are
       * not equivalent, and landing on the wrong side looks like "my pad no
       * longer works". */
        static s32 said[INPUT_MAX_PADS];   /* why + 1, so a change re-logs */
        static const char *const reason[7] = {
            "PORT-DRIVEN (guessed: no raphnet flag, no n64 layout tag, name has no 64)",
            "N64-class via the raphnet RAW flag (padN=raphnet<chan>; always N64, padN_inputmode ignored)",
            "N64-class via its layout's n64 tag",
            "N64-class via its SDL name",
            "PORT-DRIVEN because the player chose it (padN_inputmode=port)",
            "N64 control styles because the player chose it (padN_inputmode=n64)",
            "N64 control styles (guessed: no Look stick or look left/right bound, port mode could not turn)"
        };

        if (said[slot] != why + 1)
        {
            said[slot] = why + 1;
            portConLogf("ge: input: player %d is %s\n", (int) slot + 1, reason[why]);
        }
    }
    return (why != 0) && (why != 4);
}

/** -1 = auto (the save and the promotion decide), else 0..7 = 1.1 .. 2.4.
 * A P2 slot answers -1 here: it is somebody's second controller, not a
 * player with a style (portInputStyleRaw has the full code). */
s32 portInputStyleGet(s32 slot)
{
    const s32 s = *inputStyleCell(slot);

    return (s >= PAD_STYLE_P2_FIRST) ? -1 : s;
}

/** The stored code, -1 or 0..11, P2 variants included - for the menu. */
s32 portInputStyleRaw(s32 slot)
{
    return *inputStyleCell(slot);
}

/**
 * bondview2.c, the 2.x second-pad read: which pad index is player `playernum`'s
 * second controller for 2.x style family `fam` (0 = 2.1 .. 3 = 2.4)? The k-th
 * slot marked "2.xp2" for that family serves the k-th player on it, in slot
 * order, skipping the player's own slot; -1 = none marked, so use the console's
 * fixed port. */
s32 portInputSecondPadIndex(s32 playernum, s32 fam)
{
    extern s32 getPlayerCount(void);
    extern u32 get_player_control_style(s32 playernum);
    const s32 count = getPlayerCount();
    int slot;
    int k = 0;
    int rank = 0;
    int p;

    /* "the k-th player" counts only players ON this 2.x family (their own pick,
     * else the MP setup's style), not the raw player number, otherwise player
     * 2's only marked pad served nobody unless player 1 also had one. */
    for (p = 0; p < playernum && p < INPUT_MAX_PADS; p++)
    {
        s32 st = portInputStyleGet(p);

        if (st < 0 && count >= 2)
        {
            st = (s32) get_player_control_style(p);
        }
        if (st == (PAD_STYLE_P2_FIRST - 4) + fam)   /* 4 = 2.1, the first 2.x */
        {
            rank++;
        }
    }
    for (slot = 0; slot < INPUT_MAX_PADS; slot++)
    {
        /* never a SEATED player's pad: in MP slots 0..count-1 drive their
         * own Bonds, and a marked one would drive two players at once */
        if (slot >= count && slot != playernum && *inputStyleCell(slot) == PAD_STYLE_P2_FIRST + fam
            && inputSlotBusy(slot))
        {
            if (k == rank)
            {
                return slot;
            }
            k++;
        }
    }
    return -1;
}

/** The style's ini spelling: "auto" for -1, else "1.1" .. "2.4p2". */
const char *portInputStyleName(s32 code)
{
    return (code >= 0 && code < PAD_STYLE_COUNT) ? sPadStyleNames[code] : "auto";
}

/** ...and back: -1 for "auto" or anything unknown. */
s32 portInputStyleCode(const char *name)
{
    int i;

    for (i = 0; name != NULL && i < PAD_STYLE_COUNT; i++)
    {
        if (SDL_strcasecmp(name, sPadStyleNames[i]) == 0)
        {
            return i;
        }
    }
    return -1;
}

/** The menu DEVICE index of the pad in this slot, or -1 when empty (never 0:
  * the keyboard has no slot of its own).
 * MP setup and profiles think in slots, layout and style calls take devices;
 * don't keep the answer, it shifts on hotplug. */
s32 portInputSlotDevice(s32 slot)
{
    s32 d;

    for (d = 1; d < portInputDeviceCount(); d++)
    {
        if (portInputDeviceSlot(d) == slot)
        {
            return d;
        }
    }
    return -1;
}

/** By DEVICE index, for the menu: the full code, P2 variants included. */
s32 portInputDeviceStyleGet(s32 dev)
{
    return portInputStyleRaw(portInputDeviceSlot(dev));
}

/* by SLOT, for the device records too: the style cell and its own ini key */
void inputSlotStyleSet(int slot, int style)
{
    extern s32 portVideoIniSetKey(const char *key, const char *value);
    char key[20];

    *inputStyleCell(slot) = style;
    if (s_PadRaphnet[slot] >= 1 && s_PadRaphnet[slot] <= 2)
    {   /* the adapter's own key - the slot's padN_style stays the other device's */
        SDL_snprintf(key, sizeof(key), "raphnet%d_style", s_PadRaphnet[slot] - 1);
    }
    else
    {
        SDL_snprintf(key, sizeof(key), "pad%d_style", (int) slot + 1);
    }
    portVideoIniSetKey(key, (style < 0) ? "auto" : sPadStyleNames[style]);
}

void portInputDeviceStyleSet(s32 dev, s32 style)
{
    const s32 slot = portInputDeviceSlot(dev);

    if (slot < 0 || style < -1 || style >= PAD_STYLE_COUNT)
    {
        return;
    }
    inputSlotStyleSet(slot, style);
}

/**
 * The device picker's view of the choice above: 1 = this device is driven
 * by the N64 control styles right now, whether that was chosen or guessed.
 * dev 0 (mouse and keyboard) has no pad slot and is always port-driven.
 */
s32 portInputDeviceModeIsN64(s32 dev)
{
    const s32 slot = portInputDeviceSlot(dev);

    return (slot < 0) ? 0 : portInputPadIsN64(slot);
}

/**
 * The CHOICE alone, not the guess: padN_inputmode as the player set
 * it - 0 auto, 1 port, 2 n64. 0 for device 0 and for a raphnet, which is
 * always N64 whatever the key says. A profile stores only this.
 */
s32 portInputDeviceModeRaw(s32 dev)
{
    const s32 slot = portInputDeviceSlot(dev);

    return (slot < 0 || s_PadRaphnet[slot] != 0) ? 0 : s_PadInputMode[slot];
}

/** Set it, and remember it: padN_inputmode in midas.ini [input]. */
void portInputDeviceModeSet(s32 dev, s32 isN64)
{
    extern s32 portVideoIniSetKey(const char *key, const char *value);
    const s32 slot = portInputDeviceSlot(dev);
    char key[24];

    if (slot < 0)
    {
        return;
    }
    if (s_PadRaphnet[slot] != 0)
    {
        return;   /* a raphnet is always N64 (portInputPadIsN64) - the row cannot move it */
    }
    /* Always written as an EXPLICIT port/n64, never back to auto: the player
     * touching this row is the whole point - the guess does not get to
     * change its mind on the next launch. */
    s_PadInputMode[slot] = isN64 ? 2 : 1;
    SDL_snprintf(key, sizeof(key), "pad%d_inputmode", (int) slot + 1);
    portVideoIniSetKey(key, isN64 ? "n64" : "port");
}

/**
 * A map entry back into its midas.ini token ("b0", "a2+", "h0u", "-").
 * The inverse of inputParseMapToken; keep the two in step.
 */
void inputMapTokenText(const PadMapEntry *e, char *buf, int len)
{
    switch (e->kind)
    {
    case 'b':
        SDL_snprintf(buf, (size_t) len, "b%d", (int) e->idx);
        break;
    case 'a':
        SDL_snprintf(buf, (size_t) len, "a%d%c", (int) e->idx, (e->dir < 0) ? '-' : '+');
        break;
    case 'h':
        SDL_snprintf(buf, (size_t) len, "h%d%c", (int) e->idx,
                     (e->dir & SDL_HAT_UP) ? 'u' : (e->dir & SDL_HAT_DOWN) ? 'd'
                   : (e->dir & SDL_HAT_LEFT) ? 'l' : 'r');
        break;
    default:
        SDL_strlcpy(buf, "-", (size_t) len);
        break;
    }
}

/* ---- WHAT THE BUTTON IS CALLED ON THE PAD IN YOUR HANDS -------------------
 *
 * Bind rows show the name printed on the pad (A, Cross, Triangle), not SDL's
 * developer strings ("a", "leftshoulder") or raw indices ("b0"). The name
 * depends on the pad's FAMILY: SDL's "a" is A on Xbox, Cross on PlayStation,
 * and B on Nintendo (A and B are mirrored), and naming the wrong button is
 * worse than showing "b0".
 *
 * This is the single copy of the table; the launcher probe's printer calls it
 * too, so the two can't drift.
 */
int inputPadStyle(SDL_Gamepad *gc)
{
    SDL_GamepadType t = gc ? SDL_GetGamepadType(gc) : SDL_GAMEPAD_TYPE_STANDARD;

    if (t == SDL_GAMEPAD_TYPE_PS3 || t == SDL_GAMEPAD_TYPE_PS4 || t == SDL_GAMEPAD_TYPE_PS5)
    {
        return PADSTYLE_PS;
    }
    if (t == SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO
        || t == SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_LEFT
        || t == SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_RIGHT
        || t == SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_PAIR)
    {
        return PADSTYLE_NINTENDO;
    }
    return PADSTYLE_XBOX;
}

/** What this pad calls that button, or NULL when even SDL has no name. */
const char *inputPadButtonName(int style, SDL_GamepadButton b)
{
    /* SDL3 buttons are POSITIONAL (SOUTH/EAST/WEST/NORTH), so a Nintendo
     * pad's south button is its "B": the A/B and X/Y mirror below is always
     * right (SDL2's by-label default and its hint are gone). */
    switch (b)
    {
    case SDL_GAMEPAD_BUTTON_SOUTH:
        return (style == PADSTYLE_PS) ? "Cross" : (style == PADSTYLE_NINTENDO) ? "B" : "A";
    case SDL_GAMEPAD_BUTTON_EAST:
        return (style == PADSTYLE_PS) ? "Circle" : (style == PADSTYLE_NINTENDO) ? "A" : "B";
    case SDL_GAMEPAD_BUTTON_WEST:
        return (style == PADSTYLE_PS) ? "Square" : (style == PADSTYLE_NINTENDO) ? "Y" : "X";
    case SDL_GAMEPAD_BUTTON_NORTH:
        return (style == PADSTYLE_PS) ? "Triangle" : (style == PADSTYLE_NINTENDO) ? "X" : "Y";
    case SDL_GAMEPAD_BUTTON_BACK:
        return (style == PADSTYLE_PS) ? "Share" : (style == PADSTYLE_NINTENDO) ? "Minus" : "Back";
    case SDL_GAMEPAD_BUTTON_GUIDE:
        return (style == PADSTYLE_PS) ? "PS" : (style == PADSTYLE_NINTENDO) ? "Home" : "Guide";
    case SDL_GAMEPAD_BUTTON_START:
        return (style == PADSTYLE_PS) ? "Options" : (style == PADSTYLE_NINTENDO) ? "Plus" : "Start";
    case SDL_GAMEPAD_BUTTON_LEFT_STICK:
        return (style == PADSTYLE_PS) ? "L3" : "L stick click";
    case SDL_GAMEPAD_BUTTON_RIGHT_STICK:
        return (style == PADSTYLE_PS) ? "R3" : "R stick click";
    case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER:
        return (style == PADSTYLE_PS) ? "L1" : (style == PADSTYLE_NINTENDO) ? "L" : "LB";
    case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER:
        return (style == PADSTYLE_PS) ? "R1" : (style == PADSTYLE_NINTENDO) ? "R" : "RB";
    case SDL_GAMEPAD_BUTTON_DPAD_UP:    return "D-Pad Up";
    case SDL_GAMEPAD_BUTTON_DPAD_DOWN:  return "D-Pad Down";
    case SDL_GAMEPAD_BUTTON_DPAD_LEFT:  return "D-Pad Left";
    case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: return "D-Pad Right";
    /* not SDL's developer strings "misc1" / "paddle1" / "touchpad".
     * SDL's RIGHT_PADDLE1, LEFT_PADDLE1, RIGHT_PADDLE2, LEFT_PADDLE2 are the
     * Elite's P1, P3, P2, P4. */
    case SDL_GAMEPAD_BUTTON_MISC1:
        return (style == PADSTYLE_PS) ? "Mic" : (style == PADSTYLE_NINTENDO) ? "Capture" : "Share";
    case SDL_GAMEPAD_BUTTON_RIGHT_PADDLE1:  return "P1";
    case SDL_GAMEPAD_BUTTON_LEFT_PADDLE1:  return "P3";
    case SDL_GAMEPAD_BUTTON_RIGHT_PADDLE2:  return "P2";
    case SDL_GAMEPAD_BUTTON_LEFT_PADDLE2:  return "P4";
    case SDL_GAMEPAD_BUTTON_TOUCHPAD: return "Touchpad";
    default:
        return SDL_GetGamepadStringForButton(b);
    }
}

/** What this pad calls that axis pushed that way. `dir` < 0 = left / up. */
const char *inputPadAxisName(int style, SDL_GamepadAxis a, int dir)
{
    switch (a)
    {
    case SDL_GAMEPAD_AXIS_LEFTX:  return (dir < 0) ? "L stick Left" : "L stick Right";
    case SDL_GAMEPAD_AXIS_LEFTY:  return (dir < 0) ? "L stick Up"   : "L stick Down";
    case SDL_GAMEPAD_AXIS_RIGHTX: return (dir < 0) ? "R stick Left" : "R stick Right";
    case SDL_GAMEPAD_AXIS_RIGHTY: return (dir < 0) ? "R stick Up"   : "R stick Down";
    case SDL_GAMEPAD_AXIS_LEFT_TRIGGER:
        return (style == PADSTYLE_PS) ? "L2" : (style == PADSTYLE_NINTENDO) ? "ZL" : "LT";
    case SDL_GAMEPAD_AXIS_RIGHT_TRIGGER:
        return (style == PADSTYLE_PS) ? "R2" : (style == PADSTYLE_NINTENDO) ? "ZR" : "RT";
    default:
        return SDL_GetGamepadStringForAxis(a);
    }
}

/**
 * The SDL control name for a map entry ("a", "leftshoulder", "lefttrigger+"):
 * the machine form, used so a saved layout can be resolved onto a DIFFERENT pad
 * of the same family (raw tokens would pin it to one device). 0 = no SDL name;
 * the caller writes the raw token.
 */
int inputMapEntrySdlName(int slot, const PadMapEntry *e, char *buf, int len)
{
    SDL_Gamepad *gc = s_Pads[slot];
    int i;

    if (gc == NULL || e->kind == 0)
    {
        return 0;
    }
    if (e->kind == 'b')
    {
        for (i = 0; i < SDL_GAMEPAD_BUTTON_COUNT; i++)
        {
            PadBind b = inputPadBindButton(gc, (SDL_GamepadButton) i);
            if (b.bindType == SDL_GAMEPAD_BINDTYPE_BUTTON && b.value.button == e->idx)
            {
                const char *n = SDL_GetGamepadStringForButton((SDL_GamepadButton) i);
                if (n != NULL)
                {
                    SDL_strlcpy(buf, inputSwitchLabelToken(gc, n), (size_t) len);
                    return 1;
                }
            }
        }
        for (i = 0; i < SDL_GAMEPAD_AXIS_COUNT; i++)
        {   /* a trigger SDL maps to a raw BUTTON ("lefttrigger:b8"): save it by
                     * name, or a b8 lands on whatever b8 is on the next pad */
            PadBind b = inputPadBindAxis(gc, (SDL_GamepadAxis) i);
            if (b.bindType == SDL_GAMEPAD_BINDTYPE_BUTTON && b.value.button == e->idx)
            {
                const char *n = SDL_GetGamepadStringForAxis((SDL_GamepadAxis) i);
                if (n != NULL)
                {
                    SDL_snprintf(buf, (size_t) len, "%s+", n);
                    return 1;
                }
            }
        }
        return 0;
    }
    if (e->kind == 'a')
    {
        for (i = 0; i < SDL_GAMEPAD_AXIS_COUNT; i++)
        {
            PadBind b = inputPadBindAxis(gc, (SDL_GamepadAxis) i);
            if (b.bindType == SDL_GAMEPAD_BINDTYPE_AXIS && b.value.axis == e->idx)
            {
                const char *n = SDL_GetGamepadStringForAxis((SDL_GamepadAxis) i);
                const int d = inputAxisInverted(gc, (SDL_GamepadAxis) i) ? -e->dir : e->dir; /* honour '~' inverted axes */
                if (n != NULL)
                {
                    SDL_snprintf(buf, (size_t) len, "%s%c", n, (d < 0) ? '-' : '+');
                    return 1;
                }
            }
        }
        return 0;
    }
    if (e->kind == 'h')
    {   /* a hat d-pad by its SDL name: a saved "h0u" did nothing on a pad
             * whose d-pad is buttons (e.g. a DualSense under HIDAPI) */
        for (i = 0; i < SDL_GAMEPAD_BUTTON_COUNT; i++)
        {
            PadBind b = inputPadBindButton(gc, (SDL_GamepadButton) i);
            if (b.bindType == SDL_GAMEPAD_BINDTYPE_HAT && b.value.hat.hat == e->idx
                && (b.value.hat.hat_mask & e->dir) != 0)
            {
                const char *n = SDL_GetGamepadStringForButton((SDL_GamepadButton) i);
                if (n != NULL)
                {
                    SDL_strlcpy(buf, n, (size_t) len);
                    return 1;
                }
            }
        }
        return 0;
    }
    return 0;
}

/**
 * The friendly name of a map entry, walked back from its raw joystick index
 * through the pad's SDL mapping ("a", "leftshoulder"...), so players don't read
 * "b0". Returns 0 when no name is available and the caller should fall back to
 * the raw token.
 */
static int inputMapEntryFriendly(int slot, const PadMapEntry *e, char *buf, int len)
{
    SDL_Gamepad *gc = s_Pads[slot];
    int i;

    if (gc == NULL || e->kind == 0)
    {
        return 0;
    }
    if (e->kind == 'b')
    {
        for (i = 0; i < SDL_GAMEPAD_BUTTON_COUNT; i++)
        {
            PadBind b = inputPadBindButton(gc, (SDL_GamepadButton) i);
            if (b.bindType == SDL_GAMEPAD_BINDTYPE_BUTTON && b.value.button == e->idx)
            {
                const char *n = inputPadButtonName(inputPadStyle(gc), (SDL_GamepadButton) i);
                if (n != NULL)
                {
                    SDL_strlcpy(buf, n, (size_t) len);
                    return 1;
                }
            }
        }
        for (i = 0; i < SDL_GAMEPAD_AXIS_COUNT; i++)
        {   /* a trigger SDL maps to a raw button (8BitDo N64 / SN30 Pro on
                     * Linux, "lefttrigger:b8"): RT / ZR, not "b8" */
            PadBind b = inputPadBindAxis(gc, (SDL_GamepadAxis) i);
            if (b.bindType == SDL_GAMEPAD_BINDTYPE_BUTTON && b.value.button == e->idx)
            {
                const char *n = inputPadAxisName(inputPadStyle(gc), (SDL_GamepadAxis) i, 1);
                if (n != NULL)
                {
                    SDL_strlcpy(buf, n, (size_t) len);
                    return 1;
                }
            }
        }
        return 0;
    }
    if (e->kind == 'a')
    {
        for (i = 0; i < SDL_GAMEPAD_AXIS_COUNT; i++)
        {
            PadBind b = inputPadBindAxis(gc, (SDL_GamepadAxis) i);
            if (b.bindType == SDL_GAMEPAD_BINDTYPE_AXIS && b.value.axis == e->idx)
            {   /* the NAME already says which way ("L stick Up"), so no +/-;
                             * an inverted ('~') axis names the other end */
                const int d = inputAxisInverted(gc, (SDL_GamepadAxis) i) ? -e->dir : e->dir;
                const char *n = inputPadAxisName(inputPadStyle(gc), (SDL_GamepadAxis) i, d);
                if (n != NULL)
                {
                    SDL_strlcpy(buf, n, (size_t) len);
                    return 1;
                }
            }
        }
        return 0;
    }
    if (e->kind == 'h')
    {   /* a hat IS the D-pad on every pad that has one */
        SDL_snprintf(buf, (size_t) len, "D-Pad %s",
                (e->dir & SDL_HAT_UP) ? "Up" : (e->dir & SDL_HAT_DOWN) ? "Down"
              : (e->dir & SDL_HAT_LEFT) ? "Left" : "Right");
        return 1;
    }
    return 0;
}

/**
 * What device `dev` has bound to the control named `name` (an sPadMapNames
 * entry), as display text. 0 = there is no such control for this device.
 * Alternates are appended, so "b0 b4" means either button fires it.
 */
/* The digital move_* / look_* rows and the analog stick_x/y / look_x/y rows are
 * one control to the player: capturing an AXIS on a movement row binds the
 * stick row with that direction (so the stick stays analog), while a button or
 * hat stays digital. */
int inputDigitalRowStick(const char *name, int *stickPm, int *flip)
{
    static const struct { const char *row; int pm; int flip; } tab[] = {
        { "move_up",    PM_STICK_Y, 0 }, { "move_down",  PM_STICK_Y, 1 },
        { "move_right", PM_STICK_X, 0 }, { "move_left",  PM_STICK_X, 1 },
        { "look_up",    PM_LOOK_Y,  0 }, { "look_down",  PM_LOOK_Y,  1 },
        { "look_right", PM_LOOK_X,  0 }, { "look_left",  PM_LOOK_X,  1 },
    };
    size_t i;

    for (i = 0; i < sizeof(tab) / sizeof(tab[0]); i++)
    {
        if (SDL_strcmp(name, tab[i].row) == 0)
        {
            *stickPm = tab[i].pm;
            *flip = tab[i].flip;
            return 1;
        }
    }
    return 0;
}

/* sPadMapNames index of a control name, -1 if there is no such row */
int inputPmIndex(const char *name)
{
    int i;

    for (i = 0; i < PM_COUNT; i++)
    {
        if (SDL_strcmp(name, sPadMapNames[i]) == 0)
        {
            return i;
        }
    }
    return -1;
}

/* "a3-" -> "a3+" and back; anything that is not an axis token is left alone */
void inputAxisTokenFlip(char *tok)
{
    size_t n = SDL_strlen(tok);

    if (n > 1 && tok[0] == 'a' && (tok[n - 1] == '+' || tok[n - 1] == '-'))
    {
        tok[n - 1] = (tok[n - 1] == '+') ? '-' : '+';
    }
}

/* 1 = raw-fallback entry i does nothing on this device (a button, hat or axis
 * it lacks; axes 2/3 are Look only with four axes). The readback and seed both
 * drop these, so a sparse pad shows no phantom rows and the text doesn't change
 * after the first rebind. */
int inputRawFallbackLacks(int slot, SDL_Joystick *joy, int i)
{
    PadMapEntry e = { 0, 0, 0 };

    inputParseMapToken(sPadRawFallback[i], &e);
    return (e.kind == 'b' && e.idx >= SDL_GetNumJoystickButtons(joy))
        || (e.kind == 'h' && e.idx >= SDL_GetNumJoystickHats(joy))
        || (e.kind == 'a' && e.idx >= SDL_GetNumJoystickAxes(joy))
        || ((i == PM_LOOK_X || i == PM_LOOK_Y) && SDL_GetNumJoystickAxes(joy) < 4)
        /* the fallback's calibrated and raw stick modes return before the
         * Look stick is committed: axes 2/3 are C buttons only there, and
         * seeding a2+/a3- would make the first rebind twin-stick */
        || ((i == PM_LOOK_X || i == PM_LOOK_Y)
            && ((s_PadStickMode[slot] == STICKMODE_CALIBRATED && s_PadCalibSet[slot])
                || s_PadStickMode[slot] == STICKMODE_RAW));
}

s32 portInputDeviceBindText(s32 dev, const char *name, char *buf, s32 len)
{
    s32 slot = portInputDeviceSlot(dev);
    int i;
    int a;
    int used = 0;
    PadMapEntry fb[PM_COUNT];
    const PadMapEntry *map;

    if (slot < 0 || name == NULL || buf == NULL || len <= 0)
    {
        return 0;
    }
    map = s_PadMap[slot];
    if (s_PadRaphnet[slot] == 0 && s_Pads[slot] == NULL && s_Joys[slot] != NULL
        && !s_PadMapCustom[slot])
    {
        /* no SDL mapping and no padN_ keys: s_PadMap is empty and
         * portInputPadMerge drives this device through its fixed raw
         * fallback, so read THAT back - what the launcher's padmap line
         * prints and what a first rebind would seed */
        SDL_memset(fb, 0, sizeof(fb));
        for (i = 0; i < PM_UNBOUND_FIRST; i++)
        {
            if (!inputRawFallbackLacks(slot, s_Joys[slot], i))
            {
                inputParseMapToken(sPadRawFallback[i], &fb[i]);
            }
        }
        map = fb;
    }
    buf[0] = '\0';
    for (i = 0; i < PM_COUNT; i++)
    {
        char tok[32];
        int spm, flip;

        if (SDL_strcmp(name, sPadMapNames[i]) != 0)
        {
            continue;
        }
        if (map[i].kind != 0)
        {
            if (!inputMapEntryFriendly(slot, &map[i], tok, sizeof(tok)))
            {
                inputMapTokenText(&map[i], tok, sizeof(tok));
            }
            used += SDL_snprintf(buf + used, (size_t) (len - used), "%s", tok);
        }
        for (a = 0; a < PM_MAX_ALT && used < len - 1; a++)
        {
            if (s_PadMapAlt[slot][i][a].kind == 0)
            {
                continue;
            }
            if (!inputMapEntryFriendly(slot, &s_PadMapAlt[slot][i][a], tok, sizeof(tok)))
            {
                inputMapTokenText(&s_PadMapAlt[slot][i][a], tok, sizeof(tok));
            }
            used += SDL_snprintf(buf + used, (size_t) (len - used), " %s", tok);
        }
        if (inputDigitalRowStick(name, &spm, &flip) && map[spm].kind == 'a' && used < len - 1)
        {   /* the stick moves you on this row too (or instead): show it
                     * after the digital tokens, so both binds are displayed */
            PadMapEntry e = map[spm];

            if (flip)
            {
                e.dir = -e.dir;
            }
            if (!inputMapEntryFriendly(slot, &e, tok, sizeof(tok)))
            {
                inputMapTokenText(&e, tok, sizeof(tok));
            }
            used += SDL_snprintf(buf + used, (size_t) (len - used), "%s%s", (used > 0) ? " " : "", tok);
        }
        if (buf[0] == '\0')
        {
            SDL_strlcpy(buf, "unbound", (size_t) len);
        }
        return 1;
    }
    return 0;
}

#include "port_input.h"

/* PLAYER 1'S LAST DEVICE (Murk 2026-12-13: "If I use an N64 controller then use a mouse it still
 * shows an N64 controller"): with a pad in slot 0 and the keyboard and mouse not muted, both drive
 * player 1, so the icon follows whichever was touched last. -1 = neither yet (the assignment says). */
static s32 s_P1LastKbm = -1;
/* ...and for the pad's rumble, which of the two was last PRESSED (a button, a trigger, a key or a
 * mouse button going down). Presses, not holds or mouse travel: a held stick, a nudged mouse or
 * a key something keeps down must not decide it (Murk 2026-12-14: after a shot from the mouse the
 * pad's own shots stayed still). */
static s32 s_P1PressKbm = 0;
static s32 s_P1PadWas, s_P1KeysWas;
static u32 s_P1MouseWas;

/** once a pad poll (input_pc.c portInputPollTick): which of the two player 1 is touching */
void inputDevKindPollTick(void)
{
    extern s32 portInputSlotAnyButtonDown(s32 slot);
    int pad = portInputSlotAnyButtonDown(0) != 0;
    int kbm = 0;

    if (!pad && s_PadRaphnet[0] != 0)
    {
        u16 btn = 0;
        s8 x = 0, y = 0;

        pad = portRaphnetPoll(s_PadRaphnet[0] - 1, &btn, &x, &y) == 1 && (x > 30 || x < -30 || y > 30 || y < -30);
    }
    else if (!pad && s_Pads[0] != NULL)
    {
        int a;

        for (a = SDL_GAMEPAD_AXIS_LEFTX; a <= SDL_GAMEPAD_AXIS_RIGHTY; a++)
        {
            const int v = SDL_GetGamepadAxis(s_Pads[0], (SDL_GamepadAxis) a);

            pad |= (v > 14000 || v < -14000);
        }
    }
    if (!portInputP1KbmMuted() && !portInputSlotHasKeyboard(1) && !portInputSlotHasKeyboard(2) && !portInputSlotHasKeyboard(3))
    {   /* (a split-screen player's own keyboard is not player 1's) */
        int n = 0, i;
        const bool *keys = SDL_GetKeyboardState(&n);

        int held = 0;

        kbm = (s_MouseButtons != 0) || s_MouseAccDX != 0 || s_MouseAccDY != 0;
        for (i = 0; keys != NULL && i < n; i++)
        {
            held += keys[i] ? 1 : 0;
        }
        kbm |= (held != 0);
        if ((s_MouseButtons & ~s_P1MouseWas) != 0 || held > s_P1KeysWas)
        {
            s_P1PressKbm = 1;
        }
        s_P1MouseWas = s_MouseButtons;
        s_P1KeysWas = held;
    }
    {
        const int down = portInputSlotAnyButtonDown(0) != 0;

        if (down && !s_P1PadWas)
        {
            s_P1PressKbm = 0;   /* (after the keys: pressed in one poll, the pad it is) */
        }
        s_P1PadWas = down;
    }
    if (pad != kbm)
    {
        s_P1LastKbm = kbm;
    }
}

/** Player 1 is on the mouse and keyboard right now, with a pad also in slot 0 (Murk 2026-12-14:
 * "when a mouse fires, the controller doesn't rumble"): the last press was a key or a mouse
 * button, not something on the pad. input_pc.c portInputRumble and input_padfx.c's trigger pulse
 * keep the pad still on it. */
int inputP1OnKbm(void)
{
    if (portInputP1KbmMuted() || portInputSlotHasKeyboard(1) || portInputSlotHasKeyboard(2) || portInputSlotHasKeyboard(3))
    {
        return 0;
    }
    return s_P1PressKbm;
}

/** What local player `slot` plays on (port_input.h PORT_DEV_*): the keyboard and mouse, a pad on
 * the N64 control styles, or a pad on the port's own. 0 = an empty slot past player 1. */
s32 portInputSlotKind(s32 slot)
{
    s32 dev;

    if (slot == 0 && !portInputP1KbmMuted() && inputSlotBusy(0) && s_P1LastKbm >= 0)
    {   /* both drive player 1: the one it used last */
        if (s_P1LastKbm)
        {
            return PORT_DEV_KBM;
        }
    }
    else if (slot == 0 && portInputP1Device() == 0 && !portInputP1KbmMuted())
    {
        return PORT_DEV_KBM;
    }
    if (slot > 0 && portInputSlotHasKeyboard(slot))
    {
        return PORT_DEV_KBM;
    }
    dev = portInputSlotDevice(slot);
    if (dev < 0)
    {
        return (slot == 0) ? PORT_DEV_KBM : 0;
    }
    return portInputDeviceModeIsN64(dev) ? PORT_DEV_N64 : PORT_DEV_CON;
}
