# MP arenas: the cut arenas and the 5 x 4 arena grid

Statue and Cradle are multiplayer arenas, and the arena screen uses the solo
mission screen's 5 x 4 grid so they fit.

Read when touching: `multi_stage_setups`, `MP_STAGE_SELECTED`, the arena
screen (menu 12), or fills in 3P/4P frames (`gfx_dp_fill_rectangle`).

## What

murkantor, 2026-10-15: "we have the unused MP maps ... convert the MP map
selector to the full one that the SP mission one uses, and we add the unused MP
setups like Cradle's and Statue's ... (Not Citadel's)".

- **Statue and Cradle.** Rare cut them, but their MP setups (`Ump_setupstatueZ`,
  `Ump_setupcradZ`) are in the ROM. They are appended to `multi_stage_setups`
  and `MP_STAGE_SELECTED` (`MP_STAGE_STATUE` 12, `MP_STAGE_CRADLE` 13), so
  saved and replayed arena numbers keep their meaning. Random includes them.
- **The arena grid.** The solo film strip (`SW_SLIDES`, 5 x 4 frames centred on
  `cursor_x/ypos_table_mission_select`) with Rare's MP photos
  (`mpstageselimages`) in place of the solo ones (`SW_PICS`). Both are 68 x 44.
  Arena n is in frame n, row by row; empty frames light nothing. Code:
  `portMpStageInterface` / `portMpStageConstruct`.

## How

prop.c builds an MP setup name as `U` + `mp_` + the stage's setup name, so any
stage with a `Ump_` file in the ROM loads in MP. The ROM has these:

| File | Arena | File | Arena |
|---|---|---|---|
| `ame` | Library | `dish` | Temple |
| `arch` | Archives | `imp` | Basement |
| `ark` | Facility | `oat` | Caves |
| `ash` | Stack | `ref` | Complex |
| `cave` | Caverns | `sevb` | Bunker |
| `crad` | Cradle (cut) | `statue` | Statue (cut) |
| `cryp` | Egypt | | |

- **Names.** Rare's MP strings for the cut rows are placeholders ("stat",
  "crad"), and text comes from the ROM, so the rows use the solo strings
  "Statue" (`TITLE_STR_134`) and "Cradle" (`147`). The grid uppercases them.
- **Player caps.** Rare's rows allow 1 to 2 players. PC ignores caps for every
  arena (`check_if_mp_stage_unlocked` returns TRUE).

| Capture | Shows |
|---|---|
| `GE_MENU=xstage4` | The arena grid (`GE_CURSOR=x,y` lights a frame) |
| `GE_MENU=imissions` | The solo grid, to compare |
| `GE_MP=statue`, `GE_MP=cradle` | A match on the arena |

## Not included

| Arena | Why |
|---|---|
| Frigate, Runway, Dam, Depot | Their only MP setups are XBLA conversions (KholdFuzion, Oct 2025), not in the ROM. murkantor chose ROM only, so the exe carries no game data. The files sit untracked in `assets/obseg/setup/`. |
| Aztec | Thumbnail only; no MP setup exists. |
| Citadel | Excluded by murkantor; old-format setup. |

## Gotcha: the sky in 3P/4P frames

Cradle is the first MP arena with open sky. In 3P/4P it showed black strips at
both sides of each quadrant below the clouds. The sky's backdrop fill spans its
quadrant in native units, but 3P/4P frames run pin 1 (the anamorphic MP mode,
`portSetSceneMp`, is off unless `GE_MPPIN=0`), and `gfx_dp_fill_rectangle`
treated a fill as a backdrop only if it spanned the screen or the scissor. The
sky draws under a full-screen scissor, so its fill was pinned into the
quadrant's centred 4:3.

Fix: sky.c brackets its two backdrop fills (the cloud band, and the plain fog
fill for cloudless skies in MP) with the SPAN marker (`PORT_HUD_ANCHOR_SPAN`),
and `gfx_dp_fill_rectangle` never pins a marked fill. Solo and 2P backdrops
already spanned the full width, so they are unchanged.

## Honest limits

- Compile-verified and capture-checked: 4P matches on both arenas ran 3000
  frames without a crash, Cradle's players picked up weapons, and the Cradle
  sky was checked at the same frames before and after the fix. Not yet
  runtime-confirmed by murkantor.
- Statue's pad 7 has no floor under it; the setup lint moves it at load
  (`ge: setup lint: pad 7 ... FIXED`).
- Spawns and weapon placement are Rare's cut data, not play-tested for balance.
