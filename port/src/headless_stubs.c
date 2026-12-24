/**
 * Headless-build stubs (GE_HEADLESS=ON: the dedicated server, the regression
 * harness, the sanitizer build): audio_pc.c, video*.c, input_pc.c and the
 * fast3d renderer need SDL3 and are not compiled. The game runs silent with
 * the null renderer. These are the stand-ins that exist ONLY in such a build
 * (strong, because nothing else defines them here); the weak defaults that
 * also serve the no-netplay build are in port_weak_defaults.c.
 */
#include <ultra64.h>
#include "port_video.h"
#include "port_sched.h"
#include "port_host.h"
#include "port_audio.h"
#include "port_textures.h"
#include "port_util.h"
#include <PR/libaudio.h>
#include <stdlib.h>

/* audio_pc.c's thread never exists: no frames are rendered, so waits return
 * at once, and the AL lock is a per-thread cookie exchange with nothing to lock
 * (osSetIntMask in libultra_shim.c). */
void portAudioThreadStart(void)
{
}

s32 portAudioWaitFrames(u32 n)
{
    (void)n;
    return 0;
}

/* GE_HEADLESS_AUDIO=1: run the synthesizer one frame per field, output
 * dropped, so the sound player's events (voice allocation, END, dispose)
 * advance as on a real machine - without it no sfx state ever frees, and a
 * headless sound-state census measures nothing (the sound-leak soaks).
 * portHeadlessAudioFrame is also net.c's GE_REPLAYAUDIO hook: a frame in the
 * middle of a re-prediction replay, where the Windows audio thread can land. */
void portHeadlessAudioFrame(void)
{
    extern u32 g_FrameSize;
    extern Acmd *alAudioFrame(Acmd *cmdList, s32 *cmdLen, s16 *outBuf, s32 outLen);
    static Acmd cmdList[3072 * 4];
    static s16 frameBuf[2048 * 2];
    s32 cmdLen = 0;

    if (g_FrameSize == 0)
    {
        return;
    }
    alAudioFrame(cmdList, &cmdLen, frameBuf, (s32) (g_FrameSize > 2048 ? 2048 : g_FrameSize));
}

void portAudioFieldTick(void)
{
    extern char *getenv(const char *);
    static s32 on = -1;

    portEnvSet("GE_HEADLESS_AUDIO", &on);
    if (on)
    {
        portHeadlessAudioFrame();
    }
}

OSIntMask portAudioIntMask(OSIntMask mask)
{
    static OSIntMask sCurrentMask = OS_IM_ALL;
    OSIntMask prev = sCurrentMask;
    sCurrentMask = mask;
    return prev;
}

s32 portAudioSetOption(const char *key, const char *value)
{
    (void)key; (void)value;
    return 0;
}

/* blood_animation.c evicts CPU-animated textures from the fast3d cache;
 * no renderer, no cache. */
void gfx_texture_cache_delete(const unsigned char *orig_addr)
{
    (void)orig_addr;
}


/* texReset clears the whole fast3d texture cache at every stage load. */
void gfx_texture_cache_clear_c(void)
{
}

/* GE HW pacing: the renderer's per-frame RDP workload; no renderer, all zero. */
#include "../fast3d/gfx_api.h"
struct PortHwLoad g_PortHwLoadLast;

/* roc_hooks.c's voids for the room / part cache (gfx_pc.cpp); no renderer, no cache. */
void gfx_roc_queue_op(int op, int arg, const void *ptr)
{
    (void)op; (void)arg; (void)ptr;
}

/* GE_GFX_STATS tri counters, normally owned by video.c */
u32 ge_dbg0;
u32 ge_dbg1;
u32 ge_dbg2;
/* gfx_sdl3.cpp: the one-shot screenshot the GE_FLASHDBG / GE_MODELDUMP
 * diagnostics set (gunfire.c, model.c); no renderer, nothing to shoot */
int ge_shot_force;

/* sky.c hands fast3d the sky-plane fan vertices via this to embed a G_NOOP
 * sequence marker; no renderer, no marker, just a stable non-zero sequence. */
uint32_t ge_sky_push(int n, const float *x, const float *y, const float *s, const float *t,
                      const float *iw, const float *r, const float *g, const float *b,
                      const float *a, float stmul)
{
    (void)n; (void)x; (void)y; (void)s; (void)t; (void)iw;
    (void)r; (void)g; (void)b; (void)a; (void)stmul;
    return 0;
}

/* midas.ini [display] getters, normally owned by video.c (GE_VIDEO-only).
 * Headless has no midas.ini to read, so return the same compiled-in defaults
 * video.c uses (see s_CfgFixShootThrough/s_CfgDistanceFading/etc. there). */
s32 portFixShootThrough(void)
{
    extern s32 getPlayerCount(void);
    extern s32 portMultiRegime(void);   /* player.c: getPlayerCount() >= 2, or a 1-seat Co-Op */
    extern s32 portHeadlessRule(const char *key);   /* port_weak_defaults.c: the rule store (an online session's) */

    extern s32 bgLevelRoomsShareFloor(void);   /* bg.c: Paradox's overlapping rooms - the fix breaks them (video.c) */

    if (bgLevelRoomsShareFloor())
    {
        return 0;
    }
    return (portMultiRegime()) ? portHeadlessRule("mp_fix_shootthrough") : 0;   /* 0 = video.c's s_CfgFixShootThrough default */
}

s32 portDistanceFadingEnabled(void)
{
    return 0;
}

s32 portTrueEnemyRocketsEnabled(void)
{
    extern s32 portHeadlessRule(const char *key);   /* port_weak_defaults.c: the rule store (default 1, as before) */
    extern s32 port_cheat_cart_owns;                /* cheat.c: slot 28 is the cart's own option there */

    return portHeadlessRule("true_enemy_rockets") && !port_cheat_cart_owns;
}

s32 portAdzyMode(void)
{
    return 0;
}

s32 portVideoScopeSteady(void)
{
    return 0;
}

/* midas.ini [input] mouse_sens_aim, normally owned by input_pc.c (GE_VIDEO-only). */
f32 portInputMouseAimScale(void)
{
    return 1.0f;
}

/* Video/input entry points the shared game + menu code reaches; their real
 * versions live in the GE_VIDEO-only video.c / input_pc.c. */
s32 portHudWideCfg(void)
{
    return -1;
}

void portHudWideAdopt(s32 wide)
{
    (void) wide;
}

/* GE_XHAIR=RRGGBB (test knob): player 1's own crosshair colour, which this
 * machine's userinfo carries online (the kill feed's proof); unset = none */
static s32 headlessXhair(void)
{
    const char *e = getenv("GE_XHAIR");

    return (e != NULL && e[0] != '\0') ? (s32) (strtoul(e, NULL, 16) & 0xFFFFFF) : -2;
}

s32 portPlayerCrosshairOwn(s32 player)
{
    return (player == 0) ? headlessXhair() : -2;
}

s32 portPlayerCrosshairColor(s32 player)
{
    const s32 own = portPlayerCrosshairOwn(player);

    return (own >= -1) ? own : -1;
}

void portPlayerCrosshairSet(s32 player, s32 rgb)
{
    (void) player;
    (void) rgb;
}


void portVideoBindsResetDefaults(void)
{
}

void portVideoKbdDigitalMove(s32 *dx, s32 *dy)
{
    *dx = 0;
    *dy = 0;
}

const char *portInputDeviceBatteryText(s32 dev)
{
    (void) dev;
    return "\n";
}

s32 portInputDeviceFeature(s32 dev, const char *name)
{
    (void) dev;
    (void) name;
    return 0;
}

s32 portInputDeviceModeRaw(s32 dev)
{
    (void) dev;
    return 0;
}

s32 portInputLayoutInUse(s32 dev)
{
    (void) dev;
    return -1;
}

const char *portInputLayoutShown(s32 dev)
{
    (void) dev;
    return "";
}

s32 portInputPadResetDefaults(s32 dev)
{
    (void) dev;
    return 0;
}

void portInputWeaponFired(s32 slot, s32 feel)
{
    (void) slot;
    (void) feel;
}

s32 portRandomBlood(void)
{
    return 0;
}

/* weak: the headless build has no SDL, so no PNG decoder (video_text.c has the real one) */
__attribute__((weak)) s32 portImageLoadPng(const char *path, s32 *w, s32 *h, u8 **rgba)
{
    (void) path;
    *w = 0;
    *h = 0;
    *rgba = NULL;
    return 0;
}
