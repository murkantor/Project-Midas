/* gpu_shader_check: builds every SDL_GPU shader of the given colour combiner
 * ids (Data/shaders.txt / tools/shaders_base.txt lines "<id0> <id1>") through
 * port/fast3d/gfx_gpu_shaders.cpp, in both filter modes, as the combiner,
 * its retained twin and every full-screen pass, then checks each one:
 *   - SPIR-V: spirv-val (Vulkan 1.0) when the tool is on PATH;
 *   - reflection: vertex inputs match GpuVertexLayout, fragment inputs match
 *     vertex outputs, resources sit in SDL_GPU's sets with the counts the
 *     blobs report, uniform block member offsets match gfx_gpu_shaders.h;
 *   - MSL: spirv-cross output exists with the reported entry point;
 *   - --device: SDL_GPU (SDL_GPU_DRIVER, e.g. vulkan on lavapipe) creates the
 *     shaders and a graphics pipeline for every program.
 * Build and run: scripts/port/gpu_shader_check.sh. Exit status 1 on any failure. */

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <set>
#include <string>
#include <utility>
#include <vector>

#include <SDL3/SDL.h>
#include <spirv_cross/spirv_cross_c.h>

#include "gfx_cc.h"
#include "gfx_gpu_shaders.h"

static std::string g_root = ".";
static std::string g_dump;
static bool g_val = true;
static int g_fail = 0;
static std::string g_name; /* current shader, for messages */

extern "C" const char* portRootPath(const char* name) {
    static std::string s;
    s = g_root + "/" + name;
    return s.c_str();
}

extern "C" void portConLogf(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vfprintf(stdout, fmt, ap);
    va_end(ap);
}

static void fail(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    printf("FAIL %s: ", g_name.c_str());
    vprintf(fmt, ap);
    printf("\n");
    va_end(ap);
    g_fail++;
}

/* expected std140 member offsets, from the C structs */
struct Block {
    const char* name;
    unsigned set, binding;
    std::vector<size_t> offsets;
};

static const Block k_combiner_fs = { "CombinerFs", 3, 0,
    { offsetof(GpuCombinerFsUniforms, frame_count), offsetof(GpuCombinerFsUniforms, noise_scale),
      offsetof(GpuCombinerFsUniforms, three_point_filter0), offsetof(GpuCombinerFsUniforms, three_point_filter1) } };
static const Block k_ret_mats = { "RetainedMats", 1, 0, { offsetof(GpuRetainedMatUniforms, rows) } };
static const Block k_ret_draw = { "RetainedDraw", 1, 1,
    { offsetof(GpuRetainedDrawUniforms, mvp), offsetof(GpuRetainedDrawUniforms, fixup),
      offsetof(GpuRetainedDrawUniforms, fogp), offsetof(GpuRetainedDrawUniforms, fogsel),
      offsetof(GpuRetainedDrawUniforms, fog_rgb), offsetof(GpuRetainedDrawUniforms, decal),
      offsetof(GpuRetainedDrawUniforms, light), offsetof(GpuRetainedDrawUniforms, prim),
      offsetof(GpuRetainedDrawUniforms, env), offsetof(GpuRetainedDrawUniforms, input_kind),
      offsetof(GpuRetainedDrawUniforms, shade_slot), offsetof(GpuRetainedDrawUniforms, lod) } };
static const Block k_pass = { "Pass", 3, 0,
    { offsetof(GpuPassUniforms, uv_rect), offsetof(GpuPassUniforms, size), offsetof(GpuPassUniforms, strength),
      offsetof(GpuPassUniforms, gain), offsetof(GpuPassUniforms, size_f), offsetof(GpuPassUniforms, scale),
      offsetof(GpuPassUniforms, freq), offsetof(GpuPassUniforms, frame), offsetof(GpuPassUniforms, paper_white) } };

struct Io {
    unsigned loc, width;
    std::string name;
};

struct Reflect {
    std::vector<Io> in, out;
    std::vector<std::pair<unsigned, unsigned>> samplers; /* set, binding */
    struct Ubo { unsigned set, binding; std::string name; std::vector<size_t> offsets; };
    std::vector<Ubo> ubos;
    bool other = false; /* storage buffers / images etc. */
};

static bool reflect(const void* spv, size_t len, Reflect& r) {
    spvc_context ctx = nullptr;
    spvc_parsed_ir ir = nullptr;
    spvc_compiler comp = nullptr;
    spvc_resources res = nullptr;
    if (spvc_context_create(&ctx) != SPVC_SUCCESS) {
        return false;
    }
    bool ok = spvc_context_parse_spirv(ctx, (const SpvId*)spv, len / 4, &ir) == SPVC_SUCCESS &&
              spvc_context_create_compiler(ctx, SPVC_BACKEND_NONE, ir, SPVC_CAPTURE_MODE_TAKE_OWNERSHIP, &comp) == SPVC_SUCCESS &&
              spvc_compiler_create_shader_resources(comp, &res) == SPVC_SUCCESS;
    if (ok) {
        const spvc_reflected_resource* list;
        size_t n;
        const spvc_resource_type io[2] = { SPVC_RESOURCE_TYPE_STAGE_INPUT, SPVC_RESOURCE_TYPE_STAGE_OUTPUT };
        for (int k = 0; k < 2; k++) {
            spvc_resources_get_resource_list_for_type(res, io[k], &list, &n);
            for (size_t i = 0; i < n; i++) {
                spvc_type t = spvc_compiler_get_type_handle(comp, list[i].type_id);
                Io e = { spvc_compiler_get_decoration(comp, list[i].id, SpvDecorationLocation),
                         spvc_type_get_vector_size(t), list[i].name };
                (k == 0 ? r.in : r.out).push_back(e);
            }
        }
        spvc_resources_get_resource_list_for_type(res, SPVC_RESOURCE_TYPE_SAMPLED_IMAGE, &list, &n);
        for (size_t i = 0; i < n; i++) {
            r.samplers.push_back({ spvc_compiler_get_decoration(comp, list[i].id, SpvDecorationDescriptorSet),
                                   spvc_compiler_get_decoration(comp, list[i].id, SpvDecorationBinding) });
        }
        spvc_resources_get_resource_list_for_type(res, SPVC_RESOURCE_TYPE_UNIFORM_BUFFER, &list, &n);
        for (size_t i = 0; i < n; i++) {
            Reflect::Ubo u;
            u.set = spvc_compiler_get_decoration(comp, list[i].id, SpvDecorationDescriptorSet);
            u.binding = spvc_compiler_get_decoration(comp, list[i].id, SpvDecorationBinding);
            u.name = spvc_compiler_get_name(comp, list[i].base_type_id);
            spvc_type t = spvc_compiler_get_type_handle(comp, list[i].base_type_id);
            for (unsigned m = 0; m < spvc_type_get_num_member_types(t); m++) {
                unsigned off = 0;
                spvc_compiler_type_struct_member_offset(comp, t, m, &off);
                u.offsets.push_back(off);
            }
            r.ubos.push_back(u);
        }
        const spvc_resource_type others[] = { SPVC_RESOURCE_TYPE_STORAGE_BUFFER, SPVC_RESOURCE_TYPE_STORAGE_IMAGE,
                                              SPVC_RESOURCE_TYPE_SEPARATE_IMAGE, SPVC_RESOURCE_TYPE_SEPARATE_SAMPLERS,
                                              SPVC_RESOURCE_TYPE_PUSH_CONSTANT };
        for (spvc_resource_type ty : others) {
            spvc_resources_get_resource_list_for_type(res, ty, &list, &n);
            r.other |= n > 0;
        }
    }
    spvc_context_destroy(ctx);
    return ok;
}

static unsigned g_spv_files = 0;

static void validate_spv(const void* spv, size_t len, const char* stage) {
    if (g_dump.empty()) {
        return;
    }
    char path[512];
    snprintf(path, sizeof(path), "%s/%06u_%s.spv", g_dump.c_str(), g_spv_files++, stage);
    FILE* f = fopen(path, "wb");
    if (f == NULL) {
        fail("cannot write %s", path);
        return;
    }
    fwrite(spv, 1, len, f);
    fclose(f);
    if (g_val) {
        std::string cmd = std::string("spirv-val --target-env vulkan1.0 ") + path + " > " + path + ".val 2>&1";
        if (system(cmd.c_str()) != 0) {
            fail("spirv-val rejected %s (see %s.val)", path, path);
        }
    }
}

static void check_blocks(const Reflect& r, const std::vector<const Block*>& want, unsigned want_set, unsigned count) {
    if (r.ubos.size() > count) {
        fail("%zu uniform blocks, blobs say %u", r.ubos.size(), count);
    }
    for (const Reflect::Ubo& u : r.ubos) {
        if (u.set != want_set || u.binding >= count) {
            fail("uniform block %s at set %u binding %u (want set %u, < %u)", u.name.c_str(), u.set, u.binding, want_set, count);
        }
        /* by slot: the optimiser drops the block names */
        const Block* b = nullptr;
        for (const Block* w : want) {
            if (u.set == w->set && u.binding == w->binding) {
                b = w;
            }
        }
        if (b == nullptr) {
            fail("unexpected uniform block at set %u binding %u", u.set, u.binding);
            continue;
        }
        if (u.offsets != b->offsets) {
            fail("uniform block at set %u binding %u does not match %s in gfx_gpu_shaders.h", u.set, u.binding, b->name);
        }
    }
}

/* one program: SPIR-V checks, reflection against the layout/blob counts, MSL */
static void check_program(const GpuShaderBlobs& b, const GpuVertexLayout* layout, const std::vector<const Block*>& vs_blocks,
                          const std::vector<const Block*>& fs_blocks) {
    validate_spv(b.vs, b.vs_len, "vs");
    validate_spv(b.fs, b.fs_len, "fs");
    Reflect v, f;
    if (!reflect(b.vs, b.vs_len, v) || !reflect(b.fs, b.fs_len, f)) {
        fail("spirv-cross cannot parse the SPIR-V");
        return;
    }
    if (layout != nullptr) {
        /* the optimiser drops inputs a shader never reads (the retained twin's
         * aGeFogP, as on GL): the pipeline may describe more than it consumes */
        if (v.in.size() > layout->num_attribs) {
            fail("%zu vertex inputs, layout has %u", v.in.size(), layout->num_attribs);
        }
        for (const Io& e : v.in) {
            if (e.loc >= layout->num_attribs || e.width != layout->attrib_sizes[e.loc]) {
                fail("vertex input %s at location %u width %u does not match the layout", e.name.c_str(), e.loc, e.width);
            }
        }
    }
    for (const Io& e : f.in) {
        bool found = false;
        for (const Io& o : v.out) {
            if (o.loc == e.loc) {
                found = true;
                if (o.width != e.width || o.name != e.name) {
                    fail("fragment input %s (loc %u) meets vertex output %s", e.name.c_str(), e.loc, o.name.c_str());
                }
            }
        }
        if (!found) {
            fail("fragment input %s (loc %u) has no vertex output", e.name.c_str(), e.loc);
        }
    }
    if (!v.samplers.empty() || v.other || f.other) {
        fail("unexpected resources");
    }
    for (auto& s : f.samplers) {
        if (s.first != 2 || s.second >= b.fs_samplers) {
            fail("sampler at set %u binding %u (fs_samplers %u)", s.first, s.second, b.fs_samplers);
        }
    }
    check_blocks(v, vs_blocks, 1, b.vs_uniform_buffers);
    check_blocks(f, fs_blocks, 3, b.fs_uniform_buffers);
}

static void check_msl(bool ok, const GpuShaderBlobs& m) {
    if (!ok) {
        fail("no MSL");
        return;
    }
    if (m.fmt != SDL_GPU_SHADERFORMAT_MSL || m.vs_len == 0 || m.fs_len == 0 ||
        strstr((const char*)m.vs, m.entrypoint) == NULL || strstr((const char*)m.fs, m.entrypoint) == NULL ||
        strstr((const char*)m.vs, "vertex ") == NULL || strstr((const char*)m.fs, "fragment ") == NULL) {
        fail("MSL output malformed");
        return;
    }
    if (!g_dump.empty()) {
        char path[512];
        for (int s = 0; s < 2; s++) {
            snprintf(path, sizeof(path), "%s/%06u_%s.metal", g_dump.c_str(), g_spv_files, s == 0 ? "vs" : "fs");
            FILE* f = fopen(path, "wb");
            if (f != NULL) {
                fwrite(s == 0 ? m.vs : m.fs, 1, s == 0 ? m.vs_len : m.fs_len, f);
                fclose(f);
            }
        }
    }
}

static SDL_GPUDevice* g_dev = nullptr;
static unsigned g_pipelines = 0;

static SDL_GPUShader* make_shader(const GpuShaderBlobs& b, int stage) {
    SDL_GPUShaderCreateInfo si;
    SDL_zero(si);
    si.code = (const Uint8*)(stage == 0 ? b.vs : b.fs);
    si.code_size = stage == 0 ? b.vs_len : b.fs_len;
    si.entrypoint = b.entrypoint;
    si.format = b.fmt;
    si.stage = stage == 0 ? SDL_GPU_SHADERSTAGE_VERTEX : SDL_GPU_SHADERSTAGE_FRAGMENT;
    si.num_samplers = stage == 0 ? 0 : b.fs_samplers;
    si.num_uniform_buffers = stage == 0 ? b.vs_uniform_buffers : b.fs_uniform_buffers;
    return SDL_CreateGPUShader(g_dev, &si);
}

/* the shaders and one pipeline with the backend's shape (blend, depth, no depth clip) */
static void check_device(const GpuShaderBlobs& b, const GpuVertexLayout* layout) {
    if (g_dev == nullptr) {
        return;
    }
    SDL_GPUShader* vs = make_shader(b, 0);
    SDL_GPUShader* fs = make_shader(b, 1);
    if (vs == nullptr || fs == nullptr) {
        fail("SDL_CreateGPUShader: %s", SDL_GetError());
    } else {
        SDL_GPUGraphicsPipelineCreateInfo pi;
        SDL_zero(pi);
        SDL_GPUVertexBufferDescription vb;
        SDL_zero(vb);
        SDL_GPUVertexAttribute at[GPU_MAX_VERTEX_ATTRIBS];
        static const SDL_GPUVertexElementFormat fmt[5] = { SDL_GPU_VERTEXELEMENTFORMAT_INVALID, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT,
            SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4 };
        if (layout != nullptr) {
            vb.slot = 0;
            vb.pitch = layout->num_floats * 4;
            vb.input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX;
            for (uint32_t i = 0; i < layout->num_attribs; i++) {
                at[i].location = i;
                at[i].buffer_slot = 0;
                at[i].format = fmt[layout->attrib_sizes[i]];
                at[i].offset = layout->attrib_offsets[i] * 4;
            }
            pi.vertex_input_state.vertex_buffer_descriptions = &vb;
            pi.vertex_input_state.num_vertex_buffers = 1;
            pi.vertex_input_state.vertex_attributes = at;
            pi.vertex_input_state.num_vertex_attributes = layout->num_attribs;
        }
        pi.vertex_shader = vs;
        pi.fragment_shader = fs;
        pi.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
        pi.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
        pi.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
        pi.rasterizer_state.enable_depth_clip = false;
        pi.multisample_state.sample_count = SDL_GPU_SAMPLECOUNT_1;
        SDL_GPUColorTargetDescription ct;
        SDL_zero(ct);
        ct.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
        ct.blend_state.enable_blend = layout != nullptr;
        ct.blend_state.src_color_blendfactor = SDL_GPU_BLENDFACTOR_SRC_ALPHA;
        ct.blend_state.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
        ct.blend_state.color_blend_op = SDL_GPU_BLENDOP_ADD;
        ct.blend_state.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
        ct.blend_state.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ZERO;
        ct.blend_state.alpha_blend_op = SDL_GPU_BLENDOP_ADD;
        pi.target_info.color_target_descriptions = &ct;
        pi.target_info.num_color_targets = 1;
        if (layout != nullptr) {
            pi.depth_stencil_state.enable_depth_test = true;
            pi.depth_stencil_state.enable_depth_write = true;
            pi.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_LESS_OR_EQUAL;
            pi.target_info.has_depth_stencil_target = true;
            pi.target_info.depth_stencil_format = SDL_GPU_TEXTUREFORMAT_D16_UNORM;
        }
        SDL_GPUGraphicsPipeline* p = SDL_CreateGPUGraphicsPipeline(g_dev, &pi);
        if (p == nullptr) {
            fail("SDL_CreateGPUGraphicsPipeline: %s", SDL_GetError());
        } else {
            g_pipelines++;
            SDL_ReleaseGPUGraphicsPipeline(g_dev, p);
        }
    }
    if (vs != nullptr) {
        SDL_ReleaseGPUShader(g_dev, vs);
    }
    if (fs != nullptr) {
        SDL_ReleaseGPUShader(g_dev, fs);
    }
}

int main(int argc, char** argv) {
    std::vector<std::pair<uint64_t, uint32_t>> ids;
    std::set<std::pair<uint64_t, uint32_t>> seen;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--root") == 0 && i + 1 < argc) {
            g_root = argv[++i];
        } else if (strcmp(argv[i], "--dump") == 0 && i + 1 < argc) {
            g_dump = argv[++i];
        } else if (strcmp(argv[i], "--no-val") == 0) {
            g_val = false;
        } else if (strcmp(argv[i], "--device") == 0) {
            if (!SDL_Init(SDL_INIT_VIDEO)) {
                fprintf(stderr, "gpu_shader_check: SDL_Init: %s\n", SDL_GetError());
                return 2;
            }
            g_dev = SDL_CreateGPUDevice(gfx_gpu_shaders_formats(), false, NULL);
            if (g_dev == nullptr) {
                fprintf(stderr, "gpu_shader_check: SDL_CreateGPUDevice: %s\n", SDL_GetError());
                return 2;
            }
            printf("gpu_shader_check: device %s\n", SDL_GetGPUDeviceDriver(g_dev));
        } else if (strcmp(argv[i], "--all-opts") == 0) {
            /* every option bit on a two-texel 2-cycle combiner and a shade-only one */
            const uint64_t bases[2] = { 0xd000d00001081208ull, 0x0000000001010101ull };
            for (uint64_t base : bases) {
                for (int bit = 0; bit < 32; bit++) {
                    if (bit >= 16 && bit < 28) {
                        continue; /* cleared by gfx_sp_tri1 (gfx_cc.h) */
                    }
                    const uint32_t id1 = (1u << bit) | 1u;
                    if (seen.insert({ base, id1 }).second) {
                        ids.push_back({ base, id1 });
                    }
                }
            }
        } else {
            FILE* f = fopen(argv[i], "r");
            if (f == NULL) {
                fprintf(stderr, "gpu_shader_check: cannot open %s\n", argv[i]);
                return 2;
            }
            unsigned long long a;
            unsigned b;
            while (fscanf(f, "%llx %x", &a, &b) == 2) {
                if (seen.insert({ a, b }).second) {
                    ids.push_back({ a, b });
                }
            }
            fclose(f);
        }
    }
    if (g_val && system("spirv-val --version > /dev/null 2>&1") != 0) {
        printf("gpu_shader_check: spirv-val not found, SPIR-V validation skipped\n");
        g_val = false;
    }
    const bool msl = (gfx_gpu_shaders_formats() & SDL_GPU_SHADERFORMAT_MSL) != 0;
    unsigned programs = 0, retained = 0, refused = 0;
    for (int tp = 0; tp < 2; tp++) {
        gfx_gpu_shaders_set_three_point(tp != 0);
        for (auto& id : ids) {
            char name[96];
            GpuShaderBlobs b, m;
            GpuVertexLayout lay;
            snprintf(name, sizeof(name), "combiner %016llx %08x%s", (unsigned long long)id.first, id.second, tp ? " 3point" : "");
            g_name = name;
            gfx_gpu_shaders_layout(id.first, id.second, &lay);
            if (!gfx_gpu_shaders_get(id.first, id.second, SDL_GPU_SHADERFORMAT_SPIRV, &b)) {
                fail("SPIR-V compile failed");
            } else {
                check_program(b, &lay, {}, { &k_combiner_fs });
                check_device(b, &lay);
                if (msl) {
                    check_msl(gfx_gpu_shaders_get(id.first, id.second, SDL_GPU_SHADERFORMAT_MSL, &m), m);
                }
            }
            programs++;
            snprintf(name, sizeof(name), "retained %016llx %08x%s", (unsigned long long)id.first, id.second, tp ? " 3point" : "");
            g_name = name;
            gfx_gpu_shaders_layout_retained(id.first, id.second, &lay);
            if (!gfx_gpu_shaders_get_retained(id.first, id.second, SDL_GPU_SHADERFORMAT_SPIRV, &b)) {
                if (!(id.second & SHADER_OPT_GE_SKY_PIXDIV)) {
                    fail("SPIR-V compile failed");
                } else {
                    refused++;
                }
            } else {
                check_program(b, &lay, { &k_ret_mats, &k_ret_draw }, { &k_combiner_fs });
                check_device(b, &lay);
                if (msl) {
                    check_msl(gfx_gpu_shaders_get_retained(id.first, id.second, SDL_GPU_SHADERFORMAT_MSL, &m), m);
                }
                retained++;
            }
        }
    }
    for (int p = 0; p < GPU_PASS_COUNT; p++) {
        GpuShaderBlobs b, m;
        g_name = "pass " + std::to_string(p);
        if (!gfx_gpu_shaders_get_pass((enum GpuPass)p, SDL_GPU_SHADERFORMAT_SPIRV, &b)) {
            fail("SPIR-V compile failed");
            continue;
        }
        check_program(b, nullptr, {}, { &k_pass });
        check_device(b, nullptr);
        if (msl) {
            check_msl(gfx_gpu_shaders_get_pass((enum GpuPass)p, SDL_GPU_SHADERFORMAT_MSL, &m), m);
        }
    }
    unsigned compiled = 0, hits = 0;
    gfx_gpu_shaders_stats(&compiled, &hits);
    printf("gpu_shader_check: %zu ids, %u combiner programs, %u retained (%u refused: sky divide), %d passes; "
           "stages compiled %u, from disk cache %u; spirv-val %s, MSL %s; %d failure(s)\n",
           ids.size(), programs, retained, refused, (int)GPU_PASS_COUNT, compiled, hits, g_val ? "on" : "off",
           msl ? "on" : "off", g_fail);
    if (g_dev != nullptr) {
        printf("gpu_shader_check: %u SDL_GPU pipelines created on %s\n", g_pipelines, SDL_GetGPUDeviceDriver(g_dev));
        SDL_DestroyGPUDevice(g_dev);
        SDL_Quit();
    }
    gfx_gpu_shaders_shutdown();
    return g_fail == 0 ? 0 : 1;
}
