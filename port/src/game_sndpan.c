/* Stereo panning of positional sound effects (solo only): the listener, the
 * pan for a world position, the per-field re-pan.
 * Moved out of src/game/propobj.c. */

/*---------------------------------------------------------------------

	File		propobj.c

	Comments	Prop Objects code.

  ---------------------------------------------------------------------*/

#include <ultra64.h>
#include "port_util.h" /* portEnv*: cached environment switches */
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <math.h>
#include <PR/libaudio.h>
#include <assets/oddtextures.h>
#include <bondgame.h>
#include <boss.h>
#include <limits.h>
#include <music.h>
#include <memp.h>
#include <snd.h>
#include <gbi_extension.h>
#include "propobj.h"
#include "assets/obseg/text/LpropobjE.h"
#include "bg.h"
#include "bgfog.h"
#include "bondaicommands.h"
#include "bondinv.h"
#include "bondview.h"
#include "chr.h"
#include "chrai.h"
#include "chraction.h"
#include "chrobjdata.h"
#include "explosion.h"
#include "fr.h"
#include "glass.h"
#include "gun.h"
#include "image_bank.h"
#include "lv.h"
#include "language.h"
#include "math_floor.h"
#include "math_asinfacosf.h"
#include "math_atan2f.h"
#include "matrixmath.h"
#include "model.h"
#include "objecthandler.h"
#include "objective_status.h"
#include "player.h"
#include "quaternion.h"
#include "random.h"
#include "stan.h"
#include "stanintersection.h"
#include "tex.h"
#include "textrelated.h"
#include "vtxstore.h"
/* PORT: these declare functions this file called undeclared (implicit int on 64-bit) */
#include "chrObjRandom.h"
#include "debugmenu_handler.h"
#include "dyn.h"
#include "front.h"
#include "loadobjectmodel.h"
#include "othermodemicrocode.h"
#include <string.h>
#include "cartconst.h"     /* CART_ITEMSW: the pickup text's item switch as this cart's table has it */
#include "port_game.h"
#include "game_internal.h"
#include "frametiming.h"   /* portAnimTicks / portLagStep: sub-field smoothing */
#include "cheat.h"         /* cheatIsActive(CHEAT_PORT_UNLOCK_DOORS) - propdoorInteract */
#include "port_hostptr.h"  /* PORT_IS_HOST_ADDR32 - the served monitor scripts' jump targets */
#include "game_internal.h"

/* ---------------------------------------------------------------------------
 * STEREO PANNING of positional sfx (solo only).
 *
 * Vanilla never drives pan from an emitter's position. snd.c starts every
 * voice at soundState->pan == AL_PAN_CENTER plus the bank's static
 * samplePan, and no game code posts AL_SNDP_PAN_EVT, so positional audio is
 * distance ATTENUATION only (sub_GAME_7F053894 -> AL_SNDP_VOL_EVT above).
 * Everything below that was already stereo: port/src/audio_pc.c keeps
 * separate MAIN_L/MAIN_R buses, the envmixer ramps the two channels from
 * independent volume/rate/target triples, and libultrare/audio/env.c turns
 * a pan into an equal-power L/R pair. The only missing piece was a pan
 * value, which is what this block supplies.
 *
 * SOLO ONLY. With two to four viewports there is no single listener: a
 * sound to the left of player 1 is to the right of player 2, and one pair
 * of speakers cannot serve both, so a shared pan would be wrong for
 * everyone but whoever it was computed for. getPlayerCount() >= 2 drops the
 * listener (portSndSetListener below) and every voice stays at the vanilla
 * centre - identical output to before this feature existed.
 * ------------------------------------------------------------------------ */

/* Pan offset at full lateral displacement, out of the 63 that AL_PAN_LEFT /
 * AL_PAN_RIGHT allow either side of AL_PAN_CENTER. Deliberately short of
 * hard panning: a voice that collapses into one speaker as it crosses the
 * screen edge reads as a fault rather than as placement, and GE's own music
 * never pans harder than this. */
#define SND_PAN_SPREAD 48.0f

/* Under this range the direction to an emitter is dominated by its own size
 * and by the camera sitting forward of Bond's chest, so it swings wildly
 * over a step or two for no audible reason; fade the pan back to centre
 * instead. 200 is the engine's own near-field constant - the distance
 * sub_GAME_7F0537B8 subtracts before its sqrt falloff. */
#define SND_PAN_NEARFIELD 200.0f

static coord3d s_SndListenerPos;
static coord3d s_SndListenerRight;
static s32     s_SndListenerValid = 0;

/**
 * Snapshot the listener from the camera that is about to be rendered.
 * Called from bondview.c currentPlayerSetViewToWorldMtxf, the one place the
 * view->world matrix is installed, so the listener always follows what the
 * player is actually looking through - Bond, a cinematic camera, the
 * intro fly-through.
 *
 * The matrix MUST be copied, not held: bondview2.c builds it into
 * g_CurrentPlayer->field_68, which comes from dynAllocateMatrix() - a
 * per-frame display list pool. Keeping the pointer would have the next
 * tick's sound posts read whatever the renderer recycled that memory into.
 *
 * Row 0 is the camera's world-space RIGHT axis and row 3 its world position
 * (matrixmath.c matrix_4x4_set_basis_and_position). View space is +x right:
 * bondview.c transform3Dto2DCoords maps a view point to
 * screen_centre - x/z * k, and z is negative ahead of the camera, so a
 * positive x lands right of centre.
 */
void portSndSetListener(Mtxf *viewToWorld)
{
    if (viewToWorld == NULL || getPlayerCount() >= 2)
    {
        s_SndListenerValid = 0;
        return;
    }

    s_SndListenerRight.x = viewToWorld->m[0][0];
    s_SndListenerRight.y = viewToWorld->m[0][1];
    s_SndListenerRight.z = viewToWorld->m[0][2];

    s_SndListenerPos.x = viewToWorld->m[3][0];
    s_SndListenerPos.y = viewToWorld->m[3][1];
    s_SndListenerPos.z = viewToWorld->m[3][2];

    s_SndListenerValid = 1;
}

/**
 * The pan (AL_PAN_LEFT..AL_PAN_RIGHT, AL_PAN_CENTER when there is nothing
 * to say) for a world position, as heard from the snapshotted listener.
 *
 * The lateral term is the emitter's view-space x divided by its range, i.e.
 * the sine of its azimuth - so a sound directly overhead or directly ahead
 * pans to centre on its own, and one abeam pans fully, without a separate
 * elevation case.
 */
static s32 portSndPanForXYZ(f32 x, f32 y, f32 z)
{
    f32 dx;
    f32 dy;
    f32 dz;
    f32 distance;
    f32 lateral;
    s32 pan;

    if (!s_SndListenerValid)
    {
        return AL_PAN_CENTER;
    }

    dx = x - s_SndListenerPos.x;
    dy = y - s_SndListenerPos.y;
    dz = z - s_SndListenerPos.z;

    distance = sqrtf(dx * dx + dy * dy + dz * dz);
    if (distance < 1.0f)
    {
        return AL_PAN_CENTER; /* on top of the listener: no direction to give */
    }

    lateral = (dx * s_SndListenerRight.x + dy * s_SndListenerRight.y + dz * s_SndListenerRight.z) / distance;

    if (distance < SND_PAN_NEARFIELD)
    {
        lateral *= distance / SND_PAN_NEARFIELD;
    }

    pan = AL_PAN_CENTER + (s32)(lateral * SND_PAN_SPREAD);

    if (pan < AL_PAN_LEFT)
    {
        pan = AL_PAN_LEFT;
    }
    else if (pan > AL_PAN_RIGHT)
    {
        pan = AL_PAN_RIGHT;
    }
    return pan;
}

/**
 * Say where one sound is, if that has changed since we last said it.
 * Shared by the owner-driven post and the per-field re-pan, so both agree
 * on what "unchanged" means.
 */
static void portSndPanPost(ALSoundState *state, const f32 *pos)
{
    s32 pan = portSndPanForXYZ(pos[0], pos[1], pos[2]);

    if ((s32) state->pan != pan)
    {
        sndCreatePostEvent(state, AL_SNDP_PAN_EVT, pan);
    }
}

/**
 * Pan one sound to where it is in the world. Sits beside the distance
 * volume post at every positional call site, and posts exactly the way the
 * volume post does - unconditionally on the state the caller holds.
 *
 * Do NOT try to shortcut this by writing ->pan directly on `state` when it
 * is not yet SOUND_STATE_PLAYING. Every state the callers hand over is a
 * SEQUENCE HEAD, and a head is never the state that owns the voice: a
 * 1200-frame Dam capture found 1200 of 1200 posts landing on a state in
 * SOUND_STATE_INIT, so a "only post to a live voice" gate fires never and
 * a direct write lands on the wrong object. snd.c's event loop is what
 * bridges the two - AL_SNDP_PAN_EVT is deliberately absent from its
 * isEventForSingleSound mask, so a pan event walks the whole chain via
 * link.next and each member applies it, with alSynSetPan reached on
 * whichever one is actually playing. Same as AL_SNDP_VOL_EVT.
 *
 * The unchanged-pan early-out is what keeps the cost down: pan is quantised
 * to 127 steps and a continuous emitter (a door, a truck, the heli) posts
 * every frame, so without it this would be a second event stream beside the
 * volume one that snd.c's GE_TICKHZ deferral exists to bound. The head's
 * own ->pan is written by the handler, which is what makes it a valid
 * "what did we last say" record to compare against.
 */
void portSndApplyPan(ALSoundState *state, coord3d *pos)
{
    if (state == NULL || pos == NULL)
    {
        return;
    }

    /* Record the emitter FIRST, and regardless of whether panning is
     * switched on or the listener is up yet: this is the only time most
     * sounds ever tell us where they are, and portSndPanTick below is what
     * turns that one statement into "keeps following the player". Recording
     * unconditionally also means flipping the option on mid-level takes
     * effect on sounds that are already playing. */
    state->portPanPos[0] = pos->x;
    state->portPanPos[1] = pos->y;
    state->portPanPos[2] = pos->z;
    state->portPanTracked = 1;

    if (!s_SndListenerValid || !portStereoPan())
    {
        return;
    }

    portSndPanPost(state, state->portPanPos);
}

/**
 * Re-pan every live tracked sound against the current listener. Called once
 * a FIELD from lv.c, beside sndFlushDeferredVolumes.
 *
 * This is what makes the panning survive a turn. Nearly every positional
 * sfx is a one-shot whose owner posts its position exactly once, at the
 * moment it starts (`chrobjSndCreatePostEventDefault(sndPlaySfx(...), &pos)`
 * is the shape); only the continuous emitters - doors, trucks, the heli,
 * the AI slots - refresh per frame. Without this pass a guard's death
 * scream is pinned to the ear it began in and stays there while the player
 * spins, which is precisely the "sound stops tracking when I turn" report.
 *
 * Walking snd.c's allocated list rather than a table of our own is what
 * keeps the lifetime honest: a finished sound is unlinked from that list by
 * sndUnlinkClearSound, and a recycled state has portPanTracked cleared by
 * sndSetupSound, so there is nothing here to invalidate or evict.
 *
 * Field-scoped by construction, so it cannot flood the event queue at a
 * raised GE_TICKHZ the way a per-tick pass would, and the unchanged-pan
 * check in portSndPanPost means a player standing still posts nothing.
 */
void portSndPanTick(void)
{
    ALSoundState *state;
    OSIntMask mask;
    s32 guard;

    if (!s_SndListenerValid || !portStereoPan())
    {
        return;
    }

    /* bounded like sndPlayerVoiceHandler's spin net: the list is built by
     * pointer surgery in sndSetupSound, and a walk here must not be what
     * turns a corrupted link into a hang */
    mask = osSetIntMask(OS_IM_NONE); /* the audio thread unlinks ended sounds */
    state = sndGetAllocatedList();
    for (guard = 0; state != NULL && guard < 512; guard++)
    {
        if (state->portPanTracked)
        {
            portSndPanPost(state, state->portPanPos);
        }
        state = (ALSoundState *) state->link.next;
    }
    osSetIntMask(mask);
}

/* ---------------------------------------------------------------------------
 * GE_SNDTRACE=1: one stderr line per sfx start (snd.c sndPlaySfx) and per
 * volume / pan post to a sound started in the same tick, so "which sounds a
 * player's action raised on this machine, and how loud" can be read off a
 * log on a machine with no speakers:
 *   ge: sndtrace t=<g_GlobalTimer> sfx=<id> cur=<player whose tick raised it>
 *       lp=<this machine's seat, -1 offline / seatless> shown=<cur's view is
 *       shown here> <play st=<state> | drop why=<repredict|boot|novoice>>
 *   ge: sndtrace t= post st=<state> vol=<0..32767> | pan=<0..127>
 * The last vol post of a tick is the sound's starting volume (a positional
 * caller posts its distance volume after the start; none = full).
 * Output only: nothing here feeds the sim.
 * ------------------------------------------------------------------------ */
static s32 s_SndTrace = -1;
static const void *s_SndTraceSt[16];
static s32 s_SndTraceT[16];
static s32 s_SndTraceN;

s32 portSndTraceOn(void)
{
    portEnvSet("GE_SNDTRACE", &s_SndTrace);
    return s_SndTrace;
}

void portSndTraceStart(s32 sfx, const void *state, const char *why)
{
    s32 lp = -1;
    s32 shown = 1;
    const s32 cur = get_cur_playernum();

    if (!portSndTraceOn())
    {
        return;
    }
    if (state != NULL)
    {
        s_SndTraceSt[s_SndTraceN & 15] = state;
        s_SndTraceT[s_SndTraceN & 15] = g_GlobalTimer;
        s_SndTraceN++;
        fprintf(stderr, "ge: sndtrace t=%d sfx=%d cur=%d lp=%d shown=%d play st=%p\n", (int) g_GlobalTimer,
                (int) sfx, (int) cur, (int) lp, (int) shown, state);
    }
    else
    {
        fprintf(stderr, "ge: sndtrace t=%d sfx=%d cur=%d lp=%d shown=%d drop why=%s\n", (int) g_GlobalTimer,
                (int) sfx, (int) cur, (int) lp, (int) shown, why);
    }
}

void portSndTracePost(const void *state, s32 type, s32 val)
{
    s32 i;

    if (!portSndTraceOn() || state == NULL || (type != AL_SNDP_VOL_EVT && type != AL_SNDP_PAN_EVT))
    {
        return;
    }
    for (i = 0; i < 16; i++)
    {
        if (s_SndTraceSt[i] == state && s_SndTraceT[i] == g_GlobalTimer)
        {
            fprintf(stderr, "ge: sndtrace t=%d post st=%p %s=%d\n", (int) g_GlobalTimer, state,
                    (type == AL_SNDP_VOL_EVT) ? "vol" : "pan", (int) val);
            return;
        }
    }
}
