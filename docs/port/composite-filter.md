# Composite filter (Classic Mode) - 2026-10-14

## What

murkantor: "for classic mode, can we add some kind of composite filter that
simulates dot crawl too". `[display] composite` (0/1, default 0), a
**Composite** row on the Video page (folder and watch), above Classic Mode
because Classic Mode does not force it. It acts only inside Classic Mode's VI
resolve (`gfx_opengl_resolve_n64_aa`), at the 240-line picture, before the
soft upscale to the window - so the artifacts sit at the console's scale.

## How (gfx_opengl.cpp, vi_prog[3] / fs4)

A third VI pass, vi_tex[1] -> vi_fbo[2], then the present blits vi_fbo[2]:

- RGB -> YIQ; I and Q modulated on the colour subcarrier at 0.5866 cycles
  per N64 pixel (3.579545 MHz over the VI's ~6.1 MHz pixel clock, 320 pixels
  across 4:3; `uScale` = N64 pixels per source pixel = 240 / the frame's
  height, square pixels).
- The composite signal Y + I cos + Q sin is sampled at quarter-pixel steps,
  +/-4 N64 pixels.
- Decode: luma = the signal averaged over one subcarrier period (a notch -
  what leaks through is the dot crawl); I and Q = signal x carrier,
  Gaussian low-passed (I wider than Q, as broadcast).
- Phase steps half a cycle every line and every frame (227.5 cycles a line,
  263 lines a 240p frame), so the crawl checkerboards and shimmers.
- `GE_COMPOSITE_FREQ` overrides the cycles-per-pixel (tuning).

Not in Line Mode (the cheat replaces pass 2). Compiled optional: if fs4
fails to compile, the VI resolve runs without it.

## Honest limits

- Screenshot-checked on Dam and Surface in Classic Mode: colour bleed,
  softening, rainbowing on saturated edges. The dot crawl is faint after the
  bilinear upscale - a strength knob is the obvious next step if wanted.
- Classic Mode only (needs the N64 AA resolve: multisample textures, GL 3.2).
- Not tuned against a capture from a real console.

Read this when touching: gfx_opengl.cpp vi_init / resolve_n64_aa, Classic
Mode's VI passes.

## Classic Mode takes the menus too (2026-10-14)

murkantor: "we want classic mode to affect the menus too please" - and composite
stacks on it. `videoRenderLines` (video.c) sets the frame's line count:
Low Res keeps to mission frames (murkantor 2026-08-31), but with Classic Mode on a
non-mission frame renders at the VI's own lines - the folder's 440x330 at
330, the 640x480 menu mode at 480 - so each screen is the console's
resolution, never squeezed to 240. The composite pass takes its scale from
the native viewport (`SCREEN_WIDTH` / `SCREEN_HEIGHT`): N64 pixels per source
pixel = native height / frame height, subcarrier cycles per pixel = 0.5866 x
320 / native width. Screenshot-checked on the Video sheet: off = crisp glyph
texels, Classic = 330 lines softened, Classic + Composite = rainbow fringing
and crawl on the text edges (much stronger on dark-on-light text than in the
dark Dam scene). Composite is still its own toggle and needs Classic Mode.

## Bundled into Classic Mode (2026-10-14)

murkantor: "It should just bundle within it and not be a separate toggle." The
Composite rows are gone (folder, watch, option table); the filter runs
wherever Classic Mode's VI resolve runs (`gfx_composite` = 1 in video.c). An
ini's day-one `composite=` line is accepted and ignored (no "unknown key"),
and is no longer written. `GE_NOCOMPOSITE=1` turns it off for A/B.
Verified: Classic Mode with an old `composite=0` line still shows the
composite fringing; the Video sheet has no Composite row. (The sections
above that mention a `[display] composite` key / Composite row describe the
first cut.)

## A Classic Mode part again (2026-10-18)

murkantor: "Classic Mode toggles are missing the Composite Video filter". The
CLASSIC page has a Composite Video row, `[display] classic_composite` (part
bit 9, default 1). Off runs Classic Mode without the composite pass;
`gfx_composite` follows the part. `GE_NOCOMPOSITE=1` still turns it off.

## Saturation and brightness, -5% each (2026-10-14)

murkantor: "turn the saturation down by like 5%" then "turn the brightness down 5%
also". The decode's chroma gain is 1.9 (was 2.0) and the output is x0.95.
Measured on the Video sheet's paper against plain Classic Mode (no
composite): value 198.4 -> 187.7 (-5.4%), saturation 66.3 -> 63.5 (-4.2%).

## Independent of the N64 AA part (2026-10-21)

murkantor/Project-Midas#65: turning the CLASSIC page's N64 AA row off also lost
the composite pass and the soft upscale (the frame was presented nearest, which
read as 2D filtering off). Classic Mode now always runs the VI resolve; N64 AA
off only zeroes the pass 2 edge blend (`gfx_vi_blend`), and MSAA is floored at
2x instead of 4x so the resolve still has samples to read.
