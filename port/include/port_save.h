/* port_save.h - the PC save, Data/Saves/midas.sav (port_save.c, docs/port/save-file.md) */
#ifndef PORT_SAVE_H
#define PORT_SAVE_H

#include <ultra64.h>

#define PORT_SAVE_TIME_MAX 3599     /* 59:59, the longest best time kept */
#define PORT_SAVE_TIME_NONE 0xFFFF  /* completed with no time to show */

struct save_data;

s32 portSaveActive(void);                       /* midas.sav is the save */
s32 portSaveOwnsWrites(void);                   /* nothing goes to eeprom.bin */
void portSaveBeginImport(void);                 /* file2.c reads eeprom.bin once for the import */
s32 portSaveLoad(struct save_data *saves, s32 *selected_bond);
void portSaveImport(void);
void portSaveWrite(void);
s32 portSaveTimeGet(s32 folder, s32 level, s32 diff);
void portSaveTimeSet(s32 folder, s32 level, s32 diff, s32 seconds);
void portSaveCentisRecord(s32 folder, s32 level, s32 diff, s32 ticks);   /* the run's hundredths */
s32 portBestTimeText(s32 folder, s32 level, s32 diff, char *out, s32 n); /* "mm:ss" / "mm:ss.cc", 0 = none */
s32 portBestTimeTextCs(s32 folder, s32 level, s32 diff, char *out, s32 n, s32 cs); /* cs: hundredths when known */
void portSaveFolderErase(s32 folder);
void portSaveFolderCopy(s32 from, s32 to);
void portCoopTicksRecord(s32 folder, s32 mission, s32 difficulty, s32 players);

/* LICENSE TO KILL / DLTK: 007 with fixed sliders, not a DIFFICULTY (front.c
 * portDifficultyPreset, docs/port/difficulty-presets.md) */
#define PORT_SAVE_PRESET_LTK  1
#define PORT_SAVE_PRESET_DLTK 2
void portPresetRecord(s32 folder, s32 level, s32 preset, s32 ticks);
s32 portPresetTimeGet(s32 folder, s32 level, s32 preset);   /* seconds, 0 = never beaten */
s32 portPresetTimeText(s32 folder, s32 level, s32 preset, char *out, s32 n, s32 cs);

#endif
