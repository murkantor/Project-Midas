/**
 * The arena a split frame's 2nd.. ticks allocate their vertices and matrices
 * in ([net] d3_model item 2; src/game/dyn.c has the rules). It lives in a
 * port object, not in dyn.c: game-code statics are part of the Windows soft
 * reset's snapshot (scripts/port/gen_softreset_ranges.py), and 4 MB of
 * per-frame scratch has no place there - nothing reads it across a reset
 * (a reset happens at the top of a frame, the stage that follows renders its
 * first tick in the stage's own half before any tick uses this again).
 */
#include <ultra64.h>
#include "port_dynsub.h"

u8 g_PortDynSub[2][PORT_DYN_SUB_BYTES];
