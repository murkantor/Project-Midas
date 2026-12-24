/**
 * romdata.h - the runtime ROM loader (port/src/romdata.c).
 *
 * The user's own GoldenEye cart image is the asset source; the exe stops
 * carrying Rare's data class by class (docs/port/rom-asset-loading.md is
 * the map, docs/port/romdata.md the implementation log). Phase A: locate,
 * validate and normalise the ROM, inflate its data segment, parse the
 * 727-entry file directory, enumerate ./Mods. Nothing consumes it yet;
 * GE_ROMDATA=0 skips it all.
 */
#ifndef PORT_ROMDATA_H
#define PORT_ROMDATA_H

#include <ultra64.h>

/* one entry of the ROM's own asset directory (file_resource_table, ob.h
 * fileentry) as parsed from the inflated cdata segment */
struct romfile {
    const char *name;    /* -> string pool inside the inflated cdata */
    u32 romofs;          /* raw ROM byte offset (hw_address) */
    u32 size;            /* next.romofs - this.romofs; 0 = alias entry */
    u8  compressed;      /* rom[romofs] == 0x11 && rom[romofs+1] == 0x72 */
};

/* where the ROM came from, for the always-on log line */
enum romsource {
    ROMSRC_NONE = 0,
    ROMSRC_ARGV,      /* argv[1]: drag-and-drop onto the exe */
    ROMSRC_ARGFLAG,   /* --rom-file <path> */
    ROMSRC_ENV,       /* GE_ROM=<path> */
    ROMSRC_INI,       /* ge.ini [data] rom= */
    ROMSRC_DATADIR,   /* first valid file in ./Data */
    ROMSRC_LEGACY,    /* repo-root baserom.u.z64 (dev convenience) */
    ROMSRC_DIALOG     /* picked in the no-ROM file dialog (then saved as [data] rom=) */
};

/* main(): find + load the ROM, parse its tables, scan ./Mods.
 * Returns 1 when a ROM is loaded and its file table parsed; 0 when the
 * game must run on the compiled-in assets (no ROM, GE_ROMDATA=0, or a
 * ROM that failed validation - every case is logged). */
s32 romdataInit(int argc, char **argv);

/* 1 when romdataInit succeeded */
s32 romdataLoaded(void);

/* the whole normalised (z64 byte order) ROM; NULL when not loaded */
const u8 *romdataRom(u32 *size);


/* the file directory: count includes index 0 (NULL sentinel) and the
 * ob/ob_end.seg bound entry, like file_entry_max */
s32 romdataFileCount(void);
const struct romfile *romdataFile(s32 index);
s32 romdataFileIndex(const char *name); /* -1 on a miss */

/* a named ROM region from port/generated/romseg_list.h (images, music,
 * ramrom, animation, fonts ...): pointer into the ROM buffer, or NULL */
const u8 *romdataSeg(const char *name, u32 *size);

/* the animation segments' host buffers (segments.c): a mod that adds
 * animations grows both (MarioCharacters: entries 0x174990, and its loader
 * romCopy's 0x40000 of data on an 8 MB console) */
#define ROMDATA_ANIM_DATA_CAP    0x40000u
#define ROMDATA_ANIM_ENTRIES_CAP 0x200000u

/* the N64 addresses of the two animation offset tables this cart's loader
 * expands (stock: animation_table_ptrs1/2 in the data segment; an ASM mod
 * moves them). 0 when not decoded - keep the compiled tables. */
void romdataAnimTables(u32 *table1, u32 *table2);

/* FILE-TABLE CLASSES (Phase C+): ob.c's PC arms return the compiled-in
 * data for every file EXCEPT the ones romdataFilesApply() has rewritten to
 * point at the ROM (hw_address = ROM bytes, rom_size = the ROM span);
 * those take the vanilla load path (romCopy + inflate into a memp bank)
 * and then romdataFilePreprocess() converts the fresh copy for the host
 * (the g_LoadType analogue: keyed by the file's class, from its name).
 * Phase C serves the text banks (L<lvl>E / L<lvl>J). */
void romdataFilesApply(void);                       /* obInit's PC arm, after the size loop */
s32 romdataFileServed(s32 index);                   /* 1 = the ROM copy, vanilla path */
const u8 *romdataFileCompiled(s32 index);             /* the pristine compiled blob a served file replaced, or NULL */
void romdataFilePreprocess(s32 index, u8 *data, u32 size); /* after load_resource */

/* video.c's ini reader: 1 when `key` belongs to [data] (so it is not
 * reported as an unknown control) */
s32 romdataIsIniKey(const char *key);


/* soft reset, same cart: serve the loaded cart into the (just restored) game
 * globals again (docs/port/soft-reset.md) */
void romdataReserve(void);


/* video.c: a dialog pick made when there was no midas.ini yet, to write as
 * [data] rom= once the fresh ini exists; NULL when there is none */
const char *romdataPendingIniRom(void);

#endif
