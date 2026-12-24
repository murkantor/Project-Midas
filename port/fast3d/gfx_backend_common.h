/* gfx_backend_common.h - code the OpenGL and SDL_GPU backends share word for
 * word (gfx_opengl.cpp, gfx_sdlgpu.cpp). Header-only; each backend keeps its
 * own types, so the retained-buffer helpers are templates over them. */
#ifndef GFX_BACKEND_COMMON_H
#define GFX_BACKEND_COMMON_H

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <vector>

/* GE_N64AA_STRENGTH: 1.0 = the VI's full blend by missing coverage */
static inline float gfx_vi_strength(void) {
    static float s = -1.0f;
    if (s < 0.0f) {
        const char* e = getenv("GE_N64AA_STRENGTH");
        s = e ? (float)atof(e) : 1.0f;
        if (s < 0.0f) s = 0.0f;
    }
    return s;
}

/* GE_ROCGL_CULL: the retained draws' cull winding. 0 = no culling, 1 = front
 * faces are clockwise, 2 (default, shot-proven) = counter-clockwise: with CW
 * every room wall was culled. */
static inline int gfx_retained_cull_knob(void) {
    const char* e = getenv("GE_ROCGL_CULL");
    return e ? atoi(e) : 2;
}

/* GE_SKY_NOMIP=1: diagnostic kill-switch for the sniper-zoom cloud-slide
 * bisect (zoom sweeps the LOD ramp; if the slide dies with mips off, the mip
 * chain is implicated). */
static inline bool gfx_sky_nomip(void) {
    static int skynomip = -1;
    if (skynomip < 0) {
        const char* e = getenv("GE_SKY_NOMIP");
        skynomip = (e != NULL) && (e[0] != '0');
    }
    return skynomip != 0;
}

/* A retained vertex buffer's slot: the first unused entry, else a new one,
 * reset and sized for vertex_count vertices. Returns its id, -1 for no
 * vertices. Buf needs: used, vertex_count, staging (a byte vector). */
template <class Buf>
static inline int gfx_retained_alloc(std::vector<Buf>& bufs, uint32_t vertex_count) {
    if (vertex_count == 0) {
        return -1;
    }
    int id = -1;
    for (size_t i = 0; i < bufs.size(); i++) {
        if (!bufs[i].used) { id = (int)i; break; }
    }
    if (id < 0) {
        bufs.emplace_back();
        id = (int)bufs.size() - 1;
    }
    Buf& b = bufs[id];
    b = Buf();
    b.used = true;
    b.vertex_count = vertex_count;
    b.staging.reserve((size_t)vertex_count * 24);
    return id;
}

/* A retained draw descriptor's slot: the first unused entry, else a new one,
 * reset. Desc needs: used. */
template <class Desc>
static inline int gfx_retained_desc_alloc(std::vector<Desc>& descs) {
    int id = -1;
    for (size_t i = 0; i < descs.size(); i++) {
        if (!descs[i].used) { id = (int)i; break; }
    }
    if (id < 0) {
        descs.emplace_back();
        id = (int)descs.size() - 1;
    }
    descs[id] = Desc();
    return id;
}

/* Append nverts retained vertices to a buffer's staging floats. Each is
 * (model x y z, matrix slot clamped to 0..max_slots-1), (normal x y z or
 * zeros, 0), then the interpreter stream's floats after its 4-float position:
 * stride + 4 floats a vertex. model_pos is 4 floats a vertex, model_nrm 3 or
 * NULL. */
static inline void gfx_retained_pack(std::vector<float>& staging, const float* buf_vbo, size_t stride, size_t nverts,
                                     const float* model_pos, const float* model_nrm, int max_slots) {
    staging.reserve(staging.size() + nverts * (stride + 4));
    for (size_t v = 0; v < nverts; v++) {
        const float* src = buf_vbo + v * stride;
        int slot = (int)model_pos[v * 4 + 3];
        if (slot < 0) slot = 0; else if (slot > max_slots - 1) slot = max_slots - 1;
        staging.push_back(model_pos[v * 4 + 0]);
        staging.push_back(model_pos[v * 4 + 1]);
        staging.push_back(model_pos[v * 4 + 2]);
        staging.push_back((float)slot);
        if (model_nrm != nullptr) {
            staging.push_back(model_nrm[v * 3 + 0]);
            staging.push_back(model_nrm[v * 3 + 1]);
            staging.push_back(model_nrm[v * 3 + 2]);
        } else {
            staging.push_back(0.0f); staging.push_back(0.0f); staging.push_back(0.0f);
        }
        staging.push_back(0.0f);
        staging.insert(staging.end(), src + 4, src + stride);
    }
}

/* ---- the decal clip (draw_triangles' three stencil passes) -------------------
 * GE_DEC_CLIP=0 turns it off; GE_DEC_TOL=<world units> is the depth window
 * behind the decal (default 8). Read once per backend. */
struct GfxDecalClipKnobs {
    int on;
    float tol;
};
static inline const GfxDecalClipKnobs& gfx_decal_clip_knobs(void) {
    static GfxDecalClipKnobs k = { -1, 8.0f };
    if (k.on < 0) {
        const char* e = getenv("GE_DEC_CLIP");
        k.on = (e == NULL || e[0] != '0') ? 1 : 0;
        e = getenv("GE_DEC_TOL");
        if (e != NULL && atof(e) > 0.0) k.tol = (float)atof(e);
    }
    return k;
}

/* The mark pass's copy of a decal batch: every vertex pushed `tol` world units
 * AWAY from the eye. b is the projection's z/w intercept and d the pull
 * gfx_sp_tri1 already applied toward the eye (it leaves near-plane vertices,
 * w <= 4d, unpulled). nv vertices of buf_vbo_len / nv floats, w at [3], z at
 * [2]. The arithmetic is the depth test's other half: keep it as written. */
static inline void gfx_decal_push(std::vector<float>& pushed, const float* buf_vbo, size_t buf_vbo_len, size_t nv,
                                  float b, float d, float tol) {
    const size_t stride = buf_vbo_len / nv;
    pushed.assign(buf_vbo, buf_vbo + buf_vbo_len);
    for (size_t i = 0; i < nv; i++) {
        float* v = &pushed[i * stride];
        const float w = v[3];
        const float dv = (w > 4.0f * d) ? d : 0.0f;
        if (w - dv > 1.0f) {
            v[2] -= b * tol * w / ((w - dv) * (w - dv + tol));
        }
    }
}

#endif /* GFX_BACKEND_COMMON_H */
