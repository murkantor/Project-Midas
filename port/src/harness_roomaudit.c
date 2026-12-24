/* GE_ROOM_AUDIT: shadow copies of loaded room blocks, compared every frame,
 * to catch whatever scribbles on a room. Moved out of src/game/bg.c. */

#include <ultra64.h>
#include "port_util.h" /* portEnv*: cached environment switches */
#include <PR/os.h>
#include <PR/gbi.h>
#include <gbi_extension.h>
#include <bondconstants.h>
#include <deb.h>
#include <fr.h>
#include <memp.h>
#include "bg.h"
#include "bondview.h"
#include "chr.h"
#include "debug_camera.h"
#include "debugmenu_handler.h"
#include "decompress.h"
#include "bgfog.h"
#include "lv.h"
#include "math_ceil.h"
#include "matrixmath.h"
#include "player.h"
#include "stan.h"
#include "explosion.h"
#include "bgroomtrans.h"
/* PORT: these declare functions this file called undeclared (implicit int on 64-bit) */
#include "lightfixture.h"
#include "mema.h"
#include "ob.h"
#include "tex.h"
#include "port_game.h"
#include <stdio.h>  /* GE_ROOM_AUDIT portal-corruption diagnostic */
#include <stdlib.h>
#include <string.h>
#include "cartconst.h" /* CART_K: constants this cart's code holds (cartconst.c) */
#include "harness_game.h"

/* ==================== GE_ROOM_AUDIT (set GE_ROOM_AUDIT=1) ====================
 * Diagnostic for rooms getting corrupted when traversing portals. Rooms stream
 * in and out of the mema heap, so corruption means one of:
 *   (a) a reload outgrew its cached block and stomped the neighbouring mema block;
 *   (b) a stale writer scribbled into a loaded room's block;
 *   (c) mema bookkeeping damage (bad free or overlap) gave two owners the same bytes.
 * Every load/unload is logged with its block range and section sizes, size
 * drift and overrun are flagged, and a host-side shadow copy of each loaded
 * block is compared once per frame (portRoomAuditTick, driven from pcsched),
 * reporting any change with its offset, section and old/new bytes. mema.c adds
 * free-range validation under the same flag.
 * Expected benign trip: shooting a light fixture darkens vertex colours in
 * place (sect=vtx, small range); anything else is the bug. Output goes to
 * stderr with prefix "roomaudit:". */

#define ROOMAUDIT_MAX_ROOMS 512

static struct {
    u8 *base;
    u32 size;
    u8 *shadow;
} s_RoomAudit[ROOMAUDIT_MAX_ROOMS];
static u32 s_RoomAuditFrame;

s32 portRoomAuditEnabled(void)
{
    static s32 on = -1;
    return portEnvSet("GE_ROOM_AUDIT", &on);
}

u32 portRoomAuditGetFrame(void)
{
    return s_RoomAuditFrame;
}

/* Which section of the room block an offset falls in, for triage. */
static const char *roomAuditSection(s32 roomID, u32 off)
{
    s_room_info *r = &g_BgRoomInfo[roomID];
    u8 *p = s_RoomAudit[roomID].base + off;

    if (r->vertices != NULL &&
        p >= (u8 *)r->vertices &&
        p <  (u8 *)r->vertices + r->usize_point_index_binary) {
        return "vtx";
    }
    if (r->ptr_expanded_mapping_info != NULL &&
        p >= (u8 *)r->ptr_expanded_mapping_info &&
        p <  (u8 *)r->ptr_expanded_mapping_info + r->usize_primary_DL_binary) {
        return "priGdl";
    }
    if (r->ptr_secondary_expanded_mapping_info != NULL &&
        p >= (u8 *)r->ptr_secondary_expanded_mapping_info &&
        p <  (u8 *)r->ptr_secondary_expanded_mapping_info + r->usize_secondary_DL_binary) {
        return "secGdl";
    }
    return "slack";
}

static void roomAuditDrop(s32 roomID)
{
    free(s_RoomAudit[roomID].shadow);
    s_RoomAudit[roomID].shadow = NULL;
    s_RoomAudit[roomID].base = NULL;
    s_RoomAudit[roomID].size = 0;
}

static void roomAuditArm(s32 roomID)
{
    u8 *base = (u8 *)g_BgRoomInfo[roomID].vertices;
    u32 size = (u32)g_BgRoomInfo[roomID].cur_room_totalsize;

    if (base == NULL) {
        base = (u8 *)g_BgRoomInfo[roomID].ptr_expanded_mapping_info;
    }

    roomAuditDrop(roomID);

    if (base != NULL && size != 0) {
        s_RoomAudit[roomID].shadow = (u8 *)malloc(size);
        if (s_RoomAudit[roomID].shadow != NULL) {
            memcpy(s_RoomAudit[roomID].shadow, base, size);
            s_RoomAudit[roomID].base = base;
            s_RoomAudit[roomID].size = size;
        }
    }
}

/* Compare a room's block against its shadow; report and re-arm on change. */
static void roomAuditVerify(s32 roomID, const char *when)
{
    u8 *base = s_RoomAudit[roomID].base;
    u8 *shadow = s_RoomAudit[roomID].shadow;
    u32 size = s_RoomAudit[roomID].size;
    u32 lo, hi, i, n;

    if (base == NULL || shadow == NULL || size == 0) {
        return;
    }
    if (memcmp(shadow, base, size) == 0) {
        return;
    }

    for (lo = 0; lo < size && base[lo] == shadow[lo]; lo++);
    for (hi = size; hi > 0 && base[hi - 1] == shadow[hi - 1]; hi--);

    fprintf(stderr,
            "roomaudit: *** ROOM DATA CHANGED r=%d (%s) f=%u base=%p off=%06x..%06x/%06x sect=%s..%s\n",
            roomID, when, s_RoomAuditFrame, (void *)base,
            lo, hi - 1, size, roomAuditSection(roomID, lo), roomAuditSection(roomID, hi - 1));

    n = hi - lo;
    if (n > 16) {
        n = 16;
    }
    fprintf(stderr, "roomaudit:     old:");
    for (i = 0; i < n; i++) {
        fprintf(stderr, " %02x", shadow[lo + i]);
    }
    fprintf(stderr, "\nroomaudit:     new:");
    for (i = 0; i < n; i++) {
        fprintf(stderr, " %02x", base[lo + i]);
    }
    fprintf(stderr, "\n");
    fflush(stderr);

    memcpy(shadow, base, size); /* re-arm so the next writer is also caught */
}

void portRoomAuditOnLoad(s32 roomID, u8 *data, s32 allocsize, s32 used, s32 cachedwas)
{
    s32 total;

    if (!portRoomAuditEnabled() || roomID < 0 || roomID >= ROOMAUDIT_MAX_ROOMS) {
        return;
    }

    total = (used + 0x20) & ~0xf;

    fprintf(stderr,
            "roomaudit: load r=%d f=%u base=%p alloc=%06x total=%06x (vtx=%06x pri=%06x sec=%06x) cached_was=%06x\n",
            roomID, s_RoomAuditFrame, (void *)data, allocsize, total,
            g_BgRoomInfo[roomID].usize_point_index_binary,
            g_BgRoomInfo[roomID].usize_primary_DL_binary,
            g_BgRoomInfo[roomID].usize_secondary_DL_binary,
            cachedwas);

    if (total > allocsize) {
        fprintf(stderr,
                "roomaudit: *** BLOCK OVERRUN r=%d wrote %06x into a %06x block (+%d bytes past the end)\n",
                roomID, total, allocsize, total - allocsize);
    }
    if (cachedwas > 0 && total != cachedwas) {
        fprintf(stderr,
                "roomaudit: *** RELOAD SIZE DRIFT r=%d cached=%06x rebuilt=%06x (%+d bytes)%s\n",
                roomID, cachedwas, total, total - cachedwas,
                (total > cachedwas) ? " - neighbouring mema block was stomped" : "");
    }
    fflush(stderr);

    roomAuditArm(roomID);
}

void portRoomAuditOnFree(s32 roomID)
{
    if (!portRoomAuditEnabled() || roomID < 0 || roomID >= ROOMAUDIT_MAX_ROOMS) {
        return;
    }

    roomAuditVerify(roomID, "at-free"); /* last integrity check before the block is recycled */

    fprintf(stderr, "roomaudit: free r=%d f=%u base=%p total=%06x\n",
            roomID, s_RoomAuditFrame, (void *)s_RoomAudit[roomID].base,
            s_RoomAudit[roomID].size);
    fflush(stderr);

    roomAuditDrop(roomID);
}

/* From memaReset: the whole heap is being recycled (stage transition) -
 * every shadow is stale, drop them before the tick can misread them. */
void portRoomAuditOnHeapReset(void)
{
    s32 i;

    for (i = 0; i < ROOMAUDIT_MAX_ROOMS; i++) {
        if (s_RoomAudit[i].shadow != NULL) {
            roomAuditDrop(i);
        }
    }
}

/* Once per frame from pcsched: sweep every loaded room's block. */
void portRoomAuditTick(void)
{
    s32 i;
    s32 max;

    if (!portRoomAuditEnabled()) {
        return;
    }

    s_RoomAuditFrame++;

    max = g_MaxNumRooms;
    if (max > ROOMAUDIT_MAX_ROOMS) {
        max = ROOMAUDIT_MAX_ROOMS;
    }

    for (i = 1; i < max; i++) {
        if (s_RoomAudit[i].shadow == NULL) {
            continue;
        }
        if (g_BgRoomInfo[i].model_bin_loaded == 0) {
            /* unloaded without delete_room_data (stage reset) - drop quietly */
            roomAuditDrop(i);
            continue;
        }
        roomAuditVerify(i, "tick");
    }

    if (max > 1) { /* a stage is up: also watch the room-matrix slot pool */
        portRoomMtxAuditScan(s_RoomAuditFrame);
        portRoomMtxDrawnFlush(s_RoomAuditFrame);
    }

    /* Audit of the portal-vis walk's output: g_BgNumberOfRoomsDrawn is the list
     * of rooms to draw, with their draw order and the screen bbox each is
     * scissored to. It is logged whenever the room-id set changes, since a
     * collapsed list means a walk fault and degenerate bboxes mean a
     * projection/scissor fault. */
    if (max > 1) {
        static s32 prevIds[204];
        static s32 prevN = -1;
        s32 n = g_BgNumberOfRoomsDrawn;
        s32 changed = 0;
        s32 j;

        if (n > 204) {
            n = 204;
        }
        if (n != prevN) {
            changed = 1;
        } else {
            for (j = 0; j < n; j++) {
                if (dword_CODE_bss_8007FFA0[j].roomid != prevIds[j]) {
                    changed = 1;
                    break;
                }
            }
        }

        if (changed && n > 0) {
            struct player *p = g_playerPointers[0];

            fprintf(stderr, "roomaudit: vis list cam=%d n=%d:",
                    (p != NULL) ? p->curRoomIndex : -1, n);
            for (j = 0; j < n && j < 24; j++) {
                fprintf(stderr, " r%d o%d [%.0f,%.0f..%.0f,%.0f]",
                        dword_CODE_bss_8007FFA0[j].roomid,
                        dword_CODE_bss_8007FFA0[j].unk1,
                        dword_CODE_bss_8007FFA0[j].bbox.min.x,
                        dword_CODE_bss_8007FFA0[j].bbox.min.y,
                        dword_CODE_bss_8007FFA0[j].bbox.max.x,
                        dword_CODE_bss_8007FFA0[j].bbox.max.y);
            }
            fprintf(stderr, " f=%u\n", s_RoomAuditFrame);
            fflush(stderr);
        }

        prevN = n;
        for (j = 0; j < n; j++) {
            prevIds[j] = dword_CODE_bss_8007FFA0[j].roomid;
        }
    }
}
