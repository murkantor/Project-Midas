/* In-level harness: GE_EQUIP, GE_CHEATS, GE_SPAWNWEP, GE_DEBUGPOS and
 * GE_GOTO (walk Bond to a point). Moved out of src/game/lv.c. */

#include <ultra64.h>
#include "port_util.h" /* portEnv*: cached environment switches */
#include <math.h>
#include <os_extension.h>
#include <PR/libaudio.h>
#include <assets/font_dl.h>
#include <deb.h>
#include <memp.h>
#include <music.h>
#include <tlb_manage.h>
#include <fr.h>
#include <snd.h>
#include <ramrom.h>
#include <random.h>
#include <joy.h>
#include <token.h>
#include "debugmenu_handler.h"
#include "lv.h"
#include "language.h"
#include "initcheattext.h"
#include "front.h"
#include "bondinv.h"
#include "player.h"
#include "propobj.h"
#include "cleanup_objects.h"
#include "explosion.h"
#include "chrai.h"
#include "mp_music.h"
#include "initunk_005520.h"
#include "initmttex.h"
#include "glass.h"
#include "image_bank.h"
#include "textrelated.h"
#include "initmenus.h"
#include "cheat.h"
#include "bg.h"
#include "objective.h"
#include "mpmenu.h"
#include "vtxstore.h"
#include "initunk_005450.h"
#include "initobjects.h"
#include "initguards.h"
#include "prop.h"
#include "initexplosioncasing.h"
#include "alloc_window_pieces.h"
#include "initunk_007290.h"
#include "initcheattext.h"
#include "initpathtablelinks.h"
#include "ejectedcartridges.h"
#include "inititemslots.h"
#include "initBondDATA.h"
#include "bondview.h"
#include "bondview_r.h"
#include "initBondDATAdefaults.h"
#include "viewport.h"
#include "stan.h"
#include "gun.h"
#include "debug_camera.h"
#include "mp_music.h"
#include "bgroomtrans.h"
#include "unk_092E50.h"
#include "frametiming.h"
#include "chr.h"
/* PORT: these declare functions this file called undeclared (implicit int on 64-bit) */
#include "cleanup_alarms.h"
#include "music_0D2720.h"
#include "sky.h"
#include "port_game.h"
#include <stdio.h> /* goto-harness progress prints */
#include "harness_game.h"

/* GE_CHEATS=invuln,invis,guns,turbo,rockets,dualzmg - activate cheats
 * shortly after each stage load (needs the player fully spawned). "guns" =
 * all weapons + infinite ammo. "rockets" = Enemy
 * Rockets (every armed guard's weapon becomes a rocket launcher; see
 * true_enemy_rockets in midas.ini for the missing-break fix to this cheat).
 * Uses the cheat menu's own activation entry point so flags, side effects
 * and HUD messages all behave. */
s32 g_PortCheatCountdown = -1;
static s32 g_PortDualZmgCountdown = -1;

static s32 portStrHas(const char *hay, const char *needle)
{
    s32 i, j;
    for (i = 0; hay[i] != '\0'; i++)
    {
        for (j = 0; needle[j] != '\0' && (hay[i + j] | 0x20) == needle[j]; j++)
        {
        }
        if (needle[j] == '\0')
        {
            return 1;
        }
    }
    return 0;
}


/* GE_EQUIP=<item id>: put that weapon in the right hand well after the
 * intro camera (the cheats' 1 s is inside it; equipping there crashed
 * solo_char_load) - a direct way to load any first-person gun model in a
 * headless run. GE_CHEATS=guns owns everything. */
s32 g_PortEquipCountdown = -1;

void portEquipTick(void)
{
    extern void currentPlayerUnEquipWeaponWrapper(enum GUNHAND hand, enum ITEM_IDS weapid);
    const char *eq;

    if (g_PortEquipCountdown < 0)
    {
        return;
    }
    if (g_PortEquipCountdown > 0)
    {
        g_PortEquipCountdown--;
        return;
    }
    g_PortEquipCountdown = -1;
    eq = getenv("GE_EQUIP");
    if (eq != NULL && eq[0] >= '0' && eq[0] <= '9')
    {
        s32 item = 0, k;
        for (k = 0; eq[k] >= '0' && eq[k] <= '9'; k++)
        {
            item = item * 10 + (eq[k] - '0');
        }
        currentPlayerUnEquipWeaponWrapper(GUNRIGHT, (enum ITEM_IDS) item);
        printf("ge: GE_EQUIP: item %d placed in the right hand\n", item);
    }
}

void portCheatTick(void)
{
    const char *e;

    if (g_PortCheatCountdown < 0)
    {
        return;
    }
    if (g_PortCheatCountdown > 0)
    {
        g_PortCheatCountdown--;
        return;
    }
    g_PortCheatCountdown = -1;

    e = getenv("GE_CHEATS");
    if (e == NULL || e[0] == '\0')
    {
        return;
    }
    if (portStrHas(e, "invuln"))
    {
        cheatButtonHandleCheatsTurnedOn(CHEAT_INVINCIBILITY);
    }
    if (portStrHas(e, "invis"))
    {
        cheatButtonHandleCheatsTurnedOn(CHEAT_INVISIBILITY);
    }
    if (portStrHas(e, "guns"))
    {
        cheatButtonHandleCheatsTurnedOn(CHEAT_ALLGUNS);
        cheatButtonHandleCheatsTurnedOn(CHEAT_INFINITE_AMMO);
    }
    if (portStrHas(e, "turbo"))
    {
        cheatButtonHandleCheatsTurnedOn(CHEAT_TURBO_MODE);
    }
    if (portStrHas(e, "rockets"))
    {
        cheatButtonHandleCheatsTurnedOn(CHEAT_ENEMY_ROCKETS);
    }
    if (portStrHas(e, "linemode"))
    {
        cheatButtonHandleCheatsTurnedOn(CHEAT_LINEMODE);
    }
    if (portStrHas(e, "enemyff"))
    {
        cheatButtonHandleCheatsTurnedOn(CHEAT_PORT_ENEMY_FF);
    }
    if (portStrHas(e, "doors"))
    {
        cheatButtonHandleCheatsTurnedOn(CHEAT_PORT_UNLOCK_DOORS);
    }
    if (portStrHas(e, "dualzmg"))
    {
        g_PortDualZmgCountdown = 240; /* stages that start disarmed
                                       * (Archives interrogation) eat an
                                       * immediate equip - re-apply ~4s in */
    }
}

/* GE_CHEATS=rockets needs to be live BEFORE weaponAssignToHome/
 * proplvreset2 build level-start guard weapons, and it needs the same
 * persistent state a real cheat-menu selection sets (g_CheatActivated[]
 * + g_AppendCheatSinglePlayer) so lvlTick's per-tick reapplication below
 * keeps it active for the whole level, not just this first load pass. */
void portCheatApplyLoadTimeSafe(void)
{
    const char *e = getenv("GE_CHEATS");

    {   /* GE_CHEATIDS=27,13: cheat flags by number, for a cart whose scripts
         * read g_CheatActivated[] as its own options (Tournament Edition: 27
         * = Pad Intentions). Only the flag - no stock side effect is run. */
        const char *ids = getenv("GE_CHEATIDS");
        extern char *strchr(const char *, int);   /* include/string.h has none: implicit int cut the pointer on x64 (a list of two ids crashed) */

        while (ids != NULL && *ids != '\0')
        {
            const s32 id = atoi(ids);

            if (id > 0 && id < CHEAT_INVALID)
            {
                g_CheatActivated[id] = TRUE;
            }
            ids = strchr(ids, ',');
            if (ids != NULL)
            {
                ids++;
            }
        }
    }
    {   /* GE_SOUNDTRACK=random | none | one:<n> | multi:<a>,<b>: the SOUNDTRACK page, as a player sets it */
        extern void portSoundtrackHarness(const char *s);
        portSoundtrackHarness(getenv("GE_SOUNDTRACK"));
    }
    {   /* GE_MPCHEATS=2x_hunt_knife,fast_anim: rows of the Multiplayer Cheats
         * page by their mpcheat_ key (port_mpcheats.c), as a player ticks them */
        extern s32 portMpCheatOptionSet(const char *key, s32 v);
        const char *names = getenv("GE_MPCHEATS");

        while (names != NULL && *names != '\0')
        {
            char key[64];
            size_t n = strcspn(names, ",");

            if (n > 0 && n < sizeof(key) - 8)
            {
                memcpy(key, "mpcheat_", 8);
                memcpy(key + 8, names, n);
                key[8 + n] = '\0';
                portMpCheatOptionSet(key, 1);
            }
            names += n;
            if (*names == ',')
            {
                names++;
            }
        }
    }
    if (e == NULL || e[0] == '\0')
    {
        return;
    }
    if (portStrHas(e, "rockets"))
    {
        g_CheatActivated[CHEAT_ENEMY_ROCKETS] = TRUE;
        g_AppendCheatSinglePlayer = TRUE;
        cheatButtonHandleCheatsTurnedOn(CHEAT_ENEMY_ROCKETS);
    }
}

void portDualZmgTick(void)
{
    if (g_PortDualZmgCountdown < 0)
    {
        return;
    }
    if (g_PortDualZmgCountdown > 0)
    {
        g_PortDualZmgCountdown--;
        return;
    }
    g_PortDualZmgCountdown = -1;

    /* weapon-depth test harness: dual ZMGs in hand
     * (bondinv.h / gun.h declare the give+equip API) */
    bondinvAddInvItem(ITEM_UZI);
    bondinvAddDoublesInvItem(ITEM_UZI, ITEM_UZI);
    set_max_ammo_for_cur_player();
    currentPlayerEquipWeaponWrapper(GUNRIGHT, ITEM_UZI);
    currentPlayerEquipWeaponWrapper(GUNLEFT, ITEM_UZI);
}

/* GE_SPAWNWEAPON=<name|modelnum>[:itemnum][,...] (texture test harness):
 * about 2s into the mission, spawn the named weapon/pickup models in a ring
 * around Bond as uncollectable free props (via gunInitProjectileObject, the
 * thrown-item path). Known names are listed below; anything else is taken as a
 * raw PROP model number.
 *
 * Known issue, work parked: the props spawn and register as on screen but draw
 * nothing, probably the same bug as other runtime-created models. */
s32 g_PortSpawnWepCountdown = -1;
static PropRecord *g_PortSpawnWepProps[8];
static s32 g_PortSpawnWepCount = 0;

/* 1Hz tracker: where did the dropped props end up (pos, onscreen, room) */
void portSpawnWepTrace(void)
{
    static s32 tick = 0;
    s32 i;

    if (g_PortSpawnWepCount == 0 || (++tick % 300) != 0)
    {
        return;
    }
    for (i = 0; i < g_PortSpawnWepCount; i++)
    {
        PropRecord *p = g_PortSpawnWepProps[i];
        ObjectRecord *o = p->obj;
        f32 instsize = (o != NULL && o->model != NULL) ? getinstsize(o->model) : -1.0f;
        f32 visfrac = (o != NULL && o->model != NULL) ? chrobjFogVisRangeRelated(p, instsize) : -1.0f;
        printf("ge: spawnweptrace: %d pos=(%.0f,%.0f,%.0f) flags=%x onscreen=%d room0=%d scale=%f instsize=%f visfrac=%f timetoregen=%d\n",
               i, p->pos.x, p->pos.y, p->pos.z, (int)p->flags,
               (p->flags & PROPFLAG_ONSCREEN) != 0, (int)p->rooms[0],
               (o != NULL && o->model != NULL) ? o->model->scale : -1.0f,
               instsize, visfrac, (int)p->timetoregen);
    }
}

void portSpawnWeaponTick(void)
{
    static const struct { const char *name; s32 model; u8 item; } names[] = {
        { "laser",    PROP_CHRLASER, ITEM_LASER },
        { "rcp90",    PROP_CHRFNP90, ITEM_FNP90 },
        { "rcp90mag", PROP_FNP90MAG, ITEM_FNP90 },
        { "proxmine", PROP_CHRPROXIMITYMINE, ITEM_PROXIMITYMINE },   /* armed after ~7 s, once it has settled (Co-Op mine tests) */
    };
    const char *e;
    PropRecord *bondprop;

    if (g_PortSpawnWepCountdown < 0)
    {
        return;
    }
    if (g_PortSpawnWepCountdown > 0)
    {
        g_PortSpawnWepCountdown--;
        return;
    }
    g_PortSpawnWepCountdown = -1;

    e = getenv("GE_SPAWNWEAPON");
    if (e == NULL || e[0] == '\0')
    {
        return;
    }
    bondprop = getCurrentPlayerProp();
    if (bondprop == NULL || bondprop->stan == NULL)
    {
        /* no stan means this is the frontend viewer, not mission Bond, so retry
         * in 1s (dropping now would attach the items to the menu prop at the origin) */
        g_PortSpawnWepCountdown = 60;
        return;
    }

    while (*e != '\0')
    {
        s32 model = -1;
        s32 item = 0;
        s32 k;
        s32 len = 0;

        while (e[len] != '\0' && e[len] != ',')
        {
            len++;
        }
        for (k = 0; k < (s32)(sizeof(names) / sizeof(names[0])); k++)
        {
            s32 n = 0;
            while (names[k].name[n] != '\0' && n < len &&
                   (e[n] | 0x20) == names[k].name[n])
            {
                n++;
            }
            if (names[k].name[n] == '\0' && (n == len || e[n] == ':'))
            {
                model = names[k].model;
                item = names[k].item;
                break;
            }
        }
        if (model < 0 && e[0] >= '0' && e[0] <= '9')
        {
            model = 0;
            for (k = 0; k < len && e[k] >= '0' && e[k] <= '9'; k++)
            {
                model = model * 10 + (e[k] - '0');
            }
        }
        for (k = 0; k < len; k++)
        {
            if (e[k] == ':')
            {
                item = 0;
                for (k++; k < len && e[k] >= '0' && e[k] <= '9'; k++)
                {
                    item = item * 10 + (e[k] - '0');
                }
                break;
            }
        }
        if (model >= 0)
        {
            /* Spawn as a free physical prop like a thrown item
             * (gunInitProjectileObject also activates, shades and registers it
             * in a room, which the chr-drop path skipped).
             * PROPFLAG_UNCOLLECTABLE keeps them on the ground; items line up
             * along +x from Bond, 70 units apart. */
            WeaponObjRecord *w =
                (WeaponObjRecord *)create_new_item_instance_of_model(model, (u8)item);

            if (w != NULL && w->prop != NULL)
            {
                Mtxf mtx;
                Mtxf rotmtx;
                struct coord3d pos;
                struct coord3d vel;

                matrix_4x4_set_identity(&mtx);
                matrix_4x4_set_identity(&rotmtx);
                { /* ring placement: 8 slots around Bond at radius 130 so
                   * some items land in view whatever he faces */
                    f32 ang = (f32)g_PortSpawnWepCount * (M_TAU_F / 8.0f);
                    pos = bondprop->pos;
                    pos.x += sinf(ang) * 130.0f;
                    pos.z += cosf(ang) * 130.0f;
                    pos.y += 20.0f;
                }
                vel.x = 0.0f;
                vel.y = 0.0f;
                vel.z = 0.0f;
                w->flags |= PROPFLAG_UNCOLLECTABLE;
                gunInitProjectileObject((ObjectRecord *)w, &pos, bondprop->stan,
                                        &mtx, &vel, &rotmtx, bondprop);
                if (item == ITEM_PROXIMITYMINE)
                {   /* a thrown mine's arming count (chrobjWeaponTick: armed at 1) */
                    w->timer = 400;
                }
                else if (g_PortSpawnWepCount < 8)   /* not a mine: it goes off and is freed (the trace would read it) */
                {
                    g_PortSpawnWepProps[g_PortSpawnWepCount++] = w->prop;
                }
            }
            printf("ge: spawnweapon: model %d item %d -> %s\n",
                   model, item, (w != NULL && w->prop != NULL) ? "spawned" : "FAILED");
        }
        e += len;
        if (*e == ',')
        {
            e++;
        }
    }
}

/* GE_DEBUGPOS=1: the leftover "testing man pos" debug overlay (room id,
 * x/y/z, compass aim angle across the top of the view). */
void portDebugPosApply(void)
{
    const char *e = getenv("GE_DEBUGPOS");
    if (e != NULL && e[0] != '\0' && e[0] != '0')
    {
        set_debug_testingmanpos_flag(TRUE);
    }
}

/* GE_GOTO="x,y,z" (test harness): steer Bond in a straight line to a position,
 * turning toward it, walking when roughly facing it, and stopping inside the
 * arrival radius. The stick values set here are injected on pad 0 by
 * input_pc.c's portInputPadMerge; indoor routes would need the guard pad graph
 * instead. */
s32 g_PortGotoActive = 0;
s32 g_PortGotoStickX = 0;
s32 g_PortGotoStickY = 0;

void portGotoTick(void)
{
    static s32 state = -2; /* -2 unparsed, -1 off, 0 steering, 1 arrived */
    static f32 tx, ty, tz;
    static s32 dbgtick;
    PropRecord *p;
    f32 dx, dz, dist, want, err;

    if (state == -2)
    {
        const char *e = getenv("GE_GOTO");
        state = -1;
        if (e != NULL && e[0] != '\0' && sscanf(e, "%f,%f,%f", &tx, &ty, &tz) == 3)
        {
            state = 0;
        }
    }
    if (state != 0)
    {
        return;
    }

    p = getCurrentPlayerProp();
    if (p == NULL)
    {
        return;
    }

    dx = tx - p->pos.x;
    dz = tz - p->pos.z;
    dist = sqrtf(dx * dx + dz * dz);

    if (dist < 50.0f)
    {
        state = 1;
        g_PortGotoActive = 0;
        g_PortGotoStickX = 0;
        g_PortGotoStickY = 0;
        fprintf(stderr, "ge: goto ARRIVED t=%d wall=%.0f (%.0f %.0f %.0f) dist=%.1f\n",
                g_GlobalTimer, (f32) osGetCount() / 46875.0f,
                p->pos.x, p->pos.y, p->pos.z, dist);
        fflush(stderr);
        return;
    }

    /* same angle convention as the spawn look: theta_deg = (TAU - atan2(x,z)) * 360/TAU */
    want = 360.0f - (atan2f(dx, dz) * 360.0f / 6.2831855f);
    err = want - g_CurrentPlayer->vv_theta;
    while (err > 180.0f)  { err -= 360.0f; }
    while (err < -180.0f) { err += 360.0f; }

    g_PortGotoStickX = (s32) (err * 2.0f);
    if (g_PortGotoStickX > 60)  { g_PortGotoStickX = 60;  }
    if (g_PortGotoStickX < -60) { g_PortGotoStickX = -60; }
    g_PortGotoStickY = (err < 30.0f && err > -30.0f) ? 70 : 0;
    g_PortGotoActive = 1;

    if ((dbgtick++ % 60) == 0)
    {
        fprintf(stderr, "ge: goto dist=%.0f err=%.0f pos=(%.0f %.0f)\n",
                dist, err, p->pos.x, p->pos.z);
        fflush(stderr);
    }
}

/* GE_POSLOG=<n> (test harness): every n-th pass, each player's position -
 * what moves a player (a lift, a teleport, a fall) shows up as numbers in the
 * log without a screen. */
static void portPosLogTick(void)
{
    static s32 every = -1;
    static u32 passes[MAX_PLAYER_COUNT];
    const s32 pn = get_cur_playernum();

    if (every < 0)
    {
        const char *e = getenv("GE_POSLOG");
        every = (e != NULL && e[0] != '\0') ? atoi(e) : 0;
    }
    if (every <= 0 || pn < 0 || pn >= MAX_PLAYER_COUNT || g_CurrentPlayer == NULL || g_CurrentPlayer->prop == NULL)
    {
        return;
    }
    if (passes[pn]++ % (u32) every == 0)
    {
        const PropRecord *p = g_CurrentPlayer->prop;
        /* the body's chr number and slot too: a cart's scripts name the players
         * by both (Tournament Edition: chrs F9..FC, g_ChrSlots[0..3]), so every
         * machine of a netgame must print the same pair for a seat */
        printf("ge: poslog: player %d pass %u pos (%.1f, %.1f, %.1f) body chr %d slot %d room %d\n", (int) pn + 1,
               (unsigned) passes[pn] - 1, (double) p->pos.x, (double) p->pos.y, (double) p->pos.z,
               (p->chr != NULL) ? (int) p->chr->chrnum : -1, (p->chr != NULL && g_ChrSlots != NULL) ? (int) (p->chr - g_ChrSlots) : -1,
               (int) g_CurrentPlayer->curRoomIndex);
    }
}

/* GE_MINETEST="<mines>[,<pass>[,<seat>]]" (test harness, never midas.ini): at
 * player <seat>'s (default 0 = player 1) <pass>-th tick (default 300) give remote mines (<mines> of them) and the
 * detonator and put the mines in the right hand, then log every change of the
 * right hand's weapon / magazine / held mines / trigger / gun state - the
 * proof of [input] mine_switch_on_trigger (docs/port/mine-auto-switch.md).
 * Drive the trigger and A+B with GE_PADBTN (libultra_shim.c). Called from
 * each player's tick (bondview2.c), so a host runs it for a remote seat too. */
void portMineTestTick(void)
{
    extern void currentPlayerUnEquipWeaponWrapper(enum GUNHAND hand, enum ITEM_IDS weapid);
    extern void add_ammo_to_weapon(ITEM_IDS weapon, s32 ammo);
    extern s32 get_ammo_count_for_weapon(ITEM_IDS weapon);
    static s32 mines = -2, at = 300, seat = 0;
    static u32 passes;   /* the seat's ticks with time in them */
    static s32 last[5] = { -1, -1, -1, -1, -1 };
    s32 now[5];
    s32 k, changed = 0;

    if (mines == -2)
    {
        const char *e = getenv("GE_MINETEST");

        mines = -1;
        if (e != NULL && e[0] != '\0')
        {
            mines = 0;
            sscanf(e, "%d,%d,%d", &mines, &at, &seat);
        }
    }
    if (mines < 0 || get_cur_playernum() != seat || g_CurrentPlayer == NULL || g_CurrentPlayer->prop == NULL)
    {
        return;
    }
    if (g_ClockTimer <= 0)
    {
        return;
    }
    passes++;
    if (passes == (u32) at)
    {
        if (!bondinvHasInvItem(ITEM_REMOTEMINE))
        {
            bondinvAddInvItem(ITEM_REMOTEMINE);
        }
        if (!bondinvHasInvItem(ITEM_TRIGGER))
        {
            bondinvAddInvItem(ITEM_TRIGGER);
        }
        add_ammo_to_weapon(ITEM_REMOTEMINE, mines);
        currentPlayerUnEquipWeaponWrapper(GUNRIGHT, ITEM_REMOTEMINE);
        printf("ge: minetest: p%d pass %u gave %d remote mines + detonator, option=%d\n", (int) seat, (unsigned) passes, mines,
               (int) portMineSwitchOnTrigger());
    }
    if (passes < (u32) at)
    {
        return;
    }
    now[0] = g_CurrentPlayer->hands[GUNRIGHT].weaponnum;
    now[1] = g_CurrentPlayer->hands[GUNRIGHT].weapon_ammo_in_magazine;
    now[2] = get_ammo_count_for_weapon(ITEM_REMOTEMINE);
    now[3] = g_CurrentPlayer->trigger_down != 0;
    now[4] = g_CurrentPlayer->hands[GUNRIGHT].weapon_action_state;
    for (k = 0; k < 5; k++)
    {
        changed |= (now[k] != last[k]);
        last[k] = now[k];
    }
    if (changed)
    {
        printf("ge: minetest: p%d pass %u weapon=%d%s mag=%d held=%d trigger=%d state=%d\n", (int) seat, (unsigned) passes, now[0],
               (now[0] == ITEM_REMOTEMINE) ? " (remote mine)" : (now[0] == ITEM_TRIGGER) ? " (detonator)" : "",
               now[1], now[2], now[3], now[4]);
    }
}

/** lvlRender calls this once in each player's pass, after the world is drawn. */
void portHarnessPassTick(void)
{
    portCheatTick(); /* GE_CHEATS one-shot, player context live here */
    portEquipTick();
    portDualZmgTick();
    portSpawnWeaponTick(); /* GE_SPAWNWEAPON pickup drops */
    portSpawnWepTrace();
    portGotoTick();  /* GE_GOTO test-man steering */
    portPosLogTick(); /* GE_POSLOG */
}
