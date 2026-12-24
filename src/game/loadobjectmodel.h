#ifndef _LOADOBJECTMODEL_H_
#define _LOADOBJECTMODEL_H_
#include <ultra64.h>

s32                    getposstan(struct coord3d *arg0, StandTile *arg1, f32 arg2, struct coord3d *arg3, StandTile **arg4);
s32                    modelLoad(s32 modelid);
s32                    sizepropdef(struct PropDefHeaderRecord *pdef);
void                   setupUpdateObjectRoomPosition(struct ObjectRecord *);
struct ObjectRecord    *setupGetPtrToCommandByIndex(s32 index);
struct ObjectRecord    *setupCommandGetObject(s32 stageID, s32 index);
s32                    setupGetCommandIndexByProp(struct PropRecord *prop);
s32                    tagGetCommandIndex(struct ObjectRecord *arg0);

/* PORT: prototypes for loadobjectmodel.c functions that other files called undeclared (implicit int: a pointer/float/narrow return was garbled on 64-bit) */
struct ObjectRecord *setupFindObjForReuse(s32 wanttype, struct ObjectRecord **offscreenobjptr, struct ObjectRecord **anyobjptr, s32 /*bool*/ musthaveprop, s32 /*bool*/ musthavemodel, struct ModelFileHeader *modeldef);

#endif
