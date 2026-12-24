/**
 * port_audio.h - the audio device thread and Acmd mixer (audio_pc.c) and the bank loader
 *
 * Every function here is defined in the file named above its block, which
 * includes this header, so a prototype cannot drift from its definition. The
 * weak / headless stand-ins include it too.
 */
#ifndef PORT_AUDIO_H
#define PORT_AUDIO_H

#include <stdio.h>
#include <ultra64.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---- audio_pc.c ---- */
s32 portAudioSetOption(const char *key, const char *value);
OSIntMask portAudioIntMask(OSIntMask mask);
void portAudioStatsGet(s32 *minQueuedMs, s32 *underruns);
void portAudioFieldTick(void);
s32 portAudioWaitFrames(u32 n);
void portAudioThreadStart(void);
void portAudioSoftReset(void);

/* ---- audio_bnkf.c ---- */
void portBnkfSoftReset(void);

#ifdef __cplusplus
}
#endif

#endif /* PORT_AUDIO_H */
