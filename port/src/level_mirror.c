/* A LEVEL PLAYED MIRRORED (Murk 2026-12-08: "Can't we mirror the map files
 * themselves instead of all this logic?").
 *
 * This file makes the mirror of any level while it loads: x is negated in every file that holds a place, before the
 * engine derives anything from it, so the game runs a level that IS mirrored -
 * no flipped view, no swapped controls.
 *
 *   the floor     (stan)   every tile corner, and the corner order turned so a
 *                          tile still winds the way the walk tests expect
 *   room places   (bg)     bg_room_data.pos
 *   portals       (bg)     every corner, and the corner order
 *   room vertices (bg)     at each load of a room (bgLoadRoomVtxData)
 *   room drawing  (bg)     the triangle order of each loaded display list
 *   pads          (setup)  place, up, look; a bound pad's box along its side axis
 *
 * Everything is integer or a sign flip: no rounding, so every machine of an
 * online match makes the same level. See docs/port/level-mirror.md. */
#define GE_NET_HOSTED 1 /* real <string.h>, not the repo stub */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ultra64.h>
#include "bondtypes.h"
#include "bondconstants.h"
#include "bg.h"
#include "stan.h"
#include "chrai.h"
#include "port_game.h"

struct StanPrefixRecord
{
    s32 stanfile;
    StandTile *ptr_firstroom;
};
extern u8 list_of_tilesizes[];
extern bg_room_data *ptr_bgdata_room_fileposition_list;
extern bg_portal_data_entry *g_BgPortals;

#define LM_MAXPTS 10

s32 g_portLevelMirror;   /* this stage is loading / loaded mirrored */

/* the bg file is used in place and outlives the stage: what was mirrored in it
 * is mirrored back before the next level reads it (a mirror undoes itself) */
static bg_room_data *sRooms;
static s32 sNRooms;
static bg_portal_data_entry *sPortals;

s32 g_portLevelMirrorMatch;   /* front.c portMpStageVersionLevel: the match's arena is played Mirrored and the
                               * cart has no mirrored stage of its own for it */

/* the match's choice, or the dev switch GE_LEVELMIRROR=1 (every level, solo too) */
s32 portLevelMirrorWanted(void)
{
    static s32 env = -1;

    if (env < 0)
    {
        const char *e = getenv("GE_LEVELMIRROR");

        env = (e != NULL && e[0] != '\0' && e[0] != '0');
    }
    return env || g_portLevelMirrorMatch;
}

static void lmBgFlip(bg_room_data *rooms, s32 nrooms, bg_portal_data_entry *portals)
{
    s32 i, k;

    for (i = 1; rooms != NULL && i <= nrooms; i++)
    {
        rooms[i].pos.x = -rooms[i].pos.x;
    }
    for (i = 0; portals != NULL && portals[i].offset_portal != NULL; i++)
    {
        bg_portal_entry *pp = portals[i].offset_portal;
        coord3d *pt = &pp->point;
        const s32 n = pp->numPoints;

        for (k = 0; k < n; k++)
        {
            pt[k].x = -pt[k].x;
        }
        for (k = 1; k < n - k; k++)
        {   /* the corner order turned, the first corner kept: the portal faces the same room */
            const coord3d t = pt[k];

            pt[k] = pt[n - k];
            pt[n - k] = t;
        }
    }
}

/* load_bg_file, first thing: the bg file's own again */
void portLevelMirrorBgUndo(void)
{
    if (sRooms != NULL || sPortals != NULL)
    {
        lmBgFlip(sRooms, sNRooms, sPortals);
        portConLogf("ge: level mirror: the bg file's own again (%d rooms)\n", (int) sNRooms);
    }
    sRooms = NULL;
    sPortals = NULL;
    sNRooms = 0;
    g_portLevelMirror = 0;
}

/* boot / soft reset: the cart's files are served again, the saved tables are of a buffer that is gone */
void portLevelMirrorBoot(void)
{
    sRooms = NULL;
    sPortals = NULL;
    sNRooms = 0;
    g_portLevelMirror = 0;
}

/* load_bg_file, once the room list and the portal table point at the file */
void portLevelMirrorBg(s32 nrooms)
{
    if (!g_portLevelMirror)
    {
        return;
    }
    sRooms = ptr_bgdata_room_fileposition_list;
    sNRooms = nrooms;
    sPortals = g_BgPortals;
    lmBgFlip(sRooms, sNRooms, sPortals);
}

/* load_bg_file, before stanLoadFile: the tile stream (a fresh copy off the cart at every load) */
void portLevelMirrorStan(void *prefix)
{
    struct StanPrefixRecord *file = (struct StanPrefixRecord *) prefix;
    u8 *p;
    s32 tiles = 0;

    if (!g_portLevelMirror || file == NULL || file->ptr_firstroom == NULL)
    {
        return;
    }
    for (p = (u8 *) file->ptr_firstroom; *(u32 *) p != 0;)
    {
        StandTile *tile = (StandTile *) p;
        const s32 n = STAN_PTCOUNT(tile->tail.half);
        StandTilePoint old[LM_MAXPTS];
        u16 tail = (u16) tile->tail.half;
        s32 k, sh;

        if (n < 3 || n > LM_MAXPTS)
        {
            portConLogf("ge: level mirror: floor tile %d has %d points - the floor is left half done\n", (int) tiles, (int) n);
            return;
        }
        memcpy(old, tile->points, (size_t) n * sizeof(old[0]));
        for (k = 0; k < n; k++)
        {   /* corner k is old corner (n - k) % n; its edge is the old edge that ended there */
            const StandTilePoint *src = &old[(n - k) % n];

            tile->points[k].x = (s16) -src->x;
            tile->points[k].y = src->y;
            tile->points[k].z = src->z;
            tile->points[k].link = old[n - 1 - k].link;
        }
        for (sh = 4; sh <= 12; sh += 4)
        {   /* the three corner indices of the tile's widest triangle follow their corners */
            const s32 idx = (tail >> sh) & 0xF;

            if (idx < n)
            {
                tail = (u16) ((tail & ~(0xF << sh)) | (((n - idx) % n) << sh));
            }
        }
        /* ... and that triangle is walked in order by the inside test (stan.c
         * isPointInsideTriStandTileUnscaled_Maybe: a pad of Facility found no tile), so two
         * of the three change places and it winds as before */
        tail = (u16) ((tail & 0x00FF) | ((tail & 0x0F00) << 4) | ((tail & 0xF000) >> 4));
        tile->tail.half = (s16) tail;
        p += list_of_tilesizes[n];
        tiles++;
    }
    portConLogf("ge: level mirror: floor mirrored - %d tiles\n", (int) tiles);
}

/* bgLoadRoomVtxData: a room's vertices (host order by now), kept about the room's own place */
void portLevelMirrorVtx(u8 *vtx, s32 nvtx)
{
    s16 *v = (s16 *) vtx;
    s32 i;

    if (!g_portLevelMirror)
    {
        return;
    }
    for (i = 0; i < nvtx; i++, v += 8)
    {
        v[0] = (s16) -v[0];
    }
}

/* bgLoadRoomPrimaryGdl / SecondaryGdl: a mirrored triangle winds the other way, so
 * two corners of each change places - in the data, not as a cull switch, so the
 * shot tests that read these triangles get the face they expect as well */
void portLevelMirrorGdl(Gfx *gdl, s32 bytes)
{
    s32 i;

    if (!g_portLevelMirror)
    {
        return;
    }
    for (i = 0; i < bytes / 8; i++)
    {
        const u32 op = gdl[i].words.w0 >> 24;
        u32 w1 = gdl[i].words.w1;

        if (op == 0xBF)        /* G_TRI1: flag, v0, v1, v2 */
        {
            gdl[i].words.w1 = (w1 & 0xFFFF0000u) | ((w1 & 0xFFu) << 8) | ((w1 >> 8) & 0xFFu);
        }
        else if (op == 0xB1)   /* G_TRI4: x and y of each of the four in w1, z in w0 */
        {
            gdl[i].words.w1 = ((w1 & 0x0F0F0F0Fu) << 4) | ((w1 >> 4) & 0x0F0F0F0Fu);
        }
    }
}

/* prop.c proplvreset2, before a pad is scaled or finds its tile */
void portLevelMirrorPads(void)
{
    s32 pads = 0, vols = 0;

    if (!g_portLevelMirror)
    {
        return;
    }
    if (g_CurrentSetup.pads != NULL)
    {
        PadRecord *pad;

        for (pad = g_CurrentSetup.pads; pad->plink != NULL; pad++, pads++)
        {
            pad->pos.x = -pad->pos.x;
            pad->up.x = -pad->up.x;
            pad->look.x = -pad->look.x;
        }
    }
    if (g_CurrentSetup.boundpads != NULL)
    {
        BoundPadRecord *vol;

        for (vol = g_CurrentSetup.boundpads; vol->plink != NULL; vol++, vols++)
        {
            const f32 lo = vol->bbox.xmin;

            vol->pos.x = -vol->pos.x;
            vol->up.x = -vol->up.x;
            vol->look.x = -vol->look.x;
            /* an object is a turn, never a reflection: its side axis (up x look) now points
             * the other way from the mirrored one, so the box changes ends along it */
            vol->bbox.xmin = -vol->bbox.xmax;
            vol->bbox.xmax = -lo;
        }
    }
    portConLogf("ge: level mirror: %d pads, %d bound pads mirrored\n", (int) pads, (int) vols);
}

/* GE_LEVELCHECK=1 (prop.c proplvreset2, every pad has its tile): what a mirror must keep,
 * counted on any level so a mirrored load can be set against the plain one - tiles by the
 * way they wind, links whose tile does not link back over the same two corners, pads
 * without a tile */
void portLevelMirrorCheck(void)
{
    extern struct StanPrefixRecord *stan_prefix;
    extern struct StandTile *standTileStart;
    u8 *p;
    s32 tiles = 0, cw = 0, ccw = 0, flat = 0, links = 0, bad = 0, pads = 0, nopad = 0, vols = 0, novol = 0;

    if (getenv("GE_LEVELCHECK") == NULL || stan_prefix == NULL || stan_prefix->ptr_firstroom == NULL)
    {
        return;
    }
    for (p = (u8 *) stan_prefix->ptr_firstroom; *(u32 *) p != 0;)
    {
        StandTile *tile = (StandTile *) p;
        const s32 n = STAN_PTCOUNT(tile->tail.half);
        s64 area = 0;
        s32 k;

        if (n < 3 || n > LM_MAXPTS)
        {
            break;
        }
        for (k = 0; k < n; k++)
        {
            const StandTilePoint *a = &tile->points[k], *b = &tile->points[(k + 1) % n];

            area += (s64) a->x * b->z - (s64) b->x * a->z;
            if ((a->link >> 4) != 0)
            {
                StandTile *o = (StandTile *) ((u8 *) standTileStart + ((u32) a->link << 3));
                const s32 on = STAN_PTCOUNT(o->tail.half);
                s32 j, back = 0;

                links++;
                for (j = 0; j < on && on <= LM_MAXPTS; j++)
                {
                    const StandTilePoint *c = &o->points[j], *d = &o->points[(j + 1) % on];

                    if ((u8 *) standTileStart + ((u32) c->link << 3) == p
                        && c->x == b->x && c->y == b->y && c->z == b->z && d->x == a->x && d->y == a->y && d->z == a->z)
                    {
                        back = 1;
                    }
                }
                bad += !back;
            }
        }
        cw += (area < 0);
        ccw += (area > 0);
        flat += (area == 0);
        p += list_of_tilesizes[n];
        tiles++;
    }
    if (g_CurrentSetup.pads != NULL)
    {
        PadRecord *pad;

        for (pad = g_CurrentSetup.pads; pad->plink != NULL; pad++, pads++)
        {
            nopad += (pad->stan == NULL);
        }
    }
    if (g_CurrentSetup.boundpads != NULL)
    {
        BoundPadRecord *vol;

        for (vol = g_CurrentSetup.boundpads; vol->plink != NULL; vol++, vols++)
        {
            novol += (vol->stan == NULL);
        }
    }
    if (getenv("GE_LEVELCHECKPAD") != NULL)
    {   /* one pad (10000 + n = a bound pad) and the tile it found */
        const s32 num = atoi(getenv("GE_LEVELCHECKPAD"));
        PadRecord *pad = (num >= 10000) ? (PadRecord *) &g_CurrentSetup.boundpads[num - 10000] : &g_CurrentSetup.pads[num];
        StandTile *t = pad->stan;
        s32 k;

        portConLogf("ge: level check: pad %d at %.3f %.3f %.3f look %.3f %.3f %.3f up %.3f %.3f %.3f name %.12s\n", (int) num,
                    pad->pos.x, pad->pos.y, pad->pos.z, pad->look.x, pad->look.y, pad->look.z, pad->up.x, pad->up.y, pad->up.z, pad->plink);
        if (num >= 10000)
        {
            BoundPadRecord *v = (BoundPadRecord *) pad;

            portConLogf("ge: level check:   box x %.2f %.2f y %.2f %.2f z %.2f %.2f\n", v->bbox.xmin, v->bbox.xmax, v->bbox.ymin, v->bbox.ymax, v->bbox.zmin, v->bbox.zmax);
        }
        for (k = 0; t != NULL && k < STAN_PTCOUNT(t->tail.half); k++)
        {
            portConLogf("ge: level check:   tile %06X corner %d: %d %d %d link %d\n", (unsigned) t->id, (int) k,
                        (int) t->points[k].x, (int) t->points[k].y, (int) t->points[k].z, (int) t->points[k].link);
        }
    }
    portConLogf("ge: level check: mirror %d - %d tiles (winding %d / %d, flat %d), %d links, %d with no way back; pads %d (%d no tile), bound %d (%d no tile)\n",
                (int) g_portLevelMirror, (int) tiles, (int) cw, (int) ccw, (int) flat, (int) links, (int) bad,
                (int) pads, (int) nopad, (int) vols, (int) novol);
}
