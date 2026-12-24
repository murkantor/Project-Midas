/* gfx_texture.inl - the render-thread hand-over queues, the texture cache, the
 * TMEM shadow, the texel importers and import_texture, with their churn /
 * hitch logs. Part of gfx_pc.cpp's translation unit. */

/* ---- GE port: render-submit pipelining hooks (the render thread itself lives
 * in video.c). When async mode is on:
 *  - the SDL event pump moves out of gfx_start_frame to the main thread
 *  (gfx_poll_events, called from portPumpEvents),
 *    because SDL needs window events on the window-owning thread;
 *  - texture-cache invalidations from the sim thread (texReset,
 *  blood_animation.c) are deferred and applied by the render thread
 *    at its next frame start, so the in-flight frame keeps drawing the cached
 *    texels and does not tear;
 *  - gfx_set_vsync and gfx_set_texture_filter are latched and applied on the
 *  render thread (they need the GL context);
 *  - gfx_set_aa's MSAA / N64 AA pair is latched too, since gfx_start_frame
 *  sizes the framebuffer from it and the
 *    gfx_run tail picks the resolve from it (a write in between resolved the
 *    frame wrongly: a black frame). */
static bool gfx_async_mode = false;
static std::mutex gfx_async_inval_mtx;
static std::vector<const uint8_t*> gfx_async_pending_deletes;
static bool gfx_async_pending_clear = false;
/* the next swap interval for the render thread; GFX_SWAPINT_NONE = none
 * pending (-1 is a real value: adaptive vsync) */
#define GFX_SWAPINT_NONE (-100)
static std::atomic<int> gfx_async_pending_swapint{GFX_SWAPINT_NONE};
static std::atomic<int> gfx_async_pending_filter{-1}; /* FilteringMode latched by gfx_set_texture_filter; -1 = none */
static std::atomic<int> gfx_async_pending_aa{-1};     /* (msaa level << 1) | n64_aa latched by gfx_set_aa; -1 = none */

static void gfx_texture_cache_delete_now(const uint8_t* orig_addr);
static void gfx_set_texture_filter_now(enum FilteringMode mode);

/* ---- GE port: room / part cache hooks from the sim thread ----
 * The game registers and voids cached lists (bg.c, model.c) on the sim thread,
 * but the cache tables (gfx_roomcache.inl) belong to the render thread.
 * Registrations travel inside the display list (G_PORTCACHE_EXT, emitted by
 * roc_hooks.c right before the G_DL they describe), while voids are queued here
 * and applied at the next frame start, so any DL that still references the old
 * data has already been submitted. Synchronous mode applies them at once. */
extern "C" void portPartCacheForgetVertices(const void* vtx); /* gfx_roomcache.inl */
extern "C" void portRoomCacheForgetRoom(int room);
extern "C" void portPartCacheStage(int stage);
extern "C" uint32_t gfx_room_cache;
enum { ROC_OP_FORGET_VTX = 1, ROC_OP_FORGET_ROOM = 2, ROC_OP_STAGE = 3, ROC_OP_MODE = 4 };
struct RocPendingOp { int op; int arg; const void* ptr; };
static std::vector<RocPendingOp> gfx_roc_pending_ops;
static void gfx_roc_apply_op(const RocPendingOp& o) {
    switch (o.op) {
        case ROC_OP_FORGET_VTX: portPartCacheForgetVertices(o.ptr); break;
        case ROC_OP_FORGET_ROOM: portRoomCacheForgetRoom(o.arg); break;
        case ROC_OP_STAGE: portPartCacheStage(o.arg); break;
        case ROC_OP_MODE: portRoomCacheClear(); gfx_room_cache = (uint32_t)o.arg; break;
        default: break;
    }
}
extern "C" void gfx_roc_queue_op(int op, int arg, const void* ptr) {
    RocPendingOp o = { op, arg, ptr };
    if (gfx_async_mode) {
        std::lock_guard<std::mutex> lk(gfx_async_inval_mtx);
        gfx_roc_pending_ops.push_back(o);
    } else {
        gfx_roc_apply_op(o);
    }
}

extern "C" void gfx_set_async_mode(int on) {
    gfx_async_mode = on != 0;
}

/* main thread, once per pump: the event half of gfx_start_frame */
extern "C" void gfx_poll_events(void) {
    if (gfx_async_mode) {
        gfx_wapi->handle_events();
    }
}

/* render thread, at frame start, before gfx_run */
extern "C" void gfx_async_apply_pending(void) {
    int si = gfx_async_pending_swapint.exchange(GFX_SWAPINT_NONE);
    if (si != GFX_SWAPINT_NONE) {
        gfx_wapi->set_swap_interval(si);
    }
    {
        std::vector<const uint8_t*> dels;
        bool clr;
        {
            std::lock_guard<std::mutex> lk(gfx_async_inval_mtx);
            dels.swap(gfx_async_pending_deletes);
            clr = gfx_async_pending_clear;
            gfx_async_pending_clear = false;
        }
        if (clr) {
            ge_state_serial++; /* gfx_texture_cache_clear_c's bump, made here on the owning thread */
            gfx_texture_cache_clear();
        } else {
            for (const uint8_t* p : dels) {
                gfx_texture_cache_delete_now(p);
            }
        }
    }
    { /* the sim thread's texture filter change (gfx_set_texture_filter) */
        int fm = gfx_async_pending_filter.exchange(-1);
        if (fm >= 0) {
            gfx_set_texture_filter_now((enum FilteringMode)fm);
        }
    }
    { /* the sim thread's MSAA / N64 AA change (gfx_set_aa): before gfx_start_frame,
       * so the framebuffer it sizes and the gfx_run tail's resolve see one value */
        int aa = gfx_async_pending_aa.exchange(-1);
        if (aa >= 0) {
            gfx_msaa_level = gfx_msaa_user = (uint32_t)aa >> 1;
            gfx_n64_aa = gfx_n64_aa_user = (uint32_t)aa & 1u;
        }
    }
    { /* the sim thread's room / part cache voids (gfx_roc_queue_op) */
        std::vector<RocPendingOp> ops;
        {
            std::lock_guard<std::mutex> lk(gfx_async_inval_mtx);
            ops.swap(gfx_roc_pending_ops);
        }
        for (const RocPendingOp& o : ops) {
            gfx_roc_apply_op(o);
        }
    }
}

void gfx_texture_cache_clear() {
    portRoomCacheClear(); /* cached texture ids die with the cache (render thread: the tables are its) */
    gfx_flush();
    for (const auto& entry : gfx_texture_cache.map) {
        gfx_texture_cache.free_texture_ids.push_back(entry.second.texture_id);
    }
    gfx_texture_cache.map.clear();
    ge_texcache_gen++;
    gfx_texture_cache.lru.clear();
    ge_churn_reset = true;
    rdp.textures_changed[0] = rdp.textures_changed[1] = true;
    memset(rendering_state.textures, 0, sizeof(rendering_state.textures));
}

/* C-callable stage-load hook (texReset): the texture cache is keyed by address
 * (+fmt/siz/palette) with no content hash, and no game display list emits
 * G_INVALTEXCACHE_EXT. Pool addresses get recycled with different pixels across
 * stages, so every stage load clears the cache wholesale (a load-time reimport
 * cost only). */
extern "C" void gfx_texture_cache_clear_c(void) {
    if (gfx_async_mode) { /* sim thread: no GL context here - defer to the render thread
                           * (ge_state_serial is render-thread state: bumped at the apply) */
        std::lock_guard<std::mutex> lk(gfx_async_inval_mtx);
        gfx_async_pending_clear = true;
        gfx_async_pending_deletes.clear(); /* subsumed by the clear */
        return;
    }
    ge_state_serial++;
    gfx_texture_cache_clear();
}

/* slow-upload line (import_texture): this miss evicted a node / reused a freed id */
static bool ge_up_evicted, ge_up_recycled;

/* Walk up to `tries` nodes from the LRU front for one that may be evicted: not
 * bound, and not pinned unless allow_pinned. A node passed over moves to the
 * back. map.end() = none found. */
static TextureCacheMap::iterator gfx_texture_cache_pick_victim(int tries, bool allow_pinned) {
    for (int guard = 0; guard < tries; guard++) {
        TextureCacheMap::iterator it = gfx_texture_cache.lru.front().it;
        bool bound = false;
        for (int t = 0; t < 2; t++) {
            if (rendering_state.textures[t] == &*it) bound = true;
        }
        if (!bound && (allow_pinned || it->second.pins == 0)) {
            return it;
        }
        gfx_texture_cache.lru.splice(gfx_texture_cache.lru.end(), gfx_texture_cache.lru, it->second.lru_location);
    }
    return gfx_texture_cache.map.end();
}

static bool gfx_texture_cache_lookup(int i, const TextureCacheKey& key) {
    ge_up_evicted = false;
    ge_up_recycled = false;
    TextureCacheMap::iterator it = gfx_texture_cache.map.find(key);
    TextureCacheNode** n = &rendering_state.textures[i];

    if (it != gfx_texture_cache.map.end()) {
        gfx_rapi->select_texture(i, it->second.texture_id, it->second.linear_filter);
        *n = &*it;
        gfx_texture_cache.lru.splice(gfx_texture_cache.lru.end(), gfx_texture_cache.lru,
                                     it->second.lru_location); // move to back
        return true;
    }

    if (gfx_texture_cache.map.size() >= TEXTURE_CACHE_MAX_SIZE) {
        // Evict the least recently used texture, but never a bound one: a
        // re-statement of the bound texture skips the LRU touch, so it can
        // drift to the front, and evicting it would leave
        // rendering_state.textures dangling.
        /* fifty-fifth build: nodes a retained list holds (pins) are evicted
         * last - under the pause screen's texture load the LRU was throwing
         * out scene textures every frame and every list recaptured */
        /* If all 24 candidates are pinned, the victim's own LRU entry must be
         * erased along with its map node (otherwise a stale iterator crashes at
         * the next eviction); a pinned node is evicted when nothing else is
         * left and its retained list recaptures. */
        TextureCacheMap::iterator victim = gfx_texture_cache_pick_victim(24, false);
        if (victim == gfx_texture_cache.map.end()) {
            /* everything in reach is pinned: the front goes, pinned or not - only a BOUND node never */
            victim = gfx_texture_cache_pick_victim(4, true);
        }
        if (victim != gfx_texture_cache.map.end()) {
            gfx_texture_cache.free_texture_ids.push_back(victim->second.texture_id);
            ge_texcache_gen++;
            gfx_texture_cache.lru.erase(victim->second.lru_location);
            gfx_texture_cache.map.erase(victim);
            ge_up_evicted = true;
        }
    }

    uint32_t texture_id;
    if (gfx_texture_cache.free_texture_ids.take(&texture_id)) {
        ge_up_recycled = true;
    } else {
        texture_id = gfx_rapi->new_texture();
    }

    it = gfx_texture_cache.map.insert(std::make_pair(key, TextureCacheValue())).first;
    TextureCacheNode* node = &*it;
    node->second.texture_id = texture_id;
    node->second.serial = ++ge_texnode_serial;
    node->second.lru_location = gfx_texture_cache.lru.insert(gfx_texture_cache.lru.end(), { it });

    gfx_rapi->select_texture(i, texture_id, false);
    gfx_rapi->set_sampler_parameters(i, false, 0, 0, false);
    *n = node;
    return false;
}

void gfx_texture_cache_delete(const uint8_t* orig_addr) {
    if (gfx_async_mode) { /* sim thread (blood_animation.c): defer to the render thread */
        std::lock_guard<std::mutex> lk(gfx_async_inval_mtx);
        gfx_async_pending_deletes.push_back(orig_addr);
        return;
    }
    gfx_texture_cache_delete_now(orig_addr);
}

static void gfx_texture_cache_delete_now(const uint8_t* orig_addr) {
    gfx_flush();

    for (int i = 0; i < 2; ++i) {
        if (rendering_state.textures[i] && rendering_state.textures[i]->first.texture_addr == orig_addr) {
            rdp.textures_changed[i] = true;
            rendering_state.textures[i] = nullptr;
            ge_state_serial++;
        }
    }

    if (gfx_texture_cache.map.bucket_count() == 0) {
        return;
    }
    /* Every variant of one address (mips, palettes, masks) sits in one bucket:
     * the hash is the address alone. Collect them in bucket order, then erase. */
    const TextureCacheKey key = { orig_addr, { 0 }, 0, 0, 0, 0, 0, 0 };
    const size_t bucket = gfx_texture_cache.map.bucket(key);
    std::vector<TextureCacheMap::iterator> hits;
    for (auto it = gfx_texture_cache.map.begin(bucket); it != gfx_texture_cache.map.end(bucket); ++it) {
        if (it->first.texture_addr == orig_addr) {
            hits.push_back(gfx_texture_cache.map.find(it->first));
        }
    }
    for (TextureCacheMap::iterator it : hits) {
        gfx_texture_cache.lru.erase(it->second.lru_location);
        gfx_texture_cache.free_texture_ids.push_back(it->second.texture_id);
        ge_texcache_gen++;
        ge_texcache_delete_gen++;
        gfx_texture_cache.map.erase(it);
    }
}

/* GE: NARROW tiles. Texture loads are 8-byte-line granular, so a texture
 * narrower than one line (CI4 < 16 texels, CI8/IA8/I8 < 8, 16-bit < 4) is
 * decoded with padding columns of whatever follows it in memory. The RDP
 * never samples those: a wrap mask wraps the coordinate at 1<<masks, clamp
 * stops at the tile size. GL_REPEAT over the padded width wrapped at the
 * wrong place, so every UV past the real width sampled garbage/black - the
 * RC-P90/Moonraker world pickups' rail is a 4x16 CI4 rib strip (tex 874,
 * masks=2) and drew black. Crop the upload to the mask
 * size whenever the mask is NARROWER than the decoded image; gfx_sp_tri1
 * normalises UVs with the same rule (tex_width/tex_height) and the mask is
 * part of the cache key. The opposite case (mask WIDER than the line,
 * Rare's water shimmer) keeps its RGBA16 special case and is unaffected. */
static int ge_texnum_of(const void* addr); /* defined with the import trace below */
static int ge_maskcrop_enabled(void) { /* GE_NOMASKCROP=1 = old behaviour, for A/B */
    static int on = -1;
    if (on < 0) on = getenv("GE_NOMASKCROP") == NULL;
    return on;
}
/* Mask-wrapped tiles, any format: a tile whose S wrap mask is wider than its
 * line (e.g. Dam's water redeclares a 32x32 CI8 with a 16-texel line and
 * masks=5) addresses TMEM as t*line + s, so s past the line runs into the
 * following rows, and Rare's water shimmer relies on that. This applies the
 * same addressing as import_texture_rgba16 does to every importer, only when S
 * is wider; gfx_sp_tri1 sizes UVs by the same rule (ge_maskwrap_tile).
 * GE_NOMASKWRAP=1 restores the old linear decode. */
static int ge_maskwrap_enabled(void) {
    static int on = -1;
    if (on < 0) on = getenv("GE_NOMASKWRAP") == NULL;
    return on;
}
static bool ge_maskwrap_tile(int tile, uint32_t width) {
    return ge_maskwrap_enabled() && rdp.texture_tile[tile].masks != 0 && rdp.texture_tile[tile].maskt != 0
           && (1u << rdp.texture_tile[tile].masks) > width;
}
/* GE solid-core XLU (gfx_dxlu.inl): is this image a MASK (solid texels and
 * holes, with at most an antialiased ramp between them) or does it carry real
 * translucency? Rare's cut-outs are mostly IA8 with a one- or two-texel ramp
 * drawn into the edge, so "1-bit" is too strict; what tells a ramp from glass
 * is that a ramp texel always touches a solid texel or a hole, while a pane's
 * texels sit among their own kind. One pass per upload; the answer goes on
 * the cache node of the slot being imported (import_texture names it). */
static int ge_import_slot = -1;
static void ge_upload_note_alpha(const uint8_t* rgba, uint32_t w, uint32_t h) {
    if (ge_import_slot < 0 || ge_import_slot > 1 || rendering_state.textures[ge_import_slot] == nullptr) {
        return;
    }
    uint8_t cls = 1;
    size_t holes = 0, mid = 0, solid = 0, inner = 0;
    #define GE_A_MID(x, y) (rgba[((size_t)(y) * w + (size_t)(x)) * 4 + 3] != 0 && rgba[((size_t)(y) * w + (size_t)(x)) * 4 + 3] != 255)
    for (uint32_t y = 0; y < h; y++) {
        for (uint32_t x = 0; x < w; x++) {
            const uint8_t a = rgba[((size_t)y * w + x) * 4 + 3];
            if (a == 0) {
                holes++;
            } else if (a == 255) {
                solid++;
            } else {
                mid++;
                /* the texture tiles: neighbours wrap */
                if (GE_A_MID(x == 0 ? w - 1 : x - 1, y) && GE_A_MID(x + 1 == w ? 0 : x + 1, y)
                    && GE_A_MID(x, y == 0 ? h - 1 : y - 1) && GE_A_MID(x, y + 1 == h ? 0 : y + 1)) {
                    inner++;
                }
            }
        }
    }
    #undef GE_A_MID
    if (holes != 0 || mid != 0) cls |= 2;
    if (mid != 0) cls |= 4;
    if (solid != 0 && inner * 10u <= mid) cls |= 8;
    rendering_state.textures[ge_import_slot]->second.alpha_class = cls;
    rendering_state.textures[ge_import_slot]->second.alpha_mid = (uint8_t)(mid != 0 ? inner * 100u / mid : 0u);
}
static void ge_upload_tex(uint8_t* rgba, uint32_t w, uint32_t h) {
    ge_upload_note_alpha(rgba, w, h);
    gfx_rapi->upload_texture(rgba, w, h);
}
static void ge_upload_masked(uint8_t* rgba, uint32_t width, uint32_t height, int tile) {
    if (ge_maskwrap_tile(tile, width) && width != 0 && height != 0) {
        /* plain malloc, never freed: no static with a destructor in render-thread code */
        static uint8_t* wrapbuf;
        static size_t wrapcap;
        const uint32_t w = 1u << rdp.texture_tile[tile].masks;
        const uint32_t h = 1u << rdp.texture_tile[tile].maskt;
        const uint32_t n = width * height;
        const size_t need = (size_t) w * h * 4;

        if (need > wrapcap) {
            uint8_t* nb = (uint8_t*) realloc(wrapbuf, need);
            if (nb == NULL) {
                ge_upload_tex(rgba, width, height);
                return;
            }
            wrapbuf = nb;
            wrapcap = need;
        }
        { /* GE_TRACE_TEX: each texture this rebuilds, once (by address) */
            static int trace = -1;
            static const void* seen[256]; static int nseen;
            if (trace < 0) trace = getenv("GE_TRACE_TEX") != NULL;
            if (trace) {
                const void* a = rdp.loaded_texture[rdp.texture_tile[tile].tmem].addr;
                int k; for (k = 0; k < nseen; k++) if (seen[k] == a) break;
                if (k == nseen && nseen < 256) {
                    seen[nseen++] = a;
                    fprintf(stderr, "tex: MASKWRAP num=%d fmt=%d siz=%d decoded=%ux%u -> %ux%u line=%u addr=%p\n",
                            ge_texnum_of(a), rdp.texture_tile[tile].fmt, rdp.texture_tile[tile].siz, width, height,
                            w, h, rdp.texture_tile[tile].line_size_bytes, a);
                }
            }
        }
        for (uint32_t t = 0; t < h; t++) {
            for (uint32_t s2 = 0; s2 < w; s2++) {
                const uint32_t src = (t * width + s2) % n;
                memcpy(wrapbuf + ((size_t) t * w + s2) * 4, rgba + (size_t) src * 4, 4);
            }
        }
        ge_upload_tex(wrapbuf, w, h);
        return;
    }
    const uint8_t masks = ge_maskcrop_enabled() ? rdp.texture_tile[tile].masks : 0;
    const uint8_t maskt = ge_maskcrop_enabled() ? rdp.texture_tile[tile].maskt : 0;
    uint32_t w = width, h = height;
    { /* GE_TRACE_TEX census of the OPPOSITE case: a wrap mask WIDER than the
       * decoded image - the hardware wraps the address through TMEM there
       * (the RGBA16 importer rebuilds that for Frigate's water; the other
       * formats decode linearly). Once per texture. */
        static int trace = -1;
        static const void* seen[256]; static int nseen;   /* by ADDRESS: unpooled textures all read num=-1 */
        if (trace < 0) trace = getenv("GE_TRACE_TEX") != NULL;
        if (trace && ((rdp.texture_tile[tile].masks != 0 && (1u << rdp.texture_tile[tile].masks) > width)
                      || (rdp.texture_tile[tile].maskt != 0 && (1u << rdp.texture_tile[tile].maskt) > height))) {
            const void* a = rdp.loaded_texture[rdp.texture_tile[tile].tmem].addr;
            const int num = ge_texnum_of(a);
            int k; for (k = 0; k < nseen; k++) if (seen[k] == a) break;
            if (k == nseen && nseen < 256) {
                seen[nseen++] = a;
                fprintf(stderr, "tex: MASKWIDE num=%d fmt=%d siz=%d decoded=%ux%u masks=%d maskt=%d line=%u addr=%p\n",
                        num, rdp.texture_tile[tile].fmt, rdp.texture_tile[tile].siz, width, height,
                        rdp.texture_tile[tile].masks, rdp.texture_tile[tile].maskt,
                        rdp.texture_tile[tile].line_size_bytes,
                        (const void*)rdp.loaded_texture[rdp.texture_tile[tile].tmem].addr);
            }
        }
    }
    if (masks != 0 && (1u << masks) < w) w = 1u << masks;
    if (maskt != 0 && (1u << maskt) < h) h = 1u << maskt;
    if (w != width || h != height) {
        { /* GE_TRACE_TEX census: which textures the crop touches, once each */
            static int trace = -1;
            static int seen[256]; static int nseen;
            if (trace < 0) trace = getenv("GE_TRACE_TEX") != NULL;
            if (trace) {
                const int num = ge_texnum_of(rdp.loaded_texture[rdp.texture_tile[tile].tmem].addr);
                int k; for (k = 0; k < nseen; k++) if (seen[k] == num) break;
                if (k == nseen && nseen < 256) {
                    seen[nseen++] = num;
                    fprintf(stderr, "tex: MASKCROP num=%d fmt=%d siz=%d decoded=%ux%u -> %ux%u (masks=%d maskt=%d) addr=%p\n",
                            num, rdp.texture_tile[tile].fmt, rdp.texture_tile[tile].siz, width, height, w, h,
                            masks, maskt, (const void*)rdp.loaded_texture[rdp.texture_tile[tile].tmem].addr);
                }
            }
        }
        /* in-place crop: destination index never exceeds source index */
        uint8_t* dst = rgba;
        for (uint32_t y = 0; y < h; y++) {
            const uint8_t* src = rgba + (size_t)y * width * 4;
            memmove(dst, src, (size_t)w * 4);
            dst += (size_t)w * 4;
        }
    }
    ge_upload_tex(rgba, w, h);
}

/* ---- texel decoders ---------------------------------------------------------
 * One per stored format: `ntexels` texels at `addr` to RGBA8 at `dest`. The
 * driver below (import_texture_decode) does what they all share: the upload
 * buffer, the image size from the tile's line size, the masked upload. */
typedef void (*GeTexelDecoder)(const uint8_t* addr, uint8_t* dest, uint32_t ntexels, int tile);

static void ge_decode_rgba16(const uint8_t* addr, uint8_t* dest, uint32_t ntexels, int tile) {
    for (uint32_t i = 0; i < ntexels; i++, dest += 4) {
        const uint16_t col16 = ((const uint16_t *)addr)[i];
        const uint8_t a = col16 & 1;
        const uint8_t r = col16 >> 11;
        const uint8_t g = (col16 >> 6) & 0x1f;
        const uint8_t b = (col16 >> 1) & 0x1f;
        dest[0] = SCALE_5_8(r);
        dest[1] = SCALE_5_8(g);
        dest[2] = SCALE_5_8(b);
        dest[3] = a ? 255 : 0;
    }
}

static void ge_decode_rgba32(const uint8_t* addr, uint8_t* dest8, uint32_t ntexels, int tile) {
    uint32_t *dest = (uint32_t *)dest8;
    const uint32_t *src = (const uint32_t *)addr;
    for (uint32_t i = 0; i < ntexels; i++, ++dest, ++src) {
        *dest = PD_BE32(*src);
    }
}

static void ge_decode_ia4(const uint8_t* addr, uint8_t* dest, uint32_t ntexels, int tile) {
    for (uint32_t i = 0; i < ntexels; i++, dest += 4) {
        const uint8_t byte = addr[i / 2];
        const uint8_t part = (byte >> (4 - (i % 2) * 4)) & 0xf;
        const uint8_t intensity = part >> 1;
        const uint8_t alpha = part & 1;
        const uint8_t c = SCALE_3_8(intensity);
        dest[0] = c;
        dest[1] = c;
        dest[2] = c;
        dest[3] = alpha ? 255 : 0;
    }
}

static void ge_decode_ia8(const uint8_t* addr, uint8_t* dest, uint32_t ntexels, int tile) {
    for (uint32_t i = 0; i < ntexels; i++, dest += 4) {
        const uint8_t intensity = SCALE_4_8(addr[i] >> 4);
        const uint8_t alpha = SCALE_4_8(addr[i] & 0xf);
        dest[0] = intensity;
        dest[1] = intensity;
        dest[2] = intensity;
        dest[3] = alpha;
    }
}

static void ge_decode_ia16(const uint8_t* addr, uint8_t* dest, uint32_t ntexels, int tile) {
    for (uint32_t i = 0; i < ntexels; i++, dest += 4) {
        /* native u16 IA16 (see rgba16 note): high byte = intensity */
        const uint16_t ia16 = ((const uint16_t *)addr)[i];
        const uint8_t intensity = (uint8_t)(ia16 >> 8);
        const uint8_t alpha = (uint8_t)ia16;
        dest[0] = intensity;
        dest[1] = intensity;
        dest[2] = intensity;
        dest[3] = alpha;
    }
}

static void ge_decode_i4(const uint8_t* addr, uint8_t* dest, uint32_t ntexels, int tile) {
    for (uint32_t i = 0; i < ntexels; i++, dest += 4) {
        const uint8_t byte = addr[i / 2];
        const uint8_t part = (byte >> (4 - (i % 2) * 4)) & 0xf;
        const uint8_t intensity = SCALE_4_8(part);
        dest[0] = intensity;
        dest[1] = intensity;
        dest[2] = intensity;
        dest[3] = intensity;
    }
}

static void ge_decode_i8(const uint8_t* addr, uint8_t* dest, uint32_t ntexels, int tile) {
    for (uint32_t i = 0; i < ntexels; i++, dest += 4) {
        const uint8_t intensity = addr[i];
        dest[0] = intensity;
        dest[1] = intensity;
        dest[2] = intensity;
        dest[3] = intensity;
    }
}

static inline void palette_to_rgba32(const uint16_t palentry, uint8_t *rgba32_buf);
static void ge_decode_ci4(const uint8_t* addr, uint8_t* dest, uint32_t ntexels, int tile) {
    const uint32_t pal_idx = rdp.texture_tile[tile].palette; // 0-15
    const uint16_t* palette = (const uint16_t *)(rdp.palette + pal_idx * 16); // 16 pixel entries, 16 bits each
    for (uint32_t i = 0; i < ntexels; i++) {
        const uint8_t byte = addr[i / 2];
        const uint8_t idx = (byte >> (4 - (i % 2) * 4)) & 0xf;
        palette_to_rgba32(palette[idx], dest + 4 * i);
    }
}

/* What the plain importers share. `siz` is the stored texel size: it gives the
 * texel count of the load and the image's width and height in texels from the
 * tile's line size (a 32-bit line counts 16-bit units, hence the two halves). */
static void import_texture_decode(int tile, const LoadedTexture& loaded_texture, GeTexelDecoder decode, uint8_t siz,
                                  bool check_stride) {
    const uint32_t size_bytes = loaded_texture.size_bytes;
    if (check_stride) { /* a LOADTILE of part of a wider image is only handled for CI8 */
        SUPPORT_CHECK(loaded_texture.full_image_line_size_bytes == loaded_texture.line_size_bytes);
    }
    const uint32_t line = rdp.texture_tile[tile].line_size_bytes;
    uint64_t ntexels;
    uint32_t width, height;
    switch (siz) {
        case G_IM_SIZ_4b:
            ntexels = (uint64_t)size_bytes * 2;
            break;
        case G_IM_SIZ_8b:
            ntexels = size_bytes;
            break;
        case G_IM_SIZ_16b:
            ntexels = size_bytes / 2;
            break;
        default: /* G_IM_SIZ_32b */
            ntexels = (size_bytes + 3) / 4;
            break;
    }
    if (!ge_tex_upload_reserve(ntexels)) {
        return;
    }
    decode(loaded_texture.addr, tex_upload_buffer, (uint32_t)ntexels, tile);
    switch (siz) {
        case G_IM_SIZ_4b:
            width = line * 2;
            height = size_bytes / line;
            break;
        case G_IM_SIZ_8b:
            width = line;
            height = size_bytes / line;
            break;
        case G_IM_SIZ_16b:
            width = line / 2;
            height = size_bytes / line;
            break;
        default: /* G_IM_SIZ_32b */
            width = line / 2;
            height = (size_bytes / 2) / line;
            break;
    }
    ge_upload_masked(tex_upload_buffer, width, height, tile);
}

static void import_texture_rgba16(int tile, const LoadedTexture& loaded_texture) {
    const uint8_t* addr = loaded_texture.addr;
    const uint32_t size_bytes = loaded_texture.size_bytes;
    // (no stride check: full_image_line_size_bytes holds a garbage size in some places,
    // probably wherever framebuffer effects are used)

    /* GE texel convention: NATIVE u16s (settled empirically via the
     * gold-vs-purple GoldenEye logo A/B; see image.c TEX16 note). The
     * compiled-in asset words and the CPU texture pipeline both hold
     * native values on PC. */

    /* Mask-driven tiles (GE sky water): the tile declares wrap masks
     * WIDER than its line stride (masks 5 = 32 texels vs line 32 bytes =
     * 16 texels) and a degenerate SetTileSize - on hardware the sampler
     * simply computes TMEM addr = t*line + s*2, so rows of the sampled
     * space interleave through the stored image (Rare's water shimmer
     * leans on this). Rebuild the texture with that exact addressing;
     * a linear decode at line width produced the green noise. */
    const uint8_t masks = rdp.texture_tile[tile].masks;
    const uint8_t maskt = rdp.texture_tile[tile].maskt;
    const uint32_t line_bytes = rdp.texture_tile[tile].line_size_bytes;
    if (masks != 0 && maskt != 0 && line_bytes != 0 && size_bytes >= 2 &&
        (2u << masks) != line_bytes) {
        const uint32_t w = 1u << masks;
        const uint32_t h = 1u << maskt;
        { /* GE bring-up: confirm the mask-addressed path fires (water) */
            static int logged;
            if (logged < 4 && getenv("GE_DUMP_BOND") != NULL) {
                logged++;
                fprintf(stderr, "tex: rgba16 MASK import %ux%u line=%u size=%u addr=%p texels:", w, h,
                        line_bytes, size_bytes, (const void*)addr);
                for (int k = 0; k < 8; k++) {
                    const uint16_t c = ((const uint16_t *)addr)[k * 37];
                    fprintf(stderr, " %04x(r%d,g%d,b%d)", c, c >> 11, (c >> 6) & 0x1f, (c >> 1) & 0x1f);
                }
                fprintf(stderr, "\n");
            }
        }
        if (!ge_tex_upload_reserve((uint64_t)w * h)) {
            return;
        }
        uint8_t *dest = tex_upload_buffer;
        for (uint32_t t = 0; t < h; t++) {
            for (uint32_t s = 0; s < w; s++, dest += 4) {
                const uint32_t off = (t * line_bytes + s * 2) % size_bytes;
                const uint16_t col16 = *(const uint16_t *)(addr + off);
                const uint8_t a = col16 & 1;
                dest[0] = SCALE_5_8(col16 >> 11);
                dest[1] = SCALE_5_8((col16 >> 6) & 0x1f);
                dest[2] = SCALE_5_8((col16 >> 1) & 0x1f);
                dest[3] = a ? 255 : 0;
            }
        }
        ge_upload_tex(tex_upload_buffer, w, h);
        return;
    }

    import_texture_decode(tile, loaded_texture, ge_decode_rgba16, G_IM_SIZ_16b, false);
}

static inline void palette_to_rgba32(const uint16_t palentry, uint8_t *rgba32_buf) {
    if (rdp.palette_fmt == G_TT_IA16) {
        /* Native u16 IA16, as in import_texture_ia16: high byte = intensity,
         * low byte = alpha, since the inflater stores palettes natively.
         * Swapping them turns IA16-TLUT textures white. */
        const uint8_t intensity = palentry >> 8;
        const uint8_t alpha = (palentry & 0xff);
        rgba32_buf[0] = intensity;
        rgba32_buf[1] = intensity;
        rgba32_buf[2] = intensity;
        rgba32_buf[3] = alpha;
    } else {
        // assume G_TT_RGBA16
        const uint8_t a = palentry & 1;
        const uint8_t r = palentry >> 11;
        const uint8_t g = (palentry >> 6) & 0x1f;
        const uint8_t b = (palentry >> 1) & 0x1f;
        rgba32_buf[0] = SCALE_5_8(r);
        rgba32_buf[1] = SCALE_5_8(g);
        rgba32_buf[2] = SCALE_5_8(b);
        rgba32_buf[3] = a ? 255 : 0;
    }
}

/* CI8 walks the source by the full image's stride, so it also takes a
 * LOADTILE of part of a wider image. */
static void import_texture_ci8(int tile, const LoadedTexture& loaded_texture) {
    const uint8_t* addr = loaded_texture.addr;
    const uint32_t size_bytes = loaded_texture.size_bytes;
    const uint32_t full_image_line_size_bytes =
        loaded_texture.full_image_line_size_bytes;
    const uint32_t line_size_bytes = loaded_texture.line_size_bytes;

    /* the loop writes whole lines, so up to one line past size_bytes */
    if (!ge_tex_upload_reserve((uint64_t)size_bytes + line_size_bytes)) {
        return;
    }
    for (uint32_t i = 0, j = 0; i < size_bytes; j += full_image_line_size_bytes - line_size_bytes) {
        for (uint32_t k = 0; k < line_size_bytes; i++, k++, j++) {
            const uint8_t idx = addr[j];
            palette_to_rgba32(rdp.palette[idx], tex_upload_buffer + 4 * i);
        }
    }

    const uint32_t result_line_size = rdp.texture_tile[tile].line_size_bytes;

    const uint32_t width = result_line_size;
    const uint32_t height = size_bytes / result_line_size;

    { /* diagnostic (GE_TEXDUMP_ADDR=hex): write the RGBA32 upload for one
       * source address to texgl_<addr>.bin - ground truth of what a
       * texture looks like on screen. */
        static const char* want = getenv("GE_TEXDUMP_ADDR");
        if (want && want[0]) {
            char buf[32];
            snprintf(buf, sizeof(buf), "%08lx", (unsigned long)(uintptr_t)addr);
            char wantl[32];
            size_t wi;
            for (wi = 0; wi < sizeof(wantl) - 1 && want[wi]; wi++) {
                wantl[wi] = (char)tolower((unsigned char)want[wi]);
            }
            wantl[wi] = 0;
            if (strstr(buf, wantl)) {
                char name[64];
                snprintf(name, sizeof(name), "texgl_%p_%ux%u.bin", (const void*)addr, width, height);
                FILE* f = fopen(name, "wb");
                if (f) {
                    fwrite(tex_upload_buffer, 4, width * height, f);
                    fclose(f);
                    fprintf(stderr, "texgl: dumped %s (pal[0..3]=%04x %04x %04x %04x)\n",
                            name, rdp.palette[0], rdp.palette[1], rdp.palette[2], rdp.palette[3]);
                }
            }
        }
    }

    ge_upload_masked(tex_upload_buffer, width, height, tile);
}

/* diagnostic (GE_TEXLOGF=<frame>): one-frame texture event sequencer -
 * SETTIMG / LOADBLOCK / LOADTLUT / draw-bind order */
static long ge_texlogf(void) {
    static long f = -2;
    if (f == -2) {
        const char* e = getenv("GE_TEXLOGF");
        f = (e && e[0]) ? atol(e) : -1;
    }
    return f;
}
static bool ge_texlog_now(void) {
    /* g_PortFramesPumped: extern "C" at file scope */
    return ge_texlogf() >= 0 && (long)g_PortFramesPumped == ge_texlogf();
}

/* GE_TEXDUMP_ALL metadata sidechannel: import_texture stamps these, the
 * gfx backend's upload dump names files with them (diagnostic only) */
extern "C" {
const void* ge_dbg_import_addr;
int ge_dbg_import_fmt, ge_dbg_import_siz, ge_dbg_import_tile, ge_dbg_import_tmem;
unsigned ge_dbg_import_palsum;
}

/* TMEM block registry (fixes the blue Depot floor): GE draws often pair a BASE
 * texture's mip chain (LOADBLOCK at tmem 0) with a DETAIL texture's chain
 * (a second LOADBLOCK at a higher tmem) in one draw. The mip-address
 * derivation below used to resolve every mid-chain tile against the MOST
 * RECENT load (rdp.texture_to_load) and clamp negative deltas to zero, so
 * a base-mip tile pointing BELOW the detail's tmem got the detail's bytes
 * - I-format grain sampled as CI indices through whatever TLUT was
 * current (the blue floor mottle). Track which block owns which TMEM
 * range so each tile derives from ITS OWN load. */
struct GeTmemBlock {
    const uint8_t* addr;
    uint16_t tmem;
    uint16_t words;
    /* frag: the part of an earlier load that a later load did not cover. Its
     * bytes are still in TMEM so the composite path needs them, but no tile
     * resolves against it and it never counts as "another block" in the
     * crossing test; keeping it as a record avoids a memcpy per LOADBLOCK. */
    uint8_t frag;
};
#define GE_TMEM_BLOCKS 16
static GeTmemBlock ge_tmem_blocks[GE_TMEM_BLOCKS];

/* Shadow TMEM: GE's dual-texture ground draws configure a
 * render tile whose TMEM range CROSSES two LOADBLOCKs (e.g. a 16x16 CI8
 * overlay at tmem 19 reading words 19..50 while a second texture loaded
 * at tmem 32) - on hardware TMEM is one 4KB memory, so the tile
 * legitimately samples the composite. Mirror every LOADBLOCK's bytes
 * here; tiles that cross block boundaries import from the composite. */
static uint8_t ge_shadow_tmem[4096];
static uint32_t ge_composite_hash; /* nonzero only for the current composite import */

/* Mirroring every LOADBLOCK into the shadow TMEM was costly, so the copy is
 * deferred: a block is mirrored when a later load overlaps it, and live blocks
 * are mirrored on demand by ge_shadow_tmem_materialize (the shadow is only read
 * by the composite path in import_texture). */
static void ge_shadow_tmem_mirror(const GeTmemBlock& blk) {
    uint32_t off = (uint32_t)blk.tmem * 8;
    uint32_t n = (uint32_t)blk.words * 8;
    if (blk.addr && off < sizeof(ge_shadow_tmem)) {
        if (n > sizeof(ge_shadow_tmem) - off) {
            n = sizeof(ge_shadow_tmem) - off;
        }
        memcpy(ge_shadow_tmem + off, blk.addr, n);
    }
}

static void ge_shadow_tmem_materialize(void) {
    /* frags and live blocks never overlap each other (every load carves
     * what it covers out of the others), so the order does not matter */
    for (int b = 0; b < GE_TMEM_BLOCKS; b++) {
        ge_shadow_tmem_mirror(ge_tmem_blocks[b]);
    }
}

/* a free slot, making one by mirroring a frag into the shadow if needed
 * (the old eager behaviour, now only under table pressure) */
static int ge_tmem_free_slot(void) {
    for (int b = 0; b < GE_TMEM_BLOCKS; b++) {
        if (!ge_tmem_blocks[b].addr) return b;
    }
    for (int b = 0; b < GE_TMEM_BLOCKS; b++) {
        if (ge_tmem_blocks[b].frag) {
            ge_shadow_tmem_mirror(ge_tmem_blocks[b]);
            ge_tmem_blocks[b].addr = NULL;
            return b;
        }
    }
    return -1;
}

static void ge_tmem_register_block(const uint8_t* addr, uint16_t tmem, uint32_t size_bytes) {
    uint16_t words = (uint16_t)((size_bytes + 7) / 8);
    if (words == 0) words = 1;
    const uint32_t end = (uint32_t)tmem + words;
    for (int b = 0; b < GE_TMEM_BLOCKS; b++) {
        GeTmemBlock& blk = ge_tmem_blocks[b];
        if (!blk.addr || blk.tmem >= end || tmem >= (uint32_t)blk.tmem + blk.words) {
            continue;
        }
        /* overlapped by the new load: keep the uncovered remainder(s) as
         * frags - the bytes are still in TMEM (no copy) */
        const uint32_t blk_end = (uint32_t)blk.tmem + blk.words;
        GeTmemBlock after = {};
        if (blk_end > end) {
            after.addr = blk.addr + (end - blk.tmem) * 8u;
            after.tmem = (uint16_t)end;
            after.words = (uint16_t)(blk_end - end);
            after.frag = 1;
        }
        if (blk.tmem < tmem) {
            blk.words = (uint16_t)(tmem - blk.tmem); /* the part before the new load */
            blk.frag = 1;
        } else {
            blk.addr = NULL;
        }
        if (after.addr) {
            const int s = ge_tmem_free_slot();
            if (s >= 0) {
                ge_tmem_blocks[s] = after;
            } else {
                ge_shadow_tmem_mirror(after); /* table full: fall back to the copy */
            }
        }
    }
    int slot = ge_tmem_free_slot();
    if (slot < 0) slot = 0; /* lossy, as before: the table is all live blocks */
    ge_tmem_blocks[slot].addr = addr;
    ge_tmem_blocks[slot].tmem = tmem;
    ge_tmem_blocks[slot].words = words;
    ge_tmem_blocks[slot].frag = 0;
}

/* the load already on record with exactly this address / TMEM range
 * (gfx_dp_load_block's identical-reload early-out) */
static bool ge_tmem_block_is_registered(const uint8_t* addr, uint16_t tmem, uint32_t size_bytes) {
    uint16_t words = (uint16_t)((size_bytes + 7) / 8);
    if (words == 0) words = 1;
    for (int b = 0; b < GE_TMEM_BLOCKS; b++) {
        const GeTmemBlock& blk = ge_tmem_blocks[b];
        if (blk.addr == addr && !blk.frag && blk.tmem == tmem && blk.words == words) {
            return true;
        }
    }
    return false;
}

static const GeTmemBlock* ge_tmem_find_block(uint16_t tmem) {
    for (int b = 0; b < GE_TMEM_BLOCKS; b++) {
        const GeTmemBlock& blk = ge_tmem_blocks[b];
        if (blk.addr && !blk.frag && tmem >= blk.tmem && tmem < blk.tmem + blk.words) {
            return &blk;
        }
    }
    return NULL;
}

/* GE: recover the pool texture NUMBER of a loaded texture address. texLoad
 * leaves a record header in front of the pixel data (texture number as s16
 * at -8, see white-weapon-textures memory); valid for the persistent model
 * pool (portModelTexPool) and the per-stage level pool. Guarded to the
 * model-pool arena so the read is always safe; -1 otherwise. */
struct GeTexPoolView { unsigned char* start; unsigned char* end; unsigned char* leftpos; unsigned char* rightpos; }; /* mirrors struct texpool (image.h) */
struct GeTexRecView { uint16_t numbits; uint16_t pad; const unsigned char* data; uint8_t w, h, unk0a, bits0b; uint32_t bits0c; }; /* mirrors struct tex (image.h, 16 bytes) */
extern "C" struct GeTexPoolView* portModelTexPool(void);
/* GE: recover the pool texture NUMBER of a loaded texture address by walking
 * the model pool's struct tex records (rightpos..end); lod levels sit after
 * data, so take the record with the greatest data <= addr. -1 if not in
 * the model pool. Diagnostics only (GE_TRACE_TEX / GE_TRACE_TEXNUM). */
static const struct GeTexRecView* ge_texrec_of(const void* addr) {
    const unsigned char* a = (const unsigned char*)addr;
    const struct GeTexPoolView* pool = portModelTexPool();
    if (pool == NULL || a < pool->start || a >= pool->end) return NULL;
    const struct GeTexRecView* best = NULL;
    for (const struct GeTexRecView* r = (const struct GeTexRecView*)pool->rightpos; (const unsigned char*)(r + 1) <= pool->end; r++) {
        if (r->data != NULL && r->data <= a && (best == NULL || r->data > best->data)) best = r;
    }
    return best;
}
static int ge_texnum_of(const void* addr) {
    const struct GeTexRecView* best = ge_texrec_of(addr);
    return best ? (int)(best->numbits & 0xfff) : -1;
}

/* upload-failure side channel from gfx_opengl.cpp (see import_texture tail) */
extern "C" unsigned g_GfxUploadError;
extern "C" unsigned g_GfxUploadErrorCount;
extern "C" unsigned long long portProfNow(void);
extern "C" void portHitchNote(int cat, unsigned long long us);
extern "C" unsigned long long g_GfxUpDrainUs, g_GfxUpTexUs, g_GfxUpMipUs, g_GfxUpErrUs; /* gfx_opengl.cpp */
extern "C" unsigned g_GfxUpW, g_GfxUpH;

/* One texture import (decode + GL upload) took GE_SLOWUPLOADMS (default 5,
 * 0 off) or longer: say which step ate it, the texture size, and whether
 * the cache evicted a node or reused a freed GL id for it (a driver may wait
 * for the GPU before redefining an id an in-flight frame still samples).
 * Capped at 200 lines a run. */
static void ge_slow_upload_log(unsigned long long us, unsigned fmt, unsigned siz) {
    static long long thresh = -1;
    static int lines;
    if (thresh < 0) {
        const char* e = getenv("GE_SLOWUPLOADMS");
        thresh = (e != NULL && *e != '\0') ? atoll(e) * 1000 : 5000;
    }
    if (thresh <= 0 || (long long)us < thresh || lines >= 200) {
        return;
    }
    lines++;
    if (g_GfxUpW == 0) {
        fprintf(stdout, "ge: slow upload: %llu.%llu ms, no GL upload (decode only) fmt %u siz %u%s%s\n",
                us / 1000, (us / 100) % 10, fmt, siz,
                ge_up_evicted ? " | evicted a node" : "", ge_up_recycled ? " | reused a freed id" : "");
        return;
    }
    const unsigned long long gl = g_GfxUpDrainUs + g_GfxUpTexUs + g_GfxUpMipUs + g_GfxUpErrUs;
    const unsigned long long dec = us > gl ? us - gl : 0;
    fprintf(stdout,
            "ge: slow upload: %llu.%llu ms %ux%u fmt %u siz %u | decode %llu.%llu drain-geterror %llu.%llu teximage %llu.%llu mips %llu.%llu geterror %llu.%llu | cache %u/%u%s%s\n",
            us / 1000, (us / 100) % 10, g_GfxUpW, g_GfxUpH, fmt, siz,
            dec / 1000, (dec / 100) % 10, g_GfxUpDrainUs / 1000, (g_GfxUpDrainUs / 100) % 10,
            g_GfxUpTexUs / 1000, (g_GfxUpTexUs / 100) % 10, g_GfxUpMipUs / 1000, (g_GfxUpMipUs / 100) % 10,
            g_GfxUpErrUs / 1000, (g_GfxUpErrUs / 100) % 10,
            (unsigned)gfx_texture_cache.map.size(), (unsigned)TEXTURE_CACHE_MAX_SIZE,
            ge_up_evicted ? " | evicted a node" : "", ge_up_recycled ? " | reused a freed id" : "");
}

/* Texture churn (GE_TEXCHURN=0 turns it off): murkantor's Dam filled all
 * 1024 cache entries within seconds and a tester's Surface 2 uploaded 17-170
 * textures a frame in bursts, though a stage has a few hundred textures.
 * Every import (cache miss) is sorted by what the cache last held for the
 * same address since the last stage load:
 *   new      - the address was never imported
 *   again    - the same key was imported before, so it was evicted
 *   variant  - same address, different key; the fields that differ are counted
 * One 'ge: texchurn:' line per 10 s with imports, with the three busiest
 * addresses. Render thread only. */
static std::unordered_map<const uint8_t*, TextureCacheKey> ge_churn_last;
static std::unordered_map<const uint8_t*, unsigned> ge_churn_addr;
static unsigned ge_churn_new, ge_churn_again, ge_churn_variant, ge_churn_evict;
static unsigned ge_churn_field[8]; /* palette addr, palette index, fmt/siz, line, size, palette sum/composite, masks, - */
static unsigned long long ge_churn_next_us;

static void ge_texchurn_note(const TextureCacheKey& key, bool evicted) {
    static int on = -1;
    if (on < 0) {
        const char* e = getenv("GE_TEXCHURN");
        on = (e == NULL || atoi(e) != 0);
    }
    if (!on) {
        return;
    }
    if (ge_churn_reset) {
        ge_churn_reset = false;
        ge_churn_last.clear();
    }
    if (evicted) {
        ge_churn_evict++;
    }
    ge_churn_addr[key.texture_addr]++;
    auto it = ge_churn_last.find(key.texture_addr);
    if (it == ge_churn_last.end()) {
        ge_churn_new++;
        ge_churn_last.emplace(key.texture_addr, key);
        return;
    }
    const TextureCacheKey& o = it->second;
    if (o == key) {
        ge_churn_again++;
        return;
    }
    ge_churn_variant++;
    if (o.palette_addrs[0] != key.palette_addrs[0] || o.palette_addrs[1] != key.palette_addrs[1]) ge_churn_field[0]++;
    if (o.palette_index != key.palette_index) ge_churn_field[1]++;
    if (o.fmt != key.fmt || o.siz != key.siz) ge_churn_field[2]++;
    if (o.line_size_bytes != key.line_size_bytes) ge_churn_field[3]++;
    if (o.size_bytes != key.size_bytes) ge_churn_field[4]++;
    if (o.palette_sum != key.palette_sum) ge_churn_field[5]++;
    if (o.masks != key.masks || o.maskt != key.maskt) ge_churn_field[6]++;
    it->second = key;
}

/* gfx_run, once a frame: print and reset the 10 s window */
static void ge_texchurn_report(void) {
    const unsigned long long now = portProfNow();
    if (now < ge_churn_next_us) {
        return;
    }
    ge_churn_next_us = now + 10000000;
    const unsigned total = ge_churn_new + ge_churn_again + ge_churn_variant;
    if (total == 0) {
        return;
    }
    std::pair<unsigned, const uint8_t*> top[3] = {};
    for (const auto& a : ge_churn_addr) {
        for (int k = 0; k < 3; k++) {
            if (a.second > top[k].first) {
                for (int m = 2; m > k; m--) top[m] = top[m - 1];
                top[k] = std::make_pair(a.second, a.first);
                break;
            }
        }
    }
    printf("ge: texchurn: %u imports in 10 s (new %u, again after eviction %u, variant %u) evictions %u cache %u/%u"
           " | variant fields: paladdr %u palidx %u fmt %u line %u size %u palsum %u masks %u"
           " | top %p x%u, %p x%u, %p x%u\n",
           total, ge_churn_new, ge_churn_again, ge_churn_variant, ge_churn_evict,
           (unsigned)gfx_texture_cache.map.size(), (unsigned)TEXTURE_CACHE_MAX_SIZE,
           ge_churn_field[0], ge_churn_field[1], ge_churn_field[2], ge_churn_field[3], ge_churn_field[4],
           ge_churn_field[5], ge_churn_field[6],
           (const void*)top[0].second, top[0].first, (const void*)top[1].second, top[1].first,
           (const void*)top[2].second, top[2].first);
    ge_churn_new = ge_churn_again = ge_churn_variant = ge_churn_evict = 0;
    memset(ge_churn_field, 0, sizeof(ge_churn_field));
    ge_churn_addr.clear();
}

/* [G_IM_FMT_*][G_IM_SIZ_*]: RGBA, YUV, CI, IA, I by 4, 8, 16, 32 bits. RGBA16 and
 * CI8 have importers of their own (import_texture's dispatch). */
static const GeTexelDecoder ge_texel_decoders[5][4] = {
    /* RGBA */ { NULL, NULL, ge_decode_rgba16, ge_decode_rgba32 },
    /* YUV  */ { NULL, NULL, NULL, NULL },
    /* CI   */ { ge_decode_ci4, NULL, NULL, NULL },
    /* IA   */ { ge_decode_ia4, ge_decode_ia8, ge_decode_ia16, NULL },
    /* I    */ { ge_decode_i4, ge_decode_i8, NULL, NULL },
};
static const char* const ge_texel_fmt_names[5] = { "RGBA", NULL, "CI", "IA", "I" };

static void import_texture(int i, int tile) {
    LoadedTexture& loaded_texture = rdp.loaded_texture[rdp.texture_tile[tile].tmem];
    const uint8_t fmt = rdp.texture_tile[tile].fmt;
    const uint8_t siz = rdp.texture_tile[tile].siz;
    ge_dbg_import_addr = loaded_texture.addr;
    ge_dbg_import_fmt = fmt;
    ge_dbg_import_siz = siz;
    ge_dbg_import_tile = tile;
    ge_dbg_import_tmem = rdp.texture_tile[tile].tmem;
    ge_dbg_import_palsum = rdp.palette_sum;
    const uint8_t palette_index = rdp.texture_tile[tile].palette;

    if ((rdp.tex_lod && tile >= rdp.first_tile_index + rdp.tex_detail) || !loaded_texture.addr) {
        // set up this mip level; also acts as a catch-all for when .addr is NULL because my texture loader sucks
        /* GE rooms load a whole mip chain with one LOADBLOCK and each tile
         * points into it by its tmem field. Address each level at its real
         * TMEM offset, or every level shares tile 0's cache entry. */
        const GeTmemBlock* blk = ge_tmem_find_block(rdp.texture_tile[tile].tmem);
        if (blk != NULL) {
            /* resolve against the block that actually LOADED this TMEM
             * range - not necessarily the most recent load (base+detail
             * dual-texture draws) */
            loaded_texture.addr = blk->addr + (uint32_t)(rdp.texture_tile[tile].tmem - blk->tmem) * 8;
        } else {
            uint16_t tmem_delta = (rdp.tex_lod && rdp.texture_tile[tile].tmem > rdp.texture_to_load.tmem)
                                      ? (uint16_t)(rdp.texture_tile[tile].tmem - rdp.texture_to_load.tmem)
                                      : 0;
            loaded_texture.addr = rdp.texture_to_load.addr + (uint32_t)tmem_delta * 8;
        }
        loaded_texture.line_size_bytes = rdp.texture_tile[tile].line_size_bytes;
        loaded_texture.full_image_line_size_bytes = rdp.texture_tile[tile].line_size_bytes;
        loaded_texture.full_size_bytes = loaded_texture.full_image_line_size_bytes * rdp.texture_tile[tile].height;
        loaded_texture.size_bytes = loaded_texture.line_size_bytes * rdp.texture_tile[tile].height;
        if (siz == G_IM_SIZ_32b) {
            // HACK: fixup 32-bit LODed texture height
            loaded_texture.size_bytes <<= 1;
            loaded_texture.full_size_bytes <<= 1;
        }
        loaded_texture.orig_size_bytes = loaded_texture.size_bytes;

        if (blk != NULL) {
            /* hardware-composite tile (see ge_shadow_tmem): the tile's
             * TMEM range crosses INTO ANOTHER LOADED BLOCK, so its lower
             * rows come from that other texture - read the shadow TMEM
             * composite exactly like the RDP would. (Merely overrunning
             * the owning block's own tail - mip-chain TMEM padding - is
             * NOT composite; the round-1 derivation handles that.) */
            uint32_t tile_words = (loaded_texture.size_bytes + 7) / 8;
            bool crosses_other = false;
            for (int cb = 0; cb < GE_TMEM_BLOCKS; cb++) {
                const GeTmemBlock& other = ge_tmem_blocks[cb];
                if (other.addr && !other.frag && &other != blk &&
                    (uint32_t)rdp.texture_tile[tile].tmem < (uint32_t)other.tmem + other.words &&
                    (uint32_t)other.tmem < (uint32_t)rdp.texture_tile[tile].tmem + tile_words) {
                    crosses_other = true;
                    break;
                }
            }
            if (crosses_other) {
                static uint8_t composite[4096];
                uint32_t off = (uint32_t)rdp.texture_tile[tile].tmem * 8;
                uint32_t n = loaded_texture.size_bytes;
                if (off < sizeof(ge_shadow_tmem)) {
                    if (n > sizeof(ge_shadow_tmem) - off) {
                        n = sizeof(ge_shadow_tmem) - off;
                    }
                    ge_shadow_tmem_materialize();
                    memcpy(composite, ge_shadow_tmem + off, n);
                    { /* GE_COMPSWIZ: A/B the TMEM word-swizzle phase for
                       * composite tiles. 1 = swap 32-bit halves on ODD
                       * TILE LINES (raw RDP read swizzle); 2 = swap the
                       * word at odd ABSOLUTE TMEM word index (odd-start
                       * phase correction). */
                        static int mode = -1;
                        if (mode < 0) {
                            const char* e = getenv("GE_COMPSWIZ");
                            mode = (e && e[0]) ? atoi(e) : 0;
                        }
                        uint32_t lb = rdp.texture_tile[tile].line_size_bytes;
                        if (mode && lb >= 8) {
                            for (uint32_t wi = 0; wi * 8 + 8 <= n; wi++) {
                                uint32_t swap;
                                if (mode == 1) {
                                    swap = ((wi * 8) / lb) & 1;      /* tile line parity */
                                } else {
                                    swap = (off / 8 + wi) & 1;       /* absolute word parity */
                                }
                                if (swap) {
                                    uint32_t a, b2;
                                    memcpy(&a, composite + wi * 8, 4);
                                    memcpy(&b2, composite + wi * 8 + 4, 4);
                                    memcpy(composite + wi * 8, &b2, 4);
                                    memcpy(composite + wi * 8 + 4, &a, 4);
                                }
                            }
                        }
                    }
                    loaded_texture.addr = composite;
                    /* content-hash the composite so the address-keyed
                     * cache cannot alias two different composites */
                    uint32_t chash = 2166136261u;
                    for (uint32_t cb = 0; cb < n; cb++) {
                        chash = (chash ^ composite[cb]) * 16777619u;
                    }
                    ge_composite_hash = chash;
                }
            }
        }
    }

    const uint8_t* orig_addr = loaded_texture.addr;
    SUPPORT_CHECK(orig_addr);

    // GE bring-up: every import_* helper computes height as
    // size_bytes / line_size_bytes; a degenerate tile (line 0, seen on the
    // frontend's i8 images) is a hard SIGFPE. Skip the import - the draw
    // uses whatever texture is bound, which is no worse than the pending
    // texture wave's output.
    if (rdp.texture_tile[tile].line_size_bytes == 0 || loaded_texture.size_bytes == 0) {
        static bool warned;
        if (!warned) {
            warned = true;
            fprintf(stderr, "gfx: skipping degenerate texture import (tile %d, fmt %d siz %d line 0)\n",
                    tile, fmt, siz);
        }
        return;
    }

    TextureCacheKey key;
    const uint32_t key_line = loaded_texture.line_size_bytes;
    const uint32_t key_size = loaded_texture.size_bytes;
    if (fmt == G_IM_FMT_CI) {
        /* the TLUT decode FORMAT is part of the identity too (seen on
         * the Depot ground overlay): the same palette bytes decode as greys
         * under G_TT_IA16 but as saturated blues under G_TT_RGBA16 - an
         * entry imported under the wrong draw's mode must not be reused */
        /* Key on only the palette entries the decode reads (all 256 for CI8,
         * block palette_index for CI4), so reloading an unrelated block does
         * not force a re-import. GE_PALKEYOLD=1 keys on the whole palette. */
        static int oldkey = -1;
        if (oldkey < 0) {
            const char* e = getenv("GE_PALKEYOLD");
            oldkey = (e != NULL && atoi(e) != 0);
        }
        if (oldkey) {
            key = { orig_addr, { rdp.palette_addrs[0], rdp.palette_addrs[1] }, fmt, siz, palette_index,
                    key_line, key_size, rdp.palette_sum ^ ge_composite_hash ^ (rdp.palette_fmt * 0x9E3779B1u) };
        } else {
            /* CI8: GE loads partial TLUTs (19-239 entries seen on Dam) and
             * the tail keeps whatever the last other load left, so only the
             * entries the last TMEM-256 load wrote are hashed (indices past
             * them read stale TMEM on the N64 too) */
            if (siz != G_IM_SIZ_4b && !rdp.palette_ci8_hash_ok) {
                uint32_t n = rdp.palette_count256 != 0 ? rdp.palette_count256 : 256u;
                uint32_t h = 2166136261u ^ n;
                for (uint32_t k = 0; k < n; k++) {
                    h = (h ^ rdp.palette[k]) * 16777619u;
                }
                rdp.palette_ci8_hash = h;
                rdp.palette_ci8_hash_ok = true;
            }
            const uint32_t pal = (siz == G_IM_SIZ_4b) ? rdp.palette_block_hash[palette_index & 15u] : rdp.palette_ci8_hash;
            key = { orig_addr, {}, fmt, siz, palette_index,
                    key_line, key_size, pal ^ ge_composite_hash ^ (rdp.palette_fmt * 0x9E3779B1u) };
        }
    } else {
        key = { orig_addr, {}, fmt, siz, palette_index, key_line, key_size, ge_composite_hash };
    }
    ge_composite_hash = 0;
    /* the player's own font (port_fonts.c): the same cart pixels, another picture */
    const uint32_t font_glyph = (fmt == G_IM_FMT_I && siz == G_IM_SIZ_8b) ? s_GeFontGlyph : 0u;
    if (font_glyph != 0) {
        key.palette_sum = 0x47000000u | font_glyph;
    }
    key.masks = rdp.texture_tile[tile].masks;
    key.maskt = rdp.texture_tile[tile].maskt;

    { /* GE_TEXDBG=1: report address collisions between
       * DIFFERENT geometries - the class that used to silently return
       * another texture's GL image (Control mainframe corruption). With
       * geometry in the key these are now correct separate entries; the
       * log proves the mechanism fired in a given session. */
        static int texdbg = -1;
        portEnvSet("GE_TEXDBG", &texdbg);
        if (texdbg) {
            for (const auto& e : gfx_texture_cache.map) {
                if (e.first.texture_addr == orig_addr &&
                    (e.first.line_size_bytes != key_line || e.first.size_bytes != key_size)) {
                    fprintf(stderr, "gfx: texture addr %p reused: cached line %u size %u -> new line %u size %u (fmt %d siz %d)\n",
                            (const void *)orig_addr, e.first.line_size_bytes, e.first.size_bytes,
                            key_line, key_size, fmt, siz);
                    break;
                }
            }
        }
    }

    { /* GE_NOTEXCACHE=1 (diagnostic): evict this key before the lookup so
       * every bind re-decodes from current memory, which tells cache staleness
       * apart from import bugs. It re-uploads every texture every frame. */
        static int nocache = -1;
        portEnvSet("GE_NOTEXCACHE", &nocache);
        if (nocache) {
            TextureCacheMap::iterator ev = gfx_texture_cache.map.find(key);
            if (ev != gfx_texture_cache.map.end()) {
                for (int t = 0; t < 2; ++t) {
                    if (rendering_state.textures[t] == &*ev) {
                        rendering_state.textures[t] = nullptr;
                        ge_state_serial++;
                    }
                }
                gfx_texture_cache.free_texture_ids.push_back(ev->second.texture_id);
                gfx_texture_cache.lru.erase(ev->second.lru_location);
                ge_texcache_gen++;
                gfx_texture_cache.map.erase(ev);
            }
        }
    }

    if (rendering_state.textures[i] != nullptr && rendering_state.textures[i]->first == key) {
        /* ALREADY BOUND (Xbox twenty-fifth build): a re-statement of the
         * texture the slot holds - no batch split, no lookup, no LRU
         * splice. Before this the flag alone ended the draw: 520 draws for
         * 3,700 triangles. */
        return;
    }
    gfx_flush(); /* the batch so far was drawn with the previous binding */
    if (gfx_texture_cache_lookup(i, key)) {
        return;
    }
    ge_import_slot = i; /* ge_upload_tex: the node whose alpha class this import decides */
    ge_texchurn_note(key, ge_up_evicted);
    struct GeHitchUpload { /* hitchlog.c: a real decode + upload, every exit below */
        const unsigned long long t0 = portProfNow();
        unsigned fmt, siz;
        GeHitchUpload(unsigned f, unsigned z) : fmt(f), siz(z) { g_GfxUpW = 0; }
        ~GeHitchUpload() {
            const unsigned long long us = portProfNow() - t0;
            portHitchNote(4 /* uploads */, us);
            ge_slow_upload_log(us, fmt, siz);
        }
    } ge_hitch_upload(fmt, siz);

    { /* GE bring-up (GE_TRACE_TEX=1): one line per unique texture import -
       * names what each surface actually samples (the flat-world hunt). */
        static int trace = -1;
        portEnvSet("GE_TRACE_TEX", &trace);
        if (trace) {
            fprintf(stderr,
                    "tex: import slot=%d tile=%d fmt=%d siz=%d tmem=%d line=%u size=%u addr=%p num=%d rec=%dx%d lods=%d rfmt=%d rdepth=%d lut=%d off=%d lod=%d ldtmem=%d ldaddr=%p first=%d det=%d h=%d\n",
                    i, tile, fmt, siz, rdp.texture_tile[tile].tmem,
                    rdp.texture_tile[tile].line_size_bytes, loaded_texture.size_bytes,
                    (const void*)loaded_texture.addr, ge_texnum_of(loaded_texture.addr),
                    ge_texrec_of(loaded_texture.addr) ? ge_texrec_of(loaded_texture.addr)->w : -1,
                    ge_texrec_of(loaded_texture.addr) ? ge_texrec_of(loaded_texture.addr)->h : -1,
                    ge_texrec_of(loaded_texture.addr) ? (ge_texrec_of(loaded_texture.addr)->bits0b & 7) : -1,
                    ge_texrec_of(loaded_texture.addr) ? ((ge_texrec_of(loaded_texture.addr)->bits0b >> 3) & 7) : -1,
                    ge_texrec_of(loaded_texture.addr) ? ((ge_texrec_of(loaded_texture.addr)->bits0b >> 6) & 3) : -1,
                    ge_texrec_of(loaded_texture.addr) ? (int)(ge_texrec_of(loaded_texture.addr)->bits0c & 3) : -1,
                    ge_texrec_of(loaded_texture.addr) ? (int)((const unsigned char*)loaded_texture.addr - ge_texrec_of(loaded_texture.addr)->data) : -1,
                    rdp.tex_lod ? 1 : 0,
                    rdp.texture_to_load.tmem, (const void*)rdp.texture_to_load.addr,
                    rdp.first_tile_index, rdp.tex_detail ? 1 : 0,
                    rdp.texture_tile[tile].height);
        }
    }


    if (font_glyph != 0) {
        int cw = 0, ch = 0;
        const unsigned char* a8 = portFontGlyph((int) (font_glyph >> 8), (int) (font_glyph & 0xFFu), &cw, &ch);
        const uint32_t w = (uint32_t) (cw + 2 * PORT_FONT_PAD) * PORT_FONT_SCALE;
        const uint32_t h = (uint32_t) (ch + 2 * PORT_FONT_PAD) * PORT_FONT_SCALE;
        if (a8 != NULL && ge_tex_upload_reserve((uint64_t) w * h)) {
            /* an I8 texel is its intensity in all four channels, as ge_decode_i8 writes it */
            for (uint32_t n = 0; n < w * h; n++) {
                memset(tex_upload_buffer + (size_t) n * 4, a8[n], 4);
            }
            ge_upload_note_alpha(tex_upload_buffer, w, h);
            gfx_rapi->upload_texture(tex_upload_buffer, w, h);
        }
        return;
    }

    if (fmt == G_IM_FMT_RGBA && siz == G_IM_SIZ_16b && rdp.palette_fmt != 0) {
        /* GE water: an RGBA16 tile with the TLUT still enabled; the RDP
         * applies the TLUT to every fetch, using the texel's upper byte as
         * the palette index. TMEM addressing matches import_texture_rgba16. */
        const uint8_t* addr2 = loaded_texture.addr;
        const uint32_t size2 = loaded_texture.size_bytes;
        const uint32_t line2 = rdp.texture_tile[tile].line_size_bytes;
        uint32_t w = line2 / 2;
        uint32_t h = (line2 != 0) ? size2 / line2 : 0;
        if (rdp.texture_tile[tile].masks != 0 && rdp.texture_tile[tile].maskt != 0 &&
            (2u << rdp.texture_tile[tile].masks) != line2) {
            w = 1u << rdp.texture_tile[tile].masks;
            h = 1u << rdp.texture_tile[tile].maskt;
        }
        if (w != 0 && h != 0 && size2 >= 2 && ge_tex_upload_reserve((uint64_t)w * h)) {
            uint8_t *dest = tex_upload_buffer;
            for (uint32_t t = 0; t < h; t++) {
                for (uint32_t s = 0; s < w; s++, dest += 4) {
                    const uint32_t off = (t * line2 + s * 2) % size2;
                    palette_to_rgba32(rdp.palette[addr2[off]], dest);
                }
            }
            ge_upload_tex(tex_upload_buffer, w, h);
        }
        return;
    }

    {
        /* HARDWARE RULE: a CI tile with the TLUT disabled samples its index
         * bytes as I4/I8 intensity. GE reuses some ground textures this way,
         * so they must not be palette-decoded. */
        const bool ci_as_i = fmt == G_IM_FMT_CI && rdp.palette_fmt == G_TT_NONE;
        const GeTexelDecoder decode = (fmt < 5 && siz < 4) ? ge_texel_decoders[ci_as_i ? G_IM_FMT_I : fmt][siz] : NULL;
        if (fmt == G_IM_FMT_RGBA && siz == G_IM_SIZ_16b) {
            import_texture_rgba16(tile, loaded_texture); /* its mask-addressed case first */
        } else if (fmt == G_IM_FMT_CI && siz == G_IM_SIZ_8b && !ci_as_i) {
            import_texture_ci8(tile, loaded_texture);
        } else if (decode != NULL) {
            import_texture_decode(tile, loaded_texture, decode, siz, true);
        } else if (fmt < 5 && ge_texel_fmt_names[fmt] != NULL) {
            sysFatalError("Bad size for %s texture in tile %d: %02x", ge_texel_fmt_names[fmt], tile, siz);
        } else {
            sysFatalError("Bad texture format in tile %d: %02x %02x", tile, fmt, siz);
        }
    }

    { /* GE hardening: if the backend flags a failed upload (such as
       * GL_OUT_OF_MEMORY), evict the entry gfx_texture_cache_lookup just made
       * so the next draw re-imports it. The failure is logged, rate-limited. */
        if (g_GfxUploadError != 0) {
            static unsigned logged;
            if (logged < 8 || (g_GfxUploadErrorCount % 256) == 0) {
                logged++;
                fprintf(stderr,
                        "gfx: texture upload FAILED (GL 0x%04x, #%u) fmt=%d siz=%d tile=%d addr=%p - evicting, will retry;"
                        " GPU memory pressure? (another 3D app running?)\n",
                        g_GfxUploadError, g_GfxUploadErrorCount, fmt, siz, tile, loaded_texture.addr);
                fflush(stderr);
            }
            g_GfxUploadError = 0;
            TextureCacheNode* node = rendering_state.textures[i];
            if (node != NULL) {
                gfx_texture_cache.free_texture_ids.push_back(node->second.texture_id);
                gfx_texture_cache.lru.erase(node->second.lru_location);
                ge_texcache_gen++;
                gfx_texture_cache.map.erase(node->first);
                rendering_state.textures[i] = nullptr;
                ge_state_serial++;
                rdp.textures_changed[i] = true;
            }
        }
    }
}
