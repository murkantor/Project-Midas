/* gfx_rdp_state.inl - aspect / HUD placement, viewport and scissor, and the
 * RDP tile, load and colour setters. Part of gfx_pc.cpp's translation unit. */

/* GE wide mouse aim (options.h PORT_HUD_ANCHOR_SPAN): the lone WIDE bit, no
 * side, brackets the aim sight when the crosshair may travel the whole
 * window. In a wide gameplay frame that texrect takes the WINDOW mapping
 * (mode 0 - native x 0..320 across the window, exactly the 3D's) instead
 * of the forced 4:3 band, so a sight drawn at unpinned coords lands on the
 * pixel the 3D aim ray passes through and can cross the side bands.
 * sky.c's backdrop fills carry it too (gfx_dp_fill_rectangle: a marked
 * fill is never pinned), so a 3P/4P quadrant's sky reaches its edges.
 * Pinned frames (pin 2) never see it. */
static inline bool gfx_ge_span_marker(void) {
    return gfx_ge_aspect_pin == 1 && (rsp.extra_geometry_mode & G_ASPECT_MODE_EXT) == G_ASPECT_WIDE_EXT;
}

static inline void gfx_update_aspect_mode(void) {
    if (gfx_ge_span_marker() || gfx_ge_con2d) {   /* the console spans the window (G_CONSOLE2D_EXT) */
        rsp.aspect_mode = 0;
    } else if (gfx_ge_aspect_pin == 2 || s_GeAspectForceCenter) {
        /* pinned frame (or pinned 2D draw): render in a centered
         * native-aspect band regardless of DL geometry-mode state -
         * unless the DL anchored this HUD element to an edge */
        const uint32_t anchor = gfx_ge_hud_anchor();
        rsp.aspect_mode = anchor ? anchor : G_ASPECT_CENTER_EXT;
    } else {
        /* ALWAYS re-derive from the DL state: rsp.aspect_mode is
         * persistent, so a forced CENTER from a pinned frame must not
         * leak into the next wide frame (GE never emits the EXT
         * geometry-mode command that would clear it). */
        rsp.aspect_mode = (rsp.extra_geometry_mode & G_ASPECT_MODE_EXT);
    }

    const uint32_t side = rsp.aspect_mode & G_ASPECT_CENTER_EXT;

    /* G_SUBSCREEN_EXT: a player's part is the window for the pass - its own
     * shape, or a 2P half (twice the window's width for its height) squeezes
     * the 3D to half its width (x *= aspect_scale / dims aspect). Player
     * windows: the viewport's own window, so the 3D map stays 1:1 */
    rsp.aspect_scale = rsp.aspect_mode ? gfx_current_native_aspect
                     : s_PwFrame ? s_GePresentAspect
                     : (gfx_ge_sub_players >= 2 ? gfx_current_dimensions.aspect_ratio
                                                : gfx_current_window_dimensions.aspect_ratio);

    {
        /* Per-viewport pin/anchors: every arm compresses about a fixed point c
         * with ofs = c * (window/native - 1). CENTER uses the current 3D
         * viewport's centre and LEFT/RIGHT its edges, which equal the old
         * window-based formulas for full-width viewports. */
        const float k = s_GePresentAspect / gfx_current_native_aspect - 1.f;

        if (side == G_ASPECT_LEFT_EXT) {
            rsp.aspect_ofs = (s_GeViewportCenterNdc - s_GeViewportHalfWndc * s_GeHudAnchorFrac) * k;
        } else if (side == G_ASPECT_RIGHT_EXT) {
            rsp.aspect_ofs = (s_GeViewportCenterNdc + s_GeViewportHalfWndc * s_GeHudAnchorFrac) * k;
        } else if (side == G_ASPECT_CENTER_EXT) {
            rsp.aspect_ofs = s_GeViewportCenterNdc * k;
        } else {
            rsp.aspect_ofs = 0.f;
        }
    }

    if (side && (rsp.aspect_mode & G_ASPECT_WIDE_EXT)) {
        constexpr float c = 16.f / 9.f;
        if (s_GePresentAspect > c) {
            rsp.aspect_ofs *= c / s_GePresentAspect;
        }
    }
}

static void gfx_sp_extra_geometry_mode(uint32_t clear, uint32_t set) {
    rsp.extra_geometry_mode &= ~clear;
    rsp.extra_geometry_mode |= set;
    rsp.aspect_mode = (rsp.extra_geometry_mode & G_ASPECT_MODE_EXT);
    gfx_update_aspect_mode();
}

/* s_GePresentAspect for a viewport/scissor centred at native (cx, cy): with
 * player windows the aspect of the window showing the player's rect that holds
 * the point (count 0 / no match: the main window's) */
static void gfx_pw_present_aspect_at(float cx, float cy) {
    float a = gfx_current_dimensions.aspect_ratio;
    if (s_PwFrame && s_PwRectCur.count > 0) {
        for (int i = 0; i < s_PwRectCur.count && i < 4; i++) {
            const int32_t* r = s_PwRectCur.r[i];
            if (r[2] > 0 && r[3] > 0 && cx >= (float) r[0] && cx < (float) (r[0] + r[2]) && cy >= (float) r[1] &&
                cy < (float) (r[1] + r[3])) {
                a = s_PwWinAspect[i];
                break;
            }
        }
    }
    s_GePresentAspect = a;
}

static void gfx_adjust_viewport_or_scissor(XYWidthHeight* area, bool preserve_aspect = false) {
    /* Scale both edges and take the size as their difference, rather than
     * truncating origin and size separately. That keeps the 3D viewport on
     * the same pixel rows as the 2D layer, so no seam line appears. */
    const float nx0 = (float) area->x;
    const float nx1 = nx0 + (float) area->width;
    const float ny0 = (float) (SCREEN_HEIGHT - area->y); /* bottom edge, from the bottom */
    const float ny1 = ny0 + (float) area->height;
    const int32_t ix0 = (int32_t) std::lround(nx0 * RATIO_X);
    const int32_t ix1 = (int32_t) std::lround(nx1 * RATIO_X);
    const int32_t iy0 = (int32_t) std::lround(ny0 * RATIO_Y);
    const int32_t iy1 = (int32_t) std::lround(ny1 * RATIO_Y);

    area->x = (int16_t) ix0;
    area->width = (uint32_t) (ix1 > ix0 ? ix1 - ix0 : 1);
    area->y = (int16_t) iy0;
    area->height = (uint32_t) (iy1 > iy0 ? iy1 - iy0 : 1);
    if (preserve_aspect) {
        // preserve native aspect ratio
        const float ratio = gfx_current_native_aspect / s_GePresentAspect;
        const float midx = gfx_current_dimensions.width * 0.5f;
        area->x = midx + (area->x - midx) * ratio;
        /* the ofs is post-compression in the vertex map ((ofs+x)*scale), so
         * its window-px shift carries the same ratio factor - keeps the
         * banded scissor on the per-viewport pin's pixels (ofs was always 0
         * here before the per-viewport centre) */
        area->x += rsp.aspect_ofs * ratio * gfx_current_dimensions.width * 0.5f;
        area->width *= ratio;
    }

    const struct GfxDimensions* fd = &gfx_current_dimensions;

    if (gfx_ge_sub_players >= 2) {
        /* the part is the window for this pass: just move it into place */
        area->x = (int16_t) (area->x + (int32_t) std::lround(gfx_ge_sub_ox));
        area->y = (int16_t) (area->y + (int32_t) std::lround(gfx_ge_sub_oy));
        fd = &gfx_ge_sub_full_dims;
    }

    if (!game_renders_to_framebuffer ||
        (gfx_msaa_level > 1 && !s_PwFrame && fd->width == gfx_current_game_window_viewport.width &&
            fd->height == gfx_current_game_window_viewport.height)) {
        if (!game_renders_to_framebuffer) {
            /* PILLARBOX: the centring offset is for drawing straight into
             * the window; an MSAA framebuffer of the window's size gets it
             * from the present blit instead (gfx_opengl present_x) */
            area->x += gfx_current_game_window_viewport.x;
        }
        area->y += gfx_current_window_dimensions.height -
                    (gfx_current_game_window_viewport.y + gfx_current_game_window_viewport.height);
    }
}

static void gfx_calc_and_set_viewport(const Vp_t* viewport) {
    // 2 bits fraction
    float width = 2.0f * viewport->vscale[0] / 4.0f;
    float height = 2.0f * viewport->vscale[1] / 4.0f;
    float x = (viewport->vtrans[0] / 4.0f) - width / 2.0f;
    float y = ((viewport->vtrans[1] / 4.0f) + height / 2.0f);

    rdp.viewport.x = x;
    rdp.viewport.y = y;
    rdp.viewport.width = width;
    rdp.viewport.height = height;

    gfx_pw_present_aspect_at(x + width * 0.5f, y - height * 0.5f);

    /* per-viewport pin centre (see s_GeViewportCenterNdc): captured in
     * NATIVE units before the window adjust; snapped to 0 for full-width
     * viewports so solo/2P keep the exact old map */
    if (gfx_current_native_viewport.width > 0) {
        s_GeViewportCenterNdc =
            (x + width * 0.5f) / ((float) gfx_current_native_viewport.width * 0.5f) - 1.f;
        if (s_GeViewportCenterNdc > -0.005f && s_GeViewportCenterNdc < 0.005f) {
            s_GeViewportCenterNdc = 0.f;
        }
        s_GeViewportHalfWndc = width / (float) gfx_current_native_viewport.width;
        if (s_GeViewportHalfWndc > 0.995f) {
            s_GeViewportHalfWndc = 1.f; /* full-width: exact old anchors */
        }
    }

    gfx_adjust_viewport_or_scissor(&rdp.viewport);

    rdp.viewport_or_scissor_changed = true;

    gfx_update_aspect_mode(); /* rsp.aspect_ofs depends on the viewport centre */
}

static void gfx_sp_movemem(uint8_t index, uint8_t offset, const void* data) {
    switch (index) {
        case G_MV_VIEWPORT:
            gfx_calc_and_set_viewport((const Vp_t*)data);
            break;
        case G_MV_LOOKATY:
        case G_MV_LOOKATX:
            // I think this is only really used for guLookAtReflect
            index = !((index - G_MV_LOOKATY) / 2);
            rsp.lookat[index] = ((const Light *)data)->l;
            rsp.lookat_enabled = (index == 0) || (rsp.lookat[1].dir[0] || rsp.lookat[1].dir[1]);
            rsp.lights_changed = true;
            break;
        case G_MV_L0:
        case G_MV_L1:
        case G_MV_L2:
            // NOTE: reads out of bounds if it is an ambient light
            memcpy(rsp.current_lights + (index - G_MV_L0) / 2, data, sizeof(Light_t));
            break;
    }
}

static void gfx_sp_moveword(uint8_t index, uint16_t offset, uint32_t data) {
    switch (index) {
        case G_MW_NUMLIGHT:
            // Ambient light is included
            // The 31th bit is a flag that lights should be recalculated
            rsp.current_num_lights = (data - 0x80000000U) / 32;
            rsp.lights_changed = 1;
            break;
        case G_MW_FOG:
            rsp.fog_mul = (int16_t)(data >> 16);
            rsp.fog_offset = (int16_t)data;
            break;
        case G_MW_SEGMENT: {
            // offset = segment*4; the array has 16 slots. The old `& 0xff`
            // mask let a misdecoded moveword write up to 1KB past the array
            // (silent corruption, surfaces later) - drop it loudly instead.
            uint32_t seg = offset >> 2;
            if (seg < 16) {
                segmentPointers[seg] = data;
#ifdef GE_XBOX
                if (ge_xbox_trace_dl) {
                    portXboxTrace("dl: segment %u = %08x", (unsigned)seg, (unsigned)data);
                }
#endif
            } else {
                fprintf(stderr, "gfx: G_MW_SEGMENT index %u out of range (dropped)\n", seg);
            }
            break;
        }
    }
}

static void gfx_sp_texture(uint16_t sc, uint16_t tc, uint8_t level, uint8_t tile, uint8_t on) {
    rsp.texture_scaling_factor.s = sc;
    rsp.texture_scaling_factor.t = tc;
    rdp.tex_max_lod = level;
    if (rdp.first_tile_index != tile) {
        rdp.textures_changed[0] = true;
        rdp.textures_changed[1] = true;
        rdp.first_tile_index = tile;
        ge_state_serial++; /* value-sensitive, see ge_state_serial */
    }
}

static void gfx_dp_set_scissor(uint32_t mode, uint32_t ulx, uint32_t uly, uint32_t lrx, uint32_t lry) {
    float x = ulx / 4.0f;
    float y = lry / 4.0f;
    float width = (lrx - ulx) / 4.0f;
    float height = (lry - uly) / 4.0f;

    rdp.scissor.x = x;
    rdp.scissor.y = y;
    rdp.scissor.width = width;
    rdp.scissor.height = height;

    /* native-units copy, pre-banding: the mirror-pillar overlay path widens
     * its scissor to this (the player's own viewport) - s_GeRawScissor */
    s_GeRawScissor.x = (int16_t) x;
    s_GeRawScissor.y = (int16_t) y;
    s_GeRawScissor.width = (uint32_t) width;
    s_GeRawScissor.height = (uint32_t) height;

    gfx_pw_present_aspect_at(x + width * 0.5f, y - height * 0.5f);

    /* MP divider leak: rsp.aspect_mode is persistent and the pinned-texrect
     * transient leaves it at CENTER, so a scissor decoded between one player's
     * HUD and the next player's world inherited the looser band mapping, and GL
     * clips at the scissor, not the viewport, so edge triangles rasterised into
     * the divider. The mode is re-derived here with the same rule as draws:
     * wide frames get the full mapping, fully-pinned frames keep the band. */
    gfx_update_aspect_mode();
    /* An edge-anchored HUD bracket (gfx_ge_hud_anchor) must not band the
     * scissor: the scissor is persistent and the bracket ends before the
     * next centred element, which would then be clipped to the wrong band.
     * Wide frames keep the full-window scissor under an anchor. */
    gfx_adjust_viewport_or_scissor(&rdp.scissor, rsp.aspect_mode != 0 && gfx_ge_hud_anchor() == 0);

    rdp.viewport_or_scissor_changed = true;
}

/* A render tile's parameters changed: only the texel slot(s) currently mapped
 * to that tile need re-importing, since SETTILEs for other mip levels or the
 * load tile bind nothing. The slot-to-tile mapping itself only moves via
 * G_TEXTURE and the LOD bits of SETOTHERMODE, which flag both slots. */
static inline void ge_tile_touched(uint8_t tile) {
    for (int i = 0; i < 2; i++) {
        if (rdp.first_tile_index + gfx_lod_tile_offset(i) == tile) {
            rdp.textures_changed[i] = true;
        }
    }
    ge_state_serial++;
}

static void gfx_dp_set_texture_image(uint32_t format, uint32_t size, uint32_t width, uint32_t tex_flags, const void* addr) {
    if (ge_texlog_now()) {
        fprintf(stderr, "texlog: SETTIMG %p format/size=%u/%u width=%u\n", addr, format, size, width);
    }
    rdp.texture_to_load.addr = (const uint8_t*)addr;
    rdp.texture_to_load.siz = size;
    rdp.texture_to_load.width = width;
    rdp.texture_to_load.tex_flags = tex_flags;
}

static void gfx_dp_set_tile(uint8_t fmt, uint32_t siz, uint32_t line, uint32_t tmem, uint8_t tile, uint32_t palette,
                            uint32_t cmt, uint32_t maskt, uint32_t shiftt, uint32_t cms, uint32_t masks,
                            uint32_t shifts) {
    // OTRTODO:
    // SUPPORT_CHECK(tmem == 0 || tmem == 256);
    if (ge_texlog_now()) {
        fprintf(stderr, "texlog: SETTILE tile=%u fmt=%u siz=%u tmem=%u line=%u pal=%u\n",
                tile, fmt, siz, tmem, line, palette);
    }
    if (cms == G_TX_WRAP && masks == G_TX_NOMASK) {
        cms = G_TX_CLAMP;
    }
    if (cmt == G_TX_WRAP && maskt == G_TX_NOMASK) {
        cmt = G_TX_CLAMP;
    }

    if (fmt == G_IM_FMT_RGBA && siz < G_IM_SIZ_16b) {
        // HACK: sometimes the game will submit G_IM_FMT_RGBA, G_IM_SIZ_8b/4b, intending it to read as CI8/CI4 with RGBA16 palette
        fmt = G_IM_FMT_CI;
    } else if (fmt == G_IM_FMT_IA && siz == G_IM_SIZ_32b) {
        // HACK: ... and sometimes it submits this, apparently intending it to be I8
        fmt = G_IM_FMT_I;
        siz = G_IM_SIZ_8b;
    }

    masks = (masks == G_TX_NOMASK) ? 0 : masks;
    maskt = (maskt == G_TX_NOMASK) ? 0 : maskt;
    line *= 8;
    {
        /* Value-sensitive: GE re-states the same tile thousands of times a
         * frame, and an unchanged SETTILE must not invalidate the hoisted draw
         * state or split the batch (see ge_state_serial). */
        const auto& t = rdp.texture_tile[tile];
        if (t.palette == palette && t.fmt == fmt && t.siz == siz && t.cms == cms && t.cmt == cmt &&
            t.masks == masks && t.maskt == maskt && t.shifts == shifts && t.shiftt == shiftt &&
            t.line_size_bytes == line && t.tmem == tmem) {
            return;
        }
    }
    rdp.texture_tile[tile].palette = palette; // palette should set upper 4 bits of color index in 4b mode
    rdp.texture_tile[tile].fmt = fmt;
    rdp.texture_tile[tile].siz = siz;
    rdp.texture_tile[tile].cms = cms;
    rdp.texture_tile[tile].cmt = cmt;
    rdp.texture_tile[tile].masks = masks;
    rdp.texture_tile[tile].maskt = maskt;
    rdp.texture_tile[tile].shifts = shifts;
    rdp.texture_tile[tile].shiftt = shiftt;
    rdp.texture_tile[tile].line_size_bytes = line;
    rdp.texture_tile[tile].tmem = tmem;

    ge_tile_touched(tile);
}

static void gfx_dp_set_tile_size(uint8_t tile, uint16_t uls, uint16_t ult, uint16_t lrs, uint16_t lrt) {
    if (ge_texlog_now()) {
        fprintf(stderr, "texlog: SETTILESIZE tile %u s=[%u,%u] t=[%u,%u] -> %ux%u texels\n",
                tile, uls, lrs, ult, lrt, (lrs - uls + 4) / 4, (lrt - ult + 4) / 4);
    }
    {
        const auto& t = rdp.texture_tile[tile];
        if (t.uls == uls && t.ult == ult && t.lrs == lrs && t.lrt == lrt) {
            return; /* value-sensitive, see gfx_dp_set_tile */
        }
    }
    rdp.texture_tile[tile].uls = uls;
    rdp.texture_tile[tile].ult = ult;
    rdp.texture_tile[tile].lrs = lrs;
    rdp.texture_tile[tile].lrt = lrt;
    rdp.texture_tile[tile].width = (lrs - uls + 4) / 4;
    rdp.texture_tile[tile].height = (lrt - ult + 4) / 4;
    ge_tile_touched(tile);
}

static void gfx_dp_load_tlut(uint8_t tile, uint32_t uls, uint32_t ult, uint32_t lrs, uint32_t lrt) {
    g_PortHwLoad.loads++;
    g_PortHwLoad.lbytes += ((lrs - uls) + 1u) * 2u; /* GE HW pacing */
    // SUPPORT_CHECK(tile == G_TX_LOADTILE);
    SUPPORT_CHECK(rdp.texture_to_load.siz == G_IM_SIZ_16b);
    SUPPORT_CHECK(rdp.texture_tile[tile].tmem >= 256);

    // GE's gDPLoadTLUTCmd2 (gbi_extension.h, ZX Spectrum screen) ORs 0xff0
    // into both words, decoding as ult == lrt == 1020 with uls == 0. The
    // palette still starts at the SETTIMG address; without this clamp base
    // would be computed pitch*1020 entries out of bounds.
    if (uls == 0 && ult == lrt) {
        ult = 0;
        lrt = 0;
    }

    /* A TLUT load that restates what is already there (same tile rectangle,
     * same source, same entries) changes nothing a draw derives from, so it
     * need not invalidate the hoisted triangle state: `restated` collects
     * exactly the fields this function writes, compared before each write. */
    bool restated = rdp.texture_tile[tile].uls == uls && rdp.texture_tile[tile].ult == ult
        && rdp.texture_tile[tile].lrs == lrs && rdp.texture_tile[tile].lrt == lrt;
    rdp.texture_tile[tile].uls = uls;
    rdp.texture_tile[tile].ult = ult;
    rdp.texture_tile[tile].lrs = lrs;
    rdp.texture_tile[tile].lrt = lrt;

    const uint32_t width = (lrs - uls + 1);
    const uint32_t height = (lrt - ult + 1);
    const uint32_t pitch = rdp.texture_to_load.width + 1;
    const uint32_t count =  width * height;
    const uint16_t *base = (const uint16_t *)rdp.texture_to_load.addr + pitch * ult + uls;
    const uint8_t* const old_addrs[2] = { rdp.palette_addrs[0], rdp.palette_addrs[1] };
    const uint32_t old_count256 = rdp.palette_count256;

    if (rdp.texture_tile[tile].tmem == 256) {
        rdp.palette_addrs[0] = (const uint8_t *)base;
        rdp.palette_count256 = count > 256 ? 256 : count;
        if (count >= 256) {
            rdp.palette_addrs[1] = (const uint8_t *)(base + 128);
        }
    } else {
        rdp.palette_addrs[1] = (const uint8_t *)base;
    }

    const uint32_t palofs = rdp.texture_tile[tile].tmem - 256;
    SUPPORT_CHECK(palofs + count <= 256);

    uint16_t *dst = rdp.palette + palofs;
    static bool block_init = false; /* the block hashes below cover the whole palette */
    restated = restated && block_init && rdp.palette_addrs[0] == old_addrs[0] && rdp.palette_addrs[1] == old_addrs[1]
        && rdp.palette_count256 == old_count256 && memcmp(dst, base, count * 2u) == 0;
    /* (twenty-fifth build tried a memcmp early-out here; the twenty-sixth
     * run showed Cradle's TLUTs really change between loads - it was a net
     * cost, so: copy, then fingerprint. The compare above only spares the
     * invalidation at the end.) */
    memcpy(dst, base, count * 2u); /* native texel convention (see import_texture_rgba16) */

    { /* fingerprint the whole active palette (see rdp.palette_sum); it is
       * hashed per 16-entry block and only the blocks this load touched are
       * rehashed, then combined order-sensitively. */
        uint32_t* block_hash = rdp.palette_block_hash;
        const uint32_t b0 = palofs >> 4;
        const uint32_t b1 = (palofs + count - 1u) >> 4;
        for (uint32_t b = block_init ? b0 : 0u; b < 16u; b++) {
            if (block_init && b > b1) break;
            uint32_t h = 2166136261u;
            const uint16_t* e = rdp.palette + b * 16u;
            for (uint32_t i = 0; i < 16u; ++i) {
                h = (h ^ e[i]) * 16777619u;
            }
            block_hash[b] = h;
        }
        block_init = true;
        uint32_t sum = 2166136261u;
        for (uint32_t b = 0; b < 16u; b++) { /* order-sensitive, so the block number still counts here */
            sum = (sum ^ block_hash[b]) * 16777619u;
        }
        rdp.palette_sum = sum;
        rdp.palette_ci8_hash_ok = false; /* any TLUT load can change the CI8 range */
    }

    if (ge_texlog_now()) {
        fprintf(stderr, "texlog: LOADTLUT tmem=%u base=%p count=%u palsum=%08x pal01=%04x,%04x\n",
                rdp.texture_tile[tile].tmem, (const void*)base, count, rdp.palette_sum,
                rdp.palette[0], rdp.palette[1]);
    }

    if (!restated) {
        rdp.textures_changed[0] = rdp.textures_changed[1] = true;
        ge_state_serial++;
    }
}

static void gfx_dp_load_block(uint8_t tile, uint32_t uls, uint32_t ult, uint32_t lrs, uint32_t dxt) {
    if (ge_texlog_now()) {
        /* GE pool records stamp their texture number 8 bytes before the
         * data (texload writes *(s16*)leftpos = texnum, then +=8) */
        int texnum = -1;
        if ((uintptr_t)rdp.texture_to_load.addr > 8) {
            texnum = *(const int16_t*)(rdp.texture_to_load.addr - 8);
        }
        fprintf(stderr, "texlog: LOADBLOCK tile=%u tmem=%u addr=%p lrs=%u dxt=%u texnum=%d\n",
                tile, rdp.texture_tile[tile].tmem, rdp.texture_to_load.addr, lrs, dxt, texnum);
    }
    // SUPPORT_CHECK(tile == G_TX_LOADTILE);
    SUPPORT_CHECK(uls == 0);
    SUPPORT_CHECK(ult == 0);

    // The lrs field rather seems to be number of pixels to load
    uint32_t orig_size_bytes = (lrs + 1) << rdp.texture_to_load.siz >> 1;
    g_PortHwLoad.loads++;
    g_PortHwLoad.lbytes += orig_size_bytes; /* GE HW pacing: the TMEM DMA the RDP waited on */
    const uint32_t size_bytes = orig_size_bytes;

    LoadedTexture& loaded_texture = rdp.loaded_texture[rdp.texture_tile[tile].tmem];
    rdp.texture_to_load.tmem = rdp.texture_tile[tile].tmem;
    if (loaded_texture.addr == rdp.texture_to_load.addr && loaded_texture.orig_size_bytes == orig_size_bytes &&
        loaded_texture.size_bytes == size_bytes && loaded_texture.full_size_bytes == size_bytes &&
        loaded_texture.line_size_bytes == size_bytes && loaded_texture.full_image_line_size_bytes == size_bytes &&
        loaded_texture.tex_flags == rdp.texture_to_load.tex_flags &&
        ge_tmem_block_is_registered(rdp.texture_to_load.addr, rdp.texture_tile[tile].tmem, orig_size_bytes)) {
        /* Value-sensitive: the same texture re-loaded at the same TMEM leaves
         * the TMEM record, cache key and bound texture unchanged, so skip it.
         * An entry import_texture rewrote for a mip tile fails this compare and
         * takes the full path. */
        return;
    }
    loaded_texture.orig_size_bytes = orig_size_bytes;
    loaded_texture.size_bytes = size_bytes;
    loaded_texture.full_size_bytes = size_bytes;
    loaded_texture.line_size_bytes = size_bytes;
    loaded_texture.full_image_line_size_bytes = size_bytes;
    loaded_texture.tex_flags = rdp.texture_to_load.tex_flags;
    loaded_texture.addr = rdp.texture_to_load.addr;

    ge_tmem_register_block(rdp.texture_to_load.addr, rdp.texture_tile[tile].tmem, orig_size_bytes);

    /* (the shadow TMEM mirror is deferred: ge_shadow_tmem_materialize) */

    rdp.textures_changed[0] = rdp.textures_changed[1] = true;
    ge_state_serial++;
}

static void gfx_dp_load_tile(uint8_t tile, uint32_t uls, uint32_t ult, uint32_t lrs, uint32_t lrt) {
    g_PortHwLoad.loads++;
    g_PortHwLoad.lbytes += (((lrs - uls) + 1u) * ((lrt - ult) + 1u)) << rdp.texture_to_load.siz >> 1; /* GE HW pacing */
    SUPPORT_CHECK(tile == G_TX_LOADTILE);

    uint32_t offset_x = uls >> G_TEXTURE_IMAGE_FRAC;
    uint32_t offset_y = ult >> G_TEXTURE_IMAGE_FRAC;
    uint32_t tile_width = ((lrs - uls) >> G_TEXTURE_IMAGE_FRAC) + 1;
    uint32_t tile_height = ((lrt - ult) >> G_TEXTURE_IMAGE_FRAC) + 1;
    uint32_t full_image_width = rdp.texture_to_load.width + 1;

    uint32_t offset_x_in_bytes = offset_x << rdp.texture_to_load.siz >> 1;
    uint32_t tile_line_size_bytes = tile_width << rdp.texture_to_load.siz >> 1;
    uint32_t full_image_line_size_bytes = full_image_width << rdp.texture_to_load.siz >> 1;

    uint32_t orig_size_bytes = tile_line_size_bytes * tile_height;
    uint32_t size_bytes = orig_size_bytes;
    uint32_t start_offset_bytes = full_image_line_size_bytes * offset_y + offset_x_in_bytes;

    LoadedTexture& loaded_texture = rdp.loaded_texture[rdp.texture_tile[tile].tmem];
    rdp.texture_to_load.tmem = rdp.texture_tile[tile].tmem;
    loaded_texture.orig_size_bytes = orig_size_bytes;
    loaded_texture.size_bytes = size_bytes;
    loaded_texture.full_size_bytes = full_image_line_size_bytes * tile_height;
    loaded_texture.full_image_line_size_bytes = full_image_line_size_bytes;
    loaded_texture.line_size_bytes = tile_line_size_bytes;
    loaded_texture.tex_flags = rdp.texture_to_load.tex_flags;
    loaded_texture.addr = rdp.texture_to_load.addr + start_offset_bytes;

    rdp.texture_tile[tile].uls = uls;
    rdp.texture_tile[tile].ult = ult;
    rdp.texture_tile[tile].lrs = lrs;
    rdp.texture_tile[tile].lrt = lrt;
    rdp.texture_tile[tile].width = ((lrs - uls) >> G_TEXTURE_IMAGE_FRAC) + 1;
    rdp.texture_tile[tile].height = ((lrt - ult) >> G_TEXTURE_IMAGE_FRAC) + 1;

    rdp.textures_changed[0] = rdp.textures_changed[1] = true;
}

static void gfx_dp_set_combine_mode(uint32_t rgb, uint32_t alpha, uint32_t rgb_cyc2, uint32_t alpha_cyc2) {
    const uint64_t cm = rgb | (alpha << 16) | ((uint64_t)rgb_cyc2 << 28) | ((uint64_t)alpha_cyc2 << 44);
    if (cm != rdp.combine_mode) {
        rdp.combine_mode = cm;
        ge_state_serial++; /* value-sensitive, see ge_state_serial */
    }
}

static inline uint32_t color_comb(uint32_t a, uint32_t b, uint32_t c, uint32_t d) {
    return (a & 0xf) | ((b & 0xf) << 4) | ((c & 0x1f) << 8) | ((d & 7) << 13);
}

static inline uint32_t alpha_comb(uint32_t a, uint32_t b, uint32_t c, uint32_t d) {
    return (a & 7) | ((b & 7) << 3) | ((c & 7) << 6) | ((d & 7) << 9);
}

static void gfx_dp_set_grayscale_color(uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    rdp.grayscale_color.r = r;
    rdp.grayscale_color.g = g;
    rdp.grayscale_color.b = b;
    rdp.grayscale_color.a = a;
}

static void gfx_dp_set_env_color(uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    rdp.env_color.r = r;
    rdp.env_color.g = g;
    rdp.env_color.b = b;
    rdp.env_color.a = a;
}

static void gfx_dp_set_prim_color(uint8_t m, uint8_t l, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    { /* diagnostic (GE_PRIMZERO=1): zero prim rgb - isolates ADDPRIM
       * tinting (used to find the blue Depot floor bug) */
        static int primzero = -1;
        portEnvSet("GE_PRIMZERO", &primzero);
        if (primzero) {
            r = g = b = 0;
        }
    }
    rdp.prim_lod_fraction = l;
    rdp.prim_min_level = m;
    rdp.prim_color.r = r;
    rdp.prim_color.g = g;
    rdp.prim_color.b = b;
    rdp.prim_color.a = a;
    rdp.fill_color.r = r;
    rdp.fill_color.g = g;
    rdp.fill_color.b = b;
    rdp.fill_color.a = a;
    rdp.tex_min_lod = m;

}

static void gfx_dp_set_fog_color(uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    rdp.fog_color.r = r;
    rdp.fog_color.g = g;
    rdp.fog_color.b = b;
    rdp.fog_color.a = a;
}

/* exact 8-bit fill colour from viSetFillColor's tagged NOOP (see fr.c):
 * valid for exactly the next SETFILLCOLOR, beating the RGBA5551 roundtrip
 * that drew the sky backdrop band a few steps off the fans' env colour */
static uint32_t s_GeExactFillRGB;
static int s_GeExactFillValid;

static void gfx_dp_set_fill_color(uint32_t packed_color) {
    uint16_t col16 = (uint16_t)packed_color;
    uint32_t r = col16 >> 11;
    uint32_t g = (col16 >> 6) & 0x1f;
    uint32_t b = (col16 >> 1) & 0x1f;
    uint32_t a = col16 & 1;
    if (s_GeExactFillValid) {
        s_GeExactFillValid = 0;
        rdp.fill_color.r = (s_GeExactFillRGB >> 16) & 0xFF;
        rdp.fill_color.g = (s_GeExactFillRGB >> 8) & 0xFF;
        rdp.fill_color.b = s_GeExactFillRGB & 0xFF;
        rdp.fill_color.a = 255;
        return;
    }
    rdp.fill_color.r = SCALE_5_8(r);
    rdp.fill_color.g = SCALE_5_8(g);
    rdp.fill_color.b = SCALE_5_8(b);
    rdp.fill_color.a = a * 255;
}

static void gfx_dp_set_subpixel_offset(int16_t x, int16_t y) {
    rdp.subpixel_ofs_x = x;
    rdp.subpixel_ofs_y = y;
}
