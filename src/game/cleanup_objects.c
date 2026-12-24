#include <ultra64.h>

#include <bondtypes.h>
#include "chrai.h"
#include "propobj.h"
#include "cleanup_objects.h"
#include "loadobjectmodel.h"
#include "port_game.h"


/* PORT: read the type field by name, because the N64 idiom (u8)obj[0] only hits it on big-endian.
 * On little-endian it read the wrong byte, missed the PROPDEF_END terminator
 * and freed garbage past the end of the setup. */
#define PDEF_TYPE(o) (((PropDefHeaderRecord *)(o))->type)

#include <stdio.h>
/* Every live setup object whose prop was freed without objFree (on the free
 * list, or reused by another prop: obj->prop dangles - netent.c
 * netentObjLeftPvs did this until 2026-11-02) or whose projectile / embedment
 * pointer is not one of the pools' records - each one objFree would crash on.
 * Run at every stage unload (repair: such an object's prop is dropped, so the
 * unload does not free through it) and per tick with GE_PROJAUDIT=1. */
s32 portObjProjAudit(const char *where, s32 repair)
{
    u32 *o = (u32 *) g_CurrentSetup.propDefs;
    s32 idx = 0, bad = 0;

    if (o == NULL)
    {
        return 0;
    }
    while (PDEF_TYPE(o) != PROPDEF_END)
    {
        const s32 t = PDEF_TYPE(o);
        if (t == PROPDEF_DOOR || t == PROPDEF_PROP || t == PROPDEF_KEY || t == PROPDEF_ALARM || t == PROPDEF_CCTV
            || t == PROPDEF_MAGAZINE || t == PROPDEF_COLLECTABLE || t == PROPDEF_MONITOR || t == PROPDEF_MULTI_MONITOR
            || t == PROPDEF_RACK || t == PROPDEF_AUTOGUN || t == PROPDEF_HAT || t == PROPDEF_AMMO || t == PROPDEF_ARMOUR
            || t == PROPDEF_GAS_RELEASING || t == PROPDEF_VEHICHLE || t == PROPDEF_AIRCRAFT || t == PROPDEF_UNK41
            || t == PROPDEF_GLASS || t == PROPDEF_SAFE || t == PROPDEF_TANK || t == PROPDEF_TINTED_GLASS)
        {
            ObjectRecord *obj = (ObjectRecord *) o;
            s32 onfree = 0;
            if (obj->prop != NULL)
            {
                PropRecord *f;
                s32 n = 0;
                for (f = g_FreeProps; f != NULL && n < 4096; f = f->prev, n++)
                {
                    if (f == obj->prop)
                    {
                        onfree = 1;
                        break;
                    }
                }
            }
            if (onfree)
            {
                bad++;
                fprintf(stderr, "ge: projaudit(%s): setup obj #%d type %d model %d flags %08x: prop %p is on the FREE list - DANGLING\n",
                        where, idx, t, (s32) obj->obj, obj->runtime_bitflags, (void *) obj->prop);
                if (repair)
                {
                    obj->prop = NULL;
                }
            }
            else if (obj->prop != NULL && obj->prop->obj != obj)
            {   /* the prop was freed (and maybe reused) without objFree: obj->prop dangles */
                bad++;
                fprintf(stderr, "ge: projaudit(%s): setup obj #%d type %d model %d flags %08x: prop %p belongs to %p (type %d) - DANGLING\n",
                        where, idx, t, (s32) obj->obj, obj->runtime_bitflags, (void *) obj->prop, (void *) obj->prop->obj,
                        (s32) obj->prop->type);
                if (repair)
                {
                    obj->prop = NULL;
                }
            }
            else if (obj->prop != NULL)
            {
                const u8 *p = (const u8 *) obj->projectile;
                s32 ok = 1;
                if (obj->runtime_bitflags & RUNTIMEBITFLAG_EMBEDDED)
                {
                    ok = p == NULL || (p >= (const u8 *) &g_Embedments[0] && p < (const u8 *) &g_Embedments[EMBEDMENT_ARR_MAX]);
                }
                else if (obj->runtime_bitflags & RUNTIMEBITFLAG_HASPROJECTILE)
                {
                    ok = p >= (const u8 *) &g_Projectiles[0] && p < (const u8 *) &g_Projectiles[PROJECTILES_ARR_MAX];
                }
                if (!ok)
                {
                    bad++;
                    fprintf(stderr, "ge: projaudit(%s): setup obj #%d type %d model %d flags %08x ptr %p - not a pool record\n",
                            where, idx, t, (s32) obj->obj, obj->runtime_bitflags, (void *) p);
                    if (repair)
                    {
                        obj->projectile = NULL;
                        obj->runtime_bitflags &= ~(RUNTIMEBITFLAG_EMBEDDED | RUNTIMEBITFLAG_HASPROJECTILE);
                    }
                }
            }
        }
        idx++;
        o = o + sizepropdef((struct PropDefHeaderRecord *) o);
    }
    return bad;
}

void cleanupObjects(s32 stage)
{
    u32 *obj = (u32)g_CurrentSetup.propDefs;
    portObjProjAudit("unload", 1);

    if (obj)
    {
        while (PDEF_TYPE(obj) != PROPDEF_END)
        {
            switch (PDEF_TYPE(obj))
            {
                case PROPDEF_DOOR:
                case PROPDEF_PROP:
                case PROPDEF_KEY:
                case PROPDEF_ALARM:
                case PROPDEF_CCTV:
                case PROPDEF_MAGAZINE:
                case PROPDEF_COLLECTABLE:
                case PROPDEF_MONITOR:
                case PROPDEF_MULTI_MONITOR:
                case PROPDEF_RACK:
                case PROPDEF_AUTOGUN:
                case PROPDEF_HAT:
                case PROPDEF_AMMO:
                case PROPDEF_ARMOUR:
                case PROPDEF_GAS_RELEASING:
                case PROPDEF_VEHICHLE:
                case PROPDEF_AIRCRAFT:
                case PROPDEF_UNK41:
                case PROPDEF_GLASS:
                case PROPDEF_SAFE:
                case PROPDEF_TANK:
                case PROPDEF_TINTED_GLASS:
                    objFreePermanently((ObjectRecord *)obj, 1);
                    break;
                case PROPDEF_DOOR_SCALE:
                case PROPDEF_GUARD:
                case PROPDEF_LINK:
                case PROPDEF_DEBRIS:
                case PROPDEF_UNK16:
                case PROPDEF_GUARD_ATTRIBUTE:
                case PROPDEF_SWITCH:
                case PROPDEF_TAG:
                case PROPDEF_OBJECTIVE_START:
                case PROPDEF_OBJECTIVE_END:
                case PROPDEF_OBJECTIVE_DESTROY_OBJECT:
                case PROPDEF_OBJECTIVE_COMPLETE_CONDITION:
                case PROPDEF_OBJECTIVE_FAIL_CONDITION:
                case PROPDEF_OBJECTIVE_COLLECT_OBJECT:
                case PROPDEF_OBJECTIVE_DEPOSIT_OBJECT:
                case PROPDEF_OBJECTIVE_PHOTOGRAPH:
                case PROPDEF_OBJECTIVE_NULL:
                case PROPDEF_OBJECTIVE_ENTER_ROOM:
                case PROPDEF_OBJECTIVE_DEPOSIT_OBJECT_IN_ROOM:
                case PROPDEF_OBJECTIVE_COPY_ITEM:
                case PROPDEF_WATCH_MENU_OBJECTIVE_TEXT:
                case PROPDEF_RENAME:
                case PROPDEF_LOCK_DOOR:
                case PROPDEF_SAFE_ITEM:
                case PROPDEF_CAMERAPOS:
                
                    break;
                
            }

            obj =  obj + sizepropdef(obj) ;
        }
    }
}
