// SPDX-License-Identifier: GPL-3.0-or-later
// The TAPE room's picture: the machine, the ruler with its markers, the eight lanes under the
// playhead, the selection, and the ring of a hold. The room's controls are in tape_room.cpp.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "audio/machine.h"
#include "model/chord_follow.h"
#include "model/pattern.h"
#include "model/toy_clip.h"
#include "ui/kit/draw.h"
#include "ui/kit/hold.h"
#include "ui/rooms/pattern_tape.h"
#include "ui/rooms/tape_room.h"
#include "ui/rooms/toy_tape.h"
#include "ui/scene.h"

namespace nr {

namespace {

constexpr float kMachineH = 208.f;
constexpr float kRulerH = 24.f;
constexpr float kChordH = 24.f;       // the chord lane, above the first track
constexpr float kLaneH = 32.f;
constexpr float kGutter = 44.f;
constexpr float kTapeRight = 976.f;
constexpr float kBarLineGap = 50.f;  // bar lines and their numbers come no closer than this
constexpr float kTickGap = 12.f;     // ruler ticks come no closer than this

// Note ticks, gathered so that ticks which run into each other on one pitch go to the canvas
// as one line. Close up nothing merges; zoomed far out a busy clip comes to a few marks per
// row instead of one per note.
struct TickRows {
    bool on[128];
    float from[128], to[128];
    TickRows() { std::memset(on, 0, sizeof on); }

    template <typename Emit>
    void add(int row, float a, float b, Emit& emit) {
        row &= 127;
        if (on[row] && a <= to[row] + 0.25f) {
            if (b > to[row]) to[row] = b;
            return;
        }
        if (on[row]) emit(row, from[row], to[row]);
        on[row] = true;
        from[row] = a;
        to[row] = b;
    }
    template <typename Emit>
    void flush(Emit& emit) {
        for (int row = 0; row < 128; ++row) {
            if (on[row]) emit(row, from[row], to[row]);
            on[row] = false;
        }
    }
};

}  // namespace

void TapeRoom::drawLaneContent(Canvas& c, Studio& s, int track, float ly, double pos, double pxPerFrame, float cx,
                               float x0, float x1) {
    const Theme& t = theme();
    const Arrangement& a = s.arr();
    const TrackLane& lane = *a.tracks[(size_t)track];
    auto X = [&](double frame) { return float(double(cx) + (frame - pos) * pxPerFrame); };
    const float top = ly + 4.f, h = kLaneH - 8.f, mid = top + h * 0.5f;

    // Regions: solid tape with the outline of their sound.
    const Color regionFill = mix(t.body, t.neutral, 0.16f);
    const Color peakFill = mix(t.body, t.neutral, 0.55f);
    for (const Region& r : lane.regions) {
        float rx0 = X(double(r.start)), rx1 = X(double(r.start + r.length));
        if (rx1 < x0 || rx0 > x1) continue;
        // A hair narrower than its stretch of tape, so a cut between two pieces shows as a seam.
        const float inset = rx1 - rx0 >= 6.f ? 0.75f : 0.f;
        c.fillRoundedRect(rx0 + inset, top, rx1 - rx0 - 2.f * inset, h, rx1 - rx0 >= 6.f ? 3.f : 0.f, regionFill);
        const std::vector<uint8_t>& pk = s.peaks.peaks(s.doc.takes(), r.take);
        if (pk.empty()) continue;
        const float vx0 = rx0 > x0 ? rx0 : x0, vx1 = rx1 < x1 ? rx1 : x1;
        const int cols = int((vx1 - vx0) / 2.f) + 1;
        if (cols < 2) continue;
        std::vector<float>& upper = upper_;   // kept between frames: no allocation while drawing
        if (upper.size() < (size_t)cols) upper.resize((size_t)cols);
        for (int i = 0; i < cols; ++i) {
            const float px = vx0 + float(i) * 2.f;
            const double f0 = pos + double(px - cx) / pxPerFrame, f1 = f0 + 2.0 / pxPerFrame;
            int64_t a0 = int64_t(f0) - r.start, a1 = int64_t(f1) - r.start;
            if (r.reversed) {
                const int64_t ra = r.length - 1 - a1, rb = r.length - 1 - a0;
                a0 = ra;
                a1 = rb;
            }
            a0 += r.offset;
            a1 += r.offset;
            int64_t b0 = a0 / PeakCache::kBinFrames, b1 = a1 / PeakCache::kBinFrames;
            b0 = clamp<int64_t>(b0, 0, int64_t(pk.size()) - 1);
            b1 = clamp<int64_t>(b1, b0, int64_t(pk.size()) - 1);
            int m = 0;
            for (int64_t b = b0; b <= b1; ++b) m = pk[(size_t)b] > m ? pk[(size_t)b] : m;
            upper[(size_t)i] = float(m) / 255.f * std::fmin(r.gain, 1.5f) * (h * 0.5f - 2.f);
        }
        c.beginPath();
        c.moveTo(vx0, mid - upper[0]);
        for (int i = 1; i < cols; ++i) c.lineTo(vx0 + float(i) * 2.f, mid - upper[(size_t)i]);
        for (int i = cols - 1; i >= 0; --i) c.lineTo(vx0 + float(i) * 2.f, mid + upper[(size_t)i]);
        c.closePath();
        c.fill(peakFill);
    }

    // Clips: an outline with a tick for each note, placed by time and pitch.
    const bool pads = trackPlaysPads(s, track);
    for (const std::shared_ptr<const Clip>& cp : lane.clips) {
        const Clip& clip = *cp;
        const double fStart = double(ticksToFrames(clip.start, a.bpm));
        const double fEnd = double(ticksToFrames(clip.start + clip.length, a.bpm));
        const float cx0 = X(fStart), cx1 = X(fEnd);
        if (cx1 < x0 || cx0 > x1) continue;
        if (cx1 - cx0 < 6.f) {
            // Zoomed far out, a short clip is a sliver: mark where it is and leave it at that.
            c.fillRect(cx0, top, cx1 - cx0 > 1.5f ? cx1 - cx0 : 1.5f, h, mix(t.neutral, t.background, 0.25f));
            continue;
        }
        c.fillRoundedRect(cx0, top, cx1 - cx0, h, 4.f, t.background.alpha(0.55f));
        c.strokeRoundedRect(cx0 + 0.75f, top + 0.75f, cx1 - cx0 - 1.5f, h - 1.5f, 4.f, mix(t.neutral, t.background, 0.25f),
                            stroke::kHair);
        drawMoveOnTape(c, clip, a.bpm, pos, pxPerFrame, cx, std::max(x0, cx0), std::min(x1, cx1), top, h);
        if (isToy(clip)) {
            drawToyOnTape(c, cp, a, toyPads(s, track), pos, pxPerFrame, cx, std::max(x0, cx0), std::min(x1, cx1), top, h);
            continue;
        }
        if (isPattern(clip)) {
            drawPatternOnTape(c, a, clip, track, pads, pos, pxPerFrame, cx, x0, x1, top, h);   // its repeats shown
            continue;
        }
        if (clip.notes.empty()) continue;
        ClipFollower follow(a, clip, pads);   // a clip that follows the chords is drawn as it plays
        int lo = 127, hi = 0;
        for (const Note& n : clip.notes) {
            const int p = follow.pitch(n, clip.start + n.start);
            lo = p < lo ? p : lo;
            hi = p > hi ? p : hi;
        }
        const int span = hi - lo < 12 ? 12 : hi - lo;
        const int base = (lo + hi) / 2 - span / 2;
        // All of a clip's ticks go to the canvas as one stroke.
        bool any = false;
        auto emit = [&](int row, float a0, float a1) {
            const float ny = top + h - 5.f - float(row - base) / float(span) * (h - 10.f);
            if (!any) c.beginPath();
            any = true;
            c.moveTo(a0, ny);
            c.lineTo(a1, ny);
        };
        TickRows rows;
        for (const Note& n : clip.notes) {
            const double ns = double(ticksToFrames(clip.start + n.start, a.bpm));
            const double ne = double(ticksToFrames(clip.start + n.start + n.length, a.bpm));
            float nx0 = X(ns), nx1 = X(ne);
            if (nx1 < x0 || nx0 > x1) continue;
            if (nx1 < nx0 + 2.f) nx1 = nx0 + 2.f;
            if (nx1 > cx1 - 2.f) nx1 = cx1 - 2.f;
            rows.add(follow.pitch(n, clip.start + n.start), nx0 + 1.f, nx1, emit);
        }
        rows.flush(emit);
        if (any) c.stroke(t.neutral, 2.5f, Cap::Butt);
    }
}

// The ruler and the grid behind the lanes. Each kind of line is one stroke for the whole
// width. Bar lines thin out, and the ticks between them go from sixteenths to beats to bars,
// so that nothing is drawn closer together than it can be read.
void TapeRoom::drawRuler(Canvas& c, const Studio& s, double pos, double pxPerFrame, float cx, float x0, float x1,
                         float rulerY, float lanesY, float lanesBottom) {
    const Theme& t = theme();
    const Arrangement& a = s.arr();
    const double fpt = s.framesPerTick();
    const int64_t tpb = s.ticksPerBar();
    const double framesPerBar = double(tpb) * fpt;
    auto X = [&](double frame) { return float(double(cx) + (frame - pos) * pxPerFrame); };
    const double fLeft = pos - double(cx - x0) / pxPerFrame, fRight = pos + double(x1 - cx) / pxPerFrame;

    const float pxPerBar = float(framesPerBar * pxPerFrame);
    int64_t barStep = 1;
    while (pxPerBar * float(barStep) < kBarLineGap && barStep < 64) barStep *= 2;
    const int64_t beatTicks = int64_t(kPPQ) * 4 / (a.sigDen > 0 ? a.sigDen : 4);
    const float pxPerBeat = pxPerBar * float(beatTicks) / float(tpb);
    const bool beats = pxPerBeat >= kTickGap;
    const bool sixteenths = pxPerBeat / 4.f >= kTickGap && beatTicks % 4 == 0;
    const bool beatNumbers = pxPerBeat >= 100.f;

    int64_t firstBar = std::max<int64_t>(0, int64_t(std::floor(fLeft / framesPerBar)));
    firstBar -= firstBar % barStep;
    const int64_t lastBar = int64_t(std::ceil(fRight / framesPerBar));

    c.beginPath();
    for (int64_t b = firstBar; b <= lastBar; b += barStep) {
        const float bx = X(double(b) * framesPerBar);
        c.moveTo(bx, rulerY + 6.f);
        c.lineTo(bx, rulerY + kRulerH);
    }
    c.stroke(kit::dim(), stroke::kHair, Cap::Butt);
    c.beginPath();
    for (int64_t b = firstBar; b <= lastBar; b += barStep) {
        const float bx = X(double(b) * framesPerBar);
        c.moveTo(bx, lanesY);
        c.lineTo(bx, lanesBottom);
    }
    c.stroke(t.body.alpha(0.7f), 1.f, Cap::Butt);

    // The ticks between the bar lines: beats where there is room, else the bars passed over.
    bool any = false;
    for (int64_t b = firstBar; b <= lastBar; ++b) {
        if (beats) {
            for (int64_t k = 1; k < tpb / beatTicks; ++k) {
                const float tx = X((double(b) * double(tpb) + double(k * beatTicks)) * fpt);
                if (!any) c.beginPath();
                any = true;
                c.moveTo(tx, rulerY + kRulerH - 5.f);
                c.lineTo(tx, rulerY + kRulerH);
            }
        } else if (b % barStep != 0 && pxPerBar >= kTickGap) {
            const float tx = X(double(b) * framesPerBar);
            if (!any) c.beginPath();
            any = true;
            c.moveTo(tx, rulerY + kRulerH - 5.f);
            c.lineTo(tx, rulerY + kRulerH);
        }
    }
    if (any) c.stroke(t.body, stroke::kHair, Cap::Butt);
    if (sixteenths) {
        any = false;
        const int64_t step = beatTicks / 4;
        for (int64_t b = firstBar; b <= lastBar; ++b) {
            for (int64_t k = 1; k < tpb / step; ++k) {
                if (k % 4 == 0) continue;   // a beat: drawn above
                const float tx = X((double(b) * double(tpb) + double(k * step)) * fpt);
                if (tx < x0 - 2.f || tx > x1 + 2.f) continue;
                if (!any) c.beginPath();
                any = true;
                c.moveTo(tx, rulerY + kRulerH - 3.f);
                c.lineTo(tx, rulerY + kRulerH);
            }
        }
        if (any) c.stroke(t.body, 1.f, Cap::Butt);
    }

    for (int64_t b = firstBar; b <= lastBar; b += barStep) {
        const float bx = X(double(b) * framesPerBar);
        char buf[16];
        std::snprintf(buf, sizeof buf, "%d", int(b + 1));
        c.text(bx + 5.f, rulerY + 17.f, buf, Font::Medium, 11.f, kit::dim(), AlignLeft | AlignBaseline, 1.f);
    }
    if (beatNumbers) {
        // Close up, the beats are numbered too.
        for (int64_t b = firstBar; b <= lastBar; ++b) {
            for (int64_t k = 1; k < tpb / beatTicks; ++k) {
                const float tx = X((double(b) * double(tpb) + double(k * beatTicks)) * fpt);
                if (tx < x0 - 20.f || tx > x1) continue;
                char buf[16];
                std::snprintf(buf, sizeof buf, "%d", int(k + 1));
                c.text(tx + 5.f, rulerY + 17.f, buf, Font::Medium, 10.f, kit::faint(), AlignLeft | AlignBaseline, 1.f);
            }
        }
    }
}

void TapeRoom::draw(Canvas& c, Studio& s, int touched) {
    const Theme& t = theme();
    const Rect sc = layout::kScene;
    const Arrangement& a = s.arr();
    const double pos = s.tapePos();
    const bool moving = s.live.playing || s.live.scrubbing;

    // The machine.
    TapeMachineView v;
    v.area = Rect(sc.x, sc.y, sc.w, kMachineH);
    v.machineId = a.machine.c_str();
    v.positionFrames = pos;
    v.lengthFrames = double(kTapeFrames);
    v.rate = moving ? s.live.rate : 0.f;
    v.playing = s.live.playing;
    v.recording = s.rec.on;
    v.level[0] = s.live.masterPeak[0];
    v.level[1] = s.live.masterPeak[1];
    v.time = s.time;
    v.dt = s.dt;
    drawTapeMachine(c, v);

    // Geometry: the tape scrolls under a playhead fixed in the middle; the zoom says how many
    // bars show.
    const float rulerY = sc.y + kMachineH;
    const float chordY = rulerY + kRulerH;
    const float lanesY = chordY + kChordH;
    const float lanesBottom = lanesY + kLaneH * float(kTracks);
    const float x0 = kGutter, x1 = kTapeRight;
    const float cx = (x0 + x1) * 0.5f;
    const double fpt = s.framesPerTick();
    const int64_t tpb = s.ticksPerBar();
    const double framesPerBar = double(tpb) * fpt;
    const int bars = s.zoomBars > 0 ? s.zoomBars : kDefaultZoomBars;
    const double pxPerFrame = double(x1 - x0) / (double(bars) * framesPerBar);
    auto X = [&](double frame) { return float(double(cx) + (frame - pos) * pxPerFrame); };
    const double fLeft = pos - double(cx - x0) / pxPerFrame, fRight = pos + double(x1 - cx) / pxPerFrame;

    // Nothing has drawn below the machine yet (it is clipped to its own area), so the lanes
    // need no background of their own.
    c.line(0.f, rulerY, sc.w, rulerY, t.body, stroke::kHair, Cap::Butt);

    c.save();
    c.clip(x0, rulerY, x1 - x0, sc.bottom() - rulerY);

    // Off the ends of the tape: leader, drawn a shade lighter.
    if (fLeft < 0.0) c.fillRect(x0, rulerY + 1.f, X(0.0) - x0, lanesBottom - rulerY - 1.f, t.panel);
    if (fRight > double(kTapeFrames)) c.fillRect(X(double(kTapeFrames)), rulerY + 1.f, x1 - X(double(kTapeFrames)), lanesBottom - rulerY - 1.f, t.panel);

    // Focused lane.
    const int focus = s.focus();
    if (onLane_) c.fillRect(x0, chordY + 1.f, x1 - x0, kChordH - 1.f, kit::raised());
    else c.fillRect(x0, lanesY + kLaneH * float(focus) + 1.f, x1 - x0, kLaneH - 2.f, kit::raised());

    drawRuler(c, s, pos, pxPerFrame, cx, x0, x1, rulerY, chordY, lanesBottom);
    drawChordLane(c, s, pos, pxPerFrame, cx, x0, x1, chordY, kChordH);

    // The loop, across everything.
    if (a.loop) {
        const float lx0 = X(double(ticksToFrames(a.loopIn, a.bpm))), lx1 = X(double(ticksToFrames(a.loopOut, a.bpm)));
        if (lx1 > x0 - 8.f && lx0 < x1 + 8.f) {
            const Color g = hueColor(Hue::Green);
            c.fillRect(lx0, rulerY + 2.f, lx1 - lx0, kRulerH - 4.f, g.alpha(0.16f));
            c.fillRect(lx0, lanesY, lx1 - lx0, lanesBottom - lanesY, g.alpha(0.035f));
            c.line(lx0, rulerY + 2.f, lx0, lanesBottom, g.alpha(0.85f), stroke::kHair, Cap::Butt);
            c.line(lx1, rulerY + 2.f, lx1, lanesBottom, g.alpha(0.85f), stroke::kHair, Cap::Butt);
            // The corner marks, as far as the loop is wide enough to hold them.
            const float mark = std::fmin(7.f, (lx1 - lx0) * 0.5f);
            c.line(lx0, rulerY + 2.f, lx0 + mark, rulerY + 2.f, g, 2.f, Cap::Butt);
            c.line(lx1 - mark, rulerY + 2.f, lx1, rulerY + 2.f, g, 2.f, Cap::Butt);
        }
    }

    // The tracks.
    bool anySolo = false;
    for (const Strip& st : s.doc.project().strips) anySolo = anySolo || st.solo;
    for (int tr = 0; tr < kTracks; ++tr) {
        const float ly = lanesY + kLaneH * float(tr);
        const Strip& st = s.doc.project().strips[(size_t)tr];
        const bool quiet = st.mute || (anySolo && !st.solo);
        if (quiet) {
            c.save();
            c.setAlpha(0.35f);
        }
        drawLaneContent(c, s, tr, ly, pos, pxPerFrame, cx, x0, x1);
        if (quiet) c.restore();

        // A take being recorded: grows from where it began.
        if (s.rec.on && s.rec.track == tr && !s.rec.chordLane) {
            double from = double(s.rec.fromFrame);
            if (s.rec.loop && a.loop) {
                const double li = double(ticksToFrames(a.loopIn, a.bpm));
                if (pos < from || s.rec.passes > 0) from = li;
            }
            if (pos > from) {
                const float rx0 = X(from), rx1 = X(pos);
                c.fillRect(rx0, ly + 4.f, rx1 - rx0, kLaneH - 8.f, t.record.alpha(0.22f));
                c.line(rx0, ly + kLaneH - 4.f, rx1, ly + kLaneH - 4.f, t.record, 2.f, Cap::Butt);
            }
            // What has been played and not yet merged into a clip.
            if (!s.rec.notes.empty()) {
                int lo = 127, hi = 0;
                for (const Note& n : s.rec.notes) {
                    lo = n.pitch < lo ? n.pitch : lo;
                    hi = n.pitch > hi ? n.pitch : hi;
                }
                const int span = hi - lo < 12 ? 12 : hi - lo;
                const int base = (lo + hi) / 2 - span / 2;
                bool any = false;
                for (const Note& n : s.rec.notes) {
                    const float nx0 = X(double(ticksToFrames(n.start, a.bpm)));
                    float nx1 = X(double(ticksToFrames(int64_t(n.start) + n.length, a.bpm)));
                    if (nx1 < x0 || nx0 > x1) continue;
                    if (nx1 < nx0 + 2.f) nx1 = nx0 + 2.f;
                    const float ny = ly + kLaneH - 9.f - float(n.pitch - base) / float(span) * (kLaneH - 18.f);
                    if (!any) c.beginPath();
                    any = true;
                    c.moveTo(nx0 + 1.f, ny);
                    c.lineTo(nx1, ny);
                }
                if (any) c.stroke(t.neutral, 2.5f, Cap::Butt);
            }
        }
    }
    // The lines between the lanes, as one stroke.
    c.beginPath();
    for (int tr = 0; tr < kTracks; ++tr) {
        const float ly = lanesY + kLaneH * float(tr);
        c.moveTo(x0, ly);
        c.lineTo(x1, ly);
    }
    c.stroke(t.body.alpha(0.45f), 1.f, Cap::Butt);

    // The markers: a small flag on the ruler and a faint line down the lanes. Three strokes
    // for all of them, however many there are.
    if (!a.markers.empty()) {
        const double tickLeft = fLeft / fpt - 1.0, tickRight = fRight / fpt + 1.0;
        bool any = false;
        for (int pass = 0; pass < 3; ++pass) {
            any = false;
            for (int64_t m : a.markers) {
                if (double(m) < tickLeft || double(m) > tickRight) continue;
                const float mx = X(double(ticksToFrames(m, a.bpm)));
                if (!any) c.beginPath();
                any = true;
                if (pass == 0) {
                    c.moveTo(mx, lanesY);
                    c.lineTo(mx, lanesBottom);
                } else if (pass == 1) {
                    c.moveTo(mx, rulerY + 1.f);
                    c.lineTo(mx, rulerY + kRulerH);
                } else {
                    c.moveTo(mx, rulerY + 5.f);
                    c.lineTo(mx + 11.f, rulerY + 5.f);
                }
            }
            if (!any) break;
            if (pass == 0) c.stroke(kit::faint(), stroke::kHair, Cap::Butt);
            else if (pass == 1) c.stroke(t.neutral, 2.5f, Cap::Butt);
            else c.stroke(t.neutral, 8.f, Cap::Butt);
        }
    }

    // The selection: a pale band over its tracks with a bright edge, and its span on the
    // ruler. Neutral, not one of the four colours: no stick moves it.
    if (s.tapeSel.on) {
        const TapeSelection& sel = s.tapeSel;
        const float sx0 = std::fmax(X(double(sel.range.frameStart)), x0 - 4.f);
        const float sx1 = std::fmin(X(double(sel.range.frameEnd)), x1 + 4.f);
        if (sx1 > sx0) {
            const float sy0 = sel.chords ? chordY : lanesY + kLaneH * float(sel.trackFrom);
            const float sy1 = lanesY + kLaneH * float(sel.trackTo + 1);
            // While a punch is recording into it, it wears the record light.
            const Color edge = s.rec.on && s.rec.punch ? t.record : t.neutral;
            c.fillRect(sx0, sy0, sx1 - sx0, sy1 - sy0, t.neutral.alpha(0.17f));
            c.strokeRect(sx0 + 1.f, sy0 + 1.f, std::fmax(sx1 - sx0 - 2.f, 1.f), sy1 - sy0 - 2.f, edge, 2.f);
            c.fillRect(sx0, rulerY + kRulerH - 4.f, sx1 - sx0, 4.f, edge);
        }
    }
    c.restore();

    // The playhead: blue, since blue moves it.
    const Color blue = hueColor(Hue::Blue);
    c.line(cx, rulerY + 4.f, cx, lanesBottom, blue, touched == 0 ? stroke::kLine : 2.f, Cap::Butt);
    c.beginPath();
    c.moveTo(cx - 6.f, rulerY + 2.f);
    c.lineTo(cx + 6.f, rulerY + 2.f);
    c.lineTo(cx, rulerY + 9.f);
    c.closePath();
    c.fill(blue);

    // A hold in progress: the ring fills at the playhead on the focused lane.
    if (hold_.holding() != kNone) {
        float ry = onLane_ ? chordY + kChordH * 0.5f : lanesY + kLaneH * (float(focus) + 0.5f);
        if (ry < lanesY + 26.f) ry = lanesY + 26.f;
        if (ry > lanesBottom - 26.f) ry = lanesBottom - 26.f;
        kit::holdRing(c, cx + 34.f, ry, hold_.progress(s.time), holdLabel(hold_.holding()));
    }

    // The gutter: track numbers with mute and solo; the meters on the right.
    for (int tr = 0; tr < kTracks; ++tr) {
        const float ly = lanesY + kLaneH * float(tr);
        const float my = ly + kLaneH * 0.5f;
        const Strip& st = s.doc.project().strips[(size_t)tr];
        const bool f = tr == focus && !onLane_;
        if (f) c.fillRect(0.f, ly + 1.f, x0, kLaneH - 2.f, kit::raised());
        char buf[8];
        std::snprintf(buf, sizeof buf, "%d", tr + 1);
        c.text(16.f, my + 1.f, buf, f ? Font::SemiBold : Font::Medium, 15.f, f ? t.neutral : kit::dim(),
               AlignCenter | AlignMiddle);
        if (st.solo) c.text(34.f, my + 1.f, "S", Font::SemiBold, 10.f, t.neutral, AlignCenter | AlignMiddle);
        else if (st.mute) c.text(34.f, my + 1.f, "M", Font::SemiBold, 10.f, kit::dim(), AlignCenter | AlignMiddle);
        kit::vMeter(c, kTapeRight + 14.f, ly + 7.f, 12.f, kLaneH - 14.f, s.live.trackPeak[tr][0], s.live.trackPeak[tr][1]);
    }

    if (onLane_) c.fillRect(0.f, chordY + 1.f, x0, kChordH - 1.f, kit::raised());
    c.text(x0 * 0.5f, chordY + kChordH * 0.5f + 1.f, "chords", Font::Medium, 11.f, onLane_ ? t.neutral : kit::dim(),
           AlignCenter | AlignMiddle);

    // The caption says how much tape is showing whenever it is not the usual eight bars.
    char title[16], zoom[24] = "";
    if (onLane_) std::snprintf(title, sizeof title, "chords");
    else std::snprintf(title, sizeof title, "t%d", (focus & 7) + 1);
    if (bars != kDefaultZoomBars) std::snprintf(zoom, sizeof zoom, "%d %s", bars, bars == 1 ? "bar" : "bars");
    drawRoomCaption(c, "tape", title, zoom, 0, 1);
    // Under it, what is in hand and ready to be dropped. On its own line: the machine's
    // drawing begins not far to the right.
    const int pieces = clipboard_.pieces() + int(chordHand_.events.size());
    if (pieces > 0) {
        char note[40];
        std::snprintf(note, sizeof note, "in hand: %d %s", pieces, pieces == 1 ? "piece" : "pieces");
        kit::caps(c, sc.x + layout::kMargin, sc.y + 52.f, note, 12.f, kit::dim());
    }
    // Naming a new sample (Select + B): the keyboard over everything.
    if (naming_.isOpen()) naming_.draw(c, layout::kScene);
}

}  // namespace nr
