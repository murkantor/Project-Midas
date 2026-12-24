# Decal depth bias (Z-fighting wall overlays) — enhancement, 2026-08-22

murkantor: "The texture overlay and the geometry Z fight. This happens everywhere
in the base game, so this is an enhancement." Silo,
`GE_SPAWNXYZ="1703,-1515,4722,261,2"` (invuln+invis, skip the intro camera
with B: `GE_AUTOBTN=0x4000,20,380,1`): the yellow hazard-triangle sign on
the wall shows only part of itself; the rest loses the depth test to the wall.

## What it is

The sign is a `ZMODE_DEC` decal (`G_RM_AA_ZB_XLU_DECAL2`, no Z-write) laid
on the opaque wall as its own quad. The RDP's decal z-mode passes the
compare within a per-pixel dz tolerance (8x the power-of-two ceiling of the
depth slope, symmetric, with a coarse floor from the 16/18-bit z format),
which is what lets N64 decals sit on walls at all - and still shimmer at
range, hence "everywhere in the base game". fast3d emulates ZMODE_DEC with
`glPolygonOffset(-2, -2)`, a constant *window-depth* nudge.

Round 1 (94cf4ccf) raised the offset to -4,-8 and got the whole sign at one
spot. Round 2 (this doc) found why that was fragile: at the same spot with
murkantor's midas.ini (640x480 window, widescreen, MSAA 8) only the lower-left
triangle of the sign's quad survived, cut by a clean diagonal. The quad's
s16 vertices are a fraction of a world unit off the wall plane (tilted), so
the decal/wall gap grows linearly across one triangle. A geometric gap `g`
costs `F*n*g/w^2` of window depth - thousands of 24-bit units up close, a
handful at range - so no constant offset covers it: a units-only sweep at
the spot gave sliver / sliver / sliver / a bit more / half a sign for
0, -16, -64, -256, -1024; factor-only gave most of it at -8 and the whole
sign at -16 (and the factor term halves every time the resolution doubles).

## The fix: pull decals toward the eye by a world distance (`GE_DEC_PULL`)

`gfx_pc.cpp gfx_sp_tri1`: for every ZMODE_DEC triangle (depth-tested,
z-compared, perspective projection) each vertex is pulled toward the eye by
`d` world units at emit time. Scaling the eye-space position by `1-d/w` and
pushing through the projection gives clip `z' = z + P[3][2]*d/(w-d)` with
x, y, w unchanged - identical pixel footprint, only the depth moves, and the
bias scales exactly like the authored gap does (`~F*n*d/w^2`), independent
of distance and resolution. Perspective-only (`P[2][3] != 0`,
`P[3][2] = 2fn/(n-f) < 0`); vertices within `4d` of the near plane are left
alone. The adjusted z is what the deferred XLU pass captures, so the sorted
replay and the immediate path (`GE_NOXLUSORT=1`) both get it.

A/B at murkantor's spot with polygon offset zeroed: `d` = 0.5, 1, 2, 4, 8 all
show the whole sign (the authored gap is under half a unit); default `d=2`.
Side-effect budget: a decal can show through an occluder standing within 2
world units in front of its wall - nothing in GE is that thin.

## Round 3 (2026-08-22): the pull was reading the wrong matrix term

murkantor: "improved but could be better", Silo `GE_SPAWNXYZ="1205,-1515,4892,253,0"`
(fire-hazard triangle on the right-hand pillar face, cut by a clean diagonal
that moves as you look left/right). A `GE_DEC_PULL` sweep there was a STEP:
0/8/12/16/20/24 identical cut, 32/128 whole - not how a 2-unit pull over a
sub-unit gap behaves. `GE_DEC_TRACE` showed why: `pull=0`. The guard
`P[2][3] != 0 && P[3][2] < 0` failed because **GE's "projection" matrix is
VIEW x PROJECTION** - the camera lives on the projection stack - so
`rsp.P_matrix[3][2]` is camera-dependent: `+227.7` at this spot (pull
silently off, only the polygon offset left), `-348.9` at the round-2 spot
(pull on, but ~11x too strong: `d=2` was really ~23 units, `d=0.5` ~6 - which
is why "0.5 upward all whole" looked so comfortable). Round 2's A/B was real
but its scale was wrong and its coverage was one camera heading.

Fix: derive the pure projection's `[3][2]` from P itself. Clip z and clip w
are both affine in world space and, for a perspective projection, their
direction parts are parallel (`z = a*w + b`); `a` = least-squares ratio of
the z and w columns over the three world rows, `b = P[3][2] - a*P[3][3]`.
The pull is `z' = z + b*d/(w-d)`; perspective iff the w column has a
direction part and `b < 0`. `b` = -30.04 at both Silo spots (= 2fn/(n-f)
in clip-w units, camera-independent as it must be).

Measured with `GE_DEC_TRACE` (wall plane fitted in 1/w over screen space):
the hazard triangle's three verts are +0.30 / -0.10 / +0.10 units off the
wall (behind/ahead/behind) at BOTH spots - same authored s16 tilt - so the
default `d=2` now has ~6x margin and the real side-effect budget is 2
units, not 23. A/B at the new spot: d=0 sliver, 0.5 whole, 2 whole; the
round-2 spot whole at 0.5/1/2. murkantor: "looks great in Silo".

Diag: `GE_DEC_TRACE=<frame>` prints every ZMODE_DEC tri at that frame
(pull on/off, `b`, the full P, NDC x/y, window z, w) and, at frame+1, every
depth-writing non-DEC tri overlapping a DEC bbox (the wall under it) -
camera must be still (`GE_NOINPUT=1`). Fit `1/w` over NDC x,y for the wall
and evaluate at the decal verts to get the authored gap in clip-w units.

## Knobs (env)

- `GE_DEC_PULL=d` (`gfx_pc.cpp`) - world-unit pull for ZMODE_DEC draws.
  **Default 2**; `0` = off (falls back to polygon offset only).
- `GE_DEC_ZBIAS=factor,units` (`gfx_opengl.cpp gfx_opengl_set_depth_mode`) -
  polygon offset for ZMODE_DEC draws, kept for per-pixel slope/interpolation
  error (what the RDP's dz tolerance covers). Default -4,-8 (fast3d stock
  was -2,-2).
- `GE_XLU_ZBIAS=factor,units` - the same polygon-offset nudge for plain
  Z-tested, no-Z-write XLU (`ZMODE_XLU`/`OPA` without Z_UPD). **Default 0,0
  = off** - it would touch every window/pane/prop alpha pass; enable only to
  chase an overlay that is authored as XLU_SURF rather than DECAL.
- `GE_DEC_TRACE=<frame>` - per-DEC-tri geometry dump + the opaque tris under
  them at frame+1 (see round 3).
- `GE_XLU_CENSUS=1` - prints, once each, every `other_mode_l` (+ zmode) that
  reaches the deferred transparency pass; tells decal-vs-surface for a
  fighting overlay.

## Honest limits

- Tuned on the Silo hazard/no-smoking signs at three spots (rounds 2-3);
  the authored gap measured there is 0.3 units, d=2 has ~6x margin. `GE_XLU_SURF`-authored overlays (not DEC) get nothing by
  default - use `GE_XLU_ZBIAS` to chase those.
- `d` is in clip-w units, i.e. world units times the level's visibility
  scale (`bgGetLevelVisibilityScale`), so its world meaning drifts a little
  per level. Not promoted to midas.ini/launcher.
- Harness notes: `GE_AUTOSTICK` Y is *look* under murkantor's control style (not
  walk) - pick a second spawn instead, and check the spawn log (`floor=`) -
  a bad guess lands in the void (all-blue frame). Don't run the headless
  harness while a launcher-started game is up: the launcher run kills the
  headless instance (exit 0, no shot).
