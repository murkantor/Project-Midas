# Fog & draw-distance: the hardware-1:1 model

Read this when touching bgfog.c, the fast3d fog block (gfx_pc.cpp), LOD
(`modelUpdateDistanceRelations`), or anything that culls by distance.
Landed 2026-08-15 (hardware-1:1 pass); history: `98ef4b41` (screen-z),
`4e6adc3e` (unified curve), `2277ac70` (vis-scale bridge), this pass
(register default + audit tooling).

## The unit domains (the whole game, in one table)

GE runs THREE distance domains simultaneously. Every fog/cull bug on
this port has been a domain mix-up:

| domain | who lives there | example (Dam) |
|---|---|---|
| world units | prop/chr positions, `prop->zDepth`, the CPU prop-fog curve, `g_ScaledFarFogIntensity` (fog/room cull), chr `MaxVisRange` fade | cull at 75k |
| vi units (`viSetZRange`) | `guPerspective` near/far = `BlendMultiplier`/`FarFog` from the fog tables; `zrange/visScale` converts to world | n=5, f=15000 |
| clip w (room DLs) | what the room vertices' eye depth actually is in the DL. Empirically ≈ world × levelscale — NOT the vi domain (probe: farthest room vert w≈1226 in frames where props read zDepth 3000+) | levelscale 0.234 |

`levelinfotable` (bg.c:181): per stage (levelscale, visibility). Note
visibility = 1.0 everywhere EXCEPT Dam/Surface/Surface2 (0.2).

## How fog actually works (hardware model — settled by murkantor's
## vanilla-vs-port Dam screenshots, 2026-08-15)

- **Rooms**: RSP vertex fog from the registers, the DOCUMENTED
  gSPFogPosition contract: `alpha255 = clamp(z_ndc * fog_mul +
  fog_offset)`, z_ndc in [-1,1] (fog starts at screen-z mn of 0..1000,
  full at mx; GE uses the standard 0x1FF viewport z, player.c:338).
  Blend = `G_RM_FOG_SHADE_A` = plain lerp toward the fog colour
  (DL_LUT_PRIMARY_ADDFOG rewrites every room render mode to it).
  Dam numbers: onset ~4k world, ~40% at the far lookout hut, saturation
  exactly at the far plane (~64k world, just inside the room cull).
  **The frontier is NOT hidden at 100% fog from mid-map** — vanilla
  shows it visibly hazed, not gone; the "fog must saturate at the
  portal-drop radius" contract that killed mode 0 in round 1 was a
  false inference (console hides pops with distance + darkness, not
  full fog).
- **Props/chrs/glass**: fogged by the CPU shade-colour lerp —
  `fogGetPropDistColor` → `lerp_rgba_s32_with_rgba_f32` pulls the
  prop's SHADE colour toward fog colour; combiner TEXEL×SHADE delivers
  it (chr.c:2998, propobj.c:7512 incl. tinted glass). On the PORT the
  alpha now evaluates the SAME mode-0 register curve as the world, at
  `zDepth * visScale` (zDepth is world units; the room camera scales
  world by visScale — `D_800364CC` ← `mCurrentLevelVisibilityScale`,
  bg.c:952 — so that IS the clip-w domain). Props and rooms fog as one;
  the tint don't-render cull (alpha>1) lands on the far plane with the
  world's saturation (Dam ~71k world).
  Rare's ORIGINAL CPU curve (kept for TARGET_N64) follows the screen-z
  register reading — ~2x the mode-0 slope midrange — and read
  visibly over-blue against the register-fogged world (murkantor's Dam
  truck). Whether console showed the same prop-vs-world mismatch is
  unknown; the port chooses coherence with the confirmed-correct world.
- **How the tint reaches the pixel (2026-08-22, murkantor: "crates in the
  distance too bright against the wall behind them", Dam + every fogged
  stage):** the lerp result is NOT a shade colour — it becomes the RDP
  FOG COLOUR register for the prop's DL (model.c `modelApplyRenderMode
  Type3/4`, every PropType branch uses `G_RM_FOG_PRIM_A`, props draw with
  G_FOG geometry OFF so fast3d takes `fog_color.a` as the vertex fog).
  Pixel = `fogA * FOGRGB + (1 - fogA) * tex * SHADE`, with Rare's lerp
  giving `FOGRGB = lerp(shade, fog, a)` and `fogA = sA + a(1 - sA)`
  (sA = tile-shade weight, `obj->shadecol.a` = tile darkness). So the
  fog colour's real weight is `a * fogA` ≈ a² mid-range — CONVEX. On
  console Rare's steep CPU curve fed that; once the port's `a` became the
  world's own register F (the Dam-truck fix) the square left props at
  roughly half the wall's fog (Dam crates at F≈0.5-0.7: brown-grey
  against a navy wall). FIX (propobj.c `lerp_rgba_s32_with_rgba_f32`, PC
  arm): compose the register exactly so the pixel is the world's lerp —
  `(1 - F) * [sA shade + (1 - sA) tex SHADE] + F * fog` — i.e. `fogA =
  sA + F(1 - sA)` (Rare's alpha line) and `FOGRGB = ((1 - F) sA shade +
  F fog) / fogA`. F=0 reduces to the authored shade blend (near props
  untouched), F=1 to pure fog (tint cull untouched). Covers objects
  (PropType 5/9) and chrs (7/8) — both call sites. `GE_PROPFOG_LERP=1` =
  Rare's original lerp for A/B. Measured at murkantor's spot (Dam tunnel,
  `GE_SPAWNXYZ="12785,60,17391,214,0"` + B-taps): fog colour (16,48,96),
  blue wall (24,40,66), crates old (28,34,44) → new (30,41,60).

## What the port does (after this pass)

Vertex fog is HARD-WIRED to the register z/w form (gfx_pc.cpp) — the
gSPFogPosition macro semantics, the SM64/PD-port-proven formula,
murkantor-confirmed against console ("fog density in Dam looks perfect").
The calibration knobs (GE_FOG_MODE / GE_FOG_SCALE / GE_LOD_SCALE) and
the mode-2 `gfx_set_ge_fog_curve` hook were REMOVED in the post-confirm
cleanup. The two rejected steeper forms, for the record: screen-z
(round-1 fix; ~2x the register slope mid-range — the CPU-prop-curve
"match" that justified it was a unit-domain coincidence) and the prop
curve on clip w (round-2; steeper again by
(BlendMultiplier+visScale)/BlendMultiplier). Each historical "fix"
moved further FROM hardware; re-deriving either is a known dead end.

Console reference point: GE runs VI GAMMA OFF (fr.c:279) — the port's
linear output is authentic; do not add a gamma boost to "match".

## Draw distance / "models disappear"

Distance-removal mechanisms, all shared N64 code (audited this pass, no
PC-divergent defect found — fovy, viewport height, matrices all shared):

- prop fog cull: `fogGetPropDistColor` alpha>1 (world units, ~0.9*room
  cull radius).
- fog position cull: `fogPositionIsVisibleThroughFog` vs
  `g_ScaledFarFogIntensity + range`.
- chr visibility fade: `NearFogRecord` (NearFog / MaxVisRange /
  MaxObfuscationRange — Dam 3333/4444/600 world) — guards fade/cull FAR
  closer than rooms; on console the fog wall hid the transition.
- LOD: `modelUpdateDistanceRelations` — `distance = eyeZ *
  c_lodscalez * g_ModelDistanceScale`, vs per-node Min/MaxDistance.
  `c_lodscalez` = fovy/viewport-height relative to the 60deg/240px
  baseline; widescreen only touches aspect, so it does NOT inflate LOD.

(The temporary `GE_LOD_SCALE` A/B knob was removed in the post-confirm
cleanup — the "models vanish early" impression was the over-thick fog.
If it ever needs re-measuring, the knob was a one-block multiplier in
`modelUpdateDistanceRelations`; see commit `32f430c7`.)

## Instrumentation

- `GE_FOG_AUDIT=1` — one line per environment load: n/f, register
  mn/mx, visScale, CPU-curve near/far, prop-cull distance, scaled far
  (room cull), chr nfd triple. Console-vs-port comparisons as numbers.
- `GE_FOG_STATS=1` — 1Hz farthest-vertex probe (fog_mul/offset, max
  z/w, pre-clamp fog, w at max).
- `GE_DUMP_BOND=1` — includes the propfog census (zdepth vs curve).
- `GE_NOFOG=1` — run the level fogless (isolation diagnostic).
- `GE_PROPFOG_LERP=1` — Rare's original prop fog-register lerp (the
  convex a² application) instead of the exact world-lerp composition.

## Honest limits

- Mode-0 default rests on the documented macro semantics + the SM64
  lineage + screenshot correspondence — not a GE microcode disassembly.
  If a direct console A/B still shows a curve mismatch, disassemble the
  fog section of the microcode (`docs/port/ge-microcode.md` territory)
  before inventing anything else. The one number to check first:
  whether fog truly saturates at the far plane or slightly before.
- "Models removed too early": no divergent defect found; resolved as
  the over-thick fog. If it ever resurfaces, suspect (in order): hi-res
  `cameraBufferToggle` state differing from console, BE reads of model
  LOD Min/MaxDistance, chr MaxVisRange being more visible on PC because
  the corrected fog no longer hides the fade.
- Runtime status: **murkantor-CONFIRMED (2026-08-15): world fog "perfect"
  (Dam + spot checks), prop tint "much better"** — register form
  hard-wired, behaviour knobs retired in the cleanup pass. The
  diagnostics (GE_FOG_AUDIT / GE_FOG_STATS / GE_NOFOG / GE_DUMP_BOND)
  stay: they change nothing and make the next calibration cheap.

## Distance Fading: the pop, and Rare's cull metric (2026-10-14)

murkantor: with Distance Fading ON "the objects don't fade in and out at close
range, they just POP in". Two checks run with the option on:
`chrobjFogVisRangeRelated` fades an object's alpha on `zDepth` (camera depth,
column 2 of the camera matrix) between NearFog and MaxVisRange, and
`sub_GAME_7F054C58` hard-culls it (posIsOnScreen) when a distance passes
MaxVisRange. Rare's cull measures that distance along ROW 0 of the same
matrix - `m[0][0..2]`, which in GE's layout is not depth but one component
of each camera axis (zDepth's own formula, explosion.c / propobj.c, uses
`m[0][2], m[1][2], m[2][2]`). Probe on Surface: an object 12,500 ahead read
row 0 = -700, column 2 = -11,229. So the cull fired at a heading-dependent
distance, often while the fade still had the object opaque - a pop, on the
N64 too. FIX (propobj.c sub_GAME_7F054C58, PC only): the cull takes the
fade's depth, so an object is removed exactly where its fade reaches 0.
`GE_RARECULL=1` = Rare's row-0 measure. `fogPositionIsVisibleThroughFog`
(bgfog.c) has the same row-0 sum but against the far-fog distance plus size,
ungated, rarely bites - left vanilla.

Distance Fading's default is OFF (video.c `s_CfgDistanceFading = 0`; no
preset or Classic Mode turns it on).

Compile-verified on all three targets; Surface runs clean with it on. The pop
itself is runtime PENDING - no headless scene put an object on the boundary.

### cl_fadedbg - what each object's visibility is doing (2026-10-14)

murkantor: "It still pops in, like doors and barrels in surface 1". Console
`cl_fadedbg 1` logs every object's visibility verdict as it CHANGES, with its
camera depth: `farfog` (fogPositionIsVisibleThroughFog), `cull`
(sub_GAME_7F054C58), `fogsat` (fogGetPropDistColor: fully fogged), `faded`
(fade alpha 0), `fading` (drawn with alpha), `solid`. A run walking Surface 1
toward the barrels near door 173 (GE_GOTO) showed the fades working after the
cull fix: doors fade 5,800 -> 4,600 depth at fog 0.77 -> 0.66, barrels come
out of the cull at alpha 1-3 near 3,990 and are solid by 3,240 (fog
0.58 -> 0.43); far objects leave only at fog >= 1.00. If something still pops,
the log at that spot names the check - or none of them, which would point at
LOD model switching or room / portal visibility instead.

murkantor, steering through Surface 1 on the build with the cull fix + cl_fadedbg:
"that looks better now" (2026-10-14) - improved, not yet a full confirmation.

**murkantor-CONFIRMED 2026-10-14:** "it faded correctly when I was controlling in
your run" and a manual run looks the same - the cull fix (39a1f2a07) is the
fix. Barrels in his cl_fadedbg log: alpha 2-3 at depth ~3,990, solid by
~3,240.

Known, left as is: an object one step short of solid (alpha 254) is drawn in
the translucent pass (no depth write), and a test forcing every object to 254
on Dam showed the truck's far faces through its near ones - so the frame an
object crosses solid <-> fading can look slightly different. That pass and
its render modes are Rare's (model.c), so it is the N64's behaviour too; not
pursued.
