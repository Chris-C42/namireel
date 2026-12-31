// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/rooms/chord_ear.h"

#include "model/chord_play.h"
#include "ui/rooms/clip_row.h"

namespace nr {

void ChordEar::play(Studio& s, const Chord& chord) {
    quiet(s);
    if (s.rec.on) return;
    int track = -1;
    for (int i = 0; i < kTracks && track < 0; ++i) {
        const int t = i == 0 ? s.focus() : (i <= s.focus() ? i - 1 : i);
        if (!s.doc.project().sounds[size_t(t)].instrument.id.empty() && !trackPlaysPads(s, t)) track = t;
    }
    if (track < 0) return;
    track_ = track;
    count_ = chordNotes(chord, s.arr().root, s.arr().scale, notes_);
    for (int i = 0; i < count_; ++i) s.engine.noteOn(track_, notes_[i], 0.7f);
    until_ = s.time + kSeconds;
}

void ChordEar::update(Studio& s) {
    if (count_ > 0 && s.time >= until_) quiet(s);
}

void ChordEar::quiet(Studio& s) {
    for (int i = 0; i < count_; ++i) s.engine.noteOff(track_, notes_[i]);
    count_ = 0;
}

}  // namespace nr
