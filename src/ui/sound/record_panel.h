// SPDX-License-Identifier: GPL-3.0-or-later
// The record panel (wave 6, reworked in wave 7): the microphone into a new sample for the
// sampler it was opened from (Drift's sample, or the pad a kit's pages show). The SOUND room
// opens it from a sample list's "record" row and hands it the buttons while it is up.
//
// Its four cells take the parameter band while it is up, moved by the sticks and the D-pad like
// any page's:
//   listening, waiting, recording   blue gain (-12..+36 dB, digital), green threshold (-60..-6
//                                   dBFS: where a recording that starts on sound starts), white
//                                   start (at once / on sound), orange normalise (on / off)
//   the take, before it is kept     blue start, white end (the stretch kept), orange normalise
// The settings are the player's (Prefs, state.json), not the tape's.
//
//   A   listening: record (or, starting on sound, wait for it); waiting: record now;
//       recording: stop (the take waits to be trimmed); the take: hear it as it will be kept
//   B   listening: close; waiting: stop waiting; recording: stop and let it go; the take: let it go
//   R1  the take: keep it (the keyboard names it; R1 there keeps, L1 goes back to the take)
//   L1  the take: let it go
//   Y, X, and the D-pad go on to the cells (a colour button touches its cell; the D-pad steps
//   the last one touched); Select + a colour resets it.
#pragma once

#include <string>
#include <vector>

#include "gfx/canvas.h"
#include "ui/kit/chrome.h"
#include "ui/kit/keyboard.h"
#include "ui/rooms/page_model.h"
#include "ui/rooms/studio.h"

namespace nr {

// The panel's cells (PageModel): one page, its cells depending on what the microphone is doing.
class RecordCells : public PageModel {
public:
    // The room's own page count, so the Desk leaves the room's page where it is.
    int pages = 1;

    int pageCount(const Studio& s) const override { return pages; }
    std::string pageName(const Studio& s, int page) const override;
    CellInfo cell(const Studio& s, int page, int row, int hue) const override;
    float norm(const Studio& s, int page, int row, int hue) const override;
    std::string text(const Studio& s, int page, int row, int hue) const override;
    bool nudge(Studio& s, int page, int row, int hue, float delta) override;
    bool step(Studio& s, int page, int row, int hue, int steps) override;
    bool reset(Studio& s, int page, int row, int hue) override;

private:
    bool trimming(const Studio& s) const { return s.host.micState() == 4; }
    bool setGain(Studio& s, float db);
    bool setThreshold(Studio& s, float db);
    bool setTrim(Studio& s, bool end, int64_t frame);
};

class RecordPanel {
public:
    // Opens the panel: the microphone opens and its meter moves. False when there is none (the
    // host has said so).
    bool open(Studio& s);
    // Closes it. A take being named is kept under the name typed (or the one offered) when
    // `keep`; anything else under way is let go.
    void close(Studio& s, bool keep);
    bool isOpen() const { return open_; }
    bool naming() const { return naming_.isOpen(); }
    // A recording was kept and the panel closed itself: the sampler has the new sample. True
    // once, for the frame after.
    bool takeKept() {
        const bool k = kept_;
        kept_ = false;
        return k;
    }

    // Every button edge while it is open. True when the panel kept it; false lets it go on to
    // the Desk (the D-pad, Y and X, Select + a colour: the cells).
    bool button(Studio& s, const BtnEvent& e);
    void update(Studio& s);
    // The cells, while it is open and not naming.
    PageModel* model(int roomPages) {
        cells_.pages = roomPages;
        return &cells_;
    }

    void draw(Canvas& c, const Studio& s) const;
    void hints(const Studio& s, std::vector<kit::Hint>& out) const;

private:
    void drawInput(Canvas& c, const Studio& s, float x, float y, float w) const;
    void drawTake(Canvas& c, const Studio& s, float x, float y, float w) const;

    bool open_ = false;
    bool kept_ = false;
    kit::Keyboard naming_;
    std::string offered_;
    RecordCells cells_;
    bool taken_[(int)Btn::Count] = {};
};

}  // namespace nr
