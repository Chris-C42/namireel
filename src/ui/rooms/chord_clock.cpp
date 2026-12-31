// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/rooms/chord_clock.h"

#include <cmath>
#include <cstdio>

#include "model/chord_lane.h"
#include "model/chord_play.h"
#include "model/music.h"
#include "ui/kit/draw.h"

namespace nr {

namespace {

constexpr int kMaxTurn = 48;   // semitones a voice may be taken from where the chord has it
constexpr double kTap = 0.3;
constexpr float kPi = 3.14159265f;

int hueOfButton(Btn b) {
    switch (b) {
    case Btn::Y: return 0;
    case Btn::X: return 1;
    case Btn::B: return 2;
    case Btn::A: return 3;
    default: return -1;
    }
}

int mod12(int v) {
    const int m = v % 12;
    return m < 0 ? m + 12 : m;
}

// Where a pitch class sits: C at twelve o'clock, then clockwise.
void onClock(float cx, float cy, float r, int pc, float* x, float* y) {
    const float a = float(pc) / 12.f * 2.f * kPi;
    *x = cx + std::sin(a) * r;
    *y = cy - std::cos(a) * r;
}

}  // namespace

// ---- which chord ----

int ChordClock::count(const Studio& s) const {
    const Arrangement& a = s.arr();
    return int(at_.of == ClockRequest::Of::Lane ? a.chords.size() : a.progression.size());
}

int ChordClock::index(const Studio& s) const {
    const Arrangement& a = s.arr();
    if (at_.of == ClockRequest::Of::Lane) return laneIndexAt(a, at_.at);
    if (at_.of == ClockRequest::Of::Kept && at_.at >= 0 && at_.at < int64_t(a.progression.size())) return int(at_.at);
    return -1;
}

const Chord* ChordClock::chordAt(const Arrangement& a, int index) const {
    if (index < 0) return nullptr;
    if (at_.of == ClockRequest::Of::Lane) return size_t(index) < a.chords.size() ? &a.chords[size_t(index)].chord : nullptr;
    return size_t(index) < a.progression.size() ? &a.progression[size_t(index)] : nullptr;
}

const Chord* ChordClock::chord(const Studio& s) const { return open_ ? chordAt(s.arr(), index(s)) : nullptr; }

void ChordClock::open(Studio& s, const ClockRequest& at) {
    at_ = at;
    open_ = true;
    if (index(s) < 0) {
        open_ = false;
        return;
    }
    run_.end();
    for (Held& h : held_) h = Held();
    ear_.play(s, *chord(s));
}

void ChordClock::close(Studio& s) {
    if (!open_) return;
    params_.letGo(s, &hands_);
    run_.end();
    ear_.quiet(s);
    open_ = false;
}

// ---- shaping it ----

bool ChordClock::put(Studio& s, const Arrangement& base, const char* label, const Chord& next) {
    const int i = index(s);
    if (i < 0) return false;
    if (at_.of == ClockRequest::Of::Lane) return run_.put(s, label, setLaneChord(base, i, next));
    std::vector<Chord> list = base.progression;
    if (size_t(i) >= list.size()) return false;
    list[size_t(i)] = next;
    return run_.put(s, label, setProgression(base, std::move(list)));
}

bool ChordClock::turn(Studio& s, int voice, int semitones) {
    const Chord* now = chord(s);
    if (!now || voice < 0 || voice >= kChordHands || semitones == 0) return false;
    const Arrangement& a = s.arr();
    ChordVoice voices[kMaxChordNotes];
    if (voice >= chordVoices(*now, a.root, a.scale, voices)) {
        s.say("the chord has three voices");
        return false;
    }
    Chord next = *now;
    const int nudge = int(next.nudge[voice]) + semitones, note = voices[voice].note + semitones;
    if (nudge < -kMaxTurn || nudge > kMaxTurn || note < 0 || note > 127) {
        s.say("as far as it goes");
        return false;
    }
    next.nudge[voice] = int8_t(nudge);
    const Arrangement& base = run_.base(s, voice);
    if (!put(s, base, "shape chord", next)) return false;
    ear_.play(s, next);
    return true;
}

bool ChordClock::Hands::reset(Studio& s, int, int, int hue) {
    const Chord* now = clock_.chord(s);
    if (!now || now->nudge[hue & 3] == 0) return false;
    Chord next = *now;
    next.nudge[hue & 3] = 0;
    clock_.run_.end();
    const Arrangement& base = clock_.run_.base(s, hue);
    const bool did = clock_.put(s, base, "shape chord", next);
    clock_.run_.end();
    if (did) clock_.ear_.play(s, next);
    return did;
}

bool ChordClock::step(Studio& s, int dir) {
    const int i = index(s);
    const int to = i + dir;
    run_.end();
    if (i < 0 || to < 0 || to >= count(s)) {
        s.say(dir > 0 ? "the last chord" : "the first chord");
        return false;
    }
    at_.at = at_.of == ClockRequest::Of::Lane ? s.arr().chords[size_t(to)].start : int64_t(to);
    if (at_.of == ClockRequest::Of::Lane && !s.transport) s.locate(s.frameAtTick(at_.at));
    ear_.play(s, *chord(s));
    return true;
}

void ChordClock::duplicate(Studio& s) {
    const Chord* now = chord(s);
    const int i = index(s);
    if (!now || s.refusedWhileLocked()) return;
    run_.end();
    const Arrangement& a = s.arr();
    if (at_.of == ClockRequest::Of::Kept) {
        std::vector<Chord> list = a.progression;
        list.insert(list.begin() + i + 1, *now);
        if (!s.commit("duplicate chord", setProgression(a, std::move(list)))) return;
        ++at_.at;
        s.say("duplicate: the next chord starts here");
        return;
    }
    // On the lane the copy goes on the empty ground after it.
    ChordEvent e = a.chords[size_t(i)];
    int64_t from = 0, to = 0;
    laneGround(a, e.start + e.length, e.length, &from, &to);
    if (to <= from) {
        s.say("another chord follows: no room to duplicate");
        return;
    }
    e.start = from;
    e.length = to - from;
    if (!s.commit("duplicate chord", insertChordEvent(a, e))) return;
    at_.at = from;
    if (!s.transport) s.locate(s.frameAtTick(from));
    s.say("duplicate: the next chord starts here");
}

// ---- controls ----

void ChordClock::button(Studio& s, const BtnEvent& e) {
    const Btn b = e.button;
    const int hue = hueOfButton(b);
    if (hue >= 0) {
        Held& h = held_[hue];
        if (e.down) {
            h = Held();
            h.down = true;
            h.at = e.time;
            if (s.isHeld(Btn::Select)) {
                h.used = true;
                if (!hands_.reset(s, 0, 0, hue)) s.say("that voice is where the chord has it");
            }
            return;
        }
        const bool tap = h.down && !h.used && e.time - h.at < kTap;
        if (h.down && h.used) run_.end();
        h = Held();
        if (!tap) return;
        if (b == Btn::B) close(s);
        else if (b == Btn::Y) duplicate(s);
        else if (b == Btn::A) {
            if (const Chord* c = chord(s)) ear_.play(s, *c);
        }
        return;
    }
    if (!e.down) return;
    int steps = 0;
    if (b == Btn::Left) steps = -1;
    else if (b == Btn::Right) steps = 1;
    else if (b == Btn::Up) steps = 12;
    else if (b == Btn::Down) steps = -12;
    if (steps == 0) return;
    bool fine = false;
    for (int h = 0; h < kChordHands; ++h) {
        if (!held_[h].down) continue;
        held_[h].used = true;
        fine = true;
        if (turn(s, h, steps)) params_.markChanged(s, 0, h);
    }
    if (!fine && (steps == 1 || steps == -1)) step(s, steps);
}

void ChordClock::sticks(Studio& s, const float axes[4]) { params_.sticks(s, hands_, 0, 0, axes); }

void ChordClock::update(Studio& s) {
    ear_.update(s);
    // An undo, or an edit elsewhere, can take the chord away.
    if (open_ && index(s) < 0) close(s);
}

// ---- the band and the hints ----

CellInfo ChordClock::Hands::cell(const Studio& s, int, int row, int hue) const {
    static const char* const kNames[4] = {"voice 1", "voice 2", "voice 3", "voice 4"};
    CellInfo c;
    if (row != 0) return c;
    c.name = kNames[hue & 3];
    c.steps = 12;
    const Chord* now = clock_.chord(s);
    ChordVoice voices[kMaxChordNotes];
    c.inactive = !now || (hue & 3) >= chordVoices(*now, s.arr().root, s.arr().scale, voices);
    return c;
}

float ChordClock::Hands::norm(const Studio& s, int, int, int hue) const {
    const Chord* now = clock_.chord(s);
    ChordVoice voices[kMaxChordNotes];
    if (!now || hue >= chordVoices(*now, s.arr().root, s.arr().scale, voices)) return 0.f;
    return float(mod12(voices[hue].note)) / 11.f;
}

std::string ChordClock::Hands::text(const Studio& s, int, int, int hue) const {
    const Arrangement& a = s.arr();
    const Chord* now = clock_.chord(s);
    ChordVoice voices[kMaxChordNotes];
    if (!now || hue >= chordVoices(*now, a.root, a.scale, voices)) return "none";
    return noteName(foldToMidi(voices[hue].note), keyPrefersFlats(a.root, a.scale));
}

void ChordClock::cells(const Studio& s, kit::CellView out[4]) const {
    params_.cells(s, hands_, 0, 0, out);
    const Chord* now = chord(s);
    for (int h = 0; h < kChordHands; ++h) {
        // The box marks a voice that has been moved, and the one a held button is moving.
        out[h].marked = out[h].used && !out[h].neutral && (held_[h].down || (now && now->nudge[h] != 0));
    }
}

void ChordClock::hints(const Studio& s, std::vector<kit::Hint>& out) const {
    using namespace kit;
    bool colour = false;
    for (const Held& h : held_) colour = colour || h.down;
    if (s.isHeld(Btn::Select)) {
        out.push_back(faceHint(15, "voice back"));
        out.push_back(capHint("F2", "redo"));
        return;
    }
    if (colour) {
        out.push_back(dpadHint(kArmLeft | kArmRight, "semitone", true));
        out.push_back(dpadHint(kArmUp | kArmDown, "octave", true));
        return;
    }
    out.push_back(stickHint(1.f, 0.f, "turn a voice"));
    out.push_back(dpadHint(kArmLeft | kArmRight, "chord"));
    out.push_back(capHint("A", "hear"));
    out.push_back(capHint("Y", "duplicate"));
    out.push_back(capHint("B", "done"));
    out.push_back(capHint("SELECT", "+ colour: back"));
    out.push_back(capHint("F2", "undo"));
}

// ---- the picture ----

void ChordClock::draw(Canvas& c, const Studio& s) const {
    const Theme& t = theme();
    const Rect sc = layout::kScene;
    c.fillRect(sc.x, sc.y, sc.w, sc.h, t.background);
    const Chord* now = chord(s);
    if (!now) return;
    const Arrangement& a = s.arr();
    const bool flats = keyPrefersFlats(a.root, a.scale);
    const int i = index(s);
    const float cx = sc.x + 336.f, cy = sc.cy() + 8.f, r = 188.f;

    // The caption: where the chord is.
    char buf[64];
    if (at_.of == ClockRequest::Of::Lane) {
        const int64_t start = a.chords[size_t(i)].start;
        const int64_t bar = s.ticksPerBar(), beat = int64_t(kPPQ) * 4 / (a.sigDen > 0 ? a.sigDen : 4);
        std::snprintf(buf, sizeof buf, "clock   chord lane, bar %d.%d", int(start / bar) + 1, int(start % bar / beat) + 1);
    } else {
        std::snprintf(buf, sizeof buf, "clock   kept chord %d of %d", i + 1, count(s));
    }
    kit::caps(c, sc.x + layout::kMargin, sc.y + 30.f, buf, 12.f, kit::dim());

    // The face: the twelve notes, those of the key brighter.
    c.strokeCircle(cx, cy, r, t.body, stroke::kHair);
    c.beginPath();
    for (int pc = 0; pc < 12; ++pc) {
        float x0, y0, x1, y1;
        onClock(cx, cy, r - 6.f, pc, &x0, &y0);
        onClock(cx, cy, r + 6.f, pc, &x1, &y1);
        c.moveTo(x0, y0);
        c.lineTo(x1, y1);
    }
    c.stroke(t.body, 2.f, Cap::Butt);
    for (int pc = 0; pc < 12; ++pc) {
        float x, y;
        onClock(cx, cy, r + 32.f, pc, &x, &y);
        const bool in = inScale(pc, a.root, a.scale);
        c.text(x, y + 1.f, pitchClassName(pc, flats), in ? Font::Medium : Font::Regular, in ? 20.f : 16.f,
               in ? t.neutral : kit::dim(), AlignCenter | AlignMiddle);
    }

    ChordVoice voices[kMaxChordNotes];
    // The chord before it, in outline: what the voices come from.
    if (const Chord* before = chordAt(a, i - 1)) {
        const int n = chordVoices(*before, a.root, a.scale, voices);
        for (int v = 0; v < n; ++v) {
            float x, y;
            onClock(cx, cy, r, mod12(voices[v].note), &x, &y);
            c.strokeCircle(x, y, 17.f, kit::dim(), stroke::kHair);
        }
    }

    // The hands. Each is a little longer than the one before it, so two on one note both show; a
    // voice beyond the four has no colour and does not turn.
    const Hue hues[4] = {Hue::Blue, Hue::Green, Hue::White, Hue::Orange};
    const int n = chordVoices(*now, a.root, a.scale, voices);
    for (int v = n - 1; v >= 0; --v) {
        const bool hand = v < kChordHands;
        const Color col = hand ? hueColor(hues[v]) : mix(t.body, t.neutral, 0.45f);
        const int pc = mod12(voices[v].note);
        float x, y, bx, by;
        onClock(cx, cy, r, pc, &bx, &by);
        onClock(cx, cy, hand ? 92.f + 24.f * float(v) : r, pc, &x, &y);
        c.line(cx, cy, x, y, col, hand ? (held_[v].down ? 9.f : 6.f) : 2.5f);
        if (hand) c.fillCircle(bx, by, 13.f - 2.5f * float(v), col);
        else c.fillCircle(bx, by, 4.f, col);
    }
    c.fillCircle(cx, cy, 9.f, t.neutral);

    // Beside it: the chord's name, its notes from the bottom up, and its neighbours.
    const float rx = sc.x + 640.f;
    char name[48];
    fullChordName(*now, a.root, a.scale, name, int(sizeof name));
    kit::fitText(c, rx - 4.f, sc.y + 168.f, name, Font::Light, 84.f, sc.right() - rx - 28.f, t.neutral);
    int order[kMaxChordNotes];
    for (int v = 0; v < n; ++v) {
        int at = v;
        for (; at > 0 && voices[order[at - 1]].note > voices[v].note; --at) order[at] = order[at - 1];
        order[at] = v;
    }
    float x = rx;
    for (int k = 0; k < n; ++k) {
        const int v = order[k];
        const std::string note = noteName(foldToMidi(voices[v].note), flats);
        const Color col = v < kChordHands ? hueColor(hues[v]) : mix(t.body, t.neutral, 0.6f);
        c.text(x, sc.y + 226.f, note.c_str(), Font::Medium, 26.f, col, AlignLeft | AlignBaseline);
        x += c.textWidth(note.c_str(), Font::Medium, 26.f) + 18.f;
    }
    char other[32];
    if (const Chord* before = chordAt(a, i - 1)) {
        std::snprintf(buf, sizeof buf, "before   %s", fullChordName(*before, a.root, a.scale, other, int(sizeof other)));
        c.strokeCircle(rx + 8.f, sc.y + 307.f, 8.f, kit::dim(), stroke::kHair);
        c.text(rx + 28.f, sc.y + 314.f, buf, Font::Regular, 20.f, kit::dim());
    }
    if (const Chord* after = chordAt(a, i + 1)) {
        std::snprintf(buf, sizeof buf, "after   %s", fullChordName(*after, a.root, a.scale, other, int(sizeof other)));
        c.text(rx + 28.f, sc.y + 346.f, buf, Font::Regular, 20.f, kit::dim());
    }
    if (n > kChordHands) c.text(rx + 28.f, sc.y + 378.f, "the pale hand stays: four voices turn", Font::Regular, 16.f, kit::dim());
}

}  // namespace nr
