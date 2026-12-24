#ifndef HARNESS_GAME_H
#define HARNESS_GAME_H

/* The in-level test harnesses (port/src/harness_*.c) and the one-line hooks
 * that call them from src/game: env-driven drivers and audits, none of them
 * reachable from midas.ini. */


extern s32 g_PortCheatCountdown ;
extern s32 g_PortEquipCountdown ;
extern s32 g_PortSpawnWepCountdown ;

void portEquipTick(void);
void portCheatTick(void);
void portCheatApplyLoadTimeSafe(void);
void portDualZmgTick(void);
void portSpawnWepTrace(void);
void portSpawnWeaponTick(void);
void portDebugPosApply(void);
void portGotoTick(void);
void portHarnessPassTick(void);
void portMineTestTick(void);   /* GE_MINETEST, each player's tick (bondview2.c) */


void portLintSetup(void);
void portPropDump(void);


/* bg.c: the rooms drawn this frame (its length differs by region; the audit only indexes it) */
extern s_bound_info dword_CODE_bss_8007FFA0[];

extern s32 g_BgNumberOfRoomsDrawn ;

s32 portRoomAuditEnabled(void);
u32 portRoomAuditGetFrame(void);
void portRoomAuditOnLoad(s32 roomID, u8 *data, s32 allocsize, s32 used, s32 cachedwas);
void portRoomAuditOnFree(s32 roomID);

#endif /* HARNESS_GAME_H */
