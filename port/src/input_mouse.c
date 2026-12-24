/**
 * input_mouse.c - the mouse: capture, the virtual cursor, look deltas; a seatless machine's raw read.
 * Split out of input_pc.c; the shared state and helpers are in input_internal.h.
 */
#include "input_internal.h"

/* ---- mouse -------------------------------------------------------------- */

/**
 * Per-poll mouse upkeep, called from videoGetPad (once per joy poll):
 * lock on click inside the window, unlock on Escape, sample the relative
 * motion. Overwrite - NOT accumulate - so time spent in menus/pause can't
 * bank a huge first-frame camera jump.
 */
/* Capture/release in one place. The OS arrow is never shown over the window
 * while the mouse feature is on (the game draws its own cursor); this only
 * toggles relative mode. portInputMouseUpdate re-asserts both every poll, so
 * anything that re-shows the arrow is corrected. */
/* SDL3 reports mouse positions and deltas in float; the port works in whole
 * window pixels / counts. Positions round once; deltas bank the sub-count
 * remainder so a slow sweep is not lost. */
static float s_RelFracX, s_RelFracY;
static float s_KbmUnownedX, s_KbmUnownedY;   /* this poll's motion of the mice no other slot owns (split mice) */

static int inputRoundPx(float v)
{
    return (int) SDL_lroundf(v);
}

/* the relative motion since the last call, whole counts, remainder banked */
static void inputRelativeMotion(int *dx, int *dy)
{
    float fx = 0.0f, fy = 0.0f;

    if (inputKbmMouseSplit())
    {   /* another slot owns a mouse: the merged state would carry its motion too */
        SDL_GetRelativeMouseState(NULL, NULL);
        fx = s_KbmUnownedX;
        fy = s_KbmUnownedY;
    }
    else
    {
        SDL_GetRelativeMouseState(&fx, &fy);
    }
    fx += s_RelFracX;
    fy += s_RelFracY;
    *dx = inputRoundPx(fx);
    *dy = inputRoundPx(fy);
    s_RelFracX = fx - (float) *dx;
    s_RelFracY = fy - (float) *dy;
}

/* drop whatever relative motion is pending (the pre-lock jump), bank included */
static void inputRelativeMotionDrop(void)
{
    float ux, uy;

    SDL_GetRelativeMouseState(NULL, NULL);
    s_RelFracX = s_RelFracY = 0.0f;
    inputKbmMousePoll(0, &ux, &uy);   /* every device's pending motion too */
    s_KbmUnownedX = s_KbmUnownedY = 0.0f;
}

static void portMouseApplyCapture(int on)
{
    if (on)
    {
        s_WarpPending = 0;   /* a warp issued as the lock flipped must not be judged later */
    }
    inputSetRelativeMouseAll(on);   /* every window of the game's (Player Windows) */
    if (!on)
    {
        inputKbmCaptureReleased();   /* MULTIPLE MICE: per-mouse buttons end with the capture */
    }
    if (s_OptMouse)
    {
        SDL_HideCursor();
    }
    else
    {
        SDL_ShowCursor();
    }
}

/* Take or hand back the pointer. Taking it also drops the motion that built
 * up while it was free, so the view does not jump. */
static void inputMouseSetLocked(int on)
{
    s_MouseLocked = on;
    portMouseApplyCapture(on);
    if (on)
    {
        inputRelativeMotionDrop(); /* drop the pre-lock jump */
    }
}

/* Move the virtual (menu) cursor by a delta, kept inside the main window. */
static void inputMouseVirtualMove(int dx, int dy)
{
    int ww = 0, wh = 0;

    SDL_GetWindowSize(gfx_sdl_get_window(), &ww, &wh);
    s_MouseVX += dx;
    s_MouseVY += dy;
    if (s_MouseVX < 0) s_MouseVX = 0;
    if (s_MouseVY < 0) s_MouseVY = 0;
    if (ww > 0 && s_MouseVX >= ww) s_MouseVX = ww - 1;
    if (wh > 0 && s_MouseVY >= wh) s_MouseVY = wh - 1;
}

/**
 * GE_FAKEMOUSE=dx,dy,after[,until[,1]]: inject a constant relative motion of
 * (dx,dy) counts per poll from poll `after` (to `until`), as if captured (a fifth field of 1:
 * dx,dy counts per 1/60 s of real time, ADDED as a real mouse's are - a long frame holds more),
 * so a headless run can exercise the mouse-look gates. Diagnostic only;
 * never set in midas.ini.
 */
static void inputMouseFakeHarness(void)
{
    static long fdx, fdy, fafter = -1, funtil, freal;
    static Uint64 flast;
    static double fremx, fremy;
    static u32 fpolls;
    if (fafter == -1)
    {
        const char *e = getenv("GE_FAKEMOUSE");
        fafter = 0;
        funtil = 0x7FFFFFFF;
        if (e != NULL && sscanf(e, "%ld,%ld,%ld,%ld,%ld", &fdx, &fdy, &fafter, &funtil, &freal) < 3)
        {
            fafter = 0;
        }
    }
    fpolls++;
    if (fafter > 0 && fpolls >= (u32) fafter && fpolls <= (u32) funtil)
    {
        s_MouseLocked = 1;
        if (freal)
        {
            extern s32 g_PortJoySubPoll;   /* joy.c: a frame's 2nd.. tick polling again */
            const Uint64 now = SDL_GetTicksNS();
            const double f = (flast != 0) ? (double) (now - flast) * 60.0e-9 : 0.0;

            if (g_PortJoySubPoll)
            {   /* GE_NETFPSCAP sleeps between the frame's polls and its first tick, where a slow
                 * renderer spends that time before them: its motion is the next frame's */
                return;
            }

            flast = now;
            fremx += (double) fdx * f;
            fremy += (double) fdy * f;
            s_MouseAccDX += (int) fremx;
            s_MouseAccDY += (int) fremy;
            fremx -= (double) (int) fremx;
            fremy -= (double) (int) fremy;
            return;
        }
        /* SET (not add): the per-tick value stays "fdx per tick" at any
         * poll:tick ratio, keeping the headless recipes' rates stable */
        s_MouseAccDX = (int) fdx;
        s_MouseAccDY = (int) fdy;
    }
}

void portInputMouseUpdate(void)
{
    /* read ONCE per poll: the latch is one-shot, so testing it separately in
     * the two lock branches below would swallow every other press */
    const int grabtoggle = inputGrabTogglePressed();
    int dx = 0, dy = 0;
    int ax = 0, ay = 0;
    float fax = 0.0f, fay = 0.0f;

    s_MouseButtons = SDL_GetMouseState(&fax, &fay);
    {   /* Player Windows: SDL3 reports the pointer relative to the window
         * under it. A secondary window shows a copy of the main window (menus),
         * so map its pixels onto the main window's, which the free cursor
         * below and the menus measure in. */
        SDL_Window *mf = SDL_GetMouseFocus();
        if (mf != NULL && mf != gfx_sdl_get_window() && gfx_player_windows_active() >= 2
            && gfx_player_window_owns_id(SDL_GetWindowID(mf)))
        {
            int mw = 0, mh = 0, sw = 0, sh = 0;
            SDL_GetWindowSize(gfx_sdl_get_window(), &mw, &mh);
            SDL_GetWindowSize(mf, &sw, &sh);
            if (mw > 0 && mh > 0 && sw > 0 && sh > 0)
            {
                fax = fax * (float) mw / (float) sw;
                fay = fay * (float) mh / (float) sh;
            }
        }
    }
    if (s_MouseLocked && inputKbmMouseSplit())
    {   /* another player's clicks are not player 1's; SDL stamps buttons per
         * mouse only in relative mode, so free (menus) the merged state stays */
        s_MouseButtons = inputKbmUnownedMouseButtons();
    }
    ax = inputRoundPx(fax);
    ay = inputRoundPx(fay);
    if (ax != s_PollX || ay != s_PollY || !s_PollValid)
    {
        /* previous DISTINCT position for the park's direction test (s_PollX) */
        s_PollPrevX = s_PollValid ? s_PollX : ax;
        s_PollPrevY = s_PollValid ? s_PollY : ay;
        s_PollX = ax;
        s_PollY = ay;
        s_PollValid = 1;
    }

    { /* per-poll re-assert: the arrow stays hidden over the window for the
       * life of the mouse feature (and returns if it is turned off) */
        const int wantshow = s_OptMouse ? 0 : 1;
        if ((SDL_CursorVisible() ? 1 : 0) != wantshow)
        {
            if (wantshow)
            {
                SDL_ShowCursor();
            }
            else
            {
                SDL_HideCursor();
            }
        }
    }

    if (!s_OptMouse)
    {
        if (s_MouseLocked)
        {
            inputMouseSetLocked(0);
        }
        s_MouseDX = s_MouseDY = 0;
        s_MouseAccDX = s_MouseAccDY = 0;
        s_MouseMoved = 0;
        s_MouseMovedAcc = s_MouseMovedTick = 0;
        return;
    }

    {
        /* NOT SDL_GL_GetCurrentWindow(): that answers for THIS thread's GL
         * context, which is NULL in render-thread mode (the GL context
         * lives on the render thread) - focus read as 0 forever and the
         * mouse never captured. gfx_sdl_get_window() is the window itself. */
        /* Player Windows: the game is focused while ANY of its windows is,
         * so a player at their own window keeps (and can take) the lock */
        int focus = gfx_player_windows_active() >= 2
            ? gfx_player_windows_focused() != 0
            : (SDL_GetWindowFlags(gfx_sdl_get_window()) & SDL_WINDOW_INPUT_FOCUS) != 0;
        int click = (s_MouseButtons & SDL_BUTTON_LMASK) != 0;

        if (s_MouseLocked && !focus)
        {
            /* alt-tab / click on another window: hand the pointer back at
             * once (see s_PollX). Both lock modes; the re-capture branches
             * below are already gated on focus. */
            inputMouseSetLocked(0);
            portConLogf("ge: input: mouse released (window lost focus)\n");
        }

        if (s_OptSmartLock)
        {
            /* SMART MOUSE LOCK: hold the pointer exactly while gameplay owns it
             * (bondview2.c portGameplayHasPointer, the stick's own permission
             * predicate) and hand it back for menus, the watch, pause and
             * cutscenes. Escape frees the pointer until the player clicks back
             * in, even across menus, so auto-lock doesn't retake it on the next
             * poll. */
            int want = portGameplayHasPointer() || inputKbmOtherSlotWantsPointer();   /* ...or a split-screen mouse's player */

            /* F1, not Escape (spec section 6): Escape is the watch key now. */
            if (s_MouseLocked && grabtoggle)
            {
                s_MouseFreed = 1;
                inputMouseSetLocked(0);
                portConLogf("ge: input: mouse released (F1) - F1 or a click takes it back\n");
            }
            else if (s_MouseFreed && focus && (click || grabtoggle))
            {
                s_MouseFreed = 0;
            }

            /* transitions only - if this pair ever spams, the predicate is
             * flickering and THAT is the bug, not the logging */
            if (s_MouseLocked && !want)
            {
                inputMouseSetLocked(0);
                portConLogf("ge: input: mouse released (smart lock: gameplay does not own the pointer)\n");
            }
            else if (!s_MouseLocked && want && focus && !s_MouseFreed)
            {
                inputMouseSetLocked(1);
                portConLogf("ge: input: mouse captured (smart lock: gameplay)\n");
            }
        }
        else if (!s_MouseLocked && ((click && !s_ClickIsTouch) || grabtoggle) && focus)
        {   /* not on a touch tap: captured, every later tap pressed what
             * the crosshair was already on, never the tapped item */
            inputMouseSetLocked(1);
            if (grabtoggle)
            {
                portConLogf("ge: input: mouse captured (F1)\n");
            }
        }
        else if (s_MouseLocked && grabtoggle)
        {
            inputMouseSetLocked(0);
            portConLogf("ge: input: mouse released (F1)\n");
        }
    }

    /* MULTIPLE MICE: each owning slot banks its mouse's motion (captured) or
     * drops it (free); slot 0's unowned sum feeds inputRelativeMotion below */
    inputKbmMousePoll(s_MouseLocked, &s_KbmUnownedX, &s_KbmUnownedY);
    if (s_MouseLocked)
    {
        /* re-assert relative mode per poll while gameplay owns the pointer
         * (the cursor-visibility re-assert above covers the arrow); every
         * window, so one created under the lock gets it too */
        if (!SDL_GetWindowRelativeMouseMode(gfx_sdl_get_window()))
        {
            portMouseApplyCapture(1);
        }
        else if (gfx_player_windows_active() >= 2)
        {
            int p;
            for (p = 1; p < 4; p++)
            {
                SDL_Window *pwin = (SDL_Window *) gfx_player_window_handle(p);
                if (pwin != NULL && !SDL_GetWindowRelativeMouseMode(pwin))
                {
                    portMouseApplyCapture(1);
                    break;
                }
            }
        }
        inputRelativeMotion(&dx, &dy);
        /* keep the virtual cursor tracking while captured, so menus opened
         * from gameplay (watch) can still be mouse-driven */
        inputMouseVirtualMove(dx, dy);
        s_MouseMoved = (dx != 0 || dy != 0);
    }
    else
    {
        if (s_WarpPending)
        {
            s_WarpPending = 0;
            if (!s_FreeDelta && ax == s_WarpFromX && ay == s_WarpFromY
                && (s_WarpToX != s_WarpFromX || s_WarpToY != s_WarpFromY))
            {
                s_FreeDelta = 1;
                portConLogf("ge: input: pointer warp ignored by the platform - menu cursor now tracks mouse deltas\n");
            }
            /* the poll after a warp carries the warp's own jump (or, when
             * ignored, none) - never a hand movement to apply */
            s_FreeLastX = ax;
            s_FreeLastY = ay;
            s_FreeLastValid = 1;
            s_MouseMoved = 0;
        }
        else if (s_FreeDelta)
        {
            int fdx = s_FreeLastValid ? ax - s_FreeLastX : 0;
            int fdy = s_FreeLastValid ? ay - s_FreeLastY : 0;

            s_FreeLastX = ax;
            s_FreeLastY = ay;
            s_FreeLastValid = 1;
            inputMouseVirtualMove(fdx, fdy);
            s_MouseMoved = (fdx != 0 || fdy != 0) && !(s_OptBgInput && !SDL_GetAtomicInt(&s_WindowFocused));
        }
        else if (s_TouchOwnsCursor && ax == s_TouchCursorOsX && ay == s_TouchCursorOsY)
        {   /* padN_touchpad=cursor put the cursor here: it stays until the real pointer moves */
            s_MouseMoved = 0;
        }
        else
        {
            /* background_input: a pointer crossing the unfocused window
             * must not steer the menus the pad is driving */
            s_TouchOwnsCursor = 0;
            s_MouseMoved = (ax != s_MouseVX || ay != s_MouseVY) && !(s_OptBgInput && !SDL_GetAtomicInt(&s_WindowFocused));
            s_MouseVX = ax;
            s_MouseVY = ay;
        }
    }
    {   /* PAD EXTRAS: padN_touchpad=cursor, player 1's pad moves the same cursor */
        int tmoved = 0;

        inputTouchCursorPoll(&s_MouseVX, &s_MouseVY, &tmoved);
        if (tmoved)
        {
            s_MouseMoved = 1;
            if (!s_MouseLocked && !s_FreeDelta)
            {
                s_TouchOwnsCursor = 1;
                s_TouchCursorOsX = ax;
                s_TouchCursorOsY = ay;
            }
        }
    }
    s_MouseAccDX += dx; /* consumed (and zeroed) once per sim tick, see above */
    s_MouseAccDY += dy;
    s_MouseMovedAcc |= s_MouseMoved;

    inputMouseFakeHarness();   /* GE_FAKEMOUSE, a no-op without it */
}

/**
 * Once per SIM TICK (joy.c joyConsumeSamplesWrapper): hand the sim the
 * motion of every poll since its last tick, then start the next window.
 * Every reader (portInputMouseLookDelta / ...Deg / the aim path) keeps
 * seeing one stable s_MouseDX/DY for the whole tick.
 */
void portInputMouseTickConsume(void)
{
    {
        s_MouseDX = s_MouseAccDX;
        s_MouseDY = s_MouseAccDY;
        s_MouseAccDX = 0;
        s_MouseAccDY = 0;
    }
    s_MouseMovedTick = s_MouseMovedAcc;
    s_MouseMovedAcc = 0;
    inputGyroTickConsume();   /* GYRO AIMING: the same window, per pad */
    inputTouchTickConsume();  /* PAD EXTRAS: padN_touchpad=look, the same */
    inputKbmTickConsume();    /* MULTIPLE MICE: the owning slots' windows */
    { /* GE_INPUTREC / GE_INPUTPLAY key every record to the sim tick (inputrec.c) */
        extern void portInputRecTick(void);
        portInputRecTick();
    }
}

/**
 * 1 = some poll since the last sim tick saw the pointer move. At uncapped tick
 * rates the pump polls many times per tick, so the per-poll flag was usually 0
 * on the last poll and the menu cursor lagged; every reader within one tick now
 * agrees on this.
 */
s32 portInputMouseMovedThisTick(void)
{
    return s_MouseMovedTick;
}

/** Virtual absolute position (window px) + whether it moved this poll. */
void portInputMouseWindowPos(s32 *x, s32 *y, s32 *moved)
{
    if (x) *x = s_MouseVX;
    if (y) *y = s_MouseVY;
    if (moved) *moved = s_MouseMoved;
}

/**
 * Re-seat the mouse at a window position after the menu warps its cursor.
 * Captured: just move the virtual cursor. Free: also warp the real pointer,
 * since the virtual cursor is re-read from the OS pointer every poll.
 */
static void mouseWarpFree(s32 x, s32 y, s32 parkaxes)
{
    extern SDL_Window *gfx_sdl_get_window(void); /* see focus note above */
    SDL_Window *w = gfx_sdl_get_window();
    SDL_WindowFlags fl;
    int ox = 0, oy = 0;
    float fox = 0.0f, foy = 0.0f;

    if (w == NULL)
    {
        return;
    }
    fl = SDL_GetWindowFlags(w);
    if (!(fl & SDL_WINDOW_INPUT_FOCUS) || !(fl & SDL_WINDOW_MOUSE_FOCUS))
    {
        /* another app's pointer, or ours but off the window: never yank
         * it back (alt-tab, second monitor) - see s_PollX */
        return;
    }
    SDL_GetMouseState(&fox, &foy);
    ox = inputRoundPx(fox);
    oy = inputRoundPx(foy);
    if (parkaxes != 0)
    {
        /* clamp park: only on a move back toward the band along a clamped
         * axis; outward travel and rest leave the pointer where it is */
        int mx = s_PollValid ? s_PollX - s_PollPrevX : 0;
        int my = s_PollValid ? s_PollY - s_PollPrevY : 0;
        int inward = 0;

        if ((parkaxes & 1) && x != ox && mx != 0 && ((x > ox) == (mx > 0))) inward = 1;
        if ((parkaxes & 2) && y != oy && my != 0 && ((y > oy) == (my > 0))) inward = 1;
        if (!inward)
        {
            return;
        }
    }
    s_WarpFromX = ox;
    s_WarpFromY = oy;
    s_WarpToX = x;
    s_WarpToY = y;
    s_WarpPending = 1;   /* judged on the next poll, see s_FreeDelta */
    SDL_WarpMouseInWindow(w, (float) x, (float) y);
}

void portInputMouseWarp(s32 x, s32 y)
{
    s_MouseVX = x;
    s_MouseVY = y;
    if (!s_MouseLocked)
    {
        mouseWarpFree(x, y, 0);
    }
    s_MouseMoved = 0;
    s_MouseMovedAcc = s_MouseMovedTick = 0;   /* the warp swallows this tick's motion, as before */
}

/**
 * Clamp PARK: portInputMouseWarp for a cursor the menu clamped to its box.
 * axes bit 1 = x was clamped, bit 2 = y was clamped. The virtual cursor
 * always takes the clamp; the OS pointer is only pulled to it on a move
 * back toward the box along a clamped axis (see s_PollX).
 */
void portInputMousePark(s32 x, s32 y, s32 axes)
{
    s_MouseVX = x;
    s_MouseVY = y;
    if (!s_MouseLocked)
    {
        mouseWarpFree(x, y, axes);
    }
    s_MouseMoved = 0;
}

/* the spectator menu's raw read (port_specinput.h): player 1's pad when it is
 * port-driven (an N64-class pad stays on the emulated N64 pad, which maps it
 * natively), the merged keyboard and the mouse's look this tick */
static f32 inputSpecAxis(SDL_Gamepad *gc, SDL_GamepadAxis a, f32 dz)
{
    f32 v = (f32) SDL_GetGamepadAxis(gc, a) / 32767.0f;

    if (v > -dz && v < dz)
    {
        return 0.0f;
    }
    v = (v > 0.0f) ? (v - dz) / (1.0f - dz) : (v + dz) / (1.0f - dz);
    return (v > 1.0f) ? 1.0f : (v < -1.0f) ? -1.0f : v;
}

void portInputSpecRead(u32 *pad, f32 axes[6], u32 *keys, f32 *mdx, f32 *mdy)
{
    static const struct { SDL_GamepadButton b; u32 bit; } btn[] = {
        { SDL_GAMEPAD_BUTTON_SOUTH, SPECPAD_A }, { SDL_GAMEPAD_BUTTON_EAST, SPECPAD_B },
        { SDL_GAMEPAD_BUTTON_WEST, SPECPAD_X }, { SDL_GAMEPAD_BUTTON_NORTH, SPECPAD_Y },
        { SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, SPECPAD_LB }, { SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, SPECPAD_RB },
        { SDL_GAMEPAD_BUTTON_BACK, SPECPAD_BACK }, { SDL_GAMEPAD_BUTTON_START, SPECPAD_START },
        { SDL_GAMEPAD_BUTTON_LEFT_STICK, SPECPAD_LS }, { SDL_GAMEPAD_BUTTON_RIGHT_STICK, SPECPAD_RS },
        { SDL_GAMEPAD_BUTTON_DPAD_UP, SPECPAD_DUP }, { SDL_GAMEPAD_BUTTON_DPAD_DOWN, SPECPAD_DDOWN },
        { SDL_GAMEPAD_BUTTON_DPAD_LEFT, SPECPAD_DLEFT }, { SDL_GAMEPAD_BUTTON_DPAD_RIGHT, SPECPAD_DRIGHT },
    };
    static const struct { SDL_Scancode k; u32 bit; } key[] = {
        { SDL_SCANCODE_W, SPECKEY_W }, { SDL_SCANCODE_A, SPECKEY_A }, { SDL_SCANCODE_S, SPECKEY_S },
        { SDL_SCANCODE_D, SPECKEY_D }, { SDL_SCANCODE_Q, SPECKEY_Q }, { SDL_SCANCODE_E, SPECKEY_E },
        { SDL_SCANCODE_SPACE, SPECKEY_SPACE }, { SDL_SCANCODE_LCTRL, SPECKEY_CTRL }, { SDL_SCANCODE_RCTRL, SPECKEY_CTRL },
        { SDL_SCANCODE_LSHIFT, SPECKEY_SHIFT }, { SDL_SCANCODE_RSHIFT, SPECKEY_SHIFT }, { SDL_SCANCODE_TAB, SPECKEY_TAB },
        { SDL_SCANCODE_RETURN, SPECKEY_ENTER }, { SDL_SCANCODE_KP_ENTER, SPECKEY_ENTER }, { SDL_SCANCODE_ESCAPE, SPECKEY_ESC },
        { SDL_SCANCODE_BACKSPACE, SPECKEY_BACK }, { SDL_SCANCODE_UP, SPECKEY_UP }, { SDL_SCANCODE_DOWN, SPECKEY_DOWN },
        { SDL_SCANCODE_LEFT, SPECKEY_LEFT }, { SDL_SCANCODE_RIGHT, SPECKEY_RIGHT },
        { SDL_SCANCODE_P, SPECKEY_P }, { SDL_SCANCODE_H, SPECKEY_H }, { SDL_SCANCODE_C, SPECKEY_C },
        { SDL_SCANCODE_V, SPECKEY_V }, { SDL_SCANCODE_LEFTBRACKET, SPECKEY_LBRACKET },
        { SDL_SCANCODE_RIGHTBRACKET, SPECKEY_RBRACKET }, { SDL_SCANCODE_COMMA, SPECKEY_COMMA },
        { SDL_SCANCODE_PERIOD, SPECKEY_PERIOD },
    };
    SDL_Gamepad *gc = s_Pads[0];
    const bool *ks;
    size_t i;

    *pad = 0;
    *keys = 0;
    for (i = 0; i < 6; i++)
    {
        axes[i] = 0.0f;
    }
    if (gc != NULL && !portInputPadIsN64(0))
    {
        *pad = SPECPAD_ANY;
        for (i = 0; i < sizeof(btn) / sizeof(btn[0]); i++)
        {
            if (SDL_GetGamepadButton(gc, btn[i].b))
            {
                *pad |= btn[i].bit;
            }
        }
        axes[0] = inputSpecAxis(gc, SDL_GAMEPAD_AXIS_LEFTX, 0.18f);
        axes[1] = -inputSpecAxis(gc, SDL_GAMEPAD_AXIS_LEFTY, 0.18f);
        axes[2] = inputSpecAxis(gc, SDL_GAMEPAD_AXIS_RIGHTX, 0.18f);
        axes[3] = -inputSpecAxis(gc, SDL_GAMEPAD_AXIS_RIGHTY, 0.18f);
        axes[4] = inputSpecAxis(gc, SDL_GAMEPAD_AXIS_LEFT_TRIGGER, 0.08f);
        axes[5] = inputSpecAxis(gc, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, 0.08f);
    }
    ks = (SDL_GetAtomicInt(&s_WindowFocused) || s_OptBgInput) ? SDL_GetKeyboardState(NULL) : NULL;
    {   /* the console / the on-screen keyboard owns the keys (videoGetPad blanks
         * the game's the same way): typing there must not pause, seek, fly or
         * switch the spectator's view */
        extern s32 portTextInputActive(void);   /* video.c */
        if (portConIsOpen() || portTextInputActive())
        {
            ks = NULL;
        }
    }
    for (i = 0; ks != NULL && i < sizeof(key) / sizeof(key[0]); i++)
    {
        if (ks[key[i].k])
        {
            *keys |= key[i].bit;
        }
    }
    portInputMouseLookDeltaDeg(0, mdx, mdy);
}

/** midas.ini show_input: the bondview stick X/Y overlay reads this. */
s32 portInputShowInput(void)
{
    return s_OptShowInput;
}

u32 portInputMouseButtons(void)
{
    /* buttons only count while captured - clicking around an unlocked
     * window (or the lock-click itself... which does land; acceptable,
     * PD behaves the same) shouldn't fire wildly. Keep it simple: report
     * always; binds only matter in-game where the mouse is locked. */
    return s_MouseButtons;
}

/* this tick's counts for a slot's mouse: slot 0 the merged (or unowned)
 * mouse, else the slot's own; 0 = no mouse drives this slot now */
static int inputSlotMouseCounts(s32 slot, int *dx, int *dy)
{
    *dx = *dy = 0;
    if (!s_OptMouse || !s_MouseLocked)
    {
        return 0;
    }
    if (slot == 0)
    {   /* p1_hybrid=0 with a pad owning player 1: a bumped mouse must not
         * turn Bond either - only the keys were muted. Gameplay is the only
         * reader of these deltas. */
        if (portInputP1KbmMuted())
        {
            return 0;
        }
        *dx = s_MouseDX;
        *dy = s_MouseDY;
        return 1;
    }
    if (!portInputSlotHasMouse(slot))
    {
        return 0;
    }
    *dx = s_SlotMouseDX[slot];
    *dy = s_SlotMouseDY[slot];
    return 1;
}

/**
 * Consumed once per game tick by bondviewProcessInput, on the tick of the
 * player whose slot owns a mouse (slot 0 = the merged mouse).
 * PD's exact scaling: sens * (raw / 3.5) * 0.022 -> a stick-normalized
 * [-1..1]-ish term the caller adds before the FOV scale.
 */
void portInputMouseLookDelta(s32 slot, f32 *dx, f32 *dy)
{
    f32 mx = 0.0f, my = 0.0f;
    int cx, cy;

    if (inputSlotMouseCounts(slot, &cx, &cy))
    {
        mx = s_OptMouseSensX * ((f32) cx / 3.5f) * 0.022f;
        my = s_OptMouseSensY * ((f32) cy / 3.5f) * 0.022f;
    }
    if (dx) *dx = mx;
    if (dy) *dy = my;
}

/**
 * DIRECT-mode deltas, in degrees of camera rotation before FOV scaling,
 * following the 1964 GEPD mouse injector (GPL-2.0) but reimplemented against
 * our own state.
 *
 * Degrees per mouse count = counts * SENSITIVITY / 400, with the FOV ratio (fov
 * / basefov) applied by the caller. midas.ini's mouse_sens_x/y sit where the
 * injector's SENSITIVITY/40 does. There is no smoothing, accumulation or
 * acceleration (no mouse acceleration, by design).
 */
void portInputMouseLookDeltaDeg(s32 slot, f32 *dxdeg, f32 *dydeg)
{
    f32 mx = 0.0f, my = 0.0f;
    int cx, cy;

    if (inputSlotMouseCounts(slot, &cx, &cy))
    {
        /* /2.5 normalises midas.ini's existing default (mouse_sens_x = 2.5,
         * tuned for the old rate path) onto the injector's own default of
         * SENSITIVITY 40 - so a stock midas.ini gives stock 1964 feel and the
         * knob scales from there instead of meaning something new. */
        mx = ((f32) cx / 10.0f) * (s_OptMouseSensX / 2.5f);
        my = ((f32) cy / 10.0f) * (s_OptMouseSensY / 2.5f);
        if (s_OptMouseAccel > 0)
        {   /* MOUSE ACCELERATION ([input] mouse_accel): gain = 1 + k * the
             * swipe's speed, in counts per 60 Hz field by real time (so the
             * tick rate does not change it), capped at twice the knee. */
            static const f32 k[4] = { 0.0f, 0.25f, 0.5f, 1.0f };
            static Uint64 last[4];
            const int s = (slot >= 0 && slot < 4) ? (int) slot : 0;
            const Uint64 now = SDL_GetTicksNS();
            f32 fields = (last[s] != 0) ? (f32) ((double) (now - last[s]) / (1e9 / 60.0)) : 1.0f;
            f32 speed;
            f32 gain;

            last[s] = now;
            if (fields < 0.25f) fields = 0.25f;   /* a burst of calls in one frame */
            if (fields > 4.0f) fields = 4.0f;     /* after a pause: no stale boost */
            speed = SDL_sqrtf((f32) cx * cx + (f32) cy * cy) / fields;
            speed /= 20.0f;                       /* the knee: 20 counts a field */
            if (speed > 2.0f) speed = 2.0f;
            gain = 1.0f + k[s_OptMouseAccel] * speed;
            mx *= gain;
            my *= gain;
        }
    }
    if (dxdeg) *dxdeg = mx;
    if (dydeg) *dydeg = my;
}

/** midas.ini [input] mouse_mode - 1 = direct angle (default), 0 = legacy rate. */
s32 portInputMouseDirectMode(void)
{
    return s_OptMouseMode != 0;
}

/** midas.ini [input] mouse_sens_aim - crosshair speed multiplier in aim mode. */
f32 portInputMouseAimScale(void)
{
    return (s_OptMouseSensAim > 0.0f) ? s_OptMouseSensAim : 1.0f;
}
