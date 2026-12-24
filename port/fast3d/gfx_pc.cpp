#define NOMINMAX

#include <cmath>
#include "port_util.h"
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <cassert>
#include <cstdio>

#include <map>
#include <chrono>
#include <set>
#include <unordered_map>
#include <vector>
#include <list>
#include <deque>
#include <stack>
#include <string>
#include <iostream>
#include <memory>
#include <limits>
#include <atomic>
#include <mutex>
#include <algorithm>
/* gfx_sp_vertex's 4-wide transform: only where scalar float math is SSE too
 * (x86-64, or -mfpmath=sse as both Linux/MinGW widths build), so each lane
 * rounds exactly as the scalar expression did */
#if defined(__SSE_MATH__) || defined(_M_X64) || (defined(_M_IX86_FP) && _M_IX86_FP >= 1)
#include <xmmintrin.h>
#define GE_VTX_SSE 1
#endif

#ifndef _LANGUAGE_C
#define _LANGUAGE_C
#endif
#include <PR/gbi.h>
#include "gbiex_compat.h" // PD EXT opcodes/bits absent from GE's gbi.h

#include "platform.h"

#include "gfx_pc.h"
#include "gfx_cc.h"
#include "gfx_window_manager_api.h"
#include "gfx_rendering_api.h"
#include "gfx_screen_config.h"
#include "port_fonts.h" /* the player's own fonts in place of the cart's */
#include "port_hostptr.h" /* PORT_IS_HOST_ADDR: the Xbox image sits below 0x10000000 */

#include "gfx_pc_internal.h"

#include "gfx_dxlu.inl"

#include "gfx_combiner.inl"

#include "gfx_texture.inl"

#include "gfx_geometry.inl"

#include "gfx_roomcache.inl"

#include "gfx_tri.inl"

#include "gfx_rdp_state.inl"

#include "gfx_rect.inl"

#include "gfx_sky.inl"

#include "gfx_interp.inl"

static void gfx_sp_reset() {
    rsp.modelview_matrix_stack_size = 1;
    rsp.current_num_lights = 2;
    rsp.lights_changed = true;
}

extern "C" void gfx_get_dimensions(uint32_t* width, uint32_t* height, int32_t* posX, int32_t* posY) {
    gfx_wapi->get_dimensions(width, height, posX, posY);
}

extern "C" void gfx_init(const GfxInitSettings *settings) {
    gfx_wapi = settings->wapi;
    gfx_rapi = settings->rapi;
    gfx_wapi->init(&settings->window_settings);
    gfx_rapi->init();
    gfx_rapi->update_framebuffer_parameters(0, settings->window_settings.width, settings->window_settings.height, 1, false, true, true, true);
    gfx_current_dimensions.internal_mul = 1;
    gfx_current_game_window_viewport.width = gfx_current_dimensions.width = settings->window_settings.width;
    gfx_current_game_window_viewport.height = gfx_current_dimensions.height = settings->window_settings.height;
    game_framebuffer = gfx_rapi->create_framebuffer();
    game_framebuffer_msaa_resolved = gfx_rapi->create_framebuffer();

    if (gfx_msaa_level > 1 && !gfx_framebuffers_enabled) {
        sysLogPrintf(LOG_WARNING, "F3D: MSAA set to %d, but framebuffers are not available; disabling", gfx_msaa_level);
        gfx_msaa_level = gfx_msaa_user = 1;
    }

    for (int i = 0; i < 16; i++) {
        segmentPointers[i] = 0;
    }

    rsp.lookat[0].dir[0] = rsp.lookat[1].dir[1] = 0x7F;
    rsp.current_lookat_coeffs[0][0] = rsp.current_lookat_coeffs[1][1] = 1.f;
    rsp.lookat_enabled = true;
}

extern "C" void gfx_destroy(void) {
    // TODO: should also destroy rapi and wapi, and any other resources acquired in fast3d

    // Texture cache and loaded textures store references to Resources which need to be unreferenced.
    gfx_texture_cache_clear();
}

extern "C" struct GfxRenderingAPI* gfx_get_current_rendering_api(void) {
    return gfx_rapi;
}

extern "C" int portPillarboxFrame(void);   /* video.c */
extern int g_GfxPresentX, g_GfxPresentW;    /* gfx_opengl.cpp: the window rect a present lands in, 0 width = all */
extern "C" uint32_t gfx_real_window_width;  /* the real window width while a pillarbox narrows the logical one (video.c mouse maps) */
uint32_t gfx_real_window_width = 0;

extern "C" void gfx_start_frame(void) {
    gfx_line_mode = (gfx_line_mode_req.load() != 0 && gfx_framebuffers_enabled) ? 1u : 0u;
    gfx_msaa_level = gfx_line_mode ? std::max<uint32_t>(gfx_msaa_user, 4u) : gfx_msaa_user;
    gfx_n64_aa = gfx_line_mode ? 1u : gfx_n64_aa_user;
    if (!gfx_async_mode) { /* async: the main thread pumps events via gfx_poll_events */
        gfx_wapi->handle_events();
    }
    gfx_wapi->get_dimensions(&gfx_current_window_dimensions.width, &gfx_current_window_dimensions.height,
                             &gfx_current_window_position_x, &gfx_current_window_position_y);

    if (gfx_current_window_dimensions.height == 0) {
        // Avoid division by zero
        gfx_current_window_dimensions.height = 1;
    }

    gfx_current_window_dimensions.aspect_ratio = (float)gfx_current_window_dimensions.width / gfx_current_window_dimensions.height;

    /* Pillarbox (video.c portPillarboxFrame): the frame is laid out in a
     * centred 4:3 of the window, so the logical window shrinks to it, the game
     * viewport is offset into the middle (gfx_adjust_viewport_or_scissor), the
     * window framebuffer keeps its real size (its clear blacks the sides), and
     * presents land in the same rect (g_GfxPresentX/W). */
    gfx_current_game_window_viewport.x = 0;
    g_GfxPresentX = 0;
    g_GfxPresentW = 0;
    gfx_real_window_width = gfx_current_window_dimensions.width;
    if (portPillarboxFrame()) {
        const uint32_t w43 = (uint32_t) std::lround((float) gfx_current_window_dimensions.height * 4.0f / 3.0f) & ~1u;

        if (w43 >= 4 && w43 + 2 <= gfx_current_window_dimensions.width) {
            const uint32_t x0 = (gfx_current_window_dimensions.width - w43) / 2;

            gfx_current_window_dimensions.width = w43;
            gfx_current_window_dimensions.aspect_ratio = (float) w43 / (float) gfx_current_window_dimensions.height;
            gfx_current_game_window_viewport.x = (int16_t) x0;
            g_GfxPresentX = (int) x0;
            g_GfxPresentW = (int) w43;
        }
    }

    gfx_current_dimensions = gfx_current_window_dimensions;

    gfx_current_game_window_viewport.width = gfx_current_dimensions.width;
    gfx_current_game_window_viewport.height = gfx_current_dimensions.height;

    /* GE "Low Res": render at 240 lines, scaled up to the window at present.
     * The width follows the window aspect, and the game window viewport stays
     * the real window, so the different_size framebuffer path below does the
     * rest. */
    /* Low Res setting is a line count: 240 "HW" (the original setting), 480,
     * 720, 1080, or 0 for the window's own resolution. It is only ever a
     * downscale, so a window shorter than the setting renders at the window. */
    if (gfx_low_res != 0 && gfx_framebuffers_enabled && gfx_current_window_dimensions.height > gfx_low_res) {
        const uint32_t lines = gfx_low_res;
        uint32_t w = (uint32_t) std::lround((float) lines * gfx_current_window_dimensions.aspect_ratio);
        w &= ~1u; /* even width keeps the blit clean */
        if (w < lines * 4u / 3u) {
            w = lines * 4u / 3u;
        }
        gfx_current_dimensions.width = w;
        gfx_current_dimensions.height = lines;
        gfx_current_dimensions.aspect_ratio = (float) w / (float) lines;
    }

    /* GE per-player windows: the frame framebuffer gets twice the largest
     * window (2P: twice its height only, the halves are full width), capped at
     * the GL texture limit, so no player's part is blown up at present. The
     * logical aspect stays the main window's (Low Res is overridden: this is
     * about density). */
    s_PwFrameCount = gfx_player_windows_active();
    s_PwFrame = gfx_framebuffers_enabled && s_PwFrameCount >= 2;
    if (s_PwFrame) {
        uint32_t maxw = 1, maxh = 1;
        s_PwPillar = portPillarboxFrame() != 0;
        uint32_t cap = (uint32_t) gfx_rapi->get_max_texture_size();
        if (cap < 1024 || cap > 8192) {
            cap = 8192;
        }
        for (int i = 0; i < s_PwFrameCount && i < 4; i++) {
            uint32_t w = 0, h = 0;
            if (i == 0) {
                w = gfx_current_window_dimensions.width; /* the logical main window (pillarbox applied) */
                h = gfx_current_window_dimensions.height;
            } else {
                gfx_player_window_dims(i, &w, &h);
                if (s_PwPillar) { /* the centred 4:3 of that window, as the main's above */
                    const uint32_t w43 = (uint32_t) std::lround((float) h * 4.0f / 3.0f) & ~1u;
                    if (w43 >= 4 && w43 + 2 <= w) {
                        w = w43;
                    }
                }
            }
            if (w == 0) { w = 1; }
            if (h == 0) { h = 1; }
            s_PwWinW[i] = w;
            s_PwWinH[i] = h;
            s_PwWinAspect[i] = (float) w / (float) h;
            maxw = std::max(maxw, w);
            maxh = std::max(maxh, h);
        }
        for (int i = s_PwFrameCount; i < 4; i++) {
            s_PwWinW[i] = s_PwWinW[0];
            s_PwWinH[i] = s_PwWinH[0];
            s_PwWinAspect[i] = s_PwWinAspect[0];
        }
        const uint32_t fbw = std::min(cap, (s_PwFrameCount == 2 ? maxw : maxw * 2u) & ~1u);
        const uint32_t fbh = std::min(cap, (maxh * 2u) & ~1u);
        gfx_current_dimensions.width = fbw;
        gfx_current_dimensions.height = fbh;
    }

    if (gfx_current_dimensions.height != gfx_prev_dimensions.height) {
        for (auto& fb : framebuffers) {
            uint32_t width, height, msaa;
            if (fb.second.autoresize) {
                if (fb.second.upscale) {
                    width = fb.second.orig_width;
                    height = fb.second.orig_height;
                    gfx_adjust_width_height_for_scale(width, height);
                } else {
                    // assume this is a fullscreen fb
                    width = gfx_current_dimensions.width;
                    height = gfx_current_dimensions.height;
                }
                if (width != fb.second.applied_width || height != fb.second.applied_height) {
                    gfx_rapi->update_framebuffer_parameters(fb.first, width, height, 1, true, true, true, true);
                    fb.second.applied_width = width;
                    fb.second.applied_height = height;
                }
            }
        }
    }
    gfx_prev_dimensions = gfx_current_dimensions;

    bool different_size = gfx_current_dimensions.width != gfx_current_game_window_viewport.width ||
                          gfx_current_dimensions.height != gfx_current_game_window_viewport.height ||
                          s_PwFrame; /* player windows always present from the frame framebuffer */
    if (gfx_framebuffers_enabled && (different_size || gfx_msaa_level > 1)) {
        game_renders_to_framebuffer = true;
        if (different_size) {
            /* opengl_invert_y = FALSE: invert_y flips rendered geometry per
             * draw but set_scissor/set_viewport pass y to GL uncompensated, so
             * the per-room portal scissors (bg.c bgScissorCurrentPlayerView)
             * clipped the wrong band at low res. Nothing samples this
             * framebuffer as a texture, so render upright and everything
             * agrees. */
            gfx_rapi->update_framebuffer_parameters(game_framebuffer, gfx_current_dimensions.width,
                                                    gfx_current_dimensions.height, gfx_msaa_level, false, true, true,
                                                    true);
        } else {
            // MSAA framebuffer needs to be resolved to an equally sized target when complete, which must therefore
            // match the window size
            gfx_rapi->update_framebuffer_parameters(game_framebuffer, gfx_current_window_dimensions.width,
                                                    gfx_current_window_dimensions.height, gfx_msaa_level, false, true,
                                                    true, true);
        }
        if (gfx_msaa_level > 1 && different_size) {
            gfx_rapi->update_framebuffer_parameters(game_framebuffer_msaa_resolved, gfx_current_dimensions.width,
                                                    gfx_current_dimensions.height, 1, false, false, false, false);
        }
    } else {
        game_renders_to_framebuffer = false;
    }

    fbActive = 0;

    s_GePresentAspect = gfx_current_dimensions.aspect_ratio;
    // update aspect scale and offset
    gfx_update_aspect_mode();
}

uint32_t num_dls = 0;

extern "C" unsigned long long g_PortGfxRunT0Us = 0; /* hitchlog.c: this frame's gfx_run start (gfx_sdl3.cpp) */

extern "C" void gfx_run(Gfx* commands) {
    const std::chrono::steady_clock::time_point ge_run_t0 = std::chrono::steady_clock::now();
    g_PortGfxRunT0Us = portProfNow();
    struct GeRunTimer {
        const std::chrono::steady_clock::time_point& t0;
        ~GeRunTimer() {
            g_PortGfxRunUs += (unsigned long long) std::chrono::duration_cast<std::chrono::microseconds>(
                std::chrono::steady_clock::now() - t0).count();
        }
    } ge_run_timer{ ge_run_t0 };

    ++num_dls;
    {
        static int hwcal = -1;
        if (hwcal < 0) {
            hwcal = getenv("GE_HWCAL") != NULL;
        }
        ge_hw_fill_wanted = hwcal || portTickHwPaceWanted() != 0;
    }
    gfx_sp_reset();
    gfx_ge_sub_set(0, 0); /* a frame starts on the whole window (G_SUBSCREEN_EXT) */
    s_GeHudScale = 1.f;   /* ...and unscaled (G_HUDSCALE_EXT) */
    s_GeHudBracket = false;   /* a bracket never outlives its frame */
    s_GeRectFracPending = false;

    // puts("New frame");

    if (!gfx_wapi->start_frame()) {
        dropped_frame = true;
        return;
    }
    dropped_frame = false;

    if (s_PwRectTail.load(std::memory_order_acquire) != s_PwRectHead.load(std::memory_order_relaxed)) {
        std::lock_guard<std::mutex> lk(s_PwRectMtx); /* this frame's player rects */
        const unsigned head = s_PwRectHead.load(std::memory_order_relaxed);
        if (s_PwRectTail.load(std::memory_order_relaxed) != head) {
            s_PwRectCur = s_PwRectQ[head % PW_RECT_RING];
            s_PwRectHead.store(head + 1, std::memory_order_relaxed);
        }
    }

    gfx_rapi->update_framebuffer_parameters(0, gfx_real_window_width,   /* the REAL window: a pillarbox's logical one is narrower */
                                            gfx_current_window_dimensions.height, 1, false, true, true,
                                            !game_renders_to_framebuffer);
    gfx_rapi->start_frame();
    gfx_rapi->start_draw_to_framebuffer(game_renders_to_framebuffer ? game_framebuffer : 0,
                                        (float)gfx_current_dimensions.height / SCREEN_HEIGHT);
    gfx_shader_prewarm_step();
    ge_texchurn_report();
    /* clear DEPTH here too: gfx_dp_fill_rectangle swallows the game's own
     * z-buffer clear rects on the assumption the frame clear handled depth
     * - with color-only this left GL depth stale forever, killing the first
     * z-tested draw in menu context (the invisible cast/parade models). */
    gfx_rapi->clear_framebuffer(true, true);
    rdp.viewport_or_scissor_changed = true;
    rendering_state.viewport = {};
    ge_state_serial++;
    rendering_state.scissor = {};
    ge_state_serial++;
    gfx_dxlu_reset(); /* drop any deferred XLU leftovers from a dropped frame */
    roc_next_kind = 0;
#ifdef GE_XBOX
    ge_xbox_trace_dl = num_dls <= 2;
    ge_xbox_cmds = 0;
    if (ge_xbox_trace_dl) { portXboxTrace("dl: frame %u run begin (dl %p)", (unsigned)num_dls, (void*)commands); }
#endif
    gfx_run_dl(commands);
    gfx_ge_sub_set(0, 0); /* ...and ends on it, whatever the list left */
    if (!s_PwFrame) {
        s_GePresentAspect = gfx_current_dimensions.aspect_ratio;
    }
    roc_frame_stats((unsigned)num_dls);
#ifdef GE_XBOX
    if (ge_xbox_trace_dl) { portXboxTrace("dl: frame %u run end, %u commands", (unsigned)num_dls, ge_xbox_cmds); }
#endif
    gfx_flush();
    gfx_dxlu_draw(); /* frames with no 2D tail still need the sorted pass */
    gfxFramebuffer = 0;
    { /* GE HW pacing: the frame's RDP workload is complete - publish it */
        static unsigned hw_draws0;
        g_PortHwLoad.draws = g_PortGfxDraws - hw_draws0;
        hw_draws0 = g_PortGfxDraws;
        g_PortHwLoad.frame = num_dls;
        g_PortHwLoadLast = g_PortHwLoad;
        memset(&g_PortHwLoad, 0, sizeof(g_PortHwLoad));
    }

    {
        static int stats = -1;
        portEnvSet("GE_GFX_STATS", &stats);
        if (stats) {
            fprintf(stderr, "gfx: task %u tris sub=%u cliprej=%u culled=%u drawn=%u dbg=%u/%u/%u\n",
                    (unsigned)num_dls, ge_tris_submitted, ge_tris_cliprej, ge_tris_culled, ge_tris_drawn,
                    ge_dbg0, ge_dbg1, ge_dbg2);
        }
        ge_tris_submitted = ge_tris_cliprej = ge_tris_culled = ge_tris_drawn = 0;
        ge_dbg0 = ge_dbg1 = ge_dbg2 = 0;
    }

    gfx_ge_con2d_set(0, 0);   /* whatever the list left: the frame's own space */
    if (game_renders_to_framebuffer) {
        if (s_PwFrame) {
            gfx_present_player_windows();
        } else {
            gfx_present_game_fb();
        }
    }

    gfx_rapi->end_frame();
    gfx_wapi->swap_buffers_begin();
    { /* The upload path no longer asks glGetError per texture (gfx_opengl.cpp
       * upload_texture). Every ~2 s one check, right after the swap is queued (at the top of
       * a frame it waited a whole refresh, 8.3 ms measured; here the render
       * thread is about to wait for the next frame anyway): GL_OUT_OF_MEMORY means an
       * upload may have failed, so every texture re-imports; any other error
       * (a window move raises 0x502) is only logged. */
        static unsigned long long next_us;
        static unsigned logged;
        const unsigned long long now = portProfNow();
        static int poll_on = -1;
        if (poll_on < 0) {
            const char* e = getenv("GE_GLPOLL");
            poll_on = (e == NULL || atoi(e) != 0);
        }
        if (poll_on && gfx_rapi->poll_error != NULL && now >= next_us) {
            next_us = now + 2000000;
            const unsigned err = gfx_rapi->poll_error();
            if (err != 0 && logged < 16) {
                logged++;
                printf("ge: gfx: GL error 0x%04x in the last 2 s%s\n", err,
                       err == 0x0505 ? " (out of memory) - re-importing every texture" : "");
            }
            if (err == 0x0505) {
                gfx_texture_cache_clear();
            }
        }
    }
}

/* the framebuffer-rendered frame onto the window: at the frame's end, or early
 * for the console (G_CONSOLE2D_EXT) */
static void gfx_present_game_fb(void) {
    {
        gfx_rapi->start_draw_to_framebuffer(0, 1);
        gfx_rapi->clear_framebuffer(true, true);

        if (gfx_msaa_level > 1 && gfx_n64_aa && gfx_rapi->resolve_n64_aa != NULL) {
            /* N64 AA: the VI-style resolve reads the samples itself
             * and presents scaled (any size) - the whole MSAA branch below in one */
            gfx_rapi->resolve_n64_aa(0, game_framebuffer);
        } else if (gfx_msaa_level > 1) {
            bool different_size = gfx_current_dimensions.width != gfx_current_game_window_viewport.width ||
                                  gfx_current_dimensions.height != gfx_current_game_window_viewport.height;

            if (different_size) {
                gfx_rapi->resolve_msaa_color_buffer(game_framebuffer_msaa_resolved, game_framebuffer);
                gfxFramebuffer = (uintptr_t)gfx_rapi->get_framebuffer_texture_id(game_framebuffer_msaa_resolved);
                /* Low Res: nothing consumes gfxFramebuffer, so present by
                 * blitting the resolved image to the window, scaled (an MSAA
                 * source cannot scale directly, hence the same-size resolve
                 * first). The framebuffer is upright (invert_y false above), so
                 * no flip is needed here. */
                gfx_rapi->resolve_msaa_color_buffer(0, game_framebuffer_msaa_resolved);
            } else {
                gfx_rapi->resolve_msaa_color_buffer(0, game_framebuffer);
            }
        } else {
            gfxFramebuffer = (uintptr_t)gfx_rapi->get_framebuffer_texture_id(game_framebuffer);
            /* Low Res with msaa off (game_renders_to_framebuffer here means
             * different_size): scaled blit of the upright 240p frame */
            gfx_rapi->resolve_msaa_color_buffer(0, game_framebuffer);
        }
    }
}

/* sim thread (video.c), right before the frame is submitted */
extern "C" void gfx_player_view_rects_set(int count, const int32_t rects[4][4]) {
    GfxPlayerRects r;
    memset(&r, 0, sizeof(r));
    if (count < 0 || count > 4 || rects == NULL) {
        count = 0;
    }
    r.count = count;
    for (int i = 0; i < count; i++) {
        for (int j = 0; j < 4; j++) {
            r.r[i][j] = rects[i][j];
        }
    }
    std::lock_guard<std::mutex> lk(s_PwRectMtx);
    const unsigned tail = s_PwRectTail.load(std::memory_order_relaxed);
    if (tail - s_PwRectHead.load(std::memory_order_relaxed) >= PW_RECT_RING) {
        s_PwRectHead.store(tail - PW_RECT_RING + 1, std::memory_order_relaxed); /* never drawn: drop the oldest */
    }
    s_PwRectQ[tail % PW_RECT_RING] = r;
    s_PwRectTail.store(tail + 1, std::memory_order_release);
}

/* player i's part of the frame framebuffer, GL pixels bottom-up: its native
 * rect through the viewport map (gfx_adjust_viewport_or_scissor, both edges
 * rounded), the whole frame when cloning or when it has no rect */
static void gfx_pw_src_rect(int i, int32_t out[4]) {
    const int32_t fw = (int32_t) gfx_current_dimensions.width;
    const int32_t fh = (int32_t) gfx_current_dimensions.height;
    out[0] = 0; out[1] = 0; out[2] = fw; out[3] = fh;
    if (s_PwRectCur.count <= 0 || i >= s_PwRectCur.count) {
        return;
    }
    const int32_t* r = s_PwRectCur.r[i];
    if (r[2] <= 0 || r[3] <= 0 || SCREEN_WIDTH <= 0 || SCREEN_HEIGHT <= 0) {
        return;
    }
    int32_t x0 = (int32_t) std::lround((float) r[0] * RATIO_X);
    int32_t x1 = (int32_t) std::lround((float) (r[0] + r[2]) * RATIO_X);
    int32_t y0 = (int32_t) std::lround((float) (SCREEN_HEIGHT - (r[1] + r[3])) * RATIO_Y);
    int32_t y1 = (int32_t) std::lround((float) (SCREEN_HEIGHT - r[1]) * RATIO_Y);
    x0 = std::clamp(x0, 0, fw); x1 = std::clamp(x1, 0, fw);
    y0 = std::clamp(y0, 0, fh); y1 = std::clamp(y1, 0, fh);
    if (x1 <= x0 || y1 <= y0) {
        return;
    }
    out[0] = x0; out[1] = y0; out[2] = x1; out[3] = y1;
}

/* the frame onto the main window (player 1's rect) and each player window
 * (its rect, the whole frame when cloning): the MSAA frame is resolved once to
 * game_framebuffer_msaa_resolved, then one scaled blit per window. The window
 * manager makes each window current on the shared context with vsync off and
 * ends with the main window current again. */
static void gfx_present_player_windows(void) {
    int src = game_framebuffer;
    if (gfx_msaa_level > 1) {
        if (gfx_n64_aa && gfx_rapi->resolve_n64_aa != NULL) {
            gfx_rapi->resolve_n64_aa(game_framebuffer_msaa_resolved, game_framebuffer);
        } else {
            gfx_rapi->resolve_msaa_color_buffer(game_framebuffer_msaa_resolved, game_framebuffer);
        }
        src = game_framebuffer_msaa_resolved;
    }
    gfxFramebuffer = (uintptr_t)gfx_rapi->get_framebuffer_texture_id(src);

    /* the player windows first, the main window last: its back buffer is
     * drawn after the context's last change of drawable, right before its
     * swap (Mesa's software GLX drops it across SDL_GL_MakeCurrent) */
    const int n = (gfx_rapi->present_rect != NULL && gfx_wapi->player_present_begin != NULL)
                      ? gfx_wapi->player_present_begin() : 0;
    for (int i = 1; i < n && i < 4; i++) {
        uint32_t w = 0, h = 0;
        if (!gfx_wapi->player_present_window(i, &w, &h) || w == 0 || h == 0) {
            continue;
        }
        gfx_rapi->update_framebuffer_parameters(0, w, h, 1, false, true, true, false);
        gfx_rapi->start_draw_to_framebuffer(0, 1);
        gfx_rapi->clear_framebuffer(true, true);
        {
            int32_t s[4];
            int dx0 = 0, dx1 = (int) w;
            if (s_PwPillar) { /* a pillarboxed frame: the centred 4:3 of this window too */
                const uint32_t w43 = (uint32_t) std::lround((float) h * 4.0f / 3.0f) & ~1u;
                if (w43 >= 4 && w43 + 2 <= w) {
                    dx0 = (int) ((w - w43) / 2);
                    dx1 = dx0 + (int) w43;
                }
            }
            gfx_pw_src_rect(i, s);
            gfx_rapi->present_rect(src, s[0], s[1], s[2], s[3], dx0, 0, dx1, (int) h);
        }
        gfx_wapi->player_present_swap(i);
    }
    if (n > 0) {
        gfx_wapi->player_present_end();
        /* back to the main window's framebuffer 0 */
        gfx_rapi->update_framebuffer_parameters(0, gfx_real_window_width, gfx_current_window_dimensions.height, 1,
                                                false, true, true, !game_renders_to_framebuffer);
    }

    /* the main window, as a present does today: into the pillarbox rect if any */
    gfx_rapi->start_draw_to_framebuffer(0, 1);
    gfx_rapi->clear_framebuffer(true, true);
    if (gfx_rapi->present_rect != NULL) {
        int32_t s[4];
        const int dx0 = g_GfxPresentW > 0 ? g_GfxPresentX : 0;
        const int dx1 = g_GfxPresentW > 0 ? g_GfxPresentX + g_GfxPresentW : (int) gfx_real_window_width;
        gfx_pw_src_rect(0, s);
        gfx_rapi->present_rect(src, s[0], s[1], s[2], s[3], dx0, 0, dx1, (int) gfx_current_window_dimensions.height);
    }
}

static void gfx_ge_con2d_set(uint32_t w, uint32_t h) {
    if (w != 0 && h != 0 && !gfx_ge_con2d) {
        if (game_renders_to_framebuffer) {
            /* present the frame now and draw the console onto the window at
             * its own resolution; the frame-end present is then skipped */
            if (s_PwFrame) {
                gfx_present_player_windows();
            } else {
                gfx_present_game_fb();
            }
            game_renders_to_framebuffer = false;
            gfx_current_dimensions = gfx_current_window_dimensions;
            s_GePresentAspect = gfx_current_dimensions.aspect_ratio;
            gfx_rapi->start_draw_to_framebuffer(0, (float) gfx_current_dimensions.height / (float) h);
        }
        gfx_ge_con2d_saved_w = gfx_current_native_viewport.width;
        gfx_ge_con2d_saved_h = gfx_current_native_viewport.height;
        gfx_ge_con2d_saved_aspect = gfx_current_native_aspect;
        gfx_current_native_viewport.width = w;
        gfx_current_native_viewport.height = h;
        gfx_current_native_aspect = (float) w / (float) h;
        gfx_ge_con2d = true;
    } else if ((w == 0 || h == 0) && gfx_ge_con2d) {
        gfx_current_native_viewport.width = gfx_ge_con2d_saved_w;
        gfx_current_native_viewport.height = gfx_ge_con2d_saved_h;
        gfx_current_native_aspect = gfx_ge_con2d_saved_aspect;
        gfx_ge_con2d = false;
    }
}

extern "C" void gfx_end_frame(void) {
    if (!dropped_frame) {
        gfx_rapi->finish_render();
        gfx_wapi->swap_buffers_end();
    }
}

extern "C" void gfx_set_target_fps(int fps) {
    gfx_wapi->set_target_fps(fps);
}

/* interval: 0 off, 1 vsync, -1 adaptive (video.c videoSwapInterval) */
extern "C" void gfx_set_vsync(int interval) {
    if (interval > 1) {
        interval = 1;
    }
    if (gfx_async_mode) { /* SDL_GL_SetSwapInterval needs the context - latch for the render thread */
        gfx_async_pending_swapint.store(interval);
        return;
    }
    gfx_wapi->set_swap_interval(interval);
}

extern "C" void gfx_set_texture_filter(enum FilteringMode mode) {
    if (gfx_async_mode) { /* sim thread (watch rows / preset / console `set`): the texture cache,
                           * shader + combiner pools are the render thread's and the GL deletes
                           * need its context - latch for gfx_async_apply_pending, last value wins */
        gfx_async_pending_filter.store((int)mode);
        return;
    }
    gfx_set_texture_filter_now(mode);
}

extern "C" void gfx_set_aa(uint32_t msaa_level, uint32_t n64_aa) {
    if (gfx_async_mode) { /* sim thread (watch MSAA / Classic Mode rows, APPLY, console `set`): the
                           * render thread reads the pair at gfx_start_frame AND at the gfx_run tail -
                           * latch for gfx_async_apply_pending, last value wins */
        gfx_async_pending_aa.store((int)((msaa_level << 1) | (n64_aa ? 1u : 0u)));
        return;
    }
    gfx_msaa_level = gfx_msaa_user = msaa_level;
    gfx_n64_aa = gfx_n64_aa_user = n64_aa ? 1u : 0u;
}

extern "C" void gfx_set_line_mode(int32_t on) {
    gfx_line_mode_req.store(on ? 1 : 0);
}

static void gfx_set_texture_filter_now(enum FilteringMode mode) {
    gfx_texture_cache_clear();
    if (rendering_state.shader_program) {
        gfx_rapi->unload_shader(rendering_state.shader_program);
        rendering_state.shader_program = nullptr;
        ge_state_serial++;
    }
    gfx_rapi->clear_shaders();
    color_combiner_pool.clear();
    prev_combiner = color_combiner_pool.end();
    ge_comb_pool_gen++;
    ge_prewarm_next = 0; /* the listed programs compile again under the new filter */
    gfx_rapi->set_texture_filter(mode);
}

extern "C" int gfx_create_framebuffer(uint32_t width, uint32_t height, int upscale, int autoresize) {
    int fb = gfx_rapi->create_framebuffer();
    gfx_resize_framebuffer(fb, width, height, upscale, autoresize);
    return fb;
}

extern "C" void gfx_resize_framebuffer(int fb, uint32_t width, uint32_t height, int upscale, int autoresize) {
    uint32_t orig_width, orig_height;

    if (width && height) {
        // user-specified size
        orig_width = width;
        orig_height = height;
        if (upscale) {
            gfx_adjust_width_height_for_scale(width, height);
        }
        gfx_rapi->update_framebuffer_parameters(fb, width, height, 1, true, true, true, true);
    } else {
        // same size as main fb
        orig_width = width = gfx_current_dimensions.width;
        orig_height = height = gfx_current_dimensions.height;
        upscale = false;
        autoresize = true;
        gfx_rapi->update_framebuffer_parameters(fb, width, height, 1, true, true, true, true);
    }

    framebuffers[fb] = { orig_width, orig_height, width, height, (bool)upscale, (bool)autoresize };
}

extern "C" void gfx_set_framebuffer(int fb, float noise_scale) {
    gfx_rapi->start_draw_to_framebuffer(fb, noise_scale);
    gfx_rapi->clear_framebuffer(true, true);
    active_fb = framebuffers.find(fb);
}

extern "C" void gfx_copy_framebuffer(int fb_dst, int fb_src, int left, int top, int use_back) {
    const bool is_main_fb = (fb_src == 0);

    if (is_main_fb) {
        if (left > 0 && top > 0) {
            // upscale the position
            left = left * gfx_current_dimensions.width / gfx_current_native_viewport.width;
            top = top * gfx_current_dimensions.height / gfx_current_native_viewport.height;
            // flip Y
            top = gfx_current_dimensions.height - top - 1;
        }
        if (use_back && gfx_msaa_level > 1) {
            // read from the framebuffer we've been rendering to
            fb_src = game_framebuffer;
        }
    }

    gfx_rapi->copy_framebuffer(fb_dst, fb_src, left, top, is_main_fb, (bool)use_back);
}

extern "C" void gfx_reset_framebuffer(void) {
    gfx_rapi->start_draw_to_framebuffer(0, (float)gfx_current_dimensions.height / SCREEN_HEIGHT);
    active_fb = framebuffers.end();
}
