// SPDX-License-Identifier: GPL-3.0-or-later
// Pure editing functions for the arrangement. See DESIGN.md section 6.
//
// Every function that edits takes a `const Arrangement&` and returns a new arrangement that
// shares each unchanged TrackLane and Clip with the input. None of them throws, and none ever
// returns null. A function that has nothing to do (unknown id, bad track, empty span, the same
// value) returns an arrangement for which identical(input, result) is true (compare.h);
// Document::commit drops such a step, so callers do not need to check first.
//
// The input should be a valid arrangement. Two faults are mended rather than trusted, because
// nothing could be computed with them: null track pointers become empty tracks, and a tempo
// outside kMinBpm..kMaxBpm is brought inside. So a default-constructed Arrangement works as a
// starting point, though emptyArrangement() is the proper one.
//
// What every function keeps true (and validate() checks):
//   - every track pointer is non-null;
//   - clips are sorted by start and never overlap each other; the same for regions;
//   - lengths are > 0;
//   - clips lie inside 0..tapeLengthTicks(bpm), regions inside 0..kTapeFrames;
//   - clip ids are unique among clips and region ids among regions, and none is 0;
//   - notes are sorted by start and lie inside their clip; automation points likewise.
//
// Placing a clip over other clips (or a region over regions) trims what was there. A piece
// that sticks out on one side keeps its id; when something is cut in two, the left piece keeps
// the id and the right piece gets a new one from the IdSource. Document is an IdSource, so
// call sites pass the document:
//
//     doc.commit("Record", insertClip(doc.arrangement(), track, clip, doc));
//
// Trimming never moves contents on the tape: notes keep their tape position, and a trimmed
// region's `offset` is adjusted so the same audio stays under the same tape frame.
//
// A reversed region plays take frames [offset, offset + length) backwards: tape frame
// start + i reads take frame offset + length - 1 - i.
#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "model/project.h"

namespace nr {

// Hands out ids for clips and regions that an edit creates. Document implements it.
class IdSource {
public:
    virtual ~IdSource() {}
    virtual uint32_t newId() = 0;
};

// ---- basics ----

// A valid arrangement with eight empty tracks and default settings.
ArrangementPtr emptyArrangement();

// The length of the tape in ticks at a tempo: framesToTicks(kTapeFrames, bpm).
int64_t tapeLengthTicks(double bpm);
inline int64_t tapeLengthTicks(const Arrangement& a) { return tapeLengthTicks(a.bpm); }

// Checks every rule listed above. On failure, `why` (when given) says what is wrong.
bool validate(const Arrangement& a, std::string* why = nullptr);

// ---- clips (ticks) ----

// Puts a clip on a track. The part of it that lies off the tape is cut away. A clip with
// id 0, or with an id that another clip already has, is given a new id.
ArrangementPtr insertClip(const Arrangement& a, int track, Clip clip, IdSource& ids);
ArrangementPtr removeClip(const Arrangement& a, uint32_t id);
// Swaps the clip with this id for `clip` (whose id field is ignored) on the same track. This
// is how note edits reach the arrangement. If the new clip covers different ground, clips in
// its way are trimmed. A replacement equal to what is there changes nothing.
ArrangementPtr replaceClip(const Arrangement& a, uint32_t id, Clip clip, IdSource& ids);
// Moves a clip with its contents. The start is limited so the whole clip stays on the tape.
ArrangementPtr moveClip(const Arrangement& a, uint32_t id, int toTrack, int64_t toStart, IdSource& ids);
// Sets a clip's edges; its contents stay where they are on the tape.
ArrangementPtr resizeClip(const Arrangement& a, uint32_t id, int64_t newStart, int64_t newLength,
                          IdSource& ids);
// Cuts a clip in two at a tape tick strictly inside it. rightIdOut receives the new piece's id
// (0 when nothing was cut).
ArrangementPtr splitClip(const Arrangement& a, uint32_t id, int64_t atTick, IdSource& ids,
                         uint32_t* rightIdOut = nullptr);
// Places a copy of a clip. newIdOut receives the copy's id (0 when nothing was copied).
ArrangementPtr duplicateClip(const Arrangement& a, uint32_t id, int toTrack, int64_t toStart,
                             IdSource& ids, uint32_t* newIdOut = nullptr);

// ---- notes inside a clip ----
//
// These return a new Clip; hand it to replaceClip(). Notes stay sorted by start; notes with
// the same start keep the order in which they were added. A note is identified by its index
// in Clip::notes. An index that does not exist leaves the clip unchanged.

// Adds a note, limited to fit inside the clip. A note that starts outside the clip is not
// added. An existing note with the same start and pitch is replaced. indexOut receives the
// new note's index, or -1.
Clip addNote(const Clip& clip, Note note, int* indexOut = nullptr);
Clip removeNote(const Clip& clip, int index);
// Removes several notes at once. Indexes may come in any order.
Clip removeNotes(const Clip& clip, const std::vector<int>& indexes);
// Replaces every field of a note. indexOut receives its index afterwards.
Clip replaceNote(const Clip& clip, int index, Note note, int* indexOut = nullptr);
Clip moveNote(const Clip& clip, int index, int32_t newStart, int newPitch, int* indexOut = nullptr);
Clip setNoteLength(const Clip& clip, int index, int32_t length);
Clip setNoteVelocity(const Clip& clip, int index, int velocity);
// Moves notes by semitones: all of them, or the listed ones. The shift is reduced if needed so
// that every moved note stays in 0..127 and the shape is kept.
Clip transposeNotes(const Clip& clip, int semitones, const std::vector<int>* indexes = nullptr);
// Pulls starts and/or lengths towards a grid. strength 1 lands on the grid, 0 changes nothing.
// A quantized length is at least one grid step. Note::micro is scaled by (1 - strength) when
// starts are quantized.
Clip quantizeNotes(const Clip& clip, int32_t grid, float strength, bool starts = true,
                   bool lengths = false, const std::vector<int>* indexes = nullptr);
// Adds a batch of notes, as overdub recording does. Same rules as addNote for each.
Clip mergeNotes(const Clip& clip, const std::vector<Note>& batch);
// Sets the lane of one parameter (its slot, param, curve mark, and module), replacing what was
// there. A lane without points removes it. For moves see withCurve() in automation.h.
Clip setAutoLane(const Clip& clip, AutoLane lane);

// ---- regions (frames) ----

// Puts a region on a track. The part off the tape is cut away. A region with take 0 is not
// inserted. A region with id 0, or with an id another region has, is given a new id.
ArrangementPtr insertRegion(const Arrangement& a, int track, Region region, IdSource& ids);
ArrangementPtr removeRegion(const Arrangement& a, uint32_t id);
ArrangementPtr moveRegion(const Arrangement& a, uint32_t id, int toTrack, int64_t toStart, IdSource& ids);
// Sets a region's edges; the audio stays where it is on the tape. The edges cannot go past
// the ends of the take, whose length the caller supplies in takeFrames.
ArrangementPtr resizeRegion(const Arrangement& a, uint32_t id, int64_t newStart, int64_t newLength,
                            int64_t takeFrames, IdSource& ids);
ArrangementPtr splitRegion(const Arrangement& a, uint32_t id, int64_t atFrame, IdSource& ids,
                           uint32_t* rightIdOut = nullptr);
constexpr float kMaxRegionGain = 4.f;
ArrangementPtr setRegionGain(const Arrangement& a, uint32_t id, float gain);   // 0..kMaxRegionGain
ArrangementPtr setRegionReversed(const Arrangement& a, uint32_t id, bool reversed);

// ---- ranges on one track ----

enum RangeKinds : unsigned { kRangeClips = 1, kRangeRegions = 2, kRangeBoth = 3 };

// A stretch of tape in both units: clips are cut in ticks, regions in frames.
struct TapeRange {
    int64_t tickStart = 0, tickEnd = 0;
    int64_t frameStart = 0, frameEnd = 0;
};
// Either builder converts with the arrangement's tempo and limits the range to the tape.
TapeRange rangeFromTicks(const Arrangement& a, int64_t tickStart, int64_t tickEnd);
TapeRange rangeFromFrames(const Arrangement& a, int64_t frameStart, int64_t frameEnd);

// What was lifted or copied from a range. Starts are measured from the start of the range,
// and ids are 0; dropClipboard() gives the pieces new ids.
struct Clipboard {
    unsigned kinds = 0;             // RangeKinds that were lifted
    int64_t ticks = 0;              // the range's length, for clips
    int64_t frames = 0;             // the range's length, for regions
    std::vector<Clip> clips;
    std::vector<Region> regions;
    bool empty() const { return clips.empty() && regions.empty(); }
};

ArrangementPtr eraseRange(const Arrangement& a, int track, const TapeRange& range, unsigned kinds,
                          IdSource& ids);
Clipboard copyRange(const Arrangement& a, int track, const TapeRange& range, unsigned kinds);
// copyRange() into `out` (when given), then eraseRange().
ArrangementPtr liftRange(const Arrangement& a, int track, const TapeRange& range, unsigned kinds,
                         Clipboard* out, IdSource& ids);
// Lays a clipboard onto a track with its start at `at` (only at.tickStart and at.frameStart
// are used). Like tape, the whole lifted length replaces what was there, silence included,
// for the kinds the clipboard holds.
ArrangementPtr dropClipboard(const Arrangement& a, int track, const TapeRange& at,
                             const Clipboard& clipboard, IdSource& ids);

// ---- settings ----

// The loop is switched off if it would be empty. In and out may be given in either order.
ArrangementPtr setLoop(const Arrangement& a, bool on, int64_t inTick, int64_t outTick);
// Limited to kMinBpm..kMaxBpm. Clips keep their ticks, so they move against the regions. A
// slower tempo makes the tape shorter in ticks: clips, chords, and the loop are trimmed to it.
ArrangementPtr setTempo(const Arrangement& a, double bpm);
// num 1..32; den one of 1, 2, 4, 8, 16, 32 (other values go to the nearest of these).
ArrangementPtr setTimeSignature(const Arrangement& a, int num, int den);
ArrangementPtr setKey(const Arrangement& a, int root, int scale);
ArrangementPtr setSwing(const Arrangement& a, float swing);   // 0..1
ArrangementPtr setMachine(const Arrangement& a, const std::string& machineId);
// The machine's character amount, held to 0..kMaxCharacter (a value that is not a number is 1).
constexpr float kMaxCharacter = 2.f;
ArrangementPtr setMachineCharacter(const Arrangement& a, float amount);

// ---- chord lane and progression ----

// Puts a chord on the chord lane, trimming chords it overlaps.
ArrangementPtr insertChordEvent(const Arrangement& a, ChordEvent event);
ArrangementPtr eraseChordRange(const Arrangement& a, int64_t tickStart, int64_t tickEnd);
// The chord sounding at a tick, or null. The pointer lives as long as the arrangement.
const ChordEvent* chordEventAt(const Arrangement& a, int64_t tick);
ArrangementPtr setProgression(const Arrangement& a, std::vector<Chord> chords);

// ---- queries ----

struct ClipHit {
    int track = -1;
    int index = -1;                       // in TrackLane::clips
    std::shared_ptr<const Clip> clip;
    explicit operator bool() const { return clip != nullptr; }
};
struct RegionHit {
    int track = -1;
    int index = -1;                       // in TrackLane::regions
    const Region* region = nullptr;       // lives as long as the arrangement
    explicit operator bool() const { return region != nullptr; }
};

// The clip covering a tape tick on a track (start <= tick < end), or an empty hit.
ClipHit clipAt(const Arrangement& a, int track, int64_t tick);
RegionHit regionAt(const Arrangement& a, int track, int64_t frame);
ClipHit clipById(const Arrangement& a, uint32_t id);
RegionHit regionById(const Arrangement& a, uint32_t id);

// ---- notes on a track, by where they are on the tape ----
//
// The piano roll and the drum grid work on a whole track, not on one clip. A note is named by
// the tape tick where it starts and its pitch: clips never overlap, and a clip never holds two
// notes with the same start and pitch, so that names one note, and the name survives edits to
// other notes (an index into Clip::notes does not).

struct NoteRef {
    int64_t tick = 0;   // where the note starts on the tape
    int pitch = 0;
};

struct NoteHit {
    ClipHit clip;       // the clip holding the note; empty when there is no such note
    int index = -1;     // in clip.clip->notes
    explicit operator bool() const { return index >= 0; }
    const Note& note() const { return clip.clip->notes[size_t(index)]; }
    int64_t tick() const { return clip.clip->start + note().start; }   // its start on the tape
    NoteRef ref() const {
        NoteRef r;
        r.tick = tick();
        r.pitch = note().pitch;
        return r;
    }
};

// The note that starts at exactly this tick with this pitch, or an empty hit.
NoteHit noteAt(const Arrangement& a, int track, const NoteRef& ref);
// The note of this pitch under a stretch of tape [from, to): one that starts inside it if there
// is one (the earliest), otherwise one that started before and is still sounding at `from`.
NoteHit noteUnder(const Arrangement& a, int track, int64_t from, int64_t to, int pitch);

// Takes notes off a track, then puts notes on it, as one edit. This is how the piano roll and
// the drum grid place, delete, move, lengthen, and paste.
//   remove   notes by name; a name that matches nothing is skipped.
//   add      notes whose `start` is a tape tick. Each goes into the clip under its start,
//            replacing a note with the same start and pitch.
// Where a note starts outside every clip, ground is made for it: the loop's span when the
// loop is on and the note starts inside it, otherwise the bar the note starts in. A clip that
// overlaps or touches that ground grows to take it in (the one before the note if there is
// one, else the one after); with none, a new clip is made on the ground. A note that runs
// past the end of its clip makes the clip grow to the end of the bar the note ends in.
// Growing never trims another clip: it stops at the neighbour, and the note is cut to the room
// there is. A clip that loses its last note stays where it is, empty. A pattern clip
// (model/pattern.h) never grows: a note put on it is folded into its loop, onto the nearest step.
ArrangementPtr rewriteNotes(const Arrangement& a, int track, const std::vector<NoteRef>& remove,
                            const std::vector<Note>& add, IdSource& ids);

// ---- recording, like tape ----
//
// One pass of a recording laid onto a track. `notes` start at tape ticks; only those starting
// inside the pass's stretch [rangeStart, rangeEnd) (the loop, the punch, or the whole tape)
// count. `takeClips` names the clips this recording has made so far (empty when it starts);
// it is updated to name them afterwards.
//   - A note that starts on a pattern clip is folded onto its steps (foldIntoPattern); the
//     pattern is never cut.
//   - Every other note belongs to the take. The take covers the bars that hold its notes (a
//     note held across a bar line counts for both), inside the pass's stretch and outside any
//     pattern: one clip per unbroken run of them. There it cuts away what other clips held,
//     as a placed clip does, so a clip it covers in part keeps its notes outside the cut.
//   - Within one recording the take's clips gather: a later pass adds its notes to the take
//     clip under them and extends it, or makes another, for bars newly played; take clips
//     that come to touch become one, which keeps the left one's id.
//   - Bars of the pass in which nothing was played are left exactly as they were: every
//     other clip is shared with the input, untouched. Regions are never touched.
// With no note to place, the result is identical() to the input.
//
// A note that goes into a clip which follows the chord lane (model/chord_follow.h) is written as the
// note that sounds there as it was played, so the recording plays back what was heard. `drums`: the
// track plays pads, which never follow.
//
// `overdub` adds to what is there instead of cutting it (wave 7):
//   - A note that starts on a clip (not a pattern, not one of this recording's own) is added
//     into that clip, as a note placed in the roll is: one of the same pitch at the same place
//     is replaced. On a looping clip it lands where it was heard, in the loop. A note that runs
//     past the clip's end makes the clip grow to the end of the bar the note ends in, as far
//     as the next clip and the pass's stretch let it; notes played later in that bar go in too.
//   - A note on empty tape belongs to the take, which covers the bars that hold its notes as
//     above but only where the tape is empty: nothing is ever cut, and a held note stops at
//     the next clip.
//   - Patterns fold, the take's clips gather from pass to pass, and the stretch limits all of
//     it, as without overdub.
ArrangementPtr recordTake(const Arrangement& a, int track, int64_t rangeStart, int64_t rangeEnd,
                          const std::vector<Note>& notes, std::vector<uint32_t>& takeClips, IdSource& ids,
                          bool overdub = false, bool drums = false);

// ---- the quantize grid, in tape ticks ----
//
// Grid lines are counted from the start of each bar. With swing, every second line of a bar
// (the 2nd, 4th, ...) comes late by swing * grid: 0 is straight, 1/3 is a triplet shuffle.
struct QuantizeSpec {
    int32_t grid = 0;        // ticks between lines; 0 or less = off
    float swing = 0.f;       // 0..kMaxSwing, a share of one grid step
    float strength = 1.f;    // 0 leaves a note where it is, 1 puts it on the line
};
constexpr float kMaxSwing = 0.75f;

// The grid line nearest a tick. Halfway between two lines goes to the later one.
int64_t nearestGridTick(int64_t tick, int32_t grid, float swing, int64_t barTicks);
// The tick pulled towards its nearest line by the strength. The same tick when the grid is off.
int64_t quantizedTick(int64_t tick, const QuantizeSpec& q, int64_t barTicks);

// Every take the arrangement's regions refer to, ascending, each once.
std::vector<TakeId> usedTakes(const Arrangement& a);

// Where the last clip or region ends; 0 for an empty tape. Clips are converted at the tempo.
int64_t contentEndFrames(const Arrangement& a);
int64_t contentEndTicks(const Arrangement& a);

}  // namespace nr
