/* Monitor animations served from the ROM: Rare's monitor image command lists
 * rebuilt with host pointers, checked against the compiled ones.
 * Moved out of src/game/propobj.c. */

/*---------------------------------------------------------------------

	File		propobj.c

	Comments	Prop Objects code.

  ---------------------------------------------------------------------*/

#include <ultra64.h>
#include "port_util.h" /* portEnv*: cached environment switches */
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <math.h>
#include <PR/libaudio.h>
#include <assets/oddtextures.h>
#include <bondgame.h>
#include <boss.h>
#include <limits.h>
#include <music.h>
#include <memp.h>
#include <snd.h>
#include <gbi_extension.h>
#include "propobj.h"
#include "assets/obseg/text/LpropobjE.h"
#include "bg.h"
#include "bgfog.h"
#include "bondaicommands.h"
#include "bondinv.h"
#include "bondview.h"
#include "chr.h"
#include "chrai.h"
#include "chraction.h"
#include "chrobjdata.h"
#include "explosion.h"
#include "fr.h"
#include "glass.h"
#include "gun.h"
#include "image_bank.h"
#include "lv.h"
#include "language.h"
#include "math_floor.h"
#include "math_asinfacosf.h"
#include "math_atan2f.h"
#include "matrixmath.h"
#include "model.h"
#include "objecthandler.h"
#include "objective_status.h"
#include "player.h"
#include "quaternion.h"
#include "random.h"
#include "stan.h"
#include "stanintersection.h"
#include "tex.h"
#include "textrelated.h"
#include "vtxstore.h"
/* PORT: these declare functions this file called undeclared (implicit int on 64-bit) */
#include "chrObjRandom.h"
#include "debugmenu_handler.h"
#include "dyn.h"
#include "front.h"
#include "loadobjectmodel.h"
#include "othermodemicrocode.h"
#include <string.h>
#include "cartconst.h"     /* CART_ITEMSW: the pickup text's item switch as this cart's table has it */
#include "port_game.h"
#include "frametiming.h"   /* portAnimTicks / portLagStep: sub-field smoothing */
#include "cheat.h"         /* cheatIsActive(CHEAT_PORT_UNLOCK_DOORS) - propdoorInteract */
#include "port_hostptr.h"  /* PORT_IS_HOST_ADDR32 - the served monitor scripts' jump targets */
#include "game_internal.h"

/* Walk one animation by the interpreter's command lengths and fill (64-bit) or
 * verify (32-bit) each MONJUMPTO/MONJUMPCHANCE target from targets[] in order. */
static void portMonAnimFix(u32 *list, s32 nwords, s32 ntargets, ...)
{
    static const u8 lens[16] = { 1, 3, 3, 3, 3, 3, 3, 2, 2, 2, 3, 1, 1, 3, 2, 2 };
    va_list ap;
    s32 i = 0;
    s32 k = 0;

    va_start(ap, ntargets);
    while (i < nwords)
    {
        u32 op = list[i];

        if (op > 0xF)
        {
            portConLogf("ge: monanim: bad command %08X at word %d\n", (unsigned) op, i);
            break;
        }
        if (op == 0x9 || op == 0xA)
        {
            u32 want = (k < ntargets) ? (u32) (uintptr_t) va_arg(ap, u32 *) : 0;

            if (k >= ntargets || (list[i + 1] != 0 && list[i + 1] != want))
            {
                portConLogf("ge: monanim: word %d holds %08X, table says %08X\n", i, (unsigned) list[i + 1], (unsigned) want);
            }
            else
            {
                list[i + 1] = want;
            }
            k++;
        }
        i += lens[op];
    }
    va_end(ap);
    if (k != ntargets)
    {
        portConLogf("ge: monanim: %d jump targets, table has %d\n", k, ntargets);
    }
}

#define MONFIX(list, n, ...) portMonAnimFix(list, sizeof(list) / sizeof(u32), n, __VA_ARGS__)

/* every monitor animation with a jump target, in source order */
void portMonAnimFixup(void)
{
    static s32 done;

    if (done)
    {
        return;
    }
    done = 1;
    MONFIX(monAnimRadarSub1, 1, monAnimRadarSub3);
    MONFIX(monAnimRadarSub2, 1, monAnimRadarSub3);
    MONFIX(monAnimRadarSub3, 2, monAnimRadarSub1, monAnimRadarSub2);
    MONFIX(monAnim0BRadar, 1, monAnimRadarSub2);
    MONFIX(monAnim15RandomSeven, 8, monAnim04WavePattern, monAnim11KarlYelling, monAnim08RedBarGraph, monAnim09BlueBarGraph,
           monAnim0AGreenBarGraph, monAnim06RedTextDown, monAnim07GreenTextDown, monAnim05GreenTextUp);
    MONFIX(monAnim16RandomFour, 4, monAnim03ThreeWavePattern, monAnim08RedBarGraph, monAnim05GreenTextUp, monAnim17RandImageEffect);
    MONFIX(monAnim17RandImageEffect, 10, monRandEffectChanceSHUTTLE1, monRandEffectChanceSHUTTLE2, monRandEffectChanceEARTHFULL1,
           monRandEffectChanceEARTHFULL2, monRandEffectChanceBLUESTARS, monRandEffectChanceGALAXY1, monRandEffectChanceGALAXY2,
           monRandEffectChanceEARTHTEXT, monRandEffectChanceTARGETEARTH, monRandEffectChanceGALAXY3);
    MONFIX(monRandEffectChanceSHUTTLE1, 1, monRandChanceScrollOrZoomRandRGBN);
    MONFIX(monRandEffectChanceSHUTTLE2, 1, monRandChanceScrollOrZoomRandRGBN);
    MONFIX(monRandEffectChanceEARTHFULL1, 1, monRandChanceScrollOrZoomRandRGBN);
    MONFIX(monRandEffectChanceEARTHFULL2, 1, monRandChanceScrollOrZoomRandRGBN);
    MONFIX(monRandEffectChanceBLUESTARS, 1, monRandChanceScrollOrZoomRandRGBN);
    MONFIX(monRandEffectChanceGALAXY1, 1, monRandChanceScrollOrZoomRandRGBN);
    MONFIX(monRandEffectChanceGALAXY2, 1, monRandChanceScrollOrZoomRandRGBN);
    MONFIX(monRandEffectChanceEARTHTEXT, 1, monRandChanceScrollOrZoomRandRGBN);
    MONFIX(monRandEffectChanceTARGETEARTH, 1, monRandChanceScrollOrZoomRandRGBN);
    MONFIX(monRandEffectChanceGALAXY3, 1, monRandChanceScrollOrZoomRandRGBN);
    MONFIX(monRandChanceScrollOrZoomRandRGBN, 4, monRandChanceScrollOrZoomRed, monRandChanceScrollOrZoomGreen,
           monRandChanceScrollOrZoomBlue, monRandChanceScrollOrZoom);
    MONFIX(monRandChanceScrollOrZoomRed, 1, monRandChanceScrollOrZoom);
    MONFIX(monRandChanceScrollOrZoomGreen, 1, monRandChanceScrollOrZoom);
    MONFIX(monRandChanceScrollOrZoomBlue, 1, monRandChanceScrollOrZoom);
    MONFIX(monRandChanceScrollOrZoom, 6, monAnim27RandomEffectScrollRight, monAnim28RandomEffectScrollUpFast,
           monAnim29RandomEffectScrollUp, monAnim2ARandEffectScrollZoom1, monAnim2ARandEffectScrollZoom2,
           monAnim2CRandEffectWaitRoute);
    MONFIX(monAnim27RandomEffectScrollRight, 1, monAnim2CRandEffectWaitRoute);
    MONFIX(monAnim28RandomEffectScrollUpFast, 1, monAnim2CRandEffectWaitRoute);
    MONFIX(monAnim29RandomEffectScrollUp, 1, monAnim2CRandEffectWaitRoute);
    MONFIX(monAnim2ARandEffectScrollZoom1, 1, monAnim2CRandEffectWaitRoute);
    MONFIX(monAnim2ARandEffectScrollZoom2, 1, monAnim2CRandEffectWaitRoute);
    MONFIX(monAnim2CRandEffectWaitRoute, 3, monRandChanceScrollOrZoomRandRGBN, monAnim2DRandEffectFlash, monAnim17RandImageEffect);
    MONFIX(monAnim2DRandEffectFlash, 1, monAnim17RandImageEffect);
}

/* MONITOR SCRIPTS FROM THE CART (docs/port/cart-code.md Part 3). The scripts
 * above are compiled in; a mod's are in its data segment (16 of 347 change
 * them: Goldfinger, TND, TSWLM, Heist, Gasworks, Training -1, ...), and most
 * of those also repack them, so monitorSetImageByNum's `lui a2 / addiu a2`
 * per case points elsewhere on the cart. At every serve: decode THIS cart's
 * monitorSetImageByNum (its switch bound, its case table in the data segment,
 * each case's lui/addiu), the destroyed-screen sites and the three initial
 * controllers, then copy every script reachable from those roots out of the
 * cart (big-endian words -> native), translating each MONJUMPTO /
 * MONJUMPCHANCE target (an N64 address) to the served copy. MONUSEIMAGE
 * holds an index into monitorimages (the served image path); a pointer
 * (>= 100) is refused. Anything that does not decode keeps every compiled
 * script. A result identical to the compiled scripts (the stock cart) serves
 * nothing. The served copy is a static array (inside the 32-bit window the
 * u32 targets need). GE_MONANIM=0 / GE_CDATA=0 keep the compiled scripts. */
static const u8 sMonLens[16] = { 1, 3, 3, 3, 3, 3, 3, 2, 2, 2, 3, 1, 1, 3, 2, 2 };
u32 sMonSrv[MONSRV_WORDS];
static struct { u32 va, end, at; } sMonRun[MONSRV_RUNS];
static s32 sMonNumRuns, sMonUsed;
u32 *sMonSrvRoot[MONSRV_IDS];
u32 *sMonSrvDefault;
static u32 *sMonSrvInit[4];        /* for monAnim00Bond, monAnim34, monAnim35Taser (the initial controllers), monAnim33BlackSolid (a destroyed screen) */
s32 sMonSrvCount;
s32 sMonSrvOn;
s32 sMonSrvLogged;          /* GE_ROMDBG=1: the first screens that play a served script */

static s32 monCartWord(u32 va, u32 *out)
{
    u32 size = 0;
    const u8 *cd = romdataCdata(&size);
    const u8 *p = NULL;

    if (va & 3u)
    {
        return 0;
    }
    if (cd != NULL && va >= romdataCdataVaddr() && va - romdataCdataVaddr() + 4u <= size)
    {
        p = cd + (va - romdataCdataVaddr());
    }
    if (p == NULL)
    {
        return 0;
    }
    *out = ((u32) p[0] << 24) | ((u32) p[1] << 16) | ((u32) p[2] << 8) | p[3];
    return 1;
}

static s32 monRunOf(u32 va)
{
    s32 i;

    for (i = 0; i < sMonNumRuns; i++)
    {
        if (va >= sMonRun[i].va && va < sMonRun[i].end)
        {
            return i;
        }
    }
    return -1;
}

/* copy the script at `va` (what it jumps to goes on `todo`); 0 = refused */
static s32 monCopyFrom(u32 va, u32 *todo, s32 *ntodo, const char **why)
{
    u32 p = va, op, w;
    s32 i, n;

    if (monRunOf(va) >= 0)
    {
        return 1;
    }
    for (;;)
    {
        if (!monCartWord(p, &op) || op > 0xFu)
        {
            *why = "a command that does not decode";
            return 0;
        }
        for (i = 1; i < sMonLens[op]; i++)
        {
            if (!monCartWord(p + 4u * (u32) i, &w))
            {
                *why = "a script running off the cart's data";
                return 0;
            }
            if (op == 0x7u && w >= 100u)
            {
                *why = "an image given as a pointer";
                return 0;
            }
            if ((op == 0x9u || op == 0xAu) && i == 1)
            {
                if (*ntodo >= MONSRV_TODO)
                {
                    *why = "too many jumps";
                    return 0;
                }
                todo[(*ntodo)++] = w;
            }
        }
        p += 4u * sMonLens[op];
        if (op == 0x9u || op == 0xBu || op == 0xCu)
        {
            break;
        }
        if (p - va > 4u * 4096u)
        {
            *why = "a script with no end";
            return 0;
        }
    }
    n = (s32) ((p - va) / 4u);
    if (sMonNumRuns >= MONSRV_RUNS || sMonUsed + n > MONSRV_WORDS)
    {
        *why = "more script than the served copy holds";
        return 0;
    }
    sMonRun[sMonNumRuns].va = va;
    sMonRun[sMonNumRuns].end = p;
    sMonRun[sMonNumRuns].at = (u32) sMonUsed;
    for (i = 0; i < n; i++)
    {
        monCartWord(va + 4u * (u32) i, &sMonSrv[sMonUsed + i]);
    }
    sMonUsed += n;
    sMonNumRuns++;
    return 1;
}

static u32 *monServed(u32 va)
{
    s32 r = monRunOf(va);

    return (r < 0 || (va & 3u)) ? NULL : &sMonSrv[sMonRun[r].at + (va - sMonRun[r].va) / 4u];
}

/* the same script, command for command, jump target for jump target */
static s32 monSame(u32 *a, u32 *b)
{
    u32 *pa[128], *pb[128], *seena[256], *seenb[256];
    s32 np = 0, ns = 0, i, k;

    if (a == NULL || b == NULL)
    {
        return a == b;
    }
    pa[np] = a;
    pb[np++] = b;
    while (np > 0)
    {
        np--;
        a = pa[np];
        b = pb[np];
        for (k = 0; k < ns && !(seena[k] == a && seenb[k] == b); k++)
        {
        }
        if (k < ns)
        {
            continue;
        }
        if (ns >= 256)
        {
            return 0;
        }
        seena[ns] = a;
        seenb[ns++] = b;
        for (;;)
        {
            u32 op = a[0];

            if (op != b[0] || op > 0xFu)
            {
                return 0;
            }
            for (i = 1; i < sMonLens[op]; i++)
            {
                if ((op == 0x9u || op == 0xAu) && i == 1)
                {
                    if (np >= 128)
                    {
                        return 0;
                    }
                    pa[np] = (u32 *) (uintptr_t) a[1];
                    pb[np++] = (u32 *) (uintptr_t) b[1];
                }
                else if (a[i] != b[i])
                {
                    return 0;
                }
            }
            a += sMonLens[op];
            b += sMonLens[op];
            /* a compiled array ends at its last command: Rare's "100%" chance
             * jumps (0xFFFF) fall through to the next script in memory once
             * in 65536 draws - the cart's copy keeps what follows, the
             * compiled one has no defined next word to compare */
            if (op == 0x9u || op == 0xBu || op == 0xCu || (op == 0xAu && a[-1] >= 0xFFFFu && b[-1] >= 0xFFFFu))
            {
                break;
            }
        }
    }
    return 1;
}

/* romdata.c romdataServe, at every cart load and soft reset */
void portMonAnimServeFromRom(void)
{
    /* the destroyed-screen sites (monAnim33BlackSolid, the PROPDEF_MONITOR /
     * MULTI_MONITOR destroy path) */
    static const u32 destroyPairs[5][2] = { { 0x7F04E5DCu, 0x7F04E5E4u }, { 0x7F04E610u, 0x7F04E618u }, { 0x7F04E61Cu, 0x7F04E620u },
                                            { 0x7F04E62Cu, 0x7F04E630u }, { 0x7F04E63Cu, 0x7F04E640u } };
    /* g_InitialMonitorAnimController / Unknown / Taser: the first field is the script */
    static const u32 initAt[3] = { 0x8002A260u, 0x8002A2D4u, 0x8002A348u };
    static const u32 initStock[3] = { 0x80030B74u, 0x80031F00u, 0x80031F44u };
    static u32 todo[MONSRV_TODO];
    u32 *compiledInit[4];
    u32 roots[MONSRV_IDS], initRoots[4], dflt = 0, jt = 0, bound = 0, pc, luiHi[32], w;
    s32 ntodo = 0, i, ok = 1, differ = 0, differFixed = 0;
    const char *why = "";
    const char *e = getenv("GE_MONANIM");
    u32 rsize = 0;

    compiledInit[0] = monAnim00Bond;
    compiledInit[1] = monAnim34;
    compiledInit[2] = monAnim35Taser;
    compiledInit[3] = monAnim33BlackSolid;
    sMonSrvOn = 0;
    sMonNumRuns = 0;
    sMonUsed = 0;
    sMonSrvCount = 0;
    sMonSrvLogged = 0;
    portMonAnimFixup();
    if ((e != NULL && e[0] == '0') || !romdataCdataEnabled() || romdataRom(&rsize) == NULL)
    {
        return;
    }
    /* THIS cart's monitorSetImageByNum: `sltiu at,a1,N` (the bound), the
     * default `lui a2 / addiu a2` before the case jump, `lui at / lw t6,lo(at)`
     * (the case table, in the data segment) */
    memset(luiHi, 0, sizeof(luiHi));
    for (pc = MONSRV_FN; pc < MONSRV_FNEND; pc += 4)
    {
        u32 op, rs, rt;
        s32 imm;

        w = portCartCodeCartWord(pc);
        op = w >> 26;
        rs = (w >> 21) & 31u;
        rt = (w >> 16) & 31u;
        imm = (s16) (w & 0xFFFFu);
        if (op == 0x0Bu && bound == 0)
        {
            bound = w & 0xFFFFu;
        }
        else if (op == 0x0Fu)
        {
            luiHi[rt] = (w & 0xFFFFu) << 16;
        }
        else if (op == 0x09u && rs == rt && luiHi[rs] != 0 && dflt == 0)
        {
            dflt = luiHi[rs] + (u32) imm;
        }
        else if (op == 0x23u && luiHi[rs] != 0)
        {
            jt = luiHi[rs] + (u32) imm;
            break;
        }
    }
    if (bound == 0 || bound > MONSRV_IDS || jt == 0 || dflt == 0)
    {
        ok = 0;
        why = "its monitorSetImageByNum is not the stock switch";
    }
    for (i = 0; ok && i < (s32) bound; i++)
    {
        u32 t = 0, a, b2, c;

        if (!monCartWord(jt + 4u * (u32) i, &t) || t < MONSRV_FN || t >= MONSRV_FNEND)
        {
            ok = 0;
            why = "a case outside monitorSetImageByNum";
            break;
        }
        a = portCartCodeCartWord(t);
        b2 = portCartCodeCartWord(t + 4);
        c = portCartCodeCartWord(t + 8);
        if (a == (0x0C000000u | ((MONSRV_SAVE & 0x0FFFFFFFu) >> 2)))
        {
            roots[i] = dflt;   /* the case jumps straight to the call: the default */
        }
        else if ((a >> 26) == 0x0Fu && (b2 >> 26) == 0x09u && ((b2 >> 21) & 31u) == ((a >> 16) & 31u))
        {
            roots[i] = ((a & 0xFFFFu) << 16) + (u32) (s32) (s16) (b2 & 0xFFFFu);
        }
        else if ((a >> 26) == 0x0Fu && (c >> 26) == 0x09u && ((c >> 21) & 31u) == ((a >> 16) & 31u))
        {
            roots[i] = ((a & 0xFFFFu) << 16) + (u32) (s32) (s16) (c & 0xFFFFu);
        }
        else
        {
            ok = 0;
            why = "a case that is not `lui a2 / addiu a2`";
        }
    }
    if (ok)
    {
        int pairOk = 1;
        u32 d = 0;

        for (i = 0; i < 3; i++)
        {
            if (!monCartWord(initAt[i], &initRoots[i]) || initRoots[i] < 0x80000000u || initRoots[i] >= 0x80800000u)
            {
                initRoots[i] = initStock[i];
            }
        }
        for (i = 0; i < 5 && pairOk; i++)
        {
            u32 v = romdataCodeLuiAddiu(destroyPairs[i][0], destroyPairs[i][1], &pairOk);

            pairOk = pairOk && (i == 0 || v == d);
            d = v;
        }
        /* a rewritten destroy path: the cart's own black screen (id 51) */
        initRoots[3] = pairOk ? d : (bound > 51 ? roots[51] : dflt);
        for (i = 0; i < (s32) bound; i++)
        {
            todo[ntodo++] = roots[i];
        }
        todo[ntodo++] = dflt;
        for (i = 0; i < 4; i++)
        {
            todo[ntodo++] = initRoots[i];
        }
        while (ok && ntodo > 0)
        {
            u32 va = todo[--ntodo];

            ok = monCopyFrom(va, todo, &ntodo, &why);
        }
    }
    if (ok)
    {
        /* jump targets: N64 address -> the served copy */
        s32 r;

        for (r = 0; r < sMonNumRuns && ok; r++)
        {
            u32 *s = &sMonSrv[sMonRun[r].at];
            u32 *end = s + (sMonRun[r].end - sMonRun[r].va) / 4u;

            while (s < end)
            {
                if (s[0] == 0x9u || s[0] == 0xAu)
                {
                    u32 *host = monServed(s[1]);

                    if (host == NULL || !PORT_IS_HOST_ADDR32(host))
                    {
                        ok = 0;
                        why = "a jump to no script";
                        break;
                    }
                    s[1] = (u32) (uintptr_t) host;
                }
                s += sMonLens[s[0]];
            }
        }
    }
    if (!ok)
    {
        sMonNumRuns = 0;
        sMonUsed = 0;
        portConLogf("ge: monanim: this cart's monitor scripts were not served (%s) - the compiled ones play\n", why);
        return;
    }
    for (i = 0; i < (s32) bound; i++)
    {
        MonitorRecord tmp;

        sMonSrvRoot[i] = monServed(roots[i]);
        monitorSetImageByNum(&tmp, i);   /* the compiled script for this id (sMonSrvOn is 0 here) */
        if (!monSame(sMonSrvRoot[i], (u32 *) tmp.cmdlist))
        {
            differ++;
        }
    }
    sMonSrvDefault = monServed(dflt);
    for (i = 0; i < 4; i++)
    {
        sMonSrvInit[i] = monServed(initRoots[i]);
        if (!monSame(sMonSrvInit[i], compiledInit[i]))
        {
            differFixed++;
        }
    }
    if (differ == 0 && differFixed == 0 && bound == 52 && monSame(sMonSrvDefault, monAnim00Bond))
    {
        if (romdataCdataVerbose())
        {
            portConLogf("ge: monanim: this cart's monitor scripts are identical to the compiled ones (%d ids, %d scripts)\n", (int) bound,
                        sMonNumRuns);
        }
        return;
    }
    sMonSrvCount = (s32) bound;
    sMonSrvOn = 1;
    portConLogf("ge: monanim: monitor scripts served from the cart: %d of its %d screen ids and %d of the 4 fixed scripts (initial, taser, "
                "destroyed) differ from the compiled ones; %d scripts, %d words copied, jump targets translated to the copy\n",
                differ, (int) bound, differFixed, sMonNumRuns, sMonUsed);
}

/* How many entries the monitor image table holds (s_monitorimages,
 * assets/oddtextures.c: 50). Weak: whatever serves a cart's own, longer
 * image table overrides it with that table's count. */
__attribute__((weak)) s32 portMonitorImageCount(void)
{
    return 50;
}

/* the served script for a compiled one an initial controller or the
 * destroyed-screen path names directly */
void portMonAnimRedirect(MonitorRecord *screen)
{
    u32 *compiled[4];
    s32 i;

    compiled[0] = monAnim00Bond;
    compiled[1] = monAnim34;
    compiled[2] = monAnim35Taser;
    compiled[3] = monAnim33BlackSolid;
    for (i = 0; i < 4; i++)
    {
        if ((u32 *) screen->cmdlist == compiled[i] && sMonSrvInit[i] != NULL)
        {
            screen->cmdlist = sMonSrvInit[i];
            return;
        }
    }
}

