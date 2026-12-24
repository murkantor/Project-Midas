/**
 * port_mpsettings.c - saved multiplayer match settings
 * (docs/port/mp-player-options.md, "Load / Save Settings").
 *
 *     Data/MatchSettings/<NAME>.gemp
 *
 *     [mpsettings]
 *     name=QUICK DUEL
 *     version=1
 *     scenario=0    ; MPSCENARIOS: 0 Normal .. 4 License to Kill
 *     level=3       ; multi_stage_setups index
 *     time=5        ; minutes, 0 = no time limit
 *     ...
 *     [gameplay]
 *     mp_friendly_fire=0
 *     ...
 *
 * This file only lists, reads, writes and deletes them; front.c builds and
 * reads the text (portMpSetSave / portMpSetApply), so a key added there needs
 * nothing here. A missing key keeps the setting in force and unknown keys are
 * ignored; bump the version on any change of meaning. Settings are shared by
 * all players. The list, names and deletion follow port_wsets.c, and names are
 * cleaned by portWsetCleanName.
 *
 * BUILT IN (Murk 2026-12-13: "remove the You Only Live Twice scenario and make
 * it an in built saved preset that a player can load"): the list's first name
 * is YOU ONLY LIVE TWICE, which is no file - its text is kBuiltIn below (Normal,
 * two lives, no time or kill limit: what the scenario was). It cannot be saved
 * over or deleted, and a file of that name is not listed.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ultra64.h>
#include "port_namelist.h"   /* the list, names and deletion (shared with port_wsets.c) */

extern void portConLogf(const char *fmt, ...);         /* port_console.c */

static struct portnamelist sList = { "Data/MatchSettings", ".gemp", "mpsettings", "settings", -1 };

#define MPSET_BUILTIN_NAME "YOU ONLY LIVE TWICE"
static const char kBuiltIn[] =
    "[mpsettings]\nname=" MPSET_BUILTIN_NAME "\nversion=1\nscenario=0\ntime=0\nkills=0\nlives=2\n";

s32 portMpSetBuiltIn(const char *name)
{
    return name != NULL && strcmp(name, MPSET_BUILTIN_NAME) == 0;
}

/* the files' index of the list's row i (row 0 is the built-in one; a file of its name is passed over) */
static s32 mpsetFile(s32 i)
{
    s32 k, at = 0;

    for (k = 0; k < portNameListCount(&sList); k++)
    {
        if (portMpSetBuiltIn(portNameListName(&sList, k)))
        {
            continue;
        }
        if (++at == i)
        {
            return k;
        }
    }
    return -1;
}

void portMpSetRescan(void)
{
    portNameListRescan(&sList);
}

s32 portMpSetCount(void)
{
    s32 k, n = 1;

    for (k = 0; k < portNameListCount(&sList); k++)
    {
        n += !portMpSetBuiltIn(portNameListName(&sList, k));
    }
    return n;
}

const char *portMpSetName(s32 i)
{
    return (i == 0) ? MPSET_BUILTIN_NAME : (mpsetFile(i) >= 0) ? portNameListName(&sList, mpsetFile(i)) : "";
}

s32 portMpSetFull(void)
{
    return portNameListCount(&sList) >= PORT_NAMELIST_MAX;
}

const char *portMpSetCurrent(void)
{
    return sList.current;
}

void portMpSetSetCurrent(const char *name)
{
    portNameListSetCurrent(&sList, name);
}

/* the whole file into buf (NUL-ended); 1 = read */
s32 portMpSetRead(const char *name, char *buf, s32 size)
{
    FILE *f;
    size_t n;

    if (size <= 0)
    {
        return 0;
    }
    buf[0] = '\0';
    if (portMpSetBuiltIn(name))
    {
        snprintf(buf, (size_t) size, "%s", kBuiltIn);
        return 1;
    }
    f = fopen(portNameListPath(&sList, name), "r");
    if (f == NULL)
    {
        return 0;
    }
    n = fread(buf, 1, (size_t) size - 1, f);
    buf[n] = '\0';
    fclose(f);
    return 1;
}

/* 1 = written */
s32 portMpSetWrite(const char *name, const char *text)
{
    FILE *f;
    s32 bad;

    if (portMpSetBuiltIn(name))
    {
        return 0;
    }
    portNameListEnsureDir(&sList);
    f = fopen(portNameListPath(&sList, name), "w");
    if (f == NULL)
    {
        portConLogf("ge: mpsettings: cannot write %s\n", portNameListPath(&sList, name));
        return 0;
    }
    fputs(text, f);
    bad = ferror(f);
    if (fclose(f) != 0 || bad)
    {
        portConLogf("ge: mpsettings: cannot write %s\n", portNameListPath(&sList, name));
        return 0;
    }
    portNameListChanged(&sList);
    return 1;
}

s32 portMpSetDelete(const char *name)
{
    return portMpSetBuiltIn(name) ? 0 : portNameListDelete(&sList, name);
}
