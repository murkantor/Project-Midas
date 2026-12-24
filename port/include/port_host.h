/**
 * port_host.h - process-level services: the exe's folder and logs (main.c), soft reset, relaunch, crash reports
 *
 * Every function here is defined in the file named above its block, which
 * includes this header, so a prototype cannot drift from its definition. The
 * weak / headless stand-ins include it too.
 */
#ifndef PORT_HOST_H
#define PORT_HOST_H

#include <stdio.h>
#include <ultra64.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---- main.c ---- */
void ge_dbg_vec(const char *tag, const float *v, int n);
void ge_dbg_gfxdump(const char *tag, void *gdl, int count);
const char *portRootPath(const char *name);
FILE *portRootFopen(const char *name, const char *mode);
const char *portLogPath(const char *name);
void portSoftResetJump(void);

/* ---- softreset.c ---- */
const char *portSoftResetWhyNot(void);
s32 portSoftResetAvailable(void);
void portSoftResetBoot(void);
s32 portSoftResetRequest(void);
s32 portSoftResetPending(void);
void portSoftResetPoint(void);
void portSoftResetRestore(void);
void portSoftResetCheckpoint(s32 afterReset);

/* ---- crash_handlers.c ---- */
void portExitArm(void);

/* ---- crash_report.c ---- */
void portCrashCaptureLine(const char *line);
void portCrashSetDirectLog(const char *path);
const char *portCrashSymbolize(uintptr_t addr);
const char *portCrashLevelName(int id);
const char *portCrashDifficultyName(int d);
FILE *portCrashReportFile(void);
void portCrashExplainAccess(int access, uintptr_t addr);
void portCrashExplainText(const char *text);
void portCrashReportFinish(void);

/* ---- crash_handlers.c ---- */
void portCrashHandlersArm(void);

#ifdef __cplusplus
}
#endif

#endif /* PORT_HOST_H */
