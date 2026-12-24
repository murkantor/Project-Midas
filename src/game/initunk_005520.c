#include <ultra64.h>
#include <memp.h>
#include "model.h"
#include "initunk_005520.h"
#include "objecthandler.h"
#include "memp.h"

#define MODEL_SPARE_SLOTS          30
#define ANIM_MODEL_SPARE_SLOTS     10

/* PORT: retail sized a spare slot's rwdata for the biggest model retail can
 * build - 0x8c records is Bond's body plus a head (the DEBUG builds'
 * "increase OISAVESIZE" warning fires at the same 140). A mod is not bound by
 * that: Goldfinger's gunbarrel Bond is two whole character models bolted
 * together (CsoloZ 79 nodes + CgalorepilotZ 82 as the "head") = 198 records,
 * no slot fits it, and modelmgrInstantiateModelWithAnim returns NULL into
 * callers that never check. The extra room costs ~33 KB of the stage bank on
 * a 64 MB arena, so take it.
 * rwdata is counted in words of sizeof(record), and the DLCOLLISION and
 * HEAD records hold pointers, so a model needs up to twice the words on x64
 * (Bond in the gun barrel is 99 on N64, 153 on x64): scale by pointer size. */
#define MODEL_SPARE_RWDATALEN      (0x80 * (sizeof(void *) / 4))
#define ANIM_MODEL_SPARE_RWDATALEN (0x200 * (sizeof(void *) / 4))

/* PORT: the spare (run-time) model slots this stage. Every model made after
 * the setup is placed - a gun handed to a guard, a dropped gun, a spawned
 * prop - takes one of these: setup slots carry no rwdata of their own, so
 * modelmgrInstantiateModel never reuses them outside the level reset. Rare's 30. */
#define PORT_MODEL_SPARE_SLOTS MODEL_SPARE_SLOTS


void modelmgrResetSlotCounts(void)
{
    g_MaxAnimModelSlots = 0;
    g_MaxModelSlots = 0;
}


void modelmgrSetLevelResetting(bool resetting) 
{
    g_ModelIsLvResetting = resetting;
}

//this may be a file split

/**
 * NTSC address 0x7F005540.
*/
void modelmgrAllocateModelSlots(s32 numobjs)
{
    s32 i;

    g_MaxModelSlots = numobjs + PORT_MODEL_SPARE_SLOTS;
    
    g_ModelSlots = mempAllocBytesInBank(g_MaxModelSlots * sizeof(struct ModelSlot), MEMPOOL_STAGE);

    for (i = 0; i < g_MaxModelSlots; i++)
    {
        g_ModelSlots[i].unk08 = 0;

        if (i < numobjs)
        {
            g_ModelSlots[i].unk10 = NULL;
        }
        else
        {
            g_ModelSlots[i].unk10 = mempAllocBytesInBank(MODEL_SPARE_RWDATALEN * sizeof(u32), MEMPOOL_STAGE);
            g_ModelSlots[i].unk02 = MODEL_SPARE_RWDATALEN;
        }
    }
}


/**
 * NTSC address 0x7F005540.
*/
void modelmgrAllocateAnimModelSlots(s32 numanimated)
{
    s32 temp_t6;
    s32 i;

    g_MaxAnimModelSlots = numanimated + ANIM_MODEL_SPARE_SLOTS;

    // mips2c says: g_AnimModelSlots = mempAllocBytesInBank(temp_t6 * 0xC0, 4);
    // however, the pointer is incremented by 0xbc in the loop below.
    g_AnimModelSlots = mempAllocBytesInBank(g_MaxAnimModelSlots * (4 + sizeof(struct AnimModelSlot)), MEMPOOL_STAGE);

    for (i = 0; i < g_MaxAnimModelSlots; i++)
    {
        g_AnimModelSlots[i].unk08 = 0;

        if (i < numanimated)
        {
            g_AnimModelSlots[i].unk10 = NULL;
        }
        else
        {
            g_AnimModelSlots[i].unk10 = mempAllocBytesInBank(ANIM_MODEL_SPARE_RWDATALEN * sizeof(u32), MEMPOOL_STAGE);
            g_AnimModelSlots[i].unk02 = ANIM_MODEL_SPARE_RWDATALEN;
        }
    }
}
