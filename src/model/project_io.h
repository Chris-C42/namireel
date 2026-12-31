// SPDX-License-Identifier: GPL-3.0-or-later
// Saving and loading a project folder: project.json plus takes/*.wav. See DESIGN.md section 6.
//
// None of these functions throws. On failure they return false and, when `error` is given,
// say why in a sentence a person can read.
#pragma once

#include <string>
#include <vector>

#include "model/document.h"
#include "model/project.h"

namespace nr {

// The newest format this build reads. A file is written with the lowest number that can read
// it safely (projectFormatFor), so a tape that uses nothing new still opens in older builds.
//   1  everything up to wave 4. New fields since then are optional and harmless to miss.
//   2  pattern clips: a build that knows only format 1 would read a step without a lock
//      (kNoLock) as the value 0 and play the wrong sound, so it must refuse the file instead.
//      Any step count up to 64 and any step length stay format 2: a pattern's step is its
//      loop divided by its count, which the builds of waves 5 and 6 read and play that way.
//   3  a pattern step's chance or ratchet (wave 7). Builds of waves 5 and 6 would read the
//      notes' chance and ratchet but play them as an ordinary clip's: chance diced afresh for
//      each note and each time round a tape loop, a ratchet spread over the note's length
//      rather than its step. The tape would not sound as it does here, so they refuse it.
//   4  a move (wave 11, model/automation.h) that an older build would not play as it does here: of a
//      modulation source or a selector, on a pattern, or asleep because its module is not in the
//      slot. A move of a dial of the instrument or an effect, on an ordinary clip, needs no more
//      than 1: every build since wave 1 plays it.
//   5  wave 12: what an older build would play wrongly or not at all. A clip that follows the
//      chord lane, a toy clip (a ring, the buoys, the pool) whose notes are made as it plays,
//      and a track that plays the chord lane itself. Each adds its own test to
//      projectFormatFor; whatever an older build plays the same stays at its old number.
constexpr int kProjectFormat = 5;
int projectFormatFor(const Project& project);
constexpr const char* kProjectFileName = "project.json";

// Writes the project into `dir`, creating it if needed.
//   1. New takes are written (each to a temporary file, then renamed).
//   2. project.json is written to a temporary file, then renamed over the old one.
//   3. Take files that no arrangement in the history refers to are removed.
// If step 1 or 2 fails nothing has been deleted, so the previous save still loads.
bool saveProject(const std::string& dir, Document& doc, std::string* error = nullptr);

// The same from its parts, so a save can run on a worker thread while the document goes on
// being edited: `project` is a copy of Document::project() and `referenced` is
// Document::referencedTakes(), both taken together on the document's thread. Nothing here
// touches a Document; the take store looks after its own locking.
bool saveProjectParts(const std::string& dir, const Project& project, TakeStore& takes,
                      const std::vector<TakeId>& referenced, std::string* error = nullptr);

// Loads the project in `dir` into the document, replacing what it held and clearing its
// history. On failure the document is left as it was.
//
// Loading is tolerant: missing keys take their defaults, unknown keys are ignored, values out
// of range are limited, and clips or regions that overlap or lie off the tape are trimmed by
// the same rules as editing, so the loaded arrangement always passes validate(). Regions
// whose take file is missing or unreadable are dropped, and regions that reach past the end
// of their take are shortened, so every region loaded refers to audio that exists. Each such
// repair is described in `warnings` (one per line) when it is given.
//
// A file made by a newer format than kProjectFormat is refused rather than half-read.
bool loadProject(const std::string& dir, Document& doc, std::string* error = nullptr,
                 std::string* warnings = nullptr);

// The two halves without the files, for tests and tools. projectFromJson() applies the same
// tolerance as loadProject() but knows nothing about takes.
std::string projectToJson(const Project& project);
bool projectFromJson(const std::string& text, Project* out, std::string* error = nullptr);

}  // namespace nr
