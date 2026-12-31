// SPDX-License-Identifier: GPL-3.0-or-later
// The NOTES room on a toy clip (model/toy_clip.h): the shelf a toy is chosen from, its pages, the
// buttons of its own view, and what its picture (ui/rooms/toy_view.h) is given to draw.
//
// A toy has no notes to put a cursor on, so its view takes the room's place while the cursor is on
// one: the four colours are a page of the toy (L1 / R1 turn the pages, R2 shows the second row, the
// D-pad steps the last one touched, as in SOUND), A re-rolls, X switches vary, Select + A held turns
// the toy into notes, and Select + left or right leaves it for the tape beside it. The moves (R3)
// show over the roll as for any clip, with the toy's notes in it to look at.
//
// Room::page is kToyPage + the toy's page while its view shows. A stick turning a number is one
// undo step from its first change until it is let go.
#include <algorithm>
#include <cmath>
#include <cstdio>

#include "audio/toy_play.h"
#include "model/music.h"
#include "model/toy_clip.h"
#include "ui/kit/draw.h"
#include "ui/rooms/desk.h"
#include "ui/rooms/key_surface.h"
#include "ui/rooms/notes_room.h"
#include "ui/rooms/params.h"
#include "ui/rooms/toy_tape.h"
#include "ui/rooms/toy_view.h"

namespace nr {

namespace {

// What a cell of a toy's page sets: one of Toy::v, or one of these.
enum ToyCell : int {
    kCellNone = -1,
    kCellPlays = 100,    // + the thing: its voice, or on a drum track its pad
    kCellPass = 120,     // a pass's length
    kCellLength = 121,   // the clip's length on the tape
    kCellBase = 122
};

struct ToyPage {
    const char* name;
    ToyFocus focus;
    int cells[2][4];
    const char* names[2][4];
};

constexpr int kP = kCellPlays;
const ToyPage kRingPages[] = {
    {"hits", ToyFocus::Shape,
     {{kRingHits, kRingHits + 1, kRingHits + 2, kRingHits + 3}, {kRingSteps, kRingSteps + 1, kRingSteps + 2, kRingSteps + 3}},
     {{"hits 1", "hits 2", "hits 3", "hits 4"}, {"steps 1", "steps 2", "steps 3", "steps 4"}}},
    {"turn", ToyFocus::Shape,
     {{kRingTurn, kRingTurn + 1, kRingTurn + 2, kRingTurn + 3}, {kRingLevel, kRingLevel + 1, kRingLevel + 2, kRingLevel + 3}},
     {{"turn 1", "turn 2", "turn 3", "turn 4"}, {"level 1", "level 2", "level 3", "level 4"}}},
    {"plays", ToyFocus::Things,
     {{kP, kP + 1, kP + 2, kP + 3}, {kCellNone, kCellNone, kCellNone, kCellNone}},
     {{"ring 1", "ring 2", "ring 3", "ring 4"}, {}}},
    {"clip", ToyFocus::Clip,
     {{kCellPass, kToyGate, kToyStray, kCellBase}, {kRingStep, kCellNone, kCellNone, kCellLength}},
     {{"pass", "note", "scatter", "base"}, {"step", nullptr, nullptr, "length"}}},
};
const ToyPage kBuoyPages[] = {
    {"swell", ToyFocus::Shape,
     {{kBuoyCount, kBuoySwell, kBuoyPeriod, kBuoySpread}, {kCellNone, kCellNone, kCellNone, kCellNone}},
     {{"buoys", "swell", "swing", "spread"}, {}}},
    {"plays", ToyFocus::Things,
     {{kP, kP + 1, kP + 2, kP + 3}, {kP + 4, kP + 5, kP + 6, kP + 7}},
     {{"buoy 1", "buoy 2", "buoy 3", "buoy 4"}, {"buoy 5", "buoy 6", "buoy 7", "buoy 8"}}},
    {"clip", ToyFocus::Clip,
     {{kCellPass, kToyGate, kToyStray, kCellBase}, {kCellNone, kCellNone, kCellNone, kCellLength}},
     {{"pass", "note", "stray", "base"}, {nullptr, nullptr, nullptr, "length"}}},
};
const ToyPage kPoolPages[] = {
    {"pool", ToyFocus::Shape,
     {{kPoolPebbles, kPoolGravity, kPoolWalls, kPoolSpin}, {kPoolBounce, kCellNone, kCellNone, kCellNone}},
     {{"pebbles", "gravity", "walls", "spin"}, {"bounce", nullptr, nullptr, nullptr}}},
    {"plays", ToyFocus::Things,
     {{kP, kP + 1, kP + 2, kP + 3}, {kP + 4, kP + 5, kP + 6, kP + 7}},
     {{"wall 1", "wall 2", "wall 3", "wall 4"}, {"wall 5", "wall 6", "wall 7", "wall 8"}}},
    {"clip", ToyFocus::Clip,
     {{kCellPass, kToyGate, kPoolSnap, kCellBase}, {kCellNone, kCellNone, kCellNone, kCellLength}},
     {{"pass", "note", "grid", "base"}, {nullptr, nullptr, nullptr, "length"}}},
};

int pagesOf(ToyKind kind) { return kind == ToyKind::Ring ? 4 : 3; }
const ToyPage& pageOf(ToyKind kind, int page) {
    page = clamp(page, 0, pagesOf(kind) - 1);
    return kind == ToyKind::Ring ? kRingPages[page] : (kind == ToyKind::Buoys ? kBuoyPages[page] : kPoolPages[page]);
}

// The numbers that are places in a short list: one position a push of the stick.
bool isChoice(int cell) {
    return cell == kToyGate || cell == kRingStep || cell == kCellPass || cell == kCellLength;
}
bool isChoiceOf(ToyKind kind, int cell) {
    return isChoice(cell) || (kind == ToyKind::Buoys && cell == kBuoyPeriod) || (kind == ToyKind::Pool && cell == kPoolSnap);
}

constexpr int kLengthPositions = 64;   // the clip's length, as positions for the band

const char* const kGateNames[kToyGateChoices] = {"1/64", "1/32", "1/16", "1/8", "1/4", "1/2", "1/1"};
const char* const kSwingNames[kBuoyPeriodChoices] = {"1/16", "1/8", "1/4", "1/2", "1/1"};
const char* const kSnapNames[kPoolSnapChoices] = {"free", "1/32", "1/16 triplet", "1/16", "1/8 triplet", "1/8"};

// "2 bars", "1 beat", "2.5 bars".
void ticksText(char* buf, size_t cap, const Arrangement& a, int64_t ticks) {
    const int64_t beat = int64_t(kPPQ) * 4 / (a.sigDen > 0 ? a.sigDen : 4), bar = std::max<int64_t>(1, ticksPerBar(a.sigNum, a.sigDen));
    if (ticks % bar == 0) std::snprintf(buf, cap, "%d %s", int(ticks / bar), ticks == bar ? "bar" : "bars");
    else if (ticks < bar && ticks % beat == 0) std::snprintf(buf, cap, "%d %s", int(ticks / beat), ticks == beat ? "beat" : "beats");
    else std::snprintf(buf, cap, "%.1f bars", double(ticks) / double(bar));
}

// The range of a cell that is a number of its own.
void rangeOf(const Toy& t, bool pads, int cell, int* index, int* lo, int* hi) {
    *index = cell;
    if (cell >= kCellPlays && cell < kCellPlays + kToyThings) *index = (pads ? kToyPad : kToyVoice) + cell - kCellPlays;
    if (cell == kCellBase) {
        *lo = 24;
        *hi = 96;
        return;
    }
    const ToyValueInfo& info = toyValueInfo(t.kind, *index);
    *lo = info.lo;
    *hi = info.hi;
    // A ring has no more hits than steps, and turns less than once round.
    if (t.kind == ToyKind::Ring && cell >= kRingHits && cell < kRingHits + kToyRings)
        *hi = t.v[size_t(cell - kRingHits + kRingSteps)];
    if (t.kind == ToyKind::Ring && cell >= kRingTurn && cell < kRingTurn + kToyRings)
        *hi = t.v[size_t(cell - kRingTurn + kRingSteps)] - 1;
}

int valueOf(const Toy& t, bool pads, int cell) {
    int index = 0, lo = 0, hi = 0;
    rangeOf(t, pads, cell, &index, &lo, &hi);
    return cell == kCellBase ? int(t.base) : clamp<int>(t.v[size_t(index)], lo, hi);
}

Toy withCell(const Toy& t, bool pads, int cell, int value) {
    int index = 0, lo = 0, hi = 0;
    rangeOf(t, pads, cell, &index, &lo, &hi);
    if (cell == kCellBase) {
        Toy out = t;
        out.base = uint8_t(clamp(value, lo, hi));
        return out;
    }
    return withToyValue(t, index, clamp(value, lo, hi));
}

}  // namespace

// ---- where the cursor is ----

ClipHit NotesRoom::toy(const Studio& s) const {
    ClipHit hit = clipAt(s.arr(), s.focus(), tick_);
    if (hit && !isToy(*hit.clip)) hit = ClipHit();
    return hit;
}

bool NotesRoom::toyShows(const Studio& s) const { return !curveMode() && bool(toy(s)); }

int NotesRoom::toyPageCount(const Studio& s) const {
    const ClipHit t = toy(s);
    return t ? pagesOf(t.clip->toy->kind) : 0;
}

// Once a frame: the view follows the cursor onto a toy and off it.
void NotesRoom::watchToy(Studio& s) {
    const ClipHit t = curveMode() ? ClipHit() : toy(s);
    if (!t) {
        if (toyMode()) page = 0;
        toyView_ = false;
        return;
    }
    const int kind = int(t.clip->toy->kind);
    if (kind != toyKindSeen_) toyPage_ = 0;
    toyKindSeen_ = kind;
    toyPage_ = clamp(toyPage_, 0, pagesOf(t.clip->toy->kind) - 1);
    page = kToyPage + toyPage_;
    toyView_ = true;
    selection_.clear();
}

// ---- laying one down ----

void NotesRoom::openToyShelf(Studio& s) {
    if (s.refusedWhileLocked()) return;
    endGesture();
    selectHeld_ = false;   // its release is no tap of Select
    toyShelf_ = clamp(toyShelfLast_, 0, kToyKinds - 1);
}

bool NotesRoom::shelfButton(Studio& s, const BtnEvent& e) {
    if (!e.down) {
        if (e.button == Btn::A) aHeld_ = false;
        return true;
    }
    switch (e.button) {
    case Btn::Left:
    case Btn::Right: toyShelf_ = (toyShelf_ + (e.button == Btn::Left ? kToyKinds - 1 : 1)) % kToyKinds; break;
    case Btn::A: {
        toyShelfLast_ = toyShelf_;
        const ToyKind kind = ToyKind(toyShelf_);
        toyShelf_ = -1;
        layToy(s, kind);
        break;
    }
    case Btn::B:
    case Btn::X:
    case Btn::Select: toyShelf_ = -1; break;
    default: break;
    }
    return true;
}

void NotesRoom::layToy(Studio& s, ToyKind kind) {
    syncTrack(s);
    if (s.refusedWhileLocked()) return;
    const Arrangement& a = s.arr();
    const int track = s.focus();
    const int octave = KeySurface::kBaseOctave + s.doc.project().sounds[size_t(track)].octave;
    const int base = foldToMidi(scaleNote(a.root, a.scale, 0, octave));
    // Its first seed is worked from where it goes and how many clips came before it.
    Toy t = newToy(kind, s.doc.project().nextId * 7919u + uint32_t(tick_ / 60) + uint32_t(track), uint8_t(clamp(base, 24, 96)));
    t = rerolled(t);
    const int64_t b = bar(s);
    const int32_t pass = int32_t(clamp<int64_t>(kind == ToyKind::Ring ? 2 * b : 4 * b, kMinToyPass, kMaxToyPass));
    uint32_t id = 0;
    const ArrangementPtr next = addToy(a, track, tick_, t, pass, 4 * b, s.doc, &id);
    if (id == 0) {
        s.say("no room for a toy here");
        return;
    }
    if (!s.commit("new toy", next)) return;
    s.say(kind == ToyKind::Ring ? "new ring" : (kind == ToyKind::Buoys ? "new bell buoys" : "new rock pool"));
    selection_.clear();
    toyPage_ = 0;
    seenRevision_ = s.doc.arrangementRevision();
    watchToy(s);
    ensureVisible(s);
}

// ---- buttons ----

bool NotesRoom::toyButton(Studio& s, const BtnEvent& e) {
    const Btn b = e.button;
    const bool select = s.isHeld(Btn::Select) && b != Btn::Select;
    const ClipHit t = toy(s);
    if (!t) return false;
    switch (b) {
    case Btn::Select: return true;
    case Btn::A:
        if (e.down && select) {
            endGesture();
            if (!s.refusedWhileLocked()) hold_.begin(kHoldPattern, s.time);   // update() calls turnPattern()
        } else if (e.down) {
            endGesture();
            rerollToys(s, {t.clip->id});
        } else if (hold_.down() == kHoldPattern && hold_.release() != 0) {
            s.say("hold to turn the toy into notes");
        }
        return true;
    case Btn::X:
        if (e.down && !select) {
            endGesture();
            varyToys(s, {t.clip->id});
        }
        return true;
    case Btn::B:
        if (e.down && select) {
            if (!s.refusedWhileLocked()) hold_.begin(kHoldDeleteClip, s.time);
        } else if (e.down) {
            s.say("select + b, held, deletes the toy");
        } else if (hold_.down() == kHoldDeleteClip && hold_.release() != 0) {
            s.say("hold to delete the toy");
        }
        return true;
    case Btn::Y:
        if (e.down) s.say("copy a toy in tape: y there");
        return true;
    case Btn::L1:
    case Btn::R1:
        if (!e.down) return true;
        if (select) {
            jumpClip(s, b == Btn::L1 ? -1 : 1);
        } else {
            endGesture();
            toyPage_ = clamp(toyPage_ + (b == Btn::L1 ? -1 : 1), 0, toyPageCount(s) - 1);
            page = kToyPage + toyPage_;
        }
        return true;
    case Btn::Left:
    case Btn::Right:
        if (!select) return false;   // the Desk steps the last colour touched
        if (e.down) {
            // Off the toy: to the tape after it, or the grid line before it.
            const int64_t to = b == Btn::Right ? t.clip->start + t.clip->length : t.clip->start - 1;
            if (to >= 0 && to < tapeTicks(s)) {
                moveTo(s, to, pitch_);
                const ClipHit next = toy(s);
                if (next && b == Btn::Left) moveTo(s, next.clip->start, pitch_);
            }
        }
        return true;
    case Btn::Up:
    case Btn::Down: return select;
    default: return false;
    }
}

// ---- the parameter band ----

CellInfo NotesRoom::toyCell(const Studio& s, int page, int row, int hue) const {
    CellInfo c;
    const ClipHit hit = toy(s);
    if (!hit) return c;
    const Toy& t = *hit.clip->toy;
    const ToyPage& pg = pageOf(t.kind, page);
    const int cell = pg.cells[row & 1][hue & 3];
    if (cell == kCellNone) return c;
    c.name = pg.names[row & 1][hue & 3];
    const bool pads = toyPads(s, s.focus());
    if (cell >= kCellPlays && cell < kCellPlays + kToyThings) c.inactive = cell - kCellPlays >= toyThings(t);
    else if (cell == kCellBase) c.inactive = pads;
    if (cell == kCellPass) c.steps = std::max(2, int(toyPassChoices(s.arr()).size()));
    else if (cell == kCellLength) c.steps = kLengthPositions;
    else if (isChoiceOf(t.kind, cell)) c.steps = toyValueInfo(t.kind, cell).hi + 1;
    if (t.kind == ToyKind::Pool && cell == kPoolSpin) c.bipolar = true;
    return c;
}

float NotesRoom::toyNorm(const Studio& s, int page, int row, int hue) const {
    const ClipHit hit = toy(s);
    if (!hit) return 0.f;
    const Toy& t = *hit.clip->toy;
    const int cell = pageOf(t.kind, page).cells[row & 1][hue & 3];
    if (cell == kCellNone) return 0.f;
    if (cell == kCellPass) {
        const std::vector<int32_t> choices = toyPassChoices(s.arr());
        size_t at = 0;
        while (at + 1 < choices.size() && choices[at] < hit.clip->loopLength) ++at;
        return choices.size() > 1 ? float(at) / float(choices.size() - 1) : 0.f;
    }
    if (cell == kCellLength) {
        const double bars = double(hit.clip->length) / double(bar(s));
        return float(clamp(bars / double(kLengthPositions), 0.0, 1.0));
    }
    int index = 0, lo = 0, hi = 1;
    rangeOf(t, toyPads(s, s.focus()), cell, &index, &lo, &hi);
    return hi > lo ? float(valueOf(t, toyPads(s, s.focus()), cell) - lo) / float(hi - lo) : 0.f;
}

std::string NotesRoom::toyThingName(const Studio& s, const Clip& c, int thing) const {
    const Toy& t = *c.toy;
    if (toyPads(s, s.focus())) {
        const int pad = clamp<int>(t.v[size_t(kToyPad + thing)], 0, 15);
        return KeySurface::pads(s) ? rowName(s, kFirstPadNote + pad) : std::to_string(pad + 1);
    }
    // The voice as it sounds where the tape is, or at the clip's start.
    const Arrangement& a = s.arr();
    int64_t at = s.playheadTick();
    if (at < c.start || at >= c.start + c.length) at = c.start;
    return noteName(toyVoiceNote(t, a, at, t.v[size_t(kToyVoice + thing)]), keyPrefersFlats(a.root, a.scale));
}

std::string NotesRoom::toyText(const Studio& s, int page, int row, int hue) const {
    const ClipHit hit = toy(s);
    if (!hit) return "";
    const Toy& t = *hit.clip->toy;
    const Arrangement& a = s.arr();
    const int cell = pageOf(t.kind, page).cells[row & 1][hue & 3];
    char buf[48] = "";
    const bool pads = toyPads(s, s.focus());
    if (cell == kCellNone) return "";
    if (cell == kCellPass) {
        ticksText(buf, sizeof buf, a, hit.clip->loopLength);
        return buf;
    }
    if (cell == kCellLength) {
        ticksText(buf, sizeof buf, a, hit.clip->length);
        return buf;
    }
    if (cell == kCellBase) return pads ? "pads" : noteName(t.base, keyPrefersFlats(a.root, a.scale));
    const int v = valueOf(t, pads, cell);
    if (cell >= kCellPlays && cell < kCellPlays + kToyThings) {
        const int thing = cell - kCellPlays;
        if (pads) return toyThingName(s, *hit.clip, thing);
        std::snprintf(buf, sizeof buf, "%d %s", v + 1, toyThingName(s, *hit.clip, thing).c_str());
        return buf;
    }
    if (cell == kToyGate) return kGateNames[clamp(v, 0, kToyGateChoices - 1)];
    if (cell == kToyStray) {
        if (v == 0) return "exact";
        std::snprintf(buf, sizeof buf, "%d %%", v);
        return buf;
    }
    switch (t.kind) {
    case ToyKind::Ring:
        if (cell == kRingStep) return gridName(kToySteps[clamp(v, 0, kToyStepChoices - 1)]);
        if (cell >= kRingHits && cell < kRingHits + 4) {
            const int steps = t.v[size_t(cell - kRingHits + kRingSteps)];
            std::snprintf(buf, sizeof buf, "%d in %d", std::min(v, steps), steps);
        } else if (cell >= kRingSteps && cell < kRingSteps + 4) {
            std::snprintf(buf, sizeof buf, "%d %s", v, v == 1 ? "step" : "steps");
        } else {
            std::snprintf(buf, sizeof buf, "%d", v);
        }
        return buf;
    case ToyKind::Buoys:
        if (cell == kBuoyPeriod) return kSwingNames[clamp(v, 0, kBuoyPeriodChoices - 1)];
        if (cell == kBuoySpread) {
            // How much longer each swings than the one before, in parts of the first one's.
            if (v == 0) return "none";
            if (v % 4 == 0) std::snprintf(buf, sizeof buf, "+%d", v / 4);
            else if (v % 2 == 0) std::snprintf(buf, sizeof buf, "+%d/2", v / 2);
            else std::snprintf(buf, sizeof buf, "+%d/4", v);
            return buf;
        }
        std::snprintf(buf, sizeof buf, cell == kBuoySwell ? "%d %%" : "%d", v);
        return buf;
    default:
        if (cell == kPoolSnap) return kSnapNames[clamp(v, 0, kPoolSnapChoices - 1)];
        if (cell == kPoolSpin) std::snprintf(buf, sizeof buf, "%+d %%", v);
        else std::snprintf(buf, sizeof buf, cell == kPoolGravity || cell == kPoolBounce ? "%d %%" : "%d", v);
        return buf;
    }
}

// A number moved by whole steps, from where the stick's turn began: one undo step a turn. Without
// a turn under way (`turning` false: the D-pad), an undo step of its own.
bool NotesRoom::moveToyCell(Studio& s, int page, int row, int hue, int steps, bool turning) {
    syncTrack(s);
    const ClipHit hit = toy(s);
    if (!hit || steps == 0) return false;
    const Toy& now = *hit.clip->toy;
    const int cell = pageOf(now.kind, page).cells[row & 1][hue & 3];
    if (cell == kCellNone || s.refusedWhileLocked()) return false;
    const uint32_t id = hit.clip->id;
    const Arrangement& a = s.arr();
    const bool pads = toyPads(s, s.focus());
    const int dir = steps > 0 ? 1 : -1;

    if (cell == kCellPass) {
        endGesture();
        const std::vector<int32_t> choices = toyPassChoices(a);
        // The next choice from the pass as it is, which a tape in another time may have odd.
        int32_t to = hit.clip->loopLength;
        if (dir > 0) {
            for (size_t i = choices.size(); i > 0; --i)
                if (choices[i - 1] > hit.clip->loopLength) to = choices[i - 1];
        } else {
            for (int32_t t : choices)
                if (t < hit.clip->loopLength) to = t;
        }
        return s.commit("toy pass", setToyPass(a, id, to, s.doc));
    }
    if (cell == kCellLength) {
        endGesture();
        // A bar at a time, or a pass where a pass is shorter.
        const int64_t unit = std::min<int64_t>(bar(s), hit.clip->loopLength), len = hit.clip->length;
        const int64_t to = dir > 0 ? (len / unit + 1) * unit : std::max(unit, (len - 1) / unit * unit);
        if (to == len) return false;
        if (s.commit("toy length", setToyLength(a, id, to, s.doc))) return true;
        if (dir > 0) s.say("no room: the next clip is in the way");
        return false;
    }
    if (isChoiceOf(now.kind, cell) || !turning) {
        endGesture();
        const Toy next = withCell(now, pads, cell, valueOf(now, pads, cell) + steps);
        return s.commit("set the toy", setToy(a, id, next, s.doc));
    }
    if (g_.kind != Gesture::Toy || g_.pattern != id || g_.lockSlot != cell) {
        beginGesture(s, Gesture::Toy, "set the toy");
        g_.pattern = id;
        g_.lockSlot = cell;
        g_.amount = 0;
    }
    const ClipHit base = clipById(*g_.base, id);
    if (!base || !isToy(*base.clip)) {
        endGesture();
        return false;
    }
    int index = 0, lo = 0, hi = 0;
    rangeOf(*base.clip->toy, pads, cell, &index, &lo, &hi);
    const int from = valueOf(*base.clip->toy, pads, cell);
    const int want = clamp(from + g_.amount + steps, lo, hi);
    if (want - from == g_.amount) return false;
    g_.amount = want - from;
    return gestureApply(s, setToy(*g_.base, id, withCell(*base.clip->toy, pads, cell, want), s.doc));
}

// The stick's speed as steps of the number: across a long range as fast as any parameter, through a
// short one slowly enough to stop on each; the first step at once.
bool NotesRoom::nudgeToy(Studio& s, int page, int row, int hue, float speed) {
    const ClipHit hit = toy(s);
    if (!hit) return false;
    const Toy& t = *hit.clip->toy;
    const int cell = pageOf(t.kind, page).cells[row & 1][hue & 3];
    if (cell == kCellNone) return false;
    int index = 0, lo = 0, hi = 1;
    rangeOf(t, toyPads(s, s.focus()), cell, &index, &lo, &hi);
    const float rate = clamp(float(hi - lo) / ParamController::kCrossSeconds, 6.f, 160.f);
    float& acc = acc_[hue & 3];
    if (fresh_[hue & 3]) {
        acc = speed > 0.f ? 0.5f : -0.5f;
        fresh_[hue & 3] = false;
    }
    acc += speed * rate * s.dt;
    const int whole = int(acc);
    if (whole == 0) return false;
    acc -= float(whole);
    return moveToyCell(s, page, row, hue, whole, true);
}

void NotesRoom::releasedToy(int hue) {
    acc_[hue & 3] = 0.f;
    fresh_[hue & 3] = true;
    if (g_.kind == Gesture::Toy) endGesture();
}

// ---- the picture ----

void NotesRoom::drawToyRoom(Canvas& c, Studio& s, int touched) {
    const ClipHit hit = toy(s);
    if (!hit) return;
    const Clip& clip = *hit.clip;
    const Toy& t = *clip.toy;
    const int32_t pass = toyPassTicks(clip);
    ToyPicture p;
    p.toy = &t;
    p.pass = pass;
    // The pass the tape is in, or with the tape elsewhere the clip's first.
    const double tape = s.tapePos() / s.framesPerTick();
    p.moving = tape >= double(clip.start) - 0.5 && tape < double(clip.start + clip.length);
    const int64_t from = toyPassStart(clip, p.moving ? std::max(clip.start, int64_t(tape + 0.5)) : clip.start);
    p.now = p.moving ? clamp(tape - double(from), 0.0, double(pass)) : 0.0;
    p.roll = passRoll(t, from);
    // The pass is worked out when it is another one, not every frame.
    if (toySeen_ != clip.toy || toySeenPass_ != pass || toySeenRoll_ != p.roll) {
        toySeen_ = clip.toy;
        toySeenPass_ = pass;
        toySeenRoll_ = p.roll;
        toyPass(t, pass, p.roll, toyHits_);
        if (t.kind == ToyKind::Pool) pebbleTrace(t, pass, p.roll, toyTrace_);
    }
    p.hits = &toyHits_;
    p.trace = t.kind == ToyKind::Pool ? &toyTrace_ : nullptr;
    std::string names[kToyThings];
    for (int i = 0; i < toyThings(t); ++i) {
        names[i] = toyThingName(s, clip, i);
        p.names[i] = names[i].c_str();
    }
    const Arrangement& a = s.arr();
    const bool pads = toyPads(s, s.focus());
    const std::string base = pads ? std::string() : noteName(t.base, keyPrefersFlats(a.root, a.scale));
    p.base = base.c_str();
    const ToyPage& pg = pageOf(t.kind, toyPage_);
    p.focus = pg.focus;
    p.page = toyPage_;
    p.second = s.altRow;
    p.first = s.altRow ? 4 : 0;
    p.touched = s.play ? -1 : touched;
    drawToy(c, p);

    char title[48], len[24];
    ticksText(len, sizeof len, a, clip.length);
    std::snprintf(title, sizeof title, "t%d  %s  %s", (s.focus() & 7) + 1, toyKindName(t.kind), len);
    drawRoomCaption(c, "notes", title, pg.name, toyPage_, pagesOf(t.kind));
    // On the right: where its notes come from.
    const char* plays = pads ? "plays the pads"
                             : (chordEventAt(a, clip.start + int64_t(std::max(0.0, p.now)) + (from - clip.start)) ? "follows the chords" : "no chord: the scale");
    kit::caps(c, layout::kScene.right() - 36.f, layout::kScene.y + 30.f, plays, 12.f, kit::dim(), AlignRight | AlignBaseline);

    if (hold_.holding() != 0)
        kit::holdRing(c, 462.f, 440.f, hold_.progress(s.time), hold_.holding() == kHoldPattern ? "to notes" : "delete toy");
}

void NotesRoom::toyHints(const Studio& s, std::vector<kit::Hint>& out) const {
    using namespace kit;
    if (toyShelf_ >= 0) {
        out.push_back(dpadHint(kArmLeft | kArmRight, "choose", true));
        out.push_back(capHint("A", "lay it down"));
        out.push_back(capHint("B", "never mind"));
        return;
    }
    const ClipHit t = toy(s);
    if (!t) return;
    if (s.isHeld(Btn::Select)) {
        out.push_back(hold_.holding() == kHoldPattern ? holdHint("A", "keep holding", "to notes", true) : holdHint("A", "", "to notes"));
        out.push_back(hold_.holding() == kHoldDeleteClip ? holdHint("B", "keep holding", "delete toy", true)
                                                        : holdHint("B", "", "delete toy"));
        out.push_back(dpadHint(kArmLeft | kArmRight, "leave"));
        out.push_back(capHint2("L1", "R1", "clip"));
        return;
    }
    out.push_back(capHint("A", "re-roll"));
    out.push_back(capHint("X", t.clip->toy->vary ? "vary off" : "vary on", t.clip->toy->vary));
    out.push_back(capHint2("L1", "R1", "page"));
    out.push_back(capHint("R2", "row 2", s.altRow));
    out.push_back(dpadHint(kArmLeft | kArmRight, "step"));
    out.push_back(capHint("SELECT", "more"));
    out.push_back(capHint("R3", "moves"));
}

}  // namespace nr
