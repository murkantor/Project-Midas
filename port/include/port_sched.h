/**
 * port_sched.h - the fake scheduler, the pump and its clocks (pcsched.c), the hitch log
 *
 * Every function here is defined in the file named above its block, which
 * includes this header, so a prototype cannot drift from its definition. The
 * weak / headless stand-ins include it too.
 */
#ifndef PORT_SCHED_H
#define PORT_SCHED_H

#include <stdio.h>
#include <ultra64.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---- pcsched.c ---- */
void portAllocHighReserve(void);
void portAllocHighSetMark(void);
void *portAllocHighReleaseToMark(void);
s32 portAllocHighIsReleased(const void *p);
s32 portAllocHighContains(const void *p);
void *portAllocHigh(u32 size);
void *portAllocHighDedicated(u32 size);
void portFreeHighDedicated(void *p, u32 size);
unsigned long long portNowNs(void);
unsigned long long portProfNow(void);
void *portGetMempArena(u32 *outsize);
void portSchedSoftReset(void);
void portTickSleepCounts(u32 counts);
void portPumpEvents(void);

/* ---- hitchlog.c ---- */
void portHitchNote(int cat, unsigned long long us);
void portHitchSimSpan(unsigned long long us);

#ifdef __cplusplus
}
#endif

#endif /* PORT_SCHED_H */
