// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/sound/patch.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "nlohmann/json.hpp"

#include "engines/inst/sample_library.h"
#include "engines/mod/tiller.h"
#include "model/document.h"
#include "model/fs.h"
#include "model/kit_json.h"
#include "model/motion_json.h"
#include "model/names.h"
#include "ui/sound/kit_ui.h"

namespace nr {

namespace {

using json = nlohmann::json;            // reading: key order does not matter
using ojson = nlohmann::ordered_json;   // writing: keys stay in the order they are added

bool fail(std::string* error, const std::string& message) {
    if (error) *error = message;
    return false;
}

std::string lower(const std::string& s) {
    std::string out = s;
    for (char& c : out)
        if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    return out;
}

std::string trim(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\n' || s[a] == '\r')) ++a;
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\n' || s[b - 1] == '\r')) --b;
    return s.substr(a, b - a);
}

bool endsWithJson(const std::string& name) {
    return name.size() > 5 && lower(name.substr(name.size() - 5)) == ".json";
}

// The file's name without its folder or ".json", for a patch that does not name itself.
std::string stem(const std::string& path) {
    size_t slash = path.find_last_of("/\\");
    std::string base = slash == std::string::npos ? path : path.substr(slash + 1);
    if (endsWithJson(base)) base.resize(base.size() - 5);
    return base;
}

// Parameters that choose a sample from the library. Their sample's name is kept beside the
// slot number, so the patch finds the same sound after the player's own samples have moved.
struct SampleParam {
    const char* module;
    const char* param;
};
constexpr SampleParam kSampleParams[] = {{"nami.drift", "sample"}, {"nami.silt", "sample"}};

bool picksSample(const std::string& module, const char* param) {
    for (const SampleParam& sp : kSampleParams)
        if (module == sp.module && std::strcmp(param, sp.param) == 0) return true;
    return false;
}

// ---- writing ----

// A float as the shortest decimal that reads back as the same float (as in the project
// files), so 0.1f is written as 0.1 and not 0.10000000149011612.
double tidy(float f) {
    if (!std::isfinite(f)) return 0.0;
    char buf[40];
    for (int digits = 1; digits <= 9; ++digits) {
        std::snprintf(buf, sizeof buf, "%.*g", digits, double(f));
        const double d = std::strtod(buf, nullptr);
        if (float(d) == f) return d;
    }
    return double(f);
}

ojson slotToJson(const PatchSlot& s) {
    ojson j = ojson::object();
    j["id"] = s.id;
    if (!s.on) j["on"] = false;
    if (s.id.empty()) return j;
    ojson params = ojson::object();
    for (const PatchValue& v : s.params) params[v.id] = tidy(v.value);
    j["params"] = std::move(params);
    if (!s.samples.empty()) {
        ojson names = ojson::object();
        for (const PatchSampleName& n : s.samples) names[n.param] = n.name;
        j["samples"] = std::move(names);
    }
    if (!s.depth.empty()) {
        ojson depth = ojson::object();
        for (const PatchValue& v : s.depth) depth[v.id] = tidy(v.value);
        j["depth"] = std::move(depth);
    }
    if (!s.depthB.empty()) {
        ojson depth = ojson::object();
        for (const PatchValue& v : s.depthB) depth[v.id] = tidy(v.value);
        j["depthB"] = std::move(depth);
    }
    if (s.kit) j["kit"] = kitToJson(*s.kit);
    if (s.motion && !s.motion->still()) j["motion"] = motionToJson(*s.motion);
    return j;
}

std::string compact(const ojson& j) {
    // "replace" keeps a name with broken UTF-8 from making the whole write fail.
    return j.dump(-1, ' ', false, ojson::error_handler_t::replace);
}

// Containers that hold other containers get one member per line; containers of plain values
// (a slot's parameters, the tags) stay on one line, so a patch reads like a short list.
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
        if (!j.is_structured() || j.empty()) {
            out += compact(j);
            return;
        }
        // One line, with a space after each comma and colon, so it reads like a list.
        out += j.is_object() ? "{" : "[";
        bool first = true;
        for (auto it = j.begin(); it != j.end(); ++it) {
            if (!first) out += ", ";
            first = false;
            if (j.is_object()) {
                out += compact(ojson(it.key()));
                out += ": ";
            }
            out += compact(*it);
        }
        out += j.is_object() ? "}" : "]";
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

// ---- reading. Every access checks the type first, so nothing relies on the library throwing ----

const json* member(const json& j, const char* key) {
    if (!j.is_object()) return nullptr;
    const auto it = j.find(key);
    return it == j.end() ? nullptr : &*it;
}

bool readNumber(const json* v, double* out) {
    if (!v || !v->is_number()) return false;
    const double d = v->get<double>();
    if (!std::isfinite(d)) return false;
    *out = d;
    return true;
}

std::string stringOr(const json& j, const char* key, const std::string& def) {
    const json* v = member(j, key);
    return (v && v->is_string()) ? v->get<std::string>() : def;
}

bool boolOr(const json& j, const char* key, bool def) {
    const json* v = member(j, key);
    if (!v) return def;
    if (v->is_boolean()) return v->get<bool>();
    double d = 0.0;
    return readNumber(v, &d) ? d != 0.0 : def;
}

PatchSlot slotFromJson(const json& j) {
    PatchSlot s;
    if (!j.is_object()) return s;
    s.id = trim(stringOr(j, "id", ""));
    s.on = boolOr(j, "on", true);
    if (const json* params = member(j, "params")) {
        if (params->is_object()) {
            for (auto it = params->begin(); it != params->end(); ++it) {
                double d = 0.0;
                if (!readNumber(&it.value(), &d)) continue;   // not a number: as if missing
                PatchValue v;
                v.id = it.key();
                v.value = float(clamp(d, 0.0, 1.0));
                s.params.push_back(v);
            }
        }
    }
    if (const json* names = member(j, "samples")) {
        if (names->is_object()) {
            for (auto it = names->begin(); it != names->end(); ++it) {
                if (!it.value().is_string()) continue;
                PatchSampleName n;
                n.param = it.key();
                n.name = it.value().get<std::string>();
                s.samples.push_back(n);
            }
        }
    }
    if (const json* depth = member(j, "depth")) {
        if (depth->is_object()) {
            for (auto it = depth->begin(); it != depth->end(); ++it) {
                double d = 0.0;
                if (!readNumber(&it.value(), &d) || d == 0.0) continue;   // not a number: as if missing
                PatchValue v;
                v.id = it.key();
                v.value = float(clamp(d, -1.0, 1.0));
                s.depth.push_back(v);
            }
        }
    }
    // The second source's depths, the same way; absent in patches made before it.
    if (const json* depth = member(j, "depthB")) {
        if (depth->is_object()) {
            for (auto it = depth->begin(); it != depth->end(); ++it) {
                double d = 0.0;
                if (!readNumber(&it.value(), &d) || d == 0.0) continue;
                PatchValue v;
                v.id = it.key();
                v.value = float(clamp(d, -1.0, 1.0));
                s.depthB.push_back(v);
            }
        }
    }
    // A sample kit's pads (wave 6).
    if (const json* kit = member(j, "kit")) {
        KitState k;
        if (kitFromJson(*kit, &k)) s.kit = std::make_shared<const KitState>(std::move(k));
    }
    if (const json* motion = member(j, "motion")) {   // a recorded gesture (wave 11)
        MotionState m;
        if (motionFromJson(*motion, &m)) s.motion = std::make_shared<const MotionState>(std::move(m));
    }
    return s;
}

// The two tags of each style group.
constexpr const char* kStyleTags[kPatchStyles][2] = {
    {"lo-fi", "ambient"}, {"synth-pop", "chiptune"}, {"house", "techno"}, {"hip-hop", "boom-bap"}};
constexpr const char* kStyleNames[kPatchStyles] = {"lo-fi", "synth-pop", "house", "hip-hop"};
constexpr const char* kStyleTitles[kPatchStyles] = {"lo-fi and ambient", "synth-pop and chiptune",
                                                    "house and techno", "hip-hop and boom-bap"};

// The folder a file is in: everything before its last separator.
std::string folderOf(const std::string& path) {
    const size_t slash = path.find_last_of("/\\");
    return slash == std::string::npos ? std::string() : path.substr(0, slash);
}

// A name must say something: a run of hyphens tidies to nothing a file could be named after.
bool hasLetterOrDigit(const std::string& s) {
    for (char c : s)
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) return true;
    return false;
}

int instrumentRank(const ModuleRegistry* registry, const std::string& id) {
    if (!registry) return 0;
    int rank = 0;
    const ModuleKind kinds[2] = {ModuleKind::Synth, ModuleKind::Drum};
    for (ModuleKind k : kinds) {
        for (int i = 0; i < registry->count(k); ++i, ++rank)
            if (id == registry->at(k, i)->id) return rank;
    }
    return 1000;
}

int styleRank(const Patch& p) {
    for (int s = 0; s < kPatchStyles; ++s)
        if (patchHasStyle(p, s)) return s;
    return kPatchStyles;
}

}  // namespace

// ---- text ----

std::string patchToJson(const Patch& patch) {
    ojson j = ojson::object();
    j["format"] = kPatchFormat;
    j["name"] = patch.name;
    ojson tags = ojson::array();
    for (const std::string& t : patch.tags) tags.push_back(t);
    j["tags"] = std::move(tags);
    j["octave"] = patch.octave;
    j["instrument"] = slotToJson(patch.instrument);
    j["fx"] = ojson::array({slotToJson(patch.fx[0]), slotToJson(patch.fx[1])});
    if (!patch.mod.id.empty()) j["mod"] = slotToJson(patch.mod);   // only when there is one, as before modulation
    if (!patch.modB.id.empty()) j["modB"] = slotToJson(patch.modB);   // and the second, as before it
    std::string out;
    emit(j, 0, out);
    out += "\n";
    return out;
}

bool patchFromJson(const std::string& text, Patch* out, std::string* error) {
    const json root = json::parse(text, nullptr, false);
    if (root.is_discarded()) return fail(error, "not a readable JSON file");
    if (!root.is_object()) return fail(error, "not a patch");
    double format = 0.0;
    if (!readNumber(member(root, "format"), &format)) return fail(error, "not a patch (no format)");
    if (format > double(kPatchFormat)) return fail(error, "made by a newer NamiReel");
    if (format < 1.0) return fail(error, "not a patch (bad format)");

    Patch p;
    p.name = trim(stringOr(root, "name", ""));
    if (const json* tags = member(root, "tags")) {
        if (tags->is_array()) {
            for (const json& t : *tags) {
                if (!t.is_string()) continue;
                const std::string tag = lower(trim(t.get<std::string>()));
                if (!tag.empty() && p.tags.size() < 16) p.tags.push_back(tag);
            }
        }
    }
    double octave = 0.0;
    if (readNumber(member(root, "octave"), &octave))
        p.octave = (int)std::lround(clamp(octave, double(kPatchMinOctave), double(kPatchMaxOctave)));
    const json* inst = member(root, "instrument");
    if (!inst || !inst->is_object()) return fail(error, "names no instrument");
    p.instrument = slotFromJson(*inst);
    if (p.instrument.id.empty()) return fail(error, "names no instrument");
    if (const json* fx = member(root, "fx")) {
        if (fx->is_array()) {
            for (size_t i = 0; i < fx->size() && i < 2; ++i) p.fx[i] = slotFromJson((*fx)[i]);
        }
    }
    if (const json* mod = member(root, "mod")) p.mod = slotFromJson(*mod);
    if (const json* modB = member(root, "modB")) p.modB = slotFromJson(*modB);
    *out = std::move(p);
    return true;
}

bool readPatchFile(const std::string& path, Patch* out, std::string* error) {
    std::string text;
    if (!fs::readFile(path, &text)) return fail(error, "cannot be read");
    // A patch is a page of text; anything far bigger is something else with a .json name.
    if (text.size() > 256 * 1024) return fail(error, "too big to be a patch");
    if (!patchFromJson(text, out, error)) return false;
    if (out->name.empty()) out->name = stem(path);
    return true;
}

bool writePatchFile(const std::string& path, const Patch& patch, std::string* error) {
    if (!fs::writeFile(path, patchToJson(patch))) return fail(error, "cannot write " + path);
    return true;
}

// ---- against the modules this build has ----

PatchSlot patchSlot(const ModuleState& state, const ModuleRegistry& registry) {
    PatchSlot s;
    s.id = state.id;
    s.on = state.on;
    const ModuleInfo* info = state.id.empty() ? nullptr : registry.find(state.id.c_str());
    if (!info) return s;   // empty, or a module this build lacks: nothing can be named
    for (int i = 0; i < kParamsPerModule; ++i) {
        const ParamInfo* p = paramAt(*info, i);
        if (!p) continue;
        PatchValue v;
        v.id = p->id;
        v.value = clamp(state.params[(size_t)i], 0.f, 1.f);
        s.params.push_back(v);
        const float d = state.depth[(size_t)i];
        if (d != 0.f && d == d && p->curve != ParamCurve::Stepped) {   // selectors have no depth
            PatchValue dv;
            dv.id = p->id;
            dv.value = clamp(d, -1.f, 1.f);
            s.depth.push_back(dv);
        }
        const float db = state.depthB[(size_t)i];
        if (db != 0.f && db == db && p->curve != ParamCurve::Stepped) {
            PatchValue dv;
            dv.id = p->id;
            dv.value = clamp(db, -1.f, 1.f);
            s.depthB.push_back(dv);
        }
        if (picksSample(state.id, p->id) && p->curve == ParamCurve::Stepped) {
            // The sample the sound names (wave 6), or failing that the one in its slot.
            const SampleLibrary& lib = sampleLibrary();
            const int smp = state.sample.empty() ? lib.looseAt(stepOf(v.value, p->steps)) : -1;
            if (lib.raw(smp) || !state.sample.empty()) {
                PatchSampleName n;
                n.param = p->id;
                n.name = lib.raw(smp) ? lib.name(smp) : state.sample;
                s.samples.push_back(n);
            }
        }
    }
    s.kit = state.kit;
    s.motion = state.motion;
    return s;
}

Patch patchFromSound(const Sound& sound, const ModuleRegistry& registry, const std::string& name) {
    Patch p;
    p.name = name;
    p.octave = clamp((int)sound.octave, kPatchMinOctave, kPatchMaxOctave);
    p.instrument = patchSlot(sound.instrument, registry);
    p.fx[0] = patchSlot(sound.fx[0], registry);
    p.fx[1] = patchSlot(sound.fx[1], registry);
    p.mod = patchSlot(sound.mod, registry);
    p.modB = patchSlot(sound.modB, registry);
    return p;
}

std::string missingModule(const Patch& patch, const ModuleRegistry& registry) {
    const PatchSlot* slots[5] = {&patch.instrument, &patch.fx[0], &patch.fx[1], &patch.mod, &patch.modB};
    for (const PatchSlot* s : slots)
        if (!s->id.empty() && !registry.find(s->id.c_str())) return s->id;
    return std::string();
}

bool slotState(const PatchSlot& slot, const ModuleRegistry& registry, ModuleState* out) {
    if (slot.id.empty()) {
        *out = ModuleState();
        return true;
    }
    const ModuleInfo* info = registry.find(slot.id.c_str());
    if (!info) return false;
    ModuleState ms;
    ms.id = info->id;
    ms.on = slot.on;
    defaultParams(*info, ms.params.data());
    for (const PatchValue& v : slot.params) {
        for (int i = 0; i < kParamsPerModule; ++i) {
            const ParamInfo* p = paramAt(*info, i);
            if (p && v.id == p->id) {
                ms.params[(size_t)i] = clamp(v.value, 0.f, 1.f);
                break;
            }
        }
    }
    for (const PatchValue& v : slot.depth) {
        for (int i = 0; i < kParamsPerModule; ++i) {
            const ParamInfo* p = paramAt(*info, i);
            if (p && v.id == p->id) {
                if (p->curve != ParamCurve::Stepped) ms.depth[(size_t)i] = clamp(v.value, -1.f, 1.f);
                break;
            }
        }
    }
    for (const PatchValue& v : slot.depthB) {
        for (int i = 0; i < kParamsPerModule; ++i) {
            const ParamInfo* p = paramAt(*info, i);
            if (p && v.id == p->id) {
                if (p->curve != ParamCurve::Stepped) ms.depthB[(size_t)i] = clamp(v.value, -1.f, 1.f);
                break;
            }
        }
    }
    // A sample named by the patch wins over the slot number when the library has it, and the
    // sound then names it too (wave 6), so it keeps it wherever the library puts it. A name the
    // library lacks leaves the slot number, as before.
    const SampleLibrary& lib = sampleLibrary();
    for (const PatchSampleName& n : slot.samples) {
        for (int i = 0; i < kParamsPerModule; ++i) {
            const ParamInfo* p = paramAt(*info, i);
            if (!p || n.param != p->id || p->curve != ParamCurve::Stepped || p->steps < 2) continue;
            const int k = lib.find(n.name);
            const int slot = lib.slotOf(k);
            if (k >= 0 && std::strcmp(p->id, "sample") == 0 && kitui::isSampler(ms)) {
                kitui::pinDrift(ms, k);
            } else if (slot >= 0 && slot < (int)p->steps) {
                ms.params[(size_t)i] = float(slot) / float(p->steps - 1);
            }
            break;
        }
    }
    if (slot.kit && kitui::isKit(ms)) kitui::putKit(ms, *slot.kit);
    if (slot.motion && ms.id == Tiller::moduleInfo().id) ms.motion = slot.motion;
    // A sample renamed since the patch was kept goes by its new name (wave 7).
    kitui::currentNames(ms);
    *out = ms;
    return true;
}

bool applyPatch(const Patch& patch, const ModuleRegistry& registry, Sound* sound) {
    ModuleState inst, fx1, fx2, mod, modB;
    if (!slotState(patch.instrument, registry, &inst) || !slotState(patch.fx[0], registry, &fx1) ||
        !slotState(patch.fx[1], registry, &fx2) || !slotState(patch.mod, registry, &mod) ||
        !slotState(patch.modB, registry, &modB))
        return false;
    sound->instrument = inst;
    sound->fx[0] = fx1;
    sound->fx[1] = fx2;
    sound->mod = mod;
    sound->modB = modB;   // a patch from before the second source empties it, as it does A
    sound->octave = (int8_t)clamp(patch.octave, kPatchMinOctave, kPatchMaxOctave);
    sound->name = patch.name;
    return true;
}

namespace {
bool sameModule(const ModuleState& a, const ModuleState& b) {
    if (a.id != b.id || a.on != b.on) return false;
    if (a.id.empty()) return true;
    if (!(a.params == b.params && a.depth == b.depth && a.depthB == b.depthB && sameKit(a.kit, b.kit))) return false;
    if (!sameMotion(a.motion, b.motion)) return false;
    // A sampler's sound that names its sample plays the same as one whose slot holds that sample.
    if (kitui::isSampler(a) && a.sample != b.sample)
        return kitui::driftSample(a) == kitui::driftSample(b) && kitui::driftMissing(a) == kitui::driftMissing(b);
    return a.sample == b.sample;
}
}  // namespace

bool sameSound(const Sound& a, const Sound& b) {
    return a.octave == b.octave && sameModule(a.instrument, b.instrument) && sameModule(a.fx[0], b.fx[0]) &&
           sameModule(a.fx[1], b.fx[1]) && sameModule(a.mod, b.mod) && sameModule(a.modB, b.modB);
}

uint32_t soundSeed(const Sound& sound) {
    // FNV-1a over the modules and their values (to 1/65536), so a different sound gives a
    // different name and the same sound the same one.
    uint32_t h = 2166136261u;
    auto mixByte = [&h](uint32_t b) {
        h ^= (b & 0xFFu);
        h *= 16777619u;
    };
    const ModuleState* slots[3] = {&sound.instrument, &sound.fx[0], &sound.fx[1]};
    for (const ModuleState* m : slots) {
        for (char c : m->id) mixByte((uint32_t)(unsigned char)c);
        for (float v : m->params) {
            const uint32_t q = (uint32_t)std::lround(clamp(v, 0.f, 1.f) * 65535.f);
            mixByte(q);
            mixByte(q >> 8);
        }
        // Depths, only where there are any, so a sound without modulation keeps its old seed.
        for (int i = 0; i < kParamsPerModule; ++i) {
            if (m->depth[(size_t)i] == 0.f) continue;
            const uint32_t q = (uint32_t)std::lround((clamp(m->depth[(size_t)i], -1.f, 1.f) + 1.f) * 32767.f);
            mixByte((uint32_t)i);
            mixByte(q);
            mixByte(q >> 8);
        }
    }
    for (char c : sound.mod.id) mixByte((uint32_t)(unsigned char)c);
    if (!sound.mod.id.empty()) {
        for (float v : sound.mod.params) {
            const uint32_t q = (uint32_t)std::lround(clamp(v, 0.f, 1.f) * 65535.f);
            mixByte(q);
            mixByte(q >> 8);
        }
    }
    // The second source and B's depths (on the instrument, the effects, and A), only where there
    // are any, so a sound with one source keeps its old seed.
    const ModuleState* moved[4] = {&sound.instrument, &sound.fx[0], &sound.fx[1], &sound.mod};
    for (const ModuleState* m : moved) {
        for (int i = 0; i < kParamsPerModule; ++i) {
            if (m->depthB[(size_t)i] == 0.f) continue;
            const uint32_t q = (uint32_t)std::lround((clamp(m->depthB[(size_t)i], -1.f, 1.f) + 1.f) * 32767.f);
            mixByte((uint32_t)(64 + i));
            mixByte(q);
            mixByte(q >> 8);
        }
    }
    for (char c : sound.modB.id) mixByte((uint32_t)(unsigned char)c);
    if (!sound.modB.id.empty()) {
        for (float v : sound.modB.params) {
            const uint32_t q = (uint32_t)std::lround(clamp(v, 0.f, 1.f) * 65535.f);
            mixByte(q);
            mixByte(q >> 8);
        }
    }
    mixByte((uint32_t)(int)sound.octave);
    // A sample kit's pads (wave 6), only when there is one, so every other sound keeps its seed.
    if (sound.instrument.kit) {
        for (const KitPad& p : sound.instrument.kit->pads) {
            for (char c : p.sample) mixByte((uint32_t)(unsigned char)c);
            for (float v : p.v) mixByte((uint32_t)std::lround(clamp(v, 0.f, 1.f) * 255.f));
        }
    }
    // Recorded gestures (wave 11), the same way.
    for (const ModuleState* m : {&sound.mod, &sound.modB}) {
        if (!m->motion) continue;
        for (size_t i = 0; i < (size_t)m->motion->points(); ++i) {
            mixByte((uint32_t)(int)m->motion->x[i]);
            mixByte((uint32_t)(int)m->motion->y[i]);
        }
    }
    // FNV's low bits are weak; fold the high ones in.
    return h ^ (h >> 16);
}

// ---- styles ----

const char* patchStyleName(int style) { return (style >= 0 && style < kPatchStyles) ? kStyleNames[style] : ""; }
const char* patchStyleTitle(int style) { return (style >= 0 && style < kPatchStyles) ? kStyleTitles[style] : ""; }

bool patchHasStyle(const Patch& patch, int style) {
    if (style < 0 || style >= kPatchStyles) return false;
    for (const std::string& t : patch.tags)
        if (t == kStyleTags[style][0] || t == kStyleTags[style][1]) return true;
    return false;
}

// ---- the folders ----

std::string patchFileName(const std::string& name) {
    std::string out;
    bool dash = false;
    for (char ch : name) {
        char c = ch;
        if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
        const bool keep = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
        if (keep) {
            if (dash && !out.empty()) out += '-';
            out += c;
            dash = false;
        } else {
            dash = true;
        }
        if (out.size() >= 48) break;   // FAT32 allows more, but nobody reads a name that long
    }
    if (out.empty()) out = "patch";
    return out + ".json";
}

void PatchLibrary::scan(const std::string& shippedDir, const std::string& mineDir, const ModuleRegistry* registry) {
    entries_.clear();
    skipped_ = 0;
    registry_ = registry;
    const std::string dirs[2] = {shippedDir, mineDir};
    for (int d = 0; d < 2; ++d) {
        if (dirs[d].empty()) continue;
        std::vector<std::string> names;
        if (!fs::listDir(dirs[d], &names)) continue;
        for (const std::string& n : names) {
            if (!endsWithJson(n)) continue;
            const std::string path = fs::join(dirs[d], n);
            if (!fs::isFile(path)) continue;
            PatchEntry e;
            if (!readPatchFile(path, &e.patch, nullptr)) {
                ++skipped_;
                continue;
            }
            e.path = path;
            e.mine = d == 1;
            entries_.push_back(std::move(e));
        }
    }
    sort();
}

void PatchLibrary::sort() {
    const ModuleRegistry* reg = registry_;
    std::stable_sort(entries_.begin(), entries_.end(), [reg](const PatchEntry& a, const PatchEntry& b) {
        if (a.mine != b.mine) return !a.mine;
        if (!a.mine) {
            const int ia = instrumentRank(reg, a.patch.instrument.id), ib = instrumentRank(reg, b.patch.instrument.id);
            if (ia != ib) return ia < ib;
            const int sa = styleRank(a.patch), sb = styleRank(b.patch);
            if (sa != sb) return sa < sb;
        }
        const std::string na = lower(a.patch.name), nb = lower(b.patch.name);
        if (na != nb) return na < nb;
        return a.path < b.path;
    });
}

int PatchLibrary::find(const std::string& path) const {
    for (size_t i = 0; i < entries_.size(); ++i)
        if (entries_[i].path == path) return (int)i;
    return -1;
}

bool PatchLibrary::nameTaken(const std::string& name, int except) const {
    const std::string n = lower(trim(name));
    for (size_t i = 0; i < entries_.size(); ++i)
        if ((int)i != except && lower(entries_[i].patch.name) == n) return true;
    return false;
}

std::string PatchLibrary::freeName(uint32_t seed) const {
    // The same words as new tapes, none of them a module's name, so a patch never reads as
    // the instrument it uses.
    const std::string base = twoWordName(seed);
    if (!nameTaken(base)) return base;
    for (int n = 2; n < 10000; ++n) {
        const std::string name = base + " " + std::to_string(n);
        if (!nameTaken(name)) return name;
    }
    return base + " " + std::to_string(seed);
}

int PatchLibrary::add(const std::string& mineDir, const Patch& patch, std::string* error) {
    if (mineDir.empty()) {
        fail(error, "no folder for patches");
        return -1;
    }
    if (!fs::makeDirs(mineDir)) {
        fail(error, "cannot make " + mineDir);
        return -1;
    }
    // Never write over a file that is already there, even one whose patch has another name.
    const std::string path = freePath(mineDir, patch.name, std::string());
    if (path.empty()) {
        fail(error, "no free file name");
        return -1;
    }
    if (!writePatchFile(path, patch, error)) return -1;
    PatchEntry e;
    e.patch = patch;
    e.path = path;
    e.mine = true;
    entries_.push_back(std::move(e));
    sort();
    return find(path);
}

bool PatchLibrary::remove(int index, std::string* error) {
    if (index < 0 || index >= count()) return fail(error, "no such patch");
    if (!entries_[(size_t)index].mine) return fail(error, "shipped patches stay");
    if (!fs::removeFile(entries_[(size_t)index].path)) return fail(error, "cannot delete the file");
    entries_.erase(entries_.begin() + index);
    return true;
}

std::string PatchLibrary::freePath(const std::string& dir, const std::string& name, const std::string& own) {
    const std::string file = patchFileName(name);
    std::string path = fs::join(dir, file);
    for (int n = 2; path != own && fs::exists(path) && n < 10000; ++n)
        path = fs::join(dir, file.substr(0, file.size() - 5) + "-" + std::to_string(n) + ".json");
    return path == own || !fs::exists(path) ? path : std::string();
}

int PatchLibrary::rename(int index, const std::string& name, std::string* error) {
    if (index < 0 || index >= count()) {
        fail(error, "no such patch");
        return -1;
    }
    if (!entries_[(size_t)index].mine) {
        fail(error, "shipped patches keep their names");
        return -1;
    }
    const std::string tidy = tidyName(name);
    if (!hasLetterOrDigit(tidy)) {
        fail(error, "a name needs a letter or a number");
        return -1;
    }
    if (tidy == entries_[(size_t)index].patch.name) return index;   // nothing to do, and nothing wrong
    if (nameTaken(tidy, index)) {
        fail(error, "there is a patch called " + tidy);
        return -1;
    }
    const std::string old = entries_[(size_t)index].path;
    // The file follows the name. The patch's own file counts as free, so a name that keeps
    // the file name (only the case changed, say) is written where it is.
    const std::string path = freePath(folderOf(old), tidy, old);
    if (path.empty()) {
        fail(error, "no free file name");
        return -1;
    }
    Patch p = entries_[(size_t)index].patch;
    p.name = tidy;
    if (!writePatchFile(path, p, nullptr)) {
        fail(error, "could not write the patch");
        return -1;
    }
    if (path != old && !fs::removeFile(old)) {
        // Two files of one patch would come back as two patches: keep the old one alone.
        fs::removeFile(path);
        fail(error, "could not rename the file");
        return -1;
    }
    entries_[(size_t)index].patch.name = tidy;
    entries_[(size_t)index].path = path;
    sort();
    return find(path);
}

// ---- browsing ----

const char* patchFilterName(int filter) {
    switch (filter) {
    case kFilterAll: return "all";
    case kFilterInstrument: return "this instrument";
    case kFilterMine: return "mine";
    default: return patchStyleName(filter - kFilterStyle);
    }
}

void filterPatches(const PatchLibrary& library, int filter, const std::string& instrumentId, std::vector<int>* out) {
    out->clear();
    for (int i = 0; i < library.count(); ++i) {
        const PatchEntry& e = library.at(i);
        bool show = false;
        switch (filter) {
        case kFilterAll: show = true; break;
        case kFilterInstrument: show = e.patch.instrument.id == instrumentId; break;
        case kFilterMine: show = e.mine; break;
        default: show = patchHasStyle(e.patch, filter - kFilterStyle); break;
        }
        if (show) out->push_back(i);
    }
}

}  // namespace nr
