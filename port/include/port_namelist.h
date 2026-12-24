/**
 * port_namelist.h - a folder of named files shown as a list: the saved match
 * settings (port_mpsettings.c) and the custom weapon sets (port_wsets.c).
 * One file per name, <dir>/<NAME><ext>; the list is the alphabetically first
 * PORT_NAMELIST_MAX names, rescanned after every write or delete.
 */
#ifndef PORT_NAMELIST_H
#define PORT_NAMELIST_H

#include <ultra64.h>

#define PORT_NAMELIST_MAX      50   /* most names listed (the drop-downs scroll) */
#define PORT_NAMELIST_NAME_MAX 24

struct portnamelist {
    const char *dir;    /* exe-relative folder, e.g. "Data/WeaponSets" */
    const char *ext;    /* e.g. ".gewset" */
    const char *tag;    /* log prefix, e.g. "wsets" */
    const char *noun;   /* what the files are, plural, for the log: "sets" */
    s32 count;          /* -1 = not scanned yet: initialise to -1 */
    char current[PORT_NAMELIST_NAME_MAX];   /* the one in force ("" = none) */
    char names[PORT_NAMELIST_MAX][PORT_NAMELIST_NAME_MAX];
};

/* A name a file can carry: trimmed, none of \ / : * ? " < > |, not a device
 * name (CON, NUL...). 0 = nothing usable left. Profiles use it too. */
s32 portNameClean(const char *in, char *out, s32 n);

const char *portNameListPath(const struct portnamelist *l, const char *name);
void portNameListEnsureDir(const struct portnamelist *l);
void portNameListRescan(struct portnamelist *l);
s32 portNameListCount(struct portnamelist *l);
const char *portNameListName(struct portnamelist *l, s32 i);
void portNameListSetCurrent(struct portnamelist *l, const char *name);
void portNameListChanged(struct portnamelist *l);   /* a file was written: rescan on next use */
s32 portNameListDelete(struct portnamelist *l, const char *name);

#endif /* PORT_NAMELIST_H */
