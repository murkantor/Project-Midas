#ifndef _OBJECTHANDLER_
#define _OBJECTHANDLER_
#include <ultra64.h>
#include <bondtypes.h>
#include <image.h>

struct bondstruct_unk_animation_related {
    char* uselessPointer; // Is incremented like a count when an animation is copied from ROM to RAM but it's never read
    char* animBufferPtr1; 
    char* animBufferPtr2; 
};

struct bondstruct_unk_op07_related {
    s32 unk00;
    s32 unk04;
    s32 unk0C;
};

#include <stddef.h>
/* PORT: the N64 slot is a Model-sized stand-in walked by index, so on PC it
 * must stride like a Model; the unkXX names are Model.rwdatalen, obj, datas */
struct AnimModelSlot {
    s16 unk00;
    s16 unk02;
    struct ChrRecord *chr;
    ModelFileHeader *unk08;
    RenderPosView *render_pos;
    union ModelRwData **unk10;
    u8 rest[sizeof(Model) - offsetof(Model, scale)];
};
_Static_assert(sizeof(struct AnimModelSlot) == sizeof(Model), "AnimModelSlot must stride like a Model");

/* PORT: the N64 slot is the first 0x20 bytes of a Model (everything before
 * anim), walked by index, so on PC it must stride like that prefix */
struct ModelSlot {
    s16 unk00;
    s16 unk02;                  /* Model.rwdatalen */
    struct ChrRecord *chr;
    ModelFileHeader *unk08;     /* Model.obj */
    RenderPosView *render_pos;
    union ModelRwData **unk10;  /* Model.datas */
    f32 scale;
    struct Model *attachedto;
    ModelNode *attachedto_objinst;
};
_Static_assert(sizeof(struct ModelSlot) == offsetof(Model, anim), "ModelSlot must be the Model prefix before anim");

extern struct AnimModelSlot *g_AnimModelSlots;
extern struct ModelSlot *g_ModelSlots;

extern struct ModelHitEntry *g_ModelHitFreeList;
extern s32 g_ModelDistanceDisabled;
extern f32 g_ModelDistanceScale;
extern u32 g_ModelAnimMergingEnabled;
extern s32 D_80036410;
extern struct bondstruct_unk_animation_related* D_80036414;
extern s32 D_80036418;
extern s32 D_8003641C;
extern u32 D_800363F0;

extern coord3d D_80036094;
extern coord3d D_800360A0;
extern coord3d D_800360AC;
extern coord3d D_800360B8;
extern coord3d D_80036244;
extern coord3d D_80036254;

extern struct Vertex* (*vtxallocator)(s32 numvertices);
extern void (*g_ModelJointPositionedFunc)(s32 mtxindex, Mtxf *mtx);
extern struct bondstruct_unk_op07_related D_800360C4[];
extern Vertex D_800363E0;
extern Vtx D_800363F8;
extern coord3d D_80036408;

void fileLoad(ModelFileHeader *header,char *name);
void load_object_into_memory_unused_maybe(ModelFileHeader *header,int *recallstring,int *targetloc,int sizeleft);

// tentative signature
PropRecord *chrGiveWeapon(ChrRecord *self, s32 PropID, ITEM_IDS ItemID, s32 flags);

// called with struct ChrRecord->field_20
ModelHitEntry* sub_GAME_7F06B120(ModelHitEntry* head, Model* context);
void sub_GAME_7F06B248(ModelHitEntry *entry);
void drawjointlist(ModelRenderData *arg0, ModelHitEntry *entry);
void sub_GAME_7F06B29C(ModelHitEntry *arg0);
ModelHitEntry *sub_GAME_7F06BB28(ModelHitEntry *modelhit);
s32 probably_damage_detail_blood_effect_related(ModelHitEntry **entryptr, coord3d *raypos, coord3d *raydir, Model **outModel, ModelNode **inoutNode);
s32 sub_GAME_7F06C010(ModelHitEntry **entryptr, coord3d *modelRayStart, coord3d *modelRayDir, Model **outModel, ModelNode **outNode);

void load_object_fill_header(struct ModelFileHeader *objheader, u8 *name, u8* dst, s32 size, struct texpool * buffer);


#endif
