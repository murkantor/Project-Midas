# Deferred-XLU sort groups — unit-level transparency sorting (F18/F19 + root)

What / why / how / gotchas for `G_DXLU_GROUP_EXT` (0x49). Read this before
touching `explosionRender*` ordering or the deferred transparency pass in
`port/fast3d/gfx_pc.cpp` (`dxlu_*`).

See also `xlu-solid-core.md` (2026-11-19, on by default): the opaque
texels of these draws ordered by the depth buffer instead of by this sorter.

## The report (murkantor, 2026-08-22)

"Explosions look NQR. It's like they rotate to the player when they
shouldn't, and might need to be sent out at slightly different angles."

## Code walk result: game code is vanilla

`src/game/explosion.c` is byte-identical to master (no pc-port diff). The
walk checked, in order of the house rule (endian first):

- `explosionCreate` / `explosionTick` part spawn: per-part random rotation
  is `size = cos(θ)·S`, `rot = sin(θ)·S` with `θ = RANDOMFRAC()·τ` — the RNG
  is the demo-bit-synced one (`port/src/n64_random.c`), so rotations are as
  varied as on N64.
- `explosionRenderPart` / `explosionSmokeRenderPart`: billboards built from
  rows 0/1 (camera right/up) of `currentPlayerGetViewToWorldMtxf()` =
  `matrix_4x4_set_basis_and_position` (vanilla). Facing the camera IS the
  N64 behaviour — it cannot be "fixed" game-side.
- `explosionRenderFlyingParticles` (debris chunks): NOT billboards; XZ quads
  spun by per-particle euler drift, `matrix_4x4_f32_to_s32` packs the Mtx
  exactly as fast3d's `gfx_sp_matrix` unpacks it (int halves then frac
  halves). The `(u32)` pointer hack is safe on the 32-bit build.
- Textures: the explosion DLs (`assets/oddtextures.c globalDL_0x078..0x9a8`)
  are a 2-cycle `G_CC_INTERFERENCE` → `MODULATEIA2`: IA8 56×56 smoke shape
  (tile 0) × a 16×14 RGBA16 fire colour ramp (tile 1, CLAMP, **shift 2**,
  TMEM 0x188). fast3d honours the shift (`u /= 1<<shifts`) and takes upload
  width from the tile `line` field (16), not the 56×56 SetTileSize — so the
  ramp maps correctly.

## The one real port delta: layering

The deferred sorted transparency pass (`transparent-pass-distance-sort`,
`GE_NOXLUSORT` kill switch) captures every alpha + Z-test + no-Z-write tri
and redraws them **back-to-front per triangle**. Explosion puffs, smoke
puffs and debris all qualify. But those passes are authored for
**submission order**:

- `explosionRenderPropExplosion` draws animation frames 14→0, i.e. oldest
  puffs first, so the freshest, brightest ones always land on top (no
  Z-write, `G_RM_ZB_CLD_SURF`), independent of the viewer.
- `lv.c` draws `explosionRenderFlyingParticles` after every prop, so the
  black/grey chunks always fly OVER the fireball.

Per-tri depth sorting inverted both: an old dim puff nearer the camera
buried the bright core, chunks disappeared inside the ball, and because
"which puff is nearest" changes with every sidestep the ball visibly
re-layered as you moved — the "rotates to the player" feel. A/B captures
(`GE_NOXLUSORT=1` vs default, Facility gas tanks) show exactly this; the
fix brings back the N64 look: bright core on top, chunks over the fire.

## The fix

`G_DXLU_GROUP_EXT` (0x49, `port/fast3d/gbiex_compat.h`), emitted from
`explosion.c` via `PORT_DXLU_GROUP(gdl, mode)` (no-op on `TARGET_N64`):

- `w1=1` begin group, keyed at the **mean depth** of its members: used
  around the explosion part loop and the smoke part loop (one group per
  prop render).
- `w1=2` begin group drawn **last** (key 0 = nearest): the debris pass,
  which vanilla draws after the whole world.
- `w1=0` end group: `gfx_dxlu_group()` overwrites every member's sort key
  with the group key; `std::stable_sort` then keeps their submission order
  inside the group while the group still sorts as one unit against glass,
  water, other rooms' XLU.

`gfx_dxlu_reset()` clears an open group (WORLDEND mid-group is harmless).
Markers outside a capture window (menus, dxlu closed) are no-ops.

## F19 — same root, second face: Depot swivel chair stem through the seat

murkantor (2026-08-22): "the stem that goes under the seat is visible from the
top and some angles" (`GE_SPAWNXYZ="4683,35,-2486,97,-28"`, skip the intro
camera with B: `GE_AUTOBTN=0x4000,20,400,1`).

- Vanilla: `swivel_chair1` is drawn entirely from its SECONDARY (alpha-pass)
  display lists under `AA_ZB_XLU_SURF2` — Z-tested against the world, **no
  Z-write** — so chair parts never depth-test each other. Layering is
  authored: the DL draws legs → stem → seat (seat last, on top) and a BSP
  node (`MODELNODE_OPCODE_BSP`, plane y=-14) orders backrest vs. the rest by
  camera side. `modelApplyRenderModeType*` picks XLU_SURF2 for the secondary
  list whenever the object's env alpha is 0 (TEX_EDGE only while fading).
- Port: the deferred pass captured all of it and sorted **per triangle by
  farthest vertex**. `GE_DXLU_TRACE` showed the stem tris at max-w ≤ 232.7
  and the seat disc's far edge at 235.7 from 28° down — the flat seat is
  "farther" than the stem under it, so it drew first and the stem painted
  over it. No single-key per-tri sort can order overlapping intra-model
  geometry (painter's problem); N64 never tried.
- Fix: `chrpropRender` brackets every model's alpha pass (chr, obj/weapon/
  door, viewer) as one `G_DXLU_GROUP_EXT` mode-1 group — DL order + BSP
  decisions survive exactly as on N64, the model sorts as a unit at its mean
  depth. Groups nest (a prop rendering a child prop); the outermost pair
  defines the group (`dxlu_group_depth`).
- Expect this to cover other "objects with incorrect draw order" reports.
  Room/world XLU is NOT grouped (no authored order there; the per-tri sort
  is what fixed Cradle's gantry panels) — map Z-fighting is a different
  mechanism.

## ROOT FIX — unit-level sorting (2026-08-22, one revertible commit)

murkantor: "Can you fix the root?" Yes: **the root is the per-triangle sort
itself.** The N64 never sorted translucent geometry — it drew XLU in game
submission order, and Rare authored that order (DL part order, BSP nodes,
portal-hop room depth). The per-tri back-to-front sort (5177e323) was a port
invention that cured Cradle's *cross-room* gantry case (same-depth rooms
drawn near-first on an open level — which the room sort bc16f8b9 already
addressed at the right granularity) and then re-ordered everything the game
had ordered right (F18 explosions, F19 chair, very likely the decal
"Z-fighting" and F4.4 jungle leaves). The old note that "N64 coverage
rescues out-of-order XLU" is folklore: CLR_ON_CVG stops double-blending on
shared edges, it does not sort.

The faithful form is a **painter's sort at the game's own unit
granularity**: every draw unit keeps submission order inside and sorts as a
unit by mean depth against the others —

| unit | marker | where |
|---|---|---|
| room XLU list | mode 3 | `bg.c sub_GAME_7F0B3C8C` pass B around `bgRenderRoomSecondary` |
| prop model alpha pass | mode 1 | `chrpropRender` (chr/obj/weapon/door/viewer) |
| explosion / smoke | mode 1 | `explosion.c` |
| debris | mode 2 (drawn last) | `explosion.c` |

Per-tri keys survive only for stray tris outside any unit (scorch/bullet
decals, glass shards, sparks, tracers). Net: N64 order everywhere plus the
one port improvement that matters (rooms/props ordered by depth).

- **Revert path:** superseded — see Outcome below (rooms per-tri is now the
  default; `GE_XLU_ROOMUNITS=1` = the unit-room experiment). `GE_NOXLUSORT=1`
  still kills the whole pass.
- **Risk, stated plainly:** Cradle was murkantor-confirmed under the per-tri
  sort. If its gantry panels needed *intra-room* per-tri ordering (not just
  room-vs-room), a milder version of the old x-ray could return. Canonical
  views: `GE_STAGE=cradle GE_SPAWNXYZ="-4315,664,-2690,302"` and
  `"-1035,1402,-2011,86"` (both with the B intro skip). Headless A/B of
  those two views under unit vs `GE_XLU_PERTRI=1` is recorded below.
- **A/B result (2026-08-22, build_win 960x720, frame 400 after B-skip):**
  both canonical Cradle views look the same under unit and per-tri sorting
  - no gantry x-ray either way (pixel diffs are sway/phase noise between
  two processes, no filled-region change); Depot chair still correct;
  Facility start unchanged. So the unit sort does not regress the case the
  per-tri sort was built for - murkantor's live look is still the authority.

### Outcome: rooms back to per-tri (murkantor live, same day) — SUPERSEDED by the F3.3 two-level sort below (rooms = units vs each other, per-tri inside)

murkantor: "Cradle has a slight regression like you said." So the gantry panels
DO need intra-room depth ordering — the per-tri sort is doing real work
inside rooms, where no authored order exists. Final split (murkantor's call):
**objects/effects as units (authored order kept), room geometry per-tri.**
Room units are now OFF by default and opt-in via `GE_XLU_ROOMUNITS=1`
(the bg.c markers stay in place for experiments). The per-tri/unit split
is the steady state; anything else that "draws through" inside a prop is a
missing unit, anything inside a room is a per-tri key question.

## F3.3 — Egypt pool "breaks looking slightly up": the sort KEY (2026-08-22)

murkantor: `GE_SPAWNXYZ=-4182,167,224,249,-1` (pitch -1) fine; pitch `1` and the
pool's "reflection texture" breaks into a lattice of dark diagonals with the
floor grid showing through. Regression "unknown from when". It was filed as
a sky.c water (F3.3) - it is not: Egypt has `IsWater=0`; the pool is room
geometry.

What the frame trace showed (`GE_TRACE_DL_FRAME=2000 GE_DXLU_TRACE=all`,
both pitches, same frame):

- The pool is **two stacked water layers ~15 units apart**, one per room
  (two rooms each draw a 12-tri diamond-tessellated strip over the SAME
  pool area - identical screen footprints, different UV scale/rotation =
  Rare's two-layer moire "reflection"; mipmapped CI8 + `G_TL_LOD`,
  `AA_ZB_XLU_SURF2`). Authored order: lower layer (room A) then upper
  (room B).
- Per-tri keys were **max view depth (clip w)**. The two layers' keys
  differ by only +-0.3 (out of ~1500) and the SIGN of that difference is
  `dy*sin(pitch)`: at pitch -1 the lower layer is "farther" (authored
  order, looks right); at pitch +1 the upper layer is "farther" and draws
  first, the lower layer paints over it. Every pair flips together, so the
  composite changes per triangle region = the tessellation edges become
  visible. `GE_NOXLUSORT=1` and `GE_XLU_ROOMUNITS=1` both rendered pitch +1
  correctly (authored order) - which pinned it to the per-tri key.

**Fix (gfx_pc.cpp `gfx_dxlu_vertex_dist`)**: the per-vertex key is now the
**Euclidean distance from the eye**, reconstructed from the VBO clip vertex
(undo `gfx_adjust_x_for_aspect_ratio`, divide x/y/w by the column norms of
GE's view x proj P to get view-space units). Eye distance is
rotation-invariant: a lower plane is always farther from an eye above it,
so stacked/coplanar layers keep their painter order at ANY pitch/yaw, and
in general things that did not move no longer reorder as the head turns.
Tri key = max of its 3 vertex distances (same "farthest vertex"
convention), group means (props/explosions) inherit it. Falls back to w
for non-perspective P. `GE_XLU_DEPTHKEY=1` = the old view-depth key (A/B).

Verified headless (1280x960, frame 2000 after intro skip): pitch -1, +1,
+10 all clean with the new key; pitch +10 with `GE_XLU_DEPTHKEY=1`
reproduces the lattice (the old key failed at any upward pitch, not just
+1). Cradle canonical views (`-4315,664,-2690,302` and
`-1035,1402,-2011,86`, `GE_CHEATS=invuln,invis`) look identical new vs old
key - gantry lattice unchanged (guards differ = process noise). murkantor
runtime verify PENDING: Egypt pool at the coords above, look up/down;
Cradle gantry.

Lesson: **a depth-sort key must be view-direction invariant** or anything
that is a near-tie in depth (stacked planes, coplanar decals) flaps with the
camera. Max-w was the original fast3d choice; eye distance is the usual
painter's-sort metric for a reason.

### Second face, same day: the cream V (`-3404,140,-153,2,-31`)

murkantor after the distance key: "much much better", but at that spot (pitch
-31, also -25) a thin cream **V** runs down the pool along the diagonal
tessellation edges. Zoomed it is a ~10 px translucent band, not a crack.
Trace: the lower layer's "top" tri (max distance 479) sorted AFTER the
upper layer's neighbouring "left" tri (504) - correct by farthest-vertex,
but in the **sliver between the two layers' parallax-shifted edges** (the
upper layer's edge projects ~30 px higher near the eye) that lower tri
overlaps the upper one and now paints over it = one band per shared edge.
Per-tri pairing is not enough: the two layers' triangle depth ranges
interleave, so **no per-tri key orders two overlapping layers at every
view** - the painter's answer is the game's own structure.

**Fix = two-level sort (`DXluTri.gkey` + `key`)**: rooms are units
against each other (mode-3 marker from bg.c, group key = mean member
distance - changed to the FARTHEST vertex in the third face below; the
lower layer is always the farther unit) and per-tri INSIDE a
room (what Cradle's gantry needs). Props/effects keep their unit keys with
submission order inside (member `key` equalised to 0); stray tris are
singleton groups (`gkey = key`). `GE_XLU_PERTRI=1` = the flat per-tri form
(mode-3 markers ignored) for A/B; `GE_XLU_ROOMUNITS` is retired (its
"key 0 = after everything" form was never a unit sort).

Verified headless: Egypt `-3404,140,-153,2` at pitch -31/-25/-10 and
`-4182,167,224,249` at -1/+1/+10 all clean; Cradle canonical views
identical two-level vs `GE_XLU_PERTRI=1` (gantry lattice unchanged, guards
= process noise). murkantor verify PENDING at both Egypt spots + Cradle gantry.

### Third face: the blue layer flickers out with head roll (`-3791,140,97,247,-11`)

murkantor on the two-level sort: "looks much better", but at very specific
angles, flickering with head roll, the blue layer disappears and the tan
one shows (tan = the lower layer composited over the upper, the V-band
colour). Per-frame unit log (`GE_DXLU_GROUPLOG=1`) at that spot: the two
rooms' MEAN keys sit 2.8 apart (779.0 vs 776.2) but on frames where one
layer's NEAR triangle survives near-plane clipping and the other's does
not (member counts 10 vs 11) the mean jumps by up to 70 - so head bob
makes the two units cross and the order flips for a frame. The far vertex
never moves (1134.2 vs 1132.5 every frame). **Room units are now keyed by
their FARTHEST vertex (max member key), not the mean**; props keep the
mean. `GE_XLU_ROOMMEAN=1` = the mean form for A/B. Headless cannot
reproduce the roll itself (no sway without input) - rest, walk and yaw
sweeps showed 0 crossings under either key; the fix is by construction.
murkantor verify PENDING at this spot (walk/strafe/look around the pool).
Caveat for the log: stdout `ge: frame` lines interleave with stderr and
corrupt the odd `dxlugrp` line - a "missing unit" in the log is a mangled
line, not a missing room (cost one detour).

### Fourth face: the Dam - rooms as units broke prop-vs-room order, so: the plane pass (2026-08-22)

murkantor, same day: "the glass does not sort correctly in Dam, other missions
may be affected too" (`6264,60,-2426,144,0`, the guard tower by the first
gate; B skips the Dam intro camera: `GE_AUTOBTN=0x4000,20,400,1`). Headless
at `6064,60,-2626,144,0` reproduced it in one capture: the walkway railing
tube crossing the tower's lower window **vanishes behind the glass** (the
pane paints over it). `GE_DXLU_TRACE=all` + `GE_DXLU_GROUPLOG=1` named the
mechanism: the Dam's railings are **room-XLU quads** (pool texture
`35c25520`, separate 4-vertex quads at 72, 87, 218, 233, 383 units...) all
in ONE room's XLU list, and the window pane is a **prop unit** (2 tris,
mean key 173). Under "rooms are units keyed by the farthest vertex" the
whole room block (key 383) draws before the pane, so the railing quad at
87 - nearer than the pane - is painted first and the glass covers it. An
atomic room block cannot be painted around a prop that sits inside its
depth range; and Egypt showed no per-tri key can order two overlapping
layers. **No scalar key, per-tri or per-unit, orders both cases.**

**The fix is the painter's real test - the plane.** `gfx_dxlu_plane_pass`
(Newell's algorithm at unit level) runs after the key sort:

- Units = prop/effect groups (mode 1, submission order inside), debris
  (mode 2, pinned last, excluded from the pass) and every stray tri on its
  own; **rooms are per-tri again** (the Cradle form, b63cc915). Each unit
  carries its depth range, screen bbox, and - if every member vertex lies
  on one plane (a pane, a water layer, any single tri) - that plane in eye
  space (`gfx_dxlu_vertex_eye`: clip x/y/w divided by the column norms of
  GE's view x proj P = the view frame, eye at the origin).
- `can_precede(A, B)` (A painted first) is TRUE when provably harmless:
  screen bboxes disjoint; A entirely on the far side of B's plane; or B
  entirely on the eye side of A's plane. Tolerance `DXLU_PLANE_EPS` 1.0 u
  (coplanar surfaces and decals count as "on" the plane = no constraint).
- For each unit A in key order, every later B with an overlapping depth
  range is checked; only when A may NOT precede B and B MAY precede A is B
  moved in front of A (once per unit - the moved flag breaks cycles) and the
  scan restarts. Disjoint depth ranges are never touched (every unit key
  lies inside its own range, so the key order is already right there);
  pairs nobody can prove stay in key order. The pass can only fix a
  provable mistake, never introduce one the key order did not have.
- Egypt: every lower-layer tri is entirely behind the upper layer's plane,
  whatever its triangles' keys say, so the upper layer is always last. Dam:
  the pane is on the far side of each railing quad's plane, so the railing
  is last. Cradle: coplanar/separable panels untouched; the rest stays
  per-tri.

**Cost:** `GE_DXLU_GROUPLOG=1` now also prints `dxluplane task= units=
tests= moves= us=` per sorted pass. Cradle canonical view 1: 634 units,
~30 k overlapping-range pair tests, ~150 moves, **~0.5 ms**; Dam ~170
units / 0.02-0.04 ms; Egypt 30 units / 0.02 ms; Facility 17 units / 2 us.

**A/B (headless, 1280x960, frame 600 after B-skip, default vs
`GE_XLU_NOPLANE=1`):** Dam `6064,60,-2626,144,0` railing over the pane
restored (both - it is the per-tri rooms that fix the Dam; the pane and the
railing have disjoint depth ranges); Egypt `-3404,140,-153,2,-31` clean
with the pass, **cream lattice back without it** (so the plane pass is
what keeps the second face fixed now that rooms are per-tri); Egypt
`-4182,167,224,249,10` and `-3791,140,97,247,-11` clean; Cradle
`-4315,664,-2690,302` gantry identical with/without; Facility F4.1 door
glass identical. Six Dam viewpoints through a pane-over-nearer-tri overlap
checker (session scratch `overlap.py`: any prop tri painted after an
overlapping nearer non-prop tri): 0 violations on the new build, 6-14 per
view before. The Egypt roll flicker (third face) is still
fix-by-construction - plane relations do not change with head roll.

**Knobs:** `GE_XLU_ROOMUNITS=1` = rooms as units again (the 4bf9bdda
two-level form; `GE_XLU_ROOMMEAN` applies inside it), `GE_XLU_NOPLANE=1` =
skip the plane pass (pure key order), `GE_NOXLUSORT=1` kills the pass.
`GE_XLU_PERTRI` is retired (per-tri rooms is the default).

**Limits, stated plainly:** units without a plane (a chair, a guard's
alpha parts, an explosion) are only ever tested against planes; two
plane-less units in the same depth range stay in key order. A unit that
straddles another's plane is "unknown", not wrong - key order. Screen
overlap is bbox-only (conservative: may test more pairs, never fewer).
murkantor verify PENDING: Dam tower windows from the walkway, Egypt pool (all
three spots), Cradle gantry, plus any "glass vs railing/ladder" stage
(Surface bunker windows, Bunker 2 doors).

## F-regression — decals painted over explosions: the DECAL PIN (2026-08-24)

**Status: RESTORED same day after a false-alarm revert.** murkantor saw "lots of
portal flickering" on the first pinned build; it survived the revert
(5b3bf95a1) and died when he disabled G-Sync — murkantor: **Wallpaper Engine was
the culprit** (windowed G-Sync + the wallpaper's capped-fps desktop repaints
flapping the VRR refresh). The pin itself was innocent — its draw order is
stable frame to frame — and is back in as of this commit. Lesson for future
flicker reports on this machine: A/B with G-Sync off before blaming the
renderer. murkantor-CONFIRMED 2026-08-24 after the restore: "That's fixed the
decal clipping".

murkantor: after the decal/clipping/z-fighting work, "they render in front of
explosions". Mechanism: vanilla draws the scorch + bg bullet-impact buffers
at the END of the opaque room loop (`bg.c explosionRenderScorchBuffer` /
`explosionCallRenderBulletImpactOnProp`), BEFORE the room XLU pass and the
prop alpha pass — so explosions always painted over their own scorch marks.
In the deferred sort those decals are stray tris keyed by eye distance, and
an explosion sitting AT the decal's surface keys *farther* than the decal:
a camera-facing puff quad centred at distance D has its farthest vertex at
sqrt(D^2+r^2) > D, so the fireball's mean beats the wall/floor distance and
the decal draws after (in front of) it. The plane pass cannot repair the
pair — the puffs straddle the decal's surface plane and the explosion has
no plane. (The scorch marks are `G_RM_ZB_CLD_SURF` — texSelect mode 4, the
same CLD zmode as the puffs — so the renderer cannot tell them apart
without a game-side marker.)

Fix — pin glued decals FIRST: a decal glued to opaque, z-written geometry
may always be painted first among the captured XLU (on its pixels anything
behind its surface fails the depth test, anything in front correctly paints
over it). Pinned units share `DXLU_KEY_PINNED` (1e30), draw before all
other units in submission order (stable_sort tie), keep submission order
inside, and are excluded from the plane pass like debris. Two sources:

- `G_DXLU_GROUP_EXT` mode 4 around the scorch + bg bullet-impact draws in
  bg.c (covers CLD scorches and per-impact-type modes alike).
- Every stray `ZMODE_DEC` tri (the F20 wall-sign overlays) is pinned at
  capture; DEC tris inside a prop group keep their group (authored order).

`GE_XLU_NOPIN=1` = pins off (pre-fix behaviour) for A/B.

Stated limit: an XLU_SURF-authored overlay coplanar UNDER a DEC overlay in
the same list would now draw after it (both used to follow DL order); no
such pairing is known. Decal-vs-decal order = submission order (scorch,
then bg impacts, then room DEC overlays), matching vanilla.

## Fifth face — Jungle shrub behind the vine curtain: AUTHORED ROOM-BLOCK ORDER (2026-08-24)

murkantor: "transparency and portalling bug", Jungle `5421,679,-6997,203,1` -
the shrub/leaves by the gap sat wrongly under the vine-curtain wall and an
olive shape shifted with the view. `GE_DXLU_TRACE=all` at the spot: the
curtain is two GIANT stray room-XLU tris (eye distances 495-1630); the
shrub props are mode-1 groups at 999-1105 - **farther than the curtain by
every depth measure, ranges disjoint the "wrong" way**, yet vanilla shows
the foliage in front because bg.c room loop B draws each room's XLU list
and then THAT room's prop alpha passes: same-room props always paint over
their own room's XLU by submission, not depth. No key/plane logic can
produce that (the plane pass even skips disjoint-range pairs as "settled").

Fix: **room-block scopes** (`G_DXLU_GROUP_EXT` mode 5 begin / 6 end,
orthogonal to groups): bg.c brackets each room iteration of loop B (mode-3
marker + `bgRenderRoomSecondary` + `chrpropsRenderPass(...,1)`), every
captured tri carries the open scope id, and `gfx_dxlu_authored_pair()` -
same nonzero scope, exactly one of the two units a mode-1 prop group -
makes `can_precede` return SUBMISSION order for that pair and exempts it
from the disjoint-range skip. Scope granularity deliberately narrow:
stray-vs-stray stays per-tri (Cradle gantry), group-vs-group stays depth
(F19 units), cross-room stays depth+planes (Egypt pool, Dam pane - Dam
canonical view re-captured clean after the change).

Verified headless: Jungle spot pixel-diff vs `GE_NOXLUSORT=1` (= vanilla
submission layering) dropped from 2416 sampled diff pixels to 76 (a small
frond patch); the restored top leaves are the part that used to flap with
the view. murkantor verify PENDING.

**The olive shapes, named**: Jungle's fog colour is (24,32,0) - dark olive.
The static olive patches in the gap are the F22 fog wall (beyond-far
geometry rasterised at saturated fog) seen through the opening; pre-F22
they were far-rejected and showed BLACK sky instead, so they read as new.
The room set feeding them is vanilla portal culling (audited in F22), so
this is believed console-authentic - dispute needs a console capture of
this spot. Side-observation, no action: prop draws past the far plane
carry composed FOG-register alpha 237-250 (not quite 255) - a faint
texture ghost inside the fog wall, bounded by the game's own alpha>1 cull.

## Diagnostics

- `GE_SEED=n` (new, `randomSetSeed`): pins the boot RNG seed so two headless
  runs replay the same random stream. NOTE: not a full determinism switch —
  `GE_AUTOFIRE` is pad-poll timed, so the shot (and therefore the explosion)
  still lands on different frames between processes. Align by detecting the
  first fireball frame instead of by frame number.
- `GE_DXLU_TRACE=<texnum>`: prints every captured tri using that model-pool
  texture (tri index, sort key, the three vertex distances, state, open
  group) and its final slot in the sorted draw — draw-order forensics. Use
  `GE_TRACE_TEXNUM=<texnum>` alongside for the RDP state of the same tris.
  `GE_DXLU_TRACE=all` (+ `GE_TRACE_DL_FRAME=n`): EVERY captured tri of gfx
  task n, with NDC corners (x/w, y/w) so each tri can be placed in the shot
  and its texture address - this is how the Egypt two-layer pool was found
  (room textures are pool copies with texnum -1, so the texnum form cannot
  see them).
- `GE_TRACE_DL_FRAME=n`: the `GE_TRACE_DL` command dump, but only for gfx
  task n (num_dls), and every `G_VTX` also dumps the vertices it loads
  (xyz, st, rgba). Two runs' DLs can be diffed at one frame; `GE_DUMP_MTX=n`
  prints the matrix loads of the same task.
- `GE_XLU_DEPTHKEY=1`: sort key = max view depth (clip w), the pre-F3.3
  behaviour; default = max eye distance.
- `GE_XLU_ROOMUNITS=1`: rooms as units (bg.c mode-3 markers honoured,
  farthest-vertex key, per-tri inside) - the 4bf9bdda form; default = rooms
  per-tri + the plane pass (fourth face above). `GE_XLU_PERTRI` retired.
- `GE_XLU_NOPLANE=1`: skip the plane pass (pure key order) for A/B.
- `GE_XLU_ROOMMEAN=1`: (with ROOMUNITS) room unit key = mean member distance
  instead of the farthest vertex (the form that flickered with head bob).
- `GE_DXLU_GROUPLOG=1`: one stderr line per closed unit per frame (task,
  mode, member count, group key, min/max member key) - watch two units'
  keys cross over a walk - plus one `dxluplane` line per sorted pass
  (units, overlapping-range pair tests, moves, microseconds). Redirect
  stderr separately from stdout or the `ge: frame` prints corrupt lines.
- Repro used: `GE_TICKHZ=60 GE_SKIPINTRO=1 GE_STAGE=facility
  GE_SPAWNXYZ="8936,-478,-2900,180" GE_CHEATS=guns GE_AUTOFIRE=600
  GE_FRAMES=1300 GE_SHOT=5 GE_WINDOW=640x480 GE_NOINPUT=1` — gas tank
  explodes ~frame 1100 (4th burst), fireball + debris + smoke visible.
- Side-find, NOT fixed: with `GE_NOXLUSORT=1` the explosion's fire ramp is
  point-sampled (blocky 14×14 grid) while the default deferred path is
  bilinear. The immediate path only re-applies sampler params when the
  per-texture cached `linear_filter` disagrees; the deferred path applies
  them explicitly. Only the kill-switch path is affected; worth a look if
  the immediate path is ever the default again.

## Status

murkantor-CONFIRMED 2026-08-22 ("Looks good") on the final split (b63cc915):
explosions, chair, Cradle. Z-fighting maps still need a location.
F3.3 faces 1-3 (Egypt pool) murkantor "much much better" / "looks much better";
fourth face (Dam glass over railings, the room-unit regression) FIXED by
the plane pass - murkantor verify PENDING (Dam, Egypt x3, Cradle).

### Original status note

Compile-verified, headless screenshots show the N64 layering restored.
murkantor runtime verify PENDING (Facility tanks / grenade; walk around a
fireball and confirm it no longer re-layers with your position).
