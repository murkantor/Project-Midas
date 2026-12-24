#ifndef GAME_MPWEAPON_H
#define GAME_MPWEAPON_H

/* What port/src/game_mpweapon.c shares with src/game/mp_weapon.c (included
 * after mp_weapon.h). */

/* Custom weapon sets: PORT_MP_WEAPONSET_CUSTOM (one past Rare's fourteen) uses these eight slots,
 * filled from a saved .gewset file (port_wsets.c), with each weapon's other
 * slot data copied from the first Rare set that has it. */
#define PORT_MP_WEAPONSET_CUSTOM 14
#define PORT_MP_CATALOG_MAX 40

/* Random and Random Set weapon options. Both are rolled once per match into
 * mp_weapon_set_roll by portMpWeaponRoll (called from lvInit before
 * proplvreset2 places the weapon pads), using a private RNG so demos and seeded
 * runs are unaffected.
 *   Random      8 different weapons from the catalog (no Slappers), in the
 *               game's weapon order (so spawn-with-weapon gives slot 1, the weakest),
 *               at most one throwable explosive and one launcher (portMpWeaponRollRandom)
 *   Random Set  one of Rare's fourteen sets or a saved custom set, equally likely */
#define PORT_MP_WEAPONSET_RANDOM  15
#define PORT_MP_WEAPONSET_RANDSET 16

extern struct s_mp_weapon_set_text mp_weapon_set_text_table[14] ;
extern s32 mp_weapon_set ;
extern struct s_mp_weapon_set mp_weapon_set_custom[8];
extern struct s_mp_weapon_set mp_weapon_set_roll[8];

#endif /* GAME_MPWEAPON_H */
