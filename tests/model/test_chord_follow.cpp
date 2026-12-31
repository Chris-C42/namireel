// SPDX-License-Identifier: GPL-3.0-or-later
// Clips that follow the chord lane (model/chord_follow.h): the mapping, where the lane is read,
// what a recording writes, cuts and joins, and the file.
#include <string>
#include <vector>

#include "doctest.h"
#include "helpers.h"

#include "model/chord_follow.h"
#include "model/chord_play.h"
#include "model/compare.h"
#include "model/edit.h"
#include "model/music.h"
#include "model/pattern.h"
#include "model/project_io.h"
#include "model/tape_edit.h"

using namespace nr;
using namespace nrtest;

namespace {

using V = std::vector<int>;
constexpr int64_t kBar = int64_t(kPPQ) * 4;

Chord chordOn(int degree, ChordQuality quality = ChordQuality::Diatonic, int ext = 0) {
    Chord c;
    c.degree = int8_t(degree);
    c.quality = uint8_t(quality);
    c.extensions = uint8_t(ext);
    return c;
}

ChordEvent at(int64_t start, int64_t length, const Chord& chord) {
    ChordEvent e;
    e.start = start;
    e.length = length;
    e.chord = chord;
    return e;
}

// Notes written over one chord, over another, both in one key.
V over(const V& notes, const Chord& from, const Chord& to, FollowMode mode, int root = 0, int scale = kScaleMajor) {
    const ChordHarmony w = harmonyOf(from, root, scale), n = harmonyOf(to, root, scale);
    V out;
    for (int note : notes) out.push_back(followNote(note, w, n, mode));
    return out;
}

const Chord kC = chordOn(0), kDm = chordOn(1), kF = chordOn(3), kG = chordOn(4), kAm = chordOn(5);
const Chord kD7 = chordOn(1, ChordQuality::Major, kExt7);
const Chord kG7 = chordOn(4, ChordQuality::Diatonic, kExt7);

Clip riff(uint32_t id, int64_t start, int64_t length, const V& pitches) {
    Clip c = makeClip(id, start, length);
    for (size_t i = 0; i < pitches.size(); ++i) c.notes.push_back(makeNote(int32_t(i) * kPPQ, kPPQ / 2, pitches[i]));
    return c;
}

}  // namespace

TEST_CASE("follow: chord notes go to their match, with the root") {
    // C E G over the chords of the key: the shape shifts by the root's smallest movement.
    CHECK(over({60, 64, 67}, kC, kDm, FollowMode::Root) == V{62, 65, 69});
    CHECK(over({60, 64, 67}, kC, kF, FollowMode::Root) == V{65, 69, 72});
    CHECK(over({60, 64, 67}, kC, kG, FollowMode::Root) == V{55, 59, 62});    // down a fourth, not up a fifth
    CHECK(over({60, 64, 67}, kC, kAm, FollowMode::Root) == V{57, 60, 64});
    CHECK(over({36, 48, 72}, kC, kG, FollowMode::Root) == V{31, 43, 67});    // whichever the octave
    // Six semitones either way goes down.
    CHECK(over({60}, kC, chordOn(6), FollowMode::Root) == V{59});
    const ChordHarmony c = harmonyOf(kC, 0, kScaleMajor), fsharp = harmonyOf(kC, 6, kScaleMajor);
    CHECK(followNote(60, c, fsharp, FollowMode::Root) == 54);
}

TEST_CASE("follow: stay close leads each voice to the nearest place of its own") {
    CHECK(over({60, 64, 67}, kC, kF, FollowMode::Close) == V{60, 65, 69});
    CHECK(over({60, 64, 67}, kC, kAm, FollowMode::Close) == V{60, 64, 69});
    CHECK(over({60, 64, 67}, kC, kG, FollowMode::Close) == V{59, 62, 67});
    CHECK(over({60, 64, 67}, kC, kDm, FollowMode::Close) == V{62, 65, 69});
    CHECK(over({36, 52, 79}, kC, kF, FollowMode::Close) == V{36, 53, 81});   // whatever the octaves
    // The notes between go along: a run stays a run.
    CHECK(over({60, 62, 64, 65, 67, 69, 71, 72}, kC, kF, FollowMode::Close) == V{60, 62, 65, 67, 69, 71, 72, 72});
    // Triads: no voice moves further than three semitones, and three voices stay three.
    for (int from = 0; from < 7; ++from) {
        for (int to = 0; to < 7; ++to) {
            int notes[kMaxChordNotes];
            const int n = chordNotes(chordOn(from), 0, kScaleMajor, notes);
            const V led = over(V(notes, notes + n), chordOn(from), chordOn(to), FollowMode::Close);
            for (int k = 0; k < n; ++k) CHECK(std::abs(led[size_t(k)] - notes[k]) <= 3);
            CHECK(led[0] % 12 != led[1] % 12);
            CHECK(led[1] % 12 != led[2] % 12);
            CHECK(led[0] % 12 != led[2] % 12);
        }
    }
}

TEST_CASE("follow: sevenths, and members the new chord does not have") {
    // B of Cmaj7 to the seventh of Dm7, and of G7.
    CHECK(over({71}, chordOn(0, ChordQuality::Diatonic, kExtMaj7), chordOn(1, ChordQuality::Diatonic, kExt7), FollowMode::Close) == V{72});
    CHECK(over({71}, chordOn(0, ChordQuality::Diatonic, kExtMaj7), kG7, FollowMode::Root) == V{65});
    // The F of G7 over a plain C goes to its nearest note, E.
    CHECK(over({65}, kG7, kC, FollowMode::Close) == V{64});
    // A suspended fourth is the chord's third.
    CHECK(over({60, 64, 67}, kC, chordOn(4, ChordQuality::Sus4), FollowMode::Root) == V{55, 60, 62});
    CHECK(over({60, 65, 67}, chordOn(0, ChordQuality::Sus4), kC, FollowMode::Close) == V{60, 64, 67});
    // The diminished seventh of a dim7 is a seventh: harmonic minor's vii.
    const Chord bdim7 = chordOn(6, ChordQuality::Diatonic, kExt6);
    CHECK(over({65}, kG7, bdim7, FollowMode::Root, 0, kScaleHarmonicMinor) == V{68});
}

TEST_CASE("follow: other notes keep their step, borrowed chords bring their own notes") {
    // A scale run over C, over F: the steps of the key counted from F (its fourth is B natural).
    CHECK(over({60, 62, 64, 65, 67, 69, 71}, kC, kF, FollowMode::Root) == V{65, 67, 69, 71, 72, 74, 76});
    // Over D7 in C major a third is F sharp, and so is the step it stands on.
    CHECK(over({60, 62, 64, 65, 67, 71}, kC, kD7, FollowMode::Root) == V{62, 64, 66, 67, 69, 72});
    CHECK(over({64}, chordOn(0, ChordQuality::Power), kD7, FollowMode::Root) == V{66});
    // Outside the key: the distance from the nearest step (halfway: the one below).
    CHECK(over({63}, kC, kF, FollowMode::Root) == V{68});    // E flat: a semitone over D, which goes to G
    CHECK(over({61}, kC, kG, FollowMode::Close) == V{60});
    // The minor key's borrowed major fourth, and a flattened chord.
    CHECK(over({64}, kC, chordOn(3, ChordQuality::Minor), FollowMode::Close) == V{65});
    CHECK(over({64}, kC, chordOn(3, ChordQuality::Minor), FollowMode::Root) == V{68});
    CHECK(over({64}, kC, chordOn(0, ChordQuality::Minor), FollowMode::Close) == V{63});
}

TEST_CASE("follow: the same chord changes nothing, in every key, chord, and mode") {
    int wrong = 0;
    for (int root = 0; root < 12; root += 5) {
        for (int scale = 0; scale < scaleCount(); ++scale) {
            for (int degree = 0; degree < scaleSize(scale); ++degree) {
                for (int quality = 0; quality < int(ChordQuality::Count); ++quality) {
                    for (int ext = 0; ext < 16; ++ext) {
                        Chord c = chordOn(degree, ChordQuality(quality), ext);
                        for (int nudged = 0; nudged < 2; ++nudged) {
                            c.nudge[1] = int8_t(nudged);
                            const ChordHarmony h = harmonyOf(c, root, scale);
                            for (int p = 0; p < 128; ++p) {
                                if (followNote(p, h, h, FollowMode::Root) != p) ++wrong;
                                if (followNote(p, h, h, FollowMode::Close) != p) ++wrong;
                            }
                        }
                    }
                }
            }
        }
    }
    CHECK(wrong == 0);
}

TEST_CASE("follow: a clip's chord notes are notes of the sounding chord, whatever the two are") {
    // Every written chord note lands on a note of the new chord, in every scale and both modes.
    int wrong = 0;
    for (int scale = 0; scale < scaleCount(); ++scale) {
        for (int from = 0; from < scaleSize(scale); ++from) {
            for (int to = 0; to < scaleSize(scale); ++to) {
                for (int ext = 0; ext < 16; ++ext) {
                    const Chord a = chordOn(from, ChordQuality::Diatonic, ext), b = chordOn(to, ChordQuality(to % 8), 15 - ext);
                    const ChordHarmony w = harmonyOf(a, 2, scale), n = harmonyOf(b, 2, scale);
                    int notes[kMaxChordNotes], sounding[kMaxChordNotes];
                    const int count = chordNotes(a, 2, scale, notes), had = chordNotes(b, 2, scale, sounding);
                    for (int i = 0; i < count; ++i) {
                        for (FollowMode mode : {FollowMode::Root, FollowMode::Close}) {
                            const int p = followNote(notes[i], w, n, mode);
                            bool in = false;
                            for (int k = 0; k < had; ++k) in = in || (sounding[k] - p) % 12 == 0;
                            if (!in) ++wrong;
                        }
                    }
                }
            }
        }
    }
    CHECK(wrong == 0);
}

TEST_CASE("follow: a change of key moves a clip as a change of chord does") {
    ArrangementPtr a = insertChordEvent(*emptyArrangement(), at(0, kBar, kC));
    Clip c = riff(1, 0, kBar, {60, 64, 67, 65});
    c.follow = FollowMode::Close;
    c.written = chordRefAt(*a, 0);
    a = setKey(*a, 2, kScaleMajor);   // D major: the lane's first chord is D now
    ClipFollower f(*a, c);
    CHECK(f.pitch(60, 0) == 62);
    CHECK(f.pitch(64, 0) == 66);
    CHECK(f.pitch(65, 0) == 67);
}

TEST_CASE("nudges: a nudged chord is named for what sounds, and followed so") {
    Chord c = kC;
    c.nudge[2] = 2;   // C E A
    CHECK(chordName(c, 0, kScaleMajor) == "Am");
    char buf[32];
    CHECK(std::string(fullChordName(c, 0, kScaleMajor, buf, sizeof buf)) == "Am/C");
    CHECK(over({60, 64, 67}, kC, c, FollowMode::Close) == over({60, 64, 67}, kC, kAm, FollowMode::Close));
    c = kC;
    c.nudge[1] = 1;   // C F G
    CHECK(chordName(c, 0, kScaleMajor) == "Csus4");
    c.nudge[1] = -1;
    CHECK(chordName(c, 0, kScaleMajor) == "Cm");
    c.nudge[1] = 0;
    c.nudge[0] = 12;
    CHECK(chordName(c, 0, kScaleMajor) == "C");
    CHECK(std::string(fullChordName(c, 0, kScaleMajor, buf, sizeof buf)) == "C/E");
    c.nudge[0] = 0;
    c.nudge[3] = 5;   // a triad has no fourth voice
    CHECK_FALSE(chordNudged(c, 0, kScaleMajor));
    CHECK(chordName(c, 0, kScaleMajor) == "C");
    // Every nudged chord has a name whose root sounds, and a cap that owns up to what it leaves out.
    Chord g = kG7;
    g.nudge[3] = 3;   // G B D G#
    CHECK(chordName(g, 0, kScaleMajor) == "G(b9)");
    CHECK(std::string(capChordName(g, 0, kScaleMajor, buf, sizeof buf)) == "G*");
    for (int i = -13; i <= 13; ++i) {
        for (int k = -13; k <= 13; ++k) {
            Chord n = chordOn(1, ChordQuality::Diatonic, kExt7);
            n.nudge[0] = int8_t(i);
            n.nudge[2] = int8_t(k);
            const ChordShape shape = chordShape(n, 0, kScaleMajor);
            int notes[kMaxChordNotes];
            const int count = chordNotes(n, 0, kScaleMajor, notes);
            // The shape is exactly the notes that sound.
            unsigned heard = 0, said = 0;
            for (int j = 0; j < count; ++j) heard |= 1u << (notes[j] % 12);
            for (int j = 0; j < shape.count; ++j) said |= 1u << ((shape.root + shape.tone[j].interval) % 12);
            CHECK(heard == said);
        }
    }
}

TEST_CASE("nudges: a voicing step takes each nudge along with its note") {
    Chord c = kC;
    c.nudge[1] = 1;   // the E is an F
    for (int v = -5; v <= 5; ++v) {
        const Chord moved = withVoicing(c, 0, kScaleMajor, v);
        CHECK(chordName(moved, 0, kScaleMajor) == "Csus4");
        CHECK(equal(withVoicing(moved, 0, kScaleMajor, 0), c));
    }
}

TEST_CASE("follow: the chord at a note's start decides, a shade early counts as the next") {
    const std::vector<ChordEvent> lane = {at(0, kBar, kC), at(kBar, kBar, kF), at(3 * kBar, kBar, kG)};
    CHECK(followedChord(lane, 0) == 0);
    CHECK(followedChord(lane, kBar - kFollowEarly - 1) == 0);
    CHECK(followedChord(lane, kBar - kFollowEarly) == 1);
    CHECK(followedChord(lane, 2 * kBar - 1) == 1);       // before a gap: still the chord it is in
    CHECK(followedChord(lane, 2 * kBar) == -1);
    CHECK(followedChord(lane, 3 * kBar - 1) == 2);
    CHECK(followedChord(lane, 4 * kBar) == -1);
    CHECK(followedChord({}, 0) == -1);
    // A chord shorter than the grace, with the note before it.
    const std::vector<ChordEvent> tiny = {at(0, 100, kC), at(110, 5, kF)};
    CHECK(followedChord(tiny, 80) == 0);
    CHECK(followedChord(tiny, 111) == 1);
}

TEST_CASE("follow: switching it on remembers the chord at the clip's start") {
    SeqIds ids;
    ArrangementPtr a = insertClip(*emptyArrangement(), 0, riff(1, kBar, kBar, {65, 69}), ids);
    a = insertClip(*a, 1, riff(2, 0, kBar, {60}), ids);
    Clip pads = riff(3, 0, kBar, {36});
    pads.drum = true;
    a = insertClip(*a, 2, pads, ids);
    Chord voiced = kF;
    voiced.voicing = 2;
    voiced.octave = 1;
    a = insertChordEvent(*a, at(kBar, kBar, voiced));

    const ArrangementPtr b = setFollow(*a, {1, 2, 3}, FollowMode::Close);
    NR_CHECK_VALID(b);
    const Clip& one = *clipById(*b, 1).clip;
    CHECK(one.follow == FollowMode::Close);
    CHECK(equal(one.written.chord, kF));   // its voicing and octave are no part of it
    CHECK(clipById(*b, 2).clip->written.chord.degree == 0);   // an empty lane: the key's first chord
    CHECK(clipById(*b, 3).clip->follow == FollowMode::Off);
    CHECK(b->tracks[2] == a->tracks[2]);
    CHECK_FALSE(followSounds(*b, one));

    // Another mode keeps the chord; the lane changing under it does not move what it was written over.
    ArrangementPtr c = insertChordEvent(*b, at(kBar, kBar, kG));
    c = setFollow(*c, {1}, FollowMode::Root);
    CHECK(equal(clipById(*c, 1).clip->written.chord, kF));
    CHECK(followSounds(*c, *clipById(*c, 1).clip));
    CHECK(identical(*c, *setFollow(*c, {1}, FollowMode::Root)));
    // Off forgets it, and is the clip as it was.
    CHECK(equal(*clipById(*setFollow(*c, {1}, FollowMode::Off), 1).clip, *clipById(*a, 1).clip));

    ChordRef ref;
    ref.chord = kAm;
    c = setWrittenChord(*c, {1, 3}, ref);
    CHECK(equal(clipById(*c, 1).clip->written.chord, kAm));
    CHECK(clipById(*c, 3).clip->written.chord.degree == 0);
}

TEST_CASE("follow: the chords offered as the written one") {
    ArrangementPtr a = setProgression(*emptyArrangement(), {kAm, kD7, kD7});
    Chord inverted = kG7;
    inverted.voicing = 1;
    a = insertChordEvent(*a, at(0, kBar, inverted));
    const std::vector<Chord> list = writtenChoices(*a);
    REQUIRE(list.size() == 9);   // the key's seven, D7, G7
    CHECK(equal(list[7], kD7));
    CHECK(equal(list[8], kG7));
}

TEST_CASE("follow: unfollowNote finds the note to write") {
    int found = 0, asked = 0;
    for (int to = 0; to < 7; ++to) {
        const ChordHarmony w = harmonyOf(kC, 0, kScaleMajor), n = harmonyOf(chordOn(to), 0, kScaleMajor);
        for (FollowMode mode : {FollowMode::Root, FollowMode::Close}) {
            for (int p = 30; p < 100; ++p) {
                const int note = unfollowNote(p, w, n, mode);
                ++asked;
                if (note < 0) continue;
                ++found;
                CHECK(followNote(note, w, n, mode) == p);
            }
        }
    }
    CHECK(found > asked * 3 / 4);
}

TEST_CASE("follow: overdubbing onto a following clip plays back what was played") {
    SeqIds ids;
    ArrangementPtr a = insertClip(*emptyArrangement(), 0, riff(1, 0, 4 * kBar, {60}), ids);
    a = insertChordEvent(*a, at(0, kBar, kC));
    a = insertChordEvent(*a, at(kBar, kBar, kF));
    a = insertChordEvent(*a, at(2 * kBar, kBar, kD7));
    for (FollowMode mode : {FollowMode::Root, FollowMode::Close}) {
        const ArrangementPtr f = setFollow(*a, {1}, mode);
        // Every pitch of two octaves over every chord, together on one start.
        std::vector<Note> played;
        for (int bar = 0; bar < 4; ++bar)
            for (int p = 60; p < 84; ++p) played.push_back(makeNote(int32_t(bar * kBar + kPPQ), kPPQ, p));
        std::vector<uint32_t> take;
        const ArrangementPtr b = recordTake(*f, 0, 0, 8 * kBar, played, take, ids, true);
        NR_CHECK_VALID(b);
        const Clip& c = *clipById(*b, 1).clip;
        CHECK(c.notes.size() == played.size() + 1);
        ClipFollower follower(*b, c);
        for (int bar = 0; bar < 4; ++bar) {
            std::vector<bool> heard(128, false);
            for (const Note& n : c.notes)
                if (n.start == bar * kBar + kPPQ) heard[size_t(follower.pitch(n, n.start))] = true;
            for (int p = 60; p < 84; ++p) CHECK(heard[size_t(p)]);
        }
        // Most are notes that follow; only what nothing leads to stands still.
        int fixed = 0;
        for (const Note& n : c.notes) fixed += n.fixed;
        CHECK(fixed < int(c.notes.size()) / 2);
        // Pads are left as they were played.
        take.clear();
        const ArrangementPtr d = recordTake(*f, 0, 0, 8 * kBar, {makeNote(int32_t(kBar), 100, 40)}, take, ids, true, true);
        CHECK(noteAt(*d, 0, {kBar, 40}));
    }
}

TEST_CASE("follow: a note folded into a following pattern plays back where it was played") {
    SeqIds ids;
    uint32_t id = 0;
    ArrangementPtr a = addPattern(*emptyArrangement(), 0, 0, 16, ids, &id);
    a = setPatternRepeats(*a, id, 2, ids);
    a = insertChordEvent(*a, at(0, kBar, kC));
    a = insertChordEvent(*a, at(kBar, kBar, kG));
    a = setFollow(*a, {id}, FollowMode::Root);
    std::vector<uint32_t> take;
    // Struck a little before the second pass's first beat: the step is that beat's, over G.
    a = recordTake(*a, 0, 0, 2 * kBar, {makeNote(int32_t(kBar - 60), 200, 55)}, take, ids);
    const Clip& c = *clipById(*a, id).clip;
    REQUIRE(c.notes.size() == 1);
    CHECK(c.notes[0].start == 0);
    CHECK(c.notes[0].pitch == 60);
    ClipFollower f(*a, c);
    CHECK(f.pitch(c.notes[0], kBar) == 55);
    CHECK(f.pitch(c.notes[0], 0) == 60);
}

TEST_CASE("follow: cuts carry it, joins of unlike pieces write out what sounds") {
    SeqIds ids;
    ArrangementPtr a = insertClip(*emptyArrangement(), 0, riff(1, 0, 2 * kBar, {60, 64, 67, 65, 60, 64, 67, 65}), ids);
    a = insertChordEvent(*a, at(0, kBar, kC));
    a = insertChordEvent(*a, at(kBar, kBar, kF));
    a = setFollow(*a, {1}, FollowMode::Close);
    uint32_t right = 0;
    const ArrangementPtr cut = splitClip(*a, 1, kBar, ids, &right);
    CHECK(sameFollow(*clipById(*cut, 1).clip, *clipById(*cut, right).clip));
    CHECK(equal(*clipById(*joinClips(*cut, 1, right), 1).clip, *clipById(*a, 1).clip));

    const ArrangementPtr unlike = setFollow(*cut, {right}, FollowMode::Off);
    const Clip joined = *clipById(*joinClips(*unlike, 1, right), 1).clip;
    CHECK(joined.follow == FollowMode::Off);
    REQUIRE(joined.notes.size() == 8);
    CHECK(joined.notes[4].pitch == 60);   // the right piece as written
    const ArrangementPtr other = setFollow(*cut, {1}, FollowMode::Off);
    const Clip sounded = *clipById(*joinClips(*other, 1, right), 1).clip;
    REQUIRE(sounded.notes.size() == 8);
    CHECK(sounded.notes[5].pitch == 65);  // ... and as it sounds over F
    CHECK(sounded.notes[6].pitch == 69);
}

TEST_CASE("follow io: the mode, the chord, and the format") {
    SeqIds ids;
    Project p;
    ArrangementPtr a = insertClip(*emptyArrangement(), 0, riff(1, 0, kBar, {60, 64}), ids);
    a = insertChordEvent(*a, at(0, kBar, kC));
    p.arrangement = a;
    CHECK(projectFormatFor(p) == 1);
    const std::string plain = projectToJson(p);
    CHECK(plain.find("\"follow\"") == std::string::npos);
    CHECK(plain.find("\"written\"") == std::string::npos);

    // Following, but over the chord it was written on: an older build plays it the same.
    p.arrangement = setFollow(*a, {1}, FollowMode::Root);
    CHECK(projectFormatFor(p) == 1);
    // The chord swapped: now it would not.
    p.arrangement = insertChordEvent(*p.arrangement, at(0, kBar, kG));
    CHECK(projectFormatFor(p) == 5);
    Project back;
    std::string error;
    REQUIRE(projectFromJson(projectToJson(p), &back, &error));
    CHECK(equal(*back.arrangement, *p.arrangement));

    // A note that stands still, and one that is all the clip has: format 1 again.
    auto still = std::make_shared<Clip>(*p.arrangement->tracks[0]->clips[0]);
    for (Note& n : still->notes) n.fixed = true;
    p.arrangement = replaceClip(*p.arrangement, 1, *still, ids);
    CHECK(projectFormatFor(p) == 1);
    REQUIRE(projectFromJson(projectToJson(p), &back, &error));
    CHECK(back.arrangement->tracks[0]->clips[0]->notes[1].fixed);

    // The old flag alone.
    REQUIRE(projectFromJson(R"({"format":1,"arrangement":{"root":2,"scale":1,"tracks":[{"clips":[
        {"id":4,"start":0,"length":500,"followChords":true,"notes":[{"s":10}]},
        {"id":5,"start":500,"length":500,"follow":"sideways","notes":[{"s":10}]}]}]}})", &back, &error));
    const Clip& old = *back.arrangement->tracks[0]->clips[0];
    CHECK(old.follow == FollowMode::Close);
    CHECK(old.written.root == 2);
    CHECK(old.written.scale == 1);
    CHECK(back.arrangement->tracks[0]->clips[1]->follow == FollowMode::Off);
}

TEST_CASE("follow: a toy has no follow setting, since it plays the chords already") {
    SeqIds ids;
    Clip toy = riff(1, 0, kBar, {60});
    toy.loopLength = int32_t(kBar);
    toy.toy = std::make_shared<const Toy>(newToy(ToyKind::Ring, 3));
    ArrangementPtr a = insertClip(*emptyArrangement(), 0, toy, ids);
    a = insertClip(*a, 1, riff(2, 0, kBar, {60}), ids);
    const ArrangementPtr b = setFollow(*a, {1, 2}, FollowMode::Close);
    NR_CHECK_VALID(b);
    CHECK(clipById(*b, 1).clip->follow == FollowMode::Off);
    CHECK(clipById(*b, 2).clip->follow == FollowMode::Close);
}
