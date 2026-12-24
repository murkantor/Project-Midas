# Narrow tiles: wrap mask vs load line (F2.2/F2.3 weapon pickup textures)

Read this when a model/world texture renders as flat black / garbage
columns / "wrong texture pinned on", or before touching the fast3d texture
importers (`import_texture_*`, `ge_upload_masked`), the draw-time UV
normalisation (`tex_width/tex_height` in `gfx_sp_tri1`) or the texture
cache key. Landed 2026-08-22 (murkantor's RC-P90 / Moonraker world-model
references vs our black rails).

## Symptom

RC-P90 and Moonraker world pickups (chrfnp90 / chrlaser, runtime-spawned
or setup-placed alike) drew their top rail as a black bar with three
notches; N64 shows a dense light-grey ribbed magazine. First read as
"texture RGB lost, alpha kept" (the parked 2026-08-21 F2 lead).

## Root cause

The rail is texture **874: a 4x16 CI4 strip, drawn with `masks=2` (wrap
every 4 texels), `maskt=4`, `cms=WRAP`, tile size 4x16** (`GE_TRACE_TEXNUM=874`
gives `line=8 masks=2 maskt=4 cms=0 uls=2 lrs=14`). Texture loads are
8-byte-line granular, so a CI4 texture narrower than 16 texels is loaded
with padding columns of whatever follows it in memory. The RDP never samples
the padding: the wrap mask folds the coordinate at 1<<masks (4). fast3d sized
the GL texture from the line (16 texels) and let GL_REPEAT wrap at 16, so 12
of every 16 sampled texels were padding - black. Same story for 879 (1x16
CI8, loaded 8 wide, clamp - survived because clamp was already handled via
the tile size) and for every narrow texture with a wrap mask.

How it was found: `GE_TEXDUMP_ALL` + `GE_TRACE_TEX` (now prints the pool
texture number via `ge_texnum_of`/`ge_texrec_of`, which walk the model
pool's `struct tex` records - NOT the old `addr-8` folklore, which is wrong
for this pool) showed 874 uploading as 16x16 with only 4 real columns, and
`GE_TRACE_TEXNUM=874` gave the mask. Images 1514/1608 are genuine 1x1
12-byte colour swatches (not a dims bug); 872 is the Moonraker's other rib
texture (16x16, fine).

## Fix

- `ge_upload_masked(rgba, w, h, tile)` (gfx_pc.cpp): every linear importer
  (rgba16/rgba32/ia4/ia8/ia16/i4/i8/ci4/ci8) uploads through it; when the
  tile's wrap mask is NARROWER than the decoded image it crops the upload to
  `1<<masks` x `1<<maskt` in place. The opposite case (mask WIDER than the
  line - Rare's water shimmer) keeps its RGBA16 special case untouched.
- `gfx_sp_tri1`: `tex_width/tex_height` apply the same rule so UV
  normalisation matches the cropped upload.
- `TextureCacheKey` gains `masks, maskt` (gfx_pc.h): the same bytes drawn
  with a different mask must not reuse a cropped entry.
- `GE_NOMASKCROP=1` restores the old behaviour (A/B).

## Verification

- Dam, `GE_SPAWNWEAPON=laser,rcp90`, 1280x960: both rails now ribbed like
  the references (`f2retest/moon_before_after.png`, `rcp_before_after.png`);
  murkantor watched the capture: "That moon looked good", "And RCP".
- 12-stage frame-1200 A/B sweep (fix vs `GE_NOMASKCROP=1`):
  dam, facility, surface, bunker1, frigate, jungle, control, depot, aztec,
  archives, silo: only camera-sway / Bond-bob speckle in the diff images,
  no structural change anywhere (`maskcrop_sweep/*_ab.png`). Caverns
  differed wholesale, but three back-to-back runs of the SAME build differ
  from each other just as much (guards engage Bond at the start pad; health
  bars, hit flashes, sway) - combat nondeterminism, not rendering; its crop
  census lists only texture 874 (a weapon strip). murkantor watched the weapon
  capture: "That moon looked good" / "And RCP".
- Which textures the crop touches at all: see the census section below
  (`GE_TRACE_TEX=1` logs `tex: MASKCROP num=...` once per texture).

## Census: which textures the crop actually touches

20 stages (dam facility runway surface bunker1 silo frigate surface2 bunker2
statue archives streets depot train jungle control caverns cradle aztec
egypt), start pad + 900 frames of `GE_DRIVE=1` wander, `GE_TRACE_TEX=1`,
one `tex: MASKCROP` line per texture (`maskcrop_census/*.txt`). Only FOUR
distinct textures are affected anywhere:

| texture | decoded → cropped | where | meaning |
|---|---|---|---|
| **874** CI4 | 16x16 → 4x16 (masks=2) | archives, caverns (guards' weapons / pickups; the Dam spawn test) | THE fix - the RC-P90/Moonraker rail rib strip |
| 1980 CI8 (chr shadow) | 32x43 → 32x32 (maskt=5) | surface | mip-chain tail rows loaded in the same block; N64 wraps at 32 too; tiles never address past row 32 → visually neutral |
| level I4 (num n/a) | 64x87 → 64x64 (maskt=6) | dam, runway | same mip-chain-tail case, neutral |
| level CI8 (num n/a) | 16x16 → 16x4 (maskt=2) | depot | a genuinely 4-row strip wrapped vertically - now wraps at 4 rows as on N64 (Depot A/B at frame 1200 showed no structural diff, so its UVs stay within 4 rows or the surface is tiny) |

So the practical answer to "what else did this fix" is: the two weapon
pickups (and any guard-dropped RC-P90/Moonraker, same models) - no other
model or world texture in the shipped stages is narrow-with-wrap in the
broken direction. The mip-tail cases were silently wrong before and are
now hardware-exact, but nothing visible rides on them.

## Diagnostics kept

- `GE_TRACE_TEX=1` import lines now carry `num=` (pool texture number) and
  `rec=WxH lods= rfmt= rdepth= lut= off=` from the pool record.
- `GE_TRACE_TEXADDR=hex` / `GE_TRACE_TEXNUM=n`: RDP state of every tri that
  samples that texture (combiner, env/prim/fog, geometry mode, vertex
  colours, tile fmt/siz/pal/lut/line/masks/cms/size) - "decodes fine in the
  dump but draws wrong" is answered in one run.
- Harness: `GE_AUTOBTN=0x4000,120,700,1` pulses B to skip the Dam intro
  cameras; `GE_AUTOSTICK` +y is LOOK UP in this control style.

## Honest limits

- Cropping happens at import; the cache key now includes the mask, so a
  texture used under two different masks costs two cache entries (rare).
- Only the "mask narrower than line" direction is handled generically; the
  "mask wider than line" direction is still RGBA16-only (the only known user).

## The opposite case, any format: mask-wrapped tiles (2026-10-15, Dam's water)

murkantor: Dam's water "feels off" - "the top transparent effect texture is too
small and the repeat is slightly corrupted". It is NOT Frigate's sky/water
path (Dam's environment has `IsWater = 0`; Frigate's 1) and must not become
one (murkantor: "make sure that we don't try to change dam's water to a strange
sky hybrid like Frigate").

**Root:** the water's two scrolling layers draw texture 1511 (32x32 CI8)
through a tile Rare redeclares with a 16-byte line and masks=5 (32). The
RDP's TMEM address is `t*line + s`, so s past the line runs on into the next
rows - the shimmer is built on that. `import_texture_rgba16` always rebuilt
this addressing (Frigate's RGBA16 water); every other importer decoded 16
texels a row and the crop above cut it to 16x32, so the overlay repeated
every 16 texels with the wrong rows ("too small", "corrupted repeat").

**Fix:** `ge_upload_masked` (gfx_pc.cpp) - when the S mask is wider than the
decoded row (and maskt is set), rebuild at `1<<masks x 1<<maskt` with
texel `(t*row + s) mod loaded` for every format; `gfx_sp_tri1` sizes the UVs
by the same rule (`ge_maskwrap_tile`). A tile only TALLER than its data is
left alone. RGBA16 keeps its own path. `GE_NOMASKWRAP=1` = old decode (A/B).
Plain malloc buffer (no static destructor in render-thread code).

**Census** (`GE_TRACE_TEX=1`, `tex: MASKWRAP` once per address; `MASKWIDE`
now dedupes by address - unpooled textures all read num=-1, which hid 1511):
besides the water, non-power-of-two rows (40/48/56/80/96/144 texels) that
wrap at the next power of two on dam, frigate, runway, surface. Texels inside
the row are unchanged; only reads past it now behave as on hardware.

**Proof:** murkantor's spot `GE_SPAWNXYZ=1032,-475,-7471,184,-8`: the overlay's
ripples double in size, the short regular repeat is gone (runs ~1 frame of
scroll apart, which cannot double the period). Side effects, GE_FIXEDTICK +
head_roll=0, frame 600 with a control run: Dam spawn 0 px, Runway 0, Surface
0 (control 16431 - its weather), Frigate = control (280). Neither
GE_NOMASKCROP nor GE_DETAILHACK changes the water (0 px): the crop and the
Temple detail-LOD change are ruled out. murkantor's in-play verdict PENDING.
