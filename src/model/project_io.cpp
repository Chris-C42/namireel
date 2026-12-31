// SPDX-License-Identifier: GPL-3.0-or-later
#include "model/project_io.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <utility>
#include <vector>

#include "nlohmann/json.hpp"

#include "core/slots.h"
#include "model/automation.h"
#include "model/chord_follow.h"
#include "model/edit.h"
#include "model/fs.h"
#include "model/kit_json.h"
#include "model/motion_json.h"
#include "model/toy_json.h"
#include "model/music.h"
#include "model/pattern.h"
#include "model/take_files.h"
#include "model/tape_edit.h"

namespace nr {

namespace {

using json = nlohmann::json;            // reading: key order does not matter
using ojson = nlohmann::ordered_json;   // writing: keys stay in the order they are added

bool fail(std::string* error, const std::string& message) {
    if (error) *error = message;
    return false;
}

// ---------------------------------------------------------------------------------------
// Writing
// ---------------------------------------------------------------------------------------

// A float as the shortest decimal that reads back as exactly the same float. Without this,
// 0.1f would be written as 0.10000000149011612.
double tidy(float f) {
    if (!std::isfinite(f)) return 0.0;   // JSON has no way to write these
    char buf[40];
    for (int digits = 1; digits <= 9; ++digits) {
        std::snprintf(buf, sizeof buf, "%.*g", digits, double(f));
        const double d = std::strtod(buf, nullptr);
        if (float(d) == f) return d;
    }
    return double(f);
}

ojson moduleToJson(const ModuleState& m) {
    ojson j = ojson::object();
    j["id"] = m.id;
    j["on"] = m.on;
    ojson params = ojson::array();
    for (float v : m.params) params.push_back(tidy(v));
    j["params"] = std::move(params);
    // Modulation depths only when there are any, so a sound without them is saved as before.
    bool anyDepth = false;
    for (float d : m.depth) anyDepth = anyDepth || d != 0.f;
    if (anyDepth) {
        ojson depth = ojson::array();
        for (float d : m.depth) depth.push_back(tidy(d));
        j["depth"] = std::move(depth);
    }
    // The second source's depths the same way: a sound with one source is saved as before.
    bool anyDepthB = false;
    for (float d : m.depthB) anyDepthB = anyDepthB || d != 0.f;
    if (anyDepthB) {
        ojson depth = ojson::array();
        for (float d : m.depthB) depth.push_back(tidy(d));
        j["depthB"] = std::move(depth);
    }
    // Wave 6, both optional: the sample a sampler is pinned to, and a sample kit's pads.
    if (!m.sample.empty()) j["sample"] = m.sample;
    if (m.kit) j["kit"] = kitToJson(*m.kit);
    // Wave 11, optional: a recorded stick gesture. An older build ignores it (format 1 holds).
    if (m.motion && !m.motion->still()) j["motion"] = motionToJson(*m.motion);
    return j;
}

ojson noteToJson(const Note& n) {
    // Short keys, and the rarely used fields only when they are not at their defaults: a clip
    // can hold thousands of these.
    ojson j = ojson::object();
    j["s"] = n.start;
    j["l"] = n.length;
    j["p"] = int(n.pitch);
    j["v"] = int(n.velocity);
    if (n.chance != 100) j["c"] = int(n.chance);
    if (n.ratchet != 1) j["r"] = int(n.ratchet);
    if (n.micro != 0) j["m"] = int(n.micro);
    if (n.glide) j["g"] = true;
    if (n.fixed) j["fixed"] = true;   // wave 12: does not follow the chords
    return j;
}

ojson chordToJson(const Chord& c) {
    ojson j = ojson::object();
    j["degree"] = int(c.degree);
    j["quality"] = int(c.quality);
    j["ext"] = int(c.extensions);
    j["voicing"] = int(c.voicing);
    j["octave"] = int(c.octave);
    j["nudge"] = ojson::array({int(c.nudge[0]), int(c.nudge[1]), int(c.nudge[2]), int(c.nudge[3])});
    return j;
}

ojson clipToJson(const Clip& c) {
    ojson j = ojson::object();
    j["id"] = c.id;
    j["start"] = c.start;
    j["length"] = c.length;
    j["loopLength"] = c.loopLength;
    // The old flag stays, so a build before wave 12 reads the file as it always did; the mode and the
    // chord the notes were written against (wave 12) are there only when the clip follows.
    j["followChords"] = c.follow != FollowMode::Off;
    if (c.follow != FollowMode::Off) {
        j["follow"] = c.follow == FollowMode::Root ? "root" : "close";
        ojson written = chordToJson(c.written.chord);
        written["root"] = int(c.written.root);
        written["scale"] = int(c.written.scale);
        j["written"] = std::move(written);
    }
    j["drum"] = c.drum;
    if (c.steps != 0) j["steps"] = int(c.steps);   // a pattern; older files have no such key
    if (c.toy) j["toy"] = toyToJson(*c.toy);       // a sequencer toy (wave 12)
    ojson notes = ojson::array();
    for (const Note& n : c.notes) notes.push_back(noteToJson(n));
    j["notes"] = std::move(notes);
    ojson lanes = ojson::array();
    for (const AutoLane& l : c.lanes) {
        ojson lane = ojson::object();
        lane["slot"] = int(l.slot);
        lane["param"] = int(l.param);
        // Moves (wave 11); other lanes are written as they always were.
        if (l.curve) lane["curve"] = true;
        if (l.hold) lane["hold"] = true;
        if (!l.module.empty()) lane["module"] = l.module;
        ojson points = ojson::array();
        for (const AutoPoint& p : l.points) points.push_back(ojson::array({p.tick, tidy(p.value)}));
        lane["points"] = std::move(points);
        lanes.push_back(std::move(lane));
    }
    j["lanes"] = std::move(lanes);
    return j;
}

ojson regionToJson(const Region& r) {
    ojson j = ojson::object();
    j["id"] = r.id;
    j["take"] = r.take;
    j["start"] = r.start;
    j["offset"] = r.offset;
    j["length"] = r.length;
    j["gain"] = tidy(r.gain);
    j["reversed"] = r.reversed;
    return j;
}

ojson arrangementToJson(const Arrangement& a) {
    ojson j = ojson::object();
    j["bpm"] = a.bpm;
    j["sig"] = ojson::array({int(a.sigNum), int(a.sigDen)});
    j["root"] = int(a.root);
    j["scale"] = int(a.scale);
    j["scaleName"] = scaleName(a.scale);   // for people reading the file; not read back
    j["swing"] = tidy(a.swing);
    j["machine"] = a.machine;
    // Wave 6, optional: written only when it is not the machine as designed. An older build
    // that does not know it plays the tape at 100 %.
    if (a.character != 1.f) j["character"] = tidy(a.character);
    ojson loop = ojson::object();
    loop["on"] = a.loop;
    loop["in"] = a.loopIn;
    loop["out"] = a.loopOut;
    j["loop"] = std::move(loop);

    ojson tracks = ojson::array();
    for (const auto& lane : a.tracks) {
        ojson t = ojson::object();
        ojson clips = ojson::array();
        ojson regions = ojson::array();
        if (lane) {
            for (const auto& c : lane->clips) {
                if (c) clips.push_back(clipToJson(*c));
            }
            for (const Region& r : lane->regions) regions.push_back(regionToJson(r));
        }
        t["clips"] = std::move(clips);
        t["regions"] = std::move(regions);
        tracks.push_back(std::move(t));
    }
    j["tracks"] = std::move(tracks);

    ojson chords = ojson::array();
    for (const ChordEvent& e : a.chords) {
        ojson c = ojson::object();
        c["start"] = e.start;
        c["length"] = e.length;
        c["chord"] = chordToJson(e.chord);
        chords.push_back(std::move(c));
    }
    j["chords"] = std::move(chords);

    ojson progression = ojson::array();
    for (const Chord& c : a.progression) progression.push_back(chordToJson(c));
    j["progression"] = std::move(progression);
    // Written only when there are some, so a tape without markers reads as it always did.
    if (!a.markers.empty()) {
        ojson markers = ojson::array();
        for (int64_t m : a.markers) markers.push_back(m);
        j["markers"] = std::move(markers);
    }
    return j;
}

ojson soundToJson(const Sound& s) {
    ojson j = ojson::object();
    j["name"] = s.name;
    j["instrument"] = moduleToJson(s.instrument);
    j["fx"] = ojson::array({moduleToJson(s.fx[0]), moduleToJson(s.fx[1])});
    j["mod"] = moduleToJson(s.mod);
    if (!s.modB.id.empty()) j["modB"] = moduleToJson(s.modB);   // only when there is one, as before it
    j["octave"] = int(s.octave);
    j["surface"] = int(s.surface);
    // How the track is played live (wave 5): only when it differs from the defaults, so a tape
    // that never touched it is written as before.
    if (!samePerform(s.perform, PerformSettings())) {
        const PerformSettings& p = s.perform;
        ojson perf = ojson::object();
        perf["strum"] = int(p.strum);
        perf["strumMs"] = int(p.strumMs);
        perf["slop"] = int(p.slop);
        perf["lead"] = p.lead;
        perf["latch"] = p.latch;
        perf["arp"] = int(p.arp);
        // Wave 6, optional: the pattern Select + L2 brings back, when it is not the default.
        if (arpComesBack(p) != ArpMode::Up && p.arp == ArpMode::Off) perf["arpLast"] = int(arpComesBack(p));
        perf["arpRate"] = int(p.arpRate);
        perf["arpOctaves"] = int(p.arpOctaves);
        perf["arpGate"] = int(p.arpGate);
        // Wave 12, each only when it is not the default. An older build skips them: all but
        // playLane act on live playing alone, and that one makes the tape format 5.
        const PerformSettings plain;
        if (p.playLane) perf["playLane"] = true;
        if (p.marks != plain.marks) perf["marks"] = p.marks;
        if (p.phrase) perf["phrase"] = true;
        if (p.phraseFinish) perf["phraseFinish"] = true;
        if (p.phraseSnap != plain.phraseSnap) perf["phraseSnap"] = int(p.phraseSnap);
        if (p.phraseLength != plain.phraseLength) perf["phraseLength"] = int(p.phraseLength);
        j["perform"] = std::move(perf);
    }
    return j;
}

// A track's phrase takes (wave 12), optional: {"now": 0 or 1, "takes": [take or null, take or null]},
// each note [start, length, steps, semitones off, velocity]. Live playing only: format 1 holds.
bool anyPhrase(const PhraseTakes& p) { return p.take[0] || p.take[1]; }

ojson phrasesToJson(const PhraseTakes& p) {
    ojson takes = ojson::array();
    for (const PhrasePtr& t : p.take) {
        if (!t) {
            takes.push_back(nullptr);
            continue;
        }
        ojson notes = ojson::array();
        for (int i = 0; i < t->count; ++i) {
            const PhraseNote& n = t->notes[i];
            notes.push_back(ojson::array({int(n.start), int(n.length), int(n.step), int(n.chroma), int(n.velocity)}));
        }
        ojson j = ojson::object();
        j["length"] = t->length;
        j["notes"] = std::move(notes);
        takes.push_back(std::move(j));
    }
    ojson out = ojson::object();
    out["now"] = int(p.now & 1);
    out["takes"] = std::move(takes);
    return out;
}

// A track's quick slots (wave 11), optional: eight entries, null for an empty one, and no key at
// all for a track with none, so a tape without them is written as before. An older build ignores
// the key and plays the tape the same, since no slot is heard until it is switched to: format 1.
bool anyQuickSlot(const QuickSlotRow& row) {
    for (const SoundPtr& s : row)
        if (s) return true;
    return false;
}

ojson quickSlotsToJson(const QuickSlotRow& row) {
    ojson list = ojson::array();
    for (const SoundPtr& s : row) {
        if (!s) {
            list.push_back(nullptr);
            continue;
        }
        ojson j = soundToJson(*s);
        j.erase("surface");   // how the track is played, not part of a slot
        list.push_back(std::move(j));
    }
    return list;
}

ojson stripToJson(const Strip& s) {
    ojson j = ojson::object();
    j["level"] = tidy(s.level);
    j["pan"] = tidy(s.pan);
    j["send"] = ojson::array({tidy(s.send[0]), tidy(s.send[1])});
    j["mute"] = s.mute;
    j["solo"] = s.solo;
    return j;
}

ojson masterToJson(const Master& m) {
    ojson j = ojson::object();
    j["fx"] = moduleToJson(m.fx);
    j["sendFx"] = ojson::array({moduleToJson(m.sendFx[0]), moduleToJson(m.sendFx[1])});
    // The three EQ gains keep the place they had; the bell's frequency has its own key, since
    // files from before it was added have an unused fourth value there.
    j["eq"] = ojson::array({tidy(m.eq[0]), tidy(m.eq[1]), tidy(m.eq[2])});
    j["eqFreq"] = tidy(m.eq[3]);
    j["drive"] = tidy(m.drive);
    j["comp"] = ojson::array({tidy(m.comp[0]), tidy(m.comp[1]), tidy(m.comp[2]), tidy(m.comp[3]), tidy(m.comp[4])});
    j["return"] = ojson::array({tidy(m.sendReturn[0]), tidy(m.sendReturn[1])});
    j["level"] = tidy(m.level);
    return j;
}

std::string compact(const ojson& j) {
    // "replace" keeps a name with broken UTF-8 from making the whole save fail.
    return j.dump(-1, ' ', false, ojson::error_handler_t::replace);
}

// Writes a value so the file can be read and compared by people: containers that hold other
// containers get one member per line; containers of plain values (a note, a region, an array
// of 32 parameters) stay on one line.
void emit(const ojson& j, int depth, std::string& out) {
    bool nested = false;
    if (j.is_structured()) {
        for (auto it = j.begin(); it != j.end(); ++it) {
            if (it->is_structured() && !it->empty()) {
                nested = true;
                break;
            }
        }
    }
    if (!nested) {
        out += compact(j);
        return;
    }
    const std::string pad(size_t(depth) + 1, ' ');
    out += j.is_object() ? "{\n" : "[\n";
    bool first = true;
    for (auto it = j.begin(); it != j.end(); ++it) {
        if (!first) out += ",\n";
        first = false;
        out += pad;
        if (j.is_object()) {
            out += compact(ojson(it.key()));
            out += ": ";
        }
        emit(*it, depth + 1, out);
    }
    out += "\n";
    out += std::string(size_t(depth), ' ');
    out += j.is_object() ? "}" : "]";
}

// ---------------------------------------------------------------------------------------
// Reading. Every access checks the type first, so nothing here relies on the JSON library
// throwing; a value of the wrong type is treated as missing.
// ---------------------------------------------------------------------------------------

const json* member(const json& j, const char* key) {
    if (!j.is_object()) return nullptr;
    const auto it = j.find(key);
    return it == j.end() ? nullptr : &*it;
}

const json* arrayMember(const json& j, const char* key) {
    const json* v = member(j, key);
    return (v && v->is_array()) ? v : nullptr;
}

bool readNumber(const json* v, double* out) {
    if (!v || !v->is_number()) return false;
    const double d = v->get<double>();
    if (!std::isfinite(d)) return false;
    *out = d;
    return true;
}

bool readInt(const json* v, int64_t* out) {
    if (!v) return false;
    if (v->is_number_unsigned()) {
        const uint64_t u = v->get<uint64_t>();
        *out = u > uint64_t(INT64_MAX) ? INT64_MAX : int64_t(u);
        return true;
    }
    if (v->is_number_integer()) {
        *out = v->get<int64_t>();
        return true;
    }
    double d = 0;
    if (!readNumber(v, &d)) return false;
    *out = (int64_t)std::llround(clamp(d, -9.0e18, 9.0e18));
    return true;
}

int64_t intOr(const json& j, const char* key, int64_t def, int64_t lo, int64_t hi) {
    int64_t v = 0;
    return readInt(member(j, key), &v) ? clamp(v, lo, hi) : def;
}

double numberOr(const json& j, const char* key, double def) {
    double v = 0;
    return readNumber(member(j, key), &v) ? v : def;
}

// A number that fits in a float; anything else gives the default. The range is checked
// before converting: a double too big for a float has no defined conversion.
bool readFloat(const json* v, float* out) {
    double d = 0;
    if (!readNumber(v, &d) || d > 3.0e38 || d < -3.0e38) return false;
    *out = float(d);
    return true;
}

float floatOr(const json& j, const char* key, float def) {
    float f = 0.f;
    return readFloat(member(j, key), &f) ? f : def;
}

float floatAt(const json* array, size_t index, float def) {
    if (!array || index >= array->size()) return def;
    float f = 0.f;
    return readFloat(&(*array)[index], &f) ? f : def;
}

int64_t intAt(const json* array, size_t index, int64_t def, int64_t lo, int64_t hi) {
    if (!array || index >= array->size()) return def;
    int64_t v = 0;
    return readInt(&(*array)[index], &v) ? clamp(v, lo, hi) : def;
}

bool boolOr(const json& j, const char* key, bool def) {
    const json* v = member(j, key);
    if (!v) return def;
    if (v->is_boolean()) return v->get<bool>();
    double d = 0;
    return readNumber(v, &d) ? d != 0.0 : def;
}

std::string stringOr(const json& j, const char* key, const std::string& def) {
    const json* v = member(j, key);
    return (v && v->is_string()) ? v->get<std::string>() : def;
}

ModuleState readModule(const json* j) {
    ModuleState m;
    if (!j || !j->is_object()) return m;
    m.id = stringOr(*j, "id", m.id);
    m.on = boolOr(*j, "on", m.on);
    const json* params = arrayMember(*j, "params");
    for (size_t i = 0; i < m.params.size(); ++i) m.params[i] = clamp(floatAt(params, i, 0.f), 0.f, 1.f);
    const json* depth = arrayMember(*j, "depth");   // optional: absent in files without modulation
    for (size_t i = 0; i < m.depth.size(); ++i) m.depth[i] = clamp(floatAt(depth, i, 0.f), -1.f, 1.f);
    const json* depthB = arrayMember(*j, "depthB");   // optional: absent in files with one source
    for (size_t i = 0; i < m.depthB.size(); ++i) m.depthB[i] = clamp(floatAt(depthB, i, 0.f), -1.f, 1.f);
    // Wave 6, optional: absent in older files, which then play as they always did.
    m.sample = stringOr(*j, "sample", "");
    if (const json* kit = member(*j, "kit")) {
        KitState k;
        if (kitFromJson(*kit, &k)) m.kit = std::make_shared<const KitState>(std::move(k));
    }
    if (const json* motion = member(*j, "motion")) {   // wave 11, optional
        MotionState g;
        if (motionFromJson(*motion, &g)) m.motion = std::make_shared<const MotionState>(std::move(g));
    }
    return m;
}

// What a patch covers of a sound: the modules, the octave, and the name. A track's sound and a
// quick slot are both read this way.
void readPhrases(const json& j, PhraseTakes& out) {
    const json* takes = arrayMember(j, "takes");
    if (!takes) return;
    for (size_t k = 0; k < takes->size() && k < 2; ++k) {
        const json& t = (*takes)[k];
        const json* notes = t.is_object() ? arrayMember(t, "notes") : nullptr;
        if (!notes) continue;
        Phrase p;
        p.length = int32_t(intOr(t, "length", 4 * kPPQ, 1, kMaxPhraseTicks));
        for (const json& n : *notes) {
            if (p.count >= kMaxPhraseNotes) break;
            if (!n.is_array() || n.size() != 5) continue;
            int v[5];
            bool whole = true;
            for (size_t i = 0; i < 5; ++i) {
                whole = whole && n[i].is_number_integer();
                v[i] = whole ? int(clamp<int64_t>(n[i].get<int64_t>(), -32768, 32767)) : 0;
            }
            if (!whole) continue;
            PhraseNote& x = p.notes[p.count++];
            x.start = int16_t(v[0]);
            x.length = int16_t(v[1]);
            x.step = int8_t(clamp(v[2], -100, 100));
            x.chroma = int8_t(clamp(v[3], -12, 12));
            x.velocity = uint8_t(clamp(v[4], 1, 127));
        }
        if (p.count > 0) out.take[k] = std::make_shared<const Phrase>(sanitized(p));
    }
    out.now = uint8_t(intOr(j, "now", 0, 0, 1));
}

void readSoundModules(const json& s, Sound& sound) {
    sound.name = stringOr(s, "name", sound.name);
    sound.instrument = readModule(member(s, "instrument"));
    const json* fx = arrayMember(s, "fx");
    for (size_t i = 0; i < 2; ++i) {
        sound.fx[i] = readModule((fx && i < fx->size()) ? &(*fx)[i] : nullptr);
    }
    sound.mod = readModule(member(s, "mod"));
    sound.modB = readModule(member(s, "modB"));   // absent before the second source: empty
    sound.octave = int8_t(intOr(s, "octave", 0, -10, 10));
}

Chord readChord(const json* j) {
    Chord c;
    if (!j || !j->is_object()) return c;
    c.degree = int8_t(intOr(*j, "degree", c.degree, -128, 127));
    c.quality = uint8_t(intOr(*j, "quality", c.quality, 0, 255));
    c.extensions = uint8_t(intOr(*j, "ext", c.extensions, 0, 255));
    c.voicing = int8_t(intOr(*j, "voicing", c.voicing, -128, 127));
    c.octave = int8_t(intOr(*j, "octave", c.octave, -128, 127));
    const json* nudge = arrayMember(*j, "nudge");
    for (size_t i = 0; i < 4; ++i) c.nudge[i] = int8_t(intAt(nudge, i, 0, -128, 127));
    return c;
}

// How a clip follows the chords. A file that has only the flag of before wave 12 (nothing ever set
// it) stays close to the first chord of the tape's key.
void readFollow(const json& j, int root, int scale, Clip& c) {
    const std::string mode = stringOr(j, "follow", boolOr(j, "followChords", false) ? "close" : "off");
    c.follow = mode == "root" ? FollowMode::Root : (mode == "close" ? FollowMode::Close : FollowMode::Off);
    if (c.follow == FollowMode::Off) return;
    c.written.root = uint8_t(root);
    c.written.scale = uint8_t(scale);
    const json* written = member(j, "written");
    if (!written || !written->is_object()) return;
    c.written.chord = readChord(written);
    c.written.root = uint8_t(intOr(*written, "root", root, 0, 11));
    c.written.scale = uint8_t(intOr(*written, "scale", scale, 0, scaleCount() - 1));
}

Clip readClip(const json& j) {
    Clip c;
    c.id = uint32_t(intOr(j, "id", 0, 0, UINT32_MAX));
    c.start = intOr(j, "start", 0, INT64_MIN, INT64_MAX);
    c.length = intOr(j, "length", 0, INT64_MIN, INT64_MAX);
    c.loopLength = int32_t(intOr(j, "loopLength", 0, 0, INT32_MAX));
    c.drum = boolOr(j, "drum", false);
    c.steps = uint8_t(intOr(j, "steps", 0, 0, 255));
    if (const json* toy = member(j, "toy")) {
        Toy t;
        if (toyFromJson(*toy, &t) && c.loopLength > 0) {
            c.loopLength = clamp(c.loopLength, kMinToyPass, kMaxToyPass);
            t.offset %= c.loopLength;
            c.toy = std::make_shared<const Toy>(t);
            c.steps = 0;
        }
    }
    if (const json* notes = arrayMember(j, "notes")) {
        c.notes.reserve(notes->size());
        for (const json& n : *notes) {
            if (!n.is_object()) continue;
            Note note;
            note.start = int32_t(intOr(n, "s", note.start, INT32_MIN, INT32_MAX));
            note.length = int32_t(intOr(n, "l", note.length, INT32_MIN, INT32_MAX));
            note.pitch = uint8_t(intOr(n, "p", note.pitch, 0, 127));
            note.velocity = uint8_t(intOr(n, "v", note.velocity, 1, 127));
            note.chance = uint8_t(intOr(n, "c", note.chance, 0, 100));
            note.ratchet = uint8_t(intOr(n, "r", note.ratchet, 1, 255));
            note.micro = int16_t(intOr(n, "m", note.micro, INT16_MIN, INT16_MAX));
            note.glide = boolOr(n, "g", note.glide);
            note.fixed = boolOr(n, "fixed", note.fixed);
            c.notes.push_back(note);
        }
    }
    if (const json* lanes = arrayMember(j, "lanes")) {
        for (const json& l : *lanes) {
            if (!l.is_object()) continue;
            AutoLane lane;
            lane.slot = uint8_t(intOr(l, "slot", 0, 0, kSoundSlots - 1));
            lane.param = uint8_t(intOr(l, "param", 0, 0, kParamsPerModule - 1));
            if (const json* points = arrayMember(l, "points")) {
                lane.points.reserve(points->size());
                for (const json& p : *points) {
                    if (!p.is_array() || p.size() < 2) continue;
                    AutoPoint point;
                    point.tick = int32_t(intAt(&p, 0, 0, 0, INT32_MAX));
                    const float v = floatAt(&p, 1, 0.f);
                    point.value = v == kNoLock ? kNoLock : clamp(v, 0.f, 1.f);   // a pattern step without a lock
                    lane.points.push_back(point);
                }
            }
            lane.curve = boolOr(l, "curve", false);
            lane.hold = boolOr(l, "hold", false);
            lane.module = stringOr(l, "module", "");
            c.lanes.push_back(std::move(lane));
        }
    }
    return c;
}

Region readRegion(const json& j) {
    Region r;
    r.id = uint32_t(intOr(j, "id", 0, 0, UINT32_MAX));
    r.take = TakeId(intOr(j, "take", 0, 0, UINT32_MAX));
    r.start = intOr(j, "start", 0, INT64_MIN, INT64_MAX);
    r.offset = intOr(j, "offset", 0, INT64_MIN, INT64_MAX);
    r.length = intOr(j, "length", 0, INT64_MIN, INT64_MAX);
    r.gain = floatOr(j, "gain", 1.f);
    r.reversed = boolOr(j, "reversed", false);
    return r;
}

// Ids for pieces the loader has to make up: items saved without an id, with an id used
// twice, or cut in two because they overlapped.
struct LoadIds : IdSource {
    uint32_t next = 1;
    uint32_t newId() override { return next++; }
};

// Builds the arrangement through the editing functions, so whatever the file says, the
// result obeys every rule of edit.h.
ArrangementPtr readArrangement(const json* j, LoadIds& ids) {
    ArrangementPtr arr = emptyArrangement();
    if (!j || !j->is_object()) return arr;

    arr = setTempo(*arr, numberOr(*j, "bpm", arr->bpm));
    if (const json* sig = arrayMember(*j, "sig")) {
        arr = setTimeSignature(*arr, int(intAt(sig, 0, 4, 1, 1000)), int(intAt(sig, 1, 4, 1, 1000)));
    }
    arr = setKey(*arr, int(intOr(*j, "root", 0, 0, 11)), int(intOr(*j, "scale", 0, 0, scaleCount() - 1)));
    arr = setSwing(*arr, floatOr(*j, "swing", 0.f));
    arr = setMachine(*arr, stringOr(*j, "machine", arr->machine));
    if (member(*j, "character")) arr = setMachineCharacter(*arr, floatOr(*j, "character", 1.f));

    // Read everything first: ids the loader invents must not collide with ids further on.
    std::vector<Clip> clips[kTracks];
    std::vector<Region> regions[kTracks];
    if (const json* tracks = arrayMember(*j, "tracks")) {
        for (size_t t = 0; t < tracks->size() && t < size_t(kTracks); ++t) {
            const json& track = (*tracks)[t];
            if (const json* list = arrayMember(track, "clips")) {
                for (const json& c : *list) {
                    if (!c.is_object()) continue;
                    clips[t].push_back(readClip(c));
                    readFollow(c, arr->root, arr->scale, clips[t].back());
                }
            }
            if (const json* list = arrayMember(track, "regions")) {
                for (const json& r : *list) {
                    if (r.is_object()) regions[t].push_back(readRegion(r));
                }
            }
        }
    }
    for (int t = 0; t < kTracks; ++t) {
        for (const Clip& c : clips[t]) {
            if (c.id >= ids.next && c.id != UINT32_MAX) ids.next = c.id + 1;
        }
        for (const Region& r : regions[t]) {
            if (r.id >= ids.next && r.id != UINT32_MAX) ids.next = r.id + 1;
        }
    }
    for (int t = 0; t < kTracks; ++t) {
        for (Clip& c : clips[t]) arr = insertClip(*arr, t, std::move(c), ids);
        for (const Region& r : regions[t]) arr = insertRegion(*arr, t, r, ids);
    }

    if (const json* loop = member(*j, "loop")) {
        arr = setLoop(*arr, boolOr(*loop, "on", false), intOr(*loop, "in", 0, INT64_MIN, INT64_MAX),
                      intOr(*loop, "out", 0, INT64_MIN, INT64_MAX));
    }
    if (const json* chords = arrayMember(*j, "chords")) {
        for (const json& c : *chords) {
            if (!c.is_object()) continue;
            ChordEvent e;
            e.start = intOr(c, "start", 0, INT64_MIN, INT64_MAX);
            e.length = intOr(c, "length", 0, INT64_MIN, INT64_MAX);
            e.chord = readChord(member(c, "chord"));
            arr = insertChordEvent(*arr, e);
        }
    }
    if (const json* progression = arrayMember(*j, "progression")) {
        std::vector<Chord> list;
        for (const json& c : *progression) {
            if (c.is_object()) list.push_back(readChord(&c));
        }
        arr = setProgression(*arr, std::move(list));
    }
    // Markers: optional, added in wave 4. addMarker() keeps them in order and on the tape.
    if (const json* markers = arrayMember(*j, "markers")) {
        for (const json& m : *markers) {
            int64_t tick = 0;
            if (readInt(&m, &tick)) arr = addMarker(*arr, tick);
        }
    }
    return arr;
}

bool parseProject(const std::string& text, Project* out, std::string* error) {
    json root;
    try {
        root = json::parse(text);
    } catch (const std::exception& e) {
        return fail(error, std::string("project.json is damaged: ") + e.what());
    }
    if (!root.is_object()) return fail(error, "project.json is damaged: it does not hold a project");

    const int64_t format = intOr(root, "format", kProjectFormat, INT64_MIN, INT64_MAX);
    if (format > kProjectFormat) {
        return fail(error, "this project was saved by a newer version of NamiReel (format " +
                               std::to_string(format) + "; this version reads up to " +
                               std::to_string(kProjectFormat) + ")");
    }

    Project p;
    p.name = stringOr(root, "name", p.name);
    p.focusTrack = int(intOr(root, "focusTrack", 0, 0, kTracks - 1));
    p.tapeRate = clamp(floatOr(root, "tapeRate", 1.f), kMinTapeRate, kMaxTapeRate);
    p.metronome = clamp(floatOr(root, "metronome", 0.f), 0.f, 1.f);

    LoadIds ids;
    p.arrangement = readArrangement(member(root, "arrangement"), ids);
    std::string why;
    if (!validate(*p.arrangement, &why)) return fail(error, "project.json could not be repaired: " + why);
    p.nextId = uint32_t(std::max<int64_t>(intOr(root, "nextId", 1, 1, UINT32_MAX), ids.next));

    if (const json* sounds = arrayMember(root, "sounds")) {
        for (size_t t = 0; t < sounds->size() && t < size_t(kTracks); ++t) {
            const json& s = (*sounds)[t];
            if (!s.is_object()) continue;
            Sound& sound = p.sounds[t];
            readSoundModules(s, sound);
            if (const json* quick = arrayMember(s, "quick")) {   // optional (wave 11)
                for (size_t k = 0; k < quick->size() && k < size_t(kQuickSlots); ++k) {
                    if (!(*quick)[k].is_object()) continue;
                    auto slot = std::make_shared<Sound>();
                    readSoundModules((*quick)[k], *slot);
                    if (!slot->instrument.id.empty()) p.quick[t][k] = std::move(slot);
                }
            }
            if (const json* phrases = member(s, "phrases")) readPhrases(*phrases, p.phrases[t]);   // optional (wave 12)
            sound.surface = PlaySurface(intOr(s, "surface", 0, 0, 3));
            // Optional (wave 5); absent in older tapes, which then play as they always did.
            if (const json* perf = member(s, "perform")) {
                if (perf->is_object()) {
                    PerformSettings p;
                    p.strum = StrumMode(intOr(*perf, "strum", int(p.strum), 0, kStrumModes - 1));
                    p.strumMs = uint8_t(intOr(*perf, "strumMs", p.strumMs, kMinStrumMs, kMaxStrumMs));
                    p.slop = uint8_t(intOr(*perf, "slop", p.slop, 0, kMaxSlop));
                    p.lead = boolOr(*perf, "lead", p.lead);
                    p.latch = boolOr(*perf, "latch", p.latch);
                    p.arp = ArpMode(intOr(*perf, "arp", int(p.arp), 0, kArpModes - 1));
                    p.arpLast = ArpMode(intOr(*perf, "arpLast", int(p.arpLast), 1, kArpModes - 1));
                    p.arpRate = uint8_t(intOr(*perf, "arpRate", p.arpRate, 0, kArpRates - 1));
                    p.arpOctaves = uint8_t(intOr(*perf, "arpOctaves", p.arpOctaves, 1, kMaxArpOctaves));
                    p.arpGate = uint8_t(intOr(*perf, "arpGate", p.arpGate, kMinArpGate, kMaxArpGate));
                    p.playLane = boolOr(*perf, "playLane", p.playLane);
                    p.marks = boolOr(*perf, "marks", p.marks);
                    p.phrase = boolOr(*perf, "phrase", p.phrase);
                    p.phraseFinish = boolOr(*perf, "phraseFinish", p.phraseFinish);
                    p.phraseSnap = uint8_t(intOr(*perf, "phraseSnap", p.phraseSnap, 0, kPhraseSnaps - 1));
                    p.phraseLength = uint8_t(intOr(*perf, "phraseLength", p.phraseLength, 0, kPhraseLengths - 1));
                    sound.perform = sanitized(p);
                }
            }
        }
    }
    if (const json* strips = arrayMember(root, "strips")) {
        for (size_t t = 0; t < strips->size() && t < size_t(kTracks); ++t) {
            const json& s = (*strips)[t];
            if (!s.is_object()) continue;
            Strip& strip = p.strips[t];
            strip.level = clamp(floatOr(s, "level", strip.level), 0.f, 1.f);
            strip.pan = clamp(floatOr(s, "pan", strip.pan), 0.f, 1.f);
            const json* send = arrayMember(s, "send");
            strip.send[0] = floatAt(send, 0, strip.send[0]);
            strip.send[1] = floatAt(send, 1, strip.send[1]);
            strip.mute = boolOr(s, "mute", strip.mute);
            strip.solo = boolOr(s, "solo", strip.solo);
        }
    }
    if (const json* m = member(root, "master")) {
        if (m->is_object()) {
            Master& master = p.master;
            master.fx = readModule(member(*m, "fx"));
            const json* sendFx = arrayMember(*m, "sendFx");
            for (size_t i = 0; i < 2; ++i) {
                master.sendFx[i] = readModule((sendFx && i < sendFx->size()) ? &(*sendFx)[i] : nullptr);
            }
            // Older files hold one number for "comp" and four EQ values, the fourth unused: those
            // read as a compressor that is off and a bell at its default frequency.
            const json* eq = arrayMember(*m, "eq");
            for (size_t i = 0; i < 3; ++i) master.eq[i] = clamp(floatAt(eq, i, master.eq[i]), 0.f, 1.f);
            master.eq[3] = clamp(floatOr(*m, "eqFreq", master.eq[3]), 0.f, 1.f);
            master.drive = floatOr(*m, "drive", master.drive);
            const json* comp = arrayMember(*m, "comp");
            for (size_t i = 0; i < 5; ++i) master.comp[i] = clamp(floatAt(comp, i, master.comp[i]), 0.f, 1.f);
            const json* ret = arrayMember(*m, "return");
            for (size_t i = 0; i < 2; ++i) master.sendReturn[i] = clamp(floatAt(ret, i, master.sendReturn[i]), 0.f, 1.f);
            master.level = floatOr(*m, "level", master.level);
        }
    }

    if (out) *out = std::move(p);
    return true;
}

void warn(std::string* warnings, const std::string& line) {
    if (!warnings) return;
    if (!warnings->empty()) *warnings += "\n";
    *warnings += line;
}

// Drops regions whose take is not in the store and shortens regions that reach past the end
// of their take. Regions only ever shrink here, so order and spacing stay valid.
ArrangementPtr fitRegionsToTakes(const ArrangementPtr& arr, const TakeStore& takes, std::string* warnings) {
    auto out = std::make_shared<Arrangement>(*arr);
    bool any = false;
    for (int t = 0; t < kTracks; ++t) {
        const TrackLane& lane = *arr->tracks[size_t(t)];
        TrackLane fixed;
        bool changed = false;
        for (const Region& r : lane.regions) {
            const TakePtr take = takes.get(r.take);
            const int64_t frames = take ? take->frames() : 0;
            if (frames <= 0 || r.offset >= frames) {
                warn(warnings, "track " + std::to_string(t + 1) + ": dropped a region because take " +
                                   std::to_string(r.take) + (take ? " is too short" : " is missing or unreadable"));
                changed = true;
                continue;
            }
            Region kept = r;
            const int64_t over = r.offset + r.length - frames;
            if (over > 0) {
                // Forwards, the missing audio is at the region's end; reversed, at its front.
                if (r.reversed) kept.start += over;
                kept.length -= over;
                warn(warnings, "track " + std::to_string(t + 1) + ": shortened a region that ran past the end of take " +
                                   std::to_string(r.take));
                changed = true;
            }
            fixed.regions.push_back(kept);
        }
        if (!changed) continue;
        fixed.clips = lane.clips;
        out->tracks[size_t(t)] = std::make_shared<TrackLane>(std::move(fixed));
        any = true;
    }
    return any ? ArrangementPtr(out) : arr;
}

}  // namespace

namespace {

// A move that a build from before wave 11 would play wrongly or not at all: on a modulation source
// (B's it would even read as A's), a selector's (it would slide between the choices), on a pattern
// (it would read a lock for each step), or asleep (it would play on whatever module is there).
bool needsMoves(const Clip& c, const AutoLane& l, const Sound& sound) {
    if (!l.curve || l.points.empty()) return false;
    return l.slot > kSlotFx2 || l.hold || c.steps > 0 || !curveAwake(l, slotModule(sound, l.slot));
}

}  // namespace

int projectFormatFor(const Project& project) {
    if (!project.arrangement) return 1;
    int format = 1;
    for (size_t t = 0; t < project.arrangement->tracks.size(); ++t) {
        const std::shared_ptr<const TrackLane>& lane = project.arrangement->tracks[t];
        if (!lane) continue;
        for (const std::shared_ptr<const Clip>& clip : lane->clips) {
            if (!clip) continue;
            // Wave 12, format 5: a clip's own tests go here, one line each.
            if (clip->toy) format = std::max(format, 5);   // a toy, whose notes an older build would not play
            if (followSounds(*project.arrangement, *clip)) format = std::max(format, 5);   // the lane moves its notes
            if (usesStepPlay(*clip)) format = std::max(format, 3);   // a pattern step's chance or ratchet
            if (clip->steps > 0) format = std::max(format, 2);
            for (const AutoLane& l : clip->lanes) {
                if (needsMoves(*clip, l, project.sounds[t])) format = std::max(format, 4);
                for (const AutoPoint& p : l.points)
                    if (p.value == kNoLock) format = std::max(format, 2);
            }
        }
        // Wave 12, format 5: a track's own tests (its sound, how it is performed) go here.
        if (project.sounds[t].perform.playLane) format = std::max(format, 5);   // it plays the chord lane
    }
    return format;
}

std::string projectToJson(const Project& project) {
    try {
        ojson root = ojson::object();
        root["format"] = projectFormatFor(project);
        root["app"] = "NamiReel";
        root["name"] = project.name;
        root["nextId"] = project.nextId;
        root["focusTrack"] = project.focusTrack;
        root["tapeRate"] = tidy(project.tapeRate);
        root["metronome"] = tidy(project.metronome);
        root["arrangement"] = arrangementToJson(project.arrangement ? *project.arrangement : *emptyArrangement());
        ojson sounds = ojson::array();
        for (size_t t = 0; t < project.sounds.size(); ++t) {
            ojson s = soundToJson(project.sounds[t]);
            if (anyQuickSlot(project.quick[t])) s["quick"] = quickSlotsToJson(project.quick[t]);
            if (anyPhrase(project.phrases[t])) s["phrases"] = phrasesToJson(project.phrases[t]);
            sounds.push_back(std::move(s));
        }
        root["sounds"] = std::move(sounds);
        ojson strips = ojson::array();
        for (const Strip& s : project.strips) strips.push_back(stripToJson(s));
        root["strips"] = std::move(strips);
        root["master"] = masterToJson(project.master);

        std::string text;
        emit(root, 0, text);
        text += "\n";
        return text;
    } catch (...) {
        return std::string();
    }
}

bool projectFromJson(const std::string& text, Project* out, std::string* error) {
    try {
        return parseProject(text, out, error);
    } catch (const std::exception& e) {
        return fail(error, std::string("project.json could not be read: ") + e.what());
    } catch (...) {
        return fail(error, "project.json could not be read");
    }
}

bool saveProject(const std::string& dir, Document& doc, std::string* error) {
    return saveProjectParts(dir, doc.project(), doc.takes(), doc.referencedTakes(), error);
}

bool saveProjectParts(const std::string& dir, const Project& project, TakeStore& takes,
                      const std::vector<TakeId>& referenced, std::string* error) {
    try {
        if (dir.empty()) return fail(error, "no folder given to save into");
        if (!fs::makeDirs(dir)) return fail(error, "could not create the folder " + dir);

        // 1. Write the takes that are not on disk yet. Every file already there is listed as
        //    wanted, so this pass deletes nothing.
        std::vector<TakeId> keepAll = referenced;
        std::vector<std::string> names;
        fs::listDir(takesDir(dir), &names);
        for (const std::string& name : names) {
            TakeId id = 0;
            if (parseTakeFileName(name, &id)) keepAll.push_back(id);
        }
        if (!takes.save(dir, &keepAll)) return fail(error, "could not write the takes into " + takesDir(dir));

        // 2. The project file, through a temporary file.
        const std::string text = projectToJson(project);
        if (text.empty()) return fail(error, "could not put the project into JSON");
        const std::string path = fs::join(dir, kProjectFileName);
        if (!fs::writeFile(path, text)) return fail(error, "could not write " + path);

        // 3. Now that the new project file is in place, remove take files nothing refers to.
        //    If this fails, a few unused files stay behind until the next save.
        takes.save(dir, &referenced);
        return true;
    } catch (const std::exception& e) {
        return fail(error, std::string("could not save the project: ") + e.what());
    } catch (...) {
        return fail(error, "could not save the project");
    }
}

bool loadProject(const std::string& dir, Document& doc, std::string* error, std::string* warnings) {
    if (warnings) warnings->clear();
    try {
        std::string path = fs::join(dir, kProjectFileName);
        if (!fs::isFile(path)) {
            // A save that was interrupted between removing the old file and renaming the new
            // one leaves only the finished temporary file.
            const std::string tmp = fs::tempName(path);
            if (!fs::isFile(tmp)) return fail(error, "there is no project.json in " + dir);
            path = tmp;
        }
        std::string text;
        if (!fs::readFile(path, &text)) return fail(error, "could not read " + path);

        Project project;
        if (!parseProject(text, &project, error)) return false;

        // Nothing in the document has been touched up to here.
        if (!doc.takes().load(dir)) warn(warnings, "some take files could not be read");
        project.arrangement = fitRegionsToTakes(project.arrangement, doc.takes(), warnings);
        doc.replaceProject(std::move(project));
        return true;
    } catch (const std::exception& e) {
        return fail(error, std::string("could not load the project: ") + e.what());
    } catch (...) {
        return fail(error, "could not load the project");
    }
}

}  // namespace nr
