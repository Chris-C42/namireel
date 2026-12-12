// SPDX-License-Identifier: GPL-3.0-or-later
#include "harness.h"

#include <cmath>
#include <cstdlib>
#include <cstring>

#include <algorithm>

#include "model/fs.h"
#include "model/names.h"

namespace nrtest {

extern thread_local long tlAllocs;   // alloc_count.cpp

AllocCount::AllocCount() : start(tlAllocs) {}
long AllocCount::count() const { return tlAllocs - start; }

namespace {

// The tests make hundreds of apps; their closing log lines would bury the results.
const bool kQuietTimes = (AppCore::logTimes = false);

void removeTree(const std::string& dir) {
    std::vector<std::string> names;
    if (fs::listDir(dir, &names)) {
        for (const std::string& n : names) {
            const std::string p = fs::join(dir, n);
            if (fs::isDir(p)) removeTree(p);
            else fs::removeFile(p);
        }
    }
    fs::removeDir(dir);
}

}  // namespace

std::vector<std::string> newTapeNames(int n) {
    std::vector<std::string> shelf, made;
    for (int k = 0; k < n; ++k) {
        std::sort(shelf.begin(), shelf.end());   // as the folder is listed
        const uint32_t seed = nameSeed(shelf);
        std::string name;
        for (uint32_t i = 0; i < 256; ++i) {
            name = twoWordName(seed + i * 37u);
            if (std::find(shelf.begin(), shelf.end(), name) == shelf.end()) break;
        }
        made.push_back(name);
        shelf.push_back(name);
    }
    return made;
}

TempDir::TempDir() {
    char tmpl[] = "/tmp/nr_app_test_XXXXXX";
    const char* p = mkdtemp(tmpl);
    path = p ? p : "/tmp/nr_app_test_fallback";
    if (!p) fs::makeDirs(path);
}

TempDir::~TempDir() { removeTree(path); }

Driver::Driver(const std::string& dataDir, bool draw, const std::string& assetDir) : draw_(draw) {
    AppConfig cfg;
    cfg.dataDir = dataDir;
    cfg.assetDir = assetDir;
    app_.reset(new App(cfg));
}

Driver::Driver(const AppConfig& config, bool draw) : draw_(draw) { app_.reset(new App(config)); }

Driver::~Driver() {}

void Driver::destroy() { app_.reset(); }

void Driver::down(Btn b) {
    BtnEvent e;
    e.button = b;
    e.down = true;
    e.time = time_;
    pending_.push_back(e);
    held_ |= bit(b);
    pressed_ |= bit(b);
}

void Driver::up(Btn b) {
    BtnEvent e;
    e.button = b;
    e.down = false;
    e.time = time_;
    pending_.push_back(e);
    held_ &= ~bit(b);
    released_ |= bit(b);
}

void Driver::stick(bool right, float x, float y) {
    if (right) {
        rx_ = x;
        ry_ = y;
    } else {
        lx_ = x;
        ly_ = y;
    }
}

void Driver::slider(bool play) { play_ = play; }

void Driver::tap(Btn b, int n) {
    down(b);
    frames(n);
    up(b);
    frame();
}

void Driver::chord(Btn mod, Btn b) {
    down(mod);
    frame();
    tap(b);
    up(mod);
    frame();
}

void Driver::hold(Btn b, int n) {
    down(b);
    frames(n);
    up(b);
    frame();
}

void Driver::holdChord(Btn mod, Btn b, int n) {
    down(mod);
    frame();
    hold(b, n);
    up(mod);
    frame();
}

void Driver::frame() {
    InputFrame f;
    f.time = time_;
    f.dt = 1.f / 60.f;
    f.held = held_;
    f.pressed = pressed_;
    f.released = released_;
    f.lx = lx_;
    f.ly = ly_;
    f.rx = rx_;
    f.ry = ry_;
    f.play = play_;
    f.eventCount = 0;
    for (const BtnEvent& e : pending_)
        if (f.eventCount < InputFrame::kMaxEvents) f.events[f.eventCount++] = e;
    pending_.clear();
    pressed_ = released_ = 0;

    app_->input(f);
    {
        const AllocCount allocs;
        app_->update(1.0 / 60.0);
        updateAllocs = allocs.count();
    }
    if (draw_) {
        const AllocCount allocs;
        app_->draw(*target);
        drawAllocs = allocs.count();
    }
    const size_t at = audio_.size();
    audio_.resize(at + size_t(kFrameAudio) * 2, 0.f);
    app_->renderAudio(audio_.data() + at, kFrameAudio, nullptr);
    time_ += 1.0 / 60.0;
}

void Driver::frames(int n) {
    for (int i = 0; i < n; ++i) frame();
}

// ---- StatCanvas ----

void StatCanvas::point(float x, float y, bool first) {
    const float dx = x * st_.sx + st_.tx, dy = y * st_.sy + st_.ty;
    if (!open_ && !first) {   // a path that starts without moveTo
        ++subpaths_;
        open_ = true;
        first = true;
    }
    if (first) {
        sx_ = dx;
        sy_ = dy;
        subArea_ = 0.0;
        subPoints_ = 1;
    } else {
        if (++subPoints_ > 2) straight_ = false;
        subArea_ += double(px_) * double(dy) - double(dx) * double(py_);
        length_ += std::sqrt(double(dx - px_) * double(dx - px_) + double(dy - py_) * double(dy - py_));
    }
    px_ = dx;
    py_ = dy;
    ++points_;
    bx0_ = dx < bx0_ ? dx : bx0_;
    by0_ = dy < by0_ ? dy : by0_;
    bx1_ = dx > bx1_ ? dx : bx1_;
    by1_ = dy > by1_ ? dy : by1_;
}

void StatCanvas::closeSub() {
    if (!open_) return;
    if (subPoints_ != 2) straight_ = false;
    subArea_ += double(px_) * double(sy_) - double(sx_) * double(py_);
    area_ += std::fabs(subArea_) * 0.5;
    subArea_ = 0.0;
    open_ = false;
}

void StatCanvas::arc(float cx, float cy, float r, float a0, float a1, bool clockwise) {
    float d = a1 - a0;
    if (clockwise) {
        while (d < 0.f) d += 6.2831853f;
    } else {
        while (d > 0.f) d -= 6.2831853f;
    }
    const int n = 8;
    for (int i = 0; i <= n; ++i) {
        const float a = a0 + d * float(i) / float(n);
        point(cx + std::cos(a) * r, cy + std::sin(a) * r, false);
    }
}

void StatCanvas::ellipse(float cx, float cy, float rx, float ry) {
    closeSub();
    ++subpaths_;
    open_ = true;
    const int n = 16;
    for (int i = 0; i < n; ++i) {
        const float a = 6.2831853f * float(i) / float(n);
        point(cx + std::cos(a) * rx, cy + std::sin(a) * ry, i == 0);
    }
    closeSub();
}

// How much of the path's bounding box survives the clip.
double StatCanvas::clippedShare() const {
    if (bx1_ <= bx0_ || by1_ <= by0_) return 1.0;
    const float x0 = bx0_ > st_.cx0 ? bx0_ : st_.cx0, x1 = bx1_ < st_.cx1 ? bx1_ : st_.cx1;
    const float y0 = by0_ > st_.cy0 ? by0_ : st_.cy0, y1 = by1_ < st_.cy1 ? by1_ : st_.cy1;
    if (x1 <= x0 || y1 <= y0) return 0.0;
    return double(x1 - x0) * double(y1 - y0) / (double(bx1_ - bx0_) * double(by1_ - by0_));
}

void StatCanvas::addFill(bool opaque) {
    closeSub();
    ++total.fills;
    total.fillSubpaths += subpaths_;
    total.leanCalls += subpaths_ == 1 ? 1 : 2 * subpaths_ + 1;
    total.points += points_;
    const double a = area_ * clippedShare();
    if (opaque) total.opaqueArea += a;
    else total.clearArea += a;
}

void StatCanvas::stroke(Color c, float width, Cap, Join) {
    const bool wasOpen = open_;
    const double keep = subArea_;
    ++total.strokes;
    total.strokeSubpaths += subpaths_;
    total.leanCalls += (c.a * st_.alpha >= 0.999f || straight_) ? 1 : 3 * subpaths_;
    total.points += points_;
    // Width in canvas units plus the antialiasing fringe either side.
    const float s = (st_.sx + st_.sy) * 0.5f;
    double share = 1.0;
    if (bx1_ > bx0_ || by1_ > by0_) {
        // A line has no area of its own, so judge the clip by its box grown by the width.
        const float g = width * s * 0.5f + 1.f;
        const float x0 = (bx0_ - g) > st_.cx0 ? (bx0_ - g) : st_.cx0, x1 = (bx1_ + g) < st_.cx1 ? (bx1_ + g) : st_.cx1;
        const float y0 = (by0_ - g) > st_.cy0 ? (by0_ - g) : st_.cy0, y1 = (by1_ + g) < st_.cy1 ? (by1_ + g) : st_.cy1;
        const double whole = double(bx1_ - bx0_ + 2.f * g) * double(by1_ - by0_ + 2.f * g);
        share = (x1 > x0 && y1 > y0 && whole > 0.0) ? double(x1 - x0) * double(y1 - y0) / whole : 0.0;
    }
    total.strokeArea += length_ * double(width * s + 2.f) * share;
    open_ = wasOpen;
    subArea_ = keep;
}

// ---- measuring ----

double rms(const std::vector<float>& a, int64_t from, int64_t to) {
    const int64_t n = int64_t(a.size() / 2);
    from = from < 0 ? 0 : from;
    to = to > n ? n : to;
    if (to <= from) return 0.0;
    double sum = 0.0;
    for (int64_t i = from; i < to; ++i) {
        const double m = 0.5 * (double(a[size_t(i * 2)]) + double(a[size_t(i * 2 + 1)]));
        sum += m * m;
    }
    return std::sqrt(sum / double(to - from));
}

double peakAbs(const std::vector<float>& a, int64_t from, int64_t to) {
    const int64_t n = int64_t(a.size() / 2);
    from = from < 0 ? 0 : from;
    to = to > n ? n : to;
    double p = 0.0;
    for (int64_t i = from; i < to; ++i) {
        p = std::fmax(p, std::fabs(double(a[size_t(i * 2)])));
        p = std::fmax(p, std::fabs(double(a[size_t(i * 2 + 1)])));
    }
    return p;
}

int64_t firstAbove(const std::vector<float>& a, int64_t from, int64_t to, float threshold) {
    const int64_t n = int64_t(a.size() / 2);
    to = to > n ? n : to;
    for (int64_t i = from < 0 ? 0 : from; i < to; ++i)
        if (std::fabs(a[size_t(i * 2)]) > threshold || std::fabs(a[size_t(i * 2 + 1)]) > threshold) return i;
    return -1;
}

double pitchHz(const std::vector<float>& a, int64_t from, int64_t to) {
    const int64_t n = to - from;
    if (n < 4096 || to > int64_t(a.size() / 2)) return 0.0;
    std::vector<double> x((size_t)n);
    double mean = 0.0;
    for (int64_t i = 0; i < n; ++i) mean += x[(size_t)i] = a[size_t((from + i) * 2)];
    mean /= double(n);
    for (double& v : x) v -= mean;
    const int minLag = kSampleRate / 2000, maxLag = kSampleRate / 40;
    const int64_t w = n - maxLag - 1;   // the lags run to maxLag + 1, and i + lag must stay inside x
    if (w < 1024) return 0.0;
    std::vector<double> r((size_t)maxLag + 2, 0.0);
    double best = 0.0;
    for (int lag = minLag; lag <= maxLag + 1; ++lag) {
        double s = 0.0, e0 = 0.0, e1 = 0.0;
        for (int64_t i = 0; i < w; ++i) {
            s += x[(size_t)i] * x[(size_t)(i + lag)];
            e0 += x[(size_t)i] * x[(size_t)i];
            e1 += x[(size_t)(i + lag)] * x[(size_t)(i + lag)];
        }
        r[(size_t)lag] = (e0 > 0.0 && e1 > 0.0) ? s / std::sqrt(e0 * e1) : 0.0;
        if (lag <= maxLag && r[(size_t)lag] > best) best = r[(size_t)lag];
    }
    if (best < 0.5) return 0.0;
    // The first peak close to the best one: avoids picking a multiple of the period.
    for (int lag = minLag + 1; lag <= maxLag; ++lag) {
        const double v = r[(size_t)lag];
        if (v >= 0.9 * best && v >= r[(size_t)lag - 1] && v >= r[(size_t)lag + 1]) {
            const double y0 = r[(size_t)lag - 1], y1 = v, y2 = r[(size_t)lag + 1];
            const double den = y0 - 2.0 * y1 + y2;
            const double shift = den != 0.0 ? 0.5 * (y0 - y2) / den : 0.0;
            return double(kSampleRate) / (double(lag) + shift);
        }
    }
    return 0.0;
}

double midiHz(int note) { return 440.0 * std::pow(2.0, double(note - 69) / 12.0); }

double correlation(const std::vector<float>& a, int64_t fromA, const std::vector<float>& b, int64_t fromB,
                   int64_t frames) {
    double s = 0.0, ea = 0.0, eb = 0.0;
    for (int64_t i = 0; i < frames; ++i) {
        const size_t ia = size_t((fromA + i) * 2), ib = size_t((fromB + i) * 2);
        if (ia + 1 >= a.size() || ib + 1 >= b.size()) break;
        const double x = 0.5 * (double(a[ia]) + double(a[ia + 1]));
        const double y = 0.5 * (double(b[ib]) + double(b[ib + 1]));
        s += x * y;
        ea += x * x;
        eb += y * y;
    }
    return (ea > 0.0 && eb > 0.0) ? s / std::sqrt(ea * eb) : 0.0;
}

}  // namespace nrtest
