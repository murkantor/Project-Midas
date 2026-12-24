# The tilde console and the fixed PC keys

Phase 1 of the menu overhaul (docs/port/menu-overhaul-spec.md sections 6 and
7). Read this before touching `port/src/port_console.c`,
`port/src/input_pc.c`'s fixed-key block, `src/boss.c`'s render hook, or the
`portConLogf` call sites.

---

## What

**`` ` ``** (grave / tilde) opens an in-game console over whatever is on
screen: the frontend, the gunbarrel, a mission, the watch. It is modelled on
the Perfect Dark port's `port/src/console.c` but, because pc-port has no
netplay, there is no chat: **every line typed is a command**, with no leading
slash.

**Esc** is back everywhere. In play it opens the watch, with the watch up it
closes it, and in every frontend menu it acts as B. **F1** grabs and releases
the mouse.

---

## The keys

| key | does | where |
|---|---|---|
| `` ` `` | console open / close | `inputFixedKeyDown`, input_pc.c |
| Esc | console open: close it. Otherwise latched into `portEscPressed()` | input_pc.c, consumed in front.c `menu_init` and bondview2.c |
| F1 | mouse grab on / off - the default of the `[controls] mouse_unlock` bind; with the console open, or the on-screen keyboard typing, F1 toggles it whatever the bind holds | bind edge in video.c `videoGetPad` (fixed-key fallback in input_pc.c `inputFixedKeyDown` when the bind is empty or the on-screen keyboard is typing, and the console's own key switch while it is open), consumed in `portInputMouseUpdate` |
| PgUp / PgDn / Home / End | console scrollback | console only |
| Up / Down | console command history (16 lines) | console only |
| Return | no watch toggle in solo; still START for confirm / skip / MP pause | a Return-only START is tagged in video.c `videoGetPad`, frozen per tick in joy.c `joyConsumeSamplesWrapper`, and ignored by the solo watch open (bondview2.c) and close (options.c `sub_GAME_7F0A6A80`) |

`` ` `` and Esc are handled on the **event** side (`inputEventWatch`), not by
polling `SDL_GetKeyboardState`. They are edge-triggered, and a held key
polled at pad rate fires many times. F1's `mouse_unlock` bind is polled in
`videoGetPad` but edge-latched there (`sMouseUnlockPrev`); its fixed paths
(empty bind, console open, on-screen keyboard typing) are event-side, in
`inputFixedKeyDown`.
Return's row is the exception: its tag is taken per poll in `videoGetPad`.

`` ` `` is `SDL_SCANCODE_GRAVE` and nothing else. The ISO key left of Z
(`NONUSBACKSLASH`) is a tempting second home for it, but that key is an
ordinary bindable key on those layouts and taking it would break somebody's
movement bind. A layout with no grave key has no console.

### Esc has one latch and two consumers

`portEscPressed()` is a one-shot latch, consumed on read. Two sites read it:

- `src/game/front.c` `menu_init` - injects `B_BUTTON` for player 1, the same
  door the mouse-back feature goes through, so nothing deeper in the frontend
  needs to know Escape exists.
- `src/game/bondview2.c` - opens or closes the watch, with the same three
  cases as the `watch_objectives` bind right above it (MP injects START,
  solo calls `trigger_solo_watch_menu` / `set_open_close_solo_watch_menu_to1`).
  The solo open is gated on `g_portBondFrozenTick == 0`, so Esc during the
  intro / cutscene / end-level cameras is consumed and does nothing (vanilla
  zeroes START there too); the watch no longer pops open at the handover.

The two contexts never run in the same frame, so one latch serves both.

**Trap:** the bondview2 site runs once *per player* in split screen. The
keyboard is pad 0, so the read is short-circuited behind
`get_cur_playernum() == 0` - otherwise whichever player ticked first would
eat the latch. That short-circuit is load-bearing; do not reorder it.

### F1 replaced Escape as the mouse release

Escape used to free the pointer (both lock modes). It cannot any more - it
belongs to the watch. F1 now does it, and it both **grabs and releases**, so
there is always a way back in even when a click would be swallowed.

In the same change **`smart_mouse_lock` defaulted OFF** (back ON by default since 2026-10-15; spec section 2.3,
"the intelligent mouse grab is buggy"). The shipping behaviour is therefore
the older, simpler one: click in the window to capture, F1 to let go. The key
is still read from midas.ini, so `smart_mouse_lock=1` restores the automatic
mode, where F1 frees the pointer and sets the "the player asked for the
cursor" flag exactly as Escape used to.

---

## The console

### Commands

| command | does |
|---|---|
| `set <key> <value>` | change a midas.ini setting, apply it live, save it |
| `get <key>` | print one setting and what it accepts |
| `list [text]` | every option row whose key or label matches |
| `harness [text]` | the `GE_*` diagnostic environment knobs and which are set |
| `clear` | empty the scrollback |
| `help` | the above |

`set` and `get` cover **the whole midas.ini key space**, in two halves:

1. **Option-table rows** (the 48 in `port/src/port_options.c`) go through
   `portOptSetIni` / `portOptValueIni`, which funnel into the same `optSet` +
   `portOptSave` as a menu step. `set fov 90` in the console and stepping the
   fov row in the watch are one code path and persist identically.
2. **Everything else** - the N64 keyboard binds and the Port action binds -
   goes through `portVideoIniSetKey` / `portVideoIniGetKey` (video.c), which
   repeat `videoLoadConfig`'s dispatch order exactly: N64 bind names, then
   Port bind names, then the three option setters. Binds are live on the next
   poll, because `videoGetPad` reads `sBindings` / `sPortBindings` every poll.

Values are forgiving: toggles take `on/off/1/0/true/false/yes/no`, enums take
the ini spelling, the on-screen text, or a raw number, and ranged rows take a
plain number (`2.5` for the x10 rows, `50` or `50%` for the percentage rows).
A value the row will not take prints what it does take.
A bind value is refused whole if any name in it is not an SDL key or mouse
name (`set c_up Kx` prints `bad value`); the live bind and midas.ini are left
alone, and midas.ini stores the SDL spelling of what is now bound.
Esc and `` ` `` are refused the same way: they are fixed PC keys, and a midas.ini
or launcher value naming one has that key dropped with a log line (video.c
`videoParseBindValue`). F1 stays bindable - it is the `mouse_unlock` default.
`set c_up (unbound)` - what `get` prints for an empty bind - unbinds.

`get`, `list` and the `set` echo show percentage rows in percent too, so what
they print can be typed back; midas.ini itself keeps the raw units
(`deadzone=4096`). Enums also take the legacy ini words `low_res=hw|off`,
`fullscreen=borderless` and `filtering=threepoint`.

**Known limit:** a `[display]` key that is *not* an option-table row (today
`room_cache`, `window_width` and friends) is stored and saved but **not
replayed live** - the live-apply tail lives in `portVideoOptionSet`, which
only the table rows reach. None of those are settings a player changes
mid-session; if one ever is, give it a table row.
`tickhz` is the exception: it follows `maxfps`, so `set tickhz` takes only
`hw` (or -1, the ini's expert pacing). A number is refused with a pointer to
`set maxfps`. The one exception: while an ini `tickhz=hw` is live, a number
leaves hw, maxfps decides the rate, and the file's line is rewritten to the
derived value. The `set` echo shows the rate that took, not the one typed.
`hw_mipmaps` resolves to the `mipmaps` row.

### The log ring is the run log

Every `fprintf(stderr, "ge: ...")` in `port/src/*.c` is now `portConLogf`,
which writes **the same line to stderr** - the run log, `ge_direct.log`,
crash tails and every user bug report are unchanged - **plus a silent copy in
the console ring**. So `` ` `` then PageUp is the in-game view of what
`ge_run_*.log` would have said, which is the whole point: a user can read
their own diagnostics without finding a file.

Not every thread that logs is the game thread: the raphnet poller, the
Windows stall watchdog and the `GE_WATCH` arm thread / VEH log through
`portConLogf` too. So every ring write (print, `clear`, scrolling) takes
`conLock`, a bounded try that never waits - the arm thread logs while the main
thread is suspended, so a holder can be frozen for good. Under contention a
line can be missing from the ring, never from stderr or the run log. The draw
reads the ring unlocked on purpose; a torn read is one frame of a half-written
row, never an overrun.

Silent on purpose. A stage load emits dozens of lines and a transient popup
for each would be unreadable; only command output and errors flash in the
4-row transient area. That area keeps its own copy of the flashed rows, so a
log line landing while one is still up cannot replace it. Each row stays 3 s
of wall clock (`osGetTime`), whatever maxfps/tickhz is, counted from when the
console closes.

The ring is 128 rows of 64 columns. 64 was measured, not guessed: 56
characters of mixed-case Bank Gothic reach about 76% of the width at
1280x720, so 64 still clears the right edge for anything short of a full line
of capitals.

### Where it draws

`src/boss.c`, immediately before `gDPFullSync` - the last thing in the frame,
and the only single site that sees every screen the game has. It is a no-op
until a keystroke opens it, and it draws nothing while `ptrFontBankGothic` is
still NULL (boot, early stage load).

Every row is gated on `dynGetFreeGfx2` (Gfx commands) against a worst-case
row, and the whole draw against setup + FullSync/End; a frame that has filled
its master DL loses console rows instead of overrunning.

### While it is open, the game is deaf

Five gates, because there are five ways in:

- `videoGetPad` points `keys` at a zeroed scancode array and zeroes
  `mbuttons`, so no keyboard or mouse bind can fire;
- the rebinding scanners (`videoBindCaptureScan` / `videoDeleteScan`, used by
  the watch Controls page and the frontend CONTROL sheet), and the device
  assign's keyboard/mouse arm (`portInputAssignTick`: "Press a Button" on the
  watch Device row, the CONTROL sheet and the MP seating) do not scan while it
  is open, or on the one poll after it closes - they only copy the real
  keyboard/mouse state into their previous-key snapshots, so nothing typed at
  the prompt (including the Esc or `` ` `` that closed it) binds, unbinds,
  picks the keyboard or cancels. An armed capture stays armed underneath and
  takes the first press after the close;
- the same site zeroes the per-poll wheel levels, which `keys`/`mbuttons`
  cannot mask (`videoCodeDown` reads `sWheelUpNow` directly) - the notch is
  still drained, so a scroll made while typing is not banked and replayed on
  close;
- `osContGetReadData` (libultra_shim.c) skips `portInputPadMerge` and hands
  out four neutral pads, and zeroes the stick caches the game reads beside
  the pad (`portInputPadNeutral`: the second-pad / Look stick and the digital
  Move), so a **controller** cannot steer Bond either. The Port-suite commit
  still runs, with all-zero downs, so a held action releases cleanly instead
  of sticking for the session. The twin-stick swap / C-mute latches are held
  where they stood, so the 2.2 Move/Look routing survives the close;
- `portMouseLookPermitted` (bondview2.c) answers 0, so a captured mouse's
  look delta is still drained every tick but discarded, with nothing banked
  for the close. The Port binds stop with it (`portBondControlsLive`), and
  under `smart_mouse_lock=1` the pointer is handed back until the console
  closes.

F1 still frees / re-grabs the pointer. The console's key switch in
`inputFixedKeyDown` latches it itself, because the `mouse_unlock` bind poll
sees the blanked keys.

---

## Its own 2D space (2026-10-14)

murkantor: "the console is massive ... at 320x240 it's far too squished ... is it
possible to have the console at 640x480 and the world at 320x240", then "run
at full window width instead of cropping it in 4:3".

- The console draws in **its own space: 480 lines, as wide as the window's
  shape** (video.c `portConsoleSpace`; 853 at 16:9, 640 at 4:3 / pillarbox),
  bracketed by `G_CONSOLE2D_EXT` (0x4c, gfx_pc.cpp - 0x4b is the Coop
  branch's `G_SUBSCREEN_EXT`). Inside the bracket the renderer's native size
  is that space and the 4:3 pin is off, so it spans the window. The world and
  the HUD keep the frame's own 320x240 (menus 440x330) - nothing else moved.
- **Window resolution, whatever the 3D resolution.** When the frame was drawn
  into a smaller framebuffer (3D Resolution / Classic Mode, MSAA), the bracket
  presents the frame first (`gfx_present_game_fb`, the frame-end present
  factored out) and the console draws straight onto the window, so its text is
  never crushed into 240 lines. The console is the last thing in a frame
  (boss.c), so nothing is drawn after the early present.
- The text and rect code clip against the VI size (`textRenderGlyph`:
  `*x <= viGetX()`), so the console borrows it (`viSetXY`) for its draw and
  hands it back at `conSpaceEnd`.
- **Wrapped to the window** (murkantor: "resizing works but does not wrap text"):
  each ring row is split at the console's width as it draws (`conFitLen`, a
  measured binary search, broken at a space) and the pieces stack from the
  bottom; a prompt wider than the box shows its newest end. A tall window
  keeps the glyph shape (space width floor 160, not 480) and wraps more.
- 20 visible rows (was 10), 120 columns (was 64); each row's display-list gate
  counts its own length (`CON_GFX_ROWLEN`), not the 120-column worst case.
- Screenshot-checked at 1920x1080: a mission, the same at `low_res=240`, MSAA
  4x, the Video sheet. Regression suite not run.

## Client commands: cl_ (2026-10-14)

murkantor: "full console commands, like Show FPS and what-not. Make all commands that
influence the client game start with cl_".

- `cl_<setting> <value>` sets any setting by its midas.ini key, `cl_<setting>`
  shows it: every option-table row (`cl_vsync 0`, `cl_maxfps 144`,
  `cl_widescreen 2`), the key binds `set` already reached (`cl_use E`), and
  the live [display] keys the menus dropped (`show_fps`) - those go through the
  video bridge (`portVideoOptionSet`) and their midas.ini line is written as `set`
  would. Saved, as `set` always was.
- Friendly names: `cl_showfps` (show_fps), `cl_fov` (hfov_wide, 16:9 degrees), `cl_fps` (maxfps).
- `cl_hitchms <ms>` sets the hitch logger's threshold live (0 = off; not
  saved - `GE_HITCHMS` is still the start value). For hunting dips.
- `list` prints the cl_ names; `help` documents only the cl_ forms. The old
  `set` / `get` still work (quiet aliases).
- Compile-verified only (murkantor was mid-test - not launched).

## Harness

The console is keyboard-only and a headless capture run has no keyboard, so
it ships with its own knobs. Diagnostics: never set these in midas.ini.

| env | does |
|---|---|
| `GE_CONSOLE=1` | open the console at the first rendered frame |
| `GE_CONCMD="<line>[;<line>...]"` | run those command lines once, at the same frame |

Proof recipe used for this phase (from a scratch copy with a ROM in `Data/`
and `SDL3.dll` beside the exe):

```
GE_SEED=1 GE_NOINPUT=1 GE_TICKHZ=60 GE_WINDOW=1280x720 GE_STAGE=dam \
GE_CONSOLE=1 GE_CONCMD="help;get fov;list mouse_sens" \
GE_SHOT=200 GE_FRAMES=240 ./ge.exe
```

Persistence cannot be proven in that run: `portIniWriteStrs` is disabled
whenever `GE_WINDOW` or `GE_NOINISAVE` is set. Drop `GE_WINDOW` and check
midas.ini afterwards instead - that is how `set fov 75`, `set filtering point`
and `set c_up K` were gated, along with `set z_bogus 1` correctly refusing.

---

## Honest limits

- Everything here is **compile-verified and headless-proven**; no key has been
  pressed by a human. In particular the SDL text-input path, the history keys
  and the transient message area have never been exercised by a real
  keystroke.
- The transient 4-row message area is implemented but only ever fed by
  command output, so in practice it is only seen right after a `set`.
- There is no `bind` command. Binds are reachable as ordinary keys
  (`set c_up K`), which is enough; a capture-style rebind belongs on the
  Controller screen (spec section 4), not here.
- The console does not pause the game. It deafens it, but time keeps running
  and a mission keeps ticking underneath.
