/* gfx_interp.inl - the display-list interpreter: other-mode / geometry-mode
 * setters, segment addressing and gfx_run_dl. Part of gfx_pc.cpp's translation
 * unit. */

static void gfx_dp_set_z_image(void* z_buf_address) {
    rdp.z_buf_address = z_buf_address;
}

static void gfx_dp_set_color_image(uint32_t format, uint32_t size, uint32_t width, void* address) {
    rdp.color_image_address = address;
}

static void gfx_sp_set_other_mode(uint32_t shift, uint32_t num_bits, uint64_t mode) {
    uint64_t mask = (((uint64_t)1 << num_bits) - 1) << shift;
    const uint64_t om_old = rdp.other_mode_l | ((uint64_t)rdp.other_mode_h << 32);
    const uint64_t om = (om_old & ~mask) | mode;
    if (om == om_old) {
        return; /* value-sensitive (1,100 SETOTHERMODE_H a frame), see ge_state_serial */
    }
    rdp.other_mode_l = (uint32_t)om;
    rdp.other_mode_h = (uint32_t)(om >> 32);
    {
        uint32_t nf = rdp.other_mode_h & (3U << G_MDSFT_TEXTLUT);
        if (ge_texlog_now() && nf != rdp.palette_fmt) {
            fprintf(stderr, "texlog: TEXTLUT %u -> %u\n",
                    rdp.palette_fmt >> G_MDSFT_TEXTLUT, nf >> G_MDSFT_TEXTLUT);
        }
        const bool tex_lod = (rdp.other_mode_h & G_TL_LOD) != 0;
        const bool tex_detail = (rdp.other_mode_h & (2U << G_MDSFT_TEXTDETAIL)) == G_TD_DETAIL;
        if (nf != rdp.palette_fmt || tex_lod != rdp.tex_lod || tex_detail != rdp.tex_detail) {
            /* the TLUT format is part of the CI cache key, and the LOD bits
             * move the slot -> tile mapping (gfx_lod_tile_offset): both
             * slots must re-import */
            rdp.textures_changed[0] = rdp.textures_changed[1] = true;
        }
        rdp.palette_fmt = nf;
        rdp.tex_lod = tex_lod;
        rdp.tex_detail = tex_detail;
    }
    ge_state_serial++;
}

static void gfx_dp_set_other_mode(uint32_t h, uint32_t l) {
    rdp.other_mode_h = h;
    rdp.other_mode_l = l;
}

/* Debug builds: every pointer a DL word resolves to must sit in the pinned
 * window, or a 64-bit build would have truncated it (port_hostptr.h). */
#if defined(GE_DEBUG) || !defined(NDEBUG)
static inline void *seg_addr_checked(void *p, uint32_t w1) {
    if (p != nullptr && !PORT_IS_HOST_ADDR32(p)) {
        sysFatalError("seg_addr: word %08x resolved to %p, outside the pinned window", (unsigned)w1, p);
    }
    return p;
}
#else
#define seg_addr_checked(p, w1) (p)
#endif

/* A DL word is 32-bit on every host (Gwords); widening it is exact because
 * host pointers are pinned below 0x80000000. */
static inline void *seg_addr(uint32_t w1) {
    // PD's tagged form: segmented addresses carry bit 0 (their asset
    // preprocessor stamps it).
    if (w1 & 1) {
        // seg 0 is reserved and doesn't count here
        const uintptr_t seg = (w1 & 0x0f000000u) >> 24;
        if (seg && segmentPointers[seg]) {
            const uintptr_t addr = (w1 & 0x00fffffeu);
            return seg_addr_checked((void *)(segmentPointers[seg] + addr), w1);
        }
    }
    /* GE form: compiled-in asset data embeds untagged segment words such as
     * 0x03000000, so any low word whose segment slot is installed is resolved.
     * This is safe only because no host pointer lives below 0x10000000 (see
     * CMakeLists and portGetMempArena). */
    /* Xbox: the image occupies the segment-0/1 word range (port_hostptr.h) */
    if (!PORT_IS_HOST_ADDR(w1)) {
        const uintptr_t seg = w1 >> 24;
        if (seg >= 1 && seg <= 15 && segmentPointers[seg]) {
            return seg_addr_checked((void *)(segmentPointers[seg] + (w1 & 0x00ffffffu)), w1);
        }
    }
    return seg_addr_checked((void *)(uintptr_t)w1, w1);
}

uintptr_t clearMtx;

/* GE bring-up diagnostics (see the unknown-opcode default case) */
extern "C" {
    extern void *gunbarrelgfxListPointer;
    extern int barrelDisplayListPtr; /* title.c: an s32 holding a pinned pointer */
    extern int current_menu;
}
#define ge_gunbarrelgfxListPointer gunbarrelgfxListPointer
#define ge_barrelDisplayListPtr ((void *)(uintptr_t)(unsigned)barrelDisplayListPtr)
#define ge_current_menu current_menu

#define DL_JUMP_RING_LEN 512
static struct DlJumpEntry {
    const Gfx* cmd;
    uint32_t w0, w1;
} s_DlJumpRing[DL_JUMP_RING_LEN];
static uint32_t s_DlJumpRingIdx;

/* Opcodes that never change the derived draw state (see ge_state_serial),
 * plus the value-sensitive setters whose handlers bump the serial
 * themselves and only when a field actually changed (most state commands
 * just restate the current value). The colour setters feed per-vertex
 * emission straight from rdp and are not part of the hoisted state;
 * anything not listed still bumps per command. */
struct GeHotOps {
    uint8_t op[256];
    constexpr GeHotOps() : op() {
        op[(uint8_t)G_SETTILE] = 1;          /* gfx_dp_set_tile */
        op[(uint8_t)G_SETTILESIZE] = 1;      /* gfx_dp_set_tile_size */
        op[(uint8_t)G_SETOTHERMODE_H] = 1;   /* gfx_sp_set_other_mode */
        op[(uint8_t)G_SETOTHERMODE_L] = 1;
        op[(uint8_t)G_SETCOMBINE] = 1;       /* gfx_dp_set_combine_mode */
        op[(uint8_t)G_SETGEOMETRYMODE] = 1;  /* gfx_sp_geometry_mode */
        op[(uint8_t)G_CLEARGEOMETRYMODE] = 1;
        op[(uint8_t)G_TEXTURE] = 1;          /* gfx_sp_texture */
        op[(uint8_t)G_SETTIMG] = 1;          /* only stages the next load */
        op[(uint8_t)G_LOADBLOCK] = 1;        /* gfx_dp_load_block */
        op[(uint8_t)G_LOADTLUT] = 1;         /* gfx_dp_load_tlut */
        op[(uint8_t)G_SETPRIMCOLOR] = 1;
        op[(uint8_t)G_SETENVCOLOR] = 1;
        op[(uint8_t)G_SETFOGCOLOR] = 1;
        op[(uint8_t)G_SETFILLCOLOR] = 1;
        op[(uint8_t)G_TRI1] = 1;
        op[(uint8_t)G_TRI4] = 1;
        op[(uint8_t)G_VTX] = 1;
        op[(uint8_t)G_DL] = 1;
        op[(uint8_t)G_PORTCACHE_EXT] = 1;    /* a registration marker, not state */
        op[(uint8_t)G_ENDDL] = 1;
        op[(uint8_t)G_MTX] = 1;
        op[(uint8_t)G_POPMTX] = 1;
        op[(uint8_t)G_MOVEMEM] = 1;   /* viewport (flag-gated), lights, lookat: per-vertex */
        op[(uint8_t)G_MOVEWORD] = 1;  /* fog registers, segments, numlights: per-vertex */
        op[(uint8_t)G_RDPPIPESYNC] = 1;
        op[(uint8_t)G_RDPLOADSYNC] = 1;
        op[(uint8_t)G_RDPTILESYNC] = 1;
        op[(uint8_t)G_RDPFULLSYNC] = 1;
        op[(uint8_t)G_NOOP] = 1;
    }
};
static constexpr GeHotOps ge_hot_ops;

/* G_NOOP's w1 carries the port's own tags: a second, small opcode space */
static void gfx_run_noop_tag(const Gfx* cmd) {
    if ((cmd->words.w1 & 0xFFFF0000u) == GE_SKY_SEQ_MAGIC) {
        /* sky float-sidechannel pairing marker (sky.c emits it
         * immediately before the RDP triangle's HALF stream) */
        s_GeSkyPendingSeq = cmd->words.w1 & 0xFFFFu;
        s_GeSkyPendingValid = 1;
    } else if ((cmd->words.w1 >> 24) == 0x46u) {
        /* exact fill colour marker from viSetFillColor (fr.c) */
        s_GeExactFillRGB = cmd->words.w1 & 0x00FFFFFFu;
        s_GeExactFillValid = 1;
    } else if ((cmd->words.w1 >> 24) == 0x47u) {
        /* font glyph run on / off (textrelated.c PORT_TEXT_GLYPHS) */
        s_GeTextGlyphs = (cmd->words.w1 & 1u) != 0;
        /* ... and, from portFontTag, which picture of the player's font the next
         * glyph is (set << 16 | character << 8; 0 = the cart's own pixels) */
        if (s_GeFontGlyph != ((cmd->words.w1 >> 8) & 0xFFFFu)) {
            s_GeFontGlyph = (cmd->words.w1 >> 8) & 0xFFFFu;
            rdp.textures_changed[0] = true;   /* a letter and its outline share the cart's pixels */
        }
    } else if ((cmd->words.w1 >> 24) == 0x58u) {
        /* HUD scale bracket (options.c portHudScaleBegin): pivot x, y in U10.2 */
        s_GeHudBracket = (cmd->words.w1 & 0x00FFFFFFu) != 0x00FFFFFFu;
        s_GeHudBracketPivotX = (float) ((cmd->words.w1 >> 12) & 0xFFFu);
        s_GeHudBracketPivotY = (float) (cmd->words.w1 & 0xFFFu);
    } else if ((cmd->words.w1 >> 24) == 0x59u) {
        /* the next rect's edge fractions (bondwalk2.c portRectPreciseTag) */
        for (int i = 0; i < 4; i++) {
            s_GeRectFrac[i] = (float) ((cmd->words.w1 >> (18 - 6 * i)) & 0x3Fu) * (1.0f / 64.0f);
        }
        s_GeRectFracPending = true;
    }
}

static void gfx_run_dl(Gfx* cmd);

/* G_DL (call): run the list at w1, through the room / part cache when
 * G_PORTCACHE_EXT named it or it is already known there. */
static void gfx_run_dl_call(const Gfx* cmd) {
    Gfx* subGFX = (Gfx*)seg_addr(cmd->words.w1);

    if (roc_next_kind != 0) { /* G_PORTCACHE_EXT named this list */
        if (subGFX != nullptr && gfx_room_cache != 0 && !s_XrayOn) {
            if (roc_next_kind == 1) {
                portRoomCacheRegister(roc_next_arg, subGFX);
            } else if (roc_next_kind == 2 && gfx_room_cache == 2 && roc_next_arg >= 0 && roc_next_arg < 16) {
                portPartCacheRegister(subGFX, (const void*)segmentPointers[roc_next_arg]);
            }
        }
        roc_next_kind = 0;
    }
    if (subGFX != nullptr) {
        /* G_XRAY_EXT: an X-ray body runs in the interpreter
         * (the retained replays draw under their own state) */
        RocRoom* rr = (gfx_room_cache != 0 && roc_capturing == nullptr && roc_walk == nullptr && !s_XrayOn) ? roc_find(subGFX) : nullptr;
        if (rr == nullptr && gfx_room_cache == 2 && roc_capturing == nullptr && roc_walk == nullptr && !s_XrayOn) {
            rr = roc_part_find(subGFX, (const void*)segmentPointers[4]); /* SPSEGMENT_MODEL_VTX */
            if (rr == nullptr) {
                rr = roc_part_find(subGFX, (const void*)segmentPointers[5]); /* SPSEGMENT_MODEL_COL1: gun-DL nodes (model.c modelRenderNodeGundl) */
            }
        }
        /* A part list's draws were captured under the render
         * state its model set up outside the list (model.c
         * modelApplyRenderMode*); a chr fading out runs the
         * same list under a translucent state, so a mismatch
         * falls back to the interpreter, and an uncacheable
         * part is retried under a state it has not failed
         * under. */
        const uint64_t sig = (rr != nullptr && rr->kind == 1) ? roc_entry_sig() : 0;
        const uint32_t origin_saved = ge_tri_origin;
        if (rr != nullptr && rr->kind == 1 && rr->state != 1 && sig != rr->sig) {
            /* another entry state than this entry's capture: its own
             * variant entry (allocated on first sight, captured next) */
            const uint64_t vkey = roc_part_vkey(rr->dl, rr->vtx, sig);
            RocRoom* v = roc_part_find_key(vkey);
            if (v == nullptr) {
                v = roc_part_alloc(rr->dl, rr->vtx, vkey);
                if (v != nullptr) v->sig = sig;
            }
            if (v != nullptr) rr = v;
        }
        if (rr != nullptr && rr->kind == 1 && rr->state == 2 && sig != rr->sig) {
            roc_stat_part_sigmiss++;
            ge_tri_origin = 4;
            gfx_run_dl(subGFX);
        } else if (rr != nullptr && rr->state == 2) {
            bool ok;
            if (rr->kind == 1 || rr->passthrough) {
                ok = roc_walk_begin(*rr);
                if (ok) {
                    ge_tri_origin = 6;
                    gfx_run_dl(subGFX);
                    roc_walk_end(*rr);
                }
            } else {
                ok = rr->gpu_buffer >= 0 ? roc_replay_gpu(*rr) : roc_replay(*rr);
            }
            if (!ok) {
                gfx_run_dl(subGFX);
            }
        } else if (rr != nullptr && (rr->state == 1 || (rr->state == 3 && rr->kind == 1 && sig != rr->sig))) {
            roc_capture_begin(*rr);
            rr->sig = sig;
            ge_tri_origin = 5;
            gfx_run_dl(subGFX);
            roc_capture_end(*rr);
        } else {
            if (rr != nullptr && rr->state == 3) {
                ge_tri_origin = rr->kind == 1 ? 3 : 2;
            } else if (rr == nullptr && gfx_room_cache == 2 && ge_tri_origin == 0
                       && portIsDynVertexPointer((const void*)segmentPointers[4])) {
                ge_tri_origin = 7; /* a list on per-frame vertices: never registered */
            }
            gfx_run_dl(subGFX);
        }
        ge_tri_origin = origin_saved;
    }
}

static void gfx_run_dl(Gfx* cmd) {
    Gfx* dListStart = cmd;

    if (ge_dbg_dl_on < 0) {
        ge_dbg_dl_on = getenv("GE_TRACE_DL") != NULL || getenv("GE_TRACE_DL_FRAME") != NULL;
    }

    for (;;) {
        if (cmd == s_RangeEnd) {
            return;   /* G_RUNRANGE_EXT: the stretch is done */
        }
        uint32_t opcode = cmd->words.w0 >> 24;
        roc_cur_cmd = cmd;
        if (roc_walk != nullptr) {
            /* GPU part replay: the list's state and matrix commands run as
             * usual; vertex loads and triangles are skipped, and a retained
             * draw is issued where its first triangle was captured */
            if (opcode == (uint8_t)G_VTX) {
                /* the matrix these vertices would have been transformed with */
                const uint32_t rel = roc_mtx_gen - roc_walk_gen0;
                if (rel < ROC_WALK_GENS && !roc_walk_gen_valid[rel]) {
                    memcpy(roc_walk_mp[rel], rsp.MP_matrix, sizeof(roc_walk_mp[rel]));
                    memcpy(roc_walk_mv[rel], rsp.modelview_matrix_stack[rsp.modelview_matrix_stack_size - 1], sizeof(roc_walk_mv[rel]));
                    roc_walk_gen_valid[rel] = 1;
                }
                if (!roc_walk->passthrough) {
                    ++cmd;
                    continue;
                }
                /* passthrough list: its interpreter triangles need the vertices */
            } else if (opcode == (uint8_t)G_TRI1 || opcode == (uint8_t)G_TRI4) {
                if (roc_walk_tri(cmd)) {
                    ++cmd;
                    continue;
                }
                /* a passthrough triangle: the interpreter draws it */
            }
            /* The texture-load chain of every limb (SETTIMG / SETTILE /
             * LOADBLOCK / LOADTLUT / SETTILESIZE and syncs) is state the
             * captured draws already carry
             * (roc_apply_state binds their nodes), so it is skipped; the
             * interpreter's tile state stays at its pre-list values, which the
             * next interpreter draw re-states anyway. Matrices, segments,
             * colours and modes still run. */
            if (gfx_xbox_part_skiptex && !roc_walk->passthrough && opcode != (uint8_t)G_VTX
                && opcode != (uint8_t)G_TRI1 && opcode != (uint8_t)G_TRI4) {
                switch (opcode) {
                    case (uint8_t)G_SETTIMG: case (uint8_t)G_SETTILE: case (uint8_t)G_SETTILESIZE:
                    case (uint8_t)G_LOADBLOCK: case (uint8_t)G_LOADTILE: case (uint8_t)G_LOADTLUT:
                    case (uint8_t)G_RDPPIPESYNC: case (uint8_t)G_RDPLOADSYNC: case (uint8_t)G_RDPTILESYNC:
                        ++cmd;
                        continue;
                    default:
                        break;
                }
            }
        }
        roc_dbg_ops[opcode]++;
        g_PortHwLoad.cmds++;
        if (!ge_hot_ops.op[opcode]) {
            ge_state_serial++;
        }
#ifdef GE_XBOX
        if (ge_xbox_trace_dl) {
            ++ge_xbox_cmds;
            if (ge_xbox_cmds <= 2048 || (ge_xbox_cmds % 256u) == 0u) {
                portXboxTrace("dl: cmd %u at %p op %02x w0 %08x w1 %08x", ge_xbox_cmds, (void*)cmd, (unsigned)opcode, (unsigned)cmd->words.w0, (unsigned)cmd->words.w1);
            }
        }
#endif
        if (ge_dbg_dl_on) {
            ge_dbg_trace_dl(cmd, opcode);
        }
        switch (opcode) {
                // RSP commands:
            case G_SPNOOP: // 0x00 in GE's plain-F3D gbi.h: a zero Gfx word must NOT pop the matrix stack
                break;
            case G_NOOP: // 0xC0; also G_SETTEX, which texLoadFromGdl expands CPU-side before we run
                gfx_run_noop_tag(cmd);
                break;
            case G_MTX: {
                gfx_sp_matrix(C0(16, 8), (const int32_t*)seg_addr(cmd->words.w1));
                break;
            }
            case (uint8_t)G_POPMTX: // 0xBD via GE's gbi.h
                gfx_sp_pop_matrix(1);
                break;
            case (uint8_t)G_CULLDL: // 0xBE: defensive no-op (GE never culls CPU-side here)
                break;
            case (uint8_t)G_LINE3D: // 0xB5: defensive no-op
                break;
            case G_MOVEMEM:
                gfx_sp_movemem(C0(16, 8), 0, seg_addr(cmd->words.w1));
                break;
            case (uint8_t)G_MOVEWORD:
                gfx_sp_moveword(C0(0, 8), C0(8, 16), cmd->words.w1);
                break;
            case (uint8_t)G_TEXTURE:
                gfx_sp_texture(C1(16, 16), C1(0, 16), C0(11, 3), C0(8, 3), C0(0, 8));
                break;
            case G_VTX:
                gfx_sp_vertex(C0(0, 16) / sizeof(Vtx), C0(16, 4), (const Vtx*)seg_addr(cmd->words.w1));
                break;
            case G_DL:
                /* GE bring-up: ring-log every DL jump so the runaway fatal
                 * can name the parent that held a garbage pointer (the
                 * walker coasts megabytes through zero-fill before the
                 * unknown-opcode fatal fires - the ring survives that). */
                s_DlJumpRing[s_DlJumpRingIdx++ & (DL_JUMP_RING_LEN - 1)] = {
                    cmd, cmd->words.w0, cmd->words.w1
                };
                if (C0(16, 1) == 0) {
                    gfx_run_dl_call(cmd); /* pushes the return address: a nested run */
                } else {
                    cmd = (Gfx*)seg_addr(cmd->words.w1);
                    --cmd; // increase after break
                }
                break;
            case (uint8_t)G_ENDDL:
                return;
            case (uint8_t)G_SETGEOMETRYMODE:
                gfx_sp_geometry_mode(0, cmd->words.w1);
                break;
            case (uint8_t)G_CLEARGEOMETRYMODE:
                gfx_sp_geometry_mode(cmd->words.w1, 0);
                break;
            case G_EXTRAGEOMETRYMODE_EXT:
                /* GE: bit 24 = a HUD slide fraction in bits 16-23 (options.h PORT_HUD_ANCHOR) */
                s_GeHudAnchorFrac = (cmd->words.w1 & 0x01000000u) ? (float) ((cmd->words.w1 >> 16) & 0xFF) / 255.f : 1.f;
                gfx_sp_extra_geometry_mode(~C0(0, 24), cmd->words.w1 & 0x0000FFFFu);
                break;
            case (uint8_t)G_TRI1:
                gfx_sp_tri1(C1(16, 8) / 10, C1(8, 8) / 10, C1(0, 8) / 10, false);
                break;
            case (uint8_t)G_TRI4:
                gfx_sp_tri4(cmd);
                break;
            case (uint8_t)G_SETOTHERMODE_L:
                gfx_sp_set_other_mode(C0(8, 8), C0(0, 8), cmd->words.w1);
                break;
            case (uint8_t)G_SETOTHERMODE_H:
                gfx_sp_set_other_mode(C0(8, 8) + 32, C0(0, 8), (uint64_t)cmd->words.w1 << 32);
                break;
            // PD-only G_COL (0x07) removed: GE's 0x07 is G_RESERVED2, never
            // emitted; vertex colors live inline in the stock Vtx.

            // RDP Commands:
            case G_SETTIMG: {
                gfx_dp_set_texture_image(C0(21, 3), C0(19, 2), C0(0, 10), 0, seg_addr(cmd->words.w1));
                break;
            }
            case G_SETTIMG_FB_EXT:
                gfx_flush();
                gfx_rapi->select_texture_fb(cmd->words.w1);
                rdp.textures_changed[0] = false;
                rdp.textures_changed[1] = false;
                break;
            case G_SETGRAYSCALE_EXT:
                rdp.grayscale = cmd->words.w1;
                break;
            case G_LOADBLOCK:
                gfx_dp_load_block(C1(24, 3), C0(12, 12), C0(0, 12), C1(12, 12), C1(0, 12));
                break;
            case G_LOADTILE:
                gfx_dp_load_tile(C1(24, 3), C0(12, 12), C0(0, 12), C1(12, 12), C1(0, 12));
                break;
            case G_SETTILE:
                gfx_dp_set_tile(C0(21, 3), C0(19, 2), C0(9, 9), C0(0, 9), C1(24, 3), C1(20, 4), C1(18, 2), C1(14, 4),
                                C1(10, 4), C1(8, 2), C1(4, 4), C1(0, 4));
                break;
            case G_SETTILESIZE:
                gfx_dp_set_tile_size(C1(24, 3), C0(12, 12), C0(0, 12), C1(12, 12), C1(0, 12));
                break;
            case G_LOADTLUT:
                gfx_dp_load_tlut(C1(24, 3), C0(14, 10), C0(2, 10), C1(14, 10), C1(2, 10));
                break;
            case G_SETENVCOLOR:
                gfx_dp_set_env_color(C1(24, 8), C1(16, 8), C1(8, 8), C1(0, 8));
                break;
            case G_SETPRIMCOLOR:
                gfx_dp_set_prim_color(C0(8, 8), C0(0, 8), C1(24, 8), C1(16, 8), C1(8, 8), C1(0, 8));
                break;
            case G_SETFOGCOLOR:
                gfx_dp_set_fog_color(C1(24, 8), C1(16, 8), C1(8, 8), C1(0, 8));
                break;
            case G_SETFILLCOLOR:
                gfx_dp_set_fill_color(cmd->words.w1);
                break;
            case G_SETPRIMDEPTH: // 0xEE: boss.c VisCVG debug path emits it; z-from-prim-depth unsupported
                break;
            case G_SETBLENDCOLOR: // 0xF9: boss.c debug path; blend color unused by the shader pipeline
                break;
            case G_SETINTENSITY_EXT:
                gfx_dp_set_grayscale_color(C1(24, 8), C1(16, 8), C1(8, 8), C1(0, 8));
                break;
            case G_SETCOMBINE:
                gfx_dp_set_combine_mode(color_comb(C0(20, 4), C1(28, 4), C0(15, 5), C1(15, 3)),
                                        alpha_comb(C0(12, 3), C1(12, 3), C0(9, 3), C1(9, 3)),
                                        color_comb(C0(5, 4), C1(24, 4), C0(0, 5), C1(6, 3)),
                                        alpha_comb(C1(21, 3), C1(3, 3), C1(18, 3), C1(0, 3)));
                break;
            // G_SETPRIMCOLOR, G_CCMUX_PRIMITIVE, G_ACMUX_PRIMITIVE, is used by Goddard
            // G_CCMUX_TEXEL1, LOD_FRACTION is used in Bowser room 1
            case G_SETSUBPIXELOFFSET_EXT: {
                gfx_dp_set_subpixel_offset(C0(0, 16), C1(0, 16));
                break;
            }
            case G_TEXRECT:
            case G_TEXRECTFLIP: {
                int32_t lrx, lry, tile, ulx, uly;
                uint32_t uls, ult, dsdx, dtdy;
                lrx = C0(12, 12);
                lry = C0(0, 12);
                tile = C1(24, 3);
                ulx = C1(12, 12);
                uly = C1(0, 12);
                ++cmd;
                uls = C1(16, 16);
                ult = C1(0, 16);
                ++cmd;
                dsdx = C1(16, 16);
                dtdy = C1(0, 16);
                gfx_dp_texture_rectangle(ulx, uly, lrx, lry, tile, uls, ult, dsdx, dtdy, opcode == G_TEXRECTFLIP);
                break;
            }
            case G_FILLRECT:
                gfx_dp_fill_rectangle(C1(12, 12), C1(0, 12), C0(12, 12), C0(0, 12));
                break;
            case G_FILLRECT_WIDE_EXT: {
                int32_t lrx, lry, ulx, uly;
                lrx = (int32_t)(C0(0, 24) << 8) >> 8;
                lry = (int32_t)(C1(0, 24) << 8) >> 8;
                ++cmd;
                ulx = (int32_t)(C0(0, 24) << 8) >> 8;
                uly = (int32_t)(C1(0, 24) << 8) >> 8;
                gfx_dp_fill_rectangle(ulx, uly, lrx, lry);
                break;
            }
            case G_TEXRECT_WIDE_EXT: {
                int32_t lrx, lry, tile, ulx, uly;
                uint32_t uls, ult, dsdx, dtdy;
                bool flip;
                lrx = (int32_t)((C0(0, 24) << 8)) >> 8;
                lry = (int32_t)((C1(0, 24) << 8)) >> 8;
                tile = C1(24, 3);
                flip = C1(27, 1);
                ++cmd;
                ulx = (int32_t)((C0(0, 24) << 8)) >> 8;
                uly = (int32_t)((C1(0, 24) << 8)) >> 8;
                ++cmd;
                uls = C0(16, 16);
                ult = C0(0, 16);
                dsdx = C1(16, 16);
                dtdy = C1(0, 16);
                gfx_dp_texture_rectangle(ulx, uly, lrx, lry, tile, uls, ult, dsdx, dtdy, flip);
                break;
            }
            case G_IMAGERECT_EXT: {
                int16_t tile, iw, ih;
                int16_t x0, y0, s0, t0;
                int16_t x1, y1, s1, t1;
                tile = C0(0, 3);
                iw = C1(16, 16);
                ih = C1(0, 16);
                ++cmd;
                x0 = C0(16, 16);
                y0 = C0(0, 16);
                s0 = C1(16, 16);
                t0 = C1(0, 16);
                ++cmd;
                x1 = C0(16, 16);
                y1 = C0(0, 16);
                s1 = C1(16, 16);
                t1 = C1(0, 16);
                gfx_dp_image_rectangle(tile, iw, ih, x0, y0, s0, t0, x1, y1, s1, t1);
                break;
            }
            case G_SETSCISSOR:
                gfx_dp_set_scissor(C1(24, 2), C0(12, 12), C0(0, 12), C1(12, 12), C1(0, 12));
                break;
            case G_SETZIMG:
                gfx_dp_set_z_image(seg_addr(cmd->words.w1));
                break;
            case G_SETCIMG:
                gfx_dp_set_color_image(C0(21, 3), C0(19, 2), C0(0, 11), seg_addr(cmd->words.w1));
                break;
            case G_SETFB_EXT:
                gfx_flush();
                if (cmd->words.w1) {
                    // don't care about noise here
                    gfx_set_framebuffer(cmd->words.w1, 1.f);
                    fbActive = true;
                } else {
                    gfx_reset_framebuffer();
                    fbActive = false;
                }
                break;
            case G_COPYFB_EXT:
                gfx_copy_framebuffer(C0(11, 11), C0(0, 11), (int16_t)C1(16, 16), (int16_t)C1(0, 16), C0(22, 1));
                break;
            case G_RDPSETOTHERMODE:
                gfx_dp_set_other_mode(C0(0, 24), cmd->words.w1);
                break;
            case G_INVALTEXCACHE_EXT:
                if (cmd->words.w1) {
                    gfx_texture_cache_delete((const uint8_t *)seg_addr(cmd->words.w1));
                } else {
                    gfx_texture_cache_clear();
                }
                break;
            case (uint8_t)G_RDPHALF_1:
            case (uint8_t)G_RDPHALF_2:
            case (uint8_t)G_RDPHALF_CONT:
                /* skyRender computes raw RDP triangle commands on the CPU
                 * (G_TRI_FILL / G_TRI_SHADE_TXTR: sky and water) and streams
                 * them as half words; reassemble and rasterize them. */
                gfx_rdp_half(cmd->words.w1);
                break;
            case G_RDPFLUSH_EXT:
                gfx_flush();
                break;
            case G_CLEAR_DEPTH_EXT:
                gfx_flush();
                gfx_rapi->clear_framebuffer(false, true);
                break;
            case G_DXLU_NEWVIEW_EXT:
                gfx_dxlu_new_view();
                break;
            case G_DXLU_GROUP_EXT:
                if (!s_XrayOn) {
                    gfx_dxlu_group(cmd->words.w1);
                }
                break;
            case G_XRAY_EXT:
                gfx_flush();
                {
                    static int pull_init = 0;
                    if (!pull_init) {
                        const char* e = getenv("GE_XRAYPULL");
                        pull_init = 1;
                        if (e != NULL) s_XrayPull = (float) atof(e);
                    }
                }
                s_XrayOn = (cmd->words.w0 & 1u) != 0;
                s_XrayTint.r = (uint8_t) (cmd->words.w1 >> 24);
                s_XrayTint.g = (uint8_t) (cmd->words.w1 >> 16);
                s_XrayTint.b = (uint8_t) (cmd->words.w1 >> 8);
                s_XrayTint.a = (uint8_t) cmd->words.w1;
                ge_state_serial++;   /* the hoisted tri state keys on it */
                break;
            case G_RUNRANGE_EXT: {
                Gfx* start = (Gfx*) seg_addr(cmd->words.w1);
                const uint32_t n = cmd->words.w0 & 0xffffffu;
                if (start != nullptr && n != 0 && s_RangeEnd == nullptr) {
                    s_RangeEnd = start + n;
                    gfx_run_dl(start);
                    s_RangeEnd = nullptr;
                }
                break;
            }
            case G_PORTCACHE_EXT:
                /* GE: the next G_DL is a room list (kind 1: room index) or a model
                 * part list (kind 2: the segment its vertices load through) - the
                 * sim thread's registration, in stream order (roc_hooks.c) */
                roc_next_kind = (int)((cmd->words.w1 >> 16) & 0xffu);
                roc_next_arg = (int)(cmd->words.w1 & 0xffffu);
                break;
            case G_SUBSCREEN_EXT:
                gfx_flush();
                gfx_ge_sub_set((uint32_t) cmd->words.w1, (uint32_t) (cmd->words.w0 & 1u));
                if (!s_PwFrame) {
                    s_GePresentAspect = gfx_current_dimensions.aspect_ratio; /* the part's shape */
                }
                gfx_update_aspect_mode();                 /* the pins follow the part's shape */
                rdp.viewport_or_scissor_changed = true;   /* the pass sets its own next */
                break;
            case G_RECTSHIFT_EXT:
                gfx_flush();
                s_RectShiftX = (int32_t) (int16_t) ((cmd->words.w1 >> 16) & 0xffffu);
                s_RectShiftY = (int32_t) (int16_t) (cmd->words.w1 & 0xffffu);
                break;
            case G_RECTDEPTH_EXT:
                gfx_flush();
                s_RectDepthOn = (cmd->words.w0 & 1u) != 0;
                {
                    uint32_t bits = (uint32_t) cmd->words.w1;
                    memcpy(&s_RectDepthZ, &bits, sizeof(s_RectDepthZ));
                }
                ge_state_serial++;   /* the hoisted tri state keys on it */
                break;
            case G_HUDSCALE_EXT:
                gfx_flush();
                s_GeHudScale = (float) (cmd->words.w0 & 0xffffu) / 256.f;
                if (s_GeHudScale <= 0.f) {
                    s_GeHudScale = 1.f;
                }
                s_GeHudPivotX = (int32_t) (int16_t) ((cmd->words.w1 >> 16) & 0xffffu);
                s_GeHudPivotY = (int32_t) (int16_t) (cmd->words.w1 & 0xffffu);
                break;
            case G_CONSOLE2D_EXT:
                gfx_flush();
                gfx_ge_con2d_set((uint32_t) (cmd->words.w1 >> 16), (uint32_t) (cmd->words.w1 & 0xffffu));
                gfx_update_aspect_mode();
                rdp.viewport_or_scissor_changed = true;
                break;
            case G_MIRRORPILLAR_EXT:
                /* GE: bracket around a full-screen overlay whose side bands
                 * should be MIRRORED rather than stretched or left bare
                 * (blood_animation.c). Marker-driven so the frontend's own
                 * full-screen rects - logos, legal page - stay pinned. */
                gfx_ge_mirror_pillars = (cmd->words.w1 != 0);
                break;
            case G_DXLU_WORLDEND_EXT:
                /* world scene complete for this view: draw the sorted
                 * transparent set NOW, before the gun - the gun z-compares,
                 * and near glass drawn after it would win the depth test
                 * and paint over the weapon. */
                gfx_dxlu_draw();
                dxlu_closed = true;
                break;
            case G_RDPPIPESYNC:
            case G_RDPFULLSYNC:
            case G_RDPLOADSYNC:
            case G_RDPTILESYNC:
                break;
            default:
                /* GE bring-up: name the runaway. Print the title-sequence DL
                 * pointers so a stale/never-built sub-DL is identifiable
                 * (the walker treats 0x00/0xFF fill as NOOP/FULLSYNC and can
                 * coast far from the real culprit). */
                fprintf(stderr, "gfx: runaway context: menu=%d gunbarrelgfxList=%p barrelDL=%p dlStart=%p\n",
                        ge_current_menu, ge_gunbarrelgfxListPointer, ge_barrelDisplayListPtr, (void *)dListStart);
                {
                    /* last DL jumps, oldest first - the final entries name the
                     * parent DL that carried the garbage pointer */
                    uint32_t n = s_DlJumpRingIdx < 24 ? s_DlJumpRingIdx : 24;
                    uint32_t i;
                    fprintf(stderr, "gfx: last %u DL jumps (cmdaddr: w0 w1):\n", n);
                    for (i = s_DlJumpRingIdx - n; i != s_DlJumpRingIdx; i++) {
                        const struct DlJumpEntry* e = &s_DlJumpRing[i & (DL_JUMP_RING_LEN - 1)];
                        fprintf(stderr, "  %p: %08x %08x\n", (const void *)e->cmd, e->w0, e->w1);
                    }
                    fflush(stderr);
                }
                sysFatalError("Unknown GBI opcode 0x%02x at %p.\nw0 %08x\nw1 %08x", opcode, cmd, cmd->words.w0, cmd->words.w1);
                break;
        }
        ++cmd;
    }
}
