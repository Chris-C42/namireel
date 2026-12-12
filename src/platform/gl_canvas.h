// SPDX-License-Identifier: GPL-3.0-or-later
// nr::Canvas drawn with NanoVG on OpenGL ES 2.
//
// Each frame the 1024 x 768 logical canvas is scaled uniformly into the framebuffer and
// centred; the bars left over are the background colour.
//
// NanoVG fills concave shapes with the stencil buffer. When the window's framebuffer has
// fewer than 8 stencil bits (or with forceFbo), the frame is drawn into an off-screen
// framebuffer that has a stencil attachment and then copied to the window.
//
// Details the Canvas interface leaves open, as this backend settles them:
//   - a font size is the em size in canvas units;
//   - setAlpha() sets the alpha of the current state (it replaces an earlier setAlpha and
//     is undone by restore());
//   - clip() rectangles follow the current transform.
#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "gfx/canvas.h"

struct NVGcontext;

namespace nr {
namespace plat {

// How the canvas draws. The defaults are the full-quality picture.
struct CanvasOptions {
    bool forceFbo = false;        // draw through the off-screen buffer even with a window stencil
    bool antialias = true;        // NanoVG's edge antialiasing (a blended fringe round every shape)
    bool stencilStrokes = true;   // NanoVG's stencil strokes (three passes per line instead of one)
    bool plainDraws = false;      // hand every shape to GL the way NanoVG does by itself: one draw
                                  // call or more per sub-path (see "fewer draw calls" in gl_canvas.cpp)
    bool timeCalls = false;       // also measure the time spent inside fills, strokes, and text
};

// What was drawn since resetStats(): calls by kind, for the log. The times stay 0 unless
// CanvasOptions::timeCalls is set.
struct CanvasStats {
    long fills = 0, strokes = 0, subpaths = 0, texts = 0, measures = 0;
    long drawCalls = 0;   // what the frame came to in GL draw calls; known once endFrame() has run
    double fillSeconds = 0.0, strokeSeconds = 0.0, textSeconds = 0.0, measureSeconds = 0.0;
};

class GlCanvas : public Canvas {
public:
    // Needs a current GLES 2 context. Loads the GL functions, starts NanoVG, and reads the
    // four Barlow weights from fontDir. Returns null and fills `error` on failure.
    static std::unique_ptr<GlCanvas> create(const std::string& fontDir, const CanvasOptions& options,
                                            std::string& error);
    ~GlCanvas() override;

    const CanvasStats& stats() const { return stats_; }
    void resetStats() { stats_ = CanvasStats(); }

    // fbWidth x fbHeight is the window's framebuffer in pixels.
    void beginFrame(int fbWidth, int fbHeight);
    // Finishes the frame in the window's back buffer (not yet swapped).
    void endFrame();

    bool usingFbo() const { return useFbo_; }
    // One line for the log: GL version, renderer, stencil bits, and which path is in use.
    const std::string& description() const { return description_; }

    // Copies the window's back buffer, as left by endFrame(), into rgb: w * h * 3 bytes,
    // top row first.
    bool readPixels(int w, int h, std::vector<uint8_t>& rgb);

    // --- Canvas ---
    void save() override;
    void restore() override;
    void translate(float x, float y) override;
    void rotate(float radians) override;
    void scale(float sx, float sy) override;
    void clip(float x, float y, float w, float h) override;
    void resetClip() override;
    void setAlpha(float a) override;

    void beginPath() override;
    void moveTo(float x, float y) override;
    void lineTo(float x, float y) override;
    void quadTo(float cx, float cy, float x, float y) override;
    void cubicTo(float c1x, float c1y, float c2x, float c2y, float x, float y) override;
    void arc(float cx, float cy, float r, float a0, float a1, bool clockwise) override;
    void rect(float x, float y, float w, float h) override;
    void roundedRect(float x, float y, float w, float h, float radius) override;
    void circle(float cx, float cy, float r) override;
    void ellipse(float cx, float cy, float rx, float ry) override;
    void closePath() override;
    void hole() override;

    void fill(Color c) override;
    void fillLinear(float x0, float y0, float x1, float y1, Color c0, Color c1) override;
    void fillRadial(float cx, float cy, float innerR, float outerR, Color inner, Color outer) override;
    void stroke(Color c, float width, Cap cap, Join join) override;

    void text(float x, float y, const char* utf8, Font font, float size, Color c,
              int align, float letterSpacing) override;
    float textWidth(const char* utf8, Font font, float size, float letterSpacing) override;

private:
    GlCanvas() {}
    bool init(const std::string& fontDir, const CanvasOptions& options, std::string& error);
    bool ensureFbo(int w, int h, std::string& error);
    void destroyFbo();
    bool buildBlitProgram(std::string& error);
    void blitToWindow();

    NVGcontext* vg_ = nullptr;
    int fonts_[4] = {-1, -1, -1, -1};
    std::vector<uint8_t> fontData_[4];   // NanoVG reads glyphs from these for as long as it lives

    bool useFbo_ = false;
    bool inFrame_ = false;
    bool timeCalls_ = false;
    CanvasStats stats_;
    int fbW_ = 0, fbH_ = 0;              // the window's framebuffer this frame
    std::string description_;

    // The off-screen path.
    unsigned fbo_ = 0, fboTex_ = 0, fboRb_ = 0;
    int fboW_ = 0, fboH_ = 0;
    const char* fboStencilKind_ = "";
    unsigned blitProgram_ = 0, blitVbo_ = 0;
    int blitTexLoc_ = -1;
};

}  // namespace plat
}  // namespace nr
