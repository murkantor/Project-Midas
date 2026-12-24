/**
 * port_soundtrack.c - the Multiplayer SOUNDTRACK page's state (docs/port/soundtrack.md).
 *
 * Perfect Dark's Soundtrack menu for GoldenEye deathmatches: every track has
 * an On / Off tick, and the Music row says how the ticks are used (Murk
 * 2026-12-08). Standard: an arena with a track of its own plays it, any other
 * arena a random ticked track. Random: every arena plays a random ticked
 * track. Resting the cursor on a track plays it. Multiplayer only: Solo and
 * Co-Op missions keep their own music.
 *
 * The ticks start as the playing cart's random pool, so an untouched page is
 * the cart's own behaviour. One Track / Multiple / None (the first page, one
 * day of protocol 96) are no longer offered; their values still play from an
 * old recording.
 *
 * TRACK NUMBERS are the playing cart's. Names: the port's own for Rare's 62 (the cart has none), used for a
 * track only when its bytes are Rare's under the same number; any other track
 * is "Track N".
 *
 * The rule itself is applied in music_0D2720.c getmusictrack_or_randomtrack;
 * the page's rows are menu_sheet.c's SHROW_SOUNDTRACK; online the host's
 * choice rides the manifest (protocol 96, netfront.c).
 */
#include <ultra64.h>
#include <stdio.h>
#include <string.h>
#include <bondconstants.h>
#include "port_soundtrack.h"

extern s32 portMusicTracks(void);                      /* music.c */
extern void musicTrack1Play(s32 track);
extern void musicTrack1Stop(void);
extern void portConLogf(const char *fmt, ...);
extern u32 randomGetNext(void);

static const char *const kStockNames[] = {
    NULL, "Solo Death (Short)", "Intro", "Train", "Depot", "The Basement", "Citadel", "Facility", "Control", "Dam",
    "Frigate", "Archives", "Silo", "Unsquare Water Dance", "Streets", "Bunker 1", "Bunker 2", "Statue", "Elevator (Control)", "Cradle",
    "Unused 1", "Elevator (Caverns)", "Egyptian", "Folders", "Watch", "Aztec", "Caverns", "Solo Death", "Surface 2", "Train X",
    "Unused 2", "Facility X", "Depot X", "Control X", "Caverns X", "Dam X", "Frigate X", "Archives X", "Silo X", "Egyptian X",
    "Streets X", "Bunker 1 X", "Bunker 2 X", "Jungle X",   /* 41 / 42: as the levels play them (music_0D2720.c; swapped by ear 2026-12-13, put back 2026-12-15 - Murk: "That was my mistake") */
    "Intro Swoosh", "Statue X", "Aztec X", "Egypt X", "Cradle X", "Credits",   /* 49: the Cuba level's, the credits roll */
    "Runway", "Runway Plane", "Surface 2 X" /* 52, was Multiplayer 3 (Murk 2026-12-14; 59 has the name too) */, "Wind", "Guitar Gliss", "Jungle", "Runway X", "Surface 1", "Multiplayer Death", "Surface 2 X",
    "Surface 2 End", "Statue Part", "Ending",
};
#define STOCK_NAMES ((s32) (sizeof(kStockNames) / sizeof(kStockNames[0])))


static s32 sMode;                               /* PORT_STK_* */
static s32 sSingle;                             /* a track number, 0 = none chosen */
static u32 sMask[PORT_STK_WORDS];               /* bit t = track t is in the Multiple pool */
static s32 sPreview;                            /* the track the page is playing, 0 = none */
static s32 sHover, sHoverFrames;
static s32 sMaskSet;                            /* the ticks hold something: the pool, a player's, or a host's */


/** Tracks on the page: numbers 1 .. this. */
s32 portSoundtrackTracks(void)
{
    s32 n = portMusicTracks() - 1;

    return (n < 0) ? 0 : (n > PORT_STK_WORDS * 32 - 1) ? PORT_STK_WORDS * 32 - 1 : n;
}

/* Not a soundtrack (Wreck 2026-12-09: "maybe the MP death tune should be removed from the assortment.
 * If it plays, and ends, you are left in silence. The intro swoosh isn't really the most ideal
 * soundtrack, either ... Track 20 is silence?"): Rare's stings and empty sequences, while the cart
 * has not put a tune of its own in the slot. Select All and Randomize leave them out; a player can
 * still tick one by hand. */
static s32 stkNotMusic(s32 track)
{
    static const u8 k[] = { 1, 2, 20, 23, 27, 30, 44, 54, 58, 60 };   /* deaths, Intro, Unused 1 / 2, Folders, Intro Swoosh, Guitar Gliss, MP Death, Surface 2 End */
    s32 i;

    for (i = 0; i < (s32) sizeof(k); i++) {
        if (k[i] == track) {
            return 1;
        }
    }
    return 0;
}

/* THE LIST'S ORDER for Rare's tracks (Murk 2026-12-13: "put all music into MP first, then mission
 * order going Dam, Dam X, Facility, Facility X etc. Remove the death song from this list ... add
 * the Credits music as well, put it after Cradle X"): the three Multiplayer tunes, the missions in
 * the game's order each with its X, then what belongs to no mission. A track not named here
 * follows in number order. */
static const u8 kStockOrder[] = {
    5, 13, 6,                   /* The Basement, Unsquare Water Dance (were Multiplayer 1 / 2), Citadel (Murk 2026-12-14) */
    9, 35, 7, 31, 50, 56, 51,   /* Dam, Facility, Runway (+ Plane) */
    57, 15, 41, 12, 38, 10, 36, /* Surface 1, Bunker 1 (its X is 41), Silo, Frigate */
    28, 52, 59, 60, 16, 42,     /* Surface 2 (52 = the old Multiplayer 3, now Surface 2 X; + End), Bunker 2 (its X is 42) */
    17, 45, 61, 11, 37, 14, 40, /* Statue (+ Part), Archives, Streets */
    4, 32, 3, 29, 55, 43,       /* Depot, Train, Jungle */
    8, 33, 18, 26, 34, 21,      /* Control (+ Elevator), Caverns (+ Elevator) */
    19, 48, 49,                 /* Cradle, Cradle X, Credits (the Cuba level's music) */
    25, 46, 22, 39, 47,         /* Aztec, Egyptian */
    62, 24, 53, 2, 23, 44, 54, 20, 30,   /* Ending, Watch, Wind, the stings */
};

/* Rare's death tunes and an empty sequence: not on the page at all, never in a pool */
static s32 stkHidden(s32 track)
{
    return track == 1 || track == 20 || track == 27 || track == 58;
}


/** The n-th row (0-based) of Rare's tracks in the list's order; 0 = no more. */
s32 portSoundtrackOrderNth(s32 n)
{
    const s32 tracks = portSoundtrackTracks();
    u8 seen[256];
    s32 i, t;

    memset(seen, 0, sizeof(seen));
    for (i = 0; i < (s32) sizeof(kStockOrder); i++) {
        t = kStockOrder[i];
        seen[t] = 1;
        if (t <= tracks && !stkHidden(t) && n-- == 0) {
            return t;
        }
    }
    for (t = 1; t <= tracks && t < 256; t++) {
        if (!seen[t] && !stkHidden(t) && n-- == 0) {
            return t;
        }
    }
    return 0;
}

/** A track's name, with "\n". */
const char *portSoundtrackName(s32 track)
{
    static char buf[40];

    if (track > 0 && track < STOCK_NAMES) {
        snprintf(buf, sizeof(buf), "%s\n", kStockNames[track]);
    } else {
        snprintf(buf, sizeof(buf), "Track %d\n", (int) track);
    }
    return buf;
}

/* The ticks before anyone touches them: the cart's random pool. */
static void stkMaskDefault(void)
{
    extern s16 random_tracks[256];   /* music_0D2720.c */
    const s16 *pool;
    s32 i;

    if (sMaskSet) {
        return;
    }
    sMaskSet = 1;
    pool = random_tracks;
    for (i = 0; i < 256 && pool[i] != M_NONE; i++) {
        if (pool[i] > 0 && pool[i] <= portSoundtrackTracks() && !stkHidden(pool[i])) {
            sMask[pool[i] >> 5] |= 1u << (pool[i] & 31);
        }
    }
}

s32 portSoundtrackMode(void)
{
    return sMode;
}

s32 portSoundtrackSingle(void)
{
    return sSingle;
}

s32 portSoundtrackTicked(s32 track)
{
    return track > 0 && track < PORT_STK_WORDS * 32 && ((sMask[track >> 5] >> (track & 31)) & 1u) && !stkHidden(track);
}

s32 portSoundtrackTickedCount(void)
{
    s32 t, n = 0;

    for (t = 1; t <= portSoundtrackTracks(); t++) {
        n += portSoundtrackTicked(t);
    }
    return n;
}

/** The n-th ticked track (0-based), or 0. */
s32 portSoundtrackTickedNth(s32 n)
{
    s32 t;

    for (t = 1; t <= portSoundtrackTracks(); t++) {
        if (portSoundtrackTicked(t) && n-- == 0) {
            return t;
        }
    }
    return 0;
}

/** Once, when the page is first built: the list by name (it cannot be seen with no window). */
void portSoundtrackLogList(void)
{
    static s32 said;
    char line[1800];
    s32 t, o = 0;

    stkMaskDefault();
    if (said) {
        return;
    }
    said = 1;
    line[0] = '\0';
    for (t = 1; t <= portSoundtrackTracks() && o < (s32) sizeof(line) - 48; t++) {
        const char *nm = portSoundtrackName(t);
        s32 c;

        o += snprintf(line + o, sizeof(line) - o, "%s%d ", t > 1 ? ", " : "", (int) t);
        for (c = 0; nm[c] != '\0' && nm[c] != '\n'; c++) {
            line[o++] = nm[c];
        }
        line[o] = '\0';
    }
    portConLogf("ge: soundtrack: %d tracks: %s\n", (int) portSoundtrackTracks(), line);
}

/** The ticked tracks by number, for a log line. */
static const char *stkTickedText(void)
{
    static char line[600];
    s32 t, o = 0;

    line[0] = '\0';
    for (t = 1; t <= portSoundtrackTracks() && o < (s32) sizeof(line) - 8; t++) {
        if (portSoundtrackTicked(t)) {
            o += snprintf(line + o, sizeof(line) - o, "%s%d", o ? "," : "", (int) t);
        }
    }
    return line;
}

/* ---- the page's rows: bind -1 the mode, -2 Select All, -3 Randomize, else a track number ---- */

const char *portSoundtrackRowLabel(s32 bind)
{
    if (bind == PORT_STK_ROW_MODE) return "Music\n";
    if (bind == PORT_STK_ROW_ALL) return "Select All\n";
    if (bind == PORT_STK_ROW_RANDOMIZE) return "Randomize\n";
    return portSoundtrackName(bind);
}

/** A row's value text; *on = 1 draws it in the sheets' red. */
const char *portSoundtrackRowValue(s32 bind, s32 *on)
{
    static const char *const modes[PORT_STK_MODES] = { "Per Level\n", "Random\n", "One Track\n", "Multiple\n", "OFF\n" };

    *on = 0;
    stkMaskDefault();
    if (bind == PORT_STK_ROW_MODE) {
        return modes[sMode];
    }
    if (bind < 0) {
        return "";
    }
    *on = portSoundtrackTicked(bind);
    return *on ? "ON\n" : "OFF\n";   /* a switch, as every sheet's (Rare's capitals) */
}

/** 1 = the row is greyed and takes no input: Music is OFF, so the tracks and the two pool buttons set nothing. */
s32 portSoundtrackRowDisabled(s32 bind)
{
    return sMode == PORT_STK_NONE && bind != PORT_STK_ROW_MODE;
}

/** A (dir 0 or 1) or left / right on a row. */
void portSoundtrackRowStep(s32 bind, s32 dir)
{
    s32 t;

    stkMaskDefault();
    if (bind == PORT_STK_ROW_MODE) {   /* Standard > Random > OFF (Murk 2026-12-14), left = the other way */
        static const u8 next[PORT_STK_MODES] = { PORT_STK_RANDOM, PORT_STK_NONE, PORT_STK_DEFAULT, PORT_STK_DEFAULT, PORT_STK_DEFAULT };
        static const u8 prev[PORT_STK_MODES] = { PORT_STK_NONE, PORT_STK_DEFAULT, PORT_STK_DEFAULT, PORT_STK_DEFAULT, PORT_STK_RANDOM };

        sMode = (dir < 0) ? prev[sMode] : next[sMode];
        if (sMode == PORT_STK_NONE) {
            portSoundtrackHover(-1);   /* a track being previewed stops: the menu's music again */
        }
        return;
    }
    if (portSoundtrackRowDisabled(bind)) {
        return;
    }
    if (bind == PORT_STK_ROW_ALL) {
        s32 all = 1;

        for (t = 1; t <= portSoundtrackTracks(); t++) {   /* every soundtrack ticked already? */
            all &= (stkNotMusic(t) || ((sMask[t >> 5] >> (t & 31)) & 1u));
        }
        for (t = 1; t <= portSoundtrackTracks(); t++) {   /* all on (but the stings, stkNotMusic); pressed again, all off */
            sMask[t >> 5] = (all || stkNotMusic(t)) ? (sMask[t >> 5] & ~(1u << (t & 31))) : (sMask[t >> 5] | (1u << (t & 31)));
        }
        return;
    }
    if (bind == PORT_STK_ROW_RANDOMIZE) {
        static u32 seed = 0x2545F491u;

        for (t = 1; t <= portSoundtrackTracks(); t++) {   /* the menu's own generator: the game's is the simulation's */
            seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5;
            sMask[t >> 5] = ((seed & 0x10000u) && !stkNotMusic(t)) ? (sMask[t >> 5] | (1u << (t & 31))) : (sMask[t >> 5] & ~(1u << (t & 31)));
        }
        return;
    }
    if (bind <= 0 || bind > portSoundtrackTracks()) {
        return;
    }
    sMask[bind >> 5] ^= 1u << (bind & 31);
    if (sMode != PORT_STK_RANDOM) {   /* a mode of the first page, from an old recording: back to the page's own */
        sMode = PORT_STK_DEFAULT;
    }
}

/* ---- the rule (music_0D2720.c) ---- */

/** A deathmatch's track by the page: 1 = *track is it (0 = silence); 0 = the
 * cart's own rule decides. `fixed` = the arena has a track of its own (the
 * cart's level table names one); `pool` / `poolCount` = the live cart's
 * random pool. One randomGetNext() draw at most, the same on every machine. */
s32 portSoundtrackPick(const s16 *pool, s32 poolCount, s32 fixed, s32 *track)
{
    const s32 n = portSoundtrackTickedCount();

    switch (sMode) {
        case PORT_STK_DEFAULT:   /* Standard */
            if (fixed || n <= 0) {
                return 0;   /* the arena's own; with nothing ticked, the cart's pool as it always was */
            }
            *track = portSoundtrackTickedNth((s32) (randomGetNext() % (u32) n));
            return 1;
        case PORT_STK_NONE:
            *track = 0;
            return 1;
        case PORT_STK_SINGLE:
            *track = sSingle;
            return sSingle > 0;
        case PORT_STK_MULTI:
            if (n <= 0) {
                return 0;
            }
            *track = portSoundtrackTickedNth((s32) (randomGetNext() % (u32) n));
            return 1;
        case PORT_STK_RANDOM:
            if (n > 0) {
                *track = portSoundtrackTickedNth((s32) (randomGetNext() % (u32) n));
                return 1;
            }
            if (poolCount <= 0) {
                return 0;
            }
            *track = pool[randomGetNext() % (u32) poolCount];   /* nothing ticked (and a protocol 96 recording's Random): the pool */
            return 1;
        default:
            return 0;
    }
}

/* ---- preview (the page; front.c calls with -1 on any frame another menu is up) ---- */

/** The track under the cursor this frame (0 = a row that is no track, -1 =
 * the page is not up). A track rested on for half a second plays, over the
 * menu's music; leaving the page brings the menu's music back. */
void portSoundtrackHover(s32 track)
{
    if (track < 0) {
        if (sPreview != 0) {
            sPreview = 0;
            musicTrack1Stop();
            musicTrack1Play(M_FOLDERS);
            portConLogf("ge: soundtrack: preview off - the menu's music again\n");
        }
        sHover = 0;
        sHoverFrames = 0;
        return;
    }
    if (track != sHover) {
        sHover = track;
        sHoverFrames = 0;
        return;
    }
    if (track == 0 || track == sPreview || ++sHoverFrames < 30) {
        return;
    }
    sPreview = track;
    musicTrack1Stop();
    musicTrack1Play(track);
    portConLogf("ge: soundtrack: preview track %d\n", (int) track);
}

/* ---- the wire (netfront.c): mode, single, mask ---- */

void portSoundtrackWireGet(struct portsoundtrackwire *w)
{
    stkMaskDefault();
    w->mode = (u8) sMode;
    w->single = (u8) sSingle;
    memcpy(w->mask, sMask, sizeof(sMask));
}

void portSoundtrackWireSet(const struct portsoundtrackwire *w)
{
    sMode = (w->mode < PORT_STK_MODES) ? w->mode : PORT_STK_DEFAULT;
    sSingle = w->single;
    memcpy(sMask, w->mask, sizeof(sMask));
    sMaskSet = 1;   /* a host's or a recording's ticks, even none: an older recording has none and plays the cart's rule */
}

/** GE_SOUNDTRACK harness: "standard" or "random" with the pool's ticks, "standard:<a>,<b>,..." /
 * "random:<a>,<b>,..." with those ticks alone; the first page's "none", "one:<n>", "multi:<a>,<b>" still parse */
void portSoundtrackHarness(const char *s)
{
    extern int atoi(const char *);

    if (s == NULL || s[0] == '\0') {
        return;
    }
    stkMaskDefault();
    if (s[0] == 'r' || s[0] == 's') {
        const char *p = strchr(s, ':');

        sMode = (s[0] == 'r') ? PORT_STK_RANDOM : PORT_STK_DEFAULT;
        if (p != NULL) {
            memset(sMask, 0, sizeof(sMask));
        }
        while (p != NULL) {
            const s32 t = atoi(p + 1);

            if (t > 0 && t < PORT_STK_WORDS * 32) {
                sMask[t >> 5] |= 1u << (t & 31);
            }
            p = strchr(p + 1, ',');
        }
    }
    else if (s[0] == 'n') sMode = PORT_STK_NONE;
    else if (s[0] == 'o' && strchr(s, ':') != NULL) { sMode = PORT_STK_SINGLE; sSingle = atoi(strchr(s, ':') + 1); }
    else if (s[0] == 'm' && strchr(s, ':') != NULL) {
        const char *p = strchr(s, ':');

        sMode = PORT_STK_MULTI;
        memset(sMask, 0, sizeof(sMask));
        while (p != NULL) {
            const s32 t = atoi(p + 1);

            if (t > 0 && t < PORT_STK_WORDS * 32) {
                sMask[t >> 5] |= 1u << (t & 31);
            }
            p = strchr(p + 1, ',');
        }
    }
    portConLogf("ge: soundtrack: GE_SOUNDTRACK=%s -> mode %d, one track %d, %d ticked (%s)\n", s, (int) sMode, (int) sSingle,
                (int) portSoundtrackTickedCount(), stkTickedText());
}

/** The help box's words for a row. */
const char *portSoundtrackRowHelp(s32 bind)
{
    if (bind == PORT_STK_ROW_MODE) {
        return "Multiplayer music. Per Level: an arena with its own track plays it, any other arena a random track that is On. Random: every arena plays a random track that is On. OFF: no music.";
    }
    if (bind == PORT_STK_ROW_ALL) {
        return "Sets every track On. Press again to set them all Off.";
    }
    if (bind == PORT_STK_ROW_RANDOMIZE) {
        return "Sets a random half of the tracks On.";
    }
    return "Rest on a track to hear it. Press to set it On or Off.";
}
