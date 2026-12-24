/**
 * PC-port audio backend — AUDIO PHASE 1b/1c.
 *
 * The real AL synthesizer (src/libultra/audio + Rare's libultrare/audio)
 * runs CPU-side and emits an Acmd list for the RSP audio microcode
 * (aspMain). On PC nothing executes that list, so this file provides:
 *
 *   1. portAcmdRun(): an interpreter for the aspMain command set, using
 *      the encodings straight from include/PR/abi.h (the same header the
 *      library emits through, same compiler — no byte-order concerns).
 *      DMEM is a 4KB scratch array; RAM addresses in commands are used as
 *      RAW HOST POINTERS (the library only ever emits aSegment(0,0), and
 *      the port's osVirtualToPhysical is the identity).
 *
 *   2. The 'ge-audio' thread: the N64 audio thread, back (amMain is
 *      never scheduled by pcsched). It renders one frame per frame period
 *      on the wall clock, device or not, inserting or skipping a frame only
 *      when the SDL queue leaves its band of one device period plus [audio]
 *      slack frames, and keeps running through main-thread hitches:
 *      alAudioFrame() -> portAcmdRun() -> SDL_PutAudioStreamData().
 *      The AL lock (portAudioIntMask, behind libultra_shim.c osSetIntMask)
 *      is the SDK's own osSetIntMask discipline, restored, and is the only
 *      lock around the synth (docs/port/sdl3-x64-migration.md section 5).
 *
 *   3. portAudioInit(): SDL audio device setup, run from the thread once
 *      amCreateAudioManager has run alInit/alSynNew. A failed open, or a
 *      device closed after it stalled, is retried every 2 s or more while
 *      the mixer runs on the wall clock.
 *
 * Honest limits (bring-up quality, refine later):
 *   - A_RESAMPLE is linear interpolation (RSP uses a windowed table);
 *     slight high-frequency rolloff difference, inaudible for bring-up.
 *   - A_POLEF is a pass-through copy: the reverb wet path plays untinted
 *     (section filters off). Reverb timing/feedback still applies.
 *   - RAW16 wavetables would need a byteswap at A_LOADBUFF that is not
 *     detectable at that layer; both GE banks are 100% ADPCM (verified),
 *     so this never triggers. The bnkf dump would show type != 0.
 *
 * State blobs (ADPCM/resampler/envmixer state RAM the driver hands us via
 * command words) are only ever read/written by THIS interpreter, so their
 * internal layout is self-consistent native — except ADPCM loop state
 * (ALADPCMloop.state from the .ctl), which alBnkfNew already byteswapped
 * to native s16s. RSP state sizes (32/40/80 bytes) are respected.
 */

#include <SDL3/SDL.h>
#include <stdlib.h> /* atexit */

/* the repo's freestanding string.h has no memset/memmove (as in video.c) */
extern void *memset(void *, int, size_t);
extern void *memmove(void *, const void *, size_t);

#include <ultra64.h>
#include "port_video.h"
#include "port_host.h"
#include "port_audio.h"
#include <PR/libaudio.h>
#include <PR/abi.h>

/* ---- config ------------------------------------------------------------ */

#define PORT_AUDIO_RATE      22050  /* both GE banks; alSynConfig outputRate */
#define PORT_AUDIO_DEV_SAMPLES 256       /* default device period, 11.6 ms ([audio] period) */
#define PORT_AUDIO_QUEUE_MAX (16 * 1024) /* the least the queue may hold before frames are dropped */
#define PORT_MAX_FRAME_SAMPLES 1024
#define PORT_AUDIO_RETRY_MS  2000   /* open again this long after a failure */
#define PORT_AUDIO_RETRY_MAX_MS 30000
#ifdef REFRESH_PAL
#define PORT_AUDIO_FIELD_HZ 50
#else
#define PORT_AUDIO_FIELD_HZ 60
#endif

extern void portConLogf(const char *fmt, ...); /* port_console.c */

/* audi.c globals we drive directly (the amMain thread never runs) */
extern u32 g_FrameSize;

/* The stream SDL_OpenAudioDeviceStream bound to the default playback device.
 * Its source format is the synth's (22050 Hz S16 stereo), so every queue
 * figure below is in those bytes whatever rate the device runs at. */
static SDL_AudioStream *s_AudioStream;
static u32 s_DevBytes;       /* one device period in queue bytes */
static u32 s_DevBase;        /* the same before the speed correction (portAudioRateFix) */
static u32 s_QueueCap = PORT_AUDIO_QUEUE_MAX; /* frames are dropped above this: at least the floor plus room (ge-audio) */
static u32 s_AudioRetryTick; /* SDL_GetTicks() of the next open attempt */
static u32 s_AudioFails;     /* failed opens in a row */
static s32 s_AudioSubsys;    /* SDL_InitSubSystem(SDL_INIT_AUDIO) holds a reference */
static s32 s_AudioLogOpen;   /* this open attempt logs its details */
static SDL_AtomicInt s_InDeviceOpen; /* ge-audio is inside a device open or close: it renders nothing */

/* Frames added to [audio] slack while the queue keeps running dry, the
 * adaptive floor the old pump's s_Target gave. Kept for the session: easing
 * it back after a quiet minute gave a sink that needs more than slack=1 one
 * dropout a minute, each time the floor fell below what it pulls. */
#define PORT_AUDIO_BOOST_MAX 3
static s32 s_SlackBoost;
static u32 s_SlackBoostTick;

/* Output health, summarised in the log every ~10 s when any is nonzero. */
static u32 s_StatSkipped;  /* frames portAcmdValidate refused (played as silence) */
static u32 s_StatDry;      /* frames that found the SDL queue already empty (underruns) */
static u32 s_StatOverCap;  /* rendered frames dropped at s_QueueCap */
static u32 s_StatMaxGapMs; /* longest wait between two rendered frames */

/* Device drain rate (portAudioRateLog), per measuring window. */
static u32 s_RateFrames;   /* frames handed to the stream */
static u32 s_RateInserted; /* of those, inserted between scheduled frames (queue under the floor) */
static u32 s_RateHeld;     /* scheduled frames not rendered (queue two frames over the floor) */
static u32 s_RatePutBytes; /* bytes handed to the stream */
static s32 s_RatePrimed;   /* 0 = start a new window (cleared at each device open) */

/* Speed correction (portAudioRateFix). */
static s32 s_FixHz;        /* device rate asked for because its own one ran at the wrong speed; 0 = none */
static float s_FixRatio = 1.0f; /* the stream's frequency ratio: under 1 for a device that plays too fast */
static s32 s_FixPrimed;    /* 0 = start measuring from here */
static s32 s_FixTries;     /* ratio changes since the device opened */
static Uint64 s_FixPut;    /* bytes handed to the stream, never reset */
static u32 s_FixDry;       /* frames that found the queue empty, never reset */

/* ---- aspMain interpreter ------------------------------------------------ */

#define DMEM_SIZE 0x1000

static u8 s_Dmem[DMEM_SIZE + 64]; /* +64: slop for 8-byte-rounded loads */

/* A_SETBUFF state */
static u16 s_BufIn;
static u16 s_BufOut;
static u16 s_BufCount;
static u16 s_BufFlags;
/* A_SETBUFF(A_AUX) state for the envmixer: dmemin=MAIN_R, dmemout=AUX_L,
 * count=AUX_R (all DMEM addresses) */
static u16 s_MixMainR;
static u16 s_MixAuxL;
static u16 s_MixAuxR;

/* A_SETVOL pending params. GE's env_wip.c emits five aSetVolumes per
 * voice segment: L/R current vols (A_VOL), L/R target+rate (A_RATE,
 * rate = ratm.ratel signed 16.16 PER 8 SAMPLES from _getRate's LINEAR
 * (tgt-vol)/count*8), and dry/wet (A_AUX). Engine semantics ported from
 * the Perfect Dark port's sm64-lineage mixer (port/src/mixer.c). */
static s16 s_VolL, s_VolR;
static s16 s_TgtL, s_TgtR;
static s32 s_RateL, s_RateR;
static s16 s_Dry, s_Wet;

/* 4-tap windowed resample table (RSP aspMain; via sm64-port/PD mixer) */
static const s16 s_ResampleTable[64][4] = {
    {0x0c39, 0x66ad, 0x0d46, (s16)0xffdf}, {0x0b39, 0x6696, 0x0e5f, (s16)0xffd8},
    {0x0a44, 0x6669, 0x0f83, (s16)0xffd0}, {0x095a, 0x6626, 0x10b4, (s16)0xffc8},
    {0x087d, 0x65cd, 0x11f0, (s16)0xffbf}, {0x07ab, 0x655e, 0x1338, (s16)0xffb6},
    {0x06e4, 0x64d9, 0x148c, (s16)0xffac}, {0x0628, 0x643f, 0x15eb, (s16)0xffa1},
    {0x0577, 0x638f, 0x1756, (s16)0xff96}, {0x04d1, 0x62cb, 0x18cb, (s16)0xff8a},
    {0x0435, 0x61f3, 0x1a4c, (s16)0xff7e}, {0x03a4, 0x6106, 0x1bd7, (s16)0xff71},
    {0x031c, 0x6007, 0x1d6c, (s16)0xff64}, {0x029f, 0x5ef5, 0x1f0b, (s16)0xff56},
    {0x022a, 0x5dd0, 0x20b3, (s16)0xff48}, {0x01be, 0x5c9a, 0x2264, (s16)0xff3a},
    {0x015b, 0x5b53, 0x241e, (s16)0xff2c}, {0x0101, 0x59fc, 0x25e0, (s16)0xff1e},
    {0x00ae, 0x5896, 0x27a9, (s16)0xff10}, {0x0063, 0x5720, 0x297a, (s16)0xff02},
    {0x001f, 0x559d, 0x2b50, (s16)0xfef4}, {(s16)0xffe2, 0x540d, 0x2d2c, (s16)0xfee8},
    {(s16)0xffac, 0x5270, 0x2f0d, (s16)0xfedb}, {(s16)0xff7c, 0x50c7, 0x30f3, (s16)0xfed0},
    {(s16)0xff53, 0x4f14, 0x32dc, (s16)0xfec6}, {(s16)0xff2e, 0x4d57, 0x34c8, (s16)0xfebd},
    {(s16)0xff0f, 0x4b91, 0x36b6, (s16)0xfeb6}, {(s16)0xfef5, 0x49c2, 0x38a5, (s16)0xfeb0},
    {(s16)0xfedf, 0x47ed, 0x3a95, (s16)0xfeac}, {(s16)0xfece, 0x4611, 0x3c85, (s16)0xfeab},
    {(s16)0xfec0, 0x4430, 0x3e74, (s16)0xfeac}, {(s16)0xfeb6, 0x424a, 0x4060, (s16)0xfeaf},
    {(s16)0xfeaf, 0x4060, 0x424a, (s16)0xfeb6}, {(s16)0xfeac, 0x3e74, 0x4430, (s16)0xfec0},
    {(s16)0xfeab, 0x3c85, 0x4611, (s16)0xfece}, {(s16)0xfeac, 0x3a95, 0x47ed, (s16)0xfedf},
    {(s16)0xfeb0, 0x38a5, 0x49c2, (s16)0xfef5}, {(s16)0xfeb6, 0x36b6, 0x4b91, (s16)0xff0f},
    {(s16)0xfebd, 0x34c8, 0x4d57, (s16)0xff2e}, {(s16)0xfec6, 0x32dc, 0x4f14, (s16)0xff53},
    {(s16)0xfed0, 0x30f3, 0x50c7, (s16)0xff7c}, {(s16)0xfedb, 0x2f0d, 0x5270, (s16)0xffac},
    {(s16)0xfee8, 0x2d2c, 0x540d, (s16)0xffe2}, {(s16)0xfef4, 0x2b50, 0x559d, 0x001f},
    {(s16)0xff02, 0x297a, 0x5720, 0x0063}, {(s16)0xff10, 0x27a9, 0x5896, 0x00ae},
    {(s16)0xff1e, 0x25e0, 0x59fc, 0x0101}, {(s16)0xff2c, 0x241e, 0x5b53, 0x015b},
    {(s16)0xff3a, 0x2264, 0x5c9a, 0x01be}, {(s16)0xff48, 0x20b3, 0x5dd0, 0x022a},
    {(s16)0xff56, 0x1f0b, 0x5ef5, 0x029f}, {(s16)0xff64, 0x1d6c, 0x6007, 0x031c},
    {(s16)0xff71, 0x1bd7, 0x6106, 0x03a4}, {(s16)0xff7e, 0x1a4c, 0x61f3, 0x0435},
    {(s16)0xff8a, 0x18cb, 0x62cb, 0x04d1}, {(s16)0xff96, 0x1756, 0x638f, 0x0577},
    {(s16)0xffa1, 0x15eb, 0x643f, 0x0628}, {(s16)0xffac, 0x148c, 0x64d9, 0x06e4},
    {(s16)0xffb6, 0x1338, 0x655e, 0x07ab}, {(s16)0xffbf, 0x11f0, 0x65cd, 0x087d},
    {(s16)0xffc8, 0x10b4, 0x6626, 0x095a}, {(s16)0xffd0, 0x0f83, 0x6669, 0x0a44},
    {(s16)0xffd8, 0x0e5f, 0x6696, 0x0b39}, {(s16)0xffdf, 0x0d46, 0x66ad, 0x0c39}
};

/* A_LOADADPCM book (s16 coefficients, already native from alBnkfNew) */
static s16 s_Book[128];
/* A_SETLOOP loop-state pointer (ALADPCMloop.state, native s16[16]) */
static s16 *s_LoopState;

static s16 *dmem16(u32 byteaddr)
{
    return (s16 *)&s_Dmem[byteaddr & (DMEM_SIZE - 1)];
}

static s16 clamp16(s32 v)
{
    if (v > 32767) {
        return 32767;
    }
    if (v < -32768) {
        return -32768;
    }
    return (s16)v;
}

/* envmixer state blob (fits the RSP's 80 bytes; PD-mixer layout) */
typedef struct {
    s32 t[2];
    s32 rate[2];
    s16 tgt[2];
    s16 voldry;
    s16 volwet;
} PortEnvState;

/**
 * EXACT aspMain ADPCM (semantics ported from the Perfect Dark port's
 * sm64-lineage mixer, scalar path). Two things my first cut got wrong,
 * both catastrophic:
 *  - the 16-sample state is written INTO THE OUTPUT REGION first (the
 *    decoded samples follow it) - load.c's lastsam/DMEMMove addressing
 *    is built around that convention, so omitting the prefix shifted
 *    every downstream read by 32 bytes;
 *  - the intra-group prediction uses the book row-1 cross terms on the
 *    UNCLAMPED residuals (matrix form), not a sequential clamped IIR.
 */
static void portAcmdAdpcm(u32 flags, void *stateAddr)
{
    const u8 *in = &s_Dmem[s_BufIn & (DMEM_SIZE - 1)];
    s16 *out = dmem16(s_BufOut);
    s32 nbytes = (s_BufCount + 31) & ~31;
    s16 *state = (s16 *)stateAddr;

    if (flags & A_INIT) {
        memset(out, 0, 16 * sizeof(s16));
    } else if (flags & A_LOOP) {
        memcpy(out, s_LoopState, 16 * sizeof(s16));
    } else {
        memcpy(out, state, 16 * sizeof(s16));
    }
    out += 16;

    while (nbytes > 0) {
        s32 shift = *in >> 4;
        s32 table_index = *in++ & 0xF;
        const s16 *tbl0 = &s_Book[table_index * 16];
        const s16 *tbl1 = &s_Book[table_index * 16 + 8];
        s32 i;

        for (i = 0; i < 2; i++) {
            s16 ins[8];
            s16 prev1 = out[-1];
            s16 prev2 = out[-2];
            s32 j, k;

            for (j = 0; j < 4; j++) {
                ins[j * 2] = (s16)((((*in >> 4) << 28) >> 28) << shift);
                ins[j * 2 + 1] = (s16)((((*in++ & 0xF) << 28) >> 28) << shift);
            }
            for (j = 0; j < 8; j++) {
                s32 acc = tbl0[j] * prev2 + tbl1[j] * prev1 + (ins[j] << 11);

                for (k = 0; k < j; k++) {
                    acc += tbl1[(j - k) - 1] * ins[k];
                }
                acc >>= 11;
                *out++ = clamp16(acc);
            }
        }
        nbytes -= 16 * (s32)sizeof(s16);
    }

    if (state != NULL) {
        memcpy(state, out - 16, 16 * sizeof(s16));
    }
}

/**
 * EXACT aspMain resampler (4-tap windowed table; semantics ported from
 * the PD port's sm64-lineage mixer, scalar path). State blob layout is
 * the RSP's own: state[0..3] = 4 carried input samples, state[4] =
 * pitch fraction, state[5] = rewind bytes, state[8..15] = 8 samples for
 * the rewind path. The 4-sample history is written BEFORE the input
 * pointer in DMEM, exactly like the microcode does.
 */
static void portAcmdResample(u32 flags, u32 pitch, void *stateAddr)
{
    s16 *state = (s16 *)stateAddr;
    s16 tmp[16];
    s16 *in_initial = dmem16(s_BufIn);
    s16 *in = in_initial;
    s16 *out = dmem16(s_BufOut);
    s32 nbytes = (s_BufCount + 15) & ~15;
    u32 pitch_accumulator;
    s32 i;

    if (flags & A_INIT) {
        memset(tmp, 0, 5 * sizeof(s16));
    } else {
        memcpy(tmp, state, 16 * sizeof(s16));
    }
    if (flags & 2) {
        memcpy(in - 8, tmp + 8, 8 * sizeof(s16));
        in -= tmp[5] / (s32)sizeof(s16);
    }
    in -= 4;
    pitch_accumulator = (u16)tmp[4];
    memcpy(in, tmp, 4 * sizeof(s16));

    do {
        for (i = 0; i < 8; i++) {
            const s16 *tbl = s_ResampleTable[pitch_accumulator * 64 >> 16];
            s32 sample = ((in[0] * tbl[0] + 0x4000) >> 15) +
                         ((in[1] * tbl[1] + 0x4000) >> 15) +
                         ((in[2] * tbl[2] + 0x4000) >> 15) +
                         ((in[3] * tbl[3] + 0x4000) >> 15);

            *out++ = clamp16(sample);
            pitch_accumulator += pitch << 1;
            in += pitch_accumulator >> 16;
            pitch_accumulator %= 0x10000;
        }
        nbytes -= 8 * (s32)sizeof(s16);
    } while (nbytes > 0);

    state[4] = (s16)pitch_accumulator;
    memcpy(state, in, 4 * sizeof(s16));
    i = (s32)((in - in_initial + 4) & 7);
    in -= i;
    if (i != 0) {
        i = -8 - i;
    }
    state[5] = (s16)i;
    memcpy(state + 8, in, 8 * sizeof(s16));
}

/**
 * EXACT envmixer (semantics ported from the PD port's sm64-lineage
 * mixer). GE's _getRate produces a LINEAR signed 16.16 volume delta per
 * 8 samples; the engine steps t += rate>>3 per sample and clamps on
 * target crossing. Gains are Q15 rounding multiplies; all four buses
 * accumulate with saturation.
 */
static void portAcmdEnvMixer(u32 flags, void *stateAddr)
{
    PortEnvState *st = (PortEnvState *)stateAddr;
    const s16 *in = dmem16(s_BufIn);
    s16 *dry[2];
    s16 *wet[2];
    s32 n = s_BufCount >> 1;
    s32 useAux = (flags & A_AUX) != 0;
    s32 t[2], rate[2], tgt[2];
    s16 voldry, volwet;
    s32 i, j;

    dry[0] = dmem16(s_BufOut);
    dry[1] = dmem16(s_MixMainR);
    wet[0] = dmem16(s_MixAuxL);
    wet[1] = dmem16(s_MixAuxR);

    if (flags & A_INIT) {
        t[0] = s_VolL << 16;
        t[1] = s_VolR << 16;
        rate[0] = s_RateL >> 3;
        rate[1] = s_RateR >> 3;
        tgt[0] = s_TgtL << 16;
        tgt[1] = s_TgtR << 16;
        voldry = s_Dry;
        volwet = s_Wet;
    } else {
        for (j = 0; j < 2; j++) {
            t[j] = st->t[j];
            rate[j] = st->rate[j];
            tgt[j] = st->tgt[j] << 16;
        }
        voldry = st->voldry;
        volwet = st->volwet;
    }

    for (i = 0; i < n; i++) {
        s16 vol[2];
        s16 gain;
        s32 samp = in[i];

        for (j = 0; j < 2; j++) {
            t[j] += rate[j];
            if ((rate[j] <= 0 && t[j] <= tgt[j]) || (rate[j] > 0 && t[j] >= tgt[j])) {
                t[j] = tgt[j];
                rate[j] = 0;
            }
            vol[j] = (s16)(t[j] >> 16);
        }

        for (j = 0; j < 2; j++) {
            gain = clamp16((vol[j] * voldry + 0x4000) >> 15);
            dry[j][i] = clamp16(dry[j][i] + ((samp * gain) >> 15));
            if (useAux) {
                gain = clamp16((vol[j] * volwet + 0x4000) >> 15);
                wet[j][i] = clamp16(wet[j][i] + ((samp * gain) >> 15));
            }
        }
    }

    for (j = 0; j < 2; j++) {
        st->t[j] = t[j];
        st->rate[j] = rate[j];
        st->tgt[j] = (s16)(tgt[j] >> 16);
    }
    st->voldry = voldry;
    st->volwet = volwet;
}

/* bring-up (GE_DUMP_BOND): pre-validate every RAM address in the list;
 * returns 0 and photographs the neighbourhood on the first insane one.
 * Legit RAM lives >= 0x01000000 (exe image 0x10......, memp 0x2F......). */
static s32 portAcmdValidate(Acmd *list, s32 count)
{
    s32 c;

    for (c = 0; c < count; c++) {
        u32 w0 = list[c].words.w0;
        u32 w1 = list[c].words.w1;
        u32 op = w0 >> 24;
        s32 bad = 0;

        switch (op) {
        case A_ADPCM:
        case A_RESAMPLE:
        case A_ENVMIXER:
        case A_LOADBUFF:
        case A_SAVEBUFF:
        case A_LOADADPCM:
        case A_SETLOOP:
        case A_POLEF:
            bad = (w1 < 0x01000000) || (w1 & 1);
            break;
        default:
            break;
        }

        if (bad) {
            static s32 shot;

            if (!shot) {
                f32 v[16];
                s32 k;
                s32 lo = (c >= 7) ? c - 7 : 0;

                shot = 1;
                v[0] = (f32)op;
                v[1] = (f32)c;
                for (k = 0; k < 7; k++) {
                    v[2 + k * 2] = (f32)list[lo + k].words.w0;
                    v[3 + k * 2] = (f32)list[lo + k].words.w1;
                }
                ge_dbg_vec("acmd INSANE op/idx/window7", v, 16);
                portConLogf("ge: audio: WARNING - audio frame skipped (silent): command %d op 0x%02X has address 0x%08X\n",
                            c, op, w1);
            }
            s_StatSkipped++;
            return 0;
        }
    }
    return 1;
}

void portAcmdRun(Acmd *list, s32 count)
{
    s32 c;

    if (!portAcmdValidate(list, count)) {
        return; /* skip the whole frame - diagnosis over crash */
    }

    for (c = 0; c < count; c++) {
        u32 w0 = list[c].words.w0;
        u32 w1 = list[c].words.w1;
        u32 op = w0 >> 24;

        switch (op) {
        case A_SPNOOP:
        case A_SEGMENT: /* only ever aSegment(0,0); addresses are host ptrs */
            break;

        case A_CLEARBUFF: {
            u32 d = w0 & 0xFFFFFF;
            u32 n = w1;

            if (n > 0 && d < DMEM_SIZE) {
                if (d + n > DMEM_SIZE) {
                    n = DMEM_SIZE - d;
                }
                memset(&s_Dmem[d], 0, n);
            }
            break;
        }

        case A_SETBUFF:
            if (((w0 >> 16) & 0xFF) & A_AUX) {
                s_MixMainR = w0 & 0xFFFF;
                s_MixAuxL = w1 >> 16;
                s_MixAuxR = w1 & 0xFFFF;
            } else {
                s_BufFlags = (w0 >> 16) & 0xFF;
                s_BufIn = w0 & 0xFFFF;
                s_BufOut = w1 >> 16;
                s_BufCount = w1 & 0xFFFF;
            }
            break;

        case A_SETVOL: {
            u32 f = (w0 >> 16) & 0xFFFF;
            s16 vol = (s16)(w0 & 0xFFFF);
            s16 t = (s16)(w1 >> 16);
            s16 r = (s16)(w1 & 0xFFFF);

            if (f & A_AUX) {
                s_Dry = vol;
                s_Wet = r;
            } else if (f & A_VOL) {
                if (f & A_LEFT) {
                    s_VolL = vol;
                } else {
                    s_VolR = vol;
                }
            } else { /* A_RATE: target + LINEAR signed 16.16 delta / 8 samples */
                if (f & A_LEFT) {
                    s_TgtL = vol;
                    s_RateL = (s32)(((u32)(u16)t << 16) | (u16)r);
                } else {
                    s_TgtR = vol;
                    s_RateR = (s32)(((u32)(u16)t << 16) | (u16)r);
                }
            }
            break;
        }

        case A_LOADBUFF:
        case A_SAVEBUFF:
            if (w1 < 0x01000000) {
                /* bring-up (GE_DUMP_BOND): garbage RAM address emitted -
                 * photograph the command window once, then skip */
                static s32 warned2;

                if (!warned2) {
                    f32 v[14];
                    s32 k;
                    s32 lo = (c >= 6) ? c - 6 : 0;

                    warned2 = 1;
                    v[0] = (f32)op;
                    v[1] = (f32)c;
                    for (k = 0; k < 6; k++) {
                        v[2 + k * 2] = (f32)list[lo + k].words.w0;
                        v[3 + k * 2] = (f32)list[lo + k].words.w1;
                    }
                    ge_dbg_vec("acmd BAD LDSV op/idx/window", v, 14);
                }
                break;
            }
            if (op == A_LOADBUFF) {
                u32 n = (s_BufCount + 7) & ~7u;

                if (n > DMEM_SIZE) {
                    n = DMEM_SIZE;
                }
                memcpy(&s_Dmem[s_BufIn & (DMEM_SIZE - 1)], (void *)w1, n);
            } else {
                memcpy((void *)w1, &s_Dmem[s_BufOut & (DMEM_SIZE - 1)], s_BufCount);
            }
            break;

        case A_DMEMMOVE: {
            u32 din = w0 & 0xFFFFFF;
            u32 dout = w1 >> 16;
            u32 n = w1 & 0xFFFF;

            memmove(&s_Dmem[dout & (DMEM_SIZE - 1)], &s_Dmem[din & (DMEM_SIZE - 1)], n);
            break;
        }

        case A_LOADADPCM: {
            u32 n = w0 & 0xFFFFFF;

            if (n > sizeof(s_Book)) {
                n = sizeof(s_Book);
            }
            memcpy(s_Book, (void *)w1, n);
            break;
        }

        case A_SETLOOP:
            s_LoopState = (s16 *)w1;
            break;

        case A_ADPCM:
            /* legit state blobs live in the music heap (static .bss,
             * >= exe base 0x10000000) or memp arenas (0x2F......) - a
             * low "pointer" is emitted garbage */
            if (w1 < 0x01000000 || (w1 & 1)) {
                /* bring-up (GE_DUMP_BOND): a garbage state pointer got
                 * emitted - dump the command neighbourhood once and skip
                 * the decode instead of crashing */
                static s32 warned;

                if (!warned) {
                    f32 v[13];
                    s32 k;
                    s32 lo = (c >= 6) ? c - 6 : 0;

                    warned = 1;
                    v[0] = (f32)c;
                    for (k = 0; k < 6; k++) {
                        v[1 + k * 2] = (f32)list[lo + k].words.w0;
                        v[2 + k * 2] = (f32)list[lo + k].words.w1;
                    }
                    ge_dbg_vec("acmd BAD ADPCM idx/window-6w0w1", v, 13);
                }
                break;
            }
            portAcmdAdpcm((w0 >> 16) & 0xFF, (void *)w1);
            break;

        case A_RESAMPLE:
            portAcmdResample((w0 >> 16) & 0xFF, w0 & 0xFFFF, (void *)w1);
            break;

        case A_ENVMIXER:
            portAcmdEnvMixer((w0 >> 16) & 0xFF, (void *)w1);
            break;

        case A_MIXER: {
            s32 gain = (s16)(w0 & 0xFFFF);
            const s16 *min = dmem16(w1 >> 16);
            s16 *mout = dmem16(w1 & 0xFFFF);
            s32 n = ((s_BufCount + 15) & ~15) >> 1;
            s32 i;

            /* PD-mixer exact: gain -0x8000 runs a saturating subtract
             * pass FIRST, then the rounding Q15 multiply-accumulate */
            if (gain == -0x8000) {
                for (i = 0; i < n; i++) {
                    mout[i] = clamp16(mout[i] - min[i]);
                }
            }
            for (i = 0; i < n; i++) {
                mout[i] = clamp16(((mout[i] * 0x7fff + min[i] * gain) + 0x4000) >> 15);
            }
            break;
        }

        case A_INTERLEAVE: {
            const s16 *l = dmem16(w1 >> 16);
            const s16 *r = dmem16(w1 & 0xFFFF);
            s16 *o = dmem16(s_BufOut);
            s32 n = s_BufCount >> 1; /* per-channel sample count */
            s32 i;

            for (i = n - 1; i >= 0; i--) { /* backwards: out may alias in */
                s16 sl = l[i];
                s16 sr = r[i];

                o[i * 2] = sl;
                o[i * 2 + 1] = sr;
            }
            break;
        }

        case A_POLEF: {
            /* One-pole lowpass used in place by the reverb (reverb.c
             * _filterBuffer): y[n] = (fgain*x[n] + fc*y[n-1]) >> 14, with fc
             * read from the book area loaded by A_LOADADPCM. y[-1] carries
             * across subframes (A_INIT zeroes it); without this filter the
             * reverb sounds far too wet. */
            u32 fl = (w0 >> 16) & 0xFF;
            s32 fgain = (s16)(w0 & 0xFFFF);
            s16 *st = (s16 *)w1;
            s16 *buf = dmem16(s_BufIn);
            s32 n = s_BufCount >> 1;
            s32 fc = s_Book[8];
            s32 prev = (fl & A_INIT) ? 0 : st[0];
            s32 i;

            for (i = 0; i < n; i++) {
                prev = clamp16((fgain * buf[i] + fc * prev) >> 14);
                buf[i] = (s16)prev;
            }
            st[0] = (s16)prev;
            break;
        }

        default:
            break;
        }
    }
}

/* ---- [audio] settings (midas.ini) --------------------------------------- */

/* The ge-audio thread's own copies, taken from the s_CfgSet atomics at each
 * device open (portAudioInit), so a console `set` from the main thread never
 * changes a value the thread is in the middle of using. */
static s32 s_FrameDebt; /* portAudioFrameSamples: samples owed, in 1/(PORT_AUDIO_FIELD_HZ * div) units */
static s32 s_CfgHalfFrame;                    /* frame: 0 = field (one N64 retrace), 1 = half */
static s32 s_CfgPeriod = PORT_AUDIO_DEV_SAMPLES; /* period: device sample frames */
static s32 s_CfgSlack = 1;                    /* slack: frames kept queued ahead of the device */
static s32 s_CfgRate;                         /* rate: device Hz, 0 = its native rate (the stream resamples) */

enum { CFG_FRAME, CFG_PERIOD, CFG_SLACK, CFG_RATE, CFG_COUNT };
static SDL_AtomicInt s_CfgSet[CFG_COUNT] = { { 0 }, { PORT_AUDIO_DEV_SAMPLES }, { 1 }, { 0 } };

/** [audio] keys from video.c's midas.ini parser; 1 = the key was ours. */
s32 portAudioSetOption(const char *key, const char *value)
{
    if (SDL_strcasecmp(key, "frame") == 0) {
        SDL_SetAtomicInt(&s_CfgSet[CFG_FRAME], SDL_strcasecmp(value, "half") == 0 || SDL_strcmp(value, "2") == 0);
        return 1;
    }
    if (SDL_strcasecmp(key, "period") == 0) {
        s32 v = SDL_atoi(value);

        SDL_SetAtomicInt(&s_CfgSet[CFG_PERIOD], v < 32 ? 32 : v > 4096 ? 4096 : v);
        return 1;
    }
    if (SDL_strcasecmp(key, "slack") == 0) {
        s32 v = SDL_atoi(value);

        SDL_SetAtomicInt(&s_CfgSet[CFG_SLACK], v < 1 ? 1 : v > 8 ? 8 : v);
        return 1;
    }
    if (SDL_strcasecmp(key, "rate") == 0) {
        s32 v = SDL_atoi(value);

        SDL_SetAtomicInt(&s_CfgSet[CFG_RATE], v <= 0 ? 0 : v < 8000 ? 8000 : v > 192000 ? 192000 : v);
        return 1;
    }
    return 0;
}

/* ge-audio only: adopt the settings for this device open. A frame size
 * change resets the sample debt, which is kept in the old frame's units. */
static void portAudioCfgApply(void)
{
    s32 half = SDL_GetAtomicInt(&s_CfgSet[CFG_FRAME]) != 0;
    s32 rate = SDL_GetAtomicInt(&s_CfgSet[CFG_RATE]);

    if (half != s_CfgHalfFrame) {
        s_CfgHalfFrame = half;
        s_FrameDebt = 0;
    }
    s_CfgRate = rate;
    s_CfgPeriod = SDL_GetAtomicInt(&s_CfgSet[CFG_PERIOD]);
    s_CfgSlack = SDL_GetAtomicInt(&s_CfgSet[CFG_SLACK]);
}

/* ---- the AL lock -------------------------------------------------------- */

/* One process-wide mutex guards everything alAudioFrame touches: the SDK's
 * event queues and player lists (its own osSetIntMask sites), snd.c's sound
 * state list, and alAudioFrame itself on the audio thread. */
static SDL_Mutex *s_AlMutex;

/* Nesting depth per thread. The SDK nests osSetIntMask (sndDeactivateAllSfxByFlag
 * holds it across alEvtqPostEvent, the sound player's handler posts from inside
 * alAudioFrame), and a nested call's "previous mask" is OS_IM_NONE, which looks
 * like a fresh mask request on the way back out. So the mask value is treated as
 * a cookie: OS_IM_NONE enters, anything else leaves, and this depth decides when
 * the mutex is really taken and released. SDL mutexes are recursive anyway, so a
 * miscount on one thread cannot deadlock it, only unbalance it. */
static __thread s32 s_AlDepth;

/** libultra_shim.c osSetIntMask: OS_IM_NONE takes the AL lock, anything else releases it. */
OSIntMask portAudioIntMask(OSIntMask mask)
{
    if (mask == OS_IM_NONE) {
        if (s_AlDepth++ == 0 && s_AlMutex != NULL) {
            SDL_LockMutex(s_AlMutex);
        }
        return OS_IM_ALL;
    }
    if (s_AlDepth > 0 && --s_AlDepth == 0 && s_AlMutex != NULL) {
        SDL_UnlockMutex(s_AlMutex);
    }
    return OS_IM_ALL; /* never OS_IM_NONE: a plain mask set (sched.c's OS_IM_VI) must not lock on restore */
}

/* ---- SDL device --------------------------------------------------------- */

#if defined(__linux__) && defined(__i386__)
static s32 portAudioFileExists(const char *path)
{
    SDL_IOStream *rw = SDL_IOFromFile(path, "rb");

    if (rw == NULL) {
        return 0;
    }
    SDL_CloseIO(rw);
    return 1;
}

/**
 * A 32-bit libpipewire on a 64-bit distro can look for its plugins in the 64-bit
 * directory and fail to start (murkantor/Project-Midas#19). When the variables are
 * unset and a 32-bit plugin directory exists, point PipeWire at it.
 */
static void portAudioPipeWire32Dirs(void)
{
    static const char *const prefixes[] = { "/usr/lib32", "/lib32", "/usr/lib/i386-linux-gnu" };
    char path[256];
    u32 i;

    if (SDL_getenv("SPA_PLUGIN_DIR") != NULL) {
        return;
    }
    for (i = 0; i < sizeof(prefixes) / sizeof(prefixes[0]); i++) {
        SDL_snprintf(path, sizeof(path), "%s/spa-0.2/support/libspa-support.so", prefixes[i]);
        if (!portAudioFileExists(path)) {
            continue;
        }
        SDL_snprintf(path, sizeof(path), "%s/spa-0.2", prefixes[i]);
        SDL_setenv_unsafe("SPA_PLUGIN_DIR", path, 0);
        portConLogf("ge: audio: SPA_PLUGIN_DIR unset - using the 32-bit PipeWire plugins in %s\n", path);

        SDL_snprintf(path, sizeof(path), "%s/pipewire-0.3/libpipewire-module-protocol-native.so", prefixes[i]);
        if (SDL_getenv("PIPEWIRE_MODULE_DIR") == NULL && portAudioFileExists(path)) {
            SDL_snprintf(path, sizeof(path), "%s/pipewire-0.3", prefixes[i]);
            SDL_setenv_unsafe("PIPEWIRE_MODULE_DIR", path, 0);
            portConLogf("ge: audio: PIPEWIRE_MODULE_DIR unset - using %s\n", path);
        }
        return;
    }
}
#endif

/* Bytes queued in the stream (its source format), 0 when it has no stream. */
static u32 portAudioQueued(void)
{
    int n = s_AudioStream != NULL ? SDL_GetAudioStreamQueued(s_AudioStream) : 0;

    return n > 0 ? (u32) n : 0;
}

/* Open the default playback device with a stream whose source is the synth's format. */
static SDL_AudioStream *portAudioOpenStream(const SDL_AudioSpec *devWant)
{
    const SDL_AudioSpec src = { SDL_AUDIO_S16, 2, PORT_AUDIO_RATE };
    SDL_AudioStream *stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, devWant, NULL, NULL);

    /* a NULL devWant opens the device at its native format, which the stream
     * then adopted as its source: put the source back to the synth's */
    if (stream != NULL && !SDL_SetAudioStreamFormat(stream, &src, NULL)) {
        portConLogf("ge: audio: the stream refused %d Hz S16 stereo input: %s\n", PORT_AUDIO_RATE, SDL_GetError());
        SDL_DestroyAudioStream(stream);
        stream = NULL;
    }
    return stream;
}

/**
 * Open the default output device. SDL only tries one driver per init, and a
 * driver that initialises can still fail to open (a 32-bit PipeWire without its
 * plugins), so every other real driver is tried before giving up. A fallback
 * driver is chosen through SDL_HINT_AUDIO_DRIVER at override priority (an
 * SDL_AUDIO_DRIVER in the environment rules the first try only).
 */
static SDL_AudioStream *portAudioOpenAnyDriver(const SDL_AudioSpec *devWant)
{
    SDL_AudioStream *stream = NULL;
    const char *first = NULL;
    s32 i;

    if (SDL_InitSubSystem(SDL_INIT_AUDIO)) {
        s_AudioSubsys = 1;
        first = SDL_GetCurrentAudioDriver();
        stream = portAudioOpenStream(devWant);
        if (stream != NULL) {
            return stream;
        }
        if (s_AudioLogOpen) {
            portConLogf("ge: audio: driver '%s' could not open a device: %s\n", first ? first : "?", SDL_GetError());
        }
        s_AudioSubsys = 0;
        SDL_QuitSubSystem(SDL_INIT_AUDIO); /* the next init picks a new driver */
    } else if (s_AudioLogOpen) {
        portConLogf("ge: audio: SDL audio init failed: %s\n", SDL_GetError());
    }

    for (i = 0; i < SDL_GetNumAudioDrivers() && stream == NULL; i++) {
        const char *name = SDL_GetAudioDriver(i);

        /* disk writes a file and dummy plays nothing: neither is a fallback */
        if (name == NULL || (first != NULL && SDL_strcmp(name, first) == 0) ||
            SDL_strcmp(name, "disk") == 0 || SDL_strcmp(name, "dummy") == 0) {
            continue;
        }
        SDL_SetHintWithPriority(SDL_HINT_AUDIO_DRIVER, name, SDL_HINT_OVERRIDE);
        if (!SDL_InitSubSystem(SDL_INIT_AUDIO)) {
            if (s_AudioLogOpen) {
                portConLogf("ge: audio: driver '%s' unavailable: %s\n", name, SDL_GetError());
            }
            continue;
        }
        s_AudioSubsys = 1;
        stream = portAudioOpenStream(devWant);
        if (stream == NULL) {
            if (s_AudioLogOpen) {
                portConLogf("ge: audio: driver '%s' could not open a device: %s\n", name, SDL_GetError());
            }
            s_AudioSubsys = 0;
            SDL_QuitSubSystem(SDL_INIT_AUDIO);
        }
    }
    SDL_ResetHint(SDL_HINT_AUDIO_DRIVER); /* the driver is chosen; a later retry starts from the environment again */
    return stream;
}

/* Log the first of a run of failures, then every 30th. */
static s32 portAudioLogDue(u32 n)
{
    return n <= 1 || n % 30 == 0;
}

/**
 * Close the device and shut the audio driver down, so the next open starts from
 * a clean driver (a restarted sound server needs a new connection).
 */
static void portAudioClose(void)
{
    if (s_AudioStream != NULL) {
        SDL_DestroyAudioStream(s_AudioStream); /* also closes the device it opened */
        s_AudioStream = NULL;
    }
    if (s_AudioSubsys) {
        s_AudioSubsys = 0;
        SDL_QuitSubSystem(SDL_INIT_AUDIO); /* nothing else holds the audio reference, so the driver really quits */
    }
}

/* Returns 1 when a device is open; on failure the pump retries later. */
static s32 portAudioInit(void)
{
    SDL_AudioSpec want;
    SDL_AudioSpec have;
    SDL_AudioDeviceID *devs;
    const char *drv;
    char period[16];
    u32 start = (u32) SDL_GetTicks();
    u32 wait;
    int frames = 0;
    s32 n, i;

    memset(&want, 0, sizeof(want));
    memset(&have, 0, sizeof(have));
    /* The synth stays at 22050 Hz and the stream resamples; a [audio] rate asks
     * the device for that rate, 0 opens it at its native one (NULL spec). */
    want.freq = s_CfgRate != 0 ? s_CfgRate : s_FixHz;
    want.format = SDL_AUDIO_S16;
    want.channels = 2;
    /* the device period is a hint read at open ([audio] period); an
     * SDL_AUDIO_DEVICE_SAMPLE_FRAMES in the environment still wins */
    SDL_snprintf(period, sizeof(period), "%d", s_CfgPeriod);
    SDL_SetHint(SDL_HINT_AUDIO_DEVICE_SAMPLE_FRAMES, period);

    s_AudioLogOpen = s_AudioFails != 0 ? portAudioLogDue(s_AudioFails + 1) : 1;
    s_AudioStream = portAudioOpenAnyDriver(want.freq != 0 ? &want : NULL);
    if (s_AudioStream == NULL) {
        portAudioClose();
        /* A driver teardown can stall (ALSA's takes ~100 ms), so a slow attempt
         * is spaced out to cost at most 1% of the thread's time. */
        wait = ((u32) SDL_GetTicks() - start) * 100;
        if (wait < PORT_AUDIO_RETRY_MS) {
            wait = PORT_AUDIO_RETRY_MS;
        }
        if (wait > PORT_AUDIO_RETRY_MAX_MS) {
            wait = PORT_AUDIO_RETRY_MAX_MS;
        }
        s_AudioRetryTick = (u32) SDL_GetTicks() + wait;
        s_AudioFails++;
        if (s_AudioLogOpen) {
            portConLogf("ge: audio: WARNING - no audio device could be opened (attempt %u, %u ms), the game is silent;"
                        " retrying every %u ms\n", s_AudioFails, (u32) SDL_GetTicks() - start, wait);
        }
        return 0;
    }
    /* The device pulls one period per cycle, so the queue must hold that much on
     * top of the slack or every pull pads silence ([audio] frame=half). The
     * period comes back in device frames at the device rate: scale it to the
     * stream's source rate, which is what the queue counts. */
    if (!SDL_GetAudioDeviceFormat(SDL_GetAudioStreamDevice(s_AudioStream), &have, &frames) || have.freq <= 0) {
        memset(&have, 0, sizeof(have));
        frames = 0;
    }
    s_DevBytes = frames > 0 ? (u32)((Uint64) frames * PORT_AUDIO_RATE / (u32) have.freq) * 4 : (u32) s_CfgPeriod * 4;
    s_DevBase = s_DevBytes;
    s_RatePrimed = 0; /* a new device: measure its drain rate from the start */
    s_FixPrimed = 0;
    s_FixTries = 0;
    s_FixRatio = 1.0f; /* a new stream has ratio 1 */
    if (!SDL_ResumeAudioStreamDevice(s_AudioStream)) {
        portConLogf("ge: audio: the device would not start: %s\n", SDL_GetError());
        portAudioClose();
        s_AudioRetryTick = (u32) SDL_GetTicks() + PORT_AUDIO_RETRY_MS;
        s_AudioFails++;
        return 0;
    }
    if (s_AudioFails != 0) {
        portConLogf("ge: audio: a device opened after %u failed attempts\n", s_AudioFails);
        s_AudioFails = 0;
        s_AudioLogOpen = 1; /* name the driver that recovered */
    }
    if (!s_AudioLogOpen) {
        return 1;
    }

    /* always-on: a silent-game report needs the backend that was chosen */
    drv = SDL_GetCurrentAudioDriver();
    portConLogf("ge: audio: opened the default device on driver '%s': %d Hz, %d ch, format 0x%04X, %d-sample buffer"
                " (asked %d Hz, 2 ch, 0x%04X, %d; 0 Hz = the device's own) | stream in at %d Hz S16 stereo"
                " | [audio] frame=%s period=%d slack=%d rate=%d\n",
                drv ? drv : "?", have.freq, (s32)have.channels, (u32)have.format, frames,
                want.freq, (u32)SDL_AUDIO_S16, s_CfgPeriod, PORT_AUDIO_RATE,
                s_CfgHalfFrame ? "half" : "field", s_CfgPeriod, s_CfgSlack, s_CfgRate);
    n = 0;
    devs = SDL_GetAudioPlaybackDevices(&n);
    for (i = 0; devs != NULL && i < n && i < 8; i++) {
        const char *dname = SDL_GetAudioDeviceName(devs[i]);

        portConLogf("ge: audio: output device %d of %d: '%s'\n", i + 1, n, dname ? dname : "?");
    }
    SDL_free(devs);
    return 1;
}

/* Queue level the last frame left, and when the device last consumed any. */
static u32 s_QueuedAfterFrame;
static u32 s_DrainTick;
static s32 s_DrainPrimed;
static s32 s_Stalled;

#define PORT_AUDIO_STALL_MS    2000
/* "Dry" is below this, not 0: a resampling stream keeps up to 7 frames of
 * right padding queued until more data arrives (SDL_audioresample.c). */
#define PORT_AUDIO_DRY_BYTES   (16 * 4)

/**
 * True once the open device has consumed nothing for PORT_AUDIO_STALL_MS. Its
 * queue then never drops below the slack mark, so without this the synthesizer
 * would stop and the sound player's event queue would fill. The device is not
 * reopened here: SDL3 moves the stream to the new default device by itself when
 * the old one goes away, so this is only a watchdog.
 */
static s32 portAudioStalled(void)
{
    u32 q = portAudioQueued();
    u32 now = (u32) SDL_GetTicks();

    if (s_Stalled) {
        /* latched for the session: the clear below empties the queue, which
         * would read as "draining" on the next pass and flap every 2 s */
        return 1;
    }
    if (!s_DrainPrimed || q < s_QueuedAfterFrame || q < PORT_AUDIO_DRY_BYTES) {
        s_DrainPrimed = 1;
        s_DrainTick = now;
    } else if (now - s_DrainTick > PORT_AUDIO_STALL_MS) {
        s_Stalled = 1;
        portConLogf("ge: audio: WARNING - the device has played nothing for %d ms (%u bytes queued);"
                    " running the mixer without it for the rest of the session\n", PORT_AUDIO_STALL_MS, q);
        SDL_ClearAudioStream(s_AudioStream); /* or a sink that resumes plays stale audio first */
    }
    return s_Stalled;
}

/* ---- stats -------------------------------------------------------------- */

/* GE_AUDIOSTATS: the lowest queue level seen in the last second (in ms of
 * device time) and the underrun total, published for the title bar. */
static u32 s_StatWindowMin = 0xffffffff;
static u32 s_StatWindowTick;
static SDL_AtomicInt s_StatMinQueuedMs;
static SDL_AtomicInt s_StatUnderruns;

static u32 portAudioQueuedMs(u32 bytes)
{
    return bytes * 1000 / (PORT_AUDIO_RATE * 4);
}

static void portAudioStatQueued(u32 q)
{
    u32 now = SDL_GetTicks();

    if (q < s_StatWindowMin) {
        s_StatWindowMin = q;
    }
    if (now - s_StatWindowTick >= 1000) {
        SDL_SetAtomicInt(&s_StatMinQueuedMs, (s32) portAudioQueuedMs(s_StatWindowMin == 0xffffffff ? 0 : s_StatWindowMin));
        s_StatWindowMin = 0xffffffff;
        s_StatWindowTick = now;
    }
}

/** gfx_sdl3.cpp GE_AUDIOSTATS: min queued ms over the last second, underruns so far. */
void portAudioStatsGet(s32 *minQueuedMs, s32 *underruns)
{
    if (minQueuedMs != NULL) {
        *minQueuedMs = SDL_GetAtomicInt(&s_StatMinQueuedMs);
    }
    if (underruns != NULL) {
        *underruns = SDL_GetAtomicInt(&s_StatUnderruns);
    }
}

/**
 * Count frames that arrive to an empty queue (the device ran out and played
 * silence) and log the counters every ~10 s, so a crackle report says whether
 * the output starved or the thread was held off.
 */
static void portAudioHealth(s32 byClock)
{
    static u32 lastFrame;
    static u32 lastLog;
    static s32 primed;
    u32 now = SDL_GetTicks();

    if (!primed) {
        primed = 1;
        lastFrame = now;
        lastLog = now;
        return;
    }
    if (now - lastFrame > s_StatMaxGapMs) {
        s_StatMaxGapMs = now - lastFrame;
    }
    /* a device that was just opened starts empty, which is not a dry queue */
    if (!byClock && s_QueuedAfterFrame != 0 && portAudioQueued() < PORT_AUDIO_DRY_BYTES) {
        s_StatDry++;
        s_FixDry++;
        SDL_AddAtomicInt(&s_StatUnderruns, 1);
        if (s_SlackBoost < PORT_AUDIO_BOOST_MAX && now - s_SlackBoostTick >= 2000) {
            s_SlackBoost++;
            s_SlackBoostTick = now;
            portConLogf("ge: audio: the queue ran dry, keeping %d more frame(s) queued (slack %d+%d)\n",
                        s_SlackBoost, s_CfgSlack, s_SlackBoost);
        }
    }
    lastFrame = now;
    if (now - lastLog >= 10000) {
        if (s_StatDry != 0 || s_StatOverCap != 0 || s_StatSkipped != 0) {
            portConLogf("ge: audio: last %u s: queue ran dry %u times, %u frames over the cap dropped,"
                        " %u frames skipped as invalid | longest gap between frames %u ms | slack %d+%d frame(s)\n",
                        (now - lastLog) / 1000, s_StatDry, s_StatOverCap, s_StatSkipped, s_StatMaxGapMs, s_CfgSlack,
                        s_SlackBoost);
        }
        lastLog = now;
        s_StatDry = 0;
        s_StatOverCap = 0;
        s_StatSkipped = 0;
        s_StatMaxGapMs = 0;
    }
}

/**
 * Measure how fast the device drains the stream: the bytes put minus the change
 * in the queue, over the window, against the 22050 Hz it should take. A device
 * that drains faster makes the thread insert frames to hold the floor, so the
 * synth (music tempo and pitch) follows it with no underrun to show for it: a
 * "the audio plays too fast" report with a clean log. Logged once 3 s after a
 * device opens, then every 10 s while the rate is more than 2% off, and each
 * time the device's format is no longer the one last logged.
 */
static void portAudioRateLog(u32 q)
{
    static Uint64 t0;
    static u32 q0;
    static s32 reports;
    static SDL_AudioSpec spec0;
    static int frames0;
    const Uint64 pf = SDL_GetPerformanceFrequency();
    const Uint64 now = SDL_GetPerformanceCounter();
    SDL_AudioSpec spec;
    int frames = 0;
    Sint64 drained;
    Uint64 us;
    s32 hz, permille, changed;

    memset(&spec, 0, sizeof(spec));
    if (!s_RatePrimed) {
        s_RatePrimed = 1;
        reports = 0;
        memset(&spec0, 0, sizeof(spec0));
        frames0 = 0;
        SDL_GetAudioDeviceFormat(SDL_GetAudioStreamDevice(s_AudioStream), &spec0, &frames0);
    } else {
        if (now - t0 < (Uint64)(reports == 0 ? 3 : 10) * pf) {
            return;
        }
        us = (now - t0) * 1000000ull / pf;
        drained = (Sint64) s_RatePutBytes - ((Sint64) q - (Sint64) q0);
        hz = (s32)(drained * 1000000ll / 4 / (Sint64) us);
        permille = (s32)((Sint64) hz * 1000 / PORT_AUDIO_RATE);
        changed = SDL_GetAudioDeviceFormat(SDL_GetAudioStreamDevice(s_AudioStream), &spec, &frames) &&
                  (spec.freq != spec0.freq || spec.channels != spec0.channels || spec.format != spec0.format ||
                   frames != frames0);
        if (reports == 0 || permille < 980 || permille > 1020 || changed) {
            portConLogf("ge: audio: last %u.%u s: the device drained %d Hz of the %d Hz stream (x%d.%03d)%s"
                        " | %u frames in, %u of them inserted, %u held back | %u bytes queued\n",
                        (u32)(us / 1000000), (u32)(us / 100000 % 10), hz, PORT_AUDIO_RATE, permille / 1000,
                        permille % 1000, permille < 980 || permille > 1020 ? " - WRONG RATE, the sound plays at that speed" : "",
                        s_RateFrames, s_RateInserted, s_RateHeld, q);
        }
        if (changed) {
            portConLogf("ge: audio: the device changed format since it was opened: %d Hz, %d ch, format 0x%04X,"
                        " %d-sample buffer (was %d Hz, %d ch, 0x%04X, %d)\n",
                        spec.freq, (s32) spec.channels, (u32) spec.format, frames,
                        spec0.freq, (s32) spec0.channels, (u32) spec0.format, frames0);
            spec0 = spec;
            frames0 = frames;
        }
        reports++;
    }
    t0 = now;
    q0 = q;
    s_RateFrames = 0;
    s_RateInserted = 0;
    s_RateHeld = 0;
    s_RatePutBytes = 0;
}

/* 1 = the driver is one whose device can run at another speed than it says when opened at its own rate */
static s32 portAudioReopenHelps(void)
{
    const char *drv = SDL_GetCurrentAudioDriver();
    const char *e = SDL_getenv("GE_AUDIOREOPEN"); /* harness: take this step on any driver */

    return (drv != NULL && SDL_strcmp(drv, "wasapi") == 0) || (e != NULL && e[0] == '1');
}

/**
 * Some devices (virtual ones: mixers, surround drivers) take samples at another
 * speed than the rate they report. The synth follows the device, so the game's
 * sound then plays too fast or too slow. The speed is known: the stream must
 * drain at 22050 Hz. Two measurements in a row more than 3% off, and alike:
 *   1. on WASAPI, open the device again asking for a rate that is not its own.
 *      Windows then resamples, and SDL leaves the low-latency path (what a
 *      player did by hand with [audio] rate=). Skipped when rate= is set.
 *   2. still off, or another driver: play the stream at the inverse speed
 *      (SDL_SetAudioStreamFrequencyRatio). Measured again after each change,
 *      so it also goes back when a good device takes over.
 * A window is at least 50 device periods, so one period more or less in it is
 * under 3%. Returns 1 when the device was opened again.
 */
static s32 portAudioRateFix(u32 q)
{
    static Uint64 t0, put0;
    static u32 q0, dry0;
    static float last; /* the previous window's speed when it was off, else 0 */
    const Uint64 pf = SDL_GetPerformanceFrequency();
    const Uint64 now = SDL_GetPerformanceCounter();
    Uint64 win = pf * s_DevBase * 50 / (PORT_AUDIO_RATE * 4);
    SDL_AudioSpec have;
    float x;
    s32 off;

    if (win < pf) {
        win = pf;
    }
    if (win > 5 * pf) {
        win = 5 * pf;
    }
    if (s_FixPrimed == 0) {
        s_FixPrimed = 1; /* first let the device fill its own buffer */
        t0 = now;
        last = 0.0f;
        return 0;
    }
    if (now - t0 < (s_FixPrimed == 1 ? pf / 2 : win)) {
        return 0;
    }
    x = (float) ((double) ((Sint64) (s_FixPut - put0) - ((Sint64) q - (Sint64) q0)) * (double) pf
                 / (double) (now - t0) / (PORT_AUDIO_RATE * 4.0));
    /* an empty queue explains a slow drain, and a device that has stopped is portAudioStalled's */
    off = s_FixPrimed == 2 && now - t0 < 2 * win && (x > 1.03f || (x > 0.4f && x < 0.97f && s_FixDry == dry0));
    s_FixPrimed = 2;
    t0 = now;
    put0 = s_FixPut;
    q0 = q;
    dry0 = s_FixDry;
    if (!off || last == 0.0f || SDL_fabsf(x - last) > 0.05f * last) {
        last = off ? x : 0.0f;
        return 0;
    }
    x = (x + last) * 0.5f;
    s_FixPrimed = 0;
    if (s_CfgRate == 0 && s_FixHz == 0 && portAudioReopenHelps()) {
        memset(&have, 0, sizeof(have));
        SDL_GetAudioDeviceFormat(SDL_GetAudioStreamDevice(s_AudioStream), &have, NULL);
        s_FixHz = have.freq == 48000 ? 44100 : 48000;
        portConLogf("ge: audio: the device plays at %.3fx speed at its own rate (%d Hz) - opening it again at %d Hz\n",
                    (double) x, have.freq, s_FixHz);
        SDL_SetAtomicInt(&s_InDeviceOpen, 1);
        portAudioClose();
        s_AudioFails = 0;
        portAudioInit();
        SDL_SetAtomicInt(&s_InDeviceOpen, 0);
        return 1;
    }
    if (s_FixTries >= 8) {
        if (s_FixTries++ == 8) {
            portConLogf("ge: audio: the device's speed keeps changing (now %.3fx) - no more corrections\n", (double) x);
        }
        return 0;
    }
    s_FixTries++;
    s_RatePrimed = 0; /* the log's drain rate starts over too */
    s_FixRatio /= x;
    if (SDL_fabsf(s_FixRatio - 1.0f) < 0.015f) {
        s_FixRatio = 1.0f;
    }
    s_FixRatio = SDL_clamp(s_FixRatio, 0.05f, 10.0f);
    if (SDL_SetAudioStreamFrequencyRatio(s_AudioStream, s_FixRatio)) {
        s_DevBytes = (u32) ((float) s_DevBase * s_FixRatio) & ~3u;
    }
    portConLogf("ge: audio: the device plays at %.3fx speed - corrected, the sound now goes out at %.3fx\n",
                (double) x, (double) s_FixRatio);
    return 0;
}

/* ---- the audio thread --------------------------------------------------- */

static SDL_Thread *s_Thread;
static s32 s_AtExitSet; /* portAudioThreadStop is registered with atexit */
static SDL_AtomicInt s_Quit;
static SDL_AtomicInt s_Waiters; /* portAudioWaitFrames callers blocked right now */

/* Frames rendered so far, for portAudioWaitFrames. This pair is a leaf: it is
 * never held while calling into the synth, so the AL lock stays the only lock
 * around it. */
static SDL_Mutex *s_FrameMtx;
static SDL_Condition *s_FrameCond;
static u32 s_FramesDone;
static s32 s_ThreadStuck;  /* a wait timed out and s_FramesDone has not moved since */
static u32 s_StuckFrames;  /* s_FramesDone at that timeout */

/* Serialises the fallback alAudioFrame in portAudioWaitFrames with the thread's
 * whole frame: portAcmdRun reads per-voice ADPCM loop state outside the AL
 * lock that a new wavetable started by that fallback would overwrite. Always
 * taken before the AL lock. */
static SDL_Mutex *s_RenderMtx;

/* Performance counter of the game's latest field tick (pcsched.c), 0 = none
 * yet; the thread phase-locks its frame grid to it (portAudioPhaseLock). */
static SDL_SpinLock s_FieldLock;
static Uint64 s_FieldTick;

/** pcsched.c, each time currentFrameCounter advances: the field tick the frames lock to. */
void portAudioFieldTick(void)
{
    Uint64 now = SDL_GetPerformanceCounter();

    SDL_LockSpinlock(&s_FieldLock);
    s_FieldTick = now;
    SDL_UnlockSpinlock(&s_FieldLock);
}

#define PORT_AUDIO_PHASE_US 1500 /* a frame starts this long after a field tick: the tick's posts are in it */
#define PORT_AUDIO_SLEW_US  300  /* the grid moves at most this much per frame */

/**
 * Keep the frame boundary a fixed PORT_AUDIO_PHASE_US after the game's field
 * tick, the lockstep the pump had (#51): a sound posted in tick K is always in
 * the frame rendered just after tick K, whatever the pacer's jitter. The grid
 * slews, never jumps, except on *snap (the first lock after a resync), and
 * runs free while no tick has come for two fields (a hitch, GE_STALLTEST).
 */
static Uint64 portAudioPhaseLock(Uint64 due, Uint64 now, Uint64 period, Uint64 pf, s32 *snap)
{
    const Sint64 half = (Sint64) period / 2;
    Sint64 err;
    Uint64 tick;

    SDL_LockSpinlock(&s_FieldLock);
    tick = s_FieldTick;
    SDL_UnlockSpinlock(&s_FieldLock);
    if (tick == 0 || (now > tick && now - tick > 2 * pf / PORT_AUDIO_FIELD_HZ)) {
        return due; /* no tick for two fields: free-running */
    }
    /* offset of the nearest tick + phase + k * period from due, in [-half, half) */
    err = (Sint64)(tick + PORT_AUDIO_PHASE_US * pf / 1000000 - due) % (Sint64) period;
    if (err < -half) {
        err += (Sint64) period;
    } else if (err >= half) {
        err -= (Sint64) period;
    }
    if (*snap) {
        *snap = 0;
    } else {
        const Sint64 slew = (Sint64)(PORT_AUDIO_SLEW_US * pf / 1000000);

        err = err > slew ? slew : err < -slew ? -slew : err;
    }
    return (Uint64)((Sint64) due + err);
}

/* pcsched.c: microseconds inside alAudioFrame + portAcmdRun, for the title bar */
extern unsigned long long g_PortAudioUs;

/**
 * Size of the next audio frame: multiples of 16 samples averaging exactly one
 * field of output (367.5 at 60 Hz), so the paced frames keep step with the game.
 */
static u32 portAudioFrameSamples(void)
{
    static s32 s_Debt; /* samples owed, in 1/PORT_AUDIO_FIELD_HZ units */
    s32 size;

    s_Debt += PORT_AUDIO_RATE;
    size = ((s_Debt / PORT_AUDIO_FIELD_HZ) + 8) & ~15;
    s_Debt -= size * PORT_AUDIO_FIELD_HZ;

    return (u32) size;
}

/* Render one frame: alAudioFrame under the AL lock, then the interpreter. */
static void portAudioRenderFrame(Acmd *cmdList, s16 *frameBuf, u32 samples, s32 byClock)
{
    s32 cmdLen = 0;
    Uint64 t0 = SDL_GetPerformanceCounter();

    SDL_LockMutex(s_RenderMtx);
    portAudioIntMask(OS_IM_NONE);
    alAudioFrame(cmdList, &cmdLen, frameBuf, (s32) samples);
    portAudioIntMask(OS_IM_ALL);

    if (cmdLen <= 0) {
        memset(frameBuf, 0, samples * 4); /* no clients / nothing to render */
    } else {
        u32 skipped = s_StatSkipped;

        portAcmdRun(cmdList, cmdLen);
        if (s_StatSkipped != skipped) {
            /* nothing was written: play silence, not the previous frame again */
            memset(frameBuf, 0, samples * 4);
        }
    }
    SDL_UnlockMutex(s_RenderMtx);
    g_PortAudioUs += (SDL_GetPerformanceCounter() - t0) * 1000000ull / SDL_GetPerformanceFrequency();

    { /* always-on: digital proof of synthesis - report the first frame
       * that contains a nonzero sample */
        static s32 heard;
        static u32 frames;

        frames++;
        if (!heard && cmdLen > 0) {
            u32 i;

            for (i = 0; i < samples * 2; i++) {
                if (frameBuf[i] != 0) {
                    heard = 1;
                    portConLogf("ge: audio: first nonzero sample %d after %u mixer frames (%d cmds)\n",
                                (s32)frameBuf[i], frames, cmdLen);
                    break;
                }
            }
        }
    }


    { /* [display] mute_unfocused: silence at the output, so the game's
       * own volumes and the saved ones are never touched */
        extern s32 portInputWindowFocused(void);
        static s32 s_WasMuted;
        const s32 mute = portVideoMuteUnfocused() && !portInputWindowFocused();

        if (mute) {
            memset(frameBuf, 0, samples * 4);
        }
        if (mute != s_WasMuted) {
            s_WasMuted = mute;
            portConLogf("ge: audio: %s\n", mute ? "muted (window lost focus)" : "unmuted");
        }
    }

    if (byClock) {
        /* no device: the frame is dropped, the synth state still advanced */
    } else if (portAudioQueued() >= s_QueueCap) {
        s_StatOverCap++;
    } else if (!SDL_PutAudioStreamData(s_AudioStream, frameBuf, (int)(samples * 4))) {
        s_StatOverCap++; /* the stream took nothing (out of memory): counts as a dropped frame */
    } else {
        s_RateFrames++;
        s_RatePutBytes += samples * 4;
        s_FixPut += samples * 4;
    }
    s_QueuedAfterFrame = portAudioQueued();

    SDL_LockMutex(s_FrameMtx);
    s_FramesDone++;
    SDL_BroadcastCondition(s_FrameCond);
    SDL_UnlockMutex(s_FrameMtx);
}

/**
 * The N64 audio thread, back: one frame per frame period on the wall clock,
 * device or not, phase-locked to the game's field tick, so render instants
 * stay evenly spaced and a sound posted per tick starts one frame apart, not
 * on the device's pull bursts (murkantor/Project-Midas#51). The queue level
 * only corrects drift: a frame is inserted while the device holds less than
 * one period plus [audio] slack frames (polled: the stream is fed ahead of
 * the device's pulls), and skipped once it holds two frames more than that. Main-thread
 * hitches of any length no longer starve the output.
 */
static int SDLCALL portAudioThread(void *arg)
{
    /* audi.c's RSP budget is MAX_ACMD_SIZE = 3000 Acmds per frame; a
     * music-dense frame really emits >1024 (the undersized first cut
     * overflowed into frameBuf - the stable float-bits-as-pointer
     * crashes). Margin on top of the N64 budget, x4 for the GE_SNDSCALE
     * pools (music.c: up to 4x the voices -> up to 4x the per-frame Acmds). */
    static Acmd cmdList[3072 * 4];
    static s16 frameBuf[PORT_MAX_FRAME_SAMPLES * 2];
    Uint64 clockDue = 0; /* performance counter of the next scheduled frame */
    const Uint64 pf = SDL_GetPerformanceFrequency();
    s32 inserted = 0;    /* frames inserted since the last scheduled one */
    s32 snap = 1;        /* the next phase lock jumps the grid instead of slewing it */

    (void) arg;
    if (!SDL_SetCurrentThreadPriority(SDL_THREAD_PRIORITY_TIME_CRITICAL)) {
        portConLogf("ge: audio: thread priority stays normal: %s\n", SDL_GetError());
    }

    while (!SDL_GetAtomicInt(&s_Quit)) {
        u32 samples;
        s32 byClock;
        Uint64 now;

        if (alGlobals == NULL || alGlobals->drvr.head == NULL) {
            SDL_Delay(5); /* synthesizer not up yet (or no clients registered) */
            continue;
        }
        /* A failed or closed device is retried every PORT_AUDIO_RETRY_MS or more,
         * so a sink that appears later (a headset, a restarted sound server) is used. */
        if (s_AudioStream == NULL && (s32)((u32) SDL_GetTicks() - s_AudioRetryTick) >= 0) {
            /* an open can block for seconds: a track-stop wait renders for itself meanwhile */
            SDL_SetAtomicInt(&s_InDeviceOpen, 1);
            portAudioInit();
            SDL_SetAtomicInt(&s_InDeviceOpen, 0);
        }
        /* No device, or one that stopped draining: the sound player and the
         * sequencers only advance inside alAudioFrame, so keep it running anyway. */
        byClock = s_AudioStream == NULL || portAudioStalled();

        now = SDL_GetPerformanceCounter();
        if (clockDue == 0 || now > clockDue + pf / 4) {
            clockDue = now; /* first frame, or a long stall: no burst of catch-up frames */
            snap = 1;
        }
        samples = portAudioFrameSamples();
        if (samples > PORT_MAX_FRAME_SAMPLES) {
            samples = PORT_MAX_FRAME_SAMPLES;
        }

        if (!byClock) {
            /* one nominal frame in queue bytes (the stream's 22050 Hz source) */
            const u32 nominal = s_CfgHalfFrame ? ((g_FrameSize / 2) & ~15u) : g_FrameSize;
            const u32 frameBytes = nominal * 4;
            const u32 low = s_DevBytes + (u32)(s_CfgSlack + s_SlackBoost) * frameBytes;
            const u32 q = portAudioQueued();

            /* the cap stays clear of the floor whatever period, slack and
             * rate ask for, else every inserted frame is dropped as over it */
            s_QueueCap = s_DevBytes + (u32)(s_CfgSlack + PORT_AUDIO_BOOST_MAX + 2) * frameBytes;
            if (s_QueueCap < PORT_AUDIO_QUEUE_MAX) {
                s_QueueCap = PORT_AUDIO_QUEUE_MAX;
            }

            portAudioStatQueued(q);
            portAudioRateLog(q);
            if (portAudioRateFix(q)) {
                continue;
            }
            if (now < clockDue) {
                /* Short of the floor between scheduled frames (the device drains
                 * a little faster than the clock, or a frame was just dropped):
                 * insert one now, bounded in case the queue never reads full. */
                if (q < low && inserted < 4) {
                    inserted++;
                    s_RateInserted++;
                    portAudioHealth(0);
                    portAudioRenderFrame(cmdList, frameBuf, samples, 0);
                    continue;
                }
            } else if (q >= low + 2 * frameBytes && SDL_GetAtomicInt(&s_Waiters) == 0) {
                /* two frames over the floor (the device drains slower): skip
                 * this one. Never while music.c waits on frames: it needs the
                 * sequencer to advance even into a queue that is not draining. */
                clockDue += (Uint64) samples * pf / PORT_AUDIO_RATE;
                inserted = 0;
                s_RateHeld++;
                continue;
            }
        }
        if (now + pf / 1000 < clockDue) {
            /* at least 1 ms away: never SDL_Delay(0), which on Windows is a
             * Sleep(0) that only yields to equal priority, a busy spin at
             * TIME_CRITICAL; under 1 ms the frame is rendered a little early.
             * In ns, not ms: a truncated ms wake lands up to 1 ms before the frame. */
            const Uint64 left = (clockDue - now) * SDL_NS_PER_SECOND / pf;

            SDL_DelayNS(left > 4 * SDL_NS_PER_MS ? 4 * SDL_NS_PER_MS : left);
            continue;
        }
        clockDue += (Uint64) samples * pf / PORT_AUDIO_RATE;
        clockDue = portAudioPhaseLock(clockDue, now, (Uint64) samples * pf / PORT_AUDIO_RATE, pf, &snap);
        inserted = 0;

        portAudioHealth(byClock);
        portAudioRenderFrame(cmdList, frameBuf, samples, byClock);
    }
    return 0;
}

/**
 * music.c's track-stop waits: block until the thread has rendered n more
 * frames (the sequencer only advances inside alAudioFrame), bounded so a stuck
 * thread costs at most a few frames' time. While a waiter is pending the thread
 * never skips a frame, and should it render none in time the frames are
 * synthesized here (under the render mutex and the AL lock, output dropped),
 * so the wait always makes progress. The timeout is paid once: while the
 * thread is inside a device open or close, or has not rendered since a wait
 * timed out, the caller renders at once instead of waiting again, so a
 * blocking driver costs the game thread microseconds per frame, not 116 ms.
 * Returns 1 when the frames were rendered, 0 when the thread is not running.
 */
s32 portAudioWaitFrames(u32 n)
{
    u32 target;
    u32 deadline;
    s32 reached = 0;

    if (s_Thread == NULL || n == 0 || SDL_GetCurrentThreadID() == SDL_GetThreadID(s_Thread)) {
        return 0;
    }
    SDL_AddAtomicInt(&s_Waiters, 1);
    SDL_LockMutex(s_FrameMtx);
    if (s_ThreadStuck && s_FramesDone != s_StuckFrames) {
        s_ThreadStuck = 0; /* it rendered again */
    }
    target = s_FramesDone + n;
    deadline = SDL_GetTicks() + n * 4 * 1000 / PORT_AUDIO_FIELD_HZ + 50;
    while (!s_ThreadStuck && !SDL_GetAtomicInt(&s_InDeviceOpen)) {
        s32 left;

        if ((s32)(s_FramesDone - target) >= 0) {
            reached = 1;
            break;
        }
        left = (s32)(deadline - SDL_GetTicks());
        if (left <= 0 || SDL_GetAtomicInt(&s_Quit)) {
            break;
        }
        SDL_WaitConditionTimeout(s_FrameCond, s_FrameMtx, (Uint32) left);
    }
    if (!reached && !SDL_GetAtomicInt(&s_InDeviceOpen)) {
        s_ThreadStuck = 1;
        s_StuckFrames = s_FramesDone;
    }
    SDL_UnlockMutex(s_FrameMtx);
    SDL_AddAtomicInt(&s_Waiters, -1);

    if (!reached && !SDL_GetAtomicInt(&s_Quit)) {
        /* alAudioFrame only: its output is dropped, so the interpreter's
         * state stays the thread's alone */
        static Acmd cmdList[3072 * 4];
        static s16 frameBuf[PORT_MAX_FRAME_SAMPLES * 2];
        u32 samples = g_FrameSize != 0 ? g_FrameSize : 368;
        s32 cmdLen = 0;

        if (samples > PORT_MAX_FRAME_SAMPLES) {
            samples = PORT_MAX_FRAME_SAMPLES;
        }
        SDL_LockMutex(s_RenderMtx);
        for (; n != 0; n--) {
            portAudioIntMask(OS_IM_NONE);
            alAudioFrame(cmdList, &cmdLen, frameBuf, (s32) samples);
            portAudioIntMask(OS_IM_ALL);
        }
        SDL_UnlockMutex(s_RenderMtx);
        reached = 1;
    }
    return reached;
}

/* atexit: join the thread (like raphnet.c and the render thread) so no frame
 * is mid-synthesis while the process tears down, then close the device. */
static void portAudioThreadStop(void)
{
    if (s_Thread == NULL) {
        return;
    }
    if (SDL_GetCurrentThreadID() == SDL_GetThreadID(s_Thread)) {
        return; /* exit() from the audio thread itself: let the teardown run on */
    }
    SDL_SetAtomicInt(&s_Quit, 1);
    SDL_WaitThread(s_Thread, NULL);
    s_Thread = NULL;
    SDL_LockMutex(s_FrameMtx);
    SDL_BroadcastCondition(s_FrameCond); /* release a waiter that raced the quit */
    SDL_UnlockMutex(s_FrameMtx);
    portAudioClose();
}

/**
 * audi.c amStartAudioThread: start the thread once alInit/alSynNew have run
 * (the players register under the AL lock, so they may follow). The device
 * itself is opened from the thread, with its own retries.
 */
void portAudioThreadStart(void)
{
    if (s_Thread != NULL) {
        return;
    }
    if (s_AlMutex == NULL) {
        s_AlMutex = SDL_CreateMutex();
    }
    if (s_FrameMtx == NULL) {
        s_FrameMtx = SDL_CreateMutex();
    }
    if (s_FrameCond == NULL) {
        s_FrameCond = SDL_CreateCondition();
    }
    if (s_RenderMtx == NULL) {
        s_RenderMtx = SDL_CreateMutex();
    }
    if (s_AlMutex == NULL || s_FrameMtx == NULL || s_FrameCond == NULL || s_RenderMtx == NULL) {
        portConLogf("ge: audio: WARNING - no thread primitives (%s), the game is silent\n", SDL_GetError());
        return;
    }
#if defined(__linux__) && defined(__i386__)
    /* setenv here, before the thread exists: the booting main thread reads the
     * environment all the time, and glibc's getenv takes no lock */
    portAudioPipeWire32Dirs();
#endif
    s_StatWindowTick = SDL_GetTicks();
    SDL_SetAtomicInt(&s_Quit, 0);
    s_Thread = SDL_CreateThread(portAudioThread, "ge-audio", NULL);
    if (s_Thread == NULL) {
        portConLogf("ge: audio: WARNING - the audio thread failed to start (%s), the game is silent\n", SDL_GetError());
        return;
    }
    if (!s_AtExitSet) { /* a soft reset starts the thread again: register once */
        s_AtExitSet = 1;
        atexit(portAudioThreadStop);
    }
}

/**
 * SOFT RESET (softreset.c portSoftResetPoint, before the jump back to main):
 * the game's globals and AL heap go back to their boot values and
 * amStartAudioThread calls portAudioThreadStart again, so the thread must not
 * be inside alAudioFrame meanwhile. Join it, keep the device open, and drop
 * what the old game queued.
 */
void portAudioSoftReset(void)
{
    if (s_Thread != NULL && SDL_GetCurrentThreadID() != SDL_GetThreadID(s_Thread)) {
        SDL_SetAtomicInt(&s_Quit, 1);
        SDL_WaitThread(s_Thread, NULL);
        s_Thread = NULL;
        SDL_LockMutex(s_FrameMtx);
        SDL_BroadcastCondition(s_FrameCond); /* release a waiter that raced the quit */
        SDL_UnlockMutex(s_FrameMtx);
    }
    if (s_AudioStream != NULL) {
        SDL_ClearAudioStream(s_AudioStream);
    }
    s_FrameDebt = 0;
    s_ThreadStuck = 0;
    s_DrainPrimed = 0;
    s_QueuedAfterFrame = 0;
    s_FixPrimed = 0;
    SDL_LockSpinlock(&s_FieldLock);
    s_FieldTick = 0; /* the new game's first field tick locks the grid again */
    SDL_UnlockSpinlock(&s_FieldLock);
}
