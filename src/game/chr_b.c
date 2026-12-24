#include <ultra64.h>
#include <stdio.h>  /* port diagnostics */
#include <stdlib.h> /* getenv - GE_HEADDBG */
#include <bondtypes.h>
#include "cheat.h"
#include "chr.h"
#include "chr_b.h"
#include "chrobjdata.h"
#include "objecthandler.h"
#include "model.h"
#include "port_game.h"

s32 load_body_head_if_not_loaded(s32 model)
{
    if (c_item_entries[model].header->RootNode == 0)
    {
        fileLoad(c_item_entries[model].header, c_item_entries[model].filename);
        return 1;
    }
    return 0;
}

// # This file is chrlv.c

/**
 * Address 0x7F0232E8 (VERSION_US)
 * Address 0x7F0235D8 (other version)
 * Not a very descriptive name for a function. What it does is load Bond's model or those
 * for spawning guards. It is not used for guards that spawn at level loading.
*/
struct Model *makeonebody(s32 body, s32 head, struct ModelFileHeader *bodyHeader, struct ModelFileHeader *headHeader, s32 sunglasses, struct Model *model)
{
    f32 scale;
    f32 pov;
    s32 opcode;
    ModelRwData_SwitchRecord *rwdata;

    scale = c_item_entries[body].scale * 0.10000001f;
    opcode = 0;
    pov = c_item_entries[body].pov;

    if (
#ifdef BUGFIX_R1
    cheatIsActive(CHEAT_DK_MODE) && chrCanUseDKModeScaling(body, head)
#else
    cheatIsActive(CHEAT_DK_MODE)
#endif
    )
    {
        scale *= 0.8f;
    }

    // Bug Fix: keep Bond's model tiny while the Tiny Bond cheat is on, since
    // his body is rebuilt several times per mission. Only Bond's heads match,
    // because guards also spawn through this function.
    if (cheatIsActive(CHEAT_TINY_BOND))
    {
        if (head == HEAD_Male_Brosnan_Boiler || head == HEAD_Male_Brosnan_Default ||
            head == HEAD_Male_Brosnan_Jungle || head == HEAD_Male_Brosnan_Parka ||
            head == HEAD_Male_Brosnan_Tuxedo)
        {
            scale *= 0.5f;
        }
    }

    if (bodyHeader->RootNode == 0)
    {
        fileLoad(bodyHeader, c_item_entries[body].filename);
    }

    modelCalculateRwDataLen(bodyHeader);

    if ((c_item_entries[body].hasHead == 0) && (head >= 0))
    {
        opcode = &bodyHeader->Switches[4]->Opcode;
        if (opcode != 0)
        {
            if (headHeader->RootNode == 0)
            {
                fileLoad(headHeader, c_item_entries[head].filename);
#ifdef XBLADEBUG
    #error fix XBLADEBUG
      //osSyncPrintf("makeonebody: no head attachment for body number %d!\n",lVar3);
#endif
            }

            modelCalculateRwDataLen(headHeader);

            /* PORT, the seam where a mod's numbering meets Rare's code: only
             * the loaded model can say whether this record really is a head.
             * Two ways it is not, both seen in Goldfinger:
             *   - BODY-SIZED (its rwdata rivals the body's): a whole character
             *     bolted to a neck socket = Murk's "tiny and floating".
             *   - EMPTY (0 rwdata records, CheadwreckZ): modelAttachPart then
             *     indexes past the model's rwdata block and writes wild.
             * Either way, retire the record and ask the pool for another
             * rather than building a broken character.
             * docs/port/mod-table-indexes.md */
            {
                s32 tries;

                for (tries = 0; tries < 4; tries++)
                {
                    s32 rec = (s32) headHeader->numRecords;
                    /* A head the GAME asked for by name - the gunbarrel, the
                     * cast, a setup's HeadID - is the mod's own choice, and
                     * its caller may have sized buffers for exactly that
                     * model, so only refuse it when it would fault. Only a
                     * head the PORT picked out of the derived pool may be
                     * swapped for a different one. */
                    s32 ours = portHeadPoolContains(head);

                    if (rec > 0 && (!ours || rec * 2 < (s32) bodyHeader->numRecords))
                    {
                        break; /* usable, or not ours to second-guess */
                    }

                    if (!portHeadPoolIsBad(head))
                    {
                        printf("ge: makeonebody: head %d (%s) has %d rwdata records against body %d "
                               "(%s, %d) - not a head; %s\n",
                               head, c_item_entries[head].filename, rec,
                               body, c_item_entries[body].filename, (s32) bodyHeader->numRecords,
                               ours ? "retiring it" : "not attached");
                    }

                    portHeadPoolMarkBad(head); /* also the once-per-id report latch */

                    if (!ours)
                    {
                        headHeader = NULL; /* empty model - would fault on attach */
                        break;
                    }

                    head = portHeadPoolPickOther(c_item_entries[body].isMale, head);

                    if (head < 0)
                    {
                        headHeader = NULL;
                        break;
                    }

                    headHeader = c_item_entries[head].header;

                    if (headHeader == NULL)
                    {
                        break;
                    }

                    if (headHeader->RootNode == 0)
                    {
                        fileLoad(headHeader, c_item_entries[head].filename);
                    }

                    modelCalculateRwDataLen(headHeader);
                }
            }

            if (headHeader != NULL)
            bodyHeader->numRecords += headHeader->numRecords;
        }
    }

    if (model == 0)
    {
        {
            /* GE_HEADDBG=1: what this build is about to bolt together. */
            static s32 headdbg = -1;
            if (headdbg < 0) { headdbg = getenv("GE_HEADDBG") != NULL; }
            if (headdbg)
            {
                printf("ge: pair: body %3d %-16s hasHead %d rec %4d | head %3d %-16s hasHead %d rec %4d\n",
                        body, c_item_entries[body].filename, c_item_entries[body].hasHead,
                        (s32) bodyHeader->numRecords,
                        head, head >= 0 ? c_item_entries[head].filename : "-",
                        head >= 0 ? c_item_entries[head].hasHead : -1,
                        headHeader ? (s32) headHeader->numRecords : -1);
            }
        }
        /* PORT: a body whose node tree yields no rwdata records gets no rwdata
         * block, and animInit then writes record 0 through NULL (WRITE
         * 0x00000000 in modelInitRwData). It has only ever happened with a
         * mod's data; name the pair before the fault rather than after. */
        if ((s32)bodyHeader->numRecords <= 0)
        {
            printf("ge: makeonebody: body %d (%s) has %d rwdata records - about to build it with no rwdata (head %d %s)\n",
                    body, c_item_entries[body].filename, (s32)bodyHeader->numRecords,
                    head, head >= 0 ? c_item_entries[head].filename : "-");
        }
        model = modelmgrInstantiateModelWithAnim(bodyHeader);
    }
    #ifdef DEBUG
    assert(chrsub->inst.savesize>=bodyobj->savesize); //bodyHeader = chrsub, model = bodyobj
    #endif
#ifdef XBLADEBUG
    #error fix XBLADEBUG
  //
  //        assertPrint_8291E690
  //                  (".\\ported\\chrlv.cpp",0xc4,
  //                   "Assertion failed: chrsub->inst.savesize>=bodyobj->savesize");
  //        }
  //
  //
#endif

    if (model != 0)
    {
        modelSetScale(model, scale);
        modelSetAnimTranslationScale(model, pov);

        /* PORT: a body with no head-attachment switch (Switches[4] NULL -
         * opcode 0 above) never loaded the head, so attaching it walks an
         * unloaded header. Retail never pairs such a body with a head; a
         * mod's data can (Goldfinger's own head picker is not the port's),
         * so the body goes without one instead of faulting. */
        if (headHeader != 0 && opcode == 0 && c_item_entries[body].hasHead == 0)
        {
            printf("ge: makeonebody: body %d has no head attachment - head %d not attached\n", body, head);
            headHeader = 0;
        }
        if ((headHeader != 0) && (c_item_entries[body].hasHead == 0))
        {
            bodyHeader->numRecords -= headHeader->numRecords;
            modelAttachHead(model, opcode, headHeader);

            if ((sunglasses == 0) && ((s32) headHeader->numSwitches > 0))
            {
                if (headHeader->Switches[0] != 0)
                {
                    rwdata = &modelGetNodeRwData(model, headHeader->Switches[0])->Switch;
                    rwdata->visible = 0;
                }
            }
        }
    }

    return model;
}

//sub_GAME_7F0234A8
Model *setup_chr_instance(int body,int head,ModelFileHeader *body_header, ModelFileHeader *head_header,int sunglasses)
{
  return makeonebody(body,head,body_header,head_header,sunglasses,0x0);
}
