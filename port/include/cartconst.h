#ifndef _PORT_CARTCONST_H_
#define _PORT_CARTCONST_H_

#include <ultra64.h>

/* CONSTANTS THIS CART'S CODE HOLDS (port/src/cartconst.c,
 * docs/port/cart-code.md Part 3). The port runs the decompiled C, so a mod
 * that re-points a constant in the game's code - an item id compared, a
 * level index, a timer, a float - is not seen unless the C reads it off the
 * cart. Each site below is one MIPS instruction of the STOCK game code
 * (its address and its stock word, compiled in), read at every cart load:
 * when the cart's word is still that instruction with only the 16-bit
 * immediate changed, the cart's value is used; anything else (stock word,
 * rewritten code, a value outside the site's bounds) = the stock value.
 * The stock word is compiled in, so a machine without the stock cart
 * decides exactly like one with it (netplay: every machine runs the same
 * cart, so every machine reads the same values).
 *
 * X(id, vaddr, stock word, kind, lo, hi, group, what)
 *   kind  CKK_SIMM  addiu/slti/li: the sign-extended immediate
 *         CKK_UIMM  ori/andi/sltiu: the zero-extended immediate
 *         CKK_HI    lui: the immediate << 16 (a float's high half)
 *         CKK_BRSENSE a beq/bne: 1 = the stock sense, 0 = flipped (same
 *                   registers and target, beq <-> bne / beql <-> bnel),
 *                   2 = always taken (the cart's `b` to the same target);
 *                   a site lists hi = 2 to accept that
 *         CKK_ADJ   `addiu rt, rt, imm`: the immediate; a word that no
 *                   longer writes rt at all (the cart dropped the
 *                   adjustment) = 0
 *         CKK_LI    a stock computation the cart replaced by `li rt, imm`
 *                   (same destination register): the immediate; the stock
 *                   value is CK_NONE ("run the C as compiled")
 *         CKK_SKIPS the cart replaced the instruction by an unconditional
 *                   branch forward (the code that starts here is skipped):
 *                   1; the stock value is 0
 *   lo, hi  the value must lie inside, else the stock value
 *   group   sites with the same non-zero group are one constant the
 *           compiler emitted twice: they must agree, else all stock
 */
enum cartconst_kind { CKK_SIMM, CKK_UIMM, CKK_HI, CKK_BRSENSE, CKK_ADJ, CKK_LI, CKK_SKIPS };
#define CK_NONE ((s32) 0x80000000) /* a CKK_LI site the cart left alone */

#define CARTCONST_LIST(X) \
    /* item 4: get_debug_enable_all_levels_flag - `lw v0, debug flag` patched to `li v0, N` (every level open) */ \
    X(CK_ALL_LEVELS_FLAG,   0x7F091014u, 0x8C426FB4u, CKK_LI,   0, 1, 0, "get_debug_enable_all_levels_flag: the flag returned (li v0)") \
    /* item 9: interface_menu07_missionsel - `addu t6,s5,s4` (the folder under the cursor) patched to `li t6, N` */ \
    X(CK_MISSIONSEL_FOLDER, 0x7F00E0ECu, 0x02B47021u, CKK_LI,   0, 19, 0, "interface_menu07_missionsel: the highlighted mission folder (li t6)") \
    /* interface_menu0D_missioncomplete's NEXT tab: the mission whose NEXT runs the credits stage (stock Cradle, \
     * `li at,17 ; bnel v0,at`), and the first mission whose NEXT returns to mission select (stock Aztec, \
     * `slti at,v0,18` in the bnel's delay slot) - a short campaign moves both onto its own last mission */ \
    X(CK_MISSIONEND_CREDITS, 0x7F0168BCu, 0x24010011u, CKK_SIMM, 0, 0x7FFF, 0, "interface_menu0D_missioncomplete: NEXT after this mission runs the credits (li at)") \
    X(CK_MISSIONEND_LAST,   0x7F0168D4u, 0x28410012u, CKK_SIMM, 0, 0x7FFF, 0, "interface_menu0D_missioncomplete: NEXT from this mission on returns to mission select (slti)") \
    /* item 15: sub_GAME_7F0B8D78 - the Dam lake room's draw-order hack runs on this level index */ \
    X(CK_DAM_LAKE_LEVEL,    0x7F0B8D84u, 0x2401000Du, CKK_SIMM, 0, 0x7FFF, 0, "sub_GAME_7F0B8D78: the level index of the lake-first hack") \
    /* chrlvTickDead: frames a corpse fades before it is removed (both sites) */ \
    X(CK_CORPSE_FRAMES_A,   0x7F02B788u, 0x2403005Au, CKK_SIMM, 1, 0x7FFF, 1, "chrlvTickDead: corpse fade frames (li v1)") \
    X(CK_CORPSE_FRAMES_B,   0x7F02B790u, 0x29E1005Au, CKK_SIMM, 1, 0x7FFF, 1, "chrlvTickDead: corpse fade frames (slti)") \
    /* fileGetIsCheatUnlocked: cheats below this id are save-file unlock bits */ \
    X(CK_CHEAT_SAVE_BITS,   0x7F01DD24u, 0x28A10014u, CKK_SIMM, 0, 24, 0, "fileGetIsCheatUnlocked: cheat ids with a save bit (slti)") \
    /* do_extended_cast_display(FALSE): the first character of the short cast parade */ \
    X(CK_CAST_SHORT_FIRST,  0x7F018688u, 0x240E0001u, CKK_SIMM, 0, 0x7FFF, 0, "do_extended_cast_display: first cast index of the short parade") \
    /* interface_menu18_displaycast: the solo stage the cursor is set to after the extended parade */ \
    X(CK_CAST_END_STAGE,    0x7F0192C4u, 0x24040011u, CKK_SIMM, 0, 0x7FFF, 0, "interface_menu18_displaycast: set_cursor_to_stage_solo after the parade") \
    /* cheatButtonHandleCheatsTurnedOn CHEAT_2X_HEALTH: actual_health (a float's high half) */ \
    X(CK_CHEAT_2XHEALTH_HI, 0x7F091D9Cu, 0x3C014000u, CKK_HI, (s32) 0x80000000, 0x7FFFFFFF, 0, "cheatButtonHandleCheatsTurnedOn: 2x health's actual_health (lui)") \
    X(CK_CHEAT_2XARMOR_HI,  0x7F091E14u, 0x3C014000u, CKK_HI, (s32) 0x80000000, 0x7FFFFFFF, 0, "cheatButtonHandleCheatsTurnedOn: 2x armor's actual_armor (lui)") \
    X(CK_CHEAT_TINYBOND_HI, 0x7F091F98u, 0x3C013F00u, CKK_HI, (s32) 0x80000000, 0x7FFFFFFF, 0, "cheatButtonHandleCheatsTurnedOn: tiny Bond's height / scale factor, solo (lui)") \
    /* chrTick: the heads with a head-hat offset row, and the row of a head (headnum + adj) */ \
    X(CK_HEADHAT_LO,        0x7F0215C8u, 0x2841002Au, CKK_SIMM, 0, 255, 0, "chrTick: first head with a head-hat row (slti)") \
    X(CK_HEADHAT_HI,        0x7F0215D0u, 0x28410046u, CKK_SIMM, 1, 256, 0, "chrTick: head-hat rows end before this head (slti)") \
    X(CK_HEADHAT_ADJ,       0x7F021614u, 0x2484FFD6u, CKK_ADJ, -255, 0, 0, "chrTick: head number -> head-hat row (addiu a0,a0)") \
    /* item 6: gunUpdateAndFire's item compares (gunfire.c), every one of them */ \
    X(CK_GUNF_OFS_ROCKET,   0x7F060540u, 0x24010019u, CKK_SIMM, -32768, 32767, 0, "gunUpdateAndFire: gun offset - rocket launcher") \
    X(CK_GUNF_OFS_TRIGGER,  0x7F06056Cu, 0x2401001Eu, CKK_SIMM, -32768, 32767, 0, "gunUpdateAndFire: gun offset - detonator") \
    X(CK_GUNF_OFS_WLASER,   0x7F060574u, 0x24010017u, CKK_SIMM, -32768, 32767, 0, "gunUpdateAndFire: gun offset - watch laser") \
    X(CK_GUNF_OFS_ROCKET2,  0x7F0605A0u, 0x24010019u, CKK_SIMM, -32768, 32767, 0, "gunUpdateAndFire: gun offset - rocket launcher (wide screen)") \
    X(CK_GUNF_OFS_TASER,    0x7F06061Cu, 0x2401001Fu, CKK_SIMM, -32768, 32767, 0, "gunUpdateAndFire: gun offset - taser") \
    X(CK_GUNF_ROT_TRIGGER,  0x7F060964u, 0x2401001Eu, CKK_SIMM, -32768, 32767, 0, "gunUpdateAndFire: gun rotation - detonator") \
    X(CK_GUNF_ROT_WLASER,   0x7F06096Cu, 0x24010017u, CKK_SIMM, -32768, 32767, 0, "gunUpdateAndFire: gun rotation - watch laser") \
    X(CK_GUNF_ROT_TASER,    0x7F0609B4u, 0x2401001Fu, CKK_SIMM, -32768, 32767, 0, "gunUpdateAndFire: gun rotation - taser") \
    X(CK_GUNF_ROT_FIST,     0x7F0609FCu, 0x24010001u, CKK_SIMM, -32768, 32767, 0, "gunUpdateAndFire: gun rotation - fist ...") \
    X(CK_GUNF_ROT_FISTWITH, 0x7F060A0Cu, 0x24010011u, CKK_SIMM, -32768, 32767, 0, "gunUpdateAndFire: ... while holding the sniper rifle") \
    X(CK_GUNF_CYL_RUGER,    0x7F060E04u, 0x24010012u, CKK_SIMM, -32768, 32767, 0, "gunUpdateAndFire: revolver cylinder - the cougar magnum") \
    X(CK_GUNF_CYL_RUGER_EQ, 0x7F060E1Cu, 0x17210021u, CKK_BRSENSE, 0, 1, 0, "gunUpdateAndFire: revolver cylinder - item == (1) or != (0) that") \
    X(CK_GUNF_ATT_ROCKET,   0x7F0617D8u, 0x24010019u, CKK_SIMM, -32768, 32767, 0, "gunUpdateAndFire: the attached rocket (rocket launcher)") \
    X(CK_GUNF_FIRE_GL,      0x7F061814u, 0x24010018u, CKK_SIMM, -32768, 32767, 0, "gunUpdateAndFire: fires a grenade-launcher round") \
    X(CK_GUNF_FIRE_GRENADE, 0x7F061820u, 0x2401001Au, CKK_SIMM, -32768, 32767, 2, "gunUpdateAndFire: throws a grenade") \
    X(CK_GUNF_FIRE_GRENADE2,0x7F061834u, 0x2401001Au, CKK_SIMM, -32768, 32767, 2, "gunUpdateAndFire: throws a grenade (2nd load)") \
    X(CK_GUNF_FIRE_ROCKET,  0x7F061850u, 0x24010019u, CKK_SIMM, -32768, 32767, 0, "gunUpdateAndFire: fires a rocket") \
    X(CK_GUNF_FIRE_TKNIFE,  0x7F06186Cu, 0x24010003u, CKK_SIMM, -32768, 32767, 0, "gunUpdateAndFire: throws a knife") \
    X(CK_GUNF_THROW_REMOTE, 0x7F061888u, 0x2401001Du, CKK_SIMM, -32768, 32767, 0, "gunUpdateAndFire: thrown - remote mine") \
    X(CK_GUNF_THROW_PROX,   0x7F061890u, 0x2401001Cu, CKK_SIMM, -32768, 32767, 0, "gunUpdateAndFire: thrown - proximity mine") \
    X(CK_GUNF_THROW_TIMED,  0x7F061898u, 0x2401001Bu, CKK_SIMM, -32768, 32767, 0, "gunUpdateAndFire: thrown - timed mine") \
    X(CK_GUNF_THROW_BOMBCASE,0x7F0618A0u,0x24010021u, CKK_SIMM, -32768, 32767, 0, "gunUpdateAndFire: thrown - bomb case") \
    X(CK_GUNF_THROW_BUG,    0x7F0618A8u, 0x2401002Fu, CKK_SIMM, -32768, 32767, 0, "gunUpdateAndFire: thrown - bug") \
    X(CK_GUNF_THROW_MICROCAM,0x7F0618B0u,0x24010030u, CKK_SIMM, -32768, 32767, 0, "gunUpdateAndFire: thrown - micro camera") \
    X(CK_GUNF_THROW_GEKEY,  0x7F0618B8u, 0x2401003Du, CKK_SIMM, -32768, 32767, 0, "gunUpdateAndFire: thrown - GoldenEye key") \
    X(CK_GUNF_THROW_PLASTIQUE,0x7F0618C0u,0x24010022u,CKK_SIMM, -32768, 32767, 0, "gunUpdateAndFire: thrown - plastique") \
    X(CK_GUNF_FIRE_FLARE,   0x7F0618DCu, 0x24010023u, CKK_SIMM, -32768, 32767, 0, "gunUpdateAndFire: fires like the flare pistol") \
    X(CK_GUNF_FIRE_PITON,   0x7F0618F8u, 0x24010024u, CKK_SIMM, -32768, 32767, 0, "gunUpdateAndFire: fires like the piton gun") \
    /* gunTickHandState's item compares (gunfire.c): the watch laser's fire sounds (one compare, three loads) and the taser's recoil */ \
    X(CK_GTHS_SND_WLASER_A, 0x7F0653D8u, 0x24010017u, CKK_SIMM, -32768, 32767, 3, "gunTickHandState: fire sounds - watch laser") \
    X(CK_GTHS_SND_WLASER_B, 0x7F065430u, 0x24010017u, CKK_SIMM, -32768, 32767, 3, "gunTickHandState: fire sounds - watch laser (2nd load)") \
    X(CK_GTHS_SND_WLASER_C, 0x7F0654A8u, 0x24010017u, CKK_SIMM, -32768, 32767, 3, "gunTickHandState: fire sounds - watch laser (3rd load)") \
    X(CK_GTHS_RECOIL_TASER, 0x7F065554u, 0x2401001Fu, CKK_SIMM, -32768, 32767, 0, "gunTickHandState: recoil - taser")     /* an ammo crate's slot 2 (AMMO_9MM_2) is collected as 9mm: `bne v0,at,+2` skips the fold for every other      * slot. A cart that gives slot 2 an ammo pool of its own makes the branch unconditional at both sites      * (Tournament Edition: its rifles take type 2) - then nothing is folded */     X(CK_AMMO2_FOLD_GIVE,   0x7F050348u, 0x14410002u, CKK_BRSENSE, 0, 2, 0, "ammo crate collected: slot 2 counts as 9mm (bne) / as its own type (b)")     X(CK_AMMO2_FOLD_FULL,   0x7F0509C0u, 0x14410002u, CKK_BRSENSE, 0, 2, 0, "ammo crate collectable test: slot 2 counts as 9mm (bne) / as its own type (b)") \
    /* chr numbers: init_guards starts the numbers given to spawned chrs (a player's body, a script's spawn) at 5000, \
     * and chrResolveId reads six ids as "special" (F8 Bond .. FD self). A cart whose scripts name the players by \
     * number moves both: Tournament Edition numbers spawns from 249 (the four players are chrs F9..FC) and moves \
     * clone / see-shot / see-die / preset down to F4..F7, out of their way. A compare's constant is emitted twice. */ \
    X(CK_CHR_FIRST_SPAWN_ID,0x7F000E4Cu, 0x240E1388u, CKK_SIMM, 0, 0x7FFF, 0, "init_guards: the first number given to a spawned chr (li t6)") \
    X(CK_CHRID_SEE_SHOT,    0x7F032FACu, 0x240100FAu, CKK_SIMM, 0, 255, 0, "chrResolveId: the id that means the chr I saw shot") \
    X(CK_CHRID_SEE_DIE_A,   0x7F032FB4u, 0x240100FBu, CKK_SIMM, 0, 255, 4, "chrResolveId: the id that means the chr I saw die") \
    X(CK_CHRID_SEE_DIE_B,   0x7F032FC0u, 0x240100FBu, CKK_SIMM, 0, 255, 4, "chrResolveId: the id that means the chr I saw die (2nd load)") \
    X(CK_CHRID_PRESET_A,    0x7F032FC8u, 0x240100FCu, CKK_SIMM, 0, 255, 5, "chrResolveId: the id that means my preset chr") \
    X(CK_CHRID_PRESET_B,    0x7F032FD4u, 0x240100FCu, CKK_SIMM, 0, 255, 5, "chrResolveId: the id that means my preset chr (2nd load)") \
    X(CK_CHRID_CLONE_A,     0x7F032FF0u, 0x240100F9u, CKK_SIMM, 0, 255, 6, "chrResolveId: the id that means my clone") \
    X(CK_CHRID_CLONE_B,     0x7F032FFCu, 0x240100F9u, CKK_SIMM, 0, 255, 6, "chrResolveId: the id that means my clone (2nd load)") \
    /* the mode select (front.c menu06): a multiplayer-only cart takes the Solo Missions row out. Tournament Edition \
     * opens the page with the cursor on row 1 (`move a0,zero` -> `li a0,1` before setCursorPOSforMode), sends the \
     * "fewer than two pads" branch past the Solo block to the tail of the function (`bne at,zero,+0x10` -> `+0x1C`; \
     * the cursor-height test before it is gone, so the whole page is the Multiplayer row), and branches over the \
     * "1." and the label of the row in the constructor */ \
    X(CK_MODESEL_START_ROW, 0x7F00C338u, 0x00002025u, CKK_LI,   0, 2, 0, "file select -> mode select: the row the cursor starts on (li a0)") \
    X(CK_MODESEL_FEWPADS_TO,0x7F00D4A8u, 0x14200010u, CKK_SIMM, 0x10, 0x1C, 0, "mode select: with fewer than two pads, branch to the Solo row (+16) / past it (+28)") \
    X(CK_MODESEL_SOLO_LABEL,0x7F00D85Cu, 0x240E0096u, CKK_SKIPS, 0, 1, 0, "mode select: the Solo Missions row is drawn (0) / branched over (1)") \
    /* end */

#define CK_X_ENUM(id, va, w, kind, lo, hi, grp, what) id,
enum cartconst_id {
    CARTCONST_LIST(CK_X_ENUM)
    CK_COUNT
};
#undef CK_X_ENUM

/* the value at each site for the loaded cart (the stock value before the
 * first load and wherever the cart's word does not decode) */
extern s32 g_CartConst[CK_COUNT];
#define CARTK(id) (g_CartConst[id])
/* in game code: CART_K(id, the stock constant) - the stock constant names the site */
#define CART_K(id, stock) (g_CartConst[id])

/* romdata.c romdataServe, after the census: read every site off the cart
 * (logged once per cart for each value that differs from stock), then the
 * table-shaped readers below */
void portCartConstServe(void);

/* 1 when this cart has no Solo Missions row on its mode select (CK_MODESEL_*:
 * both the input site and the draw site say so) - a multiplayer-only cart.
 * front.c gives the page to Multiplayer, and nothing that leads to a mission
 * (the Co-Operative Mission scenario) can be picked. */
s32 portCartNoSolo(void);

/* prop.c's armour case: 1 while an option of this cart's own leaves the body
 * armour out of the level (cartconst.c ckArmourCheatServe) */
s32 portCartArmourOff(void);

/* interface_menu07_missionsel (front.c): the highlighted mission folder after
 * this cart's own rule. A short campaign (TND64, Compilation Pack, Janus,
 * K7, ...) replaces the store of the highlight (7F00E0F0) with a jump to a
 * loop `while (h >= N) h -= S` (the folders past its last mission stay
 * unselectable); decoded by instruction pattern at every cart load. `h`
 * unchanged on the stock cart and wherever the site holds anything else. */
s32 portMissionSelClamp(s32 h);

/* getPropForHeldItem (player.c): 1 and *prop when this cart's jump table
 * maps `item` to another prop than the compiled switch, else 0 */
s32 portCartPropForItem(s32 item, s32 *prop);

/* gunUpdateAndFire's firing switch (gunfire.c): 1 = the bullet-beam case,
 * 2 = the laser case, 0 = neither - this cart's jump table */
s32 portCartGunFireCase(s32 item);

/* item switches the game code compiles to a jump table (cartconst.c
 * ckItemSwitchServe): the value to switch on so the compiled case is the one
 * THIS cart's table jumps to for `item` - `item` itself on the stock cart and
 * wherever the cart kept the stock entry. Case bodies keep the real item. */
enum cartItemSwitch {
    CKSW_GUN_PRESS,     /* gunTickHandState: trigger press -> fire / place / throw / use */
    CKSW_GUN_FIRE,      /* gunTickHandState: the firing state - semi / automatic / knife / taser */
    CKSW_GUN_PICKUPSND, /* gunTickHandState: the draw sound */
    CKSW_GUN_COCKSND,   /* gunTickHandState: the reload cock sound */
    CKSW_PICKUP_TEXT,   /* generate_language_specific_text_for_weapon: "Picked up a ..." */
    CKSW_GUARD_TRACER,  /* chrlvFireWeaponRelated: does a guard's shot draw a tracer beam */
    CKSW_COUNT
};
s32 portCartItemSwitch(s32 sw, s32 item);
#define CART_ITEMSW(sw, item) portCartItemSwitch((sw), (item))

/* switches on the AMMO TYPE whose cases a cart edits (cartconst.c ckAmmoServe): 1 = *value is this
 * cart's answer for `type` - which 0 rounds in a picked-up weapon, 1 rounds in a magazine, 2 the
 * ammo word's text id (0 = none). 0 = the compiled switch stands. */
s32 portCartAmmoSwitch(s32 which, s32 type, s32 *value);
/* the third ammo type that reads plain "ammo" beside 9mm and 9mm_2 (Rare: 3) */
s32 portCartAmmoPlainType(void);

/* chrTick (chr.c): row `row` (6 x struct headHat) of the head-hat table -
 * the compiled array, or the cart's longer one when its code indexes every
 * head (CK_HEADHAT_*) */
void *portHeadHatRow(s32 row);

/* the stage memory sizes (boss.c / dyn.c / initmttex.c): select the cart's
 * string for the stage being loaded (bossMainloop's lookup), then raise each
 * pool to the cart's size when it asks for more than the port gives */
const char *portStageMemSelect(s32 stagenum, s32 mp, const char *compiled);
s32 portStageMemFloor(const char *key, s32 bytes);

/* file2.c / port_save.c, right after `save_data x = BLANKSAVEDATA`: this
 * cart's own new-save template over it, when it has one */
void portBlankSaveApply(void *save);

/* the watch / HUD text colours (options.c, mpmenu.c, gunfire.c): this
 * cart's colour for the stock 0x00FF00B0 / 0xA0FFA0F0, else `stock` */
u32 portWatchColour(u32 stock);
#define WATCHCOL(c) portWatchColour(c)

#endif
