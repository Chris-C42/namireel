// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/sound/record_panel.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "engines/inst/sample_library.h"
#include "ui/kit/draw.h"

namespace nr {

namespace {

constexpr float kGainRange = kMaxMicGainDb - kMinMicGainDb;
constexpr float kThresholdRange = kMaxMicThresholdDb - kMinMicThresholdDb;
constexpr float kDefaultThresholdDb = -30.f;
constexpr int64_t kTrimStep = kSampleRate / 100;   // the D-pad moves an edge 10 ms (100 ms up / down)
constexpr int kTakeColumns = 240;                  // the take's outline across the panel

// The meter's scale: -60..0 dBFS across its width.
float meterPos(float level) {
    if (!(level > 1e-6f)) return 0.f;
    return clamp((20.f * std::log10(level) + 60.f) / 60.f, 0.f, 1.f);
}
float meterPosDb(float db) { return clamp((db + 60.f) / 60.f, 0.f, 1.f); }

void dbText(float db, char* buf, size_t size) {
    const int v = (int)std::lround(db);
    if (v > 0) std::snprintf(buf, size, "+%d db", v);
    else std::snprintf(buf, size, "%d db", v);
}

void secondsText(int64_t frames, char* buf, size_t size) {
    std::snprintf(buf, size, "%.2f s", double(frames) / double(kSampleRate));
}

// Small capitals from text already in capitals: no string is made while drawing (kit::caps
// makes two for anything longer than fifteen characters).
void capsText(Canvas& c, float x, float y, const char* upper, float size, Color col, int align = AlignLeft | AlignBaseline) {
    c.text(x, y, upper, Font::Medium, size, col, align, size >= 16.f ? type::kLabelSpacing : 1.5f);
}

}  // namespace

// ---- the cells ----

std::string RecordCells::pageName(const Studio& s, int) const { return trimming(s) ? "the take" : "microphone"; }

CellInfo RecordCells::cell(const Studio& s, int, int row, int hue) const {
    CellInfo c;
    if (row != 0) return c;
    if (trimming(s)) {
        switch (hue) {
        case 0: c.name = "in"; break;
        case 2: c.name = "out"; break;
        case 3: c.name = "normalise"; c.steps = 2; break;
        default: break;
        }
        return c;
    }
    switch (hue) {
    case 0: c.name = "gain"; break;
    case 1:
        c.name = "threshold";
        c.inactive = !s.prefs.micOnSound;   // it only matters when a recording starts on sound
        break;
    case 2: c.name = "start"; c.steps = 2; break;
    default: c.name = "normalise"; c.steps = 2; break;
    }
    return c;
}

float RecordCells::norm(const Studio& s, int, int row, int hue) const {
    if (row != 0) return 0.f;
    if (trimming(s)) {
        StudioHost::MicTakeView v;
        if (!s.host.micTake(&v) || v.frames <= 0) return 0.f;
        if (hue == 0) return float(v.from) / float(v.frames);
        if (hue == 2) return float(v.to) / float(v.frames);
        return hue == 3 && s.prefs.micNormalise ? 1.f : 0.f;
    }
    switch (hue) {
    case 0: return (s.prefs.micGainDb - kMinMicGainDb) / kGainRange;
    case 1: return (s.prefs.micThresholdDb - kMinMicThresholdDb) / kThresholdRange;
    case 2: return s.prefs.micOnSound ? 1.f : 0.f;
    default: return s.prefs.micNormalise ? 1.f : 0.f;
    }
}

std::string RecordCells::text(const Studio& s, int, int row, int hue) const {
    if (row != 0) return "";
    char buf[32];
    if (trimming(s)) {
        StudioHost::MicTakeView v;
        if (!s.host.micTake(&v)) return "";
        if (hue == 0 || hue == 2) {
            secondsText(hue == 0 ? v.from : v.to, buf, sizeof buf);
            return buf;
        }
        return hue == 3 ? (s.prefs.micNormalise ? "on" : "off") : "";
    }
    switch (hue) {
    case 0: dbText(s.prefs.micGainDb, buf, sizeof buf); return buf;
    case 1: dbText(s.prefs.micThresholdDb, buf, sizeof buf); return buf;
    case 2: return s.prefs.micOnSound ? "on sound" : "at once";
    default: return s.prefs.micNormalise ? "on" : "off";
    }
}

bool RecordCells::setGain(Studio& s, float db) {
    db = clamp(db, kMinMicGainDb, kMaxMicGainDb);
    if (db == s.prefs.micGainDb) return false;
    s.prefs.micGainDb = db;
    s.host.prefsChanged();
    return true;
}

bool RecordCells::setThreshold(Studio& s, float db) {
    db = clamp(db, kMinMicThresholdDb, kMaxMicThresholdDb);
    if (db == s.prefs.micThresholdDb) return false;
    s.prefs.micThresholdDb = db;
    s.host.prefsChanged();
    return true;
}

bool RecordCells::setTrim(Studio& s, bool end, int64_t frame) {
    StudioHost::MicTakeView v;
    if (!s.host.micTake(&v)) return false;
    if (end) s.host.setMicTrim(v.from, frame);
    else s.host.setMicTrim(frame, v.to);
    StudioHost::MicTakeView w;
    s.host.micTake(&w);
    return w.from != v.from || w.to != v.to;
}

bool RecordCells::nudge(Studio& s, int, int row, int hue, float delta) {
    if (row != 0) return false;
    if (trimming(s)) {
        StudioHost::MicTakeView v;
        if (!s.host.micTake(&v) || (hue != 0 && hue != 2)) return false;
        const int64_t move = (int64_t)std::lround(double(delta) * double(v.frames));
        if (move == 0) return false;
        return setTrim(s, hue == 2, (hue == 2 ? v.to : v.from) + move);
    }
    if (hue == 0) return setGain(s, s.prefs.micGainDb + delta * kGainRange);
    if (hue == 1) return setThreshold(s, s.prefs.micThresholdDb + delta * kThresholdRange);
    return false;
}

bool RecordCells::step(Studio& s, int, int row, int hue, int steps) {
    if (row != 0 || steps == 0) return false;
    const bool on = steps > 0;
    if (trimming(s)) {
        if (hue == 0 || hue == 2) {
            StudioHost::MicTakeView v;
            if (!s.host.micTake(&v)) return false;
            return setTrim(s, hue == 2, (hue == 2 ? v.to : v.from) + kTrimStep * steps);
        }
        if (hue != 3 || s.prefs.micNormalise == on) return false;
        s.prefs.micNormalise = on;
        s.host.prefsChanged();
        return true;
    }
    switch (hue) {
    case 0: return setGain(s, std::round(s.prefs.micGainDb) + float(steps));
    case 1: return setThreshold(s, std::round(s.prefs.micThresholdDb) + float(steps));
    case 2:
        if (s.prefs.micOnSound == on) return false;
        s.prefs.micOnSound = on;
        s.host.prefsChanged();
        return true;
    default:
        if (s.prefs.micNormalise == on) return false;
        s.prefs.micNormalise = on;
        s.host.prefsChanged();
        return true;
    }
}

bool RecordCells::reset(Studio& s, int, int row, int hue) {
    if (row != 0) return false;
    if (trimming(s)) {
        StudioHost::MicTakeView v;
        if (!s.host.micTake(&v)) return false;
        if (hue == 0) return setTrim(s, false, 0);
        if (hue == 2) return setTrim(s, true, v.frames);
        return hue == 3 && step(s, 0, 0, 3, 1);
    }
    switch (hue) {
    case 0: return setGain(s, 0.f);
    case 1: return setThreshold(s, kDefaultThresholdDb);
    case 2: return step(s, 0, 0, 2, -1);
    default: return step(s, 0, 0, 3, 1);
    }
}

// ---- the panel ----

bool RecordPanel::open(Studio& s) {
    if (!s.host.listen(true)) return false;   // "no microphone", said by the host
    open_ = true;
    kept_ = false;
    for (bool& t : taken_) t = false;
    return true;
}

void RecordPanel::close(Studio& s, bool keep) {
    if (!open_) return;
    if (naming_.isOpen()) {
        if (!keep || (!s.host.keepSample(naming_.text()) && !s.host.keepSample(offered_))) s.host.dropSample();
        naming_.close();
    } else if (keep && s.host.micState() == 4 && s.host.keepMicTake()) {
        // Leaving with a take kept it, as leaving while naming does: under the name offered.
        if (!s.host.keepSample(s.host.offeredSampleName())) s.host.dropSample();
    }
    if (s.host.micState() == 2) s.host.recordMic(false);
    if (s.host.micState() == 3) s.host.recordMic(false);
    if (s.host.micState() == 4) s.host.dropMicTake();
    s.host.listen(false);
    open_ = false;
}

bool RecordPanel::button(Studio& s, const BtnEvent& e) {
    const Btn b = e.button;
    if (naming_.isOpen()) {
        switch (naming_.button(b, e.down, s.time)) {
        case kit::Keyboard::Result::Done:
            if (s.host.keepSample(naming_.text())) {
                naming_.close();
                close(s, true);
                kept_ = true;   // the new sample is the sampler's now
            }
            break;
        case kit::Keyboard::Result::Cancelled:
            // Not this name: back to the take.
            s.host.dropSample();
            naming_.close();
            break;
        default: break;
        }
        return true;
    }
    // The cells' buttons go on to the Desk: the D-pad steps the last one touched, Y and X touch
    // theirs, and with Select held any colour resets its cell.
    const bool dpad = b == Btn::Up || b == Btn::Down || b == Btn::Left || b == Btn::Right;
    if (!taken_[(int)b] && (dpad || b == Btn::Y || b == Btn::X || b == Btn::Select ||
                            (s.isHeld(Btn::Select) && (b == Btn::A || b == Btn::B))))
        return false;
    if (!e.down) {
        taken_[(int)b] = false;
        return true;
    }
    taken_[(int)b] = true;
    const int state = s.host.micState();
    switch (b) {
    case Btn::A:
        if (state == 4) s.host.auditionMicTake();
        else if (state == 2) s.host.recordMic(false);
        else s.host.recordMic(true);
        break;
    case Btn::B:
        if (state == 4) {
            s.host.dropMicTake();
        } else if (state == 3) {
            s.host.recordMic(false);
        } else if (state == 2) {
            s.host.recordMic(false);
            s.host.dropMicTake();
            s.say("recording let go");
        } else {
            close(s, false);
        }
        break;
    case Btn::R1:
        if (state == 4) s.host.keepMicTake();   // the keyboard comes up next frame
        break;
    case Btn::L1:
        if (state == 4) s.host.dropMicTake();
        break;
    default: break;
    }
    return true;
}

void RecordPanel::update(Studio& s) {
    if (!open_) return;
    if (naming_.isOpen()) {
        naming_.update(s.time);
        return;
    }
    // A take kept with R1 is named on the keyboard.
    if (s.host.micState() == 4 && s.host.makingSample()) {
        offered_ = s.host.offeredSampleName();
        naming_.open("name the recording", offered_);
        return;
    }
    if (s.host.micState() == 0) open_ = false;   // the device went away
}

void RecordPanel::hints(const Studio& s, std::vector<kit::Hint>& out) const {
    if (naming_.isOpen()) {
        naming_.hints(out);
        return;
    }
    const int state = s.host.micState();
    switch (state) {
    case 4: {
        const bool hearing = s.host.auditioning() == StudioHost::kAuditionTake;
        out.push_back(kit::capHint("A", hearing ? "stop" : "hear", hearing));
        out.push_back(kit::capHint("R1", "keep"));
        out.push_back(kit::capHint("L1", "let go"));
        out.push_back(kit::stickHint(0.f, 0.f, "in / out"));
        out.push_back(kit::dpadHint(kit::kArmLeft | kit::kArmRight, "10 ms"));
        break;
    }
    case 3:
        out.push_back(kit::capHint("A", "record now"));
        out.push_back(kit::capHint("B", "stop waiting"));
        break;
    case 2:
        out.push_back(kit::capHint("A", "stop", true));
        out.push_back(kit::capHint("B", "let go"));
        break;
    default:
        out.push_back(kit::capHint("A", s.prefs.micOnSound ? "wait for sound" : "record"));
        out.push_back(kit::capHint("B", "close"));
        out.push_back(kit::dpadHint(kit::kArmLeft | kit::kArmRight, "step"));
        break;
    }
}

void RecordPanel::draw(Canvas& c, const Studio& s) const {
    if (!open_) return;
    const Theme& t = theme();
    const Rect a = layout::kScene;
    const float w = 640.f, h = 330.f, x = a.cx() - w * 0.5f, y = a.y + 60.f;
    c.fillRect(a.x, a.y, a.w, a.h, t.background.alpha(0.6f));
    c.fillRoundedRect(x, y, w, h, 14.f, t.panel);
    c.strokeRoundedRect(x + 0.75f, y + 0.75f, w - 1.5f, h - 1.5f, 14.f, t.body, stroke::kHair);
    if (s.host.micState() == 4) drawTake(c, s, x, y, w);
    else drawInput(c, s, x, y, w);
    if (naming_.isOpen()) naming_.draw(c, layout::kScene);
}

// Listening, waiting, recording: the meter with the gain, the clip mark, and the threshold on it.
void RecordPanel::drawInput(Canvas& c, const Studio& s, float x, float y, float w) const {
    const Theme& t = theme();
    const int state = s.host.micState();
    const char* title = state == 2 ? "RECORDING" : (state == 3 ? "WAITING FOR SOUND" : "MICROPHONE");
    const float pulse = 0.5f + 0.5f * std::sin(float(s.time) * 6.f);
    capsText(c, x + 28.f, y + 40.f, title, 14.f, state == 2 ? t.record : (state == 3 ? t.neutral : kit::dim()));
    if (state == 2) c.fillCircle(x + w - 40.f, y + 34.f, 9.f, t.record);
    else if (state == 3) c.strokeCircle(x + w - 40.f, y + 34.f, 8.f, t.record.alpha(0.4f + 0.6f * pulse), 2.f);

    // The meter, -60 to 0 dBFS: what is heard after the gain, the part the gain added in its
    // colour; under it, a thin bar of what comes in before the gain.
    const float mx = x + 28.f, my = y + 84.f, mw = w - 56.f, mh = 28.f;
    const float raw = meterPos(s.host.micInputLevel()), now = meterPos(s.host.micLevel());
    c.fillRoundedRect(mx, my, mw, mh, 6.f, t.background);
    c.fillRoundedRect(mx, my, std::fmax(mw * now, 2.f), mh, 6.f, t.neutral.alpha(0.85f));
    if (now > raw + 0.004f) c.fillRect(mx + mw * raw, my + 4.f, mw * (now - raw), mh - 8.f, hueColor(0));
    c.fillRoundedRect(mx, my + mh + 5.f, std::fmax(mw * raw, 2.f), 4.f, 2.f, kit::faint());
    // The top decibel: full scale. It lights while the gain clips what comes in.
    const float clipX = mx + mw * (59.f / 60.f);
    const bool clipping = s.host.micClipping();
    c.fillRect(clipX, my, mx + mw - clipX, mh, clipping ? t.record : t.record.alpha(0.3f));
    if (clipping) kit::caps(c, mx + mw, my - 8.f, "clip", 12.f, t.record, AlignRight | AlignBaseline);
    // The threshold, where a recording that starts on sound starts.
    const float tx = mx + mw * meterPosDb(s.prefs.micThresholdDb);
    const Color thr = s.prefs.micOnSound ? hueColor(1) : hueDim(1);
    c.line(tx, my - 6.f, tx, my + mh + 6.f, thr, stroke::kLine, Cap::Butt);
    for (int k = 1; k < 5; ++k) {
        const float kx = mx + mw * float(k) / 5.f;
        c.line(kx, my + mh + 12.f, kx, my + mh + 18.f, kit::faint(), stroke::kHair, Cap::Butt);
    }
    kit::caps(c, mx, my + mh + 34.f, "-60 db", 11.f, kit::faint());
    kit::caps(c, mx + mw, my + mh + 34.f, "0 db", 11.f, kit::faint(), AlignRight | AlignBaseline);

    // How long, against the most a sample may be.
    const double secs = s.host.micSeconds();
    char buf[32];
    if (state == 3) {
        capsText(c, x + 28.f, y + 214.f, "A SOUND PAST THE GREEN LINE STARTS IT", 14.f, t.neutral.alpha(0.5f + 0.5f * pulse));
    } else {
        std::snprintf(buf, sizeof buf, "%.1f s of %d", secs, int(kMaxSampleSeconds));
        c.text(x + 28.f, y + 214.f, buf, Font::Light, 34.f, state == 2 ? t.neutral : kit::dim());
    }
    const float bw = w - 56.f;
    c.fillRect(x + 28.f, y + 232.f, bw, 3.f, t.body);
    c.fillRect(x + 28.f, y + 232.f, bw * clamp(float(secs / kMaxSampleSeconds), 0.f, 1.f), 3.f, t.record);
    // (What A and B do is in the hint bar.)
}

// The take: its outline, the stretch kept between the blue and white marks, and what keeping
// will do to it.
void RecordPanel::drawTake(Canvas& c, const Studio& s, float x, float y, float w) const {
    const Theme& t = theme();
    StudioHost::MicTakeView v;
    if (!s.host.micTake(&v) || v.frames <= 0) return;
    capsText(c, x + 28.f, y + 40.f, "THE TAKE", 14.f, kit::dim());
    if (v.clipped) capsText(c, x + w - 28.f, y + 40.f, "CLIPPED", 12.f, t.record, AlignRight | AlignBaseline);

    const float ox = x + 28.f, ow = w - 56.f, oy = y + 62.f, oh = 150.f, mid = oy + oh * 0.5f;
    c.line(ox, mid, ox + ow, mid, kit::faint(), stroke::kHair, Cap::Butt);
    // Columns of the outline, scaled to the take's own peak so a quiet take still shows.
    float cols[kTakeColumns];
    float top = 1e-6f;
    for (int k = 0; k < kTakeColumns; ++k) {
        const int a = int(int64_t(v.peakCount) * k / kTakeColumns);
        int b = int(int64_t(v.peakCount) * (k + 1) / kTakeColumns);
        if (b <= a) b = a + 1;
        float p = 0.f;
        for (int i = a; i < b && i < v.peakCount; ++i) p = std::fmax(p, v.peaks[i]);
        cols[k] = p;
        top = std::fmax(top, p);
    }
    const float step = ow / float(kTakeColumns - 1);
    auto outline = [&](Color col) {
        c.beginPath();
        for (int k = 0; k < kTakeColumns; ++k) {
            const float px = ox + step * float(k), py = mid - cols[k] / top * oh * 0.5f - 0.75f;
            if (k == 0) c.moveTo(px, py);
            else c.lineTo(px, py);
        }
        for (int k = kTakeColumns - 1; k >= 0; --k) c.lineTo(ox + step * float(k), mid + cols[k] / top * oh * 0.5f + 0.75f);
        c.closePath();
        c.fill(col);
    };
    const float inX = ox + ow * float(v.from) / float(v.frames), outX = ox + ow * float(v.to) / float(v.frames);
    outline(t.body);
    c.save();
    c.clip(inX, oy, std::fmax(outX - inX, 1.f), oh);
    outline(t.neutral.alpha(0.9f));
    c.restore();
    // The edges, in the colours of the cells that move them.
    c.line(inX, oy - 6.f, inX, oy + oh + 6.f, hueColor(0), stroke::kLine, Cap::Butt);
    c.line(outX, oy - 6.f, outX, oy + oh + 6.f, hueColor(2), stroke::kLine, Cap::Butt);
    if (s.host.auditioning() == StudioHost::kAuditionTake) {
        // Dark edges so it shows on the bright outline as well as off it.
        const float px = inX + (outX - inX) * s.host.auditionPosition();
        c.line(px, oy - 4.f, px, oy + oh + 4.f, t.panel, 5.f, Cap::Butt);
        c.line(px, oy - 4.f, px, oy + oh + 4.f, t.neutral, 1.5f, Cap::Butt);
    }

    char buf[64], len[16], all[16];
    secondsText(v.to - v.from, len, sizeof len);
    secondsText(v.frames, all, sizeof all);
    std::snprintf(buf, sizeof buf, "%s of %s", len, all);
    c.text(x + 28.f, y + 254.f, buf, Font::Light, 30.f, t.neutral);
    if (s.prefs.micNormalise) {
        const int db = (int)std::lround(20.f * std::log10(std::fmax(v.gain, 1e-6f)));
        std::snprintf(buf, sizeof buf, db > 0 ? "NORMALISED: +%d DB" : "NORMALISED: %d DB", db);
    } else {
        std::snprintf(buf, sizeof buf, "KEPT AS HEARD");
    }
    capsText(c, x + w - 28.f, y + 250.f, buf, 12.f, hueColor(3), AlignRight | AlignBaseline);
    // (What A, R1, and L1 do is in the hint bar.)
}

}  // namespace nr
