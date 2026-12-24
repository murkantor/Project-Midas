/**
 * port_save.c - the PC save, Data/Saves/midas.sav (docs/port/save-file.md).
 *
 * Replaces the cartridge EEPROM image (eeprom.bin) on PC. The game still asks
 * for its saves through file2.c, which keeps the four folders in saves[] as
 * before; this file is where they are loaded from and written to, plus what
 * the 96-byte save_data has no room for:
 *   - best times in whole seconds up to 59:59 (the EEPROM packs 10 bits, 17:03)
 *   - the most players each mission was beaten with in Co-Op (the ticks)
 *   - the hundredths of each best time (version 2; whole seconds stay the
 *     record, the hundredths only belong to the time they were run with)
 *
 *     [save]
 *     version=1
 *     [folder1]            folders 1-4 as the file select numbers them
 *     bond=0
 *     flag_007=0
 *     music_vol=255
 *     sfx_vol=255
 *     options=0x003a
 *     cheats=0x000000
 *     dam.agent=93         best time in seconds; "done" = completed, no time
 *     dam.agent.coop=3     beaten with 3 players in Co-Op
 *     dam.agent.cs=45      the best time's hundredths (93.45 s); version 2
 *     dam.ltk=120          the License to Kill / DLTK presets (007 with fixed
 *     dam.dltk.cs=7        sliders, front.c portDifficultyPreset); version 3
 *     seed=0x1a2b3c4d      this file's own random number, rolled when the folder
 *                          is created or erased; version 4
 *
 * A missing key reads as not set, an unknown one is ignored, and the version
 * bumps on any layout change. Every write goes to midas.sav.tmp, the old file
 * becomes midas.sav.bak, and the new one is renamed into place.
 *
 * First start without midas.sav: file2.c reads eeprom.bin the old way, then
 * portSaveImport copies every folder and its times across. eeprom.bin is never
 * written again and stays as a backup. A mod ROM saves to midas-<tag>.sav, the
 * same romdataSaveTag the mod-loader gives eeprom-<tag>.bin.
 *
 * Demo playback keeps its own save_data in the demo slot and never touches
 * this file. Read when touching file2.c's save functions, file.c
 * end_of_mission_briefing or front.c's difficulty ticks and best time.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>       /* time, clock: a new folder's seed */
#include <sys/stat.h>   /* stat / mkdir: Data/Saves on a fresh install */
#ifdef _WIN32
#include <direct.h>     /* _mkdir */
#endif
#include <ultra64.h>
#include <bondconstants.h>
#include "file2.h"   /* save_data, BLANKSAVEDATA's DEFAULT_OPTIONS */
#include "cartconst.h" /* portBlankSaveApply: this cart's new-save template */
#include "port_save.h"

#define SAVE_VERSION 4   /* 2: the .cs hundredths keys; 3: the .ltk / .dltk keys; 4: seed */
#define SAVE_FOLDERS MAX_FOLDER_COUNT
#define SAVE_LEVELS SP_LEVEL_MAX
#define SAVE_DIFFS 3   /* Agent, Secret Agent, 00 Agent; 007 is never saved */
#define SAVE_SLOTS (SAVE_DIFFS + 2)   /* + the LTK and DLTK presets: slots 3 and 4, never a
                                       * DIFFICULTY (the difficulty API stops at SAVE_DIFFS) */

extern const char *portRootPath(const char *name);   /* main.c */
extern void portConLogf(const char *fmt, ...);         /* port_console.c */

/* file2.c / crc.c */
extern void fileGenerateCRC(u8 *addressA, u8 *addressB, save_data *retval);
extern void fileSetSaveFoldernum(save_data *save, u32 folder);
extern void fileSetSaveFlagDoReset(save_data *save, bool flag);
extern void fileResetSaveFlagSlot(save_data *save, s32 slot);
extern u32 fileGetSelectedBond(save_data *save);
extern void fileSetSelectedBond(save_data *save, s32 bond);
extern save_data *fileGetSaveForFoldernum(u32 folder);
extern s32 fileGetSaveStageDifficultyTime(save_data *save, LEVEL_SOLO_SEQUENCE levelid, DIFFICULTY difficulty);

static const char *const sLevel[SAVE_LEVELS] = {
    "dam", "facility", "runway", "surface1", "bunker1", "silo", "frigate", "surface2",
    "bunker2", "statue", "archives", "streets", "depot", "train", "jungle", "control",
    "caverns", "cradle", "aztec", "egypt",
};
static const char *const sDiff[SAVE_SLOTS] = { "agent", "secret", "00", "ltk", "dltk" };

static u16 sTime[SAVE_FOLDERS][SAVE_LEVELS][SAVE_SLOTS];   /* 0 = not completed */
static u8 sCoop[SAVE_FOLDERS][SAVE_LEVELS][SAVE_SLOTS];    /* players, 0 = never in Co-Op (never for a preset) */
static u8 sCs[SAVE_FOLDERS][SAVE_LEVELS][SAVE_SLOTS];      /* the best time's hundredths + 1, 0 = not known */
/* version 4: a seed per file */
static u32 sSeed[SAVE_FOLDERS];   /* 0 = none (a folder from before version 4) */
static s32 sActive;    /* midas.sav is the save: times come from sTime */
static s32 sLoading;   /* file2.c is reading eeprom.bin for the import: write nothing */

/* 1 when [folder][level][slot] is inside the tables; `slots` is SAVE_DIFFS for the
 * difficulty API and SAVE_SLOTS where the LTK / DLTK presets count too */
static s32 saveSlotOk(s32 folder, s32 level, s32 slot, s32 slots)
{
    return folder >= 0 && folder < SAVE_FOLDERS && level >= 0 && level < SAVE_LEVELS && slot >= 0 && slot < slots;
}

static const char *savePath(const char *suffix)
{
    char rel[128];

    snprintf(rel, sizeof(rel), "Data/Saves/midas.sav%s", suffix);
    return portRootPath(rel);
}

s32 portSaveActive(void)
{
    return sActive;
}

s32 portSaveOwnsWrites(void)
{
    return sActive || sLoading;
}

void portSaveBeginImport(void)
{
    sLoading = 1;
}

/* SOFT RESET (softreset.c): port objects keep their values across a reset, so
 * forget the loaded save; file2.c's boot load reads it again, from the new
 * cart's midas-<mod>.sav after a mod switch (or imports that mod's eeprom) */
void portSaveSoftReset(void)
{
    sActive = 0;
    sLoading = 0;
    memset(sTime, 0, sizeof(sTime));
    memset(sCoop, 0, sizeof(sCoop));
    memset(sCs, 0, sizeof(sCs));
    memset(sSeed, 0, sizeof(sSeed));
}

/* a folder's own random number: the clock, a counter and an address, hashed
 * (two folders made in the same second still differ); never 0 */
static u32 saveNewSeed(s32 folder)
{
    static u32 counter;
    u32 v = (u32) time(NULL) ^ ((u32) clock() << 11) ^ (++counter * 0x9E3779B9u) ^ ((u32) folder * 0x85EBCA6Bu)
            ^ (u32) (size_t) &counter;

    v ^= v >> 16;
    v *= 0x7FEB352Du;
    v ^= v >> 15;
    v *= 0x846CA68Bu;
    v ^= v >> 16;
    v &= 0x7FFFFFFFu;
    return (v != 0) ? v : 1;
}

/* a folder as the game builds a new one (file2.c fileBuildWriteNewSave) */
static void blankFolder(save_data *s, s32 folder)
{
    save_data blank = BLANKSAVEDATA;

    portBlankSaveApply(&blank);   /* this cart's template (cartconst.c) */
    *s = blank;
    fileSetSaveFoldernum(s, folder);
    fileSetSaveFlagDoReset(s, FALSE);
    fileResetSaveFlagSlot(s, 0);
    fileSetSelectedBond(s, folder);
}

static char *trim(char *s)
{
    char *e;

    while (*s == ' ' || *s == '\t')
    {
        s++;
    }
    e = s + strlen(s);
    while (e > s && (e[-1] == '\n' || e[-1] == '\r' || e[-1] == ' ' || e[-1] == '\t'))
    {
        *--e = '\0';
    }
    return s;
}

/* "dam.agent", "dam.agent.coop" or "dam.agent.cs": level, difficulty and which
 * key (0 the time, 1 coop, 2 the hundredths) */
static s32 parseStageKey(const char *key, s32 *level, s32 *diff, s32 *coop)
{
    s32 l, d;

    for (l = 0; l < SAVE_LEVELS; l++)
    {
        size_t n = strlen(sLevel[l]);

        if (strncmp(key, sLevel[l], n) != 0 || key[n] != '.')
        {
            continue;
        }
        for (d = 0; d < SAVE_SLOTS; d++)
        {
            size_t m = strlen(sDiff[d]);
            const char *rest = key + n + 1;

            if (strncmp(rest, sDiff[d], m) == 0
                && (rest[m] == '\0' || strcmp(rest + m, ".coop") == 0 || strcmp(rest + m, ".cs") == 0))
            {
                *level = l;
                *diff = d;
                *coop = (rest[m] == '\0') ? 0 : (strcmp(rest + m, ".coop") == 0) ? 1 : 2;
                return 1;
            }
        }
    }
    return 0;
}

s32 portSaveLoad(save_data *saves, s32 *selected_bond)
{
    char line[320];
    s32 folder = -1;
    s32 f;
    FILE *fp = fopen(savePath(""), "r");

    if (fp == NULL)
    {
        return 0;
    }
    memset(sTime, 0, sizeof(sTime));
    memset(sCoop, 0, sizeof(sCoop));
    memset(sCs, 0, sizeof(sCs));
    memset(sSeed, 0, sizeof(sSeed));
    for (f = 0; f < SAVE_FOLDERS; f++)
    {
        blankFolder(&saves[f], f);
    }
    {
        save_data blank = BLANKSAVEDATA;   /* the free slot the game rotates writes into */
        portBlankSaveApply(&blank);
        saves[SAVE_FOLDERS] = blank;
    }
    while (fgets(line, sizeof(line), fp) != NULL)
    {
        char *s = trim(line);
        char *eq;
        char *key;
        char *val;
        s32 level, diff, coop;
        save_data *sv;

        if (s[0] == '\0' || s[0] == ';')
        {
            continue;
        }
        if (s[0] == '[')
        {
            int n;

            folder = (sscanf(s, "[folder%d]", &n) == 1 && n >= 1 && n <= SAVE_FOLDERS) ? n - 1 : -1;
            continue;
        }
        if (folder < 0 || (eq = strchr(s, '=')) == NULL)
        {
            continue;
        }
        *eq = '\0';
        key = trim(s);
        val = trim(eq + 1);
        sv = &saves[folder];
        if (strcmp(key, "bond") == 0)
        {
            fileSetSelectedBond(sv, (s32) strtol(val, NULL, 0) & 3);
        }
        else if (strcmp(key, "flag_007") == 0)
        {
            sv->flag_007 = (u8) strtol(val, NULL, 0);
        }
        else if (strcmp(key, "music_vol") == 0)
        {
            sv->music_vol = (u8) strtol(val, NULL, 0);
        }
        else if (strcmp(key, "sfx_vol") == 0)
        {
            sv->sfx_vol = (u8) strtol(val, NULL, 0);
        }
        else if (strcmp(key, "options") == 0)
        {
            sv->options = (u16) strtol(val, NULL, 0);
        }
        else if (strcmp(key, "cheats") == 0)
        {
            u32 c = (u32) strtoul(val, NULL, 0);

            sv->unlocked_cheats_1 = (u8) c;
            sv->unlocked_cheats_2 = (u8) (c >> 8);
            sv->unlocked_cheats_3 = (u8) (c >> 16);
        }
        else if (strcmp(key, "seed") == 0)
        {
            sSeed[folder] = (u32) strtoul(val, NULL, 0) & 0x7FFFFFFFu;
        }
        else if (parseStageKey(key, &level, &diff, &coop))
        {
            if (coop == 2)
            {
                s32 n = (s32) strtol(val, NULL, 10);

                sCs[folder][level][diff] = (u8) ((n >= 0 && n <= 99) ? n + 1 : 0);
            }
            else if (coop)
            {
                s32 n = (s32) strtol(val, NULL, 10);

                sCoop[folder][level][diff] = (u8) ((n >= 2 && n <= 4) ? n : 0);
            }
            else if (strcmp(val, "done") == 0)
            {
                sTime[folder][level][diff] = PORT_SAVE_TIME_NONE;
            }
            else
            {
                s32 t = (s32) strtol(val, NULL, 10);

                if (t > 0)
                {
                    sTime[folder][level][diff] = (u16) ((t > PORT_SAVE_TIME_MAX) ? PORT_SAVE_TIME_MAX : t);
                }
            }
        }
    }
    fclose(fp);
    for (f = 0; f < SAVE_FOLDERS; f++)
    {
        fileGenerateCRC(&saves[f].completion_bitflags, (u8 *) (&saves[f] + 1), &saves[f]);
        if (selected_bond != NULL)
        {
            selected_bond[f] = fileGetSelectedBond(&saves[f]);
        }
    }
    sActive = 1;
    sLoading = 0;
    portConLogf("ge: save: %s loaded\n", savePath(""));
    return 1;
}

void portSaveWrite(void)
{
    FILE *fp;
    s32 f, l, d;

    if (!sActive || getenv("GE_NOSAVEWRITE") != NULL)
    {
        return;   /* GE_NOSAVEWRITE: a Fair Host server shares the player's folder (netfair.c) */
    }
    {   /* a fresh install has no Data/Saves yet (libultra_shim.c eepromEnsureDir did this) */
        static const char *const dirs[] = { "Data", "Data/Saves" };
        s32 i;

        for (i = 0; i < 2; i++)
        {
            struct stat st;

            if (stat(portRootPath(dirs[i]), &st) != 0)
            {
#ifdef _WIN32
                _mkdir(portRootPath(dirs[i]));
#else
                mkdir(portRootPath(dirs[i]), 0755);
#endif
            }
        }
    }
    if ((fp = fopen(savePath(".tmp"), "w")) == NULL)
    {
        portConLogf("ge: save: cannot write %s\n", savePath(".tmp"));
        return;
    }
    fprintf(fp, "; Project Midas save (docs/port/save-file.md)\n");
    fprintf(fp, "[save]\nversion=%d\n", SAVE_VERSION);
    for (f = 0; f < SAVE_FOLDERS; f++)
    {
        save_data *sv = fileGetSaveForFoldernum(f);

        fprintf(fp, "\n[folder%d]\n", (int) f + 1);
        if (sv != NULL)
        {
            fprintf(fp, "bond=%d\n", (int) fileGetSelectedBond(sv));
            fprintf(fp, "flag_007=%d\n", (int) sv->flag_007);
            fprintf(fp, "music_vol=%d\n", (int) sv->music_vol);
            fprintf(fp, "sfx_vol=%d\n", (int) sv->sfx_vol);
            fprintf(fp, "options=0x%04x\n", (unsigned) sv->options);
            fprintf(fp, "cheats=0x%06x\n", (unsigned) (sv->unlocked_cheats_1 | (sv->unlocked_cheats_2 << 8)
                                                       | (sv->unlocked_cheats_3 << 16)));
        }
        if (sSeed[f] != 0)
        {
            fprintf(fp, "seed=0x%08x\n", (unsigned) sSeed[f]);
        }
        for (l = 0; l < SAVE_LEVELS; l++)
        {
            for (d = 0; d < SAVE_SLOTS; d++)
            {
                if (sTime[f][l][d] == PORT_SAVE_TIME_NONE)
                {
                    fprintf(fp, "%s.%s=done\n", sLevel[l], sDiff[d]);
                }
                else if (sTime[f][l][d] != 0)
                {
                    fprintf(fp, "%s.%s=%d\n", sLevel[l], sDiff[d], (int) sTime[f][l][d]);
                }
                if (sCoop[f][l][d] != 0)
                {
                    fprintf(fp, "%s.%s.coop=%d\n", sLevel[l], sDiff[d], (int) sCoop[f][l][d]);
                }
                if (sCs[f][l][d] != 0 && sTime[f][l][d] != 0 && sTime[f][l][d] != PORT_SAVE_TIME_NONE)
                {
                    fprintf(fp, "%s.%s.cs=%d\n", sLevel[l], sDiff[d], (int) sCs[f][l][d] - 1);
                }
            }
        }
    }
    if (fclose(fp) != 0)
    {
        portConLogf("ge: save: write of %s failed\n", savePath(".tmp"));
        return;
    }
    {
        char sav[1024], bak[1024], tmp[1024];

        snprintf(sav, sizeof(sav), "%s", savePath(""));
        snprintf(bak, sizeof(bak), "%s", savePath(".bak"));
        snprintf(tmp, sizeof(tmp), "%s", savePath(".tmp"));
        remove(bak);
        rename(sav, bak);   /* fails harmlessly on the first write */
        if (rename(tmp, sav) != 0)
        {
            portConLogf("ge: save: cannot replace %s\n", sav);
        }
    }
}

void portSaveImport(void)
{
    s32 f, l, d;

    sLoading = 0;
    memset(sTime, 0, sizeof(sTime));
    memset(sCoop, 0, sizeof(sCoop));
    memset(sCs, 0, sizeof(sCs));
    for (f = 0; f < SAVE_FOLDERS; f++)
    {
        save_data *sv = fileGetSaveForFoldernum(f);

        if (sv == NULL)
        {
            continue;
        }
        for (l = 0; l < SAVE_LEVELS; l++)
        {
            for (d = 0; d < SAVE_DIFFS; d++)
            {
                /* sActive is still 0, so this reads the packed EEPROM time;
                 * 0x3FF was the cap and the "completed, no time" mark alike,
                 * and the briefing showed it as no time, so it stays that */
                s32 t = fileGetSaveStageDifficultyTime(sv, l, d);

                sTime[f][l][d] = (t == 0) ? 0 : (t >= 0x3FF) ? PORT_SAVE_TIME_NONE : (u16) t;
            }
        }
    }
    sActive = 1;
    portSaveWrite();
    portConLogf("ge: save: imported eeprom.bin into %s\n", savePath(""));
}

s32 portSaveTimeGet(s32 folder, s32 level, s32 diff)
{
    if (!saveSlotOk(folder, level, diff, SAVE_DIFFS))
    {
        return 0;
    }
    return sTime[folder][level][diff];
}

void portSaveTimeSet(s32 folder, s32 level, s32 diff, s32 seconds)
{
    if (!saveSlotOk(folder, level, diff, SAVE_DIFFS))
    {
        return;
    }
    if (sTime[folder][level][diff] != (u16) seconds)
    {
        sCs[folder][level][diff] = 0;   /* the hundredths belonged to the old time */
    }
    sTime[folder][level][diff] = (u16) seconds;
}

/** file.c, after the mission's time was recorded: keep its hundredths when the
 *  best time in seconds is this run's and they beat (or are) the first known.
 *  `ticks` is getMissiontimer() (60 a second). */
void portSaveCentisRecord(s32 folder, s32 level, s32 diff, s32 ticks)
{
    s32 secs, cs;

    if (!sActive || !saveSlotOk(folder, level, diff, SAVE_DIFFS) || ticks <= 0)
    {
        return;
    }
    secs = ticks / 60;
    cs = ((ticks % 60) * 100) / 60;
    if (sTime[folder][level][diff] == (u16) secs
        && (sCs[folder][level][diff] == 0 || cs + 1 < sCs[folder][level][diff]))
    {
        sCs[folder][level][diff] = (u8) (cs + 1);
        portSaveWrite();
    }
}

/** A best time as display text ("01:33", or "01:33.45" with [display]
 *  best_time_hundredths on and the hundredths known); 0 = none to show. The
 *  difficulty screen and the briefing (front.c). */
s32 portBestTimeText(s32 folder, s32 level, s32 diff, char *out, s32 n)
{
    extern s32 portBestTimeHundredths(void);   /* video.c; weak 0 */

    return portBestTimeTextCs(folder, level, diff, out, n, portBestTimeHundredths());
}

/** The same, with the hundredths shown whenever they are known when `cs` is
 *  set (the difficulty screen always shows them, Murk 2026-11-01). */
static s32 slotTimeText(s32 folder, s32 level, s32 diff, char *out, s32 n, s32 cs);

s32 portBestTimeTextCs(s32 folder, s32 level, s32 diff, char *out, s32 n, s32 cs)
{
    if (diff < 0 || diff >= SAVE_DIFFS)
    {
        return 0;
    }
    return slotTimeText(folder, level, diff, out, n, cs);
}

/* the same for any slot, the presets' included */
static s32 slotTimeText(s32 folder, s32 level, s32 diff, char *out, s32 n, s32 cs)
{
    s32 t;

    if (!saveSlotOk(folder, level, diff, SAVE_SLOTS) || out == NULL || n <= 0)
    {
        return 0;
    }
    t = sTime[folder][level][diff];
    if (!sActive || t == 0 || t == PORT_SAVE_TIME_NONE || t > PORT_SAVE_TIME_MAX)
    {
        return 0;
    }
    if (cs && sCs[folder][level][diff] != 0)
    {
        snprintf(out, (size_t) n, "%02d:%02d.%02d", t / 60, t % 60, (int) sCs[folder][level][diff] - 1);
    }
    else
    {
        snprintf(out, (size_t) n, "%02d:%02d", t / 60, t % 60);
    }
    return 1;
}

void portSaveFolderErase(s32 folder)
{
    if (folder >= 0 && folder < SAVE_FOLDERS)
    {
        memset(sTime[folder], 0, sizeof(sTime[folder]));
        memset(sCoop[folder], 0, sizeof(sCoop[folder]));
        memset(sCs[folder], 0, sizeof(sCs[folder]));
        sSeed[folder] = saveNewSeed(folder);   /* erased or created: a new file, its own seed */
        portSaveWrite();
    }
}

void portSaveFolderCopy(s32 from, s32 to)
{
    if (from >= 0 && from < SAVE_FOLDERS && to >= 0 && to < SAVE_FOLDERS && from != to)
    {
        memcpy(sTime[to], sTime[from], sizeof(sTime[to]));
        memcpy(sCoop[to], sCoop[from], sizeof(sCoop[to]));
        memcpy(sCs[to], sCs[from], sizeof(sCs[to]));
        sSeed[to] = sSeed[from];   /* a copy is the same campaign */
        portSaveWrite();
    }
}

/** A Co-Op mission was completed with this many players (file.c). */
void portCoopTicksRecord(s32 folder, s32 mission, s32 difficulty, s32 players)
{
    if (!saveSlotOk(folder, mission, difficulty, SAVE_DIFFS) || players < 2 || players > 4)
    {
        return;
    }
    if (players > sCoop[folder][mission][difficulty])
    {
        sCoop[folder][mission][difficulty] = (u8) players;
        portSaveWrite();
        portConLogf("ge: save: folder %d mission %d difficulty %d beaten with %d players\n",
                    (int) folder + 1, (int) mission, (int) difficulty, (int) players);
    }
}

/* ---- LICENSE TO KILL / DLTK (docs/port/difficulty-presets.md) -------------
 * The presets are 007 with fixed sliders (front.c portDifficultyPreset), so
 * they never take a DIFFICULTY value; they keep their own tick and best time
 * here in slots 3 (ltk) and 4 (dltk). `preset` is 1 LTK, 2 DLTK. */
static s32 presetSlot(s32 folder, s32 level, s32 preset)
{
    if (!saveSlotOk(folder, level, 0, SAVE_SLOTS)
        || preset < PORT_SAVE_PRESET_LTK || preset > PORT_SAVE_PRESET_DLTK)
    {
        return -1;
    }
    return SAVE_DIFFS + preset - 1;
}

/** file.c end_of_mission_briefing: a preset run was won in `ticks` (60 a
 *  second). Keeps the best whole seconds and their hundredths. */
void portPresetRecord(s32 folder, s32 level, s32 preset, s32 ticks)
{
    s32 d = presetSlot(folder, level, preset);
    s32 secs, cs, old;

    if (!sActive || d < 0 || ticks < 0)
    {
        return;
    }
    secs = ticks / 60;
    cs = ((ticks % 60) * 100) / 60;
    if (secs < 1)
    {
        secs = 1;   /* 0 is "not completed" */
        cs = 0;
    }
    if (secs > PORT_SAVE_TIME_MAX)
    {
        secs = PORT_SAVE_TIME_MAX;
        cs = 99;
    }
    old = sTime[folder][level][d];
    if (old == 0 || old == PORT_SAVE_TIME_NONE || secs < old)
    {
        sTime[folder][level][d] = (u16) secs;
        sCs[folder][level][d] = (u8) (cs + 1);
    }
    else if (secs == old && (sCs[folder][level][d] == 0 || cs + 1 < sCs[folder][level][d]))
    {
        sCs[folder][level][d] = (u8) (cs + 1);
    }
    else
    {
        return;
    }
    portSaveWrite();
    portConLogf("ge: save: folder %d mission %d %s best %d.%02d s\n", (int) folder + 1, (int) level,
                sDiff[d], (int) sTime[folder][level][d], (int) sCs[folder][level][d] - 1);
}

/** The preset's best time in seconds, 0 = never beaten. */
s32 portPresetTimeGet(s32 folder, s32 level, s32 preset)
{
    s32 d = presetSlot(folder, level, preset);

    return (d < 0) ? 0 : sTime[folder][level][d];
}

/** The preset's best time as text, as portBestTimeTextCs. */
s32 portPresetTimeText(s32 folder, s32 level, s32 preset, char *out, s32 n, s32 cs)
{
    s32 d = presetSlot(folder, level, preset);

    return (d < 0) ? 0 : slotTimeText(folder, level, d, out, n, cs);
}
