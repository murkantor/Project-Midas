/* The colour combiner as GLSL text (gfx_cc_glsl.h). Moved out of
 * gfx_opengl.cpp so the SDL_GPU shaders come from the same description; the
 * GL text must not change by a byte (checked by dumping every GL shader of a
 * run before and after: scripts/port/gpu_shader_check_gldump.c). */

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gfx_cc_glsl.h"

namespace {

/* The game links its own sprintf (src/sprintf.c, return value off by one):
 * all formatting here goes through libc vsnprintf. */
struct Out {
    std::string& s;
    explicit Out(std::string& d) : s(d) {}
    void str(const char* p) { s += p; }
    void line(const char* p) { s += p; s += '\n'; }
    void f(const char* fmt, ...) {
        char tmp[1024];
        va_list ap;
        va_start(ap, fmt);
        int n = vsnprintf(tmp, sizeof(tmp), fmt, ap);
        va_end(ap);
        if (n > 0) {
            s.append(tmp, (size_t)n < sizeof(tmp) ? (size_t)n : sizeof(tmp) - 1);
        }
    }
};

/* Vulkan GLSL needs explicit locations; GL text gets an empty prefix. */
struct Loc {
    bool on;
    int n = 0;
    char buf[40];
    explicit Loc(bool vulkan) : on(vulkan) {}
    const char* next() {
        if (!on) {
            return "";
        }
        snprintf(buf, sizeof(buf), "layout(location = %d) ", n++);
        return buf;
    }
};

}

#define RAND_NOISE "((random(vec3(floor(gl_FragCoord.xy * noise_scale), float(frame_count))) + 1.0) / 2.0)"

static const char* shader_item_to_str(uint32_t item, bool with_alpha, bool only_alpha, bool inputs_have_alpha,
                                      bool hint_single_element) {
    if (!only_alpha) {
        switch (item) {
            case SHADER_0:
                return with_alpha ? "vec4(0.0, 0.0, 0.0, 0.0)" : "vec3(0.0, 0.0, 0.0)";
            case SHADER_1:
                return with_alpha ? "vec4(1.0, 1.0, 1.0, 1.0)" : "vec3(1.0, 1.0, 1.0)";
            case SHADER_INPUT_1:
                return with_alpha || !inputs_have_alpha ? "vInput1" : "vInput1.rgb";
            case SHADER_INPUT_2:
                return with_alpha || !inputs_have_alpha ? "vInput2" : "vInput2.rgb";
            case SHADER_INPUT_3:
                return with_alpha || !inputs_have_alpha ? "vInput3" : "vInput3.rgb";
            case SHADER_INPUT_4:
                return with_alpha || !inputs_have_alpha ? "vInput4" : "vInput4.rgb";
            case SHADER_TEXEL0:
                return with_alpha ? "texVal0" : "texVal0.rgb";
            case SHADER_TEXEL0A:
                return hint_single_element ? "texVal0.a"
                                           : (with_alpha ? "vec4(texVal0.a, texVal0.a, texVal0.a, texVal0.a)"
                                                         : "vec3(texVal0.a, texVal0.a, texVal0.a)");
            case SHADER_TEXEL1A:
                return hint_single_element ? "texVal1.a"
                                           : (with_alpha ? "vec4(texVal1.a, texVal1.a, texVal1.a, texVal1.a)"
                                                         : "vec3(texVal1.a, texVal1.a, texVal1.a)");
            case SHADER_TEXEL1:
                return with_alpha ? "texVal1" : "texVal1.rgb";
            case SHADER_COMBINED:
                return with_alpha ? "texel" : "texel.rgb";
            case SHADER_NOISE:
                return with_alpha ? "vec4(" RAND_NOISE ", " RAND_NOISE ", " RAND_NOISE ", " RAND_NOISE ")"
                                  : "vec3(" RAND_NOISE ", " RAND_NOISE ", " RAND_NOISE ")";
        }
    } else {
        switch (item) {
            case SHADER_0:
                return "0.0";
            case SHADER_1:
                return "1.0";
            case SHADER_INPUT_1:
                return "vInput1.a";
            case SHADER_INPUT_2:
                return "vInput2.a";
            case SHADER_INPUT_3:
                return "vInput3.a";
            case SHADER_INPUT_4:
                return "vInput4.a";
            case SHADER_TEXEL0:
                return "texVal0.a";
            case SHADER_TEXEL0A:
                return "texVal0.a";
            case SHADER_TEXEL1A:
                return "texVal1.a";
            case SHADER_TEXEL1:
                return "texVal1.a";
            case SHADER_COMBINED:
                return "texel.a";
            case SHADER_NOISE:
                return RAND_NOISE;
        }
    }
    return "";
}

#undef RAND_NOISE

static void append_formula(Out& o, const uint8_t c[2][4], bool do_single, bool do_multiply, bool do_mix,
                           bool with_alpha, bool only_alpha, bool opt_alpha) {
    if (do_single) {
        o.str(shader_item_to_str(c[only_alpha][3], with_alpha, only_alpha, opt_alpha, false));
    } else if (do_multiply) {
        o.str(shader_item_to_str(c[only_alpha][0], with_alpha, only_alpha, opt_alpha, false));
        o.str(" * ");
        o.str(shader_item_to_str(c[only_alpha][2], with_alpha, only_alpha, opt_alpha, true));
    } else if (do_mix) {
        o.str("mix(");
        o.str(shader_item_to_str(c[only_alpha][1], with_alpha, only_alpha, opt_alpha, false));
        o.str(", ");
        o.str(shader_item_to_str(c[only_alpha][0], with_alpha, only_alpha, opt_alpha, false));
        o.str(", ");
        o.str(shader_item_to_str(c[only_alpha][2], with_alpha, only_alpha, opt_alpha, true));
        o.str(")");
    } else {
        o.str("(");
        o.str(shader_item_to_str(c[only_alpha][0], with_alpha, only_alpha, opt_alpha, false));
        o.str(" - ");
        o.str(shader_item_to_str(c[only_alpha][1], with_alpha, only_alpha, opt_alpha, false));
        o.str(") * ");
        o.str(shader_item_to_str(c[only_alpha][2], with_alpha, only_alpha, opt_alpha, true));
        o.str(" + ");
        o.str(shader_item_to_str(c[only_alpha][3], with_alpha, only_alpha, opt_alpha, false));
    }
}

static void head(Out& o, const struct CcGlslTarget* t, bool vertex) {
    o.f("#version %s\n", t->version);
    if (t->es) {
        o.line("precision mediump float;");
    }
    if (t->vulkan) {
        /* SDL_GPU: plain in/out with explicit locations; same macro names as GL */
        o.line("#define INPUT in");
        o.line(vertex ? "#define OUTPUT out" : "#define OUTPUT_COLOR outColor");
        if (!vertex) {
            o.line("#define SAMPLE_TEX(tex, uv) texture(tex, uv)");
        }
    } else if (t->glsl_version >= 130) {
        o.line("#define INPUT in");
        if (vertex) {
            o.line("#define OUTPUT out");
        } else {
            o.line("#define OUTPUT_COLOR outColor");
            o.line("#define SAMPLE_TEX(tex, uv) texture(tex, uv)");
        }
    } else {
        if (vertex) {
            o.line("#define INPUT attribute");
            o.line("#define OUTPUT varying");
        } else {
            o.line("#define INPUT varying");
            o.line("#define OUTPUT_COLOR gl_FragColor");
            o.line("#define SAMPLE_TEX(tex, uv) texture2D(tex, uv)");
        }
    }
}

/* the end of every vertex shader: GL's depth-clamp stand-in, or SDL_GPU's 0..1 z */
static void vs_tail(Out& o, const struct CcGlslTarget* t) {
    if (t->vulkan) {
        o.line("    gl_Position.z = (gl_Position.z + gl_Position.w) * 0.5;");
    } else if (!t->depth_clamp) {
        // HACK: workaround for no GL_DEPTH_CLAMP
        o.line("    gl_Position.z *= 0.3f;");
    }
    o.line("}");
}

static const char* shade_qualifier(const struct CCFeatures* cc, const struct CcGlslTarget* t) {
    /* GE SHADER_OPT_NOPERSP_SHADE (sky/water cells with real clip W): the
     * RDP interpolates shade screen-linearly, so the colour varyings take
     * the GLSL 1.30 'noperspective' qualifier (desktop GL only - ES has no
     * core equivalent, it silently keeps perspective there). */
    return (cc->opt_nopersp_shade && t->glsl_version >= 130 && !t->es) ? "noperspective " : "";
}

/* The vertex attributes after the position and the varyings they feed, in the
 * order gfx_pc writes them into its stream (and the retained packer copies
 * them). The interpreter's vertex shader and the retained twin both declare
 * them through here, so the two cannot drift. Returns the floats they take.
 * sky_q: declare the sky/water q attribute (the retained twin only keeps it on
 * Vulkan, for the numbering; GL never retains those draws). */
static size_t declare_stream_attribs(Out& vs, Loc& va, Loc& vo, const struct CCFeatures& cc, const struct CcGlslTarget* t,
                                     bool sky_q) {
    size_t num_floats = 0;
    for (int i = 0; i < 2; i++) {
        if (cc.used_textures[i]) {
            vs.f("%sINPUT vec2 aTexCoord%d;\n", va.next(), i);
            vs.f("%sOUTPUT vec2 vTexCoord%d;\n", vo.next(), i);
            num_floats += 2;
            for (int j = 0; j < 2; j++) {
                if (cc.clamp[i][j]) {
                    vs.f("%sINPUT float aTexClamp%s%d;\n", va.next(), j == 0 ? "S" : "T", i);
                    vs.f("%sOUTPUT float vTexClamp%s%d;\n", vo.next(), j == 0 ? "S" : "T", i);
                    num_floats += 1;
                }
            }
        }
    }
    if (cc.opt_fog) {
        vs.f("%sINPUT vec4 aFog;\n", va.next());
        vs.f("%sOUTPUT vec4 vFog;\n", vo.next());
        num_floats += 4;
    }
    if (cc.opt_ge_farclip || cc.opt_ge_pixfog) {
        /* GE far clip + per-pixel fog: clip z,w
         * to the fragment stage; both interpolate perspective-correct, so
         * z/w is the fragment's true NDC depth. No extra attribute. */
        vs.f("%sOUTPUT vec2 vGeZw;\n", vo.next());
    }
    if (cc.opt_ge_pixfog) {
        /* fog register curve (mul, offset) rides as a constant attribute */
        vs.f("%sINPUT vec2 aGeFogP;\n", va.next());
        vs.f("%sOUTPUT vec2 vGeFogP;\n", vo.next());
        num_floats += 2;
    }
    if (sky_q) {
        /* GE sky/water: the texcoords arrive multiplied by q (the RDP's
         * 1/W plane, normalised per command); u*q, v*q and q are all linear
         * in screen space and these vertices have w = 1, so the plain
         * varyings interpolate them exactly as the RDP walks S, T and W. */
        vs.f("%sINPUT float aGeSkyQ;\n", va.next());
        vs.f("%sOUTPUT float vGeSkyQ;\n", vo.next());
        num_floats += 1;
    }

    if (cc.opt_grayscale) {
        vs.f("%sINPUT vec4 aGrayscaleColor;\n", va.next());
        vs.f("%sOUTPUT vec4 vGrayscaleColor;\n", vo.next());
        num_floats += 4;
    }

    const char* shade_qual = shade_qualifier(&cc, t);
    for (int i = 0; i < cc.num_inputs; i++) {
        vs.f("%sINPUT vec%d aInput%d;\n", va.next(), cc.opt_alpha ? 4 : 3, i + 1);
        vs.f("%s%sOUTPUT vec%d vInput%d;\n", vo.next(), shade_qual, cc.opt_alpha ? 4 : 3, i + 1);
        num_floats += cc.opt_alpha ? 4 : 3;
    }
    return num_floats;
}

size_t gfx_cc_glsl_combiner(const struct CCFeatures* ccp, const struct CcGlslTarget* t, std::string& vs_str,
                            std::string& fs_str) {
    const struct CCFeatures& cc_features = *ccp;
    Out vs(vs_str), fs(fs_str);
    Loc va(t->vulkan), vo(t->vulkan), fi(t->vulkan); /* vertex inputs, varyings out, varyings in */
    size_t num_floats = 4;

    // Vertex shader

    head(vs, t, true);

    vs.f("%sINPUT vec4 aVtxPos;\n", va.next());

    num_floats += declare_stream_attribs(vs, va, vo, cc_features, t, cc_features.opt_ge_sky_pixdiv);
    const char* shade_qual = shade_qualifier(ccp, t);

    vs.line("void main() {");
    for (int i = 0; i < 2; i++) {
        if (cc_features.used_textures[i]) {
            vs.f("    vTexCoord%d = aTexCoord%d;\n", i, i);
            for (int j = 0; j < 2; j++) {
                if (cc_features.clamp[i][j]) {
                    vs.f("    vTexClamp%s%d = aTexClamp%s%d;\n", j == 0 ? "S" : "T", i, j == 0 ? "S" : "T", i);
                }
            }
        }
    }
    if (cc_features.opt_fog) {
        vs.line("    vFog = aFog;");
    }
    if (cc_features.opt_grayscale) {
        vs.line("    vGrayscaleColor = aGrayscaleColor;");
    }
    for (int i = 0; i < cc_features.num_inputs; i++) {
        vs.f("    vInput%d = aInput%d;\n", i + 1, i + 1);
    }

    if (cc_features.opt_ge_farclip || cc_features.opt_ge_pixfog) {
        vs.line("    vGeZw = aVtxPos.zw;");
    }
    if (cc_features.opt_ge_pixfog) {
        vs.line("    vGeFogP = aGeFogP;");
    }
    if (cc_features.opt_ge_sky_pixdiv) {
        vs.line("    vGeSkyQ = aGeSkyQ;");
    }
    vs.line("    gl_Position = aVtxPos;");
    vs_tail(vs, t);

    // Fragment shader

    head(fs, t, false);

    // Reference approach to color wrapping as per GLideN64
    // Return wrapped value of x in interval [low, high)
    fs.line("#define WRAP(x, low, high) mod((x)-(low), (high)-(low)) + (low)");

    fs.line("#define TEX_OFFSET(tex, uv, texSize, off) SAMPLE_TEX(tex, uv - (off)/texSize)");

    for (int i = 0; i < 2; i++) {
        if (cc_features.used_textures[i]) {
            fs.f("%sINPUT vec2 vTexCoord%d;\n", fi.next(), i);
            for (int j = 0; j < 2; j++) {
                if (cc_features.clamp[i][j]) {
                    fs.f("%sINPUT float vTexClamp%s%d;\n", fi.next(), j == 0 ? "S" : "T", i);
                }
            }
        }
    }
    if (cc_features.opt_fog) {
        fs.f("%sINPUT vec4 vFog;\n", fi.next());
    }
    if (cc_features.opt_ge_farclip || cc_features.opt_ge_pixfog) {
        fs.f("%sINPUT vec2 vGeZw;\n", fi.next());
    }
    if (cc_features.opt_ge_pixfog) {
        fs.f("%sINPUT vec2 vGeFogP;\n", fi.next());
    }
    if (cc_features.opt_ge_sky_pixdiv) {
        fs.f("%sINPUT float vGeSkyQ;\n", fi.next());
    }
    if (cc_features.opt_grayscale) {
        fs.f("%sINPUT vec4 vGrayscaleColor;\n", fi.next());
    }
    for (int i = 0; i < cc_features.num_inputs; i++) {
        const char* l = fi.next();
        fs.f("%s%sINPUT vec%d vInput%d;\n", l, shade_qual, cc_features.opt_alpha ? 4 : 3, i + 1);
    }

    if (t->vulkan) {
        /* gfx_gpu_shaders.h: samplers set 2 (uTex0 at slot 0 even when only
         * tile 1 is used), GpuCombinerFsUniforms set 3 binding 0 */
        if (cc_features.used_textures[0] || cc_features.used_textures[1]) {
            fs.line("layout(set = 2, binding = 0) uniform sampler2D uTex0;");
        }
        if (cc_features.used_textures[1]) {
            fs.line("layout(set = 2, binding = 1) uniform sampler2D uTex1;");
        }
        fs.line("layout(std140, set = 3, binding = 0) uniform CombinerFs {");
        fs.line("    int frame_count;");
        fs.line("    float noise_scale;");
        fs.line("    int three_point_filter0;");
        fs.line("    int three_point_filter1;");
        if (cc_features.opt_ge_xlu_cut) {
            /* only in the shaders that read it: every other shader keeps its
             * source, and with it its disk-cache hash */
            fs.line("    vec2 xlu_cut;");
        }
        fs.line("};");
    } else {
        if (cc_features.used_textures[0]) {
            fs.line("uniform sampler2D uTex0;");
            if (t->three_point)
                fs.line("uniform int three_point_filter0;");
        }
        if (cc_features.used_textures[1]) {
            fs.line("uniform sampler2D uTex1;");
            if (t->three_point)
                fs.line("uniform int three_point_filter1;");
        }

        fs.line("uniform int frame_count;");
        fs.line("uniform float noise_scale;");
        if (cc_features.opt_ge_xlu_cut) {
            fs.line("uniform vec2 xlu_cut;");
        }
    }

    fs.line("float random(in vec3 value) {");
    fs.line("    float random = dot(sin(value), vec3(12.9898, 78.233, 37.719));");
    fs.line("    return fract(sin(random) * 143758.5453);");
    fs.line("}");

    if (t->three_point) {
        fs.line("vec4 filter3point(in sampler2D tex, in vec2 texCoord, in vec2 texSize) {");
        fs.line("    vec2 offset = fract(texCoord*texSize - vec2(0.5));");
        fs.line("    offset -= step(1.0, offset.x + offset.y);");
        fs.line("    vec4 c0 = TEX_OFFSET(tex, texCoord, texSize, offset);");
        fs.line("    vec4 c1 = TEX_OFFSET(tex, texCoord, texSize, vec2(offset.x - sign(offset.x), offset.y));");
        fs.line("    vec4 c2 = TEX_OFFSET(tex, texCoord, texSize, vec2(offset.x, offset.y - sign(offset.y)));");
        fs.line("    return c0 + abs(offset.x)*(c1-c0) + abs(offset.y)*(c2-c0);");
        fs.line("}");
    }

    if (cc_features.opt_blur) {
        // blur filter, used for menu backgrounds
        // used to be two for loops from 0 to 4, but apparently intel drivers crashed trying to unroll it
        // used to have a const weight array, but apparently drivers for the GT620 don't like const array initializers

        if (t->three_point)
            fs.line("lowp vec4 hookTexture2D(in sampler2D t, in vec2 uv, in vec2 texSize, in int three_point_filter) {");
        else
            fs.line("lowp vec4 hookTexture2D(in sampler2D t, in vec2 uv, in vec2 texSize) {");

        fs.line("    lowp vec4 cw = vec4(0.0);");
        fs.line("    for (int i = 0; i < 16; ++i) {");
        fs.line("        vec2 xy = vec2(float(i & 3), float(i >> 2));");
        fs.line("        lowp float w = 0.009947 - length(xy) * 0.001;");
        fs.line("        vec2 scaled_uv = uv + (vec2(-1.5) + xy) / texSize;");

        if (t->three_point)
            fs.line("        lowp vec4 tex = mix(SAMPLE_TEX(t, scaled_uv), filter3point(t, scaled_uv, texSize), three_point_filter);");
        else
            fs.line("        lowp vec4 tex = SAMPLE_TEX(t, scaled_uv);");

        fs.line("        cw += vec4(tex.rgb * w, w);");
        fs.line("    }");
        fs.line("    return vec4(cw.rgb / cw.a, 1.0);");
        fs.line("}");
    } else {
        if (t->three_point) {
            fs.line("vec4 hookTexture2D(in sampler2D tex, in vec2 uv, in vec2 texSize, in int three_point_filter) {");
            fs.line("    return mix(SAMPLE_TEX(tex, uv), filter3point(tex, uv, texSize), three_point_filter);");
            fs.line("}");
        } else {
            fs.line("vec4 hookTexture2D(in sampler2D tex, in vec2 uv, in vec2 texSize) {");
            fs.line("    return SAMPLE_TEX(tex, uv);");
            fs.line("}");
        }
    }

    if (t->vulkan) {
        fs.line("layout(location = 0) out vec4 outColor;");
    } else if (t->glsl_version >= 130) {
        fs.line("out vec4 outColor;");
    }

    fs.line("void main() {");

    if (cc_features.opt_ge_farclip) {
        /* GE far clip: fragment past the projection far plane - the console
         * clips fogless geometry there. */
        fs.line("    if (vGeZw.x > vGeZw.y) discard;");
    }

    for (int i = 0; i < 2; i++) {
        if (cc_features.used_textures[i]) {
            bool s = cc_features.clamp[i][0], tt = cc_features.clamp[i][1];

            fs.f("    vec2 texSize%d = vec2(textureSize(uTex%d, 0));\n", i, i);

            /* GE sky/water per-pixel divide: S/W and T/W by 1/W at this pixel,
             * as the RDP does (the old CPU grid only approximated it). q is
             * normalised to 1 at the nearest corner; the floor only guards the
             * horizon line itself. */
            const char* tc = cc_features.opt_ge_sky_pixdiv ? "geSkyTc" : "vTexCoord";
            if (cc_features.opt_ge_sky_pixdiv) {
                fs.f("    vec2 geSkyTc%d = vTexCoord%d / max(vGeSkyQ, 1e-7);\n", i, i);
            }

            if (!s && !tt) {
                fs.f("    vec2 vTexCoordAdj%d = %s%d;\n", i, tc, i);
            } else {
                if (s && tt) {
                    fs.f("    vec2 vTexCoordAdj%d = clamp(%s%d, 0.5 / texSize%d, "
                         "vec2(vTexClampS%d, vTexClampT%d));\n",
                         i, tc, i, i, i, i);
                } else if (s) {
                    fs.f("    vec2 vTexCoordAdj%d = vec2(clamp(%s%d.s, 0.5 / "
                         "texSize%d.s, vTexClampS%d), %s%d.t);\n",
                         i, tc, i, i, i, tc, i);
                } else {
                    fs.f("    vec2 vTexCoordAdj%d = vec2(%s%d.s, clamp(%s%d.t, "
                         "0.5 / texSize%d.t, vTexClampT%d));\n",
                         i, tc, i, tc, i, i, i);
                }
            }

            if (t->three_point)
                fs.f("    vec4 texVal%d = hookTexture2D(uTex%d, vTexCoordAdj%d, texSize%d, three_point_filter%d);\n", i, i, i, i, i);
            else
                fs.f("    vec4 texVal%d = hookTexture2D(uTex%d, vTexCoordAdj%d, texSize%d);\n", i, i, i, i);
        }
    }

    fs.line(cc_features.opt_alpha ? "    vec4 texel;" : "    vec3 texel;");
    for (int c = 0; c < (cc_features.opt_2cyc ? 2 : 1); c++) {
        fs.str("    texel = ");
        if (!cc_features.color_alpha_same[c] && cc_features.opt_alpha) {
            fs.str("vec4(");
            append_formula(fs, cc_features.c[c], cc_features.do_single[c][0], cc_features.do_multiply[c][0],
                           cc_features.do_mix[c][0], false, false, true);
            fs.str(", ");
            append_formula(fs, cc_features.c[c], cc_features.do_single[c][1], cc_features.do_multiply[c][1],
                           cc_features.do_mix[c][1], true, true, true);
            fs.str(")");
        } else {
            append_formula(fs, cc_features.c[c], cc_features.do_single[c][0], cc_features.do_multiply[c][0],
                           cc_features.do_mix[c][0], cc_features.opt_alpha, false, cc_features.opt_alpha);
        }
        fs.line(";");

        if (c == 0) {
            fs.line("    texel = WRAP(texel, -1.01, 1.01);");
        }
    }

    fs.line("    texel = WRAP(texel, -0.51, 1.51);");
    fs.line("    texel = clamp(texel, 0.0, 1.0);");
    // TODO discard if alpha is 0?
    if (cc_features.opt_fog) {
        static int passthru = -1;
        if (passthru < 0) { const char* e = getenv("GE_PIXFOG_PASSTHRU"); passthru = (e && e[0] != '0') ? 1 : 0; }
        if (cc_features.opt_ge_pixfog && !passthru) {
            /* GE per-pixel fog: the RDP fogs each pixel from its own depth,
             * whereas vertex fog interpolated across a huge triangle mid-fogs
             * entire slabs. This recomputes the fog register curve at the
             * fragment's true z/w, matching the vertex value at the vertices. */
            fs.line("    float geFogA = clamp((vGeZw.x / vGeZw.y) * vGeFogP.x + vGeFogP.y, 0.0, 255.0) / 255.0;");
        } else {
            fs.line("    float geFogA = vFog.a;");
        }
        if (cc_features.opt_alpha) {
            fs.line("    texel = vec4(mix(texel.rgb, vFog.rgb, geFogA), texel.a);");
        } else {
            fs.line("    texel = mix(texel, vFog.rgb, geFogA);");
        }
    }

    if (cc_features.opt_texture_edge && cc_features.opt_alpha) {
        fs.line("    if (texel.a > 0.19) texel.a = 1.0; else discard;");
    }

    if (cc_features.opt_alpha && cc_features.opt_noise) {
        fs.line("    texel.a *= floor(clamp(random(vec3(floor(gl_FragCoord.xy * noise_scale), float(frame_count))) + "
                "texel.a, 0.0, 1.0));");
    }

    if (cc_features.opt_grayscale) {
        fs.line("    float intensity = (texel.r + texel.g + texel.b) / 3.0;");
        fs.line("    vec3 new_texel = vGrayscaleColor.rgb * intensity;");
        fs.line("    texel.rgb = mix(texel.rgb, new_texel, vGrayscaleColor.a);");
    }

    if (cc_features.opt_alpha) {
        if (cc_features.opt_alpha_threshold) {
            fs.line("    if (texel.a < 8.0 / 256.0) discard;");
        }
        if (cc_features.opt_invisible) {
            fs.line("    texel.a = 0.0;");
        }
        if (cc_features.opt_alpha_cvg_sel) {
            /* GE: with RDP ALPHA_CVG_SEL the blender uses coverage, not the
             * combiner alpha, so interior pixels are always opaque; without
             * this, AA_ZB_OPA geometry with vertex alpha below 255 turns
             * see-through. Under G_AC_DITHER, pixels the dithered compare
             * rejected (alpha 0) are discarded before forcing opaque. */
            if (cc_features.opt_noise) {
                fs.line("    if (texel.a <= 0.0) discard;");
            }
            fs.line("    texel.a = 1.0;");
        }

        if (cc_features.opt_ge_xlu_cut) {
            /* GE solid-core XLU: the pass's alpha window on the FINAL alpha
             * (after every rule above). (-1, 2) keeps everything. */
            fs.line("    if (texel.a < xlu_cut.x || texel.a >= xlu_cut.y) discard;");
        }
        if (cc_features.opt_sky_rgb5) {
            /* GE: N64 RGBA5551 framebuffer truncation for sky/water draws */
            fs.line("    texel.rgb = floor(texel.rgb * 31.0) / 31.0;");
        }
        fs.line("    OUTPUT_COLOR = texel;");
    } else {
        if (cc_features.opt_sky_rgb5) {
            fs.line("    texel = floor(texel * 31.0) / 31.0;");
        }
        fs.line("    OUTPUT_COLOR = vec4(texel, 1.0);");
    }

    fs.line("}");
    return num_floats;
}

void gfx_cc_glsl_retained_vs(const struct CCFeatures* ccp, const struct CcGlslTarget* t, std::string& vs_str) {
    const struct CCFeatures& cc = *ccp;
    Out vs(vs_str);
    Loc va(t->vulkan), vo(t->vulkan);
    const bool vk = t->vulkan;

    head(vs, t, true);
    vs.f("%sINPUT vec4 aRetPos;\n", va.next());
    vs.f("%sINPUT vec4 aRetNrm;\n", va.next());
    /* keeps the attribute and varying numbering of the combiner shader;
     * gfx_gpu_shaders refuses to retain sky/water draws, as GL fails to link them */
    declare_stream_attribs(vs, va, vo, cc, t, vk && cc.opt_ge_sky_pixdiv);
    const int iw = cc.opt_alpha ? 4 : 3;
    if (vk) {
        /* gfx_gpu_shaders.h GpuRetainedMatUniforms / GpuRetainedDrawUniforms */
        vs.line("layout(std140, set = 1, binding = 0) uniform RetainedMats {");
        vs.line("    vec4 uMats[64];");
        vs.line("};");
        vs.line("layout(std140, set = 1, binding = 1) uniform RetainedDraw {");
        vs.line("    vec4 uMvp[4];");
        vs.line("    vec4 uFixup;");
        vs.line("    vec4 uFogP;");
        vs.line("    vec4 uFogSel;");
        vs.line("    vec4 uFogRgb;");
        vs.line("    vec4 uDecal;");
        vs.line("    vec4 uLight[5];");
        vs.line("    vec4 uPrim;");
        vs.line("    vec4 uEnv;");
        vs.line("    ivec4 uInputKind[2];");
        vs.line("    int uShadeSlot;");
        vs.line("    float uLod;");
        vs.line("};");
    } else {
        vs.line("uniform vec4 uMats[64];");
        vs.line("uniform vec4 uFixup;");   /* (x scale, x offset, z scale, z offset) in NDC */
        vs.line("uniform vec4 uFogP;");    /* (mul/255, ofs/255, 0.001, flat alpha) */
        vs.line("uniform vec4 uFogSel;");  /* weights: (gpu fog, flat alpha, vertex alpha, 0) */
        vs.line("uniform vec4 uFogRgb;");
        vs.line("uniform vec4 uDecal;");   /* (b*k, k, 4k, 0) */
        vs.line("uniform vec4 uLight[5];"); /* ambient, l0 dir, l0 col, l1 dir, l1 col */
        vs.line("uniform int uShadeSlot;"); /* the combiner input the lighting replaces, -1 = unlit */
        if (cc.num_inputs > 0) {
            vs.f("uniform int uInputKind[%d];\n", cc.num_inputs);
        }
        vs.line("uniform vec4 uPrim;");
        vs.line("uniform vec4 uEnv;");
        vs.line("uniform float uLod;");
    }
    vs.line("void main() {");
    /* object space -> clip space through the vertex's own matrix slot (row-vector convention, as gfx_pc) */
    vs.line("    int midx = int(aRetPos.w + 0.5) * 4;");
    if (vk) {
        /* slot 0 (the draw's mvp) lives in the per-draw block */
        vs.line("    bool mvp0 = midx == 0;");
        vs.line("    vec4 clip = aRetPos.x * (mvp0 ? uMvp[0] : uMats[midx]) + aRetPos.y * (mvp0 ? uMvp[1] : uMats[midx + 1]) + "
                "aRetPos.z * (mvp0 ? uMvp[2] : uMats[midx + 2]) + (mvp0 ? uMvp[3] : uMats[midx + 3]);");
    } else {
        vs.line("    vec4 clip = aRetPos.x * uMats[midx] + aRetPos.y * uMats[midx + 1] + aRetPos.z * uMats[midx + 2] + uMats[midx + 3];");
    }
    /* GE decal pull (gfx_sp_tri1, ZMODE_DEC): z += b*k / (w - k) for w > 4k */
    vs.line("    float pullMask = clip.w > uDecal.z ? 1.0 : 0.0;");
    vs.line("    clip.z += (uDecal.x * pullMask) / max(clip.w - uDecal.y, 1.0);");
    /* fog from the un-remapped z/w with gfx_sp_vertex's 1/w clamps */
    vs.line("    float wf = max(clip.w, uFogP.z);");
    vs.line("    float fogW = 1.0 / wf + (clip.w < -uFogP.z ? 31767.0 : 0.0);");
    vs.line("    float fogGpu = clamp(clip.z * fogW * uFogP.x + uFogP.y, 0.0, 1.0);");
    /* the interpreter's per-vertex fixups, in clip space (x' = x*kx + ox*w: the aspect pin; z remap) */
    vs.line("    clip.x = clip.x * uFixup.x + uFixup.y * clip.w;");
    vs.line("    clip.z = clip.z * uFixup.z + uFixup.w * clip.w;");
    /* N64 lighting from the model-space normal (dirs already in model space) */
    vs.line("    vec3 lit = min(uLight[0].xyz + max(0.0, dot(aRetNrm.xyz, uLight[1].xyz)) * uLight[2].xyz + max(0.0, dot(aRetNrm.xyz, uLight[3].xyz)) * uLight[4].xyz, 1.0);");
    for (int i = 0; i < 2; i++) {
        if (cc.used_textures[i]) {
            vs.f("    vTexCoord%d = aTexCoord%d;\n", i, i);
            for (int j = 0; j < 2; j++) {
                if (cc.clamp[i][j]) {
                    vs.f("    vTexClamp%s%d = aTexClamp%s%d;\n", j == 0 ? "S" : "T", i, j == 0 ? "S" : "T", i);
                }
            }
        }
    }
    if (cc.opt_fog) {
        vs.line("    vFog = vec4(uFogRgb.rgb, fogGpu * uFogSel.x + uFogP.w * uFogSel.y + aFog.a * uFogSel.z);");
    }
    if (cc.opt_grayscale) {
        vs.line("    vGrayscaleColor = aGrayscaleColor;");
    }
    for (int i = 0; i < cc.num_inputs; i++) {
        /* input kinds (gfx_rendering_api retained_build): 1 prim, 2 env, 3 prim
         * alpha as rgb, 4 env alpha as rgb, 5 prim lod fraction rgb, 6 prim lod
         * fraction alpha; the shade slot takes the lighting */
        if (vk) {
            vs.f("    { vec%d v = aInput%d; int k = uInputKind[%d][%d];\n", iw, i + 1, i / 4, i % 4);
        } else {
            vs.f("    { vec%d v = aInput%d; int k = uInputKind[%d];\n", iw, i + 1, i);
        }
        if (cc.opt_alpha) {
            vs.line("      if (k == 1) v = uPrim; else if (k == 2) v = uEnv;");
            vs.line("      else if (k == 3) v.rgb = vec3(uPrim.a); else if (k == 4) v.rgb = vec3(uEnv.a);");
            vs.line("      else if (k == 5) v.rgb = vec3(uLod); else if (k == 6) v.a = uLod;");
        } else {
            vs.line("      if (k == 1) v = uPrim.rgb; else if (k == 2) v = uEnv.rgb;");
            vs.line("      else if (k == 3) v = vec3(uPrim.a); else if (k == 4) v = vec3(uEnv.a);");
            vs.line("      else if (k == 5) v = vec3(uLod);");
        }
        vs.f("      if (uShadeSlot == %d) v.rgb = lit;\n      vInput%d = v; }\n", i, i + 1);
    }
    if (cc.opt_ge_farclip || cc.opt_ge_pixfog) {
        vs.line("    vGeZw = clip.zw;");
    }
    if (cc.opt_ge_pixfog) {
        vs.line("    vGeFogP = uFogP.xy * 255.0;"); /* the frame's registers, not the captured pair */
    }
    if (vk && cc.opt_ge_sky_pixdiv) {
        vs.line("    vGeSkyQ = aGeSkyQ;");
    }
    vs.line("    gl_Position = clip;");
    vs_tail(vs, t);
}

/* GE N64 AA (gfx_opengl.cpp vi_init): pass 1 needs per-sample reads
 * (sampler2DMS + uSamples), pass 2 the VI blend, 3 Line Mode, 4 composite. */
static const char* const vi_bodies[4] = {
    "void main() {\n"
    "    ivec2 p = ivec2(gl_FragCoord.xy);\n"
    "    vec3 c0 = texelFetch(uSrc, p, 0).rgb;\n"
    "    vec3 sum = c0;\n"
    "    int same = 1;\n"
    "    for (int i = 1; i < uSamples; i++) {\n"
    "        vec3 c = texelFetch(uSrc, p, i).rgb;\n"
    "        sum += c;\n"
    "        if (all(lessThan(abs(c - c0), vec3(1.5 / 255.0)))) same++;\n"
    "    }\n"
    "    float cov = float(max(same, uSamples - same)) / float(uSamples);\n"
    "    outColor = vec4(sum / float(uSamples), cov);\n"
    "}\n",

    "void main() {\n"
    "    ivec2 p = ivec2(gl_FragCoord.xy);\n"
    "    vec4 c = texelFetch(uTex, p, 0);\n"
    "    vec3 acc = vec3(0.0);\n"
    "    for (int dy = -1; dy <= 1; dy++) {\n"
    "        for (int dx = -1; dx <= 1; dx++) {\n"
    "            ivec2 q = clamp(p + ivec2(dx, dy), ivec2(0), uSize - ivec2(1));\n"
    "            acc += texelFetch(uTex, q, 0).rgb;\n"
    "        }\n"
    "    }\n"
    "    float w = clamp((1.0 - c.a) * uStrength, 0.0, 1.0);\n"
    "    outColor = vec4(mix(c.rgb, acc / 9.0, w), 1.0);\n"
    "}\n",

    "void main() {\n"
    "    float cov = texelFetch(uTex, ivec2(gl_FragCoord.xy), 0).a;\n"
    "    float v = clamp(1.0 - (1.0 - cov) * 2.0 * uGain, 0.0, 1.0);\n"
    "    outColor = vec4(v, v, v, 1.0);\n"
    "}\n",

    "const float PI = 3.14159265;\n"
    "vec3 toYiq(vec3 c) { return vec3(dot(c, vec3(0.299, 0.587, 0.114)), dot(c, vec3(0.596, -0.274, -0.322)), dot(c, vec3(0.211, -0.523, 0.312))); }\n"
    "vec3 toRgb(vec3 y) { return vec3(y.x + 0.956 * y.y + 0.621 * y.z, y.x - 0.272 * y.y - 0.647 * y.z, y.x - 1.106 * y.y + 1.703 * y.z); }\n"
    "void main() {\n"
    "    vec2 p = gl_FragCoord.xy;\n"
    "    float line = floor(p.y * uScale);\n"
    "    float x0 = p.x * uScale;\n"
    "    float half_period = 0.5 / uFreq;\n"
    "    float ys = 0.0, yw = 0.0, is = 0.0, iw = 0.0, qs = 0.0, qw = 0.0;\n"
    "    for (int k = -16; k <= 16; k++) {\n"
    "        float dx = float(k) * 0.25;\n"
    "        float xs = x0 + dx;\n"
    "        vec3 yiq = toYiq(texture(uTex, vec2(xs / uScale, p.y) / uSizeF).rgb);\n"
    "        float ph = 2.0 * PI * uFreq * xs + PI * (line + uFrame);\n"
    "        float s = yiq.x + yiq.y * cos(ph) + yiq.z * sin(ph);\n"
    "        float wl = (abs(dx) <= half_period) ? 1.0 : 0.0;\n"
    "        float wi = exp(-dx * dx / 2.0);\n"
    "        float wq = exp(-dx * dx / 4.5);\n"
    "        ys += s * wl; yw += wl;\n"
    "        is += s * cos(ph) * wi; iw += wi;\n"
    "        qs += s * sin(ph) * wq; qw += wq;\n"
    "    }\n"
    /* chroma x 0.95 (2.0 -> 1.9): saturation down 5% */
    "    vec3 o = vec3(ys / yw, 1.9 * is / iw, 1.9 * qs / qw);\n"
    /* x 0.95: brightness down 5% */
    "    outColor = vec4(clamp(toRgb(o) * 0.95, 0.0, 1.0), 1.0);\n"
    "}\n",
};

const char* gfx_cc_glsl_vi_body(int pass) {
    return (pass >= 0 && pass < 4) ? vi_bodies[pass] : "";
}
