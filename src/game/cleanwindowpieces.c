#include <ultra64.h>
#include "glass.h"
#include "port_game.h"



void cleanup_window_pieces(void) {
    s32 i;
    for (i = 0; i < SHATTERED_WINDOW_PIECES_BUFFER_LEN; i++)
    {
        ptr_shattered_window_pieces[i].active = 0;
    }
    {   /* glass.c: the next update pass rescans */
        g_PortShardsLive = 1;
    }
}

