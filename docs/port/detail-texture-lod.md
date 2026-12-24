# Detail textures: the LOD fraction (2026-10-14)

## What

murkantor: Temple's walls carry "a hyper realistic texture overlay, too detailed",
and "it MAY be related to the Depot Floor issue" (bug-triage F2.5, "Depot
floors too bright", open since August). Both levels draw some surfaces in the
RDP's DETAIL texture mode (`G_TL_LOD` + `G_TD_DETAIL`): a base texture with
its mip chain (I8, tile 1 on) plus a small detail texture (IA8 32x32, tile 0),
combined in cycle 1 as `(TEXEL1 - TEXEL0) * LOD_FRACTION + TEXEL0` (combine
`009ffe4f0ebe2d12`: detail in slot 0, base in slot 1), then `* SHADE`.

fast3d never computed `LOD_FRACTION`: it fed an eyeballed constant ("very
roughly eyeballed based on the carpets in Defection", Perfect Dark) of 0.7 near
the camera rising to 1.0 by w = 1024. So every detail surface within ~10 m
carried up to 30% of the detail texture - a coarse bright speckle (GE_DETAILF=0
shows it alone).

## How (gfx_pc.cpp, the triangle emitter)

For a detail draw the fraction is now the RDP's: while the base texture is
MAGNIFIED the fraction is its texels per pixel (the detail fades in as you
close on a surface), floored at the primitive colour's min level
(`SETPRIMCOLOR m & 0x1f` / 32 - GE sets 253, so 29/32 = 0.906); minified, the
base alone (1.0). Per triangle: base-texel area over screen area at the N64's
own 240 lines (`SCREEN_HEIGHT` / the frame height, the current viewport's
size), then per vertex by depth (screen size goes as 1/w), clamped to
[min level, 1]. A triangle crossing the eye plane takes the floor. So in GE
the detail never exceeds ~9%. Non-detail LOD draws still get the old constant,
and it cannot show there: they bind one tile to both slots
(`gfx_lod_tile_offset`).

## Switches

- `GE_DETAILHACK=1` - the old eyeballed fraction (A/B).
- `GE_DETAILF=<0..1>` - force the fraction on detail draws (0 = the detail
  texture alone, 1 = the base alone).
- `GE_TEXLOGF=<frame>` - the texture log's BIND lines now carry `cc=` (the
  combine mode) and `primm=` / `priml=` (prim min level / LOD fraction).

## Honest limits

- murkantor-CONFIRMED on Temple 2026-10-14 ("That looks great!"); Depot's floor
  (F2.5) is the same draw kind, not separately eyeballed. The hardware rule is from the RDP's LOD
  logic as best recalled, not checked against a capture from a real console
  or an accurate emulator. If GE surfaces look wrong close up, compare with
  ares / angrylion before tuning.
- Per-vertex, not per-pixel: a long wall triangle gets a linear ramp in w.
- The detail tile itself (its shift / scale) was not audited - with
  GE_DETAILF=0 the speckle looks coarse for a detail texture.
- With `room_cache` on (off by default on PC) a retained room keeps the
  fraction it was captured with.

Read this when touching: gfx_pc.cpp `ge_detf`, `G_CCMUX_LOD_FRACTION`,
`gfx_lod_tile_offset`, or any "texture looks too sharp / too grainy" report.
