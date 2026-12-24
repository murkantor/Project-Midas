#ifndef _MP_WATCH_H_
#define _MP_WATCH_H_
#include <ultra64.h>

typedef enum TEXTCOLORS {
    GREEN_NORMAL=0,
    GREEN_HIGHLIGHT,
    RED_NORMAL,
    RED_HIGHLIGHT,
    BLUE_NORMAL,
    BLUE_HIGHLIGHT,
    TEAMGREEN_NORMAL,  /* PORT: four teams (GREEN_ is the no-teams look) */
    TEAMGREEN_HIGHLIGHT,
    GOLD_NORMAL,
    GOLD_HIGHLIGHT
} TEXTCOLORS;

struct AwardMetrics {
	s32 num_shots;                    // 0x00
	s32 num_headshots;                // 0x04
	s32 num_kills;                    // 0x08
	s32 num_deaths;                   // 0x0c
	s32 num_suicides;                 // 0x10
	f32 ks_ratio;                     // 0x14
	f32 kd_ratio;                     // 0x18
	s32 damage_to_backside;           // 0x1c
	s32 time_other_players_on_screen; // 0x20
	f32 avg_km_per_hour;              // 0x24
	f32 body_armor_pickups;           // 0x28
	u32 awards;                       // 0x2c
	s32 longest_inning;               // 0x30
	s32 shortest_inning;              // 0x34
};

extern s32 g_stopPlayFlag;
extern s32 g_gameOverFlag;

void mpwatchUnpauseGame(void);
Gfx *display_text_for_playerdata_on_MP_menu(Gfx *gdl, s32 x, s32 y, s32 points, TEXTCOLORS text_color);

s32 checkGamePaused(void);

void mpCalculateAwards(bool gameoverdelay);
s32 get_points_for_mp_player(s32 arg0);
void mpwatchSetStopPlayFlag(void);
Gfx * mp_watch_menu_display(Gfx *arg0);
s32 disablePlayerActionsWhenPausedOrInMpMenu(void);
s32 mpwatchShouldDisplayGauges(void);
extern f32 g_portCoopWatchArm[MAX_PLAYER_COUNT];   /* CO-OP WATCH ARM: each body's bond_watch frame */
#define PORT_COOP_ARM_TOP 20.0f      /* ...0 down, this when the wrist is up */
s32 portCoopWatchUp(void);
void portCoopWatchOpen(f32 *sx, f32 *sy);

#endif
