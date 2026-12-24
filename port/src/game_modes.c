/*
 * KING OF THE HILL and PAD INTENTIONS (docs/port/hill-pads.md; Murk
 * 2026-12-08: "Add native KOTH and Pad Intentions"). Two scenarios from Wreck's
 * Tournament Edition, written in C so they run on every arena of every cart -
 * the cart scripts them in setup AI lists (0x10C0-0x10C5 on two arenas,
 * 0x10D0-0x10D7 on ten) armed by cheats 27 / 28.
 *
 * KING OF THE HILL, as the cart's Stack lists play it:
 *   - one hill at a time, out of four places; a player is in it while they
 *     stand in the hill's room (the port adds: or within HILL_NEAR of the mark);
 *   - alone in it for 15 s = a point, and the hill moves to another place;
 *   - two sides in it: the clock is paused; leaving or dying: it starts again.
 * PAD INTENTIONS:
 *   - six pads that never move; touching one (130 units) takes it and starts
 *     its 25 s clock - an owner touching it again changes nothing;
 *   - a pad kept 25 s = a point to its owner, and the pad is free again. A dead
 *     owner still scores (the cart has no dead check).
 * In both, kills do not score: the points are the hills / pads only
 * (get_points_for_mp_player, mpmenu.c), so Game Limits' time and points rows
 * end the match as in any scenario.
 *
 * The port's differences: seats 5-8 play; with teams on a team mate does not
 * contest a hill or take a pad, and the points are the team's; the score line
 * counts the player's own points (the cart's "hills won" text was one buffer,
 * the match's total); the places come from the arena's start pads, spread as
 * far apart as they go (modePlaces), not from objects in the setup, and they
 * are marked by a label drawn over the world (portOverheadMarkRender).
 *
 * ONLINE (proto 97): offline and on a host this file decides (portModeTick,
 * once a frame before the passes); the state is four words in the snapshot's
 * game block (netgamestate.mode), which every other machine - a client, a
 * spectator, a replay - adopts (portModeApply). The places are derived on each
 * machine from the same setup, so only their state is sent.
 */
#include <ultra64.h>
#include <bondconstants.h>
#include <bondtypes.h>
#include <bondgame.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "bondview.h"
#include "player.h"
#include "front.h"
#include "lv.h"
#include "stan.h"
#include "snd.h"
#include "music.h"
#include "fr.h"
#include "vi.h"
#include "propobj.h"
#include "loadobjectmodel.h"
#include "matrixmath.h"
#include "bg.h"
#include "model.h"
#include "chrai.h"
#include "bondinv.h"
#include "gun.h"
#include "port_game.h"

#define MODE_SEATS   8
#define MODE_WORDS   PORT_MODE_WORDS
#define MODE_HILLS   4
#define MODE_PADS    6
#define HILL_HOLD    (15 * 60)   /* mission-timer ticks alone in the hill for a point */
#define HILL_NEAR    250.0f      /* in the hill without being in its room */
#define PAD_HOLD     (25 * 60)   /* ...a pad kept for a point */
#define PAD_NEAR     130.0f      /* touching a pad (the cart: distance 0x0D x 10) */
#define MARK_UP      110.0f      /* the label, above the pad's floor point */

extern s32 g_gameOverFlag;
extern s32 g_stopPlayFlag;
extern Gfx *portOverheadMarkRender(Gfx *gdl, const coord3d *pos, const char *text, u32 rgb);
extern Gfx *portOverheadLineRender(Gfx *gdl, s32 x, s32 y, const char *text, u32 rgb);
extern void portOverheadLabel(s32 player, char *text, s32 size);

/* Game Limits' Capture Time (menu_mpsetup.c port_mp_capture, seconds; 0 = Standard): the same on
 * every machine - the manifest carries it (protocol 103) */
static s32 hillHold(void)
{
    extern s32 portMpCaptureGet(void);
    const s32 s = portMpCaptureGet();

    return (s > 0) ? s * 60 : HILL_HOLD;
}

static s32 padHold(void)
{
    extern s32 portMpCaptureGet(void);
    const s32 s = portMpCaptureGet();

    return (s > 0) ? s * 60 : PAD_HOLD;
}

/* a pad's clock on the wire is 5 bits: seconds while the count is 31 s or less (as protocol 97
 * sent it), else steps of this many seconds */
static s32 padStep(void)
{
    return (padHold() / 60 + 30) / 31;
}

static PadRecord *s_Hill[MODE_HILLS];
static s32 s_HillCount;
static PadRecord *s_Pad[MODE_PADS];
static s32 s_PadCount;
static s32 s_Placed;            /* the places were derived for this stage */

static u8 s_Score[MODE_SEATS];
static s32 s_HillCur;           /* King of the Hill: the place in use */
static s32 s_MsgPoint, s_MsgScorer;   /* modeMsg: ticks a point's count is still up, and whose */
static s32 s_MsgQuiet;          /* modeMsgTick: ticks left of this machine's silent start */
static s32 s_Holder;            /* ...who the clock runs for, -1 = nobody */
static s32 s_Contested;         /* ...two sides are in it */
static s32 s_HoldLeft;          /* ...ticks to the point */
static s32 s_Owner[MODE_PADS];  /* Pad Intentions: each pad's owner, -1 = free */
static s32 s_PadLeft[MODE_PADS];
static s32 s_Last;              /* mission time of the last tick */
static u32 s_Rand;

static const u32 kSeatColour[MODE_SEATS] = {
    0xFF3030, 0x4080FF, 0x30E030, 0xFFFF30, 0xC050FF, 0x30E0E0, 0xFF9020, 0xFF80C0
};

s32 portModeActive(void)
{
    const s32 sc = get_scenario();

    return (sc == SCENARIO_KOTH || sc == SCENARIO_PADS || sc == SCENARIO_CTF) && portRegimeCount() >= 2;
}

/* ARMED CARRIER (Murk 2026-12-15: "Allow the game to have a Weapon with Flag option for those game
 * types with flags. On will allow the player to shoot and it'll remove the flag melee logic ... Off
 * by default"). Game Limits' row in Capture the Flag and Flag Tag (menu_mpsetup.c), a match rule
 * on the wire with the Cheats page (port_mpcheats.c row 209, protocol 106). On: a flag's holder
 * plays with both hands as anyone does and no flag is held at all - the radar, the small flag by
 * the holder's own ammo count and the one over its head for the others (portModeFlagMark) say who
 * has it. Protocol 106 drew it in the left hand; a tester could not cycle back past it and kept
 * swinging it after a capture, and asked for this instead (2026-12-16). The row read "Flag Weapon"
 * ("I took it as Flag as Weapon").
 * GE_FLAGWEAPON=1 (harness) starts with it on. */
s32 portModeFlagWeapon(void)
{
    extern s32 portMpCheatOptionSet(const char *key, s32 v);   /* port_mpcheats.c */
    static s32 read;
    const s32 sc = get_scenario();

    if (!read)
    {
        const char *e = getenv("GE_FLAGWEAPON");

        read = 1;
        if (e != NULL)
        {
            portMpCheatOptionSet("mpcheat_flag_weapon", atoi(e));
        }
    }
    return (sc == SCENARIO_CTF || sc == SCENARIO_TLD) && portMpCheatOn(209);
}

/** Game Limits' Flag Drop Off (Murk 2026-12-17: "add the previous teleport to base on death and the
 * new drop and touch to return to base as a toggle in Limits"): a dead carrier's flag goes straight
 * home. [session] mpcheat_flag_home (port_mpcheats.c row 210), on the wire with the Cheats page.
 * GE_FLAGHOME=1 (harness) starts with it on. */
static s32 portModeFlagHome(void)
{
    extern s32 portMpCheatOptionSet(const char *key, s32 v);   /* port_mpcheats.c */
    static s32 read;

    if (!read)
    {
        const char *e = getenv("GE_FLAGHOME");

        read = 1;
        if (e != NULL)
        {
            portMpCheatOptionSet("mpcheat_flag_home", atoi(e));
        }
    }
    return portMpCheatOn(210);
}

static s32 modeSide(s32 seat)
{
    return portMpTeamsOn() ? 100 + portMpTeamOf(seat) : seat;
}

static u32 modeColour(s32 seat)
{
    if (seat < 0)
    {
        return 0xFFFFFF;
    }
    if (portMpTeamsOn())
    {
        return (portMpTeamOf(seat) < 2) ? kSeatColour[portMpTeamOf(seat)] : portMpTeamRGB(portMpTeamOf(seat), 1);   /* red, blue, green, gold */
    }
    return kSeatColour[seat & 7];
}

/** the scenario's points for a seat (mpmenu.c get_points_for_mp_player): its
 * hills / pads, a team's together */
s32 portModePoints(s32 seat)
{
    s32 points = 0, i;

    if (seat < 0 || seat >= MODE_SEATS)
    {
        return 0;
    }
    if (!portMpTeamsOn())
    {
        return s_Score[seat];
    }
    for (i = 0; i < getPlayerCount() && i < MODE_SEATS; i++)
    {
        if (portMpTeamOf(i) == portMpTeamOf(seat))
        {
            points += s_Score[i];
        }
    }
    return points;
}

/** may arena `stage` (a level id) be played in scenario `scen`? (front.c) Every arena can: the
 * modes play on the start pads. */
s32 portModeStageOk(s32 stage, s32 scen)
{
    (void) stage;
    (void) scen;
    return TRUE;
}

/** `want` of the arena's start pads, as far from one another as they go: the
 * first is the pad furthest from the pads' middle, each next one the pad
 * furthest from those taken (`rooms`: a pad in a taken room only when no other
 * is left). The same on every machine - nothing here is random. */
/* Every Capture the Flag match, from protocol 107 (Murk 2026-12-16: "the flag bases are always the
 * same spots and the same order - they only can change if you use the Random Spawns option").
 * Before, only with Random Spawns on (Murk 2026-12-13: "CTF never seems to select different
 * flag areas, they're always in the same spots even if Random Spawns is enabled"): the first place
 * is drawn for the match - the rest still go as far from it as they can - so the flags stand
 * somewhere else each match. -1 = the fixed layout. Online the draw is the match's id, the same
 * on every machine (and a recording from before protocol 102 keeps the fixed layout). */
static s32 s_SpreadStart = -1;

static void modeSpreadDraw(void)
{
    s_SpreadStart = -1;
    if (get_scenario() != SCENARIO_CTF)
    {
        return;
    }
    {   /* GE_CTFBASE=n (harness): the draw itself, the n-th start pad; -1 = the fixed layout from before 107 */
        const char *e = getenv("GE_CTFBASE");

        s_SpreadStart = (e != NULL) ? atoi(e) : (s32) (((u32) portProfNow() * 2654435761u) >> 8 & 0x7FFFFFu);
    }
}

/** lv.c, while the stage loads (beside the weapon roll): BEFORE the players are placed - their
 * first spawn reads the draw (portModeSpawnPad), and drawn later a Blue player started on Red's
 * flag (Murk 2026-12-13) */
void portModeStageDraw(void)
{
    modeSpreadDraw();
}

static s32 modeSpread(PadRecord **out, s32 want, s32 rooms)
{
    u8 used[16];
    coord3d mid = { 0.0f, 0.0f, 0.0f };
    s32 n = 0, count = 0, i, k, pass;

    memset(used, 0, sizeof(used));
    for (i = 0; i < startpadcount && i < 16; i++)
    {
        if (g_Startpad[i] != NULL && g_Startpad[i]->stan != NULL)
        {
            mid.x += g_Startpad[i]->pos.x;
            mid.y += g_Startpad[i]->pos.y;
            mid.z += g_Startpad[i]->pos.z;
            count++;
        }
        else
        {
            used[i] = 1;
        }
    }
    if (count == 0)
    {
        return 0;
    }
    mid.x /= (f32) count;
    mid.y /= (f32) count;
    mid.z /= (f32) count;
    while (n < want && n < count)
    {
        s32 best = -1;
        f32 bestd = -1.0f;
        s32 firstleft = (s_SpreadStart >= 0) ? (s32) ((u32) s_SpreadStart % (u32) count) : 0;

        for (pass = rooms ? 0 : 1; pass < 2 && best < 0; pass++)
        {
            for (i = 0; i < startpadcount && i < 16; i++)
            {
                const PadRecord *p = g_Startpad[i];
                f32 d = 1.0e30f;

                if (used[i])
                {
                    continue;
                }
                if (n == 0 && s_SpreadStart >= 0)
                {   /* Random Spawns: the first place is this match's draw (modePlaces) */
                    if (firstleft-- == 0)
                    {
                        best = i;
                        bestd = 1.0e30f;
                        break;
                    }
                    continue;
                }
                if (n == 0)
                {
                    d = (p->pos.x - mid.x) * (p->pos.x - mid.x) + (p->pos.y - mid.y) * (p->pos.y - mid.y)
                        + (p->pos.z - mid.z) * (p->pos.z - mid.z);
                }
                for (k = 0; k < n; k++)
                {
                    const f32 dx = p->pos.x - out[k]->pos.x;
                    const f32 dy = p->pos.y - out[k]->pos.y;
                    const f32 dz = p->pos.z - out[k]->pos.z;
                    const f32 dd = dx * dx + dy * dy + dz * dz;

                    if (pass == 0 && getTileRoom(p->stan) == getTileRoom(out[k]->stan))
                    {
                        d = -2.0f;   /* first pass: a room of its own */
                        break;
                    }
                    if (dd < d)
                    {
                        d = dd;
                    }
                }
                if (d > bestd)
                {
                    bestd = d;
                    best = i;
                }
            }
        }
        if (best < 0)
        {
            break;
        }
        used[best] = 1;
        out[n++] = g_Startpad[best];
    }
    return n;
}

#define MODE_TINT_WEIGHT  200        /* a team's colour on its flag: the fog-register blend, of 255 */
#define CTF_TEAMS         4          /* a flag a team: the hills' four places are the bases */
#define CTF_NEAR          120.0f     /* a flag is taken / brought home within this of its base */
#define CTF_CARRY_UP      60.0f      /* a carried flag's mark, over its carrier's middle */
static ObjectRecord *s_FlagObj[CTF_TEAMS];   /* Capture the Flag: a flag a team in play, made at run time (ctfMakeFlag) */
static s32 s_ObjsPlaced;
static coord3d s_FlagHome[CTF_TEAMS];        /* where team t's flag stands */
static s8 s_FlagUp[CTF_TEAMS];               /* +1 / -1: the model's Z end that is the flag's top (modeFlagClothEnd) */
static const Model *s_HeldModel[CTF_TEAMS];  /* team t's flag in its carrier's hand (third person), and ... */
static u32 s_HeldFog[CTF_TEAMS];             /* ... its shade, rgb + weight */
static s8 s_FlagShown[CTF_TEAMS];            /* 1 at its base, 0 put away (carried), -1 not yet posed */
static s32 s_FlagAt[CTF_TEAMS];      /* Capture the Flag: the seat carrying team t's flag, CTF_HOME = at its base, CTF_DROP = on the floor */
#define CTF_HOME          (-1)
#define CTF_DROP          (-2)       /* where its carrier died (s_FlagDrop); the wire's nibble 15 */
#define CTF_DROP_TICKS    (5 * 60)   /* a dropped flag nobody touches goes home after this (Murk 2026-12-17: 5 s; was 30) */
static coord3d s_FlagDrop[CTF_TEAMS];        /* a dropped flag's place on the floor (the object stands s_FlagFoot over it) */
static StandTile *s_FlagDropStan[CTF_TEAMS]; /* ...and the floor it stands on */
static s32 s_FlagDropLeft[CTF_TEAMS];        /* host / offline: ticks until it goes home */
static f32 s_FlagFoot[CTF_TEAMS];            /* the model origin's height over the pole's foot */

static void modeCartObjects(void)
{

    memset(s_FlagObj, 0, sizeof(s_FlagObj));
    s_ObjsPlaced = 0;
    memset(s_FlagShown, -1, sizeof(s_FlagShown));
    memset(s_HeldModel, 0, sizeof(s_HeldModel));
}


/* FLAG TAG'S FLAG IS MODELLED LYING DOWN (a held thing: pole along the model's Z, 1248 long, the
 * cloth out along +X, 56 thick in Y). To stand it (Murk 2026-12-13: "the flag should be vertical
 * not lying down") the pole's axis goes up, cloth end on top: which Z end carries the cloth is read
 * from the model - the mean Z of the vertices well out along X. +1 = the cloth is at +Z, -1 = at -Z. */
static s32 modeFlagClothEnd(const ModelFileHeader *file, f32 xfar)
{
    const ModelNode *n = (file != NULL && file->RootNode != NULL) ? file->RootNode : NULL;
    const ModelNode *at = n;
    f32 sz = 0.0f;
    s32 count = 0;

    while (at != NULL)
    {
        const Vertex *v = NULL;
        s32 nv = 0, i;

        if (at->Opcode == MODELNODE_OPCODE_DL && at->Data != NULL)
        {
            v = at->Data->DisplayList.Vertices;
            nv = at->Data->DisplayList.numVertices;
        }
        else if (at->Opcode == MODELNODE_OPCODE_DLCOLLISION && at->Data != NULL)
        {
            v = at->Data->DisplayListCollisions.Vertices;
            nv = at->Data->DisplayListCollisions.numVertices;
        }
        for (i = 0; v != NULL && i < nv; i++)
        {
            if ((f32) v[i].coord.x > xfar)
            {
                sz += (f32) v[i].coord.z;
                count++;
            }
        }
        /* depth first, back up through the parents */
        if (at->Child != NULL)
        {
            at = at->Child;
            continue;
        }
        while (at != NULL && at != n && at->Next == NULL)
        {
            at = at->Parent;
        }
        at = (at == NULL || at == n) ? NULL : at->Next;
    }
    return (count > 0 && sz < 0.0f) ? -1 : 1;
}


/* CAPTURE THE FLAG'S OBJECTS (Murk 2026-12-13: "the flag should be on the pads, when a player is
 * holding it it should use the flag tag logic and the player hold it. Make it so the flags are on
 * the pads and they're the same colour as the team").
 *   The flag    Flag Tag's own flag (PROP_FLAG, the ITEM_TOKEN model), one a team in play, made at
 *               run time the way a dropped gun is (drop_inventory / netent.c netentSpawnDrop:
 *               generated on a player's chr, dropped, then settled - its projectile freed - at the
 *               base). Not collectable: who carries a flag is ctfTick's, not a pickup's. Shaded
 *               its team's colour through shadecol (the fog-register blend, as Highlight Teams).
 *               Every machine makes its own; nothing about them is on the wire.
 *   Carried     the flag at the base is put away (below the world) and its carrier holds Flag
 *               Tag's flag in hand (lv.c portModeCtfHold: ITEM_TOKEN in the inventory, equipped,
 *               as Flag Tag does - no gun while carrying). A dying carrier does not drop it
 *               (propobj.c drop_inventory).
 */
static u32 ctfColour(s32 team);
static s32 ctfTeamIn(s32 team);

/** propobj.c weaponCreate: an object of the modes' own (a flag, a made base plate)
 * - made as a dropped weapon, so the pool would hand its slot to the next dropped gun once
 * full, and the gun stood at the base as the flag (review 2026-12-15). Never reused. */
s32 portModeKeepsObj(const void *obj)
{
    s32 t;

    if (obj == NULL)
    {
        return 0;
    }
    for (t = 0; t < CTF_TEAMS; t++)
    {
        if (obj == (const void *) s_FlagObj[t])
        {
            return 1;
        }
    }
    return 0;
}

static ObjectRecord *ctfMakeObj(s32 propid)
{
    extern s32 objDrop(PropRecord *prop);
    extern void projectileFree(Projectile *projectile);
    extern void set_cur_player(s32 playernum);
    struct player *pl = g_playerPointers[0];
    PropRecord *prop;
    ObjectRecord *obj = NULL;
    const s32 old = get_cur_playernum();

    if (pl == NULL || pl->prop == NULL || pl->prop->chr == NULL)
    {
        return NULL;   /* nobody to generate it on yet: the next frame */
    }
    set_cur_player(0);
    prop = something_with_generating_object(pl->prop->chr, propid, ITEM_TOKEN, 0x20000000 | PROPFLAG_UNCOLLECTABLE, NULL, NULL);
    if (prop != NULL)
    {
        propobjSetDropped(prop, DROPTYPE_DEFAULT);
        objDrop(prop);
        obj = prop->obj;
        if (obj != NULL && (obj->runtime_bitflags & RUNTIMEBITFLAG_HASPROJECTILE) && obj->projectile != NULL)
        {   /* at rest from the start (netent.c netentObjSettle) */
            projectileFree(obj->projectile);
            obj->projectile = NULL;
            obj->runtime_bitflags &= ~(RUNTIMEBITFLAG_HASPROJECTILE | 0x00010000 | 0x00000100);
        }
        if (obj != NULL)
        {   /* a mark, not a thing in the way: gunfire and thrown things go through it (and so do not
             * stop short of a holder with the flag on its back) */
            obj->flags2 |= PROPFLAG2_00004000 | PROPFLAG2_SHOOTTHROUGH | PROPFLAG2_THROWTHROUGH;
        }
    }
    set_cur_player(old);
    return obj;
}

/* stand flag t upright at `pos` (its origin), in the pad's room */
/* `up` +1 / -1: a flag, stood on that end of its pole; 0: as modelled (a base plate) */
static void ctfPoseDir(ObjectRecord *o, s32 upend, const coord3d *pos, StandTile *stan, f32 dx, f32 dz);

static void ctfPoseObj(ObjectRecord *o, s32 upend, const coord3d *pos, StandTile *stan)
{
    ctfPoseDir(o, upend, pos, stan, 1.0f, 0.0f);
}

/* ...the cloth (model X) along the world's dx, dz (a unit vector) */
static void ctfPoseDir(ObjectRecord *o, s32 upend, const coord3d *pos, StandTile *stan, f32 dx, f32 dz)
{
    const f32 scale = (o->model != NULL) ? o->model->scale : 1.0f;
    s32 r, c;

    const f32 up = (f32) upend;

    for (r = 0; r < 3; r++)
    {
        for (c = 0; c < 3; c++)
        {
            o->mtx.m[r][c] = 0.0f;
        }
    }
    /* the pole (model Z) up, the cloth (model X) along the world's X, the turn kept right-handed */
    if (upend == 0)
    {
        o->mtx.m[0][0] = o->mtx.m[1][1] = o->mtx.m[2][2] = scale;
    }
    else
    {
        o->mtx.m[0][0] = dx * scale;
        o->mtx.m[0][2] = dz * scale;
        o->mtx.m[1][0] = up * dz * scale;
        o->mtx.m[1][2] = -up * dx * scale;
        o->mtx.m[2][1] = up * scale;
    }
    o->mtx.m[3][0] = pos->x;
    o->mtx.m[3][1] = pos->y;
    o->mtx.m[3][2] = pos->z;
    o->runtime_pos = *pos;
    o->prop->pos = *pos;
    if (stan != NULL)
    {
        o->prop->stan = stan;
    }
    setupUpdateObjectRoomPosition(o);
}

/* an object that was sent flying is at rest again */
static void ctfSettle(ObjectRecord *o)
{
    extern void projectileFree(Projectile *projectile);

    if ((o->runtime_bitflags & RUNTIMEBITFLAG_HASPROJECTILE) && o->projectile != NULL)
    {
        projectileFree(o->projectile);
        o->projectile = NULL;
    }
    o->runtime_bitflags &= ~(RUNTIMEBITFLAG_HASPROJECTILE | 0x00010000 | 0x00000100);
}

static void modeMarkerColour(void)
{
    s32 t;

    for (t = 0; t < CTF_TEAMS && s_ObjsPlaced && t < s_HillCount; t++)
    {
        const u32 c = ctfColour(t);
        const s32 in = ctfTeamIn(t);

        if (s_FlagObj[t] == NULL && in)
        {   /* a team in play has no flag yet */
            s_FlagObj[t] = ctfMakeObj(PROP_FLAG);
            s_FlagShown[t] = -1;
            if (s_FlagObj[t] != NULL)
            {
                ModelRoData_BoundingBoxRecord *bb = (s_FlagObj[t]->model != NULL && s_FlagObj[t]->model->obj != NULL) ? chrobjGetBboxFromObjFile(s_FlagObj[t]->model->obj) : NULL;
                const f32 scale = (s_FlagObj[t]->model != NULL) ? s_FlagObj[t]->model->scale : 1.0f;

                s_FlagUp[t] = 1;
                s_FlagFoot[t] = 0.0f;
                if (bb != NULL)
                {   /* the pole's foot (the Z end without the cloth) on the base's top - s_FlagHome is that point until now */
                    s_FlagUp[t] = (s8) modeFlagClothEnd(s_FlagObj[t]->model->obj, bb->Bounds.xmax * 0.4f);
                    s_FlagFoot[t] = -((s_FlagUp[t] > 0) ? bb->Bounds.zmin : -bb->Bounds.zmax) * scale;
                    s_FlagHome[t].y += s_FlagFoot[t];
                    fprintf(stderr, "ge: modes: flag %d made: model x %.0f..%.0f y %.0f..%.0f z %.0f..%.0f, cloth at %cZ, scale %.3f, origin at %.0f %.0f %.0f\n", (int) t,
                            bb->Bounds.xmin, bb->Bounds.xmax, bb->Bounds.ymin, bb->Bounds.ymax, bb->Bounds.zmin, bb->Bounds.zmax,
                            s_FlagUp[t] > 0 ? '+' : '-', scale, s_FlagHome[t].x, s_FlagHome[t].y, s_FlagHome[t].z);
                }
            }
        }
        if (s_FlagObj[t] != NULL && s_FlagObj[t]->prop != NULL)
        {
            const s32 show = in && s_FlagAt[t] < 0;   /* at its base, or dropped */
            const s32 dropped = s_FlagAt[t] == CTF_DROP;
            const coord3d *spot = dropped ? &s_FlagDrop[t] : &s_FlagHome[t];
            rgba_u8 shade;

            /* tester 2026-12-15: "Can still shoot the flag around" - a shot or a blast sends it off
             * as it would a dropped gun, and nothing brought it back. Where it stands is this
             * file's alone: knocked, it is settled and stood back at once. */
            const s32 knocked = s_FlagShown[t] == show
                                && ((s_FlagObj[t]->runtime_bitflags & RUNTIMEBITFLAG_HASPROJECTILE)
                                    || s_FlagObj[t]->prop->pos.x != spot->x || s_FlagObj[t]->prop->pos.z != spot->z);

            if (s_FlagShown[t] != show || knocked)
            {   /* at its base or where it was dropped, or put away below the world while it is carried */
                coord3d pos = *spot;

                ctfSettle(s_FlagObj[t]);

                if (dropped)
                {   /* (the foot is added here, not when dropped: a joiner's first snapshot can come before the flag is made) */
                    pos.y += s_FlagFoot[t];
                }

                if (!show)
                {
                    pos.y -= 30000.0f;
                }
                ctfPoseObj(s_FlagObj[t], s_FlagUp[t], &pos, (dropped && s_FlagDropStan[t] != NULL) ? s_FlagDropStan[t] : s_Hill[t]->stan);
                s_FlagShown[t] = (s8) show;
            }
            shade.r = (u8) (c >> 16);
            shade.g = (u8) (c >> 8);
            shade.b = (u8) c;
            shade.a = MODE_TINT_WEIGHT;
            s_FlagObj[t]->shadecol = shade;
            s_FlagObj[t]->nextcol = shade;
        }
        if (s_FlagAt[t] >= 0 && s_FlagAt[t] < getPlayerCount() && g_playerPointers[s_FlagAt[t]] != NULL
            && g_playerPointers[s_FlagAt[t]]->prop != NULL && g_playerPointers[s_FlagAt[t]]->prop->chr != NULL)
        {   /* carried: the flag in its carrier's hand keeps the flag's colour, not the carrier's
             * (Murk: "a blue player holding the flag, the flag should be red") */
            PropRecord *held = g_playerPointers[s_FlagAt[t]]->prop->chr->weapons_held[GUNRIGHT];

            s_HeldModel[t] = (held != NULL && held->obj != NULL && held->obj->obj == PROP_FLAG) ? held->obj->model : NULL;
            s_HeldFog[t] = (c << 8) | MODE_TINT_WEIGHT;
        }
        else
        {
            s_HeldModel[t] = NULL;
        }
    }
}

/** objecthandler.c drawjointlist, each model of a draw list: a carried flag's model takes its
 * team's shade; the model after it gets the list's own back (*keep) */
u32 portModeModelShade(const Model *model, u32 fog, u32 *keep)
{
    static s32 s_Swapped;
    s32 t;

    if (s_Swapped)
    {
        s_Swapped = 0;
        fog = *keep;
    }
    for (t = 0; t < CTF_TEAMS && model != NULL; t++)
    {
        if (s_HeldModel[t] == model)
        {
            *keep = fog;
            s_Swapped = 1;
            return s_HeldFog[t];
        }
    }
    return fog;
}

/** Allow Weapons: `seat` has a flag no hand shows - the colour of the mark that says so (the small
 * flag by its own ammo count, and the one over its head: game_overhead_names.c). Capture the Flag:
 * the flag's team; Flag Tag: white. */
s32 portModeFlagMark(s32 seat, u32 *rgb)
{
    extern void set_cur_player(s32 playernum);
    s32 t, has;

    if (!portModeFlagWeapon() || portRegimeCount() < 2 || seat < 0 || seat >= getPlayerCount() || g_playerPointers[seat] == NULL
        || g_playerPointers[seat]->bonddead)
    {
        return 0;
    }
    if (get_scenario() == SCENARIO_TLD)
    {
        const s32 old = get_cur_playernum();

        set_cur_player(seat);
        has = bondinvHasInvItem(ITEM_TOKEN) != 0;
        set_cur_player(old);
        *rgb = 0xFFFFFF;
        return has;
    }
    for (t = 0; t < CTF_TEAMS && portModeActive(); t++)
    {
        if (s_FlagAt[t] == seat)
        {
            *rgb = ctfColour(t);
            return 1;
        }
    }
    return 0;
}

/** gunfire.c generate_ammo_total_microcode: the current player carries a flag - its team's colour,
 * for the flag drawn where the ammo icon goes */
s32 portModeCtfFlagRgb(u32 *rgb)
{
    const s32 me = get_cur_playernum();
    s32 t;

    if (portModeFlagWeapon())
    {
        return portModeFlagMark(me, rgb);
    }
    for (t = 0; t < CTF_TEAMS && get_scenario() == SCENARIO_CTF && portModeActive(); t++)
    {
        if (s_FlagAt[t] == me && !g_CurrentPlayer->bonddead)
        {
            *rgb = ctfColour(t);
            return 1;
        }
    }
    return 0;
}

/** gunfire.c, after the first-person gun's shade is worked out: the current player's flag in hand
 * takes the flag's colour */
void portModeCtfGunShade(rgba_u8 *shade)
{
    const s32 me = get_cur_playernum();
    s32 t;

    if (portModeCtfKnife())
    {   /* the flag is drawn by itself in its colour (portModeCtfHandFlag): the hand keeps its own */
        return;
    }
    for (t = 0; t < CTF_TEAMS && get_scenario() == SCENARIO_CTF && portModeActive() && !portModeFlagWeapon(); t++)
    {
        if (s_FlagAt[t] == me)
        {
            const u32 c = ctfColour(t);

            shade->r = (u8) (c >> 16);
            shade->g = (u8) (c >> 8);
            shade->b = (u8) c;
            shade->a = MODE_TINT_WEIGHT;
        }
    }
}

/* PROTOTYPE - THE FLAG HELD AS THE HUNTING KNIFE (Murk 2026-12-14: "a new way for the first person
 * model to hold the flag. Replace the Hunting Knife with the flag model and allow the user to melee
 * with it"). The carrier's right hand takes the Hunting Knife (its hand, its swing, its damage);
 * the knife's own pieces are not drawn and the flag is drawn in the grip (portModeCtfHandFlag);
 * others see the flag in the carrier's hand (player.c getPropForHeldItem). The flag in the
 * inventory (ITEM_TOKEN) still marks a carrier. It changes the simulation (a carrier can strike),
 * so online it goes by the protocol: 105 on (Murk 2026-12-14: "Online please"); an older
 * recording keeps the old hold. GE_CTFKNIFE=0 = the old hold in local play (online ignores it:
 * every machine must agree). */
/* Whose knife it is (Murk 2026-12-14: "sometimes the hunting knife replaces the flag, the hunting
 * knife should be removed"): the first version remembered "I added the knife" - but online a
 * client's inventory is also set from the host's snapshots, the knife was there before this
 * machine's own tick looked, nothing was remembered and the knife stayed in the hand after the
 * capture. So it is kept the other way about: a seat OWNS a Hunting Knife only if it had one while
 * not carrying (a weapon set's, a cheat's); any other knife goes when the flag does. */
static u8 s_KnifeOwn[MODE_SEATS];    /* had a Hunting Knife of its own when last seen without a flag */
static u8 s_WasCarry[MODE_SEATS];    /* was a carrier on its last tick: the flag's things are still to be taken back */

/** propobj.c drop_inventory, with the dying player current: the Hunting Knife in its inventory is
 * the flag's (Murk 2026-12-14: a dying carrier "should drop the flag and not a knife") - not one
 * of its own, so it is not left on the floor as a pickup */
s32 portModeCtfKnifeLent(void)
{
    const s32 me = get_cur_playernum();

    return portModeCtfKnife() && (me < 0 || me >= MODE_SEATS || !s_KnifeOwn[me]);
}

/* PICKUPS COME BACK SOONER IN A FULL GAME (Murk 2026-12-14: "shorten the weapon and ammo respawn
 * timers based on the number of players in the game. 1-4 is normal GE, and decrease ... by 1.25
 * seconds per player. To a max of 5 seconds shorter"): the cart's 20 s stands for up to 4 players,
 * then 18.75 / 17.5 / 16.25 / 15 s for 5 / 6 / 7 / 8. Counted when the thing is taken. Never in
 * Co-Op. chrprop.c propExecuteTickOperation and propobj.c (a respawning object shot to bits). */
s32 portMpRegenTicks(s32 ticks)
{
    extern s32 portCoopActive(void);   /* front.c */
    s32 extra = getPlayerCount() - 4;

    if (extra <= 0 || portCoopActive())
    {
        return ticks;
    }
    extra = (extra > 4) ? 4 : extra;
    return ticks - (extra * ticks) / 16;   /* 1.25 s of the 20 s a player: 75 of 1200 ticks */
}

/** gunfire.c: the right hand still shows the knife the flag was held as (it is being lowered,
 * the flag is home): its pieces are not drawn */
s32 portModeCtfKnifeGone(void)
{
    return portModeCtfKnife() && !bondinvHasInvItem(ITEM_KNIFE);
}

/** gunfire.c / chrprop.c: the current player's knife is the flag - it strikes as the knife does
 * (its reach, two thirds of its damage: chraction.c) and sounds as the fist does (Murk 2026-12-15:
 * "I want the knife damage and range. But it should play the slapper sound"; tester 2026-12-16:
 * 6 bars on the torso "slightly overpowered ... Perhaps it could be changed to 4?") */
s32 portModeCtfFlagSwing(void)
{
    return portModeCtfKnife() && portModeCtfCarrying(get_cur_playernum()) && getCurrentPlayerWeaponId(GUNRIGHT) == ITEM_KNIFE;
}

s32 portModeCtfKnife(void)
{
    static s32 on = -1;

    if (on < 0)
    {
        const char *e = getenv("GE_CTFKNIFE");

        on = (e == NULL || atoi(e) != 0);
    }
    if (get_scenario() != SCENARIO_CTF || !portModeActive() || portModeFlagWeapon())
    {
        return 0;   /* (Allow Weapons: no flag in the hand at all) */
    }
    return on;
}

/** what a flag's carrier has in the right hand */
s32 portModeCtfHoldItem(void)
{
    return portModeCtfKnife() ? ITEM_KNIFE : ITEM_TOKEN;
}

/** the flag's place in the knife hand's space (the knife model's units), GE_FLAGHAND="x,y,z,rx,ry,rz,scale,grip"
 * (degrees) to try another */
/* MEASURED (the vertices of GknifeZ and of the flag, 2026-12-14): the knife's handle is centred at
 * -0.4 -51.5 31.5 and runs along 0 0.938 0.346 (20 degrees forward of straight up); the flag's pole
 * is its Z axis, -632 .. 616, but its centre line is NOT the model's origin - it is at x -28, y -3
 * (read from the bounding box below), the cloth running out along +X from z 213 up. So: the pole
 * is spun about itself (rz), tipped onto the handle's line (rx), and placed so that the point of
 * its CENTRE LINE at height `grip` lands on the handle's centre. The first try placed the model's
 * origin instead and the pole stood 28 units in front of the fist (Murk: "in front of the hand").
 * x, y, z = where the grip goes (the handle's centre), rx, ry, rz in degrees, scale (1 = the size
 * others see it), grip = the height on the pole the fist closes on (-632 is its foot). */
static f32 s_FlagHand[8] = { -0.4f, -51.5f, 31.5f, -69.75f, 0.0f, 90.0f, 1.0f, -520.0f };

/** gunfire.c, before the right hand's knife model is drawn: the current player's flag in that
 * hand. `gun` = the hand model's root matrix (view space). 1 = drawn (the knife's own pieces are
 * then left out, model.c g_PortGunBodyHide). */
s32 portModeCtfHandFlag(ModelRenderData *rd, Mtxf *gun)
{
    extern void subdraw(ModelRenderData *mrData, Model *mdl);
    static Model model;
    static u32 rw[64];
    static s32 read;
    const s32 me = get_cur_playernum();
    ModelFileHeader *hdr;
    Mtxf local, rot, *mtx;
    coord3d pos;
    u32 keep;
    s32 t, team = -1, k;

    const ObjectRecord *flag = NULL;
    s32 up = 1;

    if (!portModeCtfKnife())
    {
        return 0;
    }
    for (t = 0; t < CTF_TEAMS && get_scenario() == SCENARIO_CTF; t++)
    {
        team = (s_FlagAt[t] == me) ? t : team;
    }
    if (team >= 0)
    {
        flag = s_FlagObj[team];
        up = s_FlagUp[team];
    }
    if (flag == NULL || flag->model == NULL || flag->model->obj == NULL)
    {
        return 0;
    }
    hdr = flag->model->obj;
    if (hdr->numMatrices <= 0 || hdr->numRecords >= 64)
    {
        return 0;
    }
    if (!read)
    {
        const char *e = getenv("GE_FLAGHAND");

        read = 1;
        if (e != NULL)
        {
            sscanf(e, "%f,%f,%f,%f,%f,%f,%f,%f", &s_FlagHand[0], &s_FlagHand[1], &s_FlagHand[2], &s_FlagHand[3], &s_FlagHand[4], &s_FlagHand[5], &s_FlagHand[6],
                   &s_FlagHand[7]);
        }
        fprintf(stderr, "ge: modes: flag in hand at %.1f %.1f %.1f, turned %.1f %.1f %.1f, scale %.2f, grip %.0f\n", s_FlagHand[0], s_FlagHand[1], s_FlagHand[2],
                s_FlagHand[3], s_FlagHand[4], s_FlagHand[5], s_FlagHand[6], s_FlagHand[7]);
    }
    matrix_4x4_set_rotation_around_z(s_FlagHand[5] * (M_TAU_F / 360.0f), &local);   /* about the pole first */
    matrix_4x4_set_rotation_around_x((s_FlagHand[3] + ((up < 0) ? 180.0f : 0.0f)) * (M_TAU_F / 360.0f), &rot);
    matrix_4x4_multiply_in_place(&rot, &local);
    matrix_4x4_set_rotation_around_y(s_FlagHand[4] * (M_TAU_F / 360.0f), &rot);
    matrix_4x4_multiply_in_place(&rot, &local);
    matrix_scalar_multiply(s_FlagHand[6], local.m[0]);
    {   /* the pole's centre line at the grip's height, as turned and scaled, goes to x y z */
        ModelRoData_BoundingBoxRecord *bb = chrobjGetBboxFromObjFile(hdr);
        const f32 qx = (bb != NULL) ? bb->Bounds.xmin + (bb->Bounds.ymax - bb->Bounds.ymin) * 0.5f : -28.0f;   /* the pole is as deep as it is wide */
        const f32 qy = (bb != NULL) ? (bb->Bounds.ymin + bb->Bounds.ymax) * 0.5f : -3.0f;
        const f32 qz = s_FlagHand[7] * ((up < 0) ? -1.0f : 1.0f);

        pos.x = s_FlagHand[0] - (qx * local.m[0][0] + qy * local.m[1][0] + qz * local.m[2][0]);
        pos.y = s_FlagHand[1] - (qx * local.m[0][1] + qy * local.m[1][1] + qz * local.m[2][1]);
        pos.z = s_FlagHand[2] - (qx * local.m[0][2] + qy * local.m[1][2] + qz * local.m[2][2]);
    }
    matrix_4x4_set_position(&pos, &local);
    mtx = (Mtxf *) dynAllocate(hdr->numMatrices * (s32) sizeof(Mtxf));
    for (k = 0; k < hdr->numMatrices; k++)
    {
        matrix_4x4_multiply(gun, &local, &mtx[k]);
    }
    modelInit(&model, hdr, rw);
    model.render_pos = (RenderPosView *) mtx;
    keep = rd->envcolour.word;
    if (team >= 0)
    {
        rd->envcolour.word = (ctfColour(team) << 8) | MODE_TINT_WEIGHT;
    }
    subdraw(rd, &model);
    rd->envcolour.word = keep;
    bondviewTransformManyPosToViewMatrix((RenderPosView *) mtx, hdr->numMatrices);
    return 1;
}

s32 portModeCtfCarrying(s32 seat);

/* is `item` already on its way into the current player's hand? */
static s32 ctfHandComing(s32 hand, s32 item)
{
    const struct hand *h = &g_CurrentPlayer->hands[hand];

    return h->weapon_next_weapon == item
           && (h->weapon_current_animation == 5 || h->weapon_action_state == GUN_ANIM_STATE_SWITCH_LOWER
               || h->weapon_action_state == GUN_ANIM_STATE_SWITCH_SWAP || h->weapon_action_state == GUN_ANIM_STATE_SWITCH_HOLD);
}

/** gunfire.c: the current player's right trigger is dead - the hand is on its way to or from the
 * flag (tester 2026-12-15: a trigger held through the grab kept the old weapon firing, and one
 * held through a capture kept swinging "an invisible Flag": a held trigger is served before a
 * change of weapon, gunfire.c's idle state) */
s32 portModeCtfNoTrigger(void)
{
    const s32 me = get_cur_playernum();
    const s32 right = getCurrentPlayerWeaponId(GUNRIGHT);

    if (get_scenario() != SCENARIO_CTF || !portModeActive() || portModeFlagWeapon())
    {
        return 0;   /* (Allow Weapons: no hand is the flag's) */
    }
    if (portModeCtfCarrying(me))
    {
        return right != portModeCtfHoldItem();
    }
    /* the flag is home, the knife it was held as is still in the hand */
    return right == ITEM_KNIFE && portModeCtfKnifeGone();
}

/** lv.c, each player's tick with that player current: Capture the Flag's carrier holds the flag
 * as Flag Tag's holder does; anyone else has none. */
void portModeCtfHold(void)
{
    const s32 me = get_cur_playernum();
    const s32 hold = portModeCtfHoldItem();
    s32 t, carrying = 0;

    if (get_scenario() != SCENARIO_CTF || !portModeActive())
    {
        return;
    }
    for (t = 0; t < CTF_TEAMS && !portModeFlagWeapon(); t++)
    {   /* (Allow Weapons: a carrier's hands and inventory are its own) */
        carrying |= (s_FlagAt[t] == me);
    }
    if (carrying && !g_CurrentPlayer->bonddead)
    {
        if (!bondinvHasInvItem(ITEM_TOKEN))
        {
            bondinvAddInvItem(ITEM_TOKEN);
        }
        if (hold == ITEM_KNIFE && !bondinvHasInvItem(ITEM_KNIFE))
        {   /* the knife the flag is held as: taken back with the flag */
            bondinvAddInvItem(ITEM_KNIFE);
        }
        if (me < MODE_SEATS)
        {
            s_WasCarry[me] = 1;
        }
        /* Asked for ONCE (tester 2026-12-15: "Grabbing Flag equips it twice"): the hand's item does
         * not change until the old one is down, and a request repeated on every tick until then
         * left one standing after the flag was up - lowered and raised a second time. The hand
         * that was firing is let finish: gunfire.c takes its trigger away until the flag is up
         * ("Holding fire when grabbing Flag lets you use your weapon until you stop"). */
        if (getCurrentPlayerWeaponId(GUNRIGHT) != hold && !ctfHandComing(GUNRIGHT, hold))
        {
            currentPlayerEquipWeaponWrapper(GUNRIGHT, hold);
        }
        if (getCurrentPlayerWeaponId(GUNLEFT) != ITEM_UNARMED && !ctfHandComing(GUNLEFT, ITEM_UNARMED))
        {   /* and nothing in the other hand */
            currentPlayerEquipWeaponWrapper(GUNLEFT, ITEM_UNARMED);
        }
    }
    else if (bondinvHasInvItem(ITEM_TOKEN) || (me < MODE_SEATS && s_WasCarry[me]))
    {
        s32 right = ITEM_FIST, left = ITEM_UNARMED;
        const s32 lent = (hold == ITEM_KNIFE) && me < MODE_SEATS && !s_KnifeOwn[me];

        if (bondinvHasInvItem(ITEM_TOKEN))
        {
            bondinvRemoveItemByID(ITEM_TOKEN);
        }
        if (lent && bondinvHasInvItem(ITEM_KNIFE))
        {
            bondinvRemoveItemByID(ITEM_KNIFE);
        }
        if (me < MODE_SEATS)
        {
            s_WasCarry[me] = 0;
        }
        if (!g_CurrentPlayer->bonddead
            && (getCurrentPlayerWeaponId(GUNRIGHT) == ITEM_TOKEN || (lent && getCurrentPlayerWeaponId(GUNRIGHT) == ITEM_KNIFE)))
        {   /* the flag is home: the next thing carried comes up */
            bondinvCycleForward(&right, &left, FALSE);
            currentPlayerEquipWeaponWrapper(GUNRIGHT, right);
            currentPlayerEquipWeaponWrapper(GUNLEFT, left);
        }
    }
    else if (me < MODE_SEATS)
    {
        s_KnifeOwn[me] = bondinvHasInvItem(ITEM_KNIFE) != 0;
    }
}

/* THE HILL IS ITS ROOM (Murk 2026-12-13: "remove the flag and base and colour the room, show the
 * room on the minimap ... like the way PD does it"): King of the Hill has no object and no label
 * over the world - the hill's room is drawn in a colour, and the radar has a dot for it
 * (portModeRadar, radar.c).
 * Perfect Dark's kohHighlightRoom: the room's light is multiplied by three fractions that ease 5% a
 * 60 Hz tick toward PD's own figures - (0.25, 1, 0.25), green, for a free hill (and here a contested
 * one), (colour + 255) / 512 a channel for the side in it. PD has a lit room to multiply; a
 * GoldenEye room's light is its vertex colours, so those are rewritten (a copy of the room's own is
 * kept, and put back when the hill moves) and the renderer's retained copy of the room dropped, as
 * lightfixture.c does when a light is shot out. Rewritten only when a fraction has moved by 1/48. */
static s32 s_TintRoom = -1;
static Vtx *s_TintVtx;
static u8 *s_TintOrig;      /* 4 bytes a vertex */
static s32 s_TintN, s_TintLast;
static f32 s_TintFrac[3] = { 1.0f, 1.0f, 1.0f }, s_TintDone[3] = { 1.0f, 1.0f, 1.0f };

static void modeRoomWrite(const f32 frac[3])
{
    s32 i, c;

    for (i = 0; i < s_TintN; i++)
    {
        for (c = 0; c < 3; c++)
        {
            s_TintVtx[i].v.cn[c] = (u8) ((f32) s_TintOrig[i * 4 + c] * frac[c]);
        }
    }
    for (c = 0; c < 3; c++)
    {
        s_TintDone[c] = frac[c];
    }
    portRoomCacheRoomFreed(s_TintRoom);   /* the renderer's retained copy holds the old colours */
}

/* the room's own colours back (`restore`: its vertices are still the ones copied) and the copy dropped */
static void modeRoomDrop(s32 restore)
{
    static const f32 one[3] = { 1.0f, 1.0f, 1.0f };
    s32 c;

    if (restore && s_TintOrig != NULL && s_TintRoom >= 0 && g_BgRoomInfo[s_TintRoom].vertices == s_TintVtx && s_TintVtx != NULL)
    {
        modeRoomWrite(one);
    }
    free(s_TintOrig);
    s_TintOrig = NULL;
    s_TintVtx = NULL;
    s_TintN = 0;
    s_TintRoom = -1;
    for (c = 0; c < 3; c++)
    {
        s_TintFrac[c] = s_TintDone[c] = 1.0f;
    }
}

/** bg.c delete_room_data: room `room`'s vertices are about to be recycled */
void portModeRoomFreed(s32 room)
{
    if (room == s_TintRoom)
    {
        modeRoomDrop(FALSE);
    }
}

/* The colour of a place nobody holds (a free or contested hill, a free pad's radar square): PD's
 * green. GE_MODENEUTRAL=RRGGBB (harness) tries another - Murk 2026-12-14 asked to see white and
 * violet beside the four team colours before choosing. */
static u32 modeNeutral(void)
{
    static s32 read;
    static u32 rgb = 0xC040FF;   /* violet (Murk 2026-12-15: "Free hill should be the violet colour"; PD's green is a team's since four teams) */

    if (!read)
    {
        const char *e = getenv("GE_MODENEUTRAL");

        read = 1;
        if (e != NULL)
        {
            rgb = (u32) strtoul(e, NULL, 16) & 0xFFFFFFu;
        }
    }
    return rgb;
}

/* ...on the radar it is gray (Murk 2026-12-15, the tester's "Radar shows as green": "can you make
 * this a gray"). The free hill's room and King of the Hill's clock are modeNeutral's violet. */
static u32 modeRadarNeutral(void)
{
    return (getenv("GE_MODENEUTRAL") != NULL) ? modeNeutral() : 0xA0A0A0;
}

static void modeRoomTint(void)
{
    const s32 on = get_scenario() == SCENARIO_KOTH && s_HillCount > 0;
    const s32 room = on ? getTileRoom(s_Hill[s_HillCur % s_HillCount]->stan) : -1;
    const s32 now = getMissiontimer();
    f32 target[3] = { 0.25f, 1.0f, 0.25f };   /* PD's free hill */
    const s32 neutral = (modeNeutral() != 0x00FF00);   /* the harness's colour for it */
    s32 dt = now - s_TintLast, c, moved = 0;

    s_TintLast = now;
    if (room != s_TintRoom || (s_TintVtx != NULL && g_BgRoomInfo[s_TintRoom].vertices != s_TintVtx))
    {
        modeRoomDrop(TRUE);
    }
    if (room < 0 || room >= g_MaxNumRooms)
    {
        return;
    }
    if (s_TintVtx == NULL)
    {   /* the room's own colours, once it is loaded */
        const s_room_info *ri = &g_BgRoomInfo[room];
        s32 i;

        if (ri->vertices == NULL || ri->usize_point_index_binary < 16)
        {
            return;
        }
        s_TintN = ri->usize_point_index_binary >> 4;
        s_TintOrig = (u8 *) malloc((size_t) s_TintN * 4);
        if (s_TintOrig == NULL)
        {
            return;
        }
        s_TintRoom = room;
        s_TintVtx = ri->vertices;
        for (i = 0; i < s_TintN; i++)
        {
            memcpy(s_TintOrig + i * 4, s_TintVtx[i].v.cn, 4);
        }
        fprintf(stderr, "ge: modes: hill room %d: %d vertices take the hill's colour\n", (int) room, (int) s_TintN);
    }
    if (neutral)
    {   /* as PD's green is: a channel at 0 keeps a quarter of the room's light, one at 255 all of it */
        const u32 col = modeNeutral();

        target[0] = 0.25f + 0.75f * (f32) ((col >> 16) & 0xFF) * (1.0f / 255.0f);
        target[1] = 0.25f + 0.75f * (f32) ((col >> 8) & 0xFF) * (1.0f / 255.0f);
        target[2] = 0.25f + 0.75f * (f32) (col & 0xFF) * (1.0f / 255.0f);
    }
    if (s_Holder >= 0)   /* contested too: the holder's while the holder is in, as PD (tester 2026-12-16) */
    {
        const u32 col = modeColour(s_Holder);

        target[0] = (f32) (((col >> 16) & 0xFF) + 0xFF) * (1.0f / 512.0f);
        target[1] = (f32) (((col >> 8) & 0xFF) + 0xFF) * (1.0f / 512.0f);
        target[2] = (f32) ((col & 0xFF) + 0xFF) * (1.0f / 512.0f);
    }
    if (dt < 0 || dt > 60)
    {
        dt = 1;
    }
    for (c = 0; c < 3; c++)
    {
        s32 k;

        for (k = 0; k < dt; k++)
        {
            s_TintFrac[c] = 0.05f * target[c] + 0.95f * s_TintFrac[c];
        }
        if (s_TintFrac[c] - target[c] < 0.004f && target[c] - s_TintFrac[c] < 0.004f)
        {
            s_TintFrac[c] = target[c];
        }
        moved |= (s_TintFrac[c] - s_TintDone[c] > (1.0f / 48.0f) || s_TintDone[c] - s_TintFrac[c] > (1.0f / 48.0f)
                  || (s_TintFrac[c] == target[c] && s_TintDone[c] != target[c]));
    }
    if (moved)
    {
        modeRoomWrite(s_TintFrac);
    }
}

/* Capture the Flag's bases (once a stage; the flags are made on them by modeMarkerColour), and the
 * hill's room: every machine */
static void modeMarkerSync(void)
{
    s32 t;

    for (t = 0; t < CTF_TEAMS && !s_ObjsPlaced && get_scenario() == SCENARIO_CTF && s_Placed && t < s_HillCount; t++)
    {
        PadRecord *pad = s_Hill[t];
        coord3d pos = pad->pos;

        if (pad->stan != NULL)
        {
            pos.y = stanGetPositionYValue(pad->stan, pos.x, pos.z);
        }
        s_FlagObj[t] = NULL;
        s_FlagShown[t] = -1;
        s_FlagHome[t] = pad->pos;
        s_FlagHome[t].y = pos.y;
        fprintf(stderr, "ge: modes: flag base %d at %.0f %.0f %.0f\n", (int) t, pad->pos.x, pos.y, pad->pos.z);
    }
    if (get_scenario() == SCENARIO_CTF && s_Placed)
    {
        s_ObjsPlaced = 1;
    }
    modeMarkerColour();
    modeRoomTint();
}

static void modePlaces(void)
{
    s_HillCount = modeSpread(s_Hill, MODE_HILLS, TRUE);
    s_PadCount = modeSpread(s_Pad, MODE_PADS, FALSE);
    s_Placed = 1;
    modeCartObjects();
    fprintf(stderr, "ge: modes: %s on stage %d: %d hill(s), %d pad(s) from %d start pad(s); capture time: hill %d s, pad %d s\n",
            (get_scenario() == SCENARIO_KOTH) ? "King of the Hill" : (get_scenario() == SCENARIO_CTF) ? "Capture the Flag" : "Pad Intentions",
            (int) bossGetStageNum(), (int) s_HillCount, (int) s_PadCount, (int) startpadcount, (int) (hillHold() / 60), (int) (padHold() / 60));
}

/** the stage is loaded (boss.c, beside portSwopStageStart) */
void portModeStageStart(void)
{
    s32 i;

    memset(s_Score, 0, sizeof(s_Score));
    s_HillCur = 0;
    s_Holder = -1;
    s_MsgQuiet = 180;
    s_MsgPoint = 0;
    s_Contested = 0;
    s_HoldLeft = hillHold();
    for (i = 0; i < MODE_PADS; i++)
    {
        s_Owner[i] = -1;
        s_PadLeft[i] = padHold();
    }
    for (i = 0; i < CTF_TEAMS; i++)
    {
        s_FlagAt[i] = CTF_HOME;
    }
    s_Last = 0;
    s_TintLast = 0;
    modeRoomDrop(FALSE);   /* the last stage's rooms are gone */
    s_Placed = 0;
    s_HillCount = 0;
    s_PadCount = 0;
    s_Rand = (u32) osGetCount() * 2654435761u + 0x48494C4Cu;
}

/* `pad`: the sound comes from that place (volume by distance, panned), NULL = heard alike by all */
static f32 modePadY(const PadRecord *pad);

static void modeSfxAt(s32 sound, const PadRecord *pad)
{
    ALSoundState *state;

    state = sndPlaySfx((struct ALBankAlt_s *) g_musicSfxBufferPtr, (s16) sound, NULL);
    if (state != NULL && pad != NULL)
    {
        coord3d pos = pad->pos;

        pos.y = modePadY(pad);
        chrobjSndCreatePostEventDefault(state, &pos);
    }
}

static void modeSfx(s32 sound)
{
    modeSfxAt(sound, NULL);
}

/* The modes' sounds (tester 2026-12-15, as Tournament Edition has them: "KOTH Entry = Cymbal Slide,
 * KOTH Point Score = Bomb Defuser", Pad Intentions "Point Score = Different Beep"): 0 = a hill is
 * entered, 1 = a hill's point, 2 = a pad's point, 3 = a flag is taken, 4 = a capture (the hill's
 * point: the keycard's click was too small for it - tester 2026-12-16, "the capture might need
 * something better").
 * GE_MODESFX="entry,hillpoint,padpoint,flagtaken,capture" (harness, sound numbers, -1 = as built) tries others. */
static s32 modeSound(s32 kind)
{
    /* the numbers from the tester by way of Murk, 2026-12-15: Cymbal 0102, Bomb Defuser 00F7, Beep 00A0 */
    static s32 read, sfx[5] = { RARELOGO_SFX /* 0x102 */, BOMB_DEFUSE_SFX /* 0xF7 */, BING_SFX /* 0xA0 */, CAMERA_BEEP1_SFX, BOMB_DEFUSE_SFX };

    if (!read)
    {
        const char *e = getenv("GE_MODESFX");
        s32 v[5] = { -1, -1, -1, -1, -1 }, i;

        read = 1;
        if (e != NULL)
        {
            sscanf(e, "%d,%d,%d,%d,%d", &v[0], &v[1], &v[2], &v[3], &v[4]);
            for (i = 0; i < 5; i++)
            {
                sfx[i] = (v[i] >= 0) ? v[i] : sfx[i];
            }
        }
    }
    return sfx[kind];
}

/** may seat i hold a hill / take a pad now? */
static s32 modePlays(s32 i)
{
    const struct player *p = g_playerPointers[i];

    if (p == NULL || p->prop == NULL || p->prop->stan == NULL || p->bonddead)
    {
        return FALSE;
    }
    return TRUE;
}

/* a place's height: its pad's, but never over a standing player's. Tournament Edition's Complex has
 * its start pads 510 - 622 over the floor (the spawn drops a player to it), so a flag there stood on
 * the floor and was out of everyone's reach (Murk 2026-12-16: "I cannot seem to collect the Flags in
 * Complex"), and the radar marked it as a floor up. */
static f32 modePadY(const PadRecord *pad)
{
    const f32 top = (pad->stan != NULL) ? stanGetPositionYValue(pad->stan, pad->pos.x, pad->pos.z) + 150.0f : pad->pos.y;

    return (pad->pos.y > top) ? top : pad->pos.y;
}

static f32 modeDist(s32 seat, const PadRecord *pad)
{
    const coord3d *a = &g_playerPointers[seat]->prop->pos;
    const f32 dx = a->x - pad->pos.x, dy = a->y - modePadY(pad), dz = a->z - pad->pos.z;

    return sqrtf(dx * dx + dy * dy + dz * dz);
}

static void modeScore(s32 seat, const char *what)
{
    if (s_Score[seat] < 255)
    {
        s_Score[seat]++;
    }
    fprintf(stderr, "ge: modes: %s to seat %d (%d) t=%d\n", what, (int) seat, (int) s_Score[seat], (int) getMissiontimer());
}

/* CAPTURE THE FLAG (Murk 2026-12-13: "Use the player spawn points around the map as the flag spawn
 * points, then spawn all team players around their flag or in the same room as their flag").
 * A team game: team t's base is the hills' place t (modeSpread: start pads as far apart as they
 * go, a room each), where its flag stands. An enemy who comes within CTF_NEAR of a flag at its
 * base carries it; brought to the carrier's own base while that team's flag is home, it is a
 * capture - a point - and the flag is back. A carrier who dies drops it where it fell (Murk
 * 2026-12-17: "it should drop the flag and another team can pick it up or if it's the teams flag of
 * the same colour, return it to the base"); one who leaves or changes team sends it home, and so
 * do CTF_DROP_TICKS with nobody touching it. A capture needs the scorer's own flag at its base.
 * Teams off (the Limits row): odd seats against even ones. */
static s32 ctfTeam(s32 seat)
{
    return portMpTeamsOn() ? (portMpTeamOf(seat) & (CTF_TEAMS - 1)) : (seat & 1);
}

static u32 ctfColour(s32 team)
{
    return (team < 2) ? kSeatColour[team] : portMpTeamRGB(team, 1);   /* red, blue, green, gold */
}

/* a team with a base and somebody on it */
static s32 ctfTeamIn(s32 team)
{
    s32 i;

    if (team < 0 || team >= s_HillCount || team >= CTF_TEAMS)
    {
        return FALSE;
    }
    for (i = 0; i < getPlayerCount() && i < MODE_SEATS; i++)
    {
        if (g_playerPointers[i] != NULL && ctfTeam(i) == team)
        {
            return TRUE;
        }
    }
    return FALSE;
}

/* a flag is taken / brought home by standing at it, whatever the stance (Murk 2026-12-13: "the
 * player needs to crouch to pickup the flag, that's a bug"): the floor distance, on the same floor -
 * the tile the player stands on (stanHeight) within CTF_FLOOR of the flag's floor. Murk 2026-12-18:
 * "the Y height doesn't matter. You can be a floor under or over your base and it'll still capture" -
 * it was the player's position within 300 of the pad's, more than a storey in many rooms. */
#define CTF_FLOOR 100.0f   /* steps and ramps within CTF_NEAR; a storey is more */
static f32 ctfDistAt(s32 seat, f32 x, f32 floory, f32 z)
{
    const struct player *pl = g_playerPointers[seat];
    const coord3d *a = &pl->prop->pos;
    const f32 dx = a->x - x, dy = pl->stanHeight - floory, dz = a->z - z;

    return (dy > CTF_FLOOR || dy < -CTF_FLOOR) ? 100000.0f : sqrtf(dx * dx + dz * dz);
}

/* a base pad's floor: the tile under it (TE Complex's pads float 510 - 622 over theirs: modePadY) */
static f32 ctfDist(s32 seat, const PadRecord *pad)
{
    const f32 floory = (pad->stan != NULL) ? stanGetPositionYValue(pad->stan, pad->pos.x, pad->pos.z) : pad->pos.y;

    return ctfDistAt(seat, pad->pos.x, floory, pad->pos.z);
}

/* ...from team t's dropped flag (its floor) */
static f32 ctfDropDist(s32 seat, s32 t)
{
    return ctfDistAt(seat, s_FlagDrop[t].x, s_FlagDrop[t].y, s_FlagDrop[t].z);
}

/* team t's flag on the floor at `x`, `z`, over `y`'s floor - the host's word, or a snapshot's
 * (the floor tile is looked up from the place, so every machine stands it the same) */
static void ctfDropAt(s32 t, f32 x, f32 y, f32 z)
{
    coord3d pos;
    f32 floory = y;

    pos.x = x;
    pos.y = y + 30.0f;
    pos.z = z;
    s_FlagDropStan[t] = stanFindTileBelowPos(&pos, NULL, &floory);
    s_FlagDrop[t].x = x;
    s_FlagDrop[t].y = (s_FlagDropStan[t] != NULL) ? floory : y;
    s_FlagDrop[t].z = z;
}

/** gunfire.c / bondview2.c: this seat carries a flag - no trigger, no weapon cycling (never with
 * Allow Weapons: every caller is a limit on the carrier's hands) */
s32 portModeCtfCarrying(s32 seat)
{
    s32 t, carrying = 0;

    for (t = 0; t < CTF_TEAMS && get_scenario() == SCENARIO_CTF && portModeActive() && !portModeFlagWeapon(); t++)
    {
        carrying |= (s_FlagAt[t] == seat);
    }
    return carrying;
}

/* GE_CTFGIVE=n (harness): player n (1 = P1) takes a flag from anywhere and keeps it */
static s32 ctfGiven(s32 seat)
{
    const char *e = getenv("GE_CTFGIVE");

    return e != NULL && seat == ((atoi(e) > 1) ? atoi(e) - 1 : 0);
}

static void ctfTick(s32 dt)
{
    s32 t, i;

    for (t = 0; t < CTF_TEAMS; t++)
    {
        const s32 c = s_FlagAt[t];
        const struct player *p = (c >= 0 && c < getPlayerCount() && c < MODE_SEATS) ? g_playerPointers[c] : NULL;

        if (c >= 0 && p != NULL && p->bonddead && p->prop != NULL && p->prop->stan != NULL && ctfTeam(c) != t && ctfTeamIn(t) && !portModeFlagHome()
           )
        {   /* the carrier died: the flag lies where it fell */
            s_FlagAt[t] = CTF_DROP;
            s_FlagDropLeft[t] = CTF_DROP_TICKS;
            ctfDropAt(t, p->prop->pos.x, stanGetPositionYValue(p->prop->stan, p->prop->pos.x, p->prop->pos.z), p->prop->pos.z);
            fprintf(stderr, "ge: modes: flag %d dropped by seat %d at %.0f %.0f %.0f t=%d\n", (int) t, (int) c,
                    s_FlagDrop[t].x, s_FlagDrop[t].y, s_FlagDrop[t].z, (int) getMissiontimer());
        }
        else if (c >= 0 && (c >= getPlayerCount() || !modePlays(c) || ctfTeam(c) == t || !ctfTeamIn(t)))
        {   /* the carrier left (or changed team), or died with Flag Drop Off: home */
            s_FlagAt[t] = CTF_HOME;
            modeSfx(DOOR_LOCK_SFX);
            fprintf(stderr, "ge: modes: flag %d home (seat %d lost it) t=%d\n", (int) t, (int) c, (int) getMissiontimer());
        }
        else if (c == CTF_DROP && ((s_FlagDropLeft[t] -= dt) <= 0 || !ctfTeamIn(t)))
        {   /* nobody came for it */
            s_FlagAt[t] = CTF_HOME;
            modeSfx(DOOR_LOCK_SFX);
            fprintf(stderr, "ge: modes: flag %d home (dropped too long) t=%d\n", (int) t, (int) getMissiontimer());
        }
    }
    for (i = 0; i < getPlayerCount() && i < MODE_SEATS; i++)
    {
        s32 carrying = -1;

        if (!modePlays(i))
        {
            continue;
        }
        t = ctfTeam(i);
        if (s_FlagAt[t] == CTF_DROP && ctfDropDist(i, t) < CTF_NEAR)
        {   /* a team's own flag on the floor: touched, it goes home */
            s_FlagAt[t] = CTF_HOME;
            modeSfx(DOOR_LOCK_SFX);
            fprintf(stderr, "ge: modes: flag %d returned by seat %d t=%d\n", (int) t, (int) i, (int) getMissiontimer());
        }
        for (t = 0; t < CTF_TEAMS; t++)
        {
            carrying = (s_FlagAt[t] == i) ? t : carrying;
        }
        if (carrying >= 0)
        {
            const s32 own = ctfTeam(i);

            if (ctfTeamIn(own) && s_FlagAt[own] == CTF_HOME
                && (ctfDist(i, s_Hill[own]) < CTF_NEAR || (i == 0 && getenv("GE_MODEHOLD") != NULL))   /* GE_MODEHOLD=1 (harness): P1 carrying counts as home */
                && !(ctfGiven(i)))   /* GE_CTFGIVE=1 (harness): P1 takes a flag from anywhere and keeps it */
            {
                s_FlagAt[carrying] = -1;
                modeScore(i, "capture");
                modeSfx(modeSound(4));
            }
            continue;
        }
        for (t = 0; t < CTF_TEAMS; t++)
        {
            if (t != ctfTeam(i) && ctfTeamIn(t)
                && ((s_FlagAt[t] == CTF_HOME && (ctfDist(i, s_Hill[t]) < CTF_NEAR || (ctfGiven(i))))
                    || (s_FlagAt[t] == CTF_DROP && ctfDropDist(i, t) < CTF_NEAR)))
            {
                s_FlagAt[t] = i;
                modeSfx(modeSound(3));
                fprintf(stderr, "ge: modes: flag %d taken by seat %d t=%d\n", (int) t, (int) i, (int) getMissiontimer());
                break;
            }
        }
    }
}

/** bondview.c bondviewGetRandomSpawnPadIndex: Capture the Flag's spawn for `seat` - a start pad in
 * its flag's room, else the pads nearer its own base than any other team's, in turn; -1 = not ours.
 * Worked out from the setup alone (the places may not be made yet on a first spawn). */
s32 portModeSpawnPad(s32 seat)
{
    static u8 turn[MODE_SEATS];
    PadRecord *base[CTF_TEAMS];
    s32 cand[16], n = 0, bases, team, i, k;

    if (get_scenario() != SCENARIO_CTF || !portModeActive() || seat < 0 || seat >= MODE_SEATS || startpadcount <= 0)
    {
        return -1;
    }
    bases = modeSpread(base, CTF_TEAMS, TRUE);
    team = ctfTeam(seat);
    if (team >= bases)
    {
        return -1;
    }
    /* Murk 2026-12-15 (the tester's "Players respawn away from their base"): "players should spawn
     * within x units line of sight or within the same room as the base". Before, a base alone in
     * its room took every pad nearer it than another base - half the arena on some. x = 1500
     * (GE_CTFSPAWN=n, harness); the base's own pad always counts, so there is always one. */
    {
        static f32 reach = -1.0f;

        if (reach < 0.0f)
        {
            const char *e = getenv("GE_CTFSPAWN");

            reach = (e != NULL) ? (f32) atof(e) : 1500.0f;
        }
        for (i = 0; i < startpadcount && i < 16; i++)
        {
            const PadRecord *p = g_Startpad[i], *f = base[team];
            s32 ok = (p != NULL && p->stan != NULL);

            if (ok && getTileRoom(p->stan) != getTileRoom(f->stan))
            {
                const f32 dx = p->pos.x - f->pos.x, dy = p->pos.y - f->pos.y, dz = p->pos.z - f->pos.z;
                StandTile *stan = f->stan;

                ok = dx * dx + dy * dy + dz * dz < reach * reach
                     && stanTestLineUnobstructed(&stan, f->pos.x, f->pos.z, p->pos.x, p->pos.z, CDTYPE_DOORS | CDTYPE_PATHBLOCKER | CDTYPE_AIOPAQUE, 150.0f, 150.0f, 0.0f, 1.0f)
                     && stan == p->stan;
            }
            if (ok)
            {
                cand[n++] = i;
            }
        }
    }
    if (n == 0)
    {
        return -1;
    }
    for (i = 0; i < n; i++)
    {   /* nearest its flag first */
        for (k = i + 1; k < n; k++)
        {
            const PadRecord *a = g_Startpad[cand[i]], *b = g_Startpad[cand[k]], *f = base[team];
            const f32 da = (a->pos.x - f->pos.x) * (a->pos.x - f->pos.x) + (a->pos.y - f->pos.y) * (a->pos.y - f->pos.y) + (a->pos.z - f->pos.z) * (a->pos.z - f->pos.z);
            const f32 db = (b->pos.x - f->pos.x) * (b->pos.x - f->pos.x) + (b->pos.y - f->pos.y) * (b->pos.y - f->pos.y) + (b->pos.z - f->pos.z) * (b->pos.z - f->pos.z);

            if (db < da)
            {
                const s32 swap = cand[i];

                cand[i] = cand[k];
                cand[k] = swap;
            }
        }
    }
    fprintf(stderr, "ge: modes: flag spawn: seat %d (team %d) has %d pad(s) by its base, takes pad %d\n", (int) seat, (int) team, (int) n, (int) cand[turn[seat] % n]);
    return cand[turn[seat]++ % n];
}

static void hillTick(s32 dt)
{
    const PadRecord *hill;
    s32 first = -1, contested = 0, holderin = 0, i;

    if (s_HillCount <= 0)
    {
        return;
    }
    if (getenv("GE_MODEFREE") != NULL && modePlays(0))
    {   /* GE_MODEFREE=1 (harness, for captures of a free hill): the hill is the place nearest P1, and nobody counts as in it */
        s32 k;

        for (k = 0; k < s_HillCount; k++)
        {
            if (modeDist(0, s_Hill[k]) < modeDist(0, s_Hill[s_HillCur % s_HillCount]))
            {
                s_HillCur = k;
            }
        }
        s_Holder = -1;
        s_Contested = 0;
        return;
    }
    hill = s_Hill[s_HillCur % s_HillCount];
    for (i = 0; i < getPlayerCount() && i < MODE_SEATS; i++)
    {
        if (!modePlays(i))
        {
            continue;
        }
        if (getTileRoom(g_playerPointers[i]->prop->stan) != getTileRoom(hill->stan) && modeDist(i, hill) > HILL_NEAR
            && !(i == 0 && getenv("GE_MODEHOLD") != NULL)   /* GE_MODEHOLD=1 (harness): P1 counts as in the hill */
            && !(i == 1 && getenv("GE_MODEHOLD") != NULL && atoi(getenv("GE_MODEHOLD")) >= 2 && getMissiontimer() > 600))   /* =2: P2 too, from 10 s in (contested) */
        {
            continue;
        }
        if (first < 0)
        {
            first = i;
        }
        else if (modeSide(i) != modeSide(first))
        {
            contested = 1;
        }
        if (i == s_Holder)
        {
            holderin = 1;
        }
    }
    s_Contested = contested;
    if (first < 0 || (contested && !holderin))
    {   /* empty, or the one the clock ran for has gone: it starts again */
        s_Holder = -1;
        s_HoldLeft = hillHold();
        return;
    }
    if (contested)
    {
        return;   /* paused */
    }
    if (s_Holder < 0 || modeSide(s_Holder) != modeSide(first))
    {
        s_Holder = first;
        s_HoldLeft = hillHold();
        modeSfx(modeSound(0));
    }
    s_HoldLeft -= dt;
    if (s_HoldLeft > 0)
    {
        return;
    }
    modeScore(s_Holder, "hill");
    modeSfx(modeSound(1));
    if (s_HillCount > 1)
    {
        s32 next;

        s_Rand = s_Rand * 1664525u + 1013904223u;
        next = (s32) ((s_Rand >> 16) % (u32) (s_HillCount - 1));
        s_HillCur = (next >= s_HillCur) ? next + 1 : next;
    }
    s_Holder = -1;
    s_HoldLeft = hillHold();
}

static void padsTick(s32 dt)
{
    s32 k, i;

    for (k = 0; k < s_PadCount; k++)
    {
        for (i = 0; i < getPlayerCount() && i < MODE_SEATS; i++)
        {
            if (modePlays(i) && (modeDist(i, s_Pad[k]) <= PAD_NEAR || (i == 0 && k == 0 && getenv("GE_MODEHOLD") != NULL)))   /* GE_MODEHOLD=1 (harness): P1 counts as on the first pad */
            {
                if (s_Owner[k] < 0 || modeSide(s_Owner[k]) != modeSide(i))
                {
                    s_Owner[k] = i;
                    s_PadLeft[k] = padHold();
                    modeSfxAt(DOOR_LOCK_SFX, s_Pad[k]);   /* from the pad, as its point is (tester 2026-12-16) */
                }
                break;   /* the first seat in order (the cart's rule) */
            }
        }
        if (s_Owner[k] < 0)
        {
            continue;
        }
        s_PadLeft[k] -= dt;
        if (s_PadLeft[k] <= 0)
        {
            modeScore(s_Owner[k], "pad");
            modeSfxAt(modeSound(2), s_Pad[k]);
            s_Owner[k] = -1;
            s_PadLeft[k] = padHold();
        }
    }
}

/* THE MODES' MESSAGES (Murk 2026-12-16: "some in game point feeds", in "the area where the 'Got one
 * kill' or whatever is in the vanilla game"): the bottom-left line the kill count uses, each player's
 * worded for that player. Worked out from what changed since the last frame, so the host, its
 * clients, a spectator, a replay and an offline game all say the same with nothing sent. A pad
 * changing hands says nothing: six of them do all the time, and the pad shows it. */
enum { MODEMSG_POINT, MODEMSG_HILL, MODEMSG_TAKEN, MODEMSG_CAPTURED, MODEMSG_HOME, MODEMSG_DROPPED, MODEMSG_RETURNED };

/* the seat's team as the mode counts it, -1 = each for themselves */
static s32 modeMsgSide(s32 seat)
{
    return (get_scenario() == SCENARIO_CTF) ? ctfTeam(seat) : portMpTeamsOn() ? portMpTeamOf(seat) : -1;
}

/* `seat` did `what` with team `flag`'s flag (HOME: `seat` lost it; RETURNED: seat -1, a dropped flag is
 * home - its own team's news alone). Told to whom it concerns (Murk: "Just
 * if it's relevant to your team or player"): the player, their team, the flag's team - and a hill
 * that is taken, there being one, to all. No player names, "just team colour or 'team'" (Murk). */
static void modeMsg(s32 what, s32 seat, s32 flag)
{
    extern void set_cur_player(s32 playernum);
    const s32 old = get_cur_playernum();
    const s32 side = (seat >= 0) ? modeMsgSide(seat) : -1;
    const s32 brief = portViewPlayerCount() >= 3;   /* a quarter of the screen: 16 letters, then the radar */
    s32 i;

    for (i = 0; i < getPlayerCount() && i < MODE_SEATS; i++)
    {
        const char *who, *whose;
        char text[80], *c;

        if (g_playerPointers[i] == NULL)
        {
            continue;
        }
        if (what != MODEMSG_HILL && seat != i && (side < 0 || side != modeMsgSide(i)) && (flag < 0 || flag != modeMsgSide(i)))
        {
            continue;
        }
        who = (side < 0) ? "Enemy" : (side == modeMsgSide(i)) ? "Team" : portMpTeamName(side);   /* (no teams: only the hill gets here) */
        whose = (flag < 0) ? "" : (flag == modeMsgSide(i)) ? "your" : portMpTeamName(flag);
        if (what == MODEMSG_HILL && s_MsgPoint > 0 && (i == s_MsgScorer || (modeMsgSide(i) >= 0 && modeMsgSide(i) == modeMsgSide(s_MsgScorer))))
        {   /* a hill that stays where it is is taken again the tick after its point: the count stays up */
            continue;
        }
        if (what == MODEMSG_POINT || (what == MODEMSG_CAPTURED && flag != modeMsgSide(i)))
        {   /* the scorer and their team (Murk: "Show Point Count: X with X being the current team /
             * player point count"), as the vanilla kill count */
            snprintf(text, sizeof(text), "Point Count: %d\n", (int) portModePoints(i));
        }
        else if (brief && seat != i && what == MODEMSG_CAPTURED)
        {
            snprintf(text, sizeof(text), "%s scored\n", who);
        }
        else if (brief && seat != i && what == MODEMSG_HILL)
        {
            snprintf(text, sizeof(text), "%s has hill\n", who);
        }
        else if (what == MODEMSG_RETURNED)
        {
            snprintf(text, sizeof(text), "Flag returned\n");
        }
        else if (brief && flag >= 0 && flag != modeMsgSide(i))
        {
            snprintf(text, sizeof(text), (what == MODEMSG_HOME) ? "%s recovered\n"
                                         : (what == MODEMSG_DROPPED) ? ((seat != i) ? "Team dropped %s\n" : "Dropped %s\n")
                                         : "Team has %s\n", whose);   /* the carrier reads it as its team does (Murk 2026-12-18: "team has flag") */
        }
        else if (brief && what == MODEMSG_TAKEN)
        {
            snprintf(text, sizeof(text), "%s has flag\n", who);
        }
        else if (brief && what == MODEMSG_DROPPED)
        {
            snprintf(text, sizeof(text), "%s dropped flag\n", who);
        }
        else switch (what)
        {
            case MODEMSG_HILL:
                snprintf(text, sizeof(text), (seat == i) ? "Hill captured\n" : "%s captured hill\n", who);
                break;
            case MODEMSG_TAKEN:
                if (seat == i)
                {   /* (Murk 2026-12-18: "has flag" -> "team has flag") */
                    snprintf(text, sizeof(text), "Team has %s flag\n", whose);
                }
                else
                {
                    snprintf(text, sizeof(text), "%s has %s flag\n", who, whose);
                }
                break;
            case MODEMSG_DROPPED:
                snprintf(text, sizeof(text), (seat == i) ? "Dropped %s flag\n" : "%s dropped %s flag\n", (seat == i) ? whose : who, whose);
                break;
            case MODEMSG_CAPTURED:
                snprintf(text, sizeof(text), "%s captured %s flag\n", who, whose);
                break;
            default:
                snprintf(text, sizeof(text), (flag == modeMsgSide(i)) ? "Flag recovered\n" : "%s flag recovered\n", whose);
                break;
        }
        for (c = text; *c != '\0'; c++)
        {   /* lower case, team names too, as the stock lines ("kill count"): small capitals in this font (Murk) */
            if (*c >= 'A' && *c <= 'Z')
            {
                *c += 'a' - 'A';
            }
        }
        set_cur_player(i);
        hudmsgBottomShow(text);
        if (getenv("GE_MODEMSGLOG") != NULL)
        {
            fprintf(stderr, "ge: modes: msg t=%d P%d: %s", (int) getMissiontimer(), (int) i + 1, text);
        }
    }
    set_cur_player(old);
}

static void modeMsgTick(void)
{
    static s32 score[MODE_SEATS], flag[CTF_TEAMS], holder;
    const s32 quiet = s_MsgQuiet > 0;   /* a late joiner's first snapshot is history, not news */
    s32 i, t;

    if (quiet)
    {   /* (from this machine's own stage load: a joiner's match clock is already late; capped, it may jump) */
        s_MsgQuiet -= (g_ClockTimer > 4) ? 4 : g_ClockTimer;
    }

    for (t = 0; t < CTF_TEAMS && get_scenario() == SCENARIO_CTF; t++)
    {
        const s32 was = flag[t], at = s_FlagAt[t];

        if (was == at || quiet)
        {
            continue;
        }
        if (at >= 0)
        {
            modeMsg(MODEMSG_TAKEN, at, t);
        }
        else if (at == CTF_DROP && was >= 0)
        {
            modeMsg(MODEMSG_DROPPED, was, t);
        }
        else if (was < 0)
        {   /* (CTF_DROP -> home: touched by its team, or left too long) */
            if (at == CTF_HOME)
            {
                modeMsg(MODEMSG_RETURNED, -1, t);
            }
        }
        else if (s_Score[was] > score[was])
        {
            modeMsg(MODEMSG_CAPTURED, was, t);
        }
        else
        {
            modeMsg(MODEMSG_HOME, was, t);
        }
    }
    if (s_MsgPoint > 0)
    {
        s_MsgPoint -= g_ClockTimer;
    }
    if (get_scenario() == SCENARIO_KOTH && s_Holder >= 0 && s_Holder != holder && !quiet)
    {
        modeMsg(MODEMSG_HILL, s_Holder, -1);
    }
    for (i = 0; i < MODE_SEATS && get_scenario() != SCENARIO_CTF; i++)
    {   /* (after the hill: the point is the line that stays) */
        if (s_Score[i] > score[i] && !quiet)
        {
            modeMsg(MODEMSG_POINT, i, -1);
            s_MsgPoint = 120;
            s_MsgScorer = i;
        }
    }
    for (i = 0; i < MODE_SEATS; i++)
    {
        score[i] = s_Score[i];
    }
    memcpy(flag, s_FlagAt, sizeof(flag));
    holder = s_Holder;
}

/** offline and the host, once a frame before the passes (lv.c) */
/* FLAG TAG, WEAPON WITH FLAG: the holder's left hand draws a flag, and Flag Tag has no flag object
 * to take the model from (the token on the floor is gone while it is held) - one is made, as
 * Capture the Flag's are, and kept below the world. Every machine. */
void portModeTick(void)
{
    s32 now, dt;

    if (!portModeActive())
    {
        return;
    }
    modeMarkerSync();
    if (!s_Placed && startpadcount > 0)
    {
        modePlaces();
    }
    modeMsgTick();
    now = getMissiontimer();
    dt = now - s_Last;
    s_Last = now;
    if (dt <= 0 || dt > 60 || g_gameOverFlag || g_stopPlayFlag)
    {
        return;
    }
    if (get_scenario() == SCENARIO_CTF)
    {
        ctfTick(dt);
    }
    else if (get_scenario() == SCENARIO_KOTH)
    {
        hillTick(dt);
    }
    else
    {
        padsTick(dt);
    }
}

/** the state as the wire's four words: [0] [1] the seats' points, a byte each;
 * King of the Hill [2] = place (2 bits), holder + 1 (4 bits, 0 = nobody), ticks
 * left / 4 (8 bits), two sides in it (1 bit); Pad Intentions [2] = the owners + 1, a
 * nibble a pad, [3] = seconds left, 5 bits a pad */
void portModeWords(u32 w[MODE_WORDS])
{
    s32 i;

    memset(w, 0, MODE_WORDS * sizeof(u32));
    if (!portModeActive())
    {
        return;
    }
    for (i = 0; i < MODE_SEATS; i++)
    {
        w[i >> 2] |= (u32) s_Score[i] << (8 * (i & 3));
    }
    if (get_scenario() == SCENARIO_CTF)
    {   /* Capture the Flag [2] = each team's flag: its carrier + 1, a nibble (0 = at its base, 15 =
         * dropped); protocol 108: [4 + 3t ..] = a dropped flag's x, floor y, z (f32 bits; 0 otherwise) */
        for (i = 0; i < CTF_TEAMS; i++)
        {
            w[2] |= ((s_FlagAt[i] == CTF_DROP) ? 15u : ((u32) (s_FlagAt[i] + 1) & 15u)) << (4 * i);
            if (s_FlagAt[i] == CTF_DROP)
            {
                const f32 v[3] = { s_FlagDrop[i].x, s_FlagDrop[i].y, s_FlagDrop[i].z };

                memcpy(&w[4 + 3 * i], v, sizeof(v));
            }
        }
    }
    else if (get_scenario() == SCENARIO_KOTH)
    {
        const u32 q = (u32) ((s_HoldLeft + 3) / 4);   /* quarter... of 15 ticks: 4 ticks a step */

        w[2] = ((u32) s_HillCur & 3u) | ((u32) (s_Holder + 1) & 15u) << 2 | ((q > 255u) ? 255u : q) << 6
               | (s_Contested ? 1u << 14 : 0u);
        w[3] = q & 0x3FFFu;   /* protocol 103: the clock whole (a Capture Time past 17 s does not fit word 2's 8 bits) */
    }
    else
    {
        for (i = 0; i < MODE_PADS; i++)
        {
            w[2] |= ((u32) (s_Owner[i] + 1) & 15u) << (4 * i);
            w[3] |= ((u32) ((s_PadLeft[i] + padStep() * 60 - 1) / (padStep() * 60)) & 31u) << (5 * i);
        }
    }
}

/** a client / a spectator / a replay, a snapshot is applied (netpredict.c) */
void portModeApply(const u32 w[MODE_WORDS])
{
    s32 i, scored = 0;

    if (!portModeActive())
    {
        return;
    }
    for (i = 0; i < MODE_SEATS; i++)
    {
        const u8 v = (u8) (w[i >> 2] >> (8 * (i & 3)));

        scored |= (v > s_Score[i]);
        s_Score[i] = v;
    }
    if (get_scenario() == SCENARIO_CTF)
    {
        for (i = 0; i < CTF_TEAMS; i++)
        {
            const u32 nib = (w[2] >> (4 * i)) & 15u;
            s32 at = (nib == 15u) ? CTF_DROP : (s32) nib - 1;

            at = (at >= MODE_SEATS) ? CTF_HOME : at;
            if (at != s_FlagAt[i] && at != CTF_DROP && (at >= 0 || !scored))
            {   /* (home by a capture: the capture's sound alone, as on the host; a drop has none) */
                modeSfx((at >= 0) ? modeSound(3) : DOOR_LOCK_SFX);
            }
            if (at == CTF_DROP)
            {
                f32 v[3];

                memcpy(v, &w[4 + 3 * i], sizeof(v));
                if (s_FlagAt[i] != CTF_DROP || v[0] != s_FlagDrop[i].x || v[2] != s_FlagDrop[i].z)
                {
                    ctfDropAt(i, v[0], v[1], v[2]);
                    s_FlagDropLeft[i] = CTF_DROP_TICKS;   /* (review 2026-12-17: a migrated host goes on counting, not from 0) */
                }
            }
            s_FlagAt[i] = at;
        }
    }
    else if (get_scenario() == SCENARIO_KOTH)
    {
        const s32 holder = (s32) ((w[2] >> 2) & 15u) - 1;

        s_HillCur = (s32) (w[2] & 3u);
        if (holder >= 0 && holder != s_Holder)
        {
            modeSfx(modeSound(0));
        }
        s_Holder = (holder >= MODE_SEATS) ? -1 : holder;
        s_Contested = (s32) ((w[2] >> 14) & 1u);
        s_HoldLeft = (s32) ((w[3] & 0x3FFFu) ? (w[3] & 0x3FFFu) : ((w[2] >> 6) & 255u)) * 4;   /* word 3: protocol 103 (0 in an older recording) */
    }
    else
    {
        for (i = 0; i < MODE_PADS; i++)
        {
            s32 owner = (s32) ((w[2] >> (4 * i)) & 15u) - 1;
            const s32 left = (s32) ((w[3] >> (5 * i)) & 31u) * 60 * padStep();
            const PadRecord *pad = (i < s_PadCount) ? s_Pad[i] : NULL;

            if (owner >= MODE_SEATS)
            {
                owner = -1;
            }
            if (scored && s_Owner[i] >= 0 && (owner < 0 || (owner == s_Owner[i] && left > s_PadLeft[i])))
            {   /* the pad that gave the point: free again, or its player stood on it and took it anew */
                modeSfxAt(modeSound(2), pad);
                scored = 0;
            }
            else if (owner >= 0 && owner != s_Owner[i])
            {
                modeSfxAt(DOOR_LOCK_SFX, pad);
            }
            s_Owner[i] = owner;
            s_PadLeft[i] = left;
        }
    }
    if (scored)
    {
        modeSfx((get_scenario() == SCENARIO_KOTH) ? modeSound(1) : (get_scenario() == SCENARIO_PADS) ? modeSound(2) : modeSound(4));
    }
}

/** radar.c: the modes' dots for the radar, k = 0.. until 0 is returned: King of the Hill's hill (PD's
 * kohRadarExtra: green while free, else the holder's colour), Capture the Flag's flags in their
 * teams' colours - at the base, or on the seat carrying it. `skip`: nothing to draw for this k. */
s32 portModeRadar(s32 k, coord3d *pos, u32 *rgb, s32 *skip)
{
    *skip = 0;
    if (!portModeActive() || !s_Placed || s_HillCount <= 0)
    {
        return 0;
    }
    if (get_scenario() == SCENARIO_KOTH && k == 0)
    {
        *pos = s_Hill[s_HillCur % s_HillCount]->pos;
        pos->y = modePadY(s_Hill[s_HillCur % s_HillCount]);
        *rgb = (s_Holder >= 0) ? modeColour(s_Holder) : modeRadarNeutral();
        return 1;
    }
    if (get_scenario() == SCENARIO_PADS && k < s_PadCount)
    {   /* Murk 2026-12-13: "show the pads on the map like we do with the hills" */
        *pos = s_Pad[k]->pos;
        pos->y = modePadY(s_Pad[k]);
        *rgb = (s_Owner[k] >= 0) ? modeColour(s_Owner[k]) : modeRadarNeutral();
        /* Murk 2026-12-14: "make the pads flash on the radar when they're halfway through their
         * counts" - an owned pad with half its count or less to run is 300 ms on, 300 ms off */
        *skip = (s_Owner[k] >= 0 && s_PadLeft[k] * 2 <= padHold() && ((g_GlobalTimer / 18) & 1));
        return 1;
    }
    if (get_scenario() == SCENARIO_CTF && k < CTF_TEAMS)
    {
        const s32 at = s_FlagAt[k];

        if (k >= s_HillCount || s_Hill[k] == NULL)
        {   /* an arena with fewer bases than teams: no pad to read (review 2026-12-15) */
            *skip = 1;
            return 1;
        }
        *skip = !ctfTeamIn(k);
        *rgb = ctfColour(k) | ((at >= 0) ? 0x01000000u : 0u);   /* carried: a solid ring */
        *pos = (at >= 0 && at < getPlayerCount() && g_playerPointers[at] != NULL && g_playerPointers[at]->prop != NULL)
                   ? g_playerPointers[at]->prop->pos : (at == CTF_DROP) ? s_FlagDrop[k] : s_Hill[k]->pos;
        if (at == CTF_DROP)
        {   /* on the floor: flashes, 300 ms on and off, as a pad half through its count */
            *skip |= (g_GlobalTimer / 18) & 1;
        }
        else if (at < 0)
        {
            pos->y = modePadY(s_Hill[k]);
        }
        return 1;
    }
    return 0;
}

/** each view, after the world (lv.c, with the names above players): the marks
 * over the hill / the pads, and this player's line at the top of the view */
Gfx *portModeRender(Gfx *gdl)
{
    /* Murk 2026-12-13: "remove all added HUD for KOTH, CTF and Pad Intentions. Keep the radar
     * additions. Show the Timer in the top middle of the screen when a player is capturing a hill,
     * colour the timer to the team that's holding / capturing" - so the one thing drawn is King of
     * the Hill's hold clock, seconds, in its holder's colour, while a hill is held.
     * CONTESTED (Murk 2026-12-14: "the timer should flash on and off every 300ms when contested";
     * 2026-12-16: "a little slower. (Make it 500ms)"): the clock is stopped, and is shown 500 ms
     * on, 500 ms off (30 of the game's 60 Hz ticks) -
     * the holder's, in its colour, as the hill's, while the holder is still in; with the holder gone the clock
     * has started again and it is the whole hold time in the free hill's green. */
    char text[16];

    if (!portModeActive() || !s_Placed || get_scenario() != SCENARIO_KOTH || s_HillCount <= 0 || (s_Holder < 0 && !s_Contested))
    {
        return gdl;
    }
    if (s_Contested && ((g_GlobalTimer / 30) & 1))
    {
        return gdl;
    }
    snprintf(text, sizeof(text), "%d\n", (int) ((((s_Holder >= 0) ? s_HoldLeft : hillHold()) + 59) / 60));
    return portOverheadLineRender(gdl, viGetViewLeft() + viGetViewWidth() / 2, viGetViewTop() + 10, text,
                                  (s_Holder >= 0) ? modeColour(s_Holder) : modeNeutral());
}
