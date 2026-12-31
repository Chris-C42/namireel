// SPDX-License-Identifier: GPL-3.0-or-later
// The NOTES room on a pattern clip (model/pattern.h): making a pattern and turning a clip into
// one and back, its shape on R2 (step length, count, length on the tape), lock mode and its step
// page (chance and ratchet), copying steps and locks, auditioning a step with its locks, and the
// strip of locks under the steps.
//
// Lock mode is the room's page: page 0 is the cursor's four values, page 1 the step page, and
// page n + 1 the sound's lock page n (the instrument's pages, then FX 1's, then FX 2's). lockPage_
// counts the step page as 0, so page = lockPage_ + 1. The Desk lets go of the sticks whenever it
// turns on or off or turns a page, and R2 shows a page's second row as it does in SOUND.
#include <algorithm>
#include <cmath>
#include <cstdio>

#include "model/pattern.h"
#include "model/toy_clip.h"
#include "ui/kit/draw.h"
#include "ui/rooms/notes_room.h"
#include "ui/rooms/toy_tape.h"

namespace nr {

namespace {

constexpr double kAuditionSeconds = 0.25;   // as long as a placed note sounds

// Colour buttons in colour order: Y blue, X green, B white, A orange.
int hueOfButton(Btn b) {
    switch (b) {
    case Btn::Y: return 0;
    case Btn::X: return 1;
    case Btn::B: return 2;
    case Btn::A: return 3;
    default: return -1;
    }
}

// Small capitals from a buffer on the stack: drawing allocates nothing.
void upperInto(char* out, size_t cap, const char* text) {
    size_t i = 0;
    for (; text && text[i] && i + 1 < cap; ++i) out[i] = (text[i] >= 'a' && text[i] <= 'z') ? char(text[i] - 'a' + 'A') : text[i];
    out[i] = '\0';
}

const ModuleState& slotState(const Studio& s, int track, int slot) {
    const Sound& sound = s.doc.project().sounds[size_t(track)];
    return slot == 0 ? sound.instrument : sound.fx[size_t(slot - 1)];
}

int64_t floorMod(int64_t a, int64_t b) {
    const int64_t m = a % b;
    return m < 0 ? m + b : m;
}

// The place of a step length among kPatternSizes, or the nearest.
int sizeIndex(int32_t ticks) {
    int best = 0;
    for (int i = 1; i < kPatternSizeChoices; ++i)
        if (std::abs(kPatternSizes[i] - ticks) < std::abs(kPatternSizes[best] - ticks)) best = i;
    return best;
}

// "plays 3 times", "4 bars: plays 5.3 times", "plays 1.5 times".
void lengthText(char* buf, size_t cap, const Clip& c, int64_t bar) {
    const int64_t loop = c.loopLength > 0 ? c.loopLength : 1;
    if (c.length % loop == 0) {
        const int n = int(c.length / loop);
        std::snprintf(buf, cap, "plays %d %s", n, n == 1 ? "time" : "times");
    } else if (bar > 0 && c.length % bar == 0) {
        std::snprintf(buf, cap, "%d bars: plays %.1f times", int(c.length / bar), double(c.length) / double(loop));
    } else {
        std::snprintf(buf, cap, "plays %.1f times", double(c.length) / double(loop));
    }
}

}  // namespace

// ---- making and shaping ----

// Select + A. On empty tape it makes a pattern at once, its steps as long as the room's grid:
// nothing is taken away. On a clip it starts the hold that turns the clip into a pattern, or a
// pattern back into notes, since that can drop notes (and change how the clip looks to the rest
// of the room).
void NotesRoom::selectA(Studio& s, bool down) {
    syncTrack(s);
    if (!down) {
        if (hold_.release() == kHoldPattern)
            s.say(pattern(s) ? "hold to turn the pattern into notes" : "hold to make the clip a pattern");
        return;
    }
    endGesture();
    if (s.refusedWhileLocked()) return;
    if (clipAt(s.arr(), s.focus(), tick_)) {
        hold_.begin(kHoldPattern, s.time);   // update() calls turnPattern() when the ring is full
        return;
    }
    uint32_t id = 0;
    const int32_t step = tapeGrid(s);
    const ArrangementPtr next = addPattern(s.arr(), s.focus(), tick_, kDefaultPatternSteps, s.doc, &id, step);
    if (id == 0) {
        s.say("no room for a pattern here");
        return;
    }
    if (!s.commit("new pattern", next)) return;
    const ClipHit p = clipById(s.arr(), id);
    const int steps = p ? int(p.clip->steps) : kDefaultPatternSteps;
    char buf[48];
    if (step == kPatternStepTicks) std::snprintf(buf, sizeof buf, "new pattern: %d steps", steps);
    else std::snprintf(buf, sizeof buf, "new pattern: %d steps of %s", steps, gridName(step));
    s.say(buf);
    selection_.clear();
    seenRevision_ = s.doc.arrangementRevision();
    ensureVisible(s);
}

void NotesRoom::turnPattern(Studio& s) {
    syncTrack(s);
    endGesture();
    if (s.refusedWhileLocked()) return;
    const ClipHit clip = clipAt(s.arr(), s.focus(), tick_);
    if (!clip) return;
    selection_.clear();
    if (isToy(*clip.clip)) {
        toysToNotes(s, {clip.clip->id});
        watchToy(s);
        adoptPitch(s, true);
        ensureVisible(s);
        return;
    }
    if (isPattern(*clip.clip)) {
        page = 0;
        if (s.commit("pattern to notes", unmakePattern(s.arr(), clip.clip->id, s.doc))) s.say("pattern to notes");
        else s.say("too long to write out");
        ensureVisible(s);
        return;
    }
    PatternChange ch;
    if (!s.commit("make pattern", makePattern(s.arr(), clip.clip->id, kDefaultPatternSteps, s.doc, &ch, tapeGrid(s))))
        return;
    char buf[64];
    if (ch.dropped > 0)
        std::snprintf(buf, sizeof buf, "pattern: %d %s past its loop gone", ch.dropped, ch.dropped == 1 ? "note" : "notes");
    else if (ch.moved > 0)
        std::snprintf(buf, sizeof buf, "pattern: %d %s moved onto steps", ch.moved, ch.moved == 1 ? "note" : "notes");
    else
        std::snprintf(buf, sizeof buf, "pattern");
    s.say(buf);
    tick_ = gridFloor(s, tick_);
    seenGrid_ = gridTicks(s);
    ensureVisible(s);
}

// R2 in a pattern: blue is the length of a step, orange the pattern's length on the tape (whole
// passes, or whole bars for a loop that is not whole bars). One push, one undo step. White, the
// number of steps, turns at a rate instead (turnSteps).
bool NotesRoom::setPatternShape(Studio& s, int hue, int steps) {
    const ClipHit p = pattern(s);
    if (!p || steps == 0 || s.refusedWhileLocked()) return false;
    endGesture();
    const Clip& c = *p.clip;
    const uint32_t id = c.id;
    char buf[64];
    if (hue == 0) {
        const int at = sizeIndex(patternStep(c));
        const int to = clamp(at + (steps > 0 ? 1 : -1), 0, kPatternSizeChoices - 1);
        if (kPatternSizes[to] == patternStep(c)) return false;
        if (!s.commit("step length", setPatternStepTicks(s.arr(), id, kPatternSizes[to], s.doc))) return false;
        std::snprintf(buf, sizeof buf, "steps of %s", gridName(kPatternSizes[to]));
        s.say(buf);
    } else if (hue == 3) {
        const int64_t next = nextPatternLength(s.arr(), id, bar(s), steps > 0 ? 1 : -1);
        if (next == c.length) {
            if (steps > 0) s.say("no room: the next clip is in the way");
            return false;
        }
        if (!s.commit("pattern repeats", setPatternLength(s.arr(), id, next, s.doc))) return false;
        const ClipHit q = clipById(s.arr(), id);
        if (q) lengthText(buf, sizeof buf, *q.clip, bar(s));
        else buf[0] = '\0';
        s.say(buf);
    } else if (hue == 2) {
        return turnSteps(s, steps);
    } else {
        return false;
    }
    seenRevision_ = s.doc.arrangementRevision();
    tick_ = gridFloor(s, tick_);
    ensureVisible(s);
    return true;
}

// R2 white in a pattern: the number of steps, 1 to 64. One turn of the stick is one undo step,
// worked from where it began, so steps a turn takes away come back if it turns back.
bool NotesRoom::turnSteps(Studio& s, int amount) {
    syncTrack(s);
    const ClipHit p = pattern(s);
    if (!p || amount == 0 || s.refusedWhileLocked()) return false;
    if (g_.kind != Gesture::Shape || g_.pattern != p.clip->id) {
        beginGesture(s, Gesture::Shape, "pattern steps");
        g_.amount = 0;
    }
    const ClipHit base = clipById(*g_.base, g_.pattern);
    if (!base) {
        endGesture();
        return false;
    }
    const int from = base.clip->steps;
    const int want = clamp(from + g_.amount + amount, kMinPatternSteps, kMaxPatternSteps);
    if (want - from == g_.amount) return false;
    g_.amount = want - from;
    const uint32_t id = g_.pattern;
    if (!gestureApply(s, setPatternSteps(*g_.base, id, want, s.doc))) return false;
    char buf[48];
    if (want < from) std::snprintf(buf, sizeof buf, "%d steps: the rest are gone (f2 undoes)", want);
    else std::snprintf(buf, sizeof buf, "%d steps", want);
    s.say(buf);
    tick_ = gridFloor(s, tick_);
    ensureVisible(s);
    return true;
}

// ---- lock pages ----

bool NotesRoom::lockPageAt(const Studio& s, int index, LockPage* out) const {
    if (index < 1) return false;   // 0 is the step page
    --index;
    int i = 0;
    for (int slot = 0; slot < 3; ++slot) {
        const ModuleState& ms = slotState(s, s.focus(), slot);
        const ModuleInfo* info = ms.id.empty() ? nullptr : s.registry.find(ms.id.c_str());
        if (!info) continue;
        if (index < i + info->pageCount) {
            if (out) {
                out->slot = slot;
                out->page = index - i;
                out->info = info;
            }
            return true;
        }
        i += info->pageCount;
    }
    return false;
}

int NotesRoom::soundPageCount(const Studio& s) const {
    int n = 0;
    for (int slot = 0; slot < 3; ++slot) {
        const ModuleState& ms = slotState(s, s.focus(), slot);
        const ModuleInfo* info = ms.id.empty() ? nullptr : s.registry.find(ms.id.c_str());
        if (info) n += info->pageCount;
    }
    return n;
}

int NotesRoom::lockPageCount(const Studio& s) const { return 1 + soundPageCount(s); }

const ParamInfo* NotesRoom::lockParam(const Studio& s, int page, int row, int hue, int* slot, int* index) const {
    LockPage lp;
    if (!lockPageAt(s, page, &lp)) return nullptr;
    const int i = lp.page * 8 + (row & 1) * 4 + (hue & 3);
    const ParamInfo* p = paramAt(*lp.info, i);
    if (!p || hostCell(*lp.info, i)) return nullptr;   // a sample kit's pad cells cannot be locked
    if (slot) *slot = lp.slot;
    if (index) *index = i;
    return p;
}

float NotesRoom::soundValue(const Studio& s, int slot, int index) const {
    return slotState(s, s.focus(), slot).params[size_t(clamp(index, 0, kParamsPerModule - 1))];
}

float NotesRoom::lockedValue(const Studio& s, int slot, int index) const {
    const ClipHit p = pattern(s);
    return p ? lockAt(*p.clip, cursorStep(s), slot, index) : kNoLock;
}

void NotesRoom::toggleLockMode(Studio& s) {
    syncTrack(s);
    endGesture();
    if (lockMode()) {
        page = 0;
        s.say("locks off");
        return;
    }
    if (curveMode()) page = 0;
    if (toy(s)) {
        s.say("a toy has no steps to lock");
        return;
    }
    if (!pattern(s)) {
        s.say("locks are for patterns: select + a makes one");
        return;
    }
    selection_.clear();
    lockPage_ = clamp(lockPage_, 0, lockPageCount(s) - 1);
    page = lockPage_ + 1;
    turnLockPage(s, 0);
}

void NotesRoom::turnLockPage(Studio& s, int dir) {
    const int n = lockPageCount(s);
    endGesture();
    lockPage_ = clamp(lockPage_ + dir, 0, n - 1);
    page = lockPage_ + 1;
    if (lockPage_ == 0) {
        s.say("chance, ratchet");   // 15 characters: the status strip copies longer ones every frame
        return;
    }
    LockPage lp;
    if (!lockPageAt(s, lockPage_, &lp)) return;
    // Short: the caption names the module too, and the status strip copies its message every
    // frame it shows, which a long one would allocate for.
    char buf[64];
    std::snprintf(buf, sizeof buf, "locks: %s", lp.info->pages[lp.page].name);
    s.say(buf);
}

// ---- locks on the cursor's step ----

// One turn of a stick is one undo step: the lock goes from where the gesture began to where the
// stick leaves it.
bool NotesRoom::setLock(Studio& s, int slot, int index, float value) {
    syncTrack(s);
    const ClipHit p = pattern(s);
    if (!p || s.refusedWhileLocked()) return false;
    value = clamp(value, 0.f, 1.f);
    const int step = cursorStep(s);
    if (g_.kind != Gesture::Lock || g_.lockSlot != slot || g_.lockParam != index || g_.pattern != p.clip->id ||
        g_.amount != step) {
        beginGesture(s, Gesture::Lock, "lock");
        g_.lockSlot = slot;
        g_.lockParam = index;
        g_.amount = step;
        g_.lockValue = -1.f;
    }
    if (value == g_.lockValue) return false;
    const ClipHit base = clipById(*g_.base, g_.pattern);
    if (!base) {
        endGesture();
        return false;
    }
    g_.lockValue = value;
    return gestureApply(s, replaceClip(*g_.base, g_.pattern, withLock(*base.clip, step, slot, index, value), s.doc));
}

// Select + a colour's button in lock mode: that parameter's lock on this step goes. On the step
// page, blue puts the chance back to 100 % and green the ratchet off.
void NotesRoom::clearLock(Studio& s, int hue) {
    syncTrack(s);
    endGesture();
    const ClipHit p = pattern(s);
    if (!p) return;
    if (stepPage()) {
        if (hue != 0 && hue != 1) return;
        if (s.refusedWhileLocked()) return;
        const StepPlay play = cursorPlay(s);
        if (play.notes == 0) {
            s.say("nothing on this step");
            return;
        }
        const Clip next = hue == 0 ? withStepChance(*p.clip, cursorStep(s), 100) : withStepRatchet(*p.clip, cursorStep(s), 1);
        if (s.commit(hue == 0 ? "chance" : "ratchet", replaceClip(s.arr(), p.clip->id, next, s.doc)))
            s.say(hue == 0 ? "chance 100 %" : "ratchet off");
        else
            s.say(hue == 0 ? "chance is 100 %" : "ratchet is off");
        return;
    }
    int slot = 0, index = 0;
    const ParamInfo* info = lockParam(s, lockPage_, s.altRow ? 1 : 0, hue, &slot, &index);
    if (!info) return;
    if (s.refusedWhileLocked()) return;
    if (lockedValue(s, slot, index) < 0.f) {
        s.say("no lock here to clear");
        return;
    }
    const ArrangementPtr next = replaceClip(s.arr(), p.clip->id, withLock(*p.clip, cursorStep(s), slot, index, kNoLock), s.doc);
    if (!s.commit("clear lock", next)) return;
    char buf[48];
    std::snprintf(buf, sizeof buf, "clear %s lock", info->name);
    s.say(buf);
}

// B held in lock mode: every lock of the cursor's step goes.
void NotesRoom::clearStepLocks(Studio& s) {
    syncTrack(s);
    endGesture();
    const ClipHit p = pattern(s);
    if (!p || s.refusedWhileLocked()) return;
    if (s.commit("clear step", replaceClip(s.arr(), p.clip->id, withoutLocks(*p.clip, cursorStep(s)), s.doc)))
        s.say("clear the step's locks");
}

// ---- chance and ratchet on the cursor's step ----

StepPlay NotesRoom::cursorPlay(const Studio& s) const {
    const ClipHit p = pattern(s);
    return p ? stepPlayOf(*p.clip, cursorStep(s)) : StepPlay();
}

// The step page's blue: `delta` moves the chance (0..1 of its range) from where the turn began.
// One turn of the stick is one undo step.
bool NotesRoom::turnChance(Studio& s, float delta) {
    syncTrack(s);
    const ClipHit p = pattern(s);
    if (!p || s.refusedWhileLocked()) return false;
    const int step = cursorStep(s);
    if (g_.kind != Gesture::Chance || g_.pattern != p.clip->id || g_.lockSlot != step) {
        const StepPlay play = cursorPlay(s);
        if (play.notes == 0) {
            s.say("nothing on this step");
            return false;
        }
        beginGesture(s, Gesture::Chance, "chance");
        g_.lockSlot = step;
        g_.lockValue = float(play.chance) / 100.f;
        g_.amount = play.chance;
    }
    const ClipHit base = clipById(*g_.base, g_.pattern);
    if (!base) {
        endGesture();
        return false;
    }
    g_.lockValue = clamp(g_.lockValue + delta, 0.f, 1.f);
    const int chance = int(std::lround(g_.lockValue * 100.f));
    if (chance == g_.amount) return false;
    g_.amount = chance;
    return gestureApply(s, replaceClip(*g_.base, g_.pattern, withStepChance(*base.clip, step, chance), s.doc));
}

// The step page's green: a push a step of the ratchet, off to 4. One undo step a push.
bool NotesRoom::stepRatchet(Studio& s, int steps) {
    syncTrack(s);
    endGesture();
    const ClipHit p = pattern(s);
    if (!p || steps == 0 || s.refusedWhileLocked()) return false;
    const StepPlay play = cursorPlay(s);
    if (play.notes == 0) {
        s.say("nothing on this step");
        return false;
    }
    const int to = clamp(play.ratchet + (steps > 0 ? 1 : -1), 1, kMaxStepRatchet);
    if (to == play.ratchet) return false;
    if (!s.commit("ratchet", replaceClip(s.arr(), p.clip->id, withStepRatchet(*p.clip, cursorStep(s), to), s.doc)))
        return false;
    char buf[32];
    if (to == 1) std::snprintf(buf, sizeof buf, "ratchet off");
    else std::snprintf(buf, sizeof buf, "ratchet: %d times", to);
    s.say(buf);
    return true;
}

// ---- copying steps and locks ----

void NotesRoom::slotModules(const Studio& s, std::string (&out)[3]) const {
    for (int slot = 0; slot < 3; ++slot) out[slot] = slotState(s, s.focus(), slot).id;
}

// Bit n set for each slot of the focused track that holds the module the copy was made on.
unsigned NotesRoom::matchingSlots(const Studio& s, const std::string (&modules)[3]) const {
    unsigned bits = 0;
    for (int slot = 0; slot < 3; ++slot)
        if (!modules[slot].empty() && slotState(s, s.focus(), slot).id == modules[slot]) bits |= 1u << slot;
    return bits;
}

namespace {

// The steps a selection spans in a pattern, from the first: false when it lies outside it.
bool spannedSteps(const Clip& c, int64_t from, int64_t to, int* first, int* count) {
    const int32_t step = patternStep(c);
    if (step <= 0) return false;
    const int64_t a = std::max<int64_t>(from, c.start) - c.start;
    const int64_t b = std::min<int64_t>(to, c.start + c.loopLength) - c.start;
    if (b <= a) return false;
    *first = int(a / step);
    *count = std::max(1, int((b - 1) / step) - *first + 1);
    return true;
}

// Locks in a copy on slots `slots` does not allow.
int locksLeftOut(const CopiedSteps& copy, unsigned slots) {
    int n = 0;
    for (const CopiedSteps::Lock& l : copy.locks)
        if (!((slots >> l.slot) & 1u)) ++n;
    return n;
}

}  // namespace

// Y in a pattern: the cursor's step, or the steps the selection spans, whole: every note on them
// (whatever its row), their chance and ratchet, and their locks.
void NotesRoom::copySteps(Studio& s) {
    syncTrack(s);
    endGesture();
    const ClipHit p = pattern(s);
    if (!p) return;
    const Clip& c = *p.clip;
    int first = cursorStep(s), count = 1;
    if (!selection_.empty() && !spannedSteps(c, selFrom_, selTo_, &first, &count)) {
        first = cursorStep(s);
        count = 1;
    }
    stepClip_ = nr::copySteps(c, first, count, true);
    slotModules(s, stepModules_);
    clipSteps_ = true;
    char buf[40];
    if (count == 1) std::snprintf(buf, sizeof buf, "copy step %d", first + 1);
    else std::snprintf(buf, sizeof buf, "copy steps %d to %d", first + 1, first + count);
    s.say(buf);
}

// Select + Y with steps copied. In a pattern: with a selection, its steps become copies of those
// copied, repeated as often as they fit; without one, the copies go on the cursor's step and
// those after it, round the loop, and the cursor moves on past them, so pastes follow one
// another. A lock goes only where its module is. Elsewhere on the tape the steps' notes are laid
// down as plain notes: no chance, no ratchet, no locks.
void NotesRoom::pasteSteps(Studio& s) {
    syncTrack(s);
    endGesture();
    if (stepClip_.empty()) return;
    if (s.refusedWhileLocked()) return;
    const ClipHit p = pattern(s);
    char buf[80];
    if (!p) {
        const int64_t tape = tapeTicks(s);
        std::vector<Note> notes;
        for (Note n : stepClip_.stepNotes) {
            const int64_t at = tick_ + n.start;
            if (at >= tape) continue;
            n.start = int32_t(at);
            n.chance = 100;
            n.ratchet = 1;
            notes.push_back(n);
        }
        if (notes.empty()) {
            s.say("the steps copied hold no notes");
            return;
        }
        if (!s.commit("paste", rewriteNotes(s.arr(), s.focus(), {}, notes, s.doc))) return;
        selection_.clear();
        for (const Note& n : notes) {
            NoteRef r;
            r.tick = n.start;
            r.pitch = n.pitch;
            selection_.push_back(r);
        }
        validateSelection(s);
        const int64_t span = int64_t(stepClip_.count) * stepClip_.stepTicks;
        selFrom_ = tick_;
        selTo_ = tick_ + span;
        std::snprintf(buf, sizeof buf, "paste %d %s as notes", int(notes.size()), notes.size() == 1 ? "note" : "notes");
        s.say(buf);
        tick_ = gridFloor(s, std::min(tick_ + span, tape - 1));
        seenRevision_ = s.doc.arrangementRevision();
        follow(s);
        ensureVisible(s);
        return;
    }

    const Clip& c = *p.clip;
    const unsigned slots = matchingSlots(s, stepModules_);
    int at = cursorStep(s), span = stepClip_.count;
    // The selection to fill: notes selected, or a stretch Select is still holding (over empty
    // steps it selects no notes, and those are the steps most often filled).
    const bool stretched = !selection_.empty() || (selectHeld_ && selectMoved_);
    const bool fill = stretched && spannedSteps(c, selFrom_, selTo_, &at, &span);
    if (!fill) {
        at = cursorStep(s);
        span = stepClip_.count;
    }
    const ArrangementPtr next = replaceClip(s.arr(), c.id, nr::pasteSteps(c, at, span, stepClip_, slots), s.doc);
    const int left = locksLeftOut(stepClip_, slots);
    if (s.commit(fill ? "fill steps" : "paste steps", next)) {
        int n = 0;
        if (fill) n = std::snprintf(buf, sizeof buf, "fill steps %d to %d", at + 1, at + span);
        else n = std::snprintf(buf, sizeof buf, "paste %d %s", span, span == 1 ? "step" : "steps");
        if (left > 0 && n > 0 && size_t(n) < sizeof buf)
            std::snprintf(buf + n, sizeof buf - size_t(n), "; %d %s left out: another module", left, left == 1 ? "lock" : "locks");
        s.say(buf);
    } else {
        s.say(fill ? "those steps are already so" : "that step is already so");
    }
    seenRevision_ = s.doc.arrangementRevision();
    if (fill) {
        // The selection is the filled steps' notes now.
        const ClipHit q = clipById(s.arr(), c.id);
        selection_.clear();
        if (q) {
            const int32_t step = patternStep(*q.clip);
            for (const Note& n : q.clip->notes) {
                const int st = int(n.start / step);
                if (n.start >= q.clip->loopLength || floorMod(st - at, q.clip->steps) >= span) continue;
                NoteRef r;
                r.tick = q.clip->start + n.start;
                r.pitch = n.pitch;
                selection_.push_back(r);
            }
        }
        return;
    }
    selection_.clear();
    const ClipHit q = clipById(s.arr(), c.id);
    if (q) tick_ = q.clip->start + floorMod(tick_ - q.clip->start + int64_t(span) * patternStep(*q.clip), q.clip->loopLength);
    follow(s);
    ensureVisible(s);
}

// Y in lock mode: the cursor step's locks alone.
void NotesRoom::copyLocks(Studio& s) {
    syncTrack(s);
    endGesture();
    const ClipHit p = pattern(s);
    if (!p) return;
    lockClip_ = nr::copySteps(*p.clip, cursorStep(s), 1, false);
    slotModules(s, lockModules_);
    const int n = int(lockClip_.locks.size());
    char buf[48];
    if (n == 0) std::snprintf(buf, sizeof buf, "copy: no locks on this step");
    else std::snprintf(buf, sizeof buf, "copy %d %s", n, n == 1 ? "lock" : "locks");
    s.say(buf);
}

// X in lock mode: the locks copied replace the cursor step's, and the cursor moves on a step,
// round the loop, so X after X fills a run of steps.
void NotesRoom::pasteLocks(Studio& s) {
    syncTrack(s);
    endGesture();
    const ClipHit p = pattern(s);
    if (!p) return;
    if (lockClip_.empty()) {
        s.say("nothing copied: y copies a step's locks");
        return;
    }
    if (s.refusedWhileLocked()) return;
    const unsigned slots = matchingSlots(s, lockModules_);
    const ArrangementPtr next =
        replaceClip(s.arr(), p.clip->id, nr::pasteSteps(*p.clip, cursorStep(s), 1, lockClip_, slots), s.doc);
    const int left = locksLeftOut(lockClip_, slots);
    const bool pasted = s.commit("paste locks", next);
    char buf[64];
    if (left > 0) std::snprintf(buf, sizeof buf, "%d %s left out: another module", left, left == 1 ? "lock" : "locks");
    else std::snprintf(buf, sizeof buf, pasted ? "paste locks" : "the step has those locks");
    s.say(buf);
    seenRevision_ = s.doc.arrangementRevision();
    stepOn(s, 1);
}

bool NotesRoom::lockButton(Studio& s, const BtnEvent& e) {
    const Btn b = e.button;
    const bool select = s.isHeld(Btn::Select) && b != Btn::Select;
    const int hue = hueOfButton(b);
    if (hue >= 0) {
        if (select) {
            if (e.down) clearLock(s, hue);
            return true;
        }
        if (b == Btn::A) {
            if (e.down) auditionStep(s);
        } else if (b == Btn::B) {
            const ClipHit p = pattern(s);
            if (e.down) {
                if (s.refusedWhileLocked()) {
                    // The tape is locked: no ring for something that cannot happen.
                } else if (p && (lockedSteps(*p.clip) >> cursorStep(s)) & 1u) {
                    hold_.begin(kHoldClearLocks, s.time);   // update() clears when the ring is full
                } else {
                    s.say("no locks on this step");
                }
            } else if (hold_.down() == kHoldClearLocks && hold_.release() != 0) {
                s.say("hold to clear the step's locks");
            }
        } else if (b == Btn::Y) {
            if (e.down) copyLocks(s);
        } else if (b == Btn::X) {
            if (e.down) pasteLocks(s);
        }
        return true;
    }
    switch (b) {
    case Btn::Left:
    case Btn::Right:
        // Round the loop: lock mode stays in its pattern.
        if (e.down) {
            endGesture();
            stepOn(s, b == Btn::Left ? -1 : 1);
        }
        return true;
    case Btn::L1:
    case Btn::R1:
        if (e.down) turnLockPage(s, b == Btn::L1 ? -1 : 1);
        return true;
    default: return false;   // Select, and the rows on up and down, as usual
    }
}

// ---- hearing a step ----

void NotesRoom::restoreLocks(Studio& s) {
    for (int i = 0; i < lentCount_; ++i) {
        const Lent& l = lent_[i];
        s.engine.letParam(lentTrack_, l.slot, l.index);
    }
    lentCount_ = 0;
}

void NotesRoom::lendLocks(Studio& s) {
    restoreLocks(s);
    const ClipHit clip = clipAt(s.arr(), s.focus(), tick_);
    if (!clip || !stopped(s)) return;
    const int track = s.focus();
    const bool pat = isPattern(*clip.clip);
    const Sound& sound = s.doc.project().sounds[size_t(track)];
    for (const AutoLane& l : clip.clip->lanes) {
        if (lentCount_ >= kSoundSlots * kParamsPerModule) break;
        float v = kNoLock;
        const float lock = pat && l.slot <= 2 ? lockAt(*clip.clip, cursorStep(s), l.slot, l.param) : kNoLock;
        if (!l.curve) v = lock;
        else if (lock < 0.f && curveAwake(l, slotModule(sound, l.slot))) v = laneValueAt(l, clipLocal(*clip.clip, tick_));
        if (v < 0.f) continue;
        s.engine.holdParam(track, l.slot, l.param, v);
        lent_[lentCount_].slot = l.slot;
        lent_[lentCount_].index = l.param;
        ++lentCount_;
    }
    lentTrack_ = track;
    lentUntil_ = s.time + kAuditionSeconds;
}

// A in lock mode: the step's notes, with its locks.
void NotesRoom::auditionStep(Studio& s) {
    syncTrack(s);
    const ClipHit p = pattern(s);
    if (!p) return;
    const int64_t at = tick_ - p.clip->start;
    int heard = 0;
    for (const Note& n : p.clip->notes) {
        if (n.start != at) continue;
        audition(s, n.pitch, n.velocity);
        ++heard;
    }
    if (heard == 0) s.say("nothing on this step");
}

// ---- the strip of locks ----

// Under the steps: a dot over every step that holds a lock on anything, then four rows, one
// for each parameter of the lock page (the R2 row's while R2 shows it in lock mode). A step that
// holds a lock wears a faint box the height of its row, so even a lock near zero shows, and a
// bar inside it as high as the lock. On the step page the rows are the steps' chance (where it
// is below 100 %) and ratchet (where there is one). Eleven strokes and four names, however many
// locks there are.
void NotesRoom::drawLocks(Canvas& c, Studio& s, float x0, float x1, float top, float bottom, int64_t view0,
                          double pxPerTick, int touched) {
    const Theme& t = theme();
    const ClipHit p = pattern(s);
    if (!p) return;
    const Clip& clip = *p.clip;
    const int32_t step = patternStep(clip);
    const float stepW = float(double(step) * pxPerTick);
    auto X = [&](int64_t tick) { return float(double(x0) + double(tick - view0) * pxPerTick); };
    const int row = lockMode() && s.altRow ? 1 : 0;
    const int cur = cursorStep(s);
    const bool steps = lockPage_ == 0;   // the step page, shown or last shown

    c.line(x0, top, x1, top, t.body, stroke::kHair, Cap::Butt);
    // The cursor's step, down through the strip.
    if (cur >= 0) c.fillRect(X(clip.start + int64_t(cur) * step), top, stepW, bottom - top, hueColor(Hue::Blue).alpha(0.12f));

    // Which steps hold a lock on anything.
    const uint64_t locked = lockedSteps(clip);
    const float dotY = top + 7.f;
    if (locked != 0) {
        c.beginPath();
        for (int i = 0; i < clip.steps && i < 64; ++i) {
            if (!((locked >> i) & 1u)) continue;
            const float cx = X(clip.start + int64_t(i) * step) + stepW * 0.5f;
            c.moveTo(cx - 3.f, dotY);
            c.lineTo(cx + 3.f, dotY);
        }
        c.stroke(t.neutral, 6.f, Cap::Butt);
    }

    const float rowsTop = top + 15.f, rowH = (bottom - rowsTop) / 4.f;
    c.beginPath();
    for (int h = 0; h < 4; ++h) {
        const float yb = rowsTop + rowH * float(h + 1) - 2.f;
        c.moveTo(x0, yb);
        c.lineTo(x1, yb);
    }
    c.stroke(t.body.alpha(0.7f), 1.f, Cap::Butt);

    // The step page's two rows, from the notes in one pass.
    float chance[kMaxPatternSteps], ratchet[kMaxPatternSteps];
    if (steps) {
        bool seen[kMaxPatternSteps] = {};
        for (int i = 0; i < kMaxPatternSteps; ++i) chance[i] = ratchet[i] = kNoLock;
        for (const Note& n : clip.notes) {
            if (n.start < 0 || n.start >= clip.loopLength) continue;
            const int i = int(n.start / step);
            if (i >= kMaxPatternSteps || seen[i]) continue;
            seen[i] = true;
            if (n.chance < 100) chance[i] = float(n.chance) / 100.f;
            if (n.ratchet > 1) ratchet[i] = float(std::min<int>(n.ratchet, kMaxStepRatchet) - 1) / float(kMaxStepRatchet - 1);
        }
    }

    const Hue hues[4] = {Hue::Blue, Hue::Green, Hue::White, Hue::Orange};
    for (int h = 0; h < 4; ++h) {
        const char* label = nullptr;
        float v[kMaxPatternSteps];
        if (steps) {
            if (h > 1 || row == 1) continue;
            label = h == 0 ? "chance" : "ratchet";
            for (int i = 0; i < clip.steps && i < kMaxPatternSteps; ++i) v[i] = h == 0 ? chance[i] : ratchet[i];
        } else {
            int slot = 0, index = 0;
            const ParamInfo* info = lockParam(s, lockPage_, row, h, &slot, &index);
            if (!info) continue;
            label = info->name;
            for (int i = 0; i < clip.steps && i < kMaxPatternSteps; ++i) v[i] = lockAt(clip, i, slot, index);
        }
        const Color col = hueColor(hues[h]);
        const float yb = rowsTop + rowH * float(h + 1) - 2.f, full = rowH - 5.f;
        const float wide = std::max(3.f, stepW - 8.f);
        bool any = false;
        for (int i = 0; i < clip.steps && i < kMaxPatternSteps; ++i) any = any || v[i] >= 0.f;
        for (int pass = 0; pass < 2 && any; ++pass) {
            c.beginPath();
            for (int i = 0; i < clip.steps && i < kMaxPatternSteps; ++i) {
                if (v[i] < 0.f) continue;
                const float cx = X(clip.start + int64_t(i) * step) + stepW * 0.5f;
                c.moveTo(cx, yb);
                c.lineTo(cx, yb - (pass == 0 ? full : std::max(2.f, full * v[i])));
            }
            if (pass == 0) c.stroke(col.alpha(lockMode() ? 0.22f : 0.14f), wide, Cap::Butt);
            else c.stroke(lockMode() || touched == h ? col : col.alpha(0.6f), wide, Cap::Butt);
        }
        char name[24];
        upperInto(name, sizeof name, label);
        c.text(x0 - 8.f, yb - rowH * 0.5f + 3.f, name, Font::Medium, 10.f, lockMode() ? col : col.alpha(0.6f),
               AlignRight | AlignMiddle, 1.f);
    }
}

}  // namespace nr
