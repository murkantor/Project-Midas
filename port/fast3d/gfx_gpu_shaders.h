#ifndef GFX_GPU_SHADERS_H
#define GFX_GPU_SHADERS_H

/* SDL_GPU shaders for the fast3d GPU backend (gfx_sdlgpu.cpp): the colour
 * combiner, the retained-geometry twin and the full-screen passes, written as
 * Vulkan GLSL 450 by the same generator as gfx_opengl.cpp (gfx_cc_glsl.h),
 * compiled to SPIR-V with shaderc at runtime (memory + Data/shadercache disk
 * cache) and converted to MSL with spirv-cross for Metal.
 *
 * Conventions every shader here follows:
 * - Resource sets per SDL_CreateGPUShader: vertex uniforms set 1, fragment
 *   samplers set 2, fragment uniforms set 3, binding = SDL slot. MSL output
 *   maps (set, binding n) to [[buffer(n)]] / [[texture(n)]] / [[sampler(n)]].
 * - Entry point: GpuShaderBlobs.entrypoint ("main" for SPIR-V, "main0" MSL).
 * - Clip space in: the GL convention (y up, z in -1..1 of w), exactly the
 *   float stream gfx_pc builds for GL; the vertex shaders remap z to SDL_GPU's
 *   0..1 themselves, so the backend reports z_is_from_0_to_1 = false. Depth
 *   clamp is the pipeline's job (enable_depth_clip = false), there is no
 *   z *= 0.3 fallback.
 * - Vertex inputs: location i = attribute i of GpuVertexLayout, all FLOATn,
 *   one interleaved buffer in slot 0.
 * - A fragment shader with fs_samplers = 2 declares uTex0 at slot 0 and uTex1
 *   at slot 1: bind both slots (a dummy texture where a tile is unused).
 * - Uniform blocks are std140 and match the structs below byte for byte. */

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

#include <SDL3/SDL_gpu.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Blobs stay owned by this module (valid until gfx_gpu_shaders_shutdown). */
struct GpuShaderBlobs {
    const void *vs, *fs;
    size_t vs_len, fs_len;
    SDL_GPUShaderFormat fmt;      /* SPIRV or MSL (both stages) */
    uint32_t vs_uniform_buffers, fs_uniform_buffers, fs_samplers;
    const char* entrypoint;       /* for both stages */
};

/* The interleaved float vertex a shader consumes. */
#define GPU_MAX_VERTEX_ATTRIBS 18
struct GpuVertexLayout {
    uint32_t num_floats;          /* stride in floats */
    uint32_t num_attribs;         /* locations 0..num_attribs-1 */
    uint8_t attrib_sizes[GPU_MAX_VERTEX_ATTRIBS];   /* floats per attribute (1..4) */
    uint8_t attrib_offsets[GPU_MAX_VERTEX_ATTRIBS]; /* floats from the vertex start */
};

/* ---- std140 uniform blocks ------------------------------------------------ */

/* Combiner fragment shader, fragment slot 0 (set 3 binding 0): 16 bytes, or 32
 * in the shaders built with SHADER_OPT_GE_XLU_CUT (the only ones that declare
 * xlu_cut; the others read the first 16 bytes of the same push).
 * The same fragment shader serves the retained twin. */
struct GpuCombinerFsUniforms {
    int32_t frame_count;          /* GL: frame_count */
    float noise_scale;            /* GL: noise_scale */
    int32_t three_point_filter0;  /* GL: three_point_filter0 (0/1, read only in three-point mode) */
    int32_t three_point_filter1;
    float xlu_cut[2];             /* GL: xlu_cut - the alpha window lo <= a < hi (set_xlu_pass) */
    float pad_[2];
};

/* Retained twin vertex shader (docs/port/gpu-retained-cache.md), two vertex
 * uniform slots so the per-limb matrices are pushed only when they change. */
#define GPU_RET_MAX_SLOTS 16
/* vertex slot 0 (set 1 binding 0), 1024 bytes: matrix slots 1..15 as 4 rows
 * each (row-vector convention, as gfx_pc); slot 0's rows are unused, the
 * draw's mvp lives in GpuRetainedDrawUniforms. */
struct GpuRetainedMatUniforms {
    float rows[GPU_RET_MAX_SLOTS * 4][4];
};
/* vertex slot 1 (set 1 binding 1), 304 bytes: everything retained_draw passes. */
struct GpuRetainedDrawUniforms {
    float mvp[4][4];              /* matrix slot 0: retained_draw's mvp rows */
    float fixup[4];               /* (x scale, x offset, z scale, z offset) in NDC */
    float fogp[4];                /* (mul/255, ofs/255, 0.001, flat alpha), as GL uFogP */
    float fogsel[4];              /* (gpu fog, flat alpha, vertex alpha, 0) weights */
    float fog_rgb[4];             /* rgb + pad */
    float decal[4];               /* (b*k, k, 4k, 0), zeros = no pull */
    float light[5][4];            /* ambient, l0 dir, l0 col, l1 dir, l1 col (the 20 lights floats) */
    float prim[4];                /* prim_env[0..3] */
    float env[4];                 /* prim_env[4..7] */
    int32_t input_kind[8];        /* per combiner input (gfx_rendering_api.h retained_build), as two ivec4 */
    int32_t shade_slot;           /* combiner input the lighting replaces, -1 = unlit */
    float lod;                    /* prim_env[8], prim lod fraction */
    float pad[2];
};

/* Every full-screen pass, fragment slot 0 (set 3 binding 0), 64 bytes.
 * Members a pass does not use are ignored. */
struct GpuPassUniforms {
    float uv_rect[4];             /* BLIT / HDR_*: source uv (u0, v0, u1, v1) mapped over the viewport */
    int32_t size[2];              /* VI_BLEND: source size in pixels (GL uSize) */
    float strength;               /* VI_BLEND: GL uStrength (0 = copy) */
    float gain;                   /* VI_LINEMODE: GL uGain */
    float size_f[2];              /* COMPOSITE: GL uSizeF */
    float scale;                  /* COMPOSITE: GL uScale */
    float freq;                   /* COMPOSITE: GL uFreq */
    float frame;                  /* COMPOSITE: GL uFrame */
    float paper_white;            /* HDR_*: nits of SDR white (80..500) */
    float pad[2];
};

/* ---- full-screen passes ----------------------------------------------------
 * One triangle from gl_VertexIndex (draw 3 vertices, no vertex buffer, no
 * vertex uniforms); one sampler at fragment slot 0; GpuPassUniforms at
 * fragment uniform slot 0. vUv runs 0..1 over the viewport with v = 0 at the
 * TOP (SDL_GPU texture rows), so a BLIT with uv_rect (0,0,1,1) copies upright;
 * pass (0,1,1,0) to flip. */
enum GpuPass {
    GPU_PASS_BLIT,          /* textured copy of uv_rect (copy_framebuffer, present_rect, player windows) */
    GPU_PASS_VI_COVERAGE,   /* N64 AA pass 1 from the RESOLVED texture: rgb, coverage 1 (SDL_GPU cannot sample MSAA) */
    GPU_PASS_VI_BLEND,      /* N64 AA pass 2: mix(pixel, 3x3 mean, (1 - coverage) * strength) */
    GPU_PASS_VI_LINEMODE,   /* Line Mode cheat: white x coverage */
    GPU_PASS_COMPOSITE,     /* NTSC composite encode/decode (Classic Mode) */
    GPU_PASS_HDR_PQ,        /* sRGB SDR -> BT.2020 PQ at paper_white (HDR10_ST2084 swapchain) */
    GPU_PASS_HDR_SCRGB,     /* sRGB SDR -> linear scRGB at paper_white / 80 (HDR_EXTENDED_LINEAR swapchain) */
    GPU_PASS_COUNT
};

/* The formats this build can produce: SPIRV, plus MSL when spirv-cross is in.
 * Pass the device's SDL_GetGPUShaderFormats() & this to the getters. */
SDL_GPUShaderFormat gfx_gpu_shaders_formats(void);

/* Three-point filtering is baked into the combiner fragment shader as on GL:
 * set it before the getters; after a change, drop the pipelines built from
 * the old blobs (GL clears its program pool the same way). */
void gfx_gpu_shaders_set_three_point(bool on);

/* The combiner program for (id0, id1). want = acceptable formats; SPIRV is
 * preferred when both are allowed. false (and a log line) on failure. */
bool gfx_gpu_shaders_get(uint64_t id0, uint32_t id1, SDL_GPUShaderFormat want, struct GpuShaderBlobs* out);
/* Its vertex layout (the float stream gfx_pc emits for that shader). */
void gfx_gpu_shaders_layout(uint64_t id0, uint32_t id1, struct GpuVertexLayout* out);

/* The retained twin: vs = the retained vertex shader (2 vertex uniform
 * slots), fs = the combiner fragment shader above. false when the combiner
 * cannot be retained (sky per-pixel divide, as on GL) or on failure. */
bool gfx_gpu_shaders_get_retained(uint64_t id0, uint32_t id1, SDL_GPUShaderFormat want, struct GpuShaderBlobs* out);
/* Retained vertex: aRetPos (x y z + matrix slot), aRetNrm (xyz + pad), then
 * the combiner's attributes after its position (stride = combiner + 4). */
void gfx_gpu_shaders_layout_retained(uint64_t id0, uint32_t id1, struct GpuVertexLayout* out);

/* A full-screen pass. */
bool gfx_gpu_shaders_get_pass(enum GpuPass pass, SDL_GPUShaderFormat want, struct GpuShaderBlobs* out);

/* Drop every cached blob (the disk cache stays). */
void gfx_gpu_shaders_shutdown(void);

/* Stages compiled by shaderc and loaded from Data/shadercache so far. */
void gfx_gpu_shaders_stats(unsigned* compiled, unsigned* disk_hits);

/* GLSL 450 sources (for the check tool and diagnostics). stage 0 = vertex,
 * 1 = fragment. Returns false if the shader does not exist. */
bool gfx_gpu_shaders_source(uint64_t id0, uint32_t id1, bool retained, int stage, char* buf, size_t buf_size);
bool gfx_gpu_shaders_pass_source(enum GpuPass pass, int stage, char* buf, size_t buf_size);

#ifdef __cplusplus
}
#endif

#endif
