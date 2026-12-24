# A level played mirrored (2026-12-08)

**What.** Any level can load mirrored left to right: `port/src/level_mirror.c` negates x in every
file that holds a place while the level loads, before the engine derives anything. The game then
runs a level that is mirrored - no flipped view, no swapped controls.

**Read when touching:** `level_mirror.c`, bg.c `load_bg_file` / `bgLoadRoomVtxData` /
`bgLoadRoomPrimaryGdl`, the pad loop of prop.c `proplvreset2`, or a report of "fell through / wall
that is not there / object the wrong way round" on a mirrored level.

## What is flipped, and where

| data | site | how |
|---|---|---|
| floor tiles (stan) | `load_bg_file`, before `stanLoadFile` | corner x negated; corner order turned (corner k = old corner (n-k)%n, its link = old link n-1-k); the three "widest triangle" indices in the tail follow their corners AND two of them change places |
| room places, portals (bg) | `load_bg_file`, after the portal pointers resolve | pos.x negated; portal corners negated and their order turned |
| room vertices | `bgLoadRoomVtxData`, every load of a room | x negated |
| room display lists | `bgLoadRoomPrimaryGdl` / `SecondaryGdl` | two corners of every G_TRI1 / G_TRI4 triangle change places |
| pads, bound pads (setup) | `proplvreset2`, before a pad is scaled | pos / up / look x negated; a bound pad's box changes ends along x |

Integer moves and sign flips only: every machine makes the same level.

## Gotchas

- **The tail's triangle is walked in order.** `isPointInsideTriStandTileUnscaled_Maybe` tests a
  point against the three corners the tail names (nibbles 4 / 8 / 12), in that order. Re-pointing
  them at their mirrored corners is not enough: the triangle then winds backwards and every pad on
  it is "outside". Seen as 14 Facility objects "not positioned - no stan under its pad".
- **The bg file outlives the stage** (used in place). `portLevelMirrorBgUndo` (top of
  `load_bg_file`) mirrors the room places and portals back; a soft reset drops the saved pointers
  (`portLevelMirrorBoot`).
- **Only a floor off the cart** (`g_portStanFromRom`): it is a fresh copy at every load.
- **An object is turned, never reflected**: its place, up and facing are the mirror's, its left
  and right are not. Symmetric props are exact.

## Looking at it

- `GE_LEVELMIRROR=1`: the dev switch (any stage, solo included; not on the wire).
- `GE_LEVELCHECK=1`: one line at load - tiles by winding, links with no way back, pads without a
  tile. A mirrored load must print the plain load's numbers.
- `GE_LEVELCHECKPAD=n` (10000 + n = bound pad): that pad and the tile it found.

## The map option (2026-12-08, protocol 98)

- Every Multiplayer arena's version strip ends in **Normal | Mirrored** (`front.c portMpVerList`). The pick is
  the `[session]` row `mpcheat_cart_mirror` (`port_mpcheats.c` id 206), so it rides the manifest's cheat words
  like the other arena versions: nothing new on the wire.
- `boss.c portMpStageVersionLevel` decides at the stage start. It sets
  `g_portLevelMirrorMatch`, and `portLevelMirrorWanted()` answers the loader. Multiplayer only, never
  Co-Op or solo.
- **Protocol 98** (`g_NetManifestVer` 9): a 97 machine would have ignored the row on an arena without a
  mirrored stage and desynced. A recording made before 98 never mirrors here (`g_NetManifestVer < 9`).
- `GE_MPMIRROR=0|1`: sets the row at the stage start of a `GE_MP` launch (harness).
- Proven with no window: Grid (stage 60) and Surface Frontzone (79) "loads mirrored", Temple "plays its
  mirrored stage 48", solo untouched. NOT yet: Random with Mirrored on, a second load /
  soft reset, doors and one-sided props arena by arena.

## Proofs (2026-12-08)

| run | result |
|---|---|
| `GE_LEVELCHECK`, plain against mirrored, no window: Facility, Complex, Archives | the same line: Facility 2599 tiles / 5748 links / 0 broken / 446 pads all on a tile; Archives keeps the cart's own 4 broken links and 5 loose bound pads |
| top-down capture of Facility (`GE_ORTHO`), the plain one flipped and laid over the mirrored one | 594 of 1,000,000 pixels differ (guards, one-sided props) |
| Temple, 2 players, in a window | rooms drawn with the right faces, players spawn on the floor |

## Honest limits

- Nobody has played it. Doors (which way they slide or swing), lifts, glass and one-sided props are
  not looked at one by one.
- Solo intro cameras hold their own coordinates and are not mirrored (Facility's intro shows nothing).
- No menu row.
