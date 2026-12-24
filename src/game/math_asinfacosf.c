#include <ultra64.h>
#include "math_asinacos.h"
#include "math_asinfacosf.h"

/* PORT: not exported, see PORT_NOEXPORT in src/str.c (this acosf/asinf
 * replaced libm's for every shared library in the process) */
#if defined(__ELF__)
#define PORT_NOEXPORT __attribute__((visibility("hidden")))
#else
#define PORT_NOEXPORT
#endif

PORT_NOEXPORT f32 acosf(f32 cosinef)
{
    s16 cosines;

    if (1.0f <= cosinef) {
        cosines = 0x7FFF;
    } else if (cosinef <= -1.0f) {
        cosines = -0x7FFF;
    } else {
        cosines = (cosinef * 32767.0f);
    }

    return (acos(cosines) * M_PI_F) / 65535.0f;
}

PORT_NOEXPORT f32 asinf(f32 sinef)
{
    s16 sines;

    if (1.0f <= sinef) {
        sines = 0x7FFF;
    } else if (sinef <= -1.0f) {
        sines = -0x7FFF;
    } else {
        sines = (sinef * 32767.0f);
    }

    return (asin(sines) * M_PI_F) / 65535.0f;
}
