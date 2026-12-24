# Projectile room tracking on levels with no portals

**What.** On a level whose bg ships no portals, a projectile's room list is
built by scanning every room's bounding box instead of by walking portals.
Fixes rockets, grenades and other projectiles passing through walls and
floors on Cradle.

**The bug.** `bgFindRoomsAlongSegment` (bg.c) answers "which rooms does this
projectile cross?" by walking PORTALS out from the rooms it was already in.
Every loop in it is bounded by `g_BgPortals[n].offset_portal != 0`:

```c
for (portalnum = 0; g_BgPortals[portalnum].offset_portal != 0; portalnum++)
```

With no portals those loops never execute. `finalRooms` comes back as the
seed it went in with, `traversedRooms` holds that one room, and propobj.c
then collision-tests the projectile against that room's geometry ONLY. A
projectile crossing into any other room meets no walls and no floor.

Confirmed by probe rather than assumed - portal counts at level load:

| level | portals | rooms |
|---|---|---|
| Cradle | **0** | 37 |
| Dam | 194 | 137 |
| Archives | 103 | 66 |

**The fix.** `portFindRoomsByBounds` (bg.c, port-only) replaces the traversal
when `g_BgPortals` is NULL or its first entry is the terminator. Each room
already carries an AABB in `g_BgRoomInfo[].minbounds/maxbounds`, so it asks
the geometric question the portals were answering: which room boxes does
this segment touch? `bgFindRoomsAlongSegment` dispatches to it and returns;
nothing on the portal path changes.

**Coordinate space - verified, not inferred.** Room bounds are in
`world * room_data_float1`, the same space `sub_GAME_7F0BA2D4` scales its
query bbox into. The player's spawn point times `room_data_float1` lands
inside its own stan room's box on all three axes on Cradle (room 35), Dam
(135) and Archives (14); `* room_data_float2` is out by an order of
magnitude on every one. Worth stating because the codebase has a decoy:
`chrpropFlagRoomsFromRayTest` folds an extra `bgGetLevelVisibilityScale()`
into the same conversion, but that factor is 0.2 on Dam - where the
unscaled version is what checks out - and the function is marked
Unreferenced.

**Bounds are ready when this runs.** `bgRoomCalcBB` is called for every room
at level load (bg.c, `for (i = 1; i < g_MaxNumRooms; i++)`), and it
temporarily loads a room's model to measure it if needed. So the scan does
not depend on which rooms happen to be resident. Do NOT filter the scan on
`vtx_batch_bounds != NULL` the way `chrpropRayIntersectsRoomBbox` does -
that field is load-state, and it is NULL for every room at spawn time.

**One scan, two answers**, because the caller wants different things from
each output:

- `traversedRooms` - every room the swept segment's AABB touches. This is
  the collision-test set, and it is the half that actually stops the
  projectile.
- `finalRooms` - the rooms containing the segment's END point, i.e. where
  the projectile is NOW. It becomes `projectile->unkCC` (next frame's seed)
  and is what propobj.c hands `stanFindTileBelowPos` to find the floor under
  a grenade, so it has to mean "here", not "passed through". Room AABBs do
  not tile space, so an end point can land in none of them: it falls back to
  the swept set, then to the incoming seed, and is never left empty.

## Overflow

The room ids are `u8` with `0xFF` as the terminator, and every destination
is small, so this is the part worth being explicit about:

- Working sets are `u8[16]` filled through `addToByteSetMaxSize15`, which
  caps at 15 ids plus the terminator - the same cap the portal path's
  `allRooms` uses.
- `finalRooms` is the caller's `roomSet[8]` / `projectile->unkCC[8]`: at
  most 7 ids and the terminator, matching what the portal path writes.
- `traversedRooms` is bounded by BOTH the caller's `maxTraversedRooms` (20
  from propobj.c) and the 15 the working set can hold.
- Rooms are scanned from 1 (room 0 is not a real room - every other room
  loop in bg.c starts at 1) and never past 254, so a valid id can never
  collide with the `0xFF` terminator.

**Verified under ASan+UBSan**, 4000 randomized segments per level driven
through `bgFindRoomsAlongSegment` with the caller's exact array sizes
(`u8[8]`, `u8[8]`, `s32[121]`) as stack locals, so the redzones sit directly
against the 8-byte lists:

| level | max traversed | malformed results | sanitizer reports |
|---|---|---|---|
| Cradle (scan path) | 15 | 0 | none |
| Dam (portal path) | 13 | 0 | none |
| Archives (portal path) | 9 | 0 | none |

A level-spanning diagonal on Cradle returns exactly 15 rooms, i.e. it
saturates the working-set cap rather than overrunning it.

**Honest limits.** When more than 15 rooms overlap, the cap truncates in
ROOM-INDEX order, not by relevance - the diagonal test returns rooms 1..15.
That is fine for a projectile, whose per-frame segment is short and overlaps
very few rooms, and it matches what the portal path already does; it would
matter for anything that scanned a level-length segment in one go.

Room AABBs are looser than portals: a box can overlap a segment that never
enters the room, so the projectile gets collision-tested against a few rooms
it is not really in. That costs a little work and never causes a miss, which
is the right direction for a bug whose symptom is shots passing through
geometry.

Scope is the PROJECTILE path only, as asked. `sub_GAME_7F0BA2D4` (the
general prop room list, chrprop.c `chrpropUpdateRoomList`) has the same
blind spot on the same levels and is deliberately left alone - it feeds chr
and object room registration, not projectile collision.

**Read when touching:** `bgFindRoomsAlongSegment`, `projectile->unkCC`, the
propobj.c projectile move/collide path, `bgRoomCalcBB`, or any report of
shots passing through geometry on a specific level.
