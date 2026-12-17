// OpenGL ES 2.0 (+ a few ES3 / extension entry points) on top of desktop
// OpenGL (compatibility profile), plus the host services used by the guest
// UIKit/EAGL implementation (window, events, presentation).
#include "hle.h"
#include "controls.h"
#include "shaderpack.h"
#include "vopts.h"
#include "window.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <GL/gl.h>
#include <intrin.h>
#include <psapi.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <deque>
#include <mutex>
#include <string>
#include <unordered_map>

typedef char GLchar;
typedef ptrdiff_t GLsizeiptr;
typedef ptrdiff_t GLintptr;

namespace {
struct GlLoad {
    const char* name;
    void** ptr;
};
std::vector<GlLoad>& gl_loads() {
    static std::vector<GlLoad> v;
    return v;
}
struct GlReg {
    GlReg(const char* n, void** p) { gl_loads().push_back({n, p}); }
};
bool g_gl_loaded = false;
void load_gl() {
    if (g_gl_loaded) return;
    g_gl_loaded = true;
    int missing = 0;
    for (auto& l : gl_loads()) {
        *l.ptr = window::gl_proc(l.name);
        if (!*l.ptr) { LOGW("GL function %s not available", l.name); missing++; }
    }
    LOGI("GL: loaded %zu entry points (%d missing)", gl_loads().size(), missing);
}
bool g_gl_trace = false;
struct GlTraceEnt { const char* name; u64 a[4]; };
GlTraceEnt g_ring[64];
std::atomic<u32> g_ring_pos{0};
inline void gl_trace(const char* n) {
    if (!g_cpu) return;
    u32 i = g_ring_pos++ & 63;
    g_ring[i].name = n;
    for (int k = 0; k < 4; k++) g_ring[i].a[k] = g_cpu->x(k);
}
}  // namespace
void gl_dump_trace() {
    u32 e = g_ring_pos.load();
    for (u32 k = e > 64 ? e - 64 : 0; k < e; k++) {
        auto& t = g_ring[k & 63];
        if (t.name) LOGW("  gl[%u] %s(%llx, %llx, %llx, %llx)", k, t.name, (unsigned long long)t.a[0], (unsigned long long)t.a[1], (unsigned long long)t.a[2], (unsigned long long)t.a[3]);
    }
}

// Declares a host GL pointer + a guest-visible HLE function forwarding to it.
#define GLFN(RET, NAME, PARAMS, ARGS)                                         \
    using PFN_##NAME = RET(APIENTRY*) PARAMS;                                 \
    static PFN_##NAME p_##NAME;                                               \
    static GlReg glreg_##NAME(#NAME, reinterpret_cast<void**>(&p_##NAME));    \
    HLE_FUNC(NAME, RET, PARAMS) {                                             \
        gl_trace(#NAME);                                                      \
        if (!p_##NAME) return static_cast<RET>(0);                            \
        return p_##NAME ARGS;                                                 \
    }
// Same, but without an HLE wrapper (implemented manually below)
#define GLPTR(RET, NAME, PARAMS)              \
    using PFN_##NAME = RET(APIENTRY*) PARAMS; \
    static PFN_##NAME p_##NAME;               \
    static GlReg glreg_##NAME(#NAME, reinterpret_cast<void**>(&p_##NAME));

GLFN(void, glActiveTexture, (GLenum a), (a))
GLFN(void, glAttachShader, (GLuint a, GLuint b), (a, b))
GLFN(void, glBindAttribLocation, (GLuint a, GLuint b, const GLchar* c), (a, b, c))
GLFN(void, glBindBuffer, (GLenum a, GLuint b), (a, b))
GLPTR(void, glBindFramebuffer, (GLenum a, GLuint b))
GLFN(void, glBindRenderbuffer, (GLenum a, GLuint b), (a, b))
GLFN(void, glBindTexture, (GLenum a, GLuint b), (a, b))
GLFN(void, glBindVertexArray, (GLuint a), (a))
GLFN(void, glBlendColor, (float a, float b, float c, float d), (a, b, c, d))
GLFN(void, glBlendEquation, (GLenum a), (a))
GLFN(void, glBlendEquationSeparate, (GLenum a, GLenum b), (a, b))
GLFN(void, glBlendFunc, (GLenum a, GLenum b), (a, b))
GLFN(void, glBlendFuncSeparate, (GLenum a, GLenum b, GLenum c, GLenum d), (a, b, c, d))
GLFN(void, glBlitFramebuffer, (GLint a, GLint b, GLint c, GLint d, GLint e, GLint f, GLint g, GLint h, GLbitfield i, GLenum j), (a, b, c, d, e, f, g, h, i, j))
GLPTR(void, glBufferData, (GLenum a, GLsizeiptr b, const void* c, GLenum d))
GLPTR(void, glBufferSubData, (GLenum a, GLintptr b, GLsizeiptr c, const void* d))
GLFN(GLenum, glCheckFramebufferStatus, (GLenum a), (a))
GLPTR(void, glClear, (GLbitfield a))
GLFN(void, glClearColor, (float a, float b, float c, float d), (a, b, c, d))
GLFN(void, glClearDepthf, (float a), (a))
GLFN(void, glClearStencil, (GLint a), (a))
GLFN(void, glColorMask, (GLboolean a, GLboolean b, GLboolean c, GLboolean d), (a, b, c, d))
GLFN(void, glCompressedTexImage2D, (GLenum a, GLint b, GLenum c, GLsizei d, GLsizei e, GLint f, GLsizei g, const void* h), (a, b, c, d, e, f, g, h))
GLFN(void, glCompressedTexSubImage2D, (GLenum a, GLint b, GLint c, GLint d, GLsizei e, GLsizei f, GLenum g, GLsizei h, const void* i), (a, b, c, d, e, f, g, h, i))
GLFN(void, glCopyTexImage2D, (GLenum a, GLint b, GLenum c, GLint d, GLint e, GLsizei f, GLsizei g, GLint h), (a, b, c, d, e, f, g, h))
GLFN(void, glCopyTexSubImage2D, (GLenum a, GLint b, GLint c, GLint d, GLint e, GLint f, GLsizei g, GLsizei h), (a, b, c, d, e, f, g, h))
GLFN(GLuint, glCreateProgram, (), ())
GLFN(GLuint, glCreateShader, (GLenum a), (a))
GLFN(void, glCullFace, (GLenum a), (a))
GLPTR(void, glDeleteBuffers, (GLsizei a, const GLuint* b))
GLFN(void, glDeleteFramebuffers, (GLsizei a, const GLuint* b), (a, b))
GLPTR(void, glDeleteProgram, (GLuint a))
GLFN(void, glDeleteRenderbuffers, (GLsizei a, const GLuint* b), (a, b))
GLFN(void, glDeleteShader, (GLuint a), (a))
GLFN(void, glDeleteTextures, (GLsizei a, const GLuint* b), (a, b))
GLFN(void, glDeleteVertexArrays, (GLsizei a, const GLuint* b), (a, b))
GLFN(void, glDepthFunc, (GLenum a), (a))
GLFN(void, glDepthMask, (GLboolean a), (a))
GLFN(void, glDepthRangef, (float a, float b), (a, b))
GLFN(void, glDetachShader, (GLuint a, GLuint b), (a, b))
GLFN(void, glDisable, (GLenum a), (a))
GLFN(void, glDisableVertexAttribArray, (GLuint a), (a))
GLPTR(void, glDrawArrays, (GLenum a, GLint b, GLsizei c))
GLFN(void, glDrawArraysInstanced, (GLenum a, GLint b, GLsizei c, GLsizei d), (a, b, c, d))
GLFN(void, glDrawBuffers, (GLsizei a, const GLenum* b), (a, b))
GLPTR(void, glDrawElements, (GLenum a, GLsizei b, GLenum c, const void* d))
GLFN(void, glDrawElementsInstanced, (GLenum a, GLsizei b, GLenum c, const void* d, GLsizei e), (a, b, c, d, e))
GLFN(void, glEnable, (GLenum a), (a))
GLFN(void, glEnableVertexAttribArray, (GLuint a), (a))
GLFN(void, glFinish, (), ())
GLFN(void, glFlush, (), ())
GLPTR(void, glFramebufferRenderbuffer, (GLenum a, GLenum b, GLenum c, GLuint d))
GLFN(void, glFramebufferTexture2D, (GLenum a, GLenum b, GLenum c, GLuint d, GLint e), (a, b, c, d, e))
GLFN(void, glFrontFace, (GLenum a), (a))
GLFN(void, glGenBuffers, (GLsizei a, GLuint* b), (a, b))
GLFN(void, glGenerateMipmap, (GLenum a), (a))
GLFN(void, glGenFramebuffers, (GLsizei a, GLuint* b), (a, b))
GLFN(void, glGenRenderbuffers, (GLsizei a, GLuint* b), (a, b))
GLFN(void, glGenTextures, (GLsizei a, GLuint* b), (a, b))
GLFN(void, glGenVertexArrays, (GLsizei a, GLuint* b), (a, b))
GLFN(void, glGetActiveAttrib, (GLuint a, GLuint b, GLsizei c, GLsizei* d, GLint* e, GLenum* f, GLchar* g), (a, b, c, d, e, f, g))
GLPTR(void, glGetActiveUniform, (GLuint, GLuint, GLsizei, GLsizei*, GLint*, GLenum*, GLchar*))
GLFN(void, glGetAttachedShaders, (GLuint a, GLsizei b, GLsizei* c, GLuint* d), (a, b, c, d))
GLFN(GLint, glGetAttribLocation, (GLuint a, const GLchar* b), (a, b))
GLFN(void, glGetBooleanv, (GLenum a, GLboolean* b), (a, b))
GLFN(void, glGetBufferParameteriv, (GLenum a, GLenum b, GLint* c), (a, b, c))
GLFN(GLenum, glGetError, (), ())
GLFN(void, glGetFloatv, (GLenum a, float* b), (a, b))
GLFN(void, glGetFramebufferAttachmentParameteriv, (GLenum a, GLenum b, GLenum c, GLint* d), (a, b, c, d))
GLFN(void, glGetProgramInfoLog, (GLuint a, GLsizei b, GLsizei* c, GLchar* d), (a, b, c, d))
GLPTR(void, glGetProgramiv, (GLuint, GLenum, GLint*))
GLFN(void, glGetRenderbufferParameteriv, (GLenum a, GLenum b, GLint* c), (a, b, c))
GLFN(void, glGetShaderInfoLog, (GLuint a, GLsizei b, GLsizei* c, GLchar* d), (a, b, c, d))
GLFN(void, glGetShaderiv, (GLuint a, GLenum b, GLint* c), (a, b, c))
GLFN(void, glGetShaderSource, (GLuint a, GLsizei b, GLsizei* c, GLchar* d), (a, b, c, d))
GLFN(void, glGetTexParameteriv, (GLenum a, GLenum b, GLint* c), (a, b, c))
GLFN(void, glGetTexParameterfv, (GLenum a, GLenum b, float* c), (a, b, c))
GLFN(void, glGetUniformfv, (GLuint a, GLint b, float* c), (a, b, c))
GLFN(void, glGetUniformiv, (GLuint a, GLint b, GLint* c), (a, b, c))
GLFN(GLint, glGetUniformLocation, (GLuint a, const GLchar* b), (a, b))
GLFN(void, glGetVertexAttribfv, (GLuint a, GLenum b, float* c), (a, b, c))
GLFN(void, glGetVertexAttribiv, (GLuint a, GLenum b, GLint* c), (a, b, c))
GLFN(void, glHint, (GLenum a, GLenum b), (a, b))
GLFN(GLboolean, glIsBuffer, (GLuint a), (a))
GLFN(GLboolean, glIsEnabled, (GLenum a), (a))
GLFN(GLboolean, glIsFramebuffer, (GLuint a), (a))
GLFN(GLboolean, glIsProgram, (GLuint a), (a))
GLFN(GLboolean, glIsRenderbuffer, (GLuint a), (a))
GLFN(GLboolean, glIsShader, (GLuint a), (a))
GLFN(GLboolean, glIsTexture, (GLuint a), (a))
GLFN(GLboolean, glIsVertexArray, (GLuint a), (a))
GLFN(void, glLineWidth, (float a), (a))
GLPTR(void, glLinkProgram, (GLuint a))
GLFN(void, glPixelStorei, (GLenum a, GLint b), (a, b))
GLFN(void, glPolygonOffset, (float a, float b), (a, b))
GLFN(void, glReadBuffer, (GLenum a), (a))
GLFN(void, glReadPixels, (GLint a, GLint b, GLsizei c, GLsizei d, GLenum e, GLenum f, void* g), (a, b, c, d, e, f, g))
GLFN(void, glReleaseShaderCompiler, (), ())
GLFN(void, glRenderbufferStorage, (GLenum a, GLenum b, GLsizei c, GLsizei d), (a, b, c, d))
GLFN(void, glRenderbufferStorageMultisample, (GLenum a, GLsizei b, GLenum c, GLsizei d, GLsizei e), (a, b, c, d, e))
GLFN(void, glSampleCoverage, (float a, GLboolean b), (a, b))
GLFN(void, glScissor, (GLint a, GLint b, GLsizei c, GLsizei d), (a, b, c, d))
GLFN(void, glStencilFunc, (GLenum a, GLint b, GLuint c), (a, b, c))
GLFN(void, glStencilFuncSeparate, (GLenum a, GLenum b, GLint c, GLuint d), (a, b, c, d))
GLFN(void, glStencilMask, (GLuint a), (a))
GLFN(void, glStencilMaskSeparate, (GLenum a, GLuint b), (a, b))
GLFN(void, glStencilOp, (GLenum a, GLenum b, GLenum c), (a, b, c))
GLFN(void, glStencilOpSeparate, (GLenum a, GLenum b, GLenum c, GLenum d), (a, b, c, d))
GLFN(void, glTexParameterf, (GLenum a, GLenum b, float c), (a, b, c))
GLFN(void, glTexParameterfv, (GLenum a, GLenum b, const float* c), (a, b, c))
GLFN(void, glTexParameteri, (GLenum a, GLenum b, GLint c), (a, b, c))
GLFN(void, glTexParameteriv, (GLenum a, GLenum b, const GLint* c), (a, b, c))
GLFN(void, glTexStorage2D, (GLenum a, GLsizei b, GLenum c, GLsizei d, GLsizei e), (a, b, c, d, e))
GLFN(void, glUniform1f, (GLint a, float b), (a, b))
GLFN(void, glUniform1fv, (GLint a, GLsizei b, const float* c), (a, b, c))
GLFN(void, glUniform1i, (GLint a, GLint b), (a, b))
GLFN(void, glUniform1iv, (GLint a, GLsizei b, const GLint* c), (a, b, c))
GLFN(void, glUniform2f, (GLint a, float b, float c), (a, b, c))
GLFN(void, glUniform2fv, (GLint a, GLsizei b, const float* c), (a, b, c))
GLFN(void, glUniform2i, (GLint a, GLint b, GLint c), (a, b, c))
GLFN(void, glUniform2iv, (GLint a, GLsizei b, const GLint* c), (a, b, c))
GLFN(void, glUniform3f, (GLint a, float b, float c, float d), (a, b, c, d))
GLFN(void, glUniform3fv, (GLint a, GLsizei b, const float* c), (a, b, c))
GLFN(void, glUniform3i, (GLint a, GLint b, GLint c, GLint d), (a, b, c, d))
GLFN(void, glUniform3iv, (GLint a, GLsizei b, const GLint* c), (a, b, c))
GLFN(void, glUniform4f, (GLint a, float b, float c, float d, float e), (a, b, c, d, e))
GLFN(void, glUniform4fv, (GLint a, GLsizei b, const float* c), (a, b, c))
GLFN(void, glUniform4i, (GLint a, GLint b, GLint c, GLint d, GLint e), (a, b, c, d, e))
GLFN(void, glUniform4iv, (GLint a, GLsizei b, const GLint* c), (a, b, c))
GLFN(void, glUniformMatrix2fv, (GLint a, GLsizei b, GLboolean c, const float* d), (a, b, c, d))
GLFN(void, glUniformMatrix3fv, (GLint a, GLsizei b, GLboolean c, const float* d), (a, b, c, d))
GLFN(void, glUniformMatrix4fv, (GLint a, GLsizei b, GLboolean c, const float* d), (a, b, c, d))
GLPTR(void, glUseProgram, (GLuint a))
GLFN(void, glValidateProgram, (GLuint a), (a))
GLFN(void, glVertexAttrib1f, (GLuint a, float b), (a, b))
GLFN(void, glVertexAttrib2f, (GLuint a, float b, float c), (a, b, c))
GLFN(void, glVertexAttrib3f, (GLuint a, float b, float c, float d), (a, b, c, d))
GLFN(void, glVertexAttrib4f, (GLuint a, float b, float c, float d, float e), (a, b, c, d, e))
GLFN(void, glVertexAttrib4fv, (GLuint a, const float* b), (a, b))
GLFN(void, glVertexAttribDivisor, (GLuint a, GLuint b), (a, b))
GLFN(void, glVertexAttribPointer, (GLuint a, GLint b, GLenum c, GLboolean d, GLsizei e, const void* f), (a, b, c, d, e, f))
GLPTR(void, glViewport, (GLint, GLint, GLsizei, GLsizei))
HLE_FUNC(glViewport, void, (GLint x, GLint y, GLsizei w, GLsizei h)) {
    gl_trace("glViewport");
    if (shaderpack::on_viewport(x, y, w, h)) return;  // (scaled to the shader pack's G-buffers)
    if (p_glViewport) p_glViewport(x, y, w, h);
}
GLFN(void*, glMapBufferRange, (GLenum a, GLintptr b, GLsizeiptr c, GLbitfield d), (a, b, c, d))
GLPTR(GLboolean, glUnmapBuffer, (GLenum a))
GLFN(void, glFlushMappedBufferRange, (GLenum a, GLintptr b, GLsizeiptr c), (a, b, c))
GLFN(void, glInvalidateFramebuffer, (GLenum a, GLsizei b, const GLenum* c), (a, b, c))
GLFN(void, glTexImage3D, (GLenum a, GLint b, GLint c, GLsizei d, GLsizei e, GLsizei f, GLint g, GLenum h, GLenum i, const void* j), (a, b, c, d, e, f, g, h, i, j))
GLFN(void, glTexSubImage3D, (GLenum a, GLint b, GLint c, GLint d, GLint e, GLsizei f, GLsizei g, GLsizei h, GLenum i, GLenum j, const void* k), (a, b, c, d, e, f, g, h, i, j, k))
GLFN(void, glTexStorage3D, (GLenum a, GLsizei b, GLenum c, GLsizei d, GLsizei e, GLsizei f), (a, b, c, d, e, f))
GLFN(void, glBindBufferBase, (GLenum a, GLuint b, GLuint c), (a, b, c))
GLFN(void, glBindBufferRange, (GLenum a, GLuint b, GLuint c, GLintptr d, GLsizeiptr e), (a, b, c, d, e))
GLFN(GLuint, glGetUniformBlockIndex, (GLuint a, const GLchar* b), (a, b))
GLFN(void, glUniformBlockBinding, (GLuint a, GLuint b, GLuint c), (a, b, c))
GLFN(void, glGenQueries, (GLsizei a, GLuint* b), (a, b))
GLFN(void, glDeleteQueries, (GLsizei a, const GLuint* b), (a, b))
GLFN(void, glBeginQuery, (GLenum a, GLuint b), (a, b))
GLFN(void, glEndQuery, (GLenum a), (a))
GLFN(void, glGetQueryObjectuiv, (GLuint a, GLenum b, GLuint* c), (a, b, c))
GLFN(void, glGenSamplers, (GLsizei a, GLuint* b), (a, b))
GLFN(void, glDeleteSamplers, (GLsizei a, const GLuint* b), (a, b))
GLFN(void, glBindSampler, (GLuint a, GLuint b), (a, b))
GLFN(void, glSamplerParameteri, (GLuint a, GLenum b, GLint c), (a, b, c))
GLFN(void, glFramebufferTextureLayer, (GLenum a, GLenum b, GLuint c, GLint d, GLint e), (a, b, c, d, e))
GLFN(void, glGetInteger64v, (GLenum a, long long* b), (a, b))
GLFN(void, glGetShaderPrecisionFormat, (GLenum a, GLenum b, GLint* c, GLint* d), (a, b, c, d))

GLPTR(void, glCompileShader, (GLuint))
GLPTR(void, glShaderSource, (GLuint, GLsizei, const GLchar* const*, const GLint*))
GLPTR(void, glTexImage2D, (GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum, GLenum, const void*))
GLPTR(void, glTexSubImage2D, (GLenum, GLint, GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, const void*))
GLPTR(const GLubyte*, glGetString, (GLenum))
GLPTR(const GLubyte*, glGetStringi, (GLenum, GLuint))
GLPTR(void, glGetIntegerv, (GLenum, GLint*))
GLPTR(void*, glMapBuffer, (GLenum, GLenum))

// ---- shader packs (shaderpack.cpp) see the game's draws ----
HLE_FUNC(glUseProgram, void, (GLuint p)) {
    gl_trace("glUseProgram");
    shaderpack::on_use_program(p);
    if (p_glUseProgram) p_glUseProgram(p);
}
HLE_FUNC(glBindFramebuffer, void, (GLenum target, GLuint fb)) {
    gl_trace("glBindFramebuffer");
    if (p_glBindFramebuffer) p_glBindFramebuffer(target, shaderpack::on_bind_framebuffer(target, fb));
}
HLE_FUNC(glFramebufferRenderbuffer, void, (GLenum target, GLenum att, GLenum rbt, GLuint rb)) {
    gl_trace("glFramebufferRenderbuffer");
    if (p_glFramebufferRenderbuffer) p_glFramebufferRenderbuffer(target, att, rbt, rb);
    shaderpack::on_framebuffer_renderbuffer(att, rb);
}
HLE_FUNC(glClear, void, (GLbitfield mask)) {
    gl_trace("glClear");
    if (shaderpack::on_clear(mask)) return;
    if (p_glClear) p_glClear(mask);
}
HLE_FUNC(glDrawArrays, void, (GLenum mode, GLint first, GLsizei count)) {
    gl_trace("glDrawArrays");
    if (shaderpack::on_draw(mode, first, count, 0, nullptr, false)) return;
    if (p_glDrawArrays) p_glDrawArrays(mode, first, count);
}
HLE_FUNC(glDrawElements, void, (GLenum mode, GLsizei count, GLenum type, const void* indices)) {
    gl_trace("glDrawElements");
    if (shaderpack::on_draw(mode, 0, count, type, indices, true)) return;
    if (p_glDrawElements) p_glDrawElements(mode, count, type, indices);
}
HLE_FUNC(glBufferData, void, (GLenum target, GLsizeiptr size, const void* data, GLenum usage)) {
    gl_trace("glBufferData");
    if (p_glBufferData) p_glBufferData(target, size, data, usage);
    shaderpack::on_buffer_changed(target);
}
HLE_FUNC(glBufferSubData, void, (GLenum target, GLintptr off, GLsizeiptr size, const void* data)) {
    gl_trace("glBufferSubData");
    if (p_glBufferSubData) p_glBufferSubData(target, off, size, data);
    shaderpack::on_buffer_changed(target);
}
HLE_FUNC(glUnmapBuffer, GLboolean, (GLenum target)) {
    gl_trace("glUnmapBuffer");
    GLboolean r = p_glUnmapBuffer ? p_glUnmapBuffer(target) : 0;
    shaderpack::on_buffer_changed(target);
    return r;
}
HLE_FUNC(glDeleteBuffers, void, (GLsizei n, const GLuint* ids)) {
    gl_trace("glDeleteBuffers");
    if (n > 0 && ids) shaderpack::on_delete_buffers(n, ids);
    if (p_glDeleteBuffers) p_glDeleteBuffers(n, ids);
}
HLE_FUNC(glDeleteProgram, void, (GLuint p)) {
    gl_trace("glDeleteProgram");
    shaderpack::on_delete_program(p);
    if (p_glDeleteProgram) p_glDeleteProgram(p);
}
namespace {
std::string shader_source_of(GLuint shader);
// the uniform added to the game's terrain shader (EMU_HAND_LIGHT, see glShaderSource): hidden from the game, which
// reads the active uniforms of its programs and knows only its own (program -> its index)
std::unordered_map<GLuint, GLuint> g_hidden_uniform;
}  // namespace
HLE_FUNC(glLinkProgram, void, (GLuint p)) {
    gl_trace("glLinkProgram");
    if (!p_glLinkProgram) return;
    p_glLinkProgram(p);
    g_hidden_uniform.erase(p);
    GLint ok = 0;
    p_glGetProgramiv(p, 0x8B82, &ok);  // GL_LINK_STATUS
    if (!ok) return;
    GLuint sh[8];
    GLsizei n = 0;
    p_glGetAttachedShaders(p, 8, &n, sh);
    std::string vs, fs;
    for (GLsizei i = 0; i < n; i++) {
        GLint type = 0;
        p_glGetShaderiv(sh[i], 0x8B4F, &type);  // GL_SHADER_TYPE
        (type == 0x8B31 ? vs : fs) = shader_source_of(sh[i]);
    }
    if (vs.find("EMU_HAND_LIGHT") != std::string::npos) {
        GLint count = 0;
        p_glGetProgramiv(p, 0x8B86, &count);  // GL_ACTIVE_UNIFORMS
        for (GLint i = 0; i < count; i++) {
            char name[64] = {};
            GLsizei len = 0;
            GLint size = 0;
            GLenum type = 0;
            p_glGetActiveUniform(p, (GLuint)i, sizeof name, &len, &size, &type, name);
            if (!strcmp(name, "EMU_HAND_LIGHT")) g_hidden_uniform[p] = (GLuint)i;
        }
    }
    shaderpack::on_link(p, vs, fs);
}
HLE_FUNC(glGetProgramiv, void, (GLuint p, GLenum pname, GLint* out)) {
    gl_trace("glGetProgramiv");
    if (!p_glGetProgramiv) return;
    p_glGetProgramiv(p, pname, out);
    if (pname == 0x8B86 && out && *out > 0 && g_hidden_uniform.count(p)) (*out)--;  // GL_ACTIVE_UNIFORMS
}
HLE_FUNC(glGetActiveUniform, void, (GLuint p, GLuint index, GLsizei bufsize, GLsizei* len, GLint* size, GLenum* type, GLchar* name)) {
    gl_trace("glGetActiveUniform");
    if (!p_glGetActiveUniform) return;
    auto it = g_hidden_uniform.find(p);
    if (it != g_hidden_uniform.end() && index >= it->second) index++;
    p_glGetActiveUniform(p, index, bufsize, len, size, type, name);
}

// ---- shader packs: the list for the settings screen (guest/EmuShaders) ----
HLE_FUNC(emu_shaders_count, int, ()) { return shaderpack::count(); }
HLE_FUNC(emu_shaders_name, int, (int i, char* out, u64 n)) {
    std::string s = shaderpack::name(i);
    if (out && n) {
        size_t k = std::min<size_t>(s.size(), n - 1);
        while (k > 0 && k < s.size() && (s[k] & 0xC0) == 0x80) k--;  // a whole character
        memcpy(out, s.data(), k);
        out[k] = 0;
    }
    return (int)s.size();
}
HLE_FUNC(emu_shaders_selected, int, ()) { return shaderpack::selected(); }
HLE_FUNC(emu_shaders_select, void, (int i)) { shaderpack::select(i); }

// ---- the video settings (vopts.cpp) and the pack's "Shader Options" (guest/EmuShaders) ----
namespace {
int copy_out(const std::string& s, char* out, u64 n) {
    if (out && n) {
        size_t k = std::min<size_t>(s.size(), n - 1);
        while (k > 0 && k < s.size() && (s[k] & 0xC0) == 0x80) k--;
        memcpy(out, s.data(), k);
        out[k] = 0;
    }
    return (int)s.size();
}
}  // namespace
HLE_FUNC(emu_opt_get, int, (const char* key)) {
    if (key && !strcmp(key, "ofFullscreen")) return window::is_fullscreen() ? 1 : 0;
    return vopts::get(key);
}
HLE_FUNC(emu_opt_count, int, (const char* key)) { return vopts::count(key); }
HLE_FUNC(emu_opt_generation, int, ()) { return (int)vopts::generation(); }
HLE_FUNC(emu_opt_set, void, (const char* key, int v)) {
    if (key && !strcmp(key, "ofFullscreen")) window::fullscreen(v != 0);
    vopts::set(key, v);
}
HLE_FUNC(emu_opt_reset, void, ()) {
    vopts::reset_all();
    window::fullscreen(false);
}
HLE_FUNC(emu_opt_language, int, (char* out, u64 n)) { return copy_out(vopts::language(), out, n); }
HLE_FUNC(emu_opt_set_language, void, (const char* code)) {
    if (code) vopts::set_language(code);
}
HLE_FUNC(emu_sho_begin, int, ()) { return shaderpack::options_begin() ? 1 : 0; }
HLE_FUNC(emu_sho_open, int, (const char* screen)) { return shaderpack::options_open(screen ? screen : ""); }
HLE_FUNC(emu_sho_title, int, (char* out, u64 n)) { return copy_out(shaderpack::options_title(), out, n); }
HLE_FUNC(emu_sho_entry, int, (int i, char* out, u64 n)) {
    std::string s;
    int k = shaderpack::options_entry(i, s);
    copy_out(s, out, n);
    return k;
}
HLE_FUNC(emu_sho_click, int, (int i, char* out, u64 n)) {
    std::string s;
    int k = shaderpack::options_click(i, s);
    copy_out(s, out, n);
    return k;
}
HLE_FUNC(emu_sho_reset, void, ()) { shaderpack::options_reset(); }
HLE_FUNC(emu_sho_close, void, ()) { shaderpack::options_close(); }

// ---- OES / EXT / APPLE aliases ----
HLE_ALIAS("_glBindRenderbufferOES", hle_impl_glBindRenderbuffer);
HLE_ALIAS("_glGenRenderbuffersOES", hle_impl_glGenRenderbuffers);
HLE_ALIAS("_glDeleteRenderbuffersOES", hle_impl_glDeleteRenderbuffers);
HLE_ALIAS("_glRenderbufferStorageOES", hle_impl_glRenderbufferStorage);
HLE_ALIAS("_glFramebufferRenderbufferOES", hle_impl_glFramebufferRenderbuffer);
HLE_ALIAS("_glBindFramebufferOES", hle_impl_glBindFramebuffer);
HLE_ALIAS("_glGenFramebuffersOES", hle_impl_glGenFramebuffers);
HLE_ALIAS("_glDeleteFramebuffersOES", hle_impl_glDeleteFramebuffers);
HLE_ALIAS("_glCheckFramebufferStatusOES", hle_impl_glCheckFramebufferStatus);
HLE_ALIAS("_glFramebufferTexture2DOES", hle_impl_glFramebufferTexture2D);
HLE_ALIAS("_glGetRenderbufferParameterivOES", hle_impl_glGetRenderbufferParameteriv);
HLE_ALIAS("_glGenerateMipmapOES", hle_impl_glGenerateMipmap);
HLE_ALIAS("_glBindVertexArrayOES", hle_impl_glBindVertexArray);
HLE_ALIAS("_glGenVertexArraysOES", hle_impl_glGenVertexArrays);
HLE_ALIAS("_glDeleteVertexArraysOES", hle_impl_glDeleteVertexArrays);
HLE_ALIAS("_glIsVertexArrayOES", hle_impl_glIsVertexArray);
HLE_ALIAS("_glRenderbufferStorageMultisampleAPPLE", hle_impl_glRenderbufferStorageMultisample);
HLE_ALIAS("_glRenderbufferStorageMultisampleEXT", hle_impl_glRenderbufferStorageMultisample);
HLE_ALIAS("_glTexStorage2DEXT", hle_impl_glTexStorage2D);
HLE_ALIAS("_glUnmapBufferOES", hle_impl_glUnmapBuffer);
HLE_ALIAS("_glMapBufferRangeEXT", hle_impl_glMapBufferRange);
HLE_ALIAS("_glDrawArraysInstancedEXT", hle_impl_glDrawArraysInstanced);
HLE_ALIAS("_glDrawElementsInstancedEXT", hle_impl_glDrawElementsInstanced);
HLE_ALIAS("_glVertexAttribDivisorEXT", hle_impl_glVertexAttribDivisor);

HLE_FUNC(glDiscardFramebufferEXT, void, (GLenum target, GLsizei n, const GLenum* att)) {
    // Desktop drivers gain nothing from it; GL_COLOR_EXT etc. differ from core enums anyway.
    (void)target; (void)n; (void)att;
}
HLE_FUNC(glResolveMultisampleFramebufferAPPLE, void, ()) {}
HLE_FUNC(glMapBufferOES, void*, (GLenum target, GLenum access)) { return p_glMapBuffer ? p_glMapBuffer(target, access) : nullptr; }
HLE_FUNC(glLabelObjectEXT, void, (GLenum, GLuint, GLsizei, const GLchar*)) {}
HLE_FUNC(glPushGroupMarkerEXT, void, (GLsizei, const GLchar*)) {}
HLE_FUNC(glPopGroupMarkerEXT, void, ()) {}
HLE_FUNC(glInsertEventMarkerEXT, void, (GLsizei, const GLchar*)) {}

// ---- strings ----
HLE_FUNC(glGetString, const GLubyte*, (GLenum name)) {
    switch (name) {
    case GL_VENDOR: return (const GLubyte*)"Apple Inc.";
    case GL_RENDERER: return (const GLubyte*)"Apple A9 GPU";
    case GL_VERSION: return (const GLubyte*)"OpenGL ES 2.0 Apple A9 GPU - 95.58";
    case 0x8B8C: return (const GLubyte*)"OpenGL ES GLSL ES 1.00";  // GL_SHADING_LANGUAGE_VERSION
    case GL_EXTENSIONS:
        return (const GLubyte*)"GL_OES_depth24 GL_OES_element_index_uint GL_OES_fbo_render_mipmap GL_OES_mapbuffer "
                               "GL_OES_packed_depth_stencil GL_OES_rgb8_rgba8 GL_OES_standard_derivatives GL_OES_texture_float "
                               "GL_OES_texture_half_float GL_OES_vertex_array_object GL_EXT_blend_minmax GL_EXT_discard_framebuffer "
                               "GL_EXT_draw_instanced GL_EXT_instanced_arrays GL_EXT_map_buffer_range GL_EXT_shader_texture_lod "
                               "GL_EXT_texture_filter_anisotropic GL_EXT_texture_storage GL_APPLE_framebuffer_multisample "
                               "GL_APPLE_texture_max_level GL_EXT_debug_label GL_EXT_debug_marker";
    default: return p_glGetString ? p_glGetString(name) : nullptr;
    }
}

HLE_FUNC(glGetIntegerv, void, (GLenum pname, GLint* out)) {
    if (!p_glGetIntegerv) return;
    p_glGetIntegerv(pname, out);
    switch (pname) {
    case 0x8DFB: if (*out <= 0) *out = 224; break;  // GL_MAX_FRAGMENT_UNIFORM_VECTORS (desktop may report components)
    case 0x8DFC: if (*out <= 0) *out = 15; break;   // GL_MAX_VARYING_VECTORS
    case 0x8DFD: if (*out <= 0) *out = 512; break;  // GL_MAX_VERTEX_UNIFORM_VECTORS
    case 0x8B9A: *out = GL_RGBA; break;             // GL_IMPLEMENTATION_COLOR_READ_TYPE/FORMAT
    case 0x8B9B: *out = GL_UNSIGNED_BYTE; break;
    default: break;
    }
}

// ---- textures: map ES-only formats ----
static void fix_tex_format(GLint& internal, GLenum& format, GLenum& type) {
    if (type == 0x8D61) type = 0x140B;            // HALF_FLOAT_OES -> HALF_FLOAT
    if (format == 0x80E1 && internal == 0x80E1) internal = GL_RGBA;  // BGRA_EXT as internal format
    if (internal == GL_RGBA && type == 0x140B) internal = 0x881A;     // RGBA16F
    if (internal == GL_RGB && type == 0x140B) internal = 0x881B;      // RGB16F
    if (internal == GL_RGBA && type == GL_FLOAT) internal = 0x8814;   // RGBA32F
    if (internal == 0x1902 && format == 0x1902) {                    // DEPTH_COMPONENT
        if (type == GL_UNSIGNED_SHORT) internal = 0x81A5;            // DEPTH_COMPONENT16
        else if (type == GL_UNSIGNED_INT) internal = 0x81A6;         // DEPTH_COMPONENT24
    }
    if (internal == 0x84F9 && format == 0x84F9) internal = 0x88F0;   // DEPTH_STENCIL -> DEPTH24_STENCIL8
}
HLE_FUNC(glTexImage2D, void, (GLenum target, GLint level, GLint internal, GLsizei w, GLsizei h, GLint border, GLenum format, GLenum type, const void* px)) {
    fix_tex_format(internal, format, type);
    if (p_glTexImage2D) p_glTexImage2D(target, level, internal, w, h, border, format, type, px);
}
HLE_FUNC(glTexSubImage2D, void, (GLenum target, GLint level, GLint x, GLint y, GLsizei w, GLsizei h, GLenum format, GLenum type, const void* px)) {
    GLint dummy = 0;
    fix_tex_format(dummy, format, type);
    if (p_glTexSubImage2D) p_glTexSubImage2D(target, level, x, y, w, h, format, type, px);
}

// ---- shaders: GLSL ES on desktop GL ----
namespace {
std::mutex g_shader_lock;
std::unordered_map<GLuint, std::string> g_shader_src;

std::string translate_glsl_es(const std::string& src) {
    // Fallback for drivers without GL_ARB_ES2_compatibility "#version 100" support.
    std::string out;
    size_t pos = 0;
    bool versioned = false;
    while (pos < src.size()) {
        size_t e = src.find('\n', pos);
        if (e == std::string::npos) e = src.size();
        std::string line = src.substr(pos, e - pos);
        pos = e + 1;
        size_t f = line.find_first_not_of(" \t");
        std::string t = f == std::string::npos ? "" : line.substr(f);
        if (t.rfind("#version", 0) == 0) {
            bool es3 = t.find("300") != std::string::npos;
            out += es3 ? "#version 330\n" : "#version 120\n";
            out += "#define lowp\n#define mediump\n#define highp\n";
            versioned = true;
            continue;
        }
        if (t.rfind("precision ", 0) == 0) continue;
        out += line + "\n";
    }
    if (!versioned) out = "#version 120\n#define lowp\n#define mediump\n#define highp\n" + out;
    return out;
}
}  // namespace

namespace {
std::string shader_source_of(GLuint shader) {
    std::lock_guard lk(g_shader_lock);
    auto it = g_shader_src.find(shader);
    return it == g_shader_src.end() ? std::string() : it->second;
}
}  // namespace

HLE_FUNC(glShaderSource, void, (GLuint shader, GLsizei count, const GLchar* const* strings, const GLint* lengths)) {
    std::string src;
    for (GLsizei i = 0; i < count; i++) {
        const GLchar* s = gptr<const GLchar>(gaddr_of(strings[i]));
        if (!s) continue;
        if (lengths && lengths[i] >= 0) src.append(s, lengths[i]);
        else src.append(s);
    }
    if (src.find("#version") == std::string::npos) src = "#version 100\n" + src;
    // Dynamic Lights (Settings > Video) without a shader pack: in the terrain's vertex shader, the block light near the
    // camera raised to the held light source's (EMU_HAND_LIGHT, set by shaderpack.cpp) minus the distance
    if (src.find("CHUNK_ORIGIN_AND_SCALE") != std::string::npos) {
        size_t u = src.find("uniform vec4 FOG_COLOR;"), a = src.find("uv1 = TEXCOORD_1;");
        if (u != std::string::npos && a != std::string::npos && a > u) {
            src.insert(a + strlen("uv1 = TEXCOORD_1;"),
                       "\n#ifndef AS_ENTITY_RENDERER\n    uv1.x = max(uv1.x, (clamp(EMU_HAND_LIGHT - length(worldPos.xyz), 0.0, 15.0) * 16.0 + 8.0) / 256.0 "
                       "* step(0.5, EMU_HAND_LIGHT));\n#endif\n");
            src.insert(u, "uniform float EMU_HAND_LIGHT;\n");        }
    }
    {
        std::lock_guard lk(g_shader_lock);
        g_shader_src[shader] = src;
    }
    const GLchar* p = src.c_str();
    if (p_glShaderSource) p_glShaderSource(shader, 1, &p, nullptr);
}

// Compile with a translation fallback when the driver rejects GLSL ES.
static void compile_with_fallback(GLuint shader) {
    if (!p_glCompileShader) return;
    p_glCompileShader(shader);
    GLint ok = 0;
    p_glGetShaderiv(shader, 0x8B81, &ok);  // GL_COMPILE_STATUS
    if (ok) return;
    std::string src;
    {
        std::lock_guard lk(g_shader_lock);
        auto it = g_shader_src.find(shader);
        if (it == g_shader_src.end()) return;
        src = it->second;
    }
    char log[2048] = {0};
    p_glGetShaderInfoLog(shader, sizeof log, nullptr, log);
    std::string t = translate_glsl_es(src);
    const GLchar* p = t.c_str();
    p_glShaderSource(shader, 1, &p, nullptr);
    p_glCompileShader(shader);
    p_glGetShaderiv(shader, 0x8B81, &ok);
    if (!ok) {
        char log2[2048] = {0};
        p_glGetShaderInfoLog(shader, sizeof log2, nullptr, log2);
        LOGW("shader %u failed to compile:\n%s\n(translated: %s)", shader, log, log2);
    }
}
static ::hle::FuncRegistrar g_reg_compile("_glCompileShader", [](Cpu& c) { compile_with_fallback((GLuint)c.x(0)); }, false);

// ======================================================================== host services for guest UIKit
namespace {
GLuint g_drawable_rb = 0;
int g_drawable_w = 0, g_drawable_h = 0;
}  // namespace

HLE_FUNC(emu_window_create, int, (int w, int h)) {
    if (!window::create(w, h, "Minecraft PE 0.16.2 (iOS)")) return 0;
    load_gl();
    shaderpack::gl_ready(window::gl_proc);
    g_gl_trace = getenv("EMU_GL_TRACE") != nullptr;
    return 1;
}
HLE_FUNC(emu_window_size, void, (int* w, int* h)) { window::size(w, h); }
namespace patches {
void game_resized(int w, int h);
bool game_input_ready();
bool in_world();
void game_key(int key, bool down);
void game_mouse(int action, int data, int x, int y, int dx, int dy);
}
// the camera's mouse movement (keeping the fractional part for the next one)
float s_look_rx = 0, s_look_ry = 0;
void send_look(float fx, float fy, int w, int h) {
    s_look_rx += fx;
    s_look_ry += fy;
    int dx = (int)s_look_rx, dy = (int)s_look_ry;
    s_look_rx -= dx;
    s_look_ry -= dy;
    dx = (std::max)(-32000, (std::min)(32000, dx));
    dy = (std::max)(-32000, (std::min)(32000, dy));
    if (dx || dy) patches::game_mouse(0, 0, w / 2, h / 2, dx, dy);
}
// OptiFine's zoom (C) turns on Java's smooth camera (cinematic camera): the camera follows the mouse with a lag. The
// movement not done yet goes out a part each frame (about 0.2 s); letting C go drops it, as Java resets its filter
float s_look_pend_x = 0, s_look_pend_y = 0;
void smooth_look() {
    static double last = 0;
    double now = window::now();
    double dt = (std::min)(0.1, now - last);
    last = now;
    if (!window::zoom_held() || !patches::game_input_ready()) {
        s_look_pend_x = s_look_pend_y = 0;
        return;
    }
    if (s_look_pend_x == 0 && s_look_pend_y == 0) return;
    float k = (float)(1 - exp(-dt / 0.2));
    float mx = s_look_pend_x * k, my = s_look_pend_y * k;
    s_look_pend_x -= mx;
    s_look_pend_y -= my;
    int w = 0, h = 0;
    window::size(&w, &h);
    send_look(mx, my, w, h);
}
// the touch controls' C button (guest/EmuShaders/debug_screen.cpp): zooms while held, as the PC's C
std::atomic<bool> g_touch_zoom{false};
HLE_FUNC(emu_zoom_active, int, ()) { return window::zoom_held() || g_touch_zoom ? 1 : 0; }
HLE_FUNC(emu_touch_zoom, void, (int on)) { g_touch_zoom = on != 0; }
// the HUD drawn (guest/EmuShaders/debug_screen.cpp, every frame of a world: also under its screens): F2 works then
std::atomic<double> g_hud_at{-1e9};
HLE_FUNC(emu_hud_seen, void, ()) { g_hud_at = window::now(); }
// the touch controls' F2 button: as the F2 key (pressed / let go)
HLE_FUNC(emu_shot_key, void, (int down)) { window::shot_key(down != 0); }
// F2's last message (drawn by the guest as Java's chat line: \x01 ... \x02 underlined) and how old it is (seconds)
// touch: a phone is connected (its touch controls are on the screen; the guest also sees its touch buttons drawn): the
// guest puts the message at the top
HLE_FUNC(emu_notice, int, (char* out, u64 n, double* age, int* touch)) {
    if (touch) *touch = window::phone_connected() ? 1 : 0;
    return window::notice(out, (size_t)n, age);
}

// ---- Java's debug screen (F3; drawn by guest/EmuShaders/debug_screen.cpp) ----
// F3 in the world (or the touch controls' F3 button) shows / hides it, as Java's showDebugInfo; it stays as it is
// between worlds. The frame rate is the frames presented in the last second (Java's debugFPS).
std::atomic<bool> g_debug_screen{false};
std::atomic<int> g_fps{0};
void count_frame() {
    static double t0 = 0;
    static int frames = 0;
    double now = window::now();
    frames++;
    if (now - t0 >= 1.0) {
        g_fps = t0 > 0 ? (int)(frames / (now - t0) + 0.5) : frames;
        t0 = now;
        frames = 0;
    }
}
HLE_FUNC(emu_dbg_shown, int, ()) { return g_debug_screen ? 1 : 0; }
HLE_FUNC(emu_dbg_toggle, void, ()) { g_debug_screen = !g_debug_screen; }
HLE_FUNC(emu_dbg_fps, int, ()) { return g_fps; }
HLE_FUNC(emu_dbg_screen, void, (int* w, int* h)) {  // the game's render size (pixels)
    if (w) *w = g_drawable_w;
    if (h) *h = g_drawable_h;
}
// the right column's lines (Java: the JVM, its memory, the CPU, the display and OpenGL), '\n' between them
HLE_FUNC(emu_dbg_info, int, (char* out, u64 n)) {
    static std::string cpu = [] {
        int r[4] = {};
        char brand[49] = {};
        __cpuid(r, 0x80000000);
        if ((unsigned)r[0] >= 0x80000004)
            for (int i = 0; i < 3; i++) __cpuid(reinterpret_cast<int*>(brand + 16 * i), 0x80000002 + i);
        std::string b = brand;
        while (!b.empty() && b.back() == ' ') b.pop_back();
        while (!b.empty() && b.front() == ' ') b.erase(0, 1);
        char s[128];
        snprintf(s, sizeof s, "CPU: %ux %s", (unsigned)GetActiveProcessorCount(ALL_PROCESSOR_GROUPS), b.c_str());
        return std::string(s);
    }();
    static std::string gl[3];
    if (gl[0].empty() && p_glGetString) {
        const GLenum names[3] = {GL_VENDOR, GL_RENDERER, GL_VERSION};
        for (int i = 0; i < 3; i++) {
            const char* s = (const char*)p_glGetString(names[i]);
            gl[i] = s ? s : "";
        }
    }
    MEMORYSTATUSEX ms{sizeof ms};
    GlobalMemoryStatusEx(&ms);
    PROCESS_MEMORY_COUNTERS_EX pm{};
    pm.cb = sizeof pm;
    GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&pm), sizeof pm);
    const double mb = 1024.0 * 1024.0;
    long long total = (long long)(ms.ullTotalPhys / mb), used = (long long)(pm.WorkingSetSize / mb),
              allocated = (long long)(pm.PrivateUsage / mb);
    if (total <= 0) total = 1;
    char b[1024];
    snprintf(b, sizeof b,
             "Emulator: arm64 -> x86-64 64bit\n"
             "Mem: % 2lld%% %03lld/%03lldMB\n"
             "Allocated: % 2lld%% %03lldMB\n"
             "\n"
             "%s\n"
             "\n"
             "Display: %dx%d (%s)\n"
             "%s\n"
             "%s",
             used * 100 / total, used, total, allocated * 100 / total, allocated, cpu.c_str(), g_drawable_w, g_drawable_h,
             gl[0].c_str(), gl[1].c_str(), gl[2].c_str());
    std::string s = b;
    if (out && n) {
        size_t k = (std::min<size_t>)(s.size(), n - 1);
        memcpy(out, s.data(), k);
        out[k] = 0;
    }
    return (int)s.size();
}
// Runs on the guest main thread (the game's input thread), so it may feed the game's
// keyboard/mouse queues directly; reentrant because growing them calls guest code.
HLE_FUNC_R(emu_poll_events, int, (window::Event* out, int max)) {
    static const bool keys_to_game = getenv("EMU_NO_GAME_KEYS") == nullptr;
    static bool touch_down = false;
    // Events held back until the next frame: the game resolves what is under the
    // cursor once per frame, so a click must not arrive in the same frame as the
    // cursor movement that brought the cursor onto the button / slot / list.
    static std::deque<window::Event> carry;
    static u64 pos_frame = ~0ull;
    if (max > 64) max = 64;
    window::Event in[64];
    int n = 0;
    smooth_look();
    while (n < max && !carry.empty()) {
        in[n++] = carry.front();
        carry.pop_front();
    }
    n += window::poll(in + n, max - n);
    int w = 0, h = 0;
    window::size(&w, &h);
    const bool ready = patches::game_input_ready();
    int m = 0;
    for (int i = 0; i < n; i++) {
        const window::Event e = in[i];
        switch (e.type) {
        case window::EvGameMouseMove:
            if (ready) {
                // sensitivity from controls.ini; while zooming (C), smoothed (send_look)
                float sens = controls::mouse_sensitivity();
                float fx = e.x * sens, fy = e.y * sens * (controls::invert_mouse_y() ? -1.0f : 1.0f);
                if (window::zoom_held()) {
                    s_look_pend_x += fx;
                    s_look_pend_y += fy;
                } else {
                    send_look(fx, fy, w, h);
                }
            }
            continue;  // host-side only
        case window::EvGameMousePos:
            if (ready) {
                patches::game_mouse(0, 0, (int)e.x, (int)e.y, 0, 0);
                pos_frame = window::frames_presented();
                continue;
            }
            if (!touch_down) continue;  // before the game's input exists: emulate a touch
            out[m++] = {window::EvPointerMove, 0, e.x, e.y, 0, 0, e.time};
            continue;
        case window::EvGameMouseButton:
            if (ready) {
                if (pos_frame == window::frames_presented()) {  // let the game see the cursor first
                    for (int k = n - 1; k >= i; k--) carry.push_front(in[k]);
                    return m;
                }
                if (e.id == 4) {
                    // wheel: lists scroll by data / 127 per event, so a notch sends a full-scale
                    // event (twice by default on screens); in the world one event = one hotbar slot
                    int dir = (s32)e.chr > 0 ? 1 : -1;
                    float amount = patches::in_world() ? 1.0f : 2.0f * controls::scroll_speed();
                    while (amount > 0.01f) {
                        float a = (std::min)(amount, 1.0f);
                        patches::game_mouse(4, dir * (std::max)(1, (int)(127 * a + 0.5f)), (int)e.x, (int)e.y, 0, 0);
                        amount -= a;
                    }
                } else {
                    patches::game_mouse(e.id, (s8)(s32)e.chr, (int)e.x, (int)e.y, 0, 0);
                }
                continue;
            }
            if (e.id != 1) continue;
            touch_down = e.chr != 0;
            out[m++] = {touch_down ? window::EvPointerDown : window::EvPointerUp, 0, e.x, e.y, 0, 0, e.time};
            continue;
        case window::EvResize:
            out[m++] = e;  // the guest updates UIScreen / the views
            patches::game_resized((int)e.x, (int)e.y);
            continue;
        case window::EvKeyDown:
        case window::EvKeyUp:
            // F2: a screenshot; held, a screen recording (as Java's F2; not a key of the game's). In a world only (playing,
            // or a screen over it: its HUD was drawn just now); its release always (pressed in the world)
            if (e.id == 0x71 /* VK_F2 */ && ready && !window::text_input_active()) {
                bool world = patches::in_world() || window::now() - g_hud_at.load() < 0.5;
                if (!(e.mods & 0x100) && (world || e.type == window::EvKeyUp)) window::shot_key(e.type == window::EvKeyDown);
                continue;
            }
            // F3 in the world: Java's debug screen (not a key of the game's)
            if (e.id == 0x72 /* VK_F3 */ && ready && patches::in_world() && !window::text_input_active()) {
                if (e.type == window::EvKeyDown && !(e.mods & 0x100)) g_debug_screen = !g_debug_screen;
                continue;
            }
            // keys go to the game unless a text field has them (Esc always closes the screen; Tab is the chat's
            // autocomplete, button.menu_autocomplete: the text field takes no tab)
            if (keys_to_game && ready && !(e.mods & 0x100) && (!window::text_input_active() || e.id == 0x1b || e.id == 0x09))
                patches::game_key(e.id, e.type == window::EvKeyDown);
            break;
        default: break;
        }
        out[m++] = e;
    }
    return m;
}
HLE_FUNC(emu_wait_events, void, (double seconds)) { window::wait(seconds); }
HLE_FUNC(emu_time, double, ()) { return window::now(); }
HLE_FUNC(emu_frame_interval, double, ()) {
    // While a phone is connected the game runs at 60 fps like on iOS: some touch gestures
    // count frames (the sneak button's double tap must come within ~24 frames, which is
    // 0.4 s at 60 fps but only 0.15 s at 165 fps), and the phone is sent at most 60 fps anyway.
    if (window::phone_connected()) return 1.0 / 60.0;
    // Max Framerate (Settings > Video): VSync (the monitor's rate, or controls.ini's max_fps), fixed rates, Unlimited
    static const int kRates[] = {-1, 30, 60, 75, 90, 120, 144, 165, 240, 0};
    int choice = vopts::get("ofMaxFps");
    int fps = choice > 0 && choice < 10 ? kRates[choice] : controls::max_fps();
    if (fps < 0) fps = window::refresh_rate();
    return fps > 0 ? 1.0 / fps : 0.0;
}
HLE_FUNC(emu_set_title, void, (const char* t)) { window::set_title(t); }
HLE_FUNC(emu_set_text_input, void, (int on)) { window::set_text_input(on != 0); }
HLE_FUNC(emu_message_box, int, (const char* title, const char* text, int buttons)) { return window::message_box(title, text, buttons); }

// [EAGLContext renderbufferStorage:fromDrawable:] - storage for the bound renderbuffer
HLE_FUNC(emu_gl_storage_from_drawable, int, (int w, int h)) {
    if (!p_glGetIntegerv || !p_glRenderbufferStorage) return 0;
    GLint rb = 0;
    p_glGetIntegerv(0x8CA7, &rb);  // GL_RENDERBUFFER_BINDING
    p_glRenderbufferStorage(0x8D41, 0x8058, w, h);  // GL_RENDERBUFFER, GL_RGBA8
    g_drawable_rb = (GLuint)rb;
    g_drawable_w = w;
    g_drawable_h = h;
    shaderpack::set_drawable((GLuint)rb, w, h);
    LOGI("drawable storage: renderbuffer %d %dx%d", rb, w, h);
    return 1;
}
// [EAGLContext presentRenderbuffer:]
HLE_FUNC(emu_gl_present, int, ()) {
    GLint rb = 0;
    if (p_glGetIntegerv) p_glGetIntegerv(0x8CA7, &rb);
    GLuint target = g_drawable_rb ? g_drawable_rb : (GLuint)rb;
    if (!target) return 0;
    shaderpack::before_present();
    window::present(target, g_drawable_w, g_drawable_h);
    count_frame();
    return 1;
}
