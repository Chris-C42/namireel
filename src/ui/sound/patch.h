// SPDX-License-Identifier: GPL-3.0-or-later
// Patches: a track's whole sound kept as a file (DESIGN.md section 2). A patch holds the
// instrument with its settings, both effect slots, the modulation source with its settings
// and depths, and the octave. It does not hold the track's level or pan (those belong to the
// mixer) or the play surface.
//
// The file is JSON, one patch per file:
//
//   {
//    "format": 1,
//    "name": "night ferry",
//    "tags": ["lo-fi", "ambient"],
//    "octave": 0,
//    "instrument": {"id": "nami.tide", "params": {"shape": 0.15, "cutoff": 0.42, ...},
//                   "depth": {"cutoff": 0.3}},
//    "fx": [
//     {"id": "nami.barnacle", "params": {"rate": 0.7, ...}},
//     {"id": ""}
//    ],
//    "mod": {"id": "nami.buoy", "params": {"rate": 0.4, ...}}
//   }
//
// Parameters are stored by their id with normalised values, never by position, so a patch
// survives a module's parameters being reordered: on loading, ids the module does not have
// are ignored and parameters the file does not mention take their defaults. A slot that is
// switched off adds "on": false. A parameter that picks a sample (Drift's "sample") also
// stores the sample's name under "samples", and on loading the name wins when the library
// has a sample of that name, so a patch keeps its sound when the player's own samples move
// the slots about.
//
// Wave 6: the name wins wherever the sample is in the library (not only in the first 32 slots),
// and the sound then names it too (ModuleState::sample), so it keeps it; a name the library does
// not have leaves the slot number as it was, as before. A sample kit (nami.flotsam) adds "kit":
// its sixteen pads, each with its sample by name and its settings (model/kit_json.h). A pad whose
// sample is not in the library is silent, and keeps its name.
//
// Wave 11: a Tiller keeps its recorded stick gesture as "motion" (model/motion.h), optional and
// ignored by older builds, which do not have the module either.
//
// Modulation is optional, so patches made before it load as they always did: "depth" lists
// only the parameters the source moves (by id, -1..1; the rest are 0), and a patch without
// "mod" has an empty modulation slot. Older builds ignore both keys.
//
// The second source works the same way: "modB" is source B (written only when there is one),
// and "depthB" in a slot lists how far B moves its parameters. "depthB" in the "mod" slot is how
// far B moves source A's own parameters. A patch with one source loads it as A, with B empty;
// a build from before the second source loads A and ignores the rest.
//
// Shipped patches live in <assets>/patches, the player's own in <data>/patches. Nothing here
// draws or reads buttons, so all of it can be tested without the app.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "engines/registry.h"
#include "model/project.h"

namespace nr {

constexpr int kPatchFormat = 1;
constexpr int kPatchMinOctave = -3, kPatchMaxOctave = 3;   // the play surface's range
constexpr const char* kPatchFolder = "patches";

struct PatchValue {
    std::string id;       // the parameter's id
    float value = 0.f;    // normalised 0..1
};

struct PatchSampleName {
    std::string param;    // the parameter that picks the sample ("sample")
    std::string name;     // the sample's name ("01-tine")
};

struct PatchSlot {
    std::string id;                          // module id; empty = the slot is empty
    std::vector<PatchValue> params;          // in the module's own order when written by us
    std::vector<PatchSampleName> samples;
    std::vector<PatchValue> depth;           // modulation depths, -1..1; only those that are not 0
    std::vector<PatchValue> depthB;          // the second source's, the same way ("depthB")
    KitPtr kit;                              // a sample kit's pads ("kit", model/kit_json.h); null for other modules
    MotionPtr motion;                        // a recorded stick gesture ("motion", model/motion_json.h); null for other modules
    bool on = true;
};

struct Patch {
    std::string name;
    std::vector<std::string> tags;           // lower case: "lo-fi", "ambient", "house", ...
    int octave = 0;
    PatchSlot instrument;
    PatchSlot fx[2];
    PatchSlot mod;                           // the modulation source; empty in older patches
    PatchSlot modB;                          // the second source; empty in patches made before it
};

// ---- text ----

std::string patchToJson(const Patch& patch);
// Tolerant like the project loader: missing keys take their defaults, unknown keys are
// ignored, values out of range are limited. A file that is not JSON, has no "format", comes
// from a newer format, or names no instrument is refused, with the reason in `error`.
bool patchFromJson(const std::string& text, Patch* out, std::string* error = nullptr);
bool readPatchFile(const std::string& path, Patch* out, std::string* error = nullptr);
bool writePatchFile(const std::string& path, const Patch& patch, std::string* error = nullptr);

// ---- against the modules this build has ----

// A module slot as a patch keeps it: every parameter the module declares, by id.
PatchSlot patchSlot(const ModuleState& state, const ModuleRegistry& registry);
Patch patchFromSound(const Sound& sound, const ModuleRegistry& registry, const std::string& name);
// The first module the patch needs that the registry does not have; empty when it can load.
std::string missingModule(const Patch& patch, const ModuleRegistry& registry);
// A slot as a ModuleState: the module's defaults, then every value whose id it knows. False
// when the module is unknown. An empty slot gives an empty ModuleState.
bool slotState(const PatchSlot& slot, const ModuleRegistry& registry, ModuleState* out);
// Puts the patch's instrument, effects, modulation, octave, and name into `sound`, leaving the
// rest. False, with `sound` untouched, when a module is missing.
bool applyPatch(const Patch& patch, const ModuleRegistry& registry, Sound* sound);
// True when two sounds play the same: the same modules with the same values and depths, and
// the same octave. The names do not count.
bool sameSound(const Sound& a, const Sound& b);
// A number that follows the sound's settings, for picking a name.
uint32_t soundSeed(const Sound& sound);

// ---- styles: the four groups the starter library covers ----

constexpr int kPatchStyles = 4;
const char* patchStyleName(int style);    // "lo-fi", "synth-pop", "house", "hip-hop"
const char* patchStyleTitle(int style);   // "lo-fi and ambient", ...
// True when one of the patch's tags is in the group (each group has two tags).
bool patchHasStyle(const Patch& patch, int style);

// ---- the folders ----

// "salt wave 2" -> "salt-wave-2.json": lower-case letters, digits, and dashes, safe on FAT32.
std::string patchFileName(const std::string& name);

struct PatchEntry {
    Patch patch;
    std::string path;     // the file it came from
    bool mine = false;    // in the player's folder: it can be deleted
};

class PatchLibrary {
public:
    // Forgets what it held and reads every .json file in the two folders; either may be empty
    // or missing. Files that cannot be read are skipped (skipped() counts them). Order:
    // shipped patches by instrument (the registry's order, unknown ones last), then style,
    // then name; then the player's own by name. Without a registry, by name only.
    void scan(const std::string& shippedDir, const std::string& mineDir, const ModuleRegistry* registry);

    int count() const { return (int)entries_.size(); }
    const PatchEntry& at(int index) const { return entries_[(size_t)index]; }
    int skipped() const { return skipped_; }
    // The entry read from `path`, or -1.
    int find(const std::string& path) const;
    // True when a patch other than entry `except` already has this name (case does not count).
    bool nameTaken(const std::string& name, int except = -1) const;
    // Two seaside words picked by `seed` (model/names.h, the words new tapes get), with a
    // number added when the name is taken.
    std::string freeName(uint32_t seed) const;

    // Writes the patch as a new file in `mineDir` (made if missing), named from the patch's
    // name, and adds it. Returns its index in the new order, or -1 with the reason in `error`.
    // An existing file is never replaced.
    int add(const std::string& mineDir, const Patch& patch, std::string* error = nullptr);
    // Deletes one of the player's own patches, file and entry. Shipped ones are refused.
    bool remove(int index, std::string* error = nullptr);
    // Renames one of the player's own patches: the name inside the file and the file's own
    // name. The name is tidied as a tape's is (tidyName in model/names.h) and must keep a
    // letter or a digit; a name another patch has is refused, as are shipped patches. The new
    // file is written before the old one goes, so a failure never loses the patch. Returns the
    // entry's index in the new order (the same entry, untouched, when the tidied name is the
    // one it has), or -1 with the reason, fit to show the player, in `error`.
    int rename(int index, const std::string& name, std::string* error = nullptr);

private:
    void sort();
    // A path in `dir` for a file named after `name` that nothing is using, numbered when
    // the plain one is taken; `own` (the file being renamed) counts as free. Empty when none.
    static std::string freePath(const std::string& dir, const std::string& name, const std::string& own);

    std::vector<PatchEntry> entries_;
    const ModuleRegistry* registry_ = nullptr;
    int skipped_ = 0;
};

// ---- browsing ----

enum PatchFilter : int {
    kFilterAll = 0,
    kFilterInstrument = 1,   // patches for the focused track's instrument
    kFilterMine = 2,
    kFilterStyle = 3,        // kFilterStyle + style
    kPatchFilters = kFilterStyle + kPatchStyles
};
// "all", "this instrument", "mine", then the style names.
const char* patchFilterName(int filter);
// The library positions a filter shows, in library order. `instrumentId` serves
// kFilterInstrument. `out` is cleared first and keeps its capacity.
void filterPatches(const PatchLibrary& library, int filter, const std::string& instrumentId, std::vector<int>* out);

}  // namespace nr
