# Input recorder / replayer (GE_INPUTREC / GE_INPUTPLAY)

Read when touching `port/src/inputrec.c`, `osContGetReadData`
(libultra_shim.c), `portJoyPortPollCommit` (joy_port.c), the mouse sample in
`bondviewProcessInput` (bondview2.c), `portInputDigitalMove` or
`portInputMouseTickConsume` (input_pc.c), or when a runtime-only bug needs a
specific route through a level.

## What

A diagnostic harness: murkantor plays a route once with `GE_INPUTREC=<file>`; the
headless harness replays it with `GE_INPUTPLAY=<file>` and takes `GE_SHOT`
captures, so a bug that needs a route (doors opened in a certain order, a
cache filled a certain way) can be A/B'd without more play sessions. Built
2026-10-12 for the Train door void (`gpu-retained-cache.md`, Gotchas) and
found its root in one replay.

## How

Player 1's input enters the game in four places; each is recorded as the
value the game is about to consume, and replay overwrites it:

| line | site | what |
|---|---|---|
| `P` | `osContGetReadData`, after the stick gate | pad 0 buttons + stick |
| `A` | `portJoyPortPollCommit`, before the edges | Port actions down this poll |
| `M` | bondview2.c mouse sample | scaled + direct-degree mouse look |
| `D` | `portInputDigitalMove(0)` | keyboard / D-pad digital Move |
| `T` | bondview2.c, after `M` | Bond's facing + position (drift check) |

Every line carries the **sim tick** (`portInputRecTick`, called from
`portInputMouseTickConsume` once per tick). A replay call gets the next record
of its kind made in the same tick; a call with none left repeats the tick's
last record (pad, actions, move) or gets zero (mouse - a delta must apply
once); records of calls the replay never made are skipped. The `T` lines are
compared on replay and `ge: inputrec: DRIFT tick N: ...` names the first tick
(and then every ~120) where facing or position left the recording; `in step`
lines confirm it every 600 checks.

Record (murkantor, PowerShell, build_win):

    $env:GE_STAGE='train'; $env:GE_SEED='1'; $env:GE_INVIS='1'; $env:GE_INPUTREC='door3.rec'; .\ge.exe

Replay (harness, scratch copy with murkantor's midas.ini - tickhz must match):

    GE_ROM=<z64> GE_STAGE=train GE_SEED=1 GE_INVIS=1 GE_INPUTPLAY=door3.rec \
    GE_SHOT=120 GE_FRAMES=<last tick + 200> GE_NOINISAVE=1 ./ge.exe

The last record's tick is the second field of the file's last line.

Also for scripted runs without a recording: `GE_DRIVE=4` stands still, then
backs straight up (facing kept) for `GE_DRIVEBACK="from,len"` polls (default
600,240) - with `GE_SPAWNXYZ` and `GE_JOYPORT_AUTO=use:N,...` it opens and
shuts a door and backs off.

## Gotchas

- **Key by tick, not call order.** The first cut replayed each kind in call
  order; a headless run polls a different number of times per tick than a
  live one, so P / A slid against M / D and turns landed on the wrong ticks
  (murkantor: "the replay has no sensitivity with the mouse").
- Start both runs identically: `GE_STAGE`, `GE_SPAWNXYZ` if any, `GE_SEED`,
  the same midas.ini (tickhz, mouse mode). `GE_INVIS=1` keeps guards out of it -
  combat is where position drift starts.
- The port exits through `_exit`, which skips stdio; the recorder flushes
  once a poll.
- Records from before tick keying (no tick field) are unreadable - re-record.

## Honest limits

- Player 1 only; MP and pads 2-4 are not recorded.
- Small position drift (a few units, worst ~20 on murkantor's Train route) occurs
  around collisions and is pulled back by walls; facing stayed exact over a
  2,000-tick route. A long combat route may diverge for good - the DRIFT
  lines show where.
- Live mouse / keyboard are ignored during replay only at the four sites;
  menus driven by the pointer position (`portInputMouseWindowPos`) are not
  replayed.
