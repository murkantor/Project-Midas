#ifndef _PLAYER_H_
#define _PLAYER_H_
#include <ultra64.h>
#include <bondconstants.h>
#include <bondtypes.h>
#include "bondview.h"

struct player_data {
    /* 0x0 */
    s32 shot_count[7];

    /* 0x1c */
    int kill_count;

    /* 0x20 */
    int killed_gg_owner_count;

    /* 0x24 */
    int kill_counts[MAX_PLAYER_COUNT];

    /* 0x34 */
    int time_other_players_on_screen;

    /* 0x38 */
    float distance_traveled;

    /* 0x3c */
    int damage_to_backside;

    /* 0x40 */
    float body_armor_pickups;

    /* 0x44 */
    int min_time_between_kills;

    /* 0x48 */
    int max_time_between_kills;

    /* 0x4c */
    int longest_inning;

    /* 0x50 */
    s32 shortest_inning;

    /* 0x54 */
    int most_killed_one_life;

    /* 0x58 */
    int most_killed_one_time;

    /* 0x5c */
    float handicap;

    /* 0x60 */
    int flag_counter;

    /* 0x64 */
    float player_perspective_height;

    /* 0x68 */
    u8 order_out_in_yolt;

    /* 0x69 */
    u8 have_token_or_goldengun;

    /* 0x6a */
    u8 autoaim;

    /* 0x6b */
    u8 sight;

    /* 0x6c */
    int killed_civilians;
};

extern struct player *g_playerPointers[MAX_PLAYER_COUNT];

// extern struct player_data player1_player_data;
// extern struct player_data player2_player_data;
// extern struct player_data player3_player_data;
// extern struct player_data player4_player_data;

extern struct player_data g_playerPlayerData[MAX_PLAYER_COUNT];

extern struct player *g_CurrentPlayer;
extern struct player_data *g_playerPerm;
extern s32 player_num;
extern s32 random_byte;
extern PLAYER_ID array_PLAYER_IDs[MAX_PLAYER_COUNT];


void reset_play_data_ptrs(void);
void init_player_data_ptrs_construct_viewports(int playercount);
void shuffle_player_ids(void);
s32 get_nth_player_from_shuffled(PLAYER_ID id);
void set_cur_player(s32 playernum);
s32 getPlayerCount(void);
s32 portRegimeCount(void);  /* player.c: getPlayerCount for Rare's solo-vs-MP tests (a 1-seat online DM reads 2) */
s32 portCoopActive(void);   /* front.c: the Co-Op scenario is in play (docs/port/coop.md) */
s32 portSoloRegime(void);   /* player.c: getPlayerCount() == 1 that means a solo mission (not a 1-seat online Co-Op) */
s32 portMultiRegime(void);  /* player.c: !portSoloRegime() - Rare's getPlayerCount() >= 2 */
s32 portStageIsCredits(void);   /* player.c: LEVELID_CUBA as the ending, not a Multiplayer cart's arena on its number */
s32 portSeatTotal(void);    /* player.c: the seats the stage was loaded with - the bound for kill_counts sums (online the shown count can fall below it) */
s32 portModernWatchActive(void);   /* mpmenu.c: Co-Op's watch is the menu (Co-Op, or online MP's Modern Watch rule) */
s32 portViewPlayerCount(void);        /* player.c: getPlayerCount for the layout, 1 in Co-Op (full views) */
s32 portViewSlotCount(void);         /* game_viewlayout.c: getPlayerCount, or team Split's cell count */
s32 portViewSlot(void);              /* game_viewlayout.c: the pass's cell in the layout (team Split: its rank) */
s32 portPassPlayerCount(void);        /* player.c: player passes per frame, 1 in a Co-Op cutscene */
s32 portCoopFullViews(void);          /* player.c: Co-Op draws each player as a whole 1P frame */
s32 portCoopCutsceneActive(void);     /* bondview2.c: a Co-Op cutscene owns the screen */
s32 portCoopOwnerCutscene(void);      /* bondview2.c: ...one with a single owner (an exit cinematic, not the intro) */
void portCoopCutsceneOwnerFirst(void);
s32 portCoopPlayerChar(s32 player);   /* front.c: Co-Op player's profile character, -1 = the mission's Bond */
void portCoopCharModel(s32 c, s32 *body, s32 *head);   /* front.c: mp_chr_setup[c]'s body and head */
f32 portCoopPlayerPov(s32 player);    /* front.c: that player's eye height */
void set_cur_player_screen_size(u32 width, u32 height);
void set_cur_player_viewport_size(u32 ulx, u32 uly);


s32 get_cur_playernum(void);
void set_cur_player_fovy(f32 fovy);
s32 getPlayerPointerIndex( PropRecord* prop);
void set_cur_player_aspect(f32 aspect);
void initBONDdataforPlayer(s32 player_num);
s32 get_player_position_in_shuffled(s32 current_player_num);
void sub_GAME_7F09B368(enum GUNHAND hand);
void sub_GAME_7F09B398(enum GUNHAND hand);

#endif
