// SPDX-License-Identifier: GPL-3.0-or-later
// Clips that follow the chord lane (wave 12, DESIGN.md sections 6 and 7): one riff written once,
// changing with every chord.
//
// A following clip remembers the chord its notes were written against (Clip::written). Where the
// lane holds a chord, each note plays as its match in that chord. The clip chooses how (FollowMode).
//
// With the root the whole clip shifts by the root's smallest movement (six semitones either way goes
// down), and its shape is kept:
//   - a note of the written chord becomes the same member of the sounding one: root to root, third
//     to third (a suspended chord's second or fourth counts as its third), fifth to fifth, and so
//     on; a member the sounding chord does not have becomes its nearest note;
//   - any other note keeps its step of the key, counted from the chord's root. Where the sounding
//     chord alters that step (the F sharp of D7 in C major), the altered one is taken;
//   - a note outside the key keeps its distance from the nearest step.
// Stay close moves the parts as little as they can move: the written chord's members are led to
// those of the sounding chord as a hand would lead them (matchOf: in order round the octave, each
// voice to a member of its own while there are enough, the least movement in all), so C E G is
// C F A over F and C E A over Am. Any other note keeps its place above the member below it, in steps
// of the key as the sounding chord has them.
//
// Where the lane is empty a following clip plays as written. The chord at a note's written start
// decides (before swing and micro timing), and a note sounding across a change keeps sounding. A
// note struck a shade before a change belongs to the chord it leads into: kFollowEarly.
//
// All of it is integer arithmetic on small tables, without allocation, so the audio thread plays
// exactly what the rooms draw, on every machine.
#pragma once

#include <cstdint>
#include <vector>

#include "model/music.h"
#include "model/project.h"

namespace nr {

// A chord in its key, taken apart for followNote().
struct ChordHarmony {
    int8_t root = 0;         // the chord's root, a pitch class
    int8_t steps = 7;        // steps of the key in an octave
    int8_t tones = 0;
    int8_t key[12] = {};     // semitones from the root up to each step of the key
    int8_t ladder[12] = {};  // the same as the chord has them: a member stands on its own step
    int8_t interval[kMaxChordNotes] = {};    // the chord's members, semitones above the root, 0..11, ascending
    int8_t step[kMaxChordNotes] = {};        // the step of the ladder each stands on
    ChordRole role[kMaxChordNotes] = {};
};
ChordHarmony harmonyOf(const Chord& chord, int root, int scale);
inline ChordHarmony harmonyOf(const ChordRef& ref) { return harmonyOf(ref.chord, ref.root, ref.scale); }

// Stay close: the member of `now` each member of `written` is led to.
struct ChordMatch {
    int8_t to[kMaxChordNotes] = {};
};
ChordMatch matchOf(const ChordHarmony& written, const ChordHarmony& now);

// The pitch a note written over one chord sounds over another. Off returns the note. The same
// chord twice returns it too, in either mode.
int followNote(int note, const ChordHarmony& written, const ChordHarmony& now, FollowMode mode);
int followNote(int note, const ChordHarmony& written, const ChordHarmony& now, FollowMode mode, const ChordMatch& match);
// The note to write so that `sounds` is what plays: the nearest one that does it, or -1. There is
// none for a pitch no written note leads to (two notes can come together on one).
int unfollowNote(int sounds, const ChordHarmony& written, const ChordHarmony& now, FollowMode mode);

// A note this many ticks before a chord change (25 ms at 120 BPM) already plays the coming chord: a
// hand that is a shade early means the chord it leads into. Short of the last repeat of a sixteenth's
// ratchet, so a pattern written out as notes still plays the same.
constexpr int kFollowEarly = kPPQ / 20;
// The place in the lane of the chord a note starting at `tick` plays, or -1 for none.
int followedChord(const std::vector<ChordEvent>& lane, int64_t tick);

// ---- a clip on the lane, for the rooms and the edits ----

bool sameFollow(const Clip& a, const Clip& b);

// What a clip's notes sound, note by note. Keeps the last chord taken apart, so a run of notes
// under one chord costs one look. Points at the arrangement and the clip: use it and let it go.
class ClipFollower {
public:
    // `drums`: the track plays a drum module, whose notes are pads and never move.
    ClipFollower(const Arrangement& a, const Clip& c, bool drums = false);
    // The clip follows, wherever the lane has chords.
    bool on() const { return on_; }
    // The pitch of a note of the clip whose start falls at tape tick `at` (its own pass's).
    int pitch(const Note& n, int64_t at);
    int pitch(int note, int64_t at);
    // The note to write for a pitch heard at `at`, or -1.
    int written(int sounds, int64_t at);

private:
    bool look(int64_t at);
    const Arrangement& a_;
    FollowMode mode_;
    bool on_;
    ChordHarmony written_, now_;
    ChordMatch match_;
    int at_ = -1;   // the lane's chord now_ is
};

// True when some note of the clip sounds different from how it is written.
bool followSounds(const Arrangement& a, const Clip& c);

// A note about to go into a clip that follows, as it was heard at tape tick `at`: its pitch becomes
// the one that sounds so there, or, where none does, the note is marked to play as written
// (Note::fixed). So what was played is what plays back. Nothing changes for a clip that does not follow.
void writeHeard(const Arrangement& a, const Clip& c, int64_t at, Note& n);
// The same for the notes of one batch (starts are tape ticks): notes that would be written on one
// pitch at one start keep apart. On a pattern each is taken where its nearest step sounds.
void writeHeard(const Arrangement& a, const Clip& c, std::vector<Note>& batch);

// The chord a clip starting at `start` is written against when it begins to follow: the lane's
// there, or the first chord of the key.
ChordRef chordRefAt(const Arrangement& a, int64_t start);
// The mode of the named clips, as one edit. Switched on, a clip remembers the chord at its start;
// one that follows already keeps the chord it has. Clips marked as drums are left alone.
ArrangementPtr setFollow(const Arrangement& a, const std::vector<uint32_t>& clips, FollowMode mode);
// The chord following clips are written against. Clips that do not follow are left alone.
ArrangementPtr setWrittenChord(const Arrangement& a, const std::vector<uint32_t>& clips, const ChordRef& ref);
// The chords to choose that from: the key's own, then those of the kept list and the lane that are
// not among them, each harmony once and in its plain position.
std::vector<Chord> writtenChoices(const Arrangement& a);
// True when two chords are the same harmony, whatever their voicing and octave.
bool sameHarmony(const Chord& a, const Chord& b, int root, int scale);

// The clip as it is heard, written out as an ordinary clip that follows nothing: loops and a
// pattern's chances and ratchets as notes. The clip itself when there would be too many notes.
Clip writtenOut(const Arrangement& a, int track, const Clip& c);

const char* followName(FollowMode mode);   // "off", "with the root", "stay close"

}  // namespace nr
