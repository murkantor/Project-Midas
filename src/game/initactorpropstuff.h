#ifndef _INITACTORPROPSTUFF_H_
#define _INITACTORPROPSTUFF_H_

#include <ultra64.h>

void initCasingPool(void);

/* PORT: prototypes for initactorpropstuff.c functions that other files called undeclared (implicit int: a pointer/float/narrow return was garbled on 64-bit) */
void casingsInit(void);

#endif
