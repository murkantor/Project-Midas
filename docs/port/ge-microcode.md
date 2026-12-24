# GoldenEye Display-List Command Set vs. PD `gfx_pc.cpp`

*Phase 3 reference (agent audit, 2026-08-12). Every command byte GE can emit, its
w0/w1 layout, and PD-interpreter handling status. Sources: GE gbi.h +
gbi_extension.h + full src/assets grep; PD gbi.h + gfx_pc.cpp; LUS interpreter
as cross-ref.*

## Headline findings

1. **GE compiles the plain/original Fast3D ("F3D") arm of gbi.h** — none of
   F3DEX_GBI/F3DEX_GBI_2/F3DLP_GBI/F3D_OLD is defined anywhere. NOT the F3D_OLD
   arm: gSPPerspNormalize emits MOVEWORD (not RDPHALF_1), gSPTextureRectangle
   emits TEXRECT+RDPHALF_1+RDPHALF_2 (3 words).
2. **PD is also plain-F3D-derived; numbering is byte-identical for everything
   both emit**, with three deliberate PD deviations (below).
3. **G_TRI4 (0xB1) decodes BIT-IDENTICALLY in PD's existing `gfx_sp_tri4`**
   (PD had its own tri4). tri i = (w1 nib 2(i-1), w1 nib 2(i-1)+1, w0 nib i-1),
   all-zero triple = skip. Confirmed against GE's own CPU decoder
   (lightfixture.c:200-243).
4. **G_SETTEX (0xC0) never reaches the interpreter**: texLoadFromGdl
   (tex.c:779-1027) expands it CPU-side at load into real RDP commands.
   Interpreter keeps `case G_NOOP: break;`. BUT the expander has TWO LE bugs
   (Tier 0 #3 below).
5. **After Tier 0, the legal screen and both logos render with NO new opcode
   cases** — every opcode those screens emit already has a matching PD case.

## PD deviations requiring action

- **PD hard-zeroes `G_POPMTX` and `G_CULLDL` (`#define ... 0`)** so PD's
  `case (uint8_t)G_POPMTX` == `case 0`. Compiled against GE's gbi.h the symbol
  resolves to 0xBD automatically — but `case 0` must become `G_SPNOOP: break;`
  (a zero Gfx word must NOT pop the matrix stack).
- `G_COL = 7` + `gfx_sp_set_vertex_colors` + `rsp.vertex_colors` are PD-only
  (vertex color palettes) — remove or leave dead; GE's 0x07 is G_RESERVED2,
  never emitted.
- PD EXT opcodes live at 0x21–0x45; GE's emitted set is {01,03,04,06} ∪
  [B1,C0] ∪ [E4,FF] — no collision, keep EXT cases.

## THE gap: vertex format (Tier 0 #1)

PD replaced Vtx with a 12-byte struct {s16 x,y,z / v[3]; u8 flags; u8 colour
(palette INDEX, used as colour>>2 into rsp.vertex_colors); s16 s,t}. GE uses
stock 16-byte F3D: `Vtx_t {s16 ob[3]; u16 flag; s16 tc[2]; u8 cn[4];}` /
`Vtx_tn {...; s8 n[3]; u8 a;}` union.

gfx_sp_vertex rewrite requirements:
- sizeof(Vtx) 12→16 (w0 low 16 bits = 16*n; n = C0(0,16)/sizeof(Vtx)).
- positions: v->v[i] → v->v.ob[i] (offsets 0/2/4 UNCHANGED — accessor only).
- texcoords: v->s/t → v->v.tc[0]/[1] (offsets 8/10 unchanged).
- colors: NO palette indirection — v->v.cn[0..3] IS RGBA (unlit);
  lit path: v->n.n[0..2] normals, alpha = v->n.a.
- byte 6-7 is a single u16 flag in GE — must NOT be read as flags/colour pair.
- GBI_FLOATS not defined: fixed-point s16 positions + s15.16 matrices — PD's
  `#ifndef GBI_FLOATS` matrix branch already correct.

## Tier 0 (blocks first frame)

1. Vtx struct + gfx_sp_vertex rewrite (above).
2. `case 0` → `G_SPNOOP: break;` (+ POPMTX resolves to 0xBD via GE gbi.h;
   add `case (u8)G_CULLDL: break;` 0xBE defensive).
3. **tex.c LE fixes** (game file, gated):
   - tex.c:811 `switch (*(u8 *)in)` → `(u8)(in->words.w0 >> 24)`
   - tex.c:1011 `*(((s8*)in)+2) == 17|20|16` → `(in->words.w0 >> 8) & 0xFF`
   (Contrast: bg.c/lightfixture walkers already fixed with load-bearing (s8).)

## Tier 2 (specific features, add now cheaply)

- `0xEE G_SETPRIMDEPTH` (boss.c:558 VisCVG debug): ABSENT in PD → sysFatalError.
  `case: break;`
- `0xF9 G_SETBLENDCOLOR` (boss.c:557): ABSENT → fatal. `break;` acceptable
  initially.
- `gDPLoadTLUTCmd2` (front.c:8379, ZX screen): packs 0xFF0 into both words'
  low bits → PD's gfx_dp_load_tlut computes base = addr + pitch*1020 OOB.
  Clamp ult/lrt when uls==lrs==0.
- `0xB5 G_LINE3D`: defensive break (PD has no case → fatal).

## No changes needed (verified layouts identical)

G_MTX (GE NEVER uses G_MTX_PUSH — stack never grows), G_MOVEMEM (indices +
Light_t byte-identical), G_DL, G_ENDDL, G_SET/CLEARGEOMETRYMODE (F3D geometry
bits identical, incl. G_CULL_FRONT 0x1000 — NOT F3DEX2's 0x200), G_TRI1 (/10
decode), G_TRI4, G_TEXTURE (8-bit on field), G_MOVEWORD (SEGMENT offset =
seg*4 → segmentPointers, MAX_SEGMENTS ≥ 16; CLIP/PERSPNORM fall through =
correct), G_SETOTHERMODE_H/L, G_TEXRECT/FLIP (3-word non-OLD form), FILLRECT,
SETSCISSOR, SETTIMG, SETTILE, SETTILESIZE, LOADBLOCK, LOADTLUT (pal16 passes
PD's tmem>=256 check), SETCOMBINE, SET{ENV,PRIM,FOG,FILL}COLOR, SETZIMG,
SETCIMG, all four syncs.

## Segments in use (gSPSegment sites)

0 physical (lv.c:676), 1 font DLs, 2 global image table, 3 model matrices,
4 model vertices, 5 model rodata, 14 room vertices, 15 room DLs. CPU-side
hazard noted: lightfixture.c:177 hardcodes `& 0xFF000000 == 0x0E000000`.

## Boot-screen opcode inventory (all already handled after Tier 0)

fr.c frame setup: 03,BC,FF,ED,F7,F6,01,E7,BA. lv.c: BC,ED,06. Legal-page
model post-expansion: 01,04,BF,B1,BB,B6,B7,B9,BA,B8,E7,E6,FD,F5,F3,F2,FC,FA.
textrelated.c: E4+B4+B3,E5,F0,FD,F5,E6,F3,F2,E8,F6,FC,FA,B9,BA. Logos add:
BC (NUMLIGHT 0x80000040 → 2 lights ✓), 03 (L0/L1/LOOKATX/LOOKATY).
rarewarelogo/oddtextures/font_dl assets: all-handled subsets (notably NO
G_TRI4/G_SETTEX in rarewarelogo).

## gsSPUseTexture

5,846 uses in Model.c assets = G_SETTEX 0xC0: w0 = C0<<24|cms<<22|cmt<<20|
tile<<18|shifts<<14|shiftt<<10|type(3b); w1 = minlevel<<24|detail_id<<12|
texture_id. Consumed by texLoadFromGdl (callers bg.c:2586/2649,
objecthandler_2.c:84); expands to PipeSync/Texture(back-patched via
texWriteTextureCmd)/SetTimg/SetTile/LoadSync/LoadBlock/SetTileSize/
SetTextureLUT/SetPrimColor (+2CYCLE/LOD/DETAIL for LOD types).

## Vendoring checklist

A. Compile gfx_pc against GE's gbi.h (symbols auto-resolve: POPMTX=0xBD).
B. Switch: +G_SPNOOP break (replacing case 0 semantics), +CULLDL/LINE3D
   breaks, +SETPRIMDEPTH break, +SETBLENDCOLOR (break or real store).
C. gfx_sp_vertex rewrite per the Vtx section.
D. Remove/dead: G_COL case, gfx_sp_set_vertex_colors, rsp.vertex_colors.
E. gfx_dp_load_tlut: clamp for LoadTLUTCmd2.
F. tex.c:811/:1011 LE fixes (gated, game file).
