/*
 * cart_skeleton.c - a model skeleton the port does not have, read off the cart.
 *
 * romdata_tables.c portCdataViaServeSkeletons maps each served model header's
 * N64 Skeleton value onto a host skeleton by majority vote. A record the cart
 * ADDED (sNewHeaders - Goldfinger's Egyptian helicopter and Cradle 707) or one
 * whose cart skeleton no compiled header shares has nothing to vote for, so
 * its header kept a NULL skeleton; the level's AI then animated the object and
 * read skeleton->Joints (AV in sub_GAME_7F06D2E4, 2026-11-09).
 *
 * A skeleton is tiny and pointer-light - N64 {s16 numjoints; pad;
 * ModelJoint *Joints; s16 SkeletonSize; pad}, joints {u16 NodeType, mtxA,
 * mtxB}, all big-endian in the cart's data segment - so it is read here: a
 * known host skeleton with the same contents is reused, otherwise a host copy
 * is built from the cart's bytes. Pools are static (not the heap: see
 * romdata_tables.c sNewHeaders) and reset on a soft reset / mod switch.
 * Docs: docs/port/mod-table-indexes.md ("skeletons").
 */
#include <ultra64.h>
#include <string.h>
#include "bondtypes.h"
#include "romdata_cdata.h"

#define SKEL_BUILT_MAX   64
#define SKEL_JOINTS_MAX  2048
#define SKEL_JOINTS_CAP  128      /* sanity: the largest stock skeleton has 0x23 joints */

static ModelSkeleton sBuiltSkel[SKEL_BUILT_MAX];
static u32 sBuiltSkelN64[SKEL_BUILT_MAX];
static ModelJoint sBuiltJoints[SKEL_JOINTS_MAX];
static u32 sBuiltSkelCount, sBuiltJointCount;

void portCartSkeletonReset(void)
{
    sBuiltSkelCount = 0;
    sBuiltJointCount = 0;
}

u32 portCartSkeletonBuilt(void)
{
    return sBuiltSkelCount;
}

static u32 cartU16(u32 va)
{
    u32 w = romdataCdataReadU32(va & ~3u);
    return (va & 2u) ? (w & 0xFFFFu) : (w >> 16);
}

static int skeletonSame(const ModelSkeleton *s, u32 n, u32 size, u32 joints)
{
    u32 i;

    if (s == NULL || (u32) (u16) s->numjoints != n || (u32) (u16) s->SkeletonSize != size || s->Joints == NULL) {
        return 0;
    }
    for (i = 0; i < n; i++) {
        if (s->Joints[i].NodeType != cartU16(joints + i * 6u) || s->Joints[i].mtxA != cartU16(joints + i * 6u + 2u) ||
            s->Joints[i].mtxB != cartU16(joints + i * 6u + 4u)) {
            return 0;
        }
    }
    return 1;
}

/* the host skeleton for the cart's skeleton at N64 address `ns`: one of
 * `known` with the same contents, one built earlier for `ns`, or a new host
 * copy of the cart's; NULL when the cart's bytes are not a skeleton */
void *portCartSkeletonFromCart(u32 ns, void *const *known, u32 nknown)
{
    const u32 n = cartU16(ns), joints = romdataCdataReadU32(ns + 4u), size = cartU16(ns + 8u);
    ModelSkeleton *s;
    u32 i;

    if (n == 0 || n > SKEL_JOINTS_CAP || joints == 0) {
        return NULL;
    }
    for (i = 0; i < nknown; i++) {
        if (skeletonSame((const ModelSkeleton *) known[i], n, size, joints)) {
            return known[i];
        }
    }
    for (i = 0; i < sBuiltSkelCount; i++) {
        if (sBuiltSkelN64[i] == ns) {
            return &sBuiltSkel[i];
        }
    }
    if (sBuiltSkelCount >= SKEL_BUILT_MAX || sBuiltJointCount + n > SKEL_JOINTS_MAX) {
        return NULL;
    }
    s = &sBuiltSkel[sBuiltSkelCount];
    sBuiltSkelN64[sBuiltSkelCount++] = ns;
    memset(s, 0, sizeof(*s));
    s->numjoints = (short) n;
    s->SkeletonSize = (short) size;
    s->Joints = &sBuiltJoints[sBuiltJointCount];
    for (i = 0; i < n; i++) {
        s->Joints[i].NodeType = (u16) cartU16(joints + i * 6u);
        s->Joints[i].mtxA = (u16) cartU16(joints + i * 6u + 2u);
        s->Joints[i].mtxB = (u16) cartU16(joints + i * 6u + 4u);
    }
    sBuiltJointCount += n;
    return s;
}
