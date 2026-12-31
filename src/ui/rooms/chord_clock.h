// SPDX-License-Identifier: GPL-3.0-or-later
// The clock face (DESIGN.md section 7, "Shape"): one chord on a ring of the twelve notes, C at
// twelve o'clock, with a coloured hand for each of its four lowest voices. A colour's stick, or its
// button held with the D-pad, moves that voice round the clock a semitone at a time; passing twelve
// takes it into the next octave. A fifth voice (a ninth, a chord with two extensions) is a pale hand
// that stays where it is: there are four colours.
//
// It opens on a chord of the kept list from the chord surface (Select + Up held) and on a chord of
// the lane from TAPE (A on it), over the scene and the parameter band, in either position of the
// slider. The chord before it in the list or on the lane stands behind it in outline, so a
// progression can be led by moving a voice or two:
//   a colour's stick              its voice, a semitone a push
//   a colour held + D-pad         left / right a semitone, up / down an octave
//   Select + a colour             that voice back to where the chord has it
//   D-pad left / right            the chord before / after
//   A   hear it                   Y   duplicate: the next chord starts from this one
//   B   done
// One turn of one voice is one undo step. Start, F1, F2, and Menu do what they always do; going to
// another room closes the clock.
#pragma once

#include <vector>

#include "gfx/canvas.h"
#include "ui/kit/chrome.h"
#include "ui/rooms/chord_ear.h"
#include "ui/rooms/edit_run.h"
#include "ui/rooms/params.h"

namespace nr {

class ChordClock {
public:
    ChordClock() : hands_(*this) {}

    bool isOpen() const { return open_; }
    // On the chord asked for (Studio::clockAsked). Nothing opens when there is none there.
    void open(Studio& s, const ClockRequest& at);
    void close(Studio& s);
    // Every edge but Menu, Start, F1, and F2 while it is open.
    void button(Studio& s, const BtnEvent& e);
    void sticks(Studio& s, const float axes[4]);
    void update(Studio& s);
    void draw(Canvas& c, const Studio& s) const;
    void cells(const Studio& s, kit::CellView out[4]) const;
    void hints(const Studio& s, std::vector<kit::Hint>& out) const;

    // ---- for the tests ----
    const ClockRequest& at() const { return at_; }
    // The chord on the clock; null when it is not open or its chord has gone.
    const Chord* chord(const Studio& s) const;

private:
    class Hands : public PageModel {
    public:
        explicit Hands(ChordClock& clock) : clock_(clock) {}
        int pageCount(const Studio&) const override { return 1; }
        std::string pageName(const Studio&, int) const override { return "clock"; }
        CellInfo cell(const Studio& s, int page, int row, int hue) const override;
        float norm(const Studio& s, int page, int row, int hue) const override;
        std::string text(const Studio& s, int page, int row, int hue) const override;
        bool nudge(Studio&, int, int, int, float) override { return false; }
        bool step(Studio& s, int, int, int hue, int steps) override { return clock_.turn(s, hue, steps); }
        bool reset(Studio& s, int page, int row, int hue) override;
        void released(Studio&, int, int, int) override { clock_.run_.end(); }

    private:
        ChordClock& clock_;
    };

    bool turn(Studio& s, int voice, int semitones);
    bool put(Studio& s, const Arrangement& base, const char* label, const Chord& next);
    bool step(Studio& s, int dir);
    void duplicate(Studio& s);
    int index(const Studio& s) const;    // in the list or the lane; -1 when it has gone
    int count(const Studio& s) const;
    const Chord* chordAt(const Arrangement& a, int index) const;

    bool open_ = false;
    ClockRequest at_;
    Hands hands_;
    ParamController params_;
    EditRun run_;
    ChordEar ear_;
    struct Held {
        bool down = false, used = false;
        double at = 0.0;
    };
    Held held_[4];   // the colour buttons
};

}  // namespace nr
