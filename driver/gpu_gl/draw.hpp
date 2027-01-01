// SPDX-License-Identifier: GPL-3.0-or-later
// Drawing: vertex and pixel shaders, input layouts, vertex, index and constant buffers, 2D textures,
// samplers, blending, depth and stencil, rasterizer states, scissors, one render target, device contexts.
// Not yet: other shader stages.
// Included by main.cpp after images, buffers and memory().

struct Combined {  // GLSL has one object for what Direct3D binds as a texture and a sampler
    u32 texture, sampler;  // Direct3D slots; sampler 16: none, the shader only fetches
    std::string name;
};
struct Shader {
    dxbc::Stage stage;
    std::string glsl;  // empty: cannot be used
    std::vector<std::pair<u32, std::string>> blocks;  // Direct3D constant slot, GLSL block name
    std::vector<Combined> textures;
};
static std::unordered_map<u32, Shader> g_shaders;
static std::unordered_map<u32, std::vector<LayoutElement>> g_layouts;
static std::map<std::pair<u32, u32>, GLuint> g_programs;  // (vertex, pixel) shader; 0: did not link

struct State {
    u32 depth_view, depth, stencil_ref, raster;
    ScissorsCmd scissors;
    u32 shader[6], constants[6][16], constants_at[6][16];
    u32 layout, topology, target;
    VertexBuffer vertex[32];
    u32 index, index_format, index_offset;
    ViewportsCmd viewports;
    u32 textures[6][16], samplers[6][16];
    BlendStateCmd blend;
};
static State g_state;
static std::unordered_map<u32, State> g_saved;  // of the device contexts that are not the current one
static u32 g_context;
static std::unordered_map<u32, DepthCmd> g_depths;
static std::unordered_map<u32, RasterCmd> g_rasters;
static std::unordered_map<u32, BlendCmd> g_blends;
static std::unordered_map<u32, GLuint> g_samplers;

// SPIR-V from PocketNT's translator to GLSL 3.30. Values between the stages are matched by name there, not by location.
static bool to_glsl(const std::vector<u32>& spirv, const dxbc::Info& info, Shader& s) {
    spvc_context ctx = nullptr;
    if (spvc_context_create(&ctx) != SPVC_SUCCESS) return false;
    spvc_parsed_ir ir = nullptr;
    spvc_compiler comp = nullptr;
    spvc_compiler_options options = nullptr;
    spvc_resources res = nullptr;
    const char* text = nullptr;
    const bool ok = [&] {
        if (spvc_context_parse_spirv(ctx, spirv.data(), spirv.size(), &ir) != SPVC_SUCCESS ||
            spvc_context_create_compiler(ctx, SPVC_BACKEND_GLSL, ir, SPVC_CAPTURE_MODE_TAKE_OWNERSHIP, &comp) != SPVC_SUCCESS ||
            spvc_compiler_create_compiler_options(comp, &options) != SPVC_SUCCESS)
            return false;
        spvc_compiler_options_set_uint(options, SPVC_COMPILER_OPTION_GLSL_VERSION, 330);
        spvc_compiler_options_set_bool(options, SPVC_COMPILER_OPTION_GLSL_ES, SPVC_FALSE);
        spvc_compiler_options_set_bool(options, SPVC_COMPILER_OPTION_GLSL_ENABLE_420PACK_EXTENSION, SPVC_FALSE);
        spvc_compiler_install_compiler_options(comp, options);
        spvc_variable_id dummy = 0;
        if (spvc_compiler_build_dummy_sampler_for_combined_images(comp, &dummy) != SPVC_SUCCESS ||
            spvc_compiler_build_combined_image_samplers(comp) != SPVC_SUCCESS)
            return false;
        const spvc_combined_image_sampler* pairs = nullptr;
        size_t count = 0;
        if (spvc_compiler_get_combined_image_samplers(comp, &pairs, &count) != SPVC_SUCCESS) return false;
        for (size_t i = 0; i < count; ++i) {
            u32 texture = 16, sampler = 16;
            for (const dxbc::Slot& slot : info.slots) {
                if (slot.kind == dxbc::Kind::Texture && slot.binding == spvc_compiler_get_decoration(comp, pairs[i].image_id, SpvDecorationBinding))
                    texture = slot.slot;
                if (slot.kind == dxbc::Kind::Sampler && pairs[i].sampler_id != dummy &&
                    slot.binding == spvc_compiler_get_decoration(comp, pairs[i].sampler_id, SpvDecorationBinding))
                    sampler = slot.slot;
            }
            const std::string name = "tex_" + std::to_string(u32(s.stage)) + "_" + std::to_string(i);
            spvc_compiler_set_name(comp, pairs[i].combined_id, name.c_str());
            s.textures.push_back({texture, sampler, name});
        }
        if (spvc_compiler_create_shader_resources(comp, &res) != SPVC_SUCCESS) return false;
        const spvc_reflected_resource* list = nullptr;
        size_t n = 0;
        spvc_resources_get_resource_list_for_type(res, s.stage == dxbc::Stage::Vertex ? SPVC_RESOURCE_TYPE_STAGE_OUTPUT
                                                                                       : SPVC_RESOURCE_TYPE_STAGE_INPUT, &list, &n);
        for (size_t i = 0; i < n; ++i) {
            if (!spvc_compiler_has_decoration(comp, list[i].id, SpvDecorationLocation)) continue;
            const u32 at = spvc_compiler_get_decoration(comp, list[i].id, SpvDecorationLocation);
            spvc_compiler_set_name(comp, list[i].id, ("link" + std::to_string(at)).c_str());
            spvc_compiler_unset_decoration(comp, list[i].id, SpvDecorationLocation);
        }
        spvc_resources_get_resource_list_for_type(res, SPVC_RESOURCE_TYPE_UNIFORM_BUFFER, &list, &n);
        for (size_t i = 0; i < n; ++i) {
            const u32 binding = spvc_compiler_get_decoration(comp, list[i].id, SpvDecorationBinding);
            for (const dxbc::Slot& slot : info.slots) {
                if (slot.kind != dxbc::Kind::Constants || slot.binding != binding) continue;
                const std::string name = "cb_" + std::to_string(u32(s.stage)) + "_" + std::to_string(slot.slot);
                spvc_compiler_set_name(comp, list[i].base_type_id, name.c_str());
                s.blocks.push_back({slot.slot, name});
            }
        }
        return spvc_compiler_compile(comp, &text) == SPVC_SUCCESS;
    }();
    if (ok) s.glsl = text;
    else fprintf(stderr, "[gpu-gl] spirv-cross: %s\n", spvc_context_get_last_error_string(ctx));
    spvc_context_destroy(ctx);
    return ok;
}

static void create_shader(const ShaderCmd& c) {
    const u32* code = reinterpret_cast<const u32*>(&c + 1);
    if (c.words < 2 || sizeof c + u64(c.words) * 4 > c.size) return;
    Shader s{dxbc::Stage(code[0] >> 16), {}, {}, {}};
    if (s.stage == dxbc::Stage::Vertex || s.stage == dxbc::Stage::Pixel) {
        dxbc::Key key;
        dxbc::Info info;
        std::vector<u32> spirv;
        std::string error;
        if (!dxbc::translate(code, c.words, key, s.stage == dxbc::Stage::Vertex ? 0 : 1, spirv, info, error))
            fprintf(stderr, "[gpu-gl] shader %u: %s\n", c.id, error.c_str());
        else if (std::any_of(info.slots.begin(), info.slots.end(), [](const dxbc::Slot& x) {
                     if (x.kind == dxbc::Kind::Constants || x.kind == dxbc::Kind::Sampler) return x.slot >= 16;
                     return x.kind != dxbc::Kind::Texture || x.dim != dxbc::Tex2D || x.slot >= 16;
                 }))
            fprintf(stderr, "[gpu-gl] shader %u uses a resource that is not done yet\n", c.id);
        else
            to_glsl(spirv, info, s);
    }
    g_shaders[c.id] = s;
}

static GLuint compile(GLenum type, const std::string& text) {
    GLuint s = glCreateShader(type);
    const char* p = text.c_str();
    glShaderSource(s, 1, &p, nullptr);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (ok) return s;
    char log[2048];
    glGetShaderInfoLog(s, sizeof log, nullptr, log);
    fprintf(stderr, "[gpu-gl] GLSL: %s\n", log);
    glDeleteShader(s);
    return 0;
}

static GLuint program(u32 vs, u32 ps) {
    auto found = g_programs.find({vs, ps});
    if (found != g_programs.end()) return found->second;
    GLuint& out = g_programs[{vs, ps}];  // 0 until it has linked
    auto v = g_shaders.find(vs), p = g_shaders.find(ps);
    if (v == g_shaders.end() || p == g_shaders.end() || v->second.glsl.empty() || p->second.glsl.empty()) return 0;
    const GLuint a = compile(GL_VERTEX_SHADER, v->second.glsl), b = compile(GL_FRAGMENT_SHADER, p->second.glsl);
    if (a && b) {
        const GLuint prog = glCreateProgram();
        glAttachShader(prog, a);
        glAttachShader(prog, b);
        glLinkProgram(prog);
        GLint ok = 0;
        glGetProgramiv(prog, GL_LINK_STATUS, &ok);
        if (ok) {
            for (const Shader* s : {&v->second, &p->second})
                for (auto& [slot, name] : s->blocks) {
                    const GLuint i = glGetUniformBlockIndex(prog, name.c_str());
                    if (i != GL_INVALID_INDEX) glUniformBlockBinding(prog, i, u32(s->stage) * 16 + slot);
                }
            glUseProgram(prog);
            GLint unit = 0;
            for (const Shader* s : {&v->second, &p->second})
                for (const Combined& t : s->textures) glUniform1i(glGetUniformLocation(prog, t.name.c_str()), unit++);
            out = prog;
        } else {
            fprintf(stderr, "[gpu-gl] shaders %u and %u do not link\n", vs, ps);
            glDeleteProgram(prog);
        }
    }
    glDeleteShader(a);
    glDeleteShader(b);
    return out;
}

static void create_sampler(const SamplerCmd& c) {
    GLuint& s = g_samplers[c.id];
    if (!s) glGenSamplers(1, &s);
    const bool mip = c.filter & 1, mag = c.filter & 4, min = c.filter & 0x10;  // D3D11_FILTER
    glSamplerParameteri(s, GL_TEXTURE_MAG_FILTER, mag ? GL_LINEAR : GL_NEAREST);
    glSamplerParameteri(s, GL_TEXTURE_MIN_FILTER, min ? (mip ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR_MIPMAP_NEAREST)
                                                      : (mip ? GL_NEAREST_MIPMAP_LINEAR : GL_NEAREST_MIPMAP_NEAREST));
    static constexpr GLenum kAddress[] = {GL_REPEAT, GL_REPEAT, GL_MIRRORED_REPEAT, GL_CLAMP_TO_EDGE, GL_CLAMP_TO_BORDER,
                                          GL_CLAMP_TO_EDGE};  // mirror once is clamped
    static constexpr GLenum kSide[] = {GL_TEXTURE_WRAP_S, GL_TEXTURE_WRAP_T, GL_TEXTURE_WRAP_R};
    for (int i = 0; i < 3; ++i) glSamplerParameteri(s, kSide[i], GLint(kAddress[c.address[i] < 6 ? c.address[i] : 0]));
    glSamplerParameterfv(s, GL_TEXTURE_BORDER_COLOR, c.border);
    glSamplerParameterf(s, GL_TEXTURE_LOD_BIAS, c.lod_bias);
    glSamplerParameterf(s, GL_TEXTURE_MIN_LOD, c.min_lod);
    glSamplerParameterf(s, GL_TEXTURE_MAX_LOD, c.max_lod);
}

static void blend() {
    auto b = g_blends.find(g_state.blend.id);
    if (b == g_blends.end()) {  // none: what Direct3D does by default
        glDisable(GL_BLEND);
        glColorMask(1, 1, 1, 1);
        return;
    }
    static constexpr GLenum kFactor[] = {GL_ONE, GL_ZERO, GL_ONE, GL_SRC_COLOR, GL_ONE_MINUS_SRC_COLOR, GL_SRC_ALPHA,
        GL_ONE_MINUS_SRC_ALPHA, GL_DST_ALPHA, GL_ONE_MINUS_DST_ALPHA, GL_DST_COLOR, GL_ONE_MINUS_DST_COLOR, GL_SRC_ALPHA_SATURATE,
        GL_ONE, GL_ONE, GL_CONSTANT_COLOR, GL_ONE_MINUS_CONSTANT_COLOR};  // two sources are not done
    static constexpr GLenum kOp[] = {GL_FUNC_ADD, GL_FUNC_ADD, GL_FUNC_SUBTRACT, GL_FUNC_REVERSE_SUBTRACT, GL_MIN, GL_MAX};
    auto factor = [](u32 f) { return kFactor[f < 16 ? f : 0]; };
    auto op = [](u32 o) { return kOp[o < 6 ? o : 0]; };
    const BlendTarget& t = b->second.target[0];
    glColorMask(t.mask & 1, (t.mask >> 1) & 1, (t.mask >> 2) & 1, (t.mask >> 3) & 1);
    if (!t.enable) {
        glDisable(GL_BLEND);
        return;
    }
    glEnable(GL_BLEND);
    glBlendFuncSeparate(factor(t.src), factor(t.dst), factor(t.src_alpha), factor(t.dst_alpha));
    glBlendEquationSeparate(op(t.op), op(t.op_alpha));
    glBlendColor(g_state.blend.factor[0], g_state.blend.factor[1], g_state.blend.factor[2], g_state.blend.factor[3]);
}

static void context(const ContextCmd& c) {
    if (c.end) {
        g_saved.erase(c.id);
        if (c.id == g_context) g_context = ~0u, g_state = {};
        return;
    }
    if (c.id == g_context) return;
    if (g_context != ~0u) g_saved[g_context] = g_state;
    g_context = c.id;
    g_state = g_saved[c.id];
}

// Depth, stencil, culling and scissors, each as Direct3D has it when nothing is set.
static void depth_and_raster() {
    auto d = g_depths.find(g_state.depth);
    static const DepthCmd kNoDepth{{}, 0, 1, 1, 2, 0, 0xFF, 0xFF, 0, {1, 1, 1, 8}, {1, 1, 1, 8}};
    const DepthCmd& z = d == g_depths.end() ? kNoDepth : d->second;
    auto func = [](u32 f) { return GLenum(GL_NEVER + (f >= 1 && f <= 8 ? f - 1 : 7)); };
    if (z.enable) glEnable(GL_DEPTH_TEST);
    else glDisable(GL_DEPTH_TEST);
    glDepthMask(z.write != 0);
    glDepthFunc(func(z.func));
    if (z.stencil) {
        static constexpr GLenum kOp[] = {GL_KEEP, GL_KEEP, GL_ZERO, GL_REPLACE, GL_INCR, GL_DECR, GL_INVERT, GL_INCR_WRAP, GL_DECR_WRAP};
        auto op = [](u32 o) { return kOp[o < 9 ? o : 0]; };
        glEnable(GL_STENCIL_TEST);
        glStencilMask(z.write_mask);
        for (auto [face, s] : {std::pair{GLenum(GL_FRONT), &z.front}, std::pair{GLenum(GL_BACK), &z.back}}) {
            glStencilFuncSeparate(face, func(s->func), GLint(g_state.stencil_ref), z.read_mask);
            glStencilOpSeparate(face, op(s->fail), op(s->depth_fail), op(s->pass));
        }
    } else {
        glDisable(GL_STENCIL_TEST);
    }

    auto r = g_rasters.find(g_state.raster);
    const bool set = r != g_rasters.end();
    const u32 cull = set ? r->second.cull : 3;  // 1 none, 2 front, 3 back
    if (cull == 1) glDisable(GL_CULL_FACE);
    else glEnable(GL_CULL_FACE), glCullFace(cull == 2 ? GL_FRONT : GL_BACK);
    // Clockwise on the screen is Direct3D's front. Checked by the test with culling of either side.
    glFrontFace(set && r->second.ccw ? GL_CCW : GL_CW);
    glPolygonMode(GL_FRONT_AND_BACK, set && r->second.fill == 2 ? GL_LINE : GL_FILL);
    if (set && (r->second.bias || r->second.slope != 0)) {
        glEnable(GL_POLYGON_OFFSET_FILL);
        glPolygonOffset(r->second.slope, float(r->second.bias));
    } else {
        glDisable(GL_POLYGON_OFFSET_FILL);
    }
    if (set && !r->second.depth_clip) glEnable(GL_DEPTH_CLAMP);
    else glDisable(GL_DEPTH_CLAMP);
    if (set && r->second.scissor && g_state.scissors.count) {
        const int32_t* s = g_state.scissors.r[0];  // left, top, right, bottom
        glEnable(GL_SCISSOR_TEST);
        glScissor(s[0], s[1], std::max(0, s[2] - s[0]), std::max(0, s[3] - s[1]));
    } else {
        glDisable(GL_SCISSOR_TEST);
    }
}

static void clear_depth(const ClearCmd& c) {
    auto v = g_views.find(c.view);
    if (v == g_views.end()) return;
    auto i = g_images.find(v->second.image);
    if (i == g_images.end() || !i->second.depth) return;
    glBindFramebuffer(GL_FRAMEBUFFER, g_depth_fbo);
    glDrawBuffer(GL_NONE);
    glReadBuffer(GL_NONE);
    attach_depth(i->second, v->second.mip);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) return;
    glDisable(GL_SCISSOR_TEST);  // a clear is of everything
    glDepthMask(1);
    glStencilMask(0xFF);
    const float z = c.f[0];
    const GLint stencil = GLint(c.u[1]);
    if (c.flags & 1) glClearBufferfv(GL_DEPTH, 0, &z);
    if ((c.flags & 2) && i->second.stencil) glClearBufferiv(GL_STENCIL, 0, &stencil);
}

// A copy of a buffer's bytes in a GL buffer, made for this draw. Slow, and simple.
static bool load(GLenum target, GLuint gl, u32 id, u64 at_least = 0) {
    auto i = g_buffers.find(id);
    if (i == g_buffers.end()) return false;
    const u8* p = memory(i->second.at, i->second.size);
    if (!p) return false;
    glBindBuffer(target, gl);
    glBufferData(target, GLsizeiptr(std::max<u64>(i->second.size, at_least)), nullptr, GL_STREAM_DRAW);
    glBufferSubData(target, 0, i->second.size, p);
    return true;
}

static void draw(const DrawCmd& c, bool indexed) {
    static GLuint vao, vbo[32], ibo, ubo[32];
    if (!vao) {
        glGenVertexArrays(1, &vao);
        glGenBuffers(32, vbo);
        glGenBuffers(1, &ibo);
        glGenBuffers(32, ubo);
    }
    const u32 vs = g_state.shader[u32(dxbc::Stage::Vertex)], ps = g_state.shader[u32(dxbc::Stage::Pixel)];
    const GLuint prog = program(vs, ps);
    auto view = g_views.find(g_state.target);
    auto layout = g_layouts.find(g_state.layout);
    if (!prog || view == g_views.end() || layout == g_layouts.end()) return;
    auto image = g_images.find(view->second.image);
    if (image == g_images.end() || !attach(image->second, view->second.mip)) return;
    auto deep = g_views.find(g_state.depth_view);
    if (deep != g_views.end()) {
        auto z = g_images.find(deep->second.image);
        if (z != g_images.end() && z->second.depth) attach_depth(z->second, deep->second.mip);
    }
    static constexpr GLenum kTopology[] = {0, GL_POINTS, GL_LINES, GL_LINE_STRIP, GL_TRIANGLES, GL_TRIANGLE_STRIP};
    if (g_state.topology < 1 || g_state.topology > 5) return;
    const GLenum mode = kTopology[g_state.topology];
    const float* vp = g_state.viewports.v[0];
    if (!g_state.viewports.count) return;
    glViewportIndexedf(0, vp[0], vp[1], vp[2], vp[3]);
    glDepthRange(vp[4], vp[5]);
    glUseProgram(prog);

    glBindVertexArray(vao);
    for (GLuint a = 0; a < 16; ++a) glDisableVertexAttribArray(a);
    for (const LayoutElement& e : layout->second) {
        if (e.reg >= 16 || e.slot >= 32) continue;
        GLint count;
        GLenum type = GL_FLOAT;
        GLboolean normal = GL_FALSE;
        switch (e.format) {  // DXGI
        case 2: count = 4; break;
        case 6: count = 3; break;
        case 16: count = 2; break;
        case 41: count = 1; break;
        case 28: count = 4, type = GL_UNSIGNED_BYTE, normal = GL_TRUE; break;
        case 87: count = GL_BGRA, type = GL_UNSIGNED_BYTE, normal = GL_TRUE; break;
        default: fprintf(stderr, "[gpu-gl] vertex format %u is not done yet\n", e.format); return;
        }
        const VertexBuffer& b = g_state.vertex[e.slot];
        if (!load(GL_ARRAY_BUFFER, vbo[e.slot], b.buffer)) return;
        glEnableVertexAttribArray(e.reg);
        glVertexAttribPointer(e.reg, count, type, normal, GLsizei(b.stride), reinterpret_cast<void*>(uintptr_t(b.offset) + e.offset));
        glVertexAttribDivisor(e.reg, e.per_instance ? e.step : 0);
    }

    for (u32 stage : {u32(dxbc::Stage::Pixel), u32(dxbc::Stage::Vertex)}) {
        auto s = g_shaders.find(g_state.shader[stage]);
        for (auto& [slot, name] : s->second.blocks) {
            if (slot >= 16) continue;
            const GLuint at = stage * 16 + slot;
            const GLuint index = glGetUniformBlockIndex(prog, name.c_str());
            if (index == GL_INVALID_INDEX) continue;
            GLint need = 0;  // GL wants the whole block behind a binding
            glGetActiveUniformBlockiv(prog, index, GL_UNIFORM_BLOCK_DATA_SIZE, &need);
            auto buffer = g_buffers.find(g_state.constants[stage][slot]);
            if (buffer == g_buffers.end()) return;
            const u32 from = g_state.constants_at[stage][slot];
            if (from >= buffer->second.size) return;
            const u32 have = std::min<u32>(buffer->second.size - from, u32(need));
            const u8* p = memory({buffer->second.at.arena, buffer->second.at.offset + from}, have);
            if (!p) return;
            glBindBuffer(GL_UNIFORM_BUFFER, ubo[at]);
            std::vector<u8> zeros(size_t(need), 0);
            memcpy(zeros.data(), p, have);
            glBufferData(GL_UNIFORM_BUFFER, need, zeros.data(), GL_STREAM_DRAW);
            glBindBufferBase(GL_UNIFORM_BUFFER, at, ubo[at]);
        }
    }

    GLuint unit = 0;
    for (u32 stage : {u32(dxbc::Stage::Vertex), u32(dxbc::Stage::Pixel)}) {  // the order of the units in program()
        for (const Combined& t : g_shaders[g_state.shader[stage]].textures) {
            GLuint texture = 0;
            if (t.texture < 16) {
                auto v = g_views.find(g_state.textures[stage][t.texture]);
                if (v != g_views.end()) {
                    auto i = g_images.find(v->second.image);
                    if (i != g_images.end()) texture = i->second.tex;
                }
            }
            glActiveTexture(GL_TEXTURE0 + unit);
            glBindTexture(GL_TEXTURE_2D, texture);
            auto s = g_samplers.find(t.sampler < 16 ? g_state.samplers[stage][t.sampler] : 0);
            glBindSampler(unit++, s == g_samplers.end() ? 0 : s->second);
        }
    }
    glActiveTexture(GL_TEXTURE0);
    blend();
    depth_and_raster();

    if (!indexed) {
        glDrawArraysInstancedBaseInstance(mode, GLint(c.start), GLsizei(c.count), GLsizei(c.instances), c.first_instance);
        return;
    }
    const bool wide = g_state.index_format == 42;  // R32_UINT, else R16_UINT
    if (!load(GL_ELEMENT_ARRAY_BUFFER, ibo, g_state.index)) return;
    const uintptr_t offset = g_state.index_offset + uintptr_t(c.start) * (wide ? 4 : 2);
    glDrawElementsInstancedBaseVertexBaseInstance(mode, GLsizei(c.count), wide ? GL_UNSIGNED_INT : GL_UNSIGNED_SHORT,
                                                  reinterpret_cast<void*>(offset), GLsizei(c.instances), c.base, c.first_instance);
}
