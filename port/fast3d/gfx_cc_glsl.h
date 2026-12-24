#ifndef GFX_CC_GLSL_H
#define GFX_CC_GLSL_H

/* The colour combiner as GLSL text, shared by the GL backend (gfx_opengl.cpp)
 * and the SDL_GPU shaders (gfx_gpu_shaders.cpp). With vulkan = false the
 * output is byte for byte what gfx_opengl.cpp always generated. */

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

#include <string>

#include "gfx_cc.h"

struct CcGlslTarget {
    const char* version;   /* the text after "#version " */
    int glsl_version;      /* numeric, for the 1.30 feature checks */
    bool es;               /* GLSL ES: precision line, no noperspective */
    bool depth_clamp;      /* false: the z *= 0.3 stand-in for GL_DEPTH_CLAMP */
    bool vulkan;           /* SDL_GPU GLSL 450: locations, set/binding blocks (gfx_gpu_shaders.h), z to 0..1 */
    bool three_point;      /* FILTER_THREE_POINT is the filter mode */
};

/* The interpreter's program. Returns the vertex stride in floats; the
 * attributes follow the order gfx_pc writes them. */
size_t gfx_cc_glsl_combiner(const struct CCFeatures* cc, const struct CcGlslTarget* t, std::string& vs, std::string& fs);

/* The retained-geometry twin's vertex shader (its fragment shader is the
 * combiner's). */
void gfx_cc_glsl_retained_vs(const struct CCFeatures* cc, const struct CcGlslTarget* t, std::string& vs);

/* GE N64 AA / composite fragment bodies: everything after the "out vec4
 * outColor;" line of each VI pass (0 coverage, 1 blend, 2 line mode,
 * 3 composite). */
const char* gfx_cc_glsl_vi_body(int pass);

#endif
