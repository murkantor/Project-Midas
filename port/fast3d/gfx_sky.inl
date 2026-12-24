/* gfx_sky.inl - CPU-emitted RDP triangles (GE's sky and water). Part of
 * gfx_pc.cpp's translation unit. */

/* ==== CPU-emitted RDP triangles (GE sky + water) =========================
 *
 * sky.c runs the RDP edge-walker setup on the CPU: it computes raw RDP
 * triangle commands (G_TRI_FILL / G_TRI_SHADE_TXTR families - edge, shade
 * and texture coefficient blocks) and streams them through
 * G_RDPHALF_1/G_RDPHALF_CONT words, which the F3D microcode forwards to
 * the RDP untouched. Here we reassemble that 64-bit command stream and
 * INVERT the coefficients back into three screen-space vertices with
 * per-vertex shade and S/T, then draw through the same screen-space path
 * texrects use. Attribute planes are reconstructed from the base value
 * (referenced at the major-edge start XH,YH) plus the DDx/DDy gradients;
 * the DDe edge-stepper terms are redundant for a plane and ignored.
 *
 * Command sizes (32-bit halves): edge 8, shade +16, texture +16, z +4. */

#define RDP_TRI_MAX_HALVES 44

static uint32_t s_RdpTriBuf[RDP_TRI_MAX_HALVES];
static int s_RdpTriLen;
static int s_RdpTriExpect;

static inline float rdp_fix_16_16(uint32_t hi16, uint32_t lo16) {
    return (float)(int32_t)((hi16 << 16) | (lo16 & 0xFFFFu)) / 65536.0f;
}

/* attribute plane: base + gradients, evaluated at a vertex */
struct RdpAttrPlane {
    float base, ddx, ddy;
};

static inline float rdp_plane_at(const struct RdpAttrPlane* p, float dx, float dy) {
    return p->base + p->ddx * dx + p->ddy * dy;
}

/* decode one attribute plane from a coefficient block laid out as
 * qwords [int base][int ddx][frac base][frac ddx][int dde][int ddy][frac dde][frac ddy];
 * sel picks the 16-bit lane: 0 = hi of first word, 1 = lo of first word,
 * 2 = hi of second word, 3 = lo of second word. */
static struct RdpAttrPlane rdp_decode_plane(const uint32_t* blk, int sel) {
    const int word = sel >> 1;
    const int hi = (sel & 1) == 0;
    #define LANE(q) (hi ? (blk[(q) * 2 + word] >> 16) : (blk[(q) * 2 + word] & 0xFFFFu))
    struct RdpAttrPlane p;
    p.base = rdp_fix_16_16(LANE(0), LANE(2));
    p.ddx = rdp_fix_16_16(LANE(1), LANE(3));
    p.ddy = rdp_fix_16_16(LANE(5), LANE(7));
    #undef LANE
    return p;
}

/* ---- GE sky float sidechannel -----------------------------------------
 * The sky/water renderer (sky.c skyRenderTri/skyRenderFull) computes its
 * triangles in float, then packs them into N64 RDP fixed-point coefficient
 * blocks (Y at quarter-scanline s11.2, attribute planes s15.16 referenced
 * at the quantized XH,YH). Reconstructing from those quantized fields made the
 * sky jitter against the smoothly-rendered world as the camera moved. The PC
 * arm of the two emitters pushes the exact
 * float corners here, one entry per RDP command, same thread, same order;
 * gfx_rdp_triangle prefers the entry when its Y range matches the decoded
 * command (guard against any pairing slip) and falls back to the quantized
 * reconstruction otherwise. Attributes are pushed pre-multiplied by 1/W
 * (S*stmul*invw, T*stmul*invw, invw), which interpolate linearly in screen
 * space - the same planes the RDP walks, just without the 16.16 rounding. */
extern "C" int ge_sky_tri_active; /* GL backend: mipmap+trilinear the bound texture while set */
int ge_sky_tri_active;

#define GE_SKY_SEQ_MAGIC 0x53590000u /* 'SY' - G_NOOP w1 pairing marker */
static uint32_t s_GeSkyPendingSeq;
static int s_GeSkyPendingValid;

struct GeSkyEntry {
    int full, n;
    uint32_t seq;
    float x[5], y[5], sw[5], tw[5], iw[5], r[5], g[5], b[5], a[5];
};
/* A real ring: the display list is built CPU-side in full before the gfx task
 * replays it, so a single slot only held the last sky command's corners.
 * Entries are keyed by sequence number; the decoder copies its match into
 * s_GeSkyRing (the 'current command' view the plane rebuild below reads) and
 * consumes it. */
#define GE_SKY_RING_N 64
static struct GeSkyEntry s_GeSkyRingBuf[GE_SKY_RING_N];
static struct GeSkyEntry s_GeSkyRing;

/* Returns the sequence number assigned to this entry; sky.c embeds it in
 * the G_NOOP marker it emits just before the RDP command, giving the
 * decoder EXACT command<->entry pairing (the earlier Y-extent guess could
 * flap frame to frame - the tick-tock - or mispair - the black corner). */
extern "C" uint32_t ge_sky_push(int n, const float* x, const float* y, const float* s,
                                const float* t, const float* iw, const float* r, const float* g,
                                const float* b, const float* a, float stmul) {
    static uint32_t seqgen;
    if (n < 3 || n > 4) {
        return 0;
    }
    (void)stmul;
    const uint32_t seq = (++seqgen) & 0xFFFFu;
    struct GeSkyEntry* ent = &s_GeSkyRingBuf[seq % GE_SKY_RING_N];
    ent->seq = seq;
    ent->n = n;
    for (int i = 0; i < 5; i++) {
        const int k = i < n ? i : n - 1; /* pad with the last corner: degenerate fan tris drop out */
        ent->x[i] = x[k];
        ent->y[i] = y[k];
        /* Match the encoder's ratio: skyRenderTri emits S_rdp = S*norm/w and
         * W_rdp = 32767*norm/w (norm cancels in S/W), so the decode ratio is
         * S/32767 regardless of norm. The quantized and sidechannel paths must
         * use the same units. */
        ent->sw[i] = s[k] * iw[k];
        ent->tw[i] = t[k] * iw[k];
        ent->iw[i] = iw[k] * 32767.0f;
        ent->r[i] = r[k];
        ent->g[i] = g[k];
        ent->b[i] = b[k];
        ent->a[i] = a[k];
    }
    { /* GE_SKY_RINGDBG=3: log what sky.c handed us, per push (pairs with
       * the skyaudit seq on the decode side) */
        static int pushdbg = -1;
        if (pushdbg < 0) { const char* e = getenv("GE_SKY_RINGDBG"); pushdbg = (e != NULL && atoi(e) >= 3) ? 1 : 0; }
        if (pushdbg) {
            fprintf(stderr, "skypush seq=%u n=%d c0=(%.2f,%.2f) rgba0=(%.2f,%.2f,%.2f,%.2f) rgba1=(%.2f,%.2f,%.2f,%.2f) rgba2=(%.2f,%.2f,%.2f,%.2f)\n",
                    seq, n, x[0], y[0], r[0], g[0], b[0], a[0], r[1], g[1], b[1], a[1], r[2], g[2], b[2], a[2]);
        }
    }
    ent->full = 1;
    return seq;
}

/* plane through three (x,y,attr) points; reference at origin */
static struct RdpAttrPlane rdp_plane_from_pts(float x0, float y0, float a0, float x1, float y1,
                                              float a1, float x2, float y2, float a2) {
    struct RdpAttrPlane p;
    const float d = (x1 - x0) * (y2 - y0) - (x2 - x0) * (y1 - y0);
    if (d < 1e-6f && d > -1e-6f) {
        p.base = a0;
        p.ddx = 0.0f;
        p.ddy = 0.0f;
        return p;
    }
    p.ddx = ((a1 - a0) * (y2 - y0) - (a2 - a0) * (y1 - y0)) / d;
    p.ddy = ((a2 - a0) * (x1 - x0) - (a1 - a0) * (x2 - x0)) / d;
    p.base = a0 - p.ddx * x0 - p.ddy * y0;
    return p;
}

static void gfx_rdp_triangle(void) {
    const uint32_t* b = s_RdpTriBuf;
    const uint8_t op = b[0] >> 24;
    const uint8_t tile = (b[0] >> 16) & 7;
    const bool has_shade = (op & 4) != 0;
    const bool has_tex = (op & 2) != 0;

    { /* GE bring-up (GE_DUMP_BOND): first decoded RDP triangles */
        static int logged = -1;
        if (logged < 0) logged = getenv("GE_DUMP_BOND") != NULL ? 0 : 99;
        if (logged < 8) {
            logged++;
            fprintf(stderr, "rdptri: op=%02x tile=%d yh=%d ym=%d yl=%d xh=%d xl=%d xm=%d\n",
                    op, tile, (int16_t)(b[1] & 0xFFFFu) / 4, (int16_t)(b[1] >> 16) / 4,
                    ((int32_t)(b[0] << 18) >> 18) / 4, (int32_t)b[4] >> 16,
                    (int32_t)b[2] >> 16, (int32_t)b[6] >> 16);
        }
    }

    /* Edge coefficients describe a SCAN REGION, not necessarily a true
     * triangle: skyRenderFull encodes the full-width sky band as a
     * trapezoid (H = vertical left screen edge, M = vertical right edge,
     * L = the slanted horizon). Recover the general polygon - top span
     * (H@YH..M@YH), the minor-edge bend at YM, bottom span (H@YL..L@YL) -
     * and fan it; for a true triangle the extra corners coincide and the
     * degenerate sub-tris drop out. */
    const float yl = (float)((int32_t)(b[0] << 18) >> 18) / 4.0f; /* s11.2 in 14 bits */
    const float ym = (float)(int16_t)(b[1] >> 16) / 4.0f;
    const float yh = (float)(int16_t)(b[1] & 0xFFFFu) / 4.0f;
    const float xl = (float)(int32_t)b[2] / 65536.0f;
    const float dxldy = (float)(int32_t)b[3] / 65536.0f;
    const float xh = (float)(int32_t)b[4] / 65536.0f;
    const float dxhdy = (float)(int32_t)b[5] / 65536.0f;
    const float xm = (float)(int32_t)b[6] / 65536.0f;
    const float dxmdy = (float)(int32_t)b[7] / 65536.0f;

    if (yl <= yh) {
        { /* GE bring-up: a rejected command is a candidate missing sky piece */
            static int logged = -1;
            if (logged < 0) logged = getenv("GE_DUMP_BOND") != NULL ? 0 : 99;
            if (logged < 12) {
                logged++;
                fprintf(stderr, "rdptri REJECT yl<=yh: op=%02x yh=%d ym=%d yl=%d\n",
                        op, (int)(yh * 4.f), (int)(ym * 4.f), (int)(yl * 4.f));
            }
        }
        return; /* degenerate */
    }

    if (op != 0xCE) { /* GE bring-up: non-SHADE_TXTR variants are rare - log them */
        static int logged = -1;
        if (logged < 0) logged = getenv("GE_DUMP_BOND") != NULL ? 0 : 99;
        if (logged < 12) {
            logged++;
            fprintf(stderr, "rdptri variant op=%02x yh=%d ym=%d yl=%d xh=%d xm=%d xl=%d fill=%d,%d,%d\n",
                    op, (int)yh, (int)ym, (int)yl, (int)xh, (int)xm, (int)xl,
                    rdp.fill_color.r, rdp.fill_color.g, rdp.fill_color.b);
        }
    }

    { /* GE bring-up: GE_RDP_LOGF=n dumps every decoded tri of frame n */
        /* g_PortFramesPumped: extern "C" at file scope */
        static long logframe = -2;
        if (logframe == -2) {
            const char* e = getenv("GE_RDP_LOGF");
            logframe = e ? atol(e) : -1;
        }
        if ((long)g_PortFramesPumped == logframe) {
            fprintf(stderr,
                    "rdpF%u: op=%02x lft=%d yh=%.1f ym=%.1f yl=%.1f xh=%.1f dxh=%.2f xm=%.1f dxm=%.2f xl=%.1f dxl=%.2f\n",
                    g_PortFramesPumped, op, (int)((b[0] >> 23) & 1), yh, ym, yl,
                    xh, dxhdy, xm, dxmdy, xl, dxldy);
        }
    }

    /* Corners of the scan region: the minor edge is M from YH to YM, then L
     * from YM to YL, and either span may be empty. Flat-top commands take the
     * top corner from XL and flat-bottom ones the bottom from M, or one
     * triangle of every quad collapses. */
    const float eps = 0.5f; /* quarter-scanline in Y */
    const bool has_m = ym > yh + eps; /* M walks rows */
    const bool has_l = yl > ym + eps; /* L walks rows */

    /* RDP convention: XH and XM are the edge X at floor(YH), not at YH (XL is
     * at YM). Reading them at YH shifts the corners and cracks water quads
     * along the diagonal. */
    const float yhi = floorf(yh);
    const float fh = yh - yhi;
    float vx[5], vy[5];
    vx[0] = xh + dxhdy * fh;                                          /* major top */
    vy[0] = yh;
    vx[1] = has_m ? xm + dxmdy * fh : xl;                             /* minor top */
    vy[1] = yh;
    vx[2] = has_m && has_l ? xl : vx[1];                              /* bend at YM */
    vy[2] = has_m && has_l ? ym : yh;
    vx[3] = has_l ? xl + dxldy * (yl - ym) : xm + dxmdy * (yl - yhi); /* minor bottom */
    vy[3] = yl;
    vx[4] = xh + dxhdy * (yl - yhi);                                  /* major bottom */
    vy[4] = yl;

    /* Float sidechannel: the float corners from sky.c avoid the jitter of the
     * RDP's fixed-point encoding, and are used only on an exact match with the
     * G_NOOP marker before this command. GE_SKY_QUANT=1 forces the quantized
     * path. */
    static int s_SkyQuantForced = -1;
    portEnvSet("GE_SKY_QUANT", &s_SkyQuantForced);
    int use_ring = 0;
    if (s_GeSkyPendingValid && !s_SkyQuantForced) {
        struct GeSkyEntry* ent = &s_GeSkyRingBuf[s_GeSkyPendingSeq % GE_SKY_RING_N];
        if (ent->full && ent->seq == s_GeSkyPendingSeq) {
            s_GeSkyRing = *ent; /* the plane rebuild below reads this view */
            ent->full = 0;      /* consumed: a stale entry can never re-pair */
            use_ring = 1;
            for (int i = 0; i < 5; i++) {
                vx[i] = s_GeSkyRing.x[i];
                vy[i] = s_GeSkyRing.y[i];
            }
        }
    }
    { /* GE_SKY_RINGDBG=1: one line per sky/water command - did the float
       * sidechannel pair (ring=1) or did it fall to the quantized corners? */
        static int ringdbg = -1;
        if (ringdbg < 0) {
            const char* e = getenv("GE_SKY_RINGDBG");
            ringdbg = (e != NULL && e[0] != '0') ? 1 : 0;
        }
        if (ringdbg) {
            /* g_PortFramesPumped: extern "C" at file scope */
            fprintf(stderr, "skyring F%u op=%02x pend=%d seq=%u ring=%d y0=%.3f y3=%.3f x3=%.3f\n",
                    g_PortFramesPumped, op, s_GeSkyPendingValid, s_GeSkyPendingSeq, use_ring, vy[0], vy[3], vx[3]);
        }
    }
    s_GeSkyPendingValid = 0;

    const uint32_t* shade_blk = b + 8;
    const uint32_t* tex_blk = b + (has_shade ? 24 : 8);

    struct RdpAttrPlane pr, pg, pb, pa;
    if (has_shade) {
        pr = rdp_decode_plane(shade_blk, 0);
        pg = rdp_decode_plane(shade_blk, 1);
        pb = rdp_decode_plane(shade_blk, 2);
        pa = rdp_decode_plane(shade_blk, 3);
    }

    struct RdpAttrPlane ps, pt, pw;
    if (has_tex) {
        ps = rdp_decode_plane(tex_blk, 0);
        pt = rdp_decode_plane(tex_blk, 1);
        pw = rdp_decode_plane(tex_blk, 2);
    }

    { /* GE_SKY_RINGDBG=2: prints the ring's shade/UV/W next to the RDP
       * planes evaluated at the same corners, one line per corner. Both
       * describe the same triangle, so a column that disagrees is the bug. */
        static int ringaudit = -1;
        if (ringaudit < 0) {
            const char* e = getenv("GE_SKY_RINGDBG");
            ringaudit = (e != NULL && atoi(e) >= 2) ? 1 : 0;
        }
        if (ringaudit && use_ring) {
            /* g_PortFramesPumped: extern "C" at file scope */
            for (int i = 0; i < 3; i++) {
                const float dx = s_GeSkyRing.x[i] - xh, dy = s_GeSkyRing.y[i] - yh;
                const float qr = has_shade ? rdp_plane_at(&pr, dx, dy) : -1.0f;
                const float qg = has_shade ? rdp_plane_at(&pg, dx, dy) : -1.0f;
                const float qb = has_shade ? rdp_plane_at(&pb, dx, dy) : -1.0f;
                const float qa = has_shade ? rdp_plane_at(&pa, dx, dy) : -1.0f;
                const float qs = has_tex ? rdp_plane_at(&ps, dx, dy) : 0.0f;
                const float qt = has_tex ? rdp_plane_at(&pt, dx, dy) : 0.0f;
                const float qw = has_tex ? rdp_plane_at(&pw, dx, dy) : 0.0f;
                const float rw = s_GeSkyRing.iw[i];
                fprintf(stderr, "skyaudit F%u seq=%u op=%02x c%d xy=(%.2f,%.2f) shade ring=(%.0f,%.0f,%.0f,%.0f) quant=(%.1f,%.1f,%.1f,%.1f) uv ring=(%.5f,%.5f) quant=(%.5f,%.5f) w ring=%.4g quant=%.4g\n",
                        g_PortFramesPumped, s_GeSkyRing.seq, op, i, s_GeSkyRing.x[i], s_GeSkyRing.y[i],
                        s_GeSkyRing.r[i], s_GeSkyRing.g[i], s_GeSkyRing.b[i], s_GeSkyRing.a[i], qr, qg, qb, qa,
                        (rw != 0.0f) ? s_GeSkyRing.sw[i] / rw : 0.0f, (rw != 0.0f) ? s_GeSkyRing.tw[i] / rw : 0.0f,
                        (qw != 0.0f) ? qs / qw : 0.0f, (qw != 0.0f) ? qt / qw : 0.0f, rw, qw);
            }
        }
    }

    /* Build one sub-vertex: attributes come from the coefficient planes
     * evaluated EXACTLY at this screen position (not lerped), so with grid
     * subdivision below the per-pixel S/W division the RDP performs is
     * approximated to sub-tile accuracy - including at the horizon where
     * W -> 0 (clip-w tricks explode there; this stays finite). */
    struct RdpTriCtx {
        const struct RdpAttrPlane *pr, *pg, *pb, *pa, *ps, *pt, *pw;
        bool has_shade, has_tex;
        float xh, yh;
        float uvmul;
        bool persw;
        bool pixdiv;
        float qscale; /* pixdiv: normalises the 1/W plane per fan triangle (cancels in the divide) */
    } ctx;
    ctx.pr = &pr; ctx.pg = &pg; ctx.pb = &pb; ctx.pa = &pa;
    ctx.ps = &ps; ctx.pt = &pt; ctx.pw = &pw;
    ctx.has_shade = has_shade;
    ctx.has_tex = has_tex;
    ctx.xh = xh;
    ctx.yh = yh;
    {
        static float uvmul = -1.0f;
        if (uvmul < 0.0f) {
            const char* e = getenv("GE_SKY_UVMUL");
            /* 1024 is the N64-faithful scale and gives correct zenith cloud
             * detail (64 smeared it white). The horizon repetition is authentic
             * flat-plane geometry that the N64 masked with 320x240 softness,
             * and on PC the sky-draw mipmaps (gfx_opengl) do that job; the knob
             * is kept for experiments only. */
            uvmul = e ? (float)atof(e) : 1024.0f;
        }
        ctx.uvmul = uvmul;
    }
    {
        /* GE_SKY_PERSW=1: each subdivision-cell vertex carries its real clip W
         * so the texture mapping is exact at every pixel. It is paired with
         * SHADER_OPT_NOPERSP_SHADE so shade stays screen-linear like the RDP
         * (GE_SKY_NOPERSP=0 disables that). */
        /* Persw is off by default on PC, because the screen-linear-cell water
         * looks best at 1080p and, with the XH/XM integer-scanline corner
         * recovery above, the adaptive-grid path is crack-free. GE_SKY_PERSW=1
         * opts in (together with SHADER_OPT_NOPERSP_SHADE). */
        static int persw = -1;
        if (persw < 0) {
            const char* e = getenv("GE_SKY_PERSW");
#ifdef GE_XBOX
            /* Console: default on. The screen-linear path's adaptive grid turns
             * one sky triangle into thousands on a slow CPU, while the real-W
             * cells stay at the 6x6 base and the GPU interpolates
             * hyperbolically anyway. */
            persw = e ? (atoi(e) != 0 ? 1 : 0) : 1;
#else
            persw = e ? (atoi(e) != 0 ? 1 : 0) : 0;
#endif
        }
        ctx.persw = persw != 0;
    }
    {
        /* GE_SKY_PIXDIV (default on): instead of approximating the RDP's
         * per-pixel divide with an adaptive grid (most of Dam's triangles and
         * CPU time), keep vertices screen-space with w = 1, pass S/W*k, T/W*k
         * and q = 1/W*k, and divide in the fragment shader
         * (SHADER_OPT_GE_SKY_PIXDIV). GE_SKY_PIXDIV=0 restores the old grid;
         * persw (the Xbox default) wins when both are on. */
        static int pixdiv = -1;
        if (pixdiv < 0) {
            const char* e = getenv("GE_SKY_PIXDIV");
            pixdiv = e ? (atoi(e) != 0 ? 1 : 0) : 1;
        }
        ctx.pixdiv = pixdiv != 0 && !ctx.persw && has_tex;
        ctx.qscale = 1.0f;
    }

    auto emit_vertex = [&ctx](struct LoadedVertex* v, float px, float py) {
        const float dx = px - ctx.xh;
        const float dy = py - ctx.yh;
        float sx = px * 4.0f + rdp.subpixel_ofs_x;
        float sy = py * 4.0f + rdp.subpixel_ofs_y;
        memset(v, 0, sizeof(*v));
        float ndcx = gfx_adjust_x_for_aspect_ratio(sx / (4.0f * HALF_SCREEN_WIDTH) - 1.0f);
        float ndcy = -(sy / (4.0f * HALF_SCREEN_HEIGHT)) + 1.0f;
        v->x = ndcx;
        v->y = ndcy;
        v->z = -1.0f;
        v->w = 1.0f;

        if (ctx.has_shade) {
            v->color.r = (uint8_t)clampf(rdp_plane_at(ctx.pr, dx, dy), 0.f, 255.f);
            v->color.g = (uint8_t)clampf(rdp_plane_at(ctx.pg, dx, dy), 0.f, 255.f);
            v->color.b = (uint8_t)clampf(rdp_plane_at(ctx.pb, dx, dy), 0.f, 255.f);
            v->color.a = (uint8_t)clampf(rdp_plane_at(ctx.pa, dx, dy), 0.f, 255.f);
        } else {
            v->color = rdp.fill_color;
        }

        if (ctx.has_tex) {
            float w = rdp_plane_at(ctx.pw, dx, dy);
            float s = rdp_plane_at(ctx.ps, dx, dy);
            float t = rdp_plane_at(ctx.pt, dx, dy);
            if (ctx.pixdiv) {
                /* u*q, v*q and q, undivided: gfx_sp_tri1 carries them to
                 * the fragment stage, which does the divide */
                v->u = s * ctx.qscale * ctx.uvmul * 32.0f;
                v->v = t * ctx.qscale * ctx.uvmul * 32.0f;
                ge_sky_q[v - &rsp.loaded_vertices[MAX_VERTICES]] = w * ctx.qscale;
                return;
            }
            if (w > 1e-9f || w < -1e-9f) {
                s /= w;
                t /= w;
            }
            /* GE pre-scales S,T,W into 16.16 before packing, so the S/W ratio
             * needs one global factor restored. W stays 1 so shade
             * interpolates screen-linearly like the RDP; a real clip W would
             * squash the sky fade into a hard band at the horizon. */
            v->u = s * ctx.uvmul * 32.0f;
            v->v = t * ctx.uvmul * 32.0f;

            /* GE_SKY_PERSW: clip w is the reciprocal of the screen-linear 1/W
             * plane, and positions are premultiplied so they land on the same
             * pixel. UVs stay plain so the GPU's perspective divide gives the
             * exact texture mapping inside each cell. */
            if (ctx.persw && (w > 1e-9f)) {
                float cw = 1.0f / w;
                v->x = ndcx * cw;
                v->y = ndcy * cw;
                v->z = -1.0f * cw;
                v->w = cw;
            }
        }
    };

    { /* GE bring-up (GE_DUMP_BOND): reconstructed vertex attributes */
        static int logged = -1;
        if (logged < 0) logged = getenv("GE_DUMP_BOND") != NULL ? 0 : 99;
        if (logged < 4) {
            logged++;
            const struct LoadedVertex* v = &rsp.loaded_vertices[MAX_VERTICES];
            fprintf(stderr, "rdptri attrs: rgba=%d,%d,%d,%d uv=%.1f,%.1f / %.1f,%.1f / %.1f,%.1f\n",
                    v[0].color.r, v[0].color.g, v[0].color.b, v[0].color.a,
                    v[0].u / 32.0f, v[0].v / 32.0f, v[1].u / 32.0f, v[1].v / 32.0f,
                    v[2].u / 32.0f, v[2].v / 32.0f);
        }
    }

    uint64_t saved_combine_mode = rdp.combine_mode;
    if (!has_shade && !has_tex) {
        /* fill triangle: like FILLRECT, shade = fill colour */
        gfx_dp_set_combine_mode(color_comb(0, 0, 0, G_CCMUX_SHADE), alpha_comb(0, 0, 0, G_ACMUX_SHADE), 0, 0);
    }

    uint8_t saved_tile = rdp.first_tile_index;
    if (saved_tile != tile) {
        rdp.textures_changed[0] = true;
        rdp.textures_changed[1] = true;
    }
    rdp.first_tile_index = tile;

    struct XYWidthHeight default_viewport = { 0, (int16_t)SCREEN_HEIGHT, (uint32_t)SCREEN_WIDTH,
                                              (uint32_t)SCREEN_HEIGHT };
    struct XYWidthHeight viewport_saved = rdp.viewport;
    uint32_t geometry_mode_saved = rsp.geometry_mode;

    gfx_adjust_viewport_or_scissor(&default_viewport);

    rdp.viewport = default_viewport;
    rdp.viewport_or_scissor_changed = true;
    rsp.geometry_mode = 0;

    if (use_ring) {
        /* planes in absolute screen coords (rdp_plane_from_pts references
         * the origin); emit_vertex evaluates at (px - xh, py - yh) */
        ctx.xh = 0.0f;
        ctx.yh = 0.0f;
    }
    ge_sky_tri_active = 1; /* GL backend: mipmap the texture for this draw */
    {
        /* GE_SKY_NOPERSP=0: A/B kill switch for the screen-linear shade
         * varyings (leaves the persw cells' shade perspective-bent). */
        static int nopersp = -1;
        if (nopersp < 0) {
            const char* e = getenv("GE_SKY_NOPERSP");
            nopersp = e ? (atoi(e) != 0 ? 1 : 0) : 1;
        }
        ge_sky_persw_active = (ctx.persw && ctx.has_tex && nopersp) ? 1 : 0;
    }
    ge_sky_pixdiv_active = ctx.pixdiv ? 1 : 0;

    /* Fan around corner 0 (coincident corners drop as zero-area), subdividing
     * each fan triangle into an NxN barycentric grid so the plane evaluation
     * above approximates the RDP's per-pixel perspective. The density is
     * adaptive: near the horizon 1/W spans orders of magnitude across a
     * triangle, so N scales with the triangle's 1/W dynamic range (capped for
     * fans that run all the way to the horizon) to keep each cell's hyperbola
     * segment near linear. */
    #define RDP_TRI_SUBDIV 6
    for (int t = 0; t < 3; t++) {
        const int i1 = t + 1;
        const int i2 = t + 2;
        const float area = (vx[i1] - vx[0]) * (vy[i2] - vy[0]) - (vx[i2] - vx[0]) * (vy[i1] - vy[0]);
        if (area > -0.05f && area < 0.05f) {
            continue; /* sub-quarter-pixel sliver */
        }
        int nsub = RDP_TRI_SUBDIV;
        /* GE_SKY_SUBDIV=<n>: pin the grid density, bypassing the adaptive terms (diagnostic A/B).
         * If a dense grid fixes a sky artifact and a coarse one worsens it, the
         * fault is the cells' screen-linear UV approximation; if 6 and 128 look
         * identical, it is upstream of the interpolation. */
        static int forcesub = -1;
        if (forcesub < 0) {
            const char* e = getenv("GE_SKY_SUBDIV");
            forcesub = e ? atoi(e) : 0;
            if (forcesub > 128) {
                forcesub = 128;
            }
        }
        if (forcesub > 0 && ctx.has_tex) {
            nsub = forcesub;
        } else if (ctx.pixdiv) {
            nsub = 1; /* the fragment divides: one triangle is exact */
        } else if (ctx.has_tex && ctx.persw) {
            /* real-W cells make the texture mapping exact at ANY density;
             * the grid only bounds the (invisible) per-cell shade bend, so
             * the adaptive/zoom boosts below - which existed purely for
             * texture error - stay off. 6x6 keeps shade within 1/6 of the
             * fan range per cell. */
        } else if (ctx.has_tex) {
            float w0 = rdp_plane_at(ctx.pw, vx[0] - ctx.xh, vy[0] - ctx.yh);
            float w1 = rdp_plane_at(ctx.pw, vx[i1] - ctx.xh, vy[i1] - ctx.yh);
            float w2 = rdp_plane_at(ctx.pw, vx[i2] - ctx.xh, vy[i2] - ctx.yh);
            float wlo = w0 < w1 ? (w0 < w2 ? w0 : w2) : (w1 < w2 ? w1 : w2);
            float whi = w0 > w1 ? (w0 > w2 ? w0 : w2) : (w1 > w2 ? w1 : w2);
            if (wlo > 1e-9f) {
                float ratio = whi / wlo;
                while (nsub < 40 && ratio > 1.5f) {
                    nsub += 4;
                    ratio *= 0.5f;
                }

                /* Zoom magnification: the 1/W-ratio criterion above falls as
                 * the fov narrows while the on-screen texel size rises, which
                 * is backwards for visible error, so the density is boosted
                 * with the triangle's screen-area-per-uv-area magnification
                 * (about 1x at 60 degrees fov, about 3x at full sniper zoom).
                 * Without it a scoped sky drops to the coarse grid and the
                 * interior cloud field slides as the zoom changes. */
                float s0 = rdp_plane_at(ctx.ps, vx[0] - ctx.xh, vy[0] - ctx.yh) / w0;
                float t0 = rdp_plane_at(ctx.pt, vx[0] - ctx.xh, vy[0] - ctx.yh) / w0;
                float s1 = rdp_plane_at(ctx.ps, vx[i1] - ctx.xh, vy[i1] - ctx.yh) / w1;
                float t1 = rdp_plane_at(ctx.pt, vx[i1] - ctx.xh, vy[i1] - ctx.yh) / w1;
                float s2 = rdp_plane_at(ctx.ps, vx[i2] - ctx.xh, vy[i2] - ctx.yh) / w2;
                float t2 = rdp_plane_at(ctx.pt, vx[i2] - ctx.xh, vy[i2] - ctx.yh) / w2;
                float uvarea = (s1 - s0) * (t2 - t0) - (s2 - s0) * (t1 - t0);
                if (uvarea < 0.0f) {
                    uvarea = -uvarea;
                }
                if (uvarea > 1e-6f) {
                    float mag = sqrtf((area < 0.0f ? -area : area) / uvarea);
                    float boost = sqrtf(mag * (1.0f / 8.0f));
                    if (boost > 1.0f) {
                        if (boost > 4.0f) {
                            boost = 4.0f;
                        }
                        nsub = (int)(nsub * boost);
                        if (nsub > 96) {
                            nsub = 96;
                        }
                    }
                }
            } else {
                nsub = 40; /* degenerate/near-pole: maximum density */
            }
        }
        if (use_ring) {
            /* rebuild the attribute planes exactly from this fan triangle's
             * float corners - S/W, T/W, 1/W and shade are all linear in
             * screen space, so three points define each plane precisely */
            #define RINGPLANE(f) rdp_plane_from_pts(vx[0], vy[0], s_GeSkyRing.f[0], \
                vx[i1], vy[i1], s_GeSkyRing.f[i1], vx[i2], vy[i2], s_GeSkyRing.f[i2])
            pr = RINGPLANE(r);
            pg = RINGPLANE(g);
            pb = RINGPLANE(b);
            pa = RINGPLANE(a);
            ps = RINGPLANE(sw);
            pt = RINGPLANE(tw);
            pw = RINGPLANE(iw);
            #undef RINGPLANE
        }
        if (ctx.pixdiv) {
            /* q = 1 at this fan triangle's nearest corner: keeps the
             * varyings in a sane float range whatever scale sky.c packed */
            float wmax = 0.0f;
            const int ci[3] = { 0, i1, i2 };
            for (int k = 0; k < 3; k++) {
                const float wk = fabsf(rdp_plane_at(ctx.pw, vx[ci[k]] - ctx.xh, vy[ci[k]] - ctx.yh));
                if (wk > wmax) {
                    wmax = wk;
                }
            }
            ctx.qscale = wmax > 1e-30f ? 1.0f / wmax : 1.0f;
        }
        const int n = ctx.has_tex ? nsub : 1;
        for (int r = 0; r < n; r++) {
            for (int c = 0; c + r < n; c++) {
                /* barycentric corners of the two grid cells at (r, c) */
                const float f = 1.0f / n;
                float u0 = c * f, w0r = r * f;
                float px0 = vx[0] + (vx[i1] - vx[0]) * u0 + (vx[i2] - vx[0]) * w0r;
                float py0 = vy[0] + (vy[i1] - vy[0]) * u0 + (vy[i2] - vy[0]) * w0r;
                float px1 = px0 + (vx[i1] - vx[0]) * f;
                float py1 = py0 + (vy[i1] - vy[0]) * f;
                float px2 = px0 + (vx[i2] - vx[0]) * f;
                float py2 = py0 + (vy[i2] - vy[0]) * f;

                emit_vertex(&rsp.loaded_vertices[MAX_VERTICES + 0], px0, py0);
                emit_vertex(&rsp.loaded_vertices[MAX_VERTICES + 1], px1, py1);
                emit_vertex(&rsp.loaded_vertices[MAX_VERTICES + 2], px2, py2);
                gfx_sp_tri1(MAX_VERTICES + 0, MAX_VERTICES + 1, MAX_VERTICES + 2, true);

                if (c + r + 1 < n) { /* the mirrored cell completing the quad */
                    float px3 = px1 + (vx[i2] - vx[0]) * f;
                    float py3 = py1 + (vy[i2] - vy[0]) * f;
                    emit_vertex(&rsp.loaded_vertices[MAX_VERTICES + 0], px1, py1);
                    emit_vertex(&rsp.loaded_vertices[MAX_VERTICES + 1], px3, py3);
                    emit_vertex(&rsp.loaded_vertices[MAX_VERTICES + 2], px2, py2);
                    gfx_sp_tri1(MAX_VERTICES + 0, MAX_VERTICES + 1, MAX_VERTICES + 2, true);
                }
            }
        }
    }
    #undef RDP_TRI_SUBDIV
    ge_sky_tri_active = 0;
    ge_sky_persw_active = 0;
    ge_sky_pixdiv_active = 0;

    rsp.geometry_mode = geometry_mode_saved;
    rdp.viewport = viewport_saved;
    rdp.viewport_or_scissor_changed = true;

    if (saved_tile != tile) {
        rdp.textures_changed[0] = true;
        rdp.textures_changed[1] = true;
    }
    rdp.first_tile_index = saved_tile;
    rdp.combine_mode = saved_combine_mode;
}

static void gfx_rdp_half(uint32_t w1) {
    if (s_RdpTriExpect == 0) {
        const uint8_t op = w1 >> 24;
        if (op < 0xC8 || op > 0xCF) {
            return; /* not an RDP triangle start (e.g. a stray half) */
        }
        s_RdpTriExpect = 8 + ((op & 4) ? 16 : 0) + ((op & 2) ? 16 : 0) + ((op & 1) ? 4 : 0);
        s_RdpTriLen = 0;
    }
    s_RdpTriBuf[s_RdpTriLen++] = w1;
    if (s_RdpTriLen >= s_RdpTriExpect) {
        s_RdpTriExpect = 0;
        gfx_rdp_triangle();
    }
}
