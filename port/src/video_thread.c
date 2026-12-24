/**
 * video_thread.c - the render thread (render-submit pipelining, optimisation-inventory
 * item 15) and the video side of a soft reset
 *
 * Split out of video.c (which was 7,400 lines); the code is unchanged. What
 * the video files share is declared in video_internal.h. GE_VIDEO builds only.
 */
#ifdef GE_VIDEO
#include "video_internal.h"

/* ==== Render-submit pipelining (optimisation-inventory item 15) ====
 *
 * A dedicated thread owns the GL context and runs the whole GL frame
 * (start_frame / gfx_run / end_frame / swap) while the sim thread hands it the
 * finished display list and simulates the next tick. fps still equals tps; no
 * frame is invented.
 *
 * Why it is safe:
 *  - the master DL / dyn heap is double-buffered (dynSwapBuffers) and boss.c
 *  admits a new frame only at pendingGfx < 2;
 *  - stage teardown waits for pendingGfx == 0, so loads never change segments
 *  under an in-flight frame;
 *  - game state read by videoStartFrame/videoSubmitCommands (viGetX/viGetY,
 *  aspect-pin inputs) is snapshotted at submit time;
 *  - sim-thread GL entry points (texture-cache invalidation, vsync) are
 *  deferred to the render thread (gfx_pc.cpp gfx_async_*);
 *  - SDL window events keep pumping on the main thread, which owns the window.
 *
 * The render thread never touches OS message queues (the shim is single-thread
 * cooperative): it bumps a counter and portPumpEvents posts the DONE messages
 * on the sim thread (pcsched.c), preserving pendingGfx accounting.
 *
 * Known edges: fullscreen toggles happen on the main thread while the render
 * thread may be mid-frame (a transient artifact at worst), and the multi-GPU
 * glGetString probe in handle_events reads "?" in this mode. */

struct PortRtTask
{
    Gfx *cmds;
    s16 viX, viY;   /* viGetX/viGetY at submit - native viewport for this frame */
    u32 pin;        /* gfx_ge_aspect_pin for this frame */
    u32 lowRes;     /* gfx_low_res for this frame (Low Res gate, mission frames
                     * only); snapshotted at submit like the pin, since the
                     * render thread otherwise never sees the sync-path gate. */
};

static SDL_Thread *s_RtThread;
static SDL_Mutex *s_RtMtx;
static SDL_Condition *s_RtCondTask;   /* task placed in the slot (or quit) */
static SDL_Condition *s_RtCondSlot;   /* slot emptied - submitter may refill */
static SDL_Condition *s_RtCondDone;   /* a frame finished (swap returned) - wakes the pump's vsync lock */
static struct PortRtTask s_RtTask;
static s32 s_RtTaskPending;
static s32 s_RtCompleted;        /* finished frames not yet drained by the pump */
static s32 s_RtQuit;
static s32 s_RtActive;
static s32 s_RtSeenTickHz = -2; /* s_CfgTickHz / s_CfgRenderThread the last */
static s32 s_RtSeenMode = -2;   /* decision saw (portRenderThreadFollowTick) */
static s32 s_RtAtexitArmed;     /* atexit(portRenderThreadStop) once per process */

s32 portRenderAsyncActive(void)
{
    return s_RtActive;
}

static int portRenderThreadProc(void *arg)
{
    extern void gfx_sdl_gl_make_current(void);
    extern void gfx_sdl_gl_release_current(void);
    extern void gfx_async_apply_pending(void);
    extern uint32_t gfx_ge_aspect_pin;

    (void) arg;
#if defined(_WIN32) && !defined(GE_XBOX)
    {
        extern void portCrashNoteRenderThread(void);   /* crash_handlers.c: the stall dump samples this thread too */

        portCrashNoteRenderThread();
    }
#endif
    gfx_sdl_gl_make_current();

    for (;;)
    {
        struct PortRtTask t;

        SDL_LockMutex(s_RtMtx);
        while (!s_RtTaskPending && !s_RtQuit)
        {
            SDL_WaitCondition(s_RtCondTask, s_RtMtx);
        }
        if (!s_RtTaskPending)
        {
            SDL_UnlockMutex(s_RtMtx);
            break; /* quit, nothing queued */
        }
        t = s_RtTask;
        s_RtTaskPending = 0;
        SDL_SignalCondition(s_RtCondSlot);
        SDL_UnlockMutex(s_RtMtx);

        /* the render-side halves of videoStartFrame/videoSubmitCommands,
         * fed from the task snapshot instead of live game state */
        if (t.viX > 0 && t.viY > 0)
        {
            gfx_current_native_viewport.width = t.viX;
            gfx_current_native_viewport.height = t.viY;
            gfx_current_native_aspect = (f32) t.viX / (f32) t.viY;
        }
        gfx_ge_aspect_pin = t.pin;
        gfx_low_res = t.lowRes; /* render-thread half of the Low Res gate */
        gfx_async_apply_pending(); /* deferred cache invalidations + vsync */
        gfx_start_frame();
        gfx_run(t.cmds);
        gfx_end_frame();

        SDL_LockMutex(s_RtMtx);
        s_RtCompleted++;
        if (s_RtCondDone != NULL)
        {
            SDL_SignalCondition(s_RtCondDone);
        }
        SDL_UnlockMutex(s_RtMtx);
    }
    /* let go of GL: a live stop binds it on the sim thread next, and GLX/EGL
     * refuse a context still current on another thread - even a dead one */
    gfx_sdl_gl_release_current();
    return 0;
}

/* sim thread (schedSubmitTask): snapshot the frame's game-state inputs and
 * queue it. Blocks only if the slot is still full, i.e. the render thread
 * has not yet PICKED UP the previous frame - with pendingGfx < 2 that wait
 * is the pipeline's natural backpressure and stays sub-frame. */
void videoSubmitAsync(Gfx *cmds)
{
    extern s16 viGetX(void);
    extern s16 viGetY(void);
    struct PortRtTask t;

    t.cmds = cmds;
    t.viX = viGetX();
    t.viY = viGetY();
    t.pin = (portWideFactor() > 1.001f) ? (videoSceneWideFresh() ? 1u : 2u) : 0u;
    if (t.pin == 1u && videoSceneMpFresh())
    {
        t.pin = 0u; /* MP wide frame: fully anamorphic (mirror videoSubmitCommands) */
    }
    t.lowRes = videoRenderLines(t.viY); /* mirror videoStartFrame */
    videoPlayerWindowsFrame();   /* the renderer carries the rects with the frame */
    s_FrameNum++;

    SDL_LockMutex(s_RtMtx);
    while (s_RtTaskPending)
    {
        SDL_WaitCondition(s_RtCondSlot, s_RtMtx);
    }
    s_RtTask = t;
    s_RtTaskPending = 1;
    SDL_SignalCondition(s_RtCondTask);
    SDL_UnlockMutex(s_RtMtx);
}

/* sim thread (portPumpEvents): how many frames finished since last asked -
 * the pump posts one DONE message per count. */
s32 portRenderDrainCompletions(void)
{
    s32 n;

    if (s_RtMtx == NULL) /* never started; after a live stop the pump must still
                          * post the DONEs of the (up to 2) frames it finished */
    {
        return 0;
    }
    SDL_LockMutex(s_RtMtx);
    n = s_RtCompleted;
    s_RtCompleted = 0;
    SDL_UnlockMutex(s_RtMtx);
    return n;
}

/* vsync lock: the wait below can sleep (its condvar exists) - without it the
 * pump would spin instead of sleeping, so no lock */
s32 portRenderCanWaitCompletion(void)
{
    return s_RtMtx != NULL && s_RtCondDone != NULL;
}

/* sim thread (portPumpEvents, vsync lock): 1 as soon as a finished frame is
 * waiting to be drained - already, or within `ms` - else 0 on timeout. The
 * frame finishing is the swap returning, i.e. the display's own clock. */
s32 portRenderWaitCompletion(u32 ms)
{
    s32 done;

    if (s_RtMtx == NULL || s_RtCondDone == NULL)
    {
        return 0;
    }
    SDL_LockMutex(s_RtMtx);
    if (s_RtCompleted == 0 && ms != 0)
    {
        (void) SDL_WaitConditionTimeout(s_RtCondDone, s_RtMtx, (Sint32) ms); /* false = timed out; the slot says */
    }
    done = (s_RtCompleted != 0);
    SDL_UnlockMutex(s_RtMtx);
    return done;
}

/* atexit: registered after videoSaveWindowIni so it runs before it, joining the
 * render thread before teardown. Never join ourselves: a render-side
 * sysFatalError is ge-render's own exit(1), and on Windows that wait never
 * returns and hangs the watchdog's _exit(3) and the close box. */
static void portRenderThreadStop(void)
{
    if (s_RtThread == NULL)
    {
        return;
    }
#ifndef GE_XBOX /* no render thread on the console, and its SDL shim has no thread ids */
    if (SDL_GetCurrentThreadID() == SDL_GetThreadID(s_RtThread))
    {
        return; /* exit() from the render thread itself: let the teardown run on */
    }
#endif
    SDL_LockMutex(s_RtMtx);
    s_RtQuit = 1;
    SDL_SignalCondition(s_RtCondTask);
    SDL_UnlockMutex(s_RtMtx);
    SDL_WaitThread(s_RtThread, NULL);
    s_RtThread = NULL;
    s_RtActive = 0;
}

/* Every exit path calls this BEFORE exit(0) (the quit event, the close box,
 * GE_FRAMES): atexit runs its hooks newest first, and this thread's own hook is
 * registered only at its first start, so hooks added later (the options saver,
 * added on the first settings save) ran ahead of it while a render thread
 * restarted since - every Classic Mode flip at tickhz 120 restarts it - was
 * still uploading textures. Stress-proven: GE_CLASSICSPAM crashed in
 * gfx_opengl_upload_texture at every quit with the thread on, never with it
 * off. Safe from any thread; a no-op when the thread is not running. */
void portRenderThreadStopForExit(void)
{
    extern volatile int g_PortExiting;   /* crash_handlers.c: a normal quit has begun */

    g_PortExiting = 1;   /* before the join: that can be the part that never returns */
    portRenderThreadStop();
}

/* the [display] render_thread rule, one copy: -1 auto = ON when tickhz != 60 */
static s32 portRenderThreadWanted(void)
{
    const char *e = getenv("GE_RENDERTHREAD");
    s32 mode = (e != NULL) ? atoi(e) : s_CfgRenderThread;

    return (mode == 1) || (mode != 0 && portTickHz() != 60);
}

/* called from the tail of videoInit, after every init-time GL call - and
 * from portRenderThreadFollowTick between frames, on a live tick change */
void portRenderThreadStart(void)
{
    extern void gfx_sdl_gl_release_current(void);
    extern void gfx_sdl_gl_make_current(void);
    extern void gfx_set_async_mode(int on);
    const char *e = getenv("GE_RENDERTHREAD");

    s_RtSeenTickHz = s_CfgTickHz;   /* the inputs this decision saw */
    s_RtSeenMode = s_CfgRenderThread;
    s_RtActive = portRenderThreadWanted();
    if (!s_RtActive)
    {
        portConLogf("ge: video: render thread OFF (%s; tickhz=%d)\n",
                (e != NULL) ? "GE_RENDERTHREAD" : (s_CfgRenderThread >= 0) ? "midas.ini render_thread" : "auto",
                (int) portTickHz());
        return;
    }

    /* once per process: a live restart reuses them, and the drain reads s_RtMtx */
    if (s_RtMtx == NULL)      { s_RtMtx = SDL_CreateMutex(); }
    if (s_RtCondTask == NULL) { s_RtCondTask = SDL_CreateCondition(); }
    if (s_RtCondSlot == NULL) { s_RtCondSlot = SDL_CreateCondition(); }
    if (s_RtCondDone == NULL) { s_RtCondDone = SDL_CreateCondition(); } /* optional: NULL = no vsync lock */
    if (s_RtMtx == NULL || s_RtCondTask == NULL || s_RtCondSlot == NULL)
    {
        portConLogf("ge: video: render thread primitives failed - staying synchronous\n");
        s_RtActive = 0;
        return;
    }

    s_RtQuit = 0; /* a live restart after portRenderThreadStop */
    gfx_set_async_mode(1);
    gfx_sdl_gl_release_current();
    s_RtThread = SDL_CreateThread(portRenderThreadProc, "ge-render", NULL);
    if (s_RtThread == NULL)
    {
        portConLogf("ge: video: render thread failed (%s) - staying synchronous\n", SDL_GetError());
        gfx_set_async_mode(0);
        gfx_sdl_gl_make_current();
        s_RtActive = 0;
        return;
    }
    if (!s_RtAtexitArmed) { s_RtAtexitArmed = 1; atexit(portRenderThreadStop); }
    portConLogf("ge: video: render thread ON (%s; tickhz=%d)\n",
            (e != NULL) ? "GE_RENDERTHREAD" : (s_CfgRenderThread >= 0) ? "midas.ini render_thread" : "auto",
            (int) portTickHz());
}

/** pcsched.c schedSubmitTask, once per frame before choosing sync or async:
  * re-apply the render_thread rule when the tick or key moved.
 * Only here, never from the option setter, because the console runs from the
 * SDL event watch, which in synchronous mode fires inside gfx_start_frame. */
void portRenderThreadFollowTick(void)
{
    extern void gfx_sdl_gl_make_current(void);
    extern void gfx_set_async_mode(int on);
    extern void gfx_async_apply_pending(void);
    s32 want;

    if (!s_VideoInitDone || (s_CfgTickHz == s_RtSeenTickHz && s_CfgRenderThread == s_RtSeenMode))
    {
        return;
    }
    s_RtSeenTickHz = s_CfgTickHz;
    s_RtSeenMode = s_CfgRenderThread;
    want = portRenderThreadWanted();
    if (want == s_RtActive)
    {
        return; /* 120 -> 240, 60 -> hw, forced modes: same answer */
    }
    if (want)
    {
        portRenderThreadStart(); /* the boot handoff, between frames; logs ON */
        return;
    }
    portRenderThreadStop();    /* joins: queued frames finish, the thread releases GL */
    gfx_sdl_gl_make_current();
    gfx_set_async_mode(0);
    gfx_async_apply_pending(); /* texture/room-cache voids + vsync latched since its last frame */
    portConLogf("ge: video: render thread OFF (%s; tickhz=%d)\n",
            (s_CfgRenderThread >= 0) ? "midas.ini render_thread" : "auto", (int) portTickHz());
}

/**
 * SOFT RESET (softreset.c, docs/port/soft-reset.md), before the game's
 * globals are put back: the render thread reads the game's display lists and
 * vertices, so it stops exactly as the live OFF above does; then every cache
 * keyed by a host address the reset is about to reuse (textures, the room
 * cache) is dropped. The next frame's portRenderThreadFollowTick restarts the
 * thread if the rule wants it.
 */
void portVideoSoftResetBefore(void)
{
    extern void gfx_sdl_gl_make_current(void);
    extern void gfx_set_async_mode(int on);
    extern void gfx_async_apply_pending(void);
    extern void gfx_texture_cache_clear_c(void);

    if (s_RtActive)
    {
        portRenderThreadStop();
        gfx_sdl_gl_make_current();
        gfx_set_async_mode(0);
        gfx_async_apply_pending();
    }
    s_RtSeenTickHz = -2; /* "never decided": the next frame re-applies the rule */
    s_RtSeenMode = -2;
    gfx_texture_cache_clear_c(); /* synchronous now: also clears the room cache */
}

/**
 * SOFT RESET, after the restore: the game's tick-rate globals (frametiming.c)
 * went back to their boot values, but the ini's tick rate is still in force
 * here - push it again, as the [display] tickhz handler does.
 */
void portVideoSoftResetAfter(void)
{
    const s32 want = (s_CfgTickHz < 0) ? 60 : s_CfgTickHz;
    const s32 hw = (s_CfgTickHz == -1);

    /* only when the restored values disagree: an unconditional push leaves
     * the rate cache unresolved where the cold boot had it resolved, which
     * GE_SOFTRESET_VERIFY rightly reports */
    if (portTickHz() != want || (portTickHwPace() != 0) != hw)
    {
        portTickSetHwPace(hw);
        portTickSetHz(want);
        (void) portTickHz(); /* resolve now, as the cold boot's render-thread rule did */
    }
}

#endif /* GE_VIDEO */
