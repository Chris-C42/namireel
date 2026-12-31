// SPDX-License-Identifier: GPL-3.0-or-later
#include "app/storage.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>

#include "audio/master_chain.h"
#include "model/fs.h"
#include "model/names.h"
#include "model/project_io.h"
#include "model/take_files.h"

namespace nr {

namespace {

const char* const kLastTapeKey = "\"lastTape\"";
const char* const kLayoutKey = "\"noteLayout\"";
const char* const kCountInKey = "\"countIn\"";
const char* const kQuantizeKey = "\"recordQuantize\"";
const char* const kClickKey = "\"recordClick\"";
const char* const kZoomKey = "\"tapeZoom\"";
const char* const kCountStyleKey = "\"countStyle\"";
const char* const kSwingKey = "\"recordSwing\"";
const char* const kStrengthKey = "\"recordStrength\"";
const char* const kRollGridKey = "\"rollGrid\"";
const char* const kRollBarsKey = "\"rollBars\"";
const char* const kRollRowsKey = "\"rollRows\"";
const char* const kTapeSnapKey = "\"tapeSnap\"";
const char* const kRecordModeKey = "\"recordMode\"";
const char* const kRecordAsKey = "\"recordAs\"";
const char* const kMicGainKey = "\"micGain\"";
const char* const kMicThresholdKey = "\"micThreshold\"";
const char* const kMicStartKey = "\"micStart\"";
const char* const kMicNormaliseKey = "\"micNormalise\"";
const char* const kTipsKey = "\"tipsMode\"";
const char* const kSessionsKey = "\"sessionCount\"";
const char* const kTipsSeenKey = "\"tipsSeen\"";
const char* const kWelcomeKey = "\"welcomeCard\"";

// A grid is written as the number of its steps in a 4/4 bar (16 for sixteenths), which is what
// the first files wrote for the two grids they knew.
int gridCode(int ticks) {
    const int i = gridChoice(ticks);
    return i >= 0 ? kGrids[i].perBar : 0;
}

// The grid for a code, or `fallback` when no grid has it.
int gridFromCode(int code, int fallback) {
    for (int i = 0; i < kGridChoices; ++i)
        if (kGrids[i].perBar == code) return kGrids[i].ticks;
    return fallback;
}

int percent(float share) { return (int)(share * 100.f + 0.5f); }

std::string jsonEscape(const std::string& s) {
    std::string out;
    for (char ch : s) {
        if (ch == '"' || ch == '\\') {
            out += '\\';
            out += ch;
        } else if ((unsigned char)ch < 0x20) {
            char buf[8];
            std::snprintf(buf, sizeof buf, "\\u%04x", (unsigned)(unsigned char)ch);
            out += buf;
        } else {
            out += ch;
        }
    }
    return out;
}

// Reads the string value after `key` in a small flat JSON object.
bool jsonString(const std::string& text, const char* key, std::string* out) {
    const size_t k = text.find(key);
    if (k == std::string::npos) return false;
    size_t i = text.find(':', k);
    if (i == std::string::npos) return false;
    i = text.find('"', i);
    if (i == std::string::npos) return false;
    std::string v;
    for (++i; i < text.size() && text[i] != '"'; ++i) {
        if (text[i] == '\\' && i + 1 < text.size()) {
            ++i;
            if (text[i] == 'u' && i + 4 < text.size()) {
                v += (char)std::strtol(text.substr(i + 1, 4).c_str(), nullptr, 16);
                i += 4;
                continue;
            }
        }
        v += text[i];
    }
    if (i >= text.size()) return false;
    *out = v;
    return true;
}

// Reads the bare word after `key` (a number, true, or false).
bool jsonWord(const std::string& text, const char* key, std::string* out) {
    const size_t k = text.find(key);
    if (k == std::string::npos) return false;
    size_t i = text.find(':', k);
    if (i == std::string::npos) return false;
    ++i;
    while (i < text.size() && (text[i] == ' ' || text[i] == '\t')) ++i;
    std::string v;
    while (i < text.size() && text[i] != ',' && text[i] != '}' && text[i] != '\n' && text[i] != '\r' && text[i] != ' ')
        v += text[i++];
    if (v.empty()) return false;
    *out = v;
    return true;
}

bool jsonBool(const std::string& text, const char* key, bool fallback) {
    std::string v;
    if (!jsonWord(text, key, &v)) return fallback;
    if (v == "true" || v == "1") return true;
    if (v == "false" || v == "0") return false;
    return fallback;
}

int jsonInt(const std::string& text, const char* key, int fallback) {
    std::string v;
    if (!jsonWord(text, key, &v)) return fallback;
    char* end = nullptr;
    const long n = std::strtol(v.c_str(), &end, 10);
    if (!end || *end != '\0' || n < -1000000 || n > 1000000) return fallback;
    return (int)n;
}

}  // namespace

std::string stateToJson(const PlayerState& state) {
    const Prefs& p = state.prefs;
    const std::string in = "  ";
    std::string out = "{\n";
    out += in + kLastTapeKey + ": \"" + jsonEscape(state.lastTape) + "\",\n";
    out += in + kLayoutKey + ": \"" + noteLayoutName(p.noteLayout) + "\",\n";
    out += in + kCountInKey + ": " + std::to_string(clamp(p.countIn, 0, 2)) + ",\n";
    out += in + kCountStyleKey + ": \"" + (p.countStyle == CountStyle::PreRoll ? "pre-roll" : "click") + "\",\n";
    out += in + kQuantizeKey + ": " + std::to_string(gridCode(p.recordQuantize)) + ",\n";
    out += in + kSwingKey + ": " + std::to_string(percent(p.recordSwing)) + ",\n";
    out += in + kStrengthKey + ": " + std::to_string(percent(p.recordStrength)) + ",\n";
    out += in + kClickKey + ": " + (p.recordClick ? "true" : "false") + ",\n";
    out += in + kRecordModeKey + ": \"" + (p.recordMode == RecordMode::Overdub ? "overdub" : "replace") + "\",\n";
    out += in + kRecordAsKey + ": \"" + (p.recordAs == RecordAs::Sound    ? "sound"
                                            : p.recordAs == RecordAs::Mic    ? "mic"
                                            : p.recordAs == RecordAs::Chords ? "chords"
                                                                             : "notes") +
           "\",\n";
    out += in + kZoomKey + ": " + std::to_string(state.zoomBars) + ",\n";
    out += in + kRollGridKey + ": " + std::to_string(gridCode(p.rollGrid)) + ",\n";
    out += in + kRollBarsKey + ": " + std::to_string(p.rollBars) + ",\n";
    out += in + kRollRowsKey + ": \"" + (p.rollAllTwelve ? "all" : "scale") + "\",\n";
    out += in + kTapeSnapKey + ": \"" + (p.tapeSnapFree ? "free" : "grid") + "\",\n";
    // The microphone (wave 7): whole decibels.
    out += in + kMicGainKey + ": " + std::to_string((int)std::lround(p.micGainDb)) + ",\n";
    out += in + kMicThresholdKey + ": " + std::to_string((int)std::lround(p.micThresholdDb)) + ",\n";
    out += in + kMicStartKey + ": \"" + (p.micOnSound ? "sound" : "a") + "\",\n";
    out += in + kMicNormaliseKey + ": " + (p.micNormalise ? "true" : "false") + ",\n";
    // Help for a newcomer (wave 9).
    out += in + kTipsKey + ": \"" + (p.tips == TipsMode::On ? "on" : (p.tips == TipsMode::Off ? "off" : "auto")) + "\",\n";
    out += in + kSessionsKey + ": " + std::to_string(state.sessions < 0 ? 0 : state.sessions) + ",\n";
    out += in + kTipsSeenKey + ": \"" + jsonEscape(state.tipsSeen) + "\",\n";
    out += in + kWelcomeKey + ": \"" + (state.welcomePending ? "pending" : "done") + "\"\n";
    out += "}\n";
    return out;
}

PlayerState stateFromJson(const std::string& text) {
    PlayerState state;
    std::string v;
    if (jsonString(text, kLastTapeKey, &v)) state.lastTape = v;
    if (jsonString(text, kLayoutKey, &v)) {
        for (int i = 0; i < kNoteLayouts; ++i)
            if (v == noteLayoutName(NoteLayout(i))) state.prefs.noteLayout = NoteLayout(i);
    }
    Prefs& p = state.prefs;
    // Bars now; the first files wrote true for the one bar there was.
    const int bars = jsonInt(text, kCountInKey, -1);
    if (bars >= 0 && bars <= 2) p.countIn = bars;
    else if (jsonBool(text, kCountInKey, false)) p.countIn = 1;
    if (jsonString(text, kCountStyleKey, &v)) p.countStyle = v == "pre-roll" ? CountStyle::PreRoll : CountStyle::Click;
    // Quarter notes (4) are a grid for the piano roll only.
    const int quantize = gridFromCode(jsonInt(text, kQuantizeKey, 0), 0);
    p.recordQuantize = quantize == kPPQ ? 0 : quantize;
    const int swing = jsonInt(text, kSwingKey, -1);
    if (swing >= 0 && swing <= 75) p.recordSwing = (float)swing / 100.f;
    const int strength = jsonInt(text, kStrengthKey, -1);
    if (strength >= 0 && strength <= 100) p.recordStrength = (float)strength / 100.f;
    p.recordClick = jsonBool(text, kClickKey, p.recordClick);
    if (jsonString(text, kRecordModeKey, &v)) p.recordMode = v == "overdub" ? RecordMode::Overdub : RecordMode::Replace;
    if (jsonString(text, kRecordAsKey, &v)) {
        p.recordAs = v == "sound" ? RecordAs::Sound : (v == "mic" ? RecordAs::Mic : RecordAs::Notes);
        if (v == "chords") p.recordAs = RecordAs::Chords;   // wave 12; an older build reads it as notes
    }
    const int zoom = jsonInt(text, kZoomKey, state.zoomBars);
    for (int i = 0; i < kZoomChoices; ++i)
        if (kZoomBars[i] == zoom) state.zoomBars = zoom;
    p.rollGrid = gridFromCode(jsonInt(text, kRollGridKey, 0), p.rollGrid);
    const int rollBars = jsonInt(text, kRollBarsKey, p.rollBars);
    for (int i = 0; i < kRollBarChoices; ++i)
        if (kRollBars[i] == rollBars) p.rollBars = rollBars;
    if (jsonString(text, kRollRowsKey, &v)) p.rollAllTwelve = v == "all";
    if (jsonString(text, kTapeSnapKey, &v)) p.tapeSnapFree = v == "free";
    const int gain = jsonInt(text, kMicGainKey, 1000);
    if (gain >= (int)kMinMicGainDb && gain <= (int)kMaxMicGainDb) p.micGainDb = (float)gain;
    const int threshold = jsonInt(text, kMicThresholdKey, 1000);
    if (threshold >= (int)kMinMicThresholdDb && threshold <= (int)kMaxMicThresholdDb) p.micThresholdDb = (float)threshold;
    if (jsonString(text, kMicStartKey, &v)) p.micOnSound = v == "sound";
    p.micNormalise = jsonBool(text, kMicNormaliseKey, p.micNormalise);
    if (jsonString(text, kTipsKey, &v)) p.tips = v == "on" ? TipsMode::On : (v == "off" ? TipsMode::Off : TipsMode::Auto);
    const int sessions = jsonInt(text, kSessionsKey, 0);
    state.sessions = sessions > 0 ? sessions : 0;
    if (jsonString(text, kTipsSeenKey, &v)) state.tipsSeen = v;
    // An older file has no welcome: it was written before there was one, by a player who has
    // been here before.
    if (jsonString(text, kWelcomeKey, &v)) state.welcomePending = v == "pending";
    return state;
}

std::string baseName(const std::string& path) {
    size_t end = path.size();
    while (end > 0 && (path[end - 1] == '/' || path[end - 1] == '\\')) --end;
    size_t start = end;
    while (start > 0 && path[start - 1] != '/' && path[start - 1] != '\\') --start;
    return path.substr(start, end - start);
}

std::string TapeShelf::tapesDir() const { return fs::join(dataDir_, "tapes"); }
std::string TapeShelf::tapeDir(const std::string& name) const { return fs::join(tapesDir(), name); }
std::string TapeShelf::statePath() const { return fs::join(dataDir_, "state.json"); }

std::vector<std::string> TapeShelf::list() const {
    std::vector<std::string> names, out;
    if (!fs::listDir(tapesDir(), &names)) return out;
    for (const std::string& n : names)
        if (fs::isFile(fs::join(tapeDir(n), kProjectFileName))) out.push_back(n);
    return out;
}

std::string TapeShelf::trashDir() const { return fs::join(dataDir_, "trash"); }
std::string TapeShelf::exportsDir() const { return fs::join(dataDir_, "exports"); }

bool TapeShelf::taken(const std::string& name) const { return fs::exists(tapeDir(name)); }

std::string TapeShelf::freeName() const {
    // Seeded by everything in the folder, so the name changes as the shelf fills.
    std::vector<std::string> names;
    fs::listDir(tapesDir(), &names);
    const uint32_t seed = nameSeed(names);
    for (uint32_t i = 0; i < 256; ++i) {
        // Odd steps through the 256 pairs reach every one of them.
        const std::string name = twoWordName(seed + i * 37u);
        if (!taken(name)) return name;
    }
    return copyName(twoWordName(seed));
}

std::string TapeShelf::copyName(const std::string& name) const {
    // "reef wave 2" is a copy already: count on from its number.
    std::string base = name;
    int from = 2;
    const size_t space = name.rfind(' ');
    if (space != std::string::npos && space + 1 < name.size()) {
        bool digits = true;
        for (size_t i = space + 1; i < name.size(); ++i) digits = digits && name[i] >= '0' && name[i] <= '9';
        if (digits && name.size() - space - 1 <= 4) {
            base = name.substr(0, space);
            from = std::atoi(name.c_str() + space + 1) + 1;
        }
    }
    for (int n = from; n < from + 10000; ++n) {
        const std::string candidate = base + " " + std::to_string(n);
        if (!taken(candidate)) return candidate;
    }
    return base + " copy";
}

bool TapeShelf::moveToTrash(const std::string& name) const {
    const std::string from = tapeDir(name);
    if (name.empty() || !fs::isDir(from) || !fs::makeDirs(trashDir())) return false;
    // Never over something already there: an earlier tape of the same name keeps its place.
    std::string to = fs::join(trashDir(), name);
    for (int n = 2; fs::exists(to) && n < 10000; ++n) to = fs::join(trashDir(), name + " " + std::to_string(n));
    return fs::renameDir(from, to);
}

bool TapeShelf::copyTape(const std::string& from, const std::string& to) const {
    const std::string src = tapeDir(from), dst = tapeDir(to);
    if (!fs::isFile(fs::join(src, kProjectFileName)) || fs::exists(dst)) return false;
    if (!fs::makeDirs(takesDir(dst))) return false;
    bool ok = true;
    std::vector<std::string> names;
    fs::listDir(takesDir(src), &names);
    for (const std::string& n : names) {
        TakeId id = 0;
        if (!parseTakeFileName(n, &id)) continue;   // only takes: nothing half-written comes along
        ok = ok && fs::copyFile(fs::join(takesDir(src), n), fs::join(takesDir(dst), n));
    }
    // The project file last: a folder without one is not a tape, so a copy that stopped
    // half-way never shows up as one.
    ok = ok && fs::copyFile(fs::join(src, kProjectFileName), fs::join(dst, kProjectFileName));
    return ok;
}

bool TapeShelf::readState(PlayerState* out) const {
    std::string text;
    if (!fs::readFile(statePath(), &text)) return false;
    if (out) *out = stateFromJson(text);
    return true;
}

bool TapeShelf::writeState(const PlayerState& state) const {
    if (!fs::makeDirs(dataDir_)) return false;
    return fs::writeFile(statePath(), stateToJson(state));
}

void makeNewTape(Document& doc, const ModuleRegistry& registry, const std::string& name) {
    Project p;
    p.name = name;
    ArrangementPtr a = emptyArrangement();
    a = setTempo(*a, 100.0);
    a = setTimeSignature(*a, 4, 4);
    a = setKey(*a, 0, 0);
    a = setMachine(*a, "nami.pocket");
    p.arrangement = a;

    ModuleState synth, echo;
    synth.id = "nami.tide";
    if (const ModuleInfo* info = registry.find(synth.id.c_str())) defaultParams(*info, synth.params.data());
    echo.id = "nami.cove";
    if (const ModuleInfo* info = registry.find(echo.id.c_str())) defaultParams(*info, echo.params.data());
    for (int t = 0; t < kTracks; ++t) {
        Sound& s = p.sounds[(size_t)t];
        s.instrument = synth;
        s.fx[0] = ModuleState();
        s.fx[1] = ModuleState();
        s.mod = ModuleState();
        if (t == 0) s.fx[0] = echo;
    }
    setNewTapeSends(p.master, registry);   // a reverb and an echo on the sends, every send at zero
    p.focusTrack = 0;

    doc.newProject();
    doc.replaceProject(p);
}

}  // namespace nr
