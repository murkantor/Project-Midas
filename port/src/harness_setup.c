/* Setup-file diagnostics run after a stage load: the cross-reference lint,
 * the waypoint check and GE_PROPDUMP. Moved out of src/game/prop.c. */

#include <ultra64.h>
#include "port_util.h" /* portEnv*: cached environment switches */
#include <memp.h>
#include <stddef.h> /* offsetof - the weapon-alias contract pin */
#include <stdio.h>  /* portLintSetup reports */
#include <stdlib.h> /* malloc - portRestoreSetupRegion snapshots */
#include <string.h>
#include "game/mp_weapon.h"
#include "game/bondview_r.h"
#include "bg.h"
#include "bondview_r.h"
#include "chr.h"
#include "chrai.h"
#include "chraction.h"
#include "propobj.h"
#include "inititemslots.h"
#include "initobjects.h"
#include "initpathtablesomething.h"
#include "limits.h"
#include "loadobjectmodel.h"
#include "language.h"
#include "math_atan2f.h"
#include "matrixmath.h"
#include "mp_weapon.h"
#include "ob.h"
#include "objective.h"
#include "objective_status.h"
#include "objecthandler.h"
#include "player.h"
#include "prop.h"
#include "stan.h"
#include "model.h"
#include "token.h"
/* PORT: these declare functions this file called undeclared (implicit int on 64-bit) */
#include "bondinv.h"
#include "cheat.h"
#include "deb_loadallmodels.h"
#include "front.h"
#include "initguards.h"
#include "initunk_005520.h"
#include "lv.h"
#include "port_game.h"
#include "chrobjdata.h" /* PORT_PROP_RECORDS_CAP */
#include "harness_game.h"

/* Load-time setup lint: byte-swapped or garbled setup data shows up as
 * references that don't resolve, so check them once per stage load and log one
 * line per problem. No output means the setup's cross-references are sound. */
void portLintSetup(void)
{
    s32 bad = 0;

    { /* Weapon props are read through ChrRecord, so act_attack.attack_item must
       * overlay WeaponObjRecord.weaponnum. Keep this pinned at compile time (it
       * has drifted before, see bondtypes.h). */
        typedef char portAliasContract[
            (offsetof(ChrRecord, act_attack.attack_item)
             == offsetof(WeaponObjRecord, weaponnum)) ? 1 : -1];
    }
    s32 padcount = 0;
    s32 index;
    PropDefHeaderRecord *phead;
    struct PadRecord *pad;
    struct BoundPadRecord *vol;

    if (g_CurrentSetup.pads != NULL)
    {
        for (pad = g_CurrentSetup.pads; pad->plink != NULL; pad++)
        {
            if (pad->stan == NULL || ((StandTile *) pad->stan)->id == 0)
            {
                /* Pad with no (or a zeroed) floor tile: find a tile from the
                 * pad's position like the padrc fallback does, then walk back
                 * toward the pad so it ends up under or near it. A wrong but
                 * real nearby tile beats crashes or spawning into the void; the
                 * lint line still reports the bad data. */
                const char *why = (pad->stan == NULL) ? "no stan" : "ZERO-TILE stan";
                coord3d fixpos;
                fixpos.f[0] = pad->pos.f[0];
                fixpos.f[1] = pad->pos.f[1];
                fixpos.f[2] = pad->pos.f[2];
                pad->stan = sub_GAME_7F0AFB78(&fixpos.f[0], &fixpos.f[1], &fixpos.f[2], 0);

                if (pad->stan != NULL)
                {
                    StandTile *walked = (StandTile *) pad->stan;
                    f32 dx, dy, dz;
                    if (walkTilesBetweenPoints_NoCallback(&walked, fixpos.f[0], fixpos.f[2],
                                                          pad->pos.f[0], pad->pos.f[2]) && walked != NULL
                        && walked->id != 0)
                    {
                        pad->stan = walked;
                    }
                    dx = fixpos.f[0] - pad->pos.f[0];
                    dy = fixpos.f[1] - pad->pos.f[1];
                    dz = fixpos.f[2] - pad->pos.f[2];
                    fprintf(stderr,
                            "ge: setup lint: pad %d (%s) %s - FIXED room=%d moved=%.0f pos=(%.0f %.0f %.0f)\n",
                            (s32) (pad - g_CurrentSetup.pads), pad->plink, why,
                            getTileRoom((StandTile *) pad->stan),
                            sqrtf(dx * dx + dy * dy + dz * dz),
                            pad->pos.f[0], pad->pos.f[1], pad->pos.f[2]);
                }
                else
                {
                    fprintf(stderr, "ge: setup lint: pad %d (%s) %s - UNRESOLVED\n",
                            (s32) (pad - g_CurrentSetup.pads), pad->plink, why);
                }
                if (pad->stan == NULL)
                {
                    bad++;
                }
            }

            padcount++;
        }
    }

    if (g_CurrentSetup.boundpads != NULL)
    {
        for (vol = g_CurrentSetup.boundpads; vol->plink != NULL; vol++)
        {
            if (vol->stan == NULL || ((StandTile *) vol->stan)->id == 0)
            {
                coord3d fixpos;
                fixpos.f[0] = vol->pos.f[0];
                fixpos.f[1] = vol->pos.f[1];
                fixpos.f[2] = vol->pos.f[2];
                vol->stan = sub_GAME_7F0AFB78(&fixpos.f[0], &fixpos.f[1], &fixpos.f[2], 0);

                if (vol->stan != NULL)
                {
                    StandTile *walked = (StandTile *) vol->stan;
                    if (walkTilesBetweenPoints_NoCallback(&walked, fixpos.f[0], fixpos.f[2],
                                                          vol->pos.f[0], vol->pos.f[2]) && walked != NULL
                        && walked->id != 0)
                    {
                        vol->stan = walked;
                    }
                }

                fprintf(stderr, "ge: setup lint: boundpad %d (%s) has no/zero stan%s\n",
                        (s32) (vol - g_CurrentSetup.boundpads), vol->plink,
                        (vol->stan != NULL) ? " - FIXED via position finder" : " - UNRESOLVED");
                if (vol->stan == NULL)
                {
                    bad++;
                }
            }
        }
    }

    phead = (PropDefHeaderRecord *) g_CurrentSetup.propDefs;
    index = 0;

    if (phead != NULL)
    {
        while (phead->type != PROPDEF_END)
        {
            switch (phead->type)
            {
                case PROPDEF_GUARD:
                {
                    GuardRecord *g = (GuardRecord *) phead;

                    if (g->Data == NULL)
                    {
                        fprintf(stderr, "ge: setup lint: guard %d (chrnum %d, pad %d) did not spawn\n",
                                index, (s16) g->chrnum, g->PadID);
                        bad++;
                    }

                    if (g->chrpreset1 != 0xFFFF && chrFindByLiteralId((s16) g->chrpreset1) == NULL)
                    {
                        fprintf(stderr, "ge: setup lint: guard %d (chrnum %d) chrpreset %d resolves to no chr\n",
                                index, (s16) g->chrnum, (s16) g->chrpreset1);
                        bad++;
                    }

                    if (g->Preset != 0xFFFF && isNotBoundPad(g->Preset) && g->Preset >= padcount)
                    {
                        fprintf(stderr, "ge: setup lint: guard %d (chrnum %d) pad preset %d out of range (%d pads)\n",
                                index, (s16) g->chrnum, g->Preset, padcount);
                        bad++;
                    }
                    break;
                }

                case PROPDEF_OBJECTIVE_START:
                case PROPDEF_WATCH_MENU_OBJECTIVE_TEXT:
                {
                    /* both layouts share the header/menu/reserved/text head */
                    struct objective_entry *o = (struct objective_entry *) phead;
                    u8 *txt = (o->text != 0) ? langGet(o->text) : NULL;

                    if (o->text == 0 || txt == NULL || txt[0] == '\0')
                    {
                        fprintf(stderr, "ge: setup lint: %s %d text id 0x%04x unresolved\n",
                                (phead->type == PROPDEF_OBJECTIVE_START) ? "objective" : "watchtext",
                                index, o->text);
                        bad++;
                    }
                    break;
                }
            }

            phead = (PropDefHeaderRecord *) (((u32 *) phead) + sizepropdef(phead));
            index++;
        }
    }

    if (bad != 0)
    {
        fprintf(stderr, "ge: setup lint: %d issue(s) above\n", bad);
        fflush(stderr);
    }
}

void portDbgCheckWp(const char *tag)
{
    f32 v[5];
    s32 bad = 0;
    s32 first = -1;
    s32 last = -1;
    s32 i;

    if (g_CurrentSetup.pathwaypoints == NULL)
    {
        return;
    }
    for (i = 0; g_CurrentSetup.pathwaypoints[i].padID != -1 && i < 1000; i++)
    {
        if ((u32) g_CurrentSetup.pathwaypoints[i].padID > 4096u)
        {
            bad++;
            last = i;
            if (first < 0)
            {
                first = i;
            }
        }
    }
    v[0] = (f32) g_CurrentSetup.pathwaypoints[67].padID;
    v[1] = (f32) bad;
    v[2] = (f32) first;
    v[3] = (f32) last;
    v[4] = (f32) i;
    ge_dbg_vec(tag, v, 5);
}

/* GE_PROPDUMP=1 (triage F5): one line per positioned prop after a stage load -
 * index, type, model id, pad, world position and damage capacity. Finding the
 * thing to shoot at was the blocker for testing F5.2/F5.3 headlessly; the CCTV
 * probe solved that for cameras and this generalises it. */
void portPropDump(void)
{
    PropDefHeaderRecord *phead;
    s32 index = 0;

    if (getenv("GE_PROPDUMP") == NULL || g_CurrentSetup.propDefs == NULL)
    {
        return;
    }

    phead = g_CurrentSetup.propDefs;

    while (phead->type != PROPDEF_END)
    {
        /* Every ObjectRecord-shaped propdef is handled, not a hand-picked
         * subset, because a misplaced air vent was hiding under a type the
         * subset skipped. DOOR/GLASS/TAG carry the same header. */
        switch (phead->type)
        {
            case PROPDEF_DOOR:
            case PROPDEF_PROP:
            case PROPDEF_KEY:
            case PROPDEF_ALARM:
            case PROPDEF_AMMO:
            case PROPDEF_ARMOUR:
            case PROPDEF_GAS_RELEASING:
            case PROPDEF_MAGAZINE:
            case PROPDEF_COLLECTABLE:
            case PROPDEF_RACK:
            case PROPDEF_MONITOR:
            case PROPDEF_MULTI_MONITOR:
            case PROPDEF_AUTOGUN:
            case PROPDEF_HAT:
            case PROPDEF_CCTV:
            case PROPDEF_GLASS:
            case PROPDEF_TINTED_GLASS:
            case PROPDEF_SAFE:
            {
                ObjectRecord *obj = (ObjectRecord *) phead;

                printf("ge: prop %3d type=%2d model=%3d pad=%5d room=%3d cap=%.1f flags=%08x pos=(%.0f,%.0f,%.0f)%s\n",
                       index, obj->type, obj->obj, obj->pad,
                       (obj->prop != NULL) ? (s32) obj->prop->rooms[0] : -1,
                       obj->damage, (u32) obj->flags,
                       (obj->prop != NULL) ? obj->prop->pos.f[0] : 0.0f,
                       (obj->prop != NULL) ? obj->prop->pos.f[1] : 0.0f,
                       (obj->prop != NULL) ? obj->prop->pos.f[2] : 0.0f,
                       (obj->prop != NULL) ? "" : " NO-PROP");
                if (phead->type == PROPDEF_COLLECTABLE)
                {   /* the weapon it is NOW (an MP slot number 0xF0+n has been resolved by the load) */
                    printf("ge: prop %3d   weapon item=%d\n", index, (int) (s8) ((WeaponObjRecord *) phead)->weaponnum);
                }
                if (phead->type == PROPDEF_AMMO)
                {   /* what the crate holds: ammo type = quantity */
                    MultiAmmoCrateRecord *crate = (MultiAmmoCrateRecord *) phead;
                    s32 a;

                    printf("ge: prop %3d   ammo", index);
                    for (a = 0; a < AMMOTYPE_GLOBAL_MAX; a++)
                    {
                        if (crate->slots[a].quantity > 0)
                        {
                            printf(" type%d=%d", (int) (a + 1), (int) crate->slots[a].quantity);
                        }
                    }
                    printf("\n");
                }
                break;
            }
        }

        phead = (PropDefHeaderRecord *) (((u32 *) phead) + sizepropdef(phead));
        index++;
    }
}
