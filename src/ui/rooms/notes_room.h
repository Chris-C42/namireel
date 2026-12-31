// SPDX-License-Identifier: GPL-3.0-or-later
// NOTES: the focused track's notes along the tape, with a cursor. A piano roll for a synth; for
// a drum module (ModuleKind::Drum) the same piano roll with the sixteen pads for rows, each
// named by the module ("1 kick"). Both edit the same clips the recorder writes (model/edit.h,
// rewriteNotes), so recording, loop overdubs, printing, and backwards playback need nothing
// special from this room.
//
// The four colours are the cursor's four values:
//   blue    time: where the cursor is, in grid steps      green   pitch (or pad): its row
//   white   note length                                   orange  velocity
// On a note (or with notes selected) white and orange change those notes; on empty tape they
// set what the next note placed will get. Sticks move a value at a rate; the D-pad moves the
// cursor one step or one row.
//
// EDIT:
//   A            place a note at the cursor, or pick up the note under it; held, moving the
//                cursor drags it (with notes selected, it drags the selection)
//   B            delete the note under the cursor, or the selected notes
//   X            quantize the selected notes, or the clip under the cursor, to the room's grid
//                with the player's swing and strength (ui/rooms/prefs.h)
//   Y            copy the selected notes
//   L1 / R1      the cursor a bar back / on
//   Select       held, moving the cursor stretches a selection from where it was; a tap lets
//                the selection go. With Select: X selects the clip's notes, Y pastes at the
//                cursor, B held for half a second deletes the clip (a ring fills; a tap of
//                it deletes nothing), L1 / R1 jump to the previous / next clip, A on empty tape
//                makes a pattern there and A held turns the clip into a pattern or back
//   R2 (held)    the view: blue position (the tape is heard as it is pulled, and the cursor
//                comes along), green rows (the scale's notes or all twelve), white grid step,
//                orange bars across
//
// PLAY, tape stopped, slider at PLAY: step entry. Each key (or pad) sounds and is written at the
// cursor with the current length and velocity; keys held together land on one step, and the
// cursor moves on a step when the last is let go. L2 ties (the last step's notes grow a step and
// the cursor moves on); the left stick right is a rest, left goes back a step. L1 / R1 are the
// octave, or the pad bank, as everywhere. With the tape running the keys simply play, so
// recording works as in any room.
//
// A pattern clip (model/pattern.h) is shown as its steps: the loop across the whole width, the
// cursor moving a step at a time (out of the pattern at either end), the same rows and edits as
// the roll, and the pattern's locks in a strip below. A step's chance shows as paler notes and a
// small meter over its number, a ratchet as its notes cut into that many strokes. In it, R2's
// blue is the step's length, white the number of steps (1 to 64), and orange its length on the
// tape in passes (or bars, for a loop that is not whole bars). Y copies the cursor's step, or the
// steps the selection spans: notes, chance and ratchet, and locks; Select + Y lays them on the
// cursor's step and those after it, or with a selection fills its steps with them. A tap of a
// click of the left stick (L3) turns lock mode on and off: the four colours are then a page of the
// step: first the step itself (blue chance, green ratchet), then the track's sound (instrument,
// FX 1, FX 2; L1 / R1 turn the pages, R2 shows a page's second row), and moving one sets or
// locks it on the cursor's step. Select + a colour's button clears that lock, B held clears the
// step's locks, Y copies them and X lays them on the cursor's step and moves on, A plays the
// step. Step entry in a pattern goes round its loop.
//
// A tap of R3 shows the moves (wave 11; model/automation.h, notes_curves.cpp): a strip under the notes with
// the curve of one parameter of the track's sound in the clips. The colours are then the cursor's
// time (blue) and height (green), which parameter (white), and the value of the point under the
// cursor (orange). A puts a point or drags the one there, X held draws, B deletes; Select stretches
// a selection, Y copies and Select + Y pastes, Select + B held clears the parameter's move; L1 / R1
// go through the sound's pages, with Select through the moves the clip has.
//
// Sequencer toys (wave 12; model/toy_clip.h, notes_toy.cpp): Select + X on empty tape opens the
// shelf they are chosen from. With the cursor on a toy clip its own view takes the room's place:
// the four colours are its pages, A re-rolls it, X switches vary, and Select + A held turns it into
// notes.
//
// A clip can follow the chord lane (wave 12; model/chord_follow.h): Select and R2 held together show
// its settings (ui/rooms/clip_row.h), blue whether and how it follows, green the chord it was written
// on. The lane's chords stand along the top of the roll, and beside each written note that sounds
// elsewhere a thin line where it sounds. The notes edited are the written ones; a note placed is
// heard as it will play, and step entry writes the note that will play what the key played.
//
// With the tape stopped the playhead follows the cursor, so Start plays from where the work
// is. Placing a note outside every clip makes ground for it, and a note that outgrows its
// clip makes the clip grow: see rewriteNotes.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "model/edit.h"
#include "model/pattern.h"
#include "model/toy.h"
#include "ui/kit/hold.h"
#include "ui/rooms/clip_row.h"
#include "ui/rooms/moves.h"
#include "ui/rooms/page_model.h"
#include "ui/rooms/room.h"

namespace nr {

struct ModuleInfo;

// Which pitches have a row of their own, bottom row first.
//   Scale       the notes of the tape's scale; any other pitch sits between two rows
//   AllTwelve   every semitone
//   Pads        the sixteen pads, notes 36..51; other pitches are not shown
class RowMap {
public:
    enum Kind : uint8_t { Scale = 0, AllTwelve = 1, Pads = 2 };
    static constexpr int kFirstPad = 36;
    static constexpr int kPads = 16;

    RowMap() { set(AllTwelve, 0, 0); }
    void set(Kind kind, int root, int scale);
    Kind kind() const { return kind_; }
    bool is(Kind kind, int root, int scale) const { return kind == kind_ && root == root_ && scale == scale_; }

    int rows() const { return count_; }
    int pitchOfRow(int row) const { return pitch_[clamp(row, 0, count_ - 1)]; }
    // True when the map shows this pitch at all.
    bool shows(int pitch) const { return pitch >= 0 && pitch <= 127 && half_[pitch] > kNone; }
    // Twice the row a pitch is drawn at: even on a row of its own (2 * row), odd between
    // row n and row n + 1 (2 * n + 1), and -1 below the lowest row.
    int half(int pitch) const { return half_[clamp(pitch, 0, 127)]; }
    bool onRow(int pitch) const { return shows(pitch) && (half(pitch) & 1) == 0; }
    // The pitch `rows` rows up (or down, negative) from a pitch, stopping at the top and
    // bottom rows. From between two rows the first step lands on the row next door.
    int step(int pitch, int rows) const;
    // True when step() would not have to stop short.
    bool stepFits(int pitch, int rows) const;

private:
    static constexpr int kNone = -1000;
    int target(int pitch, int rows) const;   // the row step() makes for, before it is limited
    Kind kind_ = AllTwelve;
    int root_ = 0, scale_ = 0;
    int count_ = 0;
    uint8_t pitch_[128];
    int16_t half_[128];
};

class NotesRoom : public Room {
public:
    NotesRoom();

    RoomId id() const override { return RoomId::Notes; }
    PageModel* model() override { return &pages_; }
    void enter(Studio& s) override;
    bool button(Studio& s, const BtnEvent& e) override;
    void update(Studio& s) override;
    void letGo(Studio& s) override;
    void dressCells(const Studio& s, int row, kit::CellView cells[4]) const override;
    bool selectResets() const override { return false; }
    bool dpadNudges() const override { return toyView_; }   // on a toy, as in SOUND
    bool ownsSticks(const Studio& s) const override { return toyShelf_ >= 0; }
    bool playButton(Studio& s, const BtnEvent& e) override;
    void played(Studio& s, int key, int note, bool down) override;
    bool playSticks(Studio& s, const float axes[4]) override;
    bool playHints(const Studio& s, std::vector<kit::Hint>& out) const override;
    void draw(Canvas& c, Studio& s, int touched) override;
    void hints(const Studio& s, std::vector<kit::Hint>& out) const override;

    // ---- what the tests and the hint bar read ----
    int64_t cursorTick() const { return tick_; }
    int cursorPitch() const { return pitch_; }
    int gridTicks(const Studio& s) const;
    // What the next placed note will get.
    int pendingLength(const Studio& s) const { return defSteps_ * gridTicks(s); }
    int pendingVelocity() const { return defVelocity_; }
    bool drumGrid(const Studio& s) const;
    // True while the keys (or pads) write notes at the cursor: PLAY from the slider, the tape
    // stopped.
    bool stepEntry(const Studio& s) const;
    const std::vector<NoteRef>& selection() const { return selection_; }
    int clipboardNotes() const { return int(clipboard_.size()); }
    // True while Select + B is being held towards deleting the clip.
    bool deletingClip() const { return hold_.holding() == kHoldDeleteClip; }
    int64_t viewStart() const { return viewStart_; }
    int lowestRowShown() const { return rowLow_; }
    const RowMap& rowMap(const Studio& s) const;
    // Puts the cursor somewhere (the tests' shortcut; the view follows).
    void setCursor(Studio& s, int64_t tick, int pitch);
    // What a row is called in the gutter: the note's name, or the pad's number with the drum
    // module's name for it ("1 kick"), or the number alone when the module names none.
    std::string rowName(const Studio& s, int pitch) const;

    // ---- pattern clips ----
    // The pattern the cursor is in (it then stands in its first pass), or an empty hit.
    ClipHit pattern(const Studio& s) const;
    // The cursor's step in it, from 0; -1 outside a pattern.
    int cursorStep(const Studio& s) const;
    // Lock mode: the colours are a page of the cursor's step: the step itself, or the track's
    // sound, locked on the step.
    bool lockMode() const { return page > 0 && page < kToyPage; }
    // The page lock mode shows, or showed last: 0 .. lockPageCount() - 1.
    int lockPage() const { return lockPage_; }
    // The step page (chance and ratchet), then the instrument's pages, FX 1's, and FX 2's.
    int lockPageCount(const Studio& s) const;
    // Lock mode is on the step page.
    bool stepPage() const { return lockMode() && lockPage_ == 0; }
    // What Y copied in a pattern: steps (their notes and locks), and in lock mode a step's locks.
    const CopiedSteps& copiedSteps() const { return stepClip_; }
    const CopiedSteps& copiedLocks() const { return lockClip_; }
    bool clipboardHoldsSteps() const { return clipSteps_; }

    // ---- the chord lane ----
    // Select and R2 held together: the band is the settings of the clip under the cursor.
    bool clipRowShows(const Studio& s) const {
        return s.altRow && !s.play && s.isHeld(Btn::Select) && !lockMode() && !curveMode();
    }
    // The pitch a note at the cursor would sound (a clip that follows the chords moves it).
    int soundingPitch(const Studio& s, int pitch) const;

    // ---- moves (notes_curves.cpp) ----
    static constexpr int kCurvePage = 99;   // Room::page while the moves show, past any lock page
    bool curveMode() const { return page == kCurvePage; }
    // The parameter whose move the strip shows; nullptr on a track without a sound.
    const MoveTarget* curveTarget() const;
    float cursorHeight() const { return height_; }
    // The point under the cursor (an index into its curve), or -1.
    int cursorPoint(const Studio& s) const;
    bool curveSelected() const { return curveSel_; }

    // ---- toys (notes_toy.cpp) ----
    static constexpr int kToyPage = 60;     // Room::page on a toy: this and its own page after it
    bool toyMode() const { return page >= kToyPage && page < kCurvePage; }
    // The toy clip the cursor is on, or an empty hit.
    ClipHit toy(const Studio& s) const;
    // Its view shows (and not the moves over it).
    bool toyShows(const Studio& s) const;
    int toyPage() const { return toyPage_; }
    // The toy lit on the shelf, or -1 while it is closed.
    int toyShelf() const { return toyShelf_; }

private:
    enum HoldAction { kHoldDeleteClip = 1, kHoldPattern = 2, kHoldClearLocks = 3, kHoldClearCurve = 4 };

    // One page of the sound in lock mode: a slot (0 instrument, 1 and 2 the effects) and a
    // page of its module.
    struct LockPage {
        int slot = 0;
        int page = 0;
        const ModuleInfo* info = nullptr;
    };

    class Pages : public PageModel {
    public:
        explicit Pages(NotesRoom& room) : room_(room) {}
        // Page 0 is the cursor's four values; in a pattern, pages 1.. are the lock pages.
        int pageCount(const Studio& s) const override;
        std::string pageName(const Studio&, int page) const override {
            return page == kCurvePage ? "moves" : (page >= kToyPage ? "toy" : "notes");
        }
        CellInfo cell(const Studio& s, int page, int row, int hue) const override;
        float norm(const Studio& s, int page, int row, int hue) const override;
        std::string text(const Studio& s, int page, int row, int hue) const override;
        bool nudge(Studio& s, int page, int row, int hue, float delta) override;
        bool step(Studio& s, int page, int row, int hue, int steps) override;
        bool reset(Studio&, int, int, int) override { return false; }
        void released(Studio& s, int page, int row, int hue) override;

    private:
        NotesRoom& room_;
    };
    friend class Pages;

    // A change that passes through many states and is one undo step: a drag, a length or
    // velocity being turned, a chord being stepped in, a lock being turned. It always works
    // from the arrangement it began with, so what it passes over on the way comes back when it
    // moves on.
    struct Gesture {
        // Shape: the pattern's step count turned by the stick; Chance: a step's chance.
        // The last three are the moves': points dragged, a curve drawn, points turned by orange.
        enum Kind : uint8_t { None = 0, Drag, Length, Velocity, Step, Lock, Shape, Chance, CurveDrag, CurveDraw, CurveTurn,
                              Toy };   // Toy: one of a toy's numbers turned (lockSlot says which)
        Kind kind = None;
        const char* label = "";
        ArrangementPtr base;           // the arrangement it began from
        uint64_t revision = 0;         // the document's revision after its last change
        bool committed = false;        // it has a history step
        std::vector<NoteRef> lifted;   // the notes it takes off `base`
        std::vector<Note> notes;       // the notes it puts on, as they were when it began (tape ticks)
        int64_t dTick = 0;             // how far it has moved them
        int dRows = 0;
        int amount = 0;                // steps of length, or velocity, added
        int pitch0 = 0;                // the cursor's pitch when it began
        uint32_t pattern = 0;          // the pattern clip it works in (a drag stays inside it), or 0
        int lockSlot = 0, lockParam = 0;   // Lock: the parameter, and its value now
        float lockValue = 0.f;
    };

    // ---- measures ----
    int64_t bar(const Studio& s) const { return s.ticksPerBar(); }
    int tapeGrid(const Studio& s) const;   // the room's grid on the tape, outside patterns
    int64_t tapeTicks(const Studio& s) const;
    int64_t gridFloor(const Studio& s, int64_t tick) const;
    int64_t stepped(const Studio& s, int64_t tick, int steps) const;
    bool stopped(const Studio& s) const;
    int rowsShown(const Studio& s) const;
    NoteHit under(const Studio& s) const;
    bool selected(const NoteRef& r) const;
    // The pattern clip at a tick, or an empty hit.
    ClipHit patternAt(const Studio& s, int64_t tick) const;
    // The stretch of tape the picture shows: a pattern's loop, or whole bars.
    void viewSpan(const Studio& s, int64_t* from, int64_t* to) const;

    // ---- the cursor and the view ----
    bool moveCursor(Studio& s, int steps, int rows);
    bool moveTo(Studio& s, int64_t tick, int pitch);   // moveCursor's work, to a place
    void stepOn(Studio& s, int dir);                   // step entry's move: round a pattern's loop
    void follow(Studio& s);                            // the stopped tape comes to the cursor
    void ensureVisible(const Studio& s);
    void centreRows(const Studio& s);
    void adoptPitch(const Studio& s, bool fresh);
    void syncTrack(Studio& s);
    void validateSelection(const Studio& s);

    // ---- edits ----
    bool gestureApply(Studio& s, ArrangementPtr next);
    void beginGesture(Studio& s, Gesture::Kind kind, const char* label);
    void endGesture();
    bool dragFits(const Studio& s, int64_t dTick, int dRows) const;
    void applyDrag(Studio& s);
    bool turnLength(Studio& s, int steps);
    bool turnVelocity(Studio& s, int amount);
    std::vector<Note> targets(const Studio& s) const;   // the selection's notes, or the one under the cursor
    void pressA(Studio& s);
    void pressB(Studio& s);
    void quantize(Studio& s);
    void copy(Studio& s);
    void paste(Studio& s);
    void selectClip(Studio& s);
    void deleteClip(Studio& s);
    void jumpClip(Studio& s, int dir);
    void stretchSelection(Studio& s);
    void tie(Studio& s);

    // ---- patterns (notes_pattern.cpp) ----
    void selectA(Studio& s, bool down);                // Select + A: a new pattern, or the hold that turns one
    void turnPattern(Studio& s);                       // the hold done: a clip to a pattern or back
    bool lockButton(Studio& s, const BtnEvent& e);     // EDIT buttons in lock mode
    void toggleLockMode(Studio& s);
    void turnLockPage(Studio& s, int dir);
    // Lock page `index` (0 is the step page, which has none) as a page of the sound.
    bool lockPageAt(const Studio& s, int index, LockPage* out) const;
    int soundPageCount(const Studio& s) const;
    const ParamInfo* lockParam(const Studio& s, int page, int row, int hue, int* slot, int* index) const;
    float soundValue(const Studio& s, int slot, int index) const;
    float lockedValue(const Studio& s, int slot, int index) const;   // the cursor step's lock, or kNoLock
    bool setLock(Studio& s, int slot, int index, float value);
    void clearLock(Studio& s, int hue);
    void clearStepLocks(Studio& s);
    bool setPatternShape(Studio& s, int hue, int steps);   // R2 in a pattern: blue step length, orange length
    bool turnSteps(Studio& s, int amount);                 // R2 in a pattern: white, the count, one undo step a turn
    StepPlay cursorPlay(const Studio& s) const;            // the cursor step's chance and ratchet
    bool turnChance(Studio& s, float value);               // the step page's blue, 0..1; one undo step a turn
    bool stepRatchet(Studio& s, int steps);                // the step page's green
    void copySteps(Studio& s);                             // Y in a pattern
    void pasteSteps(Studio& s);                            // Select + Y with steps copied
    void copyLocks(Studio& s);                             // Y in lock mode
    void pasteLocks(Studio& s);                            // X in lock mode
    unsigned matchingSlots(const Studio& s, const std::string (&modules)[3]) const;
    void slotModules(const Studio& s, std::string (&out)[3]) const;
    void lendLocks(Studio& s);      // the cursor step's locks on the engine for a moment, the tape stopped
    void auditionStep(Studio& s);   // the cursor step's notes, with its locks
    void drawLocks(Canvas& c, Studio& s, float x0, float x1, float top, float bottom, int64_t view0,
                   double pxPerTick, int touched);

    std::vector<uint32_t> clipMeant(const Studio& s) const;   // the clip under the cursor, for its settings
    // The lane's chords over the view, in a strip `h` high. `shift`: how far on the tape what is shown
    // lies past the view (a later pass of a pattern).
    void drawChordStrip(Canvas& c, const Studio& s, float x0, float x1, float top, float h, int64_t view0, int64_t view1,
                        int64_t shift, double pxPerTick) const;

    // ---- moves (notes_curves.cpp) ----
    void toggleCurveMode(Studio& s);
    void refreshTargets(const Studio& s);
    void pickTarget(Studio& s, int at);
    void turnCurvePage(Studio& s, int dir);
    void nextMove(Studio& s, int dir);
    std::string curveModule(const Studio& s) const;
    const AutoLane* curveLane(const Studio& s, const Clip& c) const;   // the target's awake curve in a clip
    float curveValue(const Studio& s) const;      // ... at the cursor; the sound's own value without one
    void rideCurve(const Studio& s);              // the cursor's height goes to the curve
    bool curveStretch(const Studio& s, int64_t* a, int64_t* b) const;
    bool moveCurveCursor(Studio& s, int steps);
    bool moveHeight(Studio& s, float to);
    bool turnCurve(Studio& s, float delta, int steps);
    bool beginCurve(Studio& s, Gesture::Kind kind, const char* label);
    bool curveGesture() const;
    bool applyCurve(Studio& s, AutoLane lane);
    void applyHeld(Studio& s);
    void drawColumn(int64_t local, float value);
    void applyDraw(Studio& s);
    void curvePressA(Studio& s);
    void curveDelete(Studio& s);
    void curveCopy(Studio& s);
    void curvePaste(Studio& s);
    void clearCurve(Studio& s);
    bool curveButton(Studio& s, const BtnEvent& e);
    CellInfo curveCell(const Studio& s, int hue) const;
    float curveNorm(const Studio& s, int hue) const;
    std::string curveText(const Studio& s, int hue) const;
    void drawCurve(Canvas& c, Studio& s, float x0, float x1, float top, float bottom, int64_t view0, int64_t view1,
                   double pxPerTick, int touched);
    void curveHints(const Studio& s, std::vector<kit::Hint>& out) const;

    // ---- toys (notes_toy.cpp) ----
    int toyPageCount(const Studio& s) const;
    void watchToy(Studio& s);
    void openToyShelf(Studio& s);
    bool shelfButton(Studio& s, const BtnEvent& e);
    void layToy(Studio& s, ToyKind kind);
    bool toyButton(Studio& s, const BtnEvent& e);
    CellInfo toyCell(const Studio& s, int page, int row, int hue) const;
    float toyNorm(const Studio& s, int page, int row, int hue) const;
    std::string toyText(const Studio& s, int page, int row, int hue) const;
    std::string toyThingName(const Studio& s, const Clip& c, int thing) const;
    bool moveToyCell(Studio& s, int page, int row, int hue, int steps, bool turning);
    bool nudgeToy(Studio& s, int page, int row, int hue, float speed);
    void releasedToy(int hue);
    void drawToyRoom(Canvas& c, Studio& s, int touched);
    void toyHints(const Studio& s, std::vector<kit::Hint>& out) const;

    // ---- sound ----
    void audition(Studio& s, int pitch, int velocity);
    void quiet(Studio& s);
    void restoreLocks(Studio& s);

    Pages pages_;
    mutable RowMap rows_;

    // The cursor, and what the next note gets.
    int64_t tick_ = 0;
    int pitch_ = 60;
    int defSteps_ = 1;
    int defVelocity_ = 100;

    // The view.
    int64_t viewStart_ = 0;   // a bar line, or a pattern's start
    int rowLow_ = 0;          // the bottom row showing
    int track_ = -1;          // the track the cursor and the selection are on
    int seenGrid_ = 0;
    int seenKind_ = -1;
    uint64_t seenRevision_ = 0;
    std::string seenTape_;    // the tape all of this belongs to

    // The selection, by name, and the stretch of tape it was made over (what a copy spans).
    std::vector<NoteRef> selection_;
    int64_t selFrom_ = 0, selTo_ = 0;
    int64_t selShift_ = 0;   // how far the drag in hand has carried that stretch
    bool selectHeld_ = false, selectMoved_ = false, selectUsed_ = false;
    double selectAt_ = 0.0;
    int64_t anchorTick_ = 0;
    int anchorPitch_ = 0;

    std::vector<Note> clipboard_;   // starts measured from the start of the copied stretch
    int64_t clipSpan_ = 0;
    // Steps copied in a pattern, and a step's locks copied in lock mode, each with the modules
    // its locks were set on (instrument, FX 1, FX 2): a lock is laid only on the same module.
    CopiedSteps stepClip_, lockClip_;
    std::string stepModules_[3], lockModules_[3];
    bool clipSteps_ = false;        // the last copy outside lock mode was of steps, not notes

    Gesture g_;
    bool aHeld_ = false;
    kit::Hold hold_;   // anything that takes work away wants a hold: see HoldAction
    float acc_[4] = {0.f, 0.f, 0.f, 0.f};       // what each stick has moved, short of a whole step
    bool fresh_[4] = {true, true, true, true};  // the stick has not moved its value since it was let go
    float countAcc_ = 0.f;                      // R2 white in a pattern: the count, the same way
    bool countFresh_ = true;

    // Step entry.
    int stepHeld_ = 0;
    std::vector<NoteRef> lastStep_;   // the notes of the last step entered: what a tie lengthens
    bool tieHeld_ = false;
    // Step entry has walked out of the tape's loop at its end: the playhead waits at the loop's
    // start, so that Start plays what was entered, until the cursor is moved some other way.
    bool walkedOff_ = false, stepping_ = false;
    bool stickLatched_ = false;       // PLAY: the left stick is past its threshold
    double stickRepeatAt_ = 0.0;

    // Lock mode.
    int lockPage_ = 0;

    // Notes sounding because they were just placed or moved.
    struct Sounding {
        int track = 0, pitch = 0;
        double until = 0.0;
    };
    Sounding sounding_[8];
    int soundingCount_ = 0;
    // Parameters a step's audition set on the engine, given back the sound's values when it ends.
    struct Lent {
        int slot = 0, index = 0;
    };
    Lent lent_[kSoundSlots * kParamsPerModule];
    int lentCount_ = 0, lentTrack_ = 0;
    double lentUntil_ = 0.0;

    // Moves: what the strip can show, which one it does, and the one last shown on each track.
    std::vector<MoveTarget> targets_;
    int curveAt_ = -1;
    int curveSlot_[kTracks] = {-1, -1, -1, -1, -1, -1, -1, -1};
    int curveParam_[kTracks] = {};
    float height_ = 0.f;            // the cursor's height, 0..1
    bool curveSel_ = false;         // a stretch is selected, in tape ticks
    int64_t curveFrom_ = 0, curveTo_ = 0;
    std::vector<AutoPoint> curveClip_;   // what Y copied, from the start of its stretch
    int64_t curveSpan_ = 0;
    // The gesture in hand: the arrangement it works on (g_.base, or that with a clip made for it), the
    // curve as it was, the points it holds, and what has been drawn.
    ArrangementPtr curveBase_;
    AutoLane curveLane0_;
    int64_t curveContent_ = 1;
    std::vector<int> curveHeld_;
    std::vector<AutoPoint> curveDrawn_;
    float height0_ = 0.f, curveTurned_ = 0.f;
    bool curveTook_ = false;   // orange is (or was, until it is let go) recording a move

    // Toys: the shelf, the page its view shows, and the pass that was worked out for the picture.
    int toyShelf_ = -1, toyShelfLast_ = 0;
    int toyPage_ = 0, toyKindSeen_ = -1;
    bool toyView_ = false;
    ToyPtr toySeen_;
    int32_t toySeenPass_ = 0;
    uint32_t toySeenRoll_ = 0;
    std::vector<ToyHit> toyHits_;
    PebbleTrace toyTrace_;

    // The notes in view, gathered once a frame so each kind goes to the canvas as one stroke.
    // Kept between frames: drawing allocates nothing once it has grown.
    struct NoteBar {
        float x0 = 0.f, x1 = 0.f, y = 0.f;
        uint8_t kind = 0;
    };
    std::vector<NoteBar> bars_;
    std::vector<NoteBar> sounding2_;   // where the notes that a chord moves sound
    ClipRow clipRow_;
};

}  // namespace nr
