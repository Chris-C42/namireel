// SPDX-License-Identifier: GPL-3.0-or-later
// Where tapes live: <dataDir>/tapes/<name>/ (a project folder, see model/project_io.h), and
// <dataDir>/state.json, which remembers what belongs to the player rather than to a tape: the
// last tape that was open, the preferences, and how far the TAPE room is zoomed.
//
// A tape's name is its folder's name. A new tape gets two seaside words at once ("reef wave",
// model/names.h); the tape browser renames it by renaming the folder. Tapes made before that
// are called "tape-001" and so on, and are tapes like any other. Deleted tapes are moved to
// <dataDir>/trash/, and exported songs are written to <dataDir>/exports/.
//
//   {
//     "lastTape": "tape-003",
//     "noteLayout": "clockwise",        clockwise | alternating | left to right | thirds
//     "countIn": 1,                     bars: 0 (off), 1, 2. Older files wrote false or true (one bar)
//     "countStyle": "click",            click | pre-roll
//     "recordQuantize": 0,              a grid as steps in a 4/4 bar: 0 (off), 32, 16, 8, and
//                                       24 and 12 for sixteenth and eighth triplets
//     "recordSwing": 0,                 per cent of a grid step, 0 to 75
//     "recordStrength": 100,            per cent, 0 to 100
//     "recordClick": true,
//     "recordMode": "replace",          replace | overdub: what a take does to what it lands on
//     "recordAs": "notes",              notes | sound | mic: what F1 records (ui/rooms/prefs.h)
//     "tapeZoom": 8,                    bars across the TAPE room: 1 2 4 8 16 32 64
//     "rollGrid": 16,                   the NOTES room's grid, written like recordQuantize: 4 8 12 16 24 32
//     "rollBars": 2,                    bars across the NOTES room: 1 2 4 8
//     "rollRows": "scale",              scale | all
//     "tapeSnap": "grid",               the TAPE room's selection: grid | free
//     "micGain": 0,                     the record panel's gain, dB, -12 to +36 (wave 7)
//     "micThreshold": -30,              where a recording that starts on sound starts, dBFS, -60 to -6
//     "micStart": "a",                  a | sound: A records at once, or arms for sound
//     "micNormalise": true,             a kept recording is raised to -1 dBFS
//     "tipsMode": "auto",               auto | on | off: first-day tips (wave 9; auto stops after
//                                       the first few sessions)
//     "sessionCount": 3,                how many times the app has started with this data folder
//     "tipsSeen": "rooms,sheet",        the tips this player has been shown (ui/help/tips.h)
//     "welcomeCard": "done"             pending | done: the welcome card at the first start; a
//                                       folder with no state.json is a first start
//
// Every key has a capital letter in it, so no tape's name (lower case only) is ever taken for one.
//   }
//
// A key that is missing or unreadable keeps its default, so older files still load.
#pragma once

#include <string>
#include <vector>

#include "engines/registry.h"
#include "ui/kit/audio_model.h"
#include "ui/rooms/prefs.h"
#include "ui/rooms/studio.h"

namespace nr {

struct PlayerState {
    std::string lastTape;               // a folder, absolute or relative to the tapes folder; empty = none
    Prefs prefs;
    int zoomBars = kDefaultZoomBars;
    // Help for a newcomer (wave 9).
    int sessions = 0;                   // starts so far
    std::string tipsSeen;               // tip ids, joined by commas
    bool welcomePending = false;        // the welcome is still to be shown
};

// The two halves of state.json without the file, for tests.
std::string stateToJson(const PlayerState& state);
PlayerState stateFromJson(const std::string& text);

class TapeShelf {
public:
    explicit TapeShelf(const std::string& dataDir) : dataDir_(dataDir) {}

    std::string tapesDir() const;
    std::string tapeDir(const std::string& name) const;
    std::string statePath() const;

    std::string trashDir() const;
    std::string exportsDir() const;

    // Tape folders that hold a project, sorted by name.
    std::vector<std::string> list() const;
    // A name for a new tape: two words nothing on the shelf is called yet. The same shelf
    // always gives the same name (model/names.h), so scripted runs repeat.
    std::string freeName() const;
    // A name for a copy of a tape: "<name> 2", "<name> 3", ...; a number the name already ends
    // in is counted on from ("reef wave 2" gives "reef wave 3").
    std::string copyName(const std::string& name) const;
    // True when something on the shelf already has this name (a tape, or any other folder).
    bool taken(const std::string& name) const;
    // Moves a tape's folder to the trash. False when it could not be moved.
    bool moveToTrash(const std::string& name) const;
    // Copies a tape's project file and takes into a new folder. Slow: for the worker thread.
    bool copyTape(const std::string& from, const std::string& to) const;

    // state.json. readState() returns false, leaving `out` at its defaults, when there is no
    // file. Both only read this object, so a worker thread may call writeState().
    bool readState(PlayerState* out) const;
    bool writeState(const PlayerState& state) const;

private:
    std::string dataDir_;
};

// The last part of a path ("a/b/tape-003" -> "tape-003").
std::string baseName(const std::string& path);

// Makes `doc` a new tape: 100 BPM, 4/4, C major, machine nami.pocket, every track's instrument
// nami.tide at its defaults, nami.cove at its defaults in track 1's FX 1, the other effect slots
// empty, send A a reverb and send B an echo (setNewTapeSends), focus on track 1. Clears the
// history and the takes.
void makeNewTape(Document& doc, const ModuleRegistry& registry, const std::string& name);

}  // namespace nr
