// SPDX-License-Identifier: GPL-3.0-or-later
#include "platform/gl_canvas.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include <SDL.h>

// The loader's header stands in for the system GLES2 headers and must come first.
#include <glad/gles2.h>

#include "nanovg.h"
#define NANOVG_GLES2_IMPLEMENTATION
#include "nanovg_gl.h"

#include "platform/files.h"

namespace nr {
namespace plat {

namespace {

const Color kBackground = rgb(0x0B0B0E);   // DESIGN.md section 8

// Stencil strokes keep translucent lines even where a stroke overlaps itself. They cost two
// extra passes per stroke; --no-stencil-strokes and --no-antialias turn the two flags off so
// the handheld's frame rate can be compared with and without them.
int nanoVgFlags(const CanvasOptions& o) {
    return (o.antialias ? NVG_ANTIALIAS : 0) | (o.stencilStrokes ? NVG_STENCIL_STROKES : 0);
}

// ---- fewer draw calls ----
//
// NanoVG hands GL one triangle fan or strip per sub-path: a ruler of forty ticks is forty draw
// calls, a filled shape is two (its body, then its antialiasing fringe), and with stencil
// strokes every line is drawn three times over. On a handheld's GPU the number of calls costs
// more than the pixels do. Two kinds of shape need none of that and go to GL as one list of
// triangles each, which paints the same pixels:
//   - a convex fill: its body and its fringe never overlap;
//   - an opaque stroke: where its triangles overlap they paint the same colour twice, which
//     is all the stencil passes would have prevented;
//   - a see-through stroke made only of straight segments that keep clear of each other (grid
//     lines, dashes): nothing overlaps, so there is nothing for the stencil to prevent.
// Other see-through strokes keep the stencil passes (they are what those are for) and shapes
// with hollows keep the stencil fill. --plain-draws turns all of this off for comparison.
struct DrawPath {
    bool lean = true;
    long drawCalls = 0;   // GL draw calls queued since the count was last reset
};
DrawPath gDraw;

// A strip as separate triangles, each facing the way GL takes it in the strip.
NVGvertex* stripToList(NVGvertex* dst, const NVGvertex* v, int n) {
    for (int i = 0; i + 2 < n; ++i) {
        dst[0] = v[(i & 1) ? i + 1 : i];
        dst[1] = v[(i & 1) ? i : i + 1];
        dst[2] = v[i + 2];
        dst += 3;
    }
    return dst;
}

NVGvertex* fanToList(NVGvertex* dst, const NVGvertex* v, int n) {
    for (int i = 1; i + 1 < n; ++i) {
        dst[0] = v[0];
        dst[1] = v[i];
        dst[2] = v[i + 1];
        dst += 3;
    }
    return dst;
}

int listSize(int n) { return n > 2 ? (n - 2) * 3 : 0; }

// True when every sub-path is a single straight segment and no two of their outlines' boxes
// touch. The boxes include the antialiasing fringe, so "apart" is apart to the last pixel.
bool straightAndApart(const NVGpath* paths, int npaths) {
    const int kMost = 128;
    if (npaths > kMost) return false;
    float box[kMost][4];
    for (int i = 0; i < npaths; ++i) {
        const NVGpath& p = paths[i];
        if (p.count != 2 || p.closed || p.nstroke <= 0) return false;
        float x0 = p.stroke[0].x, x1 = x0, y0 = p.stroke[0].y, y1 = y0;
        for (int k = 1; k < p.nstroke; ++k) {
            const NVGvertex& v = p.stroke[k];
            x0 = v.x < x0 ? v.x : x0;
            x1 = v.x > x1 ? v.x : x1;
            y0 = v.y < y0 ? v.y : y0;
            y1 = v.y > y1 ? v.y : y1;
        }
        for (int j = 0; j < i; ++j)
            if (x0 <= box[j][2] && x1 >= box[j][0] && y0 <= box[j][3] && y1 >= box[j][1]) return false;
        box[i][0] = x0;
        box[i][1] = y0;
        box[i][2] = x1;
        box[i][3] = y1;
    }
    return true;
}

// Queues `nverts` triangle-list vertices as one call painted the way a fill or stroke is.
// Returns where to write them, or null (with nothing queued) when memory ran out.
NVGvertex* queueTriangles(GLNVGcontext* gl, NVGpaint* paint, NVGcompositeOperationState op, NVGscissor* scissor,
                          float width, float fringe, int nverts) {
    GLNVGcall* call = glnvg__allocCall(gl);
    if (!call) return nullptr;
    call->type = GLNVG_TRIANGLES;
    call->image = paint->image;
    call->blendFunc = glnvg__blendCompositeOperation(op);
    call->triangleOffset = glnvg__allocVerts(gl, nverts);
    call->triangleCount = nverts;
    call->uniformOffset = call->triangleOffset == -1 ? -1 : glnvg__allocFragUniforms(gl, 1);
    if (call->uniformOffset == -1) {
        if (gl->ncalls > 0) gl->ncalls--;
        return nullptr;
    }
    glnvg__convertPaint(gl, nvg__fragUniformPtr(gl, call->uniformOffset), paint, scissor, width, fringe, -1.0f);
    ++gDraw.drawCalls;
    return &gl->verts[call->triangleOffset];
}

void renderFill(void* uptr, NVGpaint* paint, NVGcompositeOperationState op, NVGscissor* scissor, float fringe,
                const float* bounds, const NVGpath* paths, int npaths) {
    GLNVGcontext* gl = static_cast<GLNVGcontext*>(uptr);
    const bool convex = npaths == 1 && paths[0].convex;
    if (gDraw.lean && convex) {
        const int nverts = listSize(paths[0].nfill) + listSize(paths[0].nstroke);
        if (nverts == 0) return;
        NVGvertex* dst = queueTriangles(gl, paint, op, scissor, fringe, fringe, nverts);
        if (!dst) return;
        dst = fanToList(dst, paths[0].fill, paths[0].nfill);
        stripToList(dst, paths[0].stroke, paths[0].nstroke);
        return;
    }
    if (convex) gDraw.drawCalls += paths[0].nstroke > 0 ? 2 : 1;
    else gDraw.drawCalls += npaths * ((gl->flags & NVG_ANTIALIAS) ? 2 : 1) + 1;
    glnvg__renderFill(uptr, paint, op, scissor, fringe, bounds, paths, npaths);
}

void renderStroke(void* uptr, NVGpaint* paint, NVGcompositeOperationState op, NVGscissor* scissor, float fringe,
                  float strokeWidth, const NVGpath* paths, int npaths) {
    GLNVGcontext* gl = static_cast<GLNVGcontext*>(uptr);
    const bool stencil = (gl->flags & NVG_STENCIL_STROKES) != 0;
    const bool opaque = paint->image == 0 && paint->innerColor.a >= 0.999f && paint->outerColor.a >= 0.999f;
    if (gDraw.lean && (!stencil || opaque || straightAndApart(paths, npaths))) {
        int nverts = 0;
        for (int i = 0; i < npaths; ++i) nverts += listSize(paths[i].nstroke);
        if (nverts == 0) return;
        NVGvertex* dst = queueTriangles(gl, paint, op, scissor, strokeWidth, fringe, nverts);
        if (!dst) return;
        for (int i = 0; i < npaths; ++i) dst = stripToList(dst, paths[i].stroke, paths[i].nstroke);
        return;
    }
    gDraw.drawCalls += npaths * (stencil ? 3 : 1);
    glnvg__renderStroke(uptr, paint, op, scissor, fringe, strokeWidth, paths, npaths);
}

void renderTriangles(void* uptr, NVGpaint* paint, NVGcompositeOperationState op, NVGscissor* scissor,
                     const NVGvertex* verts, int nverts, float fringe) {
    ++gDraw.drawCalls;   // text: one call per run of glyphs
    glnvg__renderTriangles(uptr, paint, op, scissor, verts, nverts, fringe);
}

// Adds the time a canvas call took to one of the CanvasStats sums, when asked to.
struct CallTimer {
    CallTimer(bool on, double& sum) : sum_(on ? &sum : nullptr), start_(on ? SDL_GetPerformanceCounter() : 0) {}
    ~CallTimer() {
        if (sum_) *sum_ += double(SDL_GetPerformanceCounter() - start_) / double(SDL_GetPerformanceFrequency());
    }
    double* sum_;
    Uint64 start_;
};

const char* const kFontFiles[4] = {
    "Barlow-Light.ttf", "Barlow-Regular.ttf", "Barlow-Medium.ttf", "Barlow-SemiBold.ttf"};
const char* const kFontNames[4] = {"light", "regular", "medium", "semibold"};

GLADapiproc loadGlFunction(const char* name) {
    return reinterpret_cast<GLADapiproc>(SDL_GL_GetProcAddress(name));
}

NVGcolor nv(Color c) { return nvgRGBAf(c.r, c.g, c.b, c.a); }

int nvAlign(int a) {
    int n;
    if (a & AlignCenter) n = NVG_ALIGN_CENTER;
    else if (a & AlignRight) n = NVG_ALIGN_RIGHT;
    else n = NVG_ALIGN_LEFT;
    if (a & AlignTop) n |= NVG_ALIGN_TOP;
    else if (a & AlignMiddle) n |= NVG_ALIGN_MIDDLE;
    else if (a & AlignBottom) n |= NVG_ALIGN_BOTTOM;
    else n |= NVG_ALIGN_BASELINE;
    return n;
}

const char* glText(GLenum name) {
    const GLubyte* s = glGetString(name);
    return s ? reinterpret_cast<const char*>(s) : "?";
}

void drainGlErrors() {
    for (int i = 0; i < 16 && glGetError() != GL_NO_ERROR; ++i) {}
}

GLuint compileShader(GLenum type, const char* source, std::string& error) {
    GLuint sh = glCreateShader(type);
    glShaderSource(sh, 1, &source, nullptr);
    glCompileShader(sh);
    GLint ok = GL_FALSE;
    glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
    if (ok != GL_TRUE) {
        char log[512] = "";
        glGetShaderInfoLog(sh, sizeof(log), nullptr, log);
        error = std::string("copy shader did not compile: ") + log;
        glDeleteShader(sh);
        return 0;
    }
    return sh;
}

}  // namespace

std::unique_ptr<GlCanvas> GlCanvas::create(const std::string& fontDir, const CanvasOptions& options,
                                           std::string& error) {
    std::unique_ptr<GlCanvas> canvas(new GlCanvas());
    if (!canvas->init(fontDir, options, error)) return nullptr;
    return canvas;
}

bool GlCanvas::init(const std::string& fontDir, const CanvasOptions& options, std::string& error) {
    const bool forceFbo = options.forceFbo;
    timeCalls_ = options.timeCalls;
    if (!gladLoadGLES2(loadGlFunction)) {
        error = "could not load the OpenGL ES 2 functions";
        return false;
    }

    GLint windowStencil = 0;
    glGetIntegerv(GL_STENCIL_BITS, &windowStencil);
    drainGlErrors();
    useFbo_ = forceFbo || windowStencil < 8;

    vg_ = nvgCreateGLES2(nanoVgFlags(options));
    if (!vg_) {
        error = "NanoVG could not start (its shader did not compile?)";
        return false;
    }
    // Shapes go to GL through the functions above ("fewer draw calls").
    gDraw.lean = !options.plainDraws;
    NVGparams* params = nvgInternalParams(vg_);
    params->renderFill = renderFill;
    params->renderStroke = renderStroke;
    params->renderTriangles = renderTriangles;

    for (int i = 0; i < 4; ++i) {
        const std::string path = joinPath(fontDir, kFontFiles[i]);
        if (!readFile(path, fontData_[i]) || fontData_[i].empty()) {
            error = "could not read the font " + path;
            return false;
        }
        fonts_[i] = nvgCreateFontMem(vg_, kFontNames[i], fontData_[i].data(), int(fontData_[i].size()), 0);
        if (fonts_[i] < 0) {
            error = "could not use the font " + path;
            return false;
        }
    }

    if (useFbo_) {
        if (!buildBlitProgram(error)) return false;
        // Build it once now so a driver that cannot do it fails at start, not mid-frame.
        if (!ensureFbo(int(kCanvasW), int(kCanvasH), error)) return false;
    }

    char line[512];
    if (useFbo_) {
        std::snprintf(line, sizeof(line), "%s | %s | window stencil bits: %d | path: off-screen buffer (%s)%s",
                      glText(GL_VERSION), glText(GL_RENDERER), int(windowStencil), fboStencilKind_,
                      forceFbo ? ", forced" : "");
    } else {
        std::snprintf(line, sizeof(line), "%s | %s | window stencil bits: %d | path: direct",
                      glText(GL_VERSION), glText(GL_RENDERER), int(windowStencil));
    }
    description_ = line;
    // Only said when it differs from the usual picture, so the usual log line stays as it was.
    if (!options.antialias) description_ += " | antialias off";
    if (!options.stencilStrokes) description_ += " | stencil strokes off";
    if (options.plainDraws) description_ += " | plain draws";
    return true;
}

GlCanvas::~GlCanvas() {
    if (vg_) nvgDeleteGLES2(vg_);
    destroyFbo();
    if (blitProgram_) glDeleteProgram(blitProgram_);
    if (blitVbo_) glDeleteBuffers(1, &blitVbo_);
}

// --- the off-screen path ---

void GlCanvas::destroyFbo() {
    if (fbo_) glDeleteFramebuffers(1, &fbo_);
    if (fboTex_) glDeleteTextures(1, &fboTex_);
    if (fboRb_) glDeleteRenderbuffers(1, &fboRb_);
    fbo_ = fboTex_ = fboRb_ = 0;
    fboW_ = fboH_ = 0;
}

bool GlCanvas::ensureFbo(int w, int h, std::string& error) {
    if (fbo_ && w == fboW_ && h == fboH_) return true;
    destroyFbo();

    glGenTextures(1, &fboTex_);
    glBindTexture(GL_TEXTURE_2D, fboTex_);
    // Not a power of two: ES 2 allows that with clamping and no mipmaps.
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glBindTexture(GL_TEXTURE_2D, 0);

    glGenFramebuffers(1, &fbo_);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo_);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, fboTex_, 0);

    // A plain 8-bit stencil renderbuffer is core ES 2.
    glGenRenderbuffers(1, &fboRb_);
    glBindRenderbuffer(GL_RENDERBUFFER, fboRb_);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_STENCIL_INDEX8, w, h);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_STENCIL_ATTACHMENT, GL_RENDERBUFFER, fboRb_);
    fboStencilKind_ = "stencil8";
    GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);

    // Some drivers only take stencil packed together with depth.
    if (status != GL_FRAMEBUFFER_COMPLETE && GLAD_GL_OES_packed_depth_stencil) {
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_STENCIL_ATTACHMENT, GL_RENDERBUFFER, 0);
        glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8_OES, w, h);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, fboRb_);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_STENCIL_ATTACHMENT, GL_RENDERBUFFER, fboRb_);
        fboStencilKind_ = "depth24-stencil8";
        status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    }
    glBindRenderbuffer(GL_RENDERBUFFER, 0);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    drainGlErrors();

    if (status != GL_FRAMEBUFFER_COMPLETE) {
        char msg[128];
        std::snprintf(msg, sizeof(msg), "no usable off-screen buffer with a stencil (status 0x%04X, %dx%d)",
                      unsigned(status), w, h);
        error = msg;
        destroyFbo();
        return false;
    }
    fboW_ = w;
    fboH_ = h;
    return true;
}

bool GlCanvas::buildBlitProgram(std::string& error) {
    static const char* kVertex =
        "attribute vec2 aPos;\n"
        "varying vec2 vUv;\n"
        "void main() {\n"
        "    vUv = aPos * 0.5 + 0.5;\n"
        "    gl_Position = vec4(aPos, 0.0, 1.0);\n"
        "}\n";
    static const char* kFragment =
        "#ifdef GL_FRAGMENT_PRECISION_HIGH\n"
        "precision highp float;\n"
        "#else\n"
        "precision mediump float;\n"
        "#endif\n"
        "uniform sampler2D uTex;\n"
        "varying vec2 vUv;\n"
        "void main() {\n"
        "    gl_FragColor = vec4(texture2D(uTex, vUv).rgb, 1.0);\n"
        "}\n";

    GLuint vs = compileShader(GL_VERTEX_SHADER, kVertex, error);
    if (!vs) return false;
    GLuint fs = compileShader(GL_FRAGMENT_SHADER, kFragment, error);
    if (!fs) {
        glDeleteShader(vs);
        return false;
    }
    blitProgram_ = glCreateProgram();
    glAttachShader(blitProgram_, vs);
    glAttachShader(blitProgram_, fs);
    glBindAttribLocation(blitProgram_, 0, "aPos");
    glLinkProgram(blitProgram_);
    glDeleteShader(vs);
    glDeleteShader(fs);
    GLint ok = GL_FALSE;
    glGetProgramiv(blitProgram_, GL_LINK_STATUS, &ok);
    if (ok != GL_TRUE) {
        error = "copy shader did not link";
        return false;
    }
    blitTexLoc_ = glGetUniformLocation(blitProgram_, "uTex");

    static const GLfloat kQuad[8] = {-1.f, -1.f, 1.f, -1.f, -1.f, 1.f, 1.f, 1.f};
    glGenBuffers(1, &blitVbo_);
    glBindBuffer(GL_ARRAY_BUFFER, blitVbo_);
    glBufferData(GL_ARRAY_BUFFER, sizeof(kQuad), kQuad, GL_STATIC_DRAW);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    return true;
}

void GlCanvas::blitToWindow() {
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(0, 0, fbW_, fbH_);
    glDisable(GL_BLEND);
    glDisable(GL_STENCIL_TEST);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_DEPTH_TEST);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    // Nothing of the old back buffer is kept, which also spares a tile-based GPU a reload.
    glClearColor(kBackground.r, kBackground.g, kBackground.b, 1.f);
    glClear(GL_COLOR_BUFFER_BIT);

    glUseProgram(blitProgram_);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, fboTex_);
    glUniform1i(blitTexLoc_, 0);
    glBindBuffer(GL_ARRAY_BUFFER, blitVbo_);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, nullptr);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glDisableVertexAttribArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindTexture(GL_TEXTURE_2D, 0);
    glUseProgram(0);
}

// --- frames ---

void GlCanvas::beginFrame(int fbWidth, int fbHeight) {
    fbW_ = std::max(1, fbWidth);
    fbH_ = std::max(1, fbHeight);

    if (useFbo_) {
        std::string error;
        if (ensureFbo(fbW_, fbH_, error)) {
            glBindFramebuffer(GL_FRAMEBUFFER, fbo_);
        } else {
            // Out of memory for the new size, most likely. Draw straight to the window:
            // shapes that need the stencil will be wrong, but the app stays usable.
            std::fprintf(stderr, "namireel: %s\n", error.c_str());
            glBindFramebuffer(GL_FRAMEBUFFER, 0);
        }
    } else {
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
    }

    glDisable(GL_SCISSOR_TEST);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glStencilMask(0xFFFFFFFFu);
    glClearColor(kBackground.r, kBackground.g, kBackground.b, 1.f);
    glClearStencil(0);
    glClear(GL_COLOR_BUFFER_BIT | GL_STENCIL_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

    // Uniform scale, centred. Triangles are clipped to the viewport, so nothing drawn
    // outside the logical canvas reaches the bars.
    const float s = std::min(float(fbW_) / kCanvasW, float(fbH_) / kCanvasH);
    const int vw = std::max(1, int(std::lround(kCanvasW * s)));
    const int vh = std::max(1, int(std::lround(kCanvasH * s)));
    glViewport((fbW_ - vw) / 2, (fbH_ - vh) / 2, vw, vh);

    gDraw.drawCalls = 0;
    nvgBeginFrame(vg_, kCanvasW, kCanvasH, s);
    inFrame_ = true;
}

void GlCanvas::endFrame() {
    if (!inFrame_) return;
    stats_.drawCalls += gDraw.drawCalls;
    nvgEndFrame(vg_);
    inFrame_ = false;
    if (useFbo_ && fbo_) blitToWindow();
}

bool GlCanvas::readPixels(int w, int h, std::vector<uint8_t>& rgb) {
    if (w <= 0 || h <= 0) return false;
    std::vector<uint8_t> rgba(size_t(w) * size_t(h) * 4);
    drainGlErrors();
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
    glPixelStorei(GL_PACK_ALIGNMENT, 4);
    if (glGetError() != GL_NO_ERROR) return false;

    rgb.resize(size_t(w) * size_t(h) * 3);
    for (int y = 0; y < h; ++y) {
        const uint8_t* src = &rgba[size_t(h - 1 - y) * size_t(w) * 4];   // GL's first row is the bottom one
        uint8_t* dst = &rgb[size_t(y) * size_t(w) * 3];
        for (int x = 0; x < w; ++x) {
            dst[0] = src[0];
            dst[1] = src[1];
            dst[2] = src[2];
            src += 4;
            dst += 3;
        }
    }
    return true;
}

// --- Canvas: state ---

void GlCanvas::save() { nvgSave(vg_); }
void GlCanvas::restore() { nvgRestore(vg_); }
void GlCanvas::translate(float x, float y) { nvgTranslate(vg_, x, y); }
void GlCanvas::rotate(float radians) { nvgRotate(vg_, radians); }
void GlCanvas::scale(float sx, float sy) { nvgScale(vg_, sx, sy); }
void GlCanvas::clip(float x, float y, float w, float h) { nvgIntersectScissor(vg_, x, y, w, h); }
void GlCanvas::resetClip() { nvgResetScissor(vg_); }
void GlCanvas::setAlpha(float a) { nvgGlobalAlpha(vg_, a); }

// --- Canvas: paths ---

void GlCanvas::beginPath() { nvgBeginPath(vg_); }
void GlCanvas::moveTo(float x, float y) {
    ++stats_.subpaths;
    nvgMoveTo(vg_, x, y);
}
void GlCanvas::lineTo(float x, float y) { nvgLineTo(vg_, x, y); }
void GlCanvas::quadTo(float cx, float cy, float x, float y) { nvgQuadTo(vg_, cx, cy, x, y); }
void GlCanvas::cubicTo(float c1x, float c1y, float c2x, float c2y, float x, float y) {
    nvgBezierTo(vg_, c1x, c1y, c2x, c2y, x, y);
}
void GlCanvas::arc(float cx, float cy, float r, float a0, float a1, bool clockwise) {
    nvgArc(vg_, cx, cy, r, a0, a1, clockwise ? NVG_CW : NVG_CCW);
}
void GlCanvas::rect(float x, float y, float w, float h) {
    ++stats_.subpaths;
    nvgRect(vg_, x, y, w, h);
}
void GlCanvas::roundedRect(float x, float y, float w, float h, float radius) {
    ++stats_.subpaths;
    nvgRoundedRect(vg_, x, y, w, h, radius);
}
void GlCanvas::circle(float cx, float cy, float r) {
    ++stats_.subpaths;
    nvgCircle(vg_, cx, cy, r);
}
void GlCanvas::ellipse(float cx, float cy, float rx, float ry) {
    ++stats_.subpaths;
    nvgEllipse(vg_, cx, cy, rx, ry);
}
void GlCanvas::closePath() { nvgClosePath(vg_); }
void GlCanvas::hole() { nvgPathWinding(vg_, NVG_HOLE); }

void GlCanvas::fill(Color c) {
    ++stats_.fills;
    const CallTimer timer(timeCalls_, stats_.fillSeconds);
    nvgFillColor(vg_, nv(c));
    nvgFill(vg_);
}
void GlCanvas::fillLinear(float x0, float y0, float x1, float y1, Color c0, Color c1) {
    ++stats_.fills;
    const CallTimer timer(timeCalls_, stats_.fillSeconds);
    nvgFillPaint(vg_, nvgLinearGradient(vg_, x0, y0, x1, y1, nv(c0), nv(c1)));
    nvgFill(vg_);
}
void GlCanvas::fillRadial(float cx, float cy, float innerR, float outerR, Color inner, Color outer) {
    ++stats_.fills;
    const CallTimer timer(timeCalls_, stats_.fillSeconds);
    nvgFillPaint(vg_, nvgRadialGradient(vg_, cx, cy, innerR, outerR, nv(inner), nv(outer)));
    nvgFill(vg_);
}
void GlCanvas::stroke(Color c, float width, Cap cap, Join join) {
    ++stats_.strokes;
    const CallTimer timer(timeCalls_, stats_.strokeSeconds);
    nvgStrokeColor(vg_, nv(c));
    nvgStrokeWidth(vg_, width);
    nvgLineCap(vg_, cap == Cap::Round ? NVG_ROUND : (cap == Cap::Square ? NVG_SQUARE : NVG_BUTT));
    nvgLineJoin(vg_, join == Join::Round ? NVG_ROUND : (join == Join::Bevel ? NVG_BEVEL : NVG_MITER));
    nvgStroke(vg_);
}

// --- Canvas: text ---

void GlCanvas::text(float x, float y, const char* utf8, Font font, float size, Color c,
                    int align, float letterSpacing) {
    if (!utf8 || !*utf8) return;
    ++stats_.texts;
    const CallTimer timer(timeCalls_, stats_.textSeconds);
    nvgFontFaceId(vg_, fonts_[int(font) & 3]);
    nvgFontSize(vg_, size);
    nvgTextLetterSpacing(vg_, letterSpacing);
    nvgTextAlign(vg_, nvAlign(align));
    nvgFillColor(vg_, nv(c));
    nvgText(vg_, x, y, utf8, nullptr);
}

float GlCanvas::textWidth(const char* utf8, Font font, float size, float letterSpacing) {
    if (!utf8 || !*utf8) return 0.f;
    ++stats_.measures;
    const CallTimer timer(timeCalls_, stats_.measureSeconds);
    nvgFontFaceId(vg_, fonts_[int(font) & 3]);
    nvgFontSize(vg_, size);
    nvgTextLetterSpacing(vg_, letterSpacing);
    nvgTextAlign(vg_, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE);
    return nvgTextBounds(vg_, 0.f, 0.f, utf8, nullptr, nullptr);
}

}  // namespace plat
}  // namespace nr
