// SPDX-License-Identifier: GPL-3.0-or-later
// The perform page: while Select is held in PLAY on a synth track, the parameter band shows the
// focused track's performance settings (model/perform.h) and the sticks set them, as on any
// page. R2 held as well shows the second row.
//
//   main row (Select held)        blue strum      green speed   white slop      orange octave
//   second row (Select + R2 held) blue arpeggio   green rate    white octaves   orange gate
//
// Strum: off, up, down, up + down. Speed: 4 to 120 ms between notes. Slop: 0 to 100 %, up to
// 25 ms late and 20 % of velocity either way at the top. Octave: the track's, -3 to +3, as L1
// / R1 set it on the keys (Sound::octave, so a patch keeps it). Arpeggio: off, up, down, up +
// down, random, as played. Rate: 1/4 to 1/32 with the triplets. Octaves: 1 to 4. Gate: 10 to
// 100 % of a step. (Voicing, lead or fixed, is L3 + R3 together on the chord surface.)
//
// A cell that does nothing as things stand is drawn without its colour (CellInfo::inactive):
// the arpeggio's rate, octaves, and gate while it is off; the strum and its speed while it is on.
//
// Settings are the track's, saved with the tape, and like a knob are never an undo step.
#pragma once

#include <string>

#include "ui/rooms/page_model.h"

namespace nr {

class PerformPage : public PageModel {
public:
    static constexpr int kMaxOctave = 3;   // the track's octave runs -3..+3, as on the keys

    int pageCount(const Studio&) const override { return 1; }
    std::string pageName(const Studio&, int) const override { return "perform"; }
    CellInfo cell(const Studio& s, int page, int row, int hue) const override;
    float norm(const Studio& s, int page, int row, int hue) const override;
    std::string text(const Studio& s, int page, int row, int hue) const override;
    bool nudge(Studio& s, int page, int row, int hue, float delta) override;
    bool step(Studio& s, int page, int row, int hue, int steps) override;
    bool reset(Studio& s, int page, int row, int hue) override;

    // Select + L2 in PLAY: the focused track's arpeggio off, or on again with the pattern it
    // last played ("up" at first). Says which in the status strip: "arp up", "arp off".
    static void toggleArp(Studio& s);

    // Tells the audio thread every track's settings that changed since it was last told. Once
    // a frame; after forget(), all of them.
    void sync(Studio& s);
    void forget() { valid_ = false; }

private:
    bool setValue(Studio& s, int row, int hue, int value);
    int value(const Studio& s, int row, int hue) const;

    PerformSettings sent_[kTracks];
    bool valid_ = false;
    float carry_[2][4] = {};   // what slow stick moves have added that is not yet a whole step
};

}  // namespace nr
