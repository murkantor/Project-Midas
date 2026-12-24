/**
 * port_options.h - the Port Options rows the in-game menus and the console show.
 *
 * Every non-static function of port/src/port_options.c. Include this instead of
 * writing an extern at the call site, so a signature change is a compile
 * error and not a silent mismatch (the build runs with -w).
 */
#ifndef PORT_OPTIONS_H
#define PORT_OPTIONS_H


#include <ultra64.h>

s32 portOptCount(void);
s32 portOptCategoryCount(void);
s32 portOptCategoryOf(s32 i);
const char *portOptCategoryLabel(s32 cat);
const char *portOptLabel(s32 i);
s32 portOptAvailable(s32 i);
s32 portOnlineTestBuild(void);   /* GE_ONLINE_TEST: an open test build */
s32 portOptIsToggle(s32 i);
s32 portOptToggleShownOn(s32 i);   /* reads on (drawn red), whatever is stored */
s32 portOptGet(s32 i);
const char *portOptValueText(s32 i);
void portOptStep(s32 i, s32 dir);
void portOptSave(void);
s32 portOptFind(const char *key);
const char *portOptKey(s32 i);
const char *portOptSection(s32 i);
s32 portOptValueIni(s32 i, char *buf, s32 n);
s32 portOptRangeText(s32 i, char *buf, s32 n);
s32 portOptSetIni(s32 i, const char *text);
s32 portOptIsRanged(s32 i);
void portOptSaveHold(s32 on);
s32 portOptValueCount(s32 i);
const char *portOptValueTextAt(s32 i, s32 idx);
s32 portOptValueIndex(s32 i);
s32 portOptValueIndexNear(s32 i, s32 dir);
s32 portOptIndexOfValue(s32 i, s32 v);
s32 portOptSetIndex(s32 i, s32 idx);
s32 portOptSetValue(s32 i, s32 v);
void portOptCaptureDefaults(void);
void portOptResetDefaults(void);
s32 portOptSetValueQuiet(s32 i, s32 v);
s32 portClassicCount(void);
const char *portClassicKey(s32 i);
s32 portClassicVal(s32 i);
s32 portClassicPartOn(s32 i);
s32 portClassicOwns(const char *key);
void portClassicSetLive(s32 on);
void portClassicToggle(void);


#endif /* PORT_OPTIONS_H */
