/* gpu_shader_check_gldump.c: LD_PRELOAD shim that writes every GL shader
 * source the game passes to glShaderSource to $GLSL_DUMP_DIR/<fnv64>.glsl
 * (named by content) plus order.txt. Used to prove the shared generator
 * (port/fast3d/gfx_cc_glsl.cpp) left the GL text unchanged: dump the same
 * runs with an old and a new binary and compare the two file sets.
 *   cc -shared -fPIC -O2 -o gldump.so scripts/port/gpu_shader_check_gldump.c -ldl
 *   GLSL_DUMP_DIR=$PWD/glsl LD_PRELOAD=$PWD/gldump.so ./ProjectMidas
 * It wraps SDL_GL_GetProcAddress, which the GL loader (gfx_opengl.cpp) uses. */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
typedef unsigned int GLuint; typedef int GLsizei; typedef char GLchar; typedef int GLint;
typedef void (*PFNSS)(GLuint, GLsizei, const GLchar* const*, const GLint*);
static PFNSS real_ss;
static void my_ss(GLuint sh, GLsizei n, const GLchar* const* s, const GLint* l) {
    const char* dir = getenv("GLSL_DUMP_DIR");
    if (dir) {
        size_t tot = 0; for (int i = 0; i < n; i++) tot += (l && l[i] >= 0) ? (size_t)l[i] : strlen(s[i]);
        char* b = malloc(tot + 1); size_t o = 0;
        for (int i = 0; i < n; i++) { size_t k = (l && l[i] >= 0) ? (size_t)l[i] : strlen(s[i]); memcpy(b + o, s[i], k); o += k; }
        uint64_t h = 1469598103934665603ull; for (size_t i = 0; i < o; i++) { h ^= (unsigned char)b[i]; h *= 1099511628211ull; }
        char p[1024]; snprintf(p, sizeof p, "%s/%016llx.glsl", dir, (unsigned long long)h);
        FILE* f = fopen(p, "wb"); if (f) { fwrite(b, 1, o, f); fclose(f); }
        snprintf(p, sizeof p, "%s/order.txt", dir);
        f = fopen(p, "a"); if (f) { fprintf(f, "%016llx\n", (unsigned long long)h); fclose(f); }
        free(b);
    }
    real_ss(sh, n, s, l);
}
void* SDL_GL_GetProcAddress(const char* name) {
    static void* (*real)(const char*);
    if (!real) real = (void* (*)(const char*))dlsym(RTLD_NEXT, "SDL_GL_GetProcAddress");
    void* r = real(name);
    if (r && strcmp(name, "glShaderSource") == 0) { real_ss = (PFNSS)r; return (void*)my_ss; }
    return r;
}
