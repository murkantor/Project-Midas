#ifndef _VTXSTORE_H_
#define _VTXSTORE_H_
#include <ultra64.h>

void sub_GAME_7F09B820(void);
void sub_GAME_7F09BBBC(void);
#include <stdint.h>
/* PORT: the buffer comes back as a pointer (an s32 return truncated it on
 * 64-bit - harmless only while every arena sits below 2 GB), and arg2 (the
 * owning object, compared to merge identical buffers) is pointer-sized */
Vertex *vtxstore_allocate(s32 arg0, s32 type, uintptr_t arg2, s32 arg3);
void sub_GAME_7F09C044(Vertex* arg0);

#endif
