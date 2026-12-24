# Sky and water: the divide moved to the fragment shader

Written 2026-09-19 (murkantor: "with mission with fog, the game feels very
slightly less responsive and has more screen tearing"). Read when touching
`gfx_rdp_triangle` (`port/fast3d/gfx_pc.cpp`), the texcoord emit in
`gfx_sp_tri1`, the GL shader generator's texcoord block
(`port/fast3d/gfx_opengl.cpp`), or `src/game/sky.c`'s RDP emitters.

Shipped in `70346b84` (2026-09-19, on `origin/menu-overhaul`). That commit
carries the whole menu-overhaul batch and its message never names the sky,
so this work is invisible in `git log` - find it with
`git log -S"GE_SKY_PIXDIV" --all`, and read the per-file summary attached to
it as a git note: `git log --notes 70346b84`.

## What

`sky.c` draws the sky and the water as raw RDP triangle commands whose
texture planes are S/W, T/W and 1/W; the RDP divides per pixel. The port
used to approximate that divide on the CPU: every fan triangle was cut into
an NxN grid (N 6..40 by the triangle's 1/W range, x a zoom boost up to 96)
and every cell went through `emit_vertex` three times and the whole
`gfx_sp_tri1` path. It was not the fog that made fog missions heavy - it
was the sky they all have:

| Dam spawn, murkantor's ini (120/120, vsync 0) | tris / frame | gl ms | idle |
|---|---|---|---|
| adaptive grid (before) | 23,348 | 4.1-4.7 | ~42% |
| per-pixel divide (now) | 4,633 | 1.1-1.3 | ~82% |

Profile before (on-CPU stack samples, main thread): `gfx_rdp_triangle` 50.5%
inclusive = 78% of `gfx_run`. With vsync off the swap follows the gl work,
so those 3.3 ms were 3.3 ms of extra input-to-photon delay, varying with how
much horizon was in view (the grid density follows it) - a later frame and a
wandering tear line. Frigate: gl 0.6-0.7 ms after.

## How

`SHADER_OPT_GE_SKY_PIXDIV` (bit 30 of the shader options - bits 16-27 are
NOT usable, see gfx_cc.h). For a textured sky command, not in persw mode:

- `gfx_rdp_triangle` emits ONE triangle per fan triangle. `emit_vertex`
  stores `u*q, v*q` in the vertex (S and T planes times `uvmul*32`, NOT
  divided by W) and `q` in `ge_sky_q[]`; `q` is the 1/W plane scaled so its
  largest corner is 1 (the scale cancels in the divide, it only keeps the
  floats in range).
- `gfx_sp_tri1`'s emit applies the usual tile map (shift, uls/ult, the
  half-texel, 1/size) to `u*q` with every constant term multiplied by `q`,
  so there is no divide on the CPU at all (q is 0 on the horizon), then
  appends `q` as one extra float after the pixfog pair.
- The vertices are screen-space with w = 1, so the ordinary varyings
  interpolate `u*q`, `v*q`, `q` and the shade linearly on screen - the
  planes the RDP walks. The fragment shader does
  `geSkyTc = vTexCoord / max(vGeSkyQ, 1e-7)` before the clamp / filter code.

`ge_sky_pixdiv_active` is part of the hoisted triangle-state fingerprint
(`ts_fp` bit 32) - the emit pushes the extra float exactly when the program
declares it. A mismatch there is a stride error (the Cradle rainbow of
2026-08-25 was that class of bug).

## Knobs

- `GE_SKY_PIXDIV=0` - the old adaptive grid, for A/B.
- `GE_SKY_SUBDIV=<n>` still pins a grid (with the divide still per pixel).
- `GE_SKY_PERSW=1` (the Xbox default) wins over pixdiv: real clip W per
  vertex, 6x6 grid. murkantor rejected its water look on PC on 2026-08-22.

## Proof

Same-frame captures, 1280x960, `GE_FIXEDTICK=1 GE_SKIPINTRO=1
GE_SKY_NOSCROLL=1 GE_SEED=1`, against the dense reference
(`GE_SKY_PIXDIV=0 GE_SKY_SUBDIV=128`):

| shot | new vs reference | old grid vs reference |
|---|---|---|
| Dam f300 | 3.5% px differ, max 5/255 | 69.5% px, max 162 |
| Frigate f200 | 3.7% px, max 2 | 75.9% px, max 4 |
| Frigate f400 | p99 1, max 8 | p99 6, max 229 |

So the new path is the dense grid's picture, which the adaptive grid was
only near.

## Honest limits

- Headless-proven on one machine (RTX 5070 Ti, GLSL 1.30 path). The FEEL
  claim (less lag, steadier tearing) is inference from the timing until murkantor
  plays it. Not run on AMD / Intel GL.
- Not looked at: sniper zoom on a sky (the old zoom-boost case - the divide
  is exact, so it should simply be right), Train windows, Cradle, Surface,
  Jungle, split-screen viewports, the N64 AA / low-res framebuffer paths.
- Mip selection now comes from the exact per-pixel coordinates; next to the
  horizon the GPU may pick a different mip than the grid's cell-linear
  coordinates did. No visible difference in the captures.
- The retained-draw twin program (gfx_roomcache) has no `vGeSkyQ`; sky
  commands are never retained, so the twin is never built for this option.
