/**
 * Weak defaults: what a build without video.c / input_pc.c (GE_HEADLESS, or
 * no GE_VIDEO) or without the netplay layer (GE_NETPLAY=OFF) links in place of the real functions. Every function
 * here has a strong definition in the file its comment names; the weak one is
 * used only when that file is not in the build.
 *
 * Moved out of libultra_shim.c, which is the libultra replacement only.
 * headless_stubs.c holds the stubs that exist ONLY in a headless build (and
 * would clash with video.c / audio_pc.c / gfx_pc.cpp otherwise).
 *
 * A weak default links silently if its strong twin is renamed: when changing
 * a signature in video.c or input_pc.c, change it here too.
 */
#include <string.h>
#include "port_util.h"
#include <stdio.h>
#include <stdlib.h>

#include <ultra64.h>
#include "port_video.h"
#include "port_sched.h"
#include "port_host.h"
#include "port_audio.h"
#include "port_textures.h"
#include "port_libultra.h"
#include "joy.h"        /* JOY_SEATS: the virtual pad bank */
#include "game/file.h"

/* port_console.c: same output as the fprintf(stderr, ...) this replaced,
 * plus a silent copy in the tilde console ring (spec section 7). */
extern void portConLogf(const char *fmt, ...);

/**
 * Weak default: no events to pump until the fake scheduler links its strong
 * definition. With the no-op, BLOCK recv on an empty queue returns -1
 * immediately — honest "nothing will ever arrive" for the phase-2 scaffold.
 */
/* no window, no message box: a headless build has said it on stderr already */
__attribute__((weak)) void portShowErrorBox(const char *title, const char *text)
{
    (void) title;
    (void) text;
}

__attribute__((weak)) void portPumpEvents(void)
{
}

/**
 * Weak defaults for the game's widescreen hooks (headless / no video):
 * factor 1.0 = authentic 4:3, scene flag ignored. video.c overrides both.
 */
__attribute__((weak)) f32 portWideFactor(void)
{
    return 1.0f;
}

__attribute__((weak)) void portSetSceneWide(s32 wide)
{
    (void)wide;
}

__attribute__((weak)) void portSetSceneMp(s32 mp)
{
    (void)mp;
}

__attribute__((weak)) int portHitchMs(void)   /* hitchlog.c: renderer builds only */
{
    return 0;
}

__attribute__((weak)) void portHitchSetMs(int ms)
{
    (void) ms;
}

__attribute__((weak)) s32 portInputPadLookYP1(void)   /* input_pc.c: no pads headless */
{
    return 0;
}

__attribute__((weak)) s32 portWatchStatic(void)   /* video.c: [display] watch_static, vanilla on */
{
    return 1;
}

__attribute__((weak)) s32 portFastPause(void)   /* video.c: [display] fast_pause, vanilla off */
{
    return 0;
}

__attribute__((weak)) s32 portArmorHud(void)   /* video.c: [display] armor_hud, vanilla off */
{
    return 0;
}

__attribute__((weak)) s32 portWeaponFov(void)   /* video.c: [display] weapon_fov, vanilla off (Match View) */
{
    return 0;
}

__attribute__((weak)) void portConsoleSpace(s32 *w, s32 *h)   /* video.c: the console's 2D space */
{
    *w = 640;
    *h = 480;
}

__attribute__((weak)) void portSetScenePillar(s32 on)   /* video.c: the MP pillarbox frame flag */
{
    (void) on;
}

__attribute__((weak)) f32 portFrameWideFactor(void)
{
    return 1.0f;
}

/** Weak default: no per-viewport MP pin headless (quadrants keep the old
 *  anamorphic/identity aim math); video.c overrides. */
__attribute__((weak)) s32 portMpPinActive(void)
{
    return 0;
}

/** Weak defaults: no player windows headless (fr.c, lv.c, bondview2.c);
 *  video.c overrides all three. */
__attribute__((weak)) s32 portPlayerWindowsActive(void)
{
    return 0;
}

__attribute__((weak)) void portPlayerViewRectSet(s32 player, s32 x, s32 y, s32 w, s32 h)
{
    (void) player; (void) x; (void) y; (void) w; (void) h;
}

__attribute__((weak)) f32 portPlayerWindowWideFactor(s32 player, f32 base)
{
    (void) player; (void) base;
    return 0.0f;
}

/** Weak default: a seatless machine has no raw devices headless (input_pc.c
 * reads them; port_specinput.h) - the spectator menu takes the N64 pad */
__attribute__((weak)) void portInputSpecRead(u32 *pad, f32 axes[6], u32 *keys, f32 *mdx, f32 *mdy)
{
    s32 i;

    *pad = 0;
    *keys = 0;
    *mdx = 0.0f;
    *mdy = 0.0f;
    for (i = 0; i < 6; i++)
    {
        axes[i] = 0.0f;
    }
}

/** Weak default: no stick X/Y overlay headless; input_pc.c overrides. */
__attribute__((weak)) s32 portInputShowInput(void)
{
    return 0;
}

/** Weak default: no mouse headless; input_pc.c overrides (per-tick transfer
 *  of the accumulated poll motion - joy.c joyConsumeSamplesWrapper). */
__attribute__((weak)) void portInputMouseTickConsume(void)
{
}

/** Weak default: pak on every pad headless; input_pc.c overrides per player. */
__attribute__((weak)) s32 portInputPakPresent(s32 slot)
{
    (void) slot;
    return 1;
}

/** Weak default: retail LODs headless; video.c overrides from midas.ini. */
__attribute__((weak)) s32 portHighLod(void)
{
    return 0;
}

/** Weak default: no FPS/TPS overlay headless; video.c overrides. */
__attribute__((weak)) s32 portVideoShowFps(void)
{
    return 0;
}

/** Weak default: nothing extra unlocked headless; video.c overrides from midas.ini. */
__attribute__((weak)) s32 portUnlockAll(void)
{
    return 0;
}

/** Weak default: pause pillarbox on (the shipped look); video.c overrides. */
/** Weak default: no mouse headless, so Auto-Aim is never blocked; video.c overrides. */
__attribute__((weak)) s32 portMouseBlocksAutoAim(s32 player)
{
    (void) player;
    return 0;
}

/** Weak defaults: every Classic Mode part on headless, as with no ini; video.c overrides. */
__attribute__((weak)) s32 portClassicPart(s32 i)
{
    (void) i;
    return 1;
}

__attribute__((weak)) s32 portClassicHitches(void)
{
    return 1;
}

/** Weak default: no classic pillars headless; video.c overrides. */
__attribute__((weak)) s32 portClassicPillars(void)
{
    return 0;
}

__attribute__((weak)) s32 portPausePillars(void)
{
    return 1;
}

/** Weak default: N64-size HUD headless (no window to measure); video.c overrides. */
__attribute__((weak)) s32 portHudScaleActive(void)
{
    return 0;
}

/** Weak default: no always-on crosshair (vanilla look); video.c overrides. */
__attribute__((weak)) s32 portAlwaysCrosshair(void)
{
    return 0;
}

/** Weak default: mission timer on (the port default); video.c overrides. */
__attribute__((weak)) s32 portMissionTimer(void)
{
    return 1;
}

/** Weak default: drop-shadow strength 100% of vanilla (headless); video.c overrides. */
__attribute__((weak)) s32 portShadowAlphaPct(void)
{
    return 100;
}

/** Weak default: stereo panning of positional sfx on (the port default);
 * video.c overrides. Headless builds still evaluate it - the null audio
 * path just never renders the pan. */
__attribute__((weak)) s32 portStereoPan(void)
{
    return 1;
}

/** Weak default: the MP / Co-Op death jingle plays (the port default);
 * GE_MPDEATHMUSIC=0 turns it off headless (test knob). video.c overrides. */
__attribute__((weak)) s32 portMpDeathMusic(void)
{
    static s32 env = -1;

    if (env < 0)
    {
        const char *e = getenv("GE_MPDEATHMUSIC");

        env = (e != NULL && e[0] == '0') ? 0 : 1;
    }
    return env;
}

/** Weak default: no aim lock (vanilla aiming); video.c overrides. */
__attribute__((weak)) s32 portAimLock(void)
{
    return 0;
}

/** Weak defaults: multiplayer's own aim lock off, Rare's MP "Aim" row on its
 * default (3 = sight on, auto-aim on); video.c overrides both. */
__attribute__((weak)) s32 portMpAimLock(void)
{
    return 0;
}

__attribute__((weak)) s32 portMpSightAdjust(void)
{
    extern s32 portHeadlessRule(const char *key);

    return 1 + (portHeadlessRule("mp_no_auto_aim") ? 0 : 2);   /* sight on; the rule store's auto-aim */
}

/** Weak default: no keyboard, so no key is holding the stick; video.c overrides. */
__attribute__((weak)) s32 portVideoKbdStickDown(void)
{
    return 0;
}

/** Weak default: no player names in the viewports; video.c overrides. */
__attribute__((weak)) s32 portMpShowNames(void)
{
    return 0;
}

/** Weak default: Radar Height from the rule store (GE_HLRULES_OFF=mp_radar_height
 * turns it off); a host rule in a match, DM and Co-Op. video.c overrides. */
s32 portHeadlessRule(const char *key);   /* below */
__attribute__((weak)) s32 portMpRadarHeight(void)
{
    return portHeadlessRule("mp_radar_height");
}

/** Weak default: no names above players; video.c overrides. */
__attribute__((weak)) s32 portMpOverheadNames(void)
{
    static s32 env = -1;   /* headless: GE_OVERHEADNAMES=1 draws them (test knob) */

    portEnvIs1("GE_OVERHEADNAMES", &env);
    return env;
}

/** Weak default: no kill feed; video.c overrides. Headless draws nothing, but
 * GE_KILLFEED=1 runs the draw path (test knob). */

/** Weak default: feed lines without weapons; video.c overrides (GE_KILLFEEDWEP=1 here). */

/** Weak default: Rare's 3P quadrants; video.c overrides. */
__attribute__((weak)) s32 portMp3pWideTop(void)
{
    return 0;
}

/* The rules below read the headless rule store (portHeadlessRule, further
 * down: defaults = the old fixed answers; an online session sets them).
 * video.c overrides every one. */
s32 portHeadlessRule(const char *key);
extern s32 getPlayerCount(void);
extern s32 portMultiRegime(void);   /* player.c: getPlayerCount() >= 2, or a 1-seat Co-Op */
extern s32 get_is_ramrom_flag(void);

/** Weak defaults: the vanilla MP spawn (no weapon, pads in turn); video.c overrides. */
__attribute__((weak)) s32 portMpSpawnWeapon(void)
{
    return portHeadlessRule("mp_spawn_weapon");
}

__attribute__((weak)) s32 portMpRandomSpawns(void)
{
    return portHeadlessRule("mp_random_spawns");
}

/** Weak default: armour pickups kept; video.c overrides. */
__attribute__((weak)) s32 portMpNoArmorActive(void)
{
    extern s32 portCoopActive(void);    /* front.c: as video.c - never in Co-Op */

    return portHeadlessRule("mp_no_armor") && portMultiRegime() && !portCoopActive() && get_is_ramrom_flag() == 0;
}

/** Weak default: LTK Health off; video.c overrides. */
__attribute__((weak)) s32 portMpLtkHealthActive(void)
{
    extern s32 portCoopActive(void);    /* front.c: as video.c - never in Co-Op */

    return portHeadlessRule("mp_ltk_health") && portMultiRegime() && !portCoopActive() && get_is_ramrom_flag() == 0;
}

/** Weak default: friendly fire on; video.c overrides. */
__attribute__((weak)) s32 portMpFriendlyFireOff(void)
{
    return !portHeadlessRule("mp_friendly_fire") && get_is_ramrom_flag() == 0;
}

/** Weak default: no window, no HDR display; gfx_sdl3.cpp overrides. */
__attribute__((weak)) s32 portVideoHdrDisplay(void)
{
    return 0;
}

/** Weak default: no render thread headless; video.c overrides. */
__attribute__((weak)) void portRenderThreadStopForExit(void)
{
}

/** Weak defaults: no outro hold; video.c overrides. */
__attribute__((weak)) void portOutroHoldArm(void)
{
}

__attribute__((weak)) f32 portOutroHoldTakeMs(void)
{
    return 0.0f;
}

/** Weak default: best times in whole seconds; video.c overrides. */
__attribute__((weak)) s32 portBestTimeHundredths(void)
{
    return 0;
}

/** Weak default: guards shoot as Rare's do; video.c overrides. */
__attribute__((weak)) s32 portFixGuardShootThrough(void)
{
    return 0;
}

/** Weak default: the character pictures' default set; video.c overrides. */
__attribute__((weak)) s32 portSkipIntro(void)
{
    return 0;
}

__attribute__((weak)) s32 portMpCharHiRes(void)
{
    return 0;
}

/** Weak default: no locked-cheat list; video.c overrides. */
__attribute__((weak)) s32 portCheatHints(void)
{
    return 0;
}

/** Weak default: no License to Kill / Dark LTK rows; GE_DIFFPRESETS=1 shows
 * them (headless harness); video.c overrides. */
__attribute__((weak)) s32 portDifficultyPresetsOn(void)
{
    const char *e = getenv("GE_DIFFPRESETS");

    return (e != NULL && e[0] == '1');
}

/** Weak default: Train's US bomb script, as shipped; video.c overrides. */
__attribute__((weak)) s32 portFixXeniaTime(void)
{
    return 0;
}

/** Weak default: Co-Op teammates' bodies on the floor, as shipped; video.c
 * overrides ([display] fix_body_height). GE_BODYHEIGHT=1 forces it (bondview2.c). */
__attribute__((weak)) s32 portFixBodyHeightCoop(void)
{
    return 0;
}

/** Weak default: Cradle's Trevelyan script, as shipped; video.c overrides. */
__attribute__((weak)) s32 portFixCradleTrev(void)
{
    return 0;
}

/** Weak default: Rare's random-head window. */
__attribute__((weak)) s32 portRandomHeadSpan(void)
{
    return 4;
}

/** Weak default: the same answer as video.c's (always on outside demos since
 * 2026-11-01, no option). It is MOVEMENT, not display: a headless dedicated
 * host runs every remote seat's port-driven stick through it, so a 0 here
 * moved each pad player's diagonal at ~0.7 of the speed (and another angle)
 * the owner's rendering build predicted, and every snapshot pulled the owner
 * back onto the host's path - in a doorway, into the frame (netplay-coop.md
 * "Headless host movement"). */
__attribute__((weak)) s32 portAnalogStrafeRun(void)
{
    extern s32 get_is_ramrom_flag(void);

    return get_is_ramrom_flag() == 0;
}

/** Weak default: pickups keep Rare's 45-degree rule; video.c overrides. */
__attribute__((weak)) s32 portPickupAnyPitch(void)
{
    return 0;
}

/** Weak default: Rare's 100 bullet holes; video.c overrides. */
__attribute__((weak)) s32 portBulletHoleLimit(void)
{
    return 100;
}

/** Weak default: Rare's six live explosions (the rule store's
 * mp_unlimited_explosions, 2+ players); video.c overrides. */
__attribute__((weak)) s32 portExplosionCap(void)
{
    return (portMultiRegime() && portHeadlessRule("mp_unlimited_explosions") && get_is_ramrom_flag() == 0) ? 100 : 6;
}

/** Weak default: head roll kept (vanilla camera); video.c overrides. */
__attribute__((weak)) s32 portNoHeadRoll(void)
{
    return 0;
}

/** Weak default: P1's START ends the MP match (the port default); video.c overrides. */
__attribute__((weak)) s32 portMpP1EndsMatch(void)
{
    return 1;
}

/* The headless build's [display] RULE store (docs/port/netplay-coop.md "Phase
 * 6: the dedicated Co-Op master host"): the eight keys an online session must
 * simulate alike (netfront.c kNetRuleKeys, same order). Without it a headless
 * host reported every rule OFF in the manifest while it simulated its weak
 * defaults (friendly fire ON, shoot-through fix ON), and ignored the leader's
 * rules. The defaults are exactly what the headless getters returned before,
 * so a headless-only session plays as it did. video.c overrides all of it. */
static const char *const s_HlRuleKeys[] = {
    "mp_friendly_fire", "mp_ltk_health", "mp_no_armor", "mp_spawn_weapon",
    "mp_random_spawns", "mp_unlimited_explosions", "mp_fix_shootthrough", "mp_no_auto_aim",
    "true_enemy_rockets",   /* proto 60 (headless_stubs.c portTrueEnemyRocketsEnabled) */
    "mp_overhead_names", "scope_steady",   /* proto 72: host-enforced (portMpOverheadNames above, headless_stubs.c) */
    "mouse_auto_aim",   /* proto 72: host-enforced (video.c portMouseBlocksAutoAim; headless has no mouse) */
    "mp_radar_height",  /* proto 76: a host rule in DM and Co-Op (portMpRadarHeight below; default ON as video.c) */
};
#define PORT_HL_RULES ((s32) (sizeof(s_HlRuleKeys) / sizeof(s_HlRuleKeys[0])))
static s32 s_HlRule[PORT_HL_RULES] = { 1, 0, 0, 0, 0, 0, 1, 0, 1, 0, 0, 0, 1 };

static s32 portHlRuleIdx(const char *key)
{
    s32 i;

    for (i = 0; i < PORT_HL_RULES; i++)
    {
        if (strcmp(key, s_HlRuleKeys[i]) == 0)
        {
            return i;
        }
    }
    return -1;
}

/** headless_stubs.c / the weak getters below: rule `key` (0 / 1) */
s32 portHeadlessRule(const char *key)
{
    const s32 i = portHlRuleIdx(key);
    static s32 envdone;

    if (!envdone)
    {   /* headless test knob: GE_HLRULES=mp_spawn_weapon,mp_unlimited_explosions
         * turns those rules on (docs/port/texpool-audit.md) */
        const char *e = getenv("GE_HLRULES");
        const char *off = getenv("GE_HLRULES_OFF");   /* ...and these off (a default-ON rule) */
        s32 k;

        envdone = 1;
        for (k = 0; k < PORT_HL_RULES; k++)
        {
            if (e != NULL && strstr(e, s_HlRuleKeys[k]) != NULL)
            {
                s_HlRule[k] = 1;
            }
            if (off != NULL && strstr(off, s_HlRuleKeys[k]) != NULL)
            {
                s_HlRule[k] = 0;
            }
        }
    }
    return (i >= 0) ? s_HlRule[i] : 0;
}

/** Weak defaults: no live option bridge headless (port_options.c rows read
 * "n/a") except the rule store above; video.c overrides for the [display] keys. */
__attribute__((weak)) s32 portVideoOptionGet(const char *key, s32 *out)
{
    const s32 i = portHlRuleIdx(key);

    if (i < 0)
    {
        return 0;
    }
    *out = portHeadlessRule(key);   /* the GE_HLRULES knobs first, so the manifest carries them */
    return 1;
}

/** Weak default: the headless rule store (netfront.c's session rules: a
 * client plays the host's, a Co-Op master host its leader's). video.c overrides. */
__attribute__((weak)) s32 portVideoOptionSetSession(const char *key, s32 v)
{
    const s32 i = portHlRuleIdx(key);

    if (i < 0)
    {
        return 0;
    }
    s_HlRule[i] = (v != 0);
    return 1;
}

__attribute__((weak)) s32 portVideoOptionSet(const char *key, s32 value)
{
    (void) key;
    (void) value;
    return 0;
}

__attribute__((weak)) s32 portInputOptionGet(const char *key, s32 *out)
{
    (void) key;
    (void) out;
    return 0;
}

__attribute__((weak)) s32 portInputOptionSet(const char *key, s32 value)
{
    (void) key;
    (void) value;
    return 0;
}

extern s32 portConIsOpen(void); /* port_console.c - always linked */

/** Weak defaults: no SDL headless, so there are no input devices to pick
 * between - the watch's Controller page offers mouse and keyboard only and
 * every bind reads "n/a". input_pc.c overrides all five. */
__attribute__((weak)) s32 portInputDeviceCount(void)
{
    return 1;
}

__attribute__((weak)) const char *portInputDeviceLabel(s32 dev)
{
    (void) dev;
    return "Mouse and Keyboard\n";
}

__attribute__((weak)) s32 portInputDeviceIsRaphnet(s32 dev)
{
    (void) dev;
    return 0;
}

__attribute__((weak)) s32 portInputDeviceBindText(s32 dev, const char *name, char *buf, s32 len)
{
    (void) dev;
    (void) name;
    (void) buf;
    (void) len;
    return 0;
}

__attribute__((weak)) s32 portInputDeviceIniKey(s32 dev, const char *name, char *buf, s32 len)
{
    (void) dev;
    (void) name;
    (void) buf;
    (void) len;
    return 0;
}

/** Weak default: no keyboard headless, so Escape is never pressed;
 * input_pc.c overrides. Read by front.c (menu back) and bondview2.c (watch). */
__attribute__((weak)) s32 portEscPressedSlot(s32 slot)
{
    (void) slot;
    return 0;
}

__attribute__((weak)) s32 portEscPressed(void)
{
    return 0;
}

/** Weak default: no keyboard headless, so the classic mode key never fires;
 * video.c overrides. Read by bondview2.c. */
__attribute__((weak)) s32 portVideoClassicTogglePressed(void)
{
    return 0;
}

/** Weak defaults: no keyboard headless, so Return never holds START; video.c
 * overrides. Consumed by joy.c, read by the solo watch toggles (spec 6). */
__attribute__((weak)) void portReturnStartTickConsume(void)
{
}

__attribute__((weak)) s32 portReturnStartThisTick(void)
{
    return 0;
}

/** Weak defaults: no midas.ini key bridge headless (the console's `set`/`get`
 * for the bind half of the key space); video.c overrides. */
__attribute__((weak)) s32 portVideoIniSetKey(const char *key, const char *value)
{
    (void) key;
    (void) value;
    return 0;
}

__attribute__((weak)) s32 portVideoIniGetKey(const char *key, char *buf, s32 n)
{
    (void) key;
    (void) buf;
    (void) n;
    return 0;
}

/** Weak defaults for the menu overhaul's video.c half when running headless: no
  * window or resolution list ("locked" is the row's no-choice state),
 * no keyboard or mouse (key capture never takes anything), and no midas.ini (every
 * setting reads video.c's compiled-in default). */
__attribute__((weak)) s32 portVideoResCount(void)
{
    return 0;
}

__attribute__((weak)) s32 portVideoResGet(s32 i, s32 *w, s32 *h)
{
    (void) i;
    (void) w;
    (void) h;
    return 0;
}

__attribute__((weak)) s32 portVideoResCurrent(void)
{
    return -1;
}

__attribute__((weak)) s32 portVideoResLocked(void)
{
    return 1;
}

__attribute__((weak)) s32 portVideoResApply(s32 i)
{
    (void) i;
    return 0;
}

__attribute__((weak)) void portVideoBindCaptureBegin(void)
{
}

__attribute__((weak)) void portVideoBindCaptureCancel(void)
{
}

__attribute__((weak)) s32 portVideoBindCaptureTake(char *out, s32 len)
{
    (void) out;
    (void) len;
    return 0;
}

__attribute__((weak)) s32 portVideoDeleteEdge(void)
{
    return 0;
}

__attribute__((weak)) void portBindCooldownStart(void)
{
}

__attribute__((weak)) s32 portMouseClickPressed(void)
{
    return 0;
}

__attribute__((weak)) s32 portMouseMenuPos(f32 *gx, f32 *gy, f32 left, f32 top, f32 width, f32 height)
{
    (void) gx;
    (void) gy;
    (void) left;
    (void) top;
    (void) width;
    (void) height;
    return 0;
}

__attribute__((weak)) s32 portVideoLookDigital(s32 *x, s32 *y)
{
    if (x != NULL) *x = 0;
    if (y != NULL) *y = 0;
    return 0;
}

__attribute__((weak)) s32 portVideoLookDigitalFor(s32 slot, s32 *x, s32 *y)
{
    (void) slot;
    if (x != NULL) *x = 0;
    if (y != NULL) *y = 0;
    return 0;
}

__attribute__((weak)) s32 portMpCheatSetting(s32 which)
{
    (void) which;
    return 0;
}

__attribute__((weak)) s32 portPlayerOptCfg(s32 which)
{
    (void) which;
    return -1;   /* no global set: the file's own values stand */
}

__attribute__((weak)) void portPlayerOptsAdopt(const s32 *vals, s32 fromload)
{
    (void) vals;
    (void) fromload;
}

__attribute__((weak)) s32 portVideoClassicSavedGet(s32 *v)
{
    (void) v;
    return 0;
}

__attribute__((weak)) void portVideoClassicSavedSet(const s32 *v)
{
    (void) v;
}

/** Weak defaults for input_pc.c's device, style, layout, capture and assign
  * calls, matching what input_pc.c gives a machine with no pads:
 * player 1 on the keyboard's empty slot, style auto, no layouts, and nothing to
 * capture or assign. */
/* GE_FAKEN64="slot,style" (headless harness): this machine has an N64-class
 * pad in `slot` with `style` (0..7 = 1.1 .. 2.4) chosen for it in Options, as
 * a raphnet with padN_style does - the device a seat-vs-slot read can pick up
 * for another player's pawn */
static s32 shimFakeN64(s32 slot, s32 *style)
{
    static s32 fslot = -2, fstyle = -1;

    if (fslot == -2) {
        const char *e = getenv("GE_FAKEN64");
        fslot = -1;
        if (e != NULL) {
            sscanf(e, "%d,%d", &fslot, &fstyle);
        }
    }
    if (style != NULL) {
        *style = fstyle;
    }
    return fslot >= 0 && slot == fslot;
}

__attribute__((weak)) s32 portInputPadIsN64(s32 slot)
{
    /* GE_PADN64=1 (headless harness): slot 0 is an N64-class pad (a raphnet),
     * as on a real machine with one - the vanilla stick path in MoveBond */
    static s32 n64 = -1;
    static s32 pads = -1;   /* GE_MPDRIVEPADS=n (libultra_shim.c): slots 0..n-1 all N64-class */
    portEnvIs1("GE_PADN64", &n64);
    if (pads < 0) {
        const char *e = getenv("GE_MPDRIVEPADS");
        pads = (e != NULL && atoi(e) > 1) ? atoi(e) : 1;
    }
    return (n64 && slot >= 0 && slot < pads) || shimFakeN64(slot, NULL);   /* + hostfx's GE_FAKEN64=slot,style */
}

__attribute__((weak)) s32 portInputSecondPadIndex(s32 playernum, s32 fam)
{
    (void) playernum;
    (void) fam;
    return -1;
}

__attribute__((weak)) s32 portInputDigitalMove(s32 slot, s32 *dx, s32 *dy)
{
    (void) slot;
    if (dx != NULL) *dx = 0;
    if (dy != NULL) *dy = 0;
    return 0;
}

__attribute__((weak)) s32 portInputStyleGet(s32 slot)
{
    s32 style;

    return shimFakeN64(slot, &style) ? style : -1;
}

__attribute__((weak)) s32 portInputStyleRaw(s32 slot)
{
    (void) slot;
    return -1;
}

__attribute__((weak)) const char *portInputStyleName(s32 code)
{
    (void) code;
    return "auto";
}

__attribute__((weak)) s32 portInputStyleCode(const char *name)
{
    (void) name;
    return -1;
}

__attribute__((weak)) s32 portInputSlotDevice(s32 slot)
{
    (void) slot;
    return -1;
}

__attribute__((weak)) s32 portInputDeviceSlot(s32 dev)
{
    (void) dev;
    return -1;
}

__attribute__((weak)) s32 portInputDeviceStyleGet(s32 dev)
{
    (void) dev;
    return -1;
}

__attribute__((weak)) void portInputDeviceStyleSet(s32 dev, s32 style)
{
    (void) dev;
    (void) style;
}

__attribute__((weak)) s32 portInputDeviceModeIsN64(s32 dev)
{
    (void) dev;
    return 0;
}

__attribute__((weak)) void portInputDeviceModeSet(s32 dev, s32 isN64)
{
    (void) dev;
    (void) isN64;
}

__attribute__((weak)) s32 portInputP1ViewPad(void)
{
    return 0;
}

__attribute__((weak)) s32 portInputSlotAnyButtonDown(s32 slot)
{
    (void) slot;
    return 0;
}

__attribute__((weak)) s32 portInputAnyHeld(void)
{
    return 0;
}

__attribute__((weak)) s32 portVideoHfovWideTrueTenths(void)
{
    return 0;
}

__attribute__((weak)) s32 portInputLayoutCount(void)
{
    return 0;
}

__attribute__((weak)) const char *portInputLayoutName(s32 i)
{
    (void) i;
    return "";
}

__attribute__((weak)) s32 portInputLayoutIsUser(s32 i)
{
    (void) i;
    return 0;
}

__attribute__((weak)) s32 portInputLayoutApply(s32 dev, s32 i)
{
    (void) dev;
    (void) i;
    return 0;
}

__attribute__((weak)) s32 portInputLayoutFitsSlot(s32 slot, s32 i)
{
    (void) slot;
    (void) i;
    return 0;
}

__attribute__((weak)) const char *portInputLayoutActive(s32 dev)
{
    (void) dev;
    return "";
}

__attribute__((weak)) void portInputLayoutReconcileMode(s32 dev)
{
    (void) dev;
}

__attribute__((weak)) s32 portInputLayoutSaveCurrent(s32 dev, const char *name)
{
    (void) dev;
    (void) name;
    return 0;
}

__attribute__((weak)) s32 portInputLayoutDelete(s32 i)
{
    (void) i;
    return 0;
}

__attribute__((weak)) s32 portInputPadBindSet(s32 dev, const char *name, const char *token)
{
    (void) dev;
    (void) name;
    (void) token;
    return 0;
}

__attribute__((weak)) s32 portInputPadCaptureBegin(s32 dev)
{
    (void) dev;
    return 0;   /* "it has no device to listen to" */
}

__attribute__((weak)) s32 portInputPadCaptureTick(void)
{
    return 0;
}

__attribute__((weak)) s32 portInputPadCaptureTake(char *out, s32 len)
{
    if (out != NULL && len > 0) out[0] = '\0';
    return 0;
}

__attribute__((weak)) void portInputPadCaptureCancel(void)
{
}

__attribute__((weak)) s32 portInputPadCaptureHoldLong(void)
{
    return 0;
}

__attribute__((weak)) s32 portInputAssignBegin(s32 slot)
{
    (void) slot;
    return 0;
}

__attribute__((weak)) s32 portInputAssignBeginEx(s32 slot, s32 excludeMask)
{
    (void) slot;
    (void) excludeMask;
    return 0;
}

__attribute__((weak)) s32 portInputAssignActive(void)
{
    return 0;
}

__attribute__((weak)) s32 portInputAssignTick(void)
{
    return 0;
}

__attribute__((weak)) s32 portInputAssignTake(void)
{
    return -1;
}

__attribute__((weak)) void portInputAssignCancel(void)
{
}

/** Weak default: no midas.ini writer headless; video.c overrides. */
__attribute__((weak)) s32 portIniWriteStrs(const char *section, const char *const *keys, const char *const *vals, s32 n)
{
    (void) section;
    (void) keys;
    (void) vals;
    (void) n;
    return 0;
}

/** Weak default for the midas.ini fov (GE_DEFAULT_FOV); video.c overrides. */
/* CROSSHAIR COLOUR: headless has no midas.ini, so the vanilla red. */
__attribute__((weak)) s32 portCrosshairColor(void)
{
    return -1;
}

/* GLOBAL VOLUMES: headless has no midas.ini, so full volume - the vanilla
 * behaviour these replace. options.c / front.c call them every menu init. */
__attribute__((weak)) s32 portMusicVolumeRaw(void)
{
    return 0x7FFF;
}

__attribute__((weak)) s32 portSfxVolumeRaw(void)
{
    return 0x7FFF;
}

__attribute__((weak)) void portAdoptSaveVolumes(s32 musicraw, s32 sfxraw, s32 fromload)
{
    (void) musicraw;
    (void) sfxraw;
    (void) fromload;
}

__attribute__((weak)) f32 portFovDefault(void)
{
    return 60.0f;
}

/* input_names.c: what a local player plays on (the icon beside a name). Headless: GE_DEVKIND=1..3
 * (harness) for player 1, else a controller. */
__attribute__((weak)) s32 portInputSlotKind(s32 slot)
{
    const char *e = getenv("GE_DEVKIND");

    return (slot == 0 && e != NULL) ? (atoi(e) & 3) : 2;
}
