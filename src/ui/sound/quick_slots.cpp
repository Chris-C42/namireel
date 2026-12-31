// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/sound/quick_slots.h"

#include <cstdio>

#include "model/compare.h"
#include "ui/kit/draw.h"
#include "ui/rooms/chord_surface.h"
#include "ui/theme.h"

namespace nr {

namespace {

constexpr int kKeep = 1, kEmpty = 2;     // what the ring is for
constexpr double kShowSeconds = 1.6;     // the slots stay this long after a change
constexpr float kRowH = 44.f;

const Sound& trackSound(const Studio& s) { return s.doc.project().sounds[(size_t)s.focus()]; }
const Sound* held(const Studio& s, int slot) {
    return s.doc.project().quick[(size_t)s.focus()][(size_t)slot].get();
}

std::string slotWords(int slot) { return "slot " + std::to_string(slot + 1); }

// Puts the track's sound in a slot, saying so. False when there is nothing to keep.
bool keepIn(Studio& s, int slot) {
    const Sound& snd = trackSound(s);
    if (snd.instrument.id.empty()) {
        s.say("no sound to keep");
        return false;
    }
    s.doc.setQuickSlot(s.focus(), slot, &snd);
    s.say("kept in " + slotWords(slot) + ": " + quickName(s, snd));
    return true;
}

// The button a slot is behind.
void buttonMark(Canvas& c, float x, float cy, int slot) {
    static const int kArms[4] = {kit::kArmDown, kit::kArmLeft, kit::kArmUp, kit::kArmRight};
    static const char* const kFace[4] = {"B", "Y", "X", "A"};
    if (slot < 4) kit::dpadGlyph(c, x, cy, kArms[slot], false);
    else kit::keyCap(c, x, cy, kFace[slot - 4], false);
}

// One slot's line: its button, number, name, and instrument; a dot when the track has it now.
void slotRow(Canvas& c, const Studio& s, int slot, float x, float y, float w, const char* emptyText) {
    const Theme& t = theme();
    const float cy = y + kRowH * 0.5f, base = cy + 8.f;
    buttonMark(c, x + 14.f, cy, slot);
    char num[12];
    std::snprintf(num, sizeof num, "%d", slot + 1);
    const Sound* q = held(s, slot);
    const bool on = q && sameAsSlot(trackSound(s), *q);
    c.text(x + 72.f, base - 1.f, num, Font::Light, 20.f, on ? t.neutral : kit::dim(), AlignRight | AlignBaseline);
    if (!q) {
        c.text(x + 88.f, base, emptyText, Font::Light, 20.f, kit::faint(), AlignLeft | AlignBaseline);
        return;
    }
    if (on) c.fillCircle(x + 94.f, cy, 4.5f, t.neutral);
    const ModuleInfo* m = s.registry.find(q->instrument.id.c_str());
    kit::fitText(c, x + 108.f, base, quickName(s, *q), Font::Regular, type::kBody, w - 210.f, on ? t.neutral : kit::dim());
    kit::caps(c, x + w - 16.f, base - 3.f, m ? m->name : "missing", 11.f, kit::faint(), AlignRight | AlignBaseline);
}

}  // namespace

bool quickLayer(const Studio& s) {
    return s.play && s.isHeld(Btn::Select) && (!ChordSurface::on(s) || s.isHeld(Btn::R2));
}

Sound withSlot(const Sound& on, const Sound& slot) {
    Sound out = slot;
    out.surface = on.surface;
    out.perform = on.perform;
    return out;
}

bool sameAsSlot(const Sound& on, const Sound& slot) {
    return equal(on.instrument, slot.instrument) && equal(on.fx[0], slot.fx[0]) && equal(on.fx[1], slot.fx[1]) &&
           equal(on.mod, slot.mod) && equal(on.modB, slot.modB) && on.octave == slot.octave;
}

const char* quickName(const Studio& s, const Sound& slot) {
    if (!slot.name.empty()) return slot.name.c_str();
    const ModuleInfo* m = s.registry.find(slot.instrument.id.c_str());
    return m ? m->name : "missing";
}

// ---- the PLAY layer ----

void QuickSlots::press(Studio& s, int slot) {
    if (slot < 0 || slot >= kQuickSlots) return;
    const int track = s.focus();
    const Sound* q = held(s, slot);
    if (!q) {
        keepIn(s, slot);
        return;
    }
    const std::string words = slotWords(slot) + ": " + quickName(s, *q);
    const Sound& now = trackSound(s);
    if (sameAsSlot(now, *q) && now.name == q->name) {
        s.say(words);
        return;
    }
    // While the sound on the track is safe in a slot, one switch after another is one undo step.
    bool safe = false;
    for (int k = 0; k < kQuickSlots && !safe; ++k) {
        const Sound* other = held(s, k);
        safe = other && sameAsSlot(now, *other);
    }
    uint32_t& run = run_[track & 7];
    if (!safe || run == 0) run = s.doc.newRun();
    // As for a patch: what leaves a slot of the sound goes on the shelf.
    s.shelf.watch(s.doc.project());
    s.doc.setSoundInRun(track, withSlot(now, *q), words.c_str(), run);
    s.shelf.watch(s.doc.project());
    s.say(words);
}

void QuickSlots::draw(Canvas& c, const Studio& s) const {
    const Theme& t = theme();
    const Rect a = layout::kScene;
    const float h = 48.f + kRowH * 4.f + 10.f, x = a.x + layout::kMargin, w = a.w - 2.f * layout::kMargin;
    const float y = a.bottom() - h - 8.f;
    c.fillRoundedRect(x, y, w, h, 14.f, t.panel);
    c.strokeRoundedRect(x + 0.75f, y + 0.75f, w - 1.5f, h - 1.5f, 14.f, t.body, stroke::kHair);
    char title[32];
    std::snprintf(title, sizeof title, "patch slots  t%d", (s.focus() & 7) + 1);
    kit::caps(c, x + 20.f, y + 32.f, title, 14.f, kit::dim());
    kit::caps(c, x + w - 20.f, y + 32.f, "an empty one keeps this sound", 12.f, kit::dim(), AlignRight | AlignBaseline);
    const float colW = w * 0.5f;
    for (int k = 0; k < kQuickSlots; ++k)
        slotRow(c, s, k, x + 6.f + colW * float(k / 4), y + 48.f + kRowH * float(k % 4), colW - 12.f, "empty");
}

// ---- the PATCH page ----

bool SlotKeeper::pick(Studio& s, int slot) {
    slot = clamp(slot, 0, kQuickSlots - 1);
    shownUntil_ = s.time + kShowSeconds;
    if (slot == slot_) return false;
    hold_.cancel();   // the ring belongs to the slot it started on
    slot_ = slot;
    return true;
}

void SlotKeeper::keep(Studio& s) {
    keepIn(s, slot_);
    shownUntil_ = s.time + kShowSeconds;
}

void SlotKeeper::pressKeep(Studio& s) {
    const Sound* q = held(s, slot_);
    // An empty slot takes the sound at once, and so does one that has it already.
    if (!q || sameAsSlot(trackSound(s), *q)) keep(s);
    else hold_.begin(kKeep, s.time);
}

void SlotKeeper::releaseKeep(Studio& s) {
    if (hold_.release() == kKeep) s.say("hold to replace " + slotWords(slot_));
}

void SlotKeeper::pressEmpty(Studio& s) {
    if (held(s, slot_)) hold_.begin(kEmpty, s.time);
    else s.say(slotWords(slot_) + " is empty");
}

void SlotKeeper::releaseEmpty(Studio& s) {
    if (hold_.release() == kEmpty) s.say("hold to empty " + slotWords(slot_));
}

void SlotKeeper::update(Studio& s) {
    const int what = hold_.update(s.time);
    if (what == kKeep) keep(s);
    if (what != kEmpty) return;
    s.doc.setQuickSlot(s.focus(), slot_, nullptr);
    s.say("emptied " + slotWords(slot_));
    shownUntil_ = s.time + kShowSeconds;
}

bool SlotKeeper::showing(const Studio& s) const {
    return !s.play && (s.isHeld(Btn::Select) || s.time < shownUntil_ || holding());
}

void SlotKeeper::draw(Canvas& c, const Studio& s, const Rect& a) const {
    const Theme& t = theme();
    const bool ring = holding();
    c.fillRoundedRect(a.x, a.y, a.w, a.h, 14.f, t.panel);
    c.strokeRoundedRect(a.x + 0.75f, a.y + 0.75f, a.w - 1.5f, a.h - 1.5f, 14.f, ring ? t.neutral : t.body,
                        ring ? stroke::kLine : stroke::kHair);
    char title[32];
    std::snprintf(title, sizeof title, "slots  t%d", (s.focus() & 7) + 1);
    kit::caps(c, a.x + 16.f, a.y + 23.f, title, 12.f, kit::dim());
    const float top = a.y + a.h - kRowH * float(kQuickSlots) - 2.f;
    const float ry = top + kRowH * float(slot_);
    c.fillRoundedRect(a.x + 6.f, ry + 3.f, a.w - 12.f, kRowH - 6.f, 9.f, kit::raised());
    c.fillRoundedRect(a.x + 10.f, ry + 11.f, 4.f, kRowH - 22.f, 2.f, hueColor(2));   // the white cell moves it
    for (int k = 0; k < kQuickSlots; ++k)
        slotRow(c, s, k, a.x + 6.f, top + kRowH * float(k), a.w - 12.f, "empty");
    // The ring, at the end of its own slot's row.
    if (ring)
        kit::holdRing(c, a.right() - 116.f, ry + kRowH * 0.5f, hold_.progress(s.time),
                      hold_.holding() == kKeep ? "replace" : "empty");
}

}  // namespace nr
