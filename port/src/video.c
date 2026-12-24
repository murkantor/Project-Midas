/**
 * Video glue: the fake scheduler's task path into the fast3d interpreter
 * (see docs/port/PORT-PLAN.md D7). Modeled on PD's port/src/video.c,
 * cut to the minimum GE needs: init SDL2+OpenGL backends, run display
 * lists, present.
 *
 * Compiled only when GE_VIDEO is enabled in CMake; the null-renderer path
 * in pcsched.c remains the fallback (and the headless soak mode).
 */
#include "video_internal.h"

bool s_VideoInitDone = false;

/* A harness run (GE_WINDOW / GE_NOINISAVE) never writes the user's midas.ini
 * or the files beside it. Read once: neither variable changes in-process. */
int videoIniSaveAllowed(void)
{
    static int allowed = -1;

    if (allowed < 0)
    {
        allowed = (getenv("GE_WINDOW") == NULL && getenv("GE_NOINISAVE") == NULL) ? 1 : 0;
    }
    return allowed;
}


/* ==== [display] settings (midas.ini) ======================================== */

static int s_CfgWindowW = 640;
static int s_CfgWindowH = 480;
/* [display] window_x/window_y/window_display: the last used window position
 * and monitor, written back into midas.ini at exit (see videoSaveWindowIni).
 * VIDEO_POS_UNSET = never saved -> SDL picks (100,100 / centred on the
 * remembered monitor). */
#define VIDEO_POS_UNSET (-100000)
static int s_CfgWindowX = VIDEO_POS_UNSET;
static int s_CfgWindowY = VIDEO_POS_UNSET;
static int s_CfgWindowDisplay = -1;
static int s_CfgWindowSaveArmed = 0;  /* atexit registered */
/* the resolution row picked an EXCLUSIVE mode this session and wrote it to
 * the ini (portVideoResApply); the exit saver must not put the last
 * WINDOWED size back over it */
static int s_CfgExclusiveResPicked = 0;
/* [display] exclusive_width/height is the exclusive-fullscreen mode's own size, and
 * window_width/height belongs to the window alone. 0 = never picked: exclusive
 * uses the desktop mode (or the old window_* values from an older ini, see
 * videoInit). */
static int s_CfgExclW = 0;
static int s_CfgExclH = 0;
/* [display] fullscreen: 0 windowed, 1 borderless window at display bounds, 2 exclusive
 * (SDL_WINDOW_FULLSCREEN). Default is 1; legacy 0/1 values keep their meaning. */
#define VIDEO_FS_WINDOWED  0
#define VIDEO_FS_BORDERLESS 1
#define VIDEO_FS_EXCLUSIVE 2
static int s_CfgFullscreen = VIDEO_FS_BORDERLESS;
static int s_CfgWidescreen = 1;       /* 0 Stretch, 1 Wide (widen FOV to the window aspect), 2 4:3 (pillarbox, portPillarboxFrame) */
/* [display] render_thread: -1 auto (on when tickhz != 60), 0 off, 1 on; GE_RENDERTHREAD
 * overrides. Re-applied at the next frame boundary when it or the tick changes
 * (see portRenderThreadFollowTick). */
int s_CfgRenderThread = -1;
/* [display] renderer: 0 = gl (OpenGL, the default), 1 = gpu (SDL_GPU: Vulkan or
 * Metal, gfx_sdlgpu.cpp); GE_RENDERER=gl|gpu overrides. A GPU that cannot start
 * falls back to gl with a log line. Read at boot only. */
static int s_CfgRenderer = 0;
/* [display] hdr (renderer=gpu): 1 = an HDR10 / scRGB swapchain when the display
 * offers one, the SDR picture placed at hdr_paper_white nits (80..500, live) */
static int s_CfgHdr = 0;
static int s_CfgHdrPaperWhite = 200;
static int s_CfgAdzy = 0;        /* [display] adzy: Siberian Special Forces + snow cuff */
static int s_CfgUnlockAll = 0;   /* [display] unlock_all: every mission/difficulty/cheat available */
static int s_CfgPausePillars = 0; /* [display] pause_pillars: animated 4:3 pillarbox while the watch is up */
static int s_CfgHudScale = 0;     /* [display] hud_scale: 1 = the in-game HUD on a 640x480 canvas (half size) */
static int s_CfgHealthWide = 0;   /* [display] health_wide: the health / armour arcs at the edges (1) or centred (0) */
static int s_CfgHudWide = -1;     /* [display] hud_wide: Rare's ratio option kept global (-1 = not set yet: the save's stands) */
static int s_CfgAlwaysCrosshair = 0; /* [display] always_crosshair: PD "Show Target" plus while not aiming (gunfire.c gunDrawSight) */
static int s_CfgShadowAlpha = 65;    /* [display] shadow_alpha: character/prop drop-shadow strength, % of vanilla (model.c) */
static int s_CfgMissionTimer = 0; /* [display] mission_timer: elapsed MM:SS:MS bottom-left in solo (gunfire.c portDrawMissionTimer) */
static int s_CfgStereoPan = 1;    /* [display] stereo_pan: pan positional sfx by where they are, solo only (propobj.c portSndApplyPan) */
/* 1 while a keyboard key is holding player 1's stick over (the analog_* binds, WASD by default).
 * Those keys are also the C buttons, so menus use this to tell a key from a
 * thumb and avoid stepping twice. */
int s_KbdStickDown = 0;
/* the keyboard's Move keys this poll as -1 / 0 / +1 (x right, y up) - input_pc.c
 * portInputDigitalMove hands them to the port drive block as C-button steps */
int s_KbdDigX = 0;
int s_KbdDigY = 0;

void portVideoKbdDigitalMove(s32 *dx, s32 *dy)
{
    *dx = s_KbdDigX;
    *dy = s_KbdDigY;
}

s32 portVideoKbdStickDown(void)
{
    return s_KbdStickDown;
}

/* Multiplayer's own copies of the solo options (e.g. aim lock); they are read only with two or
 * more players, and are set on the MP setup's Multiplayer Options sheet
 * (front.c PORT_SHEET_MPOPTS). */
static int s_CfgMpAimLock = 0;       /* [display] mp_aim_lock */
static int s_CfgMpSight = 1;         /* [display] mp_sight_on_screen: Rare's MP "Aim" row, the sight half */
static int s_CfgMpAutoAim = 1;       /* auto-aim allowed (per player): [display] mp_no_auto_aim=0; the old mp_auto_aim=1 */
static int s_CfgMpNoAutoAimSeen = 0; /* an mp_no_auto_aim line was read: an old mp_auto_aim no longer counts */
static int s_CfgMpShowNames = 1;     /* [display] mp_show_names: each player's name in their viewport's corner (gunfire.c) */
static int s_CfgMpOverheadNames = 0; /* [display] mp_overhead_names: the other players' names above them (overhead_names.c) */
static int s_CfgMpRadarHeight = 1;   /* [display] mp_radar_height: a player a floor above / below is a triangle on the radar (radar.c) */
static int s_CfgMp3pWideTop = 0;     /* [display] mp_3p_wide_top: three in a split, player 1 across the top (player.c portSplitCell) */
/* Multiplayer-only cheats and two gameplay fixes; solo never reads these. lv.c applies the six
 * cheats at MP stage start in place of the solo cheat menu's picks (portMpCheatOwned). */
static int s_CfgMpInvisibility = 0;  /* [display] mp_invisibility  = CHEAT_INVISIBILITY ("Bond Invisible") */
static int s_CfgMpDkMode = 0;        /* [display] mp_dk_mode       = CHEAT_DK_MODE */
static int s_CfgMpTinyPlayers = 0;   /* [display] mp_tiny_players  = CHEAT_TINY_BOND ("Tiny Bond") */
static int s_CfgMpPaintball = 0;     /* [display] mp_paintball     = CHEAT_PAINTBALL */
static int s_CfgMpNoRadar = 0;       /* [display] mp_no_radar      = CHEAT_NO_RADAR_MP */
static int s_CfgMpTurbo = 0;         /* [display] mp_turbo_mode    = CHEAT_TURBO_MODE */
static int s_CfgMpUnlimitedAmmo = 0; /* [display] mp_unlimited_ammo = CHEAT_INFINITE_AMMO */
static int s_CfgMpHudWide = 0;       /* [display] mp_hud_wide: MP's own HUD Layout 4:3 / Wide (options.c hudAnchorsToEdges) */
static int s_CfgMpPillarbox = 0;     /* [display] mp_pillarbox: MP gameplay in a centred 4:3, black side bars (portPillarboxFrame) */
/* [display] mp_player_windows: players 2..N each get a window of their own
 * (gfx_player_windows_set); mp_window<N>_x/y/w/h/display/fullscreen is each
 * one's saved geometry, index = player number - 1 (0 is the main window). */
static int s_CfgMpPlayerWindows = 0;
static struct GfxPlayerWindowGeom s_CfgMpWin[4];
static int s_MpWinApplied = -1;      /* the count gfx_player_windows_set last got (-1 = never) */
static int s_MpWinSaveArmed = 0;     /* atexit registered */
static int s_CfgMpAlwaysCrosshair = 0; /* [display] mp_always_crosshair: always_crosshair, 2+ players */
static int s_CfgMpFixShootThrough = 1; /* [display] mp_fix_shootthrough: fix_shootthrough, 2+ players */
/* Three more Multiplayer Options rows. */
static int s_CfgMpSpawnWeapon = 0;  /* [display] mp_spawn_weapon: spawn with the weapon set's slot 1 weapon, 4x its ammo (bondview2.c) */
static int s_CfgMpRandomSpawns = 0; /* [display] mp_random_spawns: each spawn search starts at a random pad (bondview.c) */
static int s_CfgMpHeadRoll = 1;     /* [display] mp_head_roll: the camera rolls with the head, 2+ players (no_head_roll is solo's) */
static int s_CfgMpUnlimitedExplosions = 1; /* [display] mp_unlimited_explosions: 100 live explosions, not 6, 2+ players (explosion.c) */
static int s_CfgUnlimitedExplosions = 1;   /* [display] unlimited_explosions: the same, solo (Port Options, default ON) */
static int s_CfgMoreHoles = 0;             /* [display] more_bullet_holes: 1000 bullet holes, not Rare's 100 (Tweaks) */
static int s_CfgPickupAnyPitch = 0;        /* [display] pickup_any_pitch: pick up items looking down (Tweaks, solo) */
static int s_CfgFixCradleTrev = 0;         /* [display] fix_cradle_trevelyan: Trevelyan no longer floats at Cradle's end (Fixes; Wreck) */
static int s_CfgFixXeniaTime = 0;          /* [display] fix_xenia_time: Train's bomb timer as PAL / JP (Fixes) */
static int s_CfgFixBodyHeight = 0;         /* [display] fix_body_height: Co-Op teammates fall and climb where they are (Fixes) */
static int s_CfgMoreHeads = 0;             /* [display] more_guard_heads: 25 random heads a level, not Rare's 4 (Tweaks) */
static int s_CfgCheatHints = 0;            /* [display] cheat_hints: the cheat menu's LOCKED list (Tweaks) */
static int s_CfgSkipIntro = 0;              /* [display] skip_intro: the legal screen goes straight to the folders (Tweaks) */
static int s_CfgMpCharHiRes = 0;           /* [display] mp_char_hires: the character pictures' HD set (Tweaks) */
static int s_CfgDiffPresets = 0;           /* [display] difficulty_presets: License to Kill / Dark LTK rows (Tweaks) */
static int s_CfgGpuSync = 0;               /* [display] gpu_sync: the CPU waits for the GPU each frame (Renderer) */
static int s_CfgOutroHold = 0;             /* [display] outro_hold: ms dark after a mission's end before the results (Tweaks) */
static int s_OutroHoldArmed = 0;
static s32 videoDemoActive(void);   /* below: a demo plays or records */
static int s_CfgWatchStatic = 1;
static int s_CfgFastPause = 0;     /* [display] fast_pause: the watch opens and closes at Rare's top speed (bondview2.c) */
static int s_CfgMouseAutoAim = 0;   /* [display] mouse_auto_aim: 1 lets a mouse player use Auto-Aim (default: never) */
static int s_CfgMuteUnfocused = 0; /* [display] mute_unfocused: audio_pc.c plays silence while the window has no focus */
static int s_CfgMpDeathMusic = 1;  /* [display] mp_death_music: a player's death in MP / Co-Op plays the death jingle (bondview2.c) */
static int s_CfgArmorHud = 0;       /* [display] armor_hud: the health / armour arcs show on a body armour pickup (bondview2.c) */
static int s_CfgWeaponFov = 0;      /* [display] weapon_fov: 1 = the gun draws at the default FOV (gunfire.c), 0 = Match View */
static int s_CfgSettingHelp = 1;   /* [display] setting_help: the folder sheets' help box (front.c), default on */
/* Classic Mode's NTSC composite filter (gfx_opengl.cpp vi_prog[3]) is a Classic
 * Mode part ([display] classic_composite): it runs wherever Classic Mode's VI
 * resolve does while the part is on. GE_NOCOMPOSITE=1 turns it off. */
uint32_t gfx_composite = 1;
/* Classic Mode's N64 AA part ([display] classic_n64aa): 0 = the VI resolve
 * skips its edge blend, so the other parts keep their passes. */
uint32_t gfx_vi_blend = 1;
static int s_CfgMpLtkHealth = 0;           /* [display] mp_ltk_health: Licence to Kill's one-hit kills in any scenario (lv.c, bondview2.c) */
static int s_CfgMpFriendlyFire = 1;       /* [display] mp_friendly_fire: team-mates can hurt each other in team scenarios (bondview2.c) */
static int s_CfgMpNoArmor = 0;             /* [display] mp_no_armor: no body armour pickups on MP maps (prop.c) */
static int s_CfgAimLock = 0;        /* [display] aim_lock: crosshair pinned to centre, aim input turns the view (bondview2.c) */
static int s_CfgNoHeadRoll = 0;      /* [display] head_roll=0 (was no_head_roll=1): camera never tilts with Bond's head animation (bondview2.c) */
static int s_CfgHeadRollKeySeen = 0; /* a head_roll line was read: an old no_head_roll line no longer counts */
static int s_CfgMpP1EndsMatch = 1;   /* [display] p1_ends_match: P1's START at the MP endscreen exits for everyone (mpmenu.c) */
static int s_CfgScopeSteady = 0; /* [display] scope_steady: 1 = anchor the head
                                  * basis as the fov narrows (kills the sniper-zoom
                                  * cloud slide, but also kills the head sway while
                                  * scoped). 0 = authentic sway at every zoom. */
static int s_CfgMsaa = 1;             /* 1 = off; 2/4/8 = MSAA samples */
static int s_CfgMaxFps = 120;         /* render pace cap; 0 = uncapped */
static int s_CfgVsync = 1;            /* 0 off, 1 on, 2 adaptive, 3 VRR (videoSwapInterval) */
static int s_CfgAnisotropy = 0;       /* 0/1 = off; 2..16 samples */
/* [display] filter_2d: 0 = point-sample HUD/menu texrects. The menu overhaul
 * made OFF the default (spec 2.1) - crisp 2D is what the art was drawn for;
 * the Nintendo 64 preset turns it back on. */
static int s_CfgFilter2D = 0;
/* [display] hd_font: 1 = the font files in Data/Textures/Base/Font draw the text
 * (port_fonts.c); 0, or no files there = the cart's letters. Read per letter. */
static int s_CfgHdFont = 1;
int portVideoHdFont(void)
{
    return s_CfgHdFont;
}
static int s_CfgHighLod = 1;          /* 0 = use normal distance-based model LODs */
static int s_CfgLowRes = 0;           /* [display] low_res: the level render's
                                       * line count - 0 off, 240 = "HW" (legacy
                                       * value 1), 480, 720, 1080; scaled to the
                                       * window. */
#ifdef GE_XBOX
static int s_CfgRoomCache = 2;        /* [display] room_cache: 0 off, 1 CPU
                                       * replay, 2 GPU-retained rooms + model
                                       * parts (gfx_roomcache.inl) */
#else
static int s_CfgRoomCache = 0;        /* PC: 2 = the GL retained path
                                       * (gfx_opengl.cpp retained_*), off by
                                       * default on PC */
#endif
#ifdef GE_XBOX
static int s_CfgXboxMode = 0;         /* [display] xbox_mode: 0 = 480p, 1 = 720p, 2 = 1080i (output raster; test knob) */
extern int gfx_xbox_wm_request_mode(int mode);
#endif
static int s_CfgTriHoist = 1;         /* [display] tri_hoist: gfx_sp_tri1 derives draw state per state change, not per triangle (0 = A/B) */
extern uint32_t gfx_tri_hoist;        /* gfx_pc.cpp */
extern void portRoomCacheSetMode(s32 mode); /* roc_hooks.c: the sim-side gate + the render-side clear/mode, in order */
#ifdef GE_XBOX
static int s_CfgXboxClipXy = 0;       /* [display] xbox_clip_xy: 1 = NV2A backend
                                       * also clips the four side planes on the
                                       * CPU; 0 = near/far only (kill switch if
                                       * edges misdraw). */
extern uint32_t gfx_xbox_clip_xy;     /* gfx_nv2a.cpp */
static int s_CfgXboxClipNear = 0;     /* [display] xbox_clip_near: 1 = CPU clips
                                       * near and far; 0 = no CPU clipping
                                       * (experiment: let the NV2A clip). */
extern uint32_t gfx_xbox_clip_near;   /* gfx_nv2a.cpp */
static int s_CfgXboxGpuCull = 2;      /* [display] xbox_gpu_cull: GPU-retained rooms' backface cull - 0 off, 1 front = CW
                                       * in screen space, 2 front = CCW (default) */
extern uint32_t gfx_xbox_gpu_cull;    /* gfx_nv2a.cpp */
static int s_CfgXboxVpLegacy = 0;     /* [display] xbox_vp_legacy: 1 = the older
                                       * vertex program (bisect knob; GPU rooms
                                       * off) */
extern uint32_t gfx_xbox_vp_legacy;   /* gfx_nv2a.cpp */
static int s_CfgXboxGpuFullConst = 1; /* [display] xbox_gpu_fullconst: 1 = whole constant block per room change (default), 0 = partial bursts */
static int s_CfgXboxGpuViaStream = 0; /* [display] xbox_gpu_via_stream: 1 = room draws go through the stream ring (bisect) */
extern uint32_t gfx_xbox_gpu_fullconst, gfx_xbox_gpu_via_stream; /* gfx_nv2a.cpp */
#endif
/* knobs of the SHARED interpreter / room cache (gfx_pc.cpp, gfx_roomcache.inl): every
 * platform; the names keep the xbox_ prefix they were born with */
static int s_CfgXboxGpuLit = 1;       /* [display] xbox_gpu_lit: 0 = GPU-retained parts skip the program's lighting (bisect) */
extern uint32_t gfx_xbox_gpu_lit;     /* gfx_roomcache.inl */
static int s_CfgXboxPartSkipTex = 1;  /* [display] xbox_part_skiptex: 0 = a walked part list still runs its texture-load chain (bisect) */
extern uint32_t gfx_xbox_part_skiptex; /* gfx_pc.cpp */
static int s_CfgXboxXluVisitsMax = 8000; /* [display] xbox_xlu_visits_max: XLU plane-pass pair visits a frame before the key order stands (0 = unlimited) */
extern uint32_t gfx_xbox_xlu_visits_max; /* gfx_pc.cpp */
static int s_CfgXboxXluBatch = 1;     /* [display] xbox_xlu_batch: 0 = no state-run merging of the sorted XLU list (bisect) */
extern uint32_t gfx_xbox_xlu_batch;   /* gfx_pc.cpp */
static int s_CfgXboxXluRetained = 1;  /* [display] xbox_xlu_retained: 0 = XLU triangles of retained lists stay on the interpreter (bisect) */
extern uint32_t gfx_xbox_xlu_retained; /* gfx_pc.cpp */
static int s_CfgXboxXluPlanar = 1;    /* [display] xbox_xlu_planar_units: 0 = retained XLU triangles are one sorter unit each (bisect) */
extern uint32_t gfx_xbox_xlu_planar_units; /* gfx_pc.cpp */
int s_CfgN64Aa = 0;            /* [display] n64_aa: the level frame resolved the way the N64's VI
                                       * filtered it (needs MSAA: forces at least 4x while on) - gfx_n64_aa */
extern uint32_t gfx_n64_aa;           /* gfx_pc.cpp */
extern void gfx_set_aa(uint32_t msaa_level, uint32_t n64_aa); /* gfx_pc.cpp: latched for the render thread's next frame when it runs */
static int videoClassicViOn(void); /* with the Classic parts table below */
static void videoApplyAa(void)
{
    /* Classic Mode always runs the VI resolve: the composite pass and the soft
     * upscale live there. The N64 AA part only switches its edge blend (gfx_vi_blend). */
    const int vi = s_CfgN64Aa;
    const uint32_t floor_level = videoClassicViOn() ? 4u : 2u;
    uint32_t level = (s_CfgMsaa == 2 || s_CfgMsaa == 4 || s_CfgMsaa == 8) ? (uint32_t) s_CfgMsaa : 1u;
    if (vi && level < floor_level)
    {
        level = floor_level;
    }
    gfx_set_aa(level, vi ? 1u : 0u); /* never a direct store: with the render
                                      * thread on it lands mid-frame */
}
static int s_CfgMipmaps = 0;          /* [display] hw_mipmaps: legacy key
                                       * (nonzero = on; default off, Murk
                                       * 2026-10-15). No longer drives the
                                       * render - Classic Mode does
                                       * (videoMipmapMode); kept for the
                                       * classic_saved slot. */
static int s_CfgFixShootThrough = 0;  /* 0 = the vanilla shoot-through-portal
                                       * room-selection bug (chrprop.c
                                       * chraiDefaultWeaponFireHandler); default
                                       * off, as the original (Murk 2026-11-01) */
static int s_CfgDistanceFading = 0;    /* 1 = enable distance-based prop/character
                                       * transparency fade/cull (bgfog.c
                                       * fogGetPropDistColor); 0 = always fully
                                       * opaque regardless of distance */
static int s_CfgTrueEnemyRockets = 1; /* 0 = restore the vanilla Enemy Rockets
                                       * cheat bug (chrai.c AI_TRYGiveMeItem
                                       * is missing a break, so it re-arms
                                       * the guard with their original
                                       * weapon right after giving them the
                                       * rocket launcher) */
static int s_CfgRandomBlood = 0;   /* [display] random_blood: randomize blood splat colours */
static int s_CfgShowFps = 0;          /* 1 = in-game FPS/TPS overlay strip */
/* what midas.ini literally contained, so the derived value can be written back
 * only when the file disagrees */
static int s_CfgTickSeenInIni = 0;
static int s_CfgTickAsWritten = 60;
/* 0 while midas.ini is still being read: the coupling runs as each `maxfps=` line
 * is parsed, and a `tickhz=` line further down has not been seen yet, so
 * writing back mid-parse would record a value from a half-read file. */
static int s_CfgTickLoadDone = 0;
int s_CfgTickHz = 60;          /* the ini's tickhz as written (frametiming.c holds the
                                       * effective rate, which GE_TICKHZ can override - the
                                       * Port Options page must show and save the ini value) */
static char s_CfgFiltering[16] = "3point";   /* point | bilinear | 3point | trilinear */
static float s_CfgFov = 60.0f;        /* 3D viewport FOV, 40..120 (60 = vanilla) */
/* GLOBAL VOLUMES: vanilla keeps Sound / Music volume in the
 * SAVE FILE, and the frontend forces both to full - so the intros and menus
 * ignore whatever the player set, and a fresh boot has no volume at all until
 * a file is loaded. These two hold the last values a save file was seen with
 * (mirrored by file2.c on every settings load AND save) so they can be applied
 * from boot, everywhere. Percent, 0..100 - readable in the ini and in the
 * launcher; the raw 0..0x7FFF the sound code wants is derived at the apply. */
/* CROSSHAIR COLOUR: [display]
 * crosshair_color=RRGGBB recolours BOTH crosshairs - the aim-mode sight
 * sprite and the always-on target. -1 = not set = the vanilla red, drawn the
 * vanilla way. */
static int   s_CfgCrosshairColor = -1;
/* [display] playerN_crosshair_color: that player's own, -2 = follow
 * crosshair_color, -1 = vanilla red (2+ players only - portPlayerCrosshairColor) */
static int   s_CfgPlayerXhair[4] = { -2, -2, -2, -2 };
static int   s_CfgMusicVolume = 70;   /* [display] music_volume */
static int   s_CfgSfxVolume = 70;     /* [display] sfx_volume */
/* Has a global setting been established yet? Until it has, the first save
 * file whose settings are loaded SEEDS it ("the last used save file's volumes,
 * applied globally"). After that the global setting is the MASTER and a file
 * load must not clobber it - otherwise an Extended Options change made in the
 * frontend would silently revert the moment a mission started. */
static int   s_CfgVolumesSet = 0;

/* Rare's six player options (look up/down, auto-aim, aim control, sight on screen, look ahead, ammo
 * on screen) are kept globally here in midas.ini [display] and applied over
 * whatever a save file says. Indexed by PLAYER_OPTION_*; values match
 * game_options_entries[]; defaults = DEFAULT_OPTIONS (file2.h). */
#define PLAYEROPT_COUNT 6
static int   s_CfgPlayerOpt[PLAYEROPT_COUNT] = { 1, 1, 0, 1, 1, 1 };   /* look Upright (Murk 2026-10-15) */
/* one bit per key - a single row set before any folder load must not
 * make the other five "established" at their defaults */
#define PLAYEROPT_ALL ((1 << PLAYEROPT_COUNT) - 1)
static int   s_CfgPlayerOptsMask = 0;
static const char *const s_PlayerOptKeys[PLAYEROPT_COUNT] = {
    "look_updown", "auto_aim", "aim_control", "sight_on_screen", "look_ahead", "ammo_on_screen",
};

static int videoPlayerOptIndex(const char *key)
{
    int i;

    for (i = 0; i < PLAYEROPT_COUNT; i++)
    {
        if (SDL_strcasecmp(key, s_PlayerOptKeys[i]) == 0)
        {
            return i;
        }
    }
    return -1;
}

/**
 * midas.ini [display] fov: base field of view for the 3D viewport. The whole
 * FOV/zoom chain in the game (player init, sniper-zoom bounds, watch-zoom
 * return targets, aim-speed scaling) uses GE_DEFAULT_FOV (bondtypes.h) =
 * this value, so zoom still animates through the vanilla pipeline. Weapon
 * models compensate in gunRenderFirstPersonGunModels so they keep their
 * vanilla-FOV proportions. Weak 60.0 fallback for headless builds lives in
 * port_weak_defaults.c.
 */
f32 portFovDefault(void)
{
    return s_CfgFov;
}

/* hfov <-> vfov. The C library's own tan / atan, declared here: the tree's
 * include/math.h shadows the system header and leaves tanf / atanf
 * undeclared on PC, where an implicit int return read the angle as 573. */
extern double tan(double);
extern double atan(double);
#define VIDEO_DEG2RAD (3.14159265358979323846 / 180.0)

/** degrees of field of view across one axis, from the other axis's (ratio = this / that) */
static double videoFovAcross(double deg, double ratio)
{
    return 2.0 * atan(tan(deg * VIDEO_DEG2RAD * 0.5) * ratio) / VIDEO_DEG2RAD;
}

/** [display] mute_unfocused: audio_pc.c's audio thread silences its output while unfocused */
s32 portVideoMuteUnfocused(void)
{
    return s_CfgMuteUnfocused;
}

/** [display] watch_static: options.c sub_GAME_7F0A51D8 starts a fuzz burst only while on */
s32 portWatchStatic(void)
{
    return s_CfgWatchStatic;
}

/** [display] fast_pause: bondview2.c runs the watch's open and close at 1.7, the cap Rare's
 * watch_transition_time grows to. Never in demo playback. */
s32 portFastPause(void)
{
    extern s32 get_is_ramrom_flag(void);

    return s_CfgFastPause && get_is_ramrom_flag() == 0;
}

/** [display] armor_hud: bondview2.c bondviewAddCurrentPlayerArmor shows the arcs on a pickup */
s32 portArmorHud(void)
{
    return s_CfgArmorHud;
}

/** [display] weapon_fov: gunfire.c gunWeaponFovY draws the gun at the default FOV, not the view's */
s32 portWeaponFov(void)
{
    return s_CfgWeaponFov;
}

/** The console's own 2D space (port_console.c, gfx_pc.cpp G_CONSOLE2D_EXT): 480
 *  lines, as wide as the window's shape - "640x480", full width */
void portConsoleSpace(s32 *w, s32 *h)
{
    const f32 a = (gfx_current_window_dimensions.height > 0)
                ? (f32) gfx_current_window_dimensions.width / (f32) gfx_current_window_dimensions.height : 4.0f / 3.0f;
    s32 cw = (s32) (480.0f * a + 0.5f);

    if (cw < 160)  { cw = 160; }   /* a tall window keeps the glyph shape and wraps more (not squeezed into 480) */
    if (cw > 4096) { cw = 4096; }
    *w = cw;
    *h = 480;
}

/** [display] hfov: the vertical s_CfgFov as horizontal degrees on the 4:3 picture, rounded */
static s32 videoHfov(void)
{
    return (s32) (videoFovAcross(s_CfgFov, 4.0 / 3.0) + 0.5);
}

/** [display] hfov_wide: the vertical s_CfgFov as horizontal degrees on a 16:9
 * picture, rounded - the menus' number. Vanilla's 60 vertical reads 91. */
static s32 s_FovWideRead = 0; /* hfov_wide seen: the older hfov= / fov= lines the
                                * ini keeps beside it no longer apply, in any order */

static s32 videoHfovWide(void)
{
    /* Vanilla reads 90: the true 16:9 width of 60 vertical is 91.5, off the
     * 5-step grid, so the dial calls it 90. Every other value is its true
     * width. */
    if (s_CfgFov == 60.0f)
    {
        return 90;
    }
    return (s32) (videoFovAcross(s_CfgFov, 16.0 / 9.0) + 0.5);
}

/** The TRUE 16:9 width behind the hfov_wide number, x10 (vanilla: 915 while
 * the dial says 90) - the console prints it beside the value. */
s32 portVideoHfovWideTrueTenths(void)
{
    return (s32) (videoFovAcross(s_CfgFov, 16.0 / 9.0) * 10.0 + 0.5);
}

/**
 * WIDESCREEN presentation state. The game keeps its whole coordinate space
 * authentically 4:3; only the projection aspect is widened (bondview.c
 * multiplies by portWideFactor()). Per frame the game declares whether it
 * built a wide 3D view (portSetSceneWide from bondviewMovePlayerUpdate-
 * Viewport - mission ticks, watch/pause included), and videoSubmitCommands
 * turns that into the interpreter's pin mode: wide frame -> 3D fills the
 * window, 2D texrects pin to a centered 4:3 band; non-wide frame
 * (frontend, cutscene swirls) -> the whole frame pins.
 * The declaration is SELF-EXPIRING: it only counts if re-asserted within
 * the last couple of presented frames. Mission ticks re-assert it every
 * frame; frontend/cutscene frames never do and decay to pinned on their
 * own - no explicit clear needed anywhere (the old frontDrawCursor clear
 * is gone; it used to clobber watch frames, which now render wide, so the pause
 * menu does not pillarbox in and out).
 * Weak fallbacks for headless builds live in port_weak_defaults.c.
 */
static s32 s_SceneWide = 0;
static u32 s_SceneWideFrame = 0; /* s_FrameNum when last asserted wide */
u32 s_FrameNum = 2;       /* starts past the freshness window */
static u32 s_SceneMissionFrame = 0; /* s_FrameNum of the last mission tick's
                                     * declaration; only mission ticks call
                                     * portSetSceneWide, so this means "a level
                                     * is rendering" (Low Res keys on it). */

void portSetSceneWide(s32 wide)
{
    s_SceneMissionFrame = s_FrameNum; /* any call = a mission frame */
    s_SceneWide = wide;
    if (wide)
    {
        s_SceneWideFrame = s_FrameNum;
    }
}

static s32 videoSceneMissionFresh(void);

/* The render's line count (gfx_low_res) for this frame. Low Res applies on
 * mission frames only; Classic Mode also covers menus, rendering them at the
 * VI's own line count (e.g. 330 or 480) instead of squeezing to 240. */
u32 videoRenderLines(s32 viy)
{
    if (s_CfgLowRes && videoSceneMissionFresh())
    {
        return (u32) s_CfgLowRes;
    }
    if (s_CfgN64Aa && viy > 0)
    {
        return (u32) viy;
    }
    return 0u;
}

static s32 videoSceneMissionFresh(void)
{
    return s_SceneMissionFrame != 0 && (s_FrameNum - s_SceneMissionFrame) <= 2;
}

/* MP frames present ANAMORPHIC (triage F8.2): splitscreen viewports tile
 * the native screen, so pinning 2D to the centered 4:3 band drags every
 * player's HUD toward the divider. Instead the whole MP frame stretches to
 * the window - N64 16:9 style - with each viewport's 3D projection
 * pre-widened so geometry stays aspect-correct while 2D lands exactly over
 * its own viewport. Self-expiring like the wide assertion. */
static s32 s_SceneMp = 0;
static u32 s_SceneMpFrame = 0;

void portSetSceneMp(s32 mp)
{
    s_SceneMp = mp;
    if (mp)
    {
        s_SceneMpFrame = s_FrameNum;
    }
}

s32 videoSceneMpFresh(void)
{
    return s_SceneMp && ((s_FrameNum - s_SceneMpFrame) <= 2);
}

s32 videoSceneWideFresh(void)
{
    return s_SceneWide && ((s_FrameNum - s_SceneWideFrame) <= 2);
}

/* Pillarbox: an MP gameplay frame asserts it (bondview2.c, beside
 * portSetSceneMp), self-expiring like the other assertions. While it holds,
 * gfx_start_frame treats the window as a centred 4:3 and the frame clear leaves
 * black side bars. */
static s32 s_ScenePillar = 0;
static u32 s_ScenePillarFrame = 0;

void portSetScenePillar(s32 on)
{
    s_ScenePillar = on;
    if (on)
    {
        s_ScenePillarFrame = s_FrameNum;
    }
}

/** gfx_pc.cpp gfx_start_frame / portWideFactor: this frame is pillarboxed */
s32 portPillarboxFrame(void)
{
    return s_CfgWidescreen == 2   /* Widescreen 4:3: every frame */
        || (s_CfgMpPillarbox && s_ScenePillar && ((s_FrameNum - s_ScenePillarFrame) <= 2));
}

/* the mouse is in REAL window units; a pillarbox narrows the logical window
 * (gfx_current_window_dimensions) to its 4:3, so the menu maps measure this.
 * The drawable is in pixels: a high-density window (macOS, scaled Wayland) has
 * more pixels than window units, so both sizes are divided back by the density. */
extern uint32_t gfx_real_window_width;   /* gfx_pc.cpp */
#ifdef GE_XBOX
static float gfx_sdl_pixel_density(void) { return 1.0f; } /* the console's framebuffer is 1:1 */
#else
extern float gfx_sdl_pixel_density(void); /* gfx_sdl3.cpp */
#endif

static f32 videoRealWinW(void)
{
    return (f32) ((gfx_real_window_width != 0) ? gfx_real_window_width : gfx_current_window_dimensions.width)
         / gfx_sdl_pixel_density();
}

static f32 videoRealWinH(void)
{
    return (f32) gfx_current_window_dimensions.height / gfx_sdl_pixel_density();
}

/* a drawable size (pixels) in window units, rounded */
static void videoDrawableToWindowUnits(uint32_t *w, uint32_t *h)
{
    const float d = gfx_sdl_pixel_density();

    if (d != 1.0f && d > 0.0f)
    {
        *w = (uint32_t) ((float) *w / d + 0.5f);
        *h = (uint32_t) ((float) *h / d + 0.5f);
    }
}

/** midas.ini high_lod: model.c modelUpdateDistanceRelations reads this. */
s32 portHighLod(void)
{
    return s_CfgHighLod;
}

/** midas.ini [display] fix_shootthrough: chrprop.c chraiDefaultWeaponFireHandler
 * reads this (the shoot-through-portal room-selection bug fix). */
s32 portFixShootThrough(void)
{
    extern s32 getPlayerCount(void);
    extern s32 portMultiRegime(void);   /* player.c: getPlayerCount() >= 2, or a 1-seat Co-Op */

    extern s32 bgLevelRoomsShareFloor(void);   /* bg.c: Paradox's overlapping rooms */

    if (bgLevelRoomsShareFloor())
    {
        return 0;   /* the fix walks the rooms a shot crosses, which overlapping rooms break (Murk 2026-12-18) */
    }
    /* MP has its own switch; the solo one keeps deciding solo. */
    return (portMultiRegime()) ? s_CfgMpFixShootThrough : s_CfgFixShootThrough;
}

/** lv.c, an MP stage's cheat pass: multiplayer's own seven by INDEX - 0
 * invisibility, 1 DK mode, 2 tiny players, 3 paintball, 4 no radar, 5 turbo,
 * 6 unlimited ammo (lv.c maps them onto the CHEAT_* enum, which this file
 * does not include). */
s32 portMpCheatSetting(s32 which)
{
    switch (which)
    {
        case 6: return s_CfgMpUnlimitedAmmo != 0;
        case 0: return s_CfgMpInvisibility != 0;
        case 1: return s_CfgMpDkMode != 0;
        case 2: return s_CfgMpTinyPlayers != 0;
        case 3: return s_CfgMpPaintball != 0;
        case 4: return s_CfgMpNoRadar != 0;
        case 5: return s_CfgMpTurbo != 0;
    }
    return 0;
}

/** midas.ini [display] mp_hud_wide: MP's own HUD Layout (options.c hudAnchorsToEdges, 2+ players) */
s32 portMpHudWide(void)
{
    return s_CfgMpHudWide != 0;
}

/** midas.ini [display] distance_fading: bgfog.c fogGetPropDistColor reads this
 * (distance-based prop/character transparency fade/cull). Off by default. */
s32 portDistanceFadingEnabled(void)
{
    return s_CfgDistanceFading;
}

/** midas.ini [display] true_enemy_rockets: "True Enemy Rockets" fix */
s32 portTrueEnemyRocketsEnabled(void)
{
    extern s32 port_cheat_cart_owns;   /* cheat.c: slot 28 is the cart's own option there */

    return s_CfgTrueEnemyRockets && !port_cheat_cart_owns;
}

/** midas.ini [display] show_fps: the bondview FPS/TPS overlay reads this.
 * GE_SHOWFPS env overrides either way (headless A/B, capture runs). */
s32 portVideoShowFps(void)
{
    static int env = -1;

    if (env < 0)
    {
        const char *e = SDL_getenv("GE_SHOWFPS");
        env = (e != NULL) ? (SDL_atoi(e) != 0 ? 1 : 2) : 0;
    }
    if (env == 1)
    {
        return 1;
    }
    if (env == 2)
    {
        return 0;
    }
    return s_CfgShowFps;
}

f32 portWideFactor(void); /* defined below */

/**
 * Wide factor of the frame being BUILT right now: portWideFactor() when a
 * mission tick freshly asserted a wide 3D view, 1.0 otherwise (frontend
 * and cutscene frames present pinned). For game code that must widen an
 * auxiliary projection (watch-page item/controller perspectives, gauge
 * ortho) to keep its tri-based 2D inside the 4:3 band - the interpreter
 * pins texrects only.
 */
f32 portFrameWideFactor(void)
{
    return videoSceneWideFresh() ? portWideFactor() : 1.0f;
}

/** Per-viewport MP pin: the interpreter's CENTER pin compresses 2D about the current 3D viewport's
 * centre (gfx_pc.cpp s_GeViewportCenterNdc), so 3P/4P quadrants need no
 * anamorphic fallback. bondview2.c consults this when declaring MP-ness;
 * GE_MPPIN=0 restores the old anamorphic quadrants. The weak 0 in
 * port_weak_defaults.c keeps headless sims on the old identity math. */
s32 portMpPinActive(void)
{
    extern char *getenv(const char *);
    static s32 want = -1;

    return portEnvNot0("GE_MPPIN", &want);
}

/** How much wider than 4:3 the window is (1.0 = not wider / disabled). */
f32 portWideFactor(void)
{
    f32 f;

    if (!s_CfgWidescreen || !s_VideoInitDone || gfx_current_window_dimensions.height <= 0
        || portPillarboxFrame())   /* a pillarboxed frame IS a 4:3 window */
    {
        return 1.0f;
    }
    f = ((f32)gfx_current_window_dimensions.width / (f32)gfx_current_window_dimensions.height) * 0.75f;
    if (f < 1.0f)
    {
        f = 1.0f; /* window narrower than 4:3: keep authentic */
    }
    {   /* CO-OP 2P (docs/port/coop.md): each player's frame fills a full-width
         * half of the window (gfx_pc.cpp G_SUBSCREEN_EXT), twice the window's
         * width for its height */
        extern f32 portCoopPartShape(void);   /* player.c: the part's width over height, as a share of the window's */

        f *= portCoopPartShape();
    }
    if (f > 6.0f)
    {   /* Sanity cap only (8:1): a lower cap clamped the watch / gauge projections but
         * not the texrect pin or mouse band, so the watch's hit boxes drifted
         * off what was drawn. */
        f = 6.0f;
    }
    return f;
}

/**
 * Map the mouse (virtual absolute, window px) into menu-cursor coordinates.
 * Menus render pinned to a centered 4:3 band in widescreen, so the map goes
 * through that band. Returns 0 when the mouse hasn't moved (stick keeps
 * control) or input is unavailable.
 */
s32 portMouseMenuPos(f32 *gx, f32 *gy, f32 left, f32 top, f32 width, f32 height)
{
    extern void portInputMouseWindowPos(s32 *x, s32 *y, s32 *moved);
    extern s32 portInputMouseMovedThisTick(void);
    s32 mx, my, moved;
    f32 winw, winh, bandw, bandl;

    if (!s_VideoInitDone)
    {
        return 0;
    }
    portInputMouseWindowPos(&mx, &my, &moved);
    if (!moved && !portInputMouseMovedThisTick())
    {
        return 0;
    }
    winw = videoRealWinW();
    winh = videoRealWinH();
    if (winw <= 0.0f || winh <= 0.0f)
    {
        return 0;
    }
    bandw = winw;
    bandl = 0.0f;
    if (s_CfgWidescreen)
    {
        bandw = winh * (4.0f / 3.0f);
        if (bandw > winw)
        {
            bandw = winw;
        }
        bandl = (winw - bandw) * 0.5f;
    }
    if (gx) *gx = left + ((f32)mx - bandl) * width / bandw;
    if (gy) *gy = top + (f32)my * height / winh;
    return 1;
}

/**
 * Watch-menu cursor: the virtual mouse in NATIVE 320x240 band coordinates
 * (the same centred-4:3 map the frontend cursor uses, so it lines up with
 * the pinned menu 2D), reported every poll whether or not it moved.
 * Returns 0 when video/input is not up.
 */
int sMouseMovedLatch; /* motion since portMouseWatchPos last read it (polls outrun the ticks) */

s32 portMouseWatchPos(f32 *nx, f32 *ny, s32 *moved)
{
    extern void portInputMouseWindowPos(s32 *x, s32 *y, s32 *moved);
    s32 mx, my, mv;
    f32 winw, winh, bandw, bandl;

    if (!s_VideoInitDone)
    {
        return 0;
    }
    portInputMouseWindowPos(&mx, &my, &mv);
    winw = videoRealWinW();
    winh = videoRealWinH();
    if (winw <= 0.0f || winh <= 0.0f)
    {
        return 0;
    }
    bandw = winw;
    bandl = 0.0f;
    if (s_CfgWidescreen)
    {
        bandw = winh * (4.0f / 3.0f);
        if (bandw > winw)
        {
            bandw = winw;
        }
        bandl = (winw - bandw) * 0.5f;
    }
    if (nx) *nx = ((f32)mx - bandl) * 320.0f / bandw;
    if (ny) *ny = (f32)my * 240.0f / winh;
    if (moved)
    {
        *moved = mv || sMouseMovedLatch;
        sMouseMovedLatch = 0;
    }
    return 1;
}

/**
 * Inverse of portMouseMenuPos: park the pointer at menu-cursor position
 * (gx,gy) so subsequent mouse motion continues from a cursor the game
 * snapped somewhere. Same band math, run backwards.
 */
static int videoMenuToWindow(f32 gx, f32 gy, f32 left, f32 top, f32 width, f32 height, s32 *px, s32 *py)
{
    f32 winw, winh, bandw, bandl;

    if (!s_VideoInitDone || width <= 0.0f || height <= 0.0f)
    {
        return 0;
    }
    winw = videoRealWinW();
    winh = videoRealWinH();
    if (winw <= 0.0f || winh <= 0.0f)
    {
        return 0;
    }
    bandw = winw;
    bandl = 0.0f;
    if (s_CfgWidescreen)
    {
        bandw = winh * (4.0f / 3.0f);
        if (bandw > winw)
        {
            bandw = winw;
        }
        bandl = (winw - bandw) * 0.5f;
    }
    *px = (s32)(bandl + (gx - left) * bandw / width);
    *py = (s32)((gy - top) * winh / height);
    return 1;
}

void portMouseMenuWarp(f32 gx, f32 gy, f32 left, f32 top, f32 width, f32 height)
{
    extern void portInputMouseWarp(s32 x, s32 y);
    s32 px, py;

    if (videoMenuToWindow(gx, gy, left, top, width, height, &px, &py))
    {
        portInputMouseWarp(px, py);
    }
}

/**
 * Clamp park: the menu clamped its cursor from (gx,gy) to (cx,cy). The pointer
 * is only pulled to the clamp on a move back toward the box along a clamped
 * axis (see input_pc.c s_PollX), so the mouse can still leave the window.
 */
void portMouseMenuPark(f32 gx, f32 gy, f32 cx, f32 cy, f32 left, f32 top, f32 width, f32 height)
{
    extern void portInputMousePark(s32 x, s32 y, s32 axes);
    s32 px, py;
    s32 axes = (cx != gx ? 1 : 0) | (cy != gy ? 2 : 0);

    if (videoMenuToWindow(cx, cy, left, top, width, height, &px, &py))
    {
        portInputMousePark(px, py, axes);
    }
}

/** [display] keys; returns 1 when consumed (called from the ini loop). */
static s32 videoClampPct(s32 v);   /* volume percent guard, defined with the accessors */
static s32 videoParseHexRGB(const char *v);
static void videoApplyVolumes(void);

/** The sim tick follows the frame cap: one rate knob, so uncapped fps means an uncapped tick and a
 * 120 fps cap means a 120 Hz tick.
 *
 * Two things this deliberately will not do:
 *  - Take the tick below 60. The engine's authored rate is 60 and the raised-tick work
 *    (docs/port/tick-rate-binding.md) only goes up; a 30 fps cap still gets a 60 Hz sim.
 *  - Override tickhz=hw, the console's own frame pacing (an expert ini-only mode). */
static void videoPersistDerivedTick(void);

/* the room_cache that hw pacing switched off, put back when hw is left
 * (it is not a table row, so nothing else would until the next launch).
 * 0 = nothing saved. */
static int s_RoomCacheBeforeHw = 0;

static void videoRoomCacheAfterHw(void)
{
    if (s_RoomCacheBeforeHw != 0 && s_CfgTickHz != -1)
    {
        s_CfgRoomCache = s_RoomCacheBeforeHw;
        s_RoomCacheBeforeHw = 0;
        portConLogf("ge: video: hw pacing off - room_cache %d back on\n", s_CfgRoomCache);
        portRoomCacheSetMode(s_CfgRoomCache);
    }
}

static void videoCoupleTickToMaxFps(void)
{
    s32 want;

#ifdef GE_XBOX
    /* Not on the console: it runs the N64's one-frame-per-vblank cadence, and this coupling reaches
     * portTickSetHz without the tickhz handler's clamp to 60. tickhz=hw would
     * also force room_cache to 0. */
    if (s_CfgTickHz != 60)
    {
        s_CfgTickHz = 60;
        portTickSetHwPace(0);
        portTickSetHz(60);
    }
    return;
#endif

    if (s_CfgMaxFps == -1)
    {   /* maxfps=-1 = "hardware" on the menu: exactly what tickhz=hw does,
         * through the same setter. */
        if (s_CfgTickHz != -1)
        {
            videoSetDisplayOption("tickhz", "hw");
        }
        return;
    }
    if (s_CfgTickHz == -1)
    {   /* hw pacing from an ini tickhz=hw: not ours to touch... unless the
         * menu just picked a real Max FPS, which is the player leaving it */
        if (s_CfgTickLoadDone)
        {
            portTickSetHwPace(0);
            s_CfgTickHz = -2;  /* no `want` equals it, so the coupling below always runs:
                                * 0 matched Uncapped and left hw's 60 Hz live */
            videoRoomCacheAfterHw();
        }
        else
        {
            return;
        }
    }
    want = (s_CfgMaxFps <= 0) ? 0 : (s_CfgMaxFps < 60) ? 60 : s_CfgMaxFps;
    if (want == s_CfgTickHz)
    {
        return;
    }
    s_CfgTickHz = want;
    portTickSetHwPace(0);
    portTickSetHz(s_CfgTickHz);
    if (s_CfgTickLoadDone)
    {
        videoPersistDerivedTick(); /* a live change records itself at once */
    }
}

/** Write the derived tick back once when an existing midas.ini disagrees, so a stale hand-set
 * tickhz does not mislead readers. A file without a tickhz line gets none, and
 * hw is never touched. */
static void videoPersistDerivedTick(void)
{
    char buf[16];
    const char *keys[1];
    const char *vals[1];

    if (s_CfgTickHz == -1 || !s_CfgTickSeenInIni || s_CfgTickHz == s_CfgTickAsWritten)
    {
        return;
    }
    SDL_snprintf(buf, sizeof(buf), "%d", s_CfgTickHz);
    keys[0] = "tickhz";
    vals[0] = buf;
    portConLogf("ge: video: tickhz follows maxfps - midas.ini %d -> %d\n", s_CfgTickAsWritten, s_CfgTickHz);
    portIniWriteStrs("[display]", keys, vals, 1);
    s_CfgTickAsWritten = s_CfgTickHz;
}

/* [display] classic_res .. classic_hitches: which parts Classic Mode applies
 * (the CLASSIC sheet, opened from VIDEO's middle tab). Bits 0..6 follow
 * port_options.c sClassicKeys (the settings it forces), 7 is the 4:3 pillars,
 * 8 the load hitches, 9 the composite filter, 10 the N64 AA (VI) edge
 * blend. All on by default = Classic
 * Mode as it always was. */
static const char *const s_ClassicPartKeys[] = {
    "classic_res", "classic_filter", "classic_aniso", "classic_pacing", "classic_msaa",
    "classic_mipmaps", "classic_filter2d", "classic_pillars", "classic_hitches",
    "classic_composite", "classic_n64aa",
    "classic_mono",   /* 11: mono sound effects (Murk 2026-11-01); append-only */
};
#define CLASSIC_PART_COUNT ((int) (sizeof(s_ClassicPartKeys) / sizeof(s_ClassicPartKeys[0])))
#define CLASSIC_PART_MIPMAPS 5
#define CLASSIC_PART_PILLARS 7
#define CLASSIC_PART_HITCHES 8
#define CLASSIC_PART_COMPOSITE 9
#define CLASSIC_PART_N64AA 10
#define CLASSIC_PART_MONO 11
static int s_CfgClassicParts = (1 << CLASSIC_PART_COUNT) - 1;

static int videoClassicPartIndex(const char *key)
{
    int i;

    for (i = 0; i < CLASSIC_PART_COUNT; i++)
    {
        if (SDL_strcasecmp(key, s_ClassicPartKeys[i]) == 0)
        {
            return i;
        }
    }
    return -1;
}

/** 1 = Classic Mode applies part `i` (port_options.c, frametiming.c). */
s32 portClassicPart(s32 i)
{
    return (i >= 0 && i < CLASSIC_PART_COUNT) ? ((s_CfgClassicParts >> i) & 1) : 0;
}

/* Classic Mode is on and its N64 AA part too: the VI edge blend runs (videoApplyAa) */
static int videoClassicViOn(void)
{
    return s_CfgN64Aa && portClassicPart(CLASSIC_PART_N64AA);
}

/** Load hitches are a Classic part; they still only happen under hardware pacing. */
s32 portClassicHitches(void)
{
    return portClassicPart(CLASSIC_PART_HITCHES);
}

/* [display] classic_saved=<low_res>,<filtering>,<anisotropy>,<maxfps>,<msaa>,<mipmaps>,<filter_2d>:
 * the values from before Classic Mode forced them, so turning it off restores
 * them (written by front.c portSheetApply; order = port_sheet_classic_keys).
 * Append-only: an older four-field line still reads. */
#define CLASSIC_SAVED_MAX 7
static s32 s_CfgClassicSaved[CLASSIC_SAVED_MAX];
static int s_CfgClassicSavedSet = 0;  /* how many fields are held, 0 = none */

/** Fills v[0..n) and returns n, the number of values held (0, 4 or 7). */
s32 portVideoClassicSavedGet(s32 *v)
{
    int i;

    for (i = 0; i < s_CfgClassicSavedSet; i++)
    {
        v[i] = s_CfgClassicSaved[i];
    }
    return s_CfgClassicSavedSet;
}

void portVideoClassicSavedSet(const s32 *v)
{
    char buf[96];
    const char *keys[1];
    const char *vals[1];
    int i;

    for (i = 0; i < CLASSIC_SAVED_MAX; i++)
    {
        s_CfgClassicSaved[i] = v[i];
    }
    s_CfgClassicSavedSet = CLASSIC_SAVED_MAX;
    SDL_snprintf(buf, sizeof(buf), "%d,%d,%d,%d,%d,%d,%d", (int) v[0], (int) v[1], (int) v[2], (int) v[3],
                 (int) v[4], (int) v[5], (int) v[6]);
    keys[0] = "classic_saved";
    vals[0] = buf;
    portIniWriteStrs("[display]", keys, vals, 1);
}

/* ---- [display] keys that are one integer ----------------------------------
 * One row per setting: the midas.ini key, the variable, how a value is read
 * (VO_INT: the number as written; VO_BOOL: 0 / 1 from "is it non-zero") and
 * whether portVideoOptionGet answers with the variable (the in-game menus and
 * the console read through it). videoSetDisplayOption, portVideoOptionGet and
 * the default midas.ini writer all work from this table; a key with any logic
 * of its own (clamps, words, side effects, old spellings) is not here and
 * keeps its own lines in those three functions.
 *
 * ORDER: the rows down to "p1_ends_match" are in the order the default midas.ini
 * lists them (videoIniWriteInts writes a run of rows by its first and last
 * key); the order of the rest does not matter. */
enum { VO_INT, VO_BOOL };

static const struct VideoIntOpt {
    const char *key;
    int *var;
    u8 parse;   /* VO_INT / VO_BOOL */
    u8 get;     /* 1 = portVideoOptionGet returns *var */
} s_VideoIntOpts[] = {
    { "window_width",            &s_CfgWindowW,                 VO_INT,  0 },
    { "window_height",           &s_CfgWindowH,                 VO_INT,  0 },
    { "widescreen",              &s_CfgWidescreen,              VO_INT,  1 },
    { "scope_steady",            &s_CfgScopeSteady,             VO_INT,  1 },
    { "msaa",                    &s_CfgMsaa,                    VO_INT,  1 },
    { "anisotropy",              &s_CfgAnisotropy,              VO_INT,  0 },
    { "filter_2d",               &s_CfgFilter2D,                VO_INT,  1 },
    { "hd_font",                 &s_CfgHdFont,                  VO_BOOL, 1 },
    { "fix_shootthrough",        &s_CfgFixShootThrough,         VO_INT,  1 },
    { "distance_fading",         &s_CfgDistanceFading,          VO_INT,  1 },
    { "true_enemy_rockets",      &s_CfgTrueEnemyRockets,        VO_INT,  1 },
    { "weapon_fov",              &s_CfgWeaponFov,               VO_BOOL, 1 },
    { "render_thread",           &s_CfgRenderThread,            VO_INT,  1 },
    { "hdr",                     &s_CfgHdr,                     VO_BOOL, 0 },
    { "adzy",                    &s_CfgAdzy,                    VO_INT,  1 },
    { "unlock_all",              &s_CfgUnlockAll,               VO_INT,  1 },
    { "pause_pillars",           &s_CfgPausePillars,            VO_INT,  1 },
    { "hud_scale",               &s_CfgHudScale,                VO_BOOL, 1 },
    { "health_wide",             &s_CfgHealthWide,              VO_BOOL, 1 },
    { "always_crosshair",        &s_CfgAlwaysCrosshair,         VO_INT,  1 },
    { "mission_timer",           &s_CfgMissionTimer,            VO_INT,  1 },
    { "stereo_pan",              &s_CfgStereoPan,               VO_INT,  1 },
    { "aim_lock",                &s_CfgAimLock,                 VO_INT,  1 },
    { "mp_aim_lock",             &s_CfgMpAimLock,               VO_BOOL, 1 },
    { "mp_sight_on_screen",      &s_CfgMpSight,                 VO_BOOL, 1 },
    { "mp_show_names",           &s_CfgMpShowNames,             VO_BOOL, 1 },
    { "mp_overhead_names",       &s_CfgMpOverheadNames,         VO_INT,  1 },   /* 0 off, 1 on, 2 the leader only ("1st") */
    { "mp_radar_height",         &s_CfgMpRadarHeight,           VO_BOOL, 1 },
    { "mp_3p_wide_top",          &s_CfgMp3pWideTop,             VO_BOOL, 1 },
    { "mp_invisibility",         &s_CfgMpInvisibility,          VO_BOOL, 1 },
    { "mp_dk_mode",              &s_CfgMpDkMode,                VO_BOOL, 1 },
    { "mp_tiny_players",         &s_CfgMpTinyPlayers,           VO_BOOL, 1 },
    { "mp_paintball",            &s_CfgMpPaintball,             VO_BOOL, 1 },
    { "mp_no_radar",             &s_CfgMpNoRadar,               VO_BOOL, 1 },
    { "mp_turbo_mode",           &s_CfgMpTurbo,                 VO_BOOL, 1 },
    { "mp_unlimited_ammo",       &s_CfgMpUnlimitedAmmo,         VO_BOOL, 1 },
    { "mp_hud_wide",             &s_CfgMpHudWide,               VO_BOOL, 1 },
    { "mp_pillarbox",            &s_CfgMpPillarbox,             VO_BOOL, 1 },
    { "mp_player_windows",       &s_CfgMpPlayerWindows,         VO_BOOL, 1 },
    { "mp_always_crosshair",     &s_CfgMpAlwaysCrosshair,       VO_BOOL, 1 },
    { "mp_fix_shootthrough",     &s_CfgMpFixShootThrough,       VO_BOOL, 1 },
    { "mp_spawn_weapon",         &s_CfgMpSpawnWeapon,           VO_BOOL, 1 },
    { "mp_random_spawns",        &s_CfgMpRandomSpawns,          VO_BOOL, 1 },
    { "mp_head_roll",            &s_CfgMpHeadRoll,              VO_BOOL, 1 },
    { "unlimited_explosions",    &s_CfgUnlimitedExplosions,     VO_BOOL, 1 },
    { "more_bullet_holes",       &s_CfgMoreHoles,               VO_BOOL, 1 },
    { "pickup_any_pitch",        &s_CfgPickupAnyPitch,          VO_BOOL, 1 },
    { "fix_xenia_time",          &s_CfgFixXeniaTime,            VO_BOOL, 1 },
    { "fix_cradle_trevelyan",    &s_CfgFixCradleTrev,           VO_BOOL, 1 },
    { "fix_body_height",         &s_CfgFixBodyHeight,           VO_BOOL, 1 },
    { "more_guard_heads",        &s_CfgMoreHeads,               VO_BOOL, 1 },
    { "cheat_hints",             &s_CfgCheatHints,              VO_BOOL, 1 },
    { "mp_char_hires",           &s_CfgMpCharHiRes,             VO_BOOL, 1 },
    { "skip_intro",              &s_CfgSkipIntro,               VO_BOOL, 1 },
    { "difficulty_presets",      &s_CfgDiffPresets,             VO_BOOL, 1 },
    { "gpu_sync",                &s_CfgGpuSync,                 VO_BOOL, 1 },
    { "mp_unlimited_explosions", &s_CfgMpUnlimitedExplosions,   VO_BOOL, 1 },
    { "watch_static",            &s_CfgWatchStatic,             VO_BOOL, 1 },
    { "fast_pause",              &s_CfgFastPause,               VO_BOOL, 1 },
    { "armor_hud",               &s_CfgArmorHud,                VO_BOOL, 1 },
    { "setting_help",            &s_CfgSettingHelp,             VO_BOOL, 1 },
    { "mouse_auto_aim",          &s_CfgMouseAutoAim,            VO_BOOL, 1 },
    { "mute_unfocused",          &s_CfgMuteUnfocused,           VO_BOOL, 1 },
    { "mp_death_music",          &s_CfgMpDeathMusic,            VO_BOOL, 1 },
    { "mp_ltk_health",           &s_CfgMpLtkHealth,             VO_BOOL, 1 },
    { "mp_no_armor",             &s_CfgMpNoArmor,               VO_BOOL, 1 },
    { "mp_friendly_fire",        &s_CfgMpFriendlyFire,          VO_BOOL, 1 },
    { "p1_ends_match",           &s_CfgMpP1EndsMatch,           VO_INT,  1 },
    { "window_x",                &s_CfgWindowX,                 VO_INT,  0 },
    { "window_y",                &s_CfgWindowY,                 VO_INT,  0 },
    { "window_display",          &s_CfgWindowDisplay,           VO_INT,  0 },
    { "exclusive_width",         &s_CfgExclW,                   VO_INT,  0 },
    { "exclusive_height",        &s_CfgExclH,                   VO_INT,  0 },
    { "high_lod",                &s_CfgHighLod,                 VO_INT,  1 },
    { "n64_aa",                  &s_CfgN64Aa,                   VO_BOOL, 1 },
    { "show_fps",                &s_CfgShowFps,                 VO_INT,  1 },
    { "random_blood",            &s_CfgRandomBlood,             VO_INT,  1 },
};

static const struct VideoIntOpt *videoIntOptFind(const char *key)
{
    size_t i;

    for (i = 0; i < sizeof(s_VideoIntOpts) / sizeof(s_VideoIntOpts[0]); i++)
    {
        if (SDL_strcasecmp(key, s_VideoIntOpts[i].key) == 0)
        {
            return &s_VideoIntOpts[i];
        }
    }
    return NULL;
}

/* the default midas.ini: "key=value" for the table rows from `first` to `last` */
static void videoIniWriteInts(FILE *f, const char *first, const char *last)
{
    const struct VideoIntOpt *o = videoIntOptFind(first);
    const struct VideoIntOpt *end = videoIntOptFind(last);

    for (; o != NULL && end != NULL && o <= end; o++)
    {
        fprintf(f, "%s=%d\n", o->key, *o->var);
    }
}

/* [display] fullscreen: the 3-way display mode. Words or the legacy numbers;
 * anything unrecognised but non-zero reads as fullscreen, which is what the
 * old atoi did for every truthy value. */
static int videoDisplayMode(const char *value)
{
    if (SDL_strcasecmp(value, "windowed") == 0)  return VIDEO_FS_WINDOWED;
    if (SDL_strcasecmp(value, "fullscreen") == 0) return VIDEO_FS_BORDERLESS;
    if (SDL_strcasecmp(value, "borderless") == 0) return VIDEO_FS_BORDERLESS;
    if (SDL_strcasecmp(value, "exclusive") == 0) return VIDEO_FS_EXCLUSIVE;
    {
        int v = SDL_atoi(value);
        if (v <= 0) return VIDEO_FS_WINDOWED;
        if (v >= VIDEO_FS_EXCLUSIVE) return VIDEO_FS_EXCLUSIVE;
        return VIDEO_FS_BORDERLESS;
    }
}

/* [display] low_res: 0 off, 1 or "hw" = 240 (the original setting), else a
 * line count snapped to 240 / 480 / 720 / 1080 */
static int videoLowResLines(const char *value)
{
    int n;
    if (SDL_strcasecmp(value, "hw") == 0) return 240;
    if (SDL_strcasecmp(value, "off") == 0) return 0;
    n = SDL_atoi(value);
    if (n <= 0) return 0;
    if (n == 1 || n <= 240) return 240;
    if (n <= 480) return 480;
    if (n <= 720) return 720;
    return 1080;
}

static int s_CfgVideoDriverSet; /* [display] video_driver named a driver this build has */

int videoSetDisplayOption(const char *key, const char *value)
{
    const struct VideoIntOpt *io = videoIntOptFind(key);

    if (io != NULL)
    {   /* a plain integer key (s_VideoIntOpts) */
        *io->var = (io->parse == VO_BOOL) ? (SDL_atoi(value) != 0) : SDL_atoi(value);
        return 1;
    }
    if (SDL_strcasecmp(key, "fullscreen") == 0)    { s_CfgFullscreen = videoDisplayMode(value); return 1; }
    if (SDL_strcasecmp(key, "video_driver") == 0)
    {   /* SDL_HINT_VIDEO_DRIVER, read before SDL_Init (videoLoadConfig runs
         * ahead of gfx_init): "x11" on a Wayland desktop gives split-screen
         * keyboards and mice their own devices; empty = SDL's own order */
        if (value[0] != '\0')
        {   /* a comma list, as the hint takes it; a name this build lacks
             * (x11 on Windows, a typo) is dropped, not fatal: SDL tries only
             * the drivers in the hint and never its own order after them */
            char list[128] = "";
            char buf[128];
            char *tok, *next;
            int n = SDL_GetNumVideoDrivers();

            SDL_strlcpy(buf, value, sizeof(buf));
            for (tok = buf; tok != NULL; tok = next)
            {
                int i;

                next = SDL_strchr(tok, ',');
                if (next != NULL) *next++ = '\0';
                while (*tok == ' ') tok++;
                if (*tok == '\0') continue;
                for (i = 0; i < n && SDL_strcasecmp(SDL_GetVideoDriver(i), tok) != 0; i++);
                if (i == n)
                {
                    portConLogf("ge: video: video_driver=%s: not an SDL video driver on this system, ignored\n", tok);
                    continue;
                }
                if (list[0] != '\0') SDL_strlcat(list, ",", sizeof(list));
                SDL_strlcat(list, SDL_GetVideoDriver(i), sizeof(list));
            }
            if (list[0] != '\0')
            {
                SDL_SetHint(SDL_HINT_VIDEO_DRIVER, list);
                s_CfgVideoDriverSet = 1;
            }
        }
        return 1;
    }
    if (SDL_strcasecmp(key, "low_res") == 0)       { s_CfgLowRes = videoLowResLines(value); return 1; }
    /* "mipmaps" is the key the menu overhaul settled on (spec 2.1);
     * "hw_mipmaps" is the older name and stays readable. */
    if (SDL_strcasecmp(key, "mipmaps") == 0
        || SDL_strcasecmp(key, "hw_mipmaps") == 0) { s_CfgMipmaps = SDL_atoi(value) != 0; return 1; }
    if (SDL_strcasecmp(key, "room_cache") == 0)    { s_CfgRoomCache = SDL_atoi(value); if (s_CfgRoomCache < 0 || s_CfgRoomCache > 2) s_CfgRoomCache = 0; if (s_CfgRoomCache == 0) { s_RoomCacheBeforeHw = 0; /* room_cache: an explicit 0 is not put back */ } if (s_CfgTickHz == -1 && s_CfgRoomCache != 0) { portConLogf("ge: video: tickhz=hw - room_cache forced 0\n"); s_RoomCacheBeforeHw = s_CfgRoomCache; s_CfgRoomCache = 0; } portRoomCacheSetMode(s_CfgRoomCache); return 1; }
#ifdef GE_XBOX
    if (SDL_strcasecmp(key, "xbox_mode") == 0)
    {
        if (SDL_strcasecmp(value, "480p") == 0)       s_CfgXboxMode = 0;
        else if (SDL_strcasecmp(value, "720p") == 0)  s_CfgXboxMode = 1;
        else if (SDL_strcasecmp(value, "1080i") == 0) s_CfgXboxMode = 2;
        else { s_CfgXboxMode = SDL_atoi(value); if (s_CfgXboxMode < 0 || s_CfgXboxMode > 2) s_CfgXboxMode = 0; }
        return 1;
    }
#endif
    if (SDL_strcasecmp(key, "tri_hoist") == 0)     { s_CfgTriHoist = SDL_atoi(value) != 0; gfx_tri_hoist = s_CfgTriHoist ? 1u : 0u; return 1; }
#ifdef GE_XBOX
    if (SDL_strcasecmp(key, "xbox_clip_xy") == 0)  { s_CfgXboxClipXy = SDL_atoi(value) != 0; gfx_xbox_clip_xy = s_CfgXboxClipXy ? 1u : 0u; return 1; }
    if (SDL_strcasecmp(key, "xbox_clip_near") == 0) { s_CfgXboxClipNear = SDL_atoi(value) != 0; gfx_xbox_clip_near = s_CfgXboxClipNear ? 1u : 0u; return 1; }
    if (SDL_strcasecmp(key, "xbox_gpu_cull") == 0)  { s_CfgXboxGpuCull = SDL_atoi(value); if (s_CfgXboxGpuCull < 0 || s_CfgXboxGpuCull > 2) s_CfgXboxGpuCull = 2; gfx_xbox_gpu_cull = (uint32_t)s_CfgXboxGpuCull; return 1; }
    if (SDL_strcasecmp(key, "xbox_vp_legacy") == 0) { s_CfgXboxVpLegacy = SDL_atoi(value) != 0; gfx_xbox_vp_legacy = s_CfgXboxVpLegacy ? 1u : 0u; return 1; }
    if (SDL_strcasecmp(key, "xbox_gpu_fullconst") == 0)  { s_CfgXboxGpuFullConst = SDL_atoi(value) != 0; gfx_xbox_gpu_fullconst = s_CfgXboxGpuFullConst ? 1u : 0u; return 1; }
    if (SDL_strcasecmp(key, "xbox_gpu_via_stream") == 0) { s_CfgXboxGpuViaStream = SDL_atoi(value) != 0; gfx_xbox_gpu_via_stream = s_CfgXboxGpuViaStream ? 1u : 0u; return 1; }
#endif
    if (SDL_strcasecmp(key, "xbox_gpu_lit") == 0)  { s_CfgXboxGpuLit = SDL_atoi(value) != 0; gfx_xbox_gpu_lit = s_CfgXboxGpuLit ? 1u : 0u; return 1; }
    if (SDL_strcasecmp(key, "xbox_part_skiptex") == 0) { s_CfgXboxPartSkipTex = SDL_atoi(value) != 0; gfx_xbox_part_skiptex = s_CfgXboxPartSkipTex ? 1u : 0u; return 1; }
    if (SDL_strcasecmp(key, "xbox_xlu_visits_max") == 0) { s_CfgXboxXluVisitsMax = SDL_atoi(value); if (s_CfgXboxXluVisitsMax < 0) s_CfgXboxXluVisitsMax = 0; gfx_xbox_xlu_visits_max = (uint32_t)s_CfgXboxXluVisitsMax; return 1; }
    if (SDL_strcasecmp(key, "xbox_xlu_batch") == 0) { s_CfgXboxXluBatch = SDL_atoi(value) != 0; gfx_xbox_xlu_batch = s_CfgXboxXluBatch ? 1u : 0u; return 1; }
    if (SDL_strcasecmp(key, "xbox_xlu_retained") == 0) { s_CfgXboxXluRetained = SDL_atoi(value) != 0; gfx_xbox_xlu_retained = s_CfgXboxXluRetained ? 1u : 0u; return 1; }
    if (SDL_strcasecmp(key, "xbox_xlu_planar_units") == 0) { s_CfgXboxXluPlanar = SDL_atoi(value) != 0; gfx_xbox_xlu_planar_units = s_CfgXboxXluPlanar ? 1u : 0u; return 1; }
    if (SDL_strcasecmp(key, "classic_saved") == 0)
    {
        int f[CLASSIC_SAVED_MAX];
        int n = SDL_sscanf(value, "%d,%d,%d,%d,%d,%d,%d", &f[0], &f[1], &f[2], &f[3], &f[4], &f[5], &f[6]);
        int i;

        if (n == 4 || n == CLASSIC_SAVED_MAX)
        {
            for (i = 0; i < n; i++)
            {
                s_CfgClassicSaved[i] = f[i];
            }
            s_CfgClassicSavedSet = n;
        }
        return 1;
    }
    if (SDL_strcasecmp(key, "maxfps") == 0)        { s_CfgMaxFps = SDL_atoi(value); videoCoupleTickToMaxFps(); return 1; }
    if (SDL_strcasecmp(key, "vsync") == 0)
    {   /* 0 off, 1 on, 2 adaptive, 3 vrr; the words read too */
        s_CfgVsync = (SDL_strcasecmp(value, "adaptive") == 0) ? 2 : (SDL_strcasecmp(value, "vrr") == 0) ? 3
                   : (SDL_strcasecmp(value, "on") == 0) ? 1 : (SDL_strcasecmp(value, "off") == 0) ? 0 : SDL_atoi(value);
        if (s_CfgVsync < 0 || s_CfgVsync > 3)
        {
            s_CfgVsync = 1;
        }
        return 1;
    }
    if (SDL_strcasecmp(key, "tickhz") == 0)        {
        /* "hw" / -1: the console's frame pacing on the 60 Hz sim
         * (frametiming.c portTickHwPace); room_cache is forced off with it
         * below - the fill model reads the interpreter's triangles */
        if (SDL_strcasecmp(value, "hw") == 0 || SDL_atoi(value) == -1)
        {
#ifdef GE_XBOX
            /* the console runs the N64's 60 Hz cadence and never hw
             * pacing (videoCoupleTickToMaxFps) - and hw would switch the
             * retained path off for good. Like a number: clamp to 60, and
             * record it so the file's hw line is rewritten. */
            portConLogf("ge: xbox: tickhz=hw ignored - the console runs at 60 (one frame per vblank)\n");
            s_CfgTickHz = 60;
            portTickSetHwPace(0);
            portTickSetHz(60);
            if (!s_CfgTickLoadDone)
            {
                s_CfgTickSeenInIni = 1;
                s_CfgTickAsWritten = -1;
            }
            return 1;
#endif
            s_CfgTickHz = -1;
            portTickSetHz(60);
            portTickSetHwPace(1);
            if (s_CfgRoomCache != 0)
            {
                portConLogf("ge: video: tickhz=hw - room_cache forced 0 (the fill model reads the interpreter's triangles)\n");
                s_RoomCacheBeforeHw = s_CfgRoomCache;
                s_CfgRoomCache = 0;
                portRoomCacheSetMode(0);
            }
            if (!s_CfgTickLoadDone)
            {   /* an ini tickhz=hw: record it as the numeric arm does, or
                 * leaving hw via Max FPS never rewrites it. */
                s_CfgTickSeenInIni = 1;
                s_CfgTickAsWritten = -1;
            }
            return 1;
        }
        portTickSetHwPace(0);
        s_CfgTickHz = SDL_atoi(value);
        s_CfgTickSeenInIni = 1;
        s_CfgTickAsWritten = s_CfgTickHz;
#ifdef GE_XBOX
        /* More than one gfx task per vblank queues two flips in pbkit's ring
         * and tears the display, so the console runs the N64's
         * one-frame-per-vblank 60 Hz cadence. */
        if (s_CfgTickHz != 60) {
            portConLogf("ge: xbox: tickhz=%d ignored - the console runs at 60 (one frame per vblank)\n", s_CfgTickHz);
            s_CfgTickHz = 60;
        }
#endif
        portTickSetHz(s_CfgTickHz);
        return 1;
    }
    if (SDL_strcasecmp(key, "renderer") == 0)
    {   /* gl / gpu (1 / vulkan / metal read as gpu); takes effect at the next start */
        s_CfgRenderer = (SDL_strcasecmp(value, "gpu") == 0 || SDL_strcasecmp(value, "vulkan") == 0
                         || SDL_strcasecmp(value, "metal") == 0 || SDL_strcmp(value, "1") == 0) ? 1 : 0;
        return 1;
    }
    if (SDL_strcasecmp(key, "hdr_paper_white") == 0)
    {
        int nits = SDL_atoi(value);

        s_CfgHdrPaperWhite = (nits < 80) ? 80 : (nits > 500) ? 500 : nits;
#ifndef GE_XBOX
        {
            extern void gfx_sdl_hdr_paper_white_set(int nits);

            gfx_sdl_hdr_paper_white_set(s_CfgHdrPaperWhite); /* live: the next present uses it */
        }
#endif
        return 1;
    }
    if (videoClassicPartIndex(key) >= 0)
    {
        const int bit = 1 << videoClassicPartIndex(key);

        s_CfgClassicParts = (SDL_atoi(value) != 0) ? (s_CfgClassicParts | bit) : (s_CfgClassicParts & ~bit);
        gfx_composite = (uint32_t) portClassicPart(CLASSIC_PART_COMPOSITE);
        gfx_vi_blend = (uint32_t) portClassicPart(CLASSIC_PART_N64AA);
        return 1;
    }
    if (SDL_strcasecmp(key, "hud_wide") == 0)
    {   /* the folder's HUD row = Rare's ratio option, the watch's "hud" row.
         * Global, like the six player options: every stage start loads the
         * save's ratio bit (file2.c), so this copy is laid back over it there,
         * or a folder change was lost at the first level */
        extern void set_screen_ratio(s32 ratio);   /* options.c: SCREEN_RATIO_NORMAL 0 / SCREEN_RATIO_16_9 1 */
        s_CfgHudWide = SDL_atoi(value) != 0 ? 1 : 0;
        set_screen_ratio(s_CfgHudWide);
        return 1;
    }
    if (SDL_strcasecmp(key, "shadow_alpha") == 0)
    {
        s_CfgShadowAlpha = SDL_atoi(value);
        if (s_CfgShadowAlpha < 0)   { s_CfgShadowAlpha = 0; }
        if (s_CfgShadowAlpha > 200) { s_CfgShadowAlpha = 200; }
        return 1;
    }
    /* The key is mp_no_auto_aim now (On = no auto aim for all players); an
     * older mp_auto_aim (1 = allowed) is still read unless an mp_no_auto_aim
     * line has been seen. */
    if (SDL_strcasecmp(key, "mp_no_auto_aim") == 0) { s_CfgMpAutoAim = SDL_atoi(value) == 0; s_CfgMpNoAutoAimSeen = 1; return 1; }
    if (SDL_strcasecmp(key, "mp_auto_aim") == 0)   { if (!s_CfgMpNoAutoAimSeen) s_CfgMpAutoAim = SDL_atoi(value) != 0; return 1; }
    if (SDL_strncasecmp(key, "mp_window", 9) == 0 && key[9] >= '2' && key[9] <= '4' && key[10] == '_')
    {   /* mp_window<N>_x/y/w/h/display/fullscreen: player N's saved window */
        struct GfxPlayerWindowGeom *g = &s_CfgMpWin[key[9] - '1'];
        const char *f = key + 11;
        int v = SDL_atoi(value);

        if (SDL_strcasecmp(f, "x") == 0)               { g->x = v; }
        else if (SDL_strcasecmp(f, "y") == 0)          { g->y = v; }
        else if (SDL_strcasecmp(f, "w") == 0)          { g->w = v; }
        else if (SDL_strcasecmp(f, "h") == 0)          { g->h = v; }
        else if (SDL_strcasecmp(f, "display") == 0)    { g->display = v; }
        else if (SDL_strcasecmp(f, "fullscreen") == 0) { g->fullscreen = v != 0; }
        else { return 0; }
        g->valid = g->w > 0 && g->h > 0;   /* a size makes it; the rest may stay 0 */
        return 1;
    }
    if (SDL_strcasecmp(key, "outro_hold") == 0) { s_CfgOutroHold = SDL_clamp(SDL_atoi(value), 0, 3000); return 1; }
    if (SDL_strcasecmp(key, "composite") == 0)    { (void) value; return 1; }   /* a day-one ini line: Classic Mode owns it now */
    /* head_roll is the key now (1 = vanilla). An older ini's no_head_roll is
     * honoured inverted, but a head_roll line always wins. */
    if (SDL_strcasecmp(key, "head_roll") == 0)     { s_CfgNoHeadRoll = SDL_atoi(value) == 0; s_CfgHeadRollKeySeen = 1; return 1; }
    if (SDL_strcasecmp(key, "no_head_roll") == 0)  { if (!s_CfgHeadRollKeySeen) s_CfgNoHeadRoll = SDL_atoi(value) != 0; return 1; }
    /* store only - this function IS the midas.ini parser and runs long before
     * the sound system exists; portVideoOptionSet does the live apply */
    if (SDL_strncasecmp(key, "player", 6) == 0 && key[6] >= '1' && key[6] <= '4'
        && SDL_strcasecmp(key + 7, "_crosshair_color") == 0)
    {   /* a player's own crosshair (Player Options / profiles):
         * "-" or empty = follow crosshair_color, "default" = the vanilla red */
        const int p = key[6] - '1';

        s_CfgPlayerXhair[p] = (value[0] == '\0' || value[0] == '-') ? -2
                            : (SDL_strcasecmp(value, "default") == 0) ? -1 : videoParseHexRGB(value);
        if (s_CfgPlayerXhair[p] < -1)
        {
            s_CfgPlayerXhair[p] = -2;
        }
        return 1;
    }
    if (SDL_strcasecmp(key, "crosshair_color") == 0)
    {

        s_CfgCrosshairColor = videoParseHexRGB(value);
        portTexCrosshairRefresh(0);   /* no-op until the sprite has been loaded once (boot) */
        return 1;
    }
    if (SDL_strcasecmp(key, "music_volume") == 0)  { s_CfgMusicVolume = videoClampPct(SDL_atoi(value)); s_CfgVolumesSet = 1; return 1; }
    {
        const int po = videoPlayerOptIndex(key);
        if (po >= 0) { s_CfgPlayerOpt[po] = SDL_atoi(value) != 0; s_CfgPlayerOptsMask |= 1 << po; return 1; }
    }
    if (SDL_strcasecmp(key, "sfx_volume") == 0)    { s_CfgSfxVolume = videoClampPct(SDL_atoi(value)); s_CfgVolumesSet = 1; return 1; }
    if (SDL_strcasecmp(key, "hfov_wide") == 0)
    {   /* HORIZONTAL degrees on a 16:9 picture - the menus'
         * number and midas.ini's key. 90 is vanilla's 60 (so are 91 / 92). */
        float v = (float) videoFovAcross(SDL_atof(value), 9.0 / 16.0);

        if (SDL_atoi(value) == 90)  { v = 60.0f; }   /* 90 IS vanilla (videoHfovWide) */
        if (v > 59.5f && v < 60.5f) { v = 60.0f; }   /* 91 / 92: an ini from before 90 took the name */
        if (v < 40.0f)  { v = 40.0f; }
        if (v > 120.0f) { v = 120.0f; }
        s_CfgFov = v;
        s_FovWideRead = 1;
        return 1;
    }
    if (SDL_strcasecmp(key, "hfov") == 0 && s_FovWideRead)
    {
        return 1;   /* superseded by hfov_wide */
    }
    if (SDL_strcasecmp(key, "fov") == 0 && s_FovWideRead)
    {
        return 1;   /* superseded by hfov_wide */
    }
    if (SDL_strcasecmp(key, "hfov") == 0)
    {   /* older 4:3 key: HORIZONTAL degrees on the 4:3 picture, stored as the
         * vertical angle the projection wants (75 = vanilla's 60). */
        float v = (float) videoFovAcross(SDL_atof(value), 0.75);

        if (v > 59.5f && v < 60.5f) { v = 60.0f; }
        if (v < 40.0f)  { v = 40.0f; }
        if (v > 120.0f) { v = 120.0f; }
        s_CfgFov = v;
        return 1;
    }
    if (SDL_strcasecmp(key, "fov") == 0)
    {   /* the old key, VERTICAL degrees - an older midas.ini still reads */
        s_CfgFov = (float) SDL_atof(value);
        if (s_CfgFov < 40.0f)  { s_CfgFov = 40.0f; }
        if (s_CfgFov > 120.0f) { s_CfgFov = 120.0f; }
        return 1;
    }
    if (SDL_strcasecmp(key, "filtering") == 0)
    {
        SDL_strlcpy(s_CfgFiltering, value, sizeof(s_CfgFiltering));
        return 1;
    }
    return 0;
}

/* ==== Port Options bridge (port_options.c, in-game menus) ================
 *
 * Read / write a [display] key by name at runtime. The SET path is the
 * ini parser's own setter (videoSetDisplayOption) followed by whatever the
 * init-time code did with the value, so a menu change == a midas.ini edit +
 * restart for these keys. Only keys that are per-frame reads on the
 * consumer side are listed (MVP-A: show_fps, widescreen, filter_2d); a key
 * not listed returns 0 = "not available" and the row greys out.
 * See docs/port/port-options-menu.md.
 */
static s32 videoFilteringIndex(void)
{
    if (SDL_strcasecmp(s_CfgFiltering, "point") == 0)
    {
        return 0;
    }
    if (SDL_strcasecmp(s_CfgFiltering, "3point") == 0 || SDL_strcasecmp(s_CfgFiltering, "threepoint") == 0
        || SDL_strcasecmp(s_CfgFiltering, "three-point") == 0)
    {
        return 2;
    }
    if (SDL_strcasecmp(s_CfgFiltering, "trilinear") == 0)
    {
        return 3;
    }
    return 1;
}

/* gfx_mipmaps: 0 = no mip chains, 1 = chains on G_TL_LOD draws, 2 = chains on
 * every textured draw except 2D rects, the sky and non-LOD cut-outs
 * ("trilinear"). Mipmaps are on exactly while Classic Mode is; the ini's
 * mipmaps= no longer counts, and GE_HWMIPMAPS=0/1 overrides. */
static int s_MipmapsEnv = -1;   /* GE_HWMIPMAPS: -1 unset, else 0/1 */

static u32 videoMipmapMode(void)
{
    const int on = (s_MipmapsEnv >= 0) ? s_MipmapsEnv : (s_CfgN64Aa && portClassicPart(CLASSIC_PART_MIPMAPS));

    if (!on)
    {
        return 0u;
    }
    return (videoFilteringIndex() == 3) ? 2u : 1u;
}

/* live: the sampler latch re-sends on the next draw whose mip wish changed;
 * chains are generated on demand, no cache clear */
static void videoApplyMipmaps(void)
{
    const uint32_t mm = videoMipmapMode();

    if (mm != gfx_mipmaps && s_CfgRoomCache != 0)
    {   /* retained rooms / parts replay the mip state they were
         * captured with - void them (render thread, next frame) */
        portRoomCacheSetMode(s_CfgRoomCache);
    }
    gfx_mipmaps = mm;
}

static void videoApplyFiltering(void)
{
    switch (videoFilteringIndex())
    {
    case 0:  gfx_set_texture_filter(FILTER_NONE); break;
    case 2:  gfx_set_texture_filter(FILTER_THREE_POINT); break;
    default: gfx_set_texture_filter(FILTER_LINEAR); break; /* bilinear and trilinear */
    }
    gfx_mipmaps = videoMipmapMode();
}

/* Alt+Enter (gfx_sdl3) changes the window without touching the ini value;
 * mirror it so the page shows the truth and the next save records it. */
static void videoOnFullscreenChanged(bool on)
{
    /* keep whichever fullscreen KIND the ini asked for; Alt+Enter only says
     * on or off, and reading it as "borderless" would silently demote a
     * player who chose exclusive */
    if (!on)
    {
        s_CfgFullscreen = VIDEO_FS_WINDOWED;
    }
    else
    {
        /* gfx_sdl3's fullscreen_flag is the truth: set_fullscreen just used it
         * to pick exclusive vs borderless, and Alt+Enter never changes it, so
         * the kind survives the windowed state recorded above */
        s_CfgFullscreen = (gfx_sdl.get_fullscreen_flag_mode() == 1) ? VIDEO_FS_EXCLUSIVE : VIDEO_FS_BORDERLESS;
    }
}

#ifdef GE_XBOX
int portVideoXboxMode(void)
{
    return s_CfgXboxMode;
}
#endif

/** netplay: take the host's value of a [display] rule key for this session -
 *  parsed like a midas.ini line, never written back (netfront.c restores the
 *  machine's own when the session ends). 1 = a known key. */
s32 portVideoOptionSetSession(const char *key, s32 v)
{
    char buf[16];

    SDL_snprintf(buf, sizeof(buf), "%d", (int) v);
    return videoSetDisplayOption(key, buf);
}

s32 portVideoOptionGet(const char *key, s32 *out)
{
    const struct VideoIntOpt *io = videoIntOptFind(key);

    if (io != NULL && io->get)
    {
        *out = *io->var;
        return 1;
    }
    if (SDL_strcasecmp(key, "fullscreen") == 0)    { *out = s_CfgFullscreen;   return 1; }
    if (SDL_strcasecmp(key, "vsync") == 0)         { *out = s_CfgVsync;        return 1; }
    if (SDL_strcasecmp(key, "maxfps") == 0)        { *out = s_CfgMaxFps;       return 1; }
    if (SDL_strcasecmp(key, "tickhz") == 0)        { *out = s_CfgTickHz;       return 1; }
#ifdef GE_GPU
    /* SDL_GPU builds only: the rows do not exist elsewhere */
    if (SDL_strcasecmp(key, "renderer") == 0)      { *out = s_CfgRenderer;     return 1; }
    if (SDL_strcasecmp(key, "hdr") == 0)           { *out = s_CfgHdr;          return 1; }
    if (SDL_strcasecmp(key, "hdr_paper_white") == 0) { *out = s_CfgHdrPaperWhite; return 1; }
#endif
    if (SDL_strcasecmp(key, "filtering") == 0)     { *out = videoFilteringIndex(); return 1; }
    if (SDL_strcasecmp(key, "anisotropy") == 0)    { *out = (s_CfgAnisotropy >= 2) ? s_CfgAnisotropy : 0; return 1; }
    if (SDL_strcasecmp(key, "low_res") == 0)       { *out = s_CfgLowRes;       return 1; }
    if (SDL_strcasecmp(key, "mipmaps") == 0
        || SDL_strcasecmp(key, "hw_mipmaps") == 0)    { *out = s_CfgMipmaps;      return 1; }
    /* the CHOSEN sample count, not the effective one: n64_aa floors it at 4x
     * (videoApplyAa) and a row that silently showed 4 after you picked 2
     * would look broken. The n64 aa row above it says it needs MSAA. */
    if (SDL_strcasecmp(key, "room_cache") == 0)    { *out = s_CfgRoomCache;    return 1; }
#ifdef GE_XBOX
    if (SDL_strcasecmp(key, "xbox_mode") == 0)     { *out = s_CfgXboxMode;     return 1; }
#endif
    if (SDL_strcasecmp(key, "tri_hoist") == 0)     { *out = s_CfgTriHoist;     return 1; }
#ifdef GE_XBOX
    if (SDL_strcasecmp(key, "xbox_clip_xy") == 0)  { *out = s_CfgXboxClipXy;   return 1; }
    if (SDL_strcasecmp(key, "xbox_clip_near") == 0) { *out = s_CfgXboxClipNear; return 1; }
    if (SDL_strcasecmp(key, "xbox_gpu_cull") == 0)  { *out = s_CfgXboxGpuCull;  return 1; }
    if (SDL_strcasecmp(key, "xbox_vp_legacy") == 0) { *out = s_CfgXboxVpLegacy; return 1; }
    if (SDL_strcasecmp(key, "xbox_gpu_fullconst") == 0)  { *out = s_CfgXboxGpuFullConst; return 1; }
    if (SDL_strcasecmp(key, "xbox_gpu_via_stream") == 0) { *out = s_CfgXboxGpuViaStream; return 1; }
#endif
    if (SDL_strcasecmp(key, "xbox_gpu_lit") == 0)  { *out = s_CfgXboxGpuLit; return 1; }
    if (SDL_strcasecmp(key, "xbox_part_skiptex") == 0) { *out = s_CfgXboxPartSkipTex; return 1; }
    if (SDL_strcasecmp(key, "xbox_xlu_visits_max") == 0) { *out = s_CfgXboxXluVisitsMax; return 1; }
    if (SDL_strcasecmp(key, "xbox_xlu_batch") == 0) { *out = s_CfgXboxXluBatch; return 1; }
    if (SDL_strcasecmp(key, "xbox_xlu_retained") == 0) { *out = s_CfgXboxXluRetained; return 1; }
    if (SDL_strcasecmp(key, "xbox_xlu_planar_units") == 0) { *out = s_CfgXboxXluPlanar; return 1; }
    if (SDL_strcasecmp(key, "fov") == 0)           { *out = (s32)(s_CfgFov + 0.5f); return 1; }
    if (SDL_strcasecmp(key, "hfov") == 0)          { *out = videoHfov(); return 1; }
    if (SDL_strcasecmp(key, "hfov_wide") == 0)     { *out = videoHfovWide(); return 1; }
    if (SDL_strcasecmp(key, "music_volume") == 0)  { *out = s_CfgMusicVolume;  return 1; }
    if (SDL_strcasecmp(key, "sfx_volume") == 0)    { *out = s_CfgSfxVolume;    return 1; }
    if (videoClassicPartIndex(key) >= 0)           { *out = portClassicPart(videoClassicPartIndex(key)); return 1; }
    if (SDL_strcasecmp(key, "hud_wide") == 0)      { extern s32 get_screen_ratio(void); *out = (s_CfgHudWide >= 0) ? s_CfgHudWide : get_screen_ratio() != 0; return 1; }
    if (SDL_strcasecmp(key, "shadow_alpha") == 0)     { *out = s_CfgShadowAlpha; return 1; }
    if (SDL_strcasecmp(key, "mp_no_auto_aim") == 0) { *out = s_CfgMpAutoAim == 0; return 1; }
    if (SDL_strcasecmp(key, "mp_auto_aim") == 0)   { *out = s_CfgMpAutoAim; return 1; }
    if (SDL_strcasecmp(key, "outro_hold") == 0) { *out = s_CfgOutroHold; return 1; }
    if (SDL_strcasecmp(key, "head_roll") == 0)     { *out = s_CfgNoHeadRoll == 0; return 1; }
    if (SDL_strcasecmp(key, "no_head_roll") == 0)  { *out = s_CfgNoHeadRoll; return 1; }
    {
        const int po = videoPlayerOptIndex(key);
        if (po >= 0) { *out = s_CfgPlayerOpt[po]; return 1; }
    }
    return 0;
}

/* exclusive's own mode, live and in midas.ini (window_* stays the window's) */
static void videoExclusiveSizeSet(int w, int h)
{
    static const char *const keys[] = { "exclusive_width", "exclusive_height" };
    char ws[16], hs[16];
    const char *vals[2];

    s_CfgExclW = w;
    s_CfgExclH = h;
    snprintf(ws, sizeof(ws), "%d", w);
    snprintf(hs, sizeof(hs), "%d", h);
    vals[0] = ws;
    vals[1] = hs;
    portIniWriteStrs("[display]", keys, vals, 2);
    s_CfgExclusiveResPicked = 1;
}

/* The swap interval for [display] vsync: 0 off, 1 on, 2 adaptive (-1: GL
 * tears only a late frame; SDL_GPU uses mailbox), 3 VRR (G-Sync / FreeSync):
 * present without waiting while the frame cap is under the display's refresh,
 * so the display follows each frame; at or over the refresh, plain vsync. */
static int videoSwapInterval(void)
{
    extern int gfx_display_refresh_hz(void);   /* gfx_sdl3.cpp: 0 = unknown */

    if (s_CfgVsync == 2)
    {
        return -1;
    }
    if (s_CfgVsync == 3)
    {
        const int hz = s_VideoInitDone ? gfx_display_refresh_hz() : 0;
        const int cap = (s_CfgMaxFps > 0) ? s_CfgMaxFps : (s_CfgMaxFps < 0) ? 60 : 0;   /* -1 = N64 pacing */

        return (cap > 0 && hz > 0 && cap < hz) ? 0 : 1;
    }
    return s_CfgVsync != 0;
}

s32 portVideoOptionSet(const char *key, s32 value)
{
    if (SDL_strcasecmp(key, "shadow_alpha") == 0)     { s_CfgShadowAlpha = (value < 0) ? 0 : (value > 200) ? 200 : value; return 1; }
    char buf[16];
    s32 dummy;

    if (!portVideoOptionGet(key, &dummy))
    {
        return 0; /* not a live key */
    }
    if (SDL_strcasecmp(key, "filtering") == 0)
    {
        SDL_strlcpy(buf, (value == 0) ? "point" : (value == 2) ? "3point"
                       : (value == 3) ? "trilinear" : "bilinear", sizeof(buf));
    }
    else
    {
        SDL_snprintf(buf, sizeof(buf), "%d", (int) value);
    }
    if (!videoSetDisplayOption(key, buf))
    {
        return 0;
    }
    if (SDL_strcasecmp(key, "music_volume") == 0 || SDL_strcasecmp(key, "sfx_volume") == 0)
    {
        videoApplyVolumes(); /* heard immediately; only ever called in-game */
        return 1;
    }
    if (SDL_strcasecmp(key, "mp_player_windows") == 0)
    {
        portPlayerWindowsTick(); /* the windows come and go with the row, not the next frame */
        return 1;
    }
    if (videoPlayerOptIndex(key) >= 0)
    {   /* a menu row changed one: the live table follows at once */
        extern void portPlayerOptsApply(void); /* options.c */

        portPlayerOptsApply();
        return 1;
    }
    if (!s_VideoInitDone)
    {
        return 1; /* gfx_init picks the statics up */
    }
    /* init-time consequences, replayed live (mirrors the gfx_init block) */
    if (SDL_strcasecmp(key, "filter_2d") == 0)
    {
        gfx_filter_2d = s_CfgFilter2D != 0;
    }
    else if (SDL_strcasecmp(key, "low_res") == 0)
    {
        /* nothing live to do: videoStartFrame gates gfx_low_res per frame
         * from s_CfgLowRes (levels only, never the menus) */
    }
    else if (SDL_strcasecmp(key, "tri_hoist") == 0)
    {
        gfx_tri_hoist = s_CfgTriHoist ? 1u : 0u;
    }
#ifdef GE_XBOX
    else if (SDL_strcasecmp(key, "xbox_clip_xy") == 0)
    {
        gfx_xbox_clip_xy = s_CfgXboxClipXy ? 1u : 0u;
    }
    else if (SDL_strcasecmp(key, "xbox_clip_near") == 0)
    {
        gfx_xbox_clip_near = s_CfgXboxClipNear ? 1u : 0u;
    }
    else if (SDL_strcasecmp(key, "xbox_gpu_cull") == 0)
    {
        gfx_xbox_gpu_cull = (uint32_t)s_CfgXboxGpuCull;
    }
#endif
#ifdef GE_XBOX
    else if (SDL_strcasecmp(key, "xbox_mode") == 0)
    {
        gfx_xbox_wm_request_mode(s_CfgXboxMode); /* applied between frames by the window manager */
    }
#endif
    else if (SDL_strcasecmp(key, "room_cache") == 0)
    {
        portRoomCacheSetMode(s_CfgRoomCache); /* live: the render thread clears + switches at its next frame */
    }
    else if (SDL_strcasecmp(key, "n64_aa") == 0 || SDL_strcasecmp(key, "msaa") == 0)
    {
        videoApplyAa(); /* live: gfx_start_frame re-allocates the level framebuffer on the change (render thread: at its next frame start) */
        videoApplyMipmaps(); /* Classic Mode carries the mipmaps */
    }
    else if (videoClassicPartIndex(key) == CLASSIC_PART_N64AA)
    {
        videoApplyAa();
    }
    else if (videoClassicPartIndex(key) == CLASSIC_PART_MIPMAPS)
    {
        videoApplyMipmaps();
    }
    else if (SDL_strcasecmp(key, "filtering") == 0)
    {
        videoApplyFiltering();
    }
    else if (SDL_strcasecmp(key, "anisotropy") == 0)
    {
        extern void gfx_texture_cache_clear_c(void); /* gfx_pc.cpp: deferred to the render thread when it runs */

        gfx_anisotropy = (s_CfgAnisotropy >= 2) ? ((s_CfgAnisotropy > 16) ? 16u : (uint32_t) s_CfgAnisotropy) : 1u;
        gfx_texture_cache_clear_c(); /* the sampler is baked at upload */
    }
    else if (SDL_strcasecmp(key, "vsync") == 0)
    {
        gfx_set_vsync(videoSwapInterval());
    }
    else if (SDL_strcasecmp(key, "maxfps") == 0 || SDL_strcasecmp(key, "tickhz") == 0)
    {
        gfx_set_target_fps((portTickHz() != 60 || s_CfgMaxFps < 0) ? 0 : s_CfgMaxFps); /* -1 = hw pacing paces itself */
        if (s_CfgVsync == 3)
        {
            gfx_set_vsync(videoSwapInterval());   /* VRR follows the cap */
        }
    }
    else if (SDL_strcasecmp(key, "fullscreen") == 0)
    {
        /* Order matters: the flag decides which path set_fullscreen takes, so
         * pick it first. Flipping it while fullscreen makes gfx_sdl3 re-enter
         * and write WINDOWED over the request, so hold the request and put it
         * back. */
        const int want = s_CfgFullscreen;
        /* each mode keeps its own size. Read before the switch: in a
         * window or borderless the current display mode IS the desktop's. */
        const int wasExclusive = gfx_sdl.get_fullscreen_state() && gfx_sdl.get_fullscreen_flag_mode() != 0;
        int deskw = 0, deskh = 0;
        const int haveDesk = gfx_sdl.get_current_display_mode(&deskw, &deskh) && deskw > 0 && deskh > 0;

        gfx_sdl.set_fullscreen_exclusive(want == VIDEO_FS_EXCLUSIVE);
        s_CfgFullscreen = want;
        gfx_sdl.set_fullscreen(want != VIDEO_FS_WINDOWED);
        if (want == VIDEO_FS_EXCLUSIVE && !wasExclusive)
        {
            if (s_CfgExclW > 0 && s_CfgExclH > 0)
            {   /* exclusive's own pick (SDL would otherwise keep whatever mode
                 * it last had, or the desktop one from borderless) */
                gfx_sdl.set_closest_resolution(s_CfgExclW, s_CfgExclH, true);
                gfx_sdl.set_fullscreen(true);
            }
            else if (haveDesk)
            {   /* never picked: the desktop mode, remembered as its own */
                gfx_sdl.set_closest_resolution(deskw, deskh, true);
                gfx_sdl.set_fullscreen(true);
                videoExclusiveSizeSet(deskw, deskh);
            }
        }
        else if (want == VIDEO_FS_WINDOWED && wasExclusive && s_CfgWindowW > 0 && s_CfgWindowH > 0)
        {   /* back to the WINDOW's own size, not the mode exclusive was in */
            int32_t x = 0, y = 0;

            gfx_sdl.get_centered_positions(s_CfgWindowW, s_CfgWindowH, &x, &y);
            gfx_sdl.set_dimensions((uint32_t) s_CfgWindowW, (uint32_t) s_CfgWindowH, x, y);
        }
    }
    return 1;
}


static void videoWriteDefaultIni(void)
{
    FILE *f = portRootFopen("midas.ini", "w");

    if (f == NULL)
    {
        return; /* read-only install dir: code defaults still apply */
    }
    /* no [controls]: keyboard and mouse binds live in Data/Devices/kbm.gedevice */
    fprintf(f, "[input]\n");
    /* always_walk is retired (binds replace it):
     * no longer written; an older midas.ini's line is read and ignored */
    (void) portJoyPortAlwaysWalk;
    {
        extern s32 portJoyPortDetonateUseReload(void);
        fprintf(f, "detonate_use_reload=%d\n", portJoyPortDetonateUseReload());
    }
    {
        extern s32 portJoyPortMineSwitchOnTrigger(void);
        fprintf(f, "mine_switch_on_trigger=%d\n", portJoyPortMineSwitchOnTrigger());
    }
    {
        extern s32 portJoyPortShootNextPrev(void);
        fprintf(f, "shoot_next_prev=%d\n", portJoyPortShootNextPrev());
    }
    {
        extern s32 portJoyPortNoAimCrouch(void);
        fprintf(f, "no_aim_crouch=%d\n", portJoyPortNoAimCrouch());
    }
    {
        extern s32 portJoyPortCutsceneActions(void);
        fprintf(f, "cutscene_actions=%d\n", portJoyPortCutsceneActions());
    }
    fprintf(f, "background_input=0\n");
    fprintf(f, "mouse=1\n");
    {   /* the live value, so the file can never drift from input_pc.c's
         * default again (it wrote 1 here after the default went to 0) */
        s32 v = 0;
        portInputOptionGet("smart_mouse_lock", &v);
        fprintf(f, "smart_mouse_lock=%d\n", (int) v);
    }
    fprintf(f, "p1_hybrid=1\n");
    /* mouse_mode no longer written (retired, direct only) */
    fprintf(f, "mouse_sens_x=2.5\n");
    fprintf(f, "mouse_sens_y=2.5\n");
    fprintf(f, "mouse_sens_aim=1.0\n");
    /* right_stick_c and twin_stick are no longer written (retired);
     * an older file's lines are read and ignored */
    fprintf(f, "deadzone=3277\n");        /* 10%: the Move stick */
    fprintf(f, "deadzone_look=3277\n");   /* 10%: the Look stick */
    fprintf(f, "trigger_threshold=3276\n"); /* 10% of the pull */
    fprintf(f, "stick_scale=1.0\n");
    fprintf(f, "pads=4\n");
    fprintf(f, "rumble=1\n");
    fprintf(f, "rawinput=1\n");
    fprintf(f, "pad1=auto\n");
    fprintf(f, "pad2=auto\n");
    fprintf(f, "pad3=auto\n");
    fprintf(f, "pad4=auto\n");
    fprintf(f, "dinput=0\n");
    fprintf(f, "\n");
    fprintf(f, "[display]\n");
    videoIniWriteInts(f, "window_width", "window_height");
    if (s_CfgWindowX != VIDEO_POS_UNSET && s_CfgWindowY != VIDEO_POS_UNSET)
    {
        fprintf(f, "window_x=%d\n", s_CfgWindowX);
        fprintf(f, "window_y=%d\n", s_CfgWindowY);
    }
    if (s_CfgWindowDisplay >= 0)
    {
        fprintf(f, "window_display=%d\n", s_CfgWindowDisplay);
    }
    fprintf(f, "fullscreen=%s\n", (s_CfgFullscreen == VIDEO_FS_WINDOWED) ? "windowed"
                                 : (s_CfgFullscreen == VIDEO_FS_EXCLUSIVE) ? "exclusive" : "fullscreen");
    videoIniWriteInts(f, "widescreen", "scope_steady");
    {
        int i;
        for (i = 0; i < PLAYEROPT_COUNT; i++)
        {
            fprintf(f, "%s=%d\n", s_PlayerOptKeys[i], s_CfgPlayerOpt[i]);
        }
    }
    videoIniWriteInts(f, "msaa", "msaa");
    fprintf(f, "filtering=%s\n", s_CfgFiltering);
    videoIniWriteInts(f, "anisotropy", "hd_font");
    fprintf(f, "low_res=%d\n", s_CfgLowRes);
    fprintf(f, "n64_aa=%d\n", s_CfgN64Aa ? 1 : 0);
    fprintf(f, "room_cache=%d\n", s_CfgRoomCache);
    fprintf(f, "tri_hoist=%d\n", s_CfgTriHoist ? 1 : 0);
    videoIniWriteInts(f, "fix_shootthrough", "true_enemy_rockets");
    fprintf(f, "hfov_wide=%d\n", (int) videoHfovWide());
    videoIniWriteInts(f, "weapon_fov", "weapon_fov");
    fprintf(f, "crosshair_color=default\n");
    fprintf(f, "music_volume=%d\n", s_CfgMusicVolume);
    fprintf(f, "sfx_volume=%d\n", s_CfgSfxVolume);
    fprintf(f, "maxfps=%d\n", s_CfgMaxFps);
    fprintf(f, "vsync=%d\n", s_CfgVsync);
    if (s_CfgTickHz == -1)
    {
        fprintf(f, "tickhz=hw\n");
    }
    else
    {
        fprintf(f, "tickhz=%d\n", s_CfgTickHz); /* derived from maxfps, not a literal 60 */
        /* the file now HAS a tickhz line: record it the way the parser would,
         * or videoPersistDerivedTick skips every live maxfps change this session */
        s_CfgTickSeenInIni = 1;
        s_CfgTickAsWritten = s_CfgTickHz;
    }
    videoIniWriteInts(f, "render_thread", "render_thread");
    fprintf(f, "renderer=%s\n", s_CfgRenderer ? "gpu" : "gl");
    videoIniWriteInts(f, "hdr", "hdr");
    fprintf(f, "hdr_paper_white=%d\n", s_CfgHdrPaperWhite);
    videoIniWriteInts(f, "adzy", "pause_pillars");
    videoIniWriteInts(f, "hud_scale", "health_wide");
    fprintf(f, "shadow_alpha=%d\n", s_CfgShadowAlpha);
    videoIniWriteInts(f, "always_crosshair", "mp_sight_on_screen");
    fprintf(f, "mp_no_auto_aim=%d\n", s_CfgMpAutoAim == 0);
    videoIniWriteInts(f, "mp_show_names", "mp_player_windows");
    {
        int p;
        for (p = 1; p < 4; p++)
        {   /* players 2..4's windows, only once each has a saved geometry */
            const struct GfxPlayerWindowGeom *g = &s_CfgMpWin[p];
            if (g->valid)
            {
                fprintf(f, "mp_window%d_x=%d\n", p + 1, (int) g->x);
                fprintf(f, "mp_window%d_y=%d\n", p + 1, (int) g->y);
                fprintf(f, "mp_window%d_w=%d\n", p + 1, (int) g->w);
                fprintf(f, "mp_window%d_h=%d\n", p + 1, (int) g->h);
                fprintf(f, "mp_window%d_display=%d\n", p + 1, (int) g->display);
                fprintf(f, "mp_window%d_fullscreen=%d\n", p + 1, (int) g->fullscreen);
            }
        }
    }
    videoIniWriteInts(f, "mp_always_crosshair", "gpu_sync");
    fprintf(f, "outro_hold=%d\n", s_CfgOutroHold);
    videoIniWriteInts(f, "mp_unlimited_explosions", "mp_friendly_fire");
    fprintf(f, "head_roll=%d\n", s_CfgNoHeadRoll == 0);
    videoIniWriteInts(f, "p1_ends_match", "p1_ends_match");
    /* [audio] latency knobs (audio_pc.c), at their defaults; tools/midas_ini_help.txt */
    fprintf(f, "[audio]\n");
    fprintf(f, "frame=field\n");
    fprintf(f, "period=256\n");
    fprintf(f, "slack=1\n");
    fprintf(f, "rate=0\n");
    fclose(f);
    printf("ge: wrote default midas.ini\n");
}


/**
 * Exit hook: write the last windowed geometry + monitor back into midas.ini
 * IN PLACE (only the five [display] keys change; everything else - the
 * user's bindings, comments, the launcher's layout - is preserved byte for
 * byte). Missing keys are inserted at the end of [display]. Skipped under
 * GE_WINDOW (capture/harness runs must never clobber the user's ini) and
 * GE_NOINISAVE=1. Registered with atexit() after gfx_init, so every normal
 * quit path (close box, quit key, SDL_EVENT_QUIT) saves; crashes and the stall
 * watchdog's _exit do not.
 */
/**
 * In-place midas.ini rewrite of integer keys in one section: only the listed
 * keys change, every other line (bindings, the launcher's layout) is
 * preserved byte for byte except ';' note lines, which are dropped (midas.ini
 * holds settings only; older builds wrote notes); keys the section lacks are inserted at its
 * end. Returns 1 when the file was written. `create` = append the section
 * when the ini has none (the parser ignores headers, so that is harmless);
 * without it a missing section leaves the file alone (the window saver's
 * choice for hand-edited inis). Refuses (0) rather than truncating a file
 * longer than the line cap, or a key=value line longer than the 256-byte
 * read buffer. Shared by the exit-time window saver and the
 * in-game Port Options page (portIniWriteInts, port_options.c).
 */
#define VIDEO_INI_MAX_LINES 2000
/* Per-section write cap. Port Options' [display] table passed the old 64 and
 * every [display] save was refused, so keep this well above the table. */
#define VIDEO_INI_MAX_KEYS  256
static int s_IniSeen; /* midas.ini existed (read or written) this session */
static int s_IniFresh; /* there was no midas.ini at boot */

/** input_pc.c: 1 when this run started with no midas.ini (a fresh install). */
s32 portVideoIniFresh(void)
{
    return s_IniFresh;
}

static int videoIniWriteKeys(const char *section, const char *const *keys, const char *const *vals, int n, int create)
{
    int seen[VIDEO_INI_MAX_KEYS];
    char **lines;
    int nlines = 0;
    int i;
    int insection = 0;
    int hadsection = 0;
    int seclen;
    int overflow = 0;
    int written = 0;
    char line[256];
    FILE *f;

    if (n <= 0)
    {
        return 0;
    }
    if (n > VIDEO_INI_MAX_KEYS)
    {
        portConLogf("ge: midas.ini: %d %s keys is over the %d-key cap, not saving them\n", n, section,
                    VIDEO_INI_MAX_KEYS);
        return 0;
    }
    for (i = 0; i < n; i++)
    {
        /* every line written must read back whole through the same 256-byte
         * fgets (here and videoLoadConfig): refuse, never truncate - a cut
         * line loses its '\n' and swallows the next line of the file */
        if (SDL_strlen(keys[i]) + SDL_strlen(vals[i]) + 2 >= sizeof(line))
        {
            portConLogf("ge: midas.ini: %s is too long to save (%d chars, a line holds %d), not rewriting it\n",
                        keys[i], (int) (SDL_strlen(keys[i]) + 1 + SDL_strlen(vals[i])), (int) sizeof(line) - 2);
            return 0;
        }
    }
    for (i = 0; i < n; i++)
    {
        seen[i] = 0;
    }
    seclen = (int) SDL_strlen(section);
    lines = (char **) SDL_calloc(VIDEO_INI_MAX_LINES + VIDEO_INI_MAX_KEYS + 4, sizeof(char *));
    if (lines == NULL)
    {
        return 0;
    }

    f = portRootFopen("midas.ini", "r");
    if (f == NULL)
    {
        /* only a file that never existed may be created from scratch -
         * once this session has read one, a failed read (a sharing
         * violation, out of handles) would have replaced the whole midas.ini
         * with this one section */
        if (!create || s_IniSeen)
        {
            if (create)
            {
                portConLogf("ge: midas.ini: could not read it, not rewriting it\n");
            }
            SDL_free(lines);
            return 0;
        }
    }
    else
    {
        while (fgets(line, sizeof(line), f) != NULL)
        {
            char *s = line;
            char *out = NULL;
            int drop = 0;
            if (nlines >= VIDEO_INI_MAX_LINES)
            {
                overflow = 1;
                break;
            }
            while (*s == ' ' || *s == '\t') s++;
            if (s[0] == ';')
            {
                continue; /* drop the notes older builds wrote: midas.ini is settings only */
            }
            if (s[0] == '[')
            {
                if (insection)
                {
                    /* leaving the section: add any key it did not have */
                    for (i = 0; i < n; i++)
                    {
                        if (!seen[i])
                        {
                            char add[sizeof(line)];
                            snprintf(add, sizeof(add), "%s=%s\n", keys[i], vals[i]);
                            lines[nlines++] = SDL_strdup(add);
                            seen[i] = 1;
                        }
                    }
                }
                insection = (SDL_strncasecmp(s, section, seclen) == 0);
                hadsection |= insection;
            }
            else if (insection && s[0] != ';' && s[0] != '#')
            {
                char *eq = SDL_strchr(s, '=');
                if (eq != NULL)
                {
                    char key[64];
                    int klen = (int)(eq - s);
                    if (klen > 0 && klen < (int)sizeof(key))
                    {
                        char *e;
                        SDL_memcpy(key, s, klen);
                        key[klen] = '\0';
                        e = key + klen;
                        while (e > key && (e[-1] == ' ' || e[-1] == '\t')) *--e = '\0';
                        for (i = 0; i < n && !drop; i++)
                        {
                            if (SDL_strcasecmp(key, keys[i]) == 0)
                            {
                                char rep[sizeof(line)];
                                snprintf(rep, sizeof(rep), "%s=%s\n", keys[i], vals[i]);
                                out = SDL_strdup(rep);
                                seen[i] = 1;
                                break;
                            }
                            /* hw_mipmaps is mipmaps' old name and the loader
                             * takes both (last line wins), so writing mipmaps
                             * drops the old line to avoid a stale one undoing
                             * it. */
                            if (SDL_strcasecmp(key, "hw_mipmaps") == 0 && SDL_strcasecmp(keys[i], "mipmaps") == 0)
                            {
                                drop = 1;
                                break;
                            }
                        }
                    }
                }
            }
            if (drop)
            {
                continue;
            }
            lines[nlines++] = out != NULL ? out : SDL_strdup(line);
        }
        fclose(f);
    }
    if (overflow)
    {
        portConLogf("ge: midas.ini: more than %d lines, not rewriting it\n", VIDEO_INI_MAX_LINES);
    }
    else
    {
        if (!hadsection && create)
        {
            /* no such section: start one at the end */
            if (nlines > 0 && lines[nlines - 1][0] != '\0' &&
                lines[nlines - 1][SDL_strlen(lines[nlines - 1]) - 1] != '\n')
            {
                lines[nlines++] = SDL_strdup("\n");
            }
            lines[nlines++] = SDL_strdup("\n");
            snprintf(line, sizeof(line), "%s\n", section);
            lines[nlines++] = SDL_strdup(line);
            insection = 1;
            hadsection = 1;
        }
        if (insection)
        {
            /* the section was the last one: append what it did not have */
            if (nlines > 0 && lines[nlines - 1][0] != '\0' &&
                lines[nlines - 1][SDL_strlen(lines[nlines - 1]) - 1] != '\n')
            {
                lines[nlines++] = SDL_strdup("\n");
            }
            for (i = 0; i < n; i++)
            {
                if (!seen[i])
                {
                    char add[sizeof(line)];
                    snprintf(add, sizeof(add), "%s=%s\n", keys[i], vals[i]);
                    lines[nlines++] = SDL_strdup(add);
                    seen[i] = 1;
                }
            }
        }
        if (hadsection)
        {
            f = portRootFopen("midas.ini", "w");
            if (f != NULL)
            {
                int ok = 1;

                for (i = 0; i < nlines; i++)
                {
                    if (fputs(lines[i], f) < 0)
                    {
                        ok = 0;
                    }
                }
                if (ferror(f))
                {
                    ok = 0;
                }
                if (fclose(f) != 0)
                {
                    ok = 0;
                }
                /* a failed write (full disk) is not "saved" */
                written = ok;
                s_IniSeen = 1;
                if (!ok)
                {
                    portConLogf("ge: midas.ini: WRITE FAILED - the file may be incomplete\n");
                }
            }
        }
        /* no section and !create (hand-edited ini): leave the file alone */
    }
    for (i = 0; i < nlines; i++)
    {
        SDL_free(lines[i]);
    }
    SDL_free(lines);
    return written;
}

/**
 * Port Options page (port_options.c): persist integer keys of one section
 * in place, right when the player changes them. Same harness guard as the
 * window saver: GE_WINDOW / GE_NOINISAVE runs never touch the user's ini
 * (returns 0). Weak no-op in port_weak_defaults.c for builds without video.
 */
s32 portIniWriteStrs(const char *section, const char *const *keys, const char *const *vals, s32 n)
{
    if (!videoIniSaveAllowed())
    {
        return 0;
    }
    if (videoIniWriteKeys(section, keys, vals, (int) n, 1))
    {
        printf("ge: midas.ini: saved %d %s option(s)\n", (int) n, section);
        return 1;
    }
    return 0;
}


/** Removes a whole section (header to the next header) from midas.ini. */
static void videoIniDropSection(const char *section)
{
    char line[256];
    char **lines;
    int nlines = 0;
    int insection = 0;
    int i;
    FILE *f;

    if (!videoIniSaveAllowed())
    {
        return;
    }
    lines = (char **) SDL_calloc(VIDEO_INI_MAX_LINES, sizeof(char *));
    if (lines == NULL || (f = portRootFopen("midas.ini", "r")) == NULL)
    {
        SDL_free(lines);
        return;
    }
    while (fgets(line, sizeof(line), f) != NULL)
    {
        const char *s = line;

        while (*s == ' ' || *s == '\t') s++;
        if (s[0] == '[')
        {
            insection = (SDL_strncasecmp(s, section, SDL_strlen(section)) == 0);
        }
        if (insection)
        {
            continue;
        }
        if (nlines >= VIDEO_INI_MAX_LINES)
        {   /* never truncate the file: leave it as it is */
            fclose(f);
            for (i = 0; i < nlines; i++) SDL_free(lines[i]);
            SDL_free(lines);
            return;
        }
        lines[nlines++] = SDL_strdup(line);
    }
    fclose(f);
    while (nlines > 0 && (lines[0][0] == '\n' || lines[0][0] == '\r'))
    {   /* the blank line that separated the dropped section */
        SDL_free(lines[0]);
        SDL_memmove(lines, lines + 1, (size_t) --nlines * sizeof(char *));
    }
    f = portRootFopen("midas.ini", "w");
    if (f != NULL)
    {
        for (i = 0; i < nlines; i++)
        {
            fputs(lines[i], f);
        }
        fclose(f);
    }
    for (i = 0; i < nlines; i++) SDL_free(lines[i]);
    SDL_free(lines);
}

static void videoSaveWindowIni(void)
{
    extern int gfx_sdl_get_saved_geometry(int *x, int *y, int *w, int *h, int *display);
    static const char *const keys[] = { "window_width", "window_height", "window_x", "window_y", "window_display" };
    int vals[5];
    char strs[5][16];
    const char *vptr[5];
    int x, y, w, h, d, i;
    int changed;

    if (!gfx_sdl_get_saved_geometry(&x, &y, &w, &h, &d) || w <= 0 || h <= 0)
    {
        return;
    }
    if (s_CfgExclusiveResPicked && s_CfgFullscreen == VIDEO_FS_EXCLUSIVE)
    {
        /* gfx_sdl3 remembers only WINDOWED geometry; in exclusive the size
         * is the mode the player picked (already in the ini). Position and
         * monitor still save. */
        w = s_CfgWindowW;
        h = s_CfgWindowH;
    }
    changed = (w != s_CfgWindowW) || (h != s_CfgWindowH) || (x != s_CfgWindowX) ||
              (y != s_CfgWindowY) || (d != s_CfgWindowDisplay);
    if (!changed)
    {
        return;
    }
    vals[0] = w; vals[1] = h; vals[2] = x; vals[3] = y; vals[4] = d;
    for (i = 0; i < 5; i++)
    {
        snprintf(strs[i], sizeof(strs[i]), "%d", vals[i]);
        vptr[i] = strs[i];
    }
    if (videoIniWriteKeys("[display]", keys, vptr, 5, 0))
    {
        printf("ge: midas.ini: saved window %dx%d at (%d,%d) display %d\n", w, h, x, y, d);
    }
}

/* ==== Player windows ([display] mp_player_windows) ========================
 *
 * Players 2..N each get a window of their own (port/fast3d gfx_player_*;
 * docs/port/mp-player-options.md). The game side: the option and the player
 * count decide how many windows exist, each window's geometry is saved like
 * window_x/y, and every split-screen frame hands the renderer the native
 * rect of each player's view so it can blit that rect to that window. */

/* atexit (beside videoSaveWindowIni): each secondary window's last windowed
 * geometry back into the ini, only when it moved. */
static void videoSaveMpWindowIni(void)
{
    static const char *const names[] = { "x", "y", "w", "h", "display", "fullscreen" };
    char keys[6][24];
    char strs[6][16];
    const char *kptr[6];
    const char *vptr[6];
    int p, i;

    for (p = 1; p < 4; p++)
    {
        struct GfxPlayerWindowGeom g;
        struct GfxPlayerWindowGeom *c = &s_CfgMpWin[p];
        int vals[6];

        if (!gfx_player_window_get_geometry(p, &g) || !g.valid || g.w <= 0 || g.h <= 0)
        {
            continue;
        }
        if (c->valid && g.x == c->x && g.y == c->y && g.w == c->w && g.h == c->h
            && g.display == c->display && (g.fullscreen != 0) == (c->fullscreen != 0))
        {
            continue;
        }
        vals[0] = g.x; vals[1] = g.y; vals[2] = g.w; vals[3] = g.h; vals[4] = g.display; vals[5] = g.fullscreen != 0;
        for (i = 0; i < 6; i++)
        {
            snprintf(keys[i], sizeof(keys[i]), "mp_window%d_%s", p + 1, names[i]);
            snprintf(strs[i], sizeof(strs[i]), "%d", vals[i]);
            kptr[i] = keys[i];
            vptr[i] = strs[i];
        }
        if (videoIniWriteKeys("[display]", kptr, vptr, 6, 0))
        {
            *c = g;
            printf("ge: midas.ini: saved player %d window %dx%d at (%d,%d) display %d%s\n", p + 1,
                   (int) g.w, (int) g.h, (int) g.x, (int) g.y, (int) g.display, g.fullscreen ? " fullscreen" : "");
        }
    }
}

/* how many windows the option asks for right now: the match's player count
 * in play, the MP setup's configured count before one (so the windows can be
 * placed first), none with the option off or a single player */
static int videoPlayerWindowsWanted(void)
{
    extern s32 getPlayerCount(void);
    extern s32 get_selected_num_players(void);   /* front.c: 1 outside multiplayer */
    int n;

    if (!s_CfgMpPlayerWindows || !s_VideoInitDone)
    {
        return 0;
    }
    if (!gfx_framebuffers_enabled)
    {   /* the renderer splits the frame from a framebuffer (gfx_pc.cpp
         * s_PwFrame): without one the windows would never be drawn into */
        static int logged;
        if (!logged)
        {
            logged = 1;
            portConLogf("ge: video: player windows need framebuffer support; off\n");
        }
        return 0;
    }
    n = getPlayerCount();
    if (n < 2)
    {
        n = get_selected_num_players();
    }
    if (n < 2)
    {
        return 0;
    }
    return (n > 4) ? 4 : n;
}

/** sim thread, once per submitted frame: (re)apply the option when it, the
 *  player count or boot changes what is wanted. Also from the option row. */
void portPlayerWindowsTick(void)
{
    int want = videoPlayerWindowsWanted();

    if (want == s_MpWinApplied)
    {
        return;
    }
    if (want >= 2 && !s_MpWinSaveArmed && videoIniSaveAllowed())
    {
        s_MpWinSaveArmed = 1;
        atexit(videoSaveMpWindowIni);   /* same rule as the main window's saver */
    }
    portConLogf("ge: video: player windows: %d (option %d)\n", want, s_CfgMpPlayerWindows);
    gfx_player_windows_set(want, s_CfgMpWin);
    s_MpWinApplied = want;
}

/** fr.c / bondview2.c: the secondary windows exist, so a split-screen frame
 *  presents each view in its own window (no dividers, per-window aspect). */
s32 portPlayerWindowsActive(void)
{
    extern s32 getPlayerCount(void);
    s32 n = getPlayerCount();
    s32 have = gfx_player_windows_active();   /* the windows exist, not just asked for */

    if (s_MpWinApplied < 2 || have < 2)
    {
        return 0;
    }
    if (n > 4)
    {
        n = 4;
    }
    /* in a match, only when every player has a window; else the classic
     * split screen stays and the windows clone it */
    return n < 2 || have >= n;
}

/* each player's view rect for the frame being built (lv.c, native 320x240
 * coords as viSetViewPosition takes them), stamped so a frame nobody drew
 * split views for (menus, loading) clones the main window instead */
static int32_t s_MpViewRects[4][4];
static u32 s_MpViewRectFrame[4];

void portPlayerViewRectSet(s32 player, s32 x, s32 y, s32 w, s32 h)
{
    if (player < 0 || player >= 4)
    {
        return;
    }
    s_MpViewRects[player][0] = x;
    s_MpViewRects[player][1] = y;
    s_MpViewRects[player][2] = w;
    s_MpViewRects[player][3] = h;
    s_MpViewRectFrame[player] = s_FrameNum;
}

/* sim thread, right before each frame is submitted (both the sync path and
 * the render-thread enqueue): the windows, then this frame's rects */
void videoPlayerWindowsFrame(void)
{
    extern s32 getPlayerCount(void);
    int n, p;

    portPlayerWindowsTick();
    if (s_MpWinApplied < 2)
    {
        return;
    }
    n = getPlayerCount();
    if (n > s_MpWinApplied || !portPlayerWindowsActive())
    {
        n = 0;   /* a player without a window: the frame stays the split screen, cloned */
    }
    for (p = 0; p < n; p++)
    {
        if ((s_FrameNum - s_MpViewRectFrame[p]) > 2 || s_MpViewRects[p][2] <= 0)
        {
            n = 0;   /* a view went undrawn (menu, pause, loading): clone the whole frame */
            break;
        }
    }
    gfx_player_view_rects_set((n >= 2) ? n : 0, (n >= 2) ? s_MpViewRects : NULL);
}

/**
 * bondview2.c: with the windows on, the projection aspect of player `player`'s
 * view (0 = the main window) is its own window's, since the view fills that
 * window. Returned as a factor on `base` (the view's native aspect, so the
 * caller's wide factor); 0 when the windows are off or the player has none.
 */
f32 portPlayerWindowWideFactor(s32 player, f32 base)
{
    uint32_t w = 0, h = 0;
    f32 f;

    if (!portPlayerWindowsActive() || base <= 0.0f || player < 0 || player >= 4)
    {
        return 0.0f;
    }
    gfx_player_window_dims(player, &w, &h);
    if (w == 0 || h == 0)
    {
        return 0.0f;
    }
    if (portPillarboxFrame())
    {   /* the renderer presents each window's view in a centred 4:3 band
         * (gfx_pc.cpp s_PwWinW), so the aspect is that band's, not the window's */
        uint32_t w43 = ((h * 4u + 1u) / 3u) & ~1u;   /* lround(h*4/3), as gfx_pc.cpp */
        if (w43 >= 4 && w43 + 2 <= w)
        {
            w = w43;
        }
    }
    f = ((f32) w / (f32) h) / base;
    if (f < 0.25f)
    {
        f = 0.25f;
    }
    if (f > 6.0f)
    {
        f = 6.0f;   /* portWideFactor's sanity cap */
    }
    return f;
}


static void videoLoadConfig(void)
{
    FILE *f;
    char line[256];
    char defbuf[64];
    int i;
    int moveUpgraded = 0; /* the binds carry VIDEO_MOVE_UPGRADE_KEY */
    int iniHadBinds = 0;  /* midas.ini still has bind lines (an older file) */
    int recBinds;         /* the keyboard's record had a [binds] section */

    videoBindCountCheck();
    SDL_memset(sPortBindSeen, 0, sizeof(sPortBindSeen));

    /* code defaults first: a missing/partial/broken ini leaves these live */
    for (i = 0; i < BIND_COUNT; i++)
    {
        SDL_strlcpy(defbuf, sBindInfo[i].defkeys, sizeof(defbuf));
        iniParseKeys(i, defbuf);
    }
    for (i = 0; i < portJoyPortBindCount() && i < PORT_BIND_MAX; i++)
    {
        SDL_strlcpy(defbuf, portJoyPortBindDefault(i), sizeof(defbuf));
        videoParseBindValue(defbuf, sPortBindings[i], portJoyPortBindName(i));
    }

    f = portRootFopen("midas.ini", "r");
    if (f == NULL)
    {
        s_IniFresh = 1;   /* a fresh install (input_pc.c starts player 1's device records) */
        /* ...whose six player options are the code defaults (look Upright), not
         * whatever the first save folder loaded says (Rare's default is Reverse) */
        s_CfgPlayerOptsMask = PLAYEROPT_ALL;
        /* ...and whose volumes are the code defaults (70%), not the first save
         * folder's */
        s_CfgVolumesSet = 1;
        /* Deleting midas.ini resets settings, not binds: those are in the
         * keyboard's record. */
        if (videoKbmBindsLoad(&moveUpgraded) && videoPortBindNewDefaults())
        {
            videoKbmBindsSave();
        }
        /* No midas.ini yet: the defaults must still agree with each other (maxfps
         * vs tickhz) before being written, since the normal path couples only
         * after reading a file. */
        videoCoupleTickToMaxFps();
        videoWriteDefaultIni();
        if (romdataPendingIniRom() != NULL)
        {
            /* the no-ROM dialog's pick, held back so the fresh-install
             * detection above stays true; merged into the ini just written */
            const char *keys[1] = { "rom" };
            const char *vals[1] = { romdataPendingIniRom() };
            if (portIniWriteStrs("[data]", keys, vals, 1))
            {
                portConLogf("ge: romdata: remembered as midas.ini [data] rom=%s\n", vals[0]);
            }
            else
            {
                portConLogf("ge: romdata: midas.ini not written (GE_WINDOW/GE_NOINISAVE or read-only) - the pick is for this run only\n");
            }
        }
        s_CfgTickLoadDone = 1;
        return;
    }
    s_IniSeen = 1;
    while (fgets(line, sizeof(line), f) != NULL)
    {
        char *eq;
        char *key;
        char *s = iniTrim(line);
        if (s[0] == '\0' || s[0] == ';' || s[0] == '#' || s[0] == '[')
        {
            continue; /* single [controls] section so far - headers skipped */
        }
        eq = SDL_strchr(s, '=');
        if (eq == NULL)
        {
            continue;
        }
        *eq = '\0';
        key = iniTrim(s);
        if (videoApplyBindLine(key, eq + 1, &moveUpgraded))
        {   /* an older midas.ini's [controls]: moved to the keyboard's record below */
            iniHadBinds = 1;
        }
        else
        {
            extern s32 portInputSetOption(const char *key, const char *value);
            char *val = iniTrim(eq + 1);


            if (!videoSetDisplayOption(key, val) && !portInputSetOption(key, val) && !portJoyPortSetOption(key, val)
                && !portAudioSetOption(key, val)
                && !romdataIsIniKey(key) /* [data] rom=/mods=: romdata.c reads them itself, section-aware */
                )
            {
                portConLogf("ge: midas.ini: unknown control \"%s\"\n", key);
            }
        }
    }
    fclose(f);

    /* The keyboard's record wins over any old [controls] lines; a record
     * without binds takes them over, once, and midas.ini drops the section. */
    recBinds = videoKbmBindsLoad(&moveUpgraded);
    if ((recBinds || iniHadBinds) && videoPortBindNewDefaults() && recBinds)
    {
        videoKbmBindsSave(); /* settled once; the move below saves an old [controls] */
    }
    if (!recBinds && iniHadBinds)
    {
        if (videoKbmBindsSave())
        {
            portConLogf("ge: midas.ini: keyboard and mouse binds moved to Data/Devices/kbm.gedevice\n");
        }
        else
        {
            iniHadBinds = 0; /* not saved: keep them in midas.ini, try again next boot */
        }
    }
    if (iniHadBinds)
    {
        videoIniDropSection("[controls]");
    }

    { /* One-time upgrade for an older midas.ini whose four analog_* binds
       * are empty, which would leave the player unable to move: restore the
       * defaults. A marker key makes it run once, since a player may empty
       * them on purpose; skipped on the console. */
        int allempty = 1;
        int b;

        for (b = BIND_ANALOG_UP; b <= BIND_ANALOG_RIGHT; b++)
        {
            if (sBindings[b][0] != SDL_SCANCODE_UNKNOWN)
            {
                allempty = 0;
            }
        }
#ifdef GE_XBOX
        allempty = 0;
        moveUpgraded = 1;
#endif
        if (allempty && !moveUpgraded)
        {
            char defbuf2[64];

            for (b = BIND_ANALOG_UP; b <= BIND_ANALOG_RIGHT; b++)
            {
                const int c = BIND_C_UP + (b - BIND_ANALOG_UP); /* same order (enum above) */

                if (sBindings[c][0] != SDL_SCANCODE_UNKNOWN)
                {
                    SDL_memcpy(sBindings[b], sBindings[c], sizeof(sBindings[b]));
                    videoBindToText(sBindings[b], defbuf2, (int) sizeof(defbuf2));
                }
                else
                {
                    SDL_strlcpy(defbuf2, sBindInfo[b].defkeys, sizeof(defbuf2));
                    iniParseKeys(b, defbuf2);
                    SDL_strlcpy(defbuf2, sBindInfo[b].defkeys, sizeof(defbuf2));
                }
                portVideoIniSetKey(sBindInfo[b].name, defbuf2);
            }
            portConLogf("ge: midas.ini: movement had no Move-stick binding - gave it the C-button movement keys "
                    "(analog_up/down/left/right); the C buttons no longer move you\n");
        }
        if (!moveUpgraded)
        {
            videoKbmBindsSave(); /* the record always carries the marker */
        }
    }

    /* AFTER the whole file, not per key: an existing midas.ini carries BOTH
     * maxfps and tickhz, and coupling as maxfps is parsed would let a later
     * `tickhz=` line put them back out of step. Order-independent here. */
    videoCoupleTickToMaxFps();
    videoPersistDerivedTick();
    s_CfgTickLoadDone = 1;
}

/* ---- Window / fullscreen resolution list ----
 *
 * The list is the display's own modes (SDL, via gfx_sdl.get_display_mode),
 * de-duplicated by width x height and sorted smallest first (SDL enumerates
 * largest first, which made right-presses shrink the picture). It is sorted
 * here once so every caller indexes the same order. The live window size is
 * added if it is not a display mode, so the row can show the truth.
 *
 * What "resolution" means depends on the display mode:
 *   windowed    the window's size; applying resizes the window.
 *   exclusive   a real display mode; applying sets it and re-asserts fullscreen.
 *   fullscreen the borderless window takes the display's bounds by definition,
 *   so the row reports the size and refuses. */
#define VIDEO_RES_MAX 48

static struct { s16 w, h; } s_ResList[VIDEO_RES_MAX];
static s32 s_ResCount = -1;
/* What the list was built from. The window size and display can change after
 * the first build (drag, maximise, another monitor), so the list is rebuilt
 * whenever either differs from the last build. */
static s32 s_ResKeyOk = 0;
static s32 s_ResKeyModes, s_ResKeyDispW, s_ResKeyDispH; /* the display: mode count + current mode */
static uint32_t s_ResKeyW, s_ResKeyH;                    /* the live drawable size */

static void videoResBuild(void)
{
    s32 n, i;
    uint32_t cw = 0, ch = 0;
    int32_t cx = 0, cy = 0;
    int dw = 0, dh = 0;

    if (!s_VideoInitDone)
    {
        s_ResCount = 0; /* no window yet: an empty list, and ask again later */
        s_ResKeyOk = 0;
        return;
    }

    n = gfx_sdl.get_num_display_modes();
    gfx_sdl.get_dimensions(&cw, &ch, &cx, &cy);
    videoDrawableToWindowUnits(&cw, &ch); /* display modes and SDL_SetWindowSize are window units */
    if (!gfx_sdl.get_current_display_mode(&dw, &dh))
    {
        dw = 0;
        dh = 0;
    }
    if (s_ResKeyOk && n == s_ResKeyModes && dw == s_ResKeyDispW && dh == s_ResKeyDispH
        && cw == s_ResKeyW && ch == s_ResKeyH)
    {
        return; /* built from exactly these inputs: still the truth */
    }
    s_ResKeyOk = 1;
    s_ResKeyModes = n;
    s_ResKeyDispW = dw;
    s_ResKeyDispH = dh;
    s_ResKeyW = cw;
    s_ResKeyH = ch;
    s_ResCount = 0;

    /* VIDEO_RES_MAX - 1: one slot is always left for the live size below */
    for (i = 0; i < n && s_ResCount < VIDEO_RES_MAX - 1; i++)
    {
        int w = 0, h = 0;
        s32 k;
        s32 dup = 0;

        if (!gfx_sdl.get_display_mode(i, &w, &h) || w <= 0 || h <= 0)
        {
            continue;
        }
        for (k = 0; k < s_ResCount; k++)
        {
            if (s_ResList[k].w == (s16) w && s_ResList[k].h == (s16) h)
            {
                dup = 1; /* the same size at another refresh rate */
                break;
            }
        }
        if (!dup)
        {
            s_ResList[s_ResCount].w = (s16) w;
            s_ResList[s_ResCount].h = (s16) h;
            s_ResCount++;
        }
    }

    { /* the size the window is at right now, if the display never offers it
       * (a dragged window corner, or a hand-edited midas.ini). cw/ch are the size
       * the key above was taken at, so the entry and the key always agree. */
        s32 k;
        s32 have = 0;
        /* not in borderless: that window is the display's size plus the extra
         * pixel row (gfx_sdl3 borderless_extra_height), never a size to offer */
        if (cw > 0 && ch > 0 && s_ResCount < VIDEO_RES_MAX && s_CfgFullscreen != VIDEO_FS_BORDERLESS)
        {
            for (k = 0; k < s_ResCount; k++)
            {
                if (s_ResList[k].w == (s16) cw && s_ResList[k].h == (s16) ch)
                {
                    have = 1;
                    break;
                }
            }
            if (!have)
            {
                s_ResList[s_ResCount].w = (s16) cw;
                s_ResList[s_ResCount].h = (s16) ch;
                s_ResCount++;
            }
        }
    }

    { /* smallest first, by pixel count then width, so stepping the row right
       * always means a bigger picture. Insertion sort: the list is at most
       * VIDEO_RES_MAX entries and this runs only when the list is rebuilt. */
        s32 i, j;

        for (i = 1; i < s_ResCount; i++)
        {
            const s16 w = s_ResList[i].w;
            const s16 h = s_ResList[i].h;
            const s32 area = (s32) w * (s32) h;

            for (j = i - 1; j >= 0; j--)
            {
                const s32 jarea = (s32) s_ResList[j].w * (s32) s_ResList[j].h;

                if (jarea < area || (jarea == area && s_ResList[j].w <= w))
                {
                    break;
                }
                s_ResList[j + 1] = s_ResList[j];
            }
            s_ResList[j + 1].w = w;
            s_ResList[j + 1].h = h;
        }
    }

    if (SDL_getenv("GE_RESDBG") != NULL)
    { /* the gate on the sort: the row steps this list in order, so it has to
       * read smallest first or right means smaller (see the header above) */
        s32 i;
        for (i = 0; i < s_ResCount; i++)
        {
            portConLogf("ge: video: resolution %2d: %dx%d\n", (int) i, (int) s_ResList[i].w, (int) s_ResList[i].h);
        }
    }
}

s32 portVideoResCount(void)
{
    videoResBuild();
    return s_ResCount;
}

s32 portVideoResGet(s32 i, s32 *w, s32 *h)
{
    videoResBuild();
    if (i < 0 || i >= s_ResCount)
    {
        return 0;
    }
    if (w != NULL) *w = s_ResList[i].w;
    if (h != NULL) *h = s_ResList[i].h;
    return 1;
}

/** The list entry the window is showing, or -1. */
s32 portVideoResCurrent(void)
{
    uint32_t cw = 0, ch = 0;
    int32_t cx = 0, cy = 0;
    s32 i;

    videoResBuild();
    if (!s_VideoInitDone)
    {
        return -1;
    }
    gfx_sdl.get_dimensions(&cw, &ch, &cx, &cy);
    videoDrawableToWindowUnits(&cw, &ch); /* display modes and SDL_SetWindowSize are window units */
    for (i = 0; i < s_ResCount; i++)
    {
        if (s_ResList[i].w == (s16) cw && s_ResList[i].h == (s16) ch)
        {
            return i;
        }
    }
    return -1;
}

/**
 * 1 = the display owns the resolution and the row must not offer a choice.
 * That is the port's borderless "fullscreen": the window IS the display's
 * bounds, so a picker there would either lie or fight set_borderless_fullscreen.
 */
s32 portVideoResLocked(void)
{
    return s_CfgFullscreen == VIDEO_FS_BORDERLESS;
}

/**
 * Apply list entry `i`. Deliberately separate from stepping the row: the menu
 * only calls this when the player presses A, so scrolling past a resolution
 * the monitor cannot show never strands them in it.
 */
s32 portVideoResApply(s32 i)
{
    s32 w = 0, h = 0;

    if (!s_VideoInitDone || portVideoResLocked() || !portVideoResGet(i, &w, &h))
    {
        return 0;
    }
    if (s_CfgFullscreen != VIDEO_FS_EXCLUSIVE && i == portVideoResCurrent())
    {
        /* Windowed and already this size: nothing to apply, because a re-apply
         * re-centres the window and loses where the player dragged it (which
         * videoSaveWindowIni writes at exit). Exclusive still re-applies, since
         * its Accept writes window_width/height and s_CfgExclusiveResPicked. */
        portConLogf("ge: video: resolution %dx%d unchanged\n", w, h);
        return 1;
    }
    if (s_CfgFullscreen == VIDEO_FS_EXCLUSIVE)
    {
        /* a real mode switch: pick the closest the display advertises, then
         * re-assert fullscreen so SDL takes the new mode */
        gfx_sdl.set_closest_resolution(w, h, true);
        gfx_sdl.set_fullscreen_exclusive(true);
        gfx_sdl.set_fullscreen(true);
    }
    else
    {
        int32_t x = 0, y = 0;
        if (gfx_sdl.get_maximized_state())
        {   /* a maximized window resized in place stays "maximized",
             * so its geometry was never recorded and the exit saver wrote
             * the pre-maximize size back - restore it first */
            gfx_sdl.set_maximize(false);
        }
        gfx_sdl.get_centered_positions(w, h, &x, &y);
        gfx_sdl.set_dimensions((uint32_t) w, (uint32_t) h, x, y);
    }
    if (s_CfgFullscreen == VIDEO_FS_EXCLUSIVE)
    {
        /* exclusive: its OWN size, the mode the next boot and the
         * next switch to exclusive ask SDL for. gfx_sdl3 never records
         * fullscreen geometry, so the exit saver cannot carry this - persist
         * it now. The window's size is left alone. */
        videoExclusiveSizeSet((int) w, (int) h);
    }
    else
    {
        /* keep the ini value honest at once; videoSaveWindowIni writes the
         * live geometry at exit and would otherwise see a "changed" it did
         * not cause */
        s_CfgWindowW = w;
        s_CfgWindowH = h;
    }
    portConLogf("ge: video: resolution -> %dx%d (%s)\n", w, h,
                (s_CfgFullscreen == VIDEO_FS_EXCLUSIVE) ? "exclusive" : "window");
    return 1;
}


s32 portVideoIniGetKey(const char *key, char *buf, s32 n)
{
    int isport = 0;
    int slot;
    s32 v;

    if (key == NULL || buf == NULL || n <= 0)
    {
        return 0;
    }
    slot = videoFindBindSlot(key, &isport);
    if (slot >= 0)
    {
        videoBindToText(isport ? sPortBindings[slot] : sBindings[slot], buf, (int) n);
        if (buf[0] == '\0')
        {
            SDL_snprintf(buf, (size_t) n, "(unbound)");
        }
        return 1;
    }
    if (portVideoOptionGet(key, &v) || portInputOptionGet(key, &v) || portJoyPortOptionGet(key, &v))
    {
        SDL_snprintf(buf, (size_t) n, "%d", (int) v);
        return 1;
    }
    {   /* a text key `set` accepts and saves (crosshair_color, window_*,
         * padN_style / layout / inputmode, p1_view, playerN_profile, the
         * backend switches...) has no integer getter - answer with the line
         * midas.ini holds, which is what `set` just wrote */
        FILE *f = portRootFopen("midas.ini", "r");
        char line[256];
        s32 found = 0;

        if (f == NULL)
        {
            return 0;
        }
        while (!found && fgets(line, sizeof(line), f) != NULL)
        {
            char *s = iniTrim(line);
            char *eq;

            if (s[0] == ';' || s[0] == '#' || s[0] == '[' || (eq = SDL_strchr(s, '=')) == NULL)
            {
                continue;
            }
            *eq = '\0';
            if (SDL_strcasecmp(iniTrim(s), key) == 0)
            {
                SDL_strlcpy(buf, iniTrim(eq + 1), (size_t) n);
                found = 1;
            }
        }
        fclose(f);
        return found;
    }
}

/** RESET TO DEFAULT for mouse and keyboard: every bind -
 *  the port suite's and the N64 slots' - back to its default, live and in
 *  midas.ini (portVideoIniSetKey writes each). The suite first: mouse_unlock
 *  takes F1 back before any row could be refused it. */
void portVideoBindsResetDefaults(void)
{
    s32 i;

    for (i = 0; i < portJoyPortBindCount() && i < PORT_BIND_MAX; i++)
    {
        portVideoIniSetKey(portJoyPortBindName(i), portJoyPortBindDefault(i));
    }
    for (i = 0; i < BIND_COUNT; i++)
    {
        portVideoIniSetKey(sBindInfo[i].name, sBindInfo[i].defkeys);
    }
}

s32 portVideoIniSetKey(const char *key, const char *value)
{
    char work[256];
    char section[16];
    const char *keys[1];
    const char *vals[1];
    int isport = 0;
    int slot;

    if (key == NULL || value == NULL)
    {
        return 0;
    }
    SDL_strlcpy(work, value, sizeof(work));

    slot = videoFindBindSlot(key, &isport);
    if (slot >= 0)
    {
        SDL_Scancode tmp[BIND_MAX_KEYS];

        /* parse aside first: one name SDL does not know refuses the whole
         * value (-1) and leaves the live bind and midas.ini alone - it used to
         * clear the bind and save the typo. "" stays the explicit unbind. */
        if (videoParseBindValue(work, tmp, key) > 0)
        {
            return -1;
        }
        if (!portVideoMouseUnlockBound())
        {   /* F1 is the fixed grab toggle while mouse_unlock is empty;
             * on any other row it would be a bind that never fires */
            extern s32 portJoyPortActMouseUnlock(void);
            int k;

            for (k = 0; k < BIND_MAX_KEYS; k++)
            {
                if (tmp[k] == SDL_SCANCODE_F1 && !(isport && slot == (int) portJoyPortActMouseUnlock()))
                {
                    portConLogf("ge: midas.ini: F1 is the mouse unlock key while mouse_unlock is unbound - not bound to %s\n", key);
                    return -1;
                }
            }
        }
        /* live at once: videoGetPad reads sBindings/sPortBindings per poll */
        SDL_memcpy(isport ? sPortBindings[slot] : sBindings[slot], tmp, sizeof(tmp));
        /* saved as live, in SDL's spelling, to the keyboard's record */
        videoKbmBindsSave();
        return 1;
    }

    /* tickhz is derived from maxfps, so a live `set` must not store a number
     * (the sim would drift from the frame cap and the file revert). Only hw /
     * -1 (expert pacing) goes through; any other value just leaves an ini
     * tickhz=hw and maxfps decides the rate. */
    if (SDL_strcasecmp(key, "tickhz") == 0
        && SDL_strcasecmp(value, "hw") != 0 && SDL_atoi(value) != -1)
    {
        if (s_CfgTickHz != -1 || s_CfgMaxFps == -1)
        {   /* derived already, or hw is Max FPS "hardware": maxfps owns it */
            portConLogf("ge: video: tickhz follows maxfps - set maxfps instead (hardware = N64 pacing), or tickhz hw\n");
            return 1;
        }
        portTickSetHwPace(0);          /* off hw at the authored rate (the hw arm left the tick at 60)... */
        s_CfgTickHz = 60;
        portTickSetHz(60);
        videoRoomCacheAfterHw();       /* restore room_cache if hw pacing had turned it off */
        s_CfgTickSeenInIni = 1;        /* ...and the file's hw line is what gets replaced */
        s_CfgTickAsWritten = -1;
        videoCoupleTickToMaxFps();     /* maxfps decides the rate (persists when it moves it) */
        videoPersistDerivedTick();     /* and when it did not (maxfps 1..60): no-op otherwise */
        if (s_VideoInitDone)
        {
            gfx_set_target_fps((portTickHz() != 60 || s_CfgMaxFps < 0) ? 0 : s_CfgMaxFps); /* portVideoOptionSet's tail */
        }
        return 1;
    }

    /* Keys outside the option table parse numbers with SDL_atoi, so on/true/yes
     * read as 0; toggle words become their number here. Only for keys with an
     * integer getter, so text values like a profile or layout named "On" stay
     * text. */
    {
        s32 dummy;

        if (!portVideoOptionGet(key, &dummy) && !portInputOptionGet(key, &dummy)
            && !portJoyPortOptionGet(key, &dummy))
        {
            goto notoggle;
        }
    }
    if (SDL_strcasecmp(value, "on") == 0 || SDL_strcasecmp(value, "true") == 0 || SDL_strcasecmp(value, "yes") == 0)
    {
        value = "1";
    }
    else if (SDL_strcasecmp(value, "off") == 0 || SDL_strcasecmp(value, "false") == 0 || SDL_strcasecmp(value, "no") == 0)
    {
        value = "0";
    }
    else if (SDL_strcasecmp(key, "render_thread") == 0 && SDL_strcasecmp(value, "auto") == 0)
    {
        value = "-1";
    }
notoggle:
    SDL_strlcpy(work, value, sizeof(work));

    if (videoSetDisplayOption(key, work))
    {
        SDL_strlcpy(section, "[display]", sizeof(section));
    }
    else
    {
        extern s32 portInputSetOption(const char *key, const char *value);
        extern s32 portInputPadSeedForKey(const char *key);
        SDL_strlcpy(work, value, sizeof(work)); /* the setters may have chewed it */
        /* a live padN_<control> write (console `set`) seeds the slot's map
         * first, or the slot turns custom holding this one bind */
        portInputPadSeedForKey(key);
        if (portInputSetOption(key, work) || portJoyPortSetOption(key, work))
        {
            SDL_strlcpy(section, "[input]", sizeof(section));
        }
        else
        {

            if (!portAudioSetOption(key, work))
            {
                return 0;
            }
            SDL_strlcpy(section, "[audio]", sizeof(section)); /* the audio thread adopts it at its next device open */
        }
    }
    keys[0] = key;
    vals[0] = value;
    portIniWriteStrs(section, keys, vals, 1);
    if (SDL_strcasecmp(key, "tickhz") == 0)
    {   /* only hw / -1 reaches here now: the file holds that line, so leaving
         * hw by Max FPS must rewrite it (videoPersistDerivedTick) */
        s_CfgTickSeenInIni = 1;
        s_CfgTickAsWritten = -1;
    }
    return 1;
}


/* Settings save to midas.ini the moment they change, so a folder Windows will not
 * let the game write loses every change without a word. Say so once at start. */
static void videoIniWritableCheck(void)
{
    FILE *f;

    if (!videoIniSaveAllowed())
    {
        return; /* harness runs never write the ini */
    }
    f = portRootFopen("midas.ini", "a");
    if (f != NULL)
    {
        fclose(f);
        return;
    }
    portConLogf("ge: midas.ini: the game folder is not writable, settings will not be saved\n");
    portShowErrorBox("Project Midas: settings will not be saved",
                     "Project Midas cannot write midas.ini in its own folder, so any settings you change "
                     "will be lost when you quit.\n\n"
                     "Move the game folder somewhere you can write to, such as C:\\Games\\ProjectMidas. "
                     "Avoid Program Files. If the folder is under Documents or Desktop, Windows "
                     "Controlled Folder Access may be blocking it.");
}

/* why the video driver is what it is, for the log line after gfx_init */
static const char *s_VideoDriverWhy = "SDL's choice";

#if !defined(GE_XBOX) && !defined(_WIN32) && !defined(__APPLE__)
/* a split-screen player (2-4) has a keyboard or mouse of its own on record
 * (input_pc.c's Data/Devices/kbm<N>.gedevice [kbm] names) */
static int videoKbmSlotOnRecord(void)
{
    extern const char *portInputKbmSlotRecPath(s32 slot);
    s32 slot;

    for (slot = 1; slot < VIDEO_KBM_SLOTS; slot++)
    {
        const char *path = portInputKbmSlotRecPath(slot);
        char line[512];
        int inkbm = 0;
        int owned = 0;
        FILE *f = (path != NULL) ? fopen(path, "r") : NULL;

        if (f == NULL)
        {
            continue;
        }
        while (!owned && fgets(line, sizeof(line), f) != NULL)
        {
            char *v;

            if (line[0] == '[')
            {
                inkbm = (SDL_strncasecmp(line, "[kbm]", 5) == 0);
                continue;
            }
            if (!inkbm || (v = SDL_strchr(line, '=')) == NULL)
            {
                continue;
            }
            v++;
            if ((SDL_strncmp(line, "keyboard=", 9) == 0 || SDL_strncmp(line, "mouse=", 6) == 0)
                && *v != '\0' && *v != '\n' && *v != '\r')
            {
                owned = 1;
            }
        }
        fclose(f);
        if (owned)
        {
            return 1;
        }
    }
    return 0;
}
#endif

/**
 * The video driver when [display] video_driver is empty: SDL's own order
 * (Wayland first where the compositor supports it), unless the session needs
 * X11's per-device mice or window placement - a split-screen player with a
 * keyboard or mouse of its own, or Player Windows on. Wayland gives one pointer
 * per seat and cannot place windows, so then x11 (XWayland) when it is there.
 */
static void videoChooseDriver(void)
{
    if (s_CfgVideoDriverSet)
    {
        s_VideoDriverWhy = "midas.ini video_driver";
        return;
    }
#if !defined(GE_XBOX) && !defined(_WIN32) && !defined(__APPLE__)
    const char *env = getenv("SDL_VIDEO_DRIVER");
    const char *why = NULL;
    const char *dpy = getenv("DISPLAY");
    int n, i, hasx11 = 0;

    if (env != NULL && env[0] != '\0')
    {
        s_VideoDriverWhy = "SDL_VIDEO_DRIVER";
        return;
    }
    if (s_CfgMpPlayerWindows)
    {
        why = "Player Windows is on";
    }
    else if (videoKbmSlotOnRecord())
    {
        why = "a split-screen player has a keyboard or mouse of its own";
    }
    if (why == NULL)
    {
        s_VideoDriverWhy = "SDL's choice: no split-screen keyboard/mouse, Player Windows off";
        return;
    }
    n = SDL_GetNumVideoDrivers();
    for (i = 0; i < n; i++)
    {
        if (SDL_strcmp(SDL_GetVideoDriver(i), "x11") == 0)
        {
            hasx11 = 1;
        }
    }
    if (!hasx11 || dpy == NULL || dpy[0] == '\0')
    {
        portConLogf("ge: video: %s, but X11 is not available (%s) - SDL's choice; on Wayland every mouse is one pointer and windows cannot be placed\n",
                    why, hasx11 ? "no DISPLAY" : "not in this SDL");
        s_VideoDriverWhy = "SDL's choice: x11 wanted but unavailable";
        return;
    }
    SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "x11");
    s_VideoDriverWhy = (why[0] == 'P') ? "x11 preferred: Player Windows is on"
                                       : "x11 preferred: a split-screen player owns a keyboard or mouse";
    portConLogf("ge: video: preferring x11 because %s (Wayland: one pointer per seat, no window placement); [display] video_driver= overrides\n",
                why);
#endif
}

s32 videoInit(void)
{
    struct GfxInitSettings set = {0}; /* zero the fields we don't set */

    {
        extern void portOptCaptureDefaults(void); /* port_options.c: Reset All's defaults */

        portOptCaptureDefaults(); /* before the ini overwrites them */
    }
    videoLoadConfig(); /* midas.ini (needs no SDL init - scancode names are static) */
    videoIniWritableCheck();

    { /* GE_WINDOW=WxH: override midas.ini window size (automated capture runs
       * verify widescreen without editing the user's config) */
        const char *e = getenv("GE_WINDOW");
        if (e != NULL)
        {
            int w = 0, h = 0;
            if (sscanf(e, "%dx%d", &w, &h) == 2 && w > 0 && h > 0)
            {
                s_CfgWindowW = w;
                s_CfgWindowH = h;
            }
        }
    }
    if (getenv("GE_NOVIDEO") != NULL)
    {   /* a Fair Host server (net/netfair.c): SDL and a GL context stay up so
         * every window / input query has its answer, but the window is never
         * shown (gfx_sdl3.cpp) and no frame is drawn (pcsched.c) */
        s_CfgFullscreen = VIDEO_FS_WINDOWED;
        s_CfgWindowW = 320;
        s_CfgWindowH = 240;
        s_CfgMsaa = 1;
        s_CfgHdr = 0;
        s_CfgRenderThread = 0;
        portConLogf("ge: video: GE_NOVIDEO - a hidden window, nothing drawn\n");
    }

    set.wapi = &gfx_sdl;
    set.rapi = &gfx_opengl_api;
#ifndef GE_XBOX
    {   /* [display] renderer, GE_RENDERER=gl|gpu overriding it. gfx_sdl_init
         * decides: a GPU that cannot start leaves the GL backend in charge
         * (gfx_sdlgpu.cpp gpu_init takes over the table then). */
        extern void gfx_sdl_renderer_request(int gpu, int hdr, int paper_white);
        const char *e = getenv("GE_RENDERER");
        int gpu = s_CfgRenderer;

        if (e != NULL && e[0] != '\0')
        {
            gpu = (SDL_strcasecmp(e, "gpu") == 0 || SDL_strcasecmp(e, "vulkan") == 0 || SDL_strcasecmp(e, "metal") == 0);
        }
#ifdef GE_GPU
        if (gpu)
        {
            set.rapi = &gfx_sdlgpu_api;
        }
#endif
        gfx_sdl_renderer_request(gpu, s_CfgHdr, s_CfgHdrPaperWhite);
    }
#endif
    {   /* "Project Midas - <branch> - Build <count>-<date>" (sysstubs.c) */
        extern const char *portPlatformName(void);
        extern const char *portBuildString(void);
        static char title[128];

        snprintf(title, sizeof(title), "Project Midas - %s - Build %s", portPlatformName(), portBuildString());
        set.window_settings.title = title;
    }
    set.window_settings.width = (s_CfgWindowW > 0) ? s_CfgWindowW : 640;
    set.window_settings.height = (s_CfgWindowH > 0) ? s_CfgWindowH : 480;
    if (s_CfgFullscreen == VIDEO_FS_EXCLUSIVE)
    {   /* an exclusive boot opens straight at EXCLUSIVE's own mode. An
         * ini from before the split kept that mode in window_*, so with no
         * exclusive_* yet, window_* is taken as it (in memory only - the
         * next pick writes exclusive_*). */
        if (s_CfgExclW <= 0 || s_CfgExclH <= 0)
        {
            s_CfgExclW = set.window_settings.width;
            s_CfgExclH = set.window_settings.height;
        }
        set.window_settings.width = s_CfgExclW;
        set.window_settings.height = s_CfgExclH;
    }
    set.window_settings.fullscreen = s_CfgFullscreen != VIDEO_FS_WINDOWED;
    set.window_settings.fullscreen_is_exclusive = s_CfgFullscreen == VIDEO_FS_EXCLUSIVE;
    set.window_settings.maximized = false;
    {   /* a full-density drawable on macOS and scaled Wayland outputs (Windows and X11
         * are 1:1 anyway); GE_HIDPI=0 keeps the compositor-scaled window */
        const char *e = getenv("GE_HIDPI");
        set.window_settings.allow_hidpi = (e == NULL || e[0] != '0');
    }
    set.window_settings.x = 100;
    set.window_settings.y = 100;
    set.window_settings.display = s_CfgWindowDisplay;
    if (s_CfgWindowX != VIDEO_POS_UNSET && s_CfgWindowY != VIDEO_POS_UNSET)
    {
        set.window_settings.x = s_CfgWindowX;
        set.window_settings.y = s_CfgWindowY;
        set.window_settings.has_position = true;
    }

    gfx_current_native_viewport.width = 320;
    gfx_current_native_viewport.height = 240;
    gfx_current_native_aspect = 320.0f / 240.0f;

    /* render-quality knobs ([display] in midas.ini) - msaa/aniso/2d before
     * init (they gate framebuffer + sampler setup), filter mode after
     * (it needs the rendering api selected) */
    if (s_CfgMsaa != 1 && s_CfgMsaa != 0 && s_CfgMsaa != 2 && s_CfgMsaa != 4 && s_CfgMsaa != 8)
    {
        portConLogf("ge: midas.ini: msaa=%d not supported (use 1/2/4/8)\n", s_CfgMsaa);
    }
    { /* [display] n64_aa: GE_N64AA=0/1 overrides the ini for A/B */
        extern char *getenv(const char *);
        const char *e = getenv("GE_N64AA");
        if (e != NULL)
        {
            s_CfgN64Aa = (e[0] != '0');
        }
    }
    videoApplyAa();
    if (s_CfgAnisotropy >= 2)
    {
        gfx_anisotropy = (s_CfgAnisotropy > 16) ? 16u : (uint32_t)s_CfgAnisotropy;
    }
    gfx_filter_2d = s_CfgFilter2D != 0;
    { /* [display] low_res: whole-game 240p render scaled to the window (very low power machines).
       * GE_LOWRES=1/0 overrides the ini for A/B. */
        extern char *getenv(const char *);
        const char *e = getenv("GE_LOWRES"); /* 0 / 1 (= 240) / 240 / 480 / 720 / 1080 */
        if (e != NULL)
        {
            s_CfgLowRes = videoLowResLines(e);
        }
        /* gfx_low_res itself is gated per frame in videoStartFrame -
         * levels only, never the menus */
    }
    { /* [display] room_cache / tri_hoist (interpreter work from the Xbox port):
       * GE_ROOMCACHE=0/1/2 and GE_TRIHOIST=0/1 override
       * the ini for A/B (the shot harness runs both ways). */
        extern char *getenv(const char *);
        const char *e = getenv("GE_ROOMCACHE");
        if (e != NULL)
        {
            s_CfgRoomCache = SDL_atoi(e);
            if (s_CfgRoomCache < 0 || s_CfgRoomCache > 2) s_CfgRoomCache = 0;
            portRoomCacheSetMode(s_CfgRoomCache);
        }
        e = getenv("GE_TRIHOIST");
        if (e != NULL)
        {
            s_CfgTriHoist = (e[0] != '0');
            gfx_tri_hoist = s_CfgTriHoist ? 1u : 0u;
        }
        portConLogf("ge: video: room_cache=%d tri_hoist=%d\n", s_CfgRoomCache, s_CfgTriHoist);
    }
    { /* [display] hw_mipmaps: N64 mip chains on G_TL_LOD draws (reduces Low Res
       * moire). GE_HWMIPMAPS=0/1 overrides the ini for A/B. */
        extern char *getenv(const char *);
        const char *e = getenv("GE_HWMIPMAPS");
        if (e != NULL)
        {
            s_MipmapsEnv = SDL_atoi(e) != 0;
        }
        gfx_mipmaps = videoMipmapMode();
    }

    /* Boot phase lines: always on, so a launcher log shows where a freeze
     * happens between the banner and the first `ge: input:` line (window + GL
     * context, controller backends). */
    portConLogf("ge: video: creating window + GL context\n");
    videoChooseDriver();
    gfx_init(&set);
    portConLogf("ge: video: window + GL context up\n");
#ifndef GE_XBOX
    {
        extern struct SDL_GPUDevice *gfx_sdl_gpu_device(void);

        if (gfx_sdl_gpu_device() != NULL)
        {
#ifdef GE_GPU
            portConLogf("ge: video: renderer: gpu (%s)\n", gfx_sdlgpu_driver_name());
#endif
            /* gfx_pc's periodic glGetError poll has no GL to ask. putenv, as
             * gfx_pc reads it with the C library's getenv (on Windows SDL's
             * setenv only reaches the Win32 block). */
            static char glpoll_off[] = "GE_GLPOLL=0";

            putenv(glpoll_off);
        }
        else
        {
            portConLogf("ge: video: renderer: gl\n");
        }
    }
#endif
#ifndef GE_XBOX
    portConLogf("ge: video: video driver: %s (%s)\n", SDL_GetCurrentVideoDriver() ? SDL_GetCurrentVideoDriver() : "?",
                s_VideoDriverWhy);
#endif
    gfx_sdl.set_fullscreen_changed_callback(videoOnFullscreenChanged); /* Port Options: keep the ini value honest after Alt+Enter */

    if (!s_CfgWindowSaveArmed && videoIniSaveAllowed())
    {
        s_CfgWindowSaveArmed = 1;
        atexit(videoSaveWindowIni);
    }

    /* [display] maxfps / vsync (0 and 0 = uncapped). At any tickhz other
     * than 60 the gfx pacer is turned off, because portPumpEvents already
     * paces the loop and two pacers on separate clocks lose frames. */
    gfx_set_target_fps((portTickHz() != 60 || s_CfgMaxFps < 0) ? 0 : s_CfgMaxFps); /* -1 = hw pacing paces itself */
    gfx_set_vsync(videoSwapInterval());

    /* The effective timing/display settings in one line, since the ini may
     * differ after coupling and GE_* overrides; swap = the interval the driver
     * really granted. */
    {
        extern void sysLogSystemInfo(void);
        int swap = 0;
        sysLogSystemInfo();
        swap = gfx_sdl.get_swap_interval(); /* GL's or the GPU swapchain's */
        portConLogf("ge: video: config: maxfps=%d vsync=%d (swap interval %d) tickhz=%d limiter=%d fullscreen=%d msaa=%d low_res=%d filtering=%s render_thread=%d\n",
                s_CfgMaxFps, s_CfgVsync, swap, (int) portTickHz(),
                (portTickHz() != 60 || s_CfgMaxFps < 0) ? 0 : s_CfgMaxFps,
                s_CfgFullscreen, s_CfgMsaa, s_CfgLowRes, s_CfgFiltering, s_CfgRenderThread);
    }

    /* one place decides the filter + mip pair; "trilinear" is bilinear plus
     * gfx_mipmaps=2, and a third transcription of the name list here is
     * exactly how the two would drift apart */
    videoApplyFiltering();

    {
        extern void portInputInit(void);
        portInputInit(); /* SDL controllers + mouse (input_pc.c) */
    }

    portTextSdlStop();

    portRenderThreadStart(); /* item 15: must be the LAST init step - it moves GL off this thread */

    s_VideoInitDone = true;
    return 0;
}

void videoStartFrame(void)
{
    if (s_VideoInitDone)
    {
        /* GE switches VI resolution at runtime (fr.c g_viRuntimeScreenWidths:
         * 320x240 gameplay, 640x480 hi-res frontend menus). The interpreter's
         * RATIO_X/RATIO_Y scale game coordinates by window/native, so native
         * must track the game's CURRENT mode - a hardcoded 320x240 made every
         * hi-res menu frame render 2x too big, clipped to the top-left. */
        extern s16 viGetX(void);
        extern s16 viGetY(void);
        s16 x = viGetX();
        s16 y = viGetY();
        if (x > 0 && y > 0)
        {
            gfx_current_native_viewport.width = x;
            gfx_current_native_viewport.height = y;
            gfx_current_native_aspect = (f32)x / (f32)y;
        }
        /* Low Res gates on mission frames only: portSetSceneWide is asserted by
         * mission ticks alone, so its self-expiring stamp says "a level is
         * rendering". Menu and cutscene frames render at window res (the
         * 640x480 menu mode must never drop to 240 lines). */
        gfx_low_res = videoRenderLines(y);
        gfx_start_frame();
    }
}

void videoSubmitCommands(Gfx *cmds)
{
    if (s_VideoInitDone)
    {
        /* Presentation regime for this frame's DL (built just now, so a
         * mission tick's portSetSceneWide is fresh; frames nobody asserted
         * decay to pinned): see gfx_ge_aspect_pin. */
        extern uint32_t gfx_ge_aspect_pin;
        s32 wideFresh = videoSceneWideFresh();
        gfx_ge_aspect_pin = (portWideFactor() > 1.001f) ? (wideFresh ? 1u : 2u) : 0u;
        if (gfx_ge_aspect_pin == 1u && videoSceneMpFresh())
        {
            gfx_ge_aspect_pin = 0u;   /* MP wide frame: fully anamorphic */
        }
        videoPlayerWindowsFrame();   /* player windows + this frame's view rects */
        s_FrameNum++;

        { /* bring-up probe (GE_DUMP_BOND): which presentation regime */
            static int dump = -1;
            static unsigned n;
            if (dump < 0) dump = getenv("GE_DUMP_BOND") != NULL;
            if (dump && (n++ % 120) == 0)
            {
                fprintf(stderr, "pin=%u wf=%.3f scenewide=%d win=%ux%u\n",
                        gfx_ge_aspect_pin, portWideFactor(), s_SceneWide,
                        gfx_current_window_dimensions.width, gfx_current_window_dimensions.height);
            }
        }

        gfx_run(cmds);
    }
}

void videoEndFrame(void)
{
    if (s_VideoInitDone)
    {
        gfx_end_frame();
    }
}


/**
 * midas.ini [display] adzy (env GE_ADZY overrides, as the other knobs do).
 *
 * Bond's mission-start appearance comes from two places: the level's setup
 * intro record supplies the CUFF (bondview_r.c) and solo_char_load switches
 * on that cuff to pick the BODY (bondview2.c). Adzy mode overrides BOTH -
 * CUFF_SNOW plus BODY_Siberian_Special_Forces - so it is the Siberian model
 * wearing the snow cuff, not the parka that the snow cuff normally implies.
 */
/* env override for the knobs below: 0/1 = forced, 2 = no env (read the ini
 * value LIVE - the Port Options page changes it; the old static cache of
 * the resolved value made these the only non-live [display] keys). */
static s32 videoEnvKnob(const char *name, s32 *cache)
{
    if (*cache < 0)
    {
        const char *env = SDL_getenv(name);

        *cache = (env != NULL) ? (SDL_atoi(env) != 0 ? 1 : 0) : 2;
    }
    return *cache;
}

s32 portAdzyMode(void)
{
    static s32 env = -1;
    s32 e = videoEnvKnob("GE_ADZY", &env);

    return (e == 2) ? (s_CfgAdzy != 0) : e;
}

/**
 * midas.ini [display] unlock_all (env GE_UNLOCKALL overrides, as the other
 * knobs do). Runtime twin of the GE_UNLOCK_ALL compile option: file2.c's
 * three unlock choke points (stage status, cheat bits, 007 flag) return
 * "unlocked" when set. Progression logic untouched - saves still record.
 */
s32 portUnlockAll(void)
{
    static s32 env = -1;
    s32 e = videoEnvKnob("GE_UNLOCKALL", &env);

    return (e == 2) ? (s_CfgUnlockAll != 0) : e;
}

/**
 * midas.ini [display] pause_pillars (env GE_PAUSEPILLARS overrides). 0 skips
 * the animated 4:3 SIDE pillars of the pause box (bondview2.c overlay
 * block); the watch letterbox and the 220@10 viewport snap stay - they fix
 * the stretched watch face and are not part of this knob.
 */
/**
 * MOUSE AUTO AIM: a player aiming with the mouse never gets Auto-Aim unless
 * Port Options' Mouse Auto Aim (midas.ini [display] mouse_auto_aim) is on.
 * Above every other Auto-Aim setting: the solo option, a player's own
 * Multiplayer Player Options row and the Gameplay Options aim rule all feed
 * bondview2.c's auto-aim getters, which ask this first. The mouse only ever
 * drives player 1, and only while mouse look is on and no controller has
 * taken player 1 (input_pc.c portInputP1Device / portInputP1KbmMuted). A pad
 * whose gyro applies (padN_gyro, input_pc.c portInputSlotHasDirectAim) is the
 * same precise device, so its player gets the rule too, in any slot.
 */
s32 portMouseBlocksAutoAim(s32 player)
{
    extern s32 portInputP1Device(void);     /* input_pc.c: 0 = keyboard and mouse own player 1 */
    extern s32 portInputP1KbmMuted(void);
    extern s32 portInputOptionGet(const char *key, s32 *out);
    extern s32 portInputSlotHasDirectAim(s32 slot);   /* input_pc.c: a gyro aims this slot now */
    extern s32 get_is_ramrom_flag(void);    /* demo playback */
    s32 mouse = 1;

    /* a demo replays a recorded N64 pad, so it keeps the Auto-Aim it was
     * recorded with, whatever the live player 1 device is */
    s32 allow = s_CfgMouseAutoAim;
    if (allow || get_is_ramrom_flag() != 0)
    {
        return 0;
    }
    if (portInputSlotHasDirectAim(player))
    {
        return 1;   /* GYRO AIMING: as precise as the mouse, any player */
    }
    portInputOptionGet("mouse", &mouse);
    if (player != 0)
    {   /* MULTIPLE MICE: a split-screen player with a mouse of its own */
        extern s32 portInputSlotHasMouse(s32 slot);

        return mouse && portInputSlotHasMouse(player);
    }
    return mouse && portInputP1Device() == 0 && !portInputP1KbmMuted();
}

/** midas.ini [display] health_wide: the health / armour arcs at the edges (options.c healthAnchorsToEdges) */
s32 portHealthWide(void)
{
    return s_CfgHealthWide != 0;
}

/**
 * midas.ini [display] hud_scale (env GE_HUDSCALE overrides): the in-game HUD
 * on a 640x480 canvas (options.c portHudScaleBegin). It needs 480 rendered
 * lines, so Low Res 240 and Classic Mode's 240-line render keep the N64 size.
 */
s32 portHudScaleActive(void)
{
    extern s16 viGetY(void);
    static s32 env = -1;
    s32 e = videoEnvKnob("GE_HUDSCALE", &env);
    s32 lines;

    if (!((e == 2) ? (s_CfgHudScale != 0) : e) || !s_VideoInitDone)
    {
        return 0;
    }
    lines = (s32) gfx_current_window_dimensions.height;
    {
        const s32 r = (s32) videoRenderLines(viGetY());

        if (r > 0 && r < lines)
        {
            lines = r;
        }
    }
    return lines >= 480;
}

s32 portPausePillars(void)
{
    static s32 env = -1;
    s32 e = videoEnvKnob("GE_PAUSEPILLARS", &env);

    return (e == 2) ? (s_CfgPausePillars != 0) : e;
}

/** Classic Mode's pillars (bondview2.c portClassicPillarsTick): the pause
 * box's side pillars held up in play while Classic Mode (n64_aa) is on. Part
 * of Classic Mode, not of the Pause Pillars option. */
s32 portClassicPillars(void)
{
    return s_CfgN64Aa && portClassicPart(CLASSIC_PART_PILLARS);
}

/* proto 109: ENFORCE PLAYER OPTIONS - `own`, or the online match's value for everyone (net.c) */
#define VIDEO_PRULE(rule, own) (own)
enum { VPR_AUTOAIM, VPR_LOOKAHEAD, VPR_SIGHT, VPR_AIMLOCK, VPR_ALWAYSXHAIR, VPR_HEADROLL, VPR_SHOWNAMES,
       VPR_KILLFEED, VPR_KILLFEEDWEP };   /* = net.h NET_PRULE_* (video.c does not include net.h) */

/** midas.ini [display] always_crosshair (GE_ALWAYSCROSSHAIR=0/1 forces) - the
 * PD "Show Target" plus in gunfire.c gunDrawSight. Read live per frame. */
s32 portAlwaysCrosshair(void)
{
    extern s32 getPlayerCount(void);
    extern s32 portMultiRegime(void);   /* player.c: getPlayerCount() >= 2, or a 1-seat Co-Op */
    static s32 env = -1;
    s32 e = videoEnvKnob("GE_ALWAYSCROSSHAIR", &env);

    /* 2+ players read multiplayer's own key */
    return (e == 2) ? ((portMultiRegime()) ? VIDEO_PRULE(VPR_ALWAYSXHAIR, s_CfgMpAlwaysCrosshair != 0) : (s_CfgAlwaysCrosshair != 0)) : e;
}

/** midas.ini [display] shadow_alpha (GE_SHADOWALPHA=N forces) - percent of the
 * vanilla drop-shadow vertex alpha, applied at model.c sub_GAME_7F073FC8 (the
 * one setter every shadow intensity goes through). Read live. */
s32 portShadowAlphaPct(void)
{
    static s32 env = -2;
    if (env == -2)
    {
        const char *e = getenv("GE_SHADOWALPHA");
        env = (e != NULL && e[0] != '\0') ? SDL_atoi(e) : -1;
    }
    return (env >= 0) ? env : s_CfgShadowAlpha;
}

/** midas.ini [display] mission_timer (GE_MISSIONTIMER=0/1 forces): the solo
  * elapsed-time readout (gunfire.c portDrawMissionTimer). Read live; default
  * on. */
s32 portMissionTimer(void)
{
    static s32 env = -1;
    s32 e = videoEnvKnob("GE_MISSIONTIMER", &env);

    return (e == 2) ? (s_CfgMissionTimer != 0) : e;
}

/** midas.ini [display] mp_death_music (GE_MPDEATHMUSIC=0/1 forces): 1 = a
 * player's death in a multiplayer game (local split-screen, online, Co-Op)
 * plays the death jingle as Rare's; 0 = the match music plays on. This
 * machine's setting, for all its views. The solo death music is not this. */
s32 portMpDeathMusic(void)
{
    static s32 env = -1;
    s32 e = videoEnvKnob("GE_MPDEATHMUSIC", &env);

    return (e == 2) ? (s_CfgMpDeathMusic != 0) : e;
}

/** midas.ini [display] stereo_pan (GE_STEREOPAN=0/1 forces) - positional sfx
 * panning, propobj.c portSndApplyPan. Read live per sound post, so the
 * Extended Options toggle applies to the next sound either way. Solo is
 * enforced separately, in portSndSetListener. Default ON. */
s32 portStereoPan(void)
{
    static s32 env = -1;
    s32 e = videoEnvKnob("GE_STEREOPAN", &env);

    if (e != 2)
    {
        return e;
    }
    if (s_CfgN64Aa && portClassicPart(CLASSIC_PART_MONO))
    {   /* Classic Mode's Mono Effects part: effects centred, music untouched */
        return 0;
    }
    return s_CfgStereoPan != 0;
}

/**
 * "RRGGBB" / "#RRGGBB" -> 0xRRGGBB; anything else (empty, "default", "-", a
 * short or malformed value) -> -1 = leave the crosshair alone. Deliberately
 * strict: a typo falls back to vanilla rather than to a half-parsed colour.
 */
static s32 videoParseHexRGB(const char *v)
{
    s32 out = 0;
    s32 i;

    if (v == NULL)
    {
        return -1;
    }
    while (*v == ' ' || *v == '#')
    {
        v++;
    }
    for (i = 0; i < 6; i++)
    {
        s32 c = (u8) v[i];

        if (c >= '0' && c <= '9')      { c -= '0'; }
        else if (c >= 'a' && c <= 'f') { c = c - 'a' + 10; }
        else if (c >= 'A' && c <= 'F') { c = c - 'A' + 10; }
        else                           { return -1; }
        out = (out << 4) | c;
    }
    if (v[6] != 0 && v[6] != ' ' && v[6] != 13 && v[6] != 10)
    {
        return -1; /* trailing junk: not a colour */
    }
    return out;
}

/** gunfire.c: 0xRRGGBB for both crosshairs, or -1 for the vanilla red. */
s32 portCrosshairColor(void)
{
    return s_CfgCrosshairColor;
}

/** A player's own crosshair: -2 = none (follows crosshair_color), -1 = red, else 0xRRGGBB. */
s32 portPlayerCrosshairOwn(s32 player)
{
    return (player >= 0 && player < 4) ? s_CfgPlayerXhair[player] : -2;
}

/** The crosshair player `player` sees: their own with 2+ players, else the global. */
s32 portPlayerCrosshairColor(s32 player)
{
    extern s32 getPlayerCount(void);
    extern s32 portMultiRegime(void);   /* player.c: getPlayerCount() >= 2, or a 1-seat Co-Op */
    const s32 own = portPlayerCrosshairOwn(player);

    return (portMultiRegime() && own >= -1) ? own : s_CfgCrosshairColor;
}


/** Set a player's own crosshair (-2 = follow the global) - live and in midas.ini. */
void portPlayerCrosshairSet(s32 player, s32 rgb)
{
    char key[40];
    char val[16];

    if (player < 0 || player >= 4)
    {
        return;
    }
    s_CfgPlayerXhair[player] = (rgb < -1) ? -2 : rgb;
    SDL_snprintf(key, sizeof(key), "player%d_crosshair_color", (int) player + 1);
    if (rgb < -1)
    {
        SDL_strlcpy(val, "-", sizeof(val));
    }
    else if (rgb < 0)
    {
        SDL_strlcpy(val, "default", sizeof(val));
    }
    else
    {
        SDL_snprintf(val, sizeof(val), "%06X", (unsigned) rgb);
    }
    portVideoIniSetKey(key, val);
}

/* 0..100, whatever the ini or a menu row hands us */
static s32 videoClampPct(s32 v)
{
    if (v < 0)   { v = 0; }
    if (v > 100) { v = 100; }
    return v;
}

/** Volume percent -> the raw 0..0x7FFF the sound code takes. */
static s32 videoVolRaw(s32 pct)
{
    return pct * 0x7FFF / 100;
}

/** Push both volumes into the running game (options.c). ONLY call this once
 *  the sound system is up: it reaches sndApplyVolumeAllSfxSlot and
 *  musicTrack1ApplySeqpVol, which dereference audio state that is still NULL
 *  while midas.ini is being parsed (an access violation at boot). The ini
 *  parser therefore stores only, and the frontend applies at the same points
 *  vanilla forced full volume. */
static void videoApplyVolumes(void)
{
    extern void portApplyGlobalVolumes(s32 musicraw, s32 sfxraw); /* options.c */

    portApplyGlobalVolumes(videoVolRaw(s_CfgMusicVolume), videoVolRaw(s_CfgSfxVolume));
}

/** file2.c / options.c: hud_wide, 0 / 1; -1 = not set yet. */
s32 portHudWideCfg(void)
{
    return s_CfgHudWide;
}

/** The live ratio changed (a watch row) or a save seeds it: adopt it as the global value. */
void portHudWideAdopt(s32 wide)
{
    extern void portOptSave(void); /* port_options.c: rewrite the ini */

    wide = (wide != 0);
    if (wide != s_CfgHudWide)
    {
        s_CfgHudWide = wide;
        portOptSave();
    }
}

/** options.c: one of the six, by PLAYER_OPTION_* index; -1 = none established yet. */
s32 portPlayerOptCfg(s32 which)
{
    if (which < 0 || which >= PLAYEROPT_COUNT || !(s_CfgPlayerOptsMask & (1 << which)))
    {
        return -1;
    }
    return s_CfgPlayerOpt[which];
}

/** options.c / file2.c: the live table changed - adopt it as the global set.
  * `fromload` (a file load) only seeds: once a global set exists,
 * a load must not clobber it, as portAdoptSaveVolumes does. */
void portPlayerOptsAdopt(const s32 *vals, s32 fromload)
{
    extern void portOptSave(void); /* port_options.c: rewrite the ini */
    int i;
    int changed = 0;

    if (fromload && s_CfgPlayerOptsMask == PLAYEROPT_ALL)
    {
        return;
    }
    for (i = 0; i < PLAYEROPT_COUNT; i++)
    {
        const int v = vals[i] != 0;
        if (fromload && (s_CfgPlayerOptsMask & (1 << i)))
        {
            continue;   /* a load seeds only the keys not set yet */
        }
        if (v != s_CfgPlayerOpt[i])
        {
            s_CfgPlayerOpt[i] = v;
            changed = 1;
        }
    }
    s_CfgPlayerOptsMask = PLAYEROPT_ALL;
    if (changed)
    {
        portOptSave();
    }
}

/** options.c / file2.c: the raw volumes to use anywhere vanilla forced full. */
s32 portMusicVolumeRaw(void)
{
    return videoVolRaw(s_CfgMusicVolume);
}

s32 portSfxVolumeRaw(void)
{
    return videoVolRaw(s_CfgSfxVolume);
}

/**
 * file2.c: a save file's settings were just loaded or saved. Adopt its volumes
 * as THE global pair and persist them, so the next boot's intro and menus use
 * what the player last played with. Raw 0..0x7FFF in, percent stored; midas.ini
 * is rewritten only when a value actually changed.
 *
 * fromload = this came from LOADING a file rather than saving one. A load only
 * ever SEEDS: once a global setting exists (midas.ini carried one, or an earlier
 * load seeded it) the global setting is the master and a file must not
 * overwrite it, or an Extended Options change made in the frontend would be
 * silently undone the moment a mission started. Saving always adopts - that is
 * the player moving the vanilla watch sliders, which is a deliberate change.
 */
void portAdoptSaveVolumes(s32 musicraw, s32 sfxraw, s32 fromload)
{
    extern void portOptSave(void); /* port_options.c: rewrite the ini */
    s32 m = videoClampPct((musicraw * 100 + 0x3FFF) / 0x7FFF);
    s32 x = videoClampPct((sfxraw * 100 + 0x3FFF) / 0x7FFF);

    if (fromload && s_CfgVolumesSet)
    {
        return;
    }
    s_CfgVolumesSet = 1;
    if (m == s_CfgMusicVolume && x == s_CfgSfxVolume)
    {
        return;
    }
    s_CfgMusicVolume = m;
    s_CfgSfxVolume = x;
    portOptSave();
}

/** midas.ini [display] aim_lock (GE_AIMLOCK=0/1 forces) - bondview2.c AIM LOCK.
 * Read live per tick. */
s32 portAimLock(void)
{
    static s32 env = -1;
    s32 e = videoEnvKnob("GE_AIMLOCK", &env);

    return (e == 2) ? (s_CfgAimLock != 0) : e;
}

/** midas.ini [display] mp_aim_lock - what portAimLock is with two or more
 * players (bondview2.c portAimLockActive picks). GE_AIMLOCK forces both. */
s32 portMpAimLock(void)
{
    static s32 env = -1;
    s32 e = videoEnvKnob("GE_AIMLOCK", &env);

    return (e == 2) ? VIDEO_PRULE(VPR_AIMLOCK, s_CfgMpAimLock != 0) : e;
}

/** midas.ini [display] mp_show_names - gunfire.c draws the viewport's player
 * name (GE_MPSHOWNAMES=0|1 overrides, for headless shots). */
s32 portMpShowNames(void)
{
    static s32 env = -1;
    s32 e = videoEnvKnob("GE_MPSHOWNAMES", &env);

    return (e == 2) ? VIDEO_PRULE(VPR_SHOWNAMES, s_CfgMpShowNames != 0) : e;
}

/** midas.ini [display] mp_radar_height - radar.c draws a player a floor above /
 * below as a triangle (GE_RADARHEIGHT=0|1 overrides offline). Online the host's,
 * Co-Op included (netfront.c kNetRuleKeys bit 12). */
s32 portMpRadarHeight(void)
{
    static s32 env = -1;
    s32 e = videoEnvKnob("GE_RADARHEIGHT", &env);
    const s32 own = (e == 2) ? (s_CfgMpRadarHeight != 0) : e;

    return own;
}

/** midas.ini [display] mp_overhead_names - overhead_names.c draws the other
 * players' names above them (GE_OVERHEADNAMES=0|1 overrides, for headless shots). */
s32 portMpOverheadNames(void)
{
    static s32 env = -1;
    s32 e = videoEnvKnob("GE_OVERHEADNAMES", &env);
    /* 0 off, 1 on, 2 = "1st": only the leader's name, 3 = "Team": team mates only (overhead_names.c) */
    const s32 own = (e == 2) ? ((s_CfgMpOverheadNames < 0 || s_CfgMpOverheadNames > 3) ? 1 : s_CfgMpOverheadNames) : e;

    return own;
}



/** midas.ini [display] mp_3p_wide_top - with three players in a split,
 * player 1 across the top and players 2 and 3 side by side below
 * (GE_MP3PWIDE=0|1 overrides, for headless shots). */
s32 portMp3pWideTop(void)
{
    static s32 env = -1;
    s32 e = videoEnvKnob("GE_MP3PWIDE", &env);

    return (e == 2) ? (s_CfgMp3pWideTop != 0) : e;
}

/** midas.ini [display] mp_sight_on_screen / mp_auto_aim as Rare's MP "Aim" row
 * index (front.c mp_sight_adjust_table: +1 = sight, +2 = auto-aim). */
s32 portMpSightAdjust(void)
{
    s32 autoaim = s_CfgMpAutoAim;
    return (VIDEO_PRULE(VPR_SIGHT, s_CfgMpSight != 0) ? 1 : 0) + (autoaim ? 2 : 0);
}

/** midas.ini [display] no_head_roll (GE_NOHEADROLL=0/1 forces) - bondview2.c
 * bondviewMoveAnimationTick. Read live per tick. */
s32 portNoHeadRoll(void)
{
    extern s32 getPlayerCount(void);
    extern s32 portMultiRegime(void);   /* player.c: getPlayerCount() >= 2, or a 1-seat Co-Op */
    static s32 env = -1;
    s32 e = videoEnvKnob("GE_NOHEADROLL", &env);

    /* 2+ players read multiplayer's own Head Roll row (default On = vanilla);
     * no_head_roll stays solo's. */
    if (e == 2 && portMultiRegime())
    {
        return !VIDEO_PRULE(VPR_HEADROLL, s_CfgMpHeadRoll != 0);
    }
    return (e == 2) ? (s_CfgNoHeadRoll != 0) : e;
}

/** chrai.c AI_EndLevel: the mission ended on its own (not the outro skip), so
 * the title-stage load holds the dark screen for [display] outro_hold ms (the
 * Outro Hold Tweak). Never in a demo. */
void portOutroHoldArm(void)
{
    s_OutroHoldArmed = (s_CfgOutroHold > 0 && !videoDemoActive());
}

/** boss.c, after a stage load: the armed outro hold in ms, once; 0 = none. */
f32 portOutroHoldTakeMs(void)
{
    const int armed = s_OutroHoldArmed;

    s_OutroHoldArmed = 0;
    return armed ? (f32) s_CfgOutroHold : 0.0f;
}

/** gfx_sdl3.cpp swap: 1 = the CPU waits for the GPU each frame ([display]
 * gpu_sync, the Renderer page). Read every frame, so it applies at once. */
int portGpuSync(void)
{
    return s_CfgGpuSync;
}

/** port_save.c best times: 1 = show the hundredths where they are kept
 * (always: Murk 2026-11-01). */
s32 portBestTimeHundredths(void)
{
    return 1;   /* always on (Murk 2026-11-01): no option */
}

/** front.c cheat menu: 1 = a LOCKED view lists the cheats still to earn, with
 * their unlock condition ([display] cheat_hints, Tweaks). */
s32 portCheatHints(void)
{
    return s_CfgCheatHints;
}

/** front.c character select: 1 = a character picture comes from Characters/HD, the photo
 * unfiltered; 0 = the default set, baked to the ROM portraits' look ([display] mp_char_hires,
 * Tweaks; port_textures.c portTexCharPicture). GE_CHARHIRES=0/1 forces (harness). */
/** front.c legal screen: 1 = on to the folders (MENU_FILE_SELECT), not the Nintendo / Rare /
 * gun barrel / GoldenEye logo run ([display] skip_intro, Tweaks; Murk 2026-12-18) */
s32 portSkipIntro(void)
{
    return s_CfgSkipIntro != 0;
}

s32 portMpCharHiRes(void)
{   /* GE_CHARHIRES=0/1 forces (harness captures) */
    static s32 env = -1;
    s32 e = videoEnvKnob("GE_CHARHIRES", &env);

    return (e == 2) ? (s_CfgMpCharHiRes != 0) : e;
}

/** front.c difficulty screen: 1 = the License to Kill and Dark LTK rows show
 * when 007 does ([display] difficulty_presets, Tweaks; default off, Murk
 * 2026-11-06). GE_DIFFPRESETS=0/1 forces (harness). */
s32 portDifficultyPresetsOn(void)
{
    static s32 env = -1;
    s32 e = videoEnvKnob("GE_DIFFPRESETS", &env);

    return (e == 2) ? (s_CfgDiffPresets != 0) : e;
}

/** True while a demo plays or records: those must see the vanilla world. */
static s32 videoDemoActive(void)
{
    extern s32 get_is_ramrom_flag(void);
    extern s32 get_recording_ramrom_flag(void);

    return get_is_ramrom_flag() != 0 || get_recording_ramrom_flag() != 0;
}

/** chraction.c guard fire: 1 = a guard's hit also needs a clear line through
 * the room geometry (the Shoot-Through Fix, Fixes). Never in a demo. */
s32 portFixGuardShootThrough(void)
{   /* part of the Shoot-Through Fix (Murk 2026-11-01): one switch for both sides */
    return portFixShootThrough() && !videoDemoActive();
}

/** prop.c Train setup: 1 = the bomb script's PAL / JP "dying or dead" tests
 * ([display] fix_xenia_time, the Fixes page). Never in a demo. */
s32 portFixXeniaTime(void)
{
    return s_CfgFixXeniaTime && !videoDemoActive();
}

/** prop.c Cradle setup: 1 = Trevelyan's AI list 0x0410 waits a tick after
 * his teleport ([display] fix_cradle_trevelyan, the Fixes page; Wreck's
 * patch). Never in a demo. */
s32 portFixCradleTrev(void)
{
    return s_CfgFixCradleTrev && !videoDemoActive();
}

/** port_mpcheats.c portFixBodyHeight, Co-Op: 1 = a teammate's body is drawn at
 * its player's real height ([display] fix_body_height, the Fixes page). A
 * multiplayer match has its own switch (Gameplay Options). */
s32 portFixBodyHeightCoop(void)
{
    return s_CfgFixBodyHeight;
}

/** chraction.c bodyChooseHead: how many consecutive heads from the level's
 * random cursor a male guard may get ([display] more_guard_heads, Tweaks; Rare's
 * 4, a Footsteps cart's 8). Never fewer than the cart's own, and the cart's
 * own in a demo, which replays the vanilla world. One RNG draw either way. */
s32 portRandomHeadSpan(void)
{
    const s32 cart = 4;

    if (videoDemoActive() || !s_CfgMoreHeads)
    {
        return cart;
    }
    return 25;   /* More Guard Heads: the whole stock list */
}

/** bondview2.c port-driven movement: 1 = a stick's diagonal reaches full
 * forward and full sideways (always, outside demos; was the Analog
 * Strafe-Run Tweak). Never in demo playback. */
s32 portAnalogStrafeRun(void)
{   /* always on (Murk 2026-11-01): no option */
    extern s32 get_is_ramrom_flag(void);

    return get_is_ramrom_flag() == 0;
}

/** propobj.c pickups: 1 = take items while looking more than 45 degrees down
 * ([display] pickup_any_pitch, the Pickups at Any Angle Tweak). Solo only:
 * looking down to walk over armour is a multiplayer technique. Never in demo
 * playback. */
s32 portPickupAnyPitch(void)
{
    extern s32 getPlayerCount(void);
    extern s32 portMultiRegime(void);   /* player.c: getPlayerCount() >= 2, or a 1-seat Co-Op */
    extern s32 get_is_ramrom_flag(void);

    return s_CfgPickupAnyPitch && !portMultiRegime() && get_is_ramrom_flag() == 0;
}

/** How many bullet holes explosion.c keeps at once ([display] more_bullet_holes,
 * the Bullet Holes Tweak); read at stage start (initexplosioncasing.c). */
s32 portBulletHoleLimit(void)
{
    return s_CfgMoreHoles ? 1000 : 100;   /* More Bullet Holes, or Rare's 100 */
}

/** How many explosions explosion.c's explosionCreate may have live at once:
 * EXPLOSION_BUFFER_LEN (100) with [display] unlimited_explosions (solo) /
 * mp_unlimited_explosions (2+ players) on, Rare's 6 off - and ALWAYS 6 in
 * demo playback, which replays the vanilla world. Read per explosion. */
s32 portExplosionCap(void)
{
    extern s32 getPlayerCount(void);
    extern s32 portMultiRegime(void);   /* player.c: getPlayerCount() >= 2, or a 1-seat Co-Op */
    extern s32 get_is_ramrom_flag(void);
    const s32 on = (portMultiRegime()) ? s_CfgMpUnlimitedExplosions : s_CfgUnlimitedExplosions;

    return (on && get_is_ramrom_flag() == 0) ? 100 : 6;
}

/** midas.ini [display] mp_friendly_fire: with it off, bondview2.c drops damage
 * one team-mate deals another in 2v2, 3v1 and 2v1. Never in demo playback. */
s32 portMpFriendlyFireOff(void)
{
    extern s32 get_is_ramrom_flag(void);

    return !s_CfgMpFriendlyFire && get_is_ramrom_flag() == 0;
}

/** midas.ini [display] mp_ltk_health: Licence to Kill's one-hit kills in any
 * scenario - lv.c's 200 handicap at match start and bondview2.c's
 * health-plus-armour damage. 2+ players only, never in demo playback. */
s32 portMpLtkHealthActive(void)
{
    extern s32 getPlayerCount(void);
    extern s32 portMultiRegime(void);   /* player.c: getPlayerCount() >= 2, or a 1-seat Co-Op */
    extern s32 get_is_ramrom_flag(void);

    extern s32 portCoopActive(void);    /* front.c: a deathmatch rule, never a Co-Op mission's (Murk 2026-12-04) */

    return s_CfgMpLtkHealth && portMultiRegime() && !portCoopActive() && get_is_ramrom_flag() == 0;
}

/** midas.ini [display] mp_no_armor: prop.c leaves the body armour pickups out of
 * an MP stage's setup. 2+ players only, never in demo playback. */
s32 portMpNoArmorActive(void)
{
    extern s32 getPlayerCount(void);
    extern s32 portMultiRegime(void);   /* player.c: getPlayerCount() >= 2, or a 1-seat Co-Op */
    extern s32 get_is_ramrom_flag(void);

    extern s32 portCoopActive(void);    /* front.c: a Co-Op mission keeps its armor (Murk 2026-12-04) */

    return s_CfgMpNoArmor && portMultiRegime() && !portCoopActive() && get_is_ramrom_flag() == 0;
}

/** midas.ini [display] mp_spawn_weapon - bondview2.c portMpSpawnWithWeapon, 2+ players. */
s32 portMpSpawnWeapon(void)
{
    return s_CfgMpSpawnWeapon != 0;
}

/** midas.ini [display] mp_random_spawns - bondview.c bondviewGetRandomSpawnPadIndex, 2+ players. */
s32 portMpRandomSpawns(void)
{
    return s_CfgMpRandomSpawns != 0;
}

/** midas.ini [display] p1_ends_match (GE_P1ENDSMATCH=0/1 forces): player 1's START
  * at the MP endscreen finishes every player. Read live; default on. */
s32 portMpP1EndsMatch(void)
{
    static s32 env = -1;
    s32 e = videoEnvKnob("GE_P1ENDSMATCH", &env);

    return (e == 2) ? (s_CfgMpP1EndsMatch != 0) : e;
}

/** midas.ini [display] scope_steady - see the SCOPE STEADY block in bondview2.c. */
s32 portVideoScopeSteady(void)
{
    return s_CfgScopeSteady;
}

s32 portRandomBlood(void)
{
    static s32 env = -1;
    s32 e = videoEnvKnob("GE_RANDOMBLOOD", &env);

    return (e == 2) ? (s_CfgRandomBlood != 0) : e;
}