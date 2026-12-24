#ifndef PORT_SPECINPUT_H
#define PORT_SPECINPUT_H
/* A seatless machine's own devices, read raw (input_pc.c portInputSpecRead):
 * a spectator / a demo's viewer plays no seat, so its modern pad and its
 * keyboard + mouse drive the spectator menu, the views and the free camera
 * (src/game/specmenu.c) instead of an emulated N64 pad - the port's modern
 * binds put A / B / the bumpers / the D-pad on game ACTIONS, which a
 * spectator never receives. Headless: a weak stub reads nothing. */
#include <ultra64.h>

/* modern pad buttons (SPECPAD_*), player 1's pad when it is port-driven */
#define SPECPAD_A      0x0001
#define SPECPAD_B      0x0002
#define SPECPAD_X      0x0004
#define SPECPAD_Y      0x0008
#define SPECPAD_LB     0x0010
#define SPECPAD_RB     0x0020
#define SPECPAD_BACK   0x0040
#define SPECPAD_START  0x0080
#define SPECPAD_LS     0x0100
#define SPECPAD_RS     0x0200
#define SPECPAD_DUP    0x0400
#define SPECPAD_DDOWN  0x0800
#define SPECPAD_DLEFT  0x1000
#define SPECPAD_DRIGHT 0x2000
#define SPECPAD_ANY    0x8000   /* a port-driven pad is there at all */

/* keys (SPECKEY_*) */
#define SPECKEY_W      0x00000001
#define SPECKEY_A      0x00000002
#define SPECKEY_S      0x00000004
#define SPECKEY_D      0x00000008
#define SPECKEY_Q      0x00000010
#define SPECKEY_E      0x00000020
#define SPECKEY_SPACE  0x00000040
#define SPECKEY_CTRL   0x00000080
#define SPECKEY_SHIFT  0x00000100
#define SPECKEY_TAB    0x00000200
#define SPECKEY_ENTER  0x00000400
#define SPECKEY_ESC    0x00000800
#define SPECKEY_BACK   0x00001000
#define SPECKEY_UP     0x00002000
#define SPECKEY_DOWN   0x00004000
#define SPECKEY_LEFT   0x00008000
#define SPECKEY_RIGHT  0x00010000
#define SPECKEY_P      0x00020000
#define SPECKEY_H      0x00040000
#define SPECKEY_C      0x00080000
#define SPECKEY_V      0x00100000
#define SPECKEY_LBRACKET 0x00200000
#define SPECKEY_RBRACKET 0x00400000
#define SPECKEY_COMMA  0x00800000
#define SPECKEY_PERIOD 0x01000000

/* axes: [0] LX [1] LY (up +) [2] RX [3] RY (up +), -1..1 after a dead zone;
 * [4] LT [5] RT 0..1. Mouse: this tick's look in degrees (the player's
 * mouse sensitivity applied; +x right, +y down). */
void portInputSpecRead(u32 *pad, f32 axes[6], u32 *keys, f32 *mdx, f32 *mdy);

#endif
