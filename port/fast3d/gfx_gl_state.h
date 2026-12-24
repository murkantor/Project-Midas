/* gfx_gl_state.h - gfx_opengl.cpp's GL call counters and state shadow.
 *
 * Included once, by gfx_opengl.cpp, right after glad. NOTE what it does to the
 * rest of that file: every gl* name listed below is re-#defined, so a later
 * plain glEnable / glBindTexture / glUseProgram ... there means "count the
 * call" and, for the shadowed states, "skip it if the shadow says the driver
 * already has that value". A GL call added to gfx_opengl.cpp must be on
 * GE_GLCNT_LIST, or it bypasses both. */

/* GE_GLCOUNT=N (diagnostic): count every GL entry point this file calls and
 * print the per-frame average over each N frames with the busiest calls, so
 * GL-side work can be compared without apitrace. Each name below goes through
 * a comma expression that bumps its counter and yields the glad pointer. */
#define GE_GLCNT_LIST(X) \
    X(glActiveTexture) \
    X(glAttachShader) \
    X(glBindAttribLocation) \
    X(glBindBuffer) \
    X(glBindFramebuffer) \
    X(glBindRenderbuffer) \
    X(glBindTexture) \
    X(glBindVertexArray) \
    X(glBlendFunc) \
    X(glBlitFramebuffer) \
    X(glBufferData) \
    X(glBufferSubData) \
    X(glMapBufferRange) \
    X(glUnmapBuffer) \
    X(glCheckFramebufferStatus) \
    X(glClear) \
    X(glClearColor) \
    X(glClearStencil) \
    X(glColorMask) \
    X(glCompileShader) \
    X(glCreateProgram) \
    X(glCreateShader) \
    X(glCullFace) \
    X(glDebugMessageCallback) \
    X(glDebugMessageControl) \
    X(glDeleteBuffers) \
    X(glDeleteProgram) \
    X(glDeleteShader) \
    X(glDeleteTextures) \
    X(glDeleteVertexArrays) \
    X(glDepthFunc) \
    X(glDepthMask) \
    X(glDepthRange) \
    X(glDepthRangef) \
    X(glDetachShader) \
    X(glDisable) \
    X(glDisableVertexAttribArray) \
    X(glDrawArrays) \
    X(glDrawElements) \
    X(glEnable) \
    X(glEnableVertexAttribArray) \
    X(glFlush) \
    X(glFramebufferRenderbuffer) \
    X(glFramebufferTexture2D) \
    X(glFrontFace) \
    X(glGenBuffers) \
    X(glGenFramebuffers) \
    X(glGenRenderbuffers) \
    X(glGenTextures) \
    X(glGenVertexArrays) \
    X(glGenerateMipmap) \
    X(glGetAttribLocation) \
    X(glGetError) \
    X(glGetFloatv) \
    X(glGetIntegerv) \
    X(glGetProgramInfoLog) \
    X(glGetProgramiv) \
    X(glGetShaderInfoLog) \
    X(glGetShaderiv) \
    X(glGetString) \
    X(glGetUniformLocation) \
    X(glIsEnabled) \
    X(glLinkProgram) \
    X(glPolygonOffset) \
    X(glReadBuffer) \
    X(glRenderbufferStorage) \
    X(glRenderbufferStorageMultisample) \
    X(glScissor) \
    X(glShaderSource) \
    X(glStencilFunc) \
    X(glStencilMask) \
    X(glStencilOp) \
    X(glTexImage2D) \
    X(glTexImage2DMultisample) \
    X(glTexParameterf) \
    X(glTexParameteri) \
    X(glUniform1f) \
    X(glUniform1i) \
    X(glUniform1iv) \
    X(glUniform2f) \
    X(glUniform2i) \
    X(glUniform4fv) \
    X(glUseProgram) \
    X(glVertexAttribPointer) \
    X(glViewport) \

enum {
#define GE_GLCNT_ENUM(n) GLCNT_##n,
    GE_GLCNT_LIST(GE_GLCNT_ENUM)
#undef GE_GLCNT_ENUM
    GLCNT__COUNT
};
static unsigned gl_cnt[GLCNT__COUNT];
static unsigned gl_cnt_skipped; /* calls the state shadow (below) dropped */
#undef glActiveTexture
#define glActiveTexture (gl_cnt[GLCNT_glActiveTexture]++, glad_glActiveTexture)
#undef glAttachShader
#define glAttachShader (gl_cnt[GLCNT_glAttachShader]++, glad_glAttachShader)
#undef glBindAttribLocation
#define glBindAttribLocation (gl_cnt[GLCNT_glBindAttribLocation]++, glad_glBindAttribLocation)
#undef glBindBuffer
#define glBindBuffer (gl_cnt[GLCNT_glBindBuffer]++, glad_glBindBuffer)
#undef glBindFramebuffer
#define glBindFramebuffer (gl_cnt[GLCNT_glBindFramebuffer]++, glad_glBindFramebuffer)
#undef glBindRenderbuffer
#define glBindRenderbuffer (gl_cnt[GLCNT_glBindRenderbuffer]++, glad_glBindRenderbuffer)
#undef glBindTexture
#define glBindTexture (gl_cnt[GLCNT_glBindTexture]++, glad_glBindTexture)
#undef glBindVertexArray
#define glBindVertexArray (gl_cnt[GLCNT_glBindVertexArray]++, glad_glBindVertexArray)
#undef glBlendFunc
#define glBlendFunc (gl_cnt[GLCNT_glBlendFunc]++, glad_glBlendFunc)
#undef glBlitFramebuffer
#define glBlitFramebuffer (gl_cnt[GLCNT_glBlitFramebuffer]++, glad_glBlitFramebuffer)
#undef glBufferData
#define glBufferData (gl_cnt[GLCNT_glBufferData]++, glad_glBufferData)
#undef glBufferSubData
#define glBufferSubData (gl_cnt[GLCNT_glBufferSubData]++, glad_glBufferSubData)
#undef glMapBufferRange
#define glMapBufferRange (gl_cnt[GLCNT_glMapBufferRange]++, glad_glMapBufferRange)
#undef glUnmapBuffer
#define glUnmapBuffer (gl_cnt[GLCNT_glUnmapBuffer]++, glad_glUnmapBuffer)
#undef glCheckFramebufferStatus
#define glCheckFramebufferStatus (gl_cnt[GLCNT_glCheckFramebufferStatus]++, glad_glCheckFramebufferStatus)
#undef glClear
#define glClear (gl_cnt[GLCNT_glClear]++, glad_glClear)
#undef glClearColor
#define glClearColor (gl_cnt[GLCNT_glClearColor]++, glad_glClearColor)
#undef glClearStencil
#define glClearStencil (gl_cnt[GLCNT_glClearStencil]++, glad_glClearStencil)
#undef glColorMask
#define glColorMask (gl_cnt[GLCNT_glColorMask]++, glad_glColorMask)
#undef glCompileShader
#define glCompileShader (gl_cnt[GLCNT_glCompileShader]++, glad_glCompileShader)
#undef glCreateProgram
#define glCreateProgram (gl_cnt[GLCNT_glCreateProgram]++, glad_glCreateProgram)
#undef glCreateShader
#define glCreateShader (gl_cnt[GLCNT_glCreateShader]++, glad_glCreateShader)
#undef glCullFace
#define glCullFace (gl_cnt[GLCNT_glCullFace]++, glad_glCullFace)
#undef glDebugMessageCallback
#define glDebugMessageCallback (gl_cnt[GLCNT_glDebugMessageCallback]++, glad_glDebugMessageCallback)
#undef glDebugMessageControl
#define glDebugMessageControl (gl_cnt[GLCNT_glDebugMessageControl]++, glad_glDebugMessageControl)
#undef glDeleteBuffers
#define glDeleteBuffers (gl_cnt[GLCNT_glDeleteBuffers]++, glad_glDeleteBuffers)
#undef glDeleteProgram
#define glDeleteProgram (gl_cnt[GLCNT_glDeleteProgram]++, glad_glDeleteProgram)
#undef glDeleteShader
#define glDeleteShader (gl_cnt[GLCNT_glDeleteShader]++, glad_glDeleteShader)
#undef glDeleteTextures
#define glDeleteTextures (gl_cnt[GLCNT_glDeleteTextures]++, glad_glDeleteTextures)
#undef glDeleteVertexArrays
#define glDeleteVertexArrays (gl_cnt[GLCNT_glDeleteVertexArrays]++, glad_glDeleteVertexArrays)
#undef glDepthFunc
#define glDepthFunc (gl_cnt[GLCNT_glDepthFunc]++, glad_glDepthFunc)
#undef glDepthMask
#define glDepthMask (gl_cnt[GLCNT_glDepthMask]++, glad_glDepthMask)
#undef glDepthRange
#define glDepthRange (gl_cnt[GLCNT_glDepthRange]++, glad_glDepthRange)
#undef glDepthRangef
#define glDepthRangef (gl_cnt[GLCNT_glDepthRangef]++, glad_glDepthRangef)
#undef glDetachShader
#define glDetachShader (gl_cnt[GLCNT_glDetachShader]++, glad_glDetachShader)
#undef glDisable
#define glDisable (gl_cnt[GLCNT_glDisable]++, glad_glDisable)
#undef glDisableVertexAttribArray
#define glDisableVertexAttribArray (gl_cnt[GLCNT_glDisableVertexAttribArray]++, glad_glDisableVertexAttribArray)
#undef glDrawArrays
#define glDrawArrays (gl_cnt[GLCNT_glDrawArrays]++, glad_glDrawArrays)
#undef glDrawElements
#define glDrawElements (gl_cnt[GLCNT_glDrawElements]++, glad_glDrawElements)
#undef glEnable
#define glEnable (gl_cnt[GLCNT_glEnable]++, glad_glEnable)
#undef glEnableVertexAttribArray
#define glEnableVertexAttribArray (gl_cnt[GLCNT_glEnableVertexAttribArray]++, glad_glEnableVertexAttribArray)
#undef glFlush
#define glFlush (gl_cnt[GLCNT_glFlush]++, glad_glFlush)
#undef glFramebufferRenderbuffer
#define glFramebufferRenderbuffer (gl_cnt[GLCNT_glFramebufferRenderbuffer]++, glad_glFramebufferRenderbuffer)
#undef glFramebufferTexture2D
#define glFramebufferTexture2D (gl_cnt[GLCNT_glFramebufferTexture2D]++, glad_glFramebufferTexture2D)
#undef glFrontFace
#define glFrontFace (gl_cnt[GLCNT_glFrontFace]++, glad_glFrontFace)
#undef glGenBuffers
#define glGenBuffers (gl_cnt[GLCNT_glGenBuffers]++, glad_glGenBuffers)
#undef glGenFramebuffers
#define glGenFramebuffers (gl_cnt[GLCNT_glGenFramebuffers]++, glad_glGenFramebuffers)
#undef glGenRenderbuffers
#define glGenRenderbuffers (gl_cnt[GLCNT_glGenRenderbuffers]++, glad_glGenRenderbuffers)
#undef glGenTextures
#define glGenTextures (gl_cnt[GLCNT_glGenTextures]++, glad_glGenTextures)
#undef glGenVertexArrays
#define glGenVertexArrays (gl_cnt[GLCNT_glGenVertexArrays]++, glad_glGenVertexArrays)
#undef glGenerateMipmap
#define glGenerateMipmap (gl_cnt[GLCNT_glGenerateMipmap]++, glad_glGenerateMipmap)
#undef glGetAttribLocation
#define glGetAttribLocation (gl_cnt[GLCNT_glGetAttribLocation]++, glad_glGetAttribLocation)
#undef glGetError
#define glGetError (gl_cnt[GLCNT_glGetError]++, glad_glGetError)
#undef glGetFloatv
#define glGetFloatv (gl_cnt[GLCNT_glGetFloatv]++, glad_glGetFloatv)
#undef glGetIntegerv
#define glGetIntegerv (gl_cnt[GLCNT_glGetIntegerv]++, glad_glGetIntegerv)
#undef glGetProgramInfoLog
#define glGetProgramInfoLog (gl_cnt[GLCNT_glGetProgramInfoLog]++, glad_glGetProgramInfoLog)
#undef glGetProgramiv
#define glGetProgramiv (gl_cnt[GLCNT_glGetProgramiv]++, glad_glGetProgramiv)
#undef glGetShaderInfoLog
#define glGetShaderInfoLog (gl_cnt[GLCNT_glGetShaderInfoLog]++, glad_glGetShaderInfoLog)
#undef glGetShaderiv
#define glGetShaderiv (gl_cnt[GLCNT_glGetShaderiv]++, glad_glGetShaderiv)
#undef glGetString
#define glGetString (gl_cnt[GLCNT_glGetString]++, glad_glGetString)
#undef glGetUniformLocation
#define glGetUniformLocation (gl_cnt[GLCNT_glGetUniformLocation]++, glad_glGetUniformLocation)
#undef glIsEnabled
#define glIsEnabled (gl_cnt[GLCNT_glIsEnabled]++, glad_glIsEnabled)
#undef glLinkProgram
#define glLinkProgram (gl_cnt[GLCNT_glLinkProgram]++, glad_glLinkProgram)
#undef glPolygonOffset
#define glPolygonOffset (gl_cnt[GLCNT_glPolygonOffset]++, glad_glPolygonOffset)
#undef glReadBuffer
#define glReadBuffer (gl_cnt[GLCNT_glReadBuffer]++, glad_glReadBuffer)
#undef glRenderbufferStorage
#define glRenderbufferStorage (gl_cnt[GLCNT_glRenderbufferStorage]++, glad_glRenderbufferStorage)
#undef glRenderbufferStorageMultisample
#define glRenderbufferStorageMultisample (gl_cnt[GLCNT_glRenderbufferStorageMultisample]++, glad_glRenderbufferStorageMultisample)
#undef glScissor
#define glScissor (gl_cnt[GLCNT_glScissor]++, glad_glScissor)
#undef glShaderSource
#define glShaderSource (gl_cnt[GLCNT_glShaderSource]++, glad_glShaderSource)
#undef glStencilFunc
#define glStencilFunc (gl_cnt[GLCNT_glStencilFunc]++, glad_glStencilFunc)
#undef glStencilMask
#define glStencilMask (gl_cnt[GLCNT_glStencilMask]++, glad_glStencilMask)
#undef glStencilOp
#define glStencilOp (gl_cnt[GLCNT_glStencilOp]++, glad_glStencilOp)
#undef glTexImage2D
#define glTexImage2D (gl_cnt[GLCNT_glTexImage2D]++, glad_glTexImage2D)
#undef glTexImage2DMultisample
#define glTexImage2DMultisample (gl_cnt[GLCNT_glTexImage2DMultisample]++, glad_glTexImage2DMultisample)
#undef glTexParameterf
#define glTexParameterf (gl_cnt[GLCNT_glTexParameterf]++, glad_glTexParameterf)
#undef glTexParameteri
#define glTexParameteri (gl_cnt[GLCNT_glTexParameteri]++, glad_glTexParameteri)
#undef glUniform1f
#define glUniform1f (gl_cnt[GLCNT_glUniform1f]++, glad_glUniform1f)
#undef glUniform1i
#define glUniform1i (gl_cnt[GLCNT_glUniform1i]++, glad_glUniform1i)
#undef glUniform1iv
#define glUniform1iv (gl_cnt[GLCNT_glUniform1iv]++, glad_glUniform1iv)
#undef glUniform2f
#define glUniform2f (gl_cnt[GLCNT_glUniform2f]++, glad_glUniform2f)
#undef glUniform2i
#define glUniform2i (gl_cnt[GLCNT_glUniform2i]++, glad_glUniform2i)
#undef glUniform4fv
#define glUniform4fv (gl_cnt[GLCNT_glUniform4fv]++, glad_glUniform4fv)
#undef glUseProgram
#define glUseProgram (gl_cnt[GLCNT_glUseProgram]++, glad_glUseProgram)
#undef glVertexAttribPointer
#define glVertexAttribPointer (gl_cnt[GLCNT_glVertexAttribPointer]++, glad_glVertexAttribPointer)
#undef glViewport
#define glViewport (gl_cnt[GLCNT_glViewport]++, glad_glViewport)

static const char* const gl_cnt_names[GLCNT__COUNT] = {
#define GE_GLCNT_NAME(n) #n,
    GE_GLCNT_LIST(GE_GLCNT_NAME)
#undef GE_GLCNT_NAME
};

/* once per frame (gfx_opengl_start_frame): every N frames, the averages */
static void gl_cnt_frame(void) {
    static int every = -1;
    static unsigned frames = 0;
    if (every < 0) {
        const char* e = getenv("GE_GLCOUNT");
        every = (e != NULL) ? atoi(e) : 0;
        if (every < 0) every = 0;
    }
    if (every == 0) {
        return;
    }
    if (++frames < (unsigned)every) {
        return;
    }
    unsigned long long total = 0;
    int order[GLCNT__COUNT];
    for (int i = 0; i < GLCNT__COUNT; i++) {
        total += gl_cnt[i];
        order[i] = i;
    }
    for (int i = 1; i < GLCNT__COUNT; i++) { /* insertion sort, busiest first */
        const int k = order[i];
        int j = i - 1;
        while (j >= 0 && gl_cnt[order[j]] < gl_cnt[k]) { order[j + 1] = order[j]; j--; }
        order[j + 1] = k;
    }
    char line[2048];
    int n = snprintf(line, sizeof(line), "ge: glcount: %.1f calls/frame, draws %.1f, cache-skipped %.1f |",
                     (double)total / frames,
                     (double)(gl_cnt[GLCNT_glDrawArrays] + gl_cnt[GLCNT_glDrawElements]) / frames,
                     (double)gl_cnt_skipped / frames);
    for (int i = 0; i < 32 && n > 0 && (size_t)n < sizeof(line) && gl_cnt[order[i]] != 0; i++) {
        n += snprintf(line + n, sizeof(line) - (size_t)n, " %s %.1f", gl_cnt_names[order[i]] + 2,
                      (double)gl_cnt[order[i]] / frames);
    }
    fprintf(stdout, "%s\n", line);
    fflush(stdout);
    memset(gl_cnt, 0, sizeof(gl_cnt));
    gl_cnt_skipped = 0;
    frames = 0;
}

/* ---- GL state shadow -------------------------------------------------------
 * gfx_pc filters most redundant API calls, but one API call fans out into
 * several GL calls (set_depth_mode: enable, mask, func, offset; a program
 * switch: disable every array, then enable + point every array again; a
 * sampler change: re-select the unit + 4 parameters), most of which re-set
 * what GL already holds. Every call in this file goes through the macros
 * below, so a shadow of the state they touch stays exact and a call that
 * would set what is already set is dropped. Only state that nothing outside
 * this file changes is shadowed (this file owns the one GL context; SDL only
 * swaps and GE_SHOT only reads pixels). GE_GLCACHE=0 passes everything
 * through (A/B diagnostic). */
#define GLS_UNITS 8
#define GLS_ATTRIBS 32
enum { GLS_CAP_DEPTH, GLS_CAP_BLEND, GLS_CAP_SCISSOR, GLS_CAP_CULL, GLS_CAP_POFS, GLS_CAP_STENCIL, GLS_CAP_COUNT };
struct GlsAttrib {
    int8_t enabled;  /* -1 unknown */
    bool ptr_valid;
    GLint size;
    GLsizei stride;
    const void* offset;
    GLuint buffer;
};
struct GlsTexParams { /* per texture object; 0 = unknown */
    GLint min, mag, ws, wt;
    float aniso; /* < 0 unknown */
};
static struct {
    int on; /* GE_GLCACHE, read by gfx_opengl_init before any GL call */
    int8_t caps[GLS_CAP_COUNT];
    int8_t depth_mask;
    GLenum depth_func;
    bool pofs_valid;
    GLfloat pofs[2];
    bool blend_valid;
    GLenum blend[2];
    GLenum active; /* what GL has; 0 = unknown */
    GLenum want_active; /* what the code last asked for; issued lazily (gls_flush_active) */
    bool tex_valid[GLS_UNITS];
    GLuint tex[GLS_UNITS];
    bool prog_valid;
    GLuint prog;
    bool vp_valid, sc_valid;
    GLint vp[4], sc[4];
    bool abuf_valid;
    GLuint abuf;
    bool vao_valid;
    GLuint vao;
    GLuint stream_vao; /* the VAO whose arrays are shadowed (the interpreter's) */
    GlsAttrib attr[GLS_ATTRIBS];
} gls; /* on: set by gfx_opengl_init before any GL call */
static std::vector<GlsTexParams> gls_texp;

static inline bool gls_on(void) {
    return gls.on != 0;
}

/* forget everything (context (re)creation) */
static void gls_invalidate(void) {
    const int on = gls.on;
    const GLuint sv = gls.stream_vao;
    memset(&gls, 0, sizeof(gls));
    gls.on = on;
    gls.stream_vao = sv;
    for (int i = 0; i < GLS_CAP_COUNT; i++) gls.caps[i] = -1; /* active / want_active 0 = unknown */
    gls.depth_mask = -1;
    for (int i = 0; i < GLS_ATTRIBS; i++) gls.attr[i].enabled = -1;
    gls_texp.clear();
}

static inline int gls_cap(GLenum cap) {
    switch (cap) {
        case GL_DEPTH_TEST: return GLS_CAP_DEPTH;
        case GL_BLEND: return GLS_CAP_BLEND;
        case GL_SCISSOR_TEST: return GLS_CAP_SCISSOR;
        case GL_CULL_FACE: return GLS_CAP_CULL;
        case GL_POLYGON_OFFSET_FILL: return GLS_CAP_POFS;
        case GL_STENCIL_TEST: return GLS_CAP_STENCIL;
    }
    return -1;
}
static inline bool gls_skip(void) {
    gl_cnt_skipped++;
    return true;
}
#define GLS_CALL(n) (gl_cnt[GLCNT_##n]++, glad_##n)

static inline void gls_enable(GLenum cap, bool on) {
    const int c = gls_on() ? gls_cap(cap) : -1;
    if (c >= 0 && gls.caps[c] == (int8_t)on && gls_skip()) return;
    if (on) GLS_CALL(glEnable)(cap);
    else GLS_CALL(glDisable)(cap);
    if (c >= 0) gls.caps[c] = (int8_t)on;
}
static inline void gls_depth_mask(GLboolean m) {
    const int8_t v = m ? 1 : 0;
    if (gls_on() && gls.depth_mask == v && gls_skip()) return;
    GLS_CALL(glDepthMask)(m);
    gls.depth_mask = v;
}
static inline void gls_depth_func(GLenum f) {
    if (gls_on() && gls.depth_func == f && gls_skip()) return;
    GLS_CALL(glDepthFunc)(f);
    gls.depth_func = f;
}
static inline void gls_polygon_offset(GLfloat f, GLfloat u) {
    /* compared as bits: a -0.0f / NaN argument is passed on, not folded */
    if (gls_on() && gls.pofs_valid && memcmp(&gls.pofs[0], &f, sizeof(f)) == 0
        && memcmp(&gls.pofs[1], &u, sizeof(u)) == 0 && gls_skip()) return;
    GLS_CALL(glPolygonOffset)(f, u);
    gls.pofs_valid = true;
    gls.pofs[0] = f;
    gls.pofs[1] = u;
}
static inline void gls_blend_func(GLenum s, GLenum d) {
    if (gls_on() && gls.blend_valid && gls.blend[0] == s && gls.blend[1] == d && gls_skip()) return;
    GLS_CALL(glBlendFunc)(s, d);
    gls.blend_valid = true;
    gls.blend[0] = s;
    gls.blend[1] = d;
}
/* glActiveTexture only steers the texture calls that follow it, so it is
 * deferred until one of them is really issued: a select + sampler update whose
 * bind and parameters are all already in place then costs no GL call at all. */
static inline void gls_active_texture(GLenum unit) {
    if (!gls_on()) {
        GLS_CALL(glActiveTexture)(unit);
        gls.active = gls.want_active = unit;
        return;
    }
    if (gls.want_active == unit) gl_cnt_skipped++;
    gls.want_active = unit;
}
static inline void gls_flush_active(void) {
    if (gls.want_active != 0 && gls.active != gls.want_active) {
        GLS_CALL(glActiveTexture)(gls.want_active);
        gls.active = gls.want_active;
    }
}
static inline int gls_unit(void) { /* the shadowed (wanted) active unit, or -1 */
    const int u = (int)gls.want_active - (int)GL_TEXTURE0;
    return (gls.want_active != 0 && u >= 0 && u < GLS_UNITS) ? u : -1;
}
static inline void gls_bind_texture(GLenum target, GLuint id) {
    if (target != GL_TEXTURE_2D || !gls_on()) {
        gls_flush_active();
        GLS_CALL(glBindTexture)(target, id);
        return;
    }
    const int u = gls_unit();
    if (u >= 0 && gls.tex_valid[u] && gls.tex[u] == id && gls_skip()) return;
    gls_flush_active();
    GLS_CALL(glBindTexture)(target, id);
    if (u >= 0) {
        gls.tex_valid[u] = true;
        gls.tex[u] = id;
    } else {
        for (int i = 0; i < GLS_UNITS; i++) gls.tex_valid[i] = false;
    }
}
/* the per-object parameter shadow of the texture bound to the active unit, or NULL */
static inline GlsTexParams* gls_bound_params(GLenum target) {
    if (target != GL_TEXTURE_2D || !gls_on()) return NULL;
    const int u = gls_unit();
    if (u < 0 || !gls.tex_valid[u] || gls.tex[u] == 0) return NULL;
    const GLuint id = gls.tex[u];
    if (id >= gls_texp.size()) {
        GlsTexParams unknown = { 0, 0, 0, 0, -1.0f };
        gls_texp.resize((size_t)id + 64, unknown);
    }
    return &gls_texp[id];
}
static inline void gls_tex_parameteri(GLenum target, GLenum pname, GLint v) {
    GlsTexParams* p = gls_bound_params(target);
    GLint* slot = NULL;
    if (p != NULL) {
        switch (pname) {
            case GL_TEXTURE_MIN_FILTER: slot = &p->min; break;
            case GL_TEXTURE_MAG_FILTER: slot = &p->mag; break;
            case GL_TEXTURE_WRAP_S: slot = &p->ws; break;
            case GL_TEXTURE_WRAP_T: slot = &p->wt; break;
        }
    }
    if (slot != NULL && *slot == v && v != 0 && gls_skip()) return;
    gls_flush_active();
    GLS_CALL(glTexParameteri)(target, pname, v);
    if (slot != NULL) *slot = v;
}
#ifndef GL_TEXTURE_MAX_ANISOTROPY_EXT
#define GL_TEXTURE_MAX_ANISOTROPY_EXT 0x84FE
#endif
static inline void gls_tex_parameterf(GLenum target, GLenum pname, GLfloat v) {
    GlsTexParams* p = (pname == GL_TEXTURE_MAX_ANISOTROPY_EXT) ? gls_bound_params(target) : NULL;
    if (p != NULL && p->aniso == v && gls_skip()) return;
    gls_flush_active();
    GLS_CALL(glTexParameterf)(target, pname, v);
    if (p != NULL) p->aniso = v;
}
static void gls_forget_texture(GLuint id) {
    if (id < gls_texp.size()) {
        GlsTexParams unknown = { 0, 0, 0, 0, -1.0f };
        gls_texp[id] = unknown;
    }
}
static void gls_delete_textures(GLsizei n, const GLuint* ids) {
    GLS_CALL(glDeleteTextures)(n, ids);
    for (GLsizei i = 0; i < n; i++) {
        gls_forget_texture(ids[i]);
        for (int u = 0; u < GLS_UNITS; u++) {
            if (gls.tex_valid[u] && gls.tex[u] == ids[i]) gls.tex[u] = 0; /* GL unbinds a deleted texture */
        }
    }
}
static void gls_gen_textures(GLsizei n, GLuint* ids) {
    GLS_CALL(glGenTextures)(n, ids);
    for (GLsizei i = 0; i < n; i++) gls_forget_texture(ids[i]); /* a recycled name starts at the defaults */
}
static inline void gls_use_program(GLuint prog) {
    if (gls_on() && gls.prog_valid && gls.prog == prog && gls_skip()) return;
    GLS_CALL(glUseProgram)(prog);
    gls.prog_valid = true;
    gls.prog = prog;
}
static void gls_delete_program(GLuint prog) {
    GLS_CALL(glDeleteProgram)(prog);
    if (gls.prog == prog) gls.prog_valid = false;
}
static inline void gls_viewport(GLint x, GLint y, GLsizei w, GLsizei h) {
    if (gls_on() && gls.vp_valid && gls.vp[0] == x && gls.vp[1] == y && gls.vp[2] == w && gls.vp[3] == h && gls_skip()) return;
    GLS_CALL(glViewport)(x, y, w, h);
    gls.vp_valid = true;
    gls.vp[0] = x; gls.vp[1] = y; gls.vp[2] = w; gls.vp[3] = h;
}
static inline void gls_scissor(GLint x, GLint y, GLsizei w, GLsizei h) {
    if (gls_on() && gls.sc_valid && gls.sc[0] == x && gls.sc[1] == y && gls.sc[2] == w && gls.sc[3] == h && gls_skip()) return;
    GLS_CALL(glScissor)(x, y, w, h);
    gls.sc_valid = true;
    gls.sc[0] = x; gls.sc[1] = y; gls.sc[2] = w; gls.sc[3] = h;
}
static inline void gls_bind_buffer(GLenum target, GLuint buf) {
    if (target != GL_ARRAY_BUFFER) { /* ELEMENT_ARRAY is VAO state: not shadowed */
        GLS_CALL(glBindBuffer)(target, buf);
        return;
    }
    if (gls_on() && gls.abuf_valid && gls.abuf == buf && gls_skip()) return;
    GLS_CALL(glBindBuffer)(target, buf);
    gls.abuf_valid = true;
    gls.abuf = buf;
}
static void gls_delete_buffers(GLsizei n, const GLuint* ids) {
    GLS_CALL(glDeleteBuffers)(n, ids);
    for (GLsizei i = 0; i < n; i++) {
        if (gls.abuf == ids[i]) gls.abuf_valid = false;
        for (int a = 0; a < GLS_ATTRIBS; a++) {
            if (gls.attr[a].buffer == ids[i]) gls.attr[a].ptr_valid = false;
        }
    }
}
static inline void gls_bind_vertex_array(GLuint vao) {
    if (gls_on() && gls.vao_valid && gls.vao == vao && gls_skip()) return;
    GLS_CALL(glBindVertexArray)(vao);
    gls.vao_valid = true;
    gls.vao = vao;
}
static void gls_delete_vertex_arrays(GLsizei n, const GLuint* ids) {
    GLS_CALL(glDeleteVertexArrays)(n, ids);
    for (GLsizei i = 0; i < n; i++) {
        if (gls.vao == ids[i]) gls.vao_valid = false; /* GL falls back to VAO 0 */
    }
}
/* the arrays are shadowed only while the interpreter's VAO is bound */
static inline GlsAttrib* gls_attr(GLuint loc) {
    if (!gls_on() || !gls.vao_valid || gls.vao != gls.stream_vao || loc >= GLS_ATTRIBS) return NULL;
    return &gls.attr[loc];
}
static inline void gls_enable_attrib(GLuint loc, bool on) {
    GlsAttrib* a = gls_attr(loc);
    if (a != NULL && a->enabled == (int8_t)on && gls_skip()) return;
    if (on) GLS_CALL(glEnableVertexAttribArray)(loc);
    else GLS_CALL(glDisableVertexAttribArray)(loc);
    if (a != NULL) {
        a->enabled = (int8_t)on;
    } else if (loc < GLS_ATTRIBS && gls.vao_valid == false) {
        gls.attr[loc].enabled = -1; /* which VAO took it is unknown */
    }
}
static inline void gls_attrib_pointer(GLuint loc, GLint size, GLenum type, GLboolean norm, GLsizei stride, const void* ofs) {
    GlsAttrib* a = (type == GL_FLOAT && !norm && gls.abuf_valid) ? gls_attr(loc) : NULL;
    if (a != NULL && a->ptr_valid && a->size == size && a->stride == stride && a->offset == ofs
        && a->buffer == gls.abuf && gls_skip()) return;
    GLS_CALL(glVertexAttribPointer)(loc, size, type, norm, stride, ofs);
    if (a != NULL) {
        a->ptr_valid = true;
        a->size = size;
        a->stride = stride;
        a->offset = ofs;
        a->buffer = gls.abuf;
    } else if (loc < GLS_ATTRIBS && (!gls.vao_valid || gls.vao == gls.stream_vao)) {
        gls.attr[loc].ptr_valid = false;
    }
}
#undef glEnable
#define glEnable(c) gls_enable((c), true)
#undef glDisable
#define glDisable(c) gls_enable((c), false)
#undef glDepthMask
#define glDepthMask(m) gls_depth_mask(m)
#undef glDepthFunc
#define glDepthFunc(f) gls_depth_func(f)
#undef glPolygonOffset
#define glPolygonOffset(f, u) gls_polygon_offset((GLfloat)(f), (GLfloat)(u))
#undef glBlendFunc
#define glBlendFunc(s, d) gls_blend_func((s), (d))
#undef glActiveTexture
#define glActiveTexture(u) gls_active_texture(u)
#undef glBindTexture
#define glBindTexture(t, id) gls_bind_texture((t), (id))
#undef glTexParameteri
#define glTexParameteri(t, p, v) gls_tex_parameteri((t), (p), (GLint)(v))
#undef glTexParameterf
#define glTexParameterf(t, p, v) gls_tex_parameterf((t), (p), (GLfloat)(v))
#undef glDeleteTextures
#define glDeleteTextures(n, ids) gls_delete_textures((n), (ids))
#undef glGenTextures
#define glGenTextures(n, ids) gls_gen_textures((n), (ids))
#undef glUseProgram
#define glUseProgram(p) gls_use_program(p)
#undef glDeleteProgram
#define glDeleteProgram(p) gls_delete_program(p)
#undef glViewport
#define glViewport(x, y, w, h) gls_viewport((x), (y), (w), (h))
#undef glScissor
#define glScissor(x, y, w, h) gls_scissor((x), (y), (w), (h))
#undef glBindBuffer
#define glBindBuffer(t, b) gls_bind_buffer((t), (b))
#undef glDeleteBuffers
#define glDeleteBuffers(n, ids) gls_delete_buffers((n), (ids))
#undef glBindVertexArray
#define glBindVertexArray(v) gls_bind_vertex_array(v)
#undef glDeleteVertexArrays
#define glDeleteVertexArrays(n, ids) gls_delete_vertex_arrays((n), (ids))
#undef glEnableVertexAttribArray
#define glEnableVertexAttribArray(l) gls_enable_attrib((GLuint)(l), true)
#undef glDisableVertexAttribArray
#define glDisableVertexAttribArray(l) gls_enable_attrib((GLuint)(l), false)
#undef glVertexAttribPointer
#define glVertexAttribPointer(l, s, t, n, st, o) gls_attrib_pointer((GLuint)(l), (s), (t), (n), (GLsizei)(st), (o))
/* the rest of the calls that act on the active unit's textures (or read it)
 * see the deferred glActiveTexture first */
#undef glTexImage2D
#define glTexImage2D (gls_flush_active(), gl_cnt[GLCNT_glTexImage2D]++, glad_glTexImage2D)
#undef glTexImage2DMultisample
#define glTexImage2DMultisample (gls_flush_active(), gl_cnt[GLCNT_glTexImage2DMultisample]++, glad_glTexImage2DMultisample)
#undef glGenerateMipmap
#define glGenerateMipmap (gls_flush_active(), gl_cnt[GLCNT_glGenerateMipmap]++, glad_glGenerateMipmap)
#undef glGetIntegerv
#define glGetIntegerv (gls_flush_active(), gl_cnt[GLCNT_glGetIntegerv]++, glad_glGetIntegerv)
#undef glFramebufferTexture2D
#define glFramebufferTexture2D (gls_flush_active(), gl_cnt[GLCNT_glFramebufferTexture2D]++, glad_glFramebufferTexture2D)
