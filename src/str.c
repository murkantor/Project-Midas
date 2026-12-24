#include "str.h"

/* PORT: Rare's ctype helpers are file-local on PC. Only this file calls them,
 * and exported they collide with the C library's: a MinGW static link (the
 * SDL_GPU shader libraries pull in msvcrt's isalpha/isspace/toupper) refuses
 * the duplicates, and on Linux they replaced libc's for the whole process. */
#define PORT_STR_CTYPE static

/* PORT: the libc-named functions below are Rare's, not libc's (this strncpy
 * writes n+1 bytes for a short source, strtol is 32-bit). On an ELF build the
 * exe exported every one a shared library references, so they replaced libc's
 * for the whole process: the Vulkan loader/driver then overran the heap inside
 * SDL_CreateGPUDevice (glibc abort, Steam Deck renderer=gpu). Hidden keeps
 * them for the game's own calls and out of the dynamic symbol table. */
#if defined(__ELF__)
#define PORT_NOEXPORT __attribute__((visibility("hidden")))
#else
#define PORT_NOEXPORT
#endif

PORT_NOEXPORT char *strcpy(char *dst, const char *src) {
    unsigned char *ptr = dst;
    while(*ptr++ = *src++);
    return dst;
}

PORT_NOEXPORT char *strncpy(char *dst, const char *src, size_t n) {
    unsigned char *ptr = dst;
    while((*ptr++ = *src++)) { 
        if (--n == 0) {
            break;
        }
    }
    while(n--) {
        (*ptr++) = '\0';
    }
    return dst;
}

PORT_NOEXPORT char *strcat(char *dst, const char *src) {
    unsigned char *ptr = dst;
    while (*ptr) { ptr++; };
    while(*ptr++ = *src++);
    return dst;
}

PORT_NOEXPORT int strcmp(const char* str1, const char* str2) {
    unsigned int var;
    unsigned char c1;
    unsigned char c2;
    while (TRUE) {
        var = c1 = *(str1++);
        if (var != (c2 = *str2)) {
            if (c1 < c2) {
                return -1;
            } else {
                return 1;
            }
        }
        if (c1 == '\0') {
            return 0;
        }
        str2++;
    }
}

PORT_NOEXPORT int strncmp(const char *str1, const char *str2, size_t n) {
    unsigned int var;
    unsigned char c1;
    unsigned char c2;
    while (TRUE) {
        if (n == 0) {
            return 0;
        }
        n--;
        var = c1 = *str1++;
        if (var != (c2 = *str2)) {
            if (c1 < c2) {
                return -1;
            } else {
                return 1;
            }
        }
        if (c1 == '\0') {
            return 0;
        }
        str2++;
    }
}

PORT_STR_CTYPE unsigned char toupper(unsigned char c) {
    if ((c >= 'a') && (c <= 'z')) {
        return ('A' + c - 'a');
    } else {
        return c;
    }
}

PORT_STR_CTYPE int isdigit(unsigned char c) {
    return ((c >= '0') && (c <= '9'));
}

PORT_STR_CTYPE int isalpha(unsigned char c) {
    return (((c >= 'a') && (c <= 'z')) || 
            ((c >= 'A') && (c <= 'Z')));
}

PORT_STR_CTYPE int isspace(unsigned char c) {
    return ((c == ' ') || (c == '\t') || (c == '\n') || (c == '\f') || (c == '\v'));
}

#define	ULONG_MAX 0xFFFFFFFFu /* the N64 limit: long is 64-bit on Linux x64 */
PORT_NOEXPORT long int strtol(const char *str, char **endptr, int base) {
    int neg;
    unsigned char *ptr;
    unsigned int cutoff;
    unsigned int cutlim;
    unsigned int accum;
    unsigned char c;
    unsigned char *before;
    int overflow;
    if ((base < 0) || (base == 1) || (base > 36)) {
        base = 10;
    }
    ptr = str;
    while (isspace(*ptr)) { ptr++; };
    if ((int)*ptr) {
        if (*ptr == '-') {
            neg = 1;
            ptr++;
        } else if (*ptr == '+') {
            neg = 0;
            ptr++;
        } else {
            neg = 0;
        }
        if (base == 16) {
            if ((ptr[0] == '0') && (toupper(ptr[1]) == 'X')) {
                ptr += 2;
            }
        }
        if (base == 0) {
            if (ptr[0] == '0') {
                if (toupper(ptr[1]) == 'X') {
                    ptr += 2;
                    base = 16;
                } else {                    
                    base = 8;
                }
            } else {
                base = 10;
            }
        }
        before = ptr;
        overflow = 0;
        accum = 0;
        cutoff = ULONG_MAX / base;
        cutlim = ULONG_MAX % base;
        for (; (int)(c = *ptr); ptr++) {
            if (isdigit(c)) {
                c -= '0';
            } else if (isalpha(c)) {
                c = (toupper(c) - ('A' - 0xA));
            } else {
                break;
            }
            if (c >= base) {
                break;
            }
            if ((accum > cutoff) || ((accum == cutoff) && ((unsigned int)c > cutlim))) {
                overflow = 1;
            } else {
                accum *= base;
                accum += (unsigned int)c;
            }
        }
        if (ptr != before) {
            if (endptr != NULL) {
                *endptr = ptr;
            }
            if (overflow) {
                return -1;
            }
            return (long) (s32) (neg ? -accum : accum); /* 32-bit result on every host */
        }
    }
    if (endptr != NULL) {
        *endptr = str;
    }
    return 0;
}
