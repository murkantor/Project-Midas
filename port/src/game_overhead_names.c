/*
 * NAMES ABOVE PLAYERS (docs/port/mp-player-options.md; Murk: "a gameplay
 * option, put it onto the right side, show names. Make it so the player name
 * is above the player using the gothic font, make it so the name when behind
 * geometry is greyed out and gets darker the further away the player is. Make
 * it so when the name is partially obscured we only darken that part of the
 * name. When a player dies show the icon A3703A above their head, when paused
 * show the icon A7B515. For the player name show the name with a v below it,
 * directly above their head. When the other two icons are to be shown instead
 * of this V.")
 *
 * [display] mp_overhead_names (Gameplay Options, right column). Drawn per view
 * right after the world (lv.c, at the world-end marker) and before the gun, so
 * the world's depth is still in the Z-buffer:
 *   1. the name, and below it the V or the icon, in grey, untested - darker
 *      the further away the player is;
 *   2. the same again in white, depth-tested at the head's depth
 *      (G_RECTDEPTH_EXT, gfx_pc.cpp), so it covers the grey only where
 *      nothing is in front: a wall over half the name leaves that half grey.
 * A player in plain sight (namesInSight: the guards' line of sight) is just
 * white: the name floats above the head, and in a low corridor the ceiling
 * ahead is nearer than the head along those pixels.
 * The icons are textures 1259 (0x4EB, ROM 0xA3703A: dead) and 1497 (0x5D9,
 * ROM 0xA7B515: paused - the player's watch is up).
 */
#include <ultra64.h>
#include <bondconstants.h>
#include <bondtypes.h>
#include <bondgame.h>
#include <stdio.h>
#include <string.h>
#include "bondview.h"
#include "player.h"
#include "image.h"
#include "othermodemicrocode.h"
#include "bondwalk2.h"
#include "textrelated.h"
#include "matrixmath.h"
#include "model.h"
#include "vi.h"
#include "stan.h"
#include "fr.h" /* viGetX/viGetView*: s16 results, undeclared they were implicit int */
#include "port_game.h"

extern s32 portMpOverheadNames(void);                       /* video.c; weak 0 headless */
extern Mtxf *currentPlayerGetProjectionMatrixF(void);
extern void texLoad(s32 *updateword, struct texpool *pool);

#define NAMES_ICON_DEAD   0x4EB   /* ROM 0xA3703A */
#define NAMES_ICON_PAUSED 0x5D9   /* ROM 0xA7B515 */
#define NAMES_HEAD        69.5f   /* world units from the hips (the model root) up to the marker: 179 standing. A constant, not a multiple of the hips' height - a crouch drops the hips 41 and the head with them, and 1.6x the hips sank the name into the head (Murk: "when crouching, the player name is inside the head") */
#define NAMES_NEAR        1000.0f  /* this close: full size, opaque, the grey lightest... */
#define NAMES_FAR         15000.0f /* ...this far: smallest, faintest, darkest (Murk: 6000 "disappears far too quickly") */
#define NAMES_GREY_NEAR   0xB0
#define NAMES_GREY_FAR    0x38
#define NAMES_SCALE_FAR   0.65f   /* the text's size at NAMES_FAR (1 near) */
#define NAMES_FADE_FAR    0.5f    /* ...and its opacity (Murk: "fades out the further away we are") */
#define NAMES_FLAG_UNIT   1000.0f /* a carrier's flag is its plain size this far off... */
#define NAMES_FLAG_MAX    1.7f    /* ...larger nearer, smaller further (Murk: "shrink and grow depending on distance"): by the */
#define NAMES_FLAG_MIN    0.45f   /* square root of the distance, so it is still seen across a map */
#define NAMES_SQUISH      3       /* native px the name sits lower, over the top of the mark's line */

/** a G_RECTDEPTH_EXT: on at an NDC depth, or off */
static Gfx *namesRectDepth(Gfx *gdl, s32 on, f32 ndcz)
{
    union { f32 f; u32 u; } z;

    z.f = ndcz;
    gdl->words.w0 = PORT_GBIEX_W0(G_RECTDEPTH_EXT) | (on ? 1u : 0u);
    gdl->words.w1 = on ? z.u : 0;
    gdl++;
    return gdl;
}

/** a G_RECTSHIFT_EXT: the rects that follow move by (dx, dy) native units. The
 * names are laid out at the bottom centre of the screen, where every glyph
 * passes textRender's clip, and moved to the player from there: in a wide or
 * split view most of the picture lies outside the 4:3 band that clip allows. */
static Gfx *namesRectShift(Gfx *gdl, f32 dx, f32 dy)
{
    const s32 x4 = (s32) (dx * 4.0f);
    const s32 y4 = (s32) (dy * 4.0f);

    gdl->words.w0 = PORT_GBIEX_W0(G_RECTSHIFT_EXT);
    gdl->words.w1 = (((u32) x4 & 0xFFFF) << 16) | ((u32) y4 & 0xFFFF);
    gdl++;
    return gdl;
}

/** the player's label: their profile's name, else "Player N"; capitals (the
 * Gothic font has no lowercase) and no high bytes (textMeasure would read one
 * as half a two-byte glyph) */
static void namesLabel(s32 player, char *text, s32 size)
{
    const char *name = portProfilePlayerLabel(player);
    s32 k;

    if (name != NULL)
    {
        char clean[32];

        for (k = 0; name[k] != '\0' && k < (s32) sizeof(clean) - 1; k++)
        {
            clean[k] = ((u8) name[k] >= 0x80) ? '?' : name[k];
        }
        clean[k] = '\0';
        snprintf(text, size, "%s\n", clean);
    }
    else
    {
        snprintf(text, size, "P%d\n", (int) player + 1);
    }
    for (k = 0; text[k] != '\0'; k++)
    {
        if (text[k] >= 'a' && text[k] <= 'z')
        {
            text[k] -= 'a' - 'A';
        }
    }
}

/** texture `texnum` with its bottom centre at (x, y), `size` native px tall
 * (Murk: "the same size as the v"), tinted grey at alpha a. Its mip levels go
 * in the entry (level): with level 0 texSelect takes the palette from straight
 * after the top level, but a mipmapped CI texture keeps it after the last, so
 * the colours came out of the texels. */
static Gfx *namesIcon(Gfx *gdl, s32 texnum, f32 x, f32 y, f32 size, u32 grey, u32 a)
{
    sImageTableEntry e;
    struct tex *t;
    s32 word = texnum;
    f32 pos[2];
    f32 half[2];

    texLoad(&word, NULL);
    t = texFindInPool(texnum, NULL);
    if (t == NULL || t->width == 0 || t->height == 0)
    {
        return gdl;
    }
    e.index = texnum;
    e.width = t->width;
    e.height = t->height;
    e.level = t->maxlod;
    e.format = t->gbiformat;
    e.depth = t->depth;
    e.flagsS = G_TX_CLAMP;
    e.flagsT = G_TX_CLAMP;
    e.pad = 0;
    texSelect(&gdl, &e, 4, 0, 0);
    half[1] = size * 0.5f;
    half[0] = half[1] * (f32) t->width / (f32) t->height;
    pos[0] = x;
    pos[1] = y - half[1];
    display_image_at_position(&gdl, pos, half, t->width, t->height, 0, 0, 1, grey, grey, grey, a, (e.level > 0), 0);
    return gdl;
}

/** killfeed.c: the dead icon (texture 0x4EB, the skull), bottom centre at
 * (x, y), `size` px tall, white at alpha a */
Gfx *portOverheadDeadIcon(Gfx *gdl, f32 x, f32 y, f32 size, u32 a)
{
    return namesIcon(gdl, NAMES_ICON_DEAD, x, y, size, 0xFF, a);
}

/** `text` at (x, y) with an outline: four 1 px offset copies in `outline`,
 * then the text. textRenderOutlined would do it in one call, but its glyphs
 * ignore portTextScale while textMeasure honours it, so a distant (scaled)
 * name was centred on its scaled width but drawn full size - off centre over
 * the V (Murk: "the v on the bottom isn't in the middle of the name") */
static Gfx *namesText(Gfx *gdl, s32 x, s32 y, char *text, u32 colour, u32 outline)
{
    s32 tx;
    s32 ty;

    gdl = portTextOutline(gdl, x, y, text, ptrFontBankGothicChars, ptrFontBankGothic, outline);
    tx = x;
    ty = y;
    return textRender(gdl, &tx, &ty, text, ptrFontBankGothicChars, ptrFontBankGothic, colour, viGetX(), viGetY(), 0, 0);
}

/** one player's name and marker, bottom centre at (x, y): `grey` (0xFF =
 * white) at alpha `a`, the text at `scale` */
static Gfx *namesDraw(Gfx *gdl, const char *text, s32 icon, f32 x, f32 y, u32 grey, u32 a, f32 scale)
{
    const u32 colour = (grey << 24) | (grey << 16) | (grey << 8) | a;
    /* the outline is four offset copies of each glyph, which stack: at the
     * text's alpha it stays near solid and hides the fade, so it goes fainter
     * still as the text does (Murk: "doesn't really fade") */
    const u32 outline = ((grey / 3) << 24) | ((grey / 3) << 16) | ((grey / 3) << 8) | (a * a * a / (255 * 255 * 2));
    s32 tw = 0;
    s32 th = 0;
    s32 markh;
    s32 tx;
    s32 ty;

    portTextScale(scale);
    gdl = microcode_constructor(gdl);
    textMeasure(&th, &tw, "V\n", ptrFontBankGothicChars, ptrFontBankGothic, 0);
    markh = th;
    if (icon != 0)
    {   /* dead / paused: the icon in the V's place, at the V's size */
        gdl = namesIcon(gdl, icon, x, y, (f32) th * 0.7f, grey, a);   /* the V's glyph, not its line (Murk: "around 30% smaller") */
        gdl = microcode_constructor(gdl);
    }
    else
    {   /* the V, directly above the head */
        gdl = namesText(gdl, (s32) x - (tw >> 1), (s32) y - th, "V\n", colour, outline);
    }
    textMeasure(&th, &tw, (char *) text, ptrFontBankGothicChars, ptrFontBankGothic, 0);
    tx = (s32) x - (tw >> 1);
    ty = (s32) y - markh - th + (s32) (NAMES_SQUISH * scale + 0.5f);   /* Murk: "slightly less vertically spaced" */
    gdl = namesText(gdl, tx, ty, (char *) text, colour, outline);
    portTextScale(1.0f);
    return gdl;
}

/** a flag's carrier with no flag in hand (Allow Weapons, game_modes.c portModeFlagMark): a small flag,
 * its foot at (x, y), in the flag's colour - as the HUD's own (gunfire.c) - at `grey` of its light
 * (0xFF = all of it; less behind a wall, as the names) */
static Gfx *namesFlag(Gfx *gdl, f32 x, f32 y, u32 rgb, u32 grey, u32 a, f32 scale)
{
    extern Gfx *microcode_constructor_related_to_menus(Gfx *gdl, s32 ulx, s32 uly, s32 lrx, s32 lry, u32 color);
    const s32 h = (s32) (14.0f * scale + 0.5f), w = (s32) (10.0f * scale + 0.5f), ch = (s32) (7.0f * scale + 0.5f);
    const s32 fx = (s32) x - w / 2, fy = (s32) y - h;
    const u32 edge = a * 5 / 8;
    const u32 col = ((((rgb >> 16) & 0xFF) * grey / 0xFF) << 24) | ((((rgb >> 8) & 0xFF) * grey / 0xFF) << 16)
                    | (((rgb & 0xFF) * grey / 0xFF) << 8) | a;

    gdl = microcode_constructor(gdl);
    gdl = microcode_constructor_related_to_menus(gdl, fx - 1, fy - 1, fx + 3, fy + h + 1, edge);
    gdl = microcode_constructor_related_to_menus(gdl, fx + 3, fy - 1, fx + w + 1, fy + ch + 1, edge);
    gdl = microcode_constructor_related_to_menus(gdl, fx, fy, fx + 2, fy + h, col);
    gdl = microcode_constructor_related_to_menus(gdl, fx + 2, fy, fx + w, fy + ch, col);
    return gdl;
}

/** the top of a name and its V drawn at `y` (namesDraw) */
static f32 namesTop(const char *text, f32 y, f32 scale)
{
    s32 tw = 0, th = 0, markh;

    portTextScale(scale);
    textMeasure(&th, &tw, "V\n", ptrFontBankGothicChars, ptrFontBankGothic, 0);
    markh = th;
    textMeasure(&th, &tw, (char *) text, ptrFontBankGothicChars, ptrFontBankGothic, 0);
    portTextScale(1.0f);
    return y - (f32) (markh + th) + NAMES_SQUISH * scale;
}

/** the viewer can see player p: the guards' line of sight (chrCanSeeBond), a
 * straight line over the stand tiles from the viewer that reaches p's tile with
 * no wall or door across it. It ignores ceilings, which the per-pixel depth
 * test does not: in a low corridor the name floats into the ceiling ahead and
 * would grey though the player is in plain view. */
static s32 namesInSight(struct player *p)
{
    PropRecord *me = g_CurrentPlayer->prop;
    StandTile *stan;

    if (me == NULL || me->stan == NULL || p->prop->stan == NULL)
    {
        return FALSE;
    }
    stan = me->stan;
    return stanTestLineUnobstructed(&stan, me->pos.x, me->pos.z, p->prop->pos.x, p->prop->pos.z,
                                    CDTYPE_DOORS | CDTYPE_PATHBLOCKER | CDTYPE_AIOPAQUE, 150.0f, 150.0f, 0.0f, 1.0f)
        && stan == p->prop->stan;
}

/* "1st" (Murk 2026-11-21: "a Leader option. So the leader is always marked"): the
 * players who lead the match, a bit each - the top score by the game's own
 * count (mpmenu.c get_points_for_mp_player: kills, flag time, team points...),
 * everyone who shares it; nobody while every score is level (no one leads) */
u32 portMpLeaderMask(void)
{
    extern s32 get_points_for_mp_player(s32 playernum);
    const s32 n = getPlayerCount();
    s32 best = 0, low = 0, i;
    u32 m = 0;

    if (n < 2 || portCoopActive())
    {
        return 0;   /* Co-Op: a team against the guards, nobody ranks */
    }
    for (i = 0; i < n && i < 32; i++)
    {
        const s32 pts = get_points_for_mp_player(i);

        if (i == 0 || pts > best)
        {
            best = pts;
        }
        if (i == 0 || pts < low)
        {
            low = pts;
        }
    }
    if (best == low)
    {
        return 0;
    }
    for (i = 0; i < n && i < 32; i++)
    {
        if (get_points_for_mp_player(i) == best)
        {
            m |= 1u << i;
        }
    }
    return m;
}

Gfx *portOverheadNamesRender(Gfx *gdl)
{
    Mtxf *proj;
    const s32 me = get_cur_playernum();
    const f32 L = (f32) viGetViewLeft();
    const f32 T = (f32) viGetViewTop();
    const f32 W = (f32) viGetViewWidth();
    const f32 H = (f32) viGetViewHeight();
    const f32 owf = portFrameWideFactor();
    const f32 ax = (f32) (viGetX() / 2);   /* where a name is laid out (namesRectShift) */
    const f32 ay = (f32) (viGetY() - 2);
    s32 drew = 0;
    s32 i;

    const s32 netrule = 0;
    const s32 netlead = 0;
    const s32 leadonly = (portMpOverheadNames() == 2 && !portCoopActive());
    const u32 leaders = leadonly ? portMpLeaderMask() : 0;
    /* "Team" (Murk 2026-12-13: "add a TEAM value to Overhead names"): team mates only, none in a
     * game without teams - the option's fourth value; online the host's own Names row says it */
    const s32 teamonly = (!netrule && !netlead && portMpOverheadNames() == 3 && !portCoopActive());

    /* a flag's carrier is marked whatever the names rule says (Allow Weapons) */
    const s32 namesoff = !netrule && !netlead && !portMpOverheadNames();

    if (getPlayerCount() < 2 || (namesoff && !portModeFlagWeapon()) || portCoopCutsceneActive())
    {
        return gdl;
    }
    proj = currentPlayerGetProjectionMatrixF();
    for (i = 0; i < getPlayerCount(); i++)
    {
        struct player *p = g_playerPointers[i];
        ChrRecord *chr;
        union ModelRwData *rw;
        coord3d v;
        f32 cx, cy, cz, cw;
        f32 dist;
        f32 sx, sy;
        f32 t;
        u32 grey;
        u32 white_a;
        u32 grey_a;
        f32 scale;
        f32 fade;
        s32 icon;
        s32 named = !namesoff;
        s32 flag;
        s32 sight;
        u32 flagrgb = 0;
        char text[40];

        if (i == me || p == NULL || p->prop == NULL || (chr = p->prop->chr) == NULL || chr->model == NULL)
        {
            continue;
        }
        if (leadonly && !((leaders >> i) & 1u))
        {
            named = 0;   /* 1st: not the leader */
        }
        if (teamonly && !(portMpTeamsOn() && portMpTeamOf(me) == portMpTeamOf(i)))
        {
            named = 0;   /* Team: an opponent, or no teams */
        }
        flag = portModeFlagMark(i, &flagrgb);
        if (!named && !flag)
        {
            continue;
        }
        rw = modelGetNodeRwData(chr->model, chr->model->obj->RootNode);
        v.x = rw->Header.pos.x;
        v.y = rw->Header.pos.y + NAMES_HEAD;
        v.z = rw->Header.pos.z;
        mtx4TransformVecInPlace(camGetWorldToScreenMtxf(), &v);   /* camera space */
        cx = v.x * proj->m[0][0] + v.y * proj->m[1][0] + v.z * proj->m[2][0] + proj->m[3][0];
        cy = v.x * proj->m[0][1] + v.y * proj->m[1][1] + v.z * proj->m[2][1] + proj->m[3][1];
        cz = v.x * proj->m[0][2] + v.y * proj->m[1][2] + v.z * proj->m[2][2] + proj->m[3][2];
        cw = v.x * proj->m[0][3] + v.y * proj->m[1][3] + v.z * proj->m[2][3] + proj->m[3][3];
        if (cw <= 1.0f)
        {
            continue;   /* behind the camera */
        }
        cx /= cw;
        cy /= cw;
        cz /= cw;
        if (cx < -1.2f || cx > 1.2f || cy < -1.2f || cy > 1.4f)
        {
            continue;
        }
        /* NDC to native rect units: a wide frame spreads the 3D over the
         * window while rects stay pinned to the 4:3 band (owf) */
        sx = L + W * 0.5f + cx * W * 0.5f * owf;
        sy = T + H * 0.5f - cy * H * 0.5f;

        dist = sqrtf(v.x * v.x + v.y * v.y + v.z * v.z);
        t = (dist - NAMES_NEAR) / (NAMES_FAR - NAMES_NEAR);
        t = (t < 0.0f) ? 0.0f : (t > 1.0f) ? 1.0f : t;
        if (leadonly)
        {
            t = 0.0f;   /* the leader is always marked: full size and opaque at any distance */
        }
        grey = (u32) (NAMES_GREY_NEAR + (NAMES_GREY_FAR - NAMES_GREY_NEAR) * t);
        scale = 1.0f + (NAMES_SCALE_FAR - 1.0f) * t;
        fade = 1.0f + (NAMES_FADE_FAR - 1.0f) * t;
        white_a = (u32) (255.0f * fade);
        grey_a = (u32) (255.0f * fade * (0.5f + 0.5f * (f32) grey / (f32) NAMES_GREY_NEAR));   /* Murk: "the closer to black, the less alpha" */

        icon = p->bonddead ? NAMES_ICON_DEAD : p->mpmenuon ? NAMES_ICON_PAUSED : 0;
        namesLabel(i, text, sizeof(text));

        gdl = namesRectShift(gdl, sx - ax, sy - ay);
        sight = namesInSight(p);
        if (flag)
        {   /* as the name: full colour in sight, dark behind a wall (tester 2026-12-16; it was hidden
             * there, and where a low ceiling was nearer than it). Near the viewer the head is at the
             * top of the view: the flag comes down to stay in it. */
            f32 foot = named ? namesTop(text, ay, scale) : ay;
            f32 fs = sqrtf(NAMES_FLAG_UNIT / ((dist > 1.0f) ? dist : 1.0f));
            f32 over;

            fs = (fs > NAMES_FLAG_MAX) ? NAMES_FLAG_MAX : (fs < NAMES_FLAG_MIN) ? NAMES_FLAG_MIN : fs;
            over = (T + 2.0f) - (foot - 14.0f * fs + sy - ay);

            if (over > 0.0f && sy > T)
            {
                foot += over;
            }
            gdl = namesFlag(gdl, ax, foot, flagrgb, sight ? 0xFF : grey, sight ? white_a : grey_a, fs);
            if (!sight)
            {
                gdl = namesRectDepth(gdl, TRUE, (cz < 0.9999f) ? cz : 0.9999f);
                gdl = namesFlag(gdl, ax, foot, flagrgb, 0xFF, white_a, fs);   /* ...whole where the wall is not */
                gdl = namesRectDepth(gdl, FALSE, 0.0f);
            }
        }
        if (named && sight)
        {
            gdl = namesDraw(gdl, text, icon, ax, ay, 0xFF, white_a, scale);   /* in sight: white */
        }
        else if (named)
        {
            gdl = namesDraw(gdl, text, icon, ax, ay, grey, grey_a, scale);   /* behind a wall: grey */
            gdl = namesRectDepth(gdl, TRUE, (cz < 0.9999f) ? cz : 0.9999f);   /* past the far plane: the world's farthest */
            gdl = namesDraw(gdl, text, icon, ax, ay, 0xFF, white_a, scale);   /* ...white where the wall is not */
            gdl = namesRectDepth(gdl, FALSE, 0.0f);
        }
        drew = 1;
    }
    if (drew)
    {
        gdl = namesRectShift(gdl, 0.0f, 0.0f);
        gdl = combiner_bayer_lod_perspective(gdl);
    }
    return gdl;
}

/** a spectator's SEEN TAG (specvis.c): `name` and the V over player p's head,
 * white, and `sub` above them in `subcolour` (0xRRGGBB) - laid out and faded
 * by distance as the names above players, never depth-tested (a spectator's
 * view: the tag says who is seen, walls or not) */
Gfx *portOverheadTagRender(Gfx *gdl, s32 player, const char *name, const char *sub, u32 subcolour)
{
    struct player *p = g_playerPointers[player];
    Mtxf *proj = currentPlayerGetProjectionMatrixF();
    const f32 L = (f32) viGetViewLeft();
    const f32 T = (f32) viGetViewTop();
    const f32 W = (f32) viGetViewWidth();
    const f32 H = (f32) viGetViewHeight();
    const f32 owf = portFrameWideFactor();
    const f32 ax = (f32) (viGetX() / 2);
    const f32 ay = (f32) (viGetY() - 2);
    ChrRecord *chr;
    union ModelRwData *rw;
    coord3d v;
    f32 cx, cy, cw, dist, t, scale, fade;
    u32 a;
    s32 tw = 0, th = 0, markh, nameh, k;

    if (p == NULL || p->prop == NULL || (chr = p->prop->chr) == NULL || chr->model == NULL)
    {
        return gdl;
    }
    rw = modelGetNodeRwData(chr->model, chr->model->obj->RootNode);
    v.x = rw->Header.pos.x;
    v.y = rw->Header.pos.y + NAMES_HEAD;
    v.z = rw->Header.pos.z;
    mtx4TransformVecInPlace(camGetWorldToScreenMtxf(), &v);
    cx = v.x * proj->m[0][0] + v.y * proj->m[1][0] + v.z * proj->m[2][0] + proj->m[3][0];
    cy = v.x * proj->m[0][1] + v.y * proj->m[1][1] + v.z * proj->m[2][1] + proj->m[3][1];
    cw = v.x * proj->m[0][3] + v.y * proj->m[1][3] + v.z * proj->m[2][3] + proj->m[3][3];
    if (cw <= 1.0f)
    {
        return gdl;
    }
    cx /= cw;
    cy /= cw;
    if (cx < -1.2f || cx > 1.2f || cy < -1.2f || cy > 1.4f)
    {
        return gdl;
    }
    dist = sqrtf(v.x * v.x + v.y * v.y + v.z * v.z);
    t = (dist - NAMES_NEAR) / (NAMES_FAR - NAMES_NEAR);
    t = (t < 0.0f) ? 0.0f : (t > 1.0f) ? 1.0f : t;
    scale = 1.0f + (NAMES_SCALE_FAR - 1.0f) * t;
    fade = 1.0f + (NAMES_FADE_FAR - 1.0f) * t;
    a = (u32) (255.0f * fade);

    gdl = namesRectShift(gdl, L + W * 0.5f + cx * W * 0.5f * owf - ax, T + H * 0.5f - cy * H * 0.5f - ay);
    gdl = namesDraw(gdl, name, 0, ax, ay, 0xFF, a, scale);   /* the name and the V, white */
    portTextScale(scale);
    textMeasure(&th, &tw, "V\n", ptrFontBankGothicChars, ptrFontBankGothic, 0);
    markh = th;
    textMeasure(&th, &tw, (char *) name, ptrFontBankGothicChars, ptrFontBankGothic, 0);
    nameh = th;
    portTextScale(scale * 0.8f);
    textMeasure(&th, &tw, (char *) sub, ptrFontBankGothicChars, ptrFontBankGothic, 0);
    gdl = microcode_constructor(gdl);
    k = (s32) ay - markh - nameh - th + (s32) (NAMES_SQUISH * scale + 0.5f);
    gdl = namesText(gdl, (s32) ax - (tw >> 1), k, (char *) sub, (subcolour << 8) | a, (a * a * a / (255 * 255 * 2)));
    portTextScale(1.0f);
    gdl = namesRectShift(gdl, 0.0f, 0.0f);
    gdl = combiner_bayer_lod_perspective(gdl);
    return gdl;
}

/** game_modes.c (King of the Hill / Pad Intentions): `text` and a V over the
 * world point `pos`, in `rgb` (0xRRGGBB), never depth-tested - the mark says
 * where to go, walls or not. Laid out and scaled by distance as the names. */
Gfx *portOverheadMarkRender(Gfx *gdl, const coord3d *pos, const char *text, u32 rgb)
{
    Mtxf *proj = currentPlayerGetProjectionMatrixF();
    const f32 L = (f32) viGetViewLeft();
    const f32 T = (f32) viGetViewTop();
    const f32 W = (f32) viGetViewWidth();
    const f32 H = (f32) viGetViewHeight();
    const f32 owf = portFrameWideFactor();
    const f32 ax = (f32) (viGetX() / 2);
    const f32 ay = (f32) (viGetY() - 2);
    coord3d v = *pos;
    f32 cx, cy, cw, dist, t, scale;
    u32 a, colour, outline;
    s32 tw = 0, th = 0, markh;

    mtx4TransformVecInPlace(camGetWorldToScreenMtxf(), &v);
    cx = v.x * proj->m[0][0] + v.y * proj->m[1][0] + v.z * proj->m[2][0] + proj->m[3][0];
    cy = v.x * proj->m[0][1] + v.y * proj->m[1][1] + v.z * proj->m[2][1] + proj->m[3][1];
    cw = v.x * proj->m[0][3] + v.y * proj->m[1][3] + v.z * proj->m[2][3] + proj->m[3][3];
    if (cw <= 1.0f)
    {
        return gdl;   /* behind the camera */
    }
    cx /= cw;
    cy /= cw;
    if (cx < -1.2f || cx > 1.2f || cy < -1.2f || cy > 1.4f)
    {
        return gdl;
    }
    dist = sqrtf(v.x * v.x + v.y * v.y + v.z * v.z);
    t = (dist - NAMES_NEAR) / (NAMES_FAR - NAMES_NEAR);
    t = (t < 0.0f) ? 0.0f : (t > 1.0f) ? 1.0f : t;
    scale = 1.0f + (NAMES_SCALE_FAR - 1.0f) * t;
    a = (u32) (255.0f * (1.0f + (0.7f - 1.0f) * t));
    colour = (rgb << 8) | a;
    outline = a * a / 255 / 2;   /* black */

    gdl = namesRectShift(gdl, L + W * 0.5f + cx * W * 0.5f * owf - ax, T + H * 0.5f - cy * H * 0.5f - ay);
    portTextScale(scale);
    gdl = microcode_constructor(gdl);
    textMeasure(&th, &tw, "V\n", ptrFontBankGothicChars, ptrFontBankGothic, 0);
    markh = th;
    gdl = namesText(gdl, (s32) ax - (tw >> 1), (s32) ay - th, "V\n", colour, outline);
    textMeasure(&th, &tw, (char *) text, ptrFontBankGothicChars, ptrFontBankGothic, 0);
    gdl = namesText(gdl, (s32) ax - (tw >> 1), (s32) ay - markh - th + (s32) (NAMES_SQUISH * scale + 0.5f), (char *) text, colour, outline);
    portTextScale(1.0f);
    gdl = namesRectShift(gdl, 0.0f, 0.0f);
    return combiner_bayer_lod_perspective(gdl);
}

/** game_modes.c: one outlined Gothic line, centred on x with its top at y
 * (native units of this view), in `rgb` */
Gfx *portOverheadLineRender(Gfx *gdl, s32 x, s32 y, const char *text, u32 rgb)
{
    s32 tw = 0, th = 0;

    gdl = microcode_constructor(gdl);
    textMeasure(&th, &tw, (char *) text, ptrFontBankGothicChars, ptrFontBankGothic, 0);
    gdl = namesText(gdl, x - (tw >> 1), y, (char *) text, (rgb << 8) | 0xFF, 0x000000A0);
    return combiner_bayer_lod_perspective(gdl);
}

/** game_modes.c: the player's label as the names above players write it */
void portOverheadLabel(s32 player, char *text, s32 size)
{
    s32 n;

    namesLabel(player, text, size);
    n = (s32) strlen(text);
    if (n > 0 && text[n - 1] == '\n')
    {
        text[n - 1] = '\0';
    }
}
