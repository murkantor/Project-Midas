#include <ultra64.h>
#include "math_atan2f.h"
#include "textrelated.h"
#include "front.h"
#include "fr.h"
#include "player.h"
#include "othermodemicrocode.h"
#include "image_bank.h"
/* PORT: these declare functions this file called undeclared (implicit int on 64-bit) */
#include "cheat.h"
#include "port_game.h"
#include <stdio.h>
#include <stdlib.h>
#include "lv.h"


/* PORT: Radar Height (midas.ini [display] mp_radar_height, a host rule online;
 * docs/port/mp-player-options.md "Radar Height"). Murk 2026-12-13: "let's use their logic and
 * glyphs" - Perfect Dark's radar_draw_dot: the other player's position against the viewer's, more
 * than 250 units up is the up triangle, more than 250 down the down one, else the dot; one
 * threshold, nothing darker further away. */
#define RADAR_HEIGHT_UNITS 250.0f

extern s32 portMpRadarHeight(void);   /* video.c; weak headless default in libultra_shim.c */

/* 0 = the dot, 1 = above (triangle up), -1 = below (down) */
static s32 radarHeightGlyph(s32 other, f32 *dy, s32 *dark)
{
    *dy = g_playerPointers[other]->prop->pos.y - g_CurrentPlayer->prop->pos.y;
    *dark = 0;
    return (*dy > RADAR_HEIGHT_UNITS) ? 1 : (*dy < -RADAR_HEIGHT_UNITS) ? -1 : 0;
}

/* Perfect Dark's triangles, rectangle for rectangle (radar_draw_dot): a 5 x 3 base and a 3 x 1 tip
 * in the dot's black, a 3 x 1 row and a 1 x 1 point of the colour inside them */
static Gfx *radarHeightDraw(Gfx *DL, s32 x, s32 y, s32 up, u32 colour)
{
    if (up)
    {
        DL = microcode_constructor_related_to_menus(DL, x - 3, y - 1, x + 2, y + 2, 0x40);
        DL = microcode_constructor_related_to_menus(DL, x - 2, y - 2, x + 1, y - 1, 0x40);
        DL = microcode_constructor_related_to_menus(DL, x - 2, y + 0, x + 1, y + 1, colour);
        return microcode_constructor_related_to_menus(DL, x - 1, y - 1, x + 0, y + 0, colour);
    }
    DL = microcode_constructor_related_to_menus(DL, x - 3, y - 2, x + 2, y + 1, 0x40);
    DL = microcode_constructor_related_to_menus(DL, x - 2, y + 1, x + 1, y + 2, 0x40);
    DL = microcode_constructor_related_to_menus(DL, x - 2, y - 1, x + 1, y + 0, colour);
    return microcode_constructor_related_to_menus(DL, x - 1, y + 0, x + 0, y + 1, colour);
}

/* GE_RADARDBG=1: each viewer's other players - dy and the glyph - every 60th
 * radar draw of that viewer, and whenever a glyph changes (the headless proof) */
static void radarHeightLog(s32 viewer, s32 other, f32 dy, s32 glyph, s32 dark, s32 on)
{
    static s32 dbg = -1;
    static s32 last[MAX_PLAYER_COUNT][MAX_PLAYER_COUNT];
    static u32 count[MAX_PLAYER_COUNT];
    s32 code;

    if (dbg < 0)
    {
        const char *e = getenv("GE_RADARDBG");

        dbg = (e != NULL && e[0] == '1');
    }
    if (!dbg || viewer < 0 || viewer >= MAX_PLAYER_COUNT || other < 0 || other >= MAX_PLAYER_COUNT)
    {
        return;
    }
    code = on ? (((glyph + 1) << 1) | dark) + 1 : 99;
    if (other == ((viewer == 0) ? 1 : 0))
    {
        count[viewer]++;
    }
    if (code == last[viewer][other] && (count[viewer] % 60) != 0)
    {
        return;
    }
    last[viewer][other] = code;
    fprintf(stderr, "ge: radar: frame %d seat %d sees p%d dy %.1f (%.2f heights) floor %.1f -> %s%s\n",
        g_GlobalTimer, viewer, other, dy, dy / RADAR_HEIGHT_UNITS, g_playerPointers[other]->field_70,
        !on ? "dot (Radar Height off)" : (glyph > 0) ? "up" : (glyph < 0) ? "down" : "dot",
        (on && glyph != 0 && dark) ? " dark" : "");
}

/**
 * NTSC address 0x7F0C6090.
 * PAL address 0x7F0C55A0.
*/

Gfx *display_red_blue_on_radar(Gfx *DL)
{
    s32 padding[4];
    s32 player_count;
    s32 cur_playernum;
    enum MPSCENARIOS current_scenario;
    
    s32 start_left;
    s32 start_top;
    s32 dl_color_1;
    s32 i;
    PropRecord *other_player_prop;
    PropRecord *player_prop;

    f32 temp_f20;
    f32 temp_f22;
    s32 temp_f24;
    f32 temp_f28;
    f32 temp_f2;
    s32 dl_color_2;
    s32 loop_start_left;
    s32 loop_start_top;
    f32 temp_f16;

#if defined(VERSION_EU)
    #define RADAR_TOP_OFFSET 0x1d
    #define RADAR_RECT1_OFFSET 0x13
    #define RADAR_RECT1_D 0x355
    #define RADAR_VERT_SCALE 1.2f
#else
    #define RADAR_TOP_OFFSET 0x1a
    #define RADAR_RECT1_OFFSET 0x10
    #define RADAR_RECT1_D 0x400
    #define RADAR_VERT_SCALE 1.0f
#endif
    
    current_scenario = get_scenario();
    cur_playernum = get_cur_playernum();
    player_count = getPlayerCount();
    
    if (portRegimeCount() == 1)
    {
        return DL;
    }
    
    if ((g_CurrentPlayer->mpmenuon != FALSE) || (g_CurrentPlayer->bonddead != FALSE))
    {
        return DL;
    }
    
    if (cheatIsActive(CHEAT_NO_RADAR_MP) != 0)
    {
        return DL;
    }

    start_left = (viGetViewLeft() + viGetViewWidth()) - 0x29;
    start_top = viGetViewTop() + RADAR_TOP_OFFSET;
    
    if (portViewPlayerCount() >= 3)   /* the layout's count: 1 in Co-Op's full views */
    {   /* Use the same layout in every quadrant: the original nudged the HUD
         * per column to compensate for CRT overscan. With no overscan on PC
         * that just looks misaligned, so every quadrant takes the inner-edge
         * (uncompensated) value. */
        start_left += 0xF;
    }
    
    {   /* HUD Layout Wide: the radar hugs its viewport's right edge (options.c hudLayoutWide) */
        if (hudLayoutWide())
        {
            DL->words.w0 = ((u32) 0x3a << 24) | (0x00FFFFFF & ~(u32) 0x70);   /* PORT_HUD_ANCHOR RIGHT (options.h) */
            DL->words.w1 = 0x20 | portHudAnchorFrac();   /* with the HUD slide */
            DL++;
        }
    }
    {   /* HUD Scale (options.c): the radar is laid out from the view's top-right */
        DL = portHudScaleBegin(DL, (f32) (viGetViewLeft() + viGetViewWidth()), (f32) viGetViewTop());
    }
    texSelect(&DL, mpradarimages, 2, 0, 2);

    DL = microcode_constructor(DL);

    gDPSetCombineLERP(DL++, 0, 0, 0, PRIMITIVE, PRIMITIVE, 0, TEXEL0, 0, 0, 0, 0, PRIMITIVE, PRIMITIVE, 0, TEXEL0, 0);
    gDPSetPrimColor(DL++, 0, 0, 0x00, 0x00, 0x00, 0xA0);

    gSPTextureRectangle(
        DL++,
        (start_left - 0x10) << 2,
        (start_top - RADAR_RECT1_OFFSET) << 2,
        (start_left + 0x10) << 2,
        (start_top + RADAR_RECT1_OFFSET) << 2,
        G_TX_RENDERTILE,
        0x10,
        0x10,
        0x400,
        RADAR_RECT1_D);
    
    DL = microcode_constructor_related_to_menus(DL, start_left - 2, start_top - 2, start_left + 2, start_top + 2, 0x40);
    
    /* PORT: teams in any scenario (front.c portMpColourSide): the team's colour,
     * else Flag Tag / Golden Gun's holder colour as Rare's */
    if (portMpColourSide(cur_playernum) >= 0)
    {
        dl_color_1 = (portMpTeamRGB(portMpColourSide(cur_playernum), 0) << 8) | 0xFF;   /* red, blue, green, gold */
        
        DL = microcode_constructor_related_to_menus(DL, start_left - 1, start_top - 1, start_left + 1, start_top + 1, dl_color_1);
    }
    else
    {
        DL = microcode_constructor_related_to_menus(DL, start_left - 1, start_top - 1, start_left + 1, start_top + 1, -0x60);
    }

    for (i = 0; i < player_count; i++)
    {
        if (i != cur_playernum)
        {
            if (g_playerPointers[i]->bonddead == FALSE)
            {
                f32 tt1;
                other_player_prop = g_playerPointers[i]->prop;
                player_prop = g_CurrentPlayer->prop;

                temp_f20 = other_player_prop->pos.f[0] - player_prop->pos.f[0];
                temp_f22 = other_player_prop->pos.f[2] - player_prop->pos.f[2];
                
                temp_f28 = ((atan2f(temp_f20, temp_f22) * 180.0f) / M_PI_F) + g_CurrentPlayer->vv_theta + 180.0f;
                
                temp_f24 = 16;
                temp_f16 = 4000;

                tt1 = (temp_f24 / temp_f16);
                temp_f2 = sqrtf((temp_f20 * temp_f20) + (temp_f22 * temp_f22)) * tt1;
            
                if (portMpColourSide(i) >= 0)
                {
                    if (temp_f2 < temp_f24)
                    {
                        if (portMpColourSide(i) == 0)
                        {
                            dl_color_2 = 0xFF0000A0;
                        }
                        else
                        {
                            dl_color_2 = (portMpTeamRGB(portMpColourSide(i), 1) << 8) | 0xFF;
                        }
                    }
                    else
                    {
                        temp_f2 = temp_f24;
                        if (portMpColourSide(i) == 0)
                        {
                            dl_color_2 = 0xFF000060;
                        }
                        else
                        {
                            dl_color_2 = (portMpTeamRGB(portMpColourSide(i), 1) << 8) | 0xB0;
                        }
                    }
                }
                else
                {
                    dl_color_2 = 0xFFFF0060;
                    if (temp_f2 < temp_f24)
                    {
                        dl_color_2 = 0xFFFF00A0;
                    }
                    else
                    {
                        temp_f2 = temp_f24;
                    }
                }

                // 0.017453292f = DegToRad(1)
                loop_start_left = (s32) (sinf(temp_f28 * 0.017453292f) * temp_f2) + start_left;
                loop_start_top = (s32) (cosf(temp_f28 * 0.017453292f) * temp_f2 * RADAR_VERT_SCALE) + start_top;
                
                {   /* Radar Height: a player more than 250 units above / below is a triangle */
                    f32 dy;
                    s32 dark;
                    const s32 on = portMpRadarHeight();
                    const s32 glyph = radarHeightGlyph(i, &dy, &dark);

                    radarHeightLog(cur_playernum, i, dy, glyph, dark, on);
                    if (on && glyph != 0)
                    {
                        DL = radarHeightDraw(DL, loop_start_left, loop_start_top, glyph > 0, (u32) dl_color_2);
                        continue;
                    }
                }
                DL = microcode_constructor_related_to_menus(DL, loop_start_left - 2, loop_start_top - 2, loop_start_left + 2, loop_start_top + 2, 0x40);
                DL = microcode_constructor_related_to_menus(DL, loop_start_left - 1, loop_start_top - 1, loop_start_left + 1, loop_start_top + 1, dl_color_2);
            }
        }
    }

    {   /* PORT: the modes' places (game_modes.c portModeRadar): King of the Hill's hill, as Perfect
         * Dark's radar has it, and Capture the Flag's flags - a hollow square larger than a player's dot,
         * in the place's colour, held at the rim when far */
        extern s32 portModeRadar(s32 k, coord3d *pos, u32 *rgb, s32 *skip);
        coord3d place;
        u32 rgb;
        s32 k, skip;

        for (k = 0; portModeRadar(k, &place, &rgb, &skip); k++)
        {
            const f32 hx = place.x - g_CurrentPlayer->prop->pos.f[0];
            const f32 hz = place.z - g_CurrentPlayer->prop->pos.f[2];
            const f32 ang = ((atan2f(hx, hz) * 180.0f) / M_PI_F) + g_CurrentPlayer->vv_theta + 180.0f;
            f32 r = sqrtf(hx * hx + hz * hz) * (16.0f / 4000.0f);
            s32 px, py;

            if (skip)
            {
                continue;
            }
            if (r > 16.0f)
            {
                r = 16.0f;
            }
            px = (s32) (sinf(ang * 0.017453292f) * r) + start_left;
            py = (s32) (cosf(ang * 0.017453292f) * r * RADAR_VERT_SCALE) + start_top;
            {   /* Murk 2026-12-13: "the colour as the border and inside be transparent ... one pixel smaller,
                 * and make the square go around the player icon, but give it the same level of transparency
                 * as the current dark border" - a frame a pixel thick where a player's dot has its dark
                 * border (the dot's 3 x 3 inside it), at that border's alpha */
                const s32 col = (s32) ((rgb << 8) | ((rgb & 0x01000000u) ? 0xFF : 0x40));   /* solid around a flag's carrier */

                DL = microcode_constructor_related_to_menus(DL, px - 2, py - 2, px + 2, py - 1, col);
                DL = microcode_constructor_related_to_menus(DL, px - 2, py + 1, px + 2, py + 2, col);
                DL = microcode_constructor_related_to_menus(DL, px - 2, py - 1, px - 1, py + 1, col);
                DL = microcode_constructor_related_to_menus(DL, px + 1, py - 1, px + 2, py + 1, col);
            }
        }
    }

    {
        DL = portHudScaleEnd(DL);
        if (hudLayoutWide())
        {
            DL->words.w0 = ((u32) 0x3a << 24) | (0x00FFFFFF & ~(u32) 0x70);   /* PORT_HUD_ANCHOR_OFF */
            DL->words.w1 = 0;
            DL++;
        }
    }
    return combiner_bayer_lod_perspective(DL);

    #undef RADAR_TOP_OFFSET
    #undef RADAR_RECT1_OFFSET
    #undef RADAR_RECT1_D
    #undef RADAR_VERT_SCALE
}
