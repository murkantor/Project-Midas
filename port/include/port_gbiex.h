#ifndef PORT_GBIEX_H
#define PORT_GBIEX_H

/* The renderer's extension opcodes that game code writes into display lists
 * (a command's w0 >> 24), by name. C-safe, no dependencies beyond u32 and
 * Gfx. port/fast3d/gbiex_compat.h is the renderer's side of the same list and
 * says what each word carries; the values here must match it (each is
 * #ifndef-guarded so a file may include both). */

#ifndef G_DXLU_NEWVIEW_EXT
#define G_DXLU_NEWVIEW_EXT  0x46 /* a player's world render begins */
#endif
#ifndef G_DXLU_WORLDEND_EXT
#define G_DXLU_WORLDEND_EXT 0x47 /* world done: flush sorted XLU before the gun */
#endif
#ifndef G_MIRRORPILLAR_EXT
#define G_MIRRORPILLAR_EXT  0x48 /* w1 != 0: mirror this overlay into the wide side bands */
#endif
#ifndef G_DXLU_GROUP_EXT
#define G_DXLU_GROUP_EXT    0x49 /* w1 = 1 / 2 / 3 begin a sort group, 0 end */
#endif
#ifndef G_SUBSCREEN_EXT
#define G_SUBSCREEN_EXT     0x4b /* w1 = (layout players << 8) | slot, 0 = whole window */
#endif
#ifndef G_HUDSCALE_EXT
#define G_HUDSCALE_EXT      0x4d /* w0 low 16 = scale (8.8), w1 = pivot x << 16 | y */
#endif
#ifndef G_RECTDEPTH_EXT
#define G_RECTDEPTH_EXT     0x4e /* w0 bit 0 = on, w1 = float bits of an NDC depth */
#endif
#ifndef G_RECTSHIFT_EXT
#define G_RECTSHIFT_EXT     0x4f /* w1 = dx << 16 | dy; 0, 0 ends it */
#endif
#ifndef G_XRAY_EXT
#define G_XRAY_EXT          0x50 /* w0 bit 0 = on, w1 = RGBA tint */
#endif
#ifndef G_RUNRANGE_EXT
#define G_RUNRANGE_EXT      0x51 /* run w0 low 24 = n commands from w1 */
#endif

/* w0 of an extension command with nothing in its low 24 bits */
#define PORT_GBIEX_W0(op) ((u32) (op) << 24)

/* Mark a run of translucent triangles whose submission order is their
 * layering, so the renderer's depth sort keeps it intact. Mode 1 sorts the
 * group as one unit at its mean depth; mode 2 draws it after the rest of the
 * sorted set; 0 ends the group. Modes 8 (begin) / 9 (end) are a separate
 * bracket, not a group: translucent triangles inside keep the plain sorted
 * draw - their opaque texels are not handed to the depth buffer (a glass prop
 * with bullet holes glued to its pane, propobj.c). */
#define PORT_DXLU_GROUP(gdl, mode) do { (gdl)->words.w0 = PORT_GBIEX_W0(G_DXLU_GROUP_EXT); (gdl)->words.w1 = (mode); (gdl)++; } while (0)

/* Mirror the overlay that follows into the wide side bands, giving
 * | mirrored | native | mirrored |; on = 0 ends it. */
#define PORT_MIRROR_PILLARS(gdl, on) do { (gdl)->words.w0 = PORT_GBIEX_W0(G_MIRRORPILLAR_EXT); (gdl)->words.w1 = (on); (gdl)++; } while (0)

#endif /* PORT_GBIEX_H */
