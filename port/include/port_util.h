/**
 * port_util.h - small helpers every port file used to keep its own copy of
 * (docs/port/duplicate-functions-2026-11.md). All `static inline`, so a hot
 * caller (the ROM converters, the netplay bit stream) still gets them inlined.
 *
 * Self-contained: plain C types only, so it can be included before or after
 * the game's headers, from C and C++, and from the freestanding game files.
 */
#ifndef PORT_UTIL_H
#define PORT_UTIL_H

#ifdef __cplusplus
#include <cstdlib>
#else
extern char *getenv(const char *);
#endif

/* ---- big-endian reads (ROM data, network byte order) -------------------- */

static inline unsigned int portBe16(const unsigned char *p)
{
    return ((unsigned int) p[0] << 8) | p[1];
}

static inline unsigned int portBe32(const unsigned char *p)
{
    return ((unsigned int) p[0] << 24) | ((unsigned int) p[1] << 16) | ((unsigned int) p[2] << 8) | (unsigned int) p[3];
}

/* byte-swap `words` 32-bit words in place */
static inline void portSwap4Run(unsigned char *p, unsigned int words)
{
    while (words--) {
        unsigned char t = p[0]; p[0] = p[3]; p[3] = t;
        t = p[1]; p[1] = p[2]; p[2] = t;
        p += 4;
    }
}

/* round a pointer up to the next 8-byte boundary */
static inline unsigned char *portAlign8(unsigned char *p)
{
    return (unsigned char *) (((unsigned long long) p + 7) & ~7ull);
}

/* ---- ASCII case-insensitive string equality ----------------------------- */

static inline int portStrEqI(const char *a, const char *b)
{
    for (; *a != '\0' && *b != '\0'; a++, b++) {
        char ca = *a, cb = *b;

        if (ca >= 'A' && ca <= 'Z') ca = (char) (ca - 'A' + 'a');
        if (cb >= 'A' && cb <= 'Z') cb = (char) (cb - 'A' + 'a');
        if (ca != cb) return 0;
    }
    return *a == *b;
}

/* ---- environment switches ------------------------------------------------
 * One cached read of an environment variable. `cache` is the caller's own
 * static, initialised to -1; the variable is read once, on first use.
 *
 *   portEnvNot0    on unless the value starts with '0'   (default ON,  =0 turns it off)
 *   portEnvNot1    on unless the value starts with '1'   (default ON,  =1 turns it off)
 *   portEnvIs1     on when the value starts with '1'     (default OFF, =1 turns it on)
 *   portEnvSet     on when the variable exists at all    (default OFF)
 *   portEnvTruthy  on when set, not empty, not '0...'    (default OFF)
 *   portEnvNonZero on when set and not '0...' (an EMPTY value counts as on)
 */
static inline int portEnvNot0(const char *name, int *cache)
{
    if (*cache < 0) {
        const char *e = getenv(name);
        *cache = !(e != 0 && e[0] == '0');
    }
    return *cache;
}

static inline int portEnvNot1(const char *name, int *cache)
{
    if (*cache < 0) {
        const char *e = getenv(name);
        *cache = !(e != 0 && e[0] == '1');
    }
    return *cache;
}

static inline int portEnvIs1(const char *name, int *cache)
{
    if (*cache < 0) {
        const char *e = getenv(name);
        *cache = (e != 0 && e[0] == '1');
    }
    return *cache;
}

static inline int portEnvSet(const char *name, int *cache)
{
    if (*cache < 0) {
        *cache = getenv(name) != 0;
    }
    return *cache;
}

static inline int portEnvTruthy(const char *name, int *cache)
{
    if (*cache < 0) {
        const char *e = getenv(name);
        *cache = (e != 0 && e[0] != '\0' && e[0] != '0');
    }
    return *cache;
}

static inline int portEnvNonZero(const char *name, int *cache)
{
    if (*cache < 0) {
        const char *e = getenv(name);
        *cache = (e != 0 && e[0] != '0');
    }
    return *cache;
}

#endif /* PORT_UTIL_H */
