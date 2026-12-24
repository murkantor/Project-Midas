/* Co-Op exit cinematics: which player Bond is, what he holds, and where the
 * other players stand while the script walks him.
 * Moved out of src/game/chrai.c. */

#include "chrai.h"
#include "bg.h"
#include "bgfog.h"
#include "bondinv.h"
#include "bondview.h"
#include "cheat.h"
#include "chr.h"
#include "chraction.h"
#include "chraidata.h"
#include "file.h"
#include "gun.h"
#include "initanitable.h"
#include "language.h"
#include "loadobjectmodel.h"
#include "lv.h"
#include "math_atan2f.h"
#include "math_ceil.h"
#include "math_floor.h"
#include "model.h"
#include "mp_music.h"
#include "objecthandler.h"
#include "objective_status.h"
#include "player.h"
#include "propobj.h"
#include "stan.h"
#include <assert.h>
#include <bondaicommands.h>
#include <bondgame.h>
#include <bondtypes.h>
#include <boss.h>
#include <limits.h>
#include <music.h>
#include <random.h>
#include <snd.h>
#include <ultra64.h>
#include "port_game.h"
#include "game_internal.h"


/* CO-OP: AI_BondEquipItem / AI_BondEquipItemCinema pick the gun Bond holds in
 * an exit cinematic (Facility: a PP7 when he holds none of its list; Dam:
 * unarmed for the jump). Solo builds Bond's body at the exit camera with the
 * hand's item (solo_char_load); in Co-Op the body is a chr all game and its
 * third-person gun is only rebuilt by the gun's raise, which the script's
 * bond_hide_weapons and the frozen tick never let run - so the body kept the
 * old gun, or held nothing after fists (Murk, online: "Bond on the client had
 * no weapon in hand on the exit cutscene"). Hold the item now, as a respawn /
 * the net replica equip does; the left hand empties. */
void portCoopBodyHoldItem(s32 item)
{
    ChrRecord *chr;
    s32 h;

    if (!portCoopActive() || g_CurrentPlayer == NULL || g_CurrentPlayer->prop == NULL
        || (chr = g_CurrentPlayer->prop->chr) == NULL || chr->model == NULL)
    {
        return;
    }
    for (h = 0; h < 2; h++)
    {
        const s32 want = (h == GUNRIGHT) ? item : ITEM_UNARMED;

        if (chr->weapons_held[h] != NULL && chr->weapons_held[h]->obj != NULL)
        {
            if (want != ITEM_UNARMED && chr->weapons_held[h]->obj->obj == getPropForHeldItem(want))
            {
                continue;   /* already in hand */
            }
            objFreePermanently(chr->weapons_held[h]->obj, 1);
        }
        chr->weapons_held[h] = NULL;
        if (want != ITEM_UNARMED && (s32) getPropForHeldItem(want) >= 0)
        {
            something_with_generating_object(chr, getPropForHeldItem(want), want,
                                             (h == GUNRIGHT) ? 0 : PROPFLAG_WEAPON_LEFTHANDED, NULL, NULL);
        }
    }
}

