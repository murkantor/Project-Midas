# N64 speed: `tickhz=hw`, the console's frame pacing on the PC

Written 2026-09-13 (murkantor: "Is there a way we can emulate the N64 hardware
speed and frame pacing and drops? ... Could we use the demos as a guide?").
Read when touching `src/boss.c`'s tick gate, `src/game/frametiming.c`,
`src/game/ramromreplay.c`'s demo pacing, or the per-frame counters in
`port/fast3d/gfx_pc.cpp`.

## What

`[display] tickhz=hw` (in-game "tick rate: hw", launcher "N64 speed") runs
the classic 60 Hz simulation but holds every frame for the number of
vertical fields the console would have needed to render it. The game then
gets the N64's frame rate, its slowdown in heavy views, and its stepped
motion, because the sim advances by the fields that elapsed exactly as it
did on hardware (`updateFrameCounters` from the measured delta). It is the
attract demos' pacing mechanism with the model in the recording's place.

## Why the N64 slowed down, and what the model counts

The RDP's fill rate is the bottleneck: 2-cycle mode (fog + AA + Z, nearly
every GoldenEye surface) at half a pixel per clock, with 8 bytes of RDRAM
traffic per Z-buffered pixel on a bus shared with the CPU, the RSP and the
VI; translucent layers repaint pixels; every textured draw stalls on a TMEM
load; the RSP transforms every triangle and also runs the audio task; the
CPU ticks every character. Frames start on a retrace, so times quantise to
whole fields.

The port executes the same display lists, so the RDP's work is reconstructed
exactly, not estimated: per frame the interpreter sums, at 320x240, the
screen area of every accepted triangle (1-cycle, 2-cycle, translucent
ZMODE_XLU, rects: the emitted x has the port's aspect pin undone, the
visible share of the bounding box stands in for clipping), counts TMEM
loads and their bytes, triangles, draws and DL commands
(`gfx_api.h PortHwLoad`, published as `g_PortHwLoadLast` when the frame
completes). The sim side counts characters ticked (`chrTick`).

## The model and its calibration

`ms = c0 + c1*fill2/1e3 + c2*fill1/1e3 + c3*fillx/1e3 + c4*fillr/1e3 + c5*loads + c6*lbytes/1e3 + c7*tris + c8*chrs`,
`fields = ceil(ms / 16.667)` clamped to 1..6 (`frametiming.c
portHwPaceFields`). Each attract demo tick records the fields the real
console spent before it, and the port replays Bond's route tick for tick
(proven 2026-09-13), so `GE_HWCAL=1` dumps, per demo tick, the recorded
fields next to the reconstruction of the frame that rendered the previous
tick. `scratchpad hwfit.py` fits the constants by least squares (each
sample's target is the midpoint of its field interval) with negatives
clamped, and reports the confusion between predicted and recorded fields.

### The fit (2026-09-13, 14 demos, 6,641 frames)

| term | constant | reads as |
|---|---|---|
| fixed | 13.17 ms | audio task, VI, scheduler, the fill the demos never vary |
| 2-cycle fill | 0.0279 ms per 1000 px | ~36 Mpixel/s effective (datasheet peak 31 before stalls; the constant absorbs the rest) |
| 1-cycle fill | 0 | too rare in GoldenEye to separate from the fixed term |
| translucent extra | 0.0510 ms per 1000 px | an XLU pixel costs ~3x an opaque one (read-modify-write, sorted) |
| rect fill | 0.0499 ms per 1000 px | sky cells and HUD texrects |
| tile loads | 0 (count) / 0.0281 ms per KB | ~36 MB/s effective TMEM DMA - the bytes, not the count, are what stall |
| triangles | 4.4 us each | the RSP's transform + clip per triangle |
| characters | 0.152 ms each | the CPU's animation + AI + collision per chr ticked |

Predicted field count equals the recorded one for 62% of frames and is
within one field for 97%; the misses sit almost entirely on the 2/3 and 3/4
boundaries (a frame recorded as 2 fields is predicted 3 half the time - the
midpoint targets bias upward, and the console's 2 could be anything from
16.7 to 33.3 ms). Recorded distribution over the demos: 2 fields 29%, 3
fields 44%, 4 fields 22%, 5+ 5% - the console lived at 15-30 fps in these
scenes, and so does `hw`.

First live runs (640x480 window, vsync off): Dam spawn 49.9 ms -> 3 fields
(20 fps, mean 3.06), Cradle start 52.8 ms -> 4 (mean 3.21), Archives
35.6 ms -> 3 (mean 2.75); 390 frames rendered per 1,200 pumps against 1,190
classic - the pump keeps its 60 Hz cadence and every rendered frame is held
for its fields, the sim advancing by the same fields.

## Load hitches (2026-10-12)

murkantor: "On Hardware, there is a slight freeze when loading like swapping
weapons." The console loads in-frame: drawing a gun, a guard's body
appearing, a room coming into view each DMA compressed bytes off the cart
and inflate them on the CPU before the frame can finish. The port has the
data at hand, so `hw` charges the N64's cost and the next hold adds it on top
of the render model (`frametiming.c portHwNoteLoad`). The render part keeps
its 6-field cap; a frame with loads can be held up to 30 fields.

Every load is charged by its **compressed** size (the 1172 stream stores no
inflated size), at `PI + INFLATE` ms per KB:

| site | what it charges |
|---|---|
| `ob.c fileIndexLoadToBank / ToAddr` (`portHwNoteFile`) | the file's ROM span from the cart's own directory (`romdataFile`), whether the port served it from the ROM or the compiled copy |
| `image.c texLoad` | a texture's span in the images segment when it is actually inflated |
| `objecthandler_2.c load_object_fill_header`, private pool (the hands, Bond's intro body) | EVERY texture in the header: the N64 re-inflates them into a fresh pool on each swap, while the port's persistent model pool would skip them; texLoad's own notes yield meanwhile |
| `ob.c obLoadBGFileBytesAtOffset` | a room's compressed chunk |

**Stage loads** take the console's time too. Everything `lvlStageLoad`
charges (the bg file, setup, text, every model and texture the stage
instantiates) becomes the stage's load time instead of a hitch on its first
frame (`portHwLoadStageLoaded`), and `boss.c` holds right after
`lvlStageLoad`, before `waitForNextFrame`, until wall time since the load
began reaches it. The scheduler keeps pumping (the hold waits on the retrace
queue the main loop drains next), so the window stays live. The first tick
then measures the long load as the N64's does; lv.c zeroes the delta while
controls are locked and `GE_TICKMAXSTEP` caps it, as for any load. Charged
(GE_HWDBG=1 prints `stage load took X ms here, held to Y ms`): Dam 662 ms,
Facility 644, Cradle 370 - against 16-54 ms of real PC load. Only cart DMA
and inflate are modelled; the console's CPU work during a load (setup
parsing, model instantiation) is not, so real loads will run longer until the
rates or a stage term are tuned against hardware timings.

Measured on Dam (GE_HWDBG=2): drawing the
silenced PP7 = 7.5 KB file + 12 textures = 25.8 ms, frame held 5 fields
against the scene's 3; Bond's intro body + head = 17 ms; room streaming
during the intro flight 2-37 ms.

The file rates are **fitted to a real console** (2026-10-17, the N64 bench
ROM in the goldeneye_src_mod `n64-bench` worktree, 867 file loads across
every mission, 00 Agent): cart DMA 174 us per read + 0.2025 us per byte;
inflate 714 us + 1.254 us per compressed byte during a stage load and
326 us + 1.479 us per byte in play, where the other threads share the CPU
(median error per file 16% / 6%, total error 0%). They are per item, so a
mod's own files are charged by their own sizes. `GE_HWLOAD_SCALE=<x>` scales
them; `GE_HWLOAD=0` turns the hitches off; `GE_HWDBG=1` prints each hitch,
`GE_HWDBG=2` also every load as it is charged.

**Texture decode and stage setup** are charged too (bench v2, 2026-10-17,
31 stage loads): they are most of a console load. Real console load to first
frame: Dam 6.21 s, Jungle 7.11, Aztec 4.73, Silo 4.61, Egypt 1.43,
Complex 4P 1.30.

- *Textures*: each decoder notes image 0's format, size, method and colour
  count (`portHwTexInfo`, image.c) and `portHwTexDecoded` prices it per
  method (`portHwTexDecodeUs`), fitted to 10562 texture records: median error
  15% per texture, within +-9% per stage. HUFFMANBLUR textures are the costly
  ones (~5 ms + 1.1 us/pixel). The price is remembered by texture number for
  the hands' private-pool loads, which charge from the model header.
- *Setup CPU*: the tile matchers dominate (Dam 3.1 s, Jungle 4.8 s, matching
  every pad to a stand tile, with a nearest-tile search over every tile for
  pads not on their named tile). Their calls and steps are counted in
  `g_PortHwWork` (stan.c, loadobjectmodel.c, chr.c) and priced at the end of
  the load: stanMatchTileName 70 us/call + 0.79 us/tile, the nearest-tile
  search 222 us/call + 11.7 us/tile + 19 us/point. The rest is fit per stage
  (rms 48 ms): 12 ms + 0.69 ms/guard + 0.83 ms/object + 0.52 ms/texture +
  0.37 ms per cart KB.
- *bg header*: the console reads the bg file's front matter; the port uses it
  in place, so `portHwNoteBgHeader` charges the two reads from the cart header.

Checked offline against the console's own counts: every mission within +-8%
of its measured load (median 3%). Not charged: the ~10-20 ms of font and
other non-file reads at the start of each load. `GE_HWDBG=1` prints
`stage load cart+decode X ms, setup cpu Y ms (...)` with the counts, to
compare a stage against the bench log.

## Knobs

`tickhz=hw` (or `-1`); `GE_HWSCALE=<f>` multiplies the prediction (1.0 = the
fit; 1.2 makes the console 20% slower); `GE_HWDBG=1` prints the prediction
and the workload once a second; `GE_HWCAL=1` the calibration dump during
a demo. `room_cache` is forced to 0 while `hw` is on (retained rooms bypass
the interpreter's fill counters). Demo playback and recording keep their own
pacing.

## Honest limits

- A fit, not an emulation: the constants are effective rates, right in the
  aggregate over the demos' scenes, unmeasured in what the demos lack -
  explosions, many simultaneous guards, heavy smoke. `GE_HWSCALE` is the
  knob for taste until real-console comparisons exist.
- The fields are whole numbers, so every sample carries up to 16 ms of
  uncertainty; the fit resolves the constants only to the extent thousands
  of samples average that out.
- The hold is wall time from the last tick (the demo gate's test), so the
  presented frame rate is 60 / fields at vsync 60; at other refresh rates
  the holds are the same milliseconds, not the same scanout cadence.
- Frames faster than one field all read as one field on the console; the
  model cannot go below one either.
- Load hitches follow the PORT's residency, not the console's: textures
  loaded through the shared pool (chr bodies, props, room walls) are charged
  the first time the port inflates them, and the port's model pool outlives
  the stage, so a texture the N64 would reload on the next stage is free
  here. Rooms are charged when the port loads them, and the port's room
  memory may keep rooms the console would have evicted. Hand models are
  exact (charged in full every swap).
