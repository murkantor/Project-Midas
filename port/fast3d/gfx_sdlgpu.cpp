/* fast3d rendering backend on SDL_GPU (Vulkan / Metal), [display] renderer=gpu.
 *
 * The same GfxRenderingAPI as gfx_opengl.cpp, drawing the same pictures from
 * the same vertex stream: the shaders come from gfx_gpu_shaders.cpp (the GL
 * combiner generator emitting Vulkan GLSL 450, compiled to SPIR-V / MSL).
 * See docs/port/sdl-gpu-renderer.md for the design; the notes here say where
 * this backend has to differ from GL and why.
 *
 * Orientation: SDL_GPU's clip space is y-up like GL's, but its images store
 * row 0 at the TOP. get_clip_parameters never asks gfx_pc to flip, so a
 * framebuffer GL would render flipped (invert_y, the ones the game samples
 * as textures) ends up with exactly GL's rows, and an upright one (the frame,
 * the windows) is stored mirrored relative to GL. Viewports, scissors and the
 * GL-coordinate blits convert through fb_mirrored().
 *
 * Command buffers: draws record into `cmd`; texture uploads, mip chains and
 * the frame's vertex data go to `up_cmd`, submitted right before `cmd`, so a
 * texture uploaded mid-frame needs no render pass break. Vertex and index
 * data use a three-slot ring of GPU buffers guarded by the frames' fences. */
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <deque>
#include <map>
#include <set>
#include <tuple>
#include <unordered_map>
#include <vector>

#include <SDL3/SDL.h>

#ifndef _LANGUAGE_C
#define _LANGUAGE_C
#endif
#include <PR/gbi.h>

#include "gfx_cc.h"
#include "gfx_rendering_api.h"
#include "gfx_pc.h"
#include "gfx_backend_common.h"
#include "gfx_opengl.h"
#include "gfx_gpu_shaders.h"
#include "gfx_sdlgpu.h"

extern "C" unsigned long long portProfNow(void);
extern "C" void portHitchNote(int cat, unsigned long long us);
extern "C" int ge_sky_tri_active; /* gfx_pc: inside an RDP-triangle (sky/water) draw */
static float gfx_ge_dec_b = 0.0f, gfx_ge_dec_d = 0.0f; /* the decal pull's projection terms (set_decal_params) */
extern int g_GfxPresentX, g_GfxPresentW; /* gfx_opengl.cpp: the pillarbox rect of a present */
extern "C" uint32_t gfx_line_mode;
extern "C" uint32_t gfx_composite;
extern "C" uint32_t gfx_vi_blend;

/* ---- state ---------------------------------------------------------------- */

struct ShaderProgram {
    uint64_t id0;
    uint32_t id1;
    SDL_GPUShader* vs = nullptr;
    SDL_GPUShader* fs = nullptr;
    GpuVertexLayout layout = {};
    uint32_t fs_samplers = 0, fs_uniforms = 0;
    uint8_t num_inputs = 0;
    bool used_textures[2] = { false, false };
    int ret_state = 0; /* retained twin: 0 not built, 1 ok, -1 refused */
    SDL_GPUShader* ret_vs = nullptr;
    GpuVertexLayout ret_layout = {};
};

/* sampler state lives on the texture object, as GL's glTexParameter does */
typedef uint32_t SampKey;
static SampKey samp_pack(bool min_lin, bool mag_lin, bool mips, int au, int av, int aniso) {
    return (min_lin ? 1u : 0u) | (mag_lin ? 2u : 0u) | (mips ? 4u : 0u) | ((uint32_t) au << 3) | ((uint32_t) av << 5) |
           ((uint32_t) aniso << 7);
}
static const SampKey SAMP_DEFAULT = (1u | 2u); /* linear, repeat, no mips */
static const SampKey SAMP_CLAMP_LINEAR = (1u | 2u | (2u << 3) | (2u << 5));

struct GpuTex {
    bool used = false;
    SDL_GPUTexture* tex = nullptr;
    uint32_t w = 0, h = 0, levels = 1;
    bool has_mips = false;
    SampKey samp = SAMP_DEFAULT;
};

struct Fb {
    uint32_t w = 0, h = 0, msaa = 1;
    bool has_depth = false, invert_y = false;
    SDL_GPUTexture* color = nullptr;      /* single-sampled: sampled, blitted, the MSAA resolve target */
    SDL_GPUTexture* msaa_color = nullptr; /* msaa > 1: the render target */
    SDL_GPUTexture* depth = nullptr;
    bool pend_c = false, pend_d = false;  /* a clear waiting for the next pass */
    SampKey samp = SAMP_DEFAULT;
};

/* a GPU buffer and its own transfer buffer: draws write straight into the
 * mapped transfer buffer, the submit copies the frame's new bytes across */
struct RingChunk {
    SDL_GPUBuffer* buf = nullptr;
    SDL_GPUTransferBuffer* tb = nullptr;
    uint8_t* map = nullptr; /* tb, while mapped */
    uint32_t cap = 0;
    uint32_t used = 0;
    uint32_t uploaded = 0;
    bool cycle = true;      /* first map of a frame: SDL hands over an idle copy of tb */
};
struct RingSlot {
    std::vector<RingChunk> chunk[2]; /* 0 vertex, 1 index */
    std::vector<SDL_GPUFence*> fences;
};
#define RING_SLOTS 3
#define RING_CHUNK (4u << 20)

struct Shot {
    SDL_GPUTransferBuffer* tb;
    uint32_t w, h;
    char name[1200];   /* a full path: the screenshot bind writes under Data/Screenshots */
};

static SDL_GPUDevice* dev;
static SDL_GPUShaderFormat shader_fmt;
static SDL_GPUTextureFormat depth_fmt = SDL_GPU_TEXTUREFORMAT_INVALID;
static const SDL_GPUTextureFormat color_fmt = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
static SDL_GPUCommandBuffer* cmd;
static unsigned cmd_serial;
static SDL_GPURenderPass* rpass;
static Fb* rpass_fb;
static SDL_GPUCommandBuffer* up_cmd;
static SDL_GPUCopyPass* up_copy;

struct PrgKeyHash {
    size_t operator()(const std::pair<uint64_t, uint32_t>& k) const {
        uint64_t h = (k.first ^ ((uint64_t) k.second << 32 | k.second)) * 0x9E3779B97F4A7C15ull;
        return (size_t) (h ^ (h >> 31));
    }
};
/* node-based: a ShaderProgram's address never moves (gfx_pc keeps them) */
static std::unordered_map<std::pair<uint64_t, uint32_t>, ShaderProgram, PrgKeyHash> prg_pool;
static ShaderProgram* cur_prg;
static std::vector<GpuTex> textures(1);
static std::vector<uint32_t> free_tex_ids;
static std::deque<Fb> fbs(1); /* [0] unused: framebuffer 0 is win_fb[cur_win]; a deque keeps rpass_fb valid */
static Fb win_fb[4];
static int cur_win;
static int cur_fb;
static RingSlot ring[RING_SLOTS];
static int ring_cur;
static std::vector<Shot> shots;
#define SAMP_KEYS 4096u /* samp_pack's 12 bits: a table, not a map */
static SDL_GPUSampler* samplers[SAMP_KEYS];
static SDL_GPUTexture* dummy_tex;

/* GE_GPU_STATS=1: what the backend asked of SDL_GPU, per frame (300-frame means) */
struct GpuStats {
    unsigned long long passes, pipe_binds, draws, merged, fs_push, fs_skip, vs_push, vs_skip, tex_binds, vb_binds,
        tb_made, copy_passes, mips, pipes_made, pipe_us, uploads, upload_bytes, ring_bytes;
};
static GpuStats gst;
static int gst_on = -1;
/* retained-geometry counters for the roomcache's stats line (gfx_sdlgpu_retained_stats) */
static unsigned ret_dbg_draws, ret_dbg_tris;

static uint32_t frame_count;
static float noise_scale_cur;
static FilteringMode filter_mode = FILTER_LINEAR;
struct Bound { bool fb; uint32_t id; };
static Bound bound[2];
static bool tex_linear[2];
static int last_tile;

/* the GL state gfx_pc sets through the API */
static int vp[4], sc[4];
static float depth_near = 0.0f, depth_far = 0.9999995f;
static bool dm_test, dm_update, dm_compare, dm_prim;
static uint16_t dm_zmode;
static bool use_alpha_cur, modulate_cur;
static bool st_dirty = true;

static Fb& fbref(int id) {
    return id == 0 ? win_fb[cur_win] : fbs[id];
}
/* stored with row 0 at the picture's top, where GL has its bottom (file comment) */
static bool fb_mirrored(const Fb& fb) {
    return !fb.invert_y;
}

static SDL_GPUSampleCount sample_enum(uint32_t n) {
    return n >= 8 ? SDL_GPU_SAMPLECOUNT_8 : n >= 4 ? SDL_GPU_SAMPLECOUNT_4 : n >= 2 ? SDL_GPU_SAMPLECOUNT_2
                                                                                    : SDL_GPU_SAMPLECOUNT_1;
}

/* ---- command buffers and passes ------------------------------------------- */

static SDL_GPUCommandBuffer* get_cmd(void) {
    if (cmd == nullptr) {
        cmd = SDL_AcquireGPUCommandBuffer(dev);
        cmd_serial++;
        if (cmd == nullptr) {
            static bool logged;
            if (!logged) {
                logged = true;
                sysLogPrintf(LOG_ERROR, "GPU: cannot acquire a command buffer: %s", SDL_GetError());
            }
        }
    }
    return cmd;
}

static SDL_GPUGraphicsPipeline* bound_pipe; /* the pass's; a new pass binds again */

/* GE_GPUOPT_OFF=<bits> turns single optimisations off for A/B runs:
 * 1 draw merging, 2 uniform dedup, 4 one vertex binding per ring chunk,
 * 8 the texture staging ring */
static unsigned gpu_opt_off_bits = ~0u;
static bool gpu_opt(unsigned bit) {
    if (gpu_opt_off_bits == ~0u) {
        const char* e = getenv("GE_GPUOPT_OFF");
        gpu_opt_off_bits = e != nullptr ? (unsigned) strtoul(e, nullptr, 0) : 0u;
    }
    return (gpu_opt_off_bits & bit) == 0;
}
enum { OPT_MERGE = 1, OPT_UNIDEDUP = 2, OPT_VBFIRST = 4, OPT_TEXSTAGE = 8 };

/* What the pass has bound, so a draw that changes nothing records nothing. A
 * draw whose state matches the last one and whose vertices follow it in the
 * ring extends it (pend) instead of starting a new draw call; the call is
 * recorded once anything else is about to be. SDL keeps bindings across
 * pipeline binds in a pass and forgets them at its end (begin_pass). */
static struct {
    bool on;
    SDL_GPUBuffer* buf;
    uint32_t first, count;
} pend;
static SDL_GPUTextureSamplerBinding bound_ts[2];
static uint32_t bound_ts_n; /* 0 = unknown: bind again */
static SDL_GPUBuffer* bound_vb;
static uint32_t bound_vb_off;
static SDL_GPUBuffer* bound_ib;
static int bound_stencil_ref = -1;

static void flush_pending(void) {
    if (pend.on) {
        pend.on = false;
        SDL_DrawGPUPrimitives(rpass, pend.count, 1, pend.first, 0);
        gst.draws++;
    }
}

/* textures may have been cycled, released or replaced under the same pointer */
static void bind_cache_reset(void) {
    bound_ts_n = 0;
}

static void end_pass(void) {
    if (rpass != nullptr) {
        flush_pending();
        SDL_EndGPURenderPass(rpass);
        rpass = nullptr;
        rpass_fb = nullptr;
        bound_pipe = nullptr;
    }
}

static SDL_GPUCopyPass* get_up_copy(void) {
    if (up_cmd == nullptr) {
        up_cmd = SDL_AcquireGPUCommandBuffer(dev);
        if (up_cmd == nullptr) {
            return nullptr;
        }
    }
    if (up_copy == nullptr) {
        up_copy = SDL_BeginGPUCopyPass(up_cmd);
        gst.copy_passes++;
    }
    return up_copy;
}

static void gen_mips(SDL_GPUTexture* tex) {
    if (get_up_copy() == nullptr) {
        return;
    }
    SDL_EndGPUCopyPass(up_copy); /* mip chains are blits: outside the copy pass */
    up_copy = nullptr;
    SDL_GenerateMipmapsForGPUTexture(up_cmd, tex);
    gst.mips++;
}

static void begin_pass(Fb& fb) {
    end_pass();
    if (fb.color == nullptr || get_cmd() == nullptr) {
        return;
    }
    SDL_GPUColorTargetInfo ct = {};
    ct.texture = fb.msaa > 1 ? fb.msaa_color : fb.color;
    ct.clear_color = { 0.0f, 0.0f, 0.0f, 1.0f };
    ct.load_op = fb.pend_c ? SDL_GPU_LOADOP_CLEAR : SDL_GPU_LOADOP_LOAD;
    ct.store_op = SDL_GPU_STOREOP_STORE;
    SDL_GPUDepthStencilTargetInfo dt = {};
    if (fb.depth != nullptr) {
        dt.texture = fb.depth;
        dt.clear_depth = 1.0f;
        dt.load_op = fb.pend_d ? SDL_GPU_LOADOP_CLEAR : SDL_GPU_LOADOP_LOAD;
        dt.store_op = SDL_GPU_STOREOP_STORE;
        dt.stencil_load_op = dt.load_op;
        dt.stencil_store_op = SDL_GPU_STOREOP_STORE;
        dt.clear_stencil = 0;
    }
    fb.pend_c = fb.pend_d = false;
    rpass = SDL_BeginGPURenderPass(cmd, &ct, 1, fb.depth != nullptr ? &dt : nullptr);
    rpass_fb = rpass != nullptr ? &fb : nullptr;
    st_dirty = true;
    gst.passes++;
    bind_cache_reset();
    bound_vb = bound_ib = nullptr;
    bound_stencil_ref = -1;
}

static bool ensure_pass(void) {
    Fb& fb = fbref(cur_fb);
    if (rpass != nullptr && rpass_fb == &fb) {
        return true;
    }
    begin_pass(fb);
    return rpass != nullptr;
}

/* a pending clear must land before the image is read or blitted into */
static void flush_clear(Fb& fb) {
    if ((fb.pend_c || fb.pend_d) && fb.color != nullptr) {
        begin_pass(fb);
        end_pass();
    }
}

/* ---- resources ------------------------------------------------------------ */

static SDL_GPUTexture* tex_create(SDL_GPUTextureFormat fmt, SDL_GPUTextureUsageFlags usage, uint32_t w, uint32_t h,
                                  uint32_t levels, uint32_t samples) {
    SDL_GPUTextureCreateInfo ci = {};
    ci.type = SDL_GPU_TEXTURETYPE_2D;
    ci.format = fmt;
    ci.usage = usage;
    ci.width = w;
    ci.height = h;
    ci.layer_count_or_depth = 1;
    ci.num_levels = levels;
    ci.sample_count = sample_enum(samples);
    SDL_GPUTexture* t = SDL_CreateGPUTexture(dev, &ci);
    if (t == nullptr) {
        sysLogPrintf(LOG_ERROR, "GPU: texture %ux%u (format %d, %u samples) failed: %s", w, h, (int) fmt, samples,
                     SDL_GetError());
    }
    return t;
}

static SDL_GPUSampler* get_sampler(SampKey k) {
    k &= SAMP_KEYS - 1u; /* samp_pack never sets more */
    if (samplers[k] != nullptr) {
        return samplers[k];
    }
    static const SDL_GPUSamplerAddressMode am[3] = { SDL_GPU_SAMPLERADDRESSMODE_REPEAT,
                                                     SDL_GPU_SAMPLERADDRESSMODE_MIRRORED_REPEAT,
                                                     SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE };
    SDL_GPUSamplerCreateInfo ci = {};
    ci.min_filter = (k & 1u) ? SDL_GPU_FILTER_LINEAR : SDL_GPU_FILTER_NEAREST;
    ci.mag_filter = (k & 2u) ? SDL_GPU_FILTER_LINEAR : SDL_GPU_FILTER_NEAREST;
    ci.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_LINEAR;
    ci.address_mode_u = am[(k >> 3) & 3u];
    ci.address_mode_v = am[(k >> 5) & 3u];
    ci.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_REPEAT;
    ci.min_lod = 0.0f;
    ci.max_lod = (k & 4u) ? 1000.0f : 0.0f;
    const uint32_t aniso = (k >> 7) & 31u;
    ci.enable_anisotropy = aniso > 1;
    ci.max_anisotropy = aniso > 1 ? (float) aniso : 1.0f;
    SDL_GPUSampler* s = SDL_CreateGPUSampler(dev, &ci);
    samplers[k] = s;
    return s;
}

/* ---- the vertex / index ring ----------------------------------------------- */

static void ring_begin_frame(void) {
    ring_cur = (ring_cur + 1) % RING_SLOTS;
    RingSlot& s = ring[ring_cur];
    if (!s.fences.empty()) {
        SDL_WaitForGPUFences(dev, true, s.fences.data(), (Uint32) s.fences.size());
        for (SDL_GPUFence* f : s.fences) {
            SDL_ReleaseGPUFence(dev, f);
        }
        s.fences.clear();
    }
    for (int k = 0; k < 2; k++) {
        for (RingChunk& c : s.chunk[k]) {
            if (c.map != nullptr) { /* a frame that never reached a submit */
                SDL_UnmapGPUTransferBuffer(dev, c.tb);
                c.map = nullptr;
            }
            c.used = c.uploaded = 0;
            c.cycle = true;
        }
    }
}

static SDL_GPUTransferBuffer* tb_make(uint32_t bytes) {
    SDL_GPUTransferBufferCreateInfo ti = {};
    ti.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
    ti.size = bytes;
    SDL_GPUTransferBuffer* tb = SDL_CreateGPUTransferBuffer(dev, &ti);
    gst.tb_made++;
    return tb;
}

/* room for `bytes` in this frame's ring at a multiple of `align` (a vertex
 * stride keeps offset / stride whole: the draw's first vertex): the buffer and
 * offset to bind, and where to write the data (uploaded at the next submit) */
static uint8_t* ring_alloc(int kind, uint32_t bytes, uint32_t align, SDL_GPUBuffer** buf, uint32_t* offset) {
    RingSlot& s = ring[ring_cur];
    gst.ring_bytes += bytes;
    for (RingChunk& c : s.chunk[kind]) {
        const uint32_t at = (c.used + align - 1u) / align * align;
        if (at + bytes <= c.cap) {
            if (c.map == nullptr) {
                c.map = (uint8_t*) SDL_MapGPUTransferBuffer(dev, c.tb, c.cycle);
                c.cycle = false;
                if (c.map == nullptr) {
                    return nullptr;
                }
            }
            c.used = at + bytes;
            *buf = c.buf;
            *offset = at;
            return c.map + at;
        }
    }
    RingChunk c;
    c.cap = std::max<uint32_t>(RING_CHUNK, (bytes + 0xFFFFu) & ~0xFFFFu);
    SDL_GPUBufferCreateInfo ci = {};
    ci.usage = kind == 0 ? SDL_GPU_BUFFERUSAGE_VERTEX : SDL_GPU_BUFFERUSAGE_INDEX;
    ci.size = c.cap;
    c.buf = SDL_CreateGPUBuffer(dev, &ci);
    c.tb = c.buf != nullptr ? tb_make(c.cap) : nullptr;
    c.map = c.tb != nullptr ? (uint8_t*) SDL_MapGPUTransferBuffer(dev, c.tb, false) : nullptr;
    if (c.map == nullptr) {
        sysLogPrintf(LOG_ERROR, "GPU: ring buffer of %u bytes failed: %s", c.cap, SDL_GetError());
        if (c.tb) SDL_ReleaseGPUTransferBuffer(dev, c.tb);
        if (c.buf) SDL_ReleaseGPUBuffer(dev, c.buf);
        return nullptr;
    }
    c.cycle = false;
    c.used = bytes;
    s.chunk[kind].push_back(c);
    *buf = c.buf;
    *offset = 0;
    return c.map;
}

/* Uploads that are not ring data (textures, retained buffers) share one
 * transfer buffer, filled front to back; when it is full, or after a submit,
 * the next map cycles it (SDL hands over a copy no queued copy reads). */
static struct {
    SDL_GPUTransferBuffer* tb;
    uint32_t cap, used;
    bool cycle;
} stg;
#define STAGE_MIN (4u << 20)

/* `src` into transfer memory: *tb at *off; *oneoff = release *tb after use */
static bool stage_put(const void* src, uint32_t bytes, SDL_GPUTransferBuffer** tb, uint32_t* off, bool* oneoff) {
    *oneoff = false;
    if (!gpu_opt(OPT_TEXSTAGE)) { /* A/B: a transfer buffer per upload, as before */
        *tb = tb_make(bytes);
        *off = 0;
        *oneoff = true;
        void* p = *tb != nullptr ? SDL_MapGPUTransferBuffer(dev, *tb, false) : nullptr;
        if (p == nullptr) {
            if (*tb) SDL_ReleaseGPUTransferBuffer(dev, *tb);
            return false;
        }
        memcpy(p, src, bytes);
        SDL_UnmapGPUTransferBuffer(dev, *tb);
        return true;
    }
    uint32_t at = (stg.used + 15u) & ~15u;
    if (stg.tb == nullptr || bytes > stg.cap) {
        uint32_t cap = std::max<uint32_t>(STAGE_MIN, stg.cap);
        while (cap < bytes) {
            cap *= 2;
        }
        if (stg.tb != nullptr) {
            SDL_ReleaseGPUTransferBuffer(dev, stg.tb); /* SDL frees it once its copies have run */
        }
        stg.tb = tb_make(cap);
        stg.cap = stg.tb != nullptr ? cap : 0;
        stg.cycle = false;
        at = 0;
    } else if (at + bytes > stg.cap) {
        stg.cycle = true;
        at = 0;
    }
    if (stg.tb == nullptr) {
        return false;
    }
    uint8_t* p = (uint8_t*) SDL_MapGPUTransferBuffer(dev, stg.tb, stg.cycle && at == 0);
    if (p == nullptr) {
        return false;
    }
    stg.cycle = false;
    memcpy(p + at, src, bytes);
    SDL_UnmapGPUTransferBuffer(dev, stg.tb);
    stg.used = at + bytes;
    *tb = stg.tb;
    *off = at;
    return true;
}

static void upload_buffer(SDL_GPUBuffer* dst, uint32_t dst_off, const void* src, uint32_t bytes) {
    SDL_GPUTransferBuffer* tb;
    uint32_t off;
    bool oneoff;
    if (bytes == 0 || get_up_copy() == nullptr || !stage_put(src, bytes, &tb, &off, &oneoff)) {
        return;
    }
    SDL_GPUTransferBufferLocation from = { tb, off };
    SDL_GPUBufferRegion to = { dst, dst_off, bytes };
    SDL_UploadToGPUBuffer(up_copy, &from, &to, false);
    gst.uploads++;
    gst.upload_bytes += bytes;
    if (oneoff) {
        SDL_ReleaseGPUTransferBuffer(dev, tb);
    }
}

static void ring_flush(void) {
    RingSlot& s = ring[ring_cur];
    for (int k = 0; k < 2; k++) {
        for (RingChunk& c : s.chunk[k]) {
            if (c.map != nullptr) {
                SDL_UnmapGPUTransferBuffer(dev, c.tb);
                c.map = nullptr;
            }
            if (c.used > c.uploaded && get_up_copy() != nullptr) {
                SDL_GPUTransferBufferLocation from = { c.tb, c.uploaded };
                SDL_GPUBufferRegion to = { c.buf, c.uploaded, c.used - c.uploaded };
                SDL_UploadToGPUBuffer(up_copy, &from, &to, false);
                c.uploaded = c.used;
            }
        }
    }
}

/* ---- GE_SHOT -------------------------------------------------------------- */

static void shots_write(void) {
    for (Shot& s : shots) {
        const uint8_t* px = (const uint8_t*) SDL_MapGPUTransferBuffer(dev, s.tb, false);
        if (px != nullptr) {
            const size_t stride = (size_t) s.w * 3;
            const size_t padded = (stride + 3) & ~(size_t) 3;
            uint8_t* row = (uint8_t*) SDL_calloc(1, padded);
            FILE* f = fopen(s.name, "wb");
            if (f != nullptr && row != nullptr) {
                const uint32_t imgsize = (uint32_t) (padded * s.h);
                const uint32_t fsize = 54 + imgsize;
                const int32_t w = (int32_t) s.w, h = (int32_t) s.h;
                uint8_t hdr[54] = { 'B', 'M' };
                memcpy(hdr + 2, &fsize, 4);
                const uint32_t off = 54; memcpy(hdr + 10, &off, 4);
                const uint32_t bisz = 40; memcpy(hdr + 14, &bisz, 4);
                memcpy(hdr + 18, &w, 4);
                memcpy(hdr + 22, &h, 4); /* bottom-up, as the GL shots */
                const uint16_t planes = 1; memcpy(hdr + 26, &planes, 2);
                const uint16_t bpp = 24; memcpy(hdr + 28, &bpp, 2);
                memcpy(hdr + 34, &imgsize, 4);
                fwrite(hdr, 1, 54, f);
                for (int32_t y = h - 1; y >= 0; y--) { /* the image's rows run top-down */
                    const uint8_t* src = px + (size_t) y * s.w * 4;
                    for (uint32_t x = 0; x < s.w; x++) {
                        row[x * 3 + 0] = src[x * 4 + 2];
                        row[x * 3 + 1] = src[x * 4 + 1];
                        row[x * 3 + 2] = src[x * 4 + 0];
                    }
                    fwrite(row, 1, padded, f);
                }
                fprintf(stderr, "gfx: wrote %s (%ux%u)\n", s.name, s.w, s.h);
            }
            if (f != nullptr) {
                fclose(f);
            }
            SDL_free(row);
            SDL_UnmapGPUTransferBuffer(dev, s.tb);
        }
        SDL_ReleaseGPUTransferBuffer(dev, s.tb);
    }
    shots.clear();
}

extern "C" void gfx_sdlgpu_shot(int idx, const char* name) {
    if (dev == nullptr || idx < 0 || idx > 3) {
        return;
    }
    Fb& fb = win_fb[idx];
    if (fb.color == nullptr) {
        return;
    }
    flush_clear(fb);
    end_pass();
    if (get_cmd() == nullptr) {
        return;
    }
    SDL_GPUTransferBufferCreateInfo ti = {};
    ti.usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD;
    ti.size = fb.w * fb.h * 4;
    Shot s;
    s.tb = SDL_CreateGPUTransferBuffer(dev, &ti);
    if (s.tb == nullptr) {
        return;
    }
    s.w = fb.w;
    s.h = fb.h;
    SDL_strlcpy(s.name, name, sizeof(s.name));
    SDL_GPUCopyPass* cp = SDL_BeginGPUCopyPass(cmd);
    SDL_GPUTextureRegion from = {};
    from.texture = fb.color;
    from.w = fb.w;
    from.h = fb.h;
    from.d = 1;
    SDL_GPUTextureTransferInfo to = { s.tb, 0, 0, 0 };
    SDL_DownloadFromGPUTexture(cp, &from, &to);
    SDL_EndGPUCopyPass(cp);
    shots.push_back(s);
}

extern "C" void gfx_sdlgpu_submit(void) {
    if (dev == nullptr) {
        return;
    }
    end_pass();
    ring_flush();
    if (up_cmd != nullptr) {
        if (up_copy != nullptr) {
            SDL_EndGPUCopyPass(up_copy);
            up_copy = nullptr;
        }
        SDL_SubmitGPUCommandBuffer(up_cmd);
        up_cmd = nullptr;
    }
    stg.used = 0; /* what is staged is queued: the next upload cycles the buffer */
    stg.cycle = true;
    if (cmd != nullptr) {
        SDL_GPUFence* f = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
        cmd = nullptr;
        if (f != nullptr) {
            ring[ring_cur].fences.push_back(f);
            if (!shots.empty()) {
                SDL_WaitForGPUFences(dev, true, &f, 1);
            }
        } else if (!shots.empty()) {
            SDL_WaitForGPUIdle(dev);
        }
    }
    if (!shots.empty()) {
        shots_write();
    }
}

/* ---- shaders and pipelines ------------------------------------------------- */

static SDL_GPUShader* shader_make(const void* code, size_t len, SDL_GPUShaderFormat fmt, const char* entry,
                                  SDL_GPUShaderStage stage, uint32_t samplers_n, uint32_t uniforms_n) {
    SDL_GPUShaderCreateInfo ci = {};
    ci.code_size = len;
    ci.code = (const Uint8*) code;
    ci.entrypoint = entry != nullptr ? entry : "main";
    ci.format = fmt;
    ci.stage = stage;
    ci.num_samplers = samplers_n;
    ci.num_uniform_buffers = uniforms_n;
    SDL_GPUShader* s = SDL_CreateGPUShader(dev, &ci);
    if (s == nullptr) {
        sysLogPrintf(LOG_ERROR, "GPU: shader creation failed: %s", SDL_GetError());
    }
    return s;
}

/* pipeline state, packed (see pipe_key) */
enum { BLEND_NONE, BLEND_ALPHA, BLEND_MOD };
enum { BIAS_NONE, BIAS_XLU, BIAS_DEC, BIAS_XRAY };   /* XRAY: G_XRAY_EXT (GE_XRAYBIAS) */
enum { STENCIL_NONE, STENCIL_MARK, STENCIL_EQUAL, STENCIL_ZERO };
struct PipeState {
    int blend = BLEND_NONE;
    bool depth_test = false, depth_write = false;
    SDL_GPUCompareOp cmp = SDL_GPU_COMPAREOP_ALWAYS;
    int bias = BIAS_NONE;
    int stencil = STENCIL_NONE;
    bool color_off = false;
    bool stamp = false; /* GE solid-core XLU, the STAMP pass: its own depth bias (set_xlu_pass 1) */
    SDL_GPUCullMode cull = SDL_GPU_CULLMODE_NONE;
    bool front_ccw = true;
};
/* what a pipeline needs of the framebuffer it draws to */
struct PipeTarget {
    bool depth;
    SDL_GPUSampleCount samples;
};
static PipeTarget pipe_target(const Fb& fb) {
    return { fb.depth != nullptr, sample_enum(fb.msaa) };
}
static uint64_t pipe_key(const PipeState& p, PipeTarget t) {
    return (uint64_t) p.blend | ((uint64_t) p.depth_test << 2) | ((uint64_t) p.depth_write << 3) |
           ((uint64_t) p.cmp << 4) | ((uint64_t) p.bias << 8) | ((uint64_t) p.stencil << 10) |
           ((uint64_t) p.color_off << 12) | ((uint64_t) p.cull << 13) | ((uint64_t) p.front_ccw << 15) |
           ((uint64_t) color_fmt << 16) | ((uint64_t) (t.depth ? 1 : 0) << 24) | ((uint64_t) p.stamp << 25) |
           ((uint64_t) t.samples << 32);
}
/* pipe_key back to its parts (the prewarm list stores keys) */
static void pipe_key_decode(uint64_t k, PipeState* p, PipeTarget* t) {
    p->blend = (int) (k & 3u);
    p->depth_test = (k >> 2) & 1u;
    p->depth_write = (k >> 3) & 1u;
    p->cmp = (SDL_GPUCompareOp) ((k >> 4) & 15u);
    p->bias = (int) ((k >> 8) & 3u);
    p->stencil = (int) ((k >> 10) & 3u);
    p->color_off = (k >> 12) & 1u;
    p->cull = (SDL_GPUCullMode) ((k >> 13) & 3u);
    p->front_ccw = (k >> 15) & 1u;
    p->stamp = (k >> 25) & 1u;
    t->depth = (k >> 24) & 1u;
    t->samples = (SDL_GPUSampleCount) ((k >> 32) & 15u);
}
/* (program, pipe_key | retained << 63) -> pipeline; most draws ask for the
 * pipeline the draw before them used, so that one is checked first */
struct PipeId {
    ShaderProgram* p;
    uint64_t key;
    bool operator==(const PipeId& o) const { return p == o.p && key == o.key; }
};
struct PipeIdHash {
    size_t operator()(const PipeId& k) const {
        uint64_t h = ((uint64_t) (uintptr_t) k.p ^ (k.key * 0xC2B2AE3D27D4EB4Full)) * 0x9E3779B97F4A7C15ull;
        return (size_t) (h ^ (h >> 29));
    }
};
static std::unordered_map<PipeId, SDL_GPUGraphicsPipeline*, PipeIdHash> pipes;
static PipeId pipe_last_id;
static SDL_GPUGraphicsPipeline* pipe_last;

/* GE enhancement depth bias (gfx_opengl.cpp ge_read_zbias): GE_XLU_ZBIAS /
 * GE_DEC_ZBIAS = factor,units */
static float xlu_bias_f = 0.0f, xlu_bias_u = 0.0f;
static float dec_bias_f = -4.0f, dec_bias_u = -8.0f;
static float xray_bias_f = 0.0f, xray_bias_u = 0.0f;
static float stamp_bias_f = 1.0f, stamp_bias_u = 4.0f; /* GE_XLU_STAMP_ZBIAS (gfx_opengl_set_depth_mode) */
static void read_zbias(void) {
    static bool done;
    if (done) return;
    done = true;
    const char* e = getenv("GE_XLU_ZBIAS");
    if (e) sscanf(e, "%f,%f", &xlu_bias_f, &xlu_bias_u);
    e = getenv("GE_DEC_ZBIAS");
    if (e) sscanf(e, "%f,%f", &dec_bias_f, &dec_bias_u);
    e = getenv("GE_XRAYBIAS");
    if (e) sscanf(e, "%f,%f", &xray_bias_f, &xray_bias_u);
    e = getenv("GE_XLU_STAMP_ZBIAS");
    if (e) sscanf(e, "%f,%f", &stamp_bias_f, &stamp_bias_u);
}

static void pipe_list_add(const ShaderProgram* p, uint64_t key);

static SDL_GPUGraphicsPipeline* get_pipe(ShaderProgram* p, bool retained, const PipeState& st, PipeTarget tg) {
    const PipeId id = { p, pipe_key(st, tg) | ((uint64_t) retained << 63) };
    if (pipe_last != nullptr && id == pipe_last_id) {
        return pipe_last;
    }
    auto it = pipes.find(id);
    if (it != pipes.end()) {
        pipe_last_id = id;
        pipe_last = it->second;
        return it->second;
    }
    const unsigned long long t0 = portProfNow();
    const GpuVertexLayout& L = retained ? p->ret_layout : p->layout;
    SDL_GPUVertexBufferDescription vbd = {};
    vbd.slot = 0;
    vbd.pitch = L.num_floats * 4;
    vbd.input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX;
    SDL_GPUVertexAttribute attrs[GPU_MAX_VERTEX_ATTRIBS];
    static const SDL_GPUVertexElementFormat vf[5] = { SDL_GPU_VERTEXELEMENTFORMAT_FLOAT,
                                                      SDL_GPU_VERTEXELEMENTFORMAT_FLOAT,
                                                      SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2,
                                                      SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3,
                                                      SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4 };
    for (uint32_t i = 0; i < L.num_attribs; i++) {
        attrs[i].location = i;
        attrs[i].buffer_slot = 0;
        attrs[i].format = vf[std::min<uint32_t>(L.attrib_sizes[i], 4u)];
        attrs[i].offset = (Uint32) L.attrib_offsets[i] * 4u;
    }
    SDL_GPUGraphicsPipelineCreateInfo ci = {};
    ci.vertex_shader = retained ? p->ret_vs : p->vs;
    ci.fragment_shader = p->fs;
    ci.vertex_input_state.vertex_buffer_descriptions = &vbd;
    ci.vertex_input_state.num_vertex_buffers = 1;
    ci.vertex_input_state.vertex_attributes = attrs;
    ci.vertex_input_state.num_vertex_attributes = L.num_attribs;
    ci.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
    ci.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
    ci.rasterizer_state.cull_mode = st.cull;
    ci.rasterizer_state.front_face = st.front_ccw ? SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE : SDL_GPU_FRONTFACE_CLOCKWISE;
    if (st.stamp) {
        ci.rasterizer_state.enable_depth_bias = true;
        ci.rasterizer_state.depth_bias_slope_factor = stamp_bias_f;
        ci.rasterizer_state.depth_bias_constant_factor = stamp_bias_u;
    } else if (st.bias != BIAS_NONE) {
        ci.rasterizer_state.enable_depth_bias = true;
        ci.rasterizer_state.depth_bias_slope_factor = st.bias == BIAS_DEC ? dec_bias_f : st.bias == BIAS_XRAY ? xray_bias_f : xlu_bias_f;
        ci.rasterizer_state.depth_bias_constant_factor = st.bias == BIAS_DEC ? dec_bias_u : st.bias == BIAS_XRAY ? xray_bias_u : xlu_bias_u;
    }
    ci.rasterizer_state.enable_depth_clip = false; /* GL_DEPTH_CLAMP: far geometry clamps, never clips */
    ci.multisample_state.sample_count = tg.samples;
    if (tg.depth) {
        ci.depth_stencil_state.enable_depth_test = st.depth_test;
        ci.depth_stencil_state.enable_depth_write = st.depth_test && st.depth_write;
        ci.depth_stencil_state.compare_op = st.cmp;
        if (st.stencil != STENCIL_NONE) {
            SDL_GPUStencilOpState so = {};
            so.compare_op = st.stencil == STENCIL_EQUAL ? SDL_GPU_COMPAREOP_EQUAL : SDL_GPU_COMPAREOP_ALWAYS;
            so.fail_op = st.stencil == STENCIL_ZERO ? SDL_GPU_STENCILOP_ZERO : SDL_GPU_STENCILOP_KEEP;
            so.depth_fail_op = so.fail_op;
            so.pass_op = st.stencil == STENCIL_MARK ? SDL_GPU_STENCILOP_REPLACE
                         : st.stencil == STENCIL_ZERO ? SDL_GPU_STENCILOP_ZERO : SDL_GPU_STENCILOP_KEEP;
            ci.depth_stencil_state.enable_stencil_test = true;
            ci.depth_stencil_state.front_stencil_state = so;
            ci.depth_stencil_state.back_stencil_state = so;
            ci.depth_stencil_state.compare_mask = 0xFF;
            ci.depth_stencil_state.write_mask = 0xFF;
        }
    }
    SDL_GPUColorTargetDescription ctd = {};
    ctd.format = color_fmt;
    if (st.blend != BLEND_NONE) {
        ctd.blend_state.enable_blend = true;
        ctd.blend_state.color_blend_op = SDL_GPU_BLENDOP_ADD;
        ctd.blend_state.alpha_blend_op = SDL_GPU_BLENDOP_ADD;
        if (st.blend == BLEND_MOD) { /* glBlendFunc(GL_DST_COLOR, GL_ZERO) */
            ctd.blend_state.src_color_blendfactor = SDL_GPU_BLENDFACTOR_DST_COLOR;
            ctd.blend_state.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ZERO;
            ctd.blend_state.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_DST_ALPHA;
            ctd.blend_state.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ZERO;
        } else {
            ctd.blend_state.src_color_blendfactor = SDL_GPU_BLENDFACTOR_SRC_ALPHA;
            ctd.blend_state.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
            ctd.blend_state.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_SRC_ALPHA;
            ctd.blend_state.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
        }
    }
    if (st.color_off) {
        ctd.blend_state.enable_color_write_mask = true;
        ctd.blend_state.color_write_mask = 0;
    }
    ci.target_info.color_target_descriptions = &ctd;
    ci.target_info.num_color_targets = 1;
    ci.target_info.has_depth_stencil_target = tg.depth;
    ci.target_info.depth_stencil_format = tg.depth ? depth_fmt : SDL_GPU_TEXTUREFORMAT_INVALID;
    SDL_GPUGraphicsPipeline* pipe = SDL_CreateGPUGraphicsPipeline(dev, &ci);
    if (pipe == nullptr) {
        sysLogPrintf(LOG_ERROR, "GPU: pipeline for shader %llx/%x failed: %s", (unsigned long long) p->id0, p->id1,
                     SDL_GetError());
    }
    pipes[id] = pipe;
    if (pipe != nullptr) {
        pipe_list_add(p, id.key);
    }
    gst.pipes_made++;
    gst.pipe_us += portProfNow() - t0;
    return pipe;
}

/* Pipeline prewarm. A pipeline costs as much to make as its shaders (lavapipe
 * measured ~2.4 ms each), and SDL_GPU makes it at the first draw that needs
 * it. Every pipeline made is appended to Data/gpupipes.txt as
 * "<id0> <id1> <key>"; from the next run on, the pipelines listed for a
 * program are made as soon as the program is, which for the programs in
 * Data/shaders.txt is gfx_pc's paced shader prewarm, ahead of their first
 * draw. GE_SHADERPREWARM=0 turns both off. */
extern "C" const char* portRootPath(const char* name); /* main.c */
static bool ret_program(ShaderProgram* p);
static int pl_on = -1;
static std::unordered_map<std::pair<uint64_t, uint32_t>, std::vector<uint64_t>, PrgKeyHash> pl_todo;
static std::set<std::tuple<uint64_t, uint32_t, uint64_t>> pl_known;

static void pipe_list_load(void) {
    if (pl_on >= 0) {
        return;
    }
    const char* e = getenv("GE_SHADERPREWARM");
    pl_on = (e == nullptr || atoi(e) != 0) ? 1 : 0;
    FILE* f = pl_on ? fopen(portRootPath("Data/gpupipes.txt"), "r") : nullptr;
    if (f == nullptr) {
        return;
    }
    unsigned long long a, k;
    unsigned b;
    unsigned n = 0;
    while (fscanf(f, "%llx %x %llx", &a, &b, &k) == 3) {
        if (pl_known.insert(std::make_tuple((uint64_t) a, (uint32_t) b, (uint64_t) k)).second) {
            pl_todo[std::make_pair((uint64_t) a, (uint32_t) b)].push_back(k);
            n++;
        }
    }
    fclose(f);
    sysLogPrintf(LOG_NOTE, "GPU: %u pipelines listed in gpupipes.txt, made along with their shaders", n);
}

static void pipe_list_add(const ShaderProgram* p, uint64_t key) {
    pipe_list_load();
    if (pl_on != 1 || !pl_known.insert(std::make_tuple(p->id0, p->id1, key)).second) {
        return;
    }
    pl_todo[std::make_pair(p->id0, p->id1)].push_back(key); /* for a rebuild after gpu_clear_shaders */
    FILE* f = fopen(portRootPath("Data/gpupipes.txt"), "a");
    if (f != nullptr) {
        fprintf(f, "%016llx %08x %016llx\n", (unsigned long long) p->id0, p->id1, (unsigned long long) key);
        fclose(f);
    }
}

static void pipe_prewarm(ShaderProgram* p) {
    pipe_list_load();
    if (pl_on != 1 || p->vs == nullptr || p->fs == nullptr) {
        return;
    }
    auto it = pl_todo.find(std::make_pair(p->id0, p->id1));
    if (it == pl_todo.end()) {
        return;
    }
    read_zbias();
    const std::vector<uint64_t> keys = it->second; /* get_pipe may append to the list */
    for (uint64_t key : keys) {
        PipeState st;
        PipeTarget tg;
        pipe_key_decode(key, &st, &tg);
        const bool ret = (key >> 63) != 0;
        if ((pipe_key(st, tg) | ((uint64_t) ret << 63)) != key || (ret && !ret_program(p))) {
            continue; /* not a key this build makes (another version's list) */
        }
        get_pipe(p, ret, st, tg);
    }
    /* kept: a filter change rebuilds every program (gpu_clear_shaders) */
}

static void release_pipes(void) {
    end_pass(); /* a pending draw still uses its pipeline */
    for (auto& kv : pipes) {
        if (kv.second != nullptr) {
            SDL_ReleaseGPUGraphicsPipeline(dev, kv.second);
        }
    }
    pipes.clear();
    pipe_last = nullptr;
    bound_pipe = nullptr;
}

/* ---- GfxRenderingAPI: shaders ---------------------------------------------- */

static const char* gpu_get_name(void) {
    return "SDL_GPU";
}

static int gpu_get_max_texture_size(void) {
    return 8192; /* SDL_GPU's guaranteed minimum on every backend */
}

static struct GfxClipParameters gpu_get_clip_parameters(void) {
    return { false, false }; /* file comment: orientation */
}

static void gpu_unload_shader(struct ShaderProgram* old_prg) {
    (void) old_prg;
}

static void gpu_load_shader(struct ShaderProgram* new_prg) {
    cur_prg = new_prg;
}

static struct ShaderProgram* gpu_create_and_load_new_shader(uint64_t id0, uint32_t id1) {
    const unsigned long long t0 = portProfNow();
    ShaderProgram& p = prg_pool[std::make_pair(id0, id1)];
    p.id0 = id0;
    p.id1 = id1;
    struct CCFeatures cc = {};
    gfx_cc_get_features(id0, id1, &cc);
    p.num_inputs = (uint8_t) cc.num_inputs;
    p.used_textures[0] = cc.used_textures[0];
    p.used_textures[1] = cc.used_textures[1];
    gfx_gpu_shaders_layout(id0, id1, &p.layout);
    GpuShaderBlobs b = {};
    if (gfx_gpu_shaders_get(id0, id1, shader_fmt, &b)) {
        p.vs = shader_make(b.vs, b.vs_len, b.fmt, b.entrypoint, SDL_GPU_SHADERSTAGE_VERTEX, 0, b.vs_uniform_buffers);
        p.fs = shader_make(b.fs, b.fs_len, b.fmt, b.entrypoint, SDL_GPU_SHADERSTAGE_FRAGMENT, b.fs_samplers,
                           b.fs_uniform_buffers);
        p.fs_samplers = b.fs_samplers;
        p.fs_uniforms = b.fs_uniform_buffers;
    }
    if (p.vs == nullptr || p.fs == nullptr) {
        sysLogPrintf(LOG_ERROR, "GPU: shader %llx/%x unavailable, its draws are skipped", (unsigned long long) id0, id1);
    }
    pipe_prewarm(&p);
    cur_prg = &p;
    portHitchNote(3 /* shaders */, portProfNow() - t0);
    return &p;
}

static struct ShaderProgram* gpu_lookup_shader(uint64_t id0, uint32_t id1) {
    auto it = prg_pool.find(std::make_pair(id0, id1));
    return it == prg_pool.end() ? nullptr : &it->second;
}

static void gpu_shader_get_info(struct ShaderProgram* prg, uint8_t* num_inputs, bool used_textures[2]) {
    *num_inputs = prg->num_inputs;
    used_textures[0] = prg->used_textures[0];
    used_textures[1] = prg->used_textures[1];
}

static void ret_destroy_all(void);

static void gpu_clear_shaders(void) {
    end_pass();
    ret_destroy_all();
    release_pipes();
    for (auto& kv : prg_pool) {
        if (kv.second.vs) SDL_ReleaseGPUShader(dev, kv.second.vs);
        if (kv.second.fs) SDL_ReleaseGPUShader(dev, kv.second.fs);
        if (kv.second.ret_vs) SDL_ReleaseGPUShader(dev, kv.second.ret_vs);
    }
    prg_pool.clear();
    cur_prg = nullptr;
}

/* ---- GfxRenderingAPI: textures --------------------------------------------- */

static uint32_t gpu_new_texture(void) {
    uint32_t id;
    if (!free_tex_ids.empty()) {
        id = free_tex_ids.back();
        free_tex_ids.pop_back();
    } else {
        id = (uint32_t) textures.size();
        textures.emplace_back();
    }
    textures[id] = GpuTex();
    textures[id].used = true;
    return id;
}

static void gpu_delete_texture(uint32_t id) {
    if (id == 0 || id >= textures.size() || !textures[id].used) {
        return;
    }
    if (textures[id].tex != nullptr) {
        SDL_ReleaseGPUTexture(dev, textures[id].tex); /* SDL keeps it until the GPU is done with it */
        bind_cache_reset(); /* a new texture may come back at the same address */
    }
    textures[id] = GpuTex();
    free_tex_ids.push_back(id);
}

static void gpu_select_texture(int tile, uint32_t id, bool linear_filter) {
    if (tile < 0 || tile > 1) {
        return;
    }
    bound[tile] = { false, id };
    tex_linear[tile] = linear_filter;
    last_tile = tile;
}

static void gpu_select_texture_fb(int fb_id) {
    bound[0] = { true, (uint32_t) fb_id };
    tex_linear[0] = true;
}

extern "C" unsigned long long g_GfxUpDrainUs, g_GfxUpTexUs, g_GfxUpMipUs, g_GfxUpErrUs; /* gfx_opengl.cpp */
extern "C" unsigned g_GfxUpW, g_GfxUpH;

static void gpu_upload_texture(const uint8_t* rgba, uint32_t w, uint32_t h) {
    const unsigned long long t0 = portProfNow();
    if (bound[last_tile].fb || w == 0 || h == 0) {
        return;
    }
    const uint32_t id = bound[last_tile].id;
    if (id == 0 || id >= textures.size() || !textures[id].used) {
        return;
    }
    GpuTex& t = textures[id];
    if (t.tex == nullptr || t.w != w || t.h != h) {
        if (t.tex != nullptr) {
            SDL_ReleaseGPUTexture(dev, t.tex);
        }
        uint32_t levels = 1;
        while ((std::max(w, h) >> levels) > 0) {
            levels++;
        }
        t.tex = tex_create(color_fmt, SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COLOR_TARGET, w, h, levels, 1);
        t.w = w;
        t.h = h;
        t.levels = levels;
    }
    t.has_mips = false;
    if (t.tex == nullptr || get_up_copy() == nullptr) {
        return;
    }
    SDL_GPUTransferBuffer* tb;
    uint32_t off;
    bool oneoff;
    if (!stage_put(rgba, w * h * 4, &tb, &off, &oneoff)) {
        return;
    }
    SDL_GPUTextureTransferInfo from = { tb, off, 0, 0 };
    SDL_GPUTextureRegion to = {};
    to.texture = t.tex;
    to.w = w;
    to.h = h;
    to.d = 1;
    /* cycle: draws already recorded this frame keep the old image, as on GL;
     * the texture behind t.tex changes, so the pass binds it again */
    SDL_UploadToGPUTexture(up_copy, &from, &to, true);
    bind_cache_reset();
    gst.uploads++;
    gst.upload_bytes += (unsigned long long) w * h * 4;
    if (oneoff) {
        SDL_ReleaseGPUTransferBuffer(dev, tb);
    }
    if (gfx_anisotropy > 1 && t.levels > 1) { /* aniso acts on minification mips */
        gen_mips(t.tex);
        t.has_mips = true;
    }
    g_GfxUpW = w;
    g_GfxUpH = h;
    g_GfxUpDrainUs = g_GfxUpMipUs = g_GfxUpErrUs = 0;
    g_GfxUpTexUs = portProfNow() - t0;
}

/* the texture object a tile holds: its image, its sampler state, its mips */
static SDL_GPUTexture* bound_tex(int tile, SampKey** samp, GpuTex** gt) {
    *gt = nullptr;
    *samp = nullptr;
    const Bound& b = bound[tile];
    if (b.fb) {
        if (b.id >= fbs.size() || b.id == 0) {
            return nullptr;
        }
        Fb& fb = fbs[b.id];
        *samp = &fb.samp;
        return fb.color;
    }
    if (b.id == 0 || b.id >= textures.size() || !textures[b.id].used) {
        return nullptr;
    }
    *gt = &textures[b.id];
    *samp = &textures[b.id].samp;
    return textures[b.id].tex;
}

static int cm_to_address(uint32_t cm) {
    switch (cm) {
        case G_TX_MIRROR | G_TX_WRAP:
        case G_TX_MIRROR | G_TX_CLAMP: /* no mirror-clamp in SDL_GPU: GL's own fallback */
            return 1;
        case G_TX_NOMIRROR | G_TX_CLAMP:
        case 0x10: /* GE_TX_BORDER: GL's transparent border; SDL_GPU has no border mode */
            return 2;
        default:
            return 0;
    }
}

static int aniso_level(void) {
    return gfx_anisotropy > 1 ? (int) std::min<uint32_t>(gfx_anisotropy, 16u) : 0;
}

extern "C" bool gfx_sampler_smooth; /* gfx_pc: this texture is bilinear in every filter mode */
static void gpu_set_sampler_parameters(int tile, bool linear_filter, uint32_t cms, uint32_t cmt, bool mip) {
    if (tile < 0 || tile > 1) {
        return;
    }
    tex_linear[tile] = linear_filter; /* the three-point uniform follows the draw's wish */
    SampKey* sk;
    GpuTex* gt;
    bound_tex(tile, &sk, &gt);
    if (sk == nullptr) {
        return;
    }
    const bool lin = gfx_sampler_smooth || (linear_filter && filter_mode == FILTER_LINEAR);
    const int au = cm_to_address(cms), av = cm_to_address(cmt);
    const int an = lin ? aniso_level() : 0;
    const bool can_mip = gt != nullptr && gt->tex != nullptr && gt->levels > 1;
    auto want_mips = [&]() {
        if (can_mip && !gt->has_mips) {
            gen_mips(gt->tex);
            gt->has_mips = true;
        }
        return can_mip;
    };
    /* the same three cases as gfx_opengl_set_sampler_parameters */
    if (an > 1 && lin && !ge_sky_tri_active) {
        *sk = samp_pack(true, true, want_mips(), au, av, an);
    } else if (mip && !ge_sky_tri_active) {
        *sk = samp_pack(lin, lin, want_mips(), au, av, an);
    } else if (ge_sky_tri_active) {
        if (gfx_sky_nomip()) {
            *sk = samp_pack(lin, lin, false, au, av, an);
        } else {
            const bool m = want_mips();
            *sk = samp_pack(m ? true : lin, lin, m, au, av, an);
        }
    } else {
        *sk = samp_pack(lin, lin, false, au, av, an);
    }
}

static void gpu_set_texture_filter(FilteringMode mode) {
    filter_mode = mode;
    gfx_gpu_shaders_set_three_point(mode == FILTER_THREE_POINT);
}

static FilteringMode gpu_get_texture_filter(void) {
    return filter_mode;
}

/* ---- GfxRenderingAPI: state ------------------------------------------------- */

static void gpu_set_depth_mode(bool depth_test, bool depth_update, bool depth_compare, bool depth_source_prim,
                               uint16_t zmode) {
    read_zbias();
    dm_test = depth_test;
    dm_update = depth_update;
    dm_compare = depth_compare;
    dm_prim = depth_source_prim;
    dm_zmode = zmode;
}

static void gpu_set_depth_range(float znear, float zfar) {
    if (zfar > 0.9999995f) zfar = 0.9999995f; /* see gfx_opengl_set_depth_range */
    depth_near = znear;
    depth_far = zfar;
    st_dirty = true;
}

static void gpu_set_viewport(int x, int y, int width, int height) {
    vp[0] = x; vp[1] = y; vp[2] = width; vp[3] = height;
    st_dirty = true;
}

static void gpu_set_scissor(int x, int y, int width, int height) {
    sc[0] = x; sc[1] = y; sc[2] = width; sc[3] = height;
    st_dirty = true;
}

static void gpu_set_use_alpha(bool use_alpha, bool modulate) {
    use_alpha_cur = use_alpha;
    modulate_cur = modulate;
}

/* GE solid-core XLU: see gfx_rendering_api.h set_xlu_pass */
static int xlu_pass_cur = 0;
static float xlu_cut_cur[2] = { -1.0f, 2.0f };
static void gpu_set_xlu_pass(int pass, float cut) {
    xlu_pass_cur = pass;
    xlu_cut_cur[0] = (pass == 1 || pass == 2) ? cut : -1.0f;
    xlu_cut_cur[1] = (pass == 3) ? cut : 2.0f;
}

/* the draw state gfx_opengl_set_depth_mode + set_use_alpha would leave in GL */
static PipeState state_from_api(void) {
    PipeState s;
    s.blend = !use_alpha_cur ? BLEND_NONE : modulate_cur ? BLEND_MOD : BLEND_ALPHA;
    if (dm_test) {
        s.depth_test = true;
        s.depth_write = dm_update;
        if (dm_compare) {
            switch (dm_zmode) {
                case ZMODE_INTER:
                    s.cmp = SDL_GPU_COMPAREOP_LESS_OR_EQUAL;
                    break;
                case ZMODE_OPA:
                case ZMODE_XLU:
                    s.cmp = dm_prim ? SDL_GPU_COMPAREOP_LESS_OR_EQUAL : SDL_GPU_COMPAREOP_LESS;
                    if (!dm_update && (xlu_bias_f != 0.0f || xlu_bias_u != 0.0f)) {
                        s.bias = BIAS_XLU;
                    }
                    break;
                case ZMODE_DEC:
                    s.cmp = SDL_GPU_COMPAREOP_LESS_OR_EQUAL;
                    s.bias = BIAS_DEC;
                    break;
                case GFX_ZMODE_XRAY:   /* spectator X-ray: only where something nearer hides it (biased: see gfx_opengl.cpp) */
                    s.cmp = SDL_GPU_COMPAREOP_GREATER;
                    s.bias = BIAS_XRAY;
                    break;
            }
        } else {
            s.cmp = SDL_GPU_COMPAREOP_ALWAYS;
        }
        if (xlu_pass_cur == 1) { /* the STAMP pass: depth only, a hair behind the surface */
            s.depth_write = true;
            s.color_off = true;
            s.stamp = true;
        }
    }
    return s;
}

/* the viewport / scissor in the pass's image rows; false = nothing to draw */
static bool apply_view(void) {
    if (!st_dirty) {
        return true;
    }
    const Fb& fb = *rpass_fb;
    const bool m = fb_mirrored(fb);
    if (vp[2] <= 0 || vp[3] <= 0) {
        return false;
    }
    SDL_GPUViewport v;
    v.x = (float) vp[0];
    v.y = (float) (m ? (int) fb.h - vp[1] - vp[3] : vp[1]);
    v.w = (float) vp[2];
    v.h = (float) vp[3];
    v.min_depth = depth_near;
    v.max_depth = depth_far;
    int x0 = sc[0], y0 = m ? (int) fb.h - sc[1] - sc[3] : sc[1];
    int x1 = x0 + sc[2], y1 = y0 + sc[3];
    x0 = std::clamp(x0, 0, (int) fb.w); x1 = std::clamp(x1, 0, (int) fb.w);
    y0 = std::clamp(y0, 0, (int) fb.h); y1 = std::clamp(y1, 0, (int) fb.h);
    if (x1 <= x0 || y1 <= y0) {
        return false;
    }
    SDL_Rect r = { x0, y0, x1 - x0, y1 - y0 };
    flush_pending(); /* the pending draw keeps the old rectangles */
    SDL_SetGPUViewport(rpass, &v);
    SDL_SetGPUScissor(rpass, &r);
    st_dirty = false;
    return true;
}

/* the texture / sampler pairs program p samples; returns how many */
static uint32_t tex_bindings(ShaderProgram* p, SDL_GPUTextureSamplerBinding b[2]) {
    const uint32_t n = std::min<uint32_t>(p->fs_samplers, 2u);
    for (uint32_t t = 0; t < n; t++) {
        SampKey* sk;
        GpuTex* gt;
        SDL_GPUTexture* tex = bound_tex((int) t, &sk, &gt);
        /* never the pass's own target: feedback is undefined (dummy instead) */
        b[t].texture = tex != nullptr && (!bound[t].fb || &fbs[bound[t].id] != rpass_fb) ? tex : dummy_tex;
        b[t].sampler = get_sampler(sk != nullptr ? *sk : SAMP_DEFAULT);
    }
    return n;
}

static bool tex_bindings_same(const SDL_GPUTextureSamplerBinding b[2], uint32_t n) {
    return gpu_opt(OPT_UNIDEDUP) && (n == 0 || (bound_ts_n >= n && memcmp(b, bound_ts, n * sizeof(b[0])) == 0));
}

static void tex_bindings_bind(const SDL_GPUTextureSamplerBinding b[2], uint32_t n) {
    if (n > 0) {
        SDL_BindGPUFragmentSamplers(rpass, 0, b, n);
        memcpy(bound_ts, b, n * sizeof(b[0]));
        bound_ts_n = std::max(bound_ts_n, n);
        gst.tex_binds++;
    }
}

/* the combiner's fragment uniforms; SDL keeps pushed data for the rest of the
 * command buffer, so the same values are not pushed twice */
static GpuCombinerFsUniforms fs_last;
static unsigned fs_last_cmd; /* cmd_serial of fs_last; 0 = slot 0 holds something else */

static void fs_uniforms_make(GpuCombinerFsUniforms* u) {
    memset(u, 0, sizeof(*u));
    u->frame_count = (int32_t) frame_count;
    u->noise_scale = noise_scale_cur;
    u->three_point_filter0 = tex_linear[0] ? 1 : 0;
    u->three_point_filter1 = tex_linear[1] ? 1 : 0;
    u->xlu_cut[0] = xlu_cut_cur[0];
    u->xlu_cut[1] = xlu_cut_cur[1];
}

static bool fs_uniforms_same(ShaderProgram* p, const GpuCombinerFsUniforms& u) {
    return p->fs_uniforms == 0 ||
           (gpu_opt(OPT_UNIDEDUP) && fs_last_cmd == cmd_serial && memcmp(&u, &fs_last, sizeof(u)) == 0);
}

static void fs_uniforms_push(ShaderProgram* p, const GpuCombinerFsUniforms& u) {
    if (fs_uniforms_same(p, u)) {
        gst.fs_skip += p->fs_uniforms != 0;
        return;
    }
    SDL_PushGPUFragmentUniformData(cmd, 0, &u, sizeof(u));
    fs_last = u;
    fs_last_cmd = cmd_serial;
    gst.fs_push++;
}

static void push_fs_uniforms(ShaderProgram* p) {
    GpuCombinerFsUniforms u;
    fs_uniforms_make(&u);
    fs_uniforms_push(p, u);
}

static void bind_vertex_buffer(SDL_GPUBuffer* buf, uint32_t off) {
    if (bound_vb != buf || bound_vb_off != off || !gpu_opt(OPT_UNIDEDUP)) {
        SDL_GPUBufferBinding vb = { buf, off };
        SDL_BindGPUVertexBuffers(rpass, 0, &vb, 1);
        bound_vb = buf;
        bound_vb_off = off;
        gst.vb_binds++;
    }
}

static void bind_pipe(SDL_GPUGraphicsPipeline* pipe) {
    if (pipe != bound_pipe) {
        SDL_BindGPUGraphicsPipeline(rpass, pipe);
        bound_pipe = pipe;
        gst.pipe_binds++;
    }
}

/* framebuffers sampled by this draw must have their clears done before the pass */
static void prepare_sampled_fbs(ShaderProgram* p) {
    for (uint32_t t = 0; t < std::min<uint32_t>(p->fs_samplers, 2u); t++) {
        if (bound[t].fb && bound[t].id > 0 && bound[t].id < fbs.size()) {
            Fb& f = fbs[bound[t].id];
            if ((f.pend_c || f.pend_d) && &f != &fbref(cur_fb)) {
                flush_clear(f);
            }
        }
    }
}

/* one interpreter draw with an explicit pipeline state */
static void draw_stream(const float* data, size_t nfloats, uint32_t nverts, const PipeState& st, uint8_t stencil_ref) {
    ShaderProgram* p = cur_prg;
    prepare_sampled_fbs(p);
    if (!ensure_pass() || !apply_view()) {
        return;
    }
    Fb& fb = *rpass_fb;
    PipeState s = st;
    if (fb.depth == nullptr) {
        s.depth_test = false;
        s.depth_write = false;
        s.stencil = STENCIL_NONE;
        s.bias = BIAS_NONE;
        s.stamp = false;
    }
    SDL_GPUGraphicsPipeline* pipe = get_pipe(p, false, s, pipe_target(fb));
    if (pipe == nullptr) {
        return;
    }
    /* the chunk stays bound at offset 0 and the draw starts at its first
     * vertex: offsets are kept whole multiples of the stride */
    const uint32_t bytes = (uint32_t) (nfloats * sizeof(float));
    const uint32_t stride = nverts != 0 ? bytes / nverts : 0;
    const bool by_first = gpu_opt(OPT_VBFIRST) && stride >= 4 && stride * nverts == bytes;
    SDL_GPUBuffer* buf;
    uint32_t off;
    uint8_t* dst = ring_alloc(0, bytes, by_first ? stride : 16u, &buf, &off);
    if (dst == nullptr) {
        return;
    }
    memcpy(dst, data, bytes);
    const uint32_t first = by_first ? off / stride : 0;
    SDL_GPUTextureSamplerBinding tsb[2];
    const uint32_t nts = tex_bindings(p, tsb);
    const bool ts_same = tex_bindings_same(tsb, nts);
    GpuCombinerFsUniforms u;
    fs_uniforms_make(&u);
    const bool u_same = fs_uniforms_same(p, u);
    const bool sref_same = s.stencil == STENCIL_NONE || bound_stencil_ref == (int) stencil_ref;
    /* nothing to record but more vertices for the pending draw: one call */
    if (pend.on && by_first && gpu_opt(OPT_MERGE) && pipe == bound_pipe && ts_same && u_same && sref_same &&
        buf == pend.buf && bound_vb == buf && bound_vb_off == 0 && first == pend.first + pend.count) {
        pend.count += nverts;
        gst.merged++;
        return;
    }
    flush_pending();
    bind_pipe(pipe);
    if (s.stencil != STENCIL_NONE && (!sref_same || !gpu_opt(OPT_UNIDEDUP))) {
        SDL_SetGPUStencilReference(rpass, stencil_ref);
        bound_stencil_ref = stencil_ref;
    }
    if (!ts_same) {
        tex_bindings_bind(tsb, nts);
    }
    fs_uniforms_push(p, u);
    bind_vertex_buffer(buf, by_first ? 0 : off);
    pend.on = true;
    pend.buf = buf;
    pend.first = first;
    pend.count = nverts;
}

/* DECAL CLIP: the RDP's two-sided ZMODE_DEC window through the stencil, the
 * same three passes as gfx_opengl_draw_triangles (see the comment there) */
static void gpu_draw_triangles(float buf_vbo[], size_t buf_vbo_len, size_t buf_vbo_num_tris) {
    const int clip = gfx_decal_clip_knobs().on;
    if (cur_prg == nullptr || cur_prg->vs == nullptr || cur_prg->fs == nullptr || buf_vbo_num_tris == 0) {
        return;
    }
    const uint32_t nv = (uint32_t) (3 * buf_vbo_num_tris);
    const PipeState base = state_from_api();
    const bool dec = dm_test && dm_compare && dm_zmode == ZMODE_DEC;
    if (!clip || !dec || gfx_ge_dec_b >= 0.0f || fbref(cur_fb).depth == nullptr) {
        draw_stream(buf_vbo, buf_vbo_len, nv, base, 0);
        return;
    }
    static std::vector<float>& pushed = *new std::vector<float>(); /* leaked on purpose, as on GL */
    gfx_decal_push(pushed, buf_vbo, buf_vbo_len, nv, gfx_ge_dec_b, gfx_ge_dec_d, gfx_decal_clip_knobs().tol);
    PipeState mark = base;
    mark.color_off = true;
    mark.depth_write = false;
    mark.cmp = SDL_GPU_COMPAREOP_GREATER_OR_EQUAL;
    mark.bias = BIAS_NONE;
    mark.stencil = STENCIL_MARK;
    draw_stream(pushed.data(), buf_vbo_len, nv, mark, 1);
    PipeState draw = base;
    draw.stencil = STENCIL_EQUAL;
    draw_stream(buf_vbo, buf_vbo_len, nv, draw, 1);
    PipeState zero = base;
    zero.color_off = true;
    zero.depth_write = false;
    zero.cmp = SDL_GPU_COMPAREOP_ALWAYS;
    zero.bias = BIAS_NONE;
    zero.stencil = STENCIL_ZERO;
    draw_stream(buf_vbo, buf_vbo_len, nv, zero, 0);
}

/* ---- GfxRenderingAPI: frames and framebuffers ------------------------------- */

static void gpu_init(void) {
    dev = gfx_sdl_gpu_device();
    if (dev == nullptr) {
        /* renderer=gpu fell back to GL in gfx_sdl_init (logged there): gfx_pc
         * holds a pointer to this table, so the GL backend takes it over */
        gfx_sdlgpu_api = gfx_opengl_api;
        gfx_opengl_api.init();
        return;
    }
    const SDL_GPUShaderFormat have = SDL_GetGPUShaderFormats(dev) & gfx_gpu_shaders_formats();
    shader_fmt = (have & SDL_GPU_SHADERFORMAT_SPIRV) ? SDL_GPU_SHADERFORMAT_SPIRV : have;
    if (SDL_GPUTextureSupportsFormat(dev, SDL_GPU_TEXTUREFORMAT_D24_UNORM_S8_UINT, SDL_GPU_TEXTURETYPE_2D,
                                     SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET)) {
        depth_fmt = SDL_GPU_TEXTUREFORMAT_D24_UNORM_S8_UINT;
    } else {
        depth_fmt = SDL_GPU_TEXTUREFORMAT_D32_FLOAT_S8_UINT;
    }
    dummy_tex = tex_create(color_fmt, SDL_GPU_TEXTUREUSAGE_SAMPLER, 1, 1, 1, 1);
    if (dummy_tex != nullptr && get_up_copy() != nullptr) {
        const uint8_t white[4] = { 255, 255, 255, 255 };
        SDL_GPUTransferBufferCreateInfo ti = { SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, 4, 0 };
        SDL_GPUTransferBuffer* tb = SDL_CreateGPUTransferBuffer(dev, &ti);
        void* p = tb ? SDL_MapGPUTransferBuffer(dev, tb, false) : nullptr;
        if (p != nullptr) {
            memcpy(p, white, 4);
            SDL_UnmapGPUTransferBuffer(dev, tb);
            SDL_GPUTextureTransferInfo from = { tb, 0, 0, 0 };
            SDL_GPUTextureRegion to = {};
            to.texture = dummy_tex;
            to.w = to.h = to.d = 1;
            SDL_UploadToGPUTexture(up_copy, &from, &to, false);
        }
        if (tb) SDL_ReleaseGPUTransferBuffer(dev, tb);
    }
    gfx_gpu_shaders_set_three_point(filter_mode == FILTER_THREE_POINT);
    sysLogPrintf(LOG_NOTE, "GPU: driver %s, shader format %s, depth %s", SDL_GetGPUDeviceDriver(dev),
                 shader_fmt == SDL_GPU_SHADERFORMAT_SPIRV ? "SPIR-V" : shader_fmt == SDL_GPU_SHADERFORMAT_MSL ? "MSL" : "?",
                 depth_fmt == SDL_GPU_TEXTUREFORMAT_D24_UNORM_S8_UINT ? "D24S8" : "D32S8");
    if (shader_fmt == 0) {
        sysFatalError("SDL_GPU: the %s driver takes no shader format this build can produce", SDL_GetGPUDeviceDriver(dev));
    }
}

extern "C" const char* gfx_sdlgpu_driver_name(void) {
    return dev != nullptr ? SDL_GetGPUDeviceDriver(dev) : "gl";
}

static void gpu_on_resize(void) {
}

static void gpu_start_frame(void) {
    frame_count++;
    ring_begin_frame();
    if (gst_on < 0) {
        const char* e = getenv("GE_GPU_STATS");
        gst_on = e != nullptr && e[0] != '0';
    }
    if (gst_on && frame_count % 300u == 0u) {
        const double n = 300.0;
        printf("ge: gpu stats: per frame: passes %.1f draws %.1f (merged %.1f) pipe binds %.1f tex binds %.1f vb binds %.1f"
               " | fs push %.1f (skipped %.1f) vs push %.1f (skipped %.1f) | uploads %.1f (%.0f KB) ring %.0f KB copy passes %.1f"
               " mips %.1f | transfer buffers made %llu pipelines made %llu (%.1f ms) (300-frame means)\n",
               gst.passes / n, gst.draws / n, gst.merged / n, gst.pipe_binds / n, gst.tex_binds / n, gst.vb_binds / n,
               gst.fs_push / n, gst.fs_skip / n, gst.vs_push / n, gst.vs_skip / n, gst.uploads / n,
               gst.upload_bytes / n / 1024.0, gst.ring_bytes / n / 1024.0, gst.copy_passes / n, gst.mips / n,
               gst.tb_made, gst.pipes_made, gst.pipe_us / 1000.0);
        fflush(stdout);
        gst = GpuStats();
    }
}

static void gpu_end_frame(void) {
    end_pass();
}

static void gpu_finish_render(void) {
}

static int gpu_create_framebuffer(void) {
    fbs.emplace_back();
    return (int) fbs.size() - 1;
}

/* the largest sample count both the colour and the depth format take */
static uint32_t msaa_cap(uint32_t want) {
    static uint32_t cap = 0;
    if (cap == 0) {
        cap = 8;
        while (cap > 1 && !(SDL_GPUTextureSupportsSampleCount(dev, color_fmt, sample_enum(cap)) &&
                            SDL_GPUTextureSupportsSampleCount(dev, depth_fmt, sample_enum(cap)))) {
            cap >>= 1;
        }
        sysLogPrintf(LOG_NOTE, "GPU: up to %ux MSAA", cap);
    }
    while (want > 1 && want > cap) {
        want >>= 1;
    }
    return want;
}

static void fb_release(Fb& fb) {
    if (rpass_fb == &fb) {
        end_pass();
    }
    if (fb.color) SDL_ReleaseGPUTexture(dev, fb.color);
    if (fb.msaa_color) SDL_ReleaseGPUTexture(dev, fb.msaa_color);
    if (fb.depth) SDL_ReleaseGPUTexture(dev, fb.depth);
    fb.color = fb.msaa_color = fb.depth = nullptr;
    bind_cache_reset();
}

static void gpu_update_framebuffer_parameters(int fb_id, uint32_t width, uint32_t height, uint32_t msaa_level,
                                              bool opengl_invert_y, bool render_target, bool has_depth_buffer,
                                              bool can_extract_depth) {
    (void) render_target;
    (void) can_extract_depth;
    if (fb_id < 0 || fb_id >= (int) fbs.size()) {
        return;
    }
    width = std::max(width, 1u);
    height = std::max(height, 1u);
    if (fb_id == 0) {
        msaa_level = 1;
        has_depth_buffer = true; /* the window's own framebuffer has depth, as GL's default one */
    } else if (!gfx_framebuffers_enabled) {
        has_depth_buffer = false;
    }
    msaa_level = msaa_level > 1 ? msaa_cap(msaa_level) : 1;
    Fb& fb = fbref(fb_id);
    fb.invert_y = opengl_invert_y;
    if (fb_id != 0 && !gfx_framebuffers_enabled) {
        fb.w = width;
        fb.h = height;
        return;
    }
    if (fb.color != nullptr && fb.w == width && fb.h == height && fb.msaa == msaa_level &&
        (fb.depth != nullptr) == has_depth_buffer) {
        return;
    }
    fb_release(fb);
    fb.w = width;
    fb.h = height;
    fb.msaa = msaa_level;
    fb.has_depth = has_depth_buffer;
    fb.color = tex_create(color_fmt, SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COLOR_TARGET, width, height, 1, 1);
    if (msaa_level > 1) {
        fb.msaa_color = tex_create(color_fmt, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET, width, height, 1, msaa_level);
    }
    if (has_depth_buffer) {
        fb.depth = tex_create(depth_fmt, SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET, width, height, 1, msaa_level);
    }
    if (fb.color == nullptr || (msaa_level > 1 && fb.msaa_color == nullptr)) {
        fb_release(fb); /* no image: draws to it are dropped */
    }
    fb.pend_c = fb.pend_d = true;
}

static bool gpu_start_draw_to_framebuffer(int fb_id, float noise_scale) {
    if (gfx_framebuffers_enabled && fb_id >= 0 && fb_id < (int) fbs.size()) {
        if (noise_scale != 0.0f) {
            noise_scale_cur = 1.0f / noise_scale;
        }
        cur_fb = fb_id;
        st_dirty = true;
        return true;
    }
    return false;
}

static void gpu_clear_framebuffer(bool clear_color, bool clear_depth) {
    Fb& fb = fbref(cur_fb);
    if (rpass_fb == &fb) {
        end_pass();
    }
    fb.pend_c |= clear_color;
    fb.pend_d |= clear_depth;
}

/* an image and how its rows relate to GL's (fb_mirrored) */
struct Surf {
    SDL_GPUTexture* tex;
    uint32_t w, h;
    bool mirrored;
};
static Surf fb_surf(Fb& fb) {
    return { fb.color, fb.w, fb.h, fb_mirrored(fb) };
}

/* glBlitFramebuffer in GL window coordinates (y up), either rect possibly
 * flipped, clipped to both images */
static void blit_gl(Surf dst, Surf src, int sx0, int sy0, int sx1, int sy1, int dx0, int dy0, int dx1, int dy1,
                    SDL_GPUFilter filter) {
    if (dst.tex == nullptr || src.tex == nullptr || get_cmd() == nullptr) {
        return;
    }
    end_pass();
    /* rows: GL y -> image row edge */
    auto rs = [&](int y) { return src.mirrored ? (int) src.h - y : y; };
    auto rd = [&](int y) { return dst.mirrored ? (int) dst.h - y : y; };
    float a0 = (float) rd(dy0), a1 = (float) rd(dy1), b0 = (float) rs(sy0), b1 = (float) rs(sy1);
    float ax0 = (float) dx0, ax1 = (float) dx1, bx0 = (float) sx0, bx1 = (float) sx1;
    bool vflip = (a0 < a1) != (b0 < b1);
    bool hflip = (ax0 < ax1) != (bx0 < bx1);
    if (a0 > a1) { std::swap(a0, a1); }
    if (b0 > b1) { std::swap(b0, b1); }
    if (ax0 > ax1) { std::swap(ax0, ax1); }
    if (bx0 > bx1) { std::swap(bx0, bx1); }
    if (a1 - a0 <= 0 || b1 - b0 <= 0 || ax1 - ax0 <= 0 || bx1 - bx0 <= 0) {
        return;
    }
    /* clip the source to its image, moving the matching destination edge */
    auto clip = [](float& s0, float& s1, float& d0, float& d1, float lim, bool flip) {
        const float k = (d1 - d0) / (s1 - s0);
        if (s0 < 0) { if (flip) d1 -= -s0 * k; else d0 += -s0 * k; s0 = 0; }
        if (s1 > lim) { if (flip) d0 += (s1 - lim) * k; else d1 -= (s1 - lim) * k; s1 = lim; }
    };
    clip(b0, b1, a0, a1, (float) src.h, vflip);
    clip(bx0, bx1, ax0, ax1, (float) src.w, hflip);
    /* and the destination to its image */
    clip(a0, a1, b0, b1, (float) dst.h, vflip);
    clip(ax0, ax1, bx0, bx1, (float) dst.w, hflip);
    const uint32_t dw = (uint32_t) (ax1 - ax0 + 0.5f), dh = (uint32_t) (a1 - a0 + 0.5f);
    const uint32_t sw = (uint32_t) (bx1 - bx0 + 0.5f), sh = (uint32_t) (b1 - b0 + 0.5f);
    if (dw == 0 || dh == 0 || sw == 0 || sh == 0) {
        return;
    }
    SDL_GPUBlitInfo bi = {};
    bi.source.texture = src.tex;
    bi.source.x = (Uint32) (bx0 + 0.5f);
    bi.source.y = (Uint32) (b0 + 0.5f);
    bi.source.w = sw;
    bi.source.h = sh;
    bi.destination.texture = dst.tex;
    bi.destination.x = (Uint32) (ax0 + 0.5f);
    bi.destination.y = (Uint32) (a0 + 0.5f);
    bi.destination.w = dw;
    bi.destination.h = dh;
    bi.load_op = SDL_GPU_LOADOP_LOAD;
    bi.flip_mode = (SDL_FlipMode) ((vflip ? SDL_FLIP_VERTICAL : 0) | (hflip ? SDL_FLIP_HORIZONTAL : 0));
    bi.filter = filter;
    SDL_BlitGPUTexture(cmd, &bi);
}

/* an MSAA framebuffer's samples into its single-sampled image */
static void resolve_fb(Fb& fb) {
    if (fb.msaa <= 1 || fb.msaa_color == nullptr || get_cmd() == nullptr) {
        return;
    }
    end_pass();
    SDL_GPUColorTargetInfo ct = {};
    ct.texture = fb.msaa_color;
    ct.clear_color = { 0.0f, 0.0f, 0.0f, 1.0f };
    ct.load_op = fb.pend_c ? SDL_GPU_LOADOP_CLEAR : SDL_GPU_LOADOP_LOAD;
    ct.store_op = SDL_GPU_STOREOP_RESOLVE_AND_STORE;
    ct.resolve_texture = fb.color;
    fb.pend_c = false;
    SDL_GPURenderPass* p = SDL_BeginGPURenderPass(cmd, &ct, 1, nullptr);
    if (p != nullptr) {
        SDL_EndGPURenderPass(p);
        gst.passes++;
    }
}

static void present_x(int fb_id, int full_w, int* x0, int* x1) {
    if (fb_id == 0 && g_GfxPresentW > 0) {
        *x0 = g_GfxPresentX;
        *x1 = g_GfxPresentX + g_GfxPresentW;
    } else {
        *x0 = 0;
        *x1 = full_w;
    }
}

static void gpu_resolve_msaa_color_buffer(int fb_id_target, int fb_id_source) {
    if (!gfx_framebuffers_enabled || fb_id_target < 0 || fb_id_source <= 0 || fb_id_source >= (int) fbs.size() ||
        fb_id_target >= (int) fbs.size()) {
        return;
    }
    Fb& src = fbs[fb_id_source];
    Fb& dst = fbref(fb_id_target);
    flush_clear(src);
    resolve_fb(src);
    flush_clear(dst);
    int dx0, dx1;
    present_x(fb_id_target, (int) dst.w, &dx0, &dx1);
    blit_gl(fb_surf(dst), fb_surf(src), 0, 0, (int) src.w, (int) src.h, dx0, 0, dx1, (int) dst.h,
            SDL_GPU_FILTER_NEAREST);
}

static void* gpu_get_framebuffer_texture_id(int fb_id) {
    return (void*) (uintptr_t) (fb_id + 1); /* only compared with 0 by gfx_pc */
}

static void gpu_copy_framebuffer(int fb_dst, int fb_src, int left, int top, bool flip_y, bool use_back) {
    (void) use_back; /* framebuffer 0 is an image here: front and back are the same */
    if (!gfx_framebuffers_enabled || fb_dst < 0 || fb_src < 0 || fb_dst >= (int) fbs.size() ||
        fb_src >= (int) fbs.size()) {
        return;
    }
    Fb& src = fbref(fb_src);
    Fb& dst = fbref(fb_dst);
    int sx0, sy0, sx1, sy1;
    int dy0 = 0, dy1 = (int) dst.h;
    if (left >= 0 && top >= 0) {
        sx0 = left; sy0 = top; sx1 = left + (int) dst.w; sy1 = top + (int) dst.h;
    } else {
        sx0 = 0; sy0 = 0; sx1 = (int) src.w; sy1 = (int) src.h;
    }
    if (flip_y) {
        std::swap(dy0, dy1);
    }
    flush_clear(src);
    resolve_fb(src);
    flush_clear(dst);
    blit_gl(fb_surf(dst), fb_surf(src), sx0, sy0, sx1, sy1, 0, dy0, (int) dst.w, dy1, SDL_GPU_FILTER_NEAREST);
}

static void gpu_present_rect(int fb_src, int sx0, int sy0, int sx1, int sy1, int dx0, int dy0, int dx1, int dy1) {
    if (!gfx_framebuffers_enabled || fb_src <= 0 || fb_src >= (int) fbs.size()) {
        return;
    }
    Fb& src = fbs[fb_src];
    Fb& dst = fbref(0);
    flush_clear(src);
    flush_clear(dst);
    const SDL_GPUFilter f = (sx1 - sx0 == dx1 - dx0 && sy1 - sy0 == dy1 - dy0) ? SDL_GPU_FILTER_NEAREST
                                                                               : SDL_GPU_FILTER_LINEAR;
    blit_gl(fb_surf(dst), fb_surf(src), sx0, sy0, sx1, sy1, dx0, dy0, dx1, dy1, f);
}

/* ---- full-screen passes: N64 AA, composite, HDR ----------------------------- */

static SDL_GPUShader* pass_vs[GPU_PASS_COUNT];
static SDL_GPUShader* pass_fs[GPU_PASS_COUNT];
static bool pass_failed[GPU_PASS_COUNT];
static std::map<std::pair<int, int>, SDL_GPUGraphicsPipeline*> pass_pipes;

static SDL_GPUGraphicsPipeline* get_pass_pipe(GpuPass pass, SDL_GPUTextureFormat fmt) {
    auto it = pass_pipes.find(std::make_pair((int) pass, (int) fmt));
    if (it != pass_pipes.end()) {
        return it->second;
    }
    if (pass_failed[pass]) {
        return nullptr;
    }
    if (pass_vs[pass] == nullptr) {
        GpuShaderBlobs b = {};
        if (gfx_gpu_shaders_get_pass(pass, shader_fmt, &b)) {
            pass_vs[pass] = shader_make(b.vs, b.vs_len, b.fmt, b.entrypoint, SDL_GPU_SHADERSTAGE_VERTEX, 0,
                                        b.vs_uniform_buffers);
            pass_fs[pass] = shader_make(b.fs, b.fs_len, b.fmt, b.entrypoint, SDL_GPU_SHADERSTAGE_FRAGMENT,
                                        b.fs_samplers, b.fs_uniform_buffers);
        }
        if (pass_vs[pass] == nullptr || pass_fs[pass] == nullptr) {
            sysLogPrintf(LOG_ERROR, "GPU: full-screen pass %d unavailable", (int) pass);
            pass_failed[pass] = true;
            return nullptr;
        }
    }
    SDL_GPUGraphicsPipelineCreateInfo ci = {};
    ci.vertex_shader = pass_vs[pass];
    ci.fragment_shader = pass_fs[pass];
    ci.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
    ci.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
    ci.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
    ci.multisample_state.sample_count = SDL_GPU_SAMPLECOUNT_1;
    SDL_GPUColorTargetDescription ctd = {};
    ctd.format = fmt;
    ci.target_info.color_target_descriptions = &ctd;
    ci.target_info.num_color_targets = 1;
    SDL_GPUGraphicsPipeline* pipe = SDL_CreateGPUGraphicsPipeline(dev, &ci);
    if (pipe == nullptr) {
        sysLogPrintf(LOG_ERROR, "GPU: full-screen pass %d pipeline failed: %s", (int) pass, SDL_GetError());
    }
    pass_pipes[std::make_pair((int) pass, (int) fmt)] = pipe;
    return pipe;
}

/* draw `pass` over the whole of dst, reading src */
static bool run_pass(GpuPass pass, SDL_GPUTexture* dst, SDL_GPUTextureFormat fmt, uint32_t w, uint32_t h,
                     SDL_GPUTexture* src, const GpuPassUniforms& u) {
    SDL_GPUGraphicsPipeline* pipe = get_pass_pipe(pass, fmt);
    if (pipe == nullptr || dst == nullptr || src == nullptr || get_cmd() == nullptr) {
        return false;
    }
    end_pass();
    SDL_GPUColorTargetInfo ct = {};
    ct.texture = dst;
    ct.load_op = SDL_GPU_LOADOP_DONT_CARE;
    ct.store_op = SDL_GPU_STOREOP_STORE;
    SDL_GPURenderPass* p = SDL_BeginGPURenderPass(cmd, &ct, 1, nullptr);
    if (p == nullptr) {
        return false;
    }
    SDL_BindGPUGraphicsPipeline(p, pipe);
    SDL_GPUViewport v = { 0.0f, 0.0f, (float) w, (float) h, 0.0f, 1.0f };
    SDL_SetGPUViewport(p, &v);
    SDL_GPUTextureSamplerBinding tb = { src, get_sampler(SAMP_CLAMP_LINEAR) };
    SDL_BindGPUFragmentSamplers(p, 0, &tb, 1);
    SDL_PushGPUFragmentUniformData(cmd, 0, &u, sizeof(u));
    fs_last_cmd = 0; /* slot 0 no longer holds the combiner's block */
    gst.passes++;
    SDL_DrawGPUPrimitives(p, 3, 1, 0, 0);
    SDL_EndGPURenderPass(p);
    return true;
}

static SDL_GPUTexture* vi_tex[3];
static uint32_t vi_w, vi_h;

/* GE N64 AA (gfx_opengl.cpp's VI resolve). SDL_GPU cannot sample an MSAA
 * image, so pass 1 starts from the resolved frame (coverage 1 everywhere):
 * the VI blend keeps its 3x3 filter but has no edge weights to drive it. */
static void gpu_resolve_n64_aa(int fb_dst, int fb_src) {
    if (!gfx_framebuffers_enabled || fb_src <= 0 || fb_src >= (int) fbs.size() || fb_dst < 0 ||
        fb_dst >= (int) fbs.size()) {
        return;
    }
    Fb& src = fbs[fb_src];
    Fb& dst = fbref(fb_dst);
    if (src.msaa <= 1 || src.color == nullptr) {
        gpu_resolve_msaa_color_buffer(fb_dst, fb_src);
        return;
    }
    flush_clear(src);
    resolve_fb(src);
    if (vi_w != src.w || vi_h != src.h) {
        for (int i = 0; i < 3; i++) {
            if (vi_tex[i]) SDL_ReleaseGPUTexture(dev, vi_tex[i]);
            vi_tex[i] = tex_create(color_fmt, SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COLOR_TARGET, src.w,
                                   src.h, 1, 1);
        }
        vi_w = src.w;
        vi_h = src.h;
    }
    GpuPassUniforms u = {};
    u.uv_rect[2] = u.uv_rect[3] = 1.0f;
    if (!run_pass(GPU_PASS_VI_COVERAGE, vi_tex[0], color_fmt, src.w, src.h, src.color, u)) {
        gpu_resolve_msaa_color_buffer(fb_dst, fb_src);
        return;
    }
    if (gfx_line_mode) {
        static float gain = -1.0f;
        if (gain < 0.0f) {
            const char* e = getenv("GE_LINEMODE_GAIN");
            gain = e ? (float) atof(e) : 1.0f;
            if (gain < 0.0f) gain = 0.0f;
        }
        u.gain = gain;
        run_pass(GPU_PASS_VI_LINEMODE, vi_tex[1], color_fmt, src.w, src.h, vi_tex[0], u);
    } else {
        u.size[0] = (int32_t) src.w;
        u.size[1] = (int32_t) src.h;
        u.strength = gfx_vi_blend ? gfx_vi_strength() : 0.0f;
        run_pass(GPU_PASS_VI_BLEND, vi_tex[1], color_fmt, src.w, src.h, vi_tex[0], u);
    }
    SDL_GPUTexture* present = vi_tex[1];
    static int nocomp = -1;
    if (nocomp < 0) { const char* e = getenv("GE_NOCOMPOSITE"); nocomp = (e != NULL && e[0] != '0') ? 1 : 0; }
    if (gfx_composite && !nocomp && !gfx_line_mode) {
        static float freq = -1.0f;
        static unsigned frame;
        if (freq < 0.0f) {
            const char* e = getenv("GE_COMPOSITE_FREQ");
            freq = (e != NULL && atof(e) > 0.0) ? (float) atof(e) : 0.5866f;
        }
        const float nh = (SCREEN_HEIGHT > 0) ? (float) SCREEN_HEIGHT : 240.0f;
        const float nw = (SCREEN_WIDTH > 0) ? (float) SCREEN_WIDTH : 320.0f;
        u.size_f[0] = (float) src.w;
        u.size_f[1] = (float) src.h;
        u.scale = nh / (float) src.h;
        u.freq = freq * 320.0f / nw;
        u.frame = (float) (frame++ & 1u);
        if (run_pass(GPU_PASS_COMPOSITE, vi_tex[2], color_fmt, src.w, src.h, vi_tex[1], u)) {
            present = vi_tex[2];
        }
    }
    static int soft = -1;
    if (soft < 0) { const char* e = getenv("GE_N64AA_SOFT"); soft = (e && e[0] == '0') ? 0 : 1; }
    int dx0, dx1;
    present_x(fb_dst, (int) dst.w, &dx0, &dx1);
    flush_clear(dst);
    blit_gl(fb_surf(dst), { present, src.w, src.h, fb_mirrored(src) }, 0, 0, (int) src.w, (int) src.h, dx0, 0, dx1,
            (int) dst.h, soft ? SDL_GPU_FILTER_LINEAR : SDL_GPU_FILTER_NEAREST);
}

/* ---- the window manager's hooks --------------------------------------------- */

extern "C" void gfx_sdlgpu_set_window(int idx) {
    if (idx < 0 || idx > 3) {
        idx = 0;
    }
    if (cur_win != idx) {
        end_pass();
        cur_win = idx;
        st_dirty = true;
    }
}

extern "C" void gfx_sdlgpu_present_window(int idx, SDL_Window* win, int present_mode, bool wait) {
    if (dev == nullptr || idx < 0 || idx > 3 || win == nullptr) {
        return;
    }
    Fb& fb = win_fb[idx];
    if (fb.color == nullptr) {
        return;
    }
    flush_clear(fb);
    end_pass();
    if (get_cmd() == nullptr) {
        return;
    }
    SDL_GPUTexture* sc_tex = nullptr;
    Uint32 sw = 0, sh = 0;
    const bool ok = wait ? SDL_WaitAndAcquireGPUSwapchainTexture(cmd, win, &sc_tex, &sw, &sh)
                         : SDL_AcquireGPUSwapchainTexture(cmd, win, &sc_tex, &sw, &sh);
    if (!ok || sc_tex == nullptr || sw == 0 || sh == 0) {
        return; /* minimised, or too many frames queued: this window skips a frame */
    }
    if (present_mode != GPU_PRESENT_SDR) {
        GpuPassUniforms u = {};
        u.uv_rect[2] = u.uv_rect[3] = 1.0f;
        u.paper_white = gfx_sdl_gpu_paper_white();
        if (run_pass(present_mode == GPU_PRESENT_HDR10 ? GPU_PASS_HDR_PQ : GPU_PASS_HDR_SCRGB, sc_tex,
                     SDL_GetGPUSwapchainTextureFormat(dev, win), sw, sh, fb.color, u)) {
            return;
        }
    }
    SDL_GPUBlitInfo bi = {};
    bi.source.texture = fb.color;
    bi.source.w = fb.w;
    bi.source.h = fb.h;
    bi.destination.texture = sc_tex;
    bi.destination.w = sw;
    bi.destination.h = sh;
    bi.load_op = SDL_GPU_LOADOP_DONT_CARE;
    bi.filter = (sw == fb.w && sh == fb.h) ? SDL_GPU_FILTER_NEAREST : SDL_GPU_FILTER_LINEAR;
    SDL_BlitGPUTexture(cmd, &bi);
}

/* ==== retained (GPU-resident) geometry: gfx_opengl.cpp's design, see there
 * and docs/port/gpu-retained-cache.md. A twin pipeline per combiner program
 * runs the retained vertex shader with the same fragment shader. */

struct RetBuf {
    bool used = false;
    SDL_GPUBuffer* buf = nullptr;
    bool uploaded = false;
    uint32_t vertex_count = 0;
    std::vector<float> staging;
};
struct RetDesc {
    bool used = false;
    int buffer = -1;
    uint32_t byte_offset = 0, stride_floats = 0, first = 0, count = 0;
    ShaderProgram* prg = nullptr;
    uint8_t input_kind[8] = { 0 };
    int8_t shade_slot = -1;
};
static std::vector<RetBuf> ret_bufs;
static std::vector<RetDesc> ret_descs;
static GpuRetainedMatUniforms ret_mats;
static unsigned ret_mats_gen = 1, ret_mats_pushed_gen, ret_mats_pushed_cmd;
static GpuRetainedDrawUniforms ret_u_last; /* vertex slot 1 as last pushed in command buffer ret_u_cmd */
static unsigned ret_u_cmd;
static int ret_cull_mode = -1; /* GE_ROCGL_CULL: 0 off, 1 front = CW, 2 front = CCW */

static bool ret_program(ShaderProgram* p) {
    if (p->ret_state == 0) {
        GpuShaderBlobs b = {};
        p->ret_state = -1;
        if (p->fs != nullptr && gfx_gpu_shaders_get_retained(p->id0, p->id1, shader_fmt, &b)) {
            p->ret_vs = shader_make(b.vs, b.vs_len, b.fmt, b.entrypoint, SDL_GPU_SHADERSTAGE_VERTEX, 0,
                                    b.vs_uniform_buffers);
            if (p->ret_vs != nullptr) {
                gfx_gpu_shaders_layout_retained(p->id0, p->id1, &p->ret_layout);
                p->ret_state = 1;
            }
        }
    }
    return p->ret_state == 1;
}

static int gpu_retained_create(uint32_t vertex_count) {
    return gfx_retained_alloc(ret_bufs, vertex_count);
}

static void gpu_retained_destroy(int buffer) {
    if (buffer < 0 || (size_t) buffer >= ret_bufs.size() || !ret_bufs[buffer].used) {
        return;
    }
    for (RetDesc& d : ret_descs) {
        if (d.used && d.buffer == buffer) {
            d = RetDesc();
        }
    }
    RetBuf& b = ret_bufs[buffer];
    if (b.buf != nullptr) {
        // SDL frees the buffer handle immediately, so a buffer created later may
        // come back at the same address: drop it from the bind cache first.
        if (bound_vb == b.buf) {
            bound_vb = nullptr;
        }
        SDL_ReleaseGPUBuffer(dev, b.buf);
    }
    b = RetBuf();
}

static void ret_destroy_all(void) {
    for (size_t i = 0; i < ret_bufs.size(); i++) {
        gpu_retained_destroy((int) i);
    }
    ret_descs.clear();
}

static int gpu_retained_build(int buffer, uint32_t first_vertex, struct ShaderProgram* prg, const float* buf_vbo,
                              size_t stride, size_t num_tris, const float* model_pos, const float* model_nrm,
                              const uint32_t tex_id[2], const bool tex_used[2], const uint8_t input_kind[8],
                              int shade_slot) {
    (void) tex_id; (void) tex_used;
    if (buffer < 0 || (size_t) buffer >= ret_bufs.size() || !ret_bufs[buffer].used || prg == nullptr) {
        return -1;
    }
    RetBuf& b = ret_bufs[buffer];
    if (b.uploaded || !ret_program(prg)) {
        return -1;
    }
    const size_t nverts = num_tris * 3;
    if (first_vertex + nverts > b.vertex_count || stride != prg->layout.num_floats || stride < 4 ||
        stride + 4 > 64 || prg->ret_layout.num_floats != stride + 4) {
        return -1;
    }
    const int id = gfx_retained_desc_alloc(ret_descs);
    RetDesc& d = ret_descs[id];
    d.used = true;
    d.buffer = buffer;
    d.byte_offset = (uint32_t) (b.staging.size() * sizeof(float));
    d.stride_floats = (uint32_t) (stride + 4);
    d.first = first_vertex;
    d.count = (uint32_t) nverts;
    d.prg = prg;
    memcpy(d.input_kind, input_kind, sizeof(d.input_kind));
    d.shade_slot = (int8_t) shade_slot;
    gfx_retained_pack(b.staging, buf_vbo, stride, nverts, model_pos, model_nrm, GPU_RET_MAX_SLOTS);
    return id;
}

static void gpu_retained_matrices(int first_slot, int count, const float* mats) {
    if (mats == nullptr) {
        return;
    }
    if (first_slot < 1) { mats += (1 - first_slot) * 16; count -= (1 - first_slot); first_slot = 1; }
    if (first_slot + count > GPU_RET_MAX_SLOTS) count = GPU_RET_MAX_SLOTS - first_slot;
    for (int i = 0; i < count; i++) {
        memcpy(ret_mats.rows[(first_slot + i) * 4], mats + i * 16, 16 * sizeof(float));
    }
    ret_mats_gen++;
}

static void ret_draw(int desc, const uint16_t* idx, uint32_t nidx, const float mvp[16], const float fixup[4],
                     const float fogp[4], const float fogsel[4], const float fog_rgb[3], uint32_t cull_mode,
                     const float* lights, const float* prim_env, const float* decal) {
    if (desc < 0 || (size_t) desc >= ret_descs.size() || !ret_descs[desc].used) {
        return;
    }
    RetDesc& d = ret_descs[desc];
    if (cur_prg != d.prg || !ret_program(d.prg)) {
        return;
    }
    RetBuf& b = ret_bufs[d.buffer];
    if (ret_cull_mode < 0) {
        ret_cull_mode = gfx_retained_cull_knob();
    }
    const int want = (ret_cull_mode != 0) ? (int) (cull_mode & (uint32_t) G_CULL_BOTH) : 0;
    if (want == G_CULL_BOTH) {
        return; /* SDL_GPU has no front-and-back cull: nothing would be drawn */
    }
    if (!b.uploaded) {
        SDL_GPUBufferCreateInfo ci = {};
        ci.usage = SDL_GPU_BUFFERUSAGE_VERTEX;
        ci.size = (Uint32) (b.staging.size() * sizeof(float));
        b.buf = ci.size ? SDL_CreateGPUBuffer(dev, &ci) : nullptr;
        if (b.buf != nullptr) {
            upload_buffer(b.buf, 0, b.staging.data(), ci.size);
        }
        std::vector<float>().swap(b.staging);
        b.uploaded = true;
    }
    if (b.buf == nullptr) {
        return;
    }
    prepare_sampled_fbs(d.prg);
    if (!ensure_pass() || !apply_view()) {
        return;
    }
    Fb& fb = *rpass_fb;
    PipeState st = state_from_api();
    if (fb.depth == nullptr) {
        st.depth_test = st.depth_write = false;
        st.bias = BIAS_NONE;
        st.stamp = false;
    }
    if (want != 0) {
        st.cull = (want & G_CULL_FRONT) ? SDL_GPU_CULLMODE_FRONT : SDL_GPU_CULLMODE_BACK;
        st.front_ccw = ret_cull_mode == 2;
    }
    SDL_GPUGraphicsPipeline* pipe = get_pipe(d.prg, true, st, pipe_target(fb));
    if (pipe == nullptr) {
        return;
    }
    flush_pending();
    bind_pipe(pipe);
    /* vertex slot 0: the part list's matrices, only when they moved */
    if (ret_mats_pushed_gen != ret_mats_gen || ret_mats_pushed_cmd != cmd_serial) {
        SDL_PushGPUVertexUniformData(cmd, 0, &ret_mats, sizeof(ret_mats));
        ret_mats_pushed_gen = ret_mats_gen;
        ret_mats_pushed_cmd = cmd_serial;
        gst.vs_push++;
    }
    GpuRetainedDrawUniforms u = {};
    memcpy(u.mvp, mvp, sizeof(u.mvp));
    memcpy(u.fixup, fixup, sizeof(u.fixup));
    memcpy(u.fogp, fogp, sizeof(u.fogp));
    memcpy(u.fogsel, fogsel, sizeof(u.fogsel));
    u.fog_rgb[0] = fog_rgb[0]; u.fog_rgb[1] = fog_rgb[1]; u.fog_rgb[2] = fog_rgb[2]; u.fog_rgb[3] = 1.0f;
    if (decal != nullptr) {
        memcpy(u.decal, decal, sizeof(u.decal));
    }
    u.shade_slot = -1;
    if (lights != nullptr) {
        memcpy(u.light, lights, sizeof(u.light));
        u.shade_slot = d.shade_slot;
    }
    if (prim_env != nullptr) {
        for (int j = 0; j < 8; j++) u.input_kind[j] = d.input_kind[j];
        memcpy(u.prim, prim_env, sizeof(u.prim));
        memcpy(u.env, prim_env + 4, sizeof(u.env));
        u.lod = prim_env[8];
    }
    /* vertex slot 1: the draw's own block, skipped when it repeats the last */
    if (!gpu_opt(OPT_UNIDEDUP) || ret_u_cmd != cmd_serial || memcmp(&u, &ret_u_last, sizeof(u)) != 0) {
        SDL_PushGPUVertexUniformData(cmd, 1, &u, sizeof(u));
        ret_u_last = u;
        ret_u_cmd = cmd_serial;
        gst.vs_push++;
    } else {
        gst.vs_skip++;
    }
    SDL_GPUTextureSamplerBinding tsb[2];
    const uint32_t nts = tex_bindings(d.prg, tsb);
    if (!tex_bindings_same(tsb, nts)) {
        tex_bindings_bind(tsb, nts);
    }
    push_fs_uniforms(d.prg);
    bind_vertex_buffer(b.buf, d.byte_offset);
    ret_dbg_draws++;
    if (idx != nullptr) {
        SDL_GPUBuffer* ib;
        uint32_t ioff;
        uint16_t* dst = (uint16_t*) ring_alloc(1, nidx * 2u, 4u, &ib, &ioff);
        if (dst == nullptr) {
            return;
        }
        for (uint32_t i = 0; i < nidx; i++) {
            const int32_t rel = (int32_t) idx[i] - (int32_t) d.first;
            dst[i] = (uint16_t) (rel < 0 ? 0 : (rel >= (int32_t) d.count ? d.count - 1 : rel));
        }
        /* the chunk stays bound at 0; the draw starts at its first index */
        if (ib != bound_ib || !gpu_opt(OPT_VBFIRST)) {
            SDL_GPUBufferBinding ibb = { ib, gpu_opt(OPT_VBFIRST) ? 0u : ioff };
            SDL_BindGPUIndexBuffer(rpass, &ibb, SDL_GPU_INDEXELEMENTSIZE_16BIT);
            bound_ib = gpu_opt(OPT_VBFIRST) ? ib : nullptr;
        }
        SDL_DrawGPUIndexedPrimitives(rpass, nidx, 1, gpu_opt(OPT_VBFIRST) ? ioff / 2u : 0u, 0, 0);
        ret_dbg_tris += nidx / 3u;
    } else {
        SDL_DrawGPUPrimitives(rpass, d.count, 1, 0, 0);
        ret_dbg_tris += d.count / 3u;
    }
    gst.draws++;
}

static void gpu_set_decal_params(float b, float d) {
    gfx_ge_dec_b = b;
    gfx_ge_dec_d = d;
}

/* the roomcache's stats line (retained_stats) */
extern "C" void gfx_sdlgpu_retained_stats(unsigned* draws, unsigned* tris, unsigned* buffers, unsigned* descs) {
    unsigned nb = 0, nd = 0;
    for (const RetBuf& b : ret_bufs) nb += b.used ? 1u : 0u;
    for (const RetDesc& d : ret_descs) nd += d.used ? 1u : 0u;
    if (draws) *draws = ret_dbg_draws;
    if (tris) *tris = ret_dbg_tris;
    if (buffers) *buffers = nb;
    if (descs) *descs = nd;
    ret_dbg_draws = ret_dbg_tris = 0;
}

static void gpu_retained_draw(int desc, const float mvp[16], const float fixup[4], const float fogp[4],
                              const float fogsel[4], const float fog_rgb[3], uint32_t cull_mode, const float* lights,
                              const float* prim_env, const float* decal) {
    ret_draw(desc, nullptr, 0, mvp, fixup, fogp, fogsel, fog_rgb, cull_mode, lights, prim_env, decal);
}

static void gpu_retained_draw_indexed(int desc, const uint16_t* idx, uint32_t n, const float mvp[16],
                                      const float fixup[4], const float fogp[4], const float fogsel[4],
                                      const float fog_rgb[3], uint32_t cull_mode, const float* lights,
                                      const float* prim_env, const float* decal) {
    if (idx == nullptr || n < 3) {
        return;
    }
    ret_draw(desc, idx, n - (n % 3u), mvp, fixup, fogp, fogsel, fog_rgb, cull_mode, lights, prim_env, decal);
}

struct GfxRenderingAPI gfx_sdlgpu_api = {
    gpu_get_name,
    gpu_get_max_texture_size,
    gpu_get_clip_parameters,
    gpu_unload_shader,
    gpu_load_shader,
    gpu_create_and_load_new_shader,
    gpu_lookup_shader,
    gpu_shader_get_info,
    gpu_clear_shaders,
    gpu_new_texture,
    gpu_select_texture,
    gpu_upload_texture,
    gpu_set_sampler_parameters,
    gpu_set_depth_mode,
    gpu_set_depth_range,
    gpu_set_viewport,
    gpu_set_scissor,
    gpu_set_use_alpha,
    gpu_draw_triangles,
    gpu_init,
    gpu_on_resize,
    gpu_start_frame,
    gpu_end_frame,
    gpu_finish_render,
    gpu_create_framebuffer,
    gpu_update_framebuffer_parameters,
    gpu_start_draw_to_framebuffer,
    gpu_copy_framebuffer,
    gpu_clear_framebuffer,
    gpu_resolve_msaa_color_buffer,
    gpu_get_framebuffer_texture_id,
    gpu_select_texture_fb,
    gpu_delete_texture,
    gpu_set_texture_filter,
    gpu_get_texture_filter,
    gpu_retained_create,
    gpu_retained_destroy,
    gpu_retained_build,
    gpu_retained_draw,
    gpu_retained_matrices,
    gpu_retained_draw_indexed,
    gpu_resolve_n64_aa,
    gpu_present_rect,
    gpu_set_decal_params,
    gpu_set_xlu_pass,
    NULL, /* poll_error: no GL to ask */
    gfx_sdlgpu_retained_stats,
};
