#ifndef _PORT_CARTCODE_H_
#define _PORT_CARTCODE_H_

#include <ultra64.h>

/* the loaded cart's code words by N64 address (port/src/cartcode.c) */
u32 portCartCodeCartWord(u32 vaddr);
u32 portCartCodeStockWord(u32 vaddr);
s32 portCartCodeWordsChanged(u32 vaddr, u32 len);
#endif
