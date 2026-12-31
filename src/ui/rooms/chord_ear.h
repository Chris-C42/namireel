// SPDX-License-Identifier: GPL-3.0-or-later
// A chord heard for a moment while it is being chosen or shaped: on the focused track's sound, or,
// when that plays pads, on the first track that plays notes. Not while recording: the recorder
// would take it down as something played.
#pragma once

#include "model/music.h"
#include "ui/rooms/studio.h"

namespace nr {

class ChordEar {
public:
    static constexpr double kSeconds = 0.7;
    void play(Studio& s, const Chord& chord);
    void update(Studio& s);   // once a frame: lets it go when its time is up
    void quiet(Studio& s);
    bool sounding() const { return count_ > 0; }

private:
    int track_ = 0;
    int notes_[kMaxChordNotes] = {};
    int count_ = 0;
    double until_ = 0.0;
};

}  // namespace nr
