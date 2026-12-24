# Per-device settings (player 1)

murkantor 2026-09-19: "For Single Player, can we remember what the last settings
were for that input device? What defaults we're using? And when swapping
controllers we need to make sure that we're loading the correct inputs bound
for that controller." Rulings 2026-10-04: one file per device in `Devices/`;
stick tuning and look up/down follow the device too.

Built 2026-10-04 in `port/src/input_pc.c`, the PER-DEVICE SETTINGS block.

## What it does

Every input setting under the menus is keyed by **slot** (`pad1_*`) or is
global. Before this change, a pad taking slot 0 inherited whatever slot 0 held,
including the last pad's raw binds (`b3` on an Xbox pad is a different
button on a DualSense).

Now **midas.ini stays the live state**, as it does with profiles. `[input]
p1_settings_for=<id>` names the device whose settings those keys are. When a
different device becomes player 1:

1. The live settings are written to the **outgoing** device's record.
2. The incoming device's record is loaded through the ordinary setters
   (`portVideoIniSetKey`), so each value is live and written to midas.ini at once.
3. A device with no record gets **defaults**: style and input mode `auto`,
   swap sticks / gadget switch off, rumble on, no calibration, and its own map
   seeded from its layout (the first matching one) and written out. The shared
   values (below) are left as they are.

```
Data/Devices/<id>.gedevice   (./Devices until 2026-10-14 - moved at boot, portDataMigrate)
  id = kbm               keyboard and mouse (slot 0 empty)
       raphnet<chan>     a raphnet adapter channel
       <SDL GUID>        any other pad
```

| Section | Keys | Notes |
|---|---|---|
| `[shared]` | `look_updown`, `deadzone`, `trigger_threshold`, `stick_scale` | midas.ini globals; the keyboard's record holds only these |
| `[pad]` | `style`, `swap_sticks`, `gadget_switch`, `rumble`, `calib`, `lr_classic`, `gyro`, `gyro_button`, `gyro_sens_x`, `gyro_sens_y`, `gyro_invert_y`, `gyro_space`, `gyro_deadzone`, `gyro_bias`, `led`, `trigger_rumble`, `adaptive_triggers`, `touchpad`, `touch_sens` | `style` goes to `raphnet<chan>_style` on a raphnet |
| `[pad]`, non-raphnet | `inputmode`, `layout`, `layout_user`, `n64tag`, `binds=custom\|seeded`, `bind_<action>` | `bind_*` only when custom; alternates comma-separated as in midas.ini. `layout_user` = shipped (0) or the player's own (1) copy of that name (G325); `n64tag` = a custom map's N64 class (G327) |

Versioned (`version=2`; 2 added `layout_user` and `n64tag`; 3 `lr_classic`;
4 `auto_aim`, `deadzone_look`; 5 the `gyro*` keys; 6: a custom map's raw
face-button `bind_*` entries are SDL3 positions, where SDL2's HIDAPI driver
reported a Switch Pro / Joy-Con's by label - an older record on such a pad
(`inputPadFlipsLabels`) has A<->B and X<->Y swapped once on load and is
rewritten as version 6, logged as "Switch face button bind(s) moved"; 7,
2026-10-30: the pad extras `led`, `trigger_rumble`, `adaptive_triggers`,
`touchpad`, `touch_sens`, input-and-display.md "Pad extras"). A key the
record lacks loads as the **default**, never as the last device's value, so
a version-1 file still loads. Unknown keys are ignored.

> **Gyro keys, 2026-10-30.** The eight `padN_gyro*` keys (input-and-display.md
> "Gyro aiming") ride in `[pad]` like `swap_sticks`; their defaults are
> `inputDevRecPadKeyDefault` (`gyro=off`, sens `2`, `space=yaw`, `deadzone=1.5`,
> the rest empty). `gyro_bias` is the pad's measured resting rate (rad/s,
> `x,y,z`): the game writes it to `padN_gyro_bias` in midas.ini when the
> still-second after a connect (or a `gyro_recenter` press) completes, and the
> record takes it from there like any pad key. Every connect re-measures, so a
> stored bias only covers the first second; the usual limits apply (player 1's
> record only; slots 2-4 keep theirs in midas.ini for the run).

> **Split-screen keyboards, 2026-10-30.** Players 2-4 with a keyboard and
> mouse of their own (input-and-display.md "Multiple keyboards and mice")
> have `Data/Devices/kbm<N>.gedevice` (N = the player number, so `kbm2`):
> `[device] id=kbm2`, `[kbm] keyboard=<SDL name>`, `keyboard_index=<list
> position>`, `mouse=`, `mouse_index=` (written by the assign, `-1` / empty =
> none), and an optional `[binds]` section in the `kbm.gedevice` spelling
> that overrides that player's keyboard binds. These records carry no
> `[shared]` or `[pad]` keys and are not part of the player-1 swap below:
> the slot's pad settings stay `padN_*` in midas.ini.

## How it works

- `inputP1DeviceSettingsCheck` runs once per poll from `portInputPollTick`
  (libultra_shim.c, main thread, before the per-pad merges, so no pad handle
  is being read while a slot is rewritten). One check covers every way slot 0 changes:
  hotplug, the intro claim, press-to-assign and the raphnet passes. Most polls
  exit early: it only acts when slot 0's instance id or raphnet channel
  changes. (The first draft said the hotplug watch could run on the render
  thread. It cannot: events are always pumped on the main thread,
  `gfx_poll_events`.)
- The outgoing values are still in the slot arrays when the check runs. A
  close keeps style, mode, toggles, calibration and a custom map; it wipes
  only a SEEDED map, and the record writes that as `binds=seeded`. The
  style cell is chosen by the outgoing **id**, not the slot, because an
  arriving raphnet has already pointed the slot's style cell at its own
  channel.
- **Upgrade path:** an ini with no `p1_settings_for` hands its pad keys to the
  first **pad** that shows up in slot 0. The keyboard alone owns no pad keys,
  so it waits for a pad. Nobody's existing setup is reset by the update.
- A boot where the pad is enumerated late is a harmless round trip
  (pad → kbm → pad): records are saved and loaded, nothing is lost.
- **Not a pin** (the game never writes `padN=`, mp-player-options.md):
  `p1_settings_for` never decides who sits in slot 0.
- Records are not written under `GE_WINDOW` / `GE_NOINISAVE`, the same gate as
  `portIniWriteStrs`.

## Gotchas / limits

- **A record is written when its device STOPS being player 1**, not on every
  change. Until then that device's truth is midas.ini. Hand-editing a record for
  the CURRENT device does nothing, because it is overwritten when the device
  leaves.
- **Two pads of the same model share a GUID and so share a record.**
- **Player 1 only.** MP players have profiles (`mp-player-options.md`).
- **Shared values are global for every slot.** A P1 swap in the middle of an
  MP session changes the deadzone for everyone. Per-slot stick tuning is the
  MP "sensitivities and ranges" item, not built.
- **Hybrid keyboard + pad:** while a pad is in slot 0, the pad's record is
  live, whichever device `p1_view` shows.
- **The launcher** edits midas.ini's `pad1_*` without knowing about records. Its
  edits belong to whichever device `p1_settings_for` names.

## Proof (headless, 2026-10-04, scratch copy)

The run used a scratch copy with a copy of murkantor's ini. The machine's spare
"HID-compliant game controller" was forced into slot 0 with `GE_ALLOWANYPAD=1`.

1. `p1_settings_for=<fake GUID>`, no pad: the fake device's record equals the
   ini byte for byte, alternates included. P1 becomes `kbm` and the pad keys are untouched.
2. That HID device forced in, never seen: defaults applied, its own map seeded and
   written out, and `p1_settings_for` updated.
3. A hand-made record for it (style 1.2, n64, swap, gadget, `use=b3`,
   `crouch_toggle=b1,b2`, look_updown 0, deadzone 5000): all live and in the
   ini.
4. The pad drops out again: its record is re-saved identical, and the keyboard's
   record restores look_updown 1 and deadzone 1638.

**Runtime with real pads: PENDING.** Test: play a level with pad A, change its
style / a bind / swap sticks; unplug A and plug B (or use the CONTROL sheet's
press-a-button assign); B should have its own settings. Then switch back; A's
changes return. The `ge: devices:` lines in the log say what happened.

Read when touching: slot assignment (`inputAssignSlotsEx`), anything that
adds a `padN_*` key (add it to the record's key lists), `port_profiles.c`.
