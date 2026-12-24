# SDL_GPU renderer (`[display] renderer=gpu`)

Status 2026-10-30: a second fast3d rendering backend, `port/fast3d/gfx_sdlgpu.cpp`,
beside the OpenGL one. GL stays the default. The shader side (the combiner
generator in Vulkan GLSL 450, shaderc, spirv-cross, the disk cache and
`scripts/port/gpu_shader_check.sh`) is described in `gfx_gpu_shaders.h` and
`gfx_cc_glsl.h`; this page is the backend, the window manager and the build.

## Using it

| midas.ini `[display]` | default | meaning |
|---|---|---|
| `renderer` | `gl` | `gpu` = SDL_GPU (Vulkan on Linux and Windows, Metal on macOS). Read at boot. |
| `hdr` | `0` | `1` = an HDR swapchain when the window's display and driver offer one. Boot only. |
| `hdr_paper_white` | `200` | nits of SDR white in HDR mode, 80..500, applies at once. |

`GE_RENDERER=gl|gpu` overrides the ini for A/B runs. The log says what ran:
`ge: video: renderer: gpu (vulkan)` or `ge: video: renderer: gl`, and on a
fallback the reason, e.g. `SDL: renderer=gpu: no SDL_GPU device (...), falling
back to GL`. `GE_GPU_DEBUG=1` creates the device in SDL_GPU debug mode
(validation layers when installed). `SDL_GPU_DRIVER=vulkan|metal` is SDL's own
driver hint.

## Fallback

`gfx_sdl_init` (`gfx_sdl3.cpp gpu_open_main`) creates the SDL_GPU device first,
then the window without `SDL_WINDOW_OPENGL`, then claims it. Any failure
(no Vulkan ICD, no shader format this build can produce, a window the device
cannot claim) destroys what was made, logs one line and continues down the GL
path. `video.c` already handed `gfx_init` the GPU function table; its `init`
sees no device and copies `gfx_opengl_api` into that table (gfx_pc keeps a
pointer to it), so the rest of the session is plain GL. A build without
`GE_GPU` logs that `renderer=gpu` is unavailable and runs GL.

## Frame and threads

All SDL_GPU recording happens on the thread that runs `gfx_run`: the render
thread when `render_thread` is on (`gfx_sdl_gl_make_current` /
`release_current` are no-ops with SDL_GPU, which has no per-thread context).
Window creation and `SDL_ClaimWindowForGPUDevice` / `SDL_ReleaseWindowFromGPUDevice`
stay on the main thread, as SDL requires. SDL documents swapchain acquisition
as "the thread that created the window"; the Vulkan backend does not depend
on it, and the render thread acquires (risk noted for Metal, untested).

- Framebuffer 0 is an offscreen RGBA8 image per window (main + player
  windows 2..4) with depth/stencil. The window manager's swap acquires that
  window's swapchain image (`SDL_WaitAndAcquireGPUSwapchainTexture` for the
  main window, the non-blocking acquire for player windows), copies the
  image in with `SDL_BlitGPUTexture`, or draws the HDR encode pass, and
  submits.
- Draws record into one command buffer per frame. Texture uploads, mip chains
  and the frame's vertex/index data go to a second command buffer submitted
  just before it, so an upload in the middle of a frame needs no render pass
  break (uploads cycle the texture: draws recorded earlier keep the old
  image, as on GL).
- Vertex and index data use a ring of three slots of GPU buffers (4 MB chunks,
  more chunks when a frame needs them), each slot guarded by the fences of
  the frame that used it.
- Pipelines are cached by (program, retained, blend, depth test/write/compare,
  depth bias, decal stencil pass, colour mask, cull, depth target, sample
  count). Samplers by (filters, mips, wrap, anisotropy). Sampler state lives
  on the texture object, as `glTexParameter` does on GL.
- Player windows: `player_present_end` submits before the window list lock is
  released, so the main thread can release a window from the device safely.
- `GE_SHOT` downloads the window's framebuffer-0 image (the SDR picture, before
  any HDR encode) and writes the same `shot_NNNNN[_pN].bmp` files after the
  submit's fence.
- `gfx_pc`'s periodic `glGetError` poll is switched off (`GE_GLPOLL=0`) when
  the GPU renderer runs: there is no GL to ask.

## Where it has to differ from GL

- **Orientation.** SDL_GPU clip space is y-up like GL's, but images keep row 0
  at the top. `get_clip_parameters` never asks gfx_pc to flip, so the
  framebuffers GL renders flipped (`invert_y`, the ones the game samples as
  textures) get exactly GL's rows, and the upright ones (the frame, the
  windows) are stored mirrored. Viewports, scissors and every GL-coordinate
  blit (`copy_framebuffer`, `present_rect`, the resolves) convert through
  `fb_mirrored`. A side effect: retained draws are allowed into `invert_y`
  framebuffers, which GL refused.
- **MSAA.** SDL_GPU cannot sample a multisample image, so N64 AA's pass 1
  starts from the resolved frame with coverage 1; the VI blend then has no edge
  weights and N64 AA looks like plain MSAA plus the soft present. Line Mode
  (white by coverage) draws white. Resolves are an empty render pass with
  `RESOLVE_AND_STORE`.
- **No border or mirror-clamp address modes.** `GE_TX_BORDER` (grown font
  glyphs) clamps to edge; mirror-clamp is mirrored repeat, GL's own fallback.
- **No front-and-back cull:** a retained draw culling both is skipped (it would
  draw nothing anyway).
- Depth clamp is `enable_depth_clip = false`; the shaders map GL's -1..1 z to
  0..1 themselves.

## HDR

`hdr=1` asks each claimed window for `SDL_GPU_SWAPCHAINCOMPOSITION_HDR10_ST2084`,
then `HDR_EXTENDED_LINEAR` (`SDL_WindowSupportsGPUSwapchainComposition`). The
game is SDR content: the present pass linearises the sRGB image, scales white
to `hdr_paper_white` nits and encodes PQ in BT.2020 (HDR10) or scales to scRGB
(1.0 = 80 nits). There is no tone mapping. Unsupported: one log line
(`SDL: hdr=1 but this display/driver offers no HDR swapchain, staying SDR`).
In SDL 3.2.24's Vulkan backend the two compositions map to
`VK_FORMAT_A2B10G10R10_UNORM_PACK32` + `VK_COLOR_SPACE_HDR10_ST2084_EXT` and
`VK_FORMAT_R16G16B16A16_SFLOAT` + `VK_COLOR_SPACE_EXTENDED_SRGB_LINEAR_EXT`,
and "supported" means the surface lists that format/colour-space pair. Only the
skip path is tested here (Xvfb + lavapipe have no HDR surface).

## Build

CMake option `GE_GPU`, default ON when shaderc (`libshaderc-dev`) and
spirv-cross (`libspirv-cross-c-shared-dev`) are found for a 64-bit Linux build.
Both link statically (`libshaderc_combined.a` plus Debian's separate
glslang / SPIRV-Tools archives, `glslang-dev` and `spirv-tools`; the
`libspirv-cross-*.a` set); the game needs only `libvulkan.so.1` at run time,
which SDL loads itself. The SDL3 build needs `SDL_VULKAN` and `SDL_GPU` (on by
default; the CI and Dockerfile builds say so explicitly).

- **i386** (`GE_32BIT=ON`): OFF, as there are no i386 shaderc / spirv-cross
  packages on the CI image. Force it with i386 builds of both.
- **Windows (MinGW)**: ON when `scripts/port/build_gpu_mingw.sh` has built
  shaderc (with glslang, SPIRV-Tools and SPIRV-Headers from shaderc's
  `utils/git-sync-deps`) and spirv-cross as static libraries with the game's
  own MinGW toolchain, into `third_party/gpu-mingw/<triple>` (or
  `-DGE_GPU_MINGW_ROOT`). The script pins both tags; the CI caches its output
  by the script's hash. A build folder configured before the libraries existed
  has `GE_GPU=OFF` cached: reconfigure it with `-DGE_GPU=ON`. The game needs
  only `vulkan-1.dll` at run time, which the GPU driver installs and SDL loads
  itself. The device asks for SPIR-V or MSL only, so Windows picks Vulkan,
  never D3D12 (no DXIL path).
- **macOS**: MSL through spirv-cross at run time (`GE_GPU_MSL`).

## Verification (2026-10-30, Linux, Xvfb, lavapipe Vulkan 1.4)

Test-box note: Ubuntu's Mesa ships `VK_LAYER_MESA_overlay` and
`VK_LAYER_INTEL_nullhw` manifests that the loader treats as implicit and that
crash `vkCreateDevice` on lavapipe; the runs set
`VK_LOADER_LAYERS_DISABLE=VK_LAYER_MESA_overlay,VK_LAYER_INTEL_nullhw`.

- Dam 900 frames, intro 400 frames, 4-window Temple 900 frames, renderer=gpu:
  exit 0, frame limit reached, `renderer: gpu (vulkan)`, shots written.
- The same recipes on GL from the same binary, `GE_FIXEDTICK=1`: the intro's
  logo frames are pixel-identical; a standing Dam view differs by a mean of
  5.9-7.3 per channel, the same as two GL runs of the recipe differ from each
  other (7.2-7.3, the camera's idle sway lands on a different frame); MSAA 4x
  + N64 AA 1.9-3.0; room cache on (retained draws) 5.9-9.1.
- render_thread=1, room_cache=2, msaa=4 + n64_aa=1, hdr=1 (skipped cleanly),
  and `VK_ICD_FILENAMES` pointing nowhere (falls back to GL, runs) all run.
