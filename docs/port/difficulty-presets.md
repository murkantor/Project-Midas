# License to Kill and Dark LTK

Two rows after 00 Agent on the solo difficulty screen, with 007 moved to the
bottom (Murk, 2026-11-06: "move 007 to the bottom so the times look good, and
007 mode never really saves times"). Order: 1. Agent, 2. Secret Agent,
3. 00 Agent, 4. License to Kill, 5. Dark LTK, 6. 007. Dark LTK is DLTK in the
code and the save keys; only the label the player sees says Dark LTK.

| Row | Plays as | Enemy Health | Enemy Damage | Enemy Accuracy | Enemy Reaction Speed |
|---|---|---|---|---|---|
| 4. License to Kill | 007 | 0% | max (1000%) | max | max (100%) |
| 5. Dark LTK | 007 | max (1000%) | max | max | max |

**Status (2026-11-06):** compile-verified (headless and Windows), the save
path checked headless, the screens captured unattended; picking the rows by
hand is runtime PENDING (Murk).

## What it does

- **Behind a Tweak, default OFF** (Murk: "most players won't want it
  cluttering their screen since they'll never play it"): `[display]
  difficulty_presets` in midas.ini, "LTK Difficulties" on Options > Port
  Options > Tweaks and on the watch's Tweaks page (`video.c`
  `portDifficultyPresetsOn`; `GE_DIFFPRESETS=0/1` forces it, and is the only
  way to turn it on headless). Off, the screen is the vanilla 4-row layout.
  Saved preset times stay in midas.sav either way.
- With the option on, the rows show whenever the 007 row shows (same unlock
  rule: `get_highest_unlocked_difficulty_for_level` reaches `DIFFICULTY_007`),
  solo only: Co-Op does not show them.
- Picking one goes straight to the briefing; the 007 slider screen is skipped.
  The game then runs exactly as 007 with those sliders, 00 Agent's objectives
  included. The briefing and the end screen say "License to Kill" / "Dark LTK"
  where they would say "007".
- Each preset has its own tick and best time (with hundredths) on the
  difficulty screen, and its best time on the end screen. Vanilla never saves
  007, and still doesn't.
- With the presets showing, all six rows sit 22 px apart from y 176 (vanilla:
  30 px from 180), so the last row stays inside the cursor's reach (the
  cursor stops 20 px above the 330-line screen's bottom).

## How

**A preset is not a DIFFICULTY.** `front.c` picks one by setting
`selected_difficulty = DIFFICULTY_007` and the four `slider_007_mode_*`
values; which preset a run is gets *derived* from those values
(`portDifficultyPreset`: 1 LTK, 2 DLTK, 0 neither). So:

- no new enum value: nothing indexed by difficulty (`solo_target_time_array`,
  objectives' `enabled_difficulty`, briefing text, the save's arrays sized 4,
  the eeprom import) can see one;
- the game runs as 007 plus the sliders, as any 007 game; no range check changes;
- the slider values are the 007 screen's own: health/damage/accuracy are
  `x*x*10` (0..10), reaction is `x` (0..1), so 0 and max are exact floats.

The screen's highlight uses `mission_difficulty_highlighted` 4 and 5 for the
two rows; that value never reaches `selected_difficulty`. The rows keep those
values (3 = 007, 4 = LTK, 5 = DLTK) and `portDiffSlot` / `portDiffSlotValue`
map them to and from the screen slot, so drawing, ticks, times, the hit test,
the cursor snap and the row numbers follow the new order. Without the presets
(007 locked, or Co-Op) the screen is vanilla.

Picking a preset stashes the player's own 007 sliders; picking the 007 row
afterwards puts them back (`portPresetPick` / `portPresetUnpick`).

**Recording.** `file.c` `end_of_mission_briefing` (only reached when every
objective is complete) calls `portPresetRecord` when `portDifficultyPreset()`
is set, cheats are off (the vanilla rule) and Co-Op isn't on. A plain 007 run
with exactly the preset sliders earns the preset too: it is the same game.

**Save.** `midas.sav` version 3: `dam.ltk=5`, `dam.ltk.cs=1`, `dam.dltk=...`
(docs/port/save-file.md). Internally they are slots 3 and 4 beside the three
difficulties in `port_save.c`; the difficulty API (`portSaveTimeGet` and the
rest) still stops at 3, so `DIFFICULTY_007` can never read a preset's time.

**Harness.** `GE_STAGE=dam GE_DIFF=4` launches Dam on License to Kill,
`GE_DIFF=5` on Dark LTK, whether or not the option is on (the numbers are
the row values, not the screen order).

## Gotchas

- Changing the slider ranges in `interface_menu09_007options` breaks the
  exact-value match; keep `portPresetPick` and `portDifficultyPreset` in step.
- Co-Op online would carry a preset fine (it is 007 + sliders), but nothing
  records it; the rows are hidden there until that is decided.
- An older build ignores the new keys and drops them on its next write.

## Checked, and not yet

Checked headless (Dam, `GE_OBJALLDONE` + `GE_TELEPORT` to the bungee): an LTK
win wrote `dam.ltk=5` / `.cs=1`, a DLTK win `dam.dltk=11` / `.cs=68`, a slower
LTK win kept 5, a plain 007 win (default sliders) wrote nothing, and the
seeded `dam.agent` / `dam.secret` / `dam.00` keys stayed as they were.

Captured unattended from the Windows build (GL, `GE_MENU=kticks` +
`GE_CURSOR`, `GE_SHOT`): the six rows with License to Kill, Dark LTK and 007 highlighted, their
ticks and times; after a `GE_DIFF=4` win the report and statistics pages say
"License to Kill: James Bond" and the statistics show the preset's best time.

Not checked: picking a row with a real pad and mouse (the slider stash, the
skipped slider screen), the J font's row numbers, a run with cheats on.

Read when touching the difficulty screen (`front.c` `interface_menu08_difficulty`,
`constructor_menu08_difficulty`), the 007 sliders, or `file.c`
`end_of_mission_briefing`.
