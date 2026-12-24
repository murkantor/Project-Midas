# Port save file

`Data/Saves/midas.sav` replaces `Data/Saves/eeprom.bin`, the image of the
cartridge's 4 kbit EEPROM, as the PC save. Murk, 2026-10-15: "It's a legacy
and restrictive save".

**Status (2026-10-15):** phase 1 is built, plus best times up to 59:59 and the
Co-Op player counts from phase 2 (`port/src/port_save.c`). Compile-verified and
checked headless; runtime PENDING with a real save.

## Decisions (Murk, 2026-10-15)

| Question | Answer |
|---|---|
| File name | `midas.sav` |
| Longest best time | 59:59 |
| Keep writing `eeprom.bin` | No: import once, then `midas.sav` is the save |
| 007 ticks | Not for 007; the License to Kill and Dark LTK (`dltk`) presets got theirs (version 3, 2026-11-06) |

## What is built

- `port/src/port_save.c` owns the file. `file2.c` keeps the four folders in
  `saves[]` as before; on PC it loads them from `midas.sav` and every folder
  write rewrites the whole file (to `.tmp`, the old file to `.bak`, then a
  rename).
- First start with no `midas.sav`: `file2.c` reads `eeprom.bin` the old way,
  writing nothing to it, and `portSaveImport` copies every folder and its
  times across. `eeprom.bin` stays as a backup and is never written again.
  Deleting `midas.sav` imports it again.
- Best times sit in a table beside `save_data` (whole seconds, 0 = not
  completed, `PORT_SAVE_TIME_NONE` = completed with no time, the mark the game
  writes for the easier difficulties). The time functions in `file2.c` use it,
  except for the demo slot, which keeps its packed times. An imported 0x3FF
  (the EEPROM's cap and its "no time" mark alike) stays "no time", which is
  how the briefing showed it.
- The briefing's best time shows anything up to 59:59 (`front.c`).
- **Version 2 (2026-11-01):** `<level>.<difficulty>.cs=NN` keeps a best time's hundredths (`port_save.c` `sCs`, recorded by `portSaveCentisRecord` from `file.c`; cleared whenever the best seconds change). Whole seconds stay the record and the vanilla readers never see the hundredths; `[display] best_time_hundredths` shows them on the difficulty screen and the briefing (`portBestTimeText`). An older build reads a version 2 file (unknown keys are ignored) and drops the `.cs` keys on its next write.
- **Version 3 (2026-11-06):** `<level>.ltk=secs` / `<level>.dltk=secs`, each with its `.cs`, keep the License to Kill and Dark LTK presets' tick and best time (`portPresetRecord`, docs/port/difficulty-presets.md). The presets are 007 with fixed sliders, not difficulties: they sit in slots 3 and 4 beside the three difficulties, and the difficulty API still stops at 00 Agent, so 007 never reads them. An older build ignores the keys and drops them on its next write.
- **Version 4 (2026-11-09):** `seed=0x...` gives every folder its own random number, rolled when the folder is created or erased (`portSaveFolderErase`) and copied with a copy. Nothing reads it yet; it is written so files stay the same between builds. A folder made before version 4 has none. An older build ignores the key and drops it on its next write.
- The Co-Op ticks moved in (`dam.agent.coop=3`); `coop_ticks.ini` and
  `port_coopticks.c` are gone. Erasing, copying or creating a folder clears or
  copies its times and counts.
- A soft reset re-reads the save when the boot runs `fileValidateSaves` again.

Read when touching `src/game/file2.c` (the save API), `src/game/file.c`
`end_of_mission_briefing`, `port/src/libultra_shim.c` (the EEPROM shim),
`port/src/port_coopticks.c` or the difficulty presets
(docs/port/difficulty-presets.md).

## Why

| Limit of eeprom.bin | Where | Effect |
|---|---|---|
| 512 bytes in all; a folder is a 96-byte `save_data` | `libultra_shim.c` `PORT_EEPROM_SIZE`, `file.h` | No room for anything the port adds |
| Best times are packed 10-bit seconds | `file2.c` (the `0x3FF` cap) | Any time over 17:03 is saved as 17:03 |
| 007 is never written | `file.c` `end_of_mission_briefing` skips `DIFFICULTY_007` | 007 completions and times are lost |
| Binary with two checksums | `file2.c` `fileValidateSaves` | One bad byte drops a folder; not readable or editable |
| Port data needs sidecars | `port_coopticks.c` | Co-Op player counts already live in `Data/Saves/coop_ticks.ini` |

## Design

**Format.** A text file like `ge.ini` and the `.gestats` files: a `version`
key, a missing key reads as its default, an unknown key is ignored, and the
version bumps on any layout change. One section per folder, one key per
mission and difficulty:

```
; Project Midas save (docs/port/save-file.md)
[save]
version=1

[folder1]
bond=0
flag_007=0
music_vol=255
sfx_vol=255
options=0x003a
cheats=0x000001
dam.agent=93          best time in seconds (up to 3599); no key = not completed
dam.agent.coop=3      most players it was beaten with in Co-Op
facility.agent=done   completed with no time to show
```

Missions use their solo names (`dam`, `facility` ... `egypt`) and the
difficulties are `agent`, `secret` and `00`; 007 is never saved. Version 3
adds `ltk` and `dltk` (the presets, `dam.ltk=93`), never a `.coop`.

Written to a temporary file and renamed over the old one, with one `.bak`
kept, so a crash mid-write never loses the save.

**Code seam.** The game asks for saves through about 45 `file2.c` functions
(`fileIsStageUnlockedAtDifficulty`, `fileGetSaveStageDifficultyTime`,
`fileUnlockStageInFolderAtDifficulty`, `fileSaveFolderUnlockCheat`,
`fileDeleteSaveForFolder`, `fileCopyFolderToFirstFree`...). They stay the
interface; only what is behind them changes, under `#ifndef TARGET_N64`.

- Phase 1 keeps `save_data` in memory as now and only changes where it is
  loaded from and saved to. Smallest change, and it proves the file.
- Phase 2 moves fields out of `save_data` into full-width port values one at
  a time (times first), so the limits lift without a big-bang rewrite.

**Stays as it is.**
- N64 builds keep the EEPROM.
- Demo files carry their own `save_data` (`ramromreplay.c`,
  `sub_GAME_7F01D61C`); playback never reads or writes the port file.
- Profiles (`Data/Profiles`), settings (`ge.ini`, `midas.ini`) and MP stats
  are separate files and stay separate.

**Import.** On a start with no port save and an `eeprom.bin` present, all
four folders and their settings are imported. `eeprom.bin` is left untouched
as a backup, and an older build still finds its progress there.

## Surfaces

| Surface | File | What changes |
|---|---|---|
| Debrief write (completion, time, cheat unlock) | `file.c` | Writes the port save |
| Folder erase and copy | `file2.c` | Erase and copy the folder's section |
| File select, mission select, difficulty ticks | `front.c` | Unchanged API; 007 ticks become possible |
| Cheat unlocks | `cheat.c` | Unchanged API |
| Settings per folder | `file2.c` `fileSaveSettingsForFolder` | Same fields, new store |
| Co-Op player counts | `port_coopticks.c` | Folded into the save; `coop_ticks.ini` imported once |
| EEPROM shim | `libultra_shim.c` | No longer the save on PC |
| Paths on Linux and Deck | `portRootPath` | Same `Data/Saves` folder |
| Harness runs | `GE_NOINISAVE` | Decide whether runs write the save |

## Phases

1. **MVP.** The file format, the import from `eeprom.bin`, and load and save
   of today's `save_data` fields. Proof: import Murk's real save, the file
   select shows the same progress, beat a mission, restart, it is still there.
2. **Lift the limits.** Times in full seconds, 007 completions and times,
   Co-Op player counts in the save.
3. **Optional.** More than four folders, per-mission stats.

## Checked, and not yet

Checked headless: a run with an `eeprom.bin` holding a Dam completion imported
it (the file stayed byte-identical); a hand-edited `midas.sav` loaded, capped
5000 s to 3599, kept 2500 s through a write, drew three Co-Op ticks and the
Secret and 00 ticks, and a 2P win kept the higher 3P count and left a `.bak`.

Not checked: a real save with many folders, a best time over 17:03 recorded
by play, the briefing showing such a time, folder erase and copy from the
file select, and demo playback.
