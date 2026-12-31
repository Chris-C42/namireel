// SPDX-License-Identifier: GPL-3.0-or-later
// Value comparison for the project structs. These are named functions, not operator==, so
// that another module can never define a clashing operator for the same types.
#pragma once

#include "model/project.h"

namespace nr {

bool equal(const Note& a, const Note& b);
bool equal(const Chord& a, const Chord& b);
bool equal(const AutoPoint& a, const AutoPoint& b);
bool equal(const AutoLane& a, const AutoLane& b);
bool equal(const ChordRef& a, const ChordRef& b);
bool equal(const Clip& a, const Clip& b);
bool equal(const Region& a, const Region& b);
bool equal(const TrackLane& a, const TrackLane& b);
bool equal(const ChordEvent& a, const ChordEvent& b);
bool equal(const ModuleState& a, const ModuleState& b);
bool equal(const Sound& a, const Sound& b);
bool equal(const Strip& a, const Strip& b);
bool equal(const Master& a, const Master& b);

// Same contents, wherever the lanes and clips are stored. A null track equals only a null track.
bool equal(const Arrangement& a, const Arrangement& b);
// Everything in the project, including nextId. Null arrangements are equal only to each other.
bool equal(const Project& a, const Project& b);

// True when the two arrangements have the same settings and chords and share the very same
// lane objects: the cheap test for "this edit changed nothing". Every edit function returns
// an arrangement identical to its input when it has nothing to do.
bool identical(const Arrangement& a, const Arrangement& b);

}  // namespace nr
