/**
 * video_text.c - typing for the on-screen keyboard, the error box, PNG loading and the
 * ROM file picker
 *
 * Split out of video.c (which was 7,400 lines); the code is unchanged. What
 * the video files share is declared in video_internal.h. GE_VIDEO builds only.
 */
#ifdef GE_VIDEO
#include "video_internal.h"

/** A modal error box for failures before there is a game to show them (today
  * only "no usable ROM", romdata.c).
 * SDL allows this before SDL_Init, which matters because romdataInit runs
 * before videoInit. Never shown in automated runs (GE_FRAMES, or GE_NOMSGBOX),
 * since the modal box would hang the harness. */
/* ---- Typing, for the on-screen keyboard ----
 *
 * The on-screen keyboard (front.c) is for pad players; anyone with a keyboard
 * can just type. This uses SDL_EVENT_TEXT_INPUT, the only source that gets layouts,
 * shift and dead keys right; it arrives on the fast3d event pump. Backspace,
 * Return and Escape are not text, so they come through the key latch beside it.
 *
 * Input is an ordered queue, not one char and one key, because rollover, a
 * frame hitch or an IME commit can deliver several in one pump and a char then
 * Backspace must apply in order. The OSK takes one entry per tick. */
#define PORT_TEXT_QUEUE 32
static s32  s_TextQueue[PORT_TEXT_QUEUE]; /* > 0 a character, < 0 -PORTTEXT_* */
static s32  s_TextHead, s_TextCount;
s32  s_TextActive;
/* keys already down when typing started (the Return or E that pressed
 * TYPE): their auto-repeat is not typing, so nothing is taken until they are
 * let go */
static bool s_TextStartHeld[SDL_SCANCODE_COUNT];
static s32  s_TextStartAny;

/* SDL3 text input is per window; the window is gfx_sdl3.cpp's. Before it
 * exists the start fails and portTextInputPoll retries it next pump. */
#ifndef GE_XBOX
extern SDL_Window *gfx_sdl_get_window(void);
#endif
#ifndef GE_XBOX
/** input_pc.c too: the text session on the main window and, with Player
 *  Windows on, every secondary (a focused one gets no text otherwise). */
void portTextSdlAllWindows(s32 on)
{
    int p;

    for (p = 0; p < 4; p++)
    {
        SDL_Window *w = (p == 0) ? gfx_sdl_get_window() : (SDL_Window *) gfx_player_window_handle(p);
        if (w == NULL || (p > 0 && gfx_player_windows_active() < 2))
        {
            continue;
        }
        if (on)
        {
            SDL_StartTextInput(w);
        }
        else
        {
            SDL_StopTextInput(w);
        }
    }
}
#endif

static void portTextSdlStart(void)
{
#ifdef GE_XBOX
    SDL_StartTextInput();
#else
    portTextSdlAllWindows(1);
#endif
}

void portTextSdlStop(void)
{
#ifdef GE_XBOX
    SDL_StopTextInput();
#else
    portTextSdlAllWindows(0);
#endif
}

static void portTextQueuePush(s32 v)
{
    if (s_TextCount < PORT_TEXT_QUEUE)
    {
        s_TextQueue[(s_TextHead + s_TextCount) % PORT_TEXT_QUEUE] = v;
        s_TextCount++;
    }
}

/** 1 = a key that was down when typing started is still down. */
static s32 portTextStartStillHeld(void)
{
    const bool *k;
    s32 i, any = 0;

    if (!s_TextStartAny)
    {
        return 0;
    }
    k = SDL_GetKeyboardState(NULL);
    for (i = 0; i < SDL_SCANCODE_COUNT; i++)
    {
        if (s_TextStartHeld[i])
        {
            if (k != NULL && k[i]) any = 1;
            else s_TextStartHeld[i] = 0;
        }
    }
    s_TextStartAny = any;
    return any;
}

/** 1 = a capital would be typed right now (shift held, or caps lock on). */
s32 portVideoCapsState(void)
{
    const SDL_Keymod m = SDL_GetModState();
    s32 caps = (m & SDL_KMOD_CAPS) ? 1 : 0;

    if (m & SDL_KMOD_SHIFT)
    {
        caps = !caps;
    }
    return caps;
}

void portTextInputStart(void)
{
    const bool *k = SDL_GetKeyboardState(NULL);

    s_TextCount = 0;
    s_TextActive = 1;
    if (k != NULL)
    {   /* remember keys already down when typing started */
        SDL_memcpy(s_TextStartHeld, k, sizeof(s_TextStartHeld));
        s_TextStartAny = 1;
    }
    portTextSdlStart();
}

void portTextInputStop(void)
{
    if (s_TextActive)
    {   /* Whatever is down as typing stops (the accepting Return, a held
         * letter) was text: hold it over (videoGetPad, "a blank must not end in
         * a press") so it cannot become a fresh START/use/C press. Needed here
         * too because the frame pump can run after the last blanked poll. */
        const bool *k = SDL_GetKeyboardState(NULL);

        if (k != NULL)
        {
            SDL_memcpy(sHeldOverKeys, k, sizeof(sHeldOverKeys));
            sHeldOverAny = 1;
        }
    }
    s_TextActive = 0;
    s_TextCount = 0;
    s_TextStartAny = 0;
    if (!portConIsOpen())
    {   /* one SDL text session for both - the open console's prompt
         * still needs it */
        portTextSdlStop();
    }
}

s32 portTextInputActive(void)
{
    return s_TextActive;
}

/** netchat.c: 1 = Return or Escape is still down. The chat line keeps the
 *  typing session (and so the blank) until the key that ended it is up, so
 *  nothing that reads keys raw (the spectator's menu) sees it as a press. */
s32 portTextEndKeyHeld(void)
{
    const bool *k = SDL_GetKeyboardState(NULL);

    return k != NULL && (k[SDL_SCANCODE_RETURN] || k[SDL_SCANCODE_KP_ENTER] || k[SDL_SCANCODE_ESCAPE]);
}

/** 1 = SDL is delivering text. Closing the console turns it off under typing. */
static s32 portTextSdlActive(void)
{
#ifdef GE_XBOX
    return 1; /* the shim has no text input to lose (xbox_sdl_shim.h) */
#else
    return SDL_TextInputActive(gfx_sdl_get_window()) ? 1 : 0;
#endif
}

/** From the event pump. Only while typing is on and the tilde console is
  * closed: the console's event watch sees the
 * same events first and cannot consume them, so its keystrokes (and the Return
 * that ran a command) would reach the name. */
void portTextInputPushChar(char c)
{
    if (s_TextActive && !portConIsOpen() && c >= 0x20 && c < 0x7F && !portTextStartStillHeld())
    {
        portTextQueuePush((s32) (unsigned char) c);
    }
}

void portTextInputPushKey(s32 which)
{
    /* SDL text input off under typing = the console just closed and stopped it
     * (inputConsoleToggle; portTextInputPoll takes it back): the watch ran
     * first, so the Escape that closed it, or a Return the same pump drained,
     * was the prompt's - not a cancel or an OK for the name */
    if (s_TextActive && !portConIsOpen() && portTextSdlActive() && which > 0 && !portTextStartStillHeld())
    {
        portTextQueuePush(-which);
    }
}

/**
 * Take the next thing typed, oldest first: a character in *chr (0 = none) or
 * one of PORTTEXT_* in *key - one of the two per call. It is taken, so
 * a caller that ignores the result does not see it again a frame later.
 */
void portTextInputPoll(char *chr, s32 *key)
{
    s32 v = 0;

    if (s_TextActive && !portConIsOpen() && !portTextSdlActive())
    {   /* Closing the console stops SDL text input under a still-typing
         * keyboard; restart it here, after the pump that closed it, which also
         * keeps the closing grave's own text out of the name. */
        portTextSdlStart();
    }
    if (s_TextCount > 0)
    {   /* one entry per call, in typed order */
        v = s_TextQueue[s_TextHead];
        s_TextHead = (s_TextHead + 1) % PORT_TEXT_QUEUE;
        s_TextCount--;
    }
    if (chr != NULL)
    {
        *chr = (v > 0) ? (char) v : '\0';
    }
    if (key != NULL)
    {
        *key = (v < 0) ? -v : 0;
    }
}

void portShowErrorBox(const char *title, const char *text)
{
    if (getenv("GE_FRAMES") != NULL || getenv("GE_NOMSGBOX") != NULL)
    {
        return;
    }
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, title, text, NULL);
}

#ifndef GE_XBOX /* no desktop on the console: romdata.c's weak no-dialog default */
/* the no-ROM file dialog's answer; the callback may run on another thread */
static SDL_AtomicInt s_RomPickState; /* 0 open, 1 picked, 2 cancelled or failed */
static char s_RomPickPath[1200];

static void SDLCALL videoRomPickDone(void *userdata, const char *const *filelist, int filter)
{
    (void) userdata;
    (void) filter;
    if (filelist == NULL)
    {
        portConLogf("ge: romdata: file dialog failed: %s\n", SDL_GetError());
    }
    else if (filelist[0] != NULL && filelist[0][0] != '\0') /* zenity's cancel is one empty name */
    {
        SDL_strlcpy(s_RomPickPath, filelist[0], sizeof(s_RomPickPath));
        SDL_SetAtomicInt(&s_RomPickState, 1);
        return;
    }
    SDL_SetAtomicInt(&s_RomPickState, 2);
}

/**
 * A picture file, decoded by SDL's own PNG loader (SDL 3.4) into malloc'd RGBA8,
 * top-down. 0 = no file, not a PNG, or too big (the page draws its blank card).
 */
s32 portImageLoadPng(const char *path, s32 *w, s32 *h, u8 **rgba)
{
#if SDL_VERSION_ATLEAST(3, 4, 0)
    SDL_Surface *src;
    SDL_Surface *conv;
    s32 y;

    *rgba = NULL;
    *w = *h = 0;
    src = SDL_LoadPNG(path);
    if (src == NULL)
    {
        return 0;
    }
    conv = SDL_ConvertSurface(src, SDL_PIXELFORMAT_RGBA32);
    SDL_DestroySurface(src);
    if (conv == NULL || conv->w <= 0 || conv->h <= 0 || conv->w > 4096 || conv->h > 4096)
    {
        SDL_DestroySurface(conv);
        return 0;
    }
    *rgba = (u8 *) malloc((size_t) conv->w * (size_t) conv->h * 4);
    if (*rgba != NULL)
    {
        for (y = 0; y < conv->h; y++)
        {
            memcpy(*rgba + (size_t) y * (size_t) conv->w * 4, (const u8 *) conv->pixels + (size_t) y * (size_t) conv->pitch,
                   (size_t) conv->w * 4);
        }
        *w = conv->w;
        *h = conv->h;
    }
    SDL_DestroySurface(conv);
    return *rgba != NULL;
#else
    (void) path;
    *rgba = NULL;
    *w = *h = 0;
    return 0;   /* SDL before 3.4 has no PNG loader: the page draws its blank card */
#endif
}

/**
 * romdata.c, at boot when no ROM was found: a native open-file dialog for the
 * cart, on the main thread, pumping events until it answers. 1 = a path in
 * out. Never under the harness (GE_FRAMES, GE_NOINPUT, GE_NOMSGBOX) or without
 * a real display, where the caller's plain message and exit stay.
 */
s32 portRomPickFile(char *out, s32 outlen)
{
    static const SDL_DialogFileFilter filters[] = {
        { "GoldenEye 007 ROM (.z64, .v64, .n64)", "z64;v64;n64" },
        { "All files", "*" },
    };
    static char datadir[1200];
    const char *drv;
    s32 got;

    if (getenv("GE_FRAMES") != NULL || getenv("GE_NOINPUT") != NULL || getenv("GE_NOMSGBOX") != NULL)
    {
        return 0;
    }
#if !defined(_WIN32) && !defined(__APPLE__)
    if ((getenv("DISPLAY") == NULL || getenv("DISPLAY")[0] == '\0')
        && (getenv("WAYLAND_DISPLAY") == NULL || getenv("WAYLAND_DISPLAY")[0] == '\0'))
    {
        return 0; /* a console or ssh session: no desktop to show it on */
    }
#endif
    if (!SDL_InitSubSystem(SDL_INIT_VIDEO))
    {
        portConLogf("ge: romdata: no file dialog (video init failed: %s)\n", SDL_GetError());
        return 0;
    }
    drv = SDL_GetCurrentVideoDriver();
    if (drv == NULL || SDL_strcmp(drv, "dummy") == 0 || SDL_strcmp(drv, "offscreen") == 0)
    {
        SDL_QuitSubSystem(SDL_INIT_VIDEO);
        return 0;
    }
    portConLogf("ge: romdata: no ROM found - opening a file dialog to pick it\n");
    SDL_SetAtomicInt(&s_RomPickState, 0);
    /* outlives the call (the dialog may read it late); the trailing separator opens IN the folder */
#ifdef _WIN32
    SDL_snprintf(datadir, sizeof(datadir), "%s\\", portRootPath("Data"));
#else
    SDL_snprintf(datadir, sizeof(datadir), "%s/", portRootPath("Data"));
#endif
    SDL_ShowOpenFileDialog(videoRomPickDone, NULL, NULL, filters, (int) SDL_arraysize(filters), datadir, false);
    while (SDL_GetAtomicInt(&s_RomPickState) == 0)
    {
        SDL_PumpEvents(); /* the portal / Cocoa / Win32 dialog answers through the event loop */
        SDL_Delay(10);
    }
    got = (SDL_GetAtomicInt(&s_RomPickState) == 1);
    SDL_QuitSubSystem(SDL_INIT_VIDEO);
    if (!got)
    {
        portConLogf("ge: romdata: file dialog cancelled\n");
        return 0;
    }
    SDL_strlcpy(out, s_RomPickPath, (size_t) outlen);
    portConLogf("ge: romdata: picked %s\n", out);
    return 1;
}
#endif /* !GE_XBOX */

/* The Files screen's EXIT GAME button (front.c): pushes SDL_EVENT_QUIT so the quit
 * takes the close box's exact path (the event pump's exit(0), then the atexit
 * ini saver). SDL_PushEvent is thread-safe; see
 * docs/port/files-screen-buttons.md. */
void portRequestQuit(void)
{
    SDL_Event ev;
    SDL_zero(ev);
    ev.type = SDL_EVENT_QUIT;
    SDL_PushEvent(&ev);
}

#endif /* GE_VIDEO */
