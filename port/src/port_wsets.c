/**
 * port_wsets.c - custom multiplayer weapon sets saved on disk
 * (docs/port/mp-player-options.md, "Custom weapon sets").
 *
 *     Data/WeaponSets/<NAME>.gewset   (sets in the old ./WeaponSets are moved here)
 *
 *     [weaponset]
 *     name=SNIPERS ONLY
 *     version=1
 *     slot1=17                     ; ITEM_IDS, slot 1 = weakest, 8 = strongest
 *     ...
 *     slot8=26
 *
 * A slot stores only the weapon: mp_weapon.c copies the rest of the slot from
 * the first of Rare's sets that has that weapon. A missing slot reads as
 * Slappers, unknown keys are ignored, and the version must be bumped on any
 * layout change. Sets are shared by all players, not stored per profile.
 *
 * Related code: front.c's Weapons pick screen (the CUSTOM tab, set list and
 * editor) and mp_weapon.c (PORT_MP_WEAPONSET_CUSTOM).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ultra64.h>
#include <bondconstants.h>   /* ITEM_UNARMED - the real enum, not a copy */
#include "port_namelist.h"   /* the list, names and deletion (shared with port_mpsettings.c) */

#define WSET_DIR      "Data/WeaponSets"   /* formerly ./WeaponSets; old sets are moved here */
#define WSET_DIR_OLD  "WeaponSets"
#define WSET_EXT      ".gewset"
#define WSET_VERSION  1

extern void portConLogf(const char *fmt, ...);         /* port_console.c */
extern s32 portDataMigrate(const char *olddir, const char *newdir, const char *ext1, const char *ext2);   /* port_profiles.c */

static struct portnamelist sList = { WSET_DIR, WSET_EXT, "wsets", "sets", -1 };

/* sets saved under the old ./WeaponSets folder move into Data/WeaponSets */
static void wsetMigrate(void)
{
    static s32 done;

    if (!done)
    {
        done = 1;
        portDataMigrate(WSET_DIR_OLD, WSET_DIR, WSET_EXT, NULL);
    }
}

void portWsetRescan(void)
{
    wsetMigrate();
    portNameListRescan(&sList);
}

s32 portWsetCount(void)
{
    if (sList.count < 0)
    {
        portWsetRescan();
    }
    return sList.count;
}

const char *portWsetName(s32 i)
{
    return (i >= 0 && i < portWsetCount()) ? sList.names[i] : "";
}

s32 portWsetFull(void)
{
    return portWsetCount() >= PORT_NAMELIST_MAX;
}

const char *portWsetCurrent(void)
{
    return sList.current;
}

void portWsetSetCurrent(const char *name)
{
    portNameListSetCurrent(&sList, name);
}

/* A name a file can carry (portNameClean); 0 = nothing usable left. */
s32 portWsetCleanName(const char *in, char *out, s32 n)
{
    return portNameClean(in, out, n);
}

/* 1 = read; a missing slot is Slappers (ITEM_UNARMED) */
s32 portWsetLoad(const char *name, s32 items[8])
{
    char line[128];
    FILE *f;
    s32 k;

    for (k = 0; k < 8; k++)
    {
        items[k] = ITEM_UNARMED;
    }
    f = fopen(portNameListPath(&sList, name), "r");
    if (f == NULL)
    {
        return 0;
    }
    while (fgets(line, sizeof(line), f) != NULL)
    {
        if (strncmp(line, "slot", 4) == 0 && line[4] >= '1' && line[4] <= '8' && line[5] == '=')
        {
            items[line[4] - '1'] = (s32) strtol(line + 6, NULL, 10);
        }
    }
    fclose(f);
    return 1;
}

/* 1 = written */
s32 portWsetSave(const char *name, const s32 items[8])
{
    FILE *f;
    s32 k;

    portNameListEnsureDir(&sList);
    f = fopen(portNameListPath(&sList, name), "w");
    if (f == NULL)
    {
        portConLogf("ge: wsets: cannot write %s\n", portNameListPath(&sList, name));
        return 0;
    }
    fprintf(f, "[weaponset]\n");
    fprintf(f, "name=%s\n", name);
    fprintf(f, "version=%d\n", WSET_VERSION);
    for (k = 0; k < 8; k++)
    {
        fprintf(f, "slot%d=%d\n", (int) k + 1, (int) items[k]);
    }
    fclose(f);
    portNameListChanged(&sList);
    return 1;
}

s32 portWsetDelete(const char *name)
{
    return portNameListDelete(&sList, name);
}
