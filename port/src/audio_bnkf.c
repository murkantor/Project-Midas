/**
 * alBnkfNew for the PC port: the big-endian-aware bank (.ctl) loader.
 *
 * The rest of the AL library is the real one (see CMakeLists' audio block);
 * bnkf.c is the one file left out, because the bank image is big-endian and
 * has 4-byte pointer slots. 64-bit hosts rebuild the bank tree in host layout
 * (portBnkfRebuild); the 32-bit build patches the image in place
 * (portBnkfPatch*, compiled only there).
 */
#include <string.h>
#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>

#include <ultra64.h>
#include "port_sched.h"
#include "port_host.h"
#include "port_audio.h"
#include <PR/libaudio.h>
#include "port_util.h"

/* ==== bank file (REAL, audio phase 1) ==================================== */
/*
 * The _sfxctl/_instrumentsctl segments now carry the REAL SGI .ctl images
 * (byte-exact BIG-ENDIAN, revision 'B1'; see port/src/segments.c). This is
 * bnkf.c's patch walk with the BE->native field conversion folded in: on
 * N64 native IS big-endian so SGI reads fields directly; on PC every
 * multibyte field must be swapped exactly once, then offsets promoted to
 * host pointers (i686 build: 4-byte pointers overwrite 4-byte offsets in
 * place, same as N64).
 *
 * Guards against double work: bank/instrument/sound/wavetable records
 * carry a flags byte (SGI's own revisit guard, reused). Envelopes, ADPCM
 * books and loop records have NO flags field and CAN be shared, so their
 * content-swap is tracked in a visited set; the pointer fields referencing
 * them are per-parent and always patched.
 *
 * Format verified against assets/music/sfx.ctl before writing this:
 * revision B1, bankCount 1, bank @0x5BA0 {instCount 1, sampleRate 22050,
 * instArray[0]=0x5778}, instrument {vol 7F, pan 40, bendRange 200,
 * soundCount 261, soundArray at +16} - STANDARD layout (GE's snd.h "Alt"
 * view reads soundArray at +12 with 1-based sfx indices; the addresses
 * coincide, so both views work off this patch).
 */

static u16 portBSwap16(u16 v)
{
    return (u16)((v >> 8) | (v << 8));
}

#define BNKF_VISIT_MAX 4096

static const void *s_bnkfVisited[BNKF_VISIT_MAX];
static s32 s_bnkfVisitedCount;

/* SOFT RESET: the bank copies come back big-endian at the same addresses */
void portBnkfSoftReset(void)
{
    s_bnkfVisitedCount = 0;
}

/* returns 1 the first time ptr is seen, 0 after */
static s32 portBnkfVisit(const void *ptr)
{
    s32 i;

    for (i = 0; i < s_bnkfVisitedCount; i++) {
        if (s_bnkfVisited[i] == ptr) {
            return 0;
        }
    }
    if (s_bnkfVisitedCount < BNKF_VISIT_MAX) {
        s_bnkfVisited[s_bnkfVisitedCount++] = ptr;
    }
    return 1;
}

#if UINTPTR_MAX <= 0xFFFFFFFFu /* 32-bit build only: in-place patch, 4-byte pointers overwrite 4-byte offsets */
static u32 portBSwap32(u32 v)
{
    return (v >> 24) | ((v >> 8) & 0xFF00u) | ((v & 0xFF00u) << 8) | (v << 24);
}

static void portBnkfPatchSound(ALSound *s, uintptr_t base, uintptr_t table)
{
    ALWaveTable *w;

    if (s->flags) {
        return;
    }
    s->flags = 1;

    s->envelope = (ALEnvelope *)(base + portBSwap32((u32)s->envelope));
    if (portBnkfVisit(s->envelope)) {
        s->envelope->attackTime = (s32)portBSwap32((u32)s->envelope->attackTime);
        s->envelope->decayTime = (s32)portBSwap32((u32)s->envelope->decayTime);
        s->envelope->releaseTime = (s32)portBSwap32((u32)s->envelope->releaseTime);
    }

    /* keymap fields are all bytes - promote the pointer, nothing to swap */
    s->keyMap = (ALKeyMap *)(base + portBSwap32((u32)s->keyMap));

    s->wavetable = (ALWaveTable *)(base + portBSwap32((u32)s->wavetable));
    w = s->wavetable;
    if (!w->flags) {
        w->flags = 1;
        w->base = (u8 *)(table + portBSwap32((u32)w->base));
        w->len = (s32)portBSwap32((u32)w->len);

        if (w->type == AL_ADPCM_WAVE) {
            if (w->waveInfo.adpcmWave.book != NULL) {
                ALADPCMBook *book = (ALADPCMBook *)(base + portBSwap32((u32)w->waveInfo.adpcmWave.book));

                w->waveInfo.adpcmWave.book = book;
                if (portBnkfVisit(book)) {
                    s32 n;

                    book->order = (s32)portBSwap32((u32)book->order);
                    book->npredictors = (s32)portBSwap32((u32)book->npredictors);
                    for (n = 0; n < book->order * book->npredictors * 8; n++) {
                        book->book[n] = (s16)portBSwap16((u16)book->book[n]);
                    }
                }
            }
            if (w->waveInfo.adpcmWave.loop != NULL) {
                ALADPCMloop *loop = (ALADPCMloop *)(base + portBSwap32((u32)w->waveInfo.adpcmWave.loop));

                w->waveInfo.adpcmWave.loop = loop;
                if (portBnkfVisit(loop)) {
                    s32 n;

                    loop->start = portBSwap32(loop->start);
                    loop->end = portBSwap32(loop->end);
                    loop->count = portBSwap32(loop->count);
                    for (n = 0; n < 16; n++) {
                        ((s16 *)loop->state)[n] = (s16)portBSwap16((u16)((s16 *)loop->state)[n]);
                    }
                }
            }
        } else if (w->type == AL_RAW16_WAVE) {
            if (w->waveInfo.rawWave.loop != NULL) {
                ALRawLoop *loop = (ALRawLoop *)(base + portBSwap32((u32)w->waveInfo.rawWave.loop));

                w->waveInfo.rawWave.loop = loop;
                if (portBnkfVisit(loop)) {
                    loop->start = portBSwap32(loop->start);
                    loop->end = portBSwap32(loop->end);
                    loop->count = portBSwap32(loop->count);
                }
            }

            /* RAW16 samples are big-endian s16 in the .tbl but the mixer
             * plays native s16, so swap them once (visited-guarded). ADPCM
             * decodes bytes and needs no swap. */
            if (portBnkfVisit(w->base)) {
                s16 *smp = (s16 *)w->base;
                s32 ns = w->len >> 1;
                s32 k;

                for (k = 0; k < ns; k++) {
                    smp[k] = (s16)portBSwap16((u16)smp[k]);
                }
            }
        }
    }
}

static void portBnkfPatchInst(ALInstrument *inst, uintptr_t base, uintptr_t table)
{
    s32 i;

    if (inst->flags) {
        return;
    }
    inst->flags = 1;

    inst->bendRange = (s16)portBSwap16((u16)inst->bendRange);
    inst->soundCount = (s16)portBSwap16((u16)inst->soundCount);

    for (i = 0; i < inst->soundCount; i++) {
        inst->soundArray[i] = (ALSound *)(base + portBSwap32((u32)inst->soundArray[i]));
        portBnkfPatchSound(inst->soundArray[i], base, table);
    }
}

static void portBnkfPatchBank(ALBank *bank, uintptr_t base, uintptr_t table)
{
    s32 i;

    if (bank->flags) {
        return;
    }
    bank->flags = 1;

    bank->instCount = (s16)portBSwap16((u16)bank->instCount);
    bank->sampleRate = (s32)portBSwap32((u32)bank->sampleRate);

    if (bank->percussion != NULL) {
        bank->percussion = (ALInstrument *)(base + portBSwap32((u32)bank->percussion));
        portBnkfPatchInst(bank->percussion, base, table);
    }

    for (i = 0; i < bank->instCount; i++) {
        bank->instArray[i] = (ALInstrument *)(base + portBSwap32((u32)bank->instArray[i]));
        if (bank->instArray[i] != (ALInstrument *)base) {
            portBnkfPatchInst(bank->instArray[i], base, table);
        }
    }
}

#endif

#if UINTPTR_MAX > 0xFFFFFFFFu
/*
 * 64-bit: the .ctl image has 4-byte pointer slots, so the host structs no
 * longer fit in place. Build a host-layout copy of the whole bank tree in one
 * pinned portAllocHigh block (ADPCM books and loop states travel in Acmd
 * words, so they must stay inside the DL window) and point f->bankArray at
 * it. Two passes with the same walk: measure into a scratch struct, then
 * build. Shared records (envelopes, books, loops, anything) are memoised by
 * image offset; offset 0 is NULL, as in the in-place path.
 */
extern void portConLogf(const char *fmt, ...);

static const u8 *s_bnkImg;       /* big-endian .ctl image */
static uintptr_t s_bnkTable;     /* .tbl base */
static u8 *s_bnkOut;             /* NULL while measuring */
static u32 s_bnkUsed;
static u32 s_bnkMemoOff[BNKF_VISIT_MAX];
static void *s_bnkMemoPtr[BNKF_VISIT_MAX];
static s32 s_bnkMemoCount;
static u8 s_bnkScratch[65536] __attribute__((aligned(16)));

static u16 bnkBe16(u32 off) { return (u16)portBe16(s_bnkImg + off); }
static u32 bnkBe32(u32 off) { return portBe32(s_bnkImg + off); }

static void *bnkAlloc(u32 size)
{
    void *p;

    size = (size + 15u) & ~15u; /* books want 8, keep everything at 16 */
    if (s_bnkOut == NULL) {
        p = s_bnkScratch;
        if (size > sizeof(s_bnkScratch)) {
            portConLogf("ge: alBnkfNew: a %u-byte bank record exceeds the scratch - cannot convert\n", size);
            exit(1);
        }
    } else {
        p = s_bnkOut + s_bnkUsed;
    }
    s_bnkUsed += size;
    memset(p, 0, size);
    return p;
}

/* the host copy already made for this image offset, or NULL */
static void *bnkMemoGet(u32 off)
{
    s32 i;

    for (i = 0; i < s_bnkMemoCount; i++) {
        if (s_bnkMemoOff[i] == off) {
            return s_bnkMemoPtr[i];
        }
    }
    return NULL;
}

static void bnkMemoPut(u32 off, void *p)
{
    if (s_bnkMemoCount < BNKF_VISIT_MAX) {
        s_bnkMemoOff[s_bnkMemoCount] = off;
        s_bnkMemoPtr[s_bnkMemoCount] = p;
        s_bnkMemoCount++;
    } else {
        portConLogf("ge: alBnkfNew: more than %d bank records - cannot convert\n", BNKF_VISIT_MAX);
        exit(1);
    }
}

static ALEnvelope *bnkEnvelope(u32 off)
{
    ALEnvelope *e;

    if (off == 0) return NULL;
    if ((e = bnkMemoGet(off)) != NULL) return e;
    e = bnkAlloc(sizeof(*e));
    bnkMemoPut(off, e);
    e->attackTime = (s32)bnkBe32(off);
    e->decayTime = (s32)bnkBe32(off + 4);
    e->releaseTime = (s32)bnkBe32(off + 8);
    e->attackVolume = s_bnkImg[off + 12];
    e->decayVolume = s_bnkImg[off + 13];
    return e;
}

static ALKeyMap *bnkKeyMap(u32 off)
{
    ALKeyMap *k;

    if (off == 0) return NULL;
    if ((k = bnkMemoGet(off)) != NULL) return k;
    k = bnkAlloc(sizeof(*k));
    bnkMemoPut(off, k);
    memcpy(k, s_bnkImg + off, 6); /* all bytes */
    return k;
}

static ALADPCMBook *bnkBook(u32 off)
{
    ALADPCMBook *b;
    s32 order, npred, n;

    if (off == 0) return NULL;
    if ((b = bnkMemoGet(off)) != NULL) return b;
    order = (s32)bnkBe32(off);
    npred = (s32)bnkBe32(off + 4);
    b = bnkAlloc(8 + (u32)(order * npred * 8) * 2);
    bnkMemoPut(off, b);
    b->order = order;
    b->npredictors = npred;
    for (n = 0; n < order * npred * 8; n++) {
        b->book[n] = (s16)bnkBe16(off + 8 + (u32)n * 2);
    }
    return b;
}

static ALADPCMloop *bnkAdpcmLoop(u32 off)
{
    ALADPCMloop *l;
    s32 n;

    if (off == 0) return NULL;
    if ((l = bnkMemoGet(off)) != NULL) return l;
    l = bnkAlloc(sizeof(*l));
    bnkMemoPut(off, l);
    l->start = bnkBe32(off);
    l->end = bnkBe32(off + 4);
    l->count = bnkBe32(off + 8);
    for (n = 0; n < 16; n++) {
        ((s16 *)l->state)[n] = (s16)bnkBe16(off + 12 + (u32)n * 2);
    }
    return l;
}

static ALRawLoop *bnkRawLoop(u32 off)
{
    ALRawLoop *l;

    if (off == 0) return NULL;
    if ((l = bnkMemoGet(off)) != NULL) return l;
    l = bnkAlloc(sizeof(*l));
    bnkMemoPut(off, l);
    l->start = bnkBe32(off);
    l->end = bnkBe32(off + 4);
    l->count = bnkBe32(off + 8);
    return l;
}

static ALWaveTable *bnkWaveTable(u32 off)
{
    ALWaveTable *w;

    if (off == 0) return NULL;
    if ((w = bnkMemoGet(off)) != NULL) return w;
    w = bnkAlloc(sizeof(*w));
    bnkMemoPut(off, w);
    w->base = (u8 *)(s_bnkTable + bnkBe32(off));
    w->len = (s32)bnkBe32(off + 4);
    w->type = s_bnkImg[off + 8];
    w->flags = 1;
    if (w->type == AL_ADPCM_WAVE) {
        w->waveInfo.adpcmWave.loop = bnkAdpcmLoop(bnkBe32(off + 12));
        w->waveInfo.adpcmWave.book = bnkBook(bnkBe32(off + 16));
    } else if (w->type == AL_RAW16_WAVE) {
        w->waveInfo.rawWave.loop = bnkRawLoop(bnkBe32(off + 12));
        /* RAW16 samples are big-endian s16 in the .tbl but the mixer plays
         * native s16: swap once, on the build pass only */
        if (s_bnkOut != NULL && portBnkfVisit(w->base)) {
            s16 *smp = (s16 *)w->base;
            s32 ns = w->len >> 1;
            s32 k;

            for (k = 0; k < ns; k++) {
                smp[k] = (s16)portBSwap16((u16)smp[k]);
            }
        }
    }
    return w;
}

static ALSound *bnkSound(u32 off)
{
    ALSound *s;

    if (off == 0) return NULL;
    if ((s = bnkMemoGet(off)) != NULL) return s;
    s = bnkAlloc(sizeof(*s));
    bnkMemoPut(off, s);
    s->envelope = bnkEnvelope(bnkBe32(off));
    s->keyMap = bnkKeyMap(bnkBe32(off + 4));
    s->wavetable = bnkWaveTable(bnkBe32(off + 8));
    s->samplePan = s_bnkImg[off + 12];
    s->sampleVolume = s_bnkImg[off + 13];
    s->flags = 1;
    return s;
}

static ALInstrument *bnkInstrument(u32 off)
{
    ALInstrument *inst;
    s32 count, i;

    if (off == 0) return NULL;
    if ((inst = bnkMemoGet(off)) != NULL) return inst;
    count = (s16)bnkBe16(off + 14);
    inst = bnkAlloc((u32)offsetof(ALInstrument, soundArray) + (u32)(count > 0 ? count : 1) * sizeof(ALSound *));
    bnkMemoPut(off, inst);
    memcpy(inst, s_bnkImg + off, 12); /* the twelve byte fields */
    inst->flags = 1;
    inst->bendRange = (s16)bnkBe16(off + 12);
    inst->soundCount = (s16)count;
    for (i = 0; i < count; i++) {
        inst->soundArray[i] = bnkSound(bnkBe32(off + 16 + (u32)i * 4));
    }
    return inst;
}

static ALBank *bnkBank(u32 off)
{
    ALBank *bank;
    s32 count, i;

    if (off == 0) return NULL;
    if ((bank = bnkMemoGet(off)) != NULL) return bank;
    count = (s16)bnkBe16(off);
    bank = bnkAlloc((u32)offsetof(ALBank, instArray) + (u32)(count > 0 ? count : 1) * sizeof(ALInstrument *));
    bnkMemoPut(off, bank);
    bank->instCount = (s16)count;
    bank->flags = 1;
    bank->pad = s_bnkImg[off + 3];
    bank->sampleRate = (s32)bnkBe32(off + 4);
    bank->percussion = bnkInstrument(bnkBe32(off + 8));
    for (i = 0; i < count; i++) {
        bank->instArray[i] = bnkInstrument(bnkBe32(off + 12 + (u32)i * 4));
    }
    return bank;
}

static void portBnkfRebuild(ALBankFile *f, u8 *table)
{
    s32 count = (s16)bnkBe16(2);
    s32 pass, i;
    ALBank *banks[16];

    if (count < 1 || count > 16) {
        portConLogf("ge: alBnkfNew: bankCount %d - not a .ctl image\n", count);
        exit(1);
    }
    s_bnkTable = (uintptr_t)table;
    s_bnkOut = NULL; /* pass 0 measures into the scratch */
    for (pass = 0; pass < 2; pass++) {
        s_bnkMemoCount = 0;
        s_bnkUsed = 0;
        for (i = 0; i < count; i++) {
            banks[i] = bnkBank(bnkBe32(4 + (u32)i * 4));
        }
        if (pass == 0) {
            s_bnkOut = portAllocHigh(s_bnkUsed);
            if (s_bnkOut == NULL) {
                portConLogf("ge: alBnkfNew: no %u bytes for the host bank copy\n", s_bnkUsed);
                exit(1);
            }
        }
    }
    portConLogf("ge: alBnkfNew: %d bank(s) rebuilt in %u bytes at %p (64-bit host layout)\n", count, s_bnkUsed, (void *)s_bnkOut);
    /* the image is fully consumed: the root takes the host layout (bankArray
     * at +8, 8-byte entries; the file is longer than 8 + 8 * bankCount) */
    f->revision = AL_BANK_VERSION;
    f->bankCount = (s16)count;
    for (i = 0; i < count; i++) {
        f->bankArray[i] = banks[i];
    }
    s_bnkOut = NULL;
    s_bnkImg = NULL;
}
#endif

void alBnkfNew(ALBankFile *f, u8 *table)
{
    uintptr_t base = (uintptr_t)f;
    s32 i;

    s_bnkfVisitedCount = 0;

    f->revision = (s16)portBSwap16((u16)f->revision);
    if (f->revision != AL_BANK_VERSION) {
        /* not a BE ctl image (or already patched) - leave it alone */
        return;
    }
#if UINTPTR_MAX > 0xFFFFFFFFu
    f->revision = (s16)portBSwap16((u16)f->revision); /* back to the image's bytes */
    s_bnkImg = (const u8 *)f;
    portBnkfRebuild(f, table);
    (void)base;
    (void)i;
#else
    f->bankCount = (s16)portBSwap16((u16)f->bankCount);

    for (i = 0; i < f->bankCount; i++) {
        f->bankArray[i] = (ALBank *)(base + portBSwap32((u32)f->bankArray[i]));
        if (f->bankArray[i] != (ALBank *)base) {
            portBnkfPatchBank(f->bankArray[i], base, (uintptr_t)table);
        }
    }
#endif

    { /* bring-up (GE_DUMP_BOND): prove the parse - bank/inst/sound shape */
        ALBank *bank = f->bankArray[0];
        float v[7];

        v[0] = (float)f->bankCount;
        v[1] = (float)bank->instCount;
        v[2] = (float)bank->sampleRate;
        v[3] = (float)bank->instArray[0]->soundCount;
        v[4] = (float)bank->instArray[0]->soundArray[0]->wavetable->type;
        v[5] = (float)bank->instArray[0]->soundArray[0]->wavetable->len;
        v[6] = (float)(uintptr_t)bank->instArray[0]->soundArray[0]->wavetable->base;
        ge_dbg_vec("bnkf banks/insts/rate/sounds/wt0type/len/base", v, 7);
    }
}
