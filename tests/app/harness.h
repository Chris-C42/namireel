// SPDX-License-Identifier: GPL-3.0-or-later
// Drives a real App the way the scripted runner does: each frame is input, update(1/60),
// draw (into a canvas that draws nothing), then 800 frames of sound, which are kept.
#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "app/app_debug.h"
#include "gfx/canvas.h"

namespace nrtest {

using namespace nr;

// A Canvas that draws nothing. Text widths are a rough guess so layout code runs normally.
class NullCanvas : public Canvas {
public:
    void save() override { ++depth; }
    void restore() override { --depth; }
    void translate(float, float) override {}
    void rotate(float) override {}
    void scale(float, float) override {}
    void clip(float, float, float, float) override {}
    void resetClip() override {}
    void setAlpha(float) override {}
    void beginPath() override {}
    void moveTo(float, float) override {}
    void lineTo(float, float) override {}
    void quadTo(float, float, float, float) override {}
    void cubicTo(float, float, float, float, float, float) override {}
    void arc(float, float, float, float, float, bool) override {}
    void rect(float, float, float, float) override {}
    void roundedRect(float, float, float, float, float) override {}
    void circle(float, float, float) override {}
    void ellipse(float, float, float, float) override {}
    void closePath() override {}
    void hole() override {}
    void fill(Color) override { ++fills; }
    void fillLinear(float, float, float, float, Color, Color) override { ++fills; }
    void fillRadial(float, float, float, float, Color, Color) override { ++fills; }
    void stroke(Color, float, Cap, Join) override { ++strokes; }
    void text(float, float, const char* s, Font, float, Color, int, float) override {
        ++texts;
        lastText = s ? s : "";
    }
    float textWidth(const char* s, Font, float size, float spacing) override {
        float n = 0.f;
        for (const char* p = s; p && *p; ++p) n += 1.f;
        return n * (size * 0.55f + spacing);
    }
    int depth = 0;
    long fills = 0, strokes = 0, texts = 0;
    std::string lastText;
};

// A Canvas that draws nothing but counts what a frame asks for: calls by kind, path points,
// and the area its fills and strokes cover (after clipping, in canvas units squared), split
// into opaque and see-through. Rotations are ignored and curves are measured along their
// chords, so the areas are estimates, good to a few per cent for the app's drawings.
class StatCanvas : public Canvas {
public:
    struct Totals {
        long fills = 0, strokes = 0, texts = 0, measures = 0;
        long fillSubpaths = 0, strokeSubpaths = 0, points = 0, glyphs = 0, measuredGlyphs = 0;
        double opaqueArea = 0.0, clearArea = 0.0, strokeArea = 0.0;
        // Draw calls NanoVG makes by itself with antialiasing and stencil strokes on: two per
        // filled subpath, three per stroked one, one per text.
        long drawCalls() const { return 2 * fillSubpaths + 3 * strokeSubpaths + texts; }
        // An estimate of what the platform's canvas sends instead (platform/gl_canvas.cpp):
        // one per single-outline fill, one per opaque stroke or stroke of separate straight
        // segments, the full count for the rest.
        long leanCalls = 0;
    };
    Totals total;
    void reset() { total = Totals(); }

    void save() override { stack_.push_back(st_); }
    void restore() override {
        if (!stack_.empty()) {
            st_ = stack_.back();
            stack_.pop_back();
        }
    }
    void translate(float x, float y) override {
        st_.tx += x * st_.sx;
        st_.ty += y * st_.sy;
    }
    void rotate(float) override {}
    void scale(float sx, float sy) override {
        st_.sx *= sx;
        st_.sy *= sy;
    }
    void clip(float x, float y, float w, float h) override {
        const float x0 = x * st_.sx + st_.tx, y0 = y * st_.sy + st_.ty;
        const float x1 = x0 + w * st_.sx, y1 = y0 + h * st_.sy;
        st_.cx0 = x0 > st_.cx0 ? x0 : st_.cx0;
        st_.cy0 = y0 > st_.cy0 ? y0 : st_.cy0;
        st_.cx1 = x1 < st_.cx1 ? x1 : st_.cx1;
        st_.cy1 = y1 < st_.cy1 ? y1 : st_.cy1;
    }
    void resetClip() override {
        st_.cx0 = st_.cy0 = 0.f;
        st_.cx1 = kCanvasW;
        st_.cy1 = kCanvasH;
    }
    void setAlpha(float a) override { st_.alpha = a; }

    void beginPath() override {
        subpaths_ = 0;
        points_ = 0;
        subPoints_ = 0;
        straight_ = true;
        area_ = length_ = 0.0;
        bx0_ = by0_ = 1e30f;
        bx1_ = by1_ = -1e30f;
        open_ = false;
    }
    void moveTo(float x, float y) override {
        closeSub();
        ++subpaths_;
        open_ = true;
        point(x, y, true);
    }
    void lineTo(float x, float y) override { point(x, y, false); }
    void quadTo(float, float, float x, float y) override { point(x, y, false); }
    void cubicTo(float, float, float, float, float x, float y) override { point(x, y, false); }
    void arc(float cx, float cy, float r, float a0, float a1, bool) override;
    void rect(float x, float y, float w, float h) override {
        moveTo(x, y);
        lineTo(x + w, y);
        lineTo(x + w, y + h);
        lineTo(x, y + h);
        closePath();
    }
    void roundedRect(float x, float y, float w, float h, float) override { rect(x, y, w, h); }
    void circle(float cx, float cy, float r) override { ellipse(cx, cy, r, r); }
    void ellipse(float cx, float cy, float rx, float ry) override;
    void closePath() override { closeSub(); }
    void hole() override {}

    void fill(Color c) override { addFill(c.a * st_.alpha >= 0.999f); }
    void fillLinear(float, float, float, float, Color c0, Color c1) override {
        addFill(c0.a * st_.alpha >= 0.999f && c1.a * st_.alpha >= 0.999f);
    }
    void fillRadial(float, float, float, float, Color c0, Color c1) override {
        addFill(c0.a * st_.alpha >= 0.999f && c1.a * st_.alpha >= 0.999f);
    }
    void stroke(Color c, float width, Cap, Join) override;
    void text(float, float, const char* s, Font, float, Color, int, float) override {
        ++total.texts;
        for (const char* p = s; p && *p; ++p) ++total.glyphs;
    }
    float textWidth(const char* s, Font, float size, float spacing) override {
        ++total.measures;
        float n = 0.f;
        for (const char* p = s; p && *p; ++p) n += 1.f;
        total.measuredGlyphs += long(n);
        return n * (size * 0.55f + spacing);
    }

private:
    struct State {
        float tx = 0.f, ty = 0.f, sx = 1.f, sy = 1.f;
        float cx0 = 0.f, cy0 = 0.f, cx1 = kCanvasW, cy1 = kCanvasH;
        float alpha = 1.f;
    };
    void point(float x, float y, bool first);
    void closeSub();
    double clippedShare() const;
    void addFill(bool opaque);

    State st_;
    std::vector<State> stack_;
    int subpaths_ = 0;
    long points_ = 0;
    long subPoints_ = 0;                    // points in the subpath being built
    bool straight_ = true;                  // every subpath so far is one straight segment
    double area_ = 0.0, length_ = 0.0;      // of the path so far, in canvas units
    double subArea_ = 0.0;
    float bx0_ = 0.f, by0_ = 0.f, bx1_ = 0.f, by1_ = 0.f;
    float sx_ = 0.f, sy_ = 0.f, px_ = 0.f, py_ = 0.f;   // the subpath's start and the last point
    bool open_ = false;
};

// Heap allocations made by this thread since the object was made (alloc_count.cpp).
struct AllocCount {
    AllocCount();
    long count() const;
    long start;
};

// The names a fresh data folder gives its first `n` tapes, in the order they are made. New
// tapes are named by what is already on the shelf (TapeShelf::freeName in app/storage.h), so
// the names are the same on every run.
std::vector<std::string> newTapeNames(int n);

// A fresh folder under /tmp, removed with everything in it at the end.
struct TempDir {
    TempDir();
    ~TempDir();
    std::string path;
};

class Driver {
public:
    static constexpr int kFrameAudio = 800;   // kSampleRate / 60

    // assetDir: the shipped files (samples, patches); empty = none, as most tests want.
    explicit Driver(const std::string& dataDir, bool draw = true, const std::string& assetDir = "");
    // With a config of the test's own (the welcome and tips on, wave 9).
    explicit Driver(const AppConfig& config, bool draw = true);
    ~Driver();

    App& app() { return *app_; }
    AppCore& core() { return *debugCore(*app_); }
    Document& doc() { return core().doc(); }
    Studio& studio() { return core().studio(); }

    // Input for the next frame. Edges keep their order.
    void down(Btn b);
    void up(Btn b);
    void stick(bool right, float x, float y);
    void slider(bool play);
    // Press, hold for `frames` frames, release, and one more frame (as the script's tap).
    void tap(Btn b, int frames = 3);
    // Hold `mod`, tap b, release mod.
    void chord(Btn mod, Btn b);
    // Press and keep down past the half second a guarded action wants (ui/kit/hold.h), release,
    // and one more frame. The action happens while the button is still down.
    void hold(Btn b, int frames = 32);
    // Hold `mod`, hold b, release both.
    void holdChord(Btn mod, Btn b, int frames = 32);

    void frame();
    void frames(int n);
    void seconds(double s) { frames(int(s * 60.0 + 0.5)); }

    // Sound heard so far: interleaved stereo.
    const std::vector<float>& audio() const { return audio_; }
    int64_t heardFrames() const { return int64_t(audio_.size() / 2); }
    void destroy();   // destroys the App (saving nothing more than it does itself)

    NullCanvas canvas;
    Canvas* target = &canvas;      // where frame() draws; point it at a StatCanvas to count
    long updateAllocs = 0, drawAllocs = 0;   // heap allocations in the last frame's update and draw

private:
    std::unique_ptr<App> app_;
    std::vector<BtnEvent> pending_;
    uint32_t held_ = 0, pressed_ = 0, released_ = 0;
    float lx_ = 0.f, ly_ = 0.f, rx_ = 0.f, ry_ = 0.f;
    bool play_ = false;
    double time_ = 0.0;
    bool draw_ = true;
    std::vector<float> audio_;
};

// ---- measuring sound (interleaved stereo, frame ranges) ----

double rms(const std::vector<float>& a, int64_t from, int64_t to);
double peakAbs(const std::vector<float>& a, int64_t from, int64_t to);
// The first frame at or after `from` whose level is above `threshold`, or -1.
int64_t firstAbove(const std::vector<float>& a, int64_t from, int64_t to, float threshold);
// The pitch of the left channel over a stretch, by autocorrelation, in Hz (0 when unsure).
double pitchHz(const std::vector<float>& a, int64_t from, int64_t to);
double midiHz(int note);
// Normalised correlation of two equal stretches of mono-mixed sound.
double correlation(const std::vector<float>& a, int64_t fromA, const std::vector<float>& b, int64_t fromB,
                   int64_t frames);

}  // namespace nrtest
