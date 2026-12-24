/**
 * romdata_internal.h - romdata.c's includes and limits, the loaded image's
 * state, and its path / file helpers. The public API is romdata.h.
 */
#ifndef ROMDATA_INTERNAL_H
#define ROMDATA_INTERNAL_H

#ifndef _WIN32
/* 32-bit ELF (linux/deck) on a filesystem with 64-bit inodes (WSL drvfs,
 * btrfs, NTFS mounts): plain stat() fails with EOVERFLOW and Data looked
 * missing AND empty in the first Linux smoke. Must precede every include. */
#define _FILE_OFFSET_BITS 64
#endif
#include <stdio.h>
#include "port_util.h"
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <errno.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <dirent.h>
#include <time.h>   /* clock(): the cart hash's cost in the log */
/* include/string.h shadows libc's and has no strrchr: undeclared, it would
 * be implicit int and cut the pointer to 32 bits on x64 */
extern char *strrchr(const char *, int);
#ifdef _WIN32
#include <direct.h> /* _mkdir */
#endif
#include <ultra64.h>
#include "port_video.h"
#include "port_sched.h"
#include "port_host.h"
#include "decompress.h" /* decompressdata: the game's own 1172 inflater */
#include "ob.h"         /* fileentry / resource_lookup_data_entry: the compiled file table */
#include "image.h"      /* g_Textures / PORT_TEXTURES_MAX: the texture directory */
#include "assets/obseg/file_resource_id_enums.h" /* OBJ_INDEX_MAX */
#include "romdata.h"
#include "../generated/romseg_list.h"

/* port_console.c: same output as the fprintf(stderr, ...) this replaced,
 * plus a silent copy in the tilde console ring (spec section 7). */
extern void portConLogf(const char *fmt, ...);

/* include/PR/os.h #undef's errno (an OSMesg field carries that name);
 * this is libc's own expansion, brought back under a port name */
#ifdef _WIN32
#define port_errno (*_errno())
#else
#define port_errno (*__errno_location())
#endif

extern void portRomdataSegsApply(void);             /* segments.c: point segment consumers at
                                                     * the ROM */

/* ---- the US cart, first-hand (docs/port/rom-asset-loading.md section 1) */
#define ROMDATA_ROM_SIZE        0xC00000u   /* 12,582,912: a stock cart */
#define ROMDATA_ROM_MAX         (64u << 20) /* sanity cap for a "ROM" */
#define ROMDATA_CDATA_ROMOFS    0x21990u    /* _cdataSegmentRomStart, 1172 blob */
#define ROMDATA_CDATA_SIZE      0x3C550u    /* inflates to 247,120 bytes */
#define ROMDATA_CDATA_ALLOC     (1u << 20)  /* the inflater has no output bound */
#define ROMDATA_CDATA_VADDR     0x80020D90u /* where the N64 loads it */
#define ROMDATA_FILETABLE_OFS   0x252C4u    /* file_resource_table[] in cdata (RAM 0x80046054) */
#define ROMDATA_FILEENTRY_SIZE  12          /* {s32 index; char *filename; u8 *hw_address;} BE */
#define ROMDATA_MAX_FILES       2048        /* 727 + headroom for the mod new-file arm */
#define ROMDATA_STOCK_CRC1      0xDCBC50D1u /* GoldenEye 007 (U) header CRCs */
#define ROMDATA_STOCK_CRC2      0x09FD1AA3u
#define ROMDATA_STOCK_CRC32     0xB6330846u /* zlib crc32 of the whole stock (U) image */

#ifdef _WIN32
#define PATHSEP "\\"
#else
#define PATHSEP "/"
#endif
#define ROMDATA_DATA_DIR "Data"

#define ROMDATA_LIST_MAX 1024

enum romorder { ORDER_UNKNOWN = 0, ORDER_Z64, ORDER_V64, ORDER_N64 };


/* ---- romdata.c: the image that is loaded ---- */
extern u8 *sRom;                 /* normalised z64 bytes */
extern u32 sRomSize;
extern u32 sRomCrc32;            /* the cart's online identity */

/* ---- romdata.c: paths, files, byte order, patches ---- */
int romdataStat(const char *path, struct stat *st);
int romdataIsFile(const char *path);
void romdataEnsureDir(const char *name);
int romdataListDir(const char *dirpath, int wantdirs, char names[][256], int max);
char *romdataTrim(char *s);
enum romorder romdataDetectOrder(const u8 *p);
void romdataNormalise(u8 *rom, u32 size, enum romorder order);
u32 romdataCrc32(const u8 *p, u32 n);
u8 *romdataReadWhole(const char *path, long *len);


#endif /* ROMDATA_INTERNAL_H */
