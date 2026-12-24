/* gfx_debug.inl - gfx_sp_tri1's and gfx_run_dl's env-gated diagnostic probes.
 *
 * Included by gfx_tri.inl just before gfx_sp_tri1 (it reads gfx_pc's statics:
 * rsp, rdp, rendering_state, the deferred-XLU tables). Each probe is the block
 * that used to sit inline in the triangle path, moved here unchanged; every
 * one is inert unless its environment variable is set, so gfx_sp_tri1 calls
 * them only when ge_dbg_tri_on says at least one of the variables exists. */

static const char* const ge_dbg_tri_vars[] = {
    "GE_GFX_STATS", "GE_FARDBG", "GE_NDCPROBE", "GE_FOG_STATS", "GE_LIGHTDBG", "GE_RECTCLAMPDBG", "GE_XHAIRDBG",
    "GE_TRACE_TEXADDR", "GE_TRACE_TEXNUM", "GE_DEC_TRACE", "GE_XLU_CENSUS", "GE_DXLU_TRACE",
};
static bool ge_dbg_tri_scan(void) {
    for (const char* name : ge_dbg_tri_vars) {
        if (getenv(name) != NULL) {
            return true;
        }
    }
    return false;
}
/* read once, when the first triangle arrives (each probe still reads its own
 * variable on first use, as before) */
static bool ge_dbg_tri_on = false;
static bool ge_dbg_tri_scanned = false;

static void ge_dbg_cliprej(const struct LoadedVertex* v1, const struct LoadedVertex* v2, const struct LoadedVertex* v3) {
    /* GE bring-up (GE_GFX_STATS): sample the first rejected tris
     * per task - which plane(s) and where the verts actually
     * land. Diagnosing whole-model clip rejection. */
    static int dump = -1;
    portEnvSet("GE_GFX_STATS", &dump);
    if (dump && (ge_tris_cliprej <= 2 ||
                 (ge_tris_cliprej >= 100 && ge_tris_cliprej <= 102))) {
        fprintf(stderr,
                "gfx: cliprej flags=%x/%x/%x v1=(%.1f,%.1f,%.1f,%.1f) v2=(%.1f,%.1f,%.1f,%.1f) v3=(%.1f,%.1f,%.1f,%.1f)\n",
                v1->clip_rej, v2->clip_rej, v3->clip_rej,
                v1->x, v1->y, v1->z, v1->w, v2->x, v2->y, v2->z, v2->w,
                v3->x, v3->y, v3->z, v3->w);
    }
}

static void ge_dbg_far(const struct LoadedVertex* v1, const struct LoadedVertex* v2, const struct LoadedVertex* v3) {
    /* GE_FARDBG=1: census of triangles drawn entirely past the far plane (z/w
     * > 1 on all three verts), which are the ones the far-clip change now
     * rasterises. It prints one line per unique state (fog inputs and
     * per-vertex fog alphas) to catch beyond-far draws that are not saturated
     * to the fog colour. */
    static int fardbg = -1;
    portEnvSet("GE_FARDBG", &fardbg);
    if (fardbg && v1->w > 0.001f && v2->w > 0.001f && v3->w > 0.001f &&
        v1->z > v1->w && v2->z > v2->w && v3->z > v3->w) {
        static uint64_t seen[32];
        static int nseen;
        uint64_t sig = ((uint64_t)rdp.other_mode_l << 32) |
                       ((rsp.geometry_mode & G_FOG) ? 1u : 0u) |
                       ((uint64_t)rdp.fog_color.a << 8) | ((uint64_t)rdp.fog_color.r << 16);
        int k;
        for (k = 0; k < nseen; k++) if (seen[k] == sig) break;
        if (k == nseen && nseen < 32) {
            seen[nseen++] = sig;
            fprintf(stderr,
                    "fardbg: omode_l=%08x omode_h=%08x geomfog=%d fogmul=%d fogoff=%d fogcol=(%d,%d,%d,%d) cc=%016llx zw=(%.3f,%.3f,%.3f) va=(%d,%d,%d) ndc=(%.2f,%.2f)(%.2f,%.2f)(%.2f,%.2f)\n",
                    rdp.other_mode_l, rdp.other_mode_h, (rsp.geometry_mode & G_FOG) ? 1 : 0,
                    (int)rsp.fog_mul, (int)rsp.fog_offset,
                    rdp.fog_color.r, rdp.fog_color.g, rdp.fog_color.b, rdp.fog_color.a,
                    (unsigned long long)rdp.combine_mode,
                    v1->z / v1->w, v2->z / v2->w, v3->z / v3->w,
                    (int)v1->fog, (int)v2->fog, (int)v3->fog,
                    v1->x / v1->w, v1->y / v1->w, v2->x / v2->w, v2->y / v2->w, v3->x / v3->w, v3->y / v3->w);
            fflush(stderr);
        }
    }
}

static void ge_dbg_ndcprobe(const struct LoadedVertex* v1, const struct LoadedVertex* v2, const struct LoadedVertex* v3) {
    /* GE_NDCPROBE=x0,x1,y0,y1 (diag): log EVERY rasterised tri whose NDC
     * bbox lies inside the region - identify a mystery surface on screen
     * (Jungle olive band hunt). Opaque and XLU alike, once per unique
     * state+texture per run. */
    static float pr[4];
    static int probe = -1;
    if (probe < 0) {
        const char* e = getenv("GE_NDCPROBE");
        probe = 0;
        if (e && sscanf(e, "%f,%f,%f,%f", &pr[0], &pr[1], &pr[2], &pr[3]) == 4) {
            probe = 1;
        }
    }
    static long probefrom = -1;
    if (probefrom < 0) {
        const char* e = getenv("GE_NDCPROBE_FROM");
        probefrom = (e && e[0]) ? atol(e) : 0;
    }
    {
        extern uint32_t num_dls;
        if (probe && (long)num_dls < probefrom) {
            return;
        }
    }
    if (probe && v1->w > 0.001f && v2->w > 0.001f && v3->w > 0.001f) {
        float bx0 = 1e30f, bx1 = -1e30f, by0 = 1e30f, by1 = -1e30f;
        const struct LoadedVertex* vv[3] = { v1, v2, v3 };
        for (int k = 0; k < 3; k++) {
            const float sx = vv[k]->x / vv[k]->w, sy = vv[k]->y / vv[k]->w;
            if (sx < bx0) bx0 = sx;
            if (sx > bx1) bx1 = sx;
            if (sy < by0) by0 = sy;
            if (sy > by1) by1 = sy;
        }
        static int loose = -1;
        static float wmax = 0.0f;
        if (loose < 0) {
            const char* e = getenv("GE_NDCPROBE_LOOSE");
            loose = (e && e[0] != '0') ? 1 : 0;
            e = getenv("GE_NDCPROBE_WMAX");
            wmax = e ? (float)atof(e) : 0.0f;
        }
        bool hit;
        if (loose) {
            hit = !(bx1 < pr[0] || bx0 > pr[1] || by1 < pr[2] || by0 > pr[3]);
        } else {
            hit = bx0 >= pr[0] && bx1 <= pr[1] && by0 >= pr[2] && by1 <= pr[3];
        }
        if (hit && wmax > 0.0f && (v1->w > wmax || v2->w > wmax || v3->w > wmax)) {
            hit = false;
        }
        if (hit) {
            static uint64_t seen[64];
            static int nseen;
            const void* ta = rendering_state.textures[0] ? (void*)rendering_state.textures[0]->first.texture_addr : NULL;
            uint64_t sig = ((uint64_t)rdp.other_mode_l << 32) ^ (uint64_t)(uintptr_t)ta;
            int k;
            for (k = 0; k < nseen; k++) if (seen[k] == sig) break;
            if (k == nseen && nseen < 64) {
                seen[nseen++] = sig;
                fprintf(stderr,
                        "ndcprobe: omode_l=%08x omode_h=%08x cc=%016llx geom=%08x tex=%p fmt=%d siz=%d tlut=%d w=(%.1f %.1f %.1f) z/w=(%.3f %.3f %.3f) ndc=(%.3f,%.3f)(%.3f,%.3f)(%.3f,%.3f) rgba0=%02x%02x%02x%02x\n",
                        rdp.other_mode_l, rdp.other_mode_h, (unsigned long long)rdp.combine_mode, rsp.geometry_mode, ta,
                        rdp.texture_tile[rdp.first_tile_index].fmt, rdp.texture_tile[rdp.first_tile_index].siz,
                        (int)((rdp.other_mode_h >> G_MDSFT_TEXTLUT) & 3),
                        v1->w, v2->w, v3->w, v1->z / v1->w, v2->z / v2->w, v3->z / v3->w,
                        v1->x / v1->w, v1->y / v1->w, v2->x / v2->w, v2->y / v2->w, v3->x / v3->w, v3->y / v3->w,
                        v1->color.r, v1->color.g, v1->color.b, v1->color.a);
                fflush(stderr);
            }
        }
    }
}

static void ge_dbg_fogcov(bool use_fog) {
    /* GE_FOG_STATS=1: fog-coverage census of draws where the RSP computed fog
     * (G_FOG geometry) but the blender check drops it, and vice versa. It
     * logs each unique other_mode_l once per direction. */
    static int fogstats = -1;
    portEnvSet("GE_FOG_STATS", &fogstats);
    if (fogstats) {
        static uint32_t seen[16];
        static int seencount = 0;
        uint32_t sig = (rdp.other_mode_l & 0xFFFF0000u) | ((rsp.geometry_mode & G_FOG) ? 1 : 0) | (use_fog ? 2 : 0);
        bool logged = false;
        for (int si = 0; si < seencount; si++) {
            if (seen[si] == sig) { logged = true; break; }
        }
        if (!logged && seencount < 16) {
            seen[seencount++] = sig;
            if (((sig & 1) && !(sig & 2)) || (!(sig & 1) && (sig & 2))) {
                fprintf(stderr, "fogcov: other_mode_l=%08x geomfog=%d blenderfog=%d\n",
                        rdp.other_mode_l, (sig & 1) ? 1 : 0, (sig & 2) ? 1 : 0);
                fflush(stderr);
            }
        }
    }
}

static void ge_dbg_light_cvgsel(bool use_alpha, bool texture_edge, bool alpha_cvg_sel, const struct LoadedVertex* v1) {
    /* GE_LIGHTDBG: census of the modes the rule touches, each once */
    static int ldbg2 = -1;
    portEnvSet("GE_LIGHTDBG", &ldbg2);
    if (ldbg2 && use_alpha && !texture_edge && (rdp.other_mode_l & ALPHA_CVG_SEL) != 0) {
        static uint32_t seen[64];
        static int nseen;
        int k;
        for (k = 0; k < nseen; k++) if (seen[k] == rdp.other_mode_l) break;
        if (k == nseen && nseen < 64) {
            /* g_PortFramesPumped: extern "C" at file scope */
            seen[nseen++] = rdp.other_mode_l;
            fprintf(stderr, "lightdbg: cvgsel-mode omode_l=%08x omode_h=%08x cc=%016llx amux=%d geom=%08x tile0fmt=%d siz=%d -> %s frame=%u ndc=(%.2f,%.2f) c1a=%02x\n",
                    rdp.other_mode_l, rdp.other_mode_h, (unsigned long long)rdp.combine_mode,
                    (int)((rdp.other_mode_l >> 24) & 3), rsp.geometry_mode,
                    rdp.texture_tile[rdp.first_tile_index].fmt, rdp.texture_tile[rdp.first_tile_index].siz,
                    alpha_cvg_sel ? "OPAQUE" : "blend", g_PortFramesPumped,
                    v1->w != 0.0f ? v1->x / v1->w : 0.0f, v1->w != 0.0f ? v1->y / v1->w : 0.0f, v1->color.a);
        }
    }
}

static void ge_dbg_light_tri(bool use_alpha, bool texture_edge, bool alpha_threshold, bool use_fog, bool use_noise, bool use_2cyc,
                             const struct LoadedVertex* v1, const struct LoadedVertex* v2, const struct LoadedVertex* v3) {
    /* GE_LIGHTDBG: trace the RDP state applied to darkened light-fixture
     * vertices (cn = colour>>2, alpha 0x3f after one break). Keyed on the
     * exact post-darken alpha so only the broken fixture's tris log. */
    static int ldbg = -1;
    static int ldbg_n = 0;
    if (ldbg < 0) ldbg = getenv("GE_LIGHTDBG") != NULL;
    if (ldbg && ldbg_n < 40 &&
        (v1->color.a == 0x3f || v2->color.a == 0x3f || v3->color.a == 0x3f)) {
        ldbg_n++;
        fprintf(stderr,
                "lightdbg: tri omode_l=%08x omode_h=%08x cc=%016llx use_alpha=%d texedge=%d athresh=%d fog=%d noise=%d 2cyc=%d "
                "c1=(%02x %02x %02x %02x) c2=(%02x %02x %02x %02x) c3=(%02x %02x %02x %02x) fog1=%d geom=%08x tile0fmt=%d siz=%d\n",
                rdp.other_mode_l, rdp.other_mode_h, (unsigned long long)rdp.combine_mode,
                (int)use_alpha, (int)texture_edge, (int)alpha_threshold, (int)use_fog, (int)use_noise, (int)use_2cyc,
                v1->color.r, v1->color.g, v1->color.b, v1->color.a,
                v2->color.r, v2->color.g, v2->color.b, v2->color.a,
                v3->color.r, v3->color.g, v3->color.b, v3->color.a,
                v1->fog, rsp.geometry_mode, rdp.texture_tile[rdp.first_tile_index].fmt, rdp.texture_tile[rdp.first_tile_index].siz);
    }
}

static void ge_dbg_rectclamp(int i, uint32_t tile, const uint32_t tex_width[2], const uint32_t tex_height[2], uint8_t cms, uint8_t cmt) {
    /* GE_RECTCLAMPDBG=1: what each textured rect asked for, once
     * per distinct (texture, span) - the stray-row hunt */
    static int dbg = -1;
    static uintptr_t lastaddr;
    static int32_t last[4];
    if (dbg < 0) {
        dbg = getenv("GE_RECTCLAMPDBG") != NULL;
    }
    if (dbg && rendering_state.textures[i]
        && ((uintptr_t) rendering_state.textures[i]->first.texture_addr != lastaddr
            || last[0] != s_RectUvS0 || last[1] != s_RectUvS1 || last[2] != s_RectUvT0
            || last[3] != s_RectUvT1)) {
        lastaddr = (uintptr_t) rendering_state.textures[i]->first.texture_addr;
        last[0] = s_RectUvS0; last[1] = s_RectUvS1; last[2] = s_RectUvT0; last[3] = s_RectUvT1;
        fprintf(stderr, "gfx: rectclamp tex=%ux%u span s=%d..%d t=%d..%d (texels s=%.2f..%.2f t=%.2f..%.2f) "
                        "tile uls=%d ult=%d cms=%u cmt=%u\n",
                (unsigned) tex_width[i], (unsigned) tex_height[i], (int) s_RectUvS0, (int) s_RectUvS1,
                (int) s_RectUvT0, (int) s_RectUvT1, s_RectUvS0 / 32.0f, s_RectUvS1 / 32.0f,
                s_RectUvT0 / 32.0f, s_RectUvT1 / 32.0f, (int) rdp.texture_tile[tile].uls,
                (int) rdp.texture_tile[tile].ult, (unsigned) cms, (unsigned) cmt);
    }
}

static void ge_dbg_xhair(int i, bool linear_filter, bool mip_filter, const uint32_t tex_width[2], const uint32_t tex_height[2],
                         const ColorCombiner* comb, uint8_t depth_mode, uint32_t tm) {
    /* GE_XHAIRDBG=1: debug print of what decides a 2D sprite's
     * filtering, logged only when it changes, to track down the
     * crosshair blur. */
    static int dbg = -1;
    if (dbg < 0) { const char *e = getenv("GE_XHAIRDBG"); dbg = (e == NULL) ? 0 : (e[0] == '2' ? 2 : (e[0] != '0')); }
    /* =2 also reports non-rect textured draws, in case the
     * crosshair is not going through the texture-rectangle path
     * at all. */
    if (dbg && (s_DrawingRect || dbg == 2)) {
        /* The texture address is part of the change key so each
         * texture's draw prints separately and can be matched
         * against the game side. */
        static int lastlin = -1, lastmip = -1, lastmode = -1, lastlod = -1;
        static const void *lastaddr = NULL;
        const int tf = (int)((rdp.other_mode_h >> G_MDSFT_TEXTFILT) & 3);
        const int lod = (rdp.other_mode_h & G_TL_LOD) ? 1 : 0;
        if ((int)linear_filter != lastlin || (int)mip_filter != lastmip
            || tf != lastmode || lod != lastlod
            || (const void *) rendering_state.textures[i]->first.texture_addr != lastaddr) {
            lastlin = linear_filter; lastmip = mip_filter; lastmode = tf; lastlod = lod;
            lastaddr = (const void *) rendering_state.textures[i]->first.texture_addr;
            printf("ge: xhairdbg: %s linear=%d mip=%d rdp_textfilt=%d G_TL_LOD=%d "
                   "filter_2d=%d texid=%u cached_linear=%d %ux%u fmt=%u\n",
                   s_DrawingRect ? "RECT" : "TRI ",
                   (int) linear_filter, (int) mip_filter, tf, lod, (int) gfx_filter_2d,
                   (unsigned) rendering_state.textures[i]->second.texture_id,
                   (int) rendering_state.textures[i]->second.linear_filter,
                   (unsigned) tex_width[i], (unsigned) tex_height[i],
                   (unsigned) rendering_state.textures[i]->first.fmt);
        }
    }
    /* The crosshair's own draw, in full: a texture rect with a
     * 32x32 fmt=0 texture, logged on any change that could
     * alter how it looks (it only blurred with decals such as
     * bullet holes or smoke on screen). */
    if (dbg && s_DrawingRect && i == 0
        && tex_width[0] == 32 && tex_height[0] == 32
        && rendering_state.textures[0]->first.fmt == 0) {
        static uint32_t lh = 0xFFFFFFFFu, ll = 0xFFFFFFFFu;
        static int ldm = -1, lcc = -1, ltm = -1;
        const int cc = comb ? (int)(comb->shader_id1 & 0xFFFF) : -1;
        if (rdp.other_mode_h != lh || rdp.other_mode_l != ll
            || (int)depth_mode != ldm || cc != lcc || (int)tm != ltm) {
            lh = rdp.other_mode_h; ll = rdp.other_mode_l;
            ldm = depth_mode; lcc = cc; ltm = tm;
            printf("ge: xhairdbg: XHAIR omode_h=%08x omode_l=%08x depth=%d cc=%d tm=%d "
                   "cyc=%d zmode=%d aa=%d linear=%d" "\n",
                   (unsigned) rdp.other_mode_h, (unsigned) rdp.other_mode_l,
                   (int) depth_mode, cc, (int) tm,
                   (int) ((rdp.other_mode_h >> 20) & 3),
                   (int) ((rdp.other_mode_l & ZMODE_DEC) >> 10),
                   (int) ((rdp.other_mode_l & 8) ? 1 : 0),
                   (int) linear_filter);
        }
    }
}

static void ge_dbg_textrace(bool use_alpha, bool texture_edge, bool use_fog,
                            const struct LoadedVertex* v1, const struct LoadedVertex* v2, const struct LoadedVertex* v3) {
    /* GE_TRACE_TEXADDR=hex (diagnostic): trace the RDP state of every
     * tri that samples the texture imported from that source address -
     * combiner, env/prim, geometry mode, vertex colours - so a texture that
     * decodes fine in the upload dump but draws wrong can be read off. */
    static const char* taddr = NULL;
    static int tinit = 0;
    static int tn = 0;
    static long tnum = -1;
    if (!tinit) { tinit = 1; taddr = getenv("GE_TRACE_TEXADDR"); const char* e = getenv("GE_TRACE_TEXNUM"); if (e && e[0]) { tnum = atol(e); taddr = "*"; } }
    if (taddr && taddr[0] && tn < 24) {
        char buf[32];
        const TextureCacheNode* tex0 = rendering_state.textures[0];
        snprintf(buf, sizeof(buf), "%08lx", (unsigned long)(uintptr_t)(tex0 ? tex0->first.texture_addr : NULL));
        if (tex0 && (tnum >= 0 ? ge_texnum_of(tex0->first.texture_addr) == tnum : strstr(buf, taddr) != NULL)) {
            tn++;
            fprintf(stderr,
                    "textrace: addr=%s num=%d omode_l=%08x omode_h=%08x cc=%016llx env=%02x%02x%02x%02x prim=%02x%02x%02x%02x fog=%02x%02x%02x%02x "
                    "geom=%08x use_alpha=%d texedge=%d fogon=%d c1=(%02x %02x %02x %02x) c2=(%02x %02x %02x %02x) c3=(%02x %02x %02x %02x) "
                    "tile0 fmt=%d siz=%d pal=%d lut=%d line=%u masks=%d maskt=%d cms=%d cmt=%d uls=%d lrs=%d ult=%d lrt=%d shifts=%d shiftt=%d\n",
                    buf, ge_texnum_of(tex0->first.texture_addr), rdp.other_mode_l, rdp.other_mode_h, (unsigned long long)rdp.combine_mode,
                    rdp.env_color.r, rdp.env_color.g, rdp.env_color.b, rdp.env_color.a,
                    rdp.prim_color.r, rdp.prim_color.g, rdp.prim_color.b, rdp.prim_color.a,
                    rdp.fog_color.r, rdp.fog_color.g, rdp.fog_color.b, rdp.fog_color.a,
                    rsp.geometry_mode, (int)use_alpha, (int)texture_edge, (int)use_fog,
                    v1->color.r, v1->color.g, v1->color.b, v1->color.a,
                    v2->color.r, v2->color.g, v2->color.b, v2->color.a,
                    v3->color.r, v3->color.g, v3->color.b, v3->color.a,
                    rdp.texture_tile[rdp.first_tile_index].fmt, rdp.texture_tile[rdp.first_tile_index].siz,
                    rdp.texture_tile[rdp.first_tile_index].palette, (int)((rdp.other_mode_h >> 14) & 3),
                    rdp.texture_tile[rdp.first_tile_index].line_size_bytes,
                    rdp.texture_tile[rdp.first_tile_index].masks, rdp.texture_tile[rdp.first_tile_index].maskt,
                    rdp.texture_tile[rdp.first_tile_index].cms, rdp.texture_tile[rdp.first_tile_index].cmt,
                    rdp.texture_tile[rdp.first_tile_index].uls, rdp.texture_tile[rdp.first_tile_index].lrs,
                    rdp.texture_tile[rdp.first_tile_index].ult, rdp.texture_tile[rdp.first_tile_index].lrt,
                    rdp.texture_tile[rdp.first_tile_index].shifts, rdp.texture_tile[rdp.first_tile_index].shiftt);
        }
    }
}

static void ge_dbg_dectrace(uint16_t zmode, bool dec_pull, float dec_pull_b, bool depth_update, struct LoadedVertex* const v_arr[3]) {
    /* GE_DEC_TRACE=<frame> (diag): at that frame print every ZMODE_DEC
     * triangle's clip verts (NDC x,y, window z, w) and remember their NDC
     * bboxes, then at frame+1 print every depth-writing non-DEC triangle
     * overlapping one of them (the wall under the decal). The camera must be
     * still (GE_NOINPUT). */
    {
        static long dec_trace = -2;
        if (dec_trace == -2) { const char* e = getenv("GE_DEC_TRACE"); dec_trace = e ? atol(e) : -1; }
        if (dec_trace >= 0) {
            /* g_PortFramesPumped: extern "C" at file scope */
            static float dec_bb[256][4]; static int dec_nbb = 0;
            long fr = (long)g_PortFramesPumped;
            if (fr == dec_trace && zmode == ZMODE_DEC) {
                float bx0 = 1e9f, bx1 = -1e9f, by0 = 1e9f, by1 = -1e9f;
                fprintf(stderr, "dectrace f%ld DEC om_l=%08x pull=%d b=%g gm=%08x P=[%g %g %g %g|%g %g %g %g|%g %g %g %g|%g %g %g %g]", fr, rdp.other_mode_l, (int)dec_pull, dec_pull_b, rsp.geometry_mode,
                        rsp.P_matrix[0][0], rsp.P_matrix[0][1], rsp.P_matrix[0][2], rsp.P_matrix[0][3], rsp.P_matrix[1][0], rsp.P_matrix[1][1], rsp.P_matrix[1][2], rsp.P_matrix[1][3],
                        rsp.P_matrix[2][0], rsp.P_matrix[2][1], rsp.P_matrix[2][2], rsp.P_matrix[2][3], rsp.P_matrix[3][0], rsp.P_matrix[3][1], rsp.P_matrix[3][2], rsp.P_matrix[3][3]);
                for (int k = 0; k < 3; k++) {
                    float w = v_arr[k]->w, nx = v_arr[k]->x / w, ny = v_arr[k]->y / w, nz = v_arr[k]->z / w;
                    fprintf(stderr, " [%.4f,%.4f z=%.7f w=%.2f]", nx, ny, nz, w);
                    if (nx < bx0) bx0 = nx; if (nx > bx1) bx1 = nx; if (ny < by0) by0 = ny; if (ny > by1) by1 = ny;
                }
                fprintf(stderr, "\n");
                if (dec_nbb < 256) { dec_bb[dec_nbb][0] = bx0; dec_bb[dec_nbb][1] = bx1; dec_bb[dec_nbb][2] = by0; dec_bb[dec_nbb][3] = by1; dec_nbb++; }
            } else if (fr == dec_trace + 1 && zmode != ZMODE_DEC && depth_update) {
                float bx0 = 1e9f, bx1 = -1e9f, by0 = 1e9f, by1 = -1e9f;
                for (int k = 0; k < 3; k++) {
                    float w = v_arr[k]->w; if (w <= 0.0f) { bx0 = -1e9f; bx1 = 1e9f; by0 = -1e9f; by1 = 1e9f; break; }
                    float nx = v_arr[k]->x / w, ny = v_arr[k]->y / w;
                    if (nx < bx0) bx0 = nx; if (nx > bx1) bx1 = nx; if (ny < by0) by0 = ny; if (ny > by1) by1 = ny;
                }
                for (int b = 0; b < dec_nbb; b++) {
                    if (bx0 <= dec_bb[b][1] && bx1 >= dec_bb[b][0] && by0 <= dec_bb[b][3] && by1 >= dec_bb[b][2]) {
                        fprintf(stderr, "dectrace f%ld OPA(bb%d) om_l=%08x", fr, b, rdp.other_mode_l);
                        for (int k = 0; k < 3; k++) {
                            float w = v_arr[k]->w;
                            fprintf(stderr, " [%.4f,%.4f z=%.7f w=%.2f]", v_arr[k]->x / w, v_arr[k]->y / w, v_arr[k]->z / w, w);
                        }
                        fprintf(stderr, "\n");
                        break;
                    }
                }
            }
        }
    }
}

static void ge_dbg_xlu_census(uint16_t zmode) {
    /* GE_XLU_CENSUS=1: once per distinct other_mode_l that
     * reaches the deferred pass, print it (+ zmode, frame)
     * - tells decal-vs-surface for a fighting overlay. */
    static int census = -1;
    static uint32_t seen[64];
    static int nseen;
    if (census < 0) census = getenv("GE_XLU_CENSUS") != NULL;
    if (census) {
        int k;
        for (k = 0; k < nseen; k++) if (seen[k] == rdp.other_mode_l) break;
        if (k == nseen && nseen < 64) {
            extern uint32_t num_dls;
            seen[nseen++] = rdp.other_mode_l;
            fprintf(stderr, "xlucensus: omode_l=%08x zmode=%s task=%u\n", rdp.other_mode_l,
                    zmode == ZMODE_DEC ? "DEC" : zmode == ZMODE_XLU ? "XLU" : zmode == ZMODE_INTER ? "INTER" : "OPA",
                    (unsigned)num_dls);
        }
    }
}

static void ge_dbg_dxlu_trace(float key, float w0, float w1, float w2, uint32_t si, uint32_t stride, uint32_t dxlu_start) {
    /* GE_DXLU_TRACE=<texnum>: print every captured tri whose
     * tile-0 texture is that model-pool texture (key + the
     * three clip-w's), and its final slot in the sorted
     * draw (gfx_dxlu_draw) - draw-order forensics for
     * "part X shows through part Y" reports. */
    static long dtn = -2;
    static long dtframe = -1;
    if (dtn == -2) {
        const char* e = getenv("GE_DXLU_TRACE");
        const char* tf = getenv("GE_TRACE_DL_FRAME");
        dtn = (e && e[0]) ? (e[0] == 'a' ? -3 : atol(e)) : -1;
        if (tf && tf[0]) dtframe = atol(tf);
    }
    if (dtn >= 0 && rendering_state.textures[0] != NULL
        && ge_texnum_of(rendering_state.textures[0]->first.texture_addr) == dtn) {
        dxlu_trace_mark[dxlu_num_tris >> 5] |= 1u << (dxlu_num_tris & 31);
        fprintf(stderr, "dxlutrace: cap tri=%u tex=%ld key=%.1f d=(%.1f %.1f %.1f) state=%u grp=%d\n",
                dxlu_num_tris, dtn, key, w0, w1, w2, si, dxlu_group_open ? (int)dxlu_group_mode : 0);
    } else if (dtn == -3) {
        /* GE_DXLU_TRACE=all (+GE_TRACE_DL_FRAME=n): every
         * captured tri of that frame, with its screen-space
         * corners (x/w, y/w) so it can be placed in a shot */
        extern uint32_t num_dls;
        if (dtframe < 0 || (long)num_dls == dtframe) {
            const float* p0 = buf_vbo + dxlu_start;
            const float* p1 = p0 + stride;
            const float* p2 = p1 + stride;
            dxlu_trace_mark[dxlu_num_tris >> 5] |= 1u << (dxlu_num_tris & 31);
            fprintf(stderr, "dxlutrace: cap tri=%u key=%.1f d=(%.1f %.1f %.1f) ndc=(%.3f,%.3f)(%.3f,%.3f)(%.3f,%.3f) state=%u grp=%d scope=%u tex=%p\n",
                    dxlu_num_tris, key, w0, w1, w2,
                    p0[0] / p0[3], p0[1] / p0[3], p1[0] / p1[3], p1[1] / p1[3], p2[0] / p2[3], p2[1] / p2[3],
                    si, dxlu_group_open ? (int)dxlu_group_mode : 0, dxlu_scope_cur,
                    rendering_state.textures[0] ? (void*)rendering_state.textures[0]->first.texture_addr : NULL);
        } else {
            dxlu_trace_mark[dxlu_num_tris >> 5] &= ~(1u << (dxlu_num_tris & 31));
        }
    } else if (dtn >= 0) {
        dxlu_trace_mark[dxlu_num_tris >> 5] &= ~(1u << (dxlu_num_tris & 31));
    }
}

/* GE bring-up: GE_TRACE_DL=1 prints every command before it runs, so
 * a crash names its killer. Remove once the renderer is stable. */
static inline void *seg_addr(uint32_t w1); /* with the interpreter, below */
static void ge_dbg_trace_dl(const Gfx* cmd, uint32_t opcode) {
    /* GE_TRACE_DL_FRAME=n (diag): same trace, but only for the n-th
     * gfx task (num_dls), and G_VTX dumps the vertices it loads -
     * lets two runs' DLs be diffed at one frame. */
    extern uint32_t num_dls;
    static int trace = -1;
    static long traceframe = -1;
    if (trace < 0) {
        const char *tf = getenv("GE_TRACE_DL_FRAME");
        trace = getenv("GE_TRACE_DL") != NULL;
        if (tf != NULL && tf[0] != '\0') { traceframe = atol(tf); trace = 1; }
    }
    if (trace && (traceframe < 0 || (long)num_dls == traceframe)) {
        fprintf(stderr, "dl %p: %02x %08x %08x\n", (void *)cmd,
                (unsigned)opcode, (unsigned)cmd->words.w0, (unsigned)cmd->words.w1);
        if (opcode == G_VTX) {
            const Vtx* vv = (const Vtx*)seg_addr(cmd->words.w1);
            size_t nv = C0(0, 16) / sizeof(Vtx);
            for (size_t vi = 0; vv != NULL && vi < nv; vi++) {
                const Vtx_t* v = &vv[vi].v;
                fprintf(stderr, "  vtx[%u] %d %d %d st=%d %d rgba=%02x%02x%02x%02x\n",
                        (unsigned)(C0(16, 4) + vi), v->ob[0], v->ob[1], v->ob[2], v->tc[0], v->tc[1],
                        v->cn[0], v->cn[1], v->cn[2], v->cn[3]);
            }
        }
        fflush(stderr);
    }
}
/* read at gfx_run_dl's first command */
static int ge_dbg_dl_on = -1;
