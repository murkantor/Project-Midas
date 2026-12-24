#include <ultra64.h>

// Display list for basic geometry rendering without textures, shading, or lighting effects.
Gfx dlBasicGeometry[4] = { 
     // Clear all geometry modes to set a basic state
    gsSPClearGeometryMode(G_SHADE |  G_SHADING_SMOOTH |  G_CULL_FRONT |  G_CULL_BACK |  G_FOG |  G_LIGHTING |  G_TEXTURE_GEN |  G_TEXTURE_GEN_LINEAR | G_LOD),
    // Disable texture mapping
    gsSPTexture(0x0000, 0x0000, 0, 0, 0),
    // Enable basic shading and smooth shading mode
    gsSPSetGeometryMode(G_SHADE |  G_SHADING_SMOOTH ),
    // End the display list
    gsSPEndDisplayList(),
    };

// Display list for rendering with Z-buffering enabled for depth comparison.
Gfx dlZBufferGeometry[4] = { 
    // Clear all geometry modes to set a basic state
    gsSPClearGeometryMode(G_SHADE |  G_SHADING_SMOOTH |  G_CULL_FRONT |  G_CULL_BACK |  G_FOG |  G_LIGHTING |  G_TEXTURE_GEN |  G_TEXTURE_GEN_LINEAR | G_LOD),
    // Disable texture mapping
    gsSPTexture(0x0000, 0x0000, 0, 0, 0),
    // Enable Z-buffering, basic shading, and smooth shading mode
    gsSPSetGeometryMode(G_ZBUFFER |  G_SHADE |  G_SHADING_SMOOTH ),
    // End the display list
    gsSPEndDisplayList(),
};

// Display list for configuring the graphics pipeline for fast rendering with specific texture settings.
Gfx dlFastPipelineSetup[15] = { 
    // Set to one cycle rendering mode (faster rendering, fewer features)
    gsDPSetCycleType(G_CYC_1CYCLE),
    // Set pipeline mode to handle one primitive per cycle
    gsDPPipelineMode(G_PM_1PRIMITIVE),
    // Set texture level of detail to tile (use only one mipmap level)
    gsDPSetTextureLOD(G_TL_TILE),
    // Disable texture lookup table (no color indexing)
    gsDPSetTextureLUT(G_TT_NONE),
    // Clamp texture coordinates to prevent wrapping
    gsDPSetTextureDetail(G_TD_CLAMP),
    // Enable perspective correction for textures
    gsDPSetTexturePersp(G_TP_PERSP),
    // Use bilinear filtering for smoother textures
    gsDPSetTextureFilter(G_TF_BILERP),
    // Convert texture to filtered format
    gsDPSetTextureConvert(G_TC_FILT),
    // Set color combiner to use vertex shading only
    gsDPSetCombineMode(G_CC_SHADE, G_CC_SHADE),
    // Disable color keying (no transparency based on color)
    gsDPSetCombineKey(G_CK_NONE),
    // Disable alpha comparison (no transparency based on alpha)
    gsDPSetAlphaCompare( G_AC_NONE),
    // Set render mode to opaque surface (two cycle mode)
    gsDPSetRenderMode(G_RM_PASS, G_RM_OPA_SURF2),
    // Enable magic square dithering for smoother gradients
    gsDPSetColorDither(G_CD_MAGICSQ),
    // Synchronize the pipeline to ensure commands are executed in order
    gsDPPipeSync(),
    // End the display list
    gsSPEndDisplayList(),
};

#include <platform_info.h>

extern void portConLogf(const char *fmt, ...); /* port_console.c */

/* A 64-bit compiler cannot put a symbol's address into a 32-bit Gfx word
 * initializer, so static display lists mark those words PORT_DLPTR (0 on
 * 64-bit) and call this once before first use with the pointers in DL order;
 * the exe image is pinned, so the truncation is exact. A 32-bit build keeps
 * the initializer and only verifies the list, which proves it for 64-bit. */
void portStaticDlFixup(Gfx *dl, void *const *ptrs, s32 n, const char *what)
{
    s32 k = 0;
    s32 i;

    for (i = 0; i < 0x4000; i++)
    {
        u8 op = (u8) (dl[i].words.w0 >> 24);

        if (op == (u8) G_ENDDL)
        {
            break;
        }
        if (op == (u8) G_VTX || op == (u8) G_DL || op == (u8) G_SETTIMG ||
            op == (u8) G_MTX || op == (u8) G_MOVEMEM || op == (u8) G_SETZIMG || op == (u8) G_SETCIMG)
        {
            u32 want = (k < n) ? GBI_PTRWORD(ptrs[k]) : 0;

            if (k >= n || (dl[i].words.w1 != 0 && dl[i].words.w1 != want))
            {
                portConLogf("ge: staticdl: %s: word %d (op %02X) holds %08X, table says %08X\n",
                        what, i, op, (unsigned) dl[i].words.w1, (unsigned) want);
            }
            else
            {
                dl[i].words.w1 = want;
            }
            k++;
        }
    }
    if (k != n)
    {
        portConLogf("ge: staticdl: %s: %d pointer words, table has %d\n", what, k, n);
    }
}
