// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/help/tips.h"

#include <cstring>

namespace nr {

// In the order they are offered: the two ways round first, then each room's own, then the rest.
// Each is true of the app as built (docs/controls.md); the slider is the physical one.
const Tip kTips[] = {
    {"rooms", "any", "any", 0, "hold Menu and press the D-pad: another room"},
    {"sheet", "any", "any", 0, "tap Menu, then controls: this room's buttons"},

    {"sound-sticks", "sound", "edit", 0, "push a stick further and its cell moves faster"},
    {"sound-pages", "sound", "edit", 0, "L1 and R1 turn the pages: sound, effects, patch"},
    {"sound-pick", "sound", "edit", 0, "hold Select: everything that fits this page"},
    {"sound-patch", "sound", "edit", 0, "last page, PATCH: whole sounds, ready to load"},
    {"sound-row", "sound", "edit", 0, "tap R2: this page's second row of four"},
    {"sound-motion", "sound", "edit", 0, "MOD A, Tiller, L3: it keeps how your stick moves"},

    {"tape-loop", "tape", "edit", 0, "A loops this bar; the green stick sets its length"},
    {"tape-lift", "tape", "edit", 0, "B copies, hold B to lift; Select + Y drops it"},
    {"tape-home", "tape", "edit", 0, "press the left stick in: back to the start"},
    {"tape-select", "tape", "edit", 0, "hold Select and move: a stretch of tape to edit"},

    {"mix-mute", "mix", "edit", 0, "Y X B A mute four tracks; with Select, solo"},
    {"mix-pan", "mix", "edit", 0, "hold R2 on a levels page: the sticks pan"},
    {"mix-sections", "mix", "edit", 0, "D-pad up and down: levels, sends, effects, master"},

    {"notes-place", "notes", "edit", 0, "A places a note, B takes it away again"},
    {"notes-pattern", "notes", "edit", 0, "Select + A on empty tape: sixteen steps to fill"},
    {"notes-moves", "notes", "edit", 0, "tap R3: draw how the sound moves in this clip"},
    {"notes-steps", "notes", "play", 0, "tape stopped: each key writes a note and steps on"},

    {"play-octave", "not-notes", "play", 3, "L1 and R1: the keys an octave down or up"},
    {"play-chords", "not-notes", "play", 1, "Select + L1 or R1: chords on the eight buttons"},
    {"play-perform", "not-notes", "play", 1, "hold Select: strum, slop, and the arpeggio"},
    {"play-slots", "not-notes", "play", 0, "Select + a button keeps this sound, or recalls it"},
    {"play-banks", "not-notes", "play", 2, "R1: pads 9 to 16; L1: back to pads 1 to 8"},

    {"undo", "any", "any", 0, "F2 undoes, Select + F2 redoes: tides go both ways"},
    {"record", "any", "any", 0, "F1 records on the focused track; F1 again stops"},
    {"tracks", "any", "any", 0, "hold Menu and tap L1 or R1: another track"},
    {"slider", "any", "edit", 0, "slider up: the eight buttons play notes"},
    {"borrow", "any", "edit", 0, "hold L2 to play without moving the slider"},
};
const int kTipCount = int(sizeof kTips / sizeof kTips[0]);

bool TipGiver::fits(const Tip& t, RoomId room, bool play, bool drums, bool chords) {
    if (std::strcmp(t.slider, "edit") == 0 && play) return false;
    if (std::strcmp(t.slider, "play") == 0 && !play) return false;
    if ((t.track == 1 || t.track == 3) && drums) return false;
    if (t.track == 2 && !drums) return false;
    if (t.track == 3 && chords) return false;
    if (std::strcmp(t.room, "any") == 0) return true;
    if (std::strcmp(t.room, "not-notes") == 0) return room != RoomId::Notes;
    return std::strcmp(t.room, roomName(room)) == 0;
}

void TipGiver::end(double now) {
    showing_ = -1;
    lastEnd_ = now;
}

void TipGiver::update(const TipMoment& m) {
    if (seen_.size() != size_t(kTipCount)) seen_.resize(size_t(kTipCount), false);
    if (session_.size() != size_t(kTipCount)) session_.resize(size_t(kTipCount), false);
    if (!started_) {
        // The session starts now: the first quiet moment is counted from here.
        started_ = true;
        lastInput_ = m.now;
    }
    if (m.input) lastInput_ = m.now;
    if (showing_ >= 0) {
        // Anything pressed, a message, a recording, or something opened: it goes at once.
        if (m.input || !m.quiet || !m.active) end(m.now);
        else if (m.now - shownAt_ >= kShowSeconds) end(m.now);
        return;
    }
    if (!m.active || !m.quiet || m.now - lastInput_ < kQuietSeconds || m.now - lastEnd_ < kGapSeconds) return;
    // The first tip that fits and has never been seen; failing that, the first not shown today.
    int pick = -1;
    for (int pass = 0; pass < 2 && pick < 0; ++pass) {
        for (int i = 0; i < kTipCount && pick < 0; ++i) {
            if (session_[size_t(i)] || (pass == 0 && seen_[size_t(i)])) continue;
            if (fits(kTips[i], m.room, m.play, m.drums, m.chords)) pick = i;
        }
    }
    if (pick < 0) return;
    showing_ = pick;
    shownAt_ = m.now;
    session_[size_t(pick)] = true;
    if (!seen_[size_t(pick)]) {
        seen_[size_t(pick)] = true;
        seenChanged_ = true;
    }
}

float TipGiver::alpha(double now) const {
    if (showing_ < 0) return 0.f;
    const double t = now - shownAt_;
    if (t < 0.0) return 0.f;
    if (t < 0.25) return float(t / 0.25);
    const double left = kShowSeconds - t;
    if (left < kFadeSeconds) return left <= 0.0 ? 0.f : float(left / kFadeSeconds);
    return 1.f;
}

void TipGiver::setSeen(const std::string& ids) {
    seen_.assign(size_t(kTipCount), false);
    size_t i = 0;
    while (i <= ids.size()) {
        size_t j = ids.find(',', i);
        if (j == std::string::npos) j = ids.size();
        const std::string id = ids.substr(i, j - i);
        for (int k = 0; k < kTipCount; ++k)
            if (id == kTips[k].id) seen_[size_t(k)] = true;
        i = j + 1;
    }
}

std::string TipGiver::seenText() const {
    std::string out;
    for (int k = 0; k < kTipCount && size_t(k) < seen_.size(); ++k) {
        if (!seen_[size_t(k)]) continue;
        if (!out.empty()) out += ',';
        out += kTips[k].id;
    }
    return out;
}

bool TipGiver::takeSeenChanged() {
    const bool was = seenChanged_;
    seenChanged_ = false;
    return was;
}

bool TipGiver::seen(int tip) const { return tip >= 0 && size_t(tip) < seen_.size() && seen_[size_t(tip)]; }
bool TipGiver::shownThisSession(int tip) const {
    return tip >= 0 && size_t(tip) < session_.size() && session_[size_t(tip)];
}

}  // namespace nr
