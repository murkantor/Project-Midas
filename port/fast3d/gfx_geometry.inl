/* gfx_geometry.inl - RSP matrices, lighting directions and gfx_sp_vertex.
 * Part of gfx_pc.cpp's translation unit. */

static void gfx_normalize_vector(float v[3]) {
    float s = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    v[0] /= s;
    v[1] /= s;
    v[2] /= s;
}

static void gfx_transposed_matrix_mul(float res[3], const float a[3], const float b[4][4]) {
    res[0] = a[0] * b[0][0] + a[1] * b[0][1] + a[2] * b[0][2];
    res[1] = a[0] * b[1][0] + a[1] * b[1][1] + a[2] * b[1][2];
    res[2] = a[0] * b[2][0] + a[1] * b[2][1] + a[2] * b[2][2];
}

/* A signed-byte direction (a light's or a vertex normal's) taken through the
 * transpose of modelview `mv` and normalised. */
static void calculate_normal_dir(const signed char dir[3], const float mv[4][4], float coeffs[3]) {
    const float light_dir[3] = { dir[0] / 127.f, dir[1] / 127.f, dir[2] / 127.f };

    gfx_transposed_matrix_mul(coeffs, light_dir, mv);
    gfx_normalize_vector(coeffs);
}

static void calculate_normal_dir(const Light_t* light, float coeffs[3]) {
    calculate_normal_dir(light->dir, rsp.modelview_matrix_stack[rsp.modelview_matrix_stack_size - 1], coeffs);
}

static void gfx_matrix_mul(float res[4][4], const float a[4][4], const float b[4][4]) {
    float tmp[4][4];
    for (int i = 0; i < 4; i++) {
        for (int j = 0; j < 4; j++) {
            tmp[i][j] = a[i][0] * b[0][j] + a[i][1] * b[1][j] + a[i][2] * b[2][j] + a[i][3] * b[3][j];
        }
    }
    memcpy(res, tmp, sizeof(tmp));
}

static void gfx_sp_matrix(uint8_t parameters, const int32_t* addr) {
    if (roc_capturing != nullptr && roc_capturing_kind == 0) {
        roc_capture_bad = true; /* room cache: one MP matrix per list (parts re-run their MTX in the walk) */
        roc_capture_bad_why = "matrix load in a room list";
    }
    roc_mtx_gen++; /* parts: a draw never spans two matrices (thirty-eighth build) */
    if (parameters & G_MTX_PROJECTION) {
        ge_state_serial++; /* the decal pull derives from P */
        rsp_p_gen++;       /* the deferred-XLU eye-space constants derive from P */
    }
    float matrix[4][4];
    extern uint32_t num_dls;

    // Original GBI: fixed point matrices
    for (int i = 0; i < 4; i++) {
        for (int j = 0; j < 4; j += 2) {
            int32_t int_part = addr[i * 2 + j / 2];
            uint32_t frac_part = addr[8 + i * 2 + j / 2];
            matrix[i][j] = (int32_t)((int_part & 0xffff0000) | (frac_part >> 16)) / 65536.0f;
            matrix[i][j + 1] = (int32_t)((int_part << 16) | (frac_part & 0xffff)) / 65536.0f;
        }
    }

    {
        /* GE bring-up (GE_DUMP_MTX=<task>): print every matrix load for a
         * two-task window starting at <task> - diagnosing garbage joint
         * transforms (e.g. drawjointlist models clipping off-screen). */
        static long dumpmtx = -2;
        if (dumpmtx == -2) {
            const char* e = getenv("GE_DUMP_MTX");
            dumpmtx = e ? atol(e) : -1;
        }
        if (dumpmtx >= 0 && num_dls >= (uint32_t)dumpmtx && num_dls <= (uint32_t)dumpmtx + 1) {
            fprintf(stderr,
                    "gfx: mtx task=%u param=%02x diag=(%.3f,%.3f,%.3f,%.3f) trans=(%.1f,%.1f,%.1f,%.1f)\n",
                    (unsigned)num_dls, parameters,
                    matrix[0][0], matrix[1][1], matrix[2][2], matrix[3][3],
                    matrix[3][0], matrix[3][1], matrix[3][2], matrix[3][3]);
        }
    }

    if (parameters & G_MTX_PROJECTION) {
        if (parameters & G_MTX_LOAD) {
            memcpy(rsp.P_matrix, matrix, sizeof(matrix));
        } else {
            gfx_matrix_mul(rsp.P_matrix, matrix, rsp.P_matrix);
        }
    } else { // G_MTX_MODELVIEW
        if ((parameters & G_MTX_PUSH) && rsp.modelview_matrix_stack_size < 11) {
            ++rsp.modelview_matrix_stack_size;
            if (!(parameters & G_MTX_LOAD)) { /* a load overwrites the new top anyway */
                memcpy(rsp.modelview_matrix_stack[rsp.modelview_matrix_stack_size - 1],
                       rsp.modelview_matrix_stack[rsp.modelview_matrix_stack_size - 2], sizeof(matrix));
            }
        }
        if (parameters & G_MTX_LOAD) {
            memcpy(rsp.modelview_matrix_stack[rsp.modelview_matrix_stack_size - 1], matrix, sizeof(matrix));
        } else {
            gfx_matrix_mul(rsp.modelview_matrix_stack[rsp.modelview_matrix_stack_size - 1], matrix,
                           rsp.modelview_matrix_stack[rsp.modelview_matrix_stack_size - 1]);
        }
        rsp.lights_changed = 1;
    }
    gfx_matrix_mul(rsp.MP_matrix, rsp.modelview_matrix_stack[rsp.modelview_matrix_stack_size - 1], rsp.P_matrix);
}

static void gfx_sp_pop_matrix(uint32_t count) {
    roc_mtx_gen++;
    int top = -1; /* the last non-empty top reached: MP follows that one */
    while (count--) {
        if (rsp.modelview_matrix_stack_size > 0) {
            --rsp.modelview_matrix_stack_size;
            if (rsp.modelview_matrix_stack_size > 0) {
                top = rsp.modelview_matrix_stack_size - 1;
            }
        }
    }
    if (top >= 0) {
        gfx_matrix_mul(rsp.MP_matrix, rsp.modelview_matrix_stack[top], rsp.P_matrix);
    }
}

/* twenty-seventh build: one multiply instead of a multiply and a divide per
 * vertex; the ratio moves only with the aspect mode (ulp-level difference
 * from the two-step form). The cache is shared with gfx_sp_vertex, which
 * fetches k once per G_VTX. */
static float ge_aspect_k_scale = 0.0f, ge_aspect_k_ratio = 0.0f, ge_aspect_k = 1.0f;
static inline float gfx_aspect_k(void) {
    if (ge_aspect_k_scale != rsp.aspect_scale || ge_aspect_k_ratio != s_GePresentAspect) {
        ge_aspect_k_scale = rsp.aspect_scale;
        ge_aspect_k_ratio = s_GePresentAspect;
        ge_aspect_k = ge_aspect_k_ratio != 0.0f ? ge_aspect_k_scale / ge_aspect_k_ratio : 0.0f;
    }
    return ge_aspect_k;
}

static float gfx_adjust_x_for_aspect_ratio(float x, float w = 1.f) {
    if (fbActive) {
        return x;
    } else {
        const float k = gfx_aspect_k();
        return (rsp.aspect_ofs * w + x) * k;
    }
}

static void gfx_adjust_width_height_for_scale(uint32_t& width, uint32_t& height) {
    width = std::round(width * RATIO_Y);
    height = std::round(height * RATIO_Y);
    if (width == 0) {
        width = 1;
    }
    if (height == 0) {
        height = 1;
    }
}

/* GE bring-up (GE_FOG_STATS=1): 1Hz fog-curve probe - prints the farthest
 * fogged vertex (max z/w) and its pre-clamp fog so the fog-vs-cull-radius
 * calibration can be read off a run instead of derived. */
static void ge_dbg_fog_curve(float z, float w, float winv, float fog_z) {
    static float maxzw = -2.0f, fogatmax;
    static uint32_t fogverts;
    float zw = z * winv;
    static float watmax;
    if (w > 0.001f && zw > maxzw) {
        maxzw = zw;
        fogatmax = fog_z;
        watmax = w;
    }
    if (++fogverts >= 20000) {
        fprintf(stderr, "fog: mul=%d off=%d maxzw=%f fog@max=%f w@max=%f\n",
                rsp.fog_mul, rsp.fog_offset, maxzw, fogatmax, watmax);
        fflush(stderr);
        fogverts = 0;
        maxzw = -2.0f;
    }
}

static void gfx_sp_vertex(size_t n_vertices, size_t dest_index, const Vtx* vertices) {
    SUPPORT_CHECK(n_vertices <= MAX_VERTICES);

    /* Loop invariants, read once per G_VTX (the same values the per-vertex
     * code read before: nothing below writes them). The MP copy matters:
     * with -fno-strict-aliasing every store into rsp.loaded_vertices made the
     * compiler reload rsp.MP_matrix for the next vertex. */
    float mp[4][4];
    memcpy(mp, rsp.MP_matrix, sizeof(mp));
    if (s_GeVtxScale != 1.0f) {   /* an HD model's finer vertex unit (G_NOOP 0x48) */
        for (int r = 0; r < 3; r++) {
            for (int c = 0; c < 4; c++) {
                mp[r][c] *= s_GeVtxScale;
            }
        }
    }
#ifdef GE_VTX_SSE
    const __m128 mp0 = _mm_loadu_ps(mp[0]), mp1 = _mm_loadu_ps(mp[1]), mp2 = _mm_loadu_ps(mp[2]), mp3 = _mm_loadu_ps(mp[3]);
#endif
    const uint32_t geometry_mode = rsp.geometry_mode;
    const bool aspect_on = !fbActive;
    const float aspect_k = aspect_on ? gfx_aspect_k() : 0.0f;
    const float aspect_ofs = rsp.aspect_ofs;
    const uint16_t tsf_s = rsp.texture_scaling_factor.s, tsf_t = rsp.texture_scaling_factor.t;
    /* the fog curve's int16 registers as floats (exact, as the per-vertex
     * conversion was) */
    const float fog_mul_f = (float)rsp.fog_mul, fog_offset_f = (float)rsp.fog_offset;
    static int s_dbg_shadewhite = -1, s_dbg_vtxwhite = -1, s_dbg_fogstats = -1;
    if (s_dbg_shadewhite < 0) {
        s_dbg_fogstats = getenv("GE_FOG_STATS") != NULL;
        /* GE bring-up (GE_SHADE_WHITE=1): force lit shade to full white - A/B
         * splits "chr models render black" between broken lighting (turn
         * textured) and broken texture binding (stay black). */
        s_dbg_shadewhite = getenv("GE_SHADE_WHITE") != NULL;
        /* diagnostic (GE_VTXWHITE=1): force unlit vertex colors to white -
         * splits "texture is tinted" from "shade is tinted" (used to find the
         * blue Depot floor bug) */
        s_dbg_vtxwhite = getenv("GE_VTXWHITE") != NULL;
    }
    if ((geometry_mode & G_LIGHTING) && rsp.lights_changed && n_vertices > 0) {
        for (int i = 0; i < rsp.current_num_lights - 1; i++) {
            calculate_normal_dir(&rsp.current_lights[i], rsp.current_lights_coeffs[i]);
        }
        if (rsp.lookat_enabled) {
            calculate_normal_dir(&rsp.lookat[0], rsp.current_lookat_coeffs[0]);
            calculate_normal_dir(&rsp.lookat[1], rsp.current_lookat_coeffs[1]);
        }
        rsp.lights_changed = false;
    }
    int num_dir_lights = 0;
    float light_coeffs[MAX_LIGHTS][3];
    int light_col[MAX_LIGHTS][3];
    int amb_r = 0, amb_g = 0, amb_b = 0;
    if (geometry_mode & G_LIGHTING) {
        num_dir_lights = rsp.current_num_lights - 1;
        if (num_dir_lights > MAX_LIGHTS) {
            num_dir_lights = MAX_LIGHTS;
        }
        for (int i = 0; i < num_dir_lights; i++) {
            light_coeffs[i][0] = rsp.current_lights_coeffs[i][0];
            light_coeffs[i][1] = rsp.current_lights_coeffs[i][1];
            light_coeffs[i][2] = rsp.current_lights_coeffs[i][2];
            light_col[i][0] = rsp.current_lights[i].col[0];
            light_col[i][1] = rsp.current_lights[i].col[1];
            light_col[i][2] = rsp.current_lights[i].col[2];
        }
        amb_r = rsp.current_lights[rsp.current_num_lights - 1].col[0];
        amb_g = rsp.current_lights[rsp.current_num_lights - 1].col[1];
        amb_b = rsp.current_lights[rsp.current_num_lights - 1].col[2];
    }

    if (roc_capturing != nullptr) { /* retained cache: model space + normal survive */
        const uint32_t rel = roc_mtx_gen - roc_capture_gen0;
        const uint8_t gen = rel < 255u ? (uint8_t)rel : 255u;
        for (size_t i = 0, slot = dest_index; i < n_vertices; i++, slot++) {
            const Vtx_t* v = &vertices[i].v;
            const Vtx_tn* vn = &vertices[i].n;
            roc_slot_loaded[slot] = 1;
            roc_slot_gen[slot] = gen;
            roc_model_pos[slot][0] = v->ob[0];
            roc_model_pos[slot][1] = v->ob[1];
            roc_model_pos[slot][2] = v->ob[2];
            roc_model_nrm[slot][0] = vn->n[0] / 127.0f;
            roc_model_nrm[slot][1] = vn->n[1] / 127.0f;
            roc_model_nrm[slot][2] = vn->n[2] / 127.0f;
        }
    }

    const bool xray_on = s_XrayOn;
    const uint8_t fog_flat = rdp.fog_color.a; /* the fog factor of a vertex outside G_FOG */
    for (size_t i = 0; i < n_vertices; i++, dest_index++) {
        // GE uses the stock 16-byte F3D Vtx union: Vtx_t (colors) / Vtx_tn
        // (normals) share the position/flag/texcoord layout; bytes 12..15 are
        // RGBA when unlit and normal[3]+alpha when lit. No PD vertex-color
        // palette indirection.
        const Vtx_t* v = &vertices[i].v;
        const Vtx_tn* vn = &vertices[i].n;
        struct LoadedVertex* d = &rsp.loaded_vertices[dest_index];

        const float ox = v->ob[0], oy = v->ob[1], oz = v->ob[2];
#ifdef GE_VTX_SSE
        /* lane j = ((ox * mp[0][j] + oy * mp[1][j]) + oz * mp[2][j]) + mp[3][j],
         * the scalar expression's own order (no FMA either way) */
        float clip[4];
        _mm_storeu_ps(clip, _mm_add_ps(_mm_add_ps(_mm_add_ps(_mm_mul_ps(_mm_set1_ps(ox), mp0), _mm_mul_ps(_mm_set1_ps(oy), mp1)),
                                                  _mm_mul_ps(_mm_set1_ps(oz), mp2)),
                                       mp3));
        float x = clip[0];
        float y = clip[1];
        float z = clip[2];
        float w = clip[3];
#else
        float x = ox * mp[0][0] + oy * mp[1][0] + oz * mp[2][0] + mp[3][0];
        float y = ox * mp[0][1] + oy * mp[1][1] + oz * mp[2][1] + mp[3][1];
        float z = ox * mp[0][2] + oy * mp[1][2] + oz * mp[2][2] + mp[3][2];
        float w = ox * mp[0][3] + oy * mp[1][3] + oz * mp[2][3] + mp[3][3];
#endif

        if (aspect_on) { /* gfx_adjust_x_for_aspect_ratio(x, w) */
            x = (aspect_ofs * w + x) * aspect_k;
        }

        short U = v->tc[0] * tsf_s >> 16;
        short V = v->tc[1] * tsf_t >> 16;

        if (geometry_mode & G_LIGHTING) {
            int r = amb_r;
            int g = amb_g;
            int b = amb_b;

            for (int i = 0; i < num_dir_lights; i++) {
                float intensity = 0;
                intensity += vn->n[0] * light_coeffs[i][0];
                intensity += vn->n[1] * light_coeffs[i][1];
                intensity += vn->n[2] * light_coeffs[i][2];
                intensity /= 127.0f;
                if (intensity > 0.0f) {
                    r += intensity * light_col[i][0];
                    g += intensity * light_col[i][1];
                    b += intensity * light_col[i][2];
                }
            }

            d->color.r = r > 255 ? 255 : r;
            d->color.g = g > 255 ? 255 : g;
            d->color.b = b > 255 ? 255 : b;

            if (s_dbg_shadewhite) {
                d->color.r = d->color.g = d->color.b = 255;
            }

            if (geometry_mode & G_TEXTURE_GEN) {
                float dotx = 0, doty = 0;
                if (rsp.lookat_enabled) {
                    dotx += vn->n[0] * rsp.current_lookat_coeffs[0][0];
                    dotx += vn->n[1] * rsp.current_lookat_coeffs[0][1];
                    dotx += vn->n[2] * rsp.current_lookat_coeffs[0][2];
                    doty += vn->n[0] * rsp.current_lookat_coeffs[1][0];
                    doty += vn->n[1] * rsp.current_lookat_coeffs[1][1];
                    doty += vn->n[2] * rsp.current_lookat_coeffs[1][2];
                    dotx /= 127.0f;
                    doty /= 127.0f;
                } else {
                    float tvcn[3];
                    calculate_normal_dir(vn->n, rsp.modelview_matrix_stack[rsp.modelview_matrix_stack_size - 1], tvcn);
                    dotx = tvcn[0];
                    doty = tvcn[1];
                }

                dotx = clampf(dotx, -1.0f, 1.0f);
                doty = clampf(doty, -1.0f, 1.0f);

                if (geometry_mode & G_TEXTURE_GEN_LINEAR) {
                    // Not sure exactly what formula we should use to get accurate values
                    dotx = acosf(-dotx) /* M_PI */ / 4.0f;
                    doty = acosf(-doty) /* M_PI */ / 4.0f;
                } else {
                    dotx = (dotx + 1.0f) / 4.0f;
                    doty = (doty + 1.0f) / 4.0f;
                }

                U = (int32_t)(dotx * rsp.texture_scaling_factor.s);
                V = (int32_t)(doty * rsp.texture_scaling_factor.t);
            }
        } else {
            d->color.r = v->cn[0];
            d->color.g = v->cn[1];
            d->color.b = v->cn[2];
            if (s_dbg_vtxwhite) {
                d->color.r = d->color.g = d->color.b = 255;
            }
        }

        d->u = U;
        d->v = V;

        if (xray_on && w > s_XrayPull + 1.0f) {
            /* G_XRAY_EXT: the vertex pulled s_XrayPull view units toward the
             * eye along its ray (same spot on screen, nearer depth), so the
             * GREATER test leaves a limb behind the body's own other limb
             * alone and only tints what a wall hides */
            const float s = (w - s_XrayPull) / w;
            x *= s;
            y *= s;
            z += rsp.P_matrix[2][2] * s_XrayPull;
            w -= s_XrayPull;
        }

        // trivial clip rejection: CLIP_LEFT 1, CLIP_RIGHT 2, CLIP_BOTTOM 4, CLIP_TOP 8
        // (no CLIP_NEAR 16: z < -w is left to the GPU), CLIP_FAR 32 - as flags, no branches
        /* FAR PLANE: the flag is always computed, but whether an
         * all-three-past-far triangle is rejected is decided per draw in
         * gfx_sp_tri1, depending on the blender mode. On the GL side the
         * triangle draws with GL_DEPTH_CLAMP and a depth range capped just
         * inside the cleared 1.0, so clamped far fragments survive the GL_LESS
         * opaque test (gfx_opengl_set_depth_range). */
        d->clip_rej = (uint8_t)((x < -w ? 1 : 0) | (x > w ? 2 : 0) | (y < -w ? 4 : 0) | (y > w ? 8 : 0)
                                | (z > w ? 32 : 0)); // CLIP_FAR is conditional - masked in gfx_sp_tri1

        d->x = x;
        d->y = y;
        d->z = z;
        d->w = w;

        if (geometry_mode & G_FOG) {
            if (fabsf(w) < 0.001f) {
                // To avoid division by zero
                w = 0.001f;
            }

            float winv = 1.0f / w;
            if (winv < 0.0f) {
                winv = std::numeric_limits<int16_t>::max();
            }

            /* GE fog is the raw z/w register form: alpha = clamp(z_ndc *
             * fog_mul + fog_offset) with z_ndc in [-1,1], the documented
             * gSPFogPosition contract given the standard 0x1FF viewport z GE
             * uses (player.c). Props fog separately via the CPU shade tint
             * (fogGetPropDistColor), which evaluates the same curve; see
             * docs/port/fog-and-distance.md. */
            float fog_z = z * winv * fog_mul_f + fog_offset_f;

            d->fog = clampf(fog_z, 0.f, 255.f);

            if (s_dbg_fogstats) {
                ge_dbg_fog_curve(z, w, winv, fog_z);
            }
        } else {
            d->fog = fog_flat;
        }

        d->color.a = v->cn[3]; // aliases n.a on the lit path; can be required for SHADE_ALPHA even if fog is enabled
    }
}

static inline int gfx_lod_tile_offset(const int i) {
    if (gfx_detail_textures_enabled)
        return ((rdp.tex_lod && !rdp.tex_detail) ? 0 : i);
    return (rdp.tex_lod ? rdp.tex_detail : i);
}

/* GE bring-up (GE_GFX_STATS=1): per-frame triangle accounting so an
 * invisible model can be classified: submitted vs clip-rejected vs
 * backface-culled vs handed to the rasterizer. Printed from gfx_run.
 * ge_dbg0..2 are free-form counters game code can bump (PC-gated) to
 * trace where a draw path dies without stdio access. */
extern "C" {
unsigned ge_tris_submitted, ge_tris_cliprej, ge_tris_culled, ge_tris_drawn;
unsigned ge_dbg0, ge_dbg1, ge_dbg2;
}

extern "C" int ge_sky_tri_active;  /* defined with gfx_rdp_triangle below */
static int ge_sky_persw_active;     /* gfx_rdp_triangle: cells carry real clip W -> shade must stay screen-linear (SHADER_OPT_NOPERSP_SHADE) */
static int ge_sky_pixdiv_active;    /* gfx_rdp_triangle: the fragment divides by 1/W (SHADER_OPT_GE_SKY_PIXDIV); the vertex u,v arrive as u*q, v*q */
static float ge_sky_q[3];           /* ...and this is q for the three vertices of the triangle being submitted, in argument order */

/* GE_FARCLIP mode: 2 (unset, default) = console far behaviour gated on fog:
 * fogless draws far-clip (all-out triangles rejected here, spanning triangles
 * cut by the SHADER_OPT_GE_FARCLIP fragment discard), while fog-blended draws
 * rasterise past far at saturated fog. 1 = always reject all-out triangles, 0 =
 * never reject and never discard. */
static int gfx_ge_farclip_mode(void) {
    static int mode = -1;
    if (mode < 0) {
        const char* e = getenv("GE_FARCLIP");
        mode = (e == NULL) ? 2 : ((e[0] != '0') ? 1 : 0);
    }
    return mode;
}
