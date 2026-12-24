/**
 * port_textures.h - external textures, ROM-texture replacement, the crosshair tint (port_textures.c) and the cart's image tables
 *
 * Every function here is defined in the file named above its block, which
 * includes this header, so a prototype cannot drift from its definition. The
 * weak / headless stand-ins include it too.
 */
#ifndef PORT_TEXTURES_H
#define PORT_TEXTURES_H

#include <stdio.h>
#include <ultra64.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---- port_textures.c ---- */
void portTexContextSet(s32 options);
void portTexCrosshairForget(const void *lo, const void *hi);
const void *portTexCrosshairCopyFor(s32 rgb);
s32 portTexCrosshairTinted(void);
void portTexCrosshairRefresh(s32 reorig);
void portTexSoftReset(const void *released);
s32 portTexPictureSet(const u8 *rgba, s32 w, s32 h, s32 *outw, s32 *outh);
void portTexPictureSoftReset(const void *released);

/* ---- global_images.c ---- */
void portGlobalImagesServe(void);
void portGlobalImagesPoint(void);
s32 portMonitorImageCount(void);
s32 portMpCharPhotoRecords(void);

#ifdef __cplusplus
}
#endif

#endif /* PORT_TEXTURES_H */
