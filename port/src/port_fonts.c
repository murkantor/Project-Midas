/**
 * port_fonts.c - the player's own TTF / OTF fonts in place of the cart's two
 * Latin bitmap fonts, Zurich Bold and Bank Gothic (docs/port/external-fonts.md).
 *
 * Both typefaces are licensed, so no font ships with the game: it looks in
 * Data/Textures/Base/Font/ for a .ttf / .otf / .ttc whose name holds "zurich" and one whose
 * name holds "bank". No file = the cart's own glyphs, per font.
 *
 * Pictures only. Text layout (textMeasure, textWrap, the pen) reads the cart's
 * widths, baselines and kerning, which are never touched, so every menu lays
 * out as before. A picture is fitted to its cart glyph: one vertical scale and
 * baseline for the whole font, one horizontal scale, centred on the cart
 * glyph's ink; a glyph that would leave its cell is squeezed into it.
 *
 * Threads: portFontFit runs on the main thread (load_font_tables). It returns
 * a set number the text code puts in the display list; a set is complete
 * before its number exists and is never changed or freed, so the render thread
 * reads it without a lock.
 */
#ifdef GE_VIDEO
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <dirent.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <direct.h>
#endif
#include <ultra64.h>
#include <bondtypes.h>
#include "port_host.h"
#include "port_fonts.h"

/* include/math.h (the game's) declares no floor / ceil / fabs, and an undeclared
 * one returns an int's worth of garbage: name the compiler's own */
#define STBTT_ifloor(x)  ((int) __builtin_floor(x))
#define STBTT_iceil(x)   ((int) __builtin_ceil(x))
#define STBTT_sqrt(x)    __builtin_sqrt(x)
#define STBTT_pow(x, y)  __builtin_pow(x, y)
#define STBTT_fmod(x, y) __builtin_fmod(x, y)
#define STBTT_cos(x)     __builtin_cos(x)
#define STBTT_acos(x)    __builtin_acos(x)
#define STBTT_fabs(x)    __builtin_fabs(x)
#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#include "../external/stb/stb_truetype.h"
#pragma GCC diagnostic pop

extern void portConLogf(const char *fmt, ...);
extern char *strrchr(const char *, int);   /* include/string.h has none: implicit int cuts the pointer on x64 */

#define FONT_DIR     "Data/Textures/Base/Font"
#define FONT_GLYPHS  94              /* 0x21 .. 0x7E */
#define FONT_SETS    16              /* one per font and cart: a mod's cart may bring its own cells */
#define FONT_MAXFILE (32 * 1024 * 1024)

struct fontpic { unsigned char *a8, *line; int cw, ch; };   /* the letter, its outline */
struct fontset { int which; uint32_t hash; struct fontpic pic[FONT_GLYPHS]; };

static struct fontset *sSets[FONT_SETS + 1];   /* [0] unused: set 0 = none */
static int sSetCount;

static struct fontfile { int state; stbtt_fontinfo info; } sFiles[PORT_FONT_COUNT];   /* 0 untried, 1 loaded, -1 none */
static const struct { const char *key, *prefer[2], *name; } sWant[PORT_FONT_COUNT] = {
    { "bank",   { "medium", "md" }, "Bank Gothic" },
    { "zurich", { "bold",   "bd" }, "Zurich Bold" },
};

static int fontHasWord(const char *name, const char *word)
{
    const size_t n = strlen(word);

    for (; *name != '\0'; name++)
    {
        size_t i = 0;

        while (i < n && name[i] != '\0' && (name[i] | 0x20) == word[i])
        {
            i++;
        }
        if (i == n)
        {
            return 1;
        }
    }
    return 0;
}

static int fontIsFontName(const char *name)
{
    const char *dot = strrchr(name, '.');

    return name[0] != '.' && dot != NULL && strlen(dot) == 4
        && (fontHasWord(dot, "ttf") || fontHasWord(dot, "otf") || fontHasWord(dot, "ttc"));
}

/* the file for one font: its key word, then the weight the cart uses, then the plainest
 * (shortest) name - "Zurich Bold" over "Zurich Bold Italic" - then alphabetical */
static int fontFind(int which, char *out, size_t cap)
{
    DIR *d = opendir(portRootPath(FONT_DIR));
    struct dirent *e;
    int best = -1;

    if (d == NULL)
    {
        return 0;
    }
    while ((e = readdir(d)) != NULL)
    {
        int weight;

        if (!fontIsFontName(e->d_name) || !fontHasWord(e->d_name, sWant[which].key) || strlen(e->d_name) >= cap)
        {
            continue;
        }
        weight = fontHasWord(e->d_name, sWant[which].prefer[0]) || fontHasWord(e->d_name, sWant[which].prefer[1]);
        if (weight > best
            || (weight == best && (strlen(e->d_name) < strlen(out)
                                   || (strlen(e->d_name) == strlen(out) && strcmp(e->d_name, out) < 0))))
        {
            best = weight;
            strcpy(out, e->d_name);
        }
    }
    closedir(d);
    return best >= 0;
}

static int fontOpen(int which)
{
    struct fontfile *f = &sFiles[which];
    char name[256] = "";
    char rel[300];
    FILE *fp;
    long size;
    unsigned char *data;
    int ofs;

    if (f->state != 0)
    {
        return f->state > 0;
    }
    f->state = -1;
    if (getenv("GE_NOFONTS") != NULL)   /* A/B: the cart's fonts */
    {
        return 0;
    }
    {   /* a fresh install shows where the files go */
        const char *dir = portRootPath(FONT_DIR);
        struct stat st;

        if (stat(dir, &st) != 0)
        {
#ifdef _WIN32
            _mkdir(dir);
#else
            mkdir(dir, 0755);
#endif
        }
    }
    if (!fontFind(which, name, sizeof(name)))
    {
        return 0;
    }
    snprintf(rel, sizeof(rel), FONT_DIR "/%s", name);
    fp = fopen(portRootPath(rel), "rb");
    if (fp == NULL)
    {
        portConLogf("ge: fonts: cannot open %s\n", rel);
        return 0;
    }
    fseek(fp, 0, SEEK_END);
    size = ftell(fp);
    rewind(fp);
    data = (size >= 12 && size <= FONT_MAXFILE) ? malloc((size_t) size) : NULL;
    if (data == NULL || fread(data, 1, (size_t) size, fp) != (size_t) size)
    {
        free(data);
        fclose(fp);
        portConLogf("ge: fonts: %s could not be read (%ld bytes)\n", rel, size);
        return 0;
    }
    fclose(fp);
    ofs = stbtt_GetFontOffsetForIndex(data, 0);
    if (ofs < 0 || !stbtt_InitFont(&f->info, data, ofs))
    {
        free(data);
        portConLogf("ge: fonts: %s is not a TrueType / OpenType font this build can read\n", rel);
        return 0;
    }
    f->state = 1;   /* data stays: stb_truetype reads from it */
    portConLogf("ge: fonts: %s -> %s\n", sWant[which].name, rel);
    return 1;
}

/* where a cart glyph's ink sits in its cell: the edge rows and columns are
 * antialiased, so how bright they get says how far into them the ink reaches */
struct inkbox { float x0, y0, x1, y1; };

static void fontInk(const struct fontchar *c, struct inkbox *b)
{
    const unsigned char *px = (const unsigned char *) (uintptr_t) c->pixeldata;
    const int stride = (c->width + 7) & 0xF8;
    int l = 0, r = 0, t = 0, d = 0, i;

    for (i = 0; i < c->height; i++)
    {
        if (px[i * stride] > l) l = px[i * stride];
        if (px[i * stride + c->width - 1] > r) r = px[i * stride + c->width - 1];
    }
    for (i = 0; i < c->width; i++)
    {
        if (px[i] > t) t = px[i];
        if (px[(c->height - 1) * stride + i] > d) d = px[(c->height - 1) * stride + i];
    }
    b->x0 = (c->width > 1) ? 1.0f - l / 255.0f : 0.0f;
    b->x1 = (c->width > 1) ? c->width - 1.0f + r / 255.0f : (float) c->width;
    b->y0 = (c->height > 1) ? 1.0f - t / 255.0f : 0.0f;
    b->y1 = (c->height > 1) ? c->height - 1.0f + d / 255.0f : (float) c->height;
}

static int fontCmpFloat(const void *a, const void *b)
{
    const float x = *(const float *) a, y = *(const float *) b;

    return (x > y) - (x < y);
}

static int fontUsable(const struct fontchar *c)
{
    return c->pixeldata != 0 && c->width > 0 && c->width <= 64 && c->height > 0 && c->height <= 64;
}

static int fontIsAlnum(int ch)
{
    return (ch >= '0' && ch <= '9') || (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z');
}

static int fontRaster(const stbtt_fontinfo *f, int g, float sx, float sy, float ox, float oy, struct fontpic *p)
{
    const int S = PORT_FONT_SCALE, P = PORT_FONT_PAD;
    const int w = (p->cw + 2 * P) * S, h = (p->ch + 2 * P) * S;
    const float shx = (P + ox) * S, shy = (P + oy) * S;
    int x0, y0, x1, y1, x, y;
    unsigned char *tmp;

    p->a8 = calloc((size_t) w * h, 1);
    if (p->a8 == NULL)
    {
        return 0;
    }
    stbtt_GetGlyphBitmapBoxSubpixel(f, g, sx * S, sy * S, shx, shy, &x0, &y0, &x1, &y1);
    if (x1 <= x0 || y1 <= y0 || x1 - x0 > 4096 || y1 - y0 > 4096
        || (tmp = calloc((size_t) (x1 - x0) * (y1 - y0), 1)) == NULL)
    {
        free(p->a8);
        p->a8 = NULL;
        return 0;
    }
    stbtt_MakeGlyphBitmapSubpixel(f, tmp, x1 - x0, y1 - y0, x1 - x0, sx * S, sy * S, shx, shy, g);
    /* the outermost row and column stay clear: the sampler clamps to them */
    for (y = (y0 > 1) ? y0 : 1; y < y1 && y < h - 1; y++)
    {
        for (x = (x0 > 1) ? x0 : 1; x < x1 && x < w - 1; x++)
        {
            p->a8[y * w + x] = tmp[(y - y0) * (x1 - x0) + (x - x0)];
        }
    }
    free(tmp);
    return 1;
}

/* The outline: the letter grown by one cart texel with a round pen. The cart
 * outlines text with copies one pixel to each side, which only works for strokes
 * at least a pixel wide: these have thinner ones, and the copies left stripes.
 * Only the letter's edge is stamped; inside it the letter is its own outline. */
static void fontOutline(struct fontpic *p)
{
    const int S = PORT_FONT_SCALE, P = PORT_FONT_PAD;
    const int w = (p->cw + 2 * P) * S, h = (p->ch + 2 * P) * S;
    static int pen[2 * PORT_FONT_SCALE + 3][2 * PORT_FONT_SCALE + 3];
    static int penready;
    const int r = S + 1;
    int x, y, dx, dy;

    if (!penready)
    {
        for (dy = -r; dy <= r; dy++)
        {
            for (dx = -r; dx <= r; dx++)
            {
                const double c = S + 0.5 - __builtin_sqrt((double) (dx * dx + dy * dy));

                pen[dy + r][dx + r] = (c <= 0.0) ? 0 : (c >= 1.0) ? 255 : (int) (c * 255.0);
            }
        }
        penready = 1;
    }
    p->line = malloc((size_t) w * h);
    if (p->line == NULL)
    {
        return;
    }
    memcpy(p->line, p->a8, (size_t) w * h);
    for (y = 1; y < h - 1; y++)
    {
        for (x = 1; x < w - 1; x++)
        {
            const unsigned char *s = &p->a8[y * w + x];

            if (s[0] == 0 || (s[-1] == 255 && s[1] == 255 && s[-w] == 255 && s[w] == 255))
            {
                continue;
            }
            for (dy = -r; dy <= r; dy++)
            {
                for (dx = -r; dx <= r; dx++)
                {
                    const int v = pen[dy + r][dx + r] * s[0] / 255;
                    unsigned char *d;

                    /* the outermost row and column stay clear, as fontRaster's */
                    if (v == 0 || x + dx < 1 || x + dx >= w - 1 || y + dy < 1 || y + dy >= h - 1)
                    {
                        continue;
                    }
                    d = &p->line[(y + dy) * w + x + dx];
                    if (*d < v)
                    {
                        *d = (unsigned char) v;
                    }
                }
            }
        }
    }
}

int portFontFit(int which, const struct fontchar *chars)
{
    const stbtt_fontinfo *f = &sFiles[which].info;
    struct inkbox ink[FONT_GLYPHS];
    int gid[FONT_GLYPHS], gx0[FONT_GLYPHS], gy0[FONT_GLYPHS], gx1[FONT_GLYPHS], gy1[FONT_GLYPHS];
    float ratio[FONT_GLYPHS];
    float sx, sy, base;
    double n = 0, su = 0, sv = 0, suu = 0, suv = 0;
    uint32_t hash = 2166136261u;
    struct fontset *set;
    int i, k, nr = 0, made = 0, squeezed = 0;

    if (!fontOpen(which))
    {
        return 0;
    }
    /* the cart's glyphs themselves name the set: every stage load comes back here */
    for (i = 0; i < FONT_GLYPHS; i++)
    {
        const s32 head[3] = { chars[i].baseline, chars[i].height, chars[i].width };
        const unsigned char *px = (const unsigned char *) (uintptr_t) chars[i].pixeldata;
        const int bytes = fontUsable(&chars[i]) ? ((chars[i].width + 7) & 0xF8) * chars[i].height : 0;

        for (k = 0; k < (int) sizeof(head); k++) hash = (hash ^ ((const unsigned char *) head)[k]) * 16777619u;
        for (k = 0; k < bytes; k++) hash = (hash ^ px[k]) * 16777619u;
    }
    for (i = 1; i <= sSetCount; i++)
    {
        if (sSets[i]->which == which && sSets[i]->hash == hash)
        {
            return i;
        }
    }
    if (sSetCount >= FONT_SETS || (set = calloc(1, sizeof(*set))) == NULL)
    {
        return 0;
    }
    set->which = which;
    set->hash = hash;

    /* one vertical scale and baseline for the font: the least-squares line from the
     * outlines' tops and bottoms (font units, y up) to the cart's ink (texels, y down) */
    for (i = 0; i < FONT_GLYPHS; i++)
    {
        gid[i] = fontUsable(&chars[i]) ? stbtt_FindGlyphIndex(f, 0x21 + i) : 0;
        if (gid[i] != 0 && (!stbtt_GetGlyphBox(f, gid[i], &gx0[i], &gy0[i], &gx1[i], &gy1[i])
                            || gx1[i] <= gx0[i] || gy1[i] <= gy0[i]))
        {
            gid[i] = 0;
        }
        if (gid[i] == 0)
        {
            continue;
        }
        fontInk(&chars[i], &ink[i]);
        if (fontIsAlnum(0x21 + i))
        {
            const double u[2] = { gy1[i], gy0[i] };
            const double v[2] = { chars[i].baseline + ink[i].y0, chars[i].baseline + ink[i].y1 };

            for (k = 0; k < 2; k++)
            {
                n++; su += u[k]; sv += v[k]; suu += u[k] * u[k]; suv += u[k] * v[k];
            }
            if (chars[i].width > 3)   /* an I or an l is all stem: no measure of the width */
            {
                ratio[nr++] = (ink[i].x1 - ink[i].x0) / (float) (gx1[i] - gx0[i]);
            }
        }
    }
    if (nr < 10 || n * suu - su * su <= 0.0 || (sy = (float) -((n * suv - su * sv) / (n * suu - su * su))) <= 0.0f)
    {
        portConLogf("ge: fonts: %s: the file lacks the letters and digits - the cart's font stays\n", sWant[which].name);
        free(set);
        sFiles[which].state = -1;
        return 0;
    }
    base = (float) ((sv + sy * su) / n);
    qsort(ratio, (size_t) nr, sizeof(ratio[0]), fontCmpFloat);
    sx = ratio[nr / 2];

    for (i = 0; i < FONT_GLYPHS; i++)
    {
        struct fontpic *p = &set->pic[i];
        const float inkw = ink[i].x1 - ink[i].x0, inkh = ink[i].y1 - ink[i].y0;
        float gsx = sx, gsy = sy, oy, fit;

        if (gid[i] == 0)
        {
            continue;   /* not in the file: the cart's glyph */
        }
        p->cw = chars[i].width;
        p->ch = chars[i].height;
        /* a quarter texel into the gap either side is fine: squeezed harder, a bold I
         * comes out thinner than the stems beside it */
        fit = (inkw + 0.75f > p->cw + 0.5f) ? inkw + 0.75f : p->cw + 0.5f;
        if ((gx1[i] - gx0[i]) * gsx > fit)
        {
            gsx = fit / (gx1[i] - gx0[i]);
            squeezed++;
        }
        oy = base - chars[i].baseline;   /* the baseline inside this cell */
        if (oy - gy1[i] * gsy < ink[i].y0 - 0.9f || oy - gy0[i] * gsy > ink[i].y1 + 0.9f)
        {   /* drawn elsewhere than the cart's (a taller bracket, a lower comma): its ink box */
            gsy = inkh / (gy1[i] - gy0[i]);
            if (gsy > sy)
            {
                gsy = sy;
            }
            oy = (ink[i].y0 + ink[i].y1 + (gy1[i] + gy0[i]) * gsy) * 0.5f;
        }
        if (fontRaster(f, gid[i], gsx, gsy, (ink[i].x0 + ink[i].x1 - (gx0[i] + gx1[i]) * gsx) * 0.5f, oy, p))
        {
            fontOutline(p);
            made++;
        }
    }
    sSets[++sSetCount] = set;
    portConLogf("ge: fonts: %s: %d of %d glyphs from the file (scale %.4f x %.4f, baseline %.2f, %d squeezed)\n",
                sWant[which].name, made, FONT_GLYPHS, sx, sy, base, squeezed);
    return sSetCount;
}

const unsigned char *portFontGlyph(int set, int ch, int *cw, int *chgt)
{
    const int outline = (ch & PORT_FONT_OUTLINE) != 0;
    const struct fontpic *p;

    ch &= ~PORT_FONT_OUTLINE;
    if (set < 1 || set > FONT_SETS || ch < 0x21 || ch > 0x7E || sSets[set] == NULL)
    {
        return NULL;
    }
    p = &sSets[set]->pic[ch - 0x21];
    *cw = p->cw;
    *chgt = p->ch;
    return outline ? p->line : p->a8;
}

int portFontHas(int set, int ch)
{
    int w, h;

    return portFontGlyph(set, ch, &w, &h) != NULL;
}
#endif /* GE_VIDEO */
