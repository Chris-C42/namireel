// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/sound/motion_record.h"

#include <cmath>
#include <utility>

#include "engines/mod/tiller.h"
#include "ui/kit/draw.h"
#include "ui/theme.h"

namespace nr {
namespace soundui {

namespace {

constexpr float kFirstPush = 0.12f;      // the stick must go this far to begin
constexpr double kSettle = 0.12;         // ... this long after the click, which rocks it
constexpr double kPointsPerBeat = 64.0;

int pointsFor(double beats) {
    const int n = (int)(beats * kPointsPerBeat);
    return n < 64 ? 64 : (n > kMotionMaxPoints ? kMotionMaxPoints : n);
}

int16_t toPoint(float v) { return (int16_t)std::lround(clamp(v, -1.f, 1.f) * (float)kMotionFull); }

}  // namespace

bool isTiller(const ModuleState& ms) { return ms.id == Tiller::moduleInfo().id; }

float MotionRecorder::progress() const { return phase_ == Phase::Recording ? clamp((float)done_, 0.f, 1.f) : 0.f; }

void MotionRecorder::click(Studio& s, int slot) {
    if (phase_ == Phase::Armed) {
        phase_ = Phase::Off;
        s.say("motion: not recorded");
        return;
    }
    if (phase_ == Phase::Recording) {
        finish(s);
        return;
    }
    track_ = s.focus();
    slot_ = slot;
    armedAt_ = s.time;
    phase_ = Phase::Armed;
}

void MotionRecorder::update(Studio& s, int slotShown) {
    if (settling_ && s.in.lx == 0.f && s.in.ly == 0.f) settling_ = false;
    if (phase_ == Phase::Off) return;
    const ModuleState& ms = moduleSlot(s.doc.project().sounds[(size_t)track_], slot_);
    if (!isTiller(ms)) {   // an undo or a patch took the source away
        phase_ = Phase::Off;
        return;
    }
    if (slotShown != slot_ || s.focus() != track_ || s.play) {
        letGo(s);
        return;
    }
    if (phase_ == Phase::Armed) {
        const float push = std::sqrt(s.in.lx * s.in.lx + s.in.ly * s.in.ly);
        if (s.isHeld(Btn::L3) || s.time - armedAt_ < kSettle || push < kFirstPush) return;
        begin(s);
        return;
    }
    capture(s);
}

void MotionRecorder::letGo(Studio& s) {
    if (phase_ == Phase::Recording) finish(s);
    phase_ = Phase::Off;
    settling_ = false;
}

void MotionRecorder::begin(Studio& s) {
    was_ = moduleSlot(s.doc.project().sounds[(size_t)track_], slot_);
    before_ = was_.motion;
    beats_ = Tiller::beatsOf(was_.params[Tiller::kLength]);
    byTape_ = s.live.playing && stepOf(was_.params[Tiller::kTrigger], Tiller::kTriggers) == 0;
    const int n = pointsFor(beats_);
    now_ = MotionState();
    now_.x.assign((size_t)n, 0);
    now_.y.assign((size_t)n, 0);
    // What is not reached keeps the gesture there was, at the new number of points.
    if (before_ && !before_->still()) {
        const int m = before_->points();
        for (int i = 0; i < n; ++i) {
            const size_t k = (size_t)((int64_t)i * m / n);
            now_.x[(size_t)i] = before_->x[k];
            now_.y[(size_t)i] = before_->y[k];
        }
    }
    done_ = 0.0;
    x_ = s.in.lx;
    y_ = s.in.ly;
    place_ = 0.0;
    if (byTape_) {
        const double loops = s.tapePos() / (s.framesPerTick() * double(kPPQ)) / beats_;
        place_ = loops - std::floor(loops);
    }
    phase_ = Phase::Recording;
    show(s, true);
}

void MotionRecorder::capture(Studio& s) {
    double step;
    const double bpm = s.arr().bpm;
    if (byTape_ && s.live.playing) {
        const double loops = s.tapePos() / (s.framesPerTick() * double(kPPQ)) / beats_;
        step = loops - std::floor(loops) - place_;
        // The short way round the loop's seam. A jump of the tape (its own loop, a locate) is a
        // new place, not a stretch the hand moved over.
        if (step > 0.5) step -= 1.0;
        if (step < -0.5) step += 1.0;
        const double usual = bpm / 60.0 * (double)s.dt / beats_;
        const float x0 = x_, y0 = y_;
        x_ = s.in.lx;
        y_ = s.in.ly;
        const bool jumped = std::fabs(step) > 8.0 * usual + 0.02;
        const double from = place_;
        place_ = from + step;
        place_ -= std::floor(place_);
        if (jumped) {
            write(place_, place_, x_, y_, x_, y_);
            done_ += usual;
        } else {
            write(from, from + step, x0, y0, x_, y_);
            done_ += std::fabs(step);
        }
    } else {
        // A still tape, or a gesture that belongs to the notes: the loop runs at the tempo.
        const double rate = byTape_ ? 1.0 : (s.live.playing ? std::fabs((double)s.doc.project().tapeRate) : 1.0);
        step = bpm / 60.0 * (double)s.dt / beats_ * rate;
        const float x0 = x_, y0 = y_;
        x_ = s.in.lx;
        y_ = s.in.ly;
        write(place_, place_ + step, x0, y0, x_, y_);
        place_ += step;
        place_ -= std::floor(place_);
        done_ += step;
    }
    if (done_ >= 1.0) finish(s);
    else show(s, true);
}

// The points from one place in the loop to another, on the straight line between the two hands.
void MotionRecorder::write(double from, double to, float x0, float y0, float x1, float y1) {
    const int n = now_.points();
    if (n < kMotionMinPoints) return;
    if (to < from) {
        std::swap(from, to);
        std::swap(x0, x1);
        std::swap(y0, y1);
    }
    const double a = from * n, b = to * n, span = b - a;
    const int64_t first = (int64_t)std::ceil(a - 1e-9), last = (int64_t)std::floor(b);
    for (int64_t k = first; k <= last && k < first + n; ++k) {
        const float t = span > 1e-9 ? clamp((float)(((double)k - a) / span), 0.f, 1.f) : 1.f;
        const size_t i = (size_t)(((k % n) + n) % n);
        now_.x[i] = toPoint(x0 + (x1 - x0) * t);
        now_.y[i] = toPoint(y0 + (y1 - y0) * t);
    }
}

// Puts the gesture so far in the sound, without a step in the history.
void MotionRecorder::show(Studio& s, bool live) {
    ModuleState ms = moduleSlot(s.doc.project().sounds[(size_t)track_], slot_);
    std::shared_ptr<MotionState> m = std::make_shared<MotionState>(now_);
    m->live = live;
    m->handX = live ? x_ : 0.f;
    m->handY = live ? y_ : 0.f;
    ms.motion = m;
    ms.params[Tiller::kStart] = 0.f;
    ms.params[Tiller::kWay] = 0.f;
    s.doc.setModule(track_, slot_, ms);
}

void MotionRecorder::finish(Studio& s) {
    phase_ = Phase::Off;
    settling_ = true;
    show(s, false);
    // One undo step, from the source as it was before the first push to what it is now. (The
    // depths and the other cells keep what they were set to meanwhile.)
    Sound after = s.doc.project().sounds[(size_t)track_];
    ModuleState back = moduleSlot(after, slot_);
    back.motion = before_;
    back.params[Tiller::kStart] = was_.params[Tiller::kStart];
    back.params[Tiller::kWay] = was_.params[Tiller::kWay];
    s.doc.setModule(track_, slot_, back);
    s.doc.setSound(track_, after, "motion");
    s.say("motion: recorded");
}

void drawMotionBanner(Canvas& c, const MotionRecorder& r, float x, float y) {
    const Theme& t = theme();
    const Rect a = layout::kScene;
    const float h = 64.f, top = a.bottom() - h;
    c.fillRect(a.x, top, a.w, h, t.panel.alpha(0.96f));
    c.line(a.x, top + 1.f, a.right(), top + 1.f, t.record, stroke::kLine, Cap::Butt);
    const float mid = top + h * 0.5f + 1.f;
    float at = a.x + layout::kMargin;
    const bool rec = r.phase() == MotionRecorder::Phase::Recording;
    if (rec) c.fillCircle(at + 9.f, mid, 9.f, t.record);
    else c.strokeCircle(at + 9.f, mid, 8.f, t.record, 2.5f);
    at += 36.f;
    kit::caps(c, at, mid + 7.f, rec ? "motion" : "push the left stick", 18.f, t.neutral);
    const float right = a.right() - layout::kMargin;
    kit::caps(c, right, mid + 6.f, rec ? "l3: stop here" : "l3: leave it", 14.f, t.neutral, AlignRight | AlignBaseline);
    if (!rec) return;
    // How far round the loop, and where the hand is.
    const float x0 = at + 110.f, x1 = right - 190.f;
    c.line(x0, mid, x1, mid, t.body, 4.f, Cap::Round);
    c.line(x0, mid, x0 + (x1 - x0) * r.progress(), mid, t.record, 4.f, Cap::Round);
    const float hx = x1 + 34.f;
    c.strokeCircle(hx, mid, 20.f, t.body, 2.f);
    c.fillCircle(hx + 14.f * clamp(x, -1.f, 1.f), mid - 14.f * clamp(y, -1.f, 1.f), 6.f, t.neutral);
}

}  // namespace soundui
}  // namespace nr
