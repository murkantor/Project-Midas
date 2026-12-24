/**
 * video_internal.h - what the video files share with each other and nobody
 * else: video.c (settings, midas.ini, init, the frame), video_kbm.c (keyboard
 * and mouse), video_text.c (typing, dialogs) and video_thread.c (the render
 * thread). What the rest of the port calls is in port_video.h.
 */
#ifndef VIDEO_INTERNAL_H
#define VIDEO_INTERNAL_H

#include <stdio.h>
#include "port_util.h"
#include <stdlib.h>
#include <stdbool.h>
#include <ultra64.h>
#include "port_video.h"
#include "port_host.h"
#include "port_audio.h"
#include "port_textures.h"

#ifdef GE_XBOX
/* No SDL on the console: the string/keyboard/thread stand-ins live in the
 * shim, the window + renderer are the pbkit/NV2A pair (gfx_nxdk.cpp). */
#include "xbox_sdl_shim.h"
#include "../fast3d/gfx_api.h"
#include "../fast3d/gfx_nv2a.h"
#define gfx_sdl gfx_xbox_wm
#define gfx_opengl_api gfx_nv2a_api
#else
#include <SDL3/SDL.h>
/* SDL3 defines SDL_memset/SDL_memmove as the libc ones; the tree's own
 * include/string.h declares only memcpy, so declare them like it does. */
extern void *memset(void *, int, size_t);
extern void *memmove(void *, const void *, size_t);

#include "../fast3d/gfx_api.h"
#include "../fast3d/gfx_sdl.h"
#include "../fast3d/gfx_opengl.h"
#include "../fast3d/gfx_sdlgpu.h"
#endif
#include "game/frametiming.h"   /* portTickSetHz: [display] tickhz */
#include "romdata.h"            /* romdataIsIniKey: [data] keys are not "unknown controls" */

/* port_console.c: same output as the fprintf(stderr, ...) this replaced,
 * plus a silent copy in the tilde console ring (spec section 7). */
extern void portConLogf(const char *fmt, ...);
extern s32 portInputConsoleScancode(void);   /* input_pc.c: [input] console_key */

/* ---- video.c ---- */
extern bool s_VideoInitDone;
extern int s_CfgRenderThread;   /* [display] render_thread */
extern int s_CfgTickHz;         /* [display] tickhz as written */
extern int s_CfgN64Aa;          /* [display] n64_aa (Classic Mode) */
extern int s_KbdStickDown;      /* a keyboard key holds player 1's stick over */
extern int s_KbdDigX, s_KbdDigY;
extern u32 s_FrameNum;
extern int sMouseMovedLatch;
int videoIniSaveAllowed(void);
int videoSetDisplayOption(const char *key, const char *value);
u32 videoRenderLines(s32 viy);
s32 videoSceneMpFresh(void);
s32 videoSceneWideFresh(void);
void videoPlayerWindowsFrame(void);

/* ---- video_kbm.c ---- */
#define BIND_MAX_KEYS 4
#define PORT_BIND_MAX 32
#define VIDEO_KBM_SLOTS 4

enum {
    BIND_A, BIND_B, BIND_Z, BIND_L, BIND_R, BIND_START,
    BIND_C_UP, BIND_C_DOWN, BIND_C_LEFT, BIND_C_RIGHT,
    BIND_DPAD_UP, BIND_DPAD_DOWN, BIND_DPAD_LEFT, BIND_DPAD_RIGHT,
    BIND_ANALOG_UP, BIND_ANALOG_DOWN, BIND_ANALOG_LEFT, BIND_ANALOG_RIGHT,
    /* The keyboard's own look stick. Look and movement were the same four ini
     * keys, so binding W to move forward also bound it to look up; a pad has
     * separate move_* and look_* rows, and now the keyboard does too. */
    BIND_LOOK_UP, BIND_LOOK_DOWN, BIND_LOOK_LEFT, BIND_LOOK_RIGHT,
    BIND_COUNT
};

struct VideoBindInfo {
    const char *name;    /* midas.ini key */
    u16 mask;            /* CONT_* bit; 0 = analog slot */
    const char *defkeys; /* default midas.ini value */
};
extern const struct VideoBindInfo sBindInfo[BIND_COUNT];
extern SDL_Scancode sBindings[BIND_COUNT][BIND_MAX_KEYS];
extern SDL_Scancode sPortBindings[PORT_BIND_MAX][BIND_MAX_KEYS];
extern u8 sPortBindSeen[PORT_BIND_MAX];
extern bool sHeldOverKeys[SDL_SCANCODE_COUNT];
extern int sHeldOverAny;
char *iniTrim(char *s);
void iniParseKeys(int bind, char *value);
int videoParseBindValue(char *value, SDL_Scancode *out, const char *bindname);
void videoBindToText(const SDL_Scancode *codes, char *buf, int len);
void videoBindCountCheck(void);
int videoFindBindSlot(const char *key, int *isport);
int videoApplyBindLine(const char *key, char *value, int *moveUpgraded);
int videoKbmBindsSave(void);
int videoKbmBindsLoad(int *moveUpgraded);
int videoPortBindNewDefaults(void);
/* joy_port.c / input_pc.c / port_console.c, as video_kbm.c declares them */
extern s32 portJoyPortBindCount(void);
extern const char *portJoyPortBindName(s32 i);
extern const char *portJoyPortBindDefault(s32 i);
extern s32 portJoyPortSetOption(const char *key, const char *value);
extern s32 portInputOptionGet(const char *key, s32 *out);
extern s32 portJoyPortOptionGet(const char *key, s32 *out);
extern s32 portJoyPortAlwaysWalk(void);
extern s32 portConIsOpen(void);

/* ---- video_text.c ---- */
extern s32 s_TextActive;        /* the on-screen keyboard is taking the keys as text */
void portTextSdlStop(void);

/* ---- video_thread.c ---- */
void portRenderThreadStart(void);

#endif /* VIDEO_INTERNAL_H */
