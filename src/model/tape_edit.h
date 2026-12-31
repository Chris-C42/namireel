// SPDX-License-Identifier: GPL-3.0-or-later
// Tape craft: the edits the TAPE room makes on whole pieces of tape. A piece is a clip or a
// region. Like the functions of edit.h these are pure: each takes an arrangement and returns a
// new one that shares what did not change, never null, and identical() to the input (compare.h)
// when there was nothing to do.
//
// What a cut does (splitClip, splitRegion, and every range edit of edit.h):
//   - a note that sounds across the cut stays in the left piece and ends at the cut. It does
//     not start again in the right piece;
//   - a looping clip goes on looping on both sides: the right piece's loop is turned so that it
//     plays what it played before;
//   - a region plays the same audio under every tape frame as before, reversed or not.
//
// What a join does:
//   - two clips that touch become one clip with the left one's id and settings. Loops are
//     written out as notes, unless the right clip was carrying on the left clip's loop (as the
//     two halves of a cut looping clip do): then the one clip loops as before. A note that was
//     shortened by a cut stays short. Clips that follow the chord lane in different ways are first
//     written out as they sound, and the one clip follows nothing;
//   - two regions that touch become one only when the right one carries on the left one's
//     audio: the same take, gain, and direction, with the take frames running on without a
//     gap. Anything else is two different recordings, which only a bounce can make one.
#pragma once

#include <cstdint>
#include <vector>

#include "model/edit.h"

namespace nr {

// ---- the piece under a point ----

enum class PieceKind : uint8_t { None = 0, Clip = 1, Region = 2 };

struct PieceHit {
    PieceKind kind = PieceKind::None;
    int track = -1;
    uint32_t id = 0;
    // Where the piece lies, in both units. A clip's ticks are exact and its frames worked out
    // from them at the tempo; a region's frames are exact and its ticks worked out from them.
    TapeRange range;
    explicit operator bool() const { return kind != PieceKind::None; }
};

// The piece on a track under a point of the tape, given in both units: the clip covering the
// tick, or where there is no clip the region covering the frame. A piece covers its start and
// not its end, so right at a cut the piece after the cut is the one found.
PieceHit pieceAt(const Arrangement& a, int track, int64_t tick, int64_t frame);

// One piece as a clipboard: its own length, and only its own kind. Empty for an empty hit.
Clipboard copyPiece(const Arrangement& a, const PieceHit& piece);
ArrangementPtr removePiece(const Arrangement& a, const PieceHit& piece);

// ---- cuts ----

// Cuts a piece at the point (a clip at the tick, a region at the frame). Nothing happens when
// the point is not strictly inside it.
ArrangementPtr splitPiece(const Arrangement& a, const PieceHit& piece, int64_t tick, int64_t frame,
                          IdSource& ids);
// Cuts the pieces of a track at both edges of a range, wherever an edge falls strictly inside
// one, so that the range holds whole pieces only.
ArrangementPtr splitAtEdges(const Arrangement& a, int track, const TapeRange& range, unsigned kinds,
                            IdSource& ids);

// ---- joins ----

// True when `right` carries on the audio of `left` (see the top of this file).
bool regionsJoin(const Region& left, const Region& right);
// The clip two clips make when `right` starts where `left` ends. For clips that do not touch
// the result is `left`, unchanged. `track` is where they are: a pattern written out with the
// rest plays its steps' chance and ratchets as notes (model/pattern.h, heardPatternNotes).
Clip joinedClip(const Clip& left, const Clip& right, int track = 0);

// Joins two pieces of one kind, named by id. They must be on the same track, the right one
// starting exactly where the left one ends, and regions must pass regionsJoin(). The one piece
// keeps the left one's id.
ArrangementPtr joinClips(const Arrangement& a, uint32_t leftId, uint32_t rightId);
ArrangementPtr joinRegions(const Arrangement& a, uint32_t leftId, uint32_t rightId);

struct JoinCount {
    int joined = 0;    // seams closed
    int refused = 0;   // regions that touch but hold different audio
};

// Closes the seam at a point. With the point exactly on a seam (the start of the piece under
// it, where another piece of its kind ends), that seam. Otherwise the piece under the point is
// joined with the piece that follows it, or failing that with the piece before it.
ArrangementPtr joinAt(const Arrangement& a, int track, int64_t tick, int64_t frame, JoinCount* count = nullptr);
// Closes every seam that lies strictly inside the range, so a stretch that was selected becomes
// one piece and stays cut off from what lies outside it.
ArrangementPtr joinInRange(const Arrangement& a, int track, const TapeRange& range, unsigned kinds,
                           JoinCount* count = nullptr);

// ---- several tracks at once ----

// What a copy or a lift of several neighbouring tracks holds: one Clipboard per track, the
// top track first. Each lane carries only the kinds of piece that were found on its track, so
// dropping notes never wipes audio that lies under them, nor the other way round.
struct TapeClipboard {
    std::vector<Clipboard> lanes;
    bool empty() const;
    int64_t ticks() const;    // the longest lane, for clips
    int64_t frames() const;   // ... and for regions
    int pieces() const;
    void clear() { lanes.clear(); }
};

TapeClipboard copyTracks(const Arrangement& a, int trackFrom, int trackTo, const TapeRange& range);
ArrangementPtr eraseTracks(const Arrangement& a, int trackFrom, int trackTo, const TapeRange& range,
                           IdSource& ids);
// True when a drop with its first lane on `track` would land on no piece of a kind it carries.
bool dropLandsFree(const Arrangement& a, int track, const TapeRange& at, const TapeClipboard& clipboard);
// Lays the lanes onto `track` and the tracks below it (lanes that would fall below the last
// track are left out). Each lane replaces what was there over its whole length, for the kinds
// it carries (dropClipboard in edit.h).
ArrangementPtr dropTracks(const Arrangement& a, int track, const TapeRange& at, const TapeClipboard& clipboard,
                          IdSource& ids);

// ---- markers ----
//
// Places on the tape to jump to, kept in ticks so they stay on their bars when the tempo
// changes. They are part of the arrangement: dropping or removing one is an undo step.

// Adds a marker. Nothing happens when one is already at that tick or the tick is off the tape.
ArrangementPtr addMarker(const Arrangement& a, int64_t tick);
// Removes the marker at exactly this tick.
ArrangementPtr removeMarker(const Arrangement& a, int64_t tick);
// The index of the marker within `slack` ticks of a tick (the nearest), or -1.
int markerNear(const Arrangement& a, int64_t tick, int64_t slack = 0);
// The nearest marker strictly before / after a tick, or -1.
int64_t markerBefore(const Arrangement& a, int64_t tick);
int64_t markerAfter(const Arrangement& a, int64_t tick);

}  // namespace nr
