// SPDX-License-Identifier: GPL-3.0-or-later
// The perform page: while Select is held in PLAY on a synth track, the parameter band shows the
// focused track's performance settings (model/perform.h) and the sticks set them, as on any
// page. R2 held as well shows the second row; a tap of R2 turns to the second page and back (wave 12).
// It opens on the first page.
//
//   main row (Select held)        blue strum      green speed   white slop      orange octave
//   second row (Select + R2 held) blue arpeggio   green rate    white octaves   orange gate
//
//   second page, main row         blue phrase     green let go  white lane      orange marks
//   ... second row                blue take       green length  white snap
//
// Strum: off, up, down, up + down. Speed: 4 to 120 ms between notes. Slop: 0 to 100 %, up to
// 25 ms late and 20 % of velocity either way at the top. Octave: the track's, -3 to +3, as L1
// / R1 set it on the keys (Sound::octave, so a patch keeps it). Arpeggio: off, up, down, up +
// down, random, as played. Rate: 1/4 to 1/32 with the triplets. Octaves: 1 to 4. Gate: 10 to
// 100 % of a step. (Voicing, lead or fixed, is L3 + R3 together on the chord surface.)
//
// Phrase: off, on (each key plays the track's phrase, model/phrase.h), or record: the next notes
// played are the phrase, until a bar's rest, four bars, or the cell stepped back to on. Off throws a
// recording away. With no phrase yet, on is passed over. The phrase and the arpeggio are never on
// together. Let go: the phrase stops with its key, or finishes. Lane: the track plays the chord
// lane. Marks: the keys show the lane's chord. Take: the last two phrases recorded. Length: as
// played, or 1 to 16 beats. Snap: the grid its notes are pulled to.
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

    static constexpr int kPages = 2;
    enum PhraseCell { kPhraseOff = 0, kPhraseOn = 1, kPhraseRecord = 2 };

    int pageCount(const Studio&) const override { return kPages; }
    std::string pageName(const Studio&, int page) const override { return page == 0 ? "perform" : "phrase"; }
    // The page showing; Desk turns it.
    int page() const { return page_; }
    void turnPage() { page_ = (page_ + 1) % kPages; }
    void firstPage() { page_ = 0; }
    // The track whose next phrase is listened for, or -1.
    int listening() const { return recTrack_; }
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
    // Another tape: everything is told again, and a phrase being recorded is dropped.
    void forget(Studio& s);

private:
    bool setValue(Studio& s, int page, int row, int hue, int value);
    int value(const Studio& s, int page, int row, int hue) const;
    bool setPhraseCell(Studio& s, int value);
    void stopListening(Studio& s, bool keep);
    void phrasePlayed(Studio& s, const PlayedPhrase& played);

    int page_ = 0;
    int recTrack_ = -1;
    int recId_ = 0;            // the last recording's number ...
    int wanted_ = -1;          // ... and the one whose notes are wanted; -1: none
    PerformSettings sent_[kTracks];
    bool valid_ = false;
    float carry_[kPages][2][4] = {};   // what slow stick moves have added that is not yet a whole step
};

}  // namespace nr
