// SPDX-License-Identifier: GPL-3.0-or-later
// TAPE: the machine, a bar ruler with the markers, and the eight tracks scrolling under a fixed
// playhead. This is where a song is arranged: pieces of tape (clips and regions) are selected,
// cut, lifted, copied, dropped, joined, printed, and bounced here.
//
// Parameters, main row: blue position (scrub: the tape is heard as it is pulled), green loop
// length, white tape speed, orange click level. R2 row: blue tempo (committed when the stick
// comes back), green loop start, white zoom (1 to 64 bars across), orange snap (grid or free).
//
// What an edit applies to. With a selection: the selection. Without one: the piece under the
// playhead on the focused track, which is the clip there, or the region where there is no
// clip; right at a cut, the piece after the cut.
//
// The selection (Studio::tapeSel) is stretched with Select held: from where the playhead was
// when Select went down to where it is now, and from the track that was focused then to the
// one that is focused now. Its edges fall on the grid: the bar, or the division of it that
// the zoom shows (snapTicks), unless snap is "free". Stretched over tracks only, it takes the
// span of the piece under the playhead. It stays until Select is tapped, or it is lifted.
//
// Buttons (EDIT). Anything that takes work off the tape wants a hold of half a second, with a
// ring that fills (ui/kit/hold.h); the tap of the same button does something harmless.
//   D-pad left / right   the playhead one grid step      up / down   the previous / next track
//   L1 / R1              the playhead a bar back / on
//   A                    loop on / off at this bar; with a selection, loop the selection
//   B                    tap: copy                        hold: lift (copy, and take off the tape)
//   X                    tap: split at the playhead (a selection: at its edges)
//                        hold: print the clip under the playhead
//   Y                    copy
//   Select (hold) + move stretch the selection            Select (tap)   let it go
//   Select + Y           drop what was copied or lifted at the playhead, on the focused track
//                        and the tracks below it; hold to drop over pieces that are in the way
//   Select + X           tap: join                        hold: bounce the other tracks to this one
//   Select + A           tap: drop a marker here          hold: delete the marker here
//   Select + L1 / R1     the playhead to the previous / next marker (or the start of the tape)
//   Select + B           sample the selection: its tracks as they are heard, rendered in the
//                        background into a new sample for Drift and Flotsam; the keyboard comes
//                        up at once with a made-up name (R1 keeps it under the name typed, L1
//                        lets it go). Nothing on the tape changes, so no hold.
//   R2 (held) + A / X    on a toy clip (or a selection with some): re-roll, vary on / off
//   R2 (held) + Y        ... hold: turn them into notes
//   L3                   the playhead to the start of the tape  Select + L3   loop length back to 2 bars
//   R3                   tape speed back to 1.00                Select + R3   the click off
// F1 with a selection records only inside it (app/recorder.h).
//
// The chord lane (wave 12, tape_lane.cpp) is the row above the first track: up from track 1 goes to
// it and down comes back; the focus stays on track 1 meanwhile. There
//   green   the chord under the playhead, through the kept list (or the key's chords while that is
//           empty); on empty lane, the chord A will place
//   white   its length, a grid step a push
//   A       on empty lane: place the chord, a bar long or as far as the next one, and go on past it;
//           the kept list goes down in its order. On a chord: the clock face (chord_clock.h). With a
//           selection: place it over the selection (hold, where chords are in the way)
//   B, X, Y copy and lift, split, copy, as on a track; Select + Y drops chords on the lane from anywhere
// A selection may start or end on the lane, and then takes its chords along with the tracks'.
//
// Select and R2 held together show the settings of the clips an edit would apply to
// (ui/rooms/clip_row.h): whether they follow the chords, and the chord they were written on.
//
// What a cut, a join, and a drop do to notes, loops, and reversed audio is written at the top
// of model/tape_edit.h.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "model/chord_lane.h"
#include "model/tape_edit.h"
#include "ui/kit/hold.h"
#include "ui/kit/keyboard.h"
#include "ui/rooms/chord_ear.h"
#include "ui/rooms/clip_row.h"
#include "ui/rooms/edit_run.h"
#include "ui/rooms/page_model.h"
#include "ui/rooms/room.h"

namespace nr {

// A point of the tape in both units.
struct TapePoint {
    int64_t tick = 0;
    int64_t frame = 0;
};

class TapeRoom : public Room {
public:
    // What a hold is for (kit::Hold's `what`).
    enum HoldFor : int { kNone = 0, kLift = 1, kPrint = 2, kBounce = 3, kMarker = 4, kDrop = 5, kToyNotes = 6, kPlace = 7 };

    TapeRoom();

    RoomId id() const override { return RoomId::Tape; }
    PageModel* model() override { return &pages_; }
    void enter(Studio& s) override;
    bool button(Studio& s, const BtnEvent& e) override;
    void update(Studio& s) override;
    void letGo(Studio& s) override;
    bool selectResets() const override { return false; }
    void draw(Canvas& c, Studio& s, int touched) override;
    void hints(const Studio& s, std::vector<kit::Hint>& out) const override;

    bool ownsSticks(const Studio& s) const override { return naming_.isOpen(); }

    // ---- what the tests and the hint bar read ----
    const TapeClipboard& clipboard() const { return clipboard_; }
    const ChordClipboard& chordsInHand() const { return chordHand_; }
    bool onLane() const { return onLane_; }   // the cursor is on the chord lane
    // The keyboard naming a new sample (Select + B), up while it is being named.
    const kit::Keyboard& sampleKeyboard() const { return naming_; }
    // The hold in progress: what it is for (HoldFor) and how full its ring is.
    int holding() const { return hold_.holding(); }
    float holdProgress(const Studio& s) const { return hold_.progress(s.time); }
    // The grid step the D-pad moves by and the selection's edges fall on, in ticks: a bar from
    // eight bars across, a beat at four, half a beat at two, a quarter of a beat at one.
    static int64_t gridTicks(const Studio& s);
    // The playhead as a point of the tape, to the nearest tick.
    static TapePoint playhead(const Studio& s);

private:
    class Pages : public PageModel {
    public:
        explicit Pages(TapeRoom& room) : room_(room) {}
        int pageCount(const Studio&) const override { return 1; }
        std::string pageName(const Studio&, int) const override { return room_.onLane_ ? "chords" : "tape"; }
        CellInfo cell(const Studio& s, int page, int row, int hue) const override;
        float norm(const Studio& s, int page, int row, int hue) const override;
        std::string text(const Studio& s, int page, int row, int hue) const override;
        bool nudge(Studio& s, int page, int row, int hue, float delta) override;
        bool step(Studio& s, int page, int row, int hue, int steps) override;
        bool reset(Studio& s, int page, int row, int hue) override;
        void released(Studio& s, int page, int row, int hue) override;

        int loopChoice(const Studio& s) const;
        int loopBars(const Studio& s) const;

    private:
        bool setLoopBars(Studio& s, int choice);
        bool moveLoop(Studio& s, int64_t toBar);
        bool setRate(Studio& s, float raw);
        bool commitTempo(Studio& s, double bpm);
        bool setZoom(Studio& s, int choice);

        TapeRoom& room_;
        int defaultChoice_ = 1;   // two bars, until a loop exists
        bool tempoPending_ = false;
        double pendingBpm_ = 100.0;
        float rawRate_ = 1.f;
    };
    friend class Pages;

    int row(const Studio& s) const { return onLane_ ? -1 : s.focus(); }   // the cursor's row

    // ---- the selection ----
    TapePoint edge(const Studio& s) const;          // the playhead, on the grid unless snap is free
    void stretch(Studio& s);                        // from the anchor to the playhead and the focus
    void letSelectionGo(Studio& s);
    void watchTape(Studio& s);                      // another tape, or another tempo, under the selection

    // ---- moves ----
    void stepPlayhead(Studio& s, int dir);
    void jumpMarker(Studio& s, int dir);
    // L3 or R3 (left), with Select or not: put a value of that stick back (tape_room.cpp).
    void stickReset(Studio& s, bool left, bool select);

    // ---- edits; each is one undo step ----
    void toggleLoop(Studio& s);
    bool copy(Studio& s, bool announce);
    void lift(Studio& s);
    void drop(Studio& s, bool over);
    void split(Studio& s);
    void join(Studio& s);
    void print(Studio& s);
    void bounce(Studio& s);
    void sample(Studio& s);                         // Select + B (tape_room.cpp)
    bool namingButton(Studio& s, const BtnEvent& e);   // while the keyboard is up
    void addMarkerHere(Studio& s);
    void deleteMarkerHere(Studio& s);
    int64_t markerSlack(const Studio& s) const;     // how near the playhead a marker counts as "here"

    // R2 held over toy clips (model/toy_clip.h): their own edits, before the rest see the button.
    bool toyButton(Studio& s, const BtnEvent& e);

    void fire(Studio& s, int what);                 // a hold completed
    const char* holdLabel(int what) const;
    // The piece an edit without a selection applies to: the one under the playhead, or, while
    // a button is down, the one that was under it when the button went down. A tape that is
    // running moves on during a hold; the piece that was meant does not change.
    PieceHit pieceMeant(const Studio& s) const;

    // ---- the chord lane, and the clips' settings (tape_lane.cpp) ----
    std::vector<uint32_t> clipsMeant(const Studio& s) const;
    bool clipRowShows(const Studio& s) const;
    int laneIndex(const Studio& s) const;           // the chord under the playhead, or -1
    Chord lanePick(const Studio& s) const;
    std::string laneName(const Studio& s, const Chord& c) const;
    CellInfo laneCell(const Studio& s, int hue) const;
    float laneNorm(const Studio& s, int hue) const;
    std::string laneText(const Studio& s, int hue) const;
    bool laneStep(Studio& s, int hue, int steps);
    void placeChord(Studio& s, bool over);
    bool laneBlocked(const Studio& s) const;        // a selection A would place over chords
    void openClock(Studio& s);
    ChordClipboard chordsMeant(const Studio& s) const;
    void liftChord(Studio& s);
    void drawChordLane(Canvas& c, const Studio& s, double pos, double pxPerFrame, float cx, float x0, float x1,
                       float top, float h);

    void drawLaneContent(Canvas& c, Studio& s, int track, float ly, double pos, double pxPerFrame, float cx,
                         float x0, float x1);
    void drawRuler(Canvas& c, const Studio& s, double pos, double pxPerFrame, float cx, float x0, float x1,
                   float rulerY, float lanesY, float lanesBottom);

    Pages pages_;
    std::vector<float> upper_;   // scratch for a region's outline

    // Select: held, and what has happened under it.
    bool selectHeld_ = false, selectMoved_ = false, selectUsed_ = false;
    double selectAt_ = 0.0;
    TapePoint anchor_;
    int anchorTrack_ = 0;
    TapePoint lastEdge_;
    int lastFocus_ = 0;

    kit::Hold hold_;
    Btn holdButton_ = Btn::Count;   // the button whose release ends the hold, or is the tap
    int tapOnly_ = kNone;           // its tap, where holding would do nothing and no ring runs
    PieceHit meant_;                // the piece under the playhead when that button went down
    std::vector<uint32_t> meantToys_;   // ... and the toys R2 + Y was pressed for
    bool ownFocusChange_ = false;   // the D-pad just moved the focus: the Desk's letGo() is for that

    TapeClipboard clipboard_;
    ChordClipboard chordHand_;          // the chords copied with it, or alone
    bool onLane_ = false;
    int pick_ = 0;                      // the chord A places next, in laneChoices()
    int64_t meantChord_ = -1;           // on the lane: the tick under the playhead when a button went down
    EditRun laneRun_;
    ClipRow clipRow_;
    ChordEar ear_;
    kit::Keyboard naming_;              // names a new sample
    std::string offered_;               // the name it was offered with
    uint32_t seenTape_ = 0xFFFFFFFFu;   // Studio::tapeSerial when the room last looked
    double seenBpm_ = 0.0;
};

}  // namespace nr
