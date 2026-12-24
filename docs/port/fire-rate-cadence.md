# Fire-rate cadence: why weapons fire too fast on PC, and the one rule that fixes it

Read this before touching anything in the gun fire path, before changing a
weapon's authored timing bytes, and when a mod's weapon "fires far too
quickly". Companion to [tick-rate-binding.md](tick-rate-binding.md) (which
cadence class each per-frame site belongs to) and to the F6.2 / F26 rows in
[bug-triage-2026-08.md](bug-triage-2026-08.md) (where the console's real tick
length was measured).

Written 2026-09-20 from Murk's report: *"some weapons fire far too quickly,
especially custom ones in mods. Is there a universal fix?"* The answer is yes,
and it is the cadence rule this port already applies to guard aim and to
Bond's throws - it had simply never been applied to the gun itself.

## The mechanism

A shot cycle has two kinds of timing in it:

| | counted in | rate-safe? |
|---|---|---|
| the authored thresholds (`RecoilSpeed` bytes b44[0..3], `SingleFiringRate`) | FIELDS - they are compared against `field_890`, which accumulates `g_ClockTimer` | yes, by construction |
| the cycle's STATE HOPS (IDLE -> FIRE -> RECOIL -> IDLE) | one hop per CALL | **no** |

`gunTickHandState` runs once per FIELD at any tick rate (ledger bug 7 gates it
on sub-ticks). The console ran it once per SIM TICK, and a sim tick is **not**
one field: the `speedframes` byte of the shipped recordings gives dam1 3.45,
facility1 2.74, frigate1 3.56, train 3.72, silo1 3.00 - **2.7-3.7 vsyncs per
tick, mean ~3.1** (~19 fps). That is the same ground truth `GUARD_AIM_CADENCE`
and `PLAYER_LAUNCH_CADENCE` are pinned to at 3.0.

So: **a weapon whose authored thresholds are large is paced by authored time
and is correct here. A weapon whose authored thresholds are ~0 is paced by
state hops alone, and fires about three times too fast at every tickhz.**

That is the whole bug. The watch laser was the first weapon found with ~0
thresholds (Murk, 2026-08-21, "watch laser hold fire fires far too quickly")
and it was floored *by item id*. Mods author those bytes at 0 far more often
than Rare did, which is why "custom ones in mods" are the rest of the family.

Measured, with `GE_GUNSTATDBG=1` (per weapon: `auto`, `single`, the four b44
bytes, mag):

| cart | weapon | b44[0]+b44[1] (tap threshold) | effect |
|---|---|---|---|
| stock | PP7 (item 4-6) | 4+8 = 12 fields | authored time dominates - correct |
| stock | Klobb-class (item 7) | 0+0 | state hops only - 3x too fast |
| Goldfinger | item 11 | 0+0 | 3x too fast |
| GE_shotgunfunrun | item 35 | 0+0, `single` 0 | 3x too fast |

## The rule

**Pace the gun cycle by the console sim tick, not by the field.** Concretely,
three PC-only arms, all keyed off one constant (`GUN_FIRE_CADENCE` = 3, gun.h):

1. **A floor on the shot cycle, every item, both branches** (gunfire.c,
   `GUN_CYCLE_FLOOR`, replacing the item-id `GUN_LASER_HELD_WAIT`). Floor =
   `GUN_FIRE_MIN_CYCLE` = 4 fields, the figure the laser fix established: with
   the state hops counted it spans the console's ~6-field two-tick cycle. The
   TAP branch is floored as well as the held one, because a mouse taps far
   faster than a console trigger. A weapon with real authored timing already
   exceeds the floor and does not move.
2. **The automatic rate targets the measured tick** (gun.c,
   `bondwalkItemGetAutomaticFiringRate`). The authored rate counts TICKS
   between shots and the gate reading it advances once per field, so the
   wall-clock period is `rate x portTickCadence` fields. Vanilla only
   compensated for a console running flat out (`speedgraphframes == 1` -> x2,
   a 30 fps tick); live play now multiplies so the period is
   `rate x GUN_FIRE_CADENCE` fields at any tick rate. The multiplier is an
   integer, so the pin is exact at cadence 1 (every `GE_TICKHZ >= 60`) and
   rounded below that, as vanilla's own x2 step was.
3. **Demo recording and replay keep vanilla arithmetic.** `portGunCycleFloor()`
   returns 0 and the multiplier falls back to the vanilla x2 whenever
   `is_ramrom_flag` or `g_ramromPlayBackFlag` is set - same idiom as the guard
   aim site, and the reason bit-sync survives.

Knobs: `GE_GUNCADENCE=n` (console tick in fields, default 3; **2 reproduces
the port's previous behaviour**), `GE_GUNFLOOR=n` (floor in fields, default 4;
**0 = vanilla, no floor**). Diagnostics: `GE_GUNSTATDBG=1` dumps every
weapon's authored cadence as served from the cart; `GE_FIREDBG=1` prints one
line per round with the field clock, so the spacing between two lines is the
shot period the player feels.

## What it measures out at

Harness: `GE_FIREDBG=1 GE_STAGE=dam GE_CHEATS=guns,dualzmg,invuln
GE_AUTOFIRE=200 GE_SEED=1 GE_TICKHZ=<n> GE_FRAMES=<n*15> GE_NOINISAVE=1
GE_WINDOW=320x240 ./ge.exe ../baserom.u.z64`, spacings histogrammed per hand.

- ZMG (authored auto rate 2): **6 fields between shots** (10/s) at `GE_TICKHZ`
  60 and 240 - rate-independent, and `2 x 3` as intended.
- Same weapon with `GE_GUNCADENCE=2 GE_GUNFLOOR=0` (the old behaviour):
  **4 fields** (15/s). That 1.5x is the "fires far too quickly".
- Demo bit-sync re-checked on all five recorded levels: dam1 `57f/57e`,
  facility1 `47e/47e`, frigate1 `4a7/4a6`, train `68f/68e`, silo1 `5e1/5df` -
  every one exits on `totaltime end`, and the two the ledger records
  (frigate1, train) are unchanged.

## Mod data hazards found on the way

Mods write these bytes far outside the range Rare used, and the readers have
no range check:

- **`AutomaticFiringRate` of 0 is an x86 divide by zero.** Both readers -
  `gunfire.c` `field_88C % rate` and `chraction.c` `firecount % rate` - guard
  only `rate < 0`, and on MIPS a division by zero is harmless while on x86 it
  raises SIGFPE. `GE_shotgunfunrun` item 35 authors exactly 0. Clamped to 1 in
  `bondwalkItemGetAutomaticFiringRate` with a one-time line naming the item.
- **`SingleFiringRate` is an s8 and mods use its whole range.** Stock spans
  0..20; Goldfinger writes 72, -124, -80, -24, -101, 89 on six weapons. The
  addresses those came from are byte-identical to stock's (`80032504` + 0x70
  stride, checked with `GE_GUNSTATDBG=1`), so the port is reading the right
  table - the cart really says that. A negative value disables the held-refire
  branch (it is guarded `>= 0`), which is vanilla behaviour for that value, so
  nothing is clamped here; it is recorded because it will look like a bug
  later.
- **The sentinel is signed and the field is not.** `AutomaticFiringRate` is
  `u8`, and vanilla reads 0xFF back as -1 only because the function returns
  `s8`. Any new arithmetic on it must take the sign FIRST - the first cut of
  this change did not, and turned every semi-automatic weapon into "one shot
  every 127 ticks". Caught by `GE_FIREDBG` showing `auto=127` on a PP7.

## Honest limits

Compile-verified and headless-measured as above; **Murk's in-play feel check is
PENDING**, and feel is the whole point of this change. Every automatic weapon
is now ~1.5x slower than the port shipped yesterday, and any weapon with ~0
authored thresholds (stock Klobb-class, fist/knife tap, most mod customs) has a
4-field floor it did not have. If any of it feels wrong, `GE_GUNCADENCE=2
GE_GUNFLOOR=0` is the old behaviour exactly, in the same binary.

The floor is a single constant for every weapon. It reproduces the console's
cycle for a 0-threshold weapon; it does not model *which* states each weapon
hops through, so a mod weapon with an unusual state path may still want its own
authored timing rather than the floor.
