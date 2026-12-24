# ALPHA_CVG_SEL: why shot lights (and any vertex-alpha world geometry) went see-through

Read this when touching the fast3d blender translation (`use_alpha` /
`texture_edge` in `gfx_pc.cpp`, the fragment-shader tail in
`gfx_opengl.cpp`), `lightfixture.c`, or when a report says BG geometry is
"transparent" / "mostly transparent" on PC where the N64 draws it solid.
Landed 2026-08-22 (murkantor report: Dam tunnel strip light goes fully
transparent when shot; N64 shows a dark tinted strip). Triage row F4.2.

## The symptom chain

1. `lightFixtureBreak` (lightfixture.c) darkens the hit fixture's room
   vertices in place: `cn[0..3] >>= 2` - **including alpha** (0xff → 0x3f).
   On N64 that alpha byte is irrelevant: room DLs run with `G_FOG` in the
   geometry mode, so the RSP overwrites shade alpha with the fog factor
   before the combiner ever sees it; only the RGB quartering shows.
2. The fixture tris draw under GE's world render mode, e.g.
   `other_mode_l = 0xC8102078` = `G_RM_FOG_SHADE_A` in cycle 1 and
   `AA_EN|Z_CMP|Z_UPD|IM_RD|CVG_DST_CLAMP|ZMODE_OPA|ALPHA_CVG_SEL|
   GBL_c2(CLR_IN, A_IN, CLR_MEM, 1MA)` in cycle 2 - Rare's OPA surface with
   `1MA` where the SDK macro has `A_MEM`. The combiner for the lamp run is
   alpha = TEXEL0.a × SHADE.a (the -24 `fc26a004 1f1093ff` LERP).
3. **RDP rule:** `ALPHA_CVG_SEL` set and `CVG_X_ALPHA` clear means the
   blender's pixel alpha is the *coverage*, not the combiner alpha. Every
   interior pixel is full coverage → written opaque; the combiner alpha only
   matters for alpha-compare. That is how every `AA_*_OPA_*` mode in the
   SDK gets antialiased edges on opaque surfaces, and why N64 cut-out
   textures need `TEX_EDGE` (= `CVG_X_ALPHA|ALPHA_CVG_SEL`) to show holes.
4. fast3d's translation only looked at the M/B muxes
   (`CLR_MEM` + `1MA` → "alpha blend with combiner alpha") and ignored
   `ALPHA_CVG_SEL`. Healthy world geometry survived because tex.a × 1.0 is
   opaque for opaque textures; the broken fixture became
   tex.a × 0.247 over a dark wall - fully see-through in practice. The same
   path applies to ANY room vertex with authored alpha < 255 (the N64 never
   honoured it; the port did).

## The fix (renderer, one rule)

`gfx_pc.cpp` `gfx_sp_tri1`: `alpha_cvg_sel = use_alpha && !texture_edge &&
(other_mode_l & ALPHA_CVG_SEL) && c2 A-mux == G_BL_A_IN`. When set, the
draw gets `SHADER_OPT_ALPHA_CVG_SEL` (new bit in gfx_cc.h, plumbed through
gfx_cc.cpp); the fragment shader (gfx_opengl.cpp) forces `texel.a = 1.0`
*after* the alpha-compare tests - under `G_AC_DITHER` the dithered compare's
zeroed pixels are turned into a `discard` first, so noise-rejected pixels
still vanish. Alpha blending state is left on (alpha 1 makes it a no-op);
`use_alpha` stays true so the alpha combiner and alpha-compare keep working.

**SCOPE: all cycle types (the `297ecc97` behaviour).** A same-day scoping
to 2-cycle only (`afa328a3`) was REVERTED the same evening: it reacted to
"objects have the wrong texture pinned on them" in the wander soak, which
turned out to be Left 4 Dead 2 holding the GPU during the captures (see
`docs/port/f2-object-textures-park-2026-08-22.md`), not this rule. The
1-cycle model-DL mode `0x00502078` (PASS | OPA-1MA, IA/I textures, no fog;
Bunker 1/2, Frigate, Runway, Silo) therefore draws opaque again, which is
also what the RDP does (1-cycle uses the PASS half → CLR_IN written
straight, the 2-cycle half → coverage alpha; both opaque). Re-verified on an
idle GPU: Dam strip light dark pane, Silo guards/drums textured.

Census (GE_LIGHTDBG `vtxalpha<255` per room, 20 stages with GE_DRIVE
wander, 900 frames each): **zero** rooms with authored vertex alpha < 255 in
any loaded room. So the only world geometry this rule changes in practice is
(a) shot light fixtures (their `>>2` alpha) and (b) any world texture with
translucent texels drawn under the 2-cycle world modes - nothing else was
measurably affected, which matches the A/B sweep.

The rule deliberately does NOT touch:
- `CVG_X_ALPHA` modes (TEX_EDGE family) - fast3d's threshold emulation
  stays (cut-outs, billboards, the "Depot lamp" in `DL_LUT_PRIMARY_ADDFOG`).
- Modes whose c2 A-mux is not `A_IN` (A_FOG / A_SHADE / 0): ALPHA_CVG_SEL
  replaces the pixel alpha that feeds `A_IN` only.
- Modes without `ALPHA_CVG_SEL` (all `XLU_*`, `PCL_*`, `CLD_*`).

`GE_NOCVGSEL=1` restores the old blend-by-combiner-alpha behaviour (A/B).

## Diagnostics kept in tree

- `GE_LIGHTDBG=1`: lightfixture.c logs every fixture directory entry as it
  opens (room, DL run, the SETCOMBINE/SETOTHERMODE commands in the 64 cmds
  before it, first tri's vertex colours + WORLD position → spawn coords for
  a headless repro), every vertex darkening (before/after bytes), redarken on
  room reload, and each BREAK. gfx_pc.cpp adds (a) a tri trace keyed on the
  post-break alpha 0x3f (full RDP state of the darkened tris) and (b) a
  census of every other_mode_l the new rule touches, once each, with frame,
  NDC position and whether it went OPAQUE or stayed blend.
  Model DLs also pass through `texLoadFromGdl` (portConvertModelGdl) and
  vanilla registers their light-texture runs as fixture entries too (quirk,
  harmless); the dump skips those (`g_LightDbgRoomLoad` set by bg.c).
- Headless repro: `GE_TICKHZ=60 GE_SKIPINTRO=1 GE_STAGE=dam GE_LIGHTDBG=1
  GE_SPAWNXYZ="14940,-106,18080,11.5,11.6" GE_FRAMES=700 GE_SHOT=650
  GE_AUTOFIRE=300` - one PP7 round breaks the amber strip (room 124,
  IMAGE_LINEAR_LAMP 1383); `shot_00650.bmp` shows it. Note `tickhz=0`
  (uncapped) in midas.ini stalls headless runs at gfxtasks=0 - pass
  `GE_TICKHZ=60`.

## Blast radius / what was measured

The rule changes every world tri GE draws (all rooms run under the
ALPHA_CVG_SEL+1MA family), so a 12-stage A/B sweep (start-pad view, frame
400, fix vs `GE_NOCVGSEL=1`) was run; results below. Census of touched
modes: `0xC8102078` (world, fogged), `0x00502048` (2-cycle AA_OPA with 1MA,
untextured draws), plus the stage-specific variants the sweep lists.

Results (2026-08-22, build_win, 640x480, fix vs `GE_NOCVGSEL=1`):
- Boot sequence frames 5..125 (Rare logo / legal / menu path): **pixel-identical**.
- 10 stages at frame 1200 (dam, facility, bunker1, frigate, jungle, caverns,
  control, depot, aztec, archives): 2-20% of pixels differ by >8 but only
  0.07-1.6% by >64, and every `_ab.png` diff image is pure silhouette/edge
  noise from the intro-camera or Bond-sway phase being a frame apart between
  two separate processes - no filled region changes anywhere. (A first sweep
  at frame 400 was discarded: one process had skipped the intro camera and
  the other had not, which is timing, not rendering. Take A/B shots late.)
- murkantor, in play, on the Dam strip light: "That looks good now".
- Linux tree (`build_linux`) compiles with the change.

## Honest limits

- Coverage itself is not emulated: AA edge pixels on N64 blend by partial
  coverage; here every pixel of the tri is opaque (same as every other PC
  N64 renderer without per-pixel coverage).
- The RSP's "G_FOG overwrites shade alpha" behaviour is still NOT modelled
  (`gfx_sp_vertex` keeps `color.a = cn[3]`); it no longer matters under
  ALPHA_CVG_SEL modes, but a fogged draw under a genuine XLU mode whose
  combiner reads SHADE alpha would still see the vertex byte instead of the
  fog factor. Known latent, no symptom on file.
