#ifndef GFX_SDLGPU_H
#define GFX_SDLGPU_H

/* The SDL_GPU rendering backend (gfx_sdlgpu.cpp, [display] renderer=gpu) and
 * the hooks it shares with the window manager (gfx_sdl3.cpp). Framebuffer 0 is
 * an offscreen image per window (0 = main, 1..3 = player windows) that the
 * window manager's swap presents to that window's swapchain. All of it runs on
 * the render thread except gfx_sdl_gpu_* setup, which runs in gfx_sdl_init. */

#include <stdbool.h>
#include "gfx_rendering_api.h"

struct SDL_Window;
struct SDL_GPUDevice;

#ifdef __cplusplus
extern "C" {
#endif

extern struct GfxRenderingAPI gfx_sdlgpu_api;

/* window manager side (gfx_sdl3.cpp) */
struct SDL_GPUDevice* gfx_sdl_gpu_device(void); /* NULL = GL (renderer=gl, or the GPU fell back) */
float gfx_sdl_gpu_paper_white(void);            /* [display] hdr_paper_white, nits */

/* backend side (gfx_sdlgpu.cpp), called by the window manager */
enum { GPU_PRESENT_SDR = 0, GPU_PRESENT_HDR10 = 1, GPU_PRESENT_SCRGB = 2 };
void gfx_sdlgpu_set_window(int idx);   /* framebuffer 0 = window idx's image from now on */
/* acquire window idx's swapchain image and copy its framebuffer-0 image there
 * (HDR modes encode on the way); wait = block for the image (main window) */
void gfx_sdlgpu_present_window(int idx, struct SDL_Window* win, int present_mode, bool wait);
/* submit what is recorded; GE_SHOT files are written once it has run */
void gfx_sdlgpu_submit(void);
/* GE_SHOT: window idx's framebuffer-0 image to the BMP `name` at the next submit */
void gfx_sdlgpu_shot(int idx, const char* name);
const char* gfx_sdlgpu_driver_name(void); /* "vulkan", "metal", ... */

#ifdef __cplusplus
}
#endif

#endif
