# Culling thrown knives that fall out of the world

**What.** A thrown knife that falls below every room's bounding box is
removed on the spot instead of living out its full lifetime. Knives only,
as asked.

**Why it matters.** Nothing settles a knife thrown into the void - there is
no geometry to hit, and only rockets are killed on a failed move
(`propobj.c`, `moveResult != 1` -> `weaponObj->timer = 0`). So the knife
stays `PROJECTILEFLAG_AIRBORNE` until the age check at the top of the
object tick retires it at `PROJECTILE_LIFETIME_FRAMES` - **2400 fields, 40
seconds**. For all 40 seconds it is:

- holding one of the **20** slots in `g_Projectiles`
  (`PROJECTILES_ARR_MAX`), so throwing a few into the void starves grenades,
  rockets and further knives, and every new throw steals the oldest slot;
- restarting its whoosh roughly every 6 fields. `objUpdateThrowKnifeSound`
  is throttled by `lastSfxTimer < g_GlobalTimer - 5` and alternates two
  sound slots, so each airborne knife is a permanent source of sound starts
  and positional volume posts.

The sound half is what makes it audible: the sfx pools are 128 states and
**128 event slots** (`music.c`, `0x40 * GE_SNDSCALE`), and
`alEvtqPostEvent` **drops silently** when the free list empties
(`event.c`: `item = freeList.next; if (!item) return;`). A dropped VOL
leaves a sound at the wrong volume, a dropped STOP leaves one playing, and
a dropped `AL_SNDP_API_EVT` heartbeat stalls the sound player outright -
the failure `sndPlayerVoiceHandler`'s spin net exists to catch. Measured on
a synthetic emitter stress on Cradle, with panning OFF so this is vanilla
behaviour: 64 emitters -> 292 dropped events, 128 -> 547, live sound states
pegged at the 128 pool limit. Raising `GE_SNDSCALE` does not help; a bigger
state pool just means more live emitters.

## The floor

`bgGetLevelFloorY()` (bg.c) is the lowest `minbounds.y` of any room,
computed once per level in `portBgCalcLevelFloor`, called immediately after
the `bgRoomCalcBB` loop that fills every room's box.

Kept in **room-bounds space** (`world * room_data_float1`) rather than
converted to world, because `room_data_float1` is set by
`sub_GAME_7F0B4810` and depending on that ordering at bg-load time would be
fragile. The caller scales its world Y into this space instead, which is
what every other room-bounds test does.

**Only rooms with a real box count.** `bgRoomCalcBB` returns early without
touching the bounds for a room with neither gfx nor stans, so an unmeasured
room reads as all-zero - and a stray `0.0` sits far ABOVE the true floor on
most levels, which would cull knives while they were still inside the
level. `maxbounds.y > minbounds.y` excludes those. If it excludes
everything, the `BG_LEVEL_FLOOR_NONE` sentinel survives and
`portProjectileBelowWorld` returns FALSE forever - no floor, no culling,
and the vanilla 40-second timeout still cleans up.

Verified against the level extents measured independently during the
portal-less room work:

| level | floor (room-bounds) | floor (world) | room_data_float1 |
|---|---|---|---|
| Cradle | -1918 | -8137 | 0.2357 |
| Dam | -8455 | -36188 | 0.2336 |
| Archives | -46 | -91 | 0.5068 |

Cradle's spawn sits at world y = +395, so a knife has to fall ~8,500 units
before it is even a candidate.

## The margin

`PROJECTILE_VOID_MARGIN` is 200 room-bounds units below the floor. Room
boxes are tight, so a projectile can dip fractionally under the lowest one
while still in a legitimate shaft or pit; a room's worth of clearance
removes the doubt. It costs nothing in practice - a knife in real freefall
is accelerating and crosses it within a fraction of a second.

It is in room-bounds units on purpose, so it scales with each level's own
units - those differ by more than 2x across the game (0.236 on Cradle and
Dam, 0.507 on Archives). On a level with a shallow vertical extent the
margin can exceed the level's own height, which is harmless: it only ever
delays the cull, and you cannot fall out of an indoor level anyway.

## The removal is the complete one

Setting `RUNTIMEBITFLAG_REMOVE` is exactly what the existing age-based
retirement does, and the chain behind it releases everything:

```
next tick -> RUNTIMEBITFLAG_REMOVE seen at the top of the object tick
          -> objFree
          -> objFreeEmbedmentOrProjectile
          -> projectileFree   : deactivates sounds[0] and sounds[1],
                                sets PROJECTILEFLAG_FREE so the slot
                                returns to g_Projectiles
```

The sound deactivation in `projectileFree` is gated on
`PROJECTILEFLAG_LAUNCHING`; a thrown knife has it, because both launch
paths (`gunfire.c` and `gun.c`) set it whenever the object has a projectile.
So the whoosh stops with the knife rather than outliving it.

The flag is acted on at the START of the next tick, so the knife survives
one more frame - same contract as the age check. The whoosh update is
skipped on the way out, so a condemned knife does not start one more sound
it will never finish.

## Scope and status

Knives only (`ITEM_THROWKNIFE`), inside the airborne branch, as requested.
Grenades, mines and rockets keep vanilla behaviour - rockets already die on
a failed move, and the others are worth a separate decision.

Build-clean on build_pc, build_win and build_asan_docker. The floor
computation is runtime-verified on three levels (table above) and the
coordinate space was verified during the portal-less room work. What is NOT
yet runtime-verified is the trigger itself firing on a knife in flight -
that needs someone to actually throw one off Cradle, since the `GE_STAGE`
harness takes no input.

**Read when touching:** `objUpdateThrowKnifeSound`, the airborne branch of
the object tick, `PROJECTILE_LIFETIME_FRAMES`, `bgRoomCalcBB`, or any
report of projectiles or their sounds outliving their usefulness.
