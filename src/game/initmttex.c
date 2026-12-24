#include <ultra64.h>
#include <memp.h>
#include "image.h"
#include "initmttex.h"
/* PORT: these declare functions this file called undeclared (implicit int on 64-bit) */
#include "str.h"
#include "token.h"
#include "port_game.h"

void set_mt_tex_alloc(void)
{  
    g_TexCacheCount = 0;

    if (tokenFind(1, "-mt"))
    {
        bytes = strtol(tokenFind(1, "-mt"), 0x0, 0) * 1024; //get KB
    }

    // Double texture memory on PC to avoid texture corruption bugs
    bytes *= 2;
    {   /* the cart's size, when it asks for more (cartconst.c) */
        bytes = portStageMemFloor("-mt", bytes);
    }

    texInitPool(&ptr_texture_alloc_start, mempAllocBytesInBank(bytes, MEMPOOL_STAGE), bytes);
}
