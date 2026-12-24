/* gfx_rect.inl - fill and texture rectangles and their 2D pinning. Part of
 * gfx_pc.cpp's translation unit. */

static void gfx_draw_rectangle(int32_t ulx, int32_t uly, int32_t lrx, int32_t lry) {
    uint32_t saved_other_mode_h = rdp.other_mode_h;
    uint32_t cycle_type = (rdp.other_mode_h & (3U << G_MDSFT_CYCLETYPE));

    if (cycle_type == G_CYC_COPY) {
        rdp.other_mode_h = (rdp.other_mode_h & ~(3U << G_MDSFT_TEXTFILT)) | G_TF_POINT;
    }

    ulx += rdp.subpixel_ofs_x + s_RectShiftX;   /* G_RECTSHIFT_EXT */
    lrx += rdp.subpixel_ofs_x + s_RectShiftX;
    uly += rdp.subpixel_ofs_y + s_RectShiftY;
    lry += rdp.subpixel_ofs_y + s_RectShiftY;

    // U10.2 coordinates
    float ulxf = ulx;
    float ulyf = uly;
    float lrxf = lrx;
    float lryf = lry;

    if (s_GeRectFracOn) {
        ulxf += s_GeRectFrac[0];
        ulyf += s_GeRectFrac[1];
        lrxf += s_GeRectFrac[2];
        lryf += s_GeRectFrac[3];
    }
    if (s_GeHudBracket) {
        ulxf = s_GeHudBracketPivotX + (ulxf - s_GeHudBracketPivotX) * 0.5f;
        ulyf = s_GeHudBracketPivotY + (ulyf - s_GeHudBracketPivotY) * 0.5f;
        lrxf = s_GeHudBracketPivotX + (lrxf - s_GeHudBracketPivotX) * 0.5f;
        lryf = s_GeHudBracketPivotY + (lryf - s_GeHudBracketPivotY) * 0.5f;
    }

    ulxf = ulxf / (4.0f * HALF_SCREEN_WIDTH) - 1.0f;
    ulyf = -(ulyf / (4.0f * HALF_SCREEN_HEIGHT)) + 1.0f;
    lrxf = lrxf / (4.0f * HALF_SCREEN_WIDTH) - 1.0f;
    lryf = -(lryf / (4.0f * HALF_SCREEN_HEIGHT)) + 1.0f;

    ulxf = gfx_adjust_x_for_aspect_ratio(ulxf);
    lrxf = gfx_adjust_x_for_aspect_ratio(lrxf);

    struct LoadedVertex* ul = &rsp.loaded_vertices[MAX_VERTICES + 0];
    struct LoadedVertex* ll = &rsp.loaded_vertices[MAX_VERTICES + 1];
    struct LoadedVertex* lr = &rsp.loaded_vertices[MAX_VERTICES + 2];
    struct LoadedVertex* ur = &rsp.loaded_vertices[MAX_VERTICES + 3];

    const float rectz = s_RectDepthOn ? s_RectDepthZ : -1.0f;   /* G_RECTDEPTH_EXT */

    ul->x = ulxf;
    ul->y = ulyf;
    ul->z = rectz;
    ul->w = 1.0f;

    ll->x = ulxf;
    ll->y = lryf;
    ll->z = rectz;
    ll->w = 1.0f;

    lr->x = lrxf;
    lr->y = lryf;
    lr->z = rectz;
    lr->w = 1.0f;

    ur->x = lrxf;
    ur->y = ulyf;
    ur->z = rectz;
    ur->w = 1.0f;

    // The coordinates for texture rectangle shall bypass the viewport setting
    struct XYWidthHeight default_viewport = { 0, (int16_t)SCREEN_HEIGHT, (uint32_t)SCREEN_WIDTH, (uint32_t)SCREEN_HEIGHT };
    struct XYWidthHeight viewport_saved = rdp.viewport;
    uint32_t geometry_mode_saved = rsp.geometry_mode;

    gfx_adjust_viewport_or_scissor(&default_viewport);

    rdp.viewport = default_viewport;
    rdp.viewport_or_scissor_changed = true;
    rsp.geometry_mode = 0;

    s_DrawingRect = true;
    gfx_sp_tri1(MAX_VERTICES + 0, MAX_VERTICES + 1, MAX_VERTICES + 3, true);
    gfx_sp_tri1(MAX_VERTICES + 1, MAX_VERTICES + 2, MAX_VERTICES + 3, true);
    s_DrawingRect = false;

    rsp.geometry_mode = geometry_mode_saved;
    rdp.viewport = viewport_saved;
    rdp.viewport_or_scissor_changed = true;

    if (cycle_type == G_CYC_COPY) {
        rdp.other_mode_h = saved_other_mode_h;
    }
}

/**
 * Textured rectangles are GE's entire 2D layer (HUD, menus, text, images).
 * In widescreen modes, draw them pinned to a centered native-aspect band so
 * they never spread or stretch across a wide window. Color fills keep the
 * plain path (they must span the window: fades, letterbox, dividers).
 */
/*
 * Full-screen overlay in a WIDE window: mirror the native 4:3 image into the
 * side bands instead of stretching it across the whole window.
 *
 *      | mirrored |     native 4:3     | mirrored |
 *
 * The death-blood and gunbarrel-blood overlays are a 96x80 image with real
 * structure - drips running down the screen - so stretching it to an
 * ultrawide window smears it. Reflecting it about each seam keeps the drips
 * at their authored proportions and still fills the bands.
 *
 * Geometry: in the pinned (centered) mapping gfx_adjust_x_for_aspect_ratio
 * scales native x by native_aspect/window_aspect, so the native screen
 * occupies |x| <= r with r = native/window and each band is (1 - r) wide in
 * NDC. Feeding NATIVE coordinates outside [0, nw4] therefore lands exactly
 * in the bands - the pillar is (window/native - 1) * nw4/2 in U10.2 units.
 * gfx_draw_rectangle's viewport is the full window (it does not pass
 * preserve_aspect) and in a wide gameplay frame the scissor uses the
 * full-window mapping too, so nothing clips the out-of-band draws.
 *
 * UVs are reflected about the seam: at the seam the band u equals the
 * centre edge u and runs back INTO the image as you move outward. A band
 * narrower than the image mirrors only the part that fits, which is right.
 *
 * Returns false (caller falls back to the old stretch) when the window is
 * not wider than native, or when GE_NOBLOODMIRROR=1.
 */
static bool gfx_ge_draw_rect_mirrored(int32_t ulx, int32_t uly, int32_t lrx, int32_t lry) {
    const int32_t nw4 = (int32_t) gfx_current_native_viewport.width * 4;
    static int disabled = -1;
    portEnvSet("GE_NOBLOODMIRROR", &disabled);
    if (disabled) {
        return false;
    }

    const float wf = gfx_current_dimensions.aspect_ratio / gfx_current_native_aspect;
    if (!(wf > 1.001f)) {
        return false;           /* 4:3 or taller: nothing to fill */
    }

    const int32_t width4 = lrx - ulx;
    if (width4 <= 0 || nw4 <= 0) {
        return false;
    }

    /* band width from the RECT's own width, not the whole screen's - for a
     * full-screen overlay they are the same (the old form), for a quadrant
     * overlay the bands fill exactly the quadrant's own side gaps */
    const int32_t pillar4 = (int32_t) ((wf - 1.0f) * (float) width4 * 0.5f + 0.5f);
    if (pillar4 <= 0) {
        return false;
    }

    struct LoadedVertex* ul = &rsp.loaded_vertices[MAX_VERTICES + 0];
    struct LoadedVertex* ll = &rsp.loaded_vertices[MAX_VERTICES + 1];
    struct LoadedVertex* lr = &rsp.loaded_vertices[MAX_VERTICES + 2];
    struct LoadedVertex* ur = &rsp.loaded_vertices[MAX_VERTICES + 3];

    /* the texrect handler left the image u range on these verts */
    const float u_left = ul->u;         /* u at native x = ulx */
    const float u_right = lr->u;        /* u at native x = lrx */
    const float du = (u_right - u_left) * ((float) pillar4 / (float) width4);

    s_GeAspectForceCenter = 1;
    gfx_update_aspect_mode();

    /* The scissor is the 4:3 band whenever the aspect mode is non-zero
     * (gfx_dp_set_scissor passes preserve_aspect = aspect_mode != 0), which
     * is exactly the pinned case we are drawing outside of - without this
     * the side bands are clipped away and you see the old pinned image with
     * bare margins. Widen to the full window for the three draws, then put
     * the DL's scissor back. */
    XYWidthHeight scissor_saved = rdp.scissor;
    {
        /* widen to the player's own viewport (raw scissor, plain-adjusted),
         * NOT the whole window - a quadrant's mirrored bands must not leak
         * into a neighbour's viewport; solo's raw scissor is the full
         * screen, so nothing changes there */
        XYWidthHeight full = s_GeRawScissor;
        gfx_adjust_viewport_or_scissor(&full);
        rdp.scissor = full;
        rdp.viewport_or_scissor_changed = true;
    }

    /* centre: the native image, untouched */
    gfx_draw_rectangle(ulx, uly, lrx, lry);

    /* left band: reflected about the ulx seam */
    ul->u = u_left + du;  ll->u = u_left + du;
    ur->u = u_left;       lr->u = u_left;
    gfx_draw_rectangle(ulx - pillar4, uly, ulx, lry);

    /* right band: reflected about the lrx seam */
    ul->u = u_right;      ll->u = u_right;
    ur->u = u_right - du; lr->u = u_right - du;
    gfx_draw_rectangle(lrx, uly, lrx + pillar4, lry);

    /* leave the verts as the caller set them */
    ul->u = u_left;  ll->u = u_left;
    ur->u = u_right; lr->u = u_right;

    rdp.scissor = scissor_saved;
    rdp.viewport_or_scissor_changed = true;

    s_GeAspectForceCenter = 0;
    gfx_update_aspect_mode();
    return true;
}

static void gfx_ge_draw_rect_pinned(int32_t ulx, int32_t uly, int32_t lrx, int32_t lry) {
    /* marked overlay in a wide frame: mirrored side bands, either pin mode */
    if (gfx_ge_mirror_pillars && gfx_ge_aspect_pin != 0 &&
        gfx_ge_draw_rect_mirrored(ulx, uly, lrx, lry)) {
        return;
    }

    if (gfx_ge_aspect_pin == 1) {
        /* Full-screen overlay exception (death-blood clamped
         * to 4:3): in a wide gameplay frame, a texrect covering the whole
         * native screen is an overlay (death blood, damage flashes) and
         * must bleed across the entire window like the 3D behind it -
         * pinning it leaves bare side bands. 4px tolerance for the
         * (x*4)-1 idiom and view-rect insets. Pin mode 2 (frontend)
         * keeps every rect pinned. */
        const int32_t nw4 = (int32_t) gfx_current_native_viewport.width * 4;
        const int32_t nh4 = (int32_t) gfx_current_native_viewport.height * 4;
        if (ulx <= 16 && uly <= 16 && lrx >= nw4 - 16 && lry >= nh4 - 16) {
            gfx_draw_rectangle(ulx, uly, lrx, lry);
            return;
        }
    }
    if (gfx_ge_aspect_pin != 0) {
        s_GeAspectForceCenter = 1;
        gfx_update_aspect_mode();
        gfx_draw_rectangle(ulx, uly, lrx, lry);
        s_GeAspectForceCenter = 0;
        gfx_update_aspect_mode();
    } else {
        gfx_draw_rectangle(ulx, uly, lrx, lry);
    }
}

static void gfx_dp_texture_rectangle(int32_t ulx, int32_t uly, int32_t lrx, int32_t lry, uint8_t tile, int16_t uls,
                                     int16_t ult, int16_t dsdx, int16_t dtdy, bool flip) {
    if (s_GeHudScale != 1.f) {   /* G_HUDSCALE_EXT: grow about the pivot, texels magnify */
        ulx = gfx_ge_hud_scaled(ulx, s_GeHudPivotX);
        lrx = gfx_ge_hud_scaled(lrx, s_GeHudPivotX);
        uly = gfx_ge_hud_scaled(uly, s_GeHudPivotY);
        lry = gfx_ge_hud_scaled(lry, s_GeHudPivotY);
        dsdx = (int16_t) std::lround((float) dsdx / s_GeHudScale);
        dtdy = (int16_t) std::lround((float) dtdy / s_GeHudScale);
    }
    const bool precise = s_GeRectFracPending; /* one-shot: this rect only */
    s_GeRectFracPending = false;

    /* GE: zero-extent texrects occur (text path with bailed textures); the
     * N64 RDP draws nothing for them, but the math below divides by the
     * extent - SIGFPE. Match hardware: draw nothing. */
    if (lrx <= ulx || lry <= uly) {
        return;
    }

    /* Font glyphs under the 2D filter: grow the rect half a texel per side
     * with a transparent border, so bilinear can finish the edge fade that
     * the tight glyph cells cut off. GE_NOGLYPHPAD=1 turns it off. */
    s_RectGlyphBorder = false;
    s_RectFontGlyph = false;
    int font_cw = 0, font_ch = 0;
    if (s_GeTextGlyphs && s_GeFontGlyph != 0 && dsdx > 0 && dtdy != 0
        && (rdp.other_mode_h & (3U << G_MDSFT_CYCLETYPE)) != G_CYC_COPY
        && portFontGlyph((int) (s_GeFontGlyph >> 8), (int) (s_GeFontGlyph & 0xFFu), &font_cw, &font_ch) != NULL) {
        /* A glyph from the player's own font: its picture has a clear margin of
         * PORT_FONT_PAD cart texels, so the rect grows by it, whatever filter_2d
         * says. As below, an edge textRender clipped stays where it is. */
        const int32_t ady = abs((int32_t) dtdy);
        const int32_t ex = (PORT_FONT_PAD * 4096 + dsdx / 2) / dsdx;
        const int32_t ey = (PORT_FONT_PAD * 4096 + ady / 2) / ady;
        if (flip) {   /* a sideways tab label: s runs down the rect, t backwards across it */
            ult += 32;   /* it starts at the last texel's near edge: take the far one */
            ulx -= ey;
            lrx += ey;
            uly -= ex;
            lry += ex;
            ult = (int16_t) (ult + ((ey * ady) >> 7));
        } else {
            const int32_t t1 = (int32_t) ult + (((lry - uly) * dtdy) >> 7);
            const bool growtop = ult <= 16;
            const bool growbot = t1 + 16 >= font_ch * 32;
            ulx -= ex;
            lrx += ex;
            if (growtop) {
                uly -= ey;
                ult = (int16_t) (ult - ((ey * dtdy) >> 7));
            }
            if (growbot) {
                lry += ey;
            }
        }
        uls = (int16_t) (uls - ((ex * dsdx) >> 7));
        s_RectFontGlyph = true;
    } else if (s_GeTextGlyphs && gfx_filter_2d != 0 && !flip && dsdx > 0 && dtdy > 0
        && (rdp.other_mode_h & (3U << G_MDSFT_CYCLETYPE)) != G_CYC_COPY) {
        static int glyphpad = -1;
        if (glyphpad < 0) {
            glyphpad = getenv("GE_NOGLYPHPAD") == NULL;
        }
        if (glyphpad) {
            const int32_t ex = (2048 + dsdx / 2) / dsdx;
            const int32_t ey = (2048 + dtdy / 2) / dtdy;
            /* A glyph that textRender clipped at a list's top or bottom starts
             * or ends inside its texture, so grow an edge only where it sits on
             * the texture's own edge (half a texel of slack); otherwise the ink
             * row past the cut would be drawn outside the clip. */
            const int32_t t0 = (int32_t) ult - (int32_t) rdp.texture_tile[tile].ult * 8;
            const int32_t t1 = t0 + (((lry - uly) * dtdy) >> 7);
            const int32_t th = ((int32_t) rdp.texture_tile[tile].lrt - (int32_t) rdp.texture_tile[tile].ult + 4) / 4;
            const bool growtop = t0 <= 16;
            const bool growbot = t1 + 16 >= th * 32;
            ulx -= ex;
            lrx += ex;
            if (growtop) {
                uly -= ey;
                ult = (int16_t) (ult - ((ey * dtdy) >> 7));
            }
            if (growbot) {
                lry += ey;
            }
            uls = (int16_t) (uls - ((ex * dsdx) >> 7));   /* rect units -> S10.5 texels */
            s_RectGlyphBorder = true;
        }
    }

    uint64_t saved_combine_mode = rdp.combine_mode;
    int32_t lrx0 = lrx, lry0 = lry;   /* pre-round-up extents (GE_RECTUV) */
    if ((rdp.other_mode_h & (3U << G_MDSFT_CYCLETYPE)) == G_CYC_COPY) {
        // Per RDP Command Summary Set Tile's shift s and this dsdx should be set to 4 texels
        // Divide by 4 to get 1 instead
        dsdx >>= 2;

        // Color combiner is turned off in copy mode
        gfx_dp_set_combine_mode(color_comb(0, 0, 0, G_CCMUX_TEXEL0), alpha_comb(0, 0, 0, G_ACMUX_TEXEL0), 0, 0);

        // Per documentation one extra pixel is added in this modes to each edge
        lrx += 1 << 2;
        lry += 1 << 2;
    } else {
        /* GE: 1/2-cycle rects use the (x << 2) - 1 idiom, but the RDP still
         * fills partially covered pixels, so round the lr edge up like the
         * hardware does. Otherwise thin gaps appear between 1px-row rects. */
        lrx0 = lrx;
        lry0 = lry;
        /* Skip this rounding for a grown glyph: its lr edge is sub-pixel on
         * purpose and the UVs already match it, so rounding up would stretch
         * the glyph w+1 texels over w+1.5 pixels. */
        if (!s_RectGlyphBorder && !s_RectFontGlyph && !precise) {
            lrx = (lrx + 3) & ~3;
            lry = (lry + 3) & ~3;
        }
    }

    /* GE_RECTDBG=1: dump icon-sized texrects (mine-icon extra-row hunt). */
    {
        static int rectdbg = -1;
        portEnvSet("GE_RECTDBG", &rectdbg);
        if (rectdbg) {
            int32_t h4 = lry - uly;
            if (h4 >= 48 && h4 <= 80) {
                fprintf(stderr, "gfx: rect ul=(%d,%d) lr=(%d,%d) lr0=(%d,%d) st=(%d,%d) dsdt=(%d,%d)\n",
                        ulx, uly, lrx, lry, lrx0, lry0, uls, ult, dsdx, dtdy);
            }
        }
    }

    // uls and ult are S10.5
    // dsdx and dtdy are S5.10
    // lrx, lry, ulx, uly are U10.2
    // lrs, lrt are S10.5

    const int16_t width = flip ? lry - uly : lrx - ulx;
    const int16_t height = flip ? lrx - ulx : lry - uly;
    float lrs = ((uls << 7) + dsdx * width) >> 7;
    float lrt = ((ult << 7) + dtdy * height) >> 7;

    /* Texrect UV cap: the round-up above makes the rect sample past its last
     * texel, a doubled edge row when upscaled, so UVs are capped at the
     * unrounded extent (GE_NORECTUV=1 turns this off). */
    {
        static int rectuv = -1;
        if (rectuv < 0) {
            rectuv = getenv("GE_NORECTUV") == NULL;
        }
        if (rectuv) {
            const int16_t width0 = flip ? lry0 - uly : lrx0 - ulx;
            const int16_t height0 = flip ? lrx0 - ulx : lry0 - uly;
            lrs = ((uls << 7) + dsdx * width0) >> 7;
            lrt = ((ult << 7) + dtdy * height0) >> 7;
        }
    }

    struct LoadedVertex* ul = &rsp.loaded_vertices[MAX_VERTICES + 0];
    struct LoadedVertex* ll = &rsp.loaded_vertices[MAX_VERTICES + 1];
    struct LoadedVertex* lr = &rsp.loaded_vertices[MAX_VERTICES + 2];
    struct LoadedVertex* ur = &rsp.loaded_vertices[MAX_VERTICES + 3];
    ul->u = uls;
    ul->v = ult;
    lr->u = lrs;
    lr->v = lrt;
    if (!flip) {
        ll->u = uls;
        ll->v = lrt;
        ur->u = lrs;
        ur->v = ult;
    } else {
        ll->u = lrs;
        ll->v = ult;
        ur->u = uls;
        ur->v = lrt;
    }

    if (s_RectFontGlyph) {
        /* The UVs so far are cart texels over the cell; the picture covers the cell
         * plus its margin. They are normalised by the cart texture's size (rows
         * padded to 8 texels), so scale by that over the picture's. */
        const float P = (float) PORT_FONT_PAD * 32.0f;
        const float ks = (float) ((font_cw + 7) & ~7) / (float) (font_cw + 2 * PORT_FONT_PAD);
        const float kt = (float) font_ch / (float) (font_ch + 2 * PORT_FONT_PAD);
        for (struct LoadedVertex* v : { ul, ll, lr, ur }) {
            v->u = (v->u + P) * ks;
            v->v = (v->v + P) * kt;
        }
    }

    uint8_t saved_tile = rdp.first_tile_index;
    if (saved_tile != tile) {
        rdp.textures_changed[0] = true;
        rdp.textures_changed[1] = true;
    }
    rdp.first_tile_index = tile;

    /* the rect's own UV span, for the sampler's "does this rect tile at all"
     * test (s_RectUv*, see the wrap override in gfx_sp_tri1) */
    s_RectUvS0 = (int32_t) ((uls < lrs) ? uls : lrs);
    s_RectUvS1 = (int32_t) ((uls < lrs) ? lrs : uls);
    s_RectUvT0 = (int32_t) ((ult < lrt) ? ult : lrt);
    s_RectUvT1 = (int32_t) ((ult < lrt) ? lrt : ult);
    s_RectUvValid = true;
    s_GeRectFracOn = precise;
    gfx_ge_draw_rect_pinned(ulx, uly, lrx, lry);
    s_GeRectFracOn = false;
    s_RectUvValid = false;
    s_RectGlyphBorder = false;
    s_RectFontGlyph = false;
    if (saved_tile != tile) {
        rdp.textures_changed[0] = true;
        rdp.textures_changed[1] = true;
    }
    rdp.first_tile_index = saved_tile;
    rdp.combine_mode = saved_combine_mode;
}

static void gfx_dp_image_rectangle(int32_t tile, int32_t w, int32_t h,
                                   int32_t ulx, int32_t uly, int16_t uls, int16_t ult,
                                   int32_t lrx, int32_t lry, int16_t lrs, int16_t lrt) {
    uint64_t saved_combine_mode = rdp.combine_mode;

    struct LoadedVertex* ul = &rsp.loaded_vertices[MAX_VERTICES + 0];
    struct LoadedVertex* ll = &rsp.loaded_vertices[MAX_VERTICES + 1];
    struct LoadedVertex* lr = &rsp.loaded_vertices[MAX_VERTICES + 2];
    struct LoadedVertex* ur = &rsp.loaded_vertices[MAX_VERTICES + 3];
    ul->u = uls * 32;
    ul->v = ult * 32;
    lr->u = lrs * 32;
    lr->v = lrt * 32;
    ll->u = uls * 32;
    ll->v = lrt * 32;
    ur->u = lrs * 32;
    ur->v = ult * 32;

    // ensure we have the correct texture size
    rdp.texture_tile[tile].line_size_bytes = w << rdp.texture_tile[tile].siz >> 1;
    rdp.texture_tile[tile].width = w;
    rdp.texture_tile[tile].height = h;
    rdp.texture_tile[tile].cms = 0;
    rdp.texture_tile[tile].cmt = 0;
    rdp.texture_tile[tile].shifts = 0;
    rdp.texture_tile[tile].shiftt = 0;
    auto& loadtex = rdp.loaded_texture[rdp.texture_tile[tile].tmem];
    loadtex.full_image_line_size_bytes = loadtex.line_size_bytes = rdp.texture_tile[tile].line_size_bytes;
    loadtex.size_bytes = loadtex.orig_size_bytes = loadtex.full_size_bytes = loadtex.line_size_bytes * h;

    uint8_t saved_tile = rdp.first_tile_index;
    if (saved_tile != tile) {
        rdp.textures_changed[0] = true;
        rdp.textures_changed[1] = true;
    }
    rdp.first_tile_index = tile;

    gfx_ge_draw_rect_pinned(ulx, uly, lrx, lry);
    if (saved_tile != tile) {
        rdp.textures_changed[0] = true;
        rdp.textures_changed[1] = true;
    }
    rdp.first_tile_index = saved_tile;

    rdp.combine_mode = saved_combine_mode;
}

static void gfx_dp_fill_rectangle(int32_t ulx, int32_t uly, int32_t lrx, int32_t lry) {
    if (s_GeHudScale != 1.f) {   /* G_HUDSCALE_EXT */
        ulx = gfx_ge_hud_scaled(ulx, s_GeHudPivotX);
        lrx = gfx_ge_hud_scaled(lrx, s_GeHudPivotX);
        uly = gfx_ge_hud_scaled(uly, s_GeHudPivotY);
        lry = gfx_ge_hud_scaled(lry, s_GeHudPivotY);
    }
    const bool precise = s_GeRectFracPending; /* one-shot: this rect only (G_NOOP tag 0x59) */
    s_GeRectFracPending = false;
    { /* GE bring-up (GE_DUMP_BOND): the sky-wedge fill hunt */
        static int logged = -1;
        if (logged < 0) logged = getenv("GE_DUMP_BOND") != NULL ? 0 : 999;
        if (logged < 20 && (rdp.fill_color.r | rdp.fill_color.g | rdp.fill_color.b) != 0) {
            logged++;
            fprintf(stderr, "fillrect: %d,%d..%d,%d rgb=%d,%d,%d zimg=%d\n",
                    ulx / 4, uly / 4, lrx / 4, lry / 4,
                    rdp.fill_color.r, rdp.fill_color.g, rdp.fill_color.b,
                    rdp.color_image_address == rdp.z_buf_address);
        }
    }
    if (rdp.color_image_address == rdp.z_buf_address) {
        // Don't clear Z buffer here since we already did it with glClear
        return;
    }
    /* MP split-screen: each player's z-clear sets the colour image to zbuf plus
     * the viewport's row offset and fills a quadrant rect, which the
     * exact-equality test above misses, so the 0xFFFC z pattern would flash
     * near-white over the other viewports. Any fill whose colour image lands
     * inside the z-buffer (max 440x330 16-bit) is treated as a depth clear. */
    if (rdp.z_buf_address != 0 &&
        rdp.color_image_address > rdp.z_buf_address &&
        (uint8_t*)rdp.color_image_address < (uint8_t*)rdp.z_buf_address + 440u * 330u * 2u &&
        rdp.fill_color.r >= 240 && rdp.fill_color.g >= 240 && rdp.fill_color.b >= 240) {
        return;
    }
    uint32_t mode = (rdp.other_mode_h & (3U << G_MDSFT_CYCLETYPE));

    // OTRTODO: This is a bit of a hack for widescreen screen fades, but it'll work for now...
    if (ulx == 0 && uly == 0 && lrx == 319 * 4 && lry == 239 * 4) {
        ulx = -1024;
        uly = -1024;
        lrx = 2048;
        lry = 2048;
    }

    if (mode == G_CYC_COPY || mode == G_CYC_FILL) {
        // Per documentation one extra pixel is added in this modes to each edge
        lrx += 1 << 2;
        lry += 1 << 2;
    }

    for (int i = MAX_VERTICES; i < MAX_VERTICES + 4; i++) {
        struct LoadedVertex* v = &rsp.loaded_vertices[i];
        v->color = rdp.fill_color;
    }

    uint64_t saved_combine_mode = rdp.combine_mode;

    if (mode == G_CYC_FILL) {
        gfx_dp_set_combine_mode(color_comb(0, 0, 0, G_CCMUX_SHADE), alpha_comb(0, 0, 0, G_ACMUX_SHADE), 0, 0);
    }

    s_GeRectFracOn = precise;
    {
        unsigned drawn_before = ge_tris_drawn;
        /* A marked full-screen wash (the gunbarrel's red and the fade after
         * it) must cover the whole window, not the pinned 4:3 band. The
         * mirror helper already widens mapping and scissor, and for a flat
         * colour mirroring looks the same as spanning, so it is reused. */
        if (!(gfx_ge_mirror_pillars && gfx_ge_aspect_pin != 0 &&
              gfx_ge_draw_rect_mirrored(ulx, uly, lrx, lry)))
        {
            /* Pin fill rects like texrects, so a fill (such as the watch
             * highlight) stays aligned with the text beside it. Fills that span
             * the full native width (letterbox bars, fades, sky) stay full. */
            const int32_t nw4 = (int32_t) gfx_current_native_viewport.width * 4;
            /* A fill covering the current raw scissor's x-range also counts as
             * spanning, such as the MP pause darkener over one quadrant. */
            const int32_t vsx0 = (int32_t) s_GeRawScissor.x * 4;
            const int32_t vsx1 = ((int32_t) s_GeRawScissor.x + (int32_t) s_GeRawScissor.width) * 4;
            /* ...and so does a fill marked PORT_HUD_ANCHOR_SPAN (sky.c's
             * backdrop), which in 3P/4P spans its quadrant under a full-screen
             * scissor. Pinning it would leave black strips beside each quadrant. */
            if (gfx_ge_aspect_pin == 1 && !(ulx <= 16 && lrx >= nw4 - 16) &&
                !(ulx <= vsx0 + 16 && lrx >= vsx1 - 16) && !gfx_ge_span_marker()) {
                gfx_ge_draw_rect_pinned(ulx, uly, lrx, lry);
            } else {
                gfx_draw_rectangle(ulx, uly, lrx, lry);
            }
        }
        {
            static int logged = -1;
            if (logged < 0) logged = getenv("GE_DUMP_BOND") != NULL ? 0 : 999;
            if (logged < 8 && (rdp.fill_color.r | rdp.fill_color.g | rdp.fill_color.b) != 0 &&
                rdp.color_image_address != rdp.z_buf_address) {
                logged++;
                fprintf(stderr, "fillrect drawn %+d scissor=%d,%d %ux%u\n",
                        (int)(ge_tris_drawn - drawn_before),
                        rdp.scissor.x, rdp.scissor.y, rdp.scissor.width, rdp.scissor.height);
            }
        }
    }
    s_GeRectFracOn = false;
    rdp.combine_mode = saved_combine_mode;
}
