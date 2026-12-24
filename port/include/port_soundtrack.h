/**
 * port_soundtrack.h - the Multiplayer SOUNDTRACK page (port/src/port_soundtrack.c,
 * docs/port/soundtrack.md).
 */
#ifndef PORT_SOUNDTRACK_H
#define PORT_SOUNDTRACK_H

#include <ultra64.h>

enum { PORT_STK_DEFAULT /* shown as Standard */, PORT_STK_RANDOM, PORT_STK_SINGLE, PORT_STK_MULTI, PORT_STK_NONE, PORT_STK_MODES };
/* the page offers the first two (Murk 2026-12-08) and NONE as OFF (2026-12-14); the rest are the first page's, kept so its recordings play */
/* ON THE WIRE (protocol 96): the mode's value and a track's bit are fixed - append only */

#define PORT_STK_WORDS 4            /* 128 track bits (music.c PORT_MUSIC_TRACKS_CAP) */
#define PORT_STK_ROW_MODE (-1)      /* the page's row binds; a track row's bind is its number */
#define PORT_STK_ROW_ALL (-2)
#define PORT_STK_ROW_RANDOMIZE (-3)

struct portsoundtrackwire {
    u8 mode;
    u8 single;
    u32 mask[PORT_STK_WORDS];
};

s32 portSoundtrackTracks(void);
const char *portSoundtrackName(s32 track);
s32 portSoundtrackMode(void);
s32 portSoundtrackSingle(void);
s32 portSoundtrackTicked(s32 track);
s32 portSoundtrackTickedCount(void);
s32 portSoundtrackTickedNth(s32 n);
const char *portSoundtrackRowLabel(s32 bind);
const char *portSoundtrackRowValue(s32 bind, s32 *on);
void portSoundtrackRowStep(s32 bind, s32 dir);
s32 portSoundtrackRowDisabled(s32 bind);
const char *portSoundtrackRowHelp(s32 bind);
s32 portSoundtrackPick(const s16 *pool, s32 poolCount, s32 fixed, s32 *track);
void portSoundtrackHover(s32 track);
void portSoundtrackWireGet(struct portsoundtrackwire *w);
void portSoundtrackWireSet(const struct portsoundtrackwire *w);
void portSoundtrackHarness(const char *s);

#endif
