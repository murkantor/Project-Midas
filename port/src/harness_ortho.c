/**
 * harness_ortho.c - GE_ORTHO: top-down ORTHOGRAPHIC captures of a map, one
 * height slice at a time (backdrops for the match heatmaps; Murk 2026-11-19).
 *
 *   GE_ORTHO=cx,cz,halfwidth,ytop,ybot[;cx,cz,halfwidth,ytop,ybot...]   (world units)
 *
 * The player's camera is replaced by one at (cx, ytop, cz) looking straight
 * down (bondview2.c bondviewUpdateCameraMatrices), and the projection by an
 * orthographic box (fr.c): halfwidth either side of cx across the image, the
 * window's aspect deciding the extent in z, and only what lies between ytop
 * and ybot drawn - the slice, so an upper floor does not hide a lower one.
 * Screen right is +x, the image's top is -z. The HUD, gun and watch are
 * skipped (lv.c). Pair it with GE_ALLROOMS=1 (portal culling from up here
 * would hide nearly every room) and GE_NOFOG=1.
 *
 * ONE entry: the camera stays there; take the picture with GE_SHOT. SEVERAL
 * (a tiled map, a height scan): from frame GE_ORTHOSTART (default 300) each
 * entry is held GE_ORTHOSTEP frames (default 12), and is shot once it has
 * settled (ge_shot_force): the n-th shot_NNNNN.bmp is entry n. Every shot
 * logs its mapping:
 *
 *   ge: ortho: shot <n> x <x0>..<x1> z <z0>..<z1> y <ytop>..<ybot> window <W>x<H>
 *
 * A pixel (px, py) of a W x H shot is x = x0 + (x1 - x0) * (px + 0.5) / W,
 * z = z0 + (z1 - z0) * (py + 0.5) / H. With a square W-pixel window and
 * halfwidth W / 2 a world unit is one pixel, and tiles W units apart meet
 * exactly (no perspective: no seams), so a map stitches pixel-perfect.
 * The last entry done, "ge: ortho: done" is logged (end the run with GE_FRAMES).
 */
#include <ultra64.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "bondtypes.h"

struct OrthoShot { f32 cx, cz, hw, ytop, ybot; };
static void portOrthoStanDump(void);

static s32 s_Init;
static s32 s_Count;               /* entries; 0 = off */
static struct OrthoShot *s_Shots;
static s32 s_Cur;                 /* the entry in force */
static s32 s_Start = 300;         /* GE_ORTHOSTART */
static s32 s_Step = 12;           /* GE_ORTHOSTEP */
static s32 s_Frame;               /* projections built (one a frame) */

extern int ge_shot_force __attribute__((weak));   /* gfx_sdl3.cpp: shoot the next frame (absent headless) */
extern void gfx_get_dimensions(u32 *width, u32 *height, s32 *posx, s32 *posy) __attribute__((weak));   /* gfx_pc.cpp */

static void portOrthoInit(void)
{
    const char *e;
    const char *p;
    s32 n = 1;

    if (s_Init)
    {
        return;
    }
    s_Init = 1;
    e = getenv("GE_ORTHO");
    if (e == NULL || e[0] == '\0')
    {
        return;
    }
    for (p = e; *p; p++)
    {
        n += (*p == ';');
    }
    s_Shots = (struct OrthoShot *) calloc((size_t) n, sizeof(*s_Shots));
    for (p = e; p != NULL && *p && s_Shots != NULL; )
    {
        struct OrthoShot o;

        if (sscanf(p, "%f,%f,%f,%f,%f", &o.cx, &o.cz, &o.hw, &o.ytop, &o.ybot) == 5 && o.hw > 0.0f && o.ytop > o.ybot)
        {
            s_Shots[s_Count++] = o;
        }
        else
        {
            printf("ge: ortho: bad entry \"%.40s\" - want cx,cz,halfwidth,ytop,ybot, halfwidth > 0, ytop > ybot\n", p);
        }
        p = strchr(p, ';');
        p = (p != NULL) ? p + 1 : NULL;
    }
    if ((e = getenv("GE_ORTHOSTART")) != NULL && atoi(e) > 0)
    {
        s_Start = atoi(e);
    }
    if ((e = getenv("GE_ORTHOSTEP")) != NULL && atoi(e) >= 4)
    {
        s_Step = atoi(e);
    }
    printf("ge: ortho: %d entr%s%s\n", (int) s_Count, (s_Count == 1) ? "y" : "ies",
           (s_Count > 1) ? " - one shot each" : " - shoot it with GE_SHOT");
}

/** 1 = GE_ORTHO is in force */
s32 portOrthoActive(void)
{
    portOrthoInit();
    return s_Count > 0;
}

/** The camera: above the slice, looking straight down, screen up = -z. */
/* THE EYE'S HEIGHT: the slice's top, but never more than 16000 above the
 * player - the view matrix goes to the RSP as s15.16 fixed point, so the eye's
 * offset from the player's model position must stay under 32768 (a tall
 * height scan put it at 40000 and Dam's capture window filled with garbage).
 * Above that the slice's top is reached by a near plane behind the eye. */
extern coord3d *bondviewGetCurrentPlayersPosition(void);   /* bondview2.c */

static f32 portOrthoEyeY(const struct OrthoShot *o)
{
    const coord3d *pp = bondviewGetCurrentPlayersPosition();
    f32 y = o->ytop;

    if (pp != NULL && y - pp->y > 16000.0f)
    {
        y = pp->y + 16000.0f;
    }
    return y;
}

/** The current shot's square on the ground: centre and half width (bg.c's
 *  prop cull reads it). */
void portOrthoTile(f32 *cx, f32 *cz, f32 *hw)
{
    const struct OrthoShot *o = &s_Shots[s_Cur];

    *cx = o->cx;
    *cz = o->cz;
    *hw = o->hw;
}

void portOrthoCamera(coord3d *pos, coord3d *look, coord3d *up)
{
    const struct OrthoShot *o = &s_Shots[s_Cur];

    pos->x = o->cx;
    pos->y = portOrthoEyeY(o);
    pos->z = o->cz;
    look->x = 0.0f;
    look->y = -1.0f;
    look->z = 0.0f;
    up->x = 0.0f;
    up->y = 0.0f;
    up->z = -1.0f;
}

/** The projection: the orthographic box, in the camera's scaled units. The
 *  box takes the WINDOW's pixel aspect, not the game's (a 4:3 view stretched
 *  over a 16:9 window would squash the map); so no 4:3 pillars (Widescreen
 *  Wide or Stretch) - the 3D must fill the window. Called once a frame: it
 *  also steps a list of entries and shoots each. */
void portOrthoProjection(f32 mf[4][4], f32 aspect, f32 scale)
{
    static s32 logged = -1;
    static s32 done;
    const struct OrthoShot *o;
    u32 w = 0, h = 0;
    s32 px, py;
    f32 hh;

    extern s32 get_cur_playernum(void);
    const s32 first = (get_cur_playernum() == 0);   /* one step a FRAME: the MP harness runs 2 passes (only p1's is shown, lv.c) */

    if (s_Count > 1 && !done && first)
    {   /* step the list: entry k from s_Start + k * s_Step, shot 2 frames before its end */
        const s32 t = s_Frame - s_Start;
        const s32 k = (t < 0) ? 0 : t / s_Step;

        if (k >= s_Count)
        {
            done = 1;
            printf("ge: ortho: done, %d shots\n", (int) s_Count);
        }
        else
        {
            s_Cur = k;
            if (t >= 0 && t % s_Step == s_Step - 3 && &ge_shot_force != NULL)
            {
                ge_shot_force = 1;
                logged = -1;   /* log this entry's mapping with its shot */
            }
        }
    }
    if (first)
    {
        s_Frame++;
        portOrthoStanDump();   /* GE_STANDUMP, once the stage's stan has settled (defined below) */
    }
    o = &s_Shots[s_Cur];
    if (gfx_get_dimensions != NULL)
    {
        gfx_get_dimensions(&w, &h, &px, &py);
        if (w > 0 && h > 0)
        {
            aspect = (f32) w / (f32) h;
        }
    }
    hh = o->hw / ((aspect > 0.01f) ? aspect : 1.0f);
    /* plain world units: the rooms are drawn in world units about the player's
     * model position (bgroomtrans.c), whatever the level's visibility scale
     * (D_800364CC, passed as scale - it only multiplies the eye's offset, which
     * bondview2.c pre-divides) */
    (void) scale;
    {   /* PRECISION: the matrix goes to the RSP as s15.16 fixed point (guMtxF2L);
         * a wide box's 1/halfwidth (1/20000 = 3.28/65536 -> 3) drew the map 8%
         * small, so the footprint frames came up short (Egypt, Caverns, Statue
         * clipped). guOrthoF's scale multiplies every entry, w too - it divides
         * out - so it keeps the entries large: exact at any width or depth. */
        f32 k = 1.0f;

        if (o->hw / 1024.0f > k) k = o->hw / 1024.0f;
        if ((o->ytop - o->ybot) / 2048.0f > k) k = (o->ytop - o->ybot) / 2048.0f;
        {   /* near / far from the eye (portOrthoEyeY): the slice's top and bottom */
            const f32 eye = portOrthoEyeY(o);

            guOrthoF(mf, -o->hw, o->hw, -hh, hh, eye - o->ytop, eye - o->ybot, k);
        }
    }
    if (logged != s_Cur && (s_Count == 1 || (&ge_shot_force != NULL && ge_shot_force)))
    {
        logged = s_Cur;
        printf("ge: ortho: shot %d x %.1f..%.1f z %.1f..%.1f y %.1f..%.1f window %ux%u (pass of p%d, frame %d)\n", (int) s_Cur,
               (double) (o->cx - o->hw), (double) (o->cx + o->hw), (double) (o->cz - hh), (double) (o->cz + hh),
               (double) o->ytop, (double) o->ybot, (unsigned) w, (unsigned) h, (int) get_cur_playernum() + 1, (int) s_Frame);
    }
}

/* WALLS (GE_ORTHOWALLS=<width>, Murk 2026-11-19): a wall is edge-on from
 * straight above, so it is invisible. With the toggle the renderer folds each
 * vertical triangle down onto the floor (gfx_tri.inl gfx_sp_tri1): every
 * vertex slides along the wall's facing direction by width x its height above
 * the slice's bottom / the slice's height, so the slice's whole wall becomes a
 * band `width` units wide inside the room, its own texture rotated with it.
 * A negative width folds to the other side (the winding decides "facing"). */
static f32 s_WallW;
static s32 s_WallInit;

/** For the renderer: 1 + the box's half extents, the slice height and the
 *  fold width (world units) while GE_ORTHO and GE_ORTHOWALLS are both set. */
s32 portOrthoWallParams(f32 *hw, f32 *hh, f32 *height, f32 *width)
{
    const struct OrthoShot *o;
    u32 w = 0, h = 0;
    s32 px, py;

    if (!s_WallInit)
    {
        const char *e = getenv("GE_ORTHOWALLS");

        s_WallInit = 1;
        s_WallW = (e != NULL) ? (f32) atof(e) : 0.0f;
    }
    if (!portOrthoActive() || s_WallW == 0.0f)
    {
        return 0;
    }
    o = &s_Shots[s_Cur];
    if (gfx_get_dimensions != NULL)
    {
        gfx_get_dimensions(&w, &h, &px, &py);
    }
    *hw = o->hw;
    *hh = (w > 0 && h > 0) ? o->hw * (f32) h / (f32) w : o->hw;
    *height = o->ytop - o->ybot;
    *width = s_WallW;
    return 1;
}

/* GE_STANDUMP=<file> (with GE_ORTHO): the stage's collision floor - every stan
 * tile a player stands on - once, in world units, one tile a line:
 *   <id> <room> <special> <npts> x y z x y z ...
 * (special: the tile's flag nibble, 3 = ladder). Map captures use it to slice
 * by WALKABLE surfaces only (Murk 2026-11-19: "is walkable below?"). */
extern StandTile *standTileStart;   /* stan.c: tiles from +0x80, links count from it */
extern f32 inv_level_scale;         /* stan.c: tile units -> world */

static void portOrthoStanDump(void)
{
    static s32 done;
    const char *path = getenv("GE_STANDUMP");
    FILE *f;
    const u8 *p;
    s32 n = 0;

    static s32 settled;   /* frames with a stan loaded: the title has none; wait out the stage's load */

    if (done || path == NULL || path[0] == '\0')
    {
        return;
    }
    settled = (standTileStart != NULL) ? settled + 1 : 0;
    if (settled < 10)
    {
        return;
    }
    done = 1;
    f = fopen(path, "w");
    if (f == NULL)
    {
        printf("ge: ortho: stan dump: cannot write %s\n", path);
        return;
    }
    for (p = (const u8 *) standTileStart + 0x80; *(const u32 *) p != 0 && n < 200000; n++)
    {
        const StandTile *t = (const StandTile *) p;
        const s32 cnt = t->tail.half & 0xF;
        s32 i;

        /* special = the low nibble of the host mid halfword (stan.h STAN_MID_NIB(mid, 12)) */
        fprintf(f, "%u %u %u %d", (unsigned) t->id, (unsigned) t->room, (unsigned) (t->mid.half & 0xF), (int) cnt);
        for (i = 0; i < cnt; i++)
        {
            fprintf(f, " %.1f %.1f %.1f", (double) (t->points[i].x * inv_level_scale), (double) (t->points[i].y * inv_level_scale),
                    (double) (t->points[i].z * inv_level_scale));
        }
        fprintf(f, "\n");
        p += 8 + cnt * 8;
    }
    fclose(f);
    printf("ge: ortho: stan dump: %d tiles to %s (scale %.4f)\n", (int) n, path, (double) inv_level_scale);
    {   /* ...and every room's bounds, raw (s_room_info min/maxbounds) plus its file
         * position, to <path>.rooms - where the BG geometry is meant to be */
        extern s32 portOrthoRoomDump(FILE *f);   /* bg.c */
        char rp[512];
        FILE *rf;

        snprintf(rp, sizeof(rp), "%s.rooms", path);
        rf = fopen(rp, "w");
        if (rf != NULL)
        {
            printf("ge: ortho: room dump: %d rooms to %s\n", (int) portOrthoRoomDump(rf), rp);
            fclose(rf);
        }
    }
    {   /* ...and the playable zone's inputs, to <path>.doors (Murk 2026-11-20: MP
         * Facility / Caverns are only the part a locked door leaves reachable):
         *   scale <inv_level_scale>                     - what the stan file was multiplied by
         *   pad <n> <stan tile id> <x> <y> <z>          - each start pad
         *   door <keyflags> <flags2> <doorFlags> <x> <y> <z> <edges> <bottom> <top> [<x> <z>]...
         * a door's position and collision polygon. Everything here is in
         * world units, like the tiles above (checked on all 20 missions: a
         * door sits on the middle of its bound pad's box to within a few
         * units). keyflags != 0 = a key nobody holds in MP */
        extern PadRecord *g_Startpad[];
        extern s32 startpadcount;
        extern PropRecord *g_ActivePropsHead;
        char dp[512];
        FILE *df;
        const PropRecord *prop;
        s32 i, nd = 0;

        snprintf(dp, sizeof(dp), "%s.doors", path);
        df = fopen(dp, "w");
        if (df != NULL)
        {
            fprintf(df, "scale %.6f\n", (double) inv_level_scale);
            for (i = 0; i < startpadcount; i++)
            {
                const PadRecord *pd = g_Startpad[i];

                if (pd != NULL)
                {
                    fprintf(df, "pad %d %u %.1f %.1f %.1f\n", (int) i, (unsigned) ((pd->stan != NULL) ? pd->stan->id : 0),
                            (double) pd->pos.f[0], (double) pd->pos.f[1], (double) pd->pos.f[2]);
                }
            }
            for (prop = g_ActivePropsHead; prop != NULL && nd < 4096; prop = prop->next)
            {
                const DoorRecord *d;
                const collision_data *c;

                if (prop->type != PROP_TYPE_DOOR || (d = prop->door) == NULL)
                {
                    continue;
                }
                c = d->ptr_allocated_collisiondata_block;
                fprintf(df, "door %u %u %u %.1f %.1f %.1f %d", (unsigned) d->keyflags, (unsigned) d->flags2,
                        (unsigned) d->doorFlags, (double) prop->pos.f[0], (double) prop->pos.f[1], (double) prop->pos.f[2],
                        (c != NULL) ? (int) c->edges : 0);
                if (c != NULL)
                {
                    fprintf(df, " %.1f %.1f", (double) c->bottom, (double) c->top);
                    for (i = 0; i < c->edges && i < 8; i++)
                    {
                        fprintf(df, " %.1f %.1f", (double) c->polygon[i].x, (double) c->polygon[i].y);
                    }
                }
                fprintf(df, "\n");
                nd++;
            }
            fclose(df);
            printf("ge: ortho: door dump: %d start pads, %d doors to %s\n", (int) startpadcount, (int) nd, dp);
        }
    }
}
