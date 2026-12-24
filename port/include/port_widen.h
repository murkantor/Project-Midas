/**
 * port_widen.h - 64-bit host-layout copies of file-overlay records.
 *
 * The ROM-file passes (romfile_*.c) produce the N64 image layout, which is
 * also the 32-bit build's struct layout. A 64-bit build lays the pointer-
 * bearing structs out differently, so its loaders copy every such record into
 * a host-layout block with the generated maps in port/generated/layout64.h
 * (scripts/port/gen_layout64.py). Pointer slots get the record's 32-bit word
 * zero-extended, then the loader resolves the ones that are file offsets.
 * See docs/port/sdl3-x64-migration.md section 1.6.
 *
 * Everything here compiles away on a 32-bit build.
 */
#ifndef PORT_WIDEN_H
#define PORT_WIDEN_H

#include <stdint.h>

#if UINTPTR_MAX > 0xFFFFFFFFu
#define PORT_WIDEN 1
#else
#define PORT_WIDEN 0
#endif

#if PORT_WIDEN
#include "../generated/layout64.h"

/* copy one N64-layout record (size32 bytes at src) into the zeroed host
 * record (size64 bytes at dst); only the first `avail` source bytes are
 * copied when the file's record is shorter than the struct */
void portWidenCopy(void *dst, const void *src, const struct portLayout *L, unsigned avail);

/* A pinned block for a file's host-layout records, reused on every reload of
 * the same file (tag + key), so stage reloads do not grow the high arena.
 * Returns zeroed memory, 16-byte aligned, or exits (the arena allocator
 * already logged why). */
void *portWidenAlloc(unsigned tag, unsigned key, unsigned size, const char *what);

/* The same for a converted display list (PORT_WIDEN_TAG_GDL), which the render thread reads up to two
 * frames behind this one: `hash` is the source list's. The block this key already has comes back as it
 * is when the hash is the same (*same = 1: nothing to convert); otherwise the old block is left alone
 * until no frame can still draw it, and the new list gets another one (zeroed, *same = 0). */
void *portWidenAllocGdl(unsigned key, unsigned size, unsigned long long hash, int *same);

#define PORT_WIDEN_TAG_MODEL 1
#define PORT_WIDEN_TAG_SETUP 2
#define PORT_WIDEN_TAG_BG    3
#define PORT_WIDEN_TAG_STAN  4
#define PORT_WIDEN_TAG_GDL   5   /* a model node's converted display list (objecthandler_2.c), keyed by the list's address in the image */
#endif

/* A memp bank [lo, hi) was reset: the model, display-list and stan blocks keyed
 * by an image in it are dead, so put them on the free list for the next load. Exists on
 * every build (a no-op on 32-bit) so memp.c can call it unconditionally. */
void portWidenReleaseRange(const void *lo, const void *hi);

#endif
