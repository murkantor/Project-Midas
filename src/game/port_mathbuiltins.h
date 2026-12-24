/*
 * port_mathbuiltins.h - forced into every C file of the PC build
 * (CMakeLists.txt, -include). -ffreestanding turns off all of GCC's builtins,
 * so each sqrtf in the game was a call into libm. __builtin_sqrtf is the SSE
 * sqrtss instruction; IEEE sqrt is correctly rounded and glibc's/MinGW's sqrtf
 * are too, so every result is bit-identical (-0 and +inf included; a negative
 * input gives a NaN either way). The real prototype comes first so taking the
 * function's address still names libm's sqrtf; later prototypes in math.h /
 * gu.h expand to redeclarations of the builtin, which GCC accepts.
 * GCC's documented way to re-enable one builtin under -ffreestanding.
 */
#ifndef PORT_MATHBUILTINS_H
#define PORT_MATHBUILTINS_H
#if defined(__GNUC__) && !defined(__cplusplus)
float sqrtf(float);
#define sqrtf(x) __builtin_sqrtf(x)
/* fabsf: include/math.h shadows the system header and declares it only for
 * the N64 compilers, so a PC file got an IMPLICIT int fabsf() - the float
 * argument went out as a double and the result came back from eax (garbage;
 * -w hid the warning). netent.c's guard frame-drift and ground tests never
 * worked. __builtin_fabsf is exact (andps). */
float fabsf(float);
#define fabsf(x) __builtin_fabsf(x)
#endif
#endif
