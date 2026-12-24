#include <ultra64.h>
#include "model.h"

//uncomment when actor is worked on
//#include "chr.h"
/* chr.c's function: declared as one (not a data symbol) so -flto can merge
 * the TUs; the s32 is the same truncated address as before */
extern void get_ptr_allocated_block_for_vertices(int param_1);

void init_weapon_animation_groups_maybe(void) {
    set_vtxallocator((s32) get_ptr_allocated_block_for_vertices);
    initWeaponAnimGroups();
}
