// SPDX-License-Identifier: GPL-3.0-or-later
// What the piano roll and the drum grid are built on: notes named by tape position,
// rewriteNotes (place, delete, move, with the ground and growth rules), the quantize grid with
// swing and strength, and Document::amend for gestures that are one undo step.
#include <string>
#include <vector>

#include "doctest.h"

#include "helpers.h"
#include "model/compare.h"
#include "model/document.h"
#include "model/edit.h"

using namespace nr;
using namespace nrtest;

namespace {

const int kTrack = 3;
const int64_t kBar = 3840;   // 4/4

// "id:start-end ..." for the clips of the track.
std::string spans(const Arrangement& a) {
    std::string s;
    for (const auto& c : a.tracks[size_t(kTrack)]->clips) {
        if (!s.empty()) s += " ";
        s += std::to_string(c->id) + ":" + std::to_string(c->start) + "-" + std::to_string(c->start + c->length);
    }
    return s;
}

// "tick+length@pitch ..." for every note on the track, by tape position.
std::string notes(const Arrangement& a) {
    std::string s;
    for (const auto& c : a.tracks[size_t(kTrack)]->clips) {
        for (const Note& n : c->notes) {
            if (!s.empty()) s += " ";
            s += std::to_string(c->start + n.start) + "+" + std::to_string(n.length) + "@" + std::to_string(int(n.pitch));
        }
    }
    return s;
}

NoteRef ref(int64_t tick, int pitch) {
    NoteRef r;
    r.tick = tick;
    r.pitch = pitch;
    return r;
}

// Clip 1 over the first bar with three notes.
ArrangementPtr oneBar(SeqIds& ids) {
    Clip c = makeClip(1, 0, kBar);
    c.notes = {makeNote(0, 240, 60), makeNote(960, 480, 64), makeNote(1000, 100, 67)};
    return insertClip(*emptyArrangement(), kTrack, c, ids);
}

}  // namespace

TEST_CASE("roll: notes are found by where they start and by what lies under a stretch of tape") {
    SeqIds ids;
    ArrangementPtr a = oneBar(ids);
    Clip later = makeClip(2, 2 * kBar, kBar);
    later.notes = {makeNote(100, 200, 60)};
    a = insertClip(*a, kTrack, later, ids);

    NoteHit hit = noteAt(*a, kTrack, ref(960, 64));
    REQUIRE(hit);
    CHECK(hit.tick() == 960);
    CHECK(hit.note().length == 480);
    CHECK(hit.clip.clip->id == 1);
    CHECK(hit.ref().pitch == 64);
    CHECK_FALSE(noteAt(*a, kTrack, ref(960, 65)));        // another pitch
    CHECK_FALSE(noteAt(*a, kTrack, ref(961, 64)));        // not its start
    CHECK_FALSE(noteAt(*a, kTrack, ref(5000, 60)));       // no clip there
    CHECK_FALSE(noteAt(*a, 0, ref(960, 64)));             // another track
    hit = noteAt(*a, kTrack, ref(2 * kBar + 100, 60));    // in the second clip
    REQUIRE(hit);
    CHECK(hit.clip.clip->id == 2);

    // Under a grid cell: a note that starts inside it wins over one still sounding from before.
    hit = noteUnder(*a, kTrack, 960, 1200, 64);
    REQUIRE(hit);
    CHECK(hit.tick() == 960);
    hit = noteUnder(*a, kTrack, 1200, 1440, 64);          // the tail of the same note
    REQUIRE(hit);
    CHECK(hit.tick() == 960);
    CHECK_FALSE(noteUnder(*a, kTrack, 1440, 1680, 64));   // it ended at 1440
    hit = noteUnder(*a, kTrack, 960, 1200, 67);           // starts off the grid, inside the cell
    REQUIRE(hit);
    CHECK(hit.tick() == 1000);
    CHECK_FALSE(noteUnder(*a, kTrack, 960, 1200, 61));
    CHECK_FALSE(noteUnder(*a, kTrack, 1200, 960, 64));    // an empty stretch
}

TEST_CASE("roll: rewriteNotes adds, replaces, and removes inside a clip") {
    SeqIds ids;
    const ArrangementPtr a = oneBar(ids);

    ArrangementPtr b = rewriteNotes(*a, kTrack, {}, {makeNote(480, 240, 62, 90)}, ids);
    NR_CHECK_VALID(b);
    CHECK(spans(*b) == "1:0-3840");
    CHECK(notes(*b) == "0+240@60 480+240@62 960+480@64 1000+100@67");
    CHECK(notes(*a) == "0+240@60 960+480@64 1000+100@67");   // the input is untouched
    for (int t = 0; t < kTracks; ++t)
        if (t != kTrack) CHECK(a->tracks[size_t(t)] == b->tracks[size_t(t)]);   // other lanes are shared

    // The same start and pitch replaces what was there.
    b = rewriteNotes(*b, kTrack, {}, {makeNote(480, 960, 62, 40)}, ids);
    CHECK(notes(*b) == "0+240@60 480+960@62 960+480@64 1000+100@67");
    REQUIRE(noteAt(*b, kTrack, ref(480, 62)));
    CHECK(noteAt(*b, kTrack, ref(480, 62)).note().velocity == 40);

    // Remove by name; a name that matches nothing is skipped.
    b = rewriteNotes(*b, kTrack, {ref(960, 64), ref(960, 99), ref(7000, 60)}, {}, ids);
    CHECK(notes(*b) == "0+240@60 480+960@62 1000+100@67");

    // A move is a removal and an addition in one edit.
    b = rewriteNotes(*b, kTrack, {ref(1000, 67)}, {makeNote(1920, 100, 72)}, ids);
    CHECK(notes(*b) == "0+240@60 480+960@62 1920+100@72");
    NR_CHECK_VALID(b);

    // Nothing to do is no change at all.
    CHECK(identical(*a, *rewriteNotes(*a, kTrack, {}, {}, ids)));
    CHECK(identical(*a, *rewriteNotes(*a, kTrack, {ref(5, 5)}, {}, ids)));
    CHECK(identical(*a, *rewriteNotes(*a, 99, {}, {makeNote(0, 10, 60)}, ids)));
    // Off the tape: not placed.
    CHECK(identical(*a, *rewriteNotes(*a, kTrack, {}, {makeNote(-5, 10, 60)}, ids)));
    const int32_t past = int32_t(tapeLengthTicks(*a));
    CHECK(identical(*a, *rewriteNotes(*a, kTrack, {}, {makeNote(past, 10, 60)}, ids)));

    // A clip that loses its last note stays, empty.
    b = rewriteNotes(*a, kTrack, {ref(0, 60), ref(960, 64), ref(1000, 67)}, {}, ids);
    CHECK(spans(*b) == "1:0-3840");
    CHECK(notes(*b) == "");
    NR_CHECK_VALID(b);
}

TEST_CASE("roll: a note outside every clip gets ground: its bar, or the loop") {
    SeqIds ids;
    const ArrangementPtr empty = emptyArrangement();

    ArrangementPtr b = rewriteNotes(*empty, kTrack, {}, {makeNote(5000, 240, 60)}, ids);
    NR_CHECK_VALID(b);
    CHECK(spans(*b) == "1000:3840-7680");   // the bar the note starts in
    CHECK(notes(*b) == "5000+240@60");
    REQUIRE(noteAt(*b, kTrack, ref(5000, 60)));
    CHECK(noteAt(*b, kTrack, ref(5000, 60)).note().start == 5000 - 3840);

    // With the loop on and the note inside it, the ground is the loop.
    const ArrangementPtr looped = setLoop(*empty, true, kBar, 3 * kBar);
    b = rewriteNotes(*looped, kTrack, {}, {makeNote(5000, 240, 60)}, ids);
    CHECK(spans(*b) == "1001:3840-11520");
    // A note outside the loop still gets its bar.
    b = rewriteNotes(*looped, kTrack, {}, {makeNote(100, 240, 60)}, ids);
    CHECK(spans(*b) == "1002:0-3840");
    // A loop that is set but switched off does not count.
    const ArrangementPtr off = setLoop(*empty, false, kBar, 3 * kBar);
    b = rewriteNotes(*off, kTrack, {}, {makeNote(5000, 240, 60)}, ids);
    CHECK(spans(*b) == "1003:3840-7680");

    // Several notes in one edit share the ground the first one made.
    b = rewriteNotes(*empty, kTrack, {}, {makeNote(100, 240, 60), makeNote(2000, 240, 64), makeNote(4000, 240, 67)}, ids);
    NR_CHECK_VALID(b);
    CHECK(b->tracks[size_t(kTrack)]->clips.size() == 1);   // the third note's bar touches the first clip
    CHECK(notes(*b) == "100+240@60 2000+240@64 4000+240@67");
    CHECK(b->tracks[size_t(kTrack)]->clips[0]->length == 2 * kBar);
}

TEST_CASE("roll: a clip that touches the ground grows to take it in, and never trims a neighbour") {
    SeqIds ids;
    const ArrangementPtr a = oneBar(ids);

    // Just past the clip's end: the clip grows by the bar and keeps its id.
    ArrangementPtr b = rewriteNotes(*a, kTrack, {}, {makeNote(4000, 240, 72)}, ids);
    NR_CHECK_VALID(b);
    CHECK(spans(*b) == "1:0-7680");
    CHECK(notes(*b) == "0+240@60 960+480@64 1000+100@67 4000+240@72");

    // A bar away, nothing touches: a new clip.
    b = rewriteNotes(*a, kTrack, {}, {makeNote(2 * kBar + 10, 240, 72)}, ids);
    CHECK(spans(*b) == "1:0-3840 1000:7680-11520");

    // Before a clip: it grows backwards, and its notes stay where they were on the tape.
    Clip late = makeClip(5, kBar, kBar);
    late.notes = {makeNote(100, 200, 60)};
    const ArrangementPtr c = insertClip(*emptyArrangement(), kTrack, late, ids);
    b = rewriteNotes(*c, kTrack, {}, {makeNote(480, 240, 62)}, ids);
    NR_CHECK_VALID(b);
    CHECK(spans(*b) == "5:0-7680");
    CHECK(notes(*b) == "480+240@62 3940+200@60");

    // Between two clips: the one before grows, as far as the one after allows.
    Clip first = makeClip(7, 0, 1000), second = makeClip(8, 3000, 840);
    first.notes = {makeNote(0, 100, 60)};
    second.notes = {makeNote(0, 100, 65)};
    ArrangementPtr d = insertClip(*emptyArrangement(), kTrack, first, ids);
    d = insertClip(*d, kTrack, second, ids);
    b = rewriteNotes(*d, kTrack, {}, {makeNote(2000, 2000, 62)}, ids);
    NR_CHECK_VALID(b);
    CHECK(spans(*b) == "7:0-3000 8:3000-3840");
    CHECK(notes(*b) == "0+100@60 2000+1000@62 3000+100@65");   // cut to the room there is

    // A clip that neither overlaps nor touches the bar is left alone.
    Clip far = makeClip(9, 0, 1000);
    const ArrangementPtr e = insertClip(*emptyArrangement(), kTrack, far, ids);
    b = rewriteNotes(*e, kTrack, {}, {makeNote(kBar + 500, 100, 62)}, ids);
    CHECK(spans(*b).substr(0, 8) == "9:0-1000");
    CHECK(b->tracks[size_t(kTrack)]->clips.size() == 2);
    CHECK(b->tracks[size_t(kTrack)]->clips[1]->start == kBar);
}

TEST_CASE("roll: a note that outgrows its clip makes the clip grow to the end of its bar") {
    SeqIds ids;
    const ArrangementPtr a = oneBar(ids);

    ArrangementPtr b = rewriteNotes(*a, kTrack, {}, {makeNote(3600, 480, 72)}, ids);
    NR_CHECK_VALID(b);
    CHECK(spans(*b) == "1:0-7680");
    CHECK(noteAt(*b, kTrack, ref(3600, 72)).note().length == 480);

    // Lengthening a note is the same edit: off, and back on longer.
    b = rewriteNotes(*a, kTrack, {ref(960, 64)}, {makeNote(960, 2 * 3840, 64)}, ids);
    CHECK(spans(*b) == "1:0-11520");
    CHECK(noteAt(*b, kTrack, ref(960, 64)).note().length == 2 * 3840);

    // With a clip in the way it grows no further, and the note is cut.
    Clip next = makeClip(2, kBar, kBar);
    const ArrangementPtr c = insertClip(*a, kTrack, next, ids);
    b = rewriteNotes(*c, kTrack, {}, {makeNote(3600, 480, 72)}, ids);
    NR_CHECK_VALID(b);
    CHECK(spans(*b) == "1:0-3840 2:3840-7680");
    CHECK(noteAt(*b, kTrack, ref(3600, 72)).note().length == 240);

    // A note that ends exactly at the clip's end grows nothing.
    b = rewriteNotes(*a, kTrack, {}, {makeNote(3600, 240, 72)}, ids);
    CHECK(spans(*b) == "1:0-3840");
}

TEST_CASE("roll: the quantize grid counts from each bar line, with swing on every second line") {
    // Straight sixteenths.
    CHECK(nearestGridTick(250, 240, 0.f, kBar) == 240);
    CHECK(nearestGridTick(119, 240, 0.f, kBar) == 0);
    CHECK(nearestGridTick(120, 240, 0.f, kBar) == 240);     // halfway goes up
    CHECK(nearestGridTick(3830, 240, 0.f, kBar) == 3840);   // the next bar's first line
    CHECK(nearestGridTick(kBar + 250, 240, 0.f, kBar) == kBar + 240);
    CHECK(nearestGridTick(77, 0, 0.f, kBar) == 77);         // no grid

    // Swing 50 %: lines 1, 3, 5... of each bar come 120 late. The lines are 0, 360, 480, 840, 960.
    CHECK(nearestGridTick(300, 240, 0.5f, kBar) == 360);
    CHECK(nearestGridTick(240, 240, 0.5f, kBar) == 360);
    CHECK(nearestGridTick(430, 240, 0.5f, kBar) == 480);
    CHECK(nearestGridTick(170, 240, 0.5f, kBar) == 0);
    CHECK(nearestGridTick(700, 240, 0.5f, kBar) == 840);
    CHECK(nearestGridTick(kBar + 300, 240, 0.5f, kBar) == kBar + 360);
    // The last line of a bar swings; the bar line after it does not.
    CHECK(nearestGridTick(3700, 240, 0.5f, kBar) == 3720);
    CHECK(nearestGridTick(3800, 240, 0.5f, kBar) == 3840);
    // A third is a triplet shuffle: the off-beat eighth lands on the last triplet of the beat.
    CHECK(nearestGridTick(500, 480, 1.f / 3.f, kBar) == 640);
    // Swing is limited to kMaxSwing.
    CHECK(nearestGridTick(400, 240, 5.f, kBar) == 240 + 180);

    // A bar the grid does not divide: 3/4 in eighth triplets is nine lines, and the count starts
    // again at the bar line, so the bar's first line never swings.
    const int64_t waltz = 2880;
    CHECK(nearestGridTick(2800, 320, 0.f, waltz) == 2880);
    CHECK(nearestGridTick(2880 + 300, 320, 0.5f, waltz) == 2880 + 480);
    CHECK(nearestGridTick(2880 + 10, 320, 0.5f, waltz) == 2880);

    // Strength is how far towards the line.
    QuantizeSpec q;
    q.grid = 240;
    CHECK(quantizedTick(100, q, kBar) == 0);
    q.strength = 0.5f;
    CHECK(quantizedTick(100, q, kBar) == 50);
    CHECK(quantizedTick(200, q, kBar) == 220);
    q.strength = 0.f;
    CHECK(quantizedTick(100, q, kBar) == 100);
    q.strength = 3.f;   // more than all the way is all the way
    CHECK(quantizedTick(100, q, kBar) == 0);
    q.strength = 1.f;
    q.swing = 0.25f;
    CHECK(quantizedTick(250, q, kBar) == 300);
    q.grid = 0;
    CHECK(quantizedTick(250, q, kBar) == 250);
}

TEST_CASE("document: amend makes many states one undo step, and drops a step that came back") {
    Document doc;
    const ArrangementPtr a = doc.project().arrangement;
    CHECK_FALSE(doc.amend(a));   // nothing to amend yet

    const ArrangementPtr b = rewriteNotes(*a, kTrack, {}, {makeNote(0, 240, 60)}, doc);
    REQUIRE(doc.commit("add note", b));
    const uint64_t rev = doc.arrangementRevision();
    const ArrangementPtr c = rewriteNotes(*a, kTrack, {}, {makeNote(240, 240, 62)}, doc);
    REQUIRE(doc.amend(c));
    CHECK(doc.project().arrangement == c);
    CHECK(doc.arrangementRevision() != rev);
    CHECK(doc.undoDepth() == 1);
    CHECK(std::string(doc.undoLabel()) == "add note");
    NR_CHECK_VALID(doc.project().arrangement);

    // Undo goes back to before the first state; redo to the last.
    REQUIRE(doc.undo());
    CHECK(doc.project().arrangement == a);
    CHECK_FALSE(doc.amend(b));   // something to redo: the latest step is not the present
    REQUIRE(doc.redo());
    CHECK(doc.project().arrangement == c);

    // A new clip's id, handed out by an edit made on the old arrangement, is not given again.
    const uint32_t used = doc.arrangement().tracks[size_t(kTrack)]->clips[0]->id;
    CHECK(doc.newId() > used);

    // Amending back to where the step began drops the step.
    const ArrangementPtr same = rewriteNotes(*c, kTrack, {NoteRef()}, {}, doc);   // equal to c
    REQUIRE(doc.amend(same));
    CHECK(doc.undoDepth() == 1);
    const ArrangementPtr back = removeClip(*c, used);
    REQUIRE(equal(*back, *a));
    REQUIRE(doc.amend(back));
    CHECK(doc.undoDepth() == 0);
    CHECK_FALSE(doc.canRedo());
    CHECK(doc.project().arrangement == a);

    // A sound step cannot be amended with an arrangement.
    Sound snd = doc.project().sounds[0];
    snd.name = "other";
    doc.setSound(0, snd, "patch");
    CHECK_FALSE(doc.amend(b));
    CHECK(doc.project().arrangement == a);
    CHECK_FALSE(doc.amend(nullptr));
}
