/* gfx_dxlu.inl - deferred sorted transparency: capture tables, the sorter and
 * the replay (gfx_dxlu_draw). Part of gfx_pc.cpp's translation unit. */

/* ---- GE port: deferred sorted transparency --------------------------------
 * GE mostly does not order its translucent surfaces (rooms only by portal-hop
 * depth - zero on open levels; nothing within a room's XLU list; props only
 * coarsely). On N64 the RDP coverage system (CLR_ON_CVG / CVG_DST_WRAP)
 * self-limits out-of-order XLU overlap so it doesn't matter; this renderer
 * has no coverage emulation, so out-of-order XLU alpha-blends inverted
 * ("back sorted" gantry panels on Cradle, and it shifts with every camera
 * move). Universal fix: capture every world-transparent triangle (depth
 * tested, no z-write, blended) instead of drawing it, then draw them all
 * back-to-front by view depth (clip w) before 2D/HUD rendering starts.
 * GE_NOXLUSORT=1 restores the old immediate path. */
#ifdef GE_XBOX
#define DXLU_MAX_TRIS 4096 /* 64 MB console: the capture buffers below scale with this (16384 = 9 MB of .bss) */
#else
#define DXLU_MAX_TRIS 16384
#endif
#define DXLU_MAX_VERT_FLOATS 32
#define DXLU_MAX_FLOATS (DXLU_MAX_TRIS * 3 * DXLU_MAX_VERT_FLOATS)
#define DXLU_MAX_STATES 1024

struct DXluState {
    struct ShaderProgram* prg;
    bool use_alpha;
    bool use_modulate;
    bool depth_test, depth_update, depth_compare, depth_source_prim;
    uint16_t zmode;
    uint8_t depth_mode_enc;
    struct XYWidthHeight viewport, scissor;
    bool tex_used[2];
    uint32_t tex_id[2];
    bool tex_linear[2];
    bool tex_mip[2]; /* GE N64 mipmaps: replay must re-assert the node's mip
                      * sampling, or a shared texture object is left un-mipped
                      * while its cache node still says mipped (latch stale) */
    uint32_t tex_cms[2], tex_cmt[2];
    uint8_t core_ok; /* solid-core XLU: 0 = drawn whole, sorted; 1 = its opaque texels (alpha >= T) write
                      * depth (gfx_dxlu_core_ok); 2 = a cut-out, cut at the mask's edge (gfx_dxlu_core_edge) */
};

struct DXluTri {
    float key;      /* secondary sort key (order within a group): max eye
                     * distance of the 3 vertices, see gfx_dxlu_vertex_dist. */
    float gkey;     /* primary sort key: the group's key (mean member distance for
                     * props, 0 = nearest for debris), = key for stray tris */
    float mind;     /* min / max eye distance of the 3 vertices (depth range) */
    float maxd;
    float bb[4];    /* screen bbox: xmin, xmax, ymin, ymax (x/w, y/w) */
    float e[9];     /* the 3 vertices in eye space (gfx_dxlu_vertex_eye) */
    uint32_t grp;   /* 0 = stray tri, else the unit id gfx_dxlu_group() closed over it */
    uint32_t scope; /* 0 = none, else the room-block scope id open at capture
                     * (bg.c room loop B: the room's XLU list + that room's
                     * prop alpha passes share one scope - authored order) */
    uint32_t state; /* index into dxlu_states */
    uint32_t offset;
    uint16_t nfloats;
    uint8_t gmode;  /* group mode of grp (1 prop, 2 debris, 3 room, 4 glued decals) */
    uint8_t eye_ok; /* e[]/bb[] valid (perspective P, w > 0) */
    uint8_t nocore; /* solid-core XLU: this triangle keeps the legacy sorted draw. Bit 0
                     * (DXLU_NOCORE_AUTHORED): an authored pair, decided per frame by
                     * gfx_dxlu_core_authored; bit 1 (DXLU_NOCORE_GLUED): captured inside a
                     * no-split bracket (dxlu_nosplit) */
    float pb;       /* solid-core XLU: the projection's z/w intercept b in the float stream's z units (the stamp push) */
    int32_t ret;    /* fiftieth build: >= 0 = a retained-buffer triangle (dxlu_ret_units index), no floats */
    uint32_t ret_first; /* its first vertex index in the retained buffer (3 consecutive) */
};

/* a draw unit of the sorted pass: one prop/effect group (submission order
 * inside), one room group (GE_XLU_ROOMUNITS=1 only; per-tri inside) or one
 * stray tri. Built by gfx_dxlu_draw from the capture order. */
struct DXluUnit {
    uint32_t first, count; /* member tris: dxlu_tris[first .. first+count) */
    float key;             /* sort key (= members' gkey) */
    float mind, maxd;      /* depth range over the members */
    float bb[4];           /* screen bbox over the members */
    bool plane_ok;         /* all members coplanar: n.p + d = 0, eye side d > 0 */
    float n[3], d;
    uint32_t scope;        /* room-block scope id of the members (0 = none) */
    uint8_t mode;          /* 0 stray, 1 prop, 2 debris (pinned last), 3 room,
                            * 4 glued decals (pinned first) */
    bool cut;              /* solid-core XLU: a cut-out unit (no opaque texel of it depends on the
                            * order): it sits out the plane pass */
    bool lazy;             /* its bounds (depth range, box, plane) are not computed yet: a cut-out
                            * unit that leaves the order needs them only if a prop shares its room
                            * block (gfx_dxlu_core_authored) */
};

static float dxlu_vbo[DXLU_MAX_FLOATS];
static uint32_t dxlu_vbo_len;
static struct DXluState dxlu_states[DXLU_MAX_STATES];
static uint32_t dxlu_num_states;
static struct DXluTri dxlu_tris[DXLU_MAX_TRIS];
static uint32_t dxlu_num_tris;
static uint32_t dxlu_sort_idx[DXLU_MAX_TRIS];
static struct DXluUnit dxlu_units[DXLU_MAX_TRIS];
static uint32_t dxlu_unit_order[DXLU_MAX_TRIS];
/* Translucent triangles of a captured list keep object-space vertices in its
 * retained buffer and are enqueued to the sorter at replay (keys, depth range,
 * eye-space corners and screen box come from a bare matrix multiply). The
 * sorted pass then draws each run by an index list (retained_draw_indexed), so
 * there is no interpreter transform and the walked list skips its G_VTX. */
#define DXLU_MAX_RET_UNITS 256
struct DXluRetUnit {
    int desc;
    float mvp[16];
    float fx[4], fogp[4], fogsel[4], fog_rgb[3], decal[4];
    float lights[20];
    bool has_lights;
    float prim_env[12];
    uint32_t cull_mode;
    float pb;       /* solid-core XLU: the projection's z/w intercept b at enqueue (the stamp push) */
    uint8_t nmats;
    uint8_t mat_slot[16];
    float mats[16][16];
};
static struct DXluRetUnit dxlu_ret_units[DXLU_MAX_RET_UNITS];
static uint32_t dxlu_num_ret_units;
static uint32_t roc_stat_tri_xluret;
static uint32_t roc_stat_xlu_planar_units;
extern "C" uint32_t gfx_xbox_xlu_planar_units = 1; /* [display] xbox_xlu_planar_units: 0 = retained XLU triangles stay one sorter unit each (bisect) */
extern "C" uint32_t gfx_xbox_xlu_retained = 1; /* [display] xbox_xlu_retained: 0 = XLU triangles of retained lists stay on the interpreter (passthrough walk; bisect) */
static void roc_xlu_replay_unit(int32_t unit, const uint16_t* idx, uint32_t n); /* gfx_roomcache.inl */
static uint8_t dxlu_unit_moved[DXLU_MAX_TRIS];
static uint32_t dxlu_group_count; /* unit ids handed out this capture */
/* capture window: true from the moment the deferred set is flushed for a
 * view until the next view begins - the gun/HUD overlay regime draws
 * z-comparing sub-parts (sights, watch glass) that must stay immediate
 * and in submission order, not join the next world's sorted set. */
static bool dxlu_closed;
/* G_DXLU_GROUP_EXT: a run of captured tris that must keep their SUBMISSION
 * order (the N64 layering) while still sorting as one unit against the rest
 * of the scene. GE's explosion renderer draws its puffs oldest-first so the
 * freshest, brightest ones land on top regardless of depth, and lv.c draws
 * the flying debris after every prop so it is always over the fireball;
 * per-tri depth sorting broke both (a dim old puff nearer the camera buried
 * the bright core, chunks vanished inside the ball, and the look changed
 * with every step around it). On group end every member tri gets the same
 * key - the mean of its members (mode 1) or 0 = nearest (mode 2, for the
 * debris pass that vanilla draws last) - and std::stable_sort keeps their
 * order within it. */
static bool dxlu_group_open;
static uint32_t dxlu_group_start;
static uint32_t dxlu_group_mode;
static uint32_t dxlu_group_depth;
/* room-block scope (marker mode 5 begin / 6 end, bg.c room loop B): tris
 * captured inside share a scope id. Vanilla draws a room's XLU list, then
 * THAT room's props' alpha passes - the props must paint over their own
 * room's XLU whatever the depths say (Jungle: the shrub prop sits BEHIND
 * the vine-curtain tri by eye distance, yet the console shows it in front
 * purely by submission order). Scopes are orthogonal to groups. */
static uint32_t dxlu_scope_cur;
static uint32_t dxlu_scope_count;
/* no-split bracket (marker mode 8 begin / 9 end, propobj.c): a prop that
 * carries bullet holes in its alpha pass (a glass pane and the cracks glued
 * to it). The holes are plain XLU_SURF quads ON the pane's plane - no decal
 * mode, the console needs none because nothing there writes depth - so the
 * pair's layering is submission order and nothing else. Split, the cracks
 * (masks: cut-outs) and the pane's opaque texels wrote depth on one plane
 * and every later draw of the pair tied against it under GL_LESS: the holes
 * flickered with the camera (Murk, 2026-11-21). Triangles captured inside
 * the bracket keep the legacy sorted draw (DXluTri.nocore bit 1) and are
 * never drawn directly. Orthogonal to groups; a counter, so it may nest.
 * GE_XLU_NOGLUE=1 ignores the marker (A/B: the flicker back). */
#define DXLU_NOCORE_AUTHORED 1
#define DXLU_NOCORE_GLUED 2
static uint32_t dxlu_nosplit;
static uint32_t dxlu_trace_mark[DXLU_MAX_TRIS / 32]; /* GE_DXLU_TRACE bitmap */

static bool gfx_dxlu_enabled(void) {
    static int enabled = -1;
    if (enabled < 0) {
        enabled = getenv("GE_NOXLUSORT") == NULL;
    }
    return enabled != 0;
}

static uint32_t dxlu_core_tris; /* captured triangles whose state is core_ok, this capture */
/* solid-core XLU, direct cut-outs: the rim of a retained cut-out draw whose
 * core was drawn directly (gfx_dxlu_core_direct 3) - the draw whole, no
 * triangles: a retained unit and a state, drawn after every core */
struct DXluRim {
    int32_t unit;
    uint32_t state;
};
static struct DXluRim dxlu_rims[DXLU_MAX_RET_UNITS];
static uint32_t dxlu_num_rims;
static void roc_xlu_replay_whole(int32_t unit); /* gfx_roomcache.inl */
static const float* roc_xlu_decal_override; /* the stamp pass's push, in place of a retained unit's decal vector */

static void gfx_dxlu_reset(void) {
    dxlu_core_tris = 0;
    dxlu_num_rims = 0;
    dxlu_vbo_len = 0;
    dxlu_num_ret_units = 0;
    dxlu_num_states = 0;
    dxlu_num_tris = 0;
    dxlu_group_open = false;
    dxlu_group_depth = 0;
    dxlu_group_count = 0;
    dxlu_scope_cur = 0;
    dxlu_scope_count = 0;
    dxlu_nosplit = 0;
    /* capture opens ONLY at the explicit new-view marker (bgLevelRender);
     * menus/cutscene paths without world rendering never capture. */
    dxlu_closed = true;
}

static void gfx_dxlu_draw(void);

/* ---- SOLID-CORE XLU (on by default; GE_XLU_CORE=0 = the sorted pass alone) -
 * The sorter below orders triangles; what the eye sees is pixels. GE draws
 * its cut-out surfaces (Cradle's girders and railings, fences, foliage, the
 * Depot chair) as translucent: depth tested, never depth written, blended.
 * Almost every texel of them is OPAQUE, and an opaque pixel needs no sort at
 * all - the depth buffer orders it exactly, per pixel, for free. So each
 * captured draw is split by its final alpha, in the fragment shader
 * (SHADER_OPT_GE_XLU_CUT, the window xlu_cut):
 *
 *   (pinned decals draw first, as they always did: before every other unit)
 *   1. STAMP   alpha >= T, depth only: the opaque texels go into the depth
 *              buffer, pushed GE_XLU_CORE_PUSH world units away from the eye.
 *   2. CORE    alpha >= T, colour, depth tested against the stamps, in
 *              SUBMISSION order: per pixel only the nearest opaque surface
 *              survives - and anything within the push of it, in the order
 *              the game drew it (coplanar layers keep their authored layering
 *              and cannot z-fight). 1 and 2 alternate run by run
 *              (gfx_dxlu_core_pass). With GE_XLU_CORE_PUSH=0 - the default -
 *              1 and 2 are ONE draw, colour and depth together.
 *   3. FRINGE  alpha < T: the sorted pass below, unchanged, tested against
 *              the stamps - soft edges, glass, water, smoke. Whatever lies
 *              behind an opaque texel is rejected; whatever lies in front
 *              blends over it, whatever the sort said.
 *
 * Ordering can therefore only still be wrong between two SOFT pixels, where
 * the sorter is as good as it was. Not split: ZMODE_DEC decals, the X-ray,
 * modulate blends, cloud modes (CVG_DST_SAVE: explosions, smoke - Rare's
 * "soft particle" mode, whose layering is authored) and the debris / pinned
 * groups. GE_XLU_CORE_T = T (default 0.98). */
static int gfx_dxlu_core_knob(void) {
    static int v = -1;
    if (v < 0) {
        const char* e = getenv("GE_XLU_CORE");
        v = (e != NULL) ? (e[0] != '0' ? 1 : 0) : 1; /* on by default since Murk's play test, 2026-11-19 */
    }
    return v;
}

static bool gfx_dxlu_core_enabled(void) {
    return gfx_dxlu_core_knob() != 0 && gfx_rapi->set_xlu_pass != NULL && gfx_dxlu_enabled();
}

static float gfx_dxlu_core_cut(void) {
    static float v = -1.0f;
    if (v < 0.0f) {
        const char* e = getenv("GE_XLU_CORE_T");
        v = e ? (float)atof(e) : 0.98f;
        if (v < 0.01f) v = 0.01f;
        if (v > 1.0f) v = 1.0f;
    }
    return v;
}

static float gfx_dxlu_core_push(void) {
    static float v = -1.0f;
    if (v < 0.0f) {
        const char* e = getenv("GE_XLU_CORE_PUSH");
        /* default 0 = ONE draw per run (Murk played Jungle, Cradle, Dam and
         * Depot with it, 2026-11-19: no z-fight). > 0 = stamp + core, the
         * stamp pushed that many world units. */
        v = e ? (float)atof(e) : 0.0f;
        if (v < 0.0f) v = 0.0f;
    }
    return v;
}

/* may this draw's opaque texels write depth? (rdp = the draw's own state) */
static bool gfx_dxlu_core_ok(uint16_t zmode, bool use_modulate, bool cut_prg) {
    return cut_prg && !use_modulate && zmode != ZMODE_DEC && zmode != GFX_ZMODE_XRAY
        && (rdp.other_mode_l & CVG_DST_SAVE) != CVG_DST_SAVE;
}
static bool ge_tri_core_ok; /* gfx_sp_tri1's answer for the triangle in hand (roc_record_tri reads it) */
static int ge_tri_core_cls;  /* ... and its class: 0 not split, 1 split at T, 2 a cut-out (DXluState.core_ok) */

/* CUT-OUT EDGES (GE_XLU_CORE_EDGE). A cut-out's texture is a 1-bit mask; the
 * in-between alpha along its edges is only the texture filter's ramp. With T
 * at 0.98 a rail one or two texels wide is nearly all ramp, i.e. nearly all
 * still sorted. So a triangle of the cut-out class (gfx_sp_tri1) is cut at
 * GE_XLU_CORE_TCUT (0.5, the mask's edge) and its core is written OPAQUE - no
 * blend against whatever happened to be behind - which is how the console
 * draws its own TEX_EDGE cut-outs. What happens to the ramp below 0.5:
 *   1 = skirt: it still blends, in the sorted pass, as a soft rim;
 *   2 = hard (the Xbox default - Murk, 2026-11-19: crisp there, it is less
 *       taxing): dropped. The triangle never reaches the sorted pass at all.
 *   3 = fast skirt (the PC default): the rim blends, but unsorted, straight after the cores
 *       (gfx_dxlu_core_pass phase 1) - a rim is faint (alpha < 0.5) and a
 *       quarter texel wide, so its order against glass or another rim is
 *       worth less than the sort it costs.
 *   0 = no cut-out class (every split at T).
 * With 2 and 3 a cut-out unit never enters the sorted order at all.
 * Either way a cut-out unit leaves the plane pass: nothing opaque of it
 * depends on the order any more. */
#ifdef GE_XBOX
#define DXLU_CORE_EDGE_DEFAULT 2
#else
#define DXLU_CORE_EDGE_DEFAULT 3
#endif
static int gfx_dxlu_core_edge(void) {
    static int v = -1;
    if (v < 0) {
        const char* e = getenv("GE_XLU_CORE_EDGE");
        v = e ? atoi(e) : DXLU_CORE_EDGE_DEFAULT;
        if (v < 0 || v > 3) v = DXLU_CORE_EDGE_DEFAULT;
    }
    return v;
}

static float gfx_dxlu_core_tcut(void) {
    static float v = -1.0f;
    if (v < 0.0f) {
        const char* e = getenv("GE_XLU_CORE_TCUT");
        v = e ? (float)atof(e) : 0.5f;
        if (v < 0.01f) v = 0.01f;
        if (v > 1.0f) v = 1.0f;
    }
    return v;
}

/* GE_XLU_CORE_AUTHORED=1: the authored-pair fallback (gfx_dxlu_core_authored).
 * OFF by default (Murk played it so, 2026-11-19). */
static bool gfx_dxlu_core_authored_on(void) {
    static int v = -1;
    if (v < 0) {
        const char* e = getenv("GE_XLU_CORE_AUTHORED");
        v = (e != NULL && e[0] != '0') ? 1 : 0;
    }
    return v != 0;
}

/* DIRECT CUT-OUTS (GE_XLU_CORE_DIRECT=0 turns it off). With one draw per run
 * and no authored-pair fallback, nothing about a cut-out's opaque texels
 * depends on WHEN they are drawn: they are alpha-tested, depth-written
 * geometry. So they need not be captured, keyed, sorted or replayed at all -
 * they draw where the game draws them:
 *   2 (hard edges): every cut-out triangle, on the float path (the batch
 *     regime below) and the retained path (roc_issue_gpu_draw: the list's
 *     prebuilt draw, whole). Needs nothing of the sorter - the form for a
 *     backend that runs with the sorter off (the Xbox).
 *   3 (fast skirt): retained draws only. The core goes down directly; the
 *     rim is ONE record per draw (dxlu_rims), drawn whole after every core
 *     (gfx_dxlu_core_pass). Float triangles keep the captured path.
 *   0: off (edge 0 / 1, a stamp push, the authored fallback, the same-frame
 *     A/B, which needs the captured set).
 * Per triangle this removes the capture maths (three eye distances, a screen
 * box, the eye-space corners; a matrix multiply per vertex in
 * roc_xlu_enqueue), the unit build and the replay's index list. */
static float gfx_dxlu_core_push(void);
static int gfx_dxlu_core_direct(void) {
    static int v = -1;
    if (v < 0) {
        const char* e = getenv("GE_XLU_CORE_DIRECT");
        v = 0;
        if ((e == NULL || e[0] != '0') && gfx_dxlu_core_knob() != 0 && gfx_rapi->set_xlu_pass != NULL
            && !gfx_dxlu_core_authored_on() && gfx_dxlu_core_push() <= 0.0f && getenv("GE_XLU_CORE_AB") == NULL) {
            const int edge = gfx_dxlu_core_edge();
            if (edge == 2) {
                v = 2;
            } else if (edge == 3 && gfx_dxlu_enabled()) {
                v = 3;
            }
        }
    }
    return v;
}

/* may a cut-out draw directly at this point of the frame? Inside the world
 * window only (the gun / HUD regime keeps its submission order), and not
 * inside a debris or glued-decal group (never split, see above) or a
 * no-split bracket (dxlu_nosplit). */
static inline bool gfx_dxlu_direct_now(void) {
    return !dxlu_closed && dxlu_nosplit == 0
        && !(dxlu_group_open && (dxlu_group_mode == 2 || dxlu_group_mode == 4));
}

/* The float path's direct regime: on from the first cut-out triangle of a
 * batch until that batch's flush (gfx_flush calls gfx_direct_end).
 * rendering_state keeps the draw's own values throughout, so what the end
 * puts back is what every cache believes the backend holds. */
static struct {
    bool depth_test, depth_compare, depth_source_prim, use_alpha, use_modulate;
    uint16_t zmode;
} ge_direct_saved;
static uint32_t dxlu_stat_direct_tris, dxlu_stat_direct_draws;

static void gfx_direct_begin(bool depth_test, bool depth_compare, bool depth_source_prim, uint16_t zmode,
                             bool use_alpha, bool use_modulate) {
    ge_direct_saved.depth_test = depth_test;
    ge_direct_saved.depth_compare = depth_compare;
    ge_direct_saved.depth_source_prim = depth_source_prim;
    ge_direct_saved.zmode = zmode;
    ge_direct_saved.use_alpha = use_alpha;
    ge_direct_saved.use_modulate = use_modulate;
    gfx_rapi->set_xlu_pass(2, gfx_dxlu_core_tcut());
    gfx_rapi->set_depth_mode(depth_test, true, depth_compare, depth_source_prim, zmode);
    gfx_rapi->set_use_alpha(false, false);
    ge_direct_on = true;
    dxlu_stat_direct_draws++;
}

static void gfx_direct_end(void) {
    ge_direct_on = false;
    gfx_rapi->set_xlu_pass(0, 0.0f);
    gfx_rapi->set_depth_mode(ge_direct_saved.depth_test, false, ge_direct_saved.depth_compare,
                             ge_direct_saved.depth_source_prim, ge_direct_saved.zmode);
    gfx_rapi->set_use_alpha(ge_direct_saved.use_alpha, ge_direct_saved.use_modulate);
}

/* Translucent (XLU) draw ordering. The N64 never sorted translucent geometry:
 * it drew XLU in game submission order, which Rare authored (display-list part
 * order, BSP nodes, portal-hop room depth). The port therefore sorts by draw
 * unit (room XLU pass = mode 3, prop model = mode 1, explosion/smoke = mode 1,
 * debris = mode 2): each unit keeps its submission order inside and is sorted
 * as a whole by mean depth against the others. Stray triangles outside any unit
 * (decals, shards, sparks) are sorted per triangle, and rooms are also sorted
 * per triangle because their panels need depth ordering inside the room.
 *
 * No single depth key orders every case (stacked water layers drawn by two
 * rooms, window panes inside a room's railings), so gfx_dxlu_plane_pass
 * (Newell) then moves a unit in front of another only when the key order is
 * provably wrong and the reverse is provably right. A unit is behind another if
 * all its vertices are on the far side of the other's plane, or the other's are
 * all on the eye side of its own.
 *
 * Debug knobs for A/B: GE_XLU_ROOMUNITS=1 treats rooms as units again (mode-3
 * markers honoured), GE_XLU_NOPLANE=1 skips the plane pass, GE_NOXLUSORT=1
 * disables the whole pass. */
static bool gfx_dxlu_room_units(void) {
    static int v = -1;
    if (v < 0) {
        const char* e = getenv("GE_XLU_ROOMUNITS");
        v = (e != NULL && e[0] != '0') ? 1 : 0;
    }
    return v != 0;
}

static bool gfx_dxlu_plane_pass_enabled(void) {
    static int v = -1;
    if (v < 0) {
        const char* e = getenv("GE_XLU_NOPLANE");
        v = (e != NULL && e[0] != '0') ? 0 : 1;
    }
    return v != 0;
}

/* DECAL PIN: a decal glued to an opaque, z-written surface can always be
 * painted first among the captured XLU, because anything behind its surface
 * fails the depth test and anything in front paints over it correctly. Pinned
 * units share
 * DXLU_KEY_PINNED, draw before everything else in submission order
 * (stable_sort) and skip the plane pass; they are the bg.c mode-4 group (scorch
 * and bullet impacts) and every stray ZMODE_DEC triangle (wall sign overlays).
 * GE_XLU_NOPIN=1 turns this off for A/B. */
#define DXLU_KEY_PINNED 1e30f

static bool gfx_dxlu_pin_enabled(void) {
    static int v = -1;
    if (v < 0) {
        const char* e = getenv("GE_XLU_NOPIN");
        v = (e != NULL && e[0] != '0') ? 0 : 1;
    }
    return v != 0;
}

static void gfx_dxlu_group(uint32_t mode) {
    /* room-block scope channel (orthogonal to groups): 5 begin, 6 end */
    if (mode == 5) {
        dxlu_scope_cur = ++dxlu_scope_count;
        return;
    }
    if (mode == 6) {
        dxlu_scope_cur = 0;
        return;
    }
    /* no-split bracket (orthogonal to groups too): 8 begin, 9 end */
    if (mode == 8 || mode == 9) {
        static int noglue = -1;
        if (noglue < 0) {
            const char* e = getenv("GE_XLU_NOGLUE");
            noglue = (e != NULL && e[0] != '0') ? 1 : 0;
        }
        if (mode == 8) {
            if (!noglue) dxlu_nosplit++;
        } else if (dxlu_nosplit != 0) {
            dxlu_nosplit--;
        }
        return;
    }
    /* groups nest (a prop's model render can bracket a child prop's):
     * only the outermost begin/end pair defines the group. */
    if (mode == 3 && !gfx_dxlu_room_units()) {
        return; /* room units off (default): rooms stay per-tri */
    }
    if (mode == 4 && !gfx_dxlu_pin_enabled()) {
        return; /* GE_XLU_NOPIN=1: decals stay stray per-tri (pre-pin form) */
    }
    if (mode != 0) {
        if (dxlu_group_depth++ == 0) {
            dxlu_group_open = true;
            dxlu_group_start = dxlu_num_tris;
            dxlu_group_mode = mode;
        }
        return;
    }
    if (dxlu_group_depth == 0 || --dxlu_group_depth != 0) {
        return;
    }
    if (dxlu_group_open && dxlu_num_tris > dxlu_group_start) {
        float gkey = 0.0f;
        if (dxlu_group_mode == 4) {
            gkey = DXLU_KEY_PINNED; /* glued decals: drawn first (see DECAL PIN) */
        } else if (dxlu_group_mode == 1 || dxlu_group_mode == 3) {
            /* Props (mode 1) use the mean member key; rooms (mode 3) use the
             * farthest vertex, since a clipping-dependent mean makes stacked
             * water layers swap order. GE_XLU_ROOMMEAN=1 selects the mean. */
            static int roommean = -1;
            if (roommean < 0) { const char* e = getenv("GE_XLU_ROOMMEAN"); roommean = (e && e[0] != '0') ? 1 : 0; }
            if (dxlu_group_mode == 3 && !roommean) {
                for (uint32_t i = dxlu_group_start; i < dxlu_num_tris; i++) {
                    if (dxlu_tris[i].key > gkey) gkey = dxlu_tris[i].key;
                }
            } else {
                double sum = 0.0;
                for (uint32_t i = dxlu_group_start; i < dxlu_num_tris; i++) {
                    sum += dxlu_tris[i].key;
                }
                gkey = (float)(sum / (double)(dxlu_num_tris - dxlu_group_start));
            }
        }
        dxlu_group_count++;
        for (uint32_t i = dxlu_group_start; i < dxlu_num_tris; i++) {
            dxlu_tris[i].gkey = gkey;
            dxlu_tris[i].grp = dxlu_group_count;
            dxlu_tris[i].gmode = (uint8_t)dxlu_group_mode;
            if (dxlu_group_mode != 3) {
                dxlu_tris[i].key = 0.0f; /* equal -> stable_sort keeps submission order */
            }
        }
        {
            /* GE_DXLU_GROUPLOG=1 (diag): one line per closed unit per frame -
             * mode, member count, group key, min/max member key - to watch
             * two units' keys cross as the camera sways (Egypt pool). */
            static int glog = -1;
            if (glog < 0) { const char* e = getenv("GE_DXLU_GROUPLOG"); glog = (e && e[0] != '0') ? 1 : 0; }
            if (glog) {
                extern uint32_t num_dls;
                float mn = 1e30f, mx = -1e30f;
                for (uint32_t i = dxlu_group_start; i < dxlu_num_tris; i++) {
                    if (dxlu_tris[i].key < mn) mn = dxlu_tris[i].key;
                    if (dxlu_tris[i].key > mx) mx = dxlu_tris[i].key;
                }
                fprintf(stderr, "dxlugrp task=%u mode=%u n=%u gkey=%.2f min=%.1f max=%.1f\n", (unsigned)num_dls,
                        (unsigned)dxlu_group_mode, (unsigned)(dxlu_num_tris - dxlu_group_start), gkey, mn, mx);
            }
        }
    }
    dxlu_group_open = false;
}

/* Game-side hook: a player's 3D world render is starting (bgLevelRender).
 * Reopen the capture window for this view. Viewport/scissor heuristics are
 * NOT reliable here - the gun's own projection setup, sniper zoom and the
 * watch all touch them mid-overlay, and reopening there sent weapon parts
 * to the end-of-frame sorted pass (weapons "clipping out"). */
extern "C" void gfx_dxlu_new_view(void) {
    gfx_dxlu_draw(); /* flush any un-flushed set from the previous view */
    dxlu_closed = false;
}

/* Sort key of one captured vertex = its Euclidean distance from the eye, not
 * its view depth (clip w). View depth depends on view direction, so stacked or
 * coplanar layers (such as two water layers drawn by two rooms) would reorder
 * as the head turns. Eye distance is rotation-invariant, so those layers keep
 * their painter order at any pitch; it is computed from the VBO vertex
 * (aspect-adjusted clip x, clip y, z, w) using the column norms of the camera's
 * P, and falls back to w when the projection is not perspective (ortho/HUD). */
/* The VBO vertex in EYE space (eye at the origin, axes = the view's, z
 * mirrored - a reflection, which keeps every plane/half-space relation the
 * plane pass needs). false = P is not perspective (ortho/HUD). */
static uint32_t rsp_p_gen = 1; /* bumped by every projection matrix load (gfx_sp_matrix) */

/* The pure projection's z/w intercept b (clip z = a*w + b along a view ray; b
 * < 0 for a perspective projection, 0 otherwise), derived from the view x
 * projection P as gfx_sp_tri1's decal pull does. Moving a vertex d world units
 * along its view ray moves clip z by -b*d/(w+d). */
static float gfx_dxlu_proj_b(void) {
    static uint32_t pgen = 0;
    static float b = 0.0f;
    if (pgen != rsp_p_gen) {
        const float (*P)[4] = rsp.P_matrix;
        const float ww = P[0][3] * P[0][3] + P[1][3] * P[1][3] + P[2][3] * P[2][3];
        pgen = rsp_p_gen;
        b = 0.0f;
        if (ww > 1e-12f) {
            const float a = (P[0][2] * P[0][3] + P[1][2] * P[1][3] + P[2][2] * P[2][3]) / ww;
            b = P[3][2] - a * P[3][3];
        }
        if (b > 0.0f) b = 0.0f;
    }
    return b;
}

static bool gfx_dxlu_vertex_eye(const float* v, float out[3]) {
    /* Twenty-sixth build: the three P column norms (3 sqrtf + 3 divides) and
     * the aspect undo (1 divide) are constants of the view, recomputed only
     * when P or the aspect state moves - they were paid per vertex, 12
     * sqrtf per captured triangle, ~2.5% of the twenty-fifth run. */
    static struct {
        uint32_t pgen;
        float aspect_scale, aspect_ratio;
        float inv_sx, inv_sy, inv_sw, aspect_undo;
        bool ok;
    } k = { 0, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, false };
    if (k.pgen != rsp_p_gen || k.aspect_scale != rsp.aspect_scale ||
        k.aspect_ratio != s_GePresentAspect) {
        const float (*P)[4] = rsp.P_matrix;
        const float sx2 = P[0][0] * P[0][0] + P[1][0] * P[1][0] + P[2][0] * P[2][0];
        const float sy2 = P[0][1] * P[0][1] + P[1][1] * P[1][1] + P[2][1] * P[2][1];
        const float sw2 = P[0][3] * P[0][3] + P[1][3] * P[1][3] + P[2][3] * P[2][3];
        k.pgen = rsp_p_gen;
        k.aspect_scale = rsp.aspect_scale;
        k.aspect_ratio = s_GePresentAspect;
        k.ok = !(sx2 < 1e-12f || sy2 < 1e-12f || sw2 < 1e-12f);
        if (k.ok) {
            k.inv_sx = 1.0f / sqrtf(sx2);
            k.inv_sy = 1.0f / sqrtf(sy2);
            k.inv_sw = 1.0f / sqrtf(sw2);
            k.aspect_undo = rsp.aspect_scale != 0.0f ? s_GePresentAspect / rsp.aspect_scale : 0.0f;
        }
    }
    if (!k.ok) {
        return false;
    }
    const float w = v[3];
    float xc = v[0];
    if (!fbActive) {
        /* undo gfx_adjust_x_for_aspect_ratio */
        xc = xc * k.aspect_undo - rsp.aspect_ofs * w;
    }
    out[0] = xc * k.inv_sx;
    out[1] = v[1] * k.inv_sy;
    out[2] = w * k.inv_sw;
    return true;
}

static float gfx_dxlu_vertex_dist(const float* v, float eye[3], bool* eye_ok) {
    static int depthkey = -1;
    if (depthkey < 0) {
        const char* e = getenv("GE_XLU_DEPTHKEY");
        depthkey = (e != NULL && e[0] != '0') ? 1 : 0;
    }
    const float w = v[3];
    const bool ok = gfx_dxlu_vertex_eye(v, eye);
    if (!ok) {
        eye[0] = eye[1] = 0.0f;
        eye[2] = w;
        *eye_ok = false;
        return w;
    }
    if (depthkey) {
        return w;
    }
    return sqrtf(eye[0] * eye[0] + eye[1] * eye[1] + eye[2] * eye[2]);
}

/* what gfx_dxlu_apply_state last bound to each texture unit in this replay
 * (gfx_dxlu_draw_impl forgets it at its start) */
struct DXluTexBound {
    bool valid, linear, mip;
    uint32_t id, cms, cmt;
};
static struct DXluTexBound dxlu_tex_bound[2];

static void gfx_dxlu_apply_state(const struct DXluState* s) {
    gfx_flush();
    ge_state_serial++;

    if (s->prg != rendering_state.shader_program) {
        gfx_rapi->unload_shader(rendering_state.shader_program);
        gfx_rapi->load_shader(s->prg);
        rendering_state.shader_program = s->prg;
        ge_state_serial++;
    }
    if (s->use_alpha != rendering_state.alpha_blend || s->use_modulate != rendering_state.modulate) {
        gfx_rapi->set_use_alpha(s->use_alpha, s->use_modulate);
        rendering_state.alpha_blend = s->use_alpha;
        rendering_state.modulate = s->use_modulate;
    }
    if (s->depth_mode_enc != rendering_state.depth_mode) {
        gfx_rapi->set_depth_mode(s->depth_test, s->depth_update, s->depth_compare, s->depth_source_prim, s->zmode);
        rendering_state.depth_mode = s->depth_mode_enc;
    }
    if (memcmp(&s->viewport, &rendering_state.viewport, sizeof(s->viewport)) != 0) {
        gfx_rapi->set_viewport(s->viewport.x, s->viewport.y, s->viewport.width, s->viewport.height);
        rendering_state.viewport = s->viewport;
        ge_state_serial++;
    }
    if (memcmp(&s->scissor, &rendering_state.scissor, sizeof(s->scissor)) != 0) {
        gfx_rapi->set_scissor(s->scissor.x, s->scissor.y, s->scissor.width, s->scissor.height);
        rendering_state.scissor = s->scissor;
        ge_state_serial++;
    }
    for (int i = 0; i < 2; i++) {
        if (s->tex_used[i]) {
            /* the sorted order alternates between a handful of textures: one
             * this replay already bound to the unit with the same sampler
             * settings is still there (only this replay draws in between) */
            struct DXluTexBound* tb = &dxlu_tex_bound[i];
            if (!(tb->valid && tb->id == s->tex_id[i] && tb->linear == s->tex_linear[i] && tb->mip == s->tex_mip[i]
                  && tb->cms == s->tex_cms[i] && tb->cmt == s->tex_cmt[i]) || !gfx_xbox_xlu_batch) {
                gfx_rapi->select_texture(i, s->tex_id[i], s->tex_linear[i]);
                gfx_rapi->set_sampler_parameters(i, s->tex_linear[i], s->tex_cms[i], s->tex_cmt[i], s->tex_mip[i]);
                tb->valid = true;
                tb->id = s->tex_id[i];
                tb->linear = s->tex_linear[i];
                tb->mip = s->tex_mip[i];
                tb->cms = s->tex_cms[i];
                tb->cmt = s->tex_cmt[i];
            }
            /* the cached binding in rendering_state.textures no longer
             * matches what GL has - force re-selection on the next
             * immediate-path draw */
            rendering_state.textures[i] = NULL;
            ge_state_serial++;
            rdp.textures_changed[i] = true;
        }
    }
}

/* ---- plane pass (Newell) ------------------------------------------------
 * Tolerance in world units: vertices within it of a plane count as ON it
 * (coplanar surfaces, decals on their wall, float noise in the P-derived
 * eye coordinates at 1000+ units). */
#define DXLU_PLANE_EPS 1.0f

/* depth range, screen bbox and - if every member vertex lies on one plane -
 * that plane, normalised so the eye (origin) is on the positive side. */
static void gfx_dxlu_unit_bounds(struct DXluUnit* u) {
    u->mind = 1e30f;
    u->maxd = -1e30f;
    u->bb[0] = u->bb[2] = 1e30f;
    u->bb[1] = u->bb[3] = -1e30f;
    u->plane_ok = false;
    bool eye_ok = true;
    for (uint32_t k = 0; k < u->count; k++) {
        const struct DXluTri* t = &dxlu_tris[u->first + k];
        if (t->mind < u->mind) u->mind = t->mind;
        if (t->maxd > u->maxd) u->maxd = t->maxd;
        if (t->bb[0] < u->bb[0]) u->bb[0] = t->bb[0];
        if (t->bb[1] > u->bb[1]) u->bb[1] = t->bb[1];
        if (t->bb[2] < u->bb[2]) u->bb[2] = t->bb[2];
        if (t->bb[3] > u->bb[3]) u->bb[3] = t->bb[3];
        if (!t->eye_ok) eye_ok = false;
    }
    if (!eye_ok) {
        return;
    }
    /* plane of the first non-degenerate member tri */
    float n[3] = {0, 0, 0}, d = 0.0f;
    bool have = false;
    for (uint32_t k = 0; k < u->count && !have; k++) {
        const float* e = dxlu_tris[u->first + k].e;
        const float ax = e[3] - e[0], ay = e[4] - e[1], az = e[5] - e[2];
        const float bx = e[6] - e[0], by = e[7] - e[1], bz = e[8] - e[2];
        n[0] = ay * bz - az * by;
        n[1] = az * bx - ax * bz;
        n[2] = ax * by - ay * bx;
        const float len = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
        if (len > 1e-6f) {
            n[0] /= len;
            n[1] /= len;
            n[2] /= len;
            d = -(n[0] * e[0] + n[1] * e[1] + n[2] * e[2]);
            have = true;
        }
    }
    if (!have || fabsf(d) < DXLU_PLANE_EPS) {
        return; /* degenerate, or the plane passes through the eye */
    }
    if (d < 0.0f) {
        n[0] = -n[0];
        n[1] = -n[1];
        n[2] = -n[2];
        d = -d;
    }
    /* every member vertex must be on that plane */
    for (uint32_t k = 0; k < u->count; k++) {
        const float* e = dxlu_tris[u->first + k].e;
        for (int v = 0; v < 3; v++) {
            const float s = n[0] * e[v * 3] + n[1] * e[v * 3 + 1] + n[2] * e[v * 3 + 2] + d;
            if (fabsf(s) > DXLU_PLANE_EPS) {
                return;
            }
        }
    }
    u->n[0] = n[0];
    u->n[1] = n[1];
    u->n[2] = n[2];
    u->d = d;
    u->plane_ok = true;
}

/* every vertex of u on the eye side (side > 0) / far side (side < 0) of
 * plane (n, d), with tolerance */
static bool gfx_dxlu_unit_on_side(const struct DXluUnit* u, const float n[3], float d, int side) {
    for (uint32_t k = 0; k < u->count; k++) {
        const float* e = dxlu_tris[u->first + k].e;
        for (int v = 0; v < 3; v++) {
            const float s = n[0] * e[v * 3] + n[1] * e[v * 3 + 1] + n[2] * e[v * 3 + 2] + d;
            if (side > 0 ? (s < -DXLU_PLANE_EPS) : (s > DXLU_PLANE_EPS)) {
                return false;
            }
        }
    }
    return true;
}

/* AUTHORED pair: a room-XLU stray triangle and a prop group captured in the
 * same room block (bg.c room loop: room secondary list, then that room's prop
 * alpha passes). Vanilla layering there is pure submission order, because props
 * draw after their room's XLU even when they are farther away, so no depth key
 * can reproduce it and the scope tag restores the authored order.
 * Stray-vs-stray stays per triangle, group-vs-group stays depth, and cross-room
 * stays depth plus planes. */
static bool gfx_dxlu_authored_pair(const struct DXluUnit* a, const struct DXluUnit* b) {
    static int noscope = -1;
    if (noscope < 0) {
        const char* e = getenv("GE_XLU_NOSCOPE");
        noscope = (e != NULL && e[0] != '0') ? 1 : 0;
    }
    if (noscope) {
        return false; /* A/B: fifth-face room-block rule off */
    }
    return a->scope != 0 && a->scope == b->scope &&
           ((a->mode == 1) != (b->mode == 1)) && a->mode != 2 && b->mode != 2;
}

/* may a be painted before b (a behind b)? true when provably harmless:
 * screen bboxes disjoint, a entirely on the far side of b's plane, or b
 * entirely on the eye side of a's plane. false = unknown OR wrong. For an
 * authored same-room-block pair the game's submission order IS the truth. */
static bool gfx_dxlu_can_precede(const struct DXluUnit* a, const struct DXluUnit* b) {
    if (a->bb[1] < b->bb[0] || b->bb[1] < a->bb[0] || a->bb[3] < b->bb[2] || b->bb[3] < a->bb[2]) {
        return true;
    }
    /* Authored vs geometry: the same-room-block submission-order rule and a
     * clean plane separation can contradict each other, and the prop's shape
     * decides which is right. A planar prop (a glass pane) is governed by
     * geometry, while a non-planar prop (shrub, chairs, explosions) has no
     * usable plane relation, so authored order applies only when the pair's
     * prop unit has no plane. */
    if (gfx_dxlu_authored_pair(a, b)) {
        const struct DXluUnit* propunit = (a->mode == 1) ? a : b;
        if (!propunit->plane_ok) {
            return a->first < b->first;
        }
    }
    if (b->plane_ok && gfx_dxlu_unit_on_side(a, b->n, b->d, -1)) {
        return true;
    }
    if (a->plane_ok && gfx_dxlu_unit_on_side(b, a->n, a->d, +1)) {
        return true;
    }
    if (b->plane_ok && gfx_dxlu_unit_on_side(a, b->n, b->d, +1)) {
        return false; /* a entirely eye-side of b's plane: a first is provably wrong */
    }
    if (a->plane_ok && gfx_dxlu_unit_on_side(b, a->n, a->d, -1)) {
        return false; /* b entirely behind a's plane: a first is provably wrong */
    }
    return false;
}

/* Newell's painter reorder over dxlu_unit_order (far to near by key). For
 * each unit A in turn, every later unit B whose depth range overlaps A's is
 * checked; if A may not precede B but B may precede A, B is moved in front
 * of A (once per unit - the moved flag breaks cycles) and A's scan restarts
 * with B. Pairs the key order already gets right (disjoint ranges - every
 * unit key lies inside its range, debris pinned at 0 excepted) are never
 * touched; pairs nobody can prove stay in key order. */
/* nunits = the entries of dxlu_unit_order, nall = the units of dxlu_units (the
 * order leaves out the cut-out units the core pass draws whole) */
static void gfx_dxlu_plane_pass(uint32_t nunits, uint32_t nall) {
    uint32_t tests = 0, moves = 0, visits = 0;
    bool cut = false;
    if (nunits < 2) {
        return;
    }
    const auto t_start = std::chrono::steady_clock::now();
    memset(dxlu_unit_moved, 0, nall);
    /* Shortcut for the O(n^2) pair loop: once no later unit's maxd exceeds a's
     * mind, every remaining pair is range-disjoint and would be skipped anyway,
     * except authored pairs which bypass the range test (those keep the full
     * scan). dxlu_sufmax[j] = max maxd over order[j..], rebuilt after a move. */
    static float dxlu_sufmax[DXLU_MAX_TRIS + 1];
    static uint8_t dxlu_has_partner[DXLU_MAX_TRIS];
    {
        /* authored partner = same nonzero scope, opposite prop-ness, no debris */
        uint32_t scope_prop[64], scope_other[64]; /* small open table: scope -> counts */
        uint32_t scope_id[64];
        uint32_t nscopes = 0;
        for (uint32_t u = 0; u < nall; u++) {
            const struct DXluUnit* x = &dxlu_units[u];
            dxlu_has_partner[u] = 0;
            if (x->scope == 0 || x->mode == 2) continue;
            uint32_t s;
            for (s = 0; s < nscopes; s++) if (scope_id[s] == x->scope) break;
            if (s == nscopes) {
                if (nscopes == 64) { s = 0; scope_id[0] = 0; scope_prop[0] = scope_other[0] = 1; break; }
                scope_id[nscopes] = x->scope; scope_prop[nscopes] = 0; scope_other[nscopes] = 0; nscopes++;
            }
            if (x->mode == 1) scope_prop[s]++; else scope_other[s]++;
        }
        const bool overflow = nscopes > 0 && scope_id[0] == 0;
        for (uint32_t u = 0; u < nall; u++) {
            const struct DXluUnit* x = &dxlu_units[u];
            if (x->scope == 0 || x->mode == 2) continue;
            if (overflow) { dxlu_has_partner[u] = 1; continue; }
            for (uint32_t s = 0; s < nscopes; s++) {
                if (scope_id[s] == x->scope) {
                    dxlu_has_partner[u] = (x->mode == 1) ? (scope_other[s] > 0) : (scope_prop[s] > 0);
                    break;
                }
            }
        }
    }
    auto build_sufmax = [&](uint32_t from) {
        dxlu_sufmax[nunits] = -1e30f;
        for (uint32_t j = nunits; j-- > from;) {
            const float m = dxlu_units[dxlu_unit_order[j]].maxd;
            dxlu_sufmax[j] = m > dxlu_sufmax[j + 1] ? m : dxlu_sufmax[j + 1];
        }
    };
    build_sufmax(0);
    for (uint32_t i = 0; i + 1 < nunits; i++) {
        const struct DXluUnit* a = &dxlu_units[dxlu_unit_order[i]];
        if (a->mode == 2 || a->key >= DXLU_KEY_PINNED || a->cut) {
            continue; /* debris pinned last, glued decals pinned first, cut-outs past caring */
        }
        bool full_scan = dxlu_has_partner[dxlu_unit_order[i]] != 0;
        if (cut) {
            break;
        }
        for (uint32_t j = i + 1; j < nunits; j++) {
            if (!full_scan && dxlu_sufmax[j] <= a->mind) {
                break; /* every remaining pair is range-disjoint */
            }
            /* The pair visits themselves were costly; past the budget the rest
             * keeps the key order (far to near), as the N64's draw order
             * effectively did. */
            if (gfx_xbox_xlu_visits_max != 0 && ++visits > gfx_xbox_xlu_visits_max) {
                cut = true;
                break;
            }
            const uint32_t bi = dxlu_unit_order[j];
            const struct DXluUnit* b = &dxlu_units[bi];
            if (b->mode == 2 || b->key >= DXLU_KEY_PINNED || b->cut) {
                continue;
            }
            /* disjoint depth ranges are settled by the key order - EXCEPT
             * for an authored pair, whose truth is submission order and can
             * contradict depth outright (the Jungle shrub/curtain case IS
             * range-disjoint the wrong way round). */
            if (!gfx_dxlu_authored_pair(a, b) && (b->maxd <= a->mind || a->maxd <= b->mind)) {
                continue;
            }
            tests++;
            if (gfx_dxlu_can_precede(a, b)) {
                continue;
            }
            if (!dxlu_unit_moved[bi] && gfx_dxlu_can_precede(b, a)) {
                memmove(dxlu_unit_order + i + 1, dxlu_unit_order + i, (j - i) * sizeof(dxlu_unit_order[0]));
                dxlu_unit_order[i] = bi;
                dxlu_unit_moved[bi] = 1;
                moves++;
                a = b;
                full_scan = dxlu_has_partner[bi] != 0;
                build_sufmax(i);
                j = i; /* rescan the later units against the new front */
            }
        }
    }
    dxlu_stat_units += nunits; dxlu_stat_tests += tests; dxlu_stat_moves += moves; dxlu_stat_passes++;
    dxlu_stat_visits += visits; dxlu_stat_cut += cut ? 1u : 0u;
    {
        /* GE_DXLU_GROUPLOG=1: one line per sorted pass - unit count, how
         * many overlapping-range pairs were plane-tested, how many moved */
        static int glog = -1;
        if (glog < 0) { const char* e = getenv("GE_DXLU_GROUPLOG"); glog = (e && e[0] != '0') ? 1 : 0; }
        if (glog) {
            extern uint32_t num_dls;
            const long us = (long)std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t_start).count();
            fprintf(stderr, "dxluplane task=%u units=%u tests=%u moves=%u us=%ld\n", (unsigned)num_dls, (unsigned)nunits,
                    (unsigned)tests, (unsigned)moves, us);
        }
    }
}

/* 0 = drawn whole in the sorted pass, 1 = split at T, 2 = a cut-out */
static inline int gfx_dxlu_tri_core(const struct DXluTri* t) {
    return (t->gmode != 2 && t->gmode != 4 && t->nocore == 0) ? dxlu_states[t->state].core_ok : 0;
}

/* SOLID-CORE XLU vs the room-block rule (gfx_dxlu_authored_pair). Inside one
 * room block the console's layering is submission order - a room's props
 * paint over that room's own XLU list even where they stand BEHIND it (Jungle:
 * the shrub against the vine curtain) - and depth cannot say that. So where an
 * authored pair overlaps on screen and its authored order is not also the
 * depth order (the unit painted last is not wholly in front of the other's
 * plane), both units keep the legacy sorted draw: no stamp, no split, the
 * plane pass orders them as before. Every other unit is unaffected. */
static void gfx_dxlu_core_authored(uint32_t nunits) {
    /* the props of a room block, in capture order - so one scope's props are
     * a contiguous run, and scopes only ever rise along both lists. Each with
     * a bounding sphere in eye space: most pairs are settled by one dot
     * product instead of a walk over every vertex of the prop. */
    #define DXLU_AUTH_PROPS 512
    static uint32_t props[DXLU_AUTH_PROPS];
    static float pc[DXLU_AUTH_PROPS][3], pr[DXLU_AUTH_PROPS];
    /* the last plane each prop was walked against and the answer: a room's
     * XLU list is runs of triangles on one plane (a wall of vines, a fence) */
    static float pm[DXLU_AUTH_PROPS][4];
    static int8_t pm_res[DXLU_AUTH_PROPS]; /* -1 none, else side-and-answer: bit 0 answer, bit 1 side > 0 */
    uint32_t np = 0;
    /* The fallback is OFF by default (Murk played it so, 2026-11-19): a prop
     * and its own room's XLU resolve by depth like everything else (Jungle:
     * foliage that stands behind a vine curtain is hidden by it, as the
     * geometry says, instead of drawn over it, as the console's draw order
     * says). Every cut-out then takes the fast path.
     * GE_XLU_CORE_AUTHORED=1 brings the fallback back. */
    const bool authored = gfx_dxlu_core_authored_on();
    for (uint32_t i = 0; i < dxlu_num_tris; i++) {
        dxlu_tris[i].nocore &= DXLU_NOCORE_GLUED; /* the capture's own mark stays */
    }
    for (uint32_t u = 0; u < nunits; u++) {
        struct DXluUnit* g = &dxlu_units[u];
        g->cut = (g->mode == 0 || g->mode == 7) && gfx_dxlu_tri_core(&dxlu_tris[g->first]) == 2;
        if (authored && g->scope != 0 && g->mode == 1 && !g->plane_ok && np < DXLU_AUTH_PROPS) {
            float c[3] = { 0.0f, 0.0f, 0.0f };
            const uint32_t nv = g->count * 3u;
            for (uint32_t m = 0; m < g->count; m++) {
                const float* e = dxlu_tris[g->first + m].e;
                for (int v = 0; v < 3; v++) {
                    c[0] += e[v * 3]; c[1] += e[v * 3 + 1]; c[2] += e[v * 3 + 2];
                }
            }
            c[0] /= (float)nv; c[1] /= (float)nv; c[2] /= (float)nv;
            float r2 = 0.0f;
            for (uint32_t m = 0; m < g->count; m++) {
                const float* e = dxlu_tris[g->first + m].e;
                for (int v = 0; v < 3; v++) {
                    const float dx = e[v * 3] - c[0], dy = e[v * 3 + 1] - c[1], dz = e[v * 3 + 2] - c[2];
                    const float d2 = dx * dx + dy * dy + dz * dz;
                    if (d2 > r2) r2 = d2;
                }
            }
            pc[np][0] = c[0]; pc[np][1] = c[1]; pc[np][2] = c[2];
            pr[np] = sqrtf(r2);
            pm_res[np] = -1;
            props[np++] = u;
        }
    }
    if (np == 0) {
        return;
    }
    {   /* GE_XLU_NOSCOPE=1 (the fifth-face rule off): nothing is an authored pair */
        static int noscope = -1;
        if (noscope < 0) {
            const char* e = getenv("GE_XLU_NOSCOPE");
            noscope = (e != NULL && e[0] != '0') ? 1 : 0;
        }
        if (noscope) {
            return;
        }
    }
    uint32_t ks = 0; /* the first prop whose scope is not below the unit's */
    for (uint32_t u = 0; u < nunits; u++) {
        const struct DXluUnit* r = &dxlu_units[u];
        if (r->scope == 0 || r->mode == 1 || r->mode == 2) {
            continue;
        }
        if (dxlu_states[dxlu_tris[r->first].state].core_ok == 0) {
            continue; /* it stamps nothing: it cannot hide a prop, and is on the legacy draw already */
        }
        while (ks < np && dxlu_units[props[ks]].scope < r->scope) {
            ks++;
        }
        bool r_marked = false;
        for (uint32_t k = ks; k < np && dxlu_units[props[k]].scope == r->scope; k++) {
            const struct DXluUnit* g = &dxlu_units[props[k]];
            if (r_marked && dxlu_tris[g->first].nocore != 0) {
                continue; /* both are on the legacy draw already */
            }
            if (r->lazy) { /* a prop shares its room block after all */
                gfx_dxlu_unit_bounds(&dxlu_units[u]);
                dxlu_units[u].lazy = false;
            }
            if (r->bb[1] < g->bb[0] || g->bb[1] < r->bb[0] || r->bb[3] < g->bb[2] || g->bb[3] < r->bb[2]) {
                continue;
            }
            /* the unit painted last must be wholly in front of r's plane */
            if (r->plane_ok) {
                const int side = r->first < g->first ? +1 : -1;
                const float sd = r->n[0] * pc[k][0] + r->n[1] * pc[k][1] + r->n[2] * pc[k][2] + r->d;
                bool ok;
                if (side > 0 ? (sd - pr[k] >= -DXLU_PLANE_EPS) : (sd + pr[k] <= DXLU_PLANE_EPS)) {
                    ok = true;  /* the whole sphere is on the right side */
                } else if (side > 0 ? (sd + pr[k] < -DXLU_PLANE_EPS) : (sd - pr[k] > DXLU_PLANE_EPS)) {
                    ok = false; /* the whole sphere is on the wrong side */
                } else if (pm_res[k] >= 0 && ((pm_res[k] >> 1) != 0) == (side > 0)
                           && fabsf(pm[k][3] - r->d) < 0.01f && fabsf(pm[k][0] - r->n[0]) < 1e-4f
                           && fabsf(pm[k][1] - r->n[1]) < 1e-4f && fabsf(pm[k][2] - r->n[2]) < 1e-4f) {
                    ok = (pm_res[k] & 1) != 0; /* the same plane as the last walk */
                } else {
                    ok = gfx_dxlu_unit_on_side(g, r->n, r->d, side);
                    pm[k][0] = r->n[0]; pm[k][1] = r->n[1]; pm[k][2] = r->n[2]; pm[k][3] = r->d;
                    pm_res[k] = (int8_t)((ok ? 1 : 0) | (side > 0 ? 2 : 0));
                }
                if (ok) {
                    continue;
                }
            }
            if (dxlu_tris[g->first].nocore == 0) {
                for (uint32_t m = 0; m < g->count; m++) dxlu_tris[g->first + m].nocore |= DXLU_NOCORE_AUTHORED;
            }
            r_marked = true;
        }
        if (r_marked) {
            for (uint32_t m = 0; m < r->count; m++) dxlu_tris[r->first + m].nocore |= DXLU_NOCORE_AUTHORED;
            dxlu_units[u].cut = false; /* back on the legacy draw: the plane pass orders it */
        }
    }
    #undef DXLU_AUTH_PROPS
}

/* SOLID-CORE XLU, the STAMP and CORE draws: every core triangle in capture
 * (= submission) order, run by run. A run (same state, same retained unit) is
 * set up once and drawn twice - its stamps, then its colour against them. A
 * later run's stamps are not down yet when an earlier run's colour is drawn,
 * and need not be: a farther surface drawn first is painted over by the nearer
 * run's colour (which passes every stamp), a nearer one drawn first has its
 * stamp in place when the farther run's colour is tested. Per pixel the
 * nearest opaque texel wins in either order. */
static uint32_t dxlu_stat_core_tris, dxlu_stat_core_runs;
static unsigned long long dxlu_stat_core_us;
static void gfx_dxlu_core_emit(uint32_t from, uint32_t to, uint32_t state, int32_t ret, float push) {
    static uint16_t cidx[DXLU_MAX_TRIS * 3];
    uint32_t nidx = 0;
    for (uint32_t i = from; i < to; i++) {
        const struct DXluTri* t = &dxlu_tris[i];
        if (!gfx_dxlu_tri_core(t) || t->ret != ret) {
            continue;
        }
        if (t->state != state
            && memcmp(&dxlu_states[t->state], &dxlu_states[state], sizeof(struct DXluState)) != 0) {
            continue;
        }
        if (ret >= 0) {
            cidx[nidx++] = (uint16_t)t->ret_first;
            cidx[nidx++] = (uint16_t)(t->ret_first + 1u);
            cidx[nidx++] = (uint16_t)(t->ret_first + 2u);
            continue;
        }
        gfx_buf_reserve(t->nfloats);
        float* dst = buf_vbo + buf_vbo_len;
        memcpy(dst, dxlu_vbo + t->offset, t->nfloats * sizeof(float));
        if (push > 0.0f && t->pb < 0.0f) {
            const uint32_t stride = t->nfloats / 3u;
            for (uint32_t k = 0; k < 3; k++) {
                float* v = dst + k * stride;
                if (v[3] > 0.0f) {
                    v[2] -= t->pb * push / (v[3] + push); /* `push` farther along the view ray */
                }
            }
        }
        buf_vbo_len += t->nfloats;
        buf_vbo_num_tris++;
    }
    if (ret >= 0 && nidx != 0) {
        float dec[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
        if (push > 0.0f) {
            const float pb = dxlu_ret_units[ret].pb;
            dec[0] = -pb * push; dec[1] = -push; dec[2] = -4.0f * push;
            roc_xlu_decal_override = dec;
        }
        roc_xlu_replay_unit(ret, cidx, nidx);
        roc_xlu_decal_override = NULL;
    }
    gfx_flush();
}

static void gfx_dxlu_core_pass(void) {
    const float d = gfx_dxlu_core_push();
    const std::chrono::steady_clock::time_point t0 = std::chrono::steady_clock::now();

    gfx_flush();
    /* phase 0: stamp + core of every run. phase 1 (GE_XLU_CORE_EDGE=3 only):
     * the cut-outs' rims, after EVERY core is down - a rim drawn any earlier
     * would be painted out by a later run's opaque core behind it. */
    const int phases = gfx_dxlu_core_edge() == 3 ? 2 : 1;
    for (int phase = 0; phase < phases; phase++)
    for (uint32_t i = 0; i < dxlu_num_tris;) {
        const struct DXluTri* t = &dxlu_tris[i];
        if (!gfx_dxlu_tri_core(t)) {
            i++;
            continue;
        }
        /* the run: up to the next core triangle of another state / unit */
        const uint32_t state = t->state;
        const int32_t ret = t->ret;
        uint32_t j = i + 1;
        uint32_t members = 1;
        for (; j < dxlu_num_tris; j++) {
            const struct DXluTri* n = &dxlu_tris[j];
            if (!gfx_dxlu_tri_core(n)) {
                continue;
            }
            if (n->ret != ret || (n->state != state
                && (ret >= 0 || memcmp(&dxlu_states[n->state], &dxlu_states[state], sizeof(struct DXluState)) != 0))) {
                break;
            }
            members++;
        }
        const struct DXluState* s = &dxlu_states[state];
        const bool mask = s->core_ok == 2;
        const float cut = mask ? gfx_dxlu_core_tcut() : gfx_dxlu_core_cut();
        if (phase == 1) {
            if (mask) {
                gfx_dxlu_apply_state(s); /* blended, depth tested, no depth write: the state's own */
                gfx_rapi->set_xlu_pass(3, cut);
                gfx_dxlu_core_emit(i, j, state, ret, 0.0f);
            }
            i = j;
            continue;
        }
        dxlu_stat_core_tris += members;
        dxlu_stat_core_runs++;
        gfx_dxlu_apply_state(s);
        if (d <= 0.0f) {
            /* GE_XLU_CORE_PUSH=0 (the default): ONE draw, colour and depth together - plain
             * alpha-tested geometry. Half the draws; what it gives up is the
             * push's tolerance: two opaque layers closer than a depth step
             * resolve by depth (z-fight) instead of by submission order. */
            gfx_rapi->set_xlu_pass(2, cut);
            gfx_rapi->set_depth_mode(s->depth_test, true, s->depth_compare, s->depth_source_prim, s->zmode);
            if (mask) {
                gfx_rapi->set_use_alpha(false, false);
            }
            gfx_dxlu_core_emit(i, j, state, ret, 0.0f);
            if (mask) {
                gfx_rapi->set_use_alpha(s->use_alpha, s->use_modulate);
            }
            rendering_state.depth_mode = 0xFF; /* the backend holds a depth-writing mode */
            i = j;
            continue;
        }
        gfx_rapi->set_xlu_pass(1, cut);
        gfx_rapi->set_depth_mode(s->depth_test, true, s->depth_compare, s->depth_source_prim, s->zmode);
        gfx_dxlu_core_emit(i, j, state, ret, d > 0.0f ? d : 0.0f);
        gfx_rapi->set_xlu_pass(2, cut);
        gfx_rapi->set_depth_mode(s->depth_test, false, s->depth_compare, s->depth_source_prim, s->zmode);
        if (mask) {
            gfx_rapi->set_use_alpha(false, false); /* a cut-out's core is opaque (see gfx_dxlu_core_edge) */
        }
        gfx_dxlu_core_emit(i, j, state, ret, 0.0f);
        if (mask) {
            gfx_rapi->set_use_alpha(s->use_alpha, s->use_modulate);
        }
        rendering_state.depth_mode = s->depth_mode_enc;
        i = j;
    }
    /* the rims of the retained cut-outs whose core was drawn directly
     * (gfx_dxlu_core_direct 3): each its draw whole, after every core */
    for (uint32_t k = 0; k < dxlu_num_rims; k++) {
        gfx_dxlu_apply_state(&dxlu_states[dxlu_rims[k].state]);
        gfx_rapi->set_xlu_pass(3, gfx_dxlu_core_tcut());
        roc_xlu_replay_whole(dxlu_rims[k].unit);
    }
    gfx_flush();
    dxlu_stat_core_us += (unsigned long long)std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::steady_clock::now() - t0).count();
}

/* GE port (PC stats, GE_ROCSTATS=1): where the frame's render time goes -
 * the sorter's sort / plane pass / batching, its replay, the whole gfx_run */
static unsigned long long dxlu_stat_sort_us, dxlu_stat_replay_us;
static uint32_t dxlu_stat_frame_tris, dxlu_stat_frame_draws;
static void gfx_dxlu_draw_impl(int core_mode, bool reset);

/* GE_XLU_CORE_AB=<gfx task> (diagnostic, OpenGL, with GE_XLU_CORE=1): an exact
 * same-frame A/B of the solid-core split. At that task the sorted pass is drawn
 * twice over the same framebuffer - first as the legacy sorted pass (which
 * writes no depth), saved as xluab_legacy.ppm, then the colour is put back and
 * the split form is drawn and saved as xluab_core.ppm. Two processes never land
 * on the same camera sway, so only this compares like with like: every pixel
 * that differs between the two files is the split's doing. */
extern "C" void gfx_opengl_dbg_xluab(int op, const char* path);
static void gfx_dxlu_draw(void) {
    static int ab = -2;
    if (ab == -2) {
        const char* e = getenv("GE_XLU_CORE_AB");
        ab = e ? atoi(e) : -1;
    }
    if (ab >= 0 && dxlu_num_tris != 0) {
        extern uint32_t num_dls;
        if ((int)num_dls == ab && strcmp(gfx_rapi->get_name(), "OpenGL") == 0) {
            gfx_flush();
            gfx_opengl_dbg_xluab(0, NULL);
            gfx_dxlu_draw_impl(0, false);
            gfx_opengl_dbg_xluab(2, "xluab_legacy.ppm");
            gfx_opengl_dbg_xluab(1, NULL);
            gfx_dxlu_draw_impl(1, true);
            gfx_opengl_dbg_xluab(2, "xluab_core.ppm");
            return;
        }
    }
    gfx_dxlu_draw_impl(-1, true);
}

/* core_mode: -1 = as configured, 0 = the legacy sorted pass, 1 = the split;
 * reset = false keeps the captured set for a second run (the A/B above) */
static void gfx_dxlu_draw_impl(int core_mode, bool reset) {
    if (dxlu_num_tris == 0) {
        if (dxlu_num_rims != 0) {
            /* nothing captured, but directly drawn cut-outs left their rims */
            dxlu_tex_bound[0].valid = dxlu_tex_bound[1].valid = false;
            gfx_flush();
            gfx_dxlu_core_pass();
            gfx_rapi->set_xlu_pass(0, 0.0f);
            rdp.viewport_or_scissor_changed = true;
            if (reset) {
                gfx_dxlu_reset();
            }
        }
        return;
    }
    const std::chrono::steady_clock::time_point dxlu_t0 = std::chrono::steady_clock::now();
    dxlu_stat_frame_tris += dxlu_num_tris;
    dxlu_tex_bound[0].valid = dxlu_tex_bound[1].valid = false;

    gfx_flush();

    /* 1. units: a group's members are contiguous in capture order */
    const bool core_fast = dxlu_core_tris != 0 && core_mode != 0 && gfx_dxlu_core_enabled()
                           && gfx_dxlu_core_edge() >= 2;
    uint32_t nunits = 0;
    for (uint32_t i = 0; i < dxlu_num_tris;) {
        struct DXluUnit* u = &dxlu_units[nunits];
        const uint32_t grp = dxlu_tris[i].grp;
        u->first = i;
        u->key = dxlu_tris[i].gkey;
        u->mode = grp ? dxlu_tris[i].gmode : 0;
        u->scope = dxlu_tris[i].scope;
        u->cut = false;
        do {
            i++;
        } while (grp != 0 && i < dxlu_num_tris && dxlu_tris[i].grp == grp);
        u->count = i - u->first;
        /* a cut-out unit about to leave the order (hard edges / unsorted rim):
         * its bounds only matter if a prop turns out to share its room block */
        u->lazy = core_fast && (u->mode == 0 || u->mode == 7)
                  && dxlu_states[dxlu_tris[u->first].state].core_ok == 2
                  && (dxlu_tris[u->first].nocore & DXLU_NOCORE_GLUED) == 0;
        if (u->lazy) {
            u->plane_ok = false;
        } else {
            gfx_dxlu_unit_bounds(u);
        }
        dxlu_unit_order[nunits] = nunits;
        nunits++;
    }

    uint32_t norder = nunits;
    if (dxlu_core_tris != 0 && core_mode != 0 && gfx_dxlu_core_enabled()) {
        gfx_dxlu_core_authored(nunits); /* which units keep the legacy draw */
        if (gfx_dxlu_core_edge() >= 2) {
            /* hard edges, or the unsorted rim: the core pass draws every pixel
             * of a cut-out unit, so it has nothing in the sorted pass and
             * leaves here - before the sort, the plane pass, the flatten and
             * the batching ever see it */
            norder = 0;
            for (uint32_t u = 0; u < nunits; u++) {
                if (!dxlu_units[u].cut) {
                    dxlu_unit_order[norder++] = u;
                }
            }
        }
    }

    /* 2. key order: far to near by unit key (props: mean member distance,
     * debris: 0 = last, stray tris: the tri's farthest vertex) */
    std::stable_sort(dxlu_unit_order, dxlu_unit_order + norder,
                     [](uint32_t a, uint32_t b) { return dxlu_units[a].key > dxlu_units[b].key; });

    /* 3. the plane pass: fix the provable mistakes of the key order */
    if (gfx_dxlu_plane_pass_enabled()) {
        gfx_dxlu_plane_pass(norder, nunits);
    }

    /* 4. flatten to tris: submission order inside prop/debris units, per-tri
     * far-to-near inside room units (GE_XLU_ROOMUNITS=1 only) */
    uint32_t ntris = 0;
    for (uint32_t ui = 0; ui < norder; ui++) {
        const struct DXluUnit* u = &dxlu_units[dxlu_unit_order[ui]];
        const uint32_t base = ntris;
        for (uint32_t k = 0; k < u->count; k++) {
            dxlu_sort_idx[ntris++] = u->first + k;
        }
        if (u->mode == 3 && u->count > 1) {
            std::stable_sort(dxlu_sort_idx + base, dxlu_sort_idx + ntris,
                             [](uint32_t a, uint32_t b) { return dxlu_tris[a].key > dxlu_tris[b].key; });
        }
    }

    const uint32_t nsorted = ntris; /* the sorted list: every unit of the order, flattened */

    /* 4b, state-run merging: a run of same-state triangles moves earlier to
     * join the previous run of its state if it overlaps none of the triangles
     * it jumps over on screen (eye_ok == 0 counts as overlapping everything).
     * Translucent draws do not write depth, so this reordering is invisible
     * and cuts the draw count. */
    if (gfx_xbox_xlu_batch && nsorted > 1) {
        static uint32_t run_start[DXLU_MAX_TRIS], run_count[DXLU_MAX_TRIS], run_state[DXLU_MAX_TRIS];
        static int32_t run_ret[DXLU_MAX_TRIS];
        static float run_bb[DXLU_MAX_TRIS][4];
        static uint8_t run_ok[DXLU_MAX_TRIS];
        static uint32_t order[DXLU_MAX_TRIS];     /* run ids in output order */
        static uint32_t out_idx[DXLU_MAX_TRIS];
        uint32_t nruns = 0;
        for (uint32_t i = 0; i < nsorted;) {
            const uint32_t st = dxlu_tris[dxlu_sort_idx[i]].state;
            const int32_t rt = dxlu_tris[dxlu_sort_idx[i]].ret;
            run_start[nruns] = i;
            run_state[nruns] = st;
            run_ret[nruns] = rt;
            float* bb = run_bb[nruns];
            bb[0] = bb[2] = 1e30f; bb[1] = bb[3] = -1e30f;
            uint8_t ok = 1;
            uint32_t j = i;
            while (j < nsorted && dxlu_tris[dxlu_sort_idx[j]].state == st && dxlu_tris[dxlu_sort_idx[j]].ret == rt) {
                const struct DXluTri* t = &dxlu_tris[dxlu_sort_idx[j]];
                if (!t->eye_ok) ok = 0;
                if (t->bb[0] < bb[0]) bb[0] = t->bb[0];
                if (t->bb[1] > bb[1]) bb[1] = t->bb[1];
                if (t->bb[2] < bb[2]) bb[2] = t->bb[2];
                if (t->bb[3] > bb[3]) bb[3] = t->bb[3];
                j++;
            }
            run_count[nruns] = j - i;
            run_ok[nruns] = ok;
            nruns++;
            i = j;
        }
        uint32_t nout = 0;
        uint32_t merged = 0;
        for (uint32_t r = 0; r < nruns; r++) {
            uint32_t pos = nout; /* insert position in order[] (default: the end) */
            if (run_ok[r]) {
                /* walk back over runs this one shares no pixel with */
                uint32_t k = nout;
                uint32_t looked = 0;
                while (k > 0 && looked < 24) {
                    const uint32_t q = order[k - 1];
                    if (run_state[q] == run_state[r] && run_ret[q] == run_ret[r]) {
                        pos = k; /* right after its own state's run: one draw */
                        merged++;
                        break;
                    }
                    if (!run_ok[q]) break;
                    const float* a = run_bb[r];
                    const float* b = run_bb[q];
                    bool disjoint = a[1] < b[0] || b[1] < a[0] || a[3] < b[2] || b[3] < a[2];
                    if (!disjoint) {
                        /* the union boxes touch: per-triangle, bounded */
                        if (run_count[r] * run_count[q] > 96) break;
                        disjoint = true;
                        for (uint32_t x = 0; x < run_count[r] && disjoint; x++) {
                            const float* ta = dxlu_tris[dxlu_sort_idx[run_start[r] + x]].bb;
                            for (uint32_t y = 0; y < run_count[q]; y++) {
                                const float* tb = dxlu_tris[dxlu_sort_idx[run_start[q] + y]].bb;
                                if (!(ta[1] < tb[0] || tb[1] < ta[0] || ta[3] < tb[2] || tb[3] < ta[2])) { disjoint = false; break; }
                            }
                        }
                        if (!disjoint) break;
                    }
                    k--;
                    looked++;
                }
            }
            if (pos < nout) memmove(order + pos + 1, order + pos, (nout - pos) * sizeof(order[0]));
            order[pos] = r;
            nout++;
        }
        uint32_t n = 0;
        for (uint32_t o = 0; o < nout; o++) {
            const uint32_t r = order[o];
            memcpy(out_idx + n, dxlu_sort_idx + run_start[r], run_count[r] * sizeof(uint32_t));
            n += run_count[r];
        }
        memcpy(dxlu_sort_idx, out_idx, n * sizeof(uint32_t));
        dxlu_stat_merged += merged;
    }

    uint32_t cur_state = 0xFFFFFFFFu;
    const std::chrono::steady_clock::time_point dxlu_t1 = std::chrono::steady_clock::now();
    dxlu_stat_sort_us += (unsigned long long)std::chrono::duration_cast<std::chrono::microseconds>(dxlu_t1 - dxlu_t0).count();
    struct DxluReplayTimer {
        const std::chrono::steady_clock::time_point& t1;
        ~DxluReplayTimer() {
            dxlu_stat_replay_us += (unsigned long long)std::chrono::duration_cast<std::chrono::microseconds>(
                std::chrono::steady_clock::now() - t1).count();
        }
    } dxlu_replay_timer{ dxlu_t1 };
    const uint32_t dxlu_draws_before = g_PortGfxDraws;
    ge_flush_origin = 8; /* the replay's draws (a draw per state change in sorted order) */
    static uint16_t ridx[DXLU_MAX_TRIS * 3];
    uint32_t nridx = 0;
    int32_t cur_ret = -1;
    /* SOLID-CORE XLU (see the top of this file): the stamps first; the core
     * colour once the pinned decals at the head of the sorted order are down;
     * every other triangle of a core state then draws its soft pixels only */
    const bool core = (dxlu_core_tris != 0 || dxlu_num_rims != 0) && core_mode != 0 && gfx_dxlu_core_enabled();
    bool core_done = false;
    int cur_pass = -1;
    for (uint32_t i = 0; i < nsorted; i++) {
        const struct DXluTri* t = &dxlu_tris[dxlu_sort_idx[i]];
        if (core) {
            const int cls = gfx_dxlu_tri_core(t);
            if (!core_done && t->gkey < DXLU_KEY_PINNED) {
                if (nridx != 0) {
                    roc_xlu_replay_unit(cur_ret, ridx, nridx);
                    nridx = 0;
                }
                gfx_flush();
                gfx_dxlu_core_pass();
                core_done = true;
                cur_state = 0xFFFFFFFFu;
                cur_ret = -1;
                cur_pass = -1;
            }
            if (cls == 2 && gfx_dxlu_core_edge() >= 2) {
                continue; /* hard edges / unsorted rim: all of it was drawn by the core pass */
            }
            /* 0 = whole, 3 = below T, 4 = a cut-out's rim (below the mask's edge) */
            const int want_pass = cls == 0 ? 0 : (cls == 2 ? 4 : 3);
            if (want_pass != cur_pass) {
                if (nridx != 0) {
                    roc_xlu_replay_unit(cur_ret, ridx, nridx);
                    nridx = 0;
                }
                gfx_flush();
                gfx_rapi->set_xlu_pass(want_pass == 0 ? 0 : 3, want_pass == 4 ? gfx_dxlu_core_tcut() : gfx_dxlu_core_cut());
                cur_pass = want_pass;
            }
        }
        if (dxlu_trace_mark[dxlu_sort_idx[i] >> 5] & (1u << (dxlu_sort_idx[i] & 31))) {
            fprintf(stderr, "dxlutrace: draw slot=%u/%u tri=%u gkey=%.1f key=%.1f\n", i, nsorted, dxlu_sort_idx[i], t->gkey, t->key);
        }
        /* Capture dedups states only against the previous one, so the sorted
         * order meets equal-content states under different indices (A B A):
         * those continue the current draw instead of a flush and a re-apply
         * that would set the same state (same triangles, same order). Only
         * between float triangles: a retained run in between re-applies as
         * before. */
        const bool same_state = t->state == cur_state
            || (cur_state != 0xFFFFFFFFu && t->ret < 0 && cur_ret < 0
                && memcmp(&dxlu_states[t->state], &dxlu_states[cur_state], sizeof(struct DXluState)) == 0);
        if (!same_state || t->ret != cur_ret) {
            if (nridx != 0) { /* the pending indexed run draws before the state moves */
                roc_xlu_replay_unit(cur_ret, ridx, nridx);
                nridx = 0;
            }
            if (!same_state) {
                gfx_dxlu_apply_state(&dxlu_states[t->state]);
            }
            cur_state = t->state;
            cur_ret = t->ret;
        }
        if (t->ret >= 0) {
            ridx[nridx++] = (uint16_t)t->ret_first;
            ridx[nridx++] = (uint16_t)(t->ret_first + 1u);
            ridx[nridx++] = (uint16_t)(t->ret_first + 2u);
            continue;
        }
        gfx_buf_reserve(t->nfloats);
        memcpy(buf_vbo + buf_vbo_len, dxlu_vbo + t->offset, t->nfloats * sizeof(float));
        buf_vbo_len += t->nfloats;
        buf_vbo_num_tris++;
    }
    if (nridx != 0) {
        roc_xlu_replay_unit(cur_ret, ridx, nridx);
    }
    gfx_flush();
    if (core) {
        if (!core_done) {
            gfx_dxlu_core_pass(); /* nothing but pinned decals in the sorted order */
        }
        gfx_rapi->set_xlu_pass(0, 0.0f);
    }

    /* The replay applied captured viewport/scissor rects directly, and those
     * two are flag-gated in the normal path, so force a re-compare or the next
     * draw (the gun) inherits the last sorted room's scissor and is clipped to
     * it. */
    rdp.viewport_or_scissor_changed = true;

    if (reset) {
        gfx_dxlu_reset();
    }
    dxlu_stat_frame_draws += g_PortGfxDraws - dxlu_draws_before;
}
