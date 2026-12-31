// SPDX-License-Identifier: GPL-3.0-or-later
// The phrase looper's phrase (model/phrase.h): made from what was played, moved to another key,
// kept in the file.
#include <string>

#include "doctest.h"

#include "model/compare.h"
#include "model/document.h"
#include "model/edit.h"
#include "model/music.h"
#include "model/phrase.h"
#include "model/project_io.h"

using namespace nr;

namespace {

constexpr int32_t kBar = 4 * kPPQ;

PlayedPhrase played(std::initializer_list<PlayedPhrase::Note> notes) {
    PlayedPhrase p;
    p.track = 0;
    for (const PlayedPhrase::Note& n : notes) p.notes[p.count++] = n;
    return p;
}

}  // namespace

TEST_CASE("phrase: steps from its first note, and as many whole bars as it reaches into") {
    // E G A E in C major, the last an octave up, with an F sharp between.
    const Phrase p = makePhrase(played({{500, 900, 64, 100}, {980, 1300, 67, 90}, {1460, 1500, 66, 80}, {2900, 3300, 76, 70}}), 0,
                                kScaleMajor, kBar);
    REQUIRE(p.count == 4);
    CHECK(p.length == kBar);
    CHECK(p.notes[0].start == 0);
    CHECK(p.notes[0].length == 400);
    CHECK(p.notes[0].step == 0);
    CHECK(p.notes[1].start == 480);
    CHECK(p.notes[1].step == 2);
    CHECK(p.notes[2].step == 1);     // F, and a semitone
    CHECK(p.notes[2].chroma == 1);
    CHECK(p.notes[3].step == 7);
    CHECK(p.notes[3].velocity == 70);
    // From D: D F (E and a semitone) D'.
    CHECK(phraseNote(62, p.notes[1].step, p.notes[1].chroma, 0, kScaleMajor) == 65);
    CHECK(phraseNote(62, p.notes[2].step, p.notes[2].chroma, 0, kScaleMajor) == 65);
    CHECK(phraseNote(62, p.notes[3].step, p.notes[3].chroma, 0, kScaleMajor) == 74);
    // A chord struck first: the lowest of it stands for the key, however its notes fell.
    const Phrase chord = makePhrase(played({{0, 900, 67, 100}, {10, 900, 60, 100}, {20, 900, 64, 100}}), 0, kScaleMajor, kBar);
    CHECK(chord.notes[0].step == 4);
    CHECK(chord.notes[1].step == 0);
    CHECK(makePhrase(PlayedPhrase(), 0, kScaleMajor, kBar).count == 0);
}

TEST_CASE("phrase: how long it is") {
    auto length = [](std::initializer_list<PlayedPhrase::Note> notes) { return makePhrase(played(notes), 0, 0, kBar).length; };
    CHECK(length({{0, 100, 60, 100}}) == kBar);
    CHECK(length({{0, 100, 60, 100}, {3600, 3900, 62, 100}}) == kBar);             // let go a little late
    CHECK(length({{0, 100, 60, 100}, {kBar, kBar + 100, 62, 100}}) == 2 * kBar);
    CHECK(length({{0, 100, 60, 100}, {kBar - 60, kBar + 100, 62, 100}}) == 2 * kBar);   // the second bar's first beat, early
    CHECK(length({{0, 2 * kBar, 60, 100}}) == 2 * kBar);                          // held through two bars
    CHECK(length({{0, 100, 60, 100}, {9 * kBar, 9 * kBar + 10, 62, 100}}) == kBar);     // past four bars: not in it
    const Phrase three = makePhrase(played({{0, 100, 60, 100}, {2900, 3000, 62, 100}}), 0, 0, 3 * kPPQ);
    CHECK(three.length == 2 * 3 * kPPQ);   // bars of 3/4
}

TEST_CASE("phrase: every key of every scale stands on itself, and steps stay in the scale") {
    for (int scale = 0; scale < scaleCount(); ++scale) {
        for (int root = 0; root < 12; ++root) {
            for (int key = 24; key < 100; ++key) {
                CHECK(phraseNote(key, 0, 0, root, scale) == key);
                if (inScale(key, root, scale))
                    for (int s = -9; s <= 9; ++s) CHECK(inScale(phraseNote(key, s, 0, root, scale), root, scale));
            }
        }
    }
}

TEST_CASE("phrase: a chord's root, and the way the lane moves it") {
    const uint8_t c[3] = {64, 67, 72}, am7[4] = {57, 60, 64, 67}, f[3] = {60, 65, 69}, two[2] = {60, 62}, dim[3] = {62, 65, 71};
    CHECK(phraseRoot(c, 3) == 72);      // C over E
    CHECK(phraseRoot(am7, 4) == 57);    // not C6
    CHECK(phraseRoot(f, 3) == 65);
    CHECK(phraseRoot(two, 2) == 60);    // no chord to speak of: the lowest
    CHECK(phraseRoot(dim, 3) == 71);    // B dim over D
    CHECK(laneShift(0, 3, kScaleMajor) == 3);
    CHECK(laneShift(0, 4, kScaleMajor) == -3);
    CHECK(laneShift(5, 0, kScaleMajor) == 2);
    CHECK(laneShift(2, 2, kScaleMajor) == 0);
    CHECK(laneShift(0, 7, kScaleMajor) == 0);
}

TEST_CASE("phrase: kept with the tape, both takes, at the old format number") {
    Project p;
    p.arrangement = emptyArrangement();
    const std::string plain = projectToJson(p);
    CHECK(plain.find("phrase") == std::string::npos);
    PhraseTakes& t = p.phrases[4];
    t.take[0] = std::make_shared<Phrase>(makePhrase(played({{0, 400, 60, 100}, {480, 900, 64, 90}}), 0, 0, kBar));
    t.take[1] = std::make_shared<Phrase>(makePhrase(played({{0, 200, 62, 80}, {4000, 4400, 61, 70}}), 0, 0, kBar));
    t.now = 1;
    PerformSettings& s = p.sounds[4].perform;
    s.phrase = true;
    s.phraseFinish = true;
    s.phraseSnap = 5;
    s.phraseLength = 3;
    CHECK(projectFormatFor(p) == 1);
    Project back;
    std::string error;
    REQUIRE(projectFromJson(projectToJson(p), &back, &error));
    CHECK(samePhrases(back.phrases[4], t));
    CHECK(samePerform(back.sounds[4].perform, s));
    CHECK(equal(p, back));
    CHECK(back.phrases[4].current()->count == 2);
    back.phrases[4].now = 0;
    CHECK_FALSE(equal(p, back));
    // Rubbish in the file is brought into range or left out.
    std::string text = projectToJson(p);
    const size_t at = text.find("\"takes\"");
    REQUIRE(at != std::string::npos);
    const size_t note = text.find("[0,", at);
    REQUIRE(note != std::string::npos);
    text.replace(note, 3, "[-99999,");
    REQUIRE(projectFromJson(text, &back, &error));
    CHECK(back.phrases[4].take[0]->notes[0].start == 0);
    // The arpeggio and the phrase never play together.
    s.arp = ArpMode::Up;
    CHECK_FALSE(sanitized(s).phrase);
    // Through the document: a change is seen by whoever saves and sends, and is no undo step.
    TakeStore takes;
    Document doc;
    const uint64_t rev = doc.soundRevision();
    doc.setPhrases(2, t);
    CHECK(doc.soundRevision() != rev);
    CHECK_FALSE(doc.canUndo());
    const uint64_t now = doc.soundRevision();
    doc.setPhrases(2, t);
    CHECK(doc.soundRevision() == now);
}
