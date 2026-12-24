/**
 * input_assign.c - who is player 1, which device sits in which slot, and assigning a device
 * to a player by pressing a button on it.
 * Split out of input_pc.c; the shared state and helpers are in input_internal.h.
 */
#include "input_internal.h"

static int inputSlotOpenToAuto(int slot, const u8 *claimed, const SDL_JoystickID *ids, int njoys);

/* ---- WHO IS PLAYER 1 ------------------------------------------------------
 *
 * Keyboard and mouse are always player 1: videoGetPad fills pad 0 from the
 * midas.ini binds every poll and the slot-0 controller is merged on top, so the
 * keyboard keeps working in every menu. That matters for a player whose
 * controller the defaults don't map: they can still reach rebinding.
 *
 * What this decides is WHICH PAD is player 1 when several are connected. The
 * first pad to press anything during the intro (the press that skips a logo)
 * takes slot 0; other pads keep their slots and the previous player-1 pad drops
 * to the first free slot (normally a swap).
 *
 *  - It is a RAW button scan, not the mapped N64 mask, so an exotic pad with no usable map can
 *    still claim player 1 and go rebind.
 *  - The move is done by requesting a reassign (pass 0 of inputAssignSlotsEx pins the claimer),
 *    not by swapping per-slot arrays. Identical controllers are told apart by SDL instance id.
 *  - The reassign runs from portInputP1ClaimWindow on the frontend tick, NEVER from the pad poll:
 *    reopening controllers under portInputPadMerge would pull its handle out from under it.
 *
 * Once per run, and never when midas.ini pins pad1. The intro is the only moment
 * with no match in progress, which is why slots are never renumbered later.
 */
static int s_P1Window;                      /* the intro is up: a press may claim slot 0 */
static int s_P1Claimed;                     /* settled for this run */
static int s_P1Device;                      /* 0 = keyboard and mouse, else pad slot + 1 */
static SDL_JoystickID s_P1Instance = -1;    /* the claimer, for pass 0 of the assignment */
static SDL_JoystickID s_P1Pending = -1;     /* claimed in the poll, reassigned on the menu tick */
static int s_P1PendingRaphnet;              /* ...or a RAW channel + 1 did (s_P1Pending = -2 then) */
static int s_RaphnetClaimChan = -1;         /* pass 1b hands this channel out first, once */
/* inputRaphnetRecheck: the next look, and how many more
 * probes of an adapter that is NOT open yet (a HID enumeration each) we
 * spend before waiting for the next hotplug ADDED */
unsigned s_RaphnetRecheckAt;
int s_RaphnetOpenTries = 5;

/** 0 = keyboard and mouse is Player 1; otherwise the pad slot that claimed it, + 1. */
s32 portInputP1Device(void)
{
    return s_P1Device;
}

/**
 * 1 = the keyboard and mouse must NOT drive player 1 right now: only when
 * p1_hybrid is off AND a pad actually owns player 1, so the only input device
 * is never muted. The caller (video.c) asks only while gameplay is live.
 */
s32 portInputP1KbmMuted(void)
{
    /* and the pad is still THERE: an unplugged claimer leaves s_P1Device set
     * with slot 0 empty, and that must not mute the only input left */
    return !s_OptP1Hybrid && s_P1Device != 0 && inputSlotBusy(0);
}

/** Anything at all held on this slot's device - buttons, hat, triggers. */
static int inputSlotAnyButtonDown(int slot)
{
    int i;

    if (slot < 0 || slot >= INPUT_MAX_PADS)
    {
        return 0;
    }
    if (s_PadRaphnet[slot] != 0)
    {   /* a RAW channel: the adapter's own poll, so raphnet buttons
             * can skip intros too */
        u16 btn = 0;

        return portRaphnetPoll(s_PadRaphnet[slot] - 1, &btn, NULL, NULL) == 1 && btn != 0;
    }
    if (s_Pads[slot] != NULL)
    {
        for (i = 0; i < SDL_GAMEPAD_BUTTON_COUNT; i++)
        {
            if (SDL_GetGamepadButton(s_Pads[slot], (SDL_GamepadButton) i))
            {
                return 1;
            }
        }
        if (SDL_GetGamepadAxis(s_Pads[slot], SDL_GAMEPAD_AXIS_LEFT_TRIGGER) > 16384
            || SDL_GetGamepadAxis(s_Pads[slot], SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) > 16384)
        {
            return 1;
        }
        return 0;
    }
    if (s_Joys[slot] != NULL)
    {
        const int n = SDL_GetNumJoystickButtons(s_Joys[slot]);

        for (i = 0; i < n; i++)
        {
            if (SDL_GetJoystickButton(s_Joys[slot], i))
            {
                return 1;
            }
        }
        for (i = 0; i < SDL_GetNumJoystickHats(s_Joys[slot]); i++)
        {
            if (SDL_GetJoystickHat(s_Joys[slot], i) != SDL_HAT_CENTERED)
            {
                return 1;
            }
        }
    }
    return 0;
}

/**
 * Called from the pad poll for each slot. Only RECORDS the claim - see the
 * block comment for why the reassign cannot happen here.
 */
void inputP1ClaimPoll(int slot)
{
    if (s_P1Claimed || !s_P1Window || s_P1Pending != -1)
    {
        return;
    }
    if (!inputSlotAnyButtonDown(slot))
    {
        return;
    }
    /* a RAW channel has no SDL instance: remember the channel instead, and
     * mark the pending claim with a value that is not -1 */
    s_P1PendingRaphnet = s_PadRaphnet[slot];
    s_P1Pending = s_PadRaphnet[slot] ? -2 : s_PadInstance[slot];
    portConLogf("ge: input: player 1 = the pad in slot %d (it pressed something during the intro)\n", slot + 1);
}

/**
 * The frontend says whether the intro is on screen, and this is where a claim
 * recorded by the poll is acted on. Closing the window settles the question:
 * nobody touched a pad, so player 1 is the keyboard and mouse it already was.
 */

void portInputP1ClaimWindow(s32 open)
{
    s_P1Window = (open != 0);

    if (s_P1Pending != -1 && !s_P1Claimed)
    {
        const SDL_JoystickID want = s_P1Pending;
        const int rn = s_P1PendingRaphnet;
        SDL_JoystickID ids[INPUT_MAX_DEVICES];
        const int njoys = inputJoyList(ids, INPUT_MAX_DEVICES);
        int slot;

        s_P1Pending = -1;
        s_P1PendingRaphnet = 0;
        s_P1Claimed = 1;
        /* the pad that spoke IS player 1 for this session: the watch's
         * Control tab and the folder's sheet show it (p1_view), where they
         * would otherwise show the keyboard it shares slot 1 with. Live only,
         * like every pin the game makes. */
        s_OptP1View = 1;

        if (rn != 0)
        {   /* a RAW channel claimed: it lands in slot 0 by being handed out
             * FIRST in pass 1b of the reassign (s_RaphnetClaimChan), unless
             * slot 0 is pinned to something else */
            for (slot = 0; slot < INPUT_MAX_PADS; slot++)
            {
                if (s_PadRaphnet[slot] != rn)
                {
                    continue;
                }
                if (slot == 0)
                {
                    s_P1Device = 1;
                    return;
                }
                if (!inputSlotOpenToAuto(0, NULL, ids, njoys))
                {
                    portConLogf("ge: input: midas.ini pins pad1=%s, so the claiming pad stays in slot %d\n",
                            s_OptPadAssign[0], slot + 1);
                    return;
                }
                if (SDL_strncasecmp(s_OptPadAssign[slot], "raphnet", 7) == 0
                    && SDL_atoi(s_OptPadAssign[slot] + 7) == rn - 1)
                {   /* pinned to ITS slot: the reassign's pass 1 puts it straight
                                     * back there, so do not claim (or log) a move */
                    portConLogf("ge: input: pad%d=%s pins the claiming pad, so it stays in slot %d\n",
                            slot + 1, s_OptPadAssign[slot], slot + 1);
                    return;
                }
                s_RaphnetClaimChan = rn - 1;
                inputAssignSlotsEx(1);
                s_P1Device = 1;
                portConLogf("ge: input: moved raphnet ch%d to player 1\n", rn - 1);
                return;
            }
            return;
        }

        for (slot = 0; slot < INPUT_MAX_PADS; slot++)
        {
            /* an empty or raphnet slot keeps a stale (or zero) instance id
             * that a real pad's id can equal: occupied SDL slots only */
            if ((s_Pads[slot] == NULL && s_Joys[slot] == NULL) || s_PadInstance[slot] != want)
            {
                continue;
            }
            if (slot == 0)
            {
                s_P1Device = 1;
                return;   /* already player 1: nothing to move */
            }
            if (!inputSlotOpenToAuto(0, NULL, ids, njoys))
            {
                portConLogf("ge: input: midas.ini pins pad1=%s, so the claiming pad stays in slot %d\n",
                        s_OptPadAssign[0], slot + 1);
                return;
            }
            s_P1Instance = want;
            inputAssignSlotsEx(1);
            s_P1Device = 1;
            portConLogf("ge: input: moved it to player 1; the pad that was player 1 takes the first free slot (normally the one it left), the rest stay put\n");
            return;
        }
        return;
    }
    if (!s_P1Window && !s_P1Claimed)
    {
        s_P1Claimed = 1;   /* the intro is over and no pad spoke up */
        portConLogf("ge: input: player 1 = keyboard and mouse (no pad pressed anything during the intro)\n");
    }
}

/**
 * (Re)assign every device to an N64 pad slot per midas.ini pad1..pad4: GUID pins
 * claim first, "auto" slots take the rest in system order, "none" slots stay
 * free. Runs at init and on every hotplug add/remove. (INPUT_MAX_DEVICES is
 * with inputJoyList above.)
 */

/* A pin to a device that is not connected must not lock the slot: such a slot
 * is open to the auto passes and the intro claim (marked in s_PadPinFallback),
 * and the fallback is evicted when the pinned device arrives; "none" is never
 * open. */
static u8 s_PadPinFallback[INPUT_MAX_PADS];

int inputPinIsAuto(int slot)
{
    return s_OptPadAssign[slot][0] == '\0' || SDL_strcasecmp(s_OptPadAssign[slot], "auto") == 0;
}

/* With DirectInput and WGI both off (WGI defaults off under the Steam
 * overlay) no Windows backend lists the raphnet's generic HID face, so "SDL
 * has shown the adapter" can never be true: probe the RAW path anyway
 * (raphnet.c throttles a miss, RN_RETRY_MS). */
static int inputRaphnetBlind(void)
{
    int blind = 0;

#ifdef _WIN32
    blind = !SDL_GetHintBoolean(SDL_HINT_JOYSTICK_DIRECTINPUT, true)
#ifdef SDL_HINT_JOYSTICK_WGI
            && !SDL_GetHintBoolean(SDL_HINT_JOYSTICK_WGI, true)
#endif
            ;
#endif
    return blind;
}

/** Is the device padN= names connected and free right now? `claimed` may be NULL. */
static int inputPinPresent(int slot, const u8 *claimed, const SDL_JoystickID *ids, int njoys)
{
    char want[48];
    char *hash;
    int jidx;
    int occ = 0;
    int total = 0;
    int avail = 0;

    SDL_strlcpy(want, s_OptPadAssign[slot], sizeof(want));
    if (SDL_strncasecmp(want, "raphnet", 7) == 0)
    {
        int seen = 0;

        /* the RAW probe costs a HID enumeration: only once SDL has shown the adapter */
        for (jidx = 0; jidx < njoys; jidx++)
        {
            if (inputDeviceIsRaphnetClass(ids[jidx]))
            {
                seen = 1;
            }
        }
        /* blind as pass 1b is: under Steam a pin pass 1 honoured read as
         * absent, and the intro claim took its slot */
        return (seen || inputRaphnetBlind()) && portRaphnetAvailable()
            && portRaphnetPoll(SDL_atoi(want + 7), NULL, NULL, NULL) == 1;
    }
    hash = SDL_strchr(want, '#');
    if (hash != NULL)
    {
        occ = SDL_atoi(hash + 1);
        *hash = '\0';
    }
    for (jidx = 0; jidx < njoys; jidx++)
    {
        char g[40];

        SDL_GUIDToString(SDL_GetJoystickGUIDForID(ids[jidx]), g, sizeof(g));
        if (SDL_strcasecmp(g, want) == 0)
        {
            total++;
            avail |= (claimed == NULL || !claimed[jidx]);
        }
    }
    /* "guid#n" with n or fewer of that model connected: the full pass 1
     * honours only the n-th, so the pin cannot be met and the slot must stay
     * open, not locked empty */
    return avail && total > occ;
}

/** 1 = an auto device (or the intro claim) may have this slot: no pin, or a pin to nothing. */
static int inputSlotOpenToAuto(int slot, const u8 *claimed, const SDL_JoystickID *ids, int njoys)
{
    if (inputPinIsAuto(slot))
    {
        return 1;
    }
    if (SDL_strcasecmp(s_OptPadAssign[slot], "none") == 0)
    {
        return 0;
    }
    return !inputPinPresent(slot, claimed, ids, njoys);
}

/** An auto device just took `slot`: say so once if it is somebody's pinned slot. */
static void inputNoteFallback(int slot)
{
    if (!inputPinIsAuto(slot))
    {
        s_PadPinFallback[slot] = 1;
        portConLogf("ge: input: pad%d=%s is not connected - player %d is open to the other pads until it is\n",
                slot + 1, s_OptPadAssign[slot], slot + 1);
    }
}

/* full = 1: close every slot and reassign from scratch (init).
 * full = 0: leave occupied slots alone, only fill empty ones (hotplug). */
/**
 * 1 = device jidx is the Windows.Gaming.Input "shadow" of a pad another SDL
 * driver also presents (a hotplug race can list one pad twice). Detected via
 * the GUID's driver byte 14 ('w' = WGI) with matching vendor/product; real
 * identical pads share one driver, so never match.
 */
static int inputDeviceIsWgiShadow(const SDL_JoystickID *ids, int jidx, int njoys)
{
    SDL_GUID g;
    Uint16 vid, pid;
    int k;

    if (jidx < 0 || jidx >= njoys)
    {
        return 0;
    }
    g = SDL_GetJoystickGUIDForID(ids[jidx]);
    vid = SDL_GetJoystickVendorForID(ids[jidx]);
    pid = SDL_GetJoystickProductForID(ids[jidx]);
    if (g.data[14] != 'w' || (vid == 0 && pid == 0))
    {
        return 0;
    }
    for (k = 0; k < njoys; k++)
    {
        if (k != jidx && SDL_GetJoystickGUIDForID(ids[k]).data[14] != 'w'
            && SDL_GetJoystickVendorForID(ids[k]) == vid && SDL_GetJoystickProductForID(ids[k]) == pid)
        {
            return 1;
        }
    }
    return 0;
}

/* the slot inputAssignPin just pinned: its old occupant must NOT be kept */
static int s_PinFreshSlot = -1;

void inputAssignSlotsEx(int full)
{
    u8 claimed[INPUT_MAX_DEVICES] = {0};
    SDL_JoystickID ids[INPUT_MAX_DEVICES];
    const int njoys = inputJoyList(ids, INPUT_MAX_DEVICES);
    int slot;
    int jidx;
    int tier;
    /* Remember who held each slot before a full pass, so unpinned slots aren't
     * re-dealt in SDL device order (which moved player 1's pad and swapped
     * identical pads' "#n" pins after a reconnect). */
    SDL_JoystickID prevInst[INPUT_MAX_PADS];
    int prevRaph[INPUT_MAX_PADS];

    for (slot = 0; slot < INPUT_MAX_PADS; slot++)
    {
        const int keep = full && slot != s_PinFreshSlot;

        prevInst[slot] = (keep && (s_Pads[slot] != NULL || s_Joys[slot] != NULL)) ? s_PadInstance[slot] : -1;
        prevRaph[slot] = keep ? s_PadRaphnet[slot] : 0;
    }

    /* a WGI shadow (inputDeviceIsWgiShadow) is nobody's controller: put out
     * the slot that took it before its real twin arrived, and keep every
     * pass below from handing it out */
    for (jidx = 0; jidx < njoys; jidx++)
    {
        if (!inputDeviceIsWgiShadow(ids, jidx, njoys))
        {
            continue;
        }
        claimed[jidx] = 1;
        for (slot = 0; !full && slot < INPUT_MAX_PADS; slot++)
        {
            if ((s_Pads[slot] != NULL || s_Joys[slot] != NULL)
                && s_PadInstance[slot] == ids[jidx])
            {
                portConLogf("ge: input: '%s' on player %d is the same pad seen twice (Windows.Gaming.Input beside another driver) - dropped\n",
                            SDL_GetJoystickNameForID(ids[jidx]) ? SDL_GetJoystickNameForID(ids[jidx]) : "?", slot + 1);
                inputCloseController(slot);
            }
        }
    }

    if (full)
    {
        for (slot = 0; slot < INPUT_MAX_PADS; slot++)
        {
            inputCloseController(slot);
            s_PadPinFallback[slot] = 0;
        }
    }
    else
    {
        /* whatever the surviving slots already hold is off the table */
        for (slot = 0; slot < INPUT_MAX_PADS; slot++)
        {
            if (s_Pads[slot] == NULL && s_Joys[slot] == NULL)
            {
                continue;
            }
            for (jidx = 0; jidx < njoys; jidx++)
            {
                if (ids[jidx] == s_PadInstance[slot])
                {
                    claimed[jidx] = 1;
                    break;
                }
            }
        }
    }

    /* pass 0: the pad that claimed player 1 during the intro takes slot 0.
     * Before the GUID pins on purpose - it only runs when slot 0 is on
     * "auto", so an explicit pad1= in midas.ini still wins. */
    if (s_P1Instance != -1 && !inputSlotBusy(0) && inputSlotOpenToAuto(0, claimed, ids, njoys))
    {
        for (jidx = 0; jidx < njoys; jidx++)
        {
            if (!claimed[jidx] && ids[jidx] == s_P1Instance)
            {
                claimed[jidx] = 1;
                inputNoteFallback(0);   /* a pinned-but-absent slot 0: the pin
                                         * evicts it on arrival */
                inputOpenDevice(0, ids[jidx]);
                break;
            }
        }
    }

    /* pass 1: explicit GUID pins */
    for (slot = 0; slot < INPUT_MAX_PADS; slot++)
    {
        char want[48];
        char *hash;
        int occ = 0;
        int seen = 0;

        if (inputSlotBusy(slot))
        {
            if (s_PadPinFallback[slot] && inputPinPresent(slot, claimed, ids, njoys))
            {   /* the pad this slot is pinned to has arrived, and an auto
                 * device is sitting in it: the pin wins. From scratch, because
                 * the evicted device needs a slot of its own too. */
                portConLogf("ge: input: pad%d=%s is connected now - reassigning so it takes player %d\n",
                        slot + 1, s_OptPadAssign[slot], slot + 1);
                inputAssignSlotsEx(1);
                return;
            }
            continue; /* incremental pass: this slot is already live */
        }
        s_PadPinFallback[slot] = 0;
        SDL_strlcpy(want, s_OptPadAssign[slot], sizeof(want));
        if (want[0] == '\0' || SDL_strcasecmp(want, "auto") == 0 || SDL_strcasecmp(want, "none") == 0)
        {
            continue;
        }
        if (SDL_strncasecmp(want, "raphnet", 7) == 0)
        {
            /* padN=raphnet<chan>: the vendor-HID RAW path, no SDL device */
            if (portRaphnetAvailable())
            {
                s_PadRaphnet[slot] = SDL_atoi(want + 7) + 1;
                portConLogf("ge: input: raphnet RAW ch%d -> player %d\n",
                        s_PadRaphnet[slot] - 1, slot + 1); /* 0-based, as the auto line and padN=raphnet<chan> */
                inputDeriveStickMode(slot, 1); /* native N64 units: raw (or calibrated) */
            }
            continue;
        }
        hash = SDL_strchr(want, '#');
        if (hash != NULL)
        {
            occ = SDL_atoi(hash + 1);
            *hash = '\0';
        }
        for (jidx = 0; prevInst[slot] != -1 && jidx < njoys; jidx++)
        {   /* the pad that held this pin a moment ago still matches it: it
                     * keeps the slot, whatever position the list gives it now */
            char g[40];

            SDL_GUIDToString(SDL_GetJoystickGUIDForID(ids[jidx]), g, sizeof(g));
            if (!claimed[jidx] && ids[jidx] == prevInst[slot]
                && SDL_strcasecmp(g, want) == 0)
            {
                claimed[jidx] = 1;
                inputOpenDevice(slot, ids[jidx]);
                break;
            }
        }
        if (inputSlotBusy(slot))
        {
            continue;
        }
        for (jidx = 0; jidx < njoys; jidx++)
        {
            char g[40];
            SDL_GUIDToString(SDL_GetJoystickGUIDForID(ids[jidx]), g, sizeof(g));
            if (SDL_strcasecmp(g, want) != 0)
            {
                continue;
            }
            if (!full)
            {
                /* Incremental (hotplug): the device list has been renumbered
                 * around surviving pads, so the empty pinned slot takes the
                 * first UNCLAIMED match (the pad that just came back) rather
                 * than the n-th occurrence. */
                if (!claimed[jidx])
                {
                    claimed[jidx] = 1;
                    inputOpenDevice(slot, ids[jidx]);
                    break;
                }
                continue;
            }
            if (seen++ == occ)
            {
                if (!claimed[jidx])
                {
                    claimed[jidx] = 1;
                    inputOpenDevice(slot, ids[jidx]);
                }
                break;
            }
        }
    }

    /* pass 1a (full only): every open auto slot takes back the pad it
     * held before, so a pin re-deals only the device it displaced. Not
     * raphnet faces (pass 1b owns those), and not slot 0 while an intro
     * claim is moving a raphnet channel into it. */
    for (slot = 0; slot < INPUT_MAX_PADS; slot++)
    {
        if (prevInst[slot] == -1 || inputSlotBusy(slot) || !inputSlotOpenToAuto(slot, claimed, ids, njoys)
            || (slot == 0 && s_RaphnetClaimChan >= 0))
        {
            continue;
        }
        for (jidx = 0; jidx < njoys; jidx++)
        {
            if (!claimed[jidx] && ids[jidx] == prevInst[slot]
                && !inputDeviceIsRaphnetClass(ids[jidx]))
            {
                inputNoteFallback(slot);
                claimed[jidx] = 1;
                inputOpenDevice(slot, ids[jidx]);
                break;
            }
        }
    }

    /* pass 1b: the raphnet RAW vendor-HID path, before the auto tiers, so an
     * unpinned adapter is not silently dropped as "not a game controller". The
     * HID probe only runs once SDL has shown a 0x289B device; one slot per
     * channel with a controller in it. */
    {
        int rseen = 0;

        for (jidx = 0; jidx < njoys; jidx++)
        {
            if (!claimed[jidx] && inputDeviceIsRaphnetClass(ids[jidx]))
            {
                rseen = 1;
            }
        }
        const int blind = inputRaphnetBlind();   /* DirectInput and WGI both off */

        if ((rseen || blind) && portRaphnetAvailable())
        {
            int chan;

            /* the RAW path owns the hardware: the joystick interfaces are off
             * the table, and are not reported as "ignoring" either */
            for (jidx = 0; jidx < njoys; jidx++)
            {
                if (inputDeviceIsRaphnetClass(ids[jidx]))
                {
                    claimed[jidx] = 1;
                }
            }
            for (chan = 0; chan < 2; chan++)
            {
                int pinned = 0;
                int c = chan;

                if (s_RaphnetClaimChan >= 0)
                {   /* the channel that claimed player 1 during the intro goes
                     * first, so it takes slot 0; the other follows */
                    c = (chan == 0) ? s_RaphnetClaimChan : (1 - s_RaphnetClaimChan);
                    if (chan == 1)
                    {
                        s_RaphnetClaimChan = -1;   /* once */
                    }
                }
                for (slot = 0; slot < INPUT_MAX_PADS; slot++)
                {
                    if (s_PadRaphnet[slot] == c + 1)
                    {
                        pinned = 1; /* an explicit padN=raphnet<chan> already has it */
                    }
                }
                if (pinned || portRaphnetPoll(c, NULL, NULL, NULL) != 1)
                {
                    continue;
                }
                {   /* the slot this channel held before a full pass, unless
                                     * it is the intro claimer on its way to slot 0 */
                    int prev = -1;

                    for (slot = 0; slot < INPUT_MAX_PADS && !(s_RaphnetClaimChan >= 0 && chan == 0); slot++)
                    {
                        if (prevRaph[slot] == c + 1 && !inputSlotBusy(slot) && inputSlotOpenToAuto(slot, claimed, ids, njoys))
                        {
                            prev = slot;
                            break;
                        }
                    }
                    if (prev >= 0)
                    {
                        inputNoteFallback(prev);
                        s_PadRaphnet[prev] = c + 1;
                        inputDeriveStickMode(prev, 1); /* native N64 units */
                        portConLogf("ge: input: raphnet RAW ch%d -> player %d (auto, kept, '%s')\n",
                                c, prev + 1, portRaphnetName());
                        continue;
                    }
                }
                for (slot = 0; slot < INPUT_MAX_PADS; slot++)
                {
                    if (!inputSlotBusy(slot) && inputSlotOpenToAuto(slot, claimed, ids, njoys))
                    {
                        inputNoteFallback(slot);
                        s_PadRaphnet[slot] = c + 1;
                        inputDeriveStickMode(slot, 1); /* native N64 units */
                        portConLogf("ge: input: raphnet RAW ch%d -> player %d (auto, '%s')\n",
                                c, slot + 1, portRaphnetName());
                        break;
                    }
                }
            }
        }
        else if (rseen)
        {
            /* Deliberately do NOT claim the SDL face when RAW didn't answer: on
             * Linux / Deck without the hidraw udev rule the DB-mapped face is
             * the only way the adapter works at all. */
            /* Log it, so a dropped adapter is visible in the log. */
            portConLogf("ge: input: a raphnet-class adapter is on the bus but its RAW vendor "
                    "interface did not answer - it cannot be used as an N64 pad. See the "
                    "'ge: raphnet:' lines above for the interfaces that were tried.\n");
        }
    }

    /* pass 2: auto slots take what is left, in system order (a raphnet's
     * joystick interface was already claimed by pass 1b). Tier 0 = real game
     * input, tier 1 = everything else (GE_ALLOWANYPAD only), so e.g. a
     * keyboard's HID gamepad face can't push a real pad down. */
    for (tier = 0; tier < 2; tier++)
    {
        if (tier == 1 && !inputAllowAnyPad())
        {
            break;
        }
        for (jidx = 0; jidx < njoys; jidx++)
        {
            if (claimed[jidx] || (inputDeviceIsGameInput(ids[jidx]) ? 0 : 1) != tier)
            {
                continue;
            }
            for (slot = 0; slot < INPUT_MAX_PADS; slot++)
            {
                if (s_Pads[slot] == NULL && s_Joys[slot] == NULL && s_PadRaphnet[slot] == 0
                    && inputSlotOpenToAuto(slot, claimed, ids, njoys))
                {
                    inputNoteFallback(slot);
                    claimed[jidx] = 1;
                    inputOpenDevice(slot, ids[jidx]);
                    break;
                }
            }
        }
    }

    /* say what was skipped, with the midas.ini line that would force it in */
    if (!inputAllowAnyPad())
    {
        for (jidx = 0; jidx < njoys; jidx++)
        {
            if (!claimed[jidx] && !inputDeviceIsGameInput(ids[jidx]))
            {
                char g[40];
                SDL_GUIDToString(SDL_GetJoystickGUIDForID(ids[jidx]), g, sizeof(g));
                portConLogf("ge: input: ignoring '%s' - not a game controller "
                                "(padN=%s in midas.ini [input], or GE_ALLOWANYPAD=1, forces it)\n",
                        SDL_GetJoystickNameForID(ids[jidx]), g);
            }
        }
    }
}

/* one line per topology change: who holds which slot right now */
void inputLogSlots(const char *why)
{
    char line[512];
    int slot;

    SDL_snprintf(line, sizeof(line), "ge: input: slots after %s (%d SDL devices):", why, inputJoyCount());
    for (slot = 0; slot < INPUT_MAX_PADS; slot++)
    {
        char part[96];
        const char *nm = "-";
        const char *att = "";

        if (s_PadRaphnet[slot] != 0)
        {
            SDL_snprintf(part, sizeof(part), " p%d=raphnet%d", slot + 1, s_PadRaphnet[slot] - 1);
        }
        else
        {
            if (s_Pads[slot] != NULL)
            {
                nm = SDL_GetGamepadName(s_Pads[slot]);
                att = SDL_GamepadConnected(s_Pads[slot]) ? "" : " DETACHED";
            }
            else if (s_Joys[slot] != NULL)
            {
                nm = SDL_GetJoystickName(s_Joys[slot]);
                att = SDL_JoystickConnected(s_Joys[slot]) ? "" : " DETACHED";
            }
            if (nm == NULL)
            {
                nm = "?";
            }
            SDL_snprintf(part, sizeof(part), " p%d=%s%s%s", slot + 1,
                         (s_Pads[slot] != NULL || s_Joys[slot] != NULL) ? "'" : "", nm,
                         (s_Pads[slot] != NULL || s_Joys[slot] != NULL) ? "'" : "");
            SDL_strlcat(part, att, sizeof(part));
        }
        SDL_strlcat(line, part, sizeof(line));
    }
    /* THE PINS, on the same line: "why is my pad player 2" could not be
     * answered from a log because what midas.ini asked for was never printed */
    /* "pins", not "midas.ini": a press-a-button assign pins for the session and
     * is never saved (inputAssignPin), so these can differ from the file */
    SDL_strlcat(line, " | pins", sizeof(line));
    for (slot = 0; slot < INPUT_MAX_PADS; slot++)
    {
        char part[64];

        SDL_snprintf(part, sizeof(part), " pad%d=%s%s", slot + 1,
                     s_OptPadAssign[slot][0] ? s_OptPadAssign[slot] : "auto",
                     s_PadPinFallback[slot] ? "(absent)" : "");
        SDL_strlcat(line, part, sizeof(line));
    }
    fprintf(stderr, "%s\n", line);
}

/* ---- ASSIGN A DEVICE TO A PLAYER BY PRESSING A BUTTON ON IT --------------
 *
 * The front end for the slot pins ([input] padN=<guid>[#n], padN=raphnet<chan>)
 * that inputAssignSlotsEx honours first. Arm it for a player and press a button
 * on ANY pad: that pad is pinned to the player's slot, unpinned from any other
 * (one controller, one player), and every slot is reassigned. For player 1 a
 * keyboard key means "mouse and keyboard":
 * the slot-0 pad stays (p1_hybrid) and only the page's view changes, remembered in [input] p1_view.
 *
 * Every SDL joystick is opened while armed so unassigned pads can be heard; SDL
 * refcounts handles, so slot pads are unaffected.
 */
/* Real time, not ticks: the frontend tick follows max fps, so tick counts made
 * the arm time out too early at high fps (MP seating asks several players in a
 * row). */
#define ASSIGN_SETTLE_MS  100
#define ASSIGN_TIMEOUT_MS 10000
static struct {
    int slot;                         /* -1 = not armed */
    int settle, done;                 /* settle: 1 until the baseline has been taken */
    Uint64 t0;                        /* SDL_GetTicks at the arm (64 bits, as SDL3 returns it: a 32-bit copy made every timeout fire at once after 49.7 days up) */
    int result;                       /* -1 nothing / cancelled, 0 keyboard, 1 a pad was pinned, 2 player 1 skipped it,
                                       * 3 a keyboard of its own (player 2-4, MULTIPLE KEYBOARDS) */
    int exclude;                      /* bit s = slot s's device cannot be taken (portInputAssignBeginEx) */
    int seating;                      /* the MP setup's arm: a key or a click skips the player too */
    int nprobe;
    SDL_Joystick *probe[INPUT_MAX_DEVICES];
    u8  baseBtn[INPUT_MAX_DEVICES][64];
    u8  baseHat[INPUT_MAX_DEVICES][8];
    s16 baseAxis[INPUT_MAX_DEVICES][32];
    u16 rnBase[2];
    int rnOk;                         /* portRaphnetAvailable() at the baseline - once per arm, not per frame */
    bool keyBase[SDL_SCANCODE_COUNT];
    u32 mouseBase;                    /* SDL_GetMouseState buttons at the baseline */
    SDL_KeyboardID p1Kbd;             /* MULTIPLE KEYBOARDS: the keyboard that typed last before the arm, never a pick */
    int mouseOnly;                    /* the row waits for a mouse click alone: keys carry no id on this platform (X11) */
} s_Assign = { -1 };

s32 portInputP1ViewPad(void)
{
    return s_OptP1View;
}

static void inputAssignCloseProbes(void)
{
    int i;

    for (i = 0; i < s_Assign.nprobe; i++)
    {
        if (s_Assign.probe[i] != NULL)
        {
            SDL_CloseJoystick(s_Assign.probe[i]);
            s_Assign.probe[i] = NULL;
        }
    }
    s_Assign.nprobe = 0;
}

void portInputAssignCancel(void)
{
    inputAssignCloseProbes();
    s_Assign.slot = -1;
    s_Assign.done = 0;
    inputKbmMouseWaitCapture(0);   /* the wait's capture, if it was ours */
    inputKbmWantMouseClear();      /* a slot still waiting for its mouse stops waiting */
    SDL_SetAtomicInt(&s_KbmWantClick, 0);
    s_Assign.mouseOnly = 0;
    inputKbmRawKeyboardHint(0);    /* Windows: raw keyboard only while a second keyboard is assigned */
    inputKbmRawKeyboardApply();
}

s32 portInputAssignActive(void)
{
    return s_Assign.slot >= 0 && !s_Assign.done;
}

s32 portInputAssignBegin(s32 slot)
{
    SDL_JoystickID ids[INPUT_MAX_DEVICES];
    const int n = inputJoyList(ids, INPUT_MAX_DEVICES);
    int i;

    portInputAssignCancel();
    if (slot < 0 || slot >= INPUT_MAX_PADS)
    {
        return 0;
    }
    for (i = 0; i < n; i++)
    {
        s_Assign.probe[i] = SDL_OpenJoystick(ids[i]);
    }
    s_Assign.nprobe = n;
    s_Assign.slot = slot;
    s_Assign.settle = 1;
    s_Assign.t0 = SDL_GetTicks();
    s_Assign.done = 0;
    s_Assign.result = -1;
    s_Assign.exclude = 0;
    s_Assign.seating = 0;
    /* MULTIPLE KEYBOARDS: a player above 1 may be given a keyboard of its
     * own here, so Windows must stamp the key with its keyboard from now.
     * The keyboard that typed last is player 1's, as is the one that lets go
     * of the key that armed the row (the first key-up from now). */
    inputKbmRawKeyboardHint(slot != 0 && s_KbdCount > 1);
    inputKbmRawKeyboardApply();
    s_Assign.p1Kbd = (SDL_KeyboardID) SDL_GetAtomicInt(&s_KbmLastKbd);
    SDL_SetAtomicInt(&s_KbmArmMs, (int) s_Assign.t0);
    SDL_SetAtomicInt(&s_KbmReleaseKbd, 0);
    SDL_SetAtomicInt(&s_KbmMovedMouse, 0);
    return 1;
}

/**
 * The MULTIPLAYER setup's arm (front.c Player Options), which seats players in
 * turn from P2, so nobody can take an already-seated player's pad.
 * `excludeMask` bit s = slot s's device is not up for grabs: a press on a
 * masked slot other than 0 is ignored, and a press on masked slot 0 (player 1,
 * running the menu) SKIPS this player - portInputAssignTake answers -2. Every
 * pad is blanked while armed, so that's the only way player 1's pad can say
 * anything.
 */
s32 portInputAssignBeginEx(s32 slot, s32 excludeMask)
{
    if (!portInputAssignBegin(slot))
    {
        return 0;
    }
    s_Assign.exclude = excludeMask & ~(1 << slot);
    s_Assign.seating = 1;
    return 1;
}

/* which masked slot holds the device with SDL instance `id`, + 1; 0 = none */
static int inputAssignProbeExcluded(SDL_JoystickID id)
{
    int s;

    for (s = 0; s < INPUT_MAX_PADS; s++)
    {
        if ((s_Assign.exclude & (1 << s)) != 0 && s_PadRaphnet[s] == 0
            && (s_Pads[s] != NULL || s_Joys[s] != NULL) && s_PadInstance[s] == id)
        {
            return s + 1;
        }
    }
    return 0;
}

/* the same for a raphnet RAW channel */
static int inputAssignChanExcluded(int chan)
{
    int s;

    for (s = 0; s < INPUT_MAX_PADS; s++)
    {
        if ((s_Assign.exclude & (1 << s)) != 0 && s_PadRaphnet[s] == chan + 1)
        {
            return s + 1;
        }
    }
    return 0;
}

/* A blank must not end in a press (pad half; video.c videoGetPad has the
 * keyboard/mouse half). Pads blanked during an assign stay blanked until they
 * read let go (no button, hat, trigger or map-bound button held; sticks don't
 * count), giving up after five seconds so a stuck button can't kill its own
 * pad. */
#define PAD_BLANK_HOLD_MS 5000
static int s_PadBlankHold[INPUT_MAX_PADS];
static Uint64 s_PadBlankSince[INPUT_MAX_PADS];

void inputPadBlankBegin(int idx)
{
    s_PadBlankHold[idx] = 1;
    s_PadBlankSince[idx] = SDL_GetTicks();   /* restarts every blanked poll: the five seconds run from the blank's END */
}

/* 1 = map entry e is an axis that this pad's Move or Look stick uses */
static int inputAxisIsStick(int idx, const PadMapEntry *e)
{
    static const int sticks[4] = { PM_STICK_X, PM_STICK_Y, PM_LOOK_X, PM_LOOK_Y };
    int k;

    for (k = 0; e->kind == 'a' && k < 4; k++)
    {
        if (s_PadMap[idx][sticks[k]].kind == 'a' && s_PadMap[idx][sticks[k]].idx == e->idx)
        {
            return 1;
        }
    }
    return 0;
}

/* 1 = still held over: the caller drives nothing from this pad this poll */
int inputPadBlankHeld(int idx)
{
    SDL_Joystick *joy;
    int down;
    int i, k;

    if (!s_PadBlankHold[idx])
    {
        return 0;
    }
    down = inputSlotAnyButtonDown(idx);
    joy = (s_Joys[idx] != NULL) ? s_Joys[idx]
        : (s_Pads[idx] != NULL) ? SDL_GetGamepadJoystick(s_Pads[idx]) : NULL;
    for (i = 0; joy != NULL && !down && i < PM_COUNT; i++)
    {
        if (i >= PM_STICK_X && i < PM_PORT_FIRST)
        {
            continue;   /* the sticks and their directions */
        }
        /* ...and a stick direction bound to any other row: the Pro layouts'
         * zoom on lefty-/+, Standard's C buttons on the right stick. A pushed
         * Move stick would otherwise hold the whole pad dead. */
        down = !inputAxisIsStick(idx, &s_PadMap[idx][i]) && inputEntryDown(joy, idx, &s_PadMap[idx][i]);
        for (k = 0; !down && k < PM_MAX_ALT; k++)
        {
            down = !inputAxisIsStick(idx, &s_PadMapAlt[idx][i][k])
                && inputEntryDown(joy, idx, &s_PadMapAlt[idx][i][k]);
        }
    }
    if (down && SDL_GetTicks() - s_PadBlankSince[idx] < PAD_BLANK_HOLD_MS)
    {
        return 1;
    }
    if (down)
    {
        portConLogf("ge: input: player %d still reads a button down %d s after an input blank - letting the pad through\n",
                    idx + 1, PAD_BLANK_HOLD_MS / 1000);
    }
    s_PadBlankHold[idx] = 0;
    return 0;
}

/** Anything held on slot's device right now - the MP setup asks this of slot 0
 * on the press that opened it, to learn whether player 1 is on a pad or the
 * keyboard. */
s32 portInputSlotAnyButtonDown(s32 slot)
{
    return inputSlotAnyButtonDown(slot);
}

/** Anything held on ANY device: every pad slot (all buttons, the hat, the
  * triggers), any keyboard key, any mouse button.
 * The credits' skip hint asks this because a port-driven pad's face buttons
 * never reach the N64 button mask; GE_NOINPUT reads nothing, so harness runs
 * stay deterministic. */
s32 portInputAnyHeld(void)
{
    static int noinput = -1;
    const bool *keys;
    int n;
    int i;

    if (noinput < 0)
    {
        noinput = getenv("GE_NOINPUT") != NULL;
    }
    if (noinput)
    {
        return 0;
    }
    for (i = 0; i < INPUT_MAX_PADS; i++)
    {
        if (inputSlotAnyButtonDown(i))
        {
            return 1;
        }
    }
    keys = SDL_GetKeyboardState(&n);
    for (i = 0; keys != NULL && i < n; i++)
    {
        if (keys[i])
        {
            return 1;
        }
    }
    return SDL_GetMouseState(NULL, NULL) != 0;
}

/* Pin `want` to this slot and to no other, then hand every slot out again. The
 * pin is for the SESSION only and NEVER written to midas.ini, since a saved pin
 * outlives who holds the pad today; a padN=<guid> line typed into midas.ini is
 * still honoured. */
static void inputAssignPin(int slot, const char *want)
{
    char key[8];
    int s;

    for (s = 0; s < INPUT_MAX_PADS; s++)
    {
        if (s != slot && SDL_strcasecmp(s_OptPadAssign[s], want) == 0)
        {
            SDL_snprintf(key, sizeof(key), "pad%d", s + 1);
            portInputSetOption(key, "auto");
        }
    }
    SDL_snprintf(key, sizeof(key), "pad%d", slot + 1);
    portInputSetOption(key, want);
    portConLogf("ge: input: player %d <- %s (assigned by pressing a button on it, for this session)\n", slot + 1, want);
    inputKbmRelease(slot, "a pad took the player");   /* MULTIPLE KEYBOARDS: no longer this player's */
    inputAssignCloseProbes();   /* before the reassign closes and reopens the slots */
    s_PinFreshSlot = slot;      /* every OTHER slot keeps its pad */
    inputAssignSlotsEx(1);
    s_PinFreshSlot = -1;
}

/* How an armed assign ends (portInputAssignTick). Each sets the result that
 * portInputAssignTake reads: 1 a pad, 0 player 1's keyboard and mouse, 2 player
 * 1 skipped this player. */
static void inputAssignDonePad(void)
{
    extern s32 portVideoIniSetKey(const char *key, const char *value);

    s_Assign.done = 1;
    s_Assign.result = 1;
    if (s_Assign.slot == 0)
    {
        s_OptP1View = 1;
        portVideoIniSetKey("p1_view", "pad");
        s_P1Device = 1;   /* pad owns player 1 */
    }
}

static void inputAssignDoneKbm(void)
{
    extern s32 portVideoIniSetKey(const char *key, const char *value);

    s_Assign.done = 1;
    s_Assign.result = 0;
    s_OptP1View = 0;
    portVideoIniSetKey("p1_view", "kbm");
    s_P1Device = 0;   /* keyboard and mouse own player 1 */
    inputKbmReleaseAll("player 1 took the keyboard and mouse");
}

static void inputAssignDoneSkip(void)
{
    s_Assign.done = 1;
    s_Assign.result = 2;
}

/* the keys and mouse buttons down right now are not presses */
static void inputAssignRebaseKbm(void)
{
    SDL_memcpy(s_Assign.keyBase, SDL_GetKeyboardState(NULL), sizeof(s_Assign.keyBase));
    s_Assign.mouseBase = SDL_GetMouseState(NULL, NULL);
    SDL_SetAtomicInt(&s_KbmPressKbd, 0);
}

/** One frame of an armed assign. 1 when it has finished; then Take. */
s32 portInputAssignTick(void)
{
    const bool *keys;
    SDL_JoystickID ids[INPUT_MAX_DEVICES];   /* the list as it stands THIS frame (hotplug renumbers it) */
    int nj;
    int i, b;

    if (s_Assign.slot < 0 || s_Assign.done)
    {
        return s_Assign.slot >= 0 && s_Assign.done;
    }
    nj = inputJoyList(ids, INPUT_MAX_DEVICES);
    if (s_Assign.settle > 0)
    {
        if (SDL_GetTicks() - s_Assign.t0 >= ASSIGN_SETTLE_MS)
        {
            s_Assign.settle = 0;
            for (i = 0; i < s_Assign.nprobe; i++)
            {
                SDL_Joystick *j = s_Assign.probe[i];
                int nb = (j != NULL) ? SDL_GetNumJoystickButtons(j) : 0;
                int nh = (j != NULL) ? SDL_GetNumJoystickHats(j) : 0;
                int na = (j != NULL) ? SDL_GetNumJoystickAxes(j) : 0;

                if (nb > 64) nb = 64;
                if (nh > 8) nh = 8;
                if (na > 32) na = 32;
                for (b = 0; b < nb; b++) s_Assign.baseBtn[i][b] = SDL_GetJoystickButton(j, b);
                for (b = 0; b < nh; b++) s_Assign.baseHat[i][b] = SDL_GetJoystickHat(j, b);
                for (b = 0; b < na; b++) s_Assign.baseAxis[i][b] = SDL_GetJoystickAxis(j, b);
            }
            /* Probe the raphnet RAW path once per arm, and only on raphnet
             * evidence (a RAW slot, a 0x289B face in SDL, or an adapter an
             * earlier arm found) since it costs a HID enumeration; otherwise
             * only the session's first arm probes. */
            {
                static int rnMemo;   /* 0 = never probed, 1 = found nothing, 2 = found an adapter */
                int k, ev = (rnMemo != 1);

                for (k = 0; k < INPUT_MAX_PADS && !ev; k++)
                {
                    ev = (s_PadRaphnet[k] != 0);
                }
                for (k = 0; k < nj && !ev; k++)
                {
                    ev = inputDeviceIsRaphnetClass(ids[k]);
                }
                s_Assign.rnOk = ev && portRaphnetAvailable();
                if (s_Assign.rnOk)
                {
                    rnMemo = 2;
                }
                else if (rnMemo == 0)
                {
                    rnMemo = 1;
                }
            }
            for (i = 0; i < 2; i++)
            {
                u16 btn = 0;
                s_Assign.rnBase[i] = (s_Assign.rnOk && portRaphnetPoll(i, &btn, NULL, NULL) == 1) ? btn : 0;
            }
            inputAssignRebaseKbm();   /* a key held from before the arm is not a pick */
        }
        return 0;
    }
    if (SDL_GetTicks() - s_Assign.t0 > ASSIGN_TIMEOUT_MS)
    {
        s_Assign.done = 1;
        return 1;
    }
    if (s_Assign.result == 3 || s_Assign.mouseOnly)
    {   /* MULTIPLE KEYBOARDS: the key picked its keyboard, now the first
         * mouse to move is the player's (the pump thread latches it,
         * inputKbmMouseMoved takes it here); Escape leaves the player with
         * the keyboard alone. mouseOnly: the first mouse to click. */
        const SDL_MouseID moved = (SDL_MouseID) SDL_GetAtomicInt(&s_KbmMovedMouse);

        if (moved != 0 && inputKbmWantsMouse() && inputMouseIndex(moved) >= 0)
        {
            inputKbmMouseMoved(moved);
            s_Assign.result = 3;   /* a mouse of the player's own landed */
        }
        keys = SDL_GetKeyboardState(NULL);
        if (!inputKbmWantsMouse() || (keys[SDL_SCANCODE_ESCAPE] && !s_Assign.keyBase[SDL_SCANCODE_ESCAPE]))
        {
            s_Assign.done = 1;
            return 1;
        }
        return 0;
    }

    /* a PAD: the first new button or hat press on any joystick */
    for (i = 0; i < s_Assign.nprobe; i++)
    {
        SDL_Joystick *j = s_Assign.probe[i];
        int nb = (j != NULL) ? SDL_GetNumJoystickButtons(j) : 0;
        int nh = (j != NULL) ? SDL_GetNumJoystickHats(j) : 0;
        int hit = 0;
        int hitBtn = -1;
        /* WHICH PAD this handle is NOW: the press is read from the handle
         * opened at the arm, but a hotplug during the prompt renumbers the
         * device list, so don't trust the index. Gone = not this probe's press. */
        int di = i;

        if (j != NULL && (di >= nj || ids[di] != SDL_GetJoystickID(j)))
        {
            int k;

            di = -1;
            for (k = 0; k < nj; k++)
            {
                if (ids[k] == SDL_GetJoystickID(j))
                {
                    di = k;
                    break;
                }
            }
            if (di < 0)
            {
                continue;
            }
        }
        const int excl = (s_Assign.exclude != 0 && di < nj) ? inputAssignProbeExcluded(ids[di]) : 0;

        if (inputDeviceIsWgiShadow(ids, di, (j != NULL && di != i) ? nj : SDL_min(s_Assign.nprobe, nj)))
        {   /* one pad seen twice: a press must pin the GUID startup will see */
            continue;
        }
        if (excl > 1)
        {   /* an earlier player's pad (portInputAssignBeginEx): deaf to it */
            continue;
        }
        if (nb > 64) nb = 64;
        if (nh > 8) nh = 8;
        for (b = 0; b < nb && !hit; b++)
        {
            const int down = SDL_GetJoystickButton(j, b);

            if (!s_Assign.baseBtn[i][b] && down)
            {
                hit = 1;
                hitBtn = b;
                /* held over: see portInputPadMerge. On player 1's own pad
                 * (a skip) it is player 1's press that must not leak on. */
                s_PadCapHold.slot = (excl == 1) ? 0 : s_Assign.slot;
                s_PadCapHold.entry.kind = 'b';
                s_PadCapHold.entry.idx = (s16) b;
                s_PadCapHold.entry.dir = 0;
            }
            else if (s_Assign.baseBtn[i][b] && !down)
            {
                s_Assign.baseBtn[i][b] = 0;   /* released: a fresh press now counts */
            }
        }
        for (b = 0; b < nh && !hit; b++)
        {
            const u8 h = SDL_GetJoystickHat(j, b);

            if (h != s_Assign.baseHat[i][b] && h != SDL_HAT_CENTERED)
            {
                hit = 1;
            }
            else if (h == SDL_HAT_CENTERED)
            {
                s_Assign.baseHat[i][b] = SDL_HAT_CENTERED;
            }
        }
        {   /* A trigger pull counts as a press too: a near-full-travel move
             * from the axis's rest (so a resting hand doesn't pick a pad),
                     * except an exact endpoint jump from a zero baseline, which
                     * is the pad's first report. */
            int na = (j != NULL) ? SDL_GetNumJoystickAxes(j) : 0;

            if (na > 32) na = 32;
            for (b = 0; b < na && !hit; b++)
            {
                const s32 v = SDL_GetJoystickAxis(j, b);
                const s32 base = s_Assign.baseAxis[i][b];

                if (base == 0 && (v == -32768 || v == 32767))
                {
                    s_Assign.baseAxis[i][b] = (s16) v;
                    continue;
                }
                /* a trigger from either rest end, or a CENTRED stick at near-
                 * full travel any way: half a push right or down must not pass
                 * as a trigger pull and seat an idle player */
                if ((base < -16000 && v - base > 16000 && v > 8000)
                    || (base > 16000 && base - v > 16000 && v < -8000)
                    || (base > -8000 && base < 8000 && (v < -INPUT_TRIGGER_REST || v > INPUT_TRIGGER_REST)))
                {
                    hit = 1;
                }
                else if (SDL_abs(v - base) < 4000)
                {
                    s_Assign.baseAxis[i][b] = (s16) v;   /* drifted home: track it */
                }
            }
        }
        if (hit && excl == 1)
        {   /* player 1, on the pad that runs the menu: skip this player */
            inputAssignDoneSkip();
            return 1;
        }
        if (hitBtn >= 0 && !s_Assign.seating && s_Assign.slot != 0
            && (s_Pads[0] != NULL || s_Joys[0] != NULL) && s_PadRaphnet[0] == 0
            && di < nj && s_PadInstance[0] == ids[di])
        {   /* B ON PLAYER 1'S PAD CANCELS: player 1
                     * runs this menu, and B meant "back", not "give my pad to
                     * the player being assigned". Any other button still
                     * assigns it. */
            const PadMapEntry e = { 'b', (s16) hitBtn, 0 };
            const int mb = inputPmIndex("menu_back");

            if (inputCapIsControl(0, PM_B, &e) || (mb >= 0 && inputCapIsControl(0, mb, &e)))
            {
                s_PadCapHold.slot = 0;   /* its release is player 1's, not a menu B */
                s_Assign.done = 1;       /* result -1 = cancelled, like Escape */
                return 1;
            }
        }
        if (hit)
        {
            char g[40];
            char want[48];
            int occ = 0;
            int k;

            if (di < nj && inputDeviceIsRaphnetClass(ids[di]))
            {   /* A raphnet is always the RAW path: this press came through the
                 * adapter's plain joystick face (vendor interface momentarily
                 * down),
                             * so pin the RAW channel (the one with a button
                             * down, else channel 0) and let raphnet.c's
                             * reconnect bring it up. */
                int chan = 0;
                int c;
                u16 newBits = 0;   /* the RAW bits pressed on `chan` since the arm */

                if (portRaphnetAvailable())
                {
                    int heard = 0;

                    for (c = 0; c < 2; c++)
                    {
                        u16 btn = 0;

                        if (portRaphnetPoll(c, &btn, NULL, NULL) == 1 && (btn & ~s_Assign.rnBase[c]) != 0)
                        {
                            chan = c;
                            heard = 1;
                            newBits = (u16) (btn & ~s_Assign.rnBase[c]);
                        }
                    }
                    if (!heard)
                    {   /* the RAW path is up and none of ITS channels moved: a second adapter
                                             * or the poller not caught up yet. Don't
                                             * pin raphnet0 (it may be player 1's pad);
                                             * wait - a held button is heard again. */
                        continue;
                    }
                }
                if (!s_Assign.seating && s_Assign.slot != 0 && s_PadRaphnet[0] == chan + 1
                    && (newBits & CONT_B) != 0)
                {   /* B on player 1's N64 pad, heard here through the
                                     * adapter's HID face before the RAW loop
                                     * below: cancel, never hand player 1's pad
                                     * over */
                    s_Assign.done = 1;
                    return 1;
                }
                {
                    const int cex = (s_Assign.exclude != 0) ? inputAssignChanExcluded(chan) : 0;

                    if (cex > 1)
                    {
                        continue;   /* an earlier player's channel */
                    }
                    if (cex == 1)
                    {
                        inputAssignDoneSkip();   /* player 1 skipped this player */
                        return 1;
                    }
                }
                SDL_snprintf(want, sizeof(want), "raphnet%d", chan);
                inputAssignDonePad();
                inputAssignPin(s_Assign.slot, want);
                return 1;
            }
            if (di >= nj)
            {
                continue;   /* a probe whose device went away this frame */
            }
            SDL_GUIDToString(SDL_GetJoystickGUIDForID(ids[di]), g, sizeof(g));
            for (k = 0; k < di; k++)
            {   /* identical pads are told apart by order: guid#n */
                char g2[40];

                SDL_GUIDToString(SDL_GetJoystickGUIDForID(ids[k]), g2, sizeof(g2));
                if (SDL_strcasecmp(g2, g) == 0)
                {
                    occ++;
                }
            }
            if (occ > 0)
            {
                SDL_snprintf(want, sizeof(want), "%s#%d", g, occ);
            }
            else
            {
                SDL_strlcpy(want, g, sizeof(want));
            }
            inputAssignDonePad();   /* picked for player 1: p1_hybrid=0 applies */
            if (s_Assign.slot != 0 && ids[di] == s_P1Instance)
            {   /* the intro claimer, sent elsewhere on purpose: pass 0 must
                             * not pull it back to player 1 */
                s_P1Instance = -1;
            }
            inputAssignPin(s_Assign.slot, want);
            return 1;
        }
    }
    /* a RAPHNET channel: a button on the N64 pad plugged into it */
    if (s_Assign.rnOk)
    {
        for (i = 0; i < 2; i++)
        {
            u16 btn = 0;

            if (portRaphnetPoll(i, &btn, NULL, NULL) == 1 && (btn & ~s_Assign.rnBase[i] & CONT_B) != 0
                && !s_Assign.seating && s_Assign.slot != 0 && s_PadRaphnet[0] == i + 1)
            {   /* B on player 1's N64 pad cancels, as on an SDL pad */
                s_Assign.done = 1;
                return 1;
            }
            if (portRaphnetPoll(i, &btn, NULL, NULL) == 1 && (btn & ~s_Assign.rnBase[i]) != 0)
            {
                char want[16];
                const int cex = (s_Assign.exclude != 0) ? inputAssignChanExcluded(i) : 0;

                if (cex > 1)
                {   /* an earlier player's channel (portInputAssignBeginEx) */
                    s_Assign.rnBase[i] = btn;
                    continue;
                }
                if (cex == 1)
                {   /* player 1 skipped this player */
                    inputAssignDoneSkip();
                    return 1;
                }
                SDL_snprintf(want, sizeof(want), "raphnet%d", i);
                inputAssignDonePad();
                inputAssignPin(s_Assign.slot, want);
                return 1;
            }
            s_Assign.rnBase[i] &= btn;   /* released bits count again */
        }
    }
    {   /* While the console is open (or on the poll after it closes) the keys
         * belong to the prompt, so the ` and Esc must not answer
         * the arm: only re-base. The pads above and the timeout keep running. */
        static int sConWasOpen;
        const int conNow = portConIsOpen() != 0;
        const int skip = conNow || sConWasOpen;

        sConWasOpen = conNow;
        if (skip)
        {
            inputAssignRebaseKbm();
            return 0;
        }
    }
    /* MULTIPLE KEYBOARDS: a key on a SECOND keyboard gives that keyboard to
     * player 2-4 (its own binds from kbm<N>.gedevice), then the next mouse
     * to move. Never the keyboard player 1 is driving: the one that typed
     * last before the arm, or that let go of the key that armed the row
     * (SDL lists several "keyboards" for one physical keyboard, so the count
     * alone proves nothing). Not in the MP seating, where a key still means
     * "player 1 skips this player"; the Control tab's row is the way. */
    if (s_Assign.slot != 0 && !s_Assign.seating && s_MouseCount > 1 && !s_KbdStamped
        && SDL_GetCurrentVideoDriver() != NULL && SDL_strcmp(SDL_GetCurrentVideoDriver(), "x11") == 0)
    {   /* X11 keys carry no keyboard id, so no key can pick: the row waits
         * for a CLICK on the player's own mouse instead (motion would take
         * the mouse that armed the row, which SDL names only once captured) */
        s_Assign.mouseOnly = 1;
        s_SlotWantMouse[s_Assign.slot] = 1;
        SDL_SetAtomicInt(&s_KbmMovedMouse, 0);
        SDL_SetAtomicInt(&s_KbmWantClick, 1);
        inputKbmMouseWaitCapture(1);    /* SDL names a mouse only in relative mode */
        portConLogf("ge: input: click a button on player %d's own mouse (Escape leaves it)\n", s_Assign.slot + 1);
        return 0;
    }
    if (s_Assign.slot != 0 && !s_Assign.seating && s_KbdCount > 1)
    {
        const SDL_KeyboardID kid = (SDL_KeyboardID) SDL_GetAtomicInt(&s_KbmPressKbd);
        const SDL_KeyboardID rel = (SDL_KeyboardID) SDL_GetAtomicInt(&s_KbmReleaseKbd);

        if (kid != 0 && inputKbdIndex(kid) >= 0 && !SDL_GetKeyboardState(NULL)[SDL_SCANCODE_ESCAPE])
        {
            SDL_SetAtomicInt(&s_KbmPressKbd, 0);
            if (s_Assign.p1Kbd == 0 && rel == 0)
            {   /* nothing says which keyboard is player 1's yet (Windows stamps
                 * keys only from the arm, and a click or a pad armed the row):
                 * the first key names it, a pick needs another keyboard */
                s_Assign.p1Kbd = kid;
                portConLogf("ge: input: keyboard '%s' taken as player 1's (the first to type) - press a key on player %d's own keyboard\n",
                            inputKbdName(kid), s_Assign.slot + 1);
            }
            else if (kid == s_Assign.p1Kbd || kid == rel)
            {
                static Uint64 sToldMs;

                if (SDL_GetTicks() - sToldMs > 2000)
                {
                    sToldMs = SDL_GetTicks();
                    portConLogf("ge: input: keyboard '%s' is player 1's - press a key on player %d's own keyboard\n",
                                inputKbdName(kid), s_Assign.slot + 1);
                }
            }
            else
            {
                inputKbmAssignKeyboard(s_Assign.slot, kid);
                s_Assign.result = 3;
                if (!inputKbmWantsMouse())
                {
                    s_Assign.done = 1;
                    return 1;
                }
                s_Assign.t0 = SDL_GetTicks();   /* the mouse gets its own ten seconds */
                inputKbmMouseWaitCapture(1);    /* SDL names a mouse only in relative mode */
                return 0;
            }
        }
    }
    /* the KEYBOARD OR THE MOUSE, for player 1 only: any key or click =
     * "mouse and keyboard". Escape cancels on every player. */
    keys = SDL_GetKeyboardState(NULL);
    if (keys[SDL_SCANCODE_ESCAPE] && !s_Assign.keyBase[SDL_SCANCODE_ESCAPE])
    {
        s_Assign.done = 1;
        return 1;
    }
    {
        const u32 mb = SDL_GetMouseState(NULL, NULL);

        if ((mb & ~s_Assign.mouseBase) != 0 && s_Assign.slot == 0)
        {
            inputAssignDoneKbm();   /* player 1 is the keyboard and mouse again */
            return 1;
        }
        if ((mb & ~s_Assign.mouseBase) != 0 && s_Assign.seating)
        {   /* player 1 on the mouse, seating the others: skip this player */
            inputAssignDoneSkip();
            return 1;
        }
        s_Assign.mouseBase &= mb;   /* a released button counts again */
    }
    for (i = 0; i < SDL_SCANCODE_COUNT; i++)
    {
        if (keys[i] && !s_Assign.keyBase[i])
        {
            if (s_Assign.slot == 0)
            {
                inputAssignDoneKbm();
                return 1;
            }
            if (s_Assign.seating)
            {   /* ...and on the keyboard */
                inputAssignDoneSkip();
                return 1;
            }
        }
        else if (!keys[i])
        {
            s_Assign.keyBase[i] = 0;
        }
    }
    return 0;
}

/**
 * After Tick said 1: the DEVICE index the page should now show - the pad
 * that landed in the slot, or 0 for the keyboard (player 1's, or a keyboard
 * of the player's own). -1 = nothing happened (timed out or Escape). -2 =
 * player 1 skipped this player (only from portInputAssignBeginEx). Ends the
 * arm.
 */
s32 portInputAssignTake(void)
{
    extern void portBindCooldownStart(void);
    const int slot = s_Assign.slot;
    const int result = s_Assign.result;
    s32 dev = -1;
    s32 d;

    if (slot < 0)
    {
        return -1;
    }
    if (result == 0 || result == 3)
    {
        dev = 0;
    }
    else if (result == 1)
    {
        dev = 0;
        for (d = 1; d < portInputDeviceCount(); d++)
        {
            if (portInputDeviceSlot(d) == slot)
            {
                dev = d;
                break;
            }
        }
    }
    else if (result == 2)
    {
        dev = -2;   /* portInputAssignBeginEx: player 1 skipped this player */
    }
    if (result >= 0)
    {
        portBindCooldownStart();   /* the press that assigned must not also confirm the row */
    }
    portInputAssignCancel();
    return dev;
}
