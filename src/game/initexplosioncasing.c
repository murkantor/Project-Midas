#include <ultra64.h>
#include <memp.h>
#include "initexplosioncasing.h"
#include "explosion.h"
/* PORT: these declare functions this file called undeclared (implicit int on 64-bit) */
#include "lv.h"
#include "player.h"
#include "port_game.h"

#ifndef DEBUG
        #define osSyncPrintf(...) /* PC: gcc requires variadic for arg'd calls */
#endif

void alloc_explosion_smoke_casing_scorch_impact_buffers(void)
{
    s32 i;
    s32 j;

    g_NumExplosionEntries = 0;
    {
        g_PortExplosionPastSix = 0;
    }
    g_NumSmokeEntries = 0;
    g_NumParticleEntries = 0;
    g_NumScorchEntries = 0;
    g_NumImpactEntries = 0;
    g_SpExplosionDamageMult = 1.0f;

    osSyncPrintf("Allocating %d bytes for explosion data\n", EXPLOSION_BUFFER_LEN * sizeof(struct Explosion));
    g_ExplosionBuffer = (struct Explosion *)mempAllocBytesInBank(EXPLOSION_BUFFER_LEN * sizeof(struct Explosion), MEMPOOL_STAGE);

    for (i=0; i<EXPLOSION_BUFFER_LEN; i++)
    {
        g_ExplosionBuffer[i].prop = NULL;

        for (j=0; j<EXPLOSION_PARTS_LEN; j++)
        {
            g_ExplosionBuffer[i].parts[j].frame = 0;
        }
    }

    osSyncPrintf("Allocating %d bytes for smoke data\n", SMOKE_BUFFER_LEN * sizeof(struct Smoke));
    g_SmokeBuffer = (struct Smoke *)mempAllocBytesInBank(SMOKE_BUFFER_LEN * sizeof(struct Smoke), MEMPOOL_STAGE);

    for (i=0; i<SMOKE_BUFFER_LEN; i++)
    {
        g_SmokeBuffer[i].prop = NULL;

        for (j=0; j<SMOKE_PARTS_LEN; j++)
        {
            g_SmokeBuffer[i].parts[j].size = 0.0f;
        }
    }

    if (portRegimeCount() == 1)
    {
        osSyncPrintf("Allocating %d bytes for scorch data\n", SCORCH_BUFFER_LEN * sizeof(struct Scorch));
        // scorches are the circle burn marks left on the ground from explosions
        g_ScorchBuffer = (struct Scorch *)mempAllocBytesInBank(SCORCH_BUFFER_LEN * sizeof(struct Scorch), MEMPOOL_STAGE);

        for (i=0; i<SCORCH_BUFFER_LEN; i++)
        {
            g_ScorchBuffer[i].roomid = -1;
        }
    }

    {   /* PORT: the Bullet Holes Tweak picks how many stay up (read here, so a
         * change applies from the next stage). A static buffer of the largest
         * size, so a big limit never runs the stage pool out. */
        static struct BulletImpact s_BulletImpacts[BULLET_IMPACT_BUFFER_MAX];
        s32 n = portBulletHoleLimit();

        g_BulletImpactLen = (n < 1) ? 100 : (n > BULLET_IMPACT_BUFFER_MAX) ? BULLET_IMPACT_BUFFER_MAX : n;
        g_BulletImpactBuffer = s_BulletImpacts;
    }

    for (i=0; i<BULLET_IMPACT_BUFFER_LEN; i++)
    {
        g_BulletImpactBuffer[i].room = -1;
    }

    max_particles = MAX_FLYING_PARTICLES / getPlayerCount();

    if ((lvlGetCurrentStageToLoad() == LEVELID_STREETS) || (lvlGetCurrentStageToLoad() == LEVELID_DEPOT))
    {
        max_particles = (s32) max_particles >> 1;
    }

    osSyncPrintf("Allocating %d bytes for debris data (%d bits)\n", max_particles * sizeof(struct FlyingParticles), max_particles);
    g_FlyingParticlesBuffer = (struct FlyingParticles *)mempAllocBytesInBank(((max_particles * sizeof(struct FlyingParticles)) + 0xF) & ~0xF, MEMPOOL_STAGE);

    for (i=0; i<max_particles; i++)
    {
        g_FlyingParticlesBuffer[i].unk00 = 0;
    }
    {   /* explosion.c: the next update pass rescans */
        g_PortFlyingParticlesLive = 1;
    }
}
