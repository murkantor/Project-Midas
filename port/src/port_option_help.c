/**
 * port_option_help.c - one short line per setting row, shown in the help box
 * under the frontend folder's options sheets (front.c portSheetDrawHelp) while
 * the [display] setting_help option is on.
 *
 * Keyed by the row's midas.ini key. Rows with no key of their own use an "@"
 * name (front.c portSheetHelpKey). A pad's padN_ key reads as pad1_. A row with
 * no entry shows no box. Keep each line short: one fragment, plain verbs.
 *
 * PLAYER TEXT RULES (Murk 2026-11-19), for every label, value and help line:
 *   - US spelling: armor, color, center, gray, behavior, -ize.
 *   - "Player N" is written PN (P1, P2 to P4), as 3P Wide Top and P1 REBIND.
 *   - Name the selector's own values ("Custom", not "your pick").
 *   - Fit the sheet font: GE_HELPAUDIT=1 must report 0 lines needing the
 *     small font; GE_LABELAUDIT=1 must report no label running into its value.
 */
#include <string.h>
#include <ultra64.h>

struct PortOptHelp { const char *key; const char *text; };

#define PORT_HOST_DECIDES

static const struct PortOptHelp sHelp[] = {
    /* GENERAL SETTINGS */
    { "look_updown",        "Upright: push up to look up. Reverse flips it." },
    { "auto_aim",           "The gun locks onto nearby enemies." },
    { "aim_control",        "Hold: aim while the button is held. Toggle: press to aim, press again to stop." },
    { "look_ahead",         "The view tilts on slopes and stairs." },
    { "aim_lock",           "Keeps the crosshair in the center." },
    { "scope_steady",       "No sway when zoomed in." PORT_HOST_DECIDES },
    { "head_roll",          "Camera tilt and breathing sway." },

    /* PORT OPTIONS */
    { "unlock_all",         "Opens every mission and cheat. Progress still saves." },
    { "fix_shootthrough",   "Stops shots going through some walls." },
    { "distance_fading",    "Far-away props and people fade out." },
    { "true_enemy_rockets", "With Enemy Rockets on, guards really swap their guns for rockets." },
    { "unlimited_explosions", "Up to 100 explosions at once instead of 6." },
    { "more_bullet_holes",  "Keeps 1000 bullet holes instead of 100. Applies on the next level load." },
    { "more_guard_heads",   "Guards use all 25 heads, not just 4." },
    { "pickup_any_pitch",   "Pick things up while looking down. Solo only." },
    { "cheat_hints",        "Shows locked cheats and how to unlock them." },
    { "mp_char_hires",      "Character select pictures in high resolution, not the original look." },
    { "skip_intro",         "After the legal screen, go straight to the folders: no Nintendo, Rare, gun barrel or GoldenEye logo." },
    { "difficulty_presets", "Adds License to Kill and Dark LTK below 00 Agent, with their own best times." },
    { "outro_hold",         "A short pause after a mission ends, like the N64's loading." },
    { "gpu_sync",           "Less input lag. May lower your frame rate." },
    { "fix_xenia_time",     "Train: killing Xenia gives the longer bomb timer, like PAL and JP." },
    { "fix_cradle_trevelyan", "Cradle: Trevelyan no longer floats at the end. Fix by Wreck." },
    { "fix_body_height",    "Co-Op: On (the original) stands teammates' bodies on the floor below them. Off shows them falling and climbing ladders where they really are." },
    { "watch_static",       "Static on the watch screen." },
    { "fast_pause",         "The watch opens and closes faster." },
    { "mouse_auto_aim",     "Auto-Aim works with the mouse too." PORT_HOST_DECIDES },
    { "high_lod",           "Always uses the most detailed models." },
    { "random_blood",       "Random blood colors when the Paintball cheat is on." },
    { "setting_help",       "Shows this help box." },

    /* HUD */
    { "sight_on_screen",    "Shows the aiming sight." },
    { "always_crosshair",   "A small dot where the gun is pointing." },
    { "crosshair_color",    "Color of both crosshairs." },
    { "ammo_on_screen",     "Shows your ammo." },
    { "mission_timer",      "Shows how long the mission has been running." },
    { "pause_pillars",      "Black bars slide in at the sides when paused." },
    { "hud_wide",           "Wide puts ammo and messages at the screen edges." },
    { "health_wide",        "Wide puts the health and armor bars at the screen edges." },
    { "hud_scale",          "High draws the HUD at half size." },
    { "show_fps",           "Shows the frame rate." },
    { "armor_hud",          "Flashes your health and armor when you pick up armor." },

    /* MULTIPLAYER OPTIONS */
    { "mp_sight_on_screen", "Shows the aiming sight." },
    { "mp_no_auto_aim",     "Auto-Aim off for everyone." },
    { "mp_aim_lock",        "Keeps the crosshair in the center." },
    { "mp_show_names",      "Your name in the corner of your screen." },
    { "mp_overhead_names",  "Names above other players, grayed behind walls. 1st: only the leader's, at any distance. Team: only your team mates'." PORT_HOST_DECIDES },
    { "mp_radar_height",    "Radar arrows show players above or below you." PORT_HOST_DECIDES },
    { "mpcheat_highlight",  "Team games: every player glows in their team's color." PORT_HOST_DECIDES },
    { "mpcheat_fix_body_height", "On (the original) stands other players' bodies on the floor below them. Off shows them falling and climbing ladders where they really are." PORT_HOST_DECIDES },
    { "mp_3p_wide_top",     "With three players, P1 gets the whole top half." },
    { "mp_always_crosshair", "A small dot where the gun is pointing." },
    { "mp_fix_shootthrough", "Stops shots going through some walls." },
    { "mp_spawn_weapon",    "Start with the weapon set's first gun." },
    { "mp_random_spawns",   "Spawn at random points." },
    { "mp_head_roll",       "Camera tilt and breathing sway." },
    { "mp_unlimited_explosions", "Up to 100 explosions at once instead of 6." },
    { "mp_ltk_health",      "One shot kills, in any mode." },
    { "mp_no_armor",        "No body armor on the map." },
    { "mp_hud_wide",        "Wide puts ammo and messages at the edges of each view." },
    { "mp_pillarbox",       "Plays in 4:3 with black side bars." },
    { "mp_player_windows",  "P2 to P4 each get their own window." },
    { "mp_friendly_fire",   "Teammates can hurt each other." },
    { "mp_invisibility",    "Everyone is invisible." },
    { "mp_dk_mode",         "Big heads and long arms for everyone." },
    { "mp_tiny_players",    "Everyone is tiny." },
    { "mp_paintball",       "Shots leave paint splats." },
    { "mp_no_radar",        "Hides the radar." },
    { "mp_turbo_mode",      "Everyone moves much faster." },
    { "mp_unlimited_ammo",  "Unlimited ammo for everyone." },

    /* MOUSE AND KEYBOARD */
    { "mouse",              "Look around with the mouse." },
    { "smart_mouse_lock",   "Only grabs the mouse pointer during play." },
    { "mouse_sens_x",       "How fast the mouse turns you left and right." },
    { "mouse_sens_y",       "How fast the mouse looks up and down." },
    { "mouse_sens_aim",     "Mouse speed while aiming." },
    { "mouse_accel",        "Faster swipes turn further. Off keeps it 1:1." },
    { "p1_hybrid",          "Keyboard, mouse and P1's pad all control P1." },

    /* CONTROLLER */
    { "deadzone",           "How far the move stick moves before it counts." },
    { "deadzone_look",      "How far the look stick moves before it counts." },
    { "deadzone_outer",     "How near the edge the move stick reaches full speed." },
    { "trigger_threshold",  "How far you pull a trigger before it counts." },
    { "stick_scale",        "Move stick sensitivity." },
    { "rumble",             "Controller vibration." },
    { "pad1_gadget_switch", "Hold B and press Z to switch gadget." },
    { "pad1_lr_classic",    "Hold L and R for half a second to toggle Classic Mode." },
    { "pad1_led",           "Light bar: player or team color, health (teal with armor), off, or custom." },
    { "pad1_led_color",     "The light's color for Custom Color." },
    { "pad1_rumble_strength", "Vibration strength. 75% matches the original." },
    { "pad1_adaptive_strength", "How hard the DualSense triggers push back." },
    { "pad1_touch_sens",    "How far a touchpad swipe turns you." },
    { "pad1_trigger_rumble", "Xbox trigger vibration on each shot." },
    { "pad1_adaptive_triggers", "DualSense triggers push back differently for each gun." },
    { "pad1_touchpad",      "Look: swipe to turn. Cursor: moves the menu cursor." },
    { "pad1_gyro",          "Tilt the pad to aim. Hold Button uses the Gyro Hold bind (Aim if unbound)." },
    { "pad1_gyro_sens_x",   "How far you turn for each degree you turn the pad." },
    { "pad1_gyro_sens_y",   "How far you look up or down for each degree you tilt the pad." },
    { "pad1_gyro_invert_y", "Tilt back to look down." },
    { "pad1_gyro_space",    "Turn (Yaw) works however you hold the pad. Pad Local uses the pad's own axes." },
    { "pad1_gyro_deadzone", "Ignores tiny movements below this speed, in degrees per second." },

    /* GENERAL CONTROL OPTIONS */
    { "detonate_use_reload", "Use or Reload sets off remote mines while you hold them." },
    { "mine_switch_on_trigger", "After the last remote mine: Stock switches to the detonator, On Trigger waits for a Fire press." },
    { "shoot_next_prev",    "Hold Next Weapon and tap Fire to go back one." },
    { "no_aim_crouch",      "Aim plus down no longer crouches." },
    { "cutscene_actions",   "Shoot, use and swap guns during intros instead of skipping them." },
    { "background_input",   "Pads keep working when the game isn't focused." },
    { "hidapi_steam",       "Reads a Steam Controller directly. Turn Steam Input off and restart." },

    /* VIDEO: every row waits for Apply Changes */
    { "fullscreen",         "Windowed, Borderless or Fullscreen." },
    { "@resolution",        "Window or fullscreen size." },
    { "vsync",              "Off, On, Adaptive, or VRR for G-Sync and FreeSync." },
    { "renderer",           "OpenGL, or Vulkan / Metal. Needs a restart." },
    { "hdr",                "HDR on Vulkan / Metal. Needs a restart." },
    { "hdr_paper_white",    "HUD and menu brightness in HDR, in nits." },
    { "widescreen",         "Wide shows more, Stretch stretches, 4:3 adds side bars." },
    { "n64_aa",             "N64 look and pacing." },
    { "hfov_wide",          "Horizontal field of view." },
    { "weapon_fov",         "Default: the gun keeps its normal size. Match View: it changes with your FOV." },
    { "low_res",            "3D resolution. Hardware: the N64's 240 lines. Native: your window's." },
    { "filtering",          "Texture smoothing. 3-Point is the N64's look." },
    { "anisotropy",         "Sharper textures at steep angles." },
    { "msaa",               "Smooths jagged edges." },
    { "filter_2d",          "Smooths the HUD and menus." },
    { "hd_font",            "Sharp text from the font files in Data/Textures/Base/Font." },
    { "maxfps",             "Frame rate cap. Hardware: the N64's own pacing." },
    { "@apply",             "Applies the changes on this page." },

    /* CLASSIC: what Classic Mode forces while it is on */
    { "classic_res",        "Classic Mode draws 3D at the N64's 240 lines." },
    { "classic_filter",     "Classic Mode uses N64-style 3-point texture filtering." },
    { "classic_aniso",      "Classic Mode sets anisotropy to 8x." },
    { "classic_pacing",     "Classic Mode uses the N64's own frame pacing." },
    { "classic_msaa",       "Classic Mode sets MSAA to 2x." },
    { "classic_mipmaps",    "Classic Mode turns mipmaps on." },
    { "classic_filter2d",   "Classic Mode smooths the HUD and menus." },
    { "classic_pillars",    "Classic Mode shows 4:3 with side bars." },
    { "classic_hitches",    "Classic Mode adds the N64's loading pauses." },
    { "classic_mono",       "Classic Mode plays effects in mono. Music stays stereo." },
    { "classic_n64aa",      "Classic Mode blends edges like the N64." },
    { "classic_composite",  "Classic Mode adds a composite cable look." },

    /* AUDIO */
    { "music_volume",       "Music volume." },
    { "sfx_volume",         "Sound effects volume." },
    { "stereo_pan",         "Sounds pan left and right with where they are." },
    { "mute_unfocused",     "Mutes the game when it's in the background." },
    { "mp_death_music",     "Death music when someone dies in multiplayer or Co-Op. Off keeps the match music." },

    /* CONTROL, the player pages and the rebind list */
    { "@player",            "This player's device, binds and controls." },
    { "@input_device",      "Press, then press a button on this player's device." },
    { "@rebind",            "Change this device's buttons and keys." },
    { "@page_mousekb",      "Mouse look, sensitivity and keyboard options." },
    { "@page_pad",          "Deadzones, trigger point and stick speed." },
    { "@page_gyro",         "Aim by tilting the pad. Grayed out if the pad has no gyro." },
    { "@page_haptics",      "Rumble, triggers, light and touchpad. Grayed out where the pad lacks them." },
    { "@page_mpcheats",     "Solo cheats for this match. Not saved." },
    { "@page_ctlgeneral",   "Mines, weapon cycling, crouch and background input." },
    { "@reset_binds",       "Resets every bind on this device." },

    { "@bind_mode",         "Port: PC controls with extra actions. N64: like the original controller." },
    { "@control_style",     "Rare's N64 control style for this pad." },
    { "@bind_config",       "Load a saved button layout." },
    { "@manage_config",     "Save this layout, or delete one you made." },
    { "@bind",              "Press, then a key or button to add. Del or hold to unbind." },

    /* the GAMEPLAY and AUDIO VISUAL pickers */
    { "@page_general",      "Look, aim and view." },
    { "@page_hud",          "What the HUD shows and where." },
    { "@page_portopts",     "The port's own options, plus Tweaks and Fixes." },
    { "@page_tweaks",       "Changes from the original game." },
    { "@page_fixes",        "Fixes for bugs in the original game." },
    { "@page_video",        "Display mode, resolution and picture quality." },
    { "@page_hd",           "Text drawn from your own font files." },
    { "@page_renderer",     "Widescreen, GPU Sync, renderer and HDR." },
    { "@page_audio",        "Volume and sound." },
};

/** GE_HELPAUDIT (front.c): every entry, to find lines too long for the sheet font. */
s32 portOptHelpCount(void)
{
    return (s32) (sizeof(sHelp) / sizeof(sHelp[0]));
}

const char *portOptHelpAt(s32 i, const char **key)
{
    if (i < 0 || i >= portOptHelpCount())
    {
        return NULL;
    }
    *key = sHelp[i].key;
    return sHelp[i].text;
}

/** The help line for a row's key, or NULL (no box). padN_ keys read as pad1_. */
const char *portOptHelp(const char *key)
{
    char norm[48];
    size_t i;

    if (key == NULL)
    {
        return NULL;
    }
    strncpy(norm, key, sizeof(norm) - 1);
    norm[sizeof(norm) - 1] = '\0';
    if (strncmp(norm, "pad", 3) == 0 && norm[3] >= '1' && norm[3] <= '4' && norm[4] == '_')
    {
        norm[3] = '1';
    }
    for (i = 0; i < sizeof(sHelp) / sizeof(sHelp[0]); i++)
    {
        if (strcmp(sHelp[i].key, norm) == 0)
        {
            return sHelp[i].text;
        }
    }
    return NULL;
}
