#include <stdio.h>
#include <stdlib.h> /* exit: SDL3's SDL_stdinc.h no longer pulls it in */
#include <string.h> /* strstr, memcpy: not every SDL_stdinc.h pulls it in */
#include <SDL3/SDL.h>
#include <unistd.h>
#include <time.h>

#include "platform.h"
#include "system.h"

#include "gfx_window_manager_api.h"
#include <PR/gbi.h> /* Gfx, for gfx_api.h */
#include "gfx_api.h" /* GE per-player windows: struct GfxPlayerWindowGeom and the C API */
#include "gfx_screen_config.h"
#include "glad/glad.h" /* GE bring-up: glReadPixels for GE_SHOT screenshots */
#include "gfx_sdlgpu.h" /* [display] renderer=gpu: the backend's present / shot hooks */
#ifdef GE_GPU
#include "gfx_gpu_shaders.h" /* the shader formats this build can produce */
#endif
#include "icon_rgba.h"  /* the window icon (scripts/port/make_icon.py) */

#ifdef _WIN32
/* Hybrid-GPU laptops: NVIDIA / AMD drivers read these two exports to run the exe
 * on the discrete GPU instead of the integrated one. The `GL: renderer:` log
 * line shows which GPU was used. */
extern "C" {
__declspec(dllexport) unsigned long NvOptimusEnablement = 1;
__declspec(dllexport) int AmdPowerXpressRequestHighPerformance = 1;
}
#endif

static SDL_Window* wnd;
static SDL_GLContext ctx;
/* [display] renderer=gpu (gfx_sdl_renderer_request, before init): the windows
 * are claimed by an SDL_GPU device instead of sharing a GL context. gpu_dev
 * stays NULL with renderer=gl and when the GPU path fell back to GL. */
static bool gpu_req;
static bool hdr_req;
static SDL_GPUDevice *gpu_dev;
static SDL_GPUSwapchainComposition gpu_comp = SDL_GPU_SWAPCHAINCOMPOSITION_SDR; /* the main window's */
static int gpu_present = GPU_PRESENT_SDR;                                       /* how it is encoded */
static SDL_AtomicInt hdr_paper_white; /* nits, [display] hdr_paper_white */
static int sdl_to_lus_table[512];
static bool vsync_enabled = true;
// OTRTODO: These are redundant. Info can be queried from SDL.
static int window_width = DESIRED_SCREEN_WIDTH;
static int window_height = DESIRED_SCREEN_HEIGHT;
/* the drawable size and position as the render thread reads them each frame
 * (gfx_start_frame): written on the main thread from the window events, since
 * SDL_GetWindowSizeInPixels walks the display list on X11 and that list can be
 * reallocated by the event pump at the same time */
static SDL_AtomicInt pub_width, pub_height, pub_x, pub_y;
/* x1000: the window's display scale (SDL_GetWindowDisplayScale, the desktop's
 * 125%/150%) and pixel density (drawable pixels per window unit: 1 unless the
 * window is high-density on macOS or a scaled Wayland output) */
static SDL_AtomicInt pub_scale_m, pub_density_m;

static void publish_window_geometry(void) {
    int x = 0, y = 0;
    SDL_GetWindowPosition(wnd, &x, &y);
    SDL_SetAtomicInt(&pub_width, window_width);
    SDL_SetAtomicInt(&pub_height, window_height);
    SDL_SetAtomicInt(&pub_x, x);
    SDL_SetAtomicInt(&pub_y, y);
    const float sc = SDL_GetWindowDisplayScale(wnd), den = SDL_GetWindowPixelDensity(wnd);
    SDL_SetAtomicInt(&pub_scale_m, sc > 0.0f ? (int)(sc * 1000.0f + 0.5f) : 1000);
    SDL_SetAtomicInt(&pub_density_m, den > 0.0f ? (int)(den * 1000.0f + 0.5f) : 1000);
}

/* any thread: the main window's display scale and pixel density (1.0 before init).
 * Window sizes and the mouse are in window units, the drawable in pixels. */
extern "C" float gfx_sdl_display_scale(void) {
    const int m = SDL_GetAtomicInt(&pub_scale_m);
    return m > 0 ? (float) m / 1000.0f : 1.0f;
}
extern "C" float gfx_sdl_pixel_density(void) {
    const int m = SDL_GetAtomicInt(&pub_density_m);
    return m > 0 ? (float) m / 1000.0f : 1.0f;
}
/* the fullscreen flavour: false = borderless over the desktop, true = exclusive
 * (a real mode switch). SDL3 has no FULLSCREEN_DESKTOP flag; the flavour is
 * the mode handed to SDL_SetWindowFullscreenMode (NULL = borderless). */
static bool fullscreen_exclusive;
static bool fullscreen_state;
static bool maximized_state;
/* Borderless-window "fullscreen" emulation: SDL2's desktop fullscreen made a
 * topmost popup on Windows that acted like exclusive fullscreen, so the window
 * instead dropped its border and took the display bounds. SDL3's native
 * borderless fullscreen is the default now; the emulation stays behind
 * GE_BORDERLESS_EXACT (see borderless_emulated) until a two-monitor Windows
 * tester says it is no longer needed. The windowed geometry is kept here for
 * the way back; exclusive fullscreen always goes through SDL. */
static int windowed_x, windowed_y, windowed_w, windowed_h;
static bool borderless_state;
/* Remembered window geometry: the last windowed, non-maximized position, size
 * and display, updated from the MOVED/SIZE_CHANGED events. It is handed to
 * video.c at exit and stored in ge.ini [display]
 * (window_x/window_y/window_display + width/height). The display is the index
 * into SDL_GetDisplays(), not the SDL_DisplayID: IDs are not stable across
 * runs, the enumeration order is, and the old SDL2 integer was that index. */
static int saved_x, saved_y, saved_w, saved_h, saved_display = -1;
static bool saved_valid;

/* SDL3 display IDs <-> the stable index the ini and the log lines use */
static int display_index_of(SDL_DisplayID id) {
    int n = 0, idx = -1;
    SDL_DisplayID *ids = SDL_GetDisplays(&n);
    if (ids) {
        for (int i = 0; i < n; i++) {
            if (ids[i] == id) { idx = i; break; }
        }
        SDL_free(ids);
    }
    return idx;
}
/* 0 = no such display (SDL_DisplayID 0 is invalid) */
static SDL_DisplayID display_id_at_index(int idx) {
    int n = 0;
    SDL_DisplayID id = 0;
    SDL_DisplayID *ids = SDL_GetDisplays(&n);
    if (ids) {
        if (idx >= 0 && idx < n) { id = ids[idx]; }
        SDL_free(ids);
    }
    return id;
}
static int display_count(void) {
    int n = 0;
    SDL_DisplayID *ids = SDL_GetDisplays(&n);
    SDL_free(ids);
    return ids ? n : 0;
}
/* the window's display, the primary one when SDL cannot tell (window hidden
 * or off every screen), as display 0 was the fallback on SDL2 */
static SDL_DisplayID window_display_or_primary(void) {
    SDL_DisplayID id = wnd ? SDL_GetDisplayForWindow(wnd) : 0;
    return id ? id : SDL_GetPrimaryDisplay();
}

/* video.c, before gfx_init: which renderer to bring up and the HDR wish */
extern "C" void gfx_sdl_renderer_request(int gpu, int hdr, int paper_white) {
    gpu_req = gpu != 0;
    hdr_req = hdr != 0;
    if (paper_white < 80) paper_white = 80;
    if (paper_white > 500) paper_white = 500;
    SDL_SetAtomicInt(&hdr_paper_white, paper_white);
}
extern "C" SDL_GPUDevice *gfx_sdl_gpu_device(void) {
    return gpu_dev;
}
/* any thread: the live [display] hdr_paper_white */
extern "C" void gfx_sdl_hdr_paper_white_set(int nits) {
    SDL_SetAtomicInt(&hdr_paper_white, nits < 80 ? 80 : nits > 500 ? 500 : nits);
}
extern "C" float gfx_sdl_gpu_paper_white(void) {
    const int n = SDL_GetAtomicInt(&hdr_paper_white);
    return n > 0 ? (float) n : 200.0f;
}
/* the main window's HDR encoding: 0 SDR, 1 HDR10 (PQ), 2 scRGB */
extern "C" int gfx_sdl_hdr_active(void) {
    return gpu_present;
}

/* interval 1 = VSYNC (always there); -1 (adaptive) = MAILBOX, the low-latency
 * no-tear mode, else VSYNC; 0 = IMMEDIATE, else MAILBOX, else VSYNC */
static SDL_GPUPresentMode gpu_present_mode(SDL_Window *w, int interval) {
    if (interval < 0 && SDL_WindowSupportsGPUPresentMode(gpu_dev, w, SDL_GPU_PRESENTMODE_MAILBOX)) {
        return SDL_GPU_PRESENTMODE_MAILBOX;
    }
    if (interval == 0) {
        if (SDL_WindowSupportsGPUPresentMode(gpu_dev, w, SDL_GPU_PRESENTMODE_IMMEDIATE)) {
            return SDL_GPU_PRESENTMODE_IMMEDIATE;
        }
        if (SDL_WindowSupportsGPUPresentMode(gpu_dev, w, SDL_GPU_PRESENTMODE_MAILBOX)) {
            return SDL_GPU_PRESENTMODE_MAILBOX;
        }
    }
    return SDL_GPU_PRESENTMODE_VSYNC;
}

/* a window onto the GPU device, with an HDR swapchain when [display] hdr=1 and
 * the window's display and driver offer one (HDR10 first, then scRGB) */
static bool gpu_claim(SDL_Window *w, bool vsync, SDL_GPUSwapchainComposition *comp_out, int *present_out) {
    if (!SDL_ClaimWindowForGPUDevice(gpu_dev, w)) {
        sysLogPrintf(LOG_WARNING, "SDL: SDL_GPU cannot claim the window: %s", SDL_GetError());
        return false;
    }
    SDL_GPUSwapchainComposition comp = SDL_GPU_SWAPCHAINCOMPOSITION_SDR;
    int pm = GPU_PRESENT_SDR;
    if (hdr_req) {
        if (SDL_WindowSupportsGPUSwapchainComposition(gpu_dev, w, SDL_GPU_SWAPCHAINCOMPOSITION_HDR10_ST2084)) {
            comp = SDL_GPU_SWAPCHAINCOMPOSITION_HDR10_ST2084;
            pm = GPU_PRESENT_HDR10;
        } else if (SDL_WindowSupportsGPUSwapchainComposition(gpu_dev, w, SDL_GPU_SWAPCHAINCOMPOSITION_HDR_EXTENDED_LINEAR)) {
            comp = SDL_GPU_SWAPCHAINCOMPOSITION_HDR_EXTENDED_LINEAR;
            pm = GPU_PRESENT_SCRGB;
        }
    }
    if (!SDL_SetGPUSwapchainParameters(gpu_dev, w, comp, gpu_present_mode(w, vsync))) {
        sysLogPrintf(LOG_WARNING, "SDL: swapchain parameters refused (%s), SDR with vsync", SDL_GetError());
        comp = SDL_GPU_SWAPCHAINCOMPOSITION_SDR;
        pm = GPU_PRESENT_SDR;
        SDL_SetGPUSwapchainParameters(gpu_dev, w, comp, SDL_GPU_PRESENTMODE_VSYNC);
    }
    *comp_out = comp;
    *present_out = pm;
    return true;
}

static void remember_window_geometry(void) {
    if (!wnd) {
        return;
    }
    int disp = display_index_of(SDL_GetDisplayForWindow(wnd));
    if (disp >= 0) {
        saved_display = disp;
    }
    SDL_WindowFlags fl = SDL_GetWindowFlags(wnd);
    if (fullscreen_state || borderless_state ||
        (fl & (SDL_WINDOW_MAXIMIZED | SDL_WINDOW_MINIMIZED | SDL_WINDOW_FULLSCREEN))) {
        return; /* keep the last real windowed geometry */
    }
    SDL_GetWindowPosition(wnd, &saved_x, &saved_y);
    SDL_GetWindowSize(wnd, &saved_w, &saved_h);
    saved_valid = true;
}

/* video.c (C) reads this at exit to write the ini; returns 0 if nothing
 * was ever recorded (e.g. the window never came up). */
extern "C" int gfx_sdl_get_saved_geometry(int *x, int *y, int *w, int *h, int *display) {
    if (!saved_valid) {
        return 0;
    }
    *x = saved_x; *y = saved_y; *w = saved_w; *h = saved_h; *display = saved_display;
    return 1;
}

/* the display a remembered window top-left lies on (index into
 * SDL_GetDisplays), -1 = none. Monitors get unplugged / rearranged; an
 * off-screen window is invisible and the user cannot drag it back. */
static int display_at_position(int x, int y) {
    int n = 0, found = -1;
    SDL_DisplayID *ids = SDL_GetDisplays(&n);
    if (!ids) {
        return -1;
    }
    for (int i = 0; i < n; i++) {
        SDL_Rect r;
        if (SDL_GetDisplayBounds(ids[i], &r) &&
            x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h) {
            found = i;
            break;
        }
    }
    SDL_free(ids);
    return found;
}
/* A remembered top-left is usable if it lies on SOME current display */
static bool position_on_some_display(int x, int y) {
    return display_at_position(x, y) >= 0;
}
static bool is_running = true;
static void (*on_fullscreen_changed_callback)(bool is_now_fullscreen);

static int target_fps = 120; // above 60 since vsync is enabled by default
static uint64_t previous_time; /* SDL_GetTicksNS of the last limiter release */
static uint64_t qpc_freq;

static int32_t gfx_sdl_get_maximized_state(void) {
    return (int32_t)maximized_state;
}

static int32_t gfx_sdl_get_fullscreen_state(void) {
    return (int32_t)fullscreen_state;
}

static int32_t gfx_sdl_get_fullscreen_flag_mode(void) {
    return fullscreen_exclusive ? 1 : 0;
}

static void gfx_sdl_set_fullscreen_flag(int32_t mode) {
    switch (mode) {
        case 0: {
            fullscreen_exclusive = false;
        } break;
        case 1: {
            fullscreen_exclusive = true;
        } break;
    }
}

/* GE_BORDERLESS_EXACT picks the borderless flavour. Unset: SDL3's native
 * borderless fullscreen. Set: the SDL2-era emulation (a plain window with no
 * border over the display bounds), exact display size for any value but "0",
 * and the old Windows default of one extra pixel for "0". Windows treated a
 * borderless GL window that exactly covers its monitor as exclusive
 * fullscreen (screenshots and overlays failed until an alt-tab), which that
 * extra pixel avoided. */
static int borderless_knob(void) {
    static int knob = -1; /* -1 unread; 0 native; 1 emulated +1px; 2 emulated exact */
    if (knob < 0) {
        const char *e = SDL_getenv("GE_BORDERLESS_EXACT");
        knob = !e ? 0 : (*e == '0' && e[1] == '\0') ? 1 : 2;
    }
    return knob;
}
static bool borderless_emulated(void) {
    return borderless_knob() != 0;
}
static int borderless_extra_height(void) {
#ifdef _WIN32
    return borderless_knob() == 1 ? 1 : 0;
#else
    return 0;
#endif
}

/* A window must fit the display it is on. A size remembered from a bigger
 * monitor (window_width=3840 brought to a 1440p one) is cut to the largest
 * mode of this display that fits the work area with its frame, and the title
 * bar is kept inside the top of the work area (a client area the size of the
 * display, centred, otherwise puts the title bar above the screen). */
static void fit_window_to_display_w(SDL_Window *w_) {
    if (!w_ || (w_ == wnd && (fullscreen_state || borderless_state)) ||
        (SDL_GetWindowFlags(w_) & (SDL_WINDOW_MAXIMIZED | SDL_WINDOW_MINIMIZED | SDL_WINDOW_FULLSCREEN))) {
        return;
    }
    const SDL_DisplayID disp = SDL_GetDisplayForWindow(w_);
    SDL_Rect b, u;
    if (!disp || !SDL_GetDisplayBounds(disp, &b)) {
        return;
    }
    if (!SDL_GetDisplayUsableBounds(disp, &u)) {
        u = b;
    }
    int top = 0, left = 0, bottom = 0, right = 0;
    if (!SDL_GetWindowBordersSize(w_, &top, &left, &bottom, &right)) {
        top = left = bottom = right = 0;
    }
    int x, y, w, h;
    /* SDL3 size and position requests are pending until the window manager
     * confirms them (X11, Wayland); wait so the clamp sees the new rect. */
    SDL_SyncWindow(w_);
    SDL_GetWindowPosition(w_, &x, &y);
    SDL_GetWindowSize(w_, &w, &h);
    const int ox = x, oy = y;
    if (w > b.w || h > b.h) {
        const int aw = u.w - left - right;
        const int ah = u.h - top - bottom;
        int fw = 0, fh = 0;
        int nmodes = 0;
        SDL_DisplayMode **modes = SDL_GetFullscreenDisplayModes(disp, &nmodes);
        for (int i = 0; modes && i < nmodes; i++) {
            const SDL_DisplayMode *m = modes[i];
            if (m->w <= aw && m->h <= ah && m->w * m->h > fw * fh) {
                fw = m->w;
                fh = m->h;
            }
        }
        SDL_free(modes);
        if (fw <= 0 || fh <= 0) {
            fw = aw > 320 ? aw : 320;
            fh = ah > 240 ? ah : 240;
        }
        sysLogPrintf(LOG_NOTE, "SDL: window %dx%d is bigger than display %d (%dx%d), now %dx%d", w, h,
                     display_index_of(disp), b.w, b.h, fw, fh);
        w = fw;
        h = fh;
        SDL_SetWindowSize(w_, w, h);
        x = u.x + left + (aw - w) / 2;
        y = u.y + top + (ah - h) / 2;
    }
    if (y - top < u.y) {
        y = u.y + top;
    }
    if (x != ox || y != oy) {
        SDL_SetWindowPosition(w_, x, y);
    }
}

static void fit_window_to_display(void) {
    fit_window_to_display_w(wnd);
}

/* the emulated borderless path (see borderless_knob) */
static void set_borderless_fullscreen(bool on) {
    if (on && !borderless_state) {
        SDL_Rect r;
        SDL_DisplayID disp = SDL_GetDisplayForWindow(wnd);
        SDL_GetWindowPosition(wnd, &windowed_x, &windowed_y);
        SDL_GetWindowSize(wnd, &windowed_w, &windowed_h);
        if (!disp || !SDL_GetDisplayBounds(disp, &r)) {
            if (!SDL_GetDisplayBounds(SDL_GetPrimaryDisplay(), &r)) {
                return;
            }
        }
        borderless_state = true;
        SDL_SetWindowBordered(wnd, false);
        SDL_SetWindowResizable(wnd, false);
        SDL_SetWindowPosition(wnd, r.x, r.y);
        SDL_SetWindowSize(wnd, r.w, r.h + borderless_extra_height());
    } else if (!on && borderless_state) {
        borderless_state = false;
        SDL_SetWindowBordered(wnd, true);
        SDL_SetWindowResizable(wnd, true);
        SDL_SetWindowSize(wnd, windowed_w, windowed_h);
        SDL_SetWindowPosition(wnd, windowed_x, windowed_y);
        fit_window_to_display();
    }
}

/* Exclusive fullscreen needs a mode on the window, or SDL3 gives the
 * borderless desktop kind. With none set yet, take the closest to the
 * windowed size and fall back to the desktop mode (a size this display cannot
 * show, exclusive_width=3840 brought to a 1440p monitor). */
static void ensure_exclusive_mode(int want_w, int want_h) {
    const SDL_DisplayID disp = window_display_or_primary();
    const SDL_DisplayMode *cur = SDL_GetWindowFullscreenMode(wnd);
    if (cur && cur->displayID == disp) {
        return;
    }
    if (cur) {
        /* An SDL3 mode remembers its display, so a mode picked on another
         * monitor would drag the window back there; re-pick the same size here. */
        want_w = cur->w;
        want_h = cur->h;
    }
    SDL_DisplayMode got;
    if (SDL_GetClosestFullscreenDisplayMode(disp, want_w, want_h, 0.0f, false, &got)) {
        SDL_SetWindowFullscreenMode(wnd, &got);
    } else {
        const SDL_DisplayMode *desk = SDL_GetDesktopDisplayMode(disp);
        if (desk) {
            got = *desk;
            SDL_SetWindowFullscreenMode(wnd, &got);
        }
    }
}

static void set_fullscreen(bool on, bool call_callback) {
    fullscreen_state = on;
    if (fullscreen_exclusive) {
        const bool was_borderless = borderless_state;
        set_borderless_fullscreen(false);
        if (on) {
            if (was_borderless) {
                /* No mode was ever set, so SDL would pick one near the stale windowed size;
                 * start exclusive fullscreen at the desktop size the borderless window covered. */
                const SDL_DisplayMode *desk = SDL_GetDesktopDisplayMode(window_display_or_primary());
                if (desk) {
                    SDL_DisplayMode dm = *desk;
                    SDL_SetWindowFullscreenMode(wnd, &dm);
                }
            }
            int w = 0, h = 0;
            SDL_GetWindowSize(wnd, &w, &h);
            ensure_exclusive_mode(w, h);
        }
        SDL_SetWindowFullscreen(wnd, on);
    } else if (!borderless_emulated()) {
        /* native: NULL mode = borderless over the desktop */
        SDL_SetWindowFullscreenMode(wnd, NULL);
        SDL_SetWindowFullscreen(wnd, on);
    } else {
        SDL_SetWindowFullscreen(wnd, false);
        set_borderless_fullscreen(on);
    }
    if (call_callback && on_fullscreen_changed_callback) {
        on_fullscreen_changed_callback(on);
    }
}

static void set_maximize_window(bool on) {
	maximized_state = on;
	if (on) {
		SDL_MaximizeWindow(wnd);
	} else {
		SDL_RestoreWindow (wnd);
	}
}

/* SDL3 refresh rates are float (59.94); the API hands out whole Hz */
static uint32_t display_refresh_hz(SDL_DisplayID disp) {
    const SDL_DisplayMode *mode = disp ? SDL_GetCurrentDisplayMode(disp) : NULL;
    return mode ? (uint32_t)(mode->refresh_rate + 0.5f) : 0;
}

static void gfx_sdl_get_active_window_refresh_rate(uint32_t* refresh_rate) {
    *refresh_rate = display_refresh_hz(SDL_GetDisplayForWindow(wnd));
}

/* ==== GE per-player windows (gfx_api.h) ====
 * Players 2..4 get windows of their own (slots 1..3), all SDL_WINDOW_OPENGL
 * with the attributes the main window was created with, so the one context
 * `ctx` serves them all: the render thread makes each current in turn to blit
 * that player's part of the frame (gfx_pc.cpp gfx_present_player_windows).
 * The windows themselves live on the main thread: gfx_player_windows_set only
 * records the request, gfx_sdl_handle_events creates / destroys. pw_mtx is held
 * by the render thread across its blits and by the main thread while it
 * creates or destroys, so a window never dies while it is current. */
#define PW_MAX 4
struct PlayerWindow {
    SDL_Window *win;
    bool hidden;      /* closed with the close button: hidden until the option is re-applied */
    bool fullscreen;  /* borderless on its own display (Alt+Enter / the ini flag) */
    int saved_x, saved_y, saved_w, saved_h, saved_display; /* last real windowed rect (pw_geom_lock) */
    bool saved_valid;
    SDL_AtomicInt px_w, px_h; /* drawable size, for the render thread */
    int gpu_present;          /* renderer=gpu: its swapchain's encoding (GPU_PRESENT_*) */
};
static PlayerWindow pw[PW_MAX];
static SDL_Mutex *pw_mtx;
static SDL_SpinLock pw_req_lock;        /* the request below, sim thread -> main thread */
static bool pw_req_dirty;
static int pw_req_count;
static GfxPlayerWindowGeom pw_req_geom[PW_MAX];
static SDL_SpinLock pw_geom_lock;       /* saved_* of each slot, read by video.c's ini save */
static SDL_AtomicInt pw_count_cfg;      /* the count last requested */
static SDL_AtomicInt pw_count_active;   /* the count whose windows exist and are shown (0 or 2..4) */
static SDL_WindowFlags pw_hidpi_flag;   /* the main window's SDL_WINDOW_HIGH_PIXEL_DENSITY, if any */
static int swap_interval_cur = 1;       /* what the main window's swap waits for (set_swap_interval) */

extern "C" void gfx_player_windows_set(int count, const struct GfxPlayerWindowGeom *initial) {
    if (count < 2 || count > PW_MAX) {
        count = 0;
    }
    SDL_LockSpinlock(&pw_req_lock);
    pw_req_count = count;
    if (initial) {
        memcpy(pw_req_geom, initial, sizeof(pw_req_geom));
    } else {
        memset(pw_req_geom, 0, sizeof(pw_req_geom));
    }
    pw_req_dirty = true;
    SDL_UnlockSpinlock(&pw_req_lock);
    SDL_SetAtomicInt(&pw_count_cfg, count);
}

extern "C" int gfx_player_windows_count(void) {
    return SDL_GetAtomicInt(&pw_count_cfg);
}

extern "C" int gfx_player_windows_active(void) {
    return SDL_GetAtomicInt(&pw_count_active);
}

extern "C" int gfx_player_window_get_geometry(int player, struct GfxPlayerWindowGeom *out) {
    int ok = 0;
    if (player < 1 || player >= PW_MAX || !out) {
        return 0;
    }
    SDL_LockSpinlock(&pw_geom_lock);
    if (pw[player].saved_valid) {
        out->x = pw[player].saved_x;
        out->y = pw[player].saved_y;
        out->w = pw[player].saved_w;
        out->h = pw[player].saved_h;
        out->display = pw[player].saved_display;
        out->fullscreen = pw[player].fullscreen ? 1 : 0;
        out->valid = 1;
        ok = 1;
    }
    SDL_UnlockSpinlock(&pw_geom_lock);
    return ok;
}

extern "C" void gfx_player_window_dims(int player, uint32_t *w, uint32_t *h) {
    int pw_w = 0, pw_h = 0;
    if (player >= 1 && player < PW_MAX) {
        pw_w = SDL_GetAtomicInt(&pw[player].px_w);
        pw_h = SDL_GetAtomicInt(&pw[player].px_h);
    }
    if (pw_w <= 0 || pw_h <= 0) { /* player 0, or no window: the main window's */
        pw_w = SDL_GetAtomicInt(&pub_width);
        pw_h = SDL_GetAtomicInt(&pub_height);
    }
    *w = (uint32_t) pw_w;
    *h = (uint32_t) pw_h;
}

extern "C" int gfx_player_windows_focused(void) {
    if (wnd && (SDL_GetWindowFlags(wnd) & SDL_WINDOW_INPUT_FOCUS)) {
        return 1;
    }
    for (int i = 1; i < PW_MAX; i++) {
        if (pw[i].win && (SDL_GetWindowFlags(pw[i].win) & SDL_WINDOW_INPUT_FOCUS)) {
            return 1;
        }
    }
    return 0;
}

static int pw_index_of_id(SDL_WindowID id) {
    for (int i = 1; i < PW_MAX; i++) {
        if (pw[i].win && SDL_GetWindowID(pw[i].win) == id) {
            return i;
        }
    }
    return -1;
}

extern "C" int gfx_player_window_owns_id(uint32_t window_id) {
    if (wnd && SDL_GetWindowID(wnd) == (SDL_WindowID) window_id) {
        return 1;
    }
    return pw_index_of_id((SDL_WindowID) window_id) >= 0;
}

extern "C" void *gfx_player_window_handle(int player) {
    if (player == 0) {
        return (void *) wnd;
    }
    return (player >= 1 && player < PW_MAX) ? (void *) pw[player].win : NULL;
}

static void pw_remember_geometry(int i) {
    SDL_Window *w = pw[i].win;
    if (!w) {
        return;
    }
    const int disp = display_index_of(SDL_GetDisplayForWindow(w));
    const SDL_WindowFlags fl = SDL_GetWindowFlags(w);
    SDL_LockSpinlock(&pw_geom_lock);
    if (disp >= 0) {
        pw[i].saved_display = disp;
    }
    if (!(fl & (SDL_WINDOW_MAXIMIZED | SDL_WINDOW_MINIMIZED | SDL_WINDOW_FULLSCREEN))) {
        SDL_GetWindowPosition(w, &pw[i].saved_x, &pw[i].saved_y);
        SDL_GetWindowSize(w, &pw[i].saved_w, &pw[i].saved_h);
        pw[i].saved_valid = true;
    }
    SDL_UnlockSpinlock(&pw_geom_lock);
}

static void pw_publish_size(int i) {
    int w = 0, h = 0;
    SDL_GetWindowSizeInPixels(pw[i].win, &w, &h);
    SDL_SetAtomicInt(&pw[i].px_w, w);
    SDL_SetAtomicInt(&pw[i].px_h, h);
}

/* borderless fullscreen on the window's own display; the flag is what the
 * ini saves (gfx_player_window_get_geometry) */
static void pw_set_fullscreen(int i, bool on) {
    pw[i].fullscreen = on;
    if (on) {
        SDL_SetWindowFullscreenMode(pw[i].win, NULL);
    }
    SDL_SetWindowFullscreen(pw[i].win, on);
}

extern "C" int portTextInputActive(void); /* video.c */
extern "C" int portConIsOpen(void);       /* port_console.c */

/* main thread, under pw_mtx. Geometry from the ini when it is still on a
 * screen; else the main window's size, cascaded from its top-left; a known
 * display with a lost position centres there. */
static void pw_create(int i, const GfxPlayerWindowGeom *g) {
    int w = 0, h = 0, mx = 100, my = 100;
    SDL_GetWindowSize(wnd, &w, &h);
    SDL_GetWindowPosition(wnd, &mx, &my);
    if (saved_valid && saved_w > 0 && saved_h > 0) { /* the windowed size even when the main is fullscreen */
        w = saved_w;
        h = saved_h;
    }
    if (w <= 0 || h <= 0) {
        w = DESIRED_SCREEN_WIDTH;
        h = DESIRED_SCREEN_HEIGHT;
    }
    int x = mx + 48 * i;
    int y = my + 48 * i;
    bool fs = false;
    bool remembered = false;
    GfxPlayerWindowGeom live;
    SDL_LockSpinlock(&pw_geom_lock);
    if (pw[i].saved_valid) { /* re-created this session: where the user last put it, not the ini */
        live.x = pw[i].saved_x;
        live.y = pw[i].saved_y;
        live.w = pw[i].saved_w;
        live.h = pw[i].saved_h;
        live.display = pw[i].saved_display;
        live.fullscreen = pw[i].fullscreen ? 1 : 0;
        live.valid = 1;
        g = &live;
    }
    SDL_UnlockSpinlock(&pw_geom_lock);
    if (g && g->valid) {
        if (g->w >= 64 && g->h >= 64 && g->w <= 16384 && g->h <= 16384) {
            w = g->w;
            h = g->h;
        }
        if (position_on_some_display(g->x + 8, g->y + 8)) {
            x = g->x;
            y = g->y;
            remembered = true;
        } else {
            const SDL_DisplayID pref = (g->display >= 0 && g->display < display_count()) ? display_id_at_index(g->display) : 0;
            if (pref) {
                x = SDL_WINDOWPOS_CENTERED_DISPLAY(pref);
                y = SDL_WINDOWPOS_CENTERED_DISPLAY(pref);
            }
        }
        fs = g->fullscreen != 0;
    }
    char title[48];
    SDL_snprintf(title, sizeof(title), "GoldenEye - Player %d", i + 1);
    SDL_Window *win;
    {
        SDL_PropertiesID props = SDL_CreateProperties();
        SDL_SetStringProperty(props, SDL_PROP_WINDOW_CREATE_TITLE_STRING, title);
        SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_X_NUMBER, x);
        SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_Y_NUMBER, y);
        SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_WIDTH_NUMBER, w);
        SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_HEIGHT_NUMBER, h);
        SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_FLAGS_NUMBER,
                              (Sint64) (SDL_WINDOW_HIDDEN | SDL_WINDOW_RESIZABLE | pw_hidpi_flag |
                                        (gpu_dev ? 0 : SDL_WINDOW_OPENGL)));
        win = SDL_CreateWindowWithProperties(props);
        SDL_DestroyProperties(props);
    }
    if (!win) {
        sysLogPrintf(LOG_WARNING, "SDL: could not open the player %d window: %s", i + 1, SDL_GetError());
        return;
    }
    if (gpu_dev) { /* its own swapchain on the device; only the main window waits for vblank */
        SDL_GPUSwapchainComposition comp;
        if (!gpu_claim(win, false, &comp, &pw[i].gpu_present)) {
            SDL_DestroyWindow(win);
            return;
        }
    }
    {
        SDL_Surface *icon = SDL_CreateSurfaceFrom(PORT_ICON_SIZE, PORT_ICON_SIZE, SDL_PIXELFORMAT_RGBA32,
                                                  (void *) port_icon_rgba, PORT_ICON_SIZE * 4);
        if (icon) {
            SDL_SetWindowIcon(win, icon);
            SDL_DestroySurface(icon);
        }
    }
    pw[i].win = win;
    pw[i].hidden = false;
    pw[i].fullscreen = false;
    fit_window_to_display_w(win);
    pw_remember_geometry(i);
    pw_publish_size(i);
    SDL_SetHint(SDL_HINT_WINDOW_ACTIVATE_WHEN_SHOWN, "0"); /* the main window keeps focus */
    SDL_ShowWindow(win);
    SDL_ResetHint(SDL_HINT_WINDOW_ACTIVATE_WHEN_SHOWN);
    if (fs) {
        pw_set_fullscreen(i, true);
    }
    if (portTextInputActive() || portConIsOpen()) {
        SDL_StartTextInput(win); /* text input is per window: join the running session */
    }
    {
        int wx = 0, wy = 0, ww = 0, wh = 0;
        SDL_GetWindowPosition(win, &wx, &wy);
        SDL_GetWindowSize(win, &ww, &wh);
        sysLogPrintf(LOG_NOTE, "SDL: player %d window %dx%d at (%d,%d) display %d%s%s, display scale %.2f, drawable %dx%d",
                     i + 1, ww, wh, wx, wy, display_index_of(SDL_GetDisplayForWindow(win)),
                     remembered ? " (remembered)" : "", fs ? " fullscreen" : "", SDL_GetWindowDisplayScale(win),
                     SDL_GetAtomicInt(&pw[i].px_w), SDL_GetAtomicInt(&pw[i].px_h));
    }
}

/* main thread, under pw_mtx; the saved geometry stays for the ini */
static void pw_destroy(int i) {
    if (pw[i].win) {
        if (gpu_dev) {
            SDL_ReleaseWindowFromGPUDevice(gpu_dev, pw[i].win); /* waits for the GPU */
        }
        SDL_DestroyWindow(pw[i].win);
        pw[i].win = NULL;
        pw[i].hidden = false;
        SDL_SetAtomicInt(&pw[i].px_w, 0);
        SDL_SetAtomicInt(&pw[i].px_h, 0);
        sysLogPrintf(LOG_NOTE, "SDL: player %d window closed", i + 1);
    }
}

/* pw_mtx held: the count of windows that exist AND are shown, contiguous from
 * the main window (a failed or closed slot ends it), so video.c falls back to
 * the split screen when a player has nowhere to be seen. */
static void pw_recount_active(void) {
    int active = 1; /* the main window */
    for (int i = 1; i < PW_MAX; i++) {
        if (pw[i].win && !pw[i].hidden && active == i) {
            active = i + 1;
        }
    }
    SDL_SetAtomicInt(&pw_count_active, active >= 2 ? active : 0);
}

/* main thread, from gfx_sdl_handle_events: the request gfx_player_windows_set left */
static void pw_apply_request(void) {
    int count;
    GfxPlayerWindowGeom geom[PW_MAX];
    SDL_LockSpinlock(&pw_req_lock);
    const bool dirty = pw_req_dirty;
    pw_req_dirty = false;
    count = pw_req_count;
    memcpy(geom, pw_req_geom, sizeof(geom));
    SDL_UnlockSpinlock(&pw_req_lock);
    if (!dirty) {
        return;
    }
    if (!pw_mtx) {
        pw_mtx = SDL_CreateMutex();
    }
    SDL_LockMutex(pw_mtx);
    for (int i = 1; i < PW_MAX; i++) {
        const bool want = count >= 2 && i < count;
        if (want && !pw[i].win) {
            pw_create(i, &geom[i]);
        } else if (!want && pw[i].win) {
            pw_destroy(i);
        } else if (want && pw[i].hidden) {
            pw[i].hidden = false;
            SDL_ShowWindow(pw[i].win);
        }
    }
    pw_recount_active();
    SDL_UnlockMutex(pw_mtx);
}

extern "C" void portVideoHoldOverKey(int sc); /* video.c - keep a key blanked until let go */

/* main thread, inside the event loop: an event of a secondary window. true =
 * consumed (the main window's arms below never see it). */
static bool pw_handle_event(const SDL_Event *event) {
    int i;
    switch (event->type) {
        case SDL_EVENT_KEY_DOWN:
            if (event->key.key == SDLK_RETURN && (event->key.mod & SDL_KMOD_ALT) &&
                (i = pw_index_of_id(event->key.windowID)) >= 0) {
                /* Alt+Enter in a secondary window: that window's own fullscreen */
                if (!event->key.repeat) {
                    pw_set_fullscreen(i, !pw[i].fullscreen);
                }
                portVideoHoldOverKey(event->key.scancode);
                return true;
            }
            return false;
        case SDL_EVENT_WINDOW_MOVED:
        case SDL_EVENT_WINDOW_RESIZED:
        case SDL_EVENT_WINDOW_DISPLAY_CHANGED:
            if ((i = pw_index_of_id(event->window.windowID)) < 0) {
                return false;
            }
            pw_remember_geometry(i);
            return true;
        case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
        case SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED:
            if ((i = pw_index_of_id(event->window.windowID)) < 0) {
                return false;
            }
            pw_publish_size(i);
            pw_remember_geometry(i);
            if (event->type == SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED) {
                sysLogPrintf(LOG_NOTE, "SDL: player %d window: display scale %.2f, drawable %dx%d", i + 1,
                             SDL_GetWindowDisplayScale(pw[i].win), SDL_GetAtomicInt(&pw[i].px_w),
                             SDL_GetAtomicInt(&pw[i].px_h));
            }
            return true;
        case SDL_EVENT_WINDOW_ENTER_FULLSCREEN:
        case SDL_EVENT_WINDOW_LEAVE_FULLSCREEN:
            if ((i = pw_index_of_id(event->window.windowID)) < 0) {
                return false;
            }
            pw[i].fullscreen = event->type == SDL_EVENT_WINDOW_ENTER_FULLSCREEN;
            return true;
        case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
            if ((i = pw_index_of_id(event->window.windowID)) < 0) {
                return false;
            }
            /* hidden, not destroyed: the option's next apply shows it again.
             * Until then it is not active, so a match falls back to the
             * split screen (cloned to the windows still open). */
            SDL_LockMutex(pw_mtx);
            pw[i].hidden = true;
            SDL_HideWindow(pw[i].win);
            pw_recount_active();
            SDL_UnlockMutex(pw_mtx);
            return true;
        default:
            return false;
    }
}

/* ---- the render thread's present loop (GfxWindowManagerAPI) ---- */
static int gfx_sdl_player_present_begin(void) {
    if (SDL_GetAtomicInt(&pw_count_active) == 0 || !pw_mtx) {
        return 0;
    }
    SDL_LockMutex(pw_mtx);
    return PW_MAX;
}

static int gfx_sdl_player_present_window(int idx, uint32_t *width, uint32_t *height) {
    if (idx < 1 || idx >= PW_MAX || !pw[idx].win || pw[idx].hidden) {
        return 0;
    }
    const int w = SDL_GetAtomicInt(&pw[idx].px_w);
    const int h = SDL_GetAtomicInt(&pw[idx].px_h);
    if (w <= 0 || h <= 0) {
        return 0;
    }
#ifdef GE_GPU
    if (gpu_dev) { /* framebuffer 0 becomes this window's image */
        gfx_sdlgpu_set_window(idx);
        *width = (uint32_t) w;
        *height = (uint32_t) h;
        return 1;
    }
#endif
    if (!SDL_GL_MakeCurrent(pw[idx].win, ctx)) {
        static bool logged;
        if (!logged) {
            logged = true;
            sysLogPrintf(LOG_WARNING, "SDL: cannot make the player %d window current: %s", idx + 1, SDL_GetError());
        }
        return 0;
    }
    SDL_GL_SetSwapInterval(0); /* only the main window waits for vblank */
    *width = (uint32_t) w;
    *height = (uint32_t) h;
    return 1;
}

static void gfx_sdl_shot_window(int idx, const char *suffix); /* GE_SHOT, below */
extern "C" unsigned portMemPrivateMB(void);   /* main.c: a leak shows as this figure climbing */
extern "C" void portRenderThreadStopForExit(void);   /* video.c: the render thread, joined before exit */

/** port_options.c portOptAvailable: 1 = the main window's display has HDR on
 *  (SDL_PROP_DISPLAY_HDR_ENABLED_BOOLEAN), so the HDR rows mean something. */
extern "C" int portVideoHdrDisplay(void);

static void gfx_sdl_player_present_swap(int idx) {
    if (idx < 1 || idx >= PW_MAX || !pw[idx].win) {
        return;
    }
    {
        char suffix[8];
        SDL_snprintf(suffix, sizeof(suffix), "_p%d", idx + 1);
        gfx_sdl_shot_window(idx, suffix);
    }
#ifdef GE_GPU
    if (gpu_dev) {
        gfx_sdlgpu_present_window(idx, pw[idx].win, pw[idx].gpu_present, false);
        return;
    }
#endif
    SDL_GL_SwapWindow(pw[idx].win);
}

static void gfx_sdl_player_present_end(void) {
#ifdef GE_GPU
    if (gpu_dev) {
        /* submitted before the lock goes: the main thread may release a
         * window from the device once it has it */
        gfx_sdlgpu_submit();
        gfx_sdlgpu_set_window(0);
        SDL_UnlockMutex(pw_mtx);
        return;
    }
#endif
    SDL_GL_MakeCurrent(wnd, ctx);
    SDL_GL_SetSwapInterval(swap_interval_cur);
    SDL_UnlockMutex(pw_mtx);
}

/* created AT its position: SDL_CreateWindow takes none, and X11 only queues a
 * move on a hidden window, so fit_window_to_display() and the display queries
 * in gfx_sdl_init would see the primary-centred default */
static SDL_Window *create_main_window(const char *title, int x, int y, SDL_WindowFlags flags,
                                      const SDL_DisplayMode *exclusive_mode) {
    SDL_Window *w;
    {
        SDL_PropertiesID props = SDL_CreateProperties();
        SDL_SetStringProperty(props, SDL_PROP_WINDOW_CREATE_TITLE_STRING, title);
        SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_X_NUMBER, x);
        SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_Y_NUMBER, y);
        SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_WIDTH_NUMBER, window_width);
        SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_HEIGHT_NUMBER, window_height);
        SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_FLAGS_NUMBER, (Sint64) flags);
        w = SDL_CreateWindowWithProperties(props);
        SDL_DestroyProperties(props);
    }
    if (!w) {
        return NULL;
    }
    if (exclusive_mode) {
        SDL_SetWindowFullscreenMode(w, exclusive_mode);
    }
    { /* the window / taskbar icon: icon.png at 64 x 64 (scripts/port/make_icon.py),
       * R G B A bytes in memory, which is SDL_PIXELFORMAT_RGBA32 on any host */
        SDL_Surface *icon = SDL_CreateSurfaceFrom(PORT_ICON_SIZE, PORT_ICON_SIZE, SDL_PIXELFORMAT_RGBA32,
                                                  (void *) port_icon_rgba, PORT_ICON_SIZE * 4);
        if (icon) {
            SDL_SetWindowIcon(w, icon);
            SDL_DestroySurface(icon);
        }
    }
    return w;
}

#ifdef GE_GPU
/* renderer=gpu: an SDL_GPU device (SPIR-V or MSL shaders only, so Windows
 * picks Vulkan over D3D12) and the main window claimed by it. false = fall
 * back to GL; nothing is left behind. */
static bool gpu_open_main(const char *title, int x, int y, SDL_WindowFlags flags, const SDL_DisplayMode *excl) {
    const SDL_GPUShaderFormat fmts = gfx_gpu_shaders_formats() & (SDL_GPU_SHADERFORMAT_SPIRV | SDL_GPU_SHADERFORMAT_MSL);
    const char *dbg = SDL_getenv("GE_GPU_DEBUG");
    if (fmts == 0) {
        sysLogPrintf(LOG_WARNING, "SDL: renderer=gpu: this build produces no SDL_GPU shader format, using GL");
        return false;
    }
    gpu_dev = SDL_CreateGPUDevice(fmts, dbg != NULL && dbg[0] != '0', NULL);
    if (!gpu_dev) {
        sysLogPrintf(LOG_WARNING, "SDL: renderer=gpu: no SDL_GPU device (%s), falling back to GL", SDL_GetError());
        return false;
    }
    wnd = create_main_window(title, x, y, flags, excl);
    if (!wnd) {
        sysLogPrintf(LOG_WARNING, "SDL: renderer=gpu: could not open the window (%s), falling back to GL", SDL_GetError());
    } else if (gpu_claim(wnd, true, &gpu_comp, &gpu_present)) {
        sysLogPrintf(LOG_NOTE, "SDL: SDL_GPU device (%s) owns the window", SDL_GetGPUDeviceDriver(gpu_dev));
        if (hdr_req) {
            if (gpu_present == GPU_PRESENT_SDR) {
                sysLogPrintf(LOG_NOTE, "SDL: hdr=1 but this display/driver offers no HDR swapchain, staying SDR");
            } else {
                sysLogPrintf(LOG_NOTE, "SDL: HDR swapchain %s, paper white %d nits",
                             gpu_present == GPU_PRESENT_HDR10 ? "HDR10 (ST 2084 PQ)" : "scRGB (extended linear)",
                             SDL_GetAtomicInt(&hdr_paper_white));
            }
        }
        return true;
    } else {
        sysLogPrintf(LOG_WARNING, "SDL: renderer=gpu: falling back to GL");
        SDL_DestroyWindow(wnd);
    }
    wnd = NULL;
    SDL_DestroyGPUDevice(gpu_dev);
    gpu_dev = NULL;
    return false;
}
#endif

static void gfx_sdl_init(const struct GfxWindowInitSettings *set) {
    window_width = set->width;
    window_height = set->height;

    /* SDL2's SDL_HINT_VIDEO_HIGHDPI_DISABLED / SDL_HINT_WINDOWS_DPI_AWARENESS
     * are gone: SDL3 is always per-monitor DPI aware on Windows, so modes,
     * bounds and window sizes are real pixels there whatever allow_hidpi says.
     * allow_hidpi now only asks for a high-density drawable (the flag below). */

    if (!SDL_Init(SDL_INIT_VIDEO)) {
        /* a [display] video_driver this session cannot run (x11 without
         * XWayland): once more with SDL's own driver order before giving up */
        const char *drv = SDL_GetHint(SDL_HINT_VIDEO_DRIVER);
        if (drv == NULL || drv[0] == '\0') {
            sysFatalError("Could not init SDL:\n%s", SDL_GetError());
        }
        sysLogPrintf(LOG_WARNING, "SDL: video driver %s failed (%s), trying SDL's default", drv, SDL_GetError());
        SDL_ResetHint(SDL_HINT_VIDEO_DRIVER);
        if (!SDL_Init(SDL_INIT_VIDEO)) {
            sysFatalError("Could not init SDL:\n%s", SDL_GetError());
        }
    }

    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);
    SDL_GL_SetAttribute(SDL_GL_STENCIL_SIZE, 8);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    if (sysArgCheck("--debug-gl")) {
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS, SDL_GL_CONTEXT_DEBUG_FLAG);
    }

    int posX = set->x;
    int posY = set->y;
    /* remembered monitor (an index into SDL_GetDisplays, see saved_display):
     * valid only if it still exists */
    const int pref_display = (set->display >= 0 && set->display < display_count()) ? set->display : -1;
    const SDL_DisplayID pref_id = pref_display >= 0 ? display_id_at_index(pref_display) : 0;
    if (set->has_position && position_on_some_display(posX + 8, posY + 8)) {
        /* remembered position, still on a screen: use it as-is */
    } else if (pref_id) {
        /* position lost (or never saved) but the monitor is known: centre there */
        posX = SDL_WINDOWPOS_CENTERED_DISPLAY(pref_id);
        posY = SDL_WINDOWPOS_CENTERED_DISPLAY(pref_id);
    } else {
        posX = 100;
        posY = 100;
    }

    if (set->centered) {
        posX = SDL_WINDOWPOS_CENTERED_DISPLAY(SDL_GetPrimaryDisplay());
        posY = SDL_WINDOWPOS_CENTERED_DISPLAY(SDL_GetPrimaryDisplay());
    }

    if (set->fullscreen_is_exclusive) {
        fullscreen_exclusive = true;
    }

    // we will unhide the window once the GL context is successfully created
    SDL_WindowFlags flags = SDL_WINDOW_HIDDEN | SDL_WINDOW_RESIZABLE | SDL_WINDOW_OPENGL;

    // if fullscreen was requested, start the window in fullscreen right away
    SDL_DisplayMode exclusive_mode = {};
    bool have_exclusive_mode = false;
    if (set->fullscreen) {
        fullscreen_state = true;
        if (fullscreen_exclusive) {
            flags |= SDL_WINDOW_FULLSCREEN;
            /* a mode this display cannot show (exclusive_width=3840 brought to a
             * 1440p monitor) opens at the desktop mode instead */
            const SDL_DisplayID edisp = pref_id ? pref_id : SDL_GetPrimaryDisplay();
            if (SDL_GetClosestFullscreenDisplayMode(edisp, window_width, window_height, 0.0f, false, &exclusive_mode)) {
                have_exclusive_mode = true;
            } else {
                const SDL_DisplayMode *desk = SDL_GetDesktopDisplayMode(edisp);
                if (desk) {
                    exclusive_mode = *desk;
                    have_exclusive_mode = true;
                    sysLogPrintf(LOG_NOTE, "SDL: no %dx%d mode on display %d, exclusive opens at %dx%d", window_width,
                                 window_height, display_index_of(edisp), desk->w, desk->h);
                    window_width = desk->w;
                    window_height = desk->h;
                }
            }
        } else if (!borderless_emulated()) {
            /* native borderless: SDL_WINDOW_FULLSCREEN with no mode set */
            flags |= SDL_WINDOW_FULLSCREEN;
        } else {
            // emulated borderless window over the display (see set_borderless_fullscreen);
            // the remembered monitor first, the primary display as the fallback
            SDL_Rect r;
            int bdisp = pref_display;
            if (bdisp < 0 && set->has_position) {
                /* the saved display index is gone (monitors re-enumerated) but
                 * the saved position may still be on a screen: use that one */
                bdisp = display_at_position(set->x + 8, set->y + 8);
            }
            if ((bdisp >= 0 && SDL_GetDisplayBounds(display_id_at_index(bdisp), &r)) ||
                SDL_GetDisplayBounds(SDL_GetPrimaryDisplay(), &r)) {
                windowed_x = posX;
                windowed_y = posY;
                windowed_w = window_width;
                windowed_h = window_height;
                posX = r.x;
                posY = r.y;
                window_width = r.w;
                window_height = r.h + borderless_extra_height();
                flags = (flags & ~SDL_WINDOW_RESIZABLE) | SDL_WINDOW_BORDERLESS;
                borderless_state = true;
            }
        }
    }

    if (set->maximized) {
        flags |= SDL_WINDOW_MAXIMIZED;
        maximized_state = true;
    }

    if (set->allow_hidpi) {
        flags |= SDL_WINDOW_HIGH_PIXEL_DENSITY;
        pw_hidpi_flag = SDL_WINDOW_HIGH_PIXEL_DENSITY; /* the player windows get it too */
    }

    // ideally we need 3.0 compat
    // if that doesn't work, try 3.2 core in case we're on mac, 2.1 compat as a last resort
    static u32 glver[][3] = {
        { 0, 0, 0                                    }, // for command line override
        { 3, 0, SDL_GL_CONTEXT_PROFILE_COMPATIBILITY }, // 3.0: default, has all the features required
        { 4, 1, SDL_GL_CONTEXT_PROFILE_CORE          }, // 4.1core: macs only have core profile and this is the latest
        { 3, 2, SDL_GL_CONTEXT_PROFILE_CORE          }, // 3.2core: older macs will only have this at best
        { 3, 0, SDL_GL_CONTEXT_PROFILE_ES            }, // es3: don't really support ES properly, but we can try
        { 2, 1, SDL_GL_CONTEXT_PROFILE_COMPATIBILITY }, // 2.1: absolute last resort, will still require GLSL130 as an extension
    };

    u32 verstart = 1;
    const u32 verend = sizeof(glver) / sizeof(*glver);
    const char *verstr = sysArgGetString("--gl-version");
    if (verstr && *verstr) {
        // user override
        glver[0][2] = strstr(verstr, "core") ? SDL_GL_CONTEXT_PROFILE_CORE :
            (strstr(verstr, "es") ? SDL_GL_CONTEXT_PROFILE_ES :
            SDL_GL_CONTEXT_PROFILE_COMPATIBILITY);
        sscanf(verstr, "%d.%d", &glver[0][0], &glver[0][1]);
        if (glver[0][0] >= 1 && glver[0][0] <= 4 && glver[0][1] < 9) {
            verstart = 0;
        }
    }

    ctx = NULL;
    u32 vmin = 0, vmaj = 0, vprof = SDL_GL_CONTEXT_PROFILE_COMPATIBILITY;
    const char *vprofstr = "";
#ifdef GE_GPU
    if (gpu_req) {
        gpu_open_main(set->title, posX, posY, flags & ~SDL_WINDOW_OPENGL, have_exclusive_mode ? &exclusive_mode : NULL);
    }
#else
    if (gpu_req) {
        sysLogPrintf(LOG_WARNING, "SDL: renderer=gpu: this build has no SDL_GPU renderer (GE_GPU=OFF), using GL");
    }
#endif
    for (u32 i = verstart; i < verend && !ctx && !gpu_dev; ++i) {
        vmaj = glver[i][0];
        vmin = glver[i][1];
        vprof = glver[i][2];
        vprofstr = (vprof == SDL_GL_CONTEXT_PROFILE_CORE ? "core" :
            (vprof == SDL_GL_CONTEXT_PROFILE_ES ? "es" : ""));

        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, vmaj);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, vmin);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, vprof);

        wnd = create_main_window(set->title, posX, posY, flags, have_exclusive_mode ? &exclusive_mode : NULL);
        if (!wnd) {
            sysLogPrintf(LOG_WARNING, "SDL: could not open SDL window for GL%d.%d%s:\n%s", vmaj, vmin, vprofstr, SDL_GetError());
            continue;
        }

        ctx = SDL_GL_CreateContext(wnd);
        if (!ctx) {
            sysLogPrintf(LOG_WARNING, "SDL: could not create GL%d.%d%s context: %s", vmaj, vmin, vprofstr, SDL_GetError());
            SDL_DestroyWindow(wnd);
            wnd = nullptr;
        }
    }

    if (gpu_dev) {
        /* the SDL_GPU device owns the window (gpu_open_main logged it) */
    } else if (!wnd || !ctx) {
        sysFatalError("Could not open SDL window with an OpenGL context of any supported version:\n%s", SDL_GetError());
    } else {
        sysLogPrintf(LOG_NOTE, "SDL: created GL%d.%d%s context", vmaj, vmin, vprofstr);
    }

    /* seed the remembered geometry (the windowed values, even when we
     * started borderless) so an exit before any MOVED event still saves */
    if (borderless_state) {
        saved_x = windowed_x; saved_y = windowed_y; saved_w = windowed_w; saved_h = windowed_h;
        saved_valid = (windowed_w > 0 && windowed_h > 0);
        int d = display_index_of(SDL_GetDisplayForWindow(wnd));
        saved_display = d >= 0 ? d : pref_display;
    } else if (fullscreen_state && !fullscreen_exclusive) {
        /* native borderless at boot: SDL keeps the windowed rect for the way
         * back; the ini gets the values it was started from, as above */
        saved_x = posX; saved_y = posY; saved_w = set->width; saved_h = set->height;
        saved_valid = (saved_w > 0 && saved_h > 0);
        int d = display_index_of(SDL_GetDisplayForWindow(wnd));
        saved_display = d >= 0 ? d : pref_display;
    } else {
        fit_window_to_display();
        remember_window_geometry();
    }
    SDL_GetWindowSizeInPixels(wnd, &window_width, &window_height);
    publish_window_geometry();
    {
        int wx, wy, ww, wh;
        SDL_GetWindowPosition(wnd, &wx, &wy);
        SDL_GetWindowSize(wnd, &ww, &wh);
        sysLogPrintf(LOG_NOTE, "SDL: window %dx%d at (%d,%d) display %d%s%s", ww, wh, wx, wy,
                     display_index_of(SDL_GetDisplayForWindow(wnd)),
                     set->has_position ? " (remembered)" : "",
                     borderless_state ? " borderless" : "");
        /* log every display's mode and refresh rate, since display scaling and a
         * low refresh rate (which caps vsync) aren't visible from the window line alone */
        int dw = 0, dh = 0;
        SDL_GetWindowSizeInPixels(wnd, &dw, &dh);
        sysLogPrintf(LOG_NOTE, "SDL: drawable %dx%d, video driver %s, display scale %.2f, pixel density %.2f%s", dw, dh,
                     SDL_GetCurrentVideoDriver(), SDL_GetWindowDisplayScale(wnd), SDL_GetWindowPixelDensity(wnd),
                     (flags & SDL_WINDOW_HIGH_PIXEL_DENSITY) ? " (high density allowed)" : "");
        int ndisp = 0;
        SDL_DisplayID *ids = SDL_GetDisplays(&ndisp);
        for (int i = 0; ids && i < ndisp; i++) {
            const SDL_DisplayMode *cur = SDL_GetCurrentDisplayMode(ids[i]);
            const SDL_DisplayMode *desk = SDL_GetDesktopDisplayMode(ids[i]);
            if (!cur) { continue; }
            if (!desk) { desk = cur; }
            /* SDL_GetDisplayDPI is gone; the content scale times 96 is the
             * figure it gave on Windows (144 at 150%), so the line reads the same */
            const float ddpi = SDL_GetDisplayContentScale(ids[i]) * 96.0f;
            sysLogPrintf(LOG_NOTE, "SDL: display %d '%s' %dx%d @ %dHz (desktop %dx%d @ %dHz, %d dpi)", i,
                         SDL_GetDisplayName(ids[i]) ? SDL_GetDisplayName(ids[i]) : "?", cur->w, cur->h,
                         (int)(cur->refresh_rate + 0.5f), desk->w, desk->h, (int)(desk->refresh_rate + 0.5f),
                         (int)(ddpi + 0.5f));
        }
        SDL_free(ids);
    }

    if (!gpu_dev) { /* gpu_claim already asked for vsync */
        SDL_GL_MakeCurrent(wnd, ctx);
        SDL_GL_SetSwapInterval(1);
    }
    swap_interval_cur = 1;
    pw_mtx = SDL_CreateMutex();

    if (getenv("GE_NOVIDEO") == NULL) { /* a Fair Host server's window is never shown (video.c) */
        SDL_ShowWindow(wnd);
    }
    if (fullscreen_state && fullscreen_exclusive) {
        /* the display lines above were logged before an exclusive-fullscreen boot
         * switched modes, so also log the mode actually in use (its refresh caps the frame rate) */
        const SDL_DisplayID di = SDL_GetDisplayForWindow(wnd);
        const SDL_DisplayMode *m = di ? SDL_GetCurrentDisplayMode(di) : NULL;
        if (m) {
            sysLogPrintf(LOG_NOTE, "SDL: exclusive mode %dx%d @ %dHz on display %d", m->w, m->h,
                         (int)(m->refresh_rate + 0.5f), display_index_of(di));
        }
    }

    qpc_freq = SDL_GetPerformanceFrequency();
}

static void gfx_sdl_close(void) {
    is_running = false;
}

static void gfx_sdl_set_fullscreen_changed_callback(void (*on_fullscreen_changed)(bool is_now_fullscreen)) {
    on_fullscreen_changed_callback = on_fullscreen_changed;
}

static void gfx_sdl_set_fullscreen(bool enable) {
    set_fullscreen(enable, true);
}

static void gfx_sdl_set_fullscreen_exclusive(bool enable) {
    if (fullscreen_exclusive != enable) {
        fullscreen_exclusive = enable;
        // reset fullscreen to take new value into account if it already is in fullscreen
        if (fullscreen_state) {
            fullscreen_state = false;
            set_fullscreen(enable, true);
        }
    }
}

static void gfx_sdl_set_maximize_window(bool enable) {
    set_maximize_window(enable);
}

static void gfx_sdl_set_cursor_visibility(bool visible) {
    if (visible) {
        SDL_ShowCursor();
    } else {
        SDL_HideCursor();
    }
}

static void get_centered_positions_native(int32_t width, int32_t height, int32_t *posX, int32_t *posY) {
    const SDL_DisplayID disp = window_display_or_primary();
    const SDL_DisplayMode *mode = SDL_GetDesktopDisplayMode(disp);
    /* add the display's desktop origin so leaving exclusive fullscreen on a secondary
     * monitor keeps the window there; take only the origin, as the bounds' size
     * is the exclusive mode's */
    SDL_Rect r = {};
    if (!SDL_GetDisplayBounds(disp, &r)) {
        SDL_GetDisplayBounds(SDL_GetPrimaryDisplay(), &r);
    }
    const int mw = mode ? mode->w : r.w;
    const int mh = mode ? mode->h : r.h;
    *posX = r.x + mw / 2 - width / 2;
    *posY = r.y + mh / 2 - height / 2;
}

static void gfx_sdl_get_centered_positions(int32_t width, int32_t height, int32_t *posX, int32_t *posY) {
    /* centre on the window's own display using its bounds in global desktop coordinates
     * (the primary display as fallback), so a window on a secondary monitor stays there. */
    const SDL_DisplayID disp = window_display_or_primary();
    SDL_Rect r = {};
    if (!SDL_GetDisplayBounds(disp, &r)) {
        SDL_GetDisplayBounds(SDL_GetPrimaryDisplay(), &r);
    }
    *posX = r.x + r.w / 2 - width / 2;
    *posY = r.y + r.h / 2 - height / 2;
}

static void gfx_sdl_set_closest_resolution(int32_t width, int32_t height, bool should_center) {
    const SDL_DisplayID disp = window_display_or_primary();
    SDL_DisplayMode closest = {};
    bool have = SDL_GetClosestFullscreenDisplayMode(disp, width, height, 0.0f, false, &closest);
    /* no mode that big on this display (an exclusive_width=3840 brought to a 1440p
     * monitor): take the desktop mode instead of leaving the old mode in place */
    if (!have) {
        const SDL_DisplayMode *desk = SDL_GetDesktopDisplayMode(disp);
        if (desk) {
            closest = *desk;
            have = true;
        }
    }
    if (have) {
        SDL_SetWindowFullscreenMode(wnd, &closest);
        SDL_SetWindowSize(wnd, closest.w, closest.h);
        if (should_center) {
            int32_t posX = 0;
            int32_t posY = 0;
            get_centered_positions_native(closest.w, closest.h, &posX, &posY);
            SDL_SetWindowPosition(wnd, posX, posY);
        }
    }
}

static void gfx_sdl_set_dimensions(uint32_t width, uint32_t height, int32_t posX, int32_t posY) {
    SDL_SetWindowSize(wnd, width, height);
    SDL_SetWindowPosition(wnd, posX, posY);
    fit_window_to_display();
}

static void gfx_sdl_get_dimensions(uint32_t* width, uint32_t* height, int32_t* posX, int32_t* posY) {
    /* may run on the render thread: the cached values, no SDL video calls */
    *width = (uint32_t) SDL_GetAtomicInt(&pub_width);
    *height = (uint32_t) SDL_GetAtomicInt(&pub_height);
    *posX = SDL_GetAtomicInt(&pub_x);
    *posY = SDL_GetAtomicInt(&pub_y);
}

/* the frontend's on-screen keyboard, when a real keyboard is typing into it
 * (video.c). This is the only place in the port that polls SDL events, so
 * text has to be picked up here. */
extern "C" void portTextInputPushChar(char c);
extern "C" void portTextInputPushKey(int which);
extern "C" int  portTextInputActive(void);
extern "C" void portVideoHoldOverKey(int sc); /* video.c - keep a key blanked until let go */
#define PORTTEXT_BACKSPACE 1
#define PORTTEXT_ACCEPT    2
#define PORTTEXT_CANCEL    3

/* stats log line: SDL events drained / of which mouse motion. A high-polling
 * mouse (2-8kHz) floods this queue and the drain is inside the pump. */
/* atomic - counted on the main thread, read and zeroed on the render
 * thread when it is on */
static SDL_AtomicInt stat_events;
static SDL_AtomicInt stat_mouse_events;

/* GE_TITLESTATS title-bar text is built on the render thread but applied on the
 * main thread in gfx_sdl_handle_events. Setting it from the render thread can
 * deadlock on Windows, where SetWindowText waits for the main thread to pump
 * messages. */
static SDL_SpinLock title_post_lock = 0;
static char title_post[240];
static bool title_post_dirty = false;

/* Multi-GPU probe: dragging the window onto a display driven by another
 * adapter can migrate or invalidate the GL context, silently corrupting
 * textures. The renderer string is re-queried whenever the window changes
 * display, so a change in it shows that the context migrated. */
static void probe_renderer_on_display_change(void) {
    static int last_display = -1;
    static char first_renderer[128];
    int disp = display_index_of(SDL_GetDisplayForWindow(wnd));

    if (gpu_dev) {
        return; /* a GL probe: SDL_GPU has no context to migrate */
    }
    if (disp != last_display) {
        const char *r = (const char *) glGetString(GL_RENDERER);
        const char *v = (const char *) glGetString(GL_VENDOR);
        GLenum err = glGetError();

        if (first_renderer[0] == '\0' && r) {
            SDL_strlcpy(first_renderer, r, sizeof(first_renderer));
        }
        fprintf(stderr,
                "ge: gfx: window moved to display %d (was %d) renderer=\"%s\" vendor=\"%s\" glerr=0x%x%s\n",
                disp, last_display, r ? r : "?", v ? v : "?", (unsigned) err,
                (r && first_renderer[0] && SDL_strcmp(r, first_renderer) != 0)
                    ? "   <-- RENDERER CHANGED: GL context migrated adapters" : "");
        last_display = disp;
    }
}

static void gfx_sdl_handle_events(void) {
    SDL_Event event;
    { /* the title the render thread posted (see title_post) */
        char title[sizeof(title_post)];
        bool dirty;
        SDL_LockSpinlock(&title_post_lock);
        dirty = title_post_dirty;
        if (dirty) { SDL_memcpy(title, title_post, sizeof(title)); title_post_dirty = false; }
        SDL_UnlockSpinlock(&title_post_lock);
        if (dirty) { SDL_SetWindowTitle(wnd, title); }
    }
    pw_apply_request(); /* per-player windows requested since the last pump */
    while (SDL_PollEvent(&event)) {
        SDL_AddAtomicInt(&stat_events, 1);
        if (event.type == SDL_EVENT_MOUSE_MOTION) { SDL_AddAtomicInt(&stat_mouse_events, 1); }
        if (SDL_GetAtomicInt(&pw_count_active) != 0 && pw_handle_event(&event)) {
            continue; /* a secondary window's own event */
        }
        switch (event.type) {
            case SDL_EVENT_TEXT_INPUT:
                if (portTextInputActive()) {
                    /* every byte, not just the first (an IME or compose
                     * commit carries several; video.c keeps only ASCII).
                     * SDL owns the string; it is read here and not kept. */
                    for (const char* t = event.text.text; t && *t != '\0'; t++) {
                        portTextInputPushChar(*t);
                    }
                }
                break;
            case SDL_EVENT_KEY_DOWN:
                /* SDL3 has no keysym: scancode / key / mod sit on the event */
                if (event.key.key == SDLK_RETURN && (event.key.mod & SDL_KMOD_ALT)) {
                    // alt-enter received, switch fullscreen state
                    /* Alt+Enter toggles once per press (ignoring key repeat), and its Return
                     * is held back until released so it isn't also read as START. */
                    if (!event.key.repeat) {
                        set_fullscreen(!fullscreen_state, true);
                    }
                    portVideoHoldOverKey(event.key.scancode);
                    break;
                }
                if (portTextInputActive()) {
                    /* not text, so SDL_EVENT_TEXT_INPUT never delivers them */
                    switch (event.key.key) {
                        case SDLK_BACKSPACE: portTextInputPushKey(PORTTEXT_BACKSPACE); break;
                        case SDLK_RETURN:
                        case SDLK_KP_ENTER:  portTextInputPushKey(PORTTEXT_ACCEPT); break;
                        case SDLK_ESCAPE:    portTextInputPushKey(PORTTEXT_CANCEL); break;
                        default: break;
                    }
                }
                break;
            /* SDL3 has one event type per window event, not SDL_WINDOWEVENT subtypes */
            case SDL_EVENT_WINDOW_MOVED:
            case SDL_EVENT_WINDOW_DISPLAY_CHANGED:
                probe_renderer_on_display_change();
                remember_window_geometry();
                publish_window_geometry();
                break;
            case SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED:
            case SDL_EVENT_DISPLAY_CONTENT_SCALE_CHANGED:
                /* moved to a monitor with another scale, or the desktop scale changed:
                 * the drawable can change without a resize, and the log says why */
                if (event.type == SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED && event.window.windowID != SDL_GetWindowID(wnd)) {
                    break;
                }
                SDL_GetWindowSizeInPixels(wnd, &window_width, &window_height);
                publish_window_geometry();
                sysLogPrintf(LOG_NOTE, "SDL: display scale %.2f, pixel density %.2f, drawable %dx%d",
                             SDL_GetWindowDisplayScale(wnd), SDL_GetWindowPixelDensity(wnd), window_width, window_height);
                break;
            case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
                /* the drawable size, which SDL2's SIZE_CHANGED arm read via GL_GetDrawableSize */
                SDL_GetWindowSizeInPixels(wnd, &window_width, &window_height);
                publish_window_geometry();
                if (!fullscreen_state) {
                    maximized_state = SDL_GetWindowFlags(wnd) & SDL_WINDOW_MAXIMIZED ? true : false;
                }
                remember_window_geometry();
                break;
            case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
                if (event.window.windowID == SDL_GetWindowID(wnd)) {
                    // We listen specifically for main window close because closing main window
                    // on macOS does not trigger SDL_Quit.
                    portRenderThreadStopForExit();   /* video.c: join it before any atexit teardown */
                    exit(0);
                }
                break;
            case SDL_EVENT_QUIT:
                portRenderThreadStopForExit();   /* video.c: join it before any atexit teardown */
                exit(0);
                break;
        }
    }
}

extern "C" int portVideoHdrDisplay(void) {
    const SDL_DisplayID d = (wnd != NULL) ? SDL_GetDisplayForWindow(wnd) : SDL_GetPrimaryDisplay();
    const SDL_PropertiesID props = d ? SDL_GetDisplayProperties(d) : 0;

    return (props != 0 && SDL_GetBooleanProperty(props, SDL_PROP_DISPLAY_HDR_ENABLED_BOOLEAN, false)) ? 1 : 0;
}

static bool gfx_sdl_start_frame(void) {
    return true;
}

/* maxfps limiter: an absolute ns deadline per frame. SDL_DelayPrecise sleeps in
 * 1 ms steps (a high-resolution waitable timer on Windows) and spins the last
 * stretch, so the cap lands on the deadline instead of a ms-rounded Sleep. */
static inline void sync_framerate_with_timer(void) {
    const uint64_t next = previous_time + SDL_NS_PER_SECOND / (uint64_t)target_fps;
    uint64_t t = SDL_GetTicksNS();
    if (t < next) {
        SDL_DelayPrecise(next - t);
        t = SDL_GetTicksNS();
        if (t - next < SDL_NS_PER_MS) {
            t = next; /* a late wake-up must not drift the cadence */
        }
    }
    previous_time = t;
}

/* GE bring-up: GE_SHOT=N dumps the back buffer every N frames as
 * shot_XXXXX.bmp in the cwd, so texture/model output is inspectable
 * without a human watching the window. Remove once rendering is right.
 * ge_shot_force: one-shot trigger set by the autostart driver the frame
 * BEFORE it injects a START press, capturing exactly
 * what each menu shows at the transition. */
extern "C" int ge_shot_force;
int ge_shot_force;

/* one decision per frame, shared by the main window's shot and the player
 * windows' (which are presented first): framenum counts frames, not calls */
static int shot_interval = -2;
static int shot_framenum;
static bool shot_decided, shot_wanted;

/* The screenshot bind (input_pc.c inputScreenshotPollTick): a full path for
 * the main window's next frame. Written on the main thread, read by whoever
 * presents; the flag is set after the copy, so a half-written path is never
 * taken. */
static char shot_user_path[1200];
static SDL_AtomicInt shot_user_pending;

extern "C" void gfx_shot_request_user(const char *path) {
    if (path == NULL || SDL_GetAtomicInt(&shot_user_pending)) {
        return;   /* one at a time: the next press after this one is written */
    }
    SDL_strlcpy(shot_user_path, path, sizeof(shot_user_path));
    SDL_SetAtomicInt(&shot_user_pending, 1);
}

static bool shot_decide(void) {
    if (!shot_decided) {
        int forced;
        static int shot_from = 0, shot_to = 0x7fffffff;
        if (shot_interval == -2) {
            const char *s = SDL_getenv("GE_SHOT");
            const char *r = SDL_getenv("GE_SHOTRANGE");   /* "from,to" frames (harness: a frame sequence) */
            shot_interval = s ? SDL_atoi(s) : -1;
            if (r != NULL && SDL_strchr(r, ',') != NULL) {
                shot_from = SDL_atoi(r);
                shot_to = SDL_atoi(SDL_strchr(r, ',') + 1);
            }
        }
        shot_framenum++;
        forced = ge_shot_force;
        ge_shot_force = 0;
        shot_wanted = forced || (shot_interval > 0 && shot_framenum % shot_interval == 0
                                 && shot_framenum >= shot_from && shot_framenum <= shot_to);
        shot_decided = true;
    }
    return shot_wanted;
}

/* the current window's back buffer (framebuffer 0 must be bound) to
 * shot_NNNNN<suffix>.bmp; with SDL_GPU, window idx's image, written by the
 * backend once the frame has run */
static void shot_write(int idx, const char *suffix, int w, int h, const char *path = NULL) {
    if (w <= 0 || h <= 0) {
        return;
    }
#ifdef GE_GPU
    if (gpu_dev) {
        char gname[1200];
        if (path != NULL) {
            SDL_strlcpy(gname, path, sizeof(gname));
        } else {
            SDL_snprintf(gname, sizeof(gname), "shot_%05d%s.bmp", shot_framenum, suffix);
        }
        gfx_sdlgpu_shot(idx, gname);
        return;
    }
#else
    (void) idx;
#endif
    size_t stride = (size_t)w * 3;
    size_t padded = (stride + 3) & ~3u; /* BMP rows are 4-byte aligned */
    uint8_t *px = (uint8_t *)SDL_calloc(1, padded * h);
    if (!px) return;
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, w, h, GL_RGB, GL_UNSIGNED_BYTE, px);
    /* repack in place bottom-up rows into padded stride, RGB->BGR */
    for (int y = h - 1; y >= 0; y--) {
        uint8_t *src = px + (size_t)y * stride;
        uint8_t *dst = px + (size_t)y * padded;
        /* move the row to its padded place, then swap R and B where it
         * lies (no fixed-size row copy: a drawable can be wider than any) */
        memmove(dst, src, stride);
        for (int x = 0; x < w; x++) {
            const uint8_t r = dst[x * 3 + 0];
            dst[x * 3 + 0] = dst[x * 3 + 2];
            dst[x * 3 + 2] = r;
        }
    }
    char name[1200];
    if (path != NULL) {
        SDL_strlcpy(name, path, sizeof(name));
    } else {
        SDL_snprintf(name, sizeof(name), "shot_%05d%s.bmp", shot_framenum, suffix);
    }
    FILE *f = fopen(name, "wb");
    if (f) {
        uint32_t imgsize = (uint32_t)(padded * h);
        uint32_t fsize = 54 + imgsize;
        uint8_t hdr[54] = { 'B', 'M' };
        memcpy(hdr + 2, &fsize, 4);
        uint32_t off = 54; memcpy(hdr + 10, &off, 4);
        uint32_t bisz = 40; memcpy(hdr + 14, &bisz, 4);
        memcpy(hdr + 18, &w, 4);
        memcpy(hdr + 22, &h, 4); /* positive height = bottom-up, matches GL */
        uint16_t planes = 1; memcpy(hdr + 26, &planes, 2);
        uint16_t bpp = 24; memcpy(hdr + 28, &bpp, 2);
        memcpy(hdr + 34, &imgsize, 4);
        fwrite(hdr, 1, 54, f);
        fwrite(px, 1, imgsize, f);
        fclose(f);
        fprintf(stderr, "gfx: wrote %s (%dx%d)\n", name, w, h);
    }
    SDL_free(px);
}

/* a player window, right before its swap (gfx_sdl_player_present_swap) */
static void gfx_sdl_shot_window(int idx, const char *suffix) {
    if (!shot_decide()) {
        return;
    }
    shot_write(idx, suffix, SDL_GetAtomicInt(&pw[idx].px_w), SDL_GetAtomicInt(&pw[idx].px_h));
}

static void gfx_sdl_maybe_screenshot(void) {
    const bool wanted = shot_decide();
    shot_decided = false; /* the main window's shot ends the frame */
    const bool user = SDL_GetAtomicInt(&shot_user_pending) != 0;
    if (!wanted && !user) {
        return;
    }
    int w = 0, h = 0;
    SDL_GetWindowSizeInPixels(wnd, &w, &h);
    if (wanted) {
        shot_write(0, "", w, h);
    }
    if (user) {
        shot_write(0, "", w, h, shot_user_path);
        SDL_SetAtomicInt(&shot_user_pending, 0);
    }
}

/* Title-bar stats: rendered fps + engine FIELDS/sec (g_GlobalTickCount counts
 * video fields, not loop ticks - see lv.c) + the GE_TICKHZ configuration
 * and the actual pump rate. Updated twice a second; cheap enough to leave
 * always on.
 *
 * The four numbers exist to separate failure modes that all read "60 fps |
 * 60 tps" from the outside:
 *   tick 60          -> GE_TICKHZ never reached the process
 *   tick 120 pump 60 -> the pacer isn't honouring subdiv (GE_NOSLEEP?)
 *   tick 120 pump120, fps 60 -> the blocking swap / gfx backpressure is
 *                               pinning the loop (vsync=1 on a 60Hz panel)
 *   tick 120 pump120, fps120 tps 60 -> working as designed. */
extern "C" int32_t g_GlobalTickCount;
extern "C" unsigned int g_PortFramesPumped;
extern "C" unsigned long long g_PortPumpSleepUs;
extern "C" unsigned long long g_PortAudioUs;
extern "C" unsigned long long g_PortJoyUs;
extern "C" unsigned long long g_PortPumpUs;
extern "C" unsigned long long g_PortGfxRunUs;
extern "C" unsigned int g_PortGfxDraws;
extern "C" unsigned int g_PortRaphnetPolls;
extern "C" int32_t portTickHz(void);
extern "C" void portAudioStatsGet(int32_t *minQueuedMs, int32_t *underruns); /* audio_pc.c, GE_AUDIOSTATS */
extern "C" int32_t g_PortStatFps; /* frametiming.c; show_fps overlay reads */
extern "C" int32_t g_PortStatTps;
/* swap_buffers_begin: time in the maxfps limiter / in SDL_GL_SwapWindow */
static unsigned long long stat_limit_us = 0;
static unsigned long long stat_swap_us = 0;

static void gfx_sdl_update_title_stats(void) {
    static uint32_t stat_last_ms = 0;
    static uint32_t stat_frames = 0;
    static int32_t stat_last_tick = 0;
    static unsigned int stat_last_pump = 0;
    static unsigned long long stat_last_idle = 0;
    static unsigned long long stat_last_glus = 0;
    static unsigned long long stat_last_audus = 0;
    static unsigned long long stat_last_joyus = 0;
    static unsigned long long stat_last_pmpus = 0;
    static unsigned int stat_last_draws = 0;
    static unsigned int stat_last_rn = 0;
    static unsigned long long stat_last_limus = 0;
    static unsigned long long stat_last_swpus = 0;
    uint32_t now = (uint32_t)SDL_GetTicks(); /* SDL3 ticks are Uint64; the ms deltas here fit u32 */

    /* The log line lands every ~10s but the averages above it cover only the
     * last 500ms, so a hitch in between would vanish: carry the worst single
     * frame and the lowest 500ms fps across the whole log interval. */
    static uint64_t stat_prev_qpc = 0;
    static uint64_t stat_worst_us = 0;
    static int stat_min_fps = 0x7fffffff;
    {
        const uint64_t q = SDL_GetPerformanceCounter();
        if (stat_prev_qpc != 0) {
            const uint64_t us = (q - stat_prev_qpc) * 1000000ull / qpc_freq;
            if (us > stat_worst_us) { stat_worst_us = us; }
        }
        stat_prev_qpc = q;
    }

    stat_frames++;
    if (stat_last_ms == 0) {
        stat_last_ms = now;
        stat_last_tick = g_GlobalTickCount;
        stat_last_pump = g_PortFramesPumped;
        stat_last_idle = g_PortPumpSleepUs;
        stat_last_glus = g_PortGfxRunUs;
        stat_last_audus = g_PortAudioUs;
        stat_last_joyus = g_PortJoyUs;
        stat_last_pmpus = g_PortPumpUs;
        stat_last_draws = g_PortGfxDraws;
        stat_last_rn = g_PortRaphnetPolls;
        stat_last_limus = stat_limit_us;
        stat_last_swpus = stat_swap_us;
        return;
    }
    if (now - stat_last_ms >= 500) {
        char title[240];
        uint32_t dt = now - stat_last_ms;
        int fps = (int)((stat_frames * 1000 + dt / 2) / dt);
        int tps = (int)(((g_GlobalTickCount - stat_last_tick) * 1000 + (int)dt / 2) / (int)dt);
        int pump = (int)(((g_PortFramesPumped - stat_last_pump) * 1000 + dt / 2) / dt);
        /* idle% = share of wall time parked in the pump's pacing wait.
         * ~0 = no slack anywhere (real work); high = the pacer is waiting
         * and something else is setting the rate. */
        int idle = (int)(((g_PortPumpSleepUs - stat_last_idle) * 100) / ((unsigned long long)dt * 1000));
        /* gl = ms per frame in gfx_run excluding the limiter wait (lim) and
         * SDL_GL_SwapWindow (swp); frame time minus all three is game tick +
         * display-list build, and draws = triangle batches per frame. */
        unsigned int frames = stat_frames ? stat_frames : 1;
        unsigned long long waitus = (stat_limit_us - stat_last_limus) + (stat_swap_us - stat_last_swpus);
        unsigned long long glus = g_PortGfxRunUs - stat_last_glus;
        int glms10 = (int)(((glus > waitus ? glus - waitus : 0) * 10) / (1000ull * frames));
        int limms10 = (int)(((stat_limit_us - stat_last_limus) * 10) / (1000ull * frames));
        int swpms10 = (int)(((stat_swap_us - stat_last_swpus) * 10) / (1000ull * frames));
        int draws = (int)((g_PortGfxDraws - stat_last_draws) / frames);
        int rnhz = (int)(((g_PortRaphnetPolls - stat_last_rn) * 1000 + dt / 2) / dt);
        g_PortStatFps = fps;
        g_PortStatTps = tps;
        int audms10 = (int)(((g_PortAudioUs - stat_last_audus) * 10) / (1000ull * frames));
        int joyms10 = (int)(((g_PortJoyUs - stat_last_joyus) * 10) / (1000ull * frames));
        int pmpms10 = (int)(((g_PortPumpUs - stat_last_pmpus) * 10) / (1000ull * frames));
        SDL_snprintf(title, sizeof(title),
                     "ge007 | %dfps %dtps | tick%d pump%d | idle%d%% gl%d.%d lim%d.%d swp%d.%d | pmp%d.%d joy%d.%d aud%d.%d | draws %d rn%dHz",
                     fps, tps, (int)portTickHz(), pump, idle,
                     glms10 / 10, glms10 % 10, limms10 / 10, limms10 % 10,
                     swpms10 / 10, swpms10 % 10, pmpms10 / 10, pmpms10 % 10,
                     joyms10 / 10, joyms10 % 10, audms10 / 10, audms10 % 10, draws, rnhz);
        /* GE_AUDIOSTATS=1: the lowest SDL queue level over the last second (ms)
         * and the underrun total, which say whether [audio] period and slack
         * can go lower on this machine. */
        {
            static int audio_stats = -1;
            if (audio_stats < 0) { const char *e = SDL_getenv("GE_AUDIOSTATS"); audio_stats = (e && *e && *e != '0') ? 1 : 0; }
            if (audio_stats) {
                int32_t aqmin = 0, aund = 0;
                char astat[40];
                portAudioStatsGet(&aqmin, &aund);
                SDL_snprintf(astat, sizeof(astat), " | aq min%dms under%d", (int)aqmin, (int)aund);
                SDL_strlcat(title, astat, sizeof(title));
            }
        }
        /* Title-bar stats are opt-in (GE_TITLESTATS=1) to keep the title clean
         * for recording. The numbers still feed the in-game
         * show_fps overlay via g_PortStatFps/Tps above. */
        {
            static int title_stats = -1;
            if (title_stats < 0) { const char *e = SDL_getenv("GE_TITLESTATS"); title_stats = (e && *e && *e != '0') ? 1 : 0; }
            if (title_stats) { /* posted, not set: this runs on the render thread (see title_post) */
                SDL_LockSpinlock(&title_post_lock);
                SDL_strlcpy(title_post, title, sizeof(title_post));
                title_post_dirty = true;
                SDL_UnlockSpinlock(&title_post_lock);
            }
        }
        /* The same line into the log every ~10s: borderless/fullscreen has no
         * title bar, and the pump heartbeat carries no clock, so without this
         * a user's log cannot answer "what fps, and who is eating the frame". */
        {
            static unsigned int stat_log_div = 0;
            static uint32_t stat_log_ms = 0;
            if (fps < stat_min_fps) { stat_min_fps = fps; }
            if ((stat_log_div++ % 20u) == 0u) {
                const uint32_t ldt = (stat_log_ms != 0 && now > stat_log_ms) ? now - stat_log_ms : dt;
                const unsigned int nev = (unsigned int) SDL_SetAtomicInt(&stat_events, 0);
                const unsigned int nmouse = (unsigned int) SDL_SetAtomicInt(&stat_mouse_events, 0);
                const int scm = SDL_GetAtomicInt(&pub_scale_m), dnm = SDL_GetAtomicInt(&pub_density_m);
                printf("ge: stats: %s | since last: min %dfps worst %d.%dms | ev %u/s mouse %u/s | scale %d.%02d px %d.%02d | mem %uMB\n",
                       title + 8, stat_min_fps, (int)(stat_worst_us / 1000), (int)((stat_worst_us % 1000) / 100),
                       (unsigned)((uint64_t)nev * 1000 / ldt), (unsigned)((uint64_t)nmouse * 1000 / ldt),
                       scm / 1000, (scm % 1000) / 10, dnm / 1000, (dnm % 1000) / 10, portMemPrivateMB());
                fflush(stdout);
                sysLogPowerIfChanged();
                stat_log_ms = now;
                stat_min_fps = 0x7fffffff;
                stat_worst_us = 0;
            }
        }
        stat_last_ms = now;
        stat_frames = 0;
        stat_last_tick = g_GlobalTickCount;
        stat_last_pump = g_PortFramesPumped;
        stat_last_idle = g_PortPumpSleepUs;
        stat_last_glus = g_PortGfxRunUs;
        stat_last_audus = g_PortAudioUs;
        stat_last_joyus = g_PortJoyUs;
        stat_last_pmpus = g_PortPumpUs;
        stat_last_draws = g_PortGfxDraws;
        stat_last_rn = g_PortRaphnetPolls;
        stat_last_limus = stat_limit_us;
        stat_last_swpus = stat_swap_us;
    }
}

extern "C" unsigned long long g_PortGfxRunT0Us;
extern "C" unsigned long long portProfNow(void);
extern "C" void portHitchFrame(unsigned long long interval_us, unsigned long long run_us,
                               unsigned long long swap_us, unsigned long long lim_us, unsigned int draws);

extern "C" int portGpuSync(void);   /* video.c [display] gpu_sync */

static void gfx_sdl_swap_buffers_begin(void) {
    gfx_sdl_maybe_screenshot();
    /* Both waits sit inside gfx_run's timer, so the stats line's gl figure
     * carries them: split out, or a limiter-paced 60fps reads as 16ms of GL. */
    const uint64_t t0 = SDL_GetPerformanceCounter();
    if (target_fps > 0) {
        sync_framerate_with_timer();
    }
    const uint64_t t1 = SDL_GetPerformanceCounter();
#ifdef GE_GPU
    if (gpu_dev) { /* the swap: wait for a swapchain image, copy the frame in, submit */
        gfx_sdlgpu_present_window(0, wnd, gpu_present, true);
        gfx_sdlgpu_submit();
    } else
#endif
    SDL_GL_SwapWindow(wnd);
    {   /* GPU SYNC ([display] gpu_sync, the Renderer page): the CPU waits for
         * the GPU each frame, so input is read one or two frames later than it
         * is shown less often; it costs frame rate on a GPU-bound machine.
         * GL: glFinish after the swap. SDL_GPU: one frame in flight (SDL's
         * default is two), set when the knob changes. */
        const int sync = portGpuSync();
#ifdef GE_GPU
        if (gpu_dev) {
            static int applied = -1;
            if (sync != applied) {
                SDL_SetGPUAllowedFramesInFlight(gpu_dev, sync ? 1 : 2);
                applied = sync;
            }
        } else
#endif
        if (sync) {
            glFinish();
        }
    }
    const uint64_t t2 = SDL_GetPerformanceCounter();
    stat_swap_us += (t2 - t1) * 1000000ull / qpc_freq;
    stat_limit_us += (t1 - t0) * 1000000ull / qpc_freq;
    { /* hitchlog.c: split a long frame (GE_HITCHMS) */
        static uint64_t hitch_prev = 0;
        static unsigned int hitch_draws = 0;
        const unsigned int draws = g_PortGfxDraws;
        if (hitch_prev != 0) {
            portHitchFrame((t2 - hitch_prev) * 1000000ull / qpc_freq,
                           g_PortGfxRunT0Us != 0 ? portProfNow() - g_PortGfxRunT0Us : 0,
                           (t2 - t1) * 1000000ull / qpc_freq, (t1 - t0) * 1000000ull / qpc_freq,
                           draws - hitch_draws);
        }
        hitch_prev = t2;
        hitch_draws = draws;
    }
    gfx_sdl_update_title_stats();
}

static void gfx_sdl_swap_buffers_end(void) {

}

static double gfx_sdl_get_time(void) {
    return SDL_GetPerformanceCounter() / (double)qpc_freq;
}

static int32_t gfx_sdl_get_target_fps(void) {
    return target_fps;
}

static void gfx_sdl_set_target_fps(int fps) {
    target_fps = fps;
}

static bool gfx_sdl_can_disable_vsync(void) {
    return true;
}

static void *gfx_sdl_get_window_handle(void) {
    return (void *)wnd;
}

static void gfx_sdl_set_window_title(const char *title) {
    SDL_SetWindowTitle(wnd, title);
}

static int gfx_sdl_get_swap_interval(void) {
    if (gpu_dev) {
        return swap_interval_cur;
    }
    int interval = 0; /* SDL3 answers through the pointer; 0 on failure */
    SDL_GL_GetSwapInterval(&interval);
    return interval;
}

/* pcsched's vsync lock: is the swap waiting for vblank? Uses the flag set by set_swap_interval, not
 * SDL_GL_GetSwapInterval, which reads the calling thread's context and has none
 * on the pump thread. */
extern "C" int gfx_vsync_pacing(void) {
    return vsync_enabled;
}

/* pcsched's vsync lock: refresh rate of the window's display (0 = unknown),
 * read on the main thread. It is re-read twice a second to follow monitor moves
 * and mode switches. */
extern "C" int gfx_display_refresh_hz(void) {
    static int hz;
    static uint32_t last_ms;
    const uint32_t now = (uint32_t)SDL_GetTicks();

    if (wnd != NULL && (last_ms == 0 || now - last_ms >= 500)) {
        hz = (int)display_refresh_hz(SDL_GetDisplayForWindow(wnd));
        last_ms = (now != 0) ? now : 1;
    }
    return hz;
}

/* Render thread support: the main thread creates the GL context, then releases
 * it for the render thread to bind. The window itself stays on the main thread,
 * so fullscreen, title and event-pump calls must run there. */
extern "C" void gfx_sdl_gl_release_current(void) {
    if (!gpu_dev) { /* SDL_GPU has no per-thread context: any thread may record */
        SDL_GL_MakeCurrent(wnd, NULL);
    }
}
extern "C" void gfx_sdl_gl_make_current(void) {
    if (!gpu_dev) {
        SDL_GL_MakeCurrent(wnd, ctx);
    }
}
/* The game window, usable from any thread. Don't use SDL_GL_GetCurrentWindow()
 * instead: it returns NULL on the main thread once the render thread owns GL,
 * which breaks mouse capture and aiming. */
extern "C" SDL_Window* gfx_sdl_get_window(void) {
    return wnd;
}

static bool gfx_sdl_set_swap_interval(int interval) {
    bool success = gpu_dev ? SDL_SetGPUSwapchainParameters(gpu_dev, wnd, gpu_comp, gpu_present_mode(wnd, interval))
                           : SDL_GL_SetSwapInterval(interval);
    if (!success && interval < 0 && !gpu_dev) {
        /* the driver has no adaptive vsync (no EXT_swap_control_tear): plain vsync */
        sysLogPrintf(LOG_NOTE, "SDL: adaptive vsync not supported, using vsync");
        interval = 1;
        success = SDL_GL_SetSwapInterval(1);
    }
    /* the vsync lock (pcsched.c) needs a swap that waits for vblank: vsync,
     * or GL's adaptive (waits unless late); SDL_GPU's mailbox never waits */
    vsync_enabled = success && (interval > 0 || (interval < 0 && !gpu_dev));
    if (success) {
        swap_interval_cur = interval; /* restored after the player windows' swaps */
    }
    if (!success) {
        sysLogPrintf(LOG_WARNING, "SDL: failed to set vsync %d: %s", interval, SDL_GetError());
    }
    return success;
}

/* SDL3 hands out the whole mode list at once (SDL_free it); modenum indexes
 * that list, as it did SDL_GetDisplayMode's */
int gfx_sdl_get_display_mode(int modenum, int *out_w, int *out_h) {
    const SDL_DisplayID display_in_use = window_display_or_primary();
    int n = 0, ok = 0;
    SDL_DisplayMode **modes = SDL_GetFullscreenDisplayModes(display_in_use, &n);
    if (modes && modenum >= 0 && modenum < n) {
        *out_w = modes[modenum]->w;
        *out_h = modes[modenum]->h;
        ok = 1;
    }
    SDL_free(modes);
    return ok;
}

int gfx_sdl_get_current_display_mode(int *out_w, int *out_h) {
    const SDL_DisplayID display_in_use = window_display_or_primary();
    const SDL_DisplayMode *sdlmode = SDL_GetCurrentDisplayMode(display_in_use);
    if (sdlmode) {
        *out_w = sdlmode->w;
        *out_h = sdlmode->h;
        return 1;
    }
    return 0;
}

int gfx_sdl_get_num_display_modes(void) {
    const SDL_DisplayID display_in_use = window_display_or_primary();
    int n = 0;
    SDL_DisplayMode **modes = SDL_GetFullscreenDisplayModes(display_in_use, &n);
    SDL_free(modes);
    return modes ? n : 0;
}

struct GfxWindowManagerAPI gfx_sdl = {
    gfx_sdl_init,
    gfx_sdl_close,
    gfx_sdl_get_display_mode,
    gfx_sdl_get_current_display_mode,
    gfx_sdl_get_num_display_modes,
    gfx_sdl_get_fullscreen_state,
    gfx_sdl_set_fullscreen_changed_callback,
    gfx_sdl_set_fullscreen,
    gfx_sdl_set_fullscreen_exclusive,
    gfx_sdl_set_fullscreen_flag,
    gfx_sdl_get_fullscreen_flag_mode,
    gfx_sdl_get_maximized_state,
    gfx_sdl_set_maximize_window,
    gfx_sdl_get_active_window_refresh_rate,
    gfx_sdl_set_cursor_visibility,
    gfx_sdl_set_closest_resolution,
    gfx_sdl_set_dimensions,
    gfx_sdl_get_dimensions,
    gfx_sdl_get_centered_positions,
    gfx_sdl_handle_events,
    gfx_sdl_start_frame,
    gfx_sdl_swap_buffers_begin,
    gfx_sdl_swap_buffers_end,
    gfx_sdl_get_time,
    gfx_sdl_get_target_fps,
    gfx_sdl_set_target_fps,
    gfx_sdl_can_disable_vsync,
    gfx_sdl_get_window_handle,
    gfx_sdl_set_window_title,
    gfx_sdl_get_swap_interval,
    gfx_sdl_set_swap_interval,
    gfx_sdl_player_present_begin,
    gfx_sdl_player_present_window,
    gfx_sdl_player_present_swap,
    gfx_sdl_player_present_end,
};
