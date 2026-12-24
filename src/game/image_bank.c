#include <ultra64.h>
#include <ramrom.h>
#include <memp.h>
#include "image_bank.h"
#include "port_game.h"
#include "image.h"

#include <stdlib.h> /* texReset pristine-bank snapshot */
#include <string.h>

// bss
//8008D0A0
u8* img_curpos;
//8008D0A4
u32 img_curdatatable;
//8008D0A8
s32 img_bitcount;
//8008D0AC
s32 dword_CODE_bss_8008D0AC;
//8008D0B0;
s32 globalbank_rdram_offset;
//8008D0B4;
s32 *pGlobalimagetable;
//8008D0B8;
struct sImageTableEntry *genericimage;
//8008D0BC
struct sImageTableEntry *impactimages;
//8008D0C0
struct sImageTableEntry *explosion_smokeimages;
//8008D0C4
struct sImageTableEntry *scattered_explosions;
//8008D0C8
struct sImageTableEntry *flareimage1;
//8008D0CC
struct sImageTableEntry *flareimage2;
//8008D0D0
struct sImageTableEntry *flareimage3;
//8008D0D4
struct sImageTableEntry *flareimage4;
//8008D0D8
struct sImageTableEntry *flareimage5;
//8008D0DC
struct sImageTableEntry *ammo9mmimage;
//8008D0E0
struct sImageTableEntry *rifleammoimage;
//8008D0E4
struct sImageTableEntry *shotgunammoimage;
//8008D0E8
struct sImageTableEntry *knifeammoimage;
//8008D0EC
struct sImageTableEntry *glaunchammoimage;
//8008D0F0
struct sImageTableEntry *rocketammoimage;
//8008D0F4
struct sImageTableEntry *genericmineammoimage;
//8008D0F8
struct sImageTableEntry *grenadeammoimage;
//8008D0FC
struct sImageTableEntry *magnumammoimage;
//8008D100
struct sImageTableEntry *goldengunammoimage;
//8008D104
struct sImageTableEntry *remotemineammoimage;
//8008D108
struct sImageTableEntry *timedmineammoimage;
//8008D10C
struct sImageTableEntry *proxmineammoimage;
//8008D110
struct sImageTableEntry *tankammoimage;
//8008D114;
struct sImageTableEntry *crosshairimage;
//8008D118
struct sImageTableEntry *betacrosshairimage;
//8008D11C
struct sImageTableEntry *glassoverlayimage;
//8008D120
struct sImageTableEntry *monitorimages;
//8008D124
struct sImageTableEntry *skywaterimages;
//8008D128
struct sImageTableEntry *mainfolderimages;
//8008D12C
struct sImageTableEntry *mpradarimages;
//8008D130
struct sImageTableEntry *mpcharselimages;
//8008D134
struct sImageTableEntry *mpstageselimages;


extern u8* _GlobalimagetableSegmentRomStart;


void texSetBitstring(u8 *pos) {
    img_curpos = pos;
    img_curdatatable = 0;
    img_bitcount = 0;
}



u32 texReadBits(s32 bitCount)
{
    if (img_bitcount < bitCount)
    {
        do
        {
            img_curdatatable = (*img_curpos | (img_curdatatable << 8));
            img_curpos++;
            img_bitcount = img_bitcount + 8;
        } while (img_bitcount < bitCount);
    }
    
    img_bitcount -= bitCount;
    return (img_curdatatable >> img_bitcount) & ((1 << bitCount) - 1);
}



extern u32* _GlobalimagetableSegmentStart;
extern u32* _GlobalimagetableSegmentEnd;
extern void* s_genericimage;
extern void* s_impactimages;
extern void* s_explosion_smokeimages;
extern void* s_scattered_explosions;
extern void* s_flareimage1;
extern void* s_flareimage2;
extern void* s_flareimage3;
extern void* s_flareimage4;
extern void* s_flareimage5;
extern void* s_ammo9mmimage;
extern void* s_rifleammoimage;
extern void* s_shotgunammoimage;
extern void* s_knifeammoimage;
extern void* s_glammoimage;
extern void* s_rocketammoimage;
extern void* s_genericmineammoimage;
extern void* s_grenadeammoimage;
extern void* s_magnumammoimage;
extern void* s_goldengunammoimage;
extern void* s_remotemineammoimage;
extern void* s_timedmineammoimage;
extern void* s_proxmineammoimage;
extern void* s_tankammoimage;
extern void* s_crosshairimage;
extern void* s_betacrosshairimage;
extern void* s_glassoverlayimage;
extern void* s_monitorimages;
extern void* s_skywaterimages;
extern void* s_mainfolderimages;
extern void* s_mpradarimages;
extern void* s_mpcharselimages;
extern void* s_mpstageselimages;

extern Gfx* globalDL_0x000;
extern Gfx* globalDL_0x078;
extern Gfx* globalDL_0x120;
extern Gfx* globalDL_0x1c8;
extern Gfx* globalDL_0x270;
extern Gfx* globalDL_0x318;
extern Gfx* globalDL_0x3c0;
extern Gfx* globalDL_0x468;
extern Gfx* globalDL_0x510;
extern Gfx* globalDL_0x5b8;
extern Gfx* globalDL_0x660;
extern Gfx* globalDL_0x708;
extern Gfx* globalDL_0x7b0;
extern Gfx* globalDL_0x858;
extern Gfx* globalDL_0x900;
extern Gfx* globalDL_0x9a8;
extern Gfx* globalDL_0xa50;

/* THE MP ARENA PHOTOS FROM THE CART. s_mpstageselimages is compiled in (17
 * photos); a mod that adds arenas grows the cart's copy (Tournament Edition:
 * 71). The cart's own texReset says where it is: the Globalimagetable ROM
 * start it romCopies from (lui/addiu at 7F0CC000/7F0CC008) and the photo
 * table's offset in the segment (7F0CC29C/7F0CC2A4, 0x0200xxxx). The entries
 * (12-byte sImageTableEntry, big-endian) are copied into a host array on
 * every texReset - texSelect overwrites each index with a pointer in place.
 * port_mp_photo_count bounds a row's photo (front.c portMpStagePhoto). A
 * cart whose code no longer has those pairs keeps the compiled photos. */
#define PORT_MP_PHOTOS_CAP 128
s32 port_mp_photo_count = 17;
static sImageTableEntry sPortMpPhotos[PORT_MP_PHOTOS_CAP];

static void portMpPhotosFromRom(void)
{
    static u32 logged;
    u32 romsize = 0, seg, ofs, n = 0, differ = 0;
    int ok1 = 1, ok2 = 1;
    const u8 *rom = romdataRom(&romsize);

    port_mp_photo_count = 17;
    if (rom == NULL || !romdataCdataEnabled())
    {
        return;
    }
    seg = romdataCodeLuiAddiu(0x7F0CC000u, 0x7F0CC008u, &ok1);
    ofs = romdataCodeLuiAddiu(0x7F0CC29Cu, 0x7F0CC2A4u, &ok2);
    if (!ok1 || !ok2 || (ofs >> 24) != 0x02u || seg + (ofs & 0xFFFFFFu) >= romsize)
    {
        if (!logged++)
        {
            portConLogf("ge: romdata: MP photos: this cart's texReset no longer has the stock address pairs - compiled photos kept\n");
        }
        return;
    }
    {
        const u8 *p = rom + seg + (ofs & 0xFFFFFFu);
        while (n < PORT_MP_PHOTOS_CAP && p + 12 <= rom + romsize && p[5] == 0x2C && p[4] != 0 && p[0] == 0 && p[1] == 0)
        {
            sImageTableEntry *e = &sPortMpPhotos[n];
            e->index = ((u32) p[2] << 8) | p[3];
            e->width = p[4];
            e->height = p[5];
            e->level = p[6];
            e->format = p[7];
            e->depth = p[8];
            e->flagsS = p[9];
            e->flagsT = p[10];
            e->pad = p[11];
            if (n < 17 && e->index != (((const sImageTableEntry *) &s_mpstageselimages)[n].index))
            {
                differ++;
            }
            n++;
            p += 12;
        }
    }
    if (n < 17)
    {
        if (!logged++)
        {
            portConLogf("ge: romdata: MP photos: only %u entries at ROM 0x%X - compiled photos kept\n", n, seg + (ofs & 0xFFFFFFu));
        }
        return;
    }
    mpstageselimages = sPortMpPhotos;
    port_mp_photo_count = (s32) n;
    if (!logged++)
    {
        portConLogf("ge: romdata: MP photos: %u from the cart (ROM 0x%X)%s\n", n, seg + (ofs & 0xFFFFFFu),
                    (n == 17 && differ == 0) ? ", identical to the compiled 17" : " - differs from the compiled 17");
    }
}

void texReset(void)
{
    u32 size;
    s32 i;

    /* The PC texture bank is compiled in and texLoad/texSelect overwrite its ids
     * with pointers in place, so snapshot the pristine bytes on first call and
     * restore them on every later stage load (otherwise the second load reads
     * pointers as ids and crashes). The bounds rely on oddtextures.c being one
     * TU built -fno-toplevel-reorder, contiguous from s_mpstageselimages to
     * globalDL_0x000 (+0x78). */
    {
        extern void *s_mpstageselimages;
        extern Gfx *globalDL_0x000;
        static u8 *pristine;
        u8 *lo = (u8 *) &s_mpstageselimages;
        u8 *hi = (u8 *) &globalDL_0x000 + 0x78;

        if (pristine == NULL) {
            pristine = malloc(hi - lo);
            if (pristine != NULL) {
                memcpy(pristine, lo, hi - lo);
            }
        } else {
            memcpy(lo, pristine, hi - lo);
        }
    }

    /* then THIS cart's sImageTableEntry records over the compiled ones
     * (port/src/global_images.c): a mod's own icon sizes and texture numbers */
    {
        portGlobalImagesServe();
    }

    /* Stage boundary = the moment pool addresses start getting recycled
     * with new pixels; fast3d's address-keyed texture cache must drop its
     * entries or stale GL textures surface (post-mission menu cursor drew the
     * COPY icon). See gfx_texture_cache_clear_c. */
    {
        gfx_texture_cache_clear_c();
    }

    size = (u32)&_GlobalimagetableSegmentEnd - (u32)&_GlobalimagetableSegmentStart;
    pGlobalimagetable = mempAllocBytesInBank(size + 0x1000, MEMPOOL_STAGE);
    pGlobalimagetable = ((u32)pGlobalimagetable + 0xFFFU) & 0xFFFFF000;

    romCopy(pGlobalimagetable, &_GlobalimagetableSegmentRomStart, size);

    /* PORT: oddtextures.c is compiled in, so &s_*image and &globalDL_* below
     * are already real addresses -- no segment rebase. */
    globalbank_rdram_offset = 0;
    genericimage = (void *) (globalbank_rdram_offset + (u32)&s_genericimage);
    impactimages = (void *) (globalbank_rdram_offset + (u32)&s_impactimages);
    explosion_smokeimages = (void *) (globalbank_rdram_offset + (u32)&s_explosion_smokeimages);
    scattered_explosions = (void *) (globalbank_rdram_offset + (u32)&s_scattered_explosions);
    flareimage1 = (void *) (globalbank_rdram_offset + (u32)&s_flareimage1);
    flareimage2 = (void *) (globalbank_rdram_offset + (u32)&s_flareimage2);
    flareimage3 = (void *) (globalbank_rdram_offset + (u32)&s_flareimage3);
    flareimage4 = (void *) (globalbank_rdram_offset + (u32)&s_flareimage4);
    flareimage5 = (void *) (globalbank_rdram_offset + (u32)&s_flareimage5);
    ammo9mmimage = (void *) (globalbank_rdram_offset + (u32)&s_ammo9mmimage);
    rifleammoimage = (void *) (globalbank_rdram_offset + (u32)&s_rifleammoimage);
    shotgunammoimage = (void *) (globalbank_rdram_offset + (u32)&s_shotgunammoimage);
    knifeammoimage = (void *) (globalbank_rdram_offset + (u32)&s_knifeammoimage);
    glaunchammoimage = (void *) (globalbank_rdram_offset + (u32)&s_glammoimage);
    rocketammoimage = (void *) (globalbank_rdram_offset + (u32)&s_rocketammoimage);
    genericmineammoimage = (void *) (globalbank_rdram_offset + (u32)&s_genericmineammoimage);
    grenadeammoimage = (void *) (globalbank_rdram_offset + (u32)&s_grenadeammoimage);
    magnumammoimage = (void *) (globalbank_rdram_offset + (u32)&s_magnumammoimage);
    goldengunammoimage = (void *) (globalbank_rdram_offset + (u32)&s_goldengunammoimage);
    remotemineammoimage = (void *) (globalbank_rdram_offset + (u32)&s_remotemineammoimage);
    timedmineammoimage = (void *) (globalbank_rdram_offset + (u32)&s_timedmineammoimage);
    proxmineammoimage = (void *) (globalbank_rdram_offset + (u32)&s_proxmineammoimage);
    tankammoimage = (void *) (globalbank_rdram_offset + (u32)&s_tankammoimage);
    crosshairimage = (void *) (globalbank_rdram_offset + (u32)&s_crosshairimage);
    betacrosshairimage = (void *) (globalbank_rdram_offset + (u32)&s_betacrosshairimage);
    glassoverlayimage = (void *) (globalbank_rdram_offset + (u32)&s_glassoverlayimage);
    monitorimages = (void *) (globalbank_rdram_offset + (u32)&s_monitorimages);
    skywaterimages = (void *) (globalbank_rdram_offset + (u32)&s_skywaterimages);
    mainfolderimages = (void *) (globalbank_rdram_offset + (u32)&s_mainfolderimages);
    mpradarimages = (void *) (globalbank_rdram_offset + (u32)&s_mpradarimages);
    mpcharselimages = (void *) (globalbank_rdram_offset + (u32)&s_mpcharselimages);
    mpstageselimages = (void *) (globalbank_rdram_offset + (u32)&s_mpstageselimages);
    {
        /* the served arrays read ONE contiguous copy of the cart's table, as
         * the N64 segment is (port/src/global_images.c) */
        portGlobalImagesPoint();
    }
    portMpPhotosFromRom();

    texLoadFromDisplayList(globalbank_rdram_offset + (u32)&globalDL_0x000, 0);
    texLoadFromDisplayList(globalbank_rdram_offset + (u32)&globalDL_0x078, 0);
    texLoadFromDisplayList(globalbank_rdram_offset + (u32)&globalDL_0x120, 0);
    texLoadFromDisplayList(globalbank_rdram_offset + (u32)&globalDL_0x1c8, 0);
    texLoadFromDisplayList(globalbank_rdram_offset + (u32)&globalDL_0x270, 0);
    texLoadFromDisplayList(globalbank_rdram_offset + (u32)&globalDL_0x318, 0);
    texLoadFromDisplayList(globalbank_rdram_offset + (u32)&globalDL_0x3c0, 0);
    texLoadFromDisplayList(globalbank_rdram_offset + (u32)&globalDL_0x468, 0);
    texLoadFromDisplayList(globalbank_rdram_offset + (u32)&globalDL_0x510, 0);
    texLoadFromDisplayList(globalbank_rdram_offset + (u32)&globalDL_0x5b8, 0);
    texLoadFromDisplayList(globalbank_rdram_offset + (u32)&globalDL_0x660, 0);
    texLoadFromDisplayList(globalbank_rdram_offset + (u32)&globalDL_0x708, 0);
    texLoadFromDisplayList(globalbank_rdram_offset + (u32)&globalDL_0x7b0, 0);
    texLoadFromDisplayList(globalbank_rdram_offset + (u32)&globalDL_0x858, 0);
    texLoadFromDisplayList(globalbank_rdram_offset + (u32)&globalDL_0x900, 0);
    texLoadFromDisplayList(globalbank_rdram_offset + (u32)&globalDL_0x9a8, 0);
    texLoadFromDisplayList(globalbank_rdram_offset + (u32)&globalDL_0xa50, 0);

    texLoad(genericimage, 0);

    for (i=0; i < 6; i++)
    {
        texLoad(&explosion_smokeimages[i], 0);
    }

    for (i=0; i < 5; i++)
    {
        texLoad(&scattered_explosions[i], 0);
    }
}
