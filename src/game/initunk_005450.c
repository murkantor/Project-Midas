#include <ultra64.h>
#include "bondtypes.h"
#include "initunk_005450.h"
#include "port_game.h"


extern struct ModelHitEntry *g_ModelHitFreeList; // canonically freedist

/**
 * These are linker/BSS labels. g_ModelHitEntries is the start of a
 * ModelHitEntry[600] pool. g_ModelHitEntriesPenultimate labels entry 598
 * inside that same pool and is kept as a raw char symbol so IDO emits the
 * original relocation.
 */
extern char g_ModelHitEntries[]; // dword_CODE_bss_80076A50
extern char g_ModelHitEntriesPenultimate[]; // dword_CODE_bss_80079908

/**
 * Address: 7F005450
 * 
 * Called by stage load.
 * 
 * Initializes a fixed pool of ModelHitEntry records used while building per-model hit/collision traversal lists.
 * The pool is threaded as a doubly linked free list and consumed by objecthandler.c.
 */
void initModelHitEntryFreeList(void)
{
    s32 i;
    ModelHitEntry *entries = (ModelHitEntry *)g_ModelHitEntries;

    g_ModelHitFreeList = entries;

    entries[0].next = &entries[1];

    for (i = 1; i < MODELHITENTRIES_LEN - 1; i++)
    {
        entries[i].next = &entries[i + 1];
        entries[i].prev = &entries[i - 1];
    }

    /* PORT: g_ModelHitEntriesPenultimate is an N64 bss label for entry 598
     * inside the pool (see objecthandler.c); on PC the pool is one real
     * array, so say what the label meant. */
    entries[MODELHITENTRIES_LEN - 1].prev = &entries[MODELHITENTRIES_LEN - 2];
    /* PORT: the ends kept the last stage's links, so a later stage's pool ran
     * past entry 599 into live lists and the hit sort looped forever. */
    entries[0].prev = NULL;
    entries[MODELHITENTRIES_LEN - 1].next = NULL;
    {
        g_PortModelHitDryLogged = FALSE;
    }
}
