/**
 * romfile_model.c - converts model files loaded from the ROM into the host layout.
 *
 * A model file (C<name>Z / G<name>Z / P<name>Z) comes off the ROM as the N64
 * memory image: big-endian, with internal references as 0x05000000-based
 * offsets and display lists in big-endian words. This pass byte-swaps every
 * typed field IN PLACE (per the field map below) so it matches the compiled
 * asset's host layout. After that the game's normal N64 promote step
 * (sub_GAME_7F075A90 with vma=0x05000000) turns the offsets into pointers, and
 * the existing G_SETTEX / collision fixups run unchanged.
 *
 * The field map (offset and width per record type) was derived from data and
 * checked against all compiled models by scripts/port/model_probe.py, which is
 * the regression test. A vertex (render or collision) is 6 halfwords plus 4 raw
 * bytes. The spec is docs/port/romdata.md section 12.
 *
 * The header counts (numSwitches/numtextures) are NOT in the file; they come
 * from the compiled MODELFILEHEADER that load_object_fill_header passes in. The
 * file layout is:
 *   [Switches: numSwitches u32][Textures: numtextures x 12]
 *   [node tree + records + Vertex arrays + POINT_USAGE + Gfx DLs]
 *
 * In GE_ROMDATA_FALLBACK builds the converted image is memcmp'd against the
 * compiled copy: a stock ROM should read "identical", a mod reads "DIFFERS".
 */
#include <stdio.h>
#include "port_util.h"
#include <stdlib.h>
#include <string.h>
#include <ultra64.h>
#include "bondtypes.h"
#include "bondconstants.h"

/* port_console.c: same output as the fprintf(stderr, ...) this replaced,
 * plus a silent copy in the tilde console's history. */
extern void portConLogf(const char *fmt, ...);

/* one field to byteswap: offset within the record, width 4/2/1 */
struct mfld { u16 off; u8 w; };

#define F4(o) { (o), 4 }
#define F2(o) { (o), 2 }
/* a run of n W4 words starting at off - expanded inline where needed */

/* per-opcode rodata field maps (docs/port/romdata.md section 12, probe-verified).
 * pointer fields are ordinary W4 here - promote rebases them afterward. */
static const struct mfld fHeader[]  = { F2(0), F2(2), F4(4), F2(8), F2(0xa), F2(0xc), F2(0xe) };
static const struct mfld fGroup[]   = { F4(0), F4(4), F4(8), F2(0xc), F2(0xe), F2(0x10), F2(0x12), F4(0x14), F4(0x18) };
static const struct mfld fDL[]      = { F4(0), F4(4), F4(8), F4(0xc), F2(0x10) };  /* Type/ModelType bytes stay */
static const struct mfld fDLCol[]   = { F4(0), F4(4), F4(8), F2(0xc), F2(0xe), F4(0x10), F4(0x14), F2(0x18), F2(0x1a), F4(0x1c) };
static const struct mfld fDLPrim[]  = { F4(0), F4(4), F4(8), F4(0xc) };
static const struct mfld fLOD[]     = { F4(0), F4(4), F4(8), F2(0xc), F2(0xe) };
static const struct mfld fBSP[]     = { F4(0), F4(4), F4(8), F4(0xc), F4(0x10), F4(0x14), F4(0x18), F4(0x1c), F2(0x20), F2(0x22) };
static const struct mfld fBBox[]    = { F4(0), F4(4), F4(8), F4(0xc), F4(0x10), F4(0x14), F4(0x18) };  /* ModelNumber + bbox 6xf32 */
static const struct mfld fGunfire[] = { F4(0), F4(4), F4(8), F4(0xc), F4(0x10), F4(0x14), F4(0x18), F4(0x1c), F2(0x20), F2(0x22), F4(0x24) };
static const struct mfld fShadow[]  = { F4(0), F4(4), F4(8), F4(0xc), F4(0x10), F4(0x14), F4(0x18), F4(0x1c) };
static const struct mfld fOp17[]    = { F4(0), F4(4), F4(8), F4(0xc), F4(0x10), F4(0x14), F4(0x18), F4(0x1c) };
static const struct mfld fSwitch[]  = { F4(0), F2(4), F2(6) };
static const struct mfld fOp06[]    = { F4(0), F4(4), F4(8), F4(0xc), F4(0x10), F4(0x14) };
/* GROUPSIMPLE: coord3d Origin(3xf32) + s16 Group1 + u16 Group2 + f32 radius */
static const struct mfld fGroupSimple[] = { F4(0), F4(4), F4(8), F2(0xc), F2(0xe), F4(0x10) };
/* HEAD placeholder: u16 RwDataIndex (+2 pad) */
static const struct mfld fHeadPh[]  = { F2(0) };
/* INTERLINK: coord3d pos + coord3d pos2 + f32 Scale = 7 x f32 */
static const struct mfld fInterlink[] = { F4(0), F4(4), F4(8), F4(0xc), F4(0x10), F4(0x14), F4(0x18) };

static void swapFields(u8 *p, const struct mfld *f, int n)
{
    int i;
    for (i = 0; i < n; i++) {
        u8 *w = p + f[i].off;
        if (f[i].w == 4) {
            u8 t = w[0]; w[0] = w[3]; w[3] = t;
            t = w[1]; w[1] = w[2]; w[2] = t;
        } else if (f[i].w == 2) {
            u8 t = w[0]; w[0] = w[1]; w[1] = t;
        }
    }
}

#define NF(a) ((int) (sizeof(a) / sizeof((a)[0])))

/* segment-5 offset field -> file offset, or (u32)-1 if not a 0x05 ref/null */
static u32 segoff(const u8 *p)
{
    u32 v = portBe32(p);
    if (v == 0) {
        return 0xFFFFFFFFu;
    }
    return (v >> 24) == 0x05 ? (v & 0x00FFFFFFu) : 0xFFFFFFFFu;
}

struct mconv {
    u8 *d;
    u32 size;
    u8 *done;          /* byte map: 1 = already converted (dedup shared regions) */
    const char *name;
    u32 root;          /* rootoff: no node/data reference is ever below this */
    u32 nnodes, nverts, ndls;
    int bad;
};

static int mark(struct mconv *c, u32 off, u32 len)
{
    u32 i;
    if (off + len > c->size) {
        c->bad++;
        return 0;
    }
    for (i = off; i < off + len; i++) {
        if (c->done[i]) {
            return 0; /* already converted - skip */
        }
    }
    for (i = off; i < off + len; i++) {
        c->done[i] = 1;
    }
    return 1;
}

/* one Vertex (16B): 6 halfwords then 4 raw bytes - render s/t and collision
 * LinkedTo(.s/.t) both swap this way; the port fixup handles collision after */
static void swapVertex(u8 *p)
{
    int i;
    for (i = 0; i < 12; i += 2) {
        u8 t = p[i]; p[i] = p[i + 1]; p[i + 1] = t;
    }
}

static void swapVertices(struct mconv *c, u32 off, u32 count)
{
    u32 i;
    if (off == 0xFFFFFFFFu || count == 0 || count > 0x8000) {
        return;
    }
    if (!mark(c, off, count * 16)) {
        return;
    }
    for (i = 0; i < count; i++) {
        swapVertex(c->d + off + i * 16);
    }
    c->nverts += count;
}

static void swapPointUsage(struct mconv *c, u32 off, u32 count)
{
    u32 i;
    if (off == 0xFFFFFFFFu || count == 0 || count > 0x8000) {
        return;
    }
    if (!mark(c, off, count * 2)) {
        return;
    }
    for (i = 0; i < count; i++) {
        u8 *p = c->d + off + i * 2;
        u8 t = p[0]; p[0] = p[1]; p[1] = t;
    }
}

/* Swap a display list's 8-byte commands up to the end command (0xB8 or 0xDF),
 * recursing into gsSPDisplayList (0xDE/0x06) sub-lists, which must be swapped
 * too or the game crashes. Segment-5 vertex/texture references stay as offsets
 * for fast3d to resolve; recursion is shallow and deduped via `done`. */
static void swapDL(struct mconv *c, u32 off, int depth)
{
    u32 o = off;
    u32 guard = 0;
    if (off == 0xFFFFFFFFu || depth > 32) {
        return;
    }
    for (;;) {
        u8 op;
        u32 w1;
        if (o + 8 > c->size || guard++ > 0x8000) {
            c->bad++;
            return;
        }
        if (!mark(c, o, 8)) {
            return; /* shared/already converted */
        }
        op = c->d[o];              /* w0 high byte, still BE = the opcode */
        w1 = portBe32(c->d + o + 4);    /* the DL/segment operand, still BE */
        portSwap4Run(c->d + o, 2);
        o += 8;
        if (op == 0xDE || op == 0x06) {
            /* gsSPDisplayList: recurse into the branched list */
            if ((w1 >> 24) == 0x05) {
                swapDL(c, w1 & 0x00FFFFFFu, depth + 1);
            }
            if (op == 0xDE) {
                /* 0xDE with the no-push bit set is a branch (list ends);
                 * without, a call (continues). GE uses 0xB8 to end, so keep
                 * walking - a stray branch is bounded by ENDDL/guard. */
            }
        }
        if (op == 0xB8 || op == 0xDF) {
            break;
        }
    }
    c->ndls++;
}

/* swap one node's rodata by opcode, and any vertex/DL/pointusage it owns.
 * counts are read AFTER swapping the scalar that holds them. */
static void convNode(struct mconv *c, u32 nodeoff, u32 dataoff, u32 opcode)
{
    u8 *rd;
    if (dataoff == 0xFFFFFFFFu || dataoff >= c->size) {
        return;
    }
    rd = c->d + dataoff;

    switch (opcode) {
    case MODELNODE_OPCODE_HEADER:
    case MODELNODE_OPCODE_OP20:
        if (mark(c, dataoff, 16)) swapFields(rd, fHeader, NF(fHeader));
        break;
    case MODELNODE_OPCODE_GROUP:
    case MODELNODE_OPCODE_OP03:
    case MODELNODE_OPCODE_OP17:
        if (mark(c, dataoff, 28)) swapFields(rd, fGroup, NF(fGroup));
        break;
    case MODELNODE_OPCODE_DL: {
        /* read the offsets/counts while the rodata is STILL big-endian, THEN
         * swap the fields (swapping first makes segoff/portBe16 read native bytes and return null) */
        u32 pri, sec, vtx, cnt;
        if (c->size - dataoff < 20) break;   /* the record itself must fit before its words are read */
        pri = segoff(rd + 0x0); sec = segoff(rd + 0x4);
        vtx = segoff(rd + 0xc); cnt = portBe16(rd + 0x10);
        if (mark(c, dataoff, 20)) swapFields(rd, fDL, NF(fDL));
        swapDL(c, pri, 0);
        swapDL(c, sec, 0);
        swapVertices(c, vtx, cnt);
        break;
    }
    case MODELNODE_OPCODE_DLCOLLISION: {
        u32 pri, sec, vtx, cvtx, pu, nv, ncv;
        if (c->size - dataoff < 32) break;
        pri = segoff(rd + 0x0); sec = segoff(rd + 0x4);
        vtx = segoff(rd + 0x8); cvtx = segoff(rd + 0x10); pu = segoff(rd + 0x14);
        nv = portBe16(rd + 0xc); ncv = portBe16(rd + 0xe);
        if (mark(c, dataoff, 32)) swapFields(rd, fDLCol, NF(fDLCol));
        swapDL(c, pri, 0);
        swapDL(c, sec, 0);
        swapVertices(c, vtx, nv);
        swapVertices(c, cvtx, ncv);
        swapPointUsage(c, pu, nv);
        break;
    }
    case MODELNODE_OPCODE_DLPRIMARY: {
        u32 cnt, vtx, pri;
        if (c->size - dataoff < 16) break;
        cnt = portBe32(rd + 0x0); vtx = segoff(rd + 0x4); pri = segoff(rd + 0x8);
        if (mark(c, dataoff, 16)) swapFields(rd, fDLPrim, NF(fDLPrim));
        swapDL(c, pri, 0);
        /* numVertices counts QUADS: dorottex (model.c star gunfire) reads
         * numVertices * 4 vertices, so swap all of them (else muzzle flashes break). */
        swapVertices(c, vtx, cnt * 4);
        break;
    }
    case MODELNODE_OPCODE_LOD:
        if (mark(c, dataoff, 16)) swapFields(rd, fLOD, NF(fLOD));
        break;
    case MODELNODE_OPCODE_BSP:
        if (mark(c, dataoff, 36)) swapFields(rd, fBSP, NF(fBSP));
        break;
    case MODELNODE_OPCODE_BBOX:
        if (mark(c, dataoff, 28)) swapFields(rd, fBBox, NF(fBBox));
        break;
    case MODELNODE_OPCODE_GUNFIRE:
        if (mark(c, dataoff, 40)) swapFields(rd, fGunfire, NF(fGunfire));
        break;
    case MODELNODE_OPCODE_SHADOW:
        if (mark(c, dataoff, 32)) swapFields(rd, fShadow, NF(fShadow));
        break;
    case MODELNODE_OPCODE_SWITCH:
        if (mark(c, dataoff, 8)) swapFields(rd, fSwitch, NF(fSwitch));
        break;
    case MODELNODE_OPCODE_OP06:
        if (mark(c, dataoff, 24)) swapFields(rd, fOp06, NF(fOp06));
        break;
    case MODELNODE_OPCODE_GROUPSIMPLE:
        if (mark(c, dataoff, 20)) swapFields(rd, fGroupSimple, NF(fGroupSimple));
        break;
    case MODELNODE_OPCODE_HEAD:
        if (mark(c, dataoff, 4)) swapFields(rd, fHeadPh, NF(fHeadPh));
        break;
    case MODELNODE_OPCODE_INTERLINK:
        if (mark(c, dataoff, 28)) swapFields(rd, fInterlink, NF(fInterlink));
        break;
    case MODELNODE_OPCODE_OP11:
        if (mark(c, dataoff, 76)) portSwap4Run(rd, 19);
        break;
    case MODELNODE_OPCODE_OP05:
        if (mark(c, dataoff, 424)) portSwap4Run(rd, 424 / 4);
        break;
    case MODELNODE_OPCODE_OP07:
        if (mark(c, dataoff, 432)) { portSwap4Run(rd, 6); portSwap4Run(rd + 0x18, 100); swapFields(rd + 0x1a8, (const struct mfld[]){ F2(0), F2(2), F4(4) }, 3); }
        break;
    default:
        break; /* NULL / OP14 / OP16 / OP19 carry no swept rodata fields */
    }
    (void) nodeoff;
}

/* the tree walk: iterative over an explicit offset stack, deduped by c->done
 * on the node's own 24 bytes. mirrors modelPromoteNodeOffsetsToPointers'
 * reachability (Child / Next, LOD->Affects in Child's place), plus the node
 * links it promotes without walking (SWITCH->Controls, the BSP children). */
#define MSTACK 4096
static void walk(struct mconv *c, u32 root)
{
    u32 stack[MSTACK];
    int sp = 0;
    stack[sp++] = root;
    while (sp > 0) {
        u32 off = stack[--sp];
        u32 opcode, dataoff, child, nxt;
        if (off == 0xFFFFFFFFu) {
            continue;
        }
        /* A node reference below rootoff means the compiled header's
         * switch/texture counts don't match this file (a mod changed them).
         * Flag it so the caller uses the compiled copy instead of a mis-parsed
         * graph; a mod must never be fatal. */
        if (off < c->root) {
            c->bad++;
            continue;
        }
        if (off + 24 > c->size || c->done[off]) {
            continue;
        }
        opcode = portBe16(c->d + off) & 0xff;
        dataoff = segoff(c->d + off + 0x4);   /* Data */
        nxt = segoff(c->d + off + 0xc);       /* Next */
        child = segoff(c->d + off + 0x14);    /* Child */
        /* LOD descends through its rodata target, not Child: the game's walk
         * replaces Child with Affects. A SWITCH keeps its Child there and
         * only promotes Controls, so both are followed here. Stock has
         * Controls == Child on every switch; Tournament Edition's re-exported
         * heads do not (root: Child 0x50, Controls 0x68; the second switch:
         * Controls NULL) - following Controls alone left 10 of C3FZ's 15
         * nodes big-endian, and every character wearing one crashed the load
         * (READ 0x6800000d = an unswapped 0x05000068 + 8). */
        /* (the Data offset is the file's own word: inside the file first) */
        if (opcode == MODELNODE_OPCODE_LOD && dataoff != 0xFFFFFFFFu && dataoff < c->size && c->size - dataoff >= 0xc) {
            child = segoff(c->d + dataoff + 0x8);   /* Affects */
        } else if (opcode == MODELNODE_OPCODE_SWITCH && dataoff != 0xFFFFFFFFu && dataoff < c->size && c->size - dataoff >= 0x4) {
            if (sp < MSTACK) stack[sp++] = segoff(c->d + dataoff + 0x0);   /* Controls */
        } else if (opcode == MODELNODE_OPCODE_BSP && dataoff != 0xFFFFFFFFu && dataoff < c->size && c->size - dataoff >= 0x20) {
            /* two children */
            if (sp < MSTACK) stack[sp++] = segoff(c->d + dataoff + 0x18);
            if (sp < MSTACK) stack[sp++] = segoff(c->d + dataoff + 0x1c);
        }
        /* convert this node's rodata + owned data BEFORE swapping the node
         * pointers (dataoff etc. are read as raw offsets above) */
        convNode(c, off, dataoff, opcode);
        /* swap the ModelNode itself: Opcode u16, pad u16, 5 pointer words */
        c->done[off] = 1;
        {
            u8 *p = c->d + off;
            u8 t = p[0]; p[0] = p[1]; p[1] = t;   /* Opcode */
            t = p[2]; p[2] = p[3]; p[3] = t;       /* pad */
            portSwap4Run(p + 4, 5);                    /* Data,Parent,Next,Prev,Child */
        }
        c->nnodes++;
        if (sp < MSTACK) stack[sp++] = nxt;
        if (sp < MSTACK) stack[sp++] = child;
    }
}

/* compiledRoot: the root offset of the COMPILED blob - the compiled header's
 * counts, which differ from numSwitches/numtextures once the ROM's own
 * ModelFileHeader has been served for a mod that changed them (romdata.md
 * §12e); the root-opcode catch below must index the compiled blob at its own
 * root, not the mod's. Pass rootoff's value when there is no difference. */
s32 romfileModelConvert(u8 *data, u32 size, s32 numSwitches, s32 numtextures, const char *name, const u8 *compiled, u32 compiledRoot)
{
    struct mconv c;
    u32 rootoff, i;

    if (numSwitches < 0 || numtextures < 0) {
        return 0;
    }
    rootoff = (u32) numSwitches * 4 + (u32) numtextures * 12;
    if (rootoff + 24 > size) {
        portConLogf("ge: romdata: model %s: root 0x%X past the %u-byte file\n", name, rootoff, size);
        return 0;
    }
    memset(&c, 0, sizeof(c));
    c.d = data;
    c.size = size;
    c.name = name;
    c.root = rootoff;
    c.done = (u8 *) calloc(1, size);
    if (c.done == NULL) {
        return 0;
    }

    /* Switches[]: node offsets */
    for (i = 0; i < (u32) numSwitches; i++) {
        if (mark(&c, i * 4, 4)) portSwap4Run(data + i * 4, 1);
    }
    /* Textures[]: TextureID u32 + 7 flag bytes + pad */
    for (i = 0; i < (u32) numtextures; i++) {
        u32 o = (u32) numSwitches * 4 + i * 12;
        if (mark(&c, o, 12)) portSwap4Run(data + o, 1);
    }
    walk(&c, rootoff);

    /* Inline (segment-5) textures stay the N64 byte image here: the
     * compare below skips their ranges and portSwapInlineTextures
     * (objecthandler_2.c, its fromRom arm) makes them the importer's texel
     * layout. (SDL3 swapped them to the compiled layout here instead;
     * coop-mods' route kept, as it also covers mip chains and a served
     * file that falls back to the compiled copy.) */

    free(c.done);

    if (compiled != NULL) {
        u32 diff = 0, first = 0;
        /* The compiled copy's pointers are relocated to real addresses while
         * the converted ROM still holds 0x05000000+offset, so a 0x05xxxxxx word
         * matching (compiled - base), or identical in both, is not a
         * difference. Any other mismatch is a real difference (a mod);
         * model_probe.py is the byte-exact regression test. */
        u32 base = (u32) (uintptr_t) compiled;
        /* The decompressed ROM file has trailing zero padding the compiled copy
         * lacks, so trim trailing all-zero words before comparing to avoid
         * reading past the compiled blob. They are never model content (an
         * ENDDL's zero word follows a non-zero opcode word). */
        u32 cmpEnd = size;
        while (cmpEnd >= 4 && data[cmpEnd - 4] == 0 && data[cmpEnd - 3] == 0 &&
               data[cmpEnd - 2] == 0 && data[cmpEnd - 1] == 0) {
            cmpEnd -= 4;
        }
        /* Inline (segment-5) texture blobs - the three menu models: the
         * compiled file carries them as u32 words whose bytes are reversed
         * on PC (objecthandler_2.c portSwapInlineTextures undoes that at
         * load), while the served file is the N64 byte image already. Their
         * ranges differ by construction, so skip them in the compare. */
        u32 texlo[16], texhi[16];
        u32 ntex = 0;
        for (i = 0; i < (u32) numtextures && ntex < 16; i++) {
            const u8 *t = data + (u32) numSwitches * 4 + i * 12;
            u32 id = t[0] | (t[1] << 8) | (t[2] << 16) | ((u32) t[3] << 24); /* host order now */
            if ((id >> 24) == 0x05u) {
                u32 levels = t[6] ? t[6] : 1, l, len = 0; /* MipMapTiles: the whole chain is in the blob */
                u32 lo = id & 0x00FFFFFFu;
                for (l = 0; l < levels; l++) {
                    u32 lw = (u32) t[4] >> l, lh = (u32) t[5] >> l;
                    len += (((lw ? lw : 1) * (lh ? lh : 1)) << t[8]) >> 1; /* W * H * (4 << RenderDepth) / 8 */
                }
                texlo[ntex] = lo >= 8 ? lo - 8 : 0; /* the 8-byte header before each blob is reversed too */
                texhi[ntex] = (lo + len + 15) & ~15u; /* ... and the pad up to the next header */
                ntex++;
            }
        }
        for (i = 0; i + 4 <= cmpEnd; ) {
            u32 a = portBe32(data + i);
            u32 b = portBe32(compiled + i);
            u32 k, inline_tex = 0;
            for (k = 0; k < ntex; k++) {
                if (i >= texlo[k] && i < texhi[k]) {
                    inline_tex = 1;
                }
            }
            if (inline_tex) {
                i += 4;
                continue;
            }
            if (a != b) {
                /* little-endian words: read them LE for the pointer test */
                u32 la = data[i] | (data[i+1] << 8) | (data[i+2] << 16) | ((u32) data[i+3] << 24);
                u32 lb = compiled[i] | (compiled[i+1] << 8) | (compiled[i+2] << 16) | ((u32) compiled[i+3] << 24);
                if ((la & 0xFF000000u) == 0x05000000u &&
                    ((la & 0x00FFFFFFu) == lb || (la & 0x00FFFFFFu) == (lb - base))) {
                    i += 4;
                    continue; /* correct segment pointer (bare or relocated) */
                }
                if (diff == 0) first = i;
                diff++;
            }
            i += 4;
        }
        if (diff == 0) {
            portConLogf("ge: romdata: model %-16s identical to the compiled-in object (%u nodes, %u verts, %u DLs)\n",
                    name, c.nnodes, c.nverts, c.ndls);
        } else {
            portConLogf("ge: romdata: model %-16s DIFFERS: %u bytes (first 0x%X) [nSw=%d nTex=%d size=%u nodes=%u verts=%u dls=%u] (a mod, or a converter bug: model_probe.py)\n",
                    name, diff, first, numSwitches, numtextures, size, c.nnodes, c.nverts, c.ndls);
        }
    } else {
        portConLogf("ge: romdata: model %-16s converted (%u nodes, %u verts, %u DLs, nSw=%d)%s\n",
                name, c.nnodes, c.nverts, c.ndls, numSwitches, c.bad ? " - BOUNDS ISSUES" : "");
    }
    /* Sanity checks for a mod whose switch/texture count differs from the
     * compiled MODELFILEHEADER: rootoff then lands in the wrong place and the
     * node graph parses from garbage. Either check failing means "use the
     * compiled copy instead" (a mod must never be fatal):
     *
     * 1. The root opcode must match the compiled model's. Mods change geometry
     *    and textures, not the top-level node type, so a mismatch means rootoff
     *    is wrong (a stray BBOX root later crashed chrpropBBOXGetYmin). Both
     *    the root and the compiled copy are host byte order here.
     * 2. There must be some geometry (a Vertex array or a display list). None
     *    means the walk parsed header bytes as nodes.
     *
     * A genuinely empty or root-identical model only ever falls back to its
     * byte-identical compiled copy, so neither catch changes a valid result.
     *
     * Catch 1 only applies while the root sits where the COMPILED header puts
     * it. Since model headers are served from the cart (romdata.md 12e), a
     * header with the cart's own counts moves the root to the right place,
     * and a mod may change the top node too: RickrollEye's CheadmandyZ is a
     * whole character (nSw=7, 49 nodes) in a head's slot - rejected by this
     * catch, the stock head was then attached as a body and faulted. */
    if (compiled != NULL && c.root == compiledRoot &&
        (data[c.root] != compiled[compiledRoot] || data[c.root + 1] != compiled[compiledRoot + 1])) {
        portConLogf("ge: romdata: model %-16s root opcode differs from the compiled model's - serving the compiled copy (mod count mismatch?)\n", name);
        return 0;
    }
    if (c.nverts == 0 && c.ndls == 0) {
        portConLogf("ge: romdata: model %-16s has no geometry after convert - serving the compiled copy (mod header/count mismatch?)\n", name);
        return 0;
    }
    return c.bad == 0;
}

/* ==== 64-bit: host-layout node tree ==================================== */

#include "port_widen.h"
#if PORT_WIDEN
/* The converted image above is the N64 layout: 24-byte nodes and rodata
 * records with 4-byte pointer slots, which the 64-bit structs cannot overlay
 * (a ModelNode is 48 bytes there). This pass copies every node, rodata record
 * and OP05/OP07 child table into a pinned host-layout block (layout64.h maps)
 * and resolves the segment-5 words: node and record references become host
 * pointers into the block, bulk references (vertices, display lists, point
 * usage, images) stay pointers into the image, where the DL words' own
 * segment-5 offsets keep resolving. The header's Switches table becomes a host
 * pointer array. After this the game's promote walk (sub_GAME_7F075A90 with
 * vma == fileramaddr) finds nothing tagged and only sets BaseAddr; the
 * collision-vertex byte fixups it would do once per fresh image are done here
 * instead, with BaseAddr preset so the walk skips them. */

struct mw {
    u8 *d;
    u32 size, root;
    u32 *nodeMap;      /* word index -> node number + 1 */
    u32 *recMap;       /* word index -> record number + 1 */
    u32 *nodeOff;      /* node number -> file offset */
    u32 nnodes, nnodesCap;
    u32 *recOff;       /* record number -> file offset */
    u16 *recOp;        /* record number -> opcode */
    u32 nrecs, nrecsCap;
    u8 **nodeHost;     /* node number -> host copy */
    u8 **recHost;      /* record number -> host copy */
    u32 unresolved, bad;
    const char *name;
};

struct mwkind { const struct portLayout *L; u16 n64size; };

static const struct mwkind *mwKind(u32 opcode)
{
    static const struct mwkind kinds[MODELNODE_OPCODE_MAX] = {
        [MODELNODE_OPCODE_HEADER]      = { &kLayout_ModelRoData_HeaderRecord, 16 },
        [MODELNODE_OPCODE_GROUP]       = { &kLayout_ModelRoData_GroupRecord, 28 },
        [MODELNODE_OPCODE_OP03]        = { &kLayout_ModelRoData_GroupRecord, 28 },
        [MODELNODE_OPCODE_DL]          = { &kLayout_ModelRoData_DisplayListRecord, 20 },
        [MODELNODE_OPCODE_OP05]        = { &kLayout_ModelRoData_Op05Record, 424 },
        [MODELNODE_OPCODE_OP06]        = { &kLayout_ModelRoData_Op06Record, 24 },
        [MODELNODE_OPCODE_OP07]        = { &kLayout_ModelRoData_Op07Record, 432 },
        [MODELNODE_OPCODE_LOD]         = { &kLayout_ModelRoData_LODRecord, 16 },
        [MODELNODE_OPCODE_BSP]         = { &kLayout_ModelRoData_BSPRecord, 36 },
        [MODELNODE_OPCODE_BBOX]        = { &kLayout_ModelRoData_BoundingBoxRecord, 28 },
        [MODELNODE_OPCODE_OP11]        = { &kLayout_ModelRoData_Op11Record, 76 },
        [MODELNODE_OPCODE_GUNFIRE]     = { &kLayout_ModelRoData_GunfireRecord, 40 },
        [MODELNODE_OPCODE_SHADOW]      = { &kLayout_ModelRoData_ShadowRecord, 32 },
        [MODELNODE_OPCODE_OP14]        = { &kLayout_ModelRoData_Op14Record, 16 },
        [MODELNODE_OPCODE_INTERLINK]   = { &kLayout_ModelRoData_InterlinkageRecord, 28 },
        [MODELNODE_OPCODE_OP16]        = { &kLayout_ModelNode_Op16Record, 24 },
        [MODELNODE_OPCODE_OP17]        = { &kLayout_ModelRoData_Op17Record, 32 },
        [MODELNODE_OPCODE_SWITCH]      = { &kLayout_ModelRoData_SwitchRecord, 8 },
        [MODELNODE_OPCODE_OP20]        = { &kLayout_ModelRoData_HeaderRecord, 16 },
        [MODELNODE_OPCODE_GROUPSIMPLE] = { &kLayout_ModelRoData_GroupSimpleRecord, 20 },
        [MODELNODE_OPCODE_DLPRIMARY]   = { &kLayout_ModelRoData_DisplayListPrimaryRecord, 16 },
        [MODELNODE_OPCODE_HEAD]        = { &kLayout_ModelRoData_HeadPlaceholderRecord, 4 },
        [MODELNODE_OPCODE_DLCOLLISION] = { &kLayout_ModelRoData_DisplayList_CollisionRecord, 32 },
    };
    if (opcode >= MODELNODE_OPCODE_MAX || kinds[opcode].L == NULL) {
        return NULL;
    }
    return &kinds[opcode];
}

/* host-order word of the converted image */
static u32 mwWord(const struct mw *c, u32 off)
{
    u32 v;
    if (off + 4 > c->size) {
        return 0;
    }
    memcpy(&v, c->d + off, 4);
    return v;
}

/* a segment-5 word's file offset, or ~0 when NULL or not a 0x05 reference */
static u32 mwSeg(u32 w)
{
    return (w != 0 && (w >> 24) == 0x05) ? (w & 0x00FFFFFFu) : 0xFFFFFFFFu;
}

static u32 mwAddNode(struct mw *c, u32 off)
{
    if (off == 0xFFFFFFFFu || off < c->root || off + 24 > c->size || (off & 3)) {
        if (off != 0xFFFFFFFFu) c->bad++;
        return 0;
    }
    if (c->nodeMap[off >> 2] != 0) {
        return 0;
    }
    if (c->nnodes == c->nnodesCap) {
        c->nnodesCap = c->nnodesCap ? c->nnodesCap * 2 : 256;
        c->nodeOff = (u32 *) realloc(c->nodeOff, c->nnodesCap * sizeof(u32));
    }
    c->nodeOff[c->nnodes] = off;
    c->nodeMap[off >> 2] = ++c->nnodes;
    return 1;
}

static void mwAddRec(struct mw *c, u32 off, u32 opcode)
{
    const struct mwkind *k = mwKind(opcode);
    if (k == NULL || off == 0xFFFFFFFFu || off + k->n64size > c->size || (off & 3)) {
        if (off != 0xFFFFFFFFu && k != NULL) c->bad++;
        return;
    }
    if (c->recMap[off >> 2] != 0) {
        return;
    }
    if (c->nrecs == c->nrecsCap) {
        c->nrecsCap = c->nrecsCap ? c->nrecsCap * 2 : 256;
        c->recOff = (u32 *) realloc(c->recOff, c->nrecsCap * sizeof(u32));
        c->recOp = (u16 *) realloc(c->recOp, c->nrecsCap * sizeof(u16));
    }
    c->recOff[c->nrecs] = off;
    c->recOp[c->nrecs] = (u16) opcode;
    c->recMap[off >> 2] = ++c->nrecs;
}

/* every node reachable through the node pointers and the record links */
static void mwDiscover(struct mw *c, s32 numSwitches)
{
    u32 i, n = 0;
    mwAddNode(c, c->root);
    for (i = 0; i < (u32) numSwitches; i++) {
        mwAddNode(c, mwSeg(mwWord(c, i * 4)));
    }
    while (n < c->nnodes) {
        u32 off = c->nodeOff[n++];
        u32 opcode = mwWord(c, off) & 0xff;
        u32 data = mwSeg(mwWord(c, off + 4));
        mwAddNode(c, mwSeg(mwWord(c, off + 0x8)));    /* Parent */
        mwAddNode(c, mwSeg(mwWord(c, off + 0xc)));    /* Next */
        mwAddNode(c, mwSeg(mwWord(c, off + 0x10)));   /* Prev */
        mwAddNode(c, mwSeg(mwWord(c, off + 0x14)));   /* Child */
        mwAddRec(c, data, opcode);
        if (data == 0xFFFFFFFFu) {
            continue;
        }
        switch (opcode) {
        case MODELNODE_OPCODE_HEADER:
        case MODELNODE_OPCODE_OP20:
            mwAddNode(c, mwSeg(mwWord(c, data + 0x4)));   /* FirstGroup */
            break;
        case MODELNODE_OPCODE_GROUP:
        case MODELNODE_OPCODE_OP03:
        case MODELNODE_OPCODE_OP17:
            mwAddNode(c, mwSeg(mwWord(c, data + 0x14)));  /* ChildGroup / othernode */
            break;
        case MODELNODE_OPCODE_OP07:
            mwAddNode(c, mwSeg(mwWord(c, data + 0x0)));
            mwAddNode(c, mwSeg(mwWord(c, data + 0x4)));
            break;
        case MODELNODE_OPCODE_LOD:
            mwAddNode(c, mwSeg(mwWord(c, data + 0x8)));   /* Affects */
            break;
        case MODELNODE_OPCODE_BSP:
            mwAddNode(c, mwSeg(mwWord(c, data + 0x18)));
            mwAddNode(c, mwSeg(mwWord(c, data + 0x1c)));
            break;
        case MODELNODE_OPCODE_SHADOW:
            mwAddNode(c, mwSeg(mwWord(c, data + 0x14)));  /* HeaderNode */
            break;
        case MODELNODE_OPCODE_SWITCH:
            mwAddNode(c, mwSeg(mwWord(c, data + 0x0)));   /* Controls */
            break;
        default:
            break;
        }
    }
}

/* a file word that names a node or a record -> its host copy, through that
 * kind's map (word index -> number + 1) and table */
static void *mwLookup(struct mw *c, u32 w, const u32 *map, u8 **host)
{
    u32 off = mwSeg(w);
    if (w == 0) {
        return NULL;
    }
    if (off != 0xFFFFFFFFu && (off >> 2) < (c->size >> 2) && map[off >> 2] != 0) {
        return host[map[off >> 2] - 1];
    }
    c->unresolved++;
    return (void *) (uintptr_t) w; /* left as the word: the game will see garbage, the log says so */
}

static void *mwNode(struct mw *c, u32 w)
{
    return mwLookup(c, w, c->nodeMap, c->nodeHost);
}

static void *mwRec(struct mw *c, u32 w)
{
    return mwLookup(c, w, c->recMap, c->recHost);
}

/* vertices, display lists, point usage, images: stay in the image */
static void *mwBulk(struct mw *c, u32 w)
{
    u32 off = mwSeg(w);
    if (off == 0xFFFFFFFFu) {
        return (void *) (uintptr_t) w; /* NULL, or a word that is not a 0x05 reference */
    }
    if (off >= c->size) {
        c->bad++;
    }
    return c->d + off;
}

/* OP05/OP07 child tables: ModelRoData_Child is 8 bytes on N64, 16 here */
static struct ModelRoData_Child *mwChildren(struct mw *c, u8 **cur, u32 w, s32 n)
{
    u32 off = mwSeg(w);
    struct ModelRoData_Child *host;
    s32 i;
    if (off == 0xFFFFFFFFu || n <= 0 || n > 4096 || off + (u32) n * 8 > c->size) {
        return (struct ModelRoData_Child *) mwBulk(c, w);
    }
    host = (struct ModelRoData_Child *) portAlign8(*cur);
    *cur = (u8 *) (host + n);
    for (i = 0; i < n; i++) {
        portWidenCopy(&host[i], c->d + off + i * 8, &kLayout_ModelRoData_Child, 8);
        host[i].unk04 = (u8 *) mwBulk(c, (u32) (uintptr_t) host[i].unk04);
    }
    return host;
}

static void mwFixupRecord(struct mw *c, u8 **cur, u32 i)
{
    union ModelRoData *r = (union ModelRoData *) c->recHost[i];
#define W(f) ((u32) (uintptr_t) (f))
    switch (c->recOp[i]) {
    case MODELNODE_OPCODE_HEADER:
    case MODELNODE_OPCODE_OP20:
        r->Header.FirstGroupNode = (ModelNode *) mwNode(c, W(r->Header.FirstGroupNode));
        break;
    case MODELNODE_OPCODE_GROUP:
    case MODELNODE_OPCODE_OP03:
        r->Group.ChildGroupNode = (ModelNode *) mwNode(c, W(r->Group.ChildGroupNode));
        break;
    case MODELNODE_OPCODE_OP17:
        {   /* not in the union: the game reads OP17 nodes as GroupRecords */
            ModelRoData_Op17Record *o = (ModelRoData_Op17Record *) r;
            o->othernode = (ModelNode *) mwNode(c, W(o->othernode));
        }
        break;
    case MODELNODE_OPCODE_DL:
        r->DisplayList.Primary = (Gfx *) mwBulk(c, W(r->DisplayList.Primary));
        r->DisplayList.Secondary = (Gfx *) mwBulk(c, W(r->DisplayList.Secondary));
        r->DisplayList.Vertices = (Vertex *) mwBulk(c, W(r->DisplayList.Vertices));
        r->DisplayList.BaseAddr = NULL;
        break;
    case MODELNODE_OPCODE_OP05:
        r->Op05.Children = mwChildren(c, cur, W(r->Op05.Children), r->Op05.NumChildren);
        r->Op05.Vertices = (Vertex *) mwBulk(c, W(r->Op05.Vertices));
        r->Op05.Images = (struct sImageTableEntry *) mwBulk(c, W(r->Op05.Images));
        r->Op05.BaseAddr = NULL;
        break;
    case MODELNODE_OPCODE_OP07:
        r->Op07.unk00 = (ModelNode *) mwNode(c, W(r->Op07.unk00));
        r->Op07.unk04 = (ModelNode *) mwNode(c, W(r->Op07.unk04));
        r->Op07.Children = mwChildren(c, cur, W(r->Op07.Children), r->Op07.NumChildren);
        r->Op07.Vertices = (Vertex *) mwBulk(c, W(r->Op07.Vertices));
        r->Op07.Images = (struct sImageTableEntry *) mwBulk(c, W(r->Op07.Images));
        r->Op07.BaseAddr = NULL;
        break;
    case MODELNODE_OPCODE_OP06:
        r->Op06.BaseAddr = NULL;
        break;
    case MODELNODE_OPCODE_LOD:
        r->LOD.Affects = (ModelNode *) mwNode(c, W(r->LOD.Affects));
        break;
    case MODELNODE_OPCODE_BSP:
        r->BSP.leftChild = (ModelNode *) mwNode(c, W(r->BSP.leftChild));
        r->BSP.rightChild = (ModelNode *) mwNode(c, W(r->BSP.rightChild));
        break;
    case MODELNODE_OPCODE_OP11:
        r->Op11.unk0c[15] = (u32) (uintptr_t) mwBulk(c, r->Op11.unk0c[15]);
        r->Op11.BaseAddr = NULL;
        break;
    case MODELNODE_OPCODE_GUNFIRE:
        r->Gunfire.Image = mwBulk(c, W(r->Gunfire.Image));
        r->Gunfire.BaseAddr = 0;
        break;
    case MODELNODE_OPCODE_SHADOW:
        r->Shadow.image = mwBulk(c, W(r->Shadow.image));
        r->Shadow.HeaderNode = (ModelNode *) mwNode(c, W(r->Shadow.HeaderNode));
        r->Shadow.BaseAddr = NULL;
        break;
    case MODELNODE_OPCODE_SWITCH:
        r->Switch.Controls = (ModelNode *) mwNode(c, W(r->Switch.Controls));
        break;
    case MODELNODE_OPCODE_DLPRIMARY:
        r->DisplayListPrimary.Vertices = (Vertex *) mwBulk(c, W(r->DisplayListPrimary.Vertices));
        r->DisplayListPrimary.Primary = (Gfx *) mwBulk(c, W(r->DisplayListPrimary.Primary));
        r->DisplayListPrimary.BaseAddr = NULL;
        break;
    case MODELNODE_OPCODE_DLCOLLISION: {
        ModelRoData_DisplayList_CollisionRecord *dc = &r->DisplayListCollisions;
        u32 cvoff = mwSeg(W(dc->CollisionVertices));
        s32 n = dc->numCollisionVertices, k;
        dc->Primary = (Gfx *) mwBulk(c, W(dc->Primary));
        dc->Secondary = (Gfx *) mwBulk(c, W(dc->Secondary));
        dc->Vertices = (Vertex *) mwBulk(c, W(dc->Vertices));
        dc->CollisionVertices = (Vertex *) mwBulk(c, W(dc->CollisionVertices));
        dc->PointUsage = (s16 *) mwBulk(c, W(dc->PointUsage));
        /* The byte fixups modelPromoteNodeOffsetsToPointers does once per
         * fresh image (its DLCOLLISION case): the +0x8 union is a node link
         * the vertex swap treated as two s16 texcoords, so its halves are
         * swapped, and the +0xc related index is still big-endian. Then the
         * link resolves to the host node. BaseAddr is preset so the walk
         * skips its copy of this. */
        if (cvoff != 0xFFFFFFFFu && n > 0 && cvoff + (u32) n * 16 <= c->size) {
            for (k = 0; k < n; k++) {
                Vertex *v = (Vertex *) (c->d + cvoff + k * 16);
                u32 w = v->LinkedTo;
                if (w != 0 && (w & 0x0000FF00u) == 0x00000500u) {
                    w = (w << 16) | (w >> 16);
                    v->CollisionRelatedIndex = (s16) ((((u16) v->CollisionRelatedIndex) >> 8) |
                                                      (((u16) v->CollisionRelatedIndex) << 8));
                }
                v->LinkedTo = (u32) (uintptr_t) mwNode(c, w);
            }
        }
        dc->BaseAddr = c->d;
        break;
    }
    default:
        break;
    }
#undef W
}

s32 romfileModelWiden(u8 *data, u32 size, s32 numSwitches, s32 numtextures, const char *name, s32 fileidx,
                      struct ModelNode **rootOut, struct ModelNode ***switchesOut)
{
    struct mw c;
    u32 i, total;
    u8 *block, *cur;
    ModelNode **sw;
    static s32 announced;

    (void) fileidx; /* the block is keyed by address below */
    memset(&c, 0, sizeof(c));
    c.d = data;
    c.size = size & ~3u;
    c.name = name;
    c.root = (u32) numSwitches * 4 + (u32) numtextures * 12;
    c.nodeMap = (u32 *) calloc(c.size / 4 + 1, sizeof(u32));
    c.recMap = (u32 *) calloc(c.size / 4 + 1, sizeof(u32));
    if (c.nodeMap == NULL || c.recMap == NULL) {
        free(c.nodeMap);
        free(c.recMap);
        return 0;
    }
    mwDiscover(&c, numSwitches);

    /* block: nodes, then records (8-aligned), child tables, the Switches table */
    total = c.nnodes * sizeof(ModelNode);
    for (i = 0; i < c.nrecs; i++) {
        total += (mwKind(c.recOp[i])->L->size64 + 7u) & ~7u;
        if (c.recOp[i] == MODELNODE_OPCODE_OP05 || c.recOp[i] == MODELNODE_OPCODE_OP07) {
            u32 off = c.recOff[i] + (c.recOp[i] == MODELNODE_OPCODE_OP07 ? 8 : 0);
            s32 n = (s32) mwWord(&c, off);
            if (n > 0 && n <= 4096) {
                total += 8 + (u32) n * sizeof(struct ModelRoData_Child);
            }
        }
    }
    total += (u32) numSwitches * sizeof(ModelNode *) + 16;
    /* Keyed by the image address, not the file: two live copies of one model
     * (both players' hand buffers) each need their own tree, and a buffer
     * reloaded with another file takes the block over. data is pinned. */
    block = (u8 *) portWidenAlloc(PORT_WIDEN_TAG_MODEL, (u32) (uintptr_t) data, total, "model records");
    c.nodeHost = (u8 **) malloc((c.nnodes + 1) * sizeof(u8 *));
    c.recHost = (u8 **) malloc((c.nrecs + 1) * sizeof(u8 *));
    cur = block;
    for (i = 0; i < c.nnodes; i++) {
        c.nodeHost[i] = cur;
        portWidenCopy(cur, data + c.nodeOff[i], &kLayout_ModelNode, 24);
        cur += sizeof(ModelNode);
    }
    for (i = 0; i < c.nrecs; i++) {
        const struct mwkind *k = mwKind(c.recOp[i]);
        cur = portAlign8(cur);
        c.recHost[i] = cur;
        portWidenCopy(cur, data + c.recOff[i], k->L, k->n64size);
        cur += k->L->size64;
    }
    for (i = 0; i < c.nnodes; i++) {
        ModelNode *n = (ModelNode *) c.nodeHost[i];
        n->Data = (union ModelRoData *) mwRec(&c, (u32) (uintptr_t) n->Data);
        n->Parent = (ModelNode *) mwNode(&c, (u32) (uintptr_t) n->Parent);
        n->Next = (ModelNode *) mwNode(&c, (u32) (uintptr_t) n->Next);
        n->Prev = (ModelNode *) mwNode(&c, (u32) (uintptr_t) n->Prev);
        n->Child = (ModelNode *) mwNode(&c, (u32) (uintptr_t) n->Child);
    }
    for (i = 0; i < c.nrecs; i++) {
        mwFixupRecord(&c, &cur, i);
    }
    sw = (ModelNode **) portAlign8(cur);
    for (i = 0; i < (u32) numSwitches; i++) {
        sw[i] = (ModelNode *) mwNode(&c, mwWord(&c, i * 4));
    }
    cur = (u8 *) (sw + numSwitches);
    if ((u32) (cur - block) > total) {
        portConLogf("ge: romdata: model %s: host records overran their block (%u > %u) - cannot run\n",
                name, (u32) (cur - block), total);
        exit(1);
    }

    if (c.bad || c.nodeMap[c.root >> 2] == 0) {
        /* coop-mods' mis-parse guard (objecthandler_2.c portPromoteOutOfRange
         * on 32-bit, docs/port/mod-table-indexes.md): a segment-5 reference
         * outside the image proves the graph mis-parsed (Goldfinger's GuziZ),
         * and every later consumer would read the same garbage, so do not
         * serve it - the caller renders nothing instead. Unresolved words
         * that are not 0x05 references stay a warning (below), as the 32-bit
         * PROMOTE leaves those alone too. */
        portConLogf("ge: romdata: model %-16s MIS-PARSED: %u bounds issue(s) in its own "
                    "%u-byte image - not serving this graph\n", name, c.bad, size);
        free(c.nodeMap);
        free(c.recMap);
        free(c.nodeOff);
        free(c.recOff);
        free(c.recOp);
        free(c.nodeHost);
        free(c.recHost);
        return 0;
    }
    *rootOut = (ModelNode *) c.nodeHost[c.nodeMap[c.root >> 2] - 1];
    *switchesOut = sw;
    if (!announced) {
        announced = 1;
        portConLogf("ge: romdata: 64-bit: model node trees are rebuilt in host layout (first: %s, %u nodes, %u records, %u bytes)\n",
                name, c.nnodes, c.nrecs, total);
    }
    if (c.unresolved) {
        portConLogf("ge: romdata: model %-16s host-layout rebuild: %u unresolved references\n",
                name, c.unresolved);
    }
    free(c.nodeMap);
    free(c.recMap);
    free(c.nodeOff);
    free(c.recOff);
    free(c.recOp);
    free(c.nodeHost);
    free(c.recHost);
    return 1;
}
#endif
