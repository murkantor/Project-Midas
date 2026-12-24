# Reading a user's log for a performance report

*What the always-on diagnostic lines in `Data/Logs/ge_direct.log` (since 2026-10-15; next to
the exe before that) say, and how
to turn them into a verdict when nobody is there to ask. Read when a user reports low
fps, stutter, laggy mouse or "unresponsive controls", and before touching the stats line
in `port/fast3d/gfx_sdl3.cpp` (`gfx_sdl_update_title_stats`), `sysLogSystemInfo` in
`port/src/sysstubs.c`, or the `ge: video: config:` line in `port/src/video.c`.*

Added 2026-09-19 after a user report whose log could not name the GPU, the frame rate or
the settings in effect. Everything below is always on - no env var, no debug flag -
because the person sending the log will not be asked twice.

## Boot lines

| line | source | what to read off it |
|---|---|---|
| `GL: vendor:` / `GL: renderer:` | `gfx_opengl.cpp` | Which GPU served OpenGL. Intel / AMD integrated on a laptop with a discrete GPU = the exe landed on the wrong one. `GL: WARNING: ... SOFTWARE renderer` = no GPU driver at all (GDI Generic, llvmpipe). |
| `SDL: drawable WxH, video driver` | `gfx_sdl3.cpp` | Real pixel size of the window. |
| `SDL: display N '<name>' WxH @ RHz (desktop ..., D dpi)` | `gfx_sdl3.cpp` | Every display. Refresh rate bounds what vsync can deliver; a 1536x864 desktop is 1080p at 125% scaling (laptop-shaped). |
| `ge: sys: build <number>-<YYYYMMDD> commit <hash> (sysstubs.c compiled ...)` | `sysstubs.c` | Which exe produced the log: the Project Midas build stamp, the same string the legal screen shows, plus HEAD's short hash. `<number>` is git's commit count on HEAD, the date is the day the build ran (`scripts/port/buildinfo.cmake`, run by the `ge_buildinfo` target on every build). The count is per branch (two branches can share it) and is 0 from a shallow clone; the hash is what names the code. The compile time after it is that one file's and can be older. Uncommitted work moves neither the number nor the hash. Older builds print no `commit`. |
| `ge: sys: cpu '<brand>'` / `N logical cores, RAM` | `sysstubs.c` | Machine class. High RAM load = paging. |
| `ge: sys: Windows M.m build B` | `sysstubs.c` | Via `RtlGetVersion` (the documented call lies without a manifest). `(Wine/Proton)` when it is not Windows at all. |
| `ge: sys: timer resolution X.XXms` | `sysstubs.c` | Must read ~1.00ms. Both pacers `Sleep()` to within 1-2ms of their target and spin the rest; at 15.6ms every sleep overshoots and the frame rate collapses. |
| `ge: sys: env GE_*=...` | `sysstubs.c` | Every override in the environment - these beat `midas.ini` silently. |
| `ge: sys: power: on AC / ON BATTERY / BATTERY SAVER ON` | `sysstubs.c` | Re-printed by the stats tick only when it changes (the plug comes out mid-session). |
| `ge: video: config: ...` | `video.c` | The EFFECTIVE settings. `swap interval` is what the driver granted, not what `vsync=` asked for - a control-panel override shows up here. `limiter` is the gfx frame limiter's target: 0 whenever `tickhz != 60` (the pump paces instead). |
| `ge: video: render thread ON/OFF (<who decided>; tickhz=N)` | `video.c` | ON queues a frame: input latency. Auto = ON when `tickhz != 60`. |
| `ge: audio: opened the default device on driver '<d>': ...` / `output device N of M` | `audio_pc.c` | Which SDL audio backend played and the format it granted. Missing, with `driver '...' could not open` / `no audio device could be opened` before it = no sound at all; the mixer still runs on the wall clock and the open is retried every 2 s, or up to 30 s when an attempt is slow (logged on the first failure and every 30th; `a device opened after N failed attempts` = it recovered). `SPA_PLUGIN_DIR unset - using ...` = the Linux build pointed a 32-bit PipeWire at its 32-bit plugins. |
| `ge: audio: first nonzero sample ...` | `audio_pc.c` | The mixer produced sound. A device line with no such line = the synthesizer is outputting silence, not the device. |
| `ge: audio: last N s: the device drained X Hz of the 22050 Hz stream (xR) \| F frames in, I of them inserted, H held back` | `audio_pc.c` | Once, 3 s after a device opens; again every 10 s only while R is more than 2% off 1.000 (then it ends `WRONG RATE, the sound plays at that speed`). The device, not the game, sets the pace: a device that drains faster than it says makes the audio thread insert frames to hold its floor, so music and effects play faster and higher with NO `ran dry` line - a "the audio is way too fast" report with an otherwise clean log (first seen on a SteelSeries Sonar virtual device, 96000 Hz / 8 ch / 256-sample buffer). `inserted` near `frames in` = the game is following an over-eager device; `held back` large = the device drains slowly. `ge: audio: the device changed format since it was opened: ...` after it = the format in the open line no longer holds. |
| `ge: audio: the device plays at Rx speed at its own rate (A Hz) - opening it again at B Hz`; `the device plays at Rx speed - corrected, the sound now goes out at Fx` | `audio_pc.c` `portAudioRateFix` | The device takes samples at another speed than it reports (virtual mixers and surround drivers). Two windows in a row over 3% off trigger it, 2-3 s after the open. First, on WASAPI and with no `[audio] rate=`, the device is opened again at a rate that is not its own, so Windows resamples; if it is still off, or on another driver, the stream's frequency ratio is changed. The next `device drained` line should say about x1.000. |
| `ge: audio: last N s: queue ran dry ...` | `audio_pc.c` | Only when nonzero. Sound is mixed on its own thread (`ge-audio`), so the main loop cannot starve it: `ran dry` = the device found the queue empty (crackle); a long `longest gap between frames` with it = the audio thread itself was held off (a device open or close that blocked, a starved core), without it = the device drains faster than the frames arrive; `slack S+B frame(s)` = the `[audio] slack` setting S plus B frames the game added by itself (each dry queue adds one, logged as `keeping N more frame(s) queued`, eased back after a quiet minute); `skipped as invalid` = the mixer refused a frame (silence, with a one-off `audio frame skipped` line naming the address); `device has played nothing` = a stalled device; `closing the stalled device to reopen it (reopen N)` follows 2 s later if it stays stalled (first and every 30th logged). The retry and reopen follow murkantor/Project-Midas#69 by JayBeest. |

## The stats line

Every ~10s:

```
ge: stats: 60fps 60tps | tick60 pump60 | idle26% gl0.1 lim12.0 swp0.0 | pmp4.4 joy0.0 aud0.0 | draws 4 rn56Hz | since last: min 60fps worst 17.0ms | ev 3/s mouse 2/s
```

The part before `since last` is the title-bar line (`GE_TITLESTATS=1`) and averages the
last 500ms only. All ms figures are per frame.

| field | meaning |
|---|---|
| `fps` / `tps` | frames presented / sim ticks per second that advanced at least one 60th. Each tick counts once however many 60ths it carried, so `tps` = min(fps, 60) by construction: below 60 fps it equals fps even at full game speed, and it cannot show slow motion (see `tick-rate-binding.md` section 6). |
| `tick` / `pump` | configured sim rate / pump iterations per second actually achieved. |
| `idle%` | wall time the PUMP pacer spent waiting. |
| `gl` | display-list translate + GL submission. CPU work. |
| `lim` | the gfx frame limiter's sleep (only when `limiter` is non-zero). |
| `swp` | `SDL_GL_SwapWindow` - vsync wait or GPU backpressure. |
| `pmp` / `joy` / `aud` | whole pump / controller read / N64 audio synth. |
| `draws` / `rn` | draw batches per frame / raphnet adapter polls per second, SUMMED over every channel - not the rate one pad sees. Read the `raphnet: rate` line below for that. |
| `min fps` / `worst ms` | lowest 500ms fps and the single longest frame over the WHOLE interval since the previous stats line - the averages hide hitches, this does not. The first line of a run carries the boot hitch. |
| `ev` / `mouse` | SDL events drained per second / of which mouse motion. |

## The raphnet rate line

Every ~10s while the raphnet poller thread runs (`port/src/raphnet.c`, `raphnetPollLoop`):

```
ge: raphnet: rate | ch0 140Hz hot pad | ch1 4Hz idle empty | exchange avg 6.8ms max 12.1ms, 144/s, 0 confirms
```

| field | meaning |
|---|---|
| `chN <n>Hz` | how often that channel's cached sample was refreshed - the rate the game actually sees that pad at. Console reads at 60Hz; a tap shorter than one refresh interval never reaches the game. |
| `hot` / `idle` / `off` | hot = the game read it in the last 2s, swept every pass; idle = active but unread, rescanned every 250ms; off = never read. |
| `pad` / `empty` / `error` | the last answer for that port. |
| `exchange avg / max` | one USB round trip (SetFeature + GetFeature retries). This is the ceiling: one hot pad refreshes at roughly 1000 / (avg + 1) Hz. Slow here = the host controller / hub, not the game. |
| `confirms` | re-exchanges spent confirming a pad that went missing. Should stay near 0. |
| `rumble writes` | Rumble Pak writes (arm + motor) that shared the bus with the pad reads. Capped at one per 100ms per channel (`RN_RUMBLE_MIN_MS`; an arm edge can add one extra write). Hundreds with the fire button idle means something is wrong. |

`ge: raphnet: no Rumble Pak answered on chN` (once) = no pak in that controller. The arm is then retried every 3s instead of on every poll.

**Rumble costs pad reads (2026-09-19, "can't fire as fast as I press", lag while holding Z).** `padN_rumble` defaults on, so the game always thinks a pak is in. Before the fix, a failed pak write left the poller's `rumbleHave` behind its `want`, so with NO pak the same failing arm write ran on every sweep, ahead of every pad read, from boot on. With a pak, every motor pulse while firing was a write queued ahead of the next read. Now stopping an unarmed motor is a no-op, a pak that doesn't answer is left alone for 3s, and motor writes are capped at 10/s per channel. The state is desired-state, so skipped pulses coalesce. Compile-verified; runtime PENDING.

Added 2026-09-19 after a user log read `rn` ~30Hz (82Hz on murkantor's rig) with dropped taps on an OEM pad. Root: the slot pass reads BOTH channels, `s_ChanActive` latches forever, so the empty port 2 was swept on every pass and paid a confirm re-exchange each time - the played pad got roughly a third of the bus (~15Hz). Fixed the same day: channels not read for 2s drop to a 250ms rescan, and the empty-port confirm only runs on a present -> empty transition. Compile-verified; runtime PENDING (no adapter on the build machine at the time).

## The hitch line (`ge: hitch:`)

Added 2026-10-14 for the 360 Hz tester whose stats lines showed 25-175 ms "worst" frames
with nothing logged near half of them. `port/src/hitchlog.c`. On by default: every frame
whose present-to-present interval is at least `GE_HITCHMS` ms (default 25, `0` = off)
prints one line, at most 10 a second (a dropped one is flagged on the next line):

```
ge: hitch: 87.3 ms frame (stage 33, tick120, render thread on) | render: gl 2.1 swap 0.3 lim 0.0 idle 84.9 | sim: longest 80.2 ms, pacer 1.2 ms, 1 tick(s) | draws 210 | models 1 (78.0 ms) tex 6 (2.3 ms)
```

| Field | Meaning |
|---|---|
| render gl / swap / lim | this frame's `gfx_run` less its waits, `SDL_GL_SwapWindow`, the maxfps limiter |
| idle | the rest of the interval: the render thread waiting for the sim's next frame |
| sim longest | the longest stretch of game code between two top-level pumps since the previous frame (tick + display-list build + any load), less nested-pump sleeps |
| pacer | time the pump slept on its schedule during the interval |
| tick(s) | `g_GlobalTickCount` advance |
| events | count (total ms) since the previous frame: `rooms` (`bgLoadRoomModelData`), `models` (`load_object_fill_header`: file + ROM conversion + its textures, so it overlaps `tex`), `tex` (`texLoad` inflates), `shaders` (GL compile + link), `uploads` (texture decode + upload on a cache miss) |

Reading it:

- big idle + big sim: the game thread. An event column usually names the cause; "no timed
  events" means untimed game code, so add a timer there next.
- big gl: the renderer. `shaders` / `uploads` say whether it was a first-use compile or a
  texture import.
- big swap: the driver or compositor (vsync, DWM, an overlay, G-Sync).
- big idle, short sim, big pacer: the pump overslept its schedule (OS scheduling, timer
  resolution).
- With the render thread OFF the frame runs inside the sim's work, so `sim` includes the GL
  time and `idle` is near zero.
- A stage load always prints one huge line. That is expected.

## The slow upload line (`ge: slow upload:`)

Added 2026-10-16 after murkantor's Surface 1 log showed one frame where 5 texture
uploads took 108 ms (a normal upload is about 0.2 ms). `port/fast3d/gfx_pc.cpp`
(`ge_slow_upload_log`), timings from `gfx_opengl_upload_texture`. On by default: one
texture import of at least `GE_SLOWUPLOADMS` ms (default 5, `0` = off) prints one line,
at most 200 a run.

```
ge: slow upload: 11.0 ms 32x32 fmt 0 siz 2 | decode 0.0 drain-geterror 0.0 teximage 0.0 mips 0.0 geterror 10.9 | cache 1/1024
```

| Field | Meaning |
|---|---|
| `WxH fmt siz` | the uploaded size and the N64 tile format and texel size |
| `decode` | N64 texel decode on the CPU (the total less the GL steps) |
| `drain-geterror` | the `glGetError` loop before the upload |
| `teximage` | `glTexImage2D` |
| `mips` | `glGenerateMipmap` (anisotropic filtering only) |
| `geterror` | the `glGetError` after the upload |
| `cache` | texture cache entries / limit |
| `evicted a node` / `reused a freed id` | this miss threw out an older texture, or redefined a GL texture id freed earlier |

Reading it:

- big `geterror` or `drain-geterror`: the driver waited for its own queue to catch up
  (`glGetError` is a sync point under NVIDIA's threaded optimisation). Both read 0.0 since
  the per-upload check was removed (below); they only measure with `GE_UPLOADERRCHECK=1`.
- big `teximage` with `reused a freed id`: the driver waited for the GPU to stop using the
  old texture before it redefined the id.
- big `decode`: the CPU decode itself.
- `no GL upload (decode only)`: the import ended before reaching GL.

**The per-upload `glGetError` (removed 2026-10-16).** Every texture upload used to call
`glGetError` before and after `glTexImage2D` to catch a failed upload. murkantor's
play-through showed all 200 slow uploads spending their whole time there (about 8.3 ms,
one 120 Hz frame each), and a tester's Surface 2 log (RTX 2080, i9-9900K) showed bursts
of 20 to 170 uploads at about 0.5 ms each, giving 25 to 60 ms frames every few seconds.
Now the upload asks nothing; `gfx_run` checks once every 2 s, right after the swap is
queued. That check still waits for the driver (8.3 ms measured), but there the render
thread is about to wait for the next frame anyway: at the top of a frame the same check
gave 7 swap hitches of 25 to 33 ms in 25 s of Dam, after the swap none in 4 runs of 75 s
(`GE_GLPOLL=0` turns it off for A/B). `GL_OUT_OF_MEMORY` re-imports every texture, and
any error prints once (at most 16 lines a run):

```
ge: gfx: GL error 0x0505 in the last 2 s (out of memory) - re-importing every texture
```

Measured on Dam's entry frame, 125 uploads: 6.2 to 6.7 ms with the old check, 0.5 to
0.6 ms without. `GE_UPLOADERRCHECK=1` restores the per-upload check and its
evict-and-retry; `GE_FAKEUPLOADFAIL=n` still exercises the retry.

With the check gone, a tester's Release 31 log still had 25 to 62 ms swap stalls on frames
that uploaded 17 to 160 textures: the driver's cost for those uploads moved to the swap.
Two causes, both fixed 2026-10-16 (next two sections): the cache re-imported textures it
already had, and it reused just-freed GL texture ids at once.

## The texture churn line (`ge: texchurn:`)

`port/fast3d/gfx_pc.cpp` (`ge_texchurn_note` / `ge_texchurn_report`). On by default
(`GE_TEXCHURN=0` off): one line per 10 s that had texture imports (cache misses).

```
ge: texchurn: 66 imports in 10 s (new 47, again after eviction 0, variant 19) evictions 0 cache 198/1024 | variant fields: paladdr 0 palidx 0 fmt 0 line 0 size 0 palsum 19 masks 0 | top 300053b0 x7, ...
```

| Field | Meaning |
|---|---|
| `new` | an address imported for the first time since the stage load |
| `again after eviction` | the same key as before: the cache threw it out and it came back |
| `variant` | same address, different key; `variant fields` counts which key field changed |
| `top` | the three addresses imported most in the window |

Healthy play: tens of imports per window, no evictions, cache well under 1024. Hundreds of
`variant` imports mean a key field changes when the texture did not.

**Found with it (2026-10-16): CI textures were keyed on palette bytes they never read.**
On driven Dam the cache took about 1000 imports per 10 s, filled to 1024 and evicted;
1024 of 1025 variants were palette fingerprint changes on the same few model textures.
The key carried a hash of the WHOLE 256-entry TLUT area plus the last two TLUT load
addresses, but a CI4 texture reads only its 16-entry block, and GE loads partial TLUTs
for CI8 (19 to 239 entries seen) whose stale tail changed with every other load. The key
now carries only what the decode reads: CI4 the hash of block `palette_index`, CI8 the
hash of the entries the last TMEM-256 load wrote (`rdp.palette_count256`), and no load
addresses. Same run: second window 1004 imports, cache full, to 66 imports, cache 198, no
evictions. `GE_PALKEYOLD=1` keys as before.

Checked by frame-400 shots, old key against new, on Dam, Control, Depot, Cradle, Facility,
Frigate, Jungle, Statue, Aztec and Train: Depot and Facility identical; the rest differ
only in animation timing (water and sky phase, one guard's pose), which also moves
between two runs of the same build. Known limit: a CI8 texel index past the loaded
palette reads stale TMEM, as on the N64, and the key does not follow it.

## Texture id reuse (`GE_TEXIDAGE`)

A freed GL texture id (eviction, stage load) was handed straight to the next import, and
every slow upload in murkantor's log was such a reuse: redefining a texture a frame still
in flight samples can make the driver wait for the GPU. An id is now reused only
`GE_TEXIDAGE` frames (default 3) after it was freed; until then a new id is made.
`GE_TEXIDAGE=0` reuses at once, newest first, as before.

## The shader prewarm lines (`ge: shaders:`)

Added 2026-10-16. A colour combiner's GL program used to compile on the frame that first
drew it, and that frame stalled (42 to 66 ms seen on an RTX 5070 Ti). Now every program
the game compiles is appended to `Data/shaders.txt` (`<id0> <id1>` in hex, one per line),
and the next run compiles the listed ones on the render thread for up to 3 ms a frame from
boot, so the front end pays for them. A texture filter change clears the programs and
the walk starts again. `GE_SHADERPREWARM=0` turns it off (no reading or writing).
`port/fast3d/gfx_pc.cpp` (`gfx_shader_prewarm_*`).

```
ge: shaders: 87 from shaders_base.txt + 3 from shaders.txt, compiling them ahead of use
ge: shaders: prewarm done (90 programs)
```

`Data/shaders_base.txt` ships with the release (from `tools/shaders_base.txt`, copied by
`scripts/port/package_release.ps1`) and is only read, so an update never replaces a
player's own `shaders.txt`. Programs already in the base list are not written to
`shaders.txt`. Regenerate the base list after any change to the colour combiner or its
shader ids:

```
bash scripts/port/record_shaders.sh build_win <empty scratch folder>
```

It drives every solo stage, the front end, a watch open, 4P on every arena, 2P and the
14 attract demos (about 15 minutes, small windows), then merges into `tools/shaders_base.txt` (ids already listed are kept). The 2026-10-16 run recorded 67 programs and murkantor's full play-through the same day added 20 (87 in all); the list is not complete and each install's own `shaders.txt` covers the rest.

- No `ge: shaders:` line: neither file exists, so every first use still compiles in play.
- `shaders N` on a gameplay hitch line after `prewarm done`: programs not on the list yet.
  They are added, so the next run has them.
- Deleting `Data/shaders.txt` is safe; it rebuilds as the game is played.

## Verdict table

| pattern | reading |
|---|---|
| fps = target, `lim` or `idle` high | healthy; slack is being slept away |
| fps < target, `swp` high | GPU or present bound: wrong GPU, vsync on a slow panel, driver override |
| fps < target, `gl` high | CPU bound in the interpreter: weak CPU, battery, thermal throttle |
| fps < target, `pmp` high, `mouse` in the thousands | event flood from a high-polling mouse |
| fps < target, `aud` high | audio synth starving the frame (fixed cost per second of audio) |
| fps fine, `worst` >> frame time | stutter, not low fps - look for power changes and RAM load |
| fps < target, everything small, `idle` high | pacer overshoot - check `timer resolution` |
| `tps` < 60 | nothing by itself: it follows fps below 60. Real slow motion shows only as the in-game watch or mission timer drifting from a stopwatch (or `GE_FIXEDTICK`, or the 8-field stall cap below about 7.5 fps) |

## The in-window counter (`show_fps=1`)

Redesigned 2026-09-19 (murkantor: "just show the FPS in the top left corner of the
window above where text boxes render, using the small text font"). It is the
NUMBER alone - `60` - in the Gothic font, two units in from the view's top-left,
drawn in `src/game/bondview2.c` beside the other overlays. It used to be a
full-width dark strip reading `FPS 60  TPS 60`, stacked under the debug rows,
which sat exactly where the top text box draws (that strip starts at view top +
11) and over the watch's first row. The digits are OUTLINED - white on
`0x646464FF` through `textRenderOutlined`, the HUD counters' own pair (murkantor: "the
HUD numbers and counters seem to have a grey border to the pixels, can you copy
that?") - which is what keeps them readable over a bright sky. No backing box: a fill rect does not follow
the HUD anchor, so it would separate from the digits in a wide window. Always
`PORT_HUD_ANCHOR_LEFT`, so it is the WINDOW's corner at 16:9 too, not the 4:3
band's. `tps` left the screen; it is still in the stats line below. Ini-only key.
Capture-proven at 880x660 and 1280x720 on Dam.

## Gotchas

- Releases 26 to 29 (from 43c05a0ae until the fix in 2e33af2c7) lost every `printf` line from
  a double-click launch: no stats, hitch, pacer or `SDL:` lines in `ge_direct.log`. A log
  from those builds can only show the `portConLogf` lines. Fixed in 2e33af2c7.

- `lim` and `swp` both run INSIDE `gfx_run`'s timer. Before 2026-09-19 they were folded
  into `gl`, so a limiter-paced 60fps read `idle0% gl16.0` - not GPU load. An
  old-format line with fps equal to maxfps and `gl` close to the frame time is just the limiter.
- With the render thread on, the stats line is printed from the render thread. It uses
  `printf`, and `sysLogPowerIfChanged` does too, because the tilde console ring
  (`portConLogf`) has no lock. `ev`/`mouse` are then counted on one thread and read on
  another - fine for a diagnostic, do not build logic on them.
- `ge.exe` exports `NvOptimusEnablement` and `AmdPowerXpressRequestHighPerformance`
  (top of `gfx_sdl3.cpp`). That is a behaviour change, not a diagnostic: hybrid laptops
  now pick the discrete GPU by default. Windows' per-app Graphics setting still wins.
  Check with `objdump -p ge.exe | grep -i -E "NvOptimus|AmdPower"`.

## Honest limits

Proven on one machine (desktop, RTX 5070 Ti, no battery) by a self-exiting headless run:
every line prints and the numbers are sane. NOT proven: the battery / battery-saver
branch, the software-renderer warning, the Wine tag, and whether the two GPU exports
actually move a hybrid laptop onto its discrete GPU.

### Hitch lines under Max FPS Hardware, and model loads (2026-10-14)

- With `tickhz=hw` the pacer sleeps the modelled N64 frame on purpose (Dam
  at ~15-20 fps = 50-65 ms frames by design). The hitch logger now judges such
  a frame by its time MINUS the pacer's sleep, so only delay on top of the N64
  model is reported; the printed frame time and `pacer` are unchanged.
- **A model load is not the hitch.** `GE_MODELTIME=1` (objecthandler_2.c)
  splits each model load: file + convert, then its textures. Measured on Dam:
  the silenced PP7 is 0.10 ms load + 0.04 ms convert + 0.84 ms textures; the
  biggest model anywhere is under 0.2 ms to load and convert. The `models N
  (x ms)` field of a hitch line covers the whole `load_object_fill_header`
  (textures included), and the 2026-10-14 tester log's "reconverted on every
  weapon swap" correlation was the swap's GL texture uploads and shader
  compiles landing in the same frame, not the conversion. Caching converted
  models would buy ~0.15 ms; it is not the stutter fix.
- murkantor's own 2026-10-14 run (5800X3D, 120 Hz LG TV, vsync off, msaa 8,
  room_cache 2): steady gameplay 120 fps, worst 13-27 ms per 10 s; every hitch
  >= 25 ms was a level's first frames (rooms / models / textures / shaders /
  uploads, up to 190 ms), a window moving displays, or the hw pacer.

### murkantor's 49-minute run (2026-10-14 night) and the pacer's sleep

Build 6304, 5800X3D, 120 Hz LG TV, Max FPS 120, vsync off, windowed, MSAA 8x.
296 ten-second windows, median worst frame 11.6 ms, 79 hitches:

- **32 x ~25 ms "pacer" frames in plain play** - gl/swap ~1 ms, render idle
  ~23 ms, pacer ~24 ms on a 120 Hz tick: the pump's `Sleep(7)` woke ~16 ms
  late, the 15.6 ms default timer resolution showing through (SDL's 1 ms
  request was not in force for that sleep - Windows 10/11 can stop honouring
  it when it power-throttles a process). FIX (pcsched.c `paceSleepMs`): the
  pacer sleeps on a high-resolution waitable timer (Windows 10 1803+), and the
  process opts out of power throttling; the boot log says which
  (`ge: sys: pacer sleep = ...`). Runtime PENDING - the next long log should
  show no pacer-only 25 ms frames.
- 21 stage loads, 18 texture/shader upload frames (a level's first frames, a
  new area), and the 90-130 ms frames after each Classic Mode (Tab) switch -
  the mode rebuilds the renderer; expected.
- 7 frames where SWAP alone took 27-45 ms with vsync OFF, windowed - the
  present blocking in the driver / DWM. Not explained yet; fullscreen
  (exclusive) would tell whether DWM is involved.
