/**
 * romdata_cdata.h - serving COMPILED DATA TABLES from the ROM's data segment.
 *
 * The cart's "21990" cdata blob (inflated to N64 RAM 0x80020D90 by
 * romdata.c) is GE's whole .data segment: besides the file directory it
 * holds every compiled table the game reaches by a fixed symbol address -
 * weapon stats, ammo limits, gun records, fog, MP weapon sets, ... A mod
 * that edits those (a Setup Editor "weapon stats" change, a GEMod ammo
 * tweak) changes the ROM's copy; the port used to keep playing with the
 * compiled-in stock table.
 *
 * This is the one generic mechanism for all of them (docs/port/romdata.md
 * §12e): a table is described by its N64 address, the host symbol, the
 * element size and count, and a FIELD MAP - the byte offset and width of
 * every scalar in one element. Listed fields are read big-endian from the
 * ROM's copy and written native over the compiled table. Anything NOT in
 * the map (host pointers, padding) keeps its compiled value, so a struct
 * with pointers into the exe is safe to serve field by field.
 *
 * Rules: the cart side is the N64 layout (= i686's for every 4/2/1-byte-
 * typed struct; a struct holding an f64 does NOT match, IDO aligns it to
 * 8). The HOST side has its own offsets and element size: on x64 every
 * pointer is 8 bytes and moves what follows it (a {u16; ptr} element is 8
 * bytes on the cart, 16 in the exe), so cart reads use the N64 offset and
 * stride, host writes the host ones - never one for both. Validate a new
 * map on the STOCK cart first, on both widths: the log line must say
 * "identical to the compiled table"; any DIFFERS on stock is a wrong
 * offset, not a stock/port difference.
 */
#ifndef PORT_ROMDATA_CDATA_H
#define PORT_ROMDATA_CDATA_H

#include <ultra64.h>
#include "platform_info.h"

/* a host-side offset or size as (32-bit build, 64-bit build) - the
 * generated header (gen_cdata_maps.py) writes both from the two builds'
 * DWARF; a hand-written map uses offsetof/sizeof instead */
#if IS_64_BIT
#define CDATA_HOST(i686, x64) (x64)
#else
#define CDATA_HOST(i686, x64) (i686)
#endif

/* one scalar field of an element: the cart's (N64) byte offset, width
 * 1/2/4, and the byte offset of the same member in the HOST struct */
struct cdataField {
    u16 off;
    u8 width;
    u16 hoff;
};

/* GE_CDATA=0 keeps every compiled table (the A/B knob); also 0 when no
 * ROM is served. */
s32 romdataCdataEnabled(void);

/* GE_ROMDBG=1: per-table lines even when identical, per-field detail */
s32 romdataCdataVerbose(void);

/* 1: romdataCdataServe prints no summary line (the caller prints its
 * own) but still labels the per-field detail lines with `name` */
void romdataCdataQuietSummary(s32 quiet);

/* a big-endian u32 at an N64 data address; 0 when it is outside the
 * served cdata (or serving is off). For following pointers between
 * tables (gun records -> weapon stats). */
u32 romdataCdataReadU32(u32 vaddr);

/* Serve `count` elements whose N64 copy starts at `vaddr` (cart stride
 * `elemSize`) onto `host` (host stride `hostSize` - the host struct's
 * sizeof), converting the fields in `map` (cart offset -> host offset).
 * Returns the number of fields whose value differed from the compiled
 * table, or -1 when the range is not inside cdata (nothing written,
 * logged). `name` != NULL logs one summary line per call; NULL is silent
 * (the caller sums and logs). */
s32 romdataCdataServe(const char *name, u32 vaddr, void *host, u32 elemSize, u32 hostSize, u32 count,
                      const struct cdataField *map, u32 nmap);

/* Pristine copies (host structs of up to 64 bytes, saved before the first
 * serve): for a consumer that falls back to COMPILED data and needs the
 * compiled struct with it - objecthandler_2.c's model fallback takes the
 * compiled model blob, whose layout the compiled ModelFileHeader counts
 * describe, not the mod's. romdataCdataPristine returns NULL when the
 * struct was never served. Restore copies the whole saved struct back. */
void romdataCdataKeepPristine(const void *host, u32 size);
const u8 *romdataCdataPristine(const void *host, u32 *size);
s32 romdataCdataRestorePristine(void *host);
/* a struct COPY (gun.c copies the weapon header into the player before
 * loading it) is looked up by its own address: register it as an alias of
 * the original right after the copy, else the copy has no pristine and a
 * fallback mixes the mod's counts with the compiled blob (the DD44 crash) */
void romdataCdataAliasPristine(const void *copy, const void *original);

#endif
