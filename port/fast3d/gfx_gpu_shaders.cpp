/* SDL_GPU shaders (gfx_gpu_shaders.h): Vulkan GLSL 450 from the shared
 * combiner generator (gfx_cc_glsl.cpp), SPIR-V from shaderc at runtime,
 * MSL from spirv-cross (GE_GPU_MSL builds). Each stage is cached by a hash
 * of its source in memory and on disk (Data/shadercache/<hash>.spv), so a
 * later run loads instead of compiling. GE_SHADERCACHE=0 skips the disk. */

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <map>
#include <mutex>
#include <string>
#include <tuple>
#include <unordered_map>
#include <vector>

#include <SDL3/SDL.h>

#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
#endif

#include <shaderc/shaderc.h>
#ifdef GE_GPU_MSL
#include <spirv_cross/spirv_cross_c.h>
#endif

#include "gfx_cc.h"
#include "gfx_cc_glsl.h"
#include "gfx_gpu_shaders.h"

extern "C" const char* portRootPath(const char* name); /* main.c */
extern "C" void portConLogf(const char* fmt, ...);     /* port_console.c */

/* std140 sizes the GLSL blocks in gfx_cc_glsl.cpp and below declare */
static_assert(sizeof(struct GpuCombinerFsUniforms) == 32, "GpuCombinerFsUniforms");
static_assert(offsetof(struct GpuCombinerFsUniforms, xlu_cut) == 16, "xlu_cut");
static_assert(sizeof(struct GpuRetainedMatUniforms) == 1024, "GpuRetainedMatUniforms");
static_assert(sizeof(struct GpuRetainedDrawUniforms) == 304, "GpuRetainedDrawUniforms");
static_assert(offsetof(struct GpuRetainedDrawUniforms, input_kind) == 256, "input_kind");
static_assert(offsetof(struct GpuRetainedDrawUniforms, shade_slot) == 288, "shade_slot");
static_assert(sizeof(struct GpuPassUniforms) == 64, "GpuPassUniforms");
static_assert(offsetof(struct GpuPassUniforms, size_f) == 32, "size_f");
static_assert(offsetof(struct GpuPassUniforms, paper_white) == 52, "paper_white");

/* Bump when the compile options or the cache file change. */
#define GPU_SHADER_CACHE_VERSION 1u
#define GPU_SHADER_CACHE_MAGIC "GESPV"

namespace {

struct Stage {
    bool ok = false;
    std::vector<uint32_t> spv;
    std::string msl;      /* empty until asked for */
    bool msl_tried = false;
    std::string msl_entry;
};

struct Program {
    bool ok = false;
    uint64_t vs = 0, fs = 0; /* Stage keys */
    uint32_t vs_ubos = 0, fs_ubos = 0, fs_samplers = 0;
};

std::mutex g_lock;
std::unordered_map<uint64_t, Stage> g_stages;
std::map<std::tuple<int, uint64_t, uint32_t, bool>, Program> g_programs; /* (kind, id0, id1, three point) */
bool g_three_point = false;
shaderc_compiler_t g_compiler = nullptr;
int g_disk = -1;
unsigned g_compiled = 0, g_disk_hits = 0;

const struct CcGlslTarget* vk_target(void) {
    static struct CcGlslTarget t;
    t.version = "450";
    t.glsl_version = 450;
    t.es = false;
    t.depth_clamp = true;
    t.vulkan = true;
    t.three_point = g_three_point;
    return &t;
}

uint64_t fnv64(uint64_t h, const void* p, size_t n) {
    const unsigned char* b = (const unsigned char*)p;
    for (size_t i = 0; i < n; i++) {
        h ^= b[i];
        h *= 1099511628211ull;
    }
    return h;
}

uint64_t stage_key(int stage, const std::string& src) {
    const uint32_t v = GPU_SHADER_CACHE_VERSION;
    uint64_t h = 1469598103934665603ull;
    h = fnv64(h, &v, sizeof(v));
    h = fnv64(h, &stage, sizeof(stage));
    return fnv64(h, src.data(), src.size());
}

bool disk_on(void) {
    if (g_disk < 0) {
        const char* e = getenv("GE_SHADERCACHE");
        g_disk = (e == NULL || e[0] != '0') ? 1 : 0;
        if (g_disk) {
            SDL_CreateDirectory(portRootPath("Data/shadercache"));
        }
    }
    return g_disk == 1;
}

std::string disk_path(uint64_t key) {
    char name[64];
    snprintf(name, sizeof(name), "Data/shadercache/%016llx.spv", (unsigned long long)key);
    return portRootPath(name);
}

/* file: "GESPV" + u32 version + u64 key + u32 word count + the words */
bool disk_load(uint64_t key, std::vector<uint32_t>& spv) {
    FILE* f = fopen(disk_path(key).c_str(), "rb");
    if (f == NULL) {
        return false;
    }
    char magic[5];
    uint32_t ver = 0, words = 0;
    uint64_t k = 0;
    bool ok = fread(magic, 1, 5, f) == 5 && memcmp(magic, GPU_SHADER_CACHE_MAGIC, 5) == 0 &&
              fread(&ver, 4, 1, f) == 1 && ver == GPU_SHADER_CACHE_VERSION && fread(&k, 8, 1, f) == 1 && k == key &&
              fread(&words, 4, 1, f) == 1 && words > 5 && words < (1u << 22);
    if (ok) {
        spv.resize(words);
        ok = fread(spv.data(), 4, words, f) == words && spv[0] == 0x07230203u && fgetc(f) == EOF;
    }
    fclose(f);
    if (!ok) {
        spv.clear();
    }
    return ok;
}

void disk_save(uint64_t key, const std::vector<uint32_t>& spv) {
    const std::string path = disk_path(key);
    /* The temp name is per process and call: two instances sharing Data/ that miss
     * the same key must not write into one file, or the rename publishes a mix. */
#ifdef _WIN32
    const unsigned long pid = (unsigned long)GetCurrentProcessId();
#else
    const unsigned long pid = (unsigned long)getpid();
#endif
    char suffix[48];
    snprintf(suffix, sizeof(suffix), ".%lu.%llx.tmp", pid, (unsigned long long)SDL_GetPerformanceCounter());
    const std::string tmp = path + suffix;
    FILE* f = fopen(tmp.c_str(), "wb");
    if (f == NULL) {
        return;
    }
    const uint32_t ver = GPU_SHADER_CACHE_VERSION, words = (uint32_t)spv.size();
    bool ok = fwrite(GPU_SHADER_CACHE_MAGIC, 1, 5, f) == 5 && fwrite(&ver, 4, 1, f) == 1 && fwrite(&key, 8, 1, f) == 1 &&
              fwrite(&words, 4, 1, f) == 1 && fwrite(spv.data(), 4, words, f) == words;
    ok = (fclose(f) == 0) && ok;
    if (!ok || !SDL_RenamePath(tmp.c_str(), path.c_str())) {
        SDL_RemovePath(tmp.c_str());
    }
}

/* the first lines of an error, for the log */
std::string head_lines(const char* s, int n) {
    std::string out;
    for (; *s != '\0' && n > 0; s++) {
        out += *s;
        if (*s == '\n') {
            n--;
        }
    }
    return out;
}

/* source -> Stage (cached); returns its key or 0 on failure */
uint64_t stage_get(int stage, const std::string& src, const char* what) {
    const uint64_t key = stage_key(stage, src);
    auto it = g_stages.find(key);
    if (it != g_stages.end()) {
        return it->second.ok ? key : 0;
    }
    Stage& st = g_stages[key];
    if (disk_on() && disk_load(key, st.spv)) {
        g_disk_hits++;
        st.ok = true;
        return key;
    }
    if (g_compiler == nullptr) {
        g_compiler = shaderc_compiler_initialize();
        if (g_compiler == nullptr) {
            portConLogf("ge: gpu shaders: shaderc failed to initialise\n");
            return 0;
        }
    }
    shaderc_compile_options_t opts = shaderc_compile_options_initialize();
    shaderc_compile_options_set_target_env(opts, shaderc_target_env_vulkan, shaderc_env_version_vulkan_1_0);
    shaderc_compile_options_set_optimization_level(opts, shaderc_optimization_level_performance);
    shaderc_compilation_result_t r =
        shaderc_compile_into_spv(g_compiler, src.data(), src.size(),
                                 stage == 0 ? shaderc_glsl_vertex_shader : shaderc_glsl_fragment_shader, what, "main", opts);
    shaderc_compile_options_release(opts);
    if (shaderc_result_get_compilation_status(r) != shaderc_compilation_status_success) {
        portConLogf("ge: gpu shaders: %s %s shader failed to compile:\n%s", what, stage == 0 ? "vertex" : "fragment",
                    head_lines(shaderc_result_get_error_message(r), 8).c_str());
        shaderc_result_release(r);
        return 0;
    }
    const size_t len = shaderc_result_get_length(r);
    st.spv.resize(len / 4);
    memcpy(st.spv.data(), shaderc_result_get_bytes(r), st.spv.size() * 4);
    shaderc_result_release(r);
    st.ok = true;
    g_compiled++;
    if (disk_on()) {
        disk_save(key, st.spv);
    }
    return key;
}

#ifdef GE_GPU_MSL
/* SPIR-V -> MSL with SDL_GPU's Metal slots: (set, binding n) -> index n */
bool stage_msl(Stage& st, int stage) {
    if (st.msl_tried) {
        return !st.msl.empty();
    }
    st.msl_tried = true;
    spvc_context ctx = nullptr;
    if (spvc_context_create(&ctx) != SPVC_SUCCESS) {
        return false;
    }
    spvc_parsed_ir ir = nullptr;
    spvc_compiler comp = nullptr;
    spvc_compiler_options o = nullptr;
    const char* out = nullptr;
    bool ok = spvc_context_parse_spirv(ctx, st.spv.data(), st.spv.size(), &ir) == SPVC_SUCCESS &&
              spvc_context_create_compiler(ctx, SPVC_BACKEND_MSL, ir, SPVC_CAPTURE_MODE_TAKE_OWNERSHIP, &comp) == SPVC_SUCCESS &&
              spvc_compiler_create_compiler_options(comp, &o) == SPVC_SUCCESS;
    if (ok) {
        spvc_compiler_options_set_uint(o, SPVC_COMPILER_OPTION_MSL_VERSION, SPVC_MAKE_MSL_VERSION(2, 1, 0));
        ok = spvc_compiler_install_compiler_options(comp, o) == SPVC_SUCCESS;
    }
    const SpvExecutionModel model = stage == 0 ? SpvExecutionModelVertex : SpvExecutionModelFragment;
    for (unsigned n = 0; ok && n < 4; n++) {
        spvc_msl_resource_binding b;
        spvc_msl_resource_binding_init(&b);
        b.stage = model;
        b.desc_set = stage == 0 ? 1 : 3; /* uniform buffers */
        b.binding = n;
        b.msl_buffer = n;
        ok = spvc_compiler_msl_add_resource_binding(comp, &b) == SPVC_SUCCESS;
        if (ok && stage == 1) {
            spvc_msl_resource_binding_init(&b);
            b.stage = model;
            b.desc_set = 2; /* sampled textures */
            b.binding = n;
            b.msl_texture = n;
            b.msl_sampler = n;
            ok = spvc_compiler_msl_add_resource_binding(comp, &b) == SPVC_SUCCESS;
        }
    }
    if (ok) {
        ok = spvc_compiler_compile(comp, &out) == SPVC_SUCCESS && out != nullptr;
    }
    if (ok) {
        st.msl = out;
        const char* e = spvc_compiler_get_cleansed_entry_point_name(comp, "main", model);
        st.msl_entry = e != nullptr ? e : "main0";
    } else {
        portConLogf("ge: gpu shaders: spirv-cross MSL failed: %s\n", spvc_context_get_last_error_string(ctx));
    }
    spvc_context_destroy(ctx);
    return ok;
}
#endif

bool fill(const Program& p, SDL_GPUShaderFormat want, struct GpuShaderBlobs* out) {
    if (!p.ok) {
        return false;
    }
    Stage& vs = g_stages[p.vs];
    Stage& fs = g_stages[p.fs];
    memset(out, 0, sizeof(*out));
    out->vs_uniform_buffers = p.vs_ubos;
    out->fs_uniform_buffers = p.fs_ubos;
    out->fs_samplers = p.fs_samplers;
    if (want & SDL_GPU_SHADERFORMAT_SPIRV) {
        out->vs = vs.spv.data();
        out->vs_len = vs.spv.size() * 4;
        out->fs = fs.spv.data();
        out->fs_len = fs.spv.size() * 4;
        out->fmt = SDL_GPU_SHADERFORMAT_SPIRV;
        out->entrypoint = "main";
        return true;
    }
#ifdef GE_GPU_MSL
    if ((want & SDL_GPU_SHADERFORMAT_MSL) && stage_msl(vs, 0) && stage_msl(fs, 1)) {
        out->vs = vs.msl.c_str();
        out->vs_len = vs.msl.size();
        out->fs = fs.msl.c_str();
        out->fs_len = fs.msl.size();
        out->fmt = SDL_GPU_SHADERFORMAT_MSL;
        out->entrypoint = vs.msl_entry == fs.msl_entry ? vs.msl_entry.c_str() : "main0";
        return true;
    }
#endif
    return false;
}

enum { KIND_COMBINER, KIND_RETAINED, KIND_PASS };

void combiner_sources(uint64_t id0, uint32_t id1, bool retained, std::string& vs, std::string& fs) {
    struct CCFeatures cc = {};
    gfx_cc_get_features(id0, id1, &cc);
    std::string cvs;
    gfx_cc_glsl_combiner(&cc, vk_target(), cvs, fs);
    if (retained) {
        gfx_cc_glsl_retained_vs(&cc, vk_target(), vs);
    } else {
        vs = cvs;
    }
}

/* ---- full-screen passes ---- */

const char* const k_pass_vs =
    "#version 450\n"
    "layout(location = 0) out vec2 vUv;\n"
    "void main() {\n"
    "    vec2 p = vec2(float((gl_VertexIndex << 1) & 2), float(gl_VertexIndex & 2));\n"
    "    vUv = p;\n"
    "    gl_Position = vec4(p.x * 2.0 - 1.0, 1.0 - p.y * 2.0, 0.0, 1.0);\n"
    "}\n";

/* GpuPassUniforms; member names are the GL pass uniforms' */
const char* const k_pass_head =
    "#version 450\n"
    "layout(set = 2, binding = 0) uniform sampler2D uTex;\n"
    "layout(std140, set = 3, binding = 0) uniform Pass {\n"
    "    vec4 uUvRect;\n"
    "    ivec2 uSize;\n"
    "    float uStrength;\n"
    "    float uGain;\n"
    "    vec2 uSizeF;\n"
    "    float uScale;\n"
    "    float uFreq;\n"
    "    float uFrame;\n"
    "    float uPaperWhite;\n"
    "};\n"
    "layout(location = 0) in vec2 vUv;\n"
    "layout(location = 0) out vec4 outColor;\n";

const char* const k_srgb_lin =
    "vec3 srgbToLinear(vec3 c) {\n"
    "    c = clamp(c, 0.0, 1.0);\n"
    "    return mix(c / 12.92, pow((c + 0.055) / 1.055, vec3(2.4)), step(vec3(0.04045), c));\n"
    "}\n";

std::string pass_fs(enum GpuPass pass) {
    std::string s = k_pass_head;
    switch (pass) {
        case GPU_PASS_BLIT:
            s += "void main() {\n"
                 "    outColor = texture(uTex, mix(uUvRect.xy, uUvRect.zw, vUv));\n"
                 "}\n";
            break;
        case GPU_PASS_VI_COVERAGE:
            /* SDL_GPU cannot sample a multisample texture: the resolved
             * colour with full coverage, so the VI blend leaves it as is */
            s += "void main() {\n"
                 "    outColor = vec4(texelFetch(uTex, ivec2(gl_FragCoord.xy), 0).rgb, 1.0);\n"
                 "}\n";
            break;
        case GPU_PASS_VI_BLEND:
            s += gfx_cc_glsl_vi_body(1);
            break;
        case GPU_PASS_VI_LINEMODE:
            s += gfx_cc_glsl_vi_body(2);
            break;
        case GPU_PASS_COMPOSITE:
            s += gfx_cc_glsl_vi_body(3);
            break;
        case GPU_PASS_HDR_PQ:
            /* BT.709 -> BT.2020 primaries, paper white in nits of 10000, ST 2084 */
            s += k_srgb_lin;
            s += "void main() {\n"
                 "    vec3 l = srgbToLinear(texture(uTex, mix(uUvRect.xy, uUvRect.zw, vUv)).rgb);\n"
                 "    vec3 c = vec3(dot(vec3(0.627404, 0.329283, 0.043313), l),\n"
                 "                  dot(vec3(0.069097, 0.919540, 0.011362), l),\n"
                 "                  dot(vec3(0.016391, 0.088013, 0.895595), l));\n"
                 "    vec3 y = pow(max(c, 0.0) * (uPaperWhite / 10000.0), vec3(0.1593017578125));\n"
                 "    outColor = vec4(pow((0.8359375 + 18.8515625 * y) / (1.0 + 18.6875 * y), vec3(78.84375)), 1.0);\n"
                 "}\n";
            break;
        case GPU_PASS_HDR_SCRGB:
            /* scRGB: linear BT.709, 1.0 = 80 nits */
            s += k_srgb_lin;
            s += "void main() {\n"
                 "    vec3 l = srgbToLinear(texture(uTex, mix(uUvRect.xy, uUvRect.zw, vUv)).rgb);\n"
                 "    outColor = vec4(l * (uPaperWhite / 80.0), 1.0);\n"
                 "}\n";
            break;
        default:
            break;
    }
    return s;
}

const char* const k_pass_names[GPU_PASS_COUNT] = {
    "blit", "vi_coverage", "vi_blend", "vi_linemode", "composite", "hdr_pq", "hdr_scrgb",
};

bool copy_out(const std::string& s, char* buf, size_t size) {
    if (buf == nullptr || size == 0) {
        return false;
    }
    const size_t n = s.size() < size - 1 ? s.size() : size - 1;
    memcpy(buf, s.data(), n);
    buf[n] = '\0';
    return n == s.size();
}

}

extern "C" SDL_GPUShaderFormat gfx_gpu_shaders_formats(void) {
#ifdef GE_GPU_MSL
    return SDL_GPU_SHADERFORMAT_SPIRV | SDL_GPU_SHADERFORMAT_MSL;
#else
    return SDL_GPU_SHADERFORMAT_SPIRV;
#endif
}

extern "C" void gfx_gpu_shaders_set_three_point(bool on) {
    std::lock_guard<std::mutex> lk(g_lock);
    g_three_point = on;
}

extern "C" bool gfx_gpu_shaders_get(uint64_t id0, uint32_t id1, SDL_GPUShaderFormat want, struct GpuShaderBlobs* out) {
    std::lock_guard<std::mutex> lk(g_lock);
    const auto key = std::make_tuple((int)KIND_COMBINER, id0, id1, g_three_point);
    auto it = g_programs.find(key);
    if (it == g_programs.end()) {
        struct CCFeatures cc = {};
        gfx_cc_get_features(id0, id1, &cc);
        std::string vs, fs;
        gfx_cc_glsl_combiner(&cc, vk_target(), vs, fs);
        char what[48];
        snprintf(what, sizeof(what), "combiner %016llx %08x", (unsigned long long)id0, (unsigned)id1);
        Program p;
        p.vs = stage_get(0, vs, what);
        p.fs = p.vs != 0 ? stage_get(1, fs, what) : 0;
        p.ok = p.vs != 0 && p.fs != 0;
        p.vs_ubos = 0;
        p.fs_ubos = 1;
        p.fs_samplers = cc.used_textures[1] ? 2 : (cc.used_textures[0] ? 1 : 0);
        it = g_programs.emplace(key, p).first;
    }
    return fill(it->second, want, out);
}

extern "C" void gfx_gpu_shaders_layout(uint64_t id0, uint32_t id1, struct GpuVertexLayout* out) {
    struct CCFeatures cc = {};
    gfx_cc_get_features(id0, id1, &cc);
    memset(out, 0, sizeof(*out));
    uint32_t n = 0, off = 0;
    auto add = [&](uint8_t size) {
        out->attrib_sizes[n] = size;
        out->attrib_offsets[n] = (uint8_t)off;
        off += size;
        n++;
    };
    add(4); /* aVtxPos */
    for (int i = 0; i < 2; i++) {
        if (cc.used_textures[i]) {
            add(2);
            for (int j = 0; j < 2; j++) {
                if (cc.clamp[i][j]) {
                    add(1);
                }
            }
        }
    }
    if (cc.opt_fog) {
        add(4);
    }
    if (cc.opt_ge_pixfog) {
        add(2);
    }
    if (cc.opt_ge_sky_pixdiv) {
        add(1);
    }
    if (cc.opt_grayscale) {
        add(4);
    }
    for (int i = 0; i < cc.num_inputs; i++) {
        add(cc.opt_alpha ? 4 : 3);
    }
    out->num_attribs = n;
    out->num_floats = off;
}

extern "C" bool gfx_gpu_shaders_get_retained(uint64_t id0, uint32_t id1, SDL_GPUShaderFormat want,
                                             struct GpuShaderBlobs* out) {
    if (id1 & SHADER_OPT_GE_SKY_PIXDIV) {
        return false; /* GL's twin cannot link these either: they stay on the interpreter */
    }
    std::lock_guard<std::mutex> lk(g_lock);
    const auto key = std::make_tuple((int)KIND_RETAINED, id0, id1, g_three_point);
    auto it = g_programs.find(key);
    if (it == g_programs.end()) {
        struct CCFeatures cc = {};
        gfx_cc_get_features(id0, id1, &cc);
        std::string vs, fs, unused;
        gfx_cc_glsl_combiner(&cc, vk_target(), unused, fs);
        gfx_cc_glsl_retained_vs(&cc, vk_target(), vs);
        char what[48];
        snprintf(what, sizeof(what), "retained %016llx %08x", (unsigned long long)id0, (unsigned)id1);
        Program p;
        p.vs = stage_get(0, vs, what);
        p.fs = p.vs != 0 ? stage_get(1, fs, what) : 0;
        p.ok = p.vs != 0 && p.fs != 0;
        p.vs_ubos = 2;
        p.fs_ubos = 1;
        p.fs_samplers = cc.used_textures[1] ? 2 : (cc.used_textures[0] ? 1 : 0);
        it = g_programs.emplace(key, p).first;
    }
    return fill(it->second, want, out);
}

extern "C" void gfx_gpu_shaders_layout_retained(uint64_t id0, uint32_t id1, struct GpuVertexLayout* out) {
    struct GpuVertexLayout c;
    gfx_gpu_shaders_layout(id0, id1, &c);
    memset(out, 0, sizeof(*out));
    out->attrib_sizes[0] = 4; /* aRetPos */
    out->attrib_offsets[0] = 0;
    out->attrib_sizes[1] = 4; /* aRetNrm */
    out->attrib_offsets[1] = 4;
    uint32_t n = 2;
    for (uint32_t i = 1; i < c.num_attribs && n < GPU_MAX_VERTEX_ATTRIBS; i++, n++) {
        out->attrib_sizes[n] = c.attrib_sizes[i];
        out->attrib_offsets[n] = (uint8_t)(c.attrib_offsets[i] + 4);
    }
    out->num_attribs = n;
    out->num_floats = c.num_floats + 4;
}

extern "C" bool gfx_gpu_shaders_get_pass(enum GpuPass pass, SDL_GPUShaderFormat want, struct GpuShaderBlobs* out) {
    if ((int)pass < 0 || pass >= GPU_PASS_COUNT) {
        return false;
    }
    std::lock_guard<std::mutex> lk(g_lock);
    const auto key = std::make_tuple((int)KIND_PASS, (uint64_t)pass, 0u, false);
    auto it = g_programs.find(key);
    if (it == g_programs.end()) {
        char what[48];
        snprintf(what, sizeof(what), "pass %s", k_pass_names[pass]);
        Program p;
        p.vs = stage_get(0, k_pass_vs, what);
        p.fs = p.vs != 0 ? stage_get(1, pass_fs(pass), what) : 0;
        p.ok = p.vs != 0 && p.fs != 0;
        p.vs_ubos = 0;
        p.fs_ubos = 1;
        p.fs_samplers = 1;
        it = g_programs.emplace(key, p).first;
    }
    return fill(it->second, want, out);
}

extern "C" void gfx_gpu_shaders_shutdown(void) {
    std::lock_guard<std::mutex> lk(g_lock);
    g_programs.clear();
    g_stages.clear();
    if (g_compiler != nullptr) {
        shaderc_compiler_release(g_compiler);
        g_compiler = nullptr;
    }
}

extern "C" bool gfx_gpu_shaders_source(uint64_t id0, uint32_t id1, bool retained, int stage, char* buf, size_t buf_size) {
    std::lock_guard<std::mutex> lk(g_lock);
    std::string vs, fs;
    combiner_sources(id0, id1, retained, vs, fs);
    return copy_out(stage == 0 ? vs : fs, buf, buf_size);
}

extern "C" bool gfx_gpu_shaders_pass_source(enum GpuPass pass, int stage, char* buf, size_t buf_size) {
    if ((int)pass < 0 || pass >= GPU_PASS_COUNT) {
        return false;
    }
    return copy_out(stage == 0 ? std::string(k_pass_vs) : pass_fs(pass), buf, buf_size);
}

extern "C" void gfx_gpu_shaders_stats(unsigned* compiled, unsigned* disk_hits) {
    std::lock_guard<std::mutex> lk(g_lock);
    *compiled = g_compiled;
    *disk_hits = g_disk_hits;
}
