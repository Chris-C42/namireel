// SPDX-License-Identifier: GPL-3.0-or-later
// AppCore's samples: sampling a stretch of the tape and recording the microphone (wave 6);
// trimming a take, renaming, deleting, the samples folder looked at again, and hearing a sample
// (wave 7).
//
// A new sample has two halves that may arrive in either order: its audio, and its name. Tape
// audio is rendered on the worker from a copy of the project (nothing on the tape changes, so
// nothing is locked); a recording's audio is the take, trimmed in the record panel. The name
// comes from the keyboard the room puts up with a made-up name in it. When both are in, the
// worker makes the 16-bit audio (a take: trimmed, normalised or not, faded where cut), writes
// <data>/samples/<name>.wav, and makes the library's copy of it; back on the UI thread the
// sample is only appended (SampleLibrary::addPrepared), so keeping one costs a frame nothing.
// A recording also goes straight onto the sampler it was made for: the focused track's Drift,
// or the pad its kit's pages show.
//
// The microphone (core/capture.h) is opened when the record panel comes up and closed when it
// goes. Each frame the UI thread hands what it has heard to MicInput (app/mic_input.h): the DC
// off, the player's gain, the meters, waiting for sound with a pre-roll, the take. The mixer is
// never touched.
//
// Renaming, deleting, and looking at the samples folder again move files, so they run on the
// worker, one at a time (samplesBusy()); the library changes when the work lands. A rename
// moves the file, writes the rename records (<data>/samples/renamed.json), and then gives the
// sample its name and carries it through the open tape and its history. A delete moves the file
// to <data>/trash/samples; the library marks the sample gone and keeps its audio
// (engines/inst/sample_library.h), so nothing that is playing it reads freed memory.
//
// Hearing a sample goes through the engine like any sound: the engine is sent the tape's own
// snapshot with the focused track's instrument (and its data) replaced, and a note. Two ways:
//   - As the sound (the SOUND room's sample lists): the track's own sampler with the sample
//     being chosen in it. The tape's own snapshot follows at once, in the same frame: a voice
//     keeps the sample it started with, so the note plays out while the track is itself again.
//   - Plain (the sample browser, the take): a player of its own (Drift, or Flotsam on a Drift
//     track) plays the sample whole, dry, at unity, for as long as it lasts; then the note is
//     let go and the tape's own snapshot comes back. The player is never the track's own
//     module, so that snapshot always swaps the instance out, and the player's voices go with
//     it: a take's audio, which the library does not hold, is freed only after that.
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "nlohmann/json.hpp"

#include "app/app_core.h"
#include "audio/module_data.h"
#include "audio/snapshot.h"
#include "audio/tape_sample.h"
#include "core/capture.h"
#include "engines/inst/drift.h"
#include "engines/inst/flotsam.h"
#include "engines/inst/sample_library.h"
#include "engines/poly_synth.h"
#include "model/fs.h"
#include "model/kit.h"
#include "model/names.h"
#include "ui/sound/kit_ui.h"

namespace nr {

namespace {

constexpr float kNormalPeak = 0.891f;            // -1 dBFS
constexpr double kAsSoundSeconds = 2.5;          // the longest a sampler's audition holds its note
constexpr double kAuditionTail = 0.06;           // after the note is let go, before the track is itself again
constexpr float kAsSoundVelocity = 0.8f;
constexpr int64_t kMinTrimFrames = kSampleRate / 100;   // 10 ms

std::string lower(const std::string& s) {
    std::string out = s;
    for (char& c : out) c = (char)std::tolower((unsigned char)c);
    return out;
}

std::string folderOf(const std::string& path) {
    const size_t slash = path.find_last_of("/\\");
    return slash == std::string::npos ? std::string() : path.substr(0, slash);
}

std::string fileOf(const std::string& path) {
    const size_t slash = path.find_last_of("/\\");
    return slash == std::string::npos ? path : path.substr(slash + 1);
}

std::string withoutExtension(const std::string& file) {
    const size_t dot = file.find_last_of('.');
    return dot == std::string::npos || dot == 0 ? file : file.substr(0, dot);
}

bool samePath(const std::string& a, const std::string& b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        const char x = a[i] == '\\' ? '/' : a[i], y = b[i] == '\\' ? '/' : b[i];
        if (x != y) return false;
    }
    return true;
}

bool hasLetterOrDigit(const std::string& s) {
    for (char c : s)
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) return true;
    return false;
}

// Is a sample (not gone) called `name` now, capitals aside, other than `except`?
bool liveName(const SampleLibrary& lib, const std::string& name, int except) {
    const std::string want = lower(name);
    for (int i = 0; i < lib.count(); ++i)
        if (i != except && !lib.gone(i) && lower(lib.name(i)) == want) return true;
    return false;
}

// "t2 t5": the tracks in a mask, for the status strip.
std::string trackList(uint32_t tracks) {
    std::string out;
    for (int t = 0; t < kTracks; ++t) {
        if (!(tracks & (1u << t))) continue;
        if (!out.empty()) out += ' ';
        out += 't';
        out += char('1' + t);
    }
    return out;
}

// A sample made from 16-bit values, as the library would read it back from the file.
std::shared_ptr<const SampleData> sampleFromPcm(const std::vector<int16_t>& pcm, int channels, const std::string& name) {
    SampleData d;
    d.name = name;
    d.sampleRate = kSampleRate;
    d.channels = channels;
    d.frames.resize(pcm.size());
    for (size_t i = 0; i < pcm.size(); ++i) d.frames[i] = float(pcm[i]) * (1.f / 32768.f);
    if (!prepareSample(d)) return nullptr;
    return std::make_shared<const SampleData>(std::move(d));
}

// The largest outline point over a stretch of a take.
float peakOver(const std::vector<float>& peaks, int64_t from, int64_t to) {
    const int64_t a = from / MicInput::kPeakFrames, b = (to + MicInput::kPeakFrames - 1) / MicInput::kPeakFrames;
    float p = 0.f;
    for (int64_t i = std::max<int64_t>(a, 0); i < b && i < (int64_t)peaks.size(); ++i) p = std::max(p, peaks[(size_t)i]);
    return p;
}

}  // namespace

// ---- the rename records' file ----

std::vector<SampleRename> readSampleRenames(const std::string& path) {
    std::vector<SampleRename> out;
    std::string text;
    if (path.empty() || !fs::readFile(path, &text)) return out;
    const nlohmann::json j = nlohmann::json::parse(text, nullptr, false);
    if (!j.is_object() || !j.contains("renamed") || !j["renamed"].is_array()) return out;
    for (const nlohmann::json& r : j["renamed"]) {
        if (!r.is_object() || !r.contains("from") || !r.contains("to") || !r["from"].is_string() || !r["to"].is_string())
            continue;
        SampleRename rec;
        rec.from = r["from"].get<std::string>();
        rec.to = r["to"].get<std::string>();
        if (!rec.from.empty() && !rec.to.empty() && rec.from != rec.to) out.push_back(rec);
    }
    return out;
}

bool writeSampleRenames(const std::string& path, const std::vector<SampleRename>& renames) {
    if (path.empty()) return false;
    nlohmann::ordered_json j;
    j["format"] = 1;
    nlohmann::ordered_json list = nlohmann::ordered_json::array();
    for (const SampleRename& r : renames) {
        nlohmann::ordered_json e;
        e["from"] = r.from;
        e["to"] = r.to;
        list.push_back(e);
    }
    j["renamed"] = list;
    fs::makeDirs(folderOf(path));
    return fs::writeFile(path, j.dump(1) + "\n");
}

// ---- new samples ----

struct AppCore::NewSample {
    bool rendered = false;           // the audio is in (or it turned out silent)
    bool silent = false;
    std::vector<int16_t> pcm;        // interleaved (the tape's, rendered)
    int channels = 2;
    // A recording: the take, the stretch of it to keep, and whether to normalise it. The worker
    // makes it into `pcm`.
    std::shared_ptr<const std::vector<float>> take;
    int64_t from = 0, to = 0;
    bool normalise = true;
    std::string generated;           // the name it was offered with
    std::string name;                // the name it keeps
    bool named = false;
    bool writing = false;            // its file is being written
    int assignTrack = -1;            // a recording: the track whose sampler gets it
    bool trimmed = false;            // longer than a sample may be: the start was kept
};

std::string AppCore::offeredSampleName() const { return newSample_ ? newSample_->generated : std::string(); }

std::string AppCore::samplesDir() const {
    return config_.dataDir.empty() ? std::string() : fs::join(config_.dataDir, "samples");
}

std::string AppCore::renamesFile() const {
    const std::string dir = samplesDir();
    return dir.empty() ? std::string() : fs::join(dir, "renamed.json");
}

std::string AppCore::sampleTrashDir() const {
    return config_.dataDir.empty() ? std::string() : fs::join(fs::join(config_.dataDir, "trash"), "samples");
}

int64_t AppCore::maxSampleFrames() { return int64_t(kMaxSampleSeconds * float(kSampleRate)); }

std::string AppCore::freeSampleName() const {
    const SampleLibrary& lib = sampleLibrary();
    std::vector<std::string> taken;
    for (int i = 0; i < lib.count(); ++i)
        if (!lib.gone(i)) taken.push_back(lib.name(i));
    const std::string base = twoWordName(nameSeed(taken));
    const std::string dir = samplesDir();
    auto free = [&](const std::string& n) {
        return lib.nameFree(n) && (dir.empty() || !fs::exists(fs::join(dir, n + ".wav")));
    };
    if (free(base)) return base;
    for (int n = 2; n < 10000; ++n) {
        const std::string name = base + " " + std::to_string(n);
        if (free(name)) return name;
    }
    return base;
}

bool AppCore::sampleRendering() const { return newSample_ && !newSample_->rendered; }

std::string AppCore::sampleTape(int trackFrom, int trackTo, int64_t frameFrom, int64_t frameTo) {
    Studio& s = *studio_;
    if (newSample_) {
        s.say(newSample_->named ? "still making the last sample" : "name the last sample first");
        return "";
    }
    if (samplesDir().empty()) {
        s.say("no folder for samples");
        return "";
    }
    trackFrom = clamp(trackFrom, 0, kTracks - 1);
    trackTo = clamp(trackTo, trackFrom, kTracks - 1);
    frameFrom = clamp<int64_t>(frameFrom, 0, kTapeFrames);
    frameTo = clamp<int64_t>(frameTo, 0, kTapeFrames);
    if (frameTo <= frameFrom) {
        s.say("nothing to sample");
        return "";
    }
    const bool trimmed = frameTo - frameFrom > maxSampleFrames();
    if (trimmed) frameTo = frameFrom + maxSampleFrames();
    if (!sampleLibrary().roomFor(frameTo - frameFrom, 2)) {
        s.say("no room for more samples");
        return "";
    }
    uint32_t tracks = 0;
    for (int t = trackFrom; t <= trackTo; ++t) tracks |= 1u << t;

    std::shared_ptr<NewSample> job = std::make_shared<NewSample>();
    job->generated = freeSampleName();
    job->trimmed = trimmed;
    newSample_ = job;
    const Project project = doc_.project();   // the tape as it is now; editing goes on meanwhile
    std::shared_ptr<std::vector<int16_t>> pcm = std::make_shared<std::vector<int16_t>>();
    std::shared_ptr<bool> mono = std::make_shared<bool>(false);
    std::shared_ptr<bool> ok = std::make_shared<bool>(false);
    jobs_.start(
        [this, project, tracks, frameFrom, frameTo, pcm, mono, ok] {
            // Worker thread: the copy, the registry, the take store (which locks for itself),
            // and the sample library (read by name, which is safe while the UI thread adds).
            *ok = sampleRange(project, doc_.takes(), registry_, tracks, frameFrom, frameTo, *pcm, mono.get());
        },
        [this, job, pcm, mono, ok] {
            job->rendered = true;
            if (!*ok) {
                job->silent = true;
                if (newSample_ == job) {
                    newSample_.reset();
                    studio_->say("nothing to sample: it was silent");
                }
                return;
            }
            if (*mono) {
                job->pcm = leftOf(*pcm);
                job->channels = 1;
            } else {
                job->pcm.swap(*pcm);
                job->channels = 2;
            }
            if (newSample_ == job) finishSample();
        },
        jobsInPlace());
    // (Run in place, a silent stretch has already been let go, and said so.)
    if (newSample_ != job) return std::string();
    if (trimmed) s.say("a sample is 30 s at most: the first 30 s");
    return job->generated;
}

bool AppCore::keepSample(const std::string& name) {
    Studio& s = *studio_;
    if (!newSample_) return true;   // already gone (it was silent): nothing to keep, and it said so
    const std::string tidy = tidyName(name);
    if (!hasLetterOrDigit(tidy)) {
        s.say("a name needs a letter or a number");
        return false;
    }
    const std::string dir = samplesDir();
    const SampleLibrary& lib = sampleLibrary();
    if (liveName(lib, tidy, -1) || (!dir.empty() && fs::exists(fs::join(dir, tidy + ".wav")))) {
        s.say("there is a sample called " + tidy);
        return false;
    }
    if (!lib.nameFree(tidy)) {
        // A name a sample was renamed from: tapes that say it mean that sample.
        s.say(tidy + " was a sample's old name");
        return false;
    }
    newSample_->name = tidy;
    newSample_->named = true;
    finishSample();
    return true;
}

void AppCore::dropSample() {
    if (!newSample_) return;
    const bool recording = bool(newSample_->take);
    newSample_.reset();
    // A recording goes back to the trim view, the take still there; a sample of the tape is gone.
    if (!recording) studio_->say("sample let go");
}

// Both halves are in: on the worker, make the audio, write the file, and make the library's copy;
// then, here, add it to the library.
void AppCore::finishSample() {
    const std::shared_ptr<NewSample> job = newSample_;
    if (!job || !job->rendered || !job->named || job->writing) return;
    if (job->silent || (job->pcm.empty() && !job->take)) {
        newSample_.reset();
        return;
    }
    job->writing = true;
    newSample_.reset();   // another sample may be started while this one is written
    if (job->take) {
        // The take is the job's now: the panel goes back to listening.
        if (micState_ == 4) micState_ = capture_ && capture_->isOpen() ? 1 : 0;
        micTake_.reset();
        micPeaks_.clear();
    }
    const std::string dir = samplesDir();
    const std::string path = fs::join(dir, job->name + ".wav");
    struct Result {
        bool ok = false;
        std::shared_ptr<const SampleData> sample;
        int64_t size = -1, time = 0;
    };
    std::shared_ptr<Result> result = std::make_shared<Result>();
    jobs_.start(
        [job, dir, path, result] {
            // Worker thread: the job is its own now.
            if (job->take) {
                takeToPcm(*job->take, job->from, job->to, job->normalise, kMaxMicGain, job->pcm);
                job->channels = 1;
            }
            if (job->pcm.empty()) return;
            fs::makeDirs(dir);
            const int64_t frames = int64_t(job->pcm.size()) / job->channels;
            if (!writeSampleFile(path, job->pcm.data(), frames, job->channels, kSampleRate)) return;
            result->sample = sampleFromPcm(job->pcm, job->channels, job->name);
            sampleFileStat(path, &result->size, &result->time);
            result->ok = bool(result->sample);
        },
        [this, job, path, result] {
            Studio& st = *studio_;
            if (!result->ok) {
                st.say(job->pcm.empty() ? "nothing heard" : "could not write the sample", 3.0);
                return;
            }
            SampleInfo info;
            info.name = job->name;
            info.file = path;
            info.fileSize = result->size;
            info.fileTime = result->time;
            const int at = sampleLibrary().addPrepared(result->sample, info);
            if (at < 0) {
                st.say("no room for more samples: it is in the folder for next time", 3.0);
                return;
            }
            // A recording goes onto the sampler it was made for.
            if (job->assignTrack >= 0 && job->assignTrack < kTracks) {
                Sound snd = doc_.project().sounds[(size_t)job->assignTrack];
                ModuleState& ms = snd.instrument;
                if (kitui::isSampler(ms)) {
                    kitui::pinDrift(ms, at);
                    doc_.setSound(job->assignTrack, snd, "recording");
                } else if (kitui::isKit(ms)) {
                    kitui::putKit(ms, kitui::withSample(kitui::kitOf(ms), kitui::shownPad(ms), job->name));
                    doc_.setSound(job->assignTrack, snd, "recording");
                }
            }
            st.say("sample: " + job->name);
        },
        jobsInPlace());
}

// ---- renaming, deleting, and the folder looked at again (wave 7) ----

uint32_t AppCore::sampleUsers(int index) const {
    uint32_t mask = 0;
    if (sampleLibrary().gone(index)) return 0;
    const Project& p = doc_.project();
    for (int t = 0; t < kTracks; ++t)
        if (kitui::uses(p.sounds[(size_t)t].instrument, index)) mask |= 1u << t;
    return mask;
}

bool AppCore::renameSample(int index, const std::string& raw) {
    Studio& s = *studio_;
    SampleLibrary& lib = sampleLibrary();
    const SampleInfo& in = lib.info(index);
    if (in.gone) {
        s.say("no such sample");
        return false;
    }
    if (in.shipped) {
        s.say("a shipped sample keeps its name");
        return false;
    }
    if (in.file.empty()) {
        s.say("this sample has no file to rename");
        return false;
    }
    if (samplesBusy_) {
        s.say("one moment");
        return false;
    }
    const std::string tidy = tidyName(raw);
    if (!hasLetterOrDigit(tidy)) {
        s.say("a name needs a letter or a number");
        return false;
    }
    // A kit's file keeps its folder, and the number at the front of it, so it keeps its pad.
    const std::string folder = folderOf(in.file);
    const std::string base = (in.kit.empty() ? std::string() : sampleNamePrefix(withoutExtension(fileOf(in.file)))) + tidy;
    const std::string newName = in.kit.empty() ? base : in.kit + "/" + base;
    if (newName == in.name) return true;
    if (liveName(lib, newName, index)) {
        s.say("there is a sample called " + tidy);
        return false;
    }
    if (!lib.nameFree(newName, index)) {
        s.say(tidy + " was another sample's name: tapes still use it");
        return false;
    }
    const std::string path = fs::join(folder, base + ".wav");
    if (lower(path) != lower(in.file) && fs::exists(path)) {
        s.say("there is a file called " + base);
        return false;
    }
    const std::string from = in.name, oldPath = in.file, records = renamesFile();
    const std::vector<SampleRename> next = renamedRecords(lib.renames(), from, newName);
    std::shared_ptr<bool> ok = std::make_shared<bool>(false);
    samplesBusy_ = true;
    jobs_.start(
        [oldPath, path, records, next, ok] {
            // Worker thread: the file, then the records. Records that cannot be written put the
            // file's name back, so the card never says one thing and the records another.
            if (std::rename(oldPath.c_str(), path.c_str()) != 0) return;
            if (!writeSampleRenames(records, next)) {
                std::rename(path.c_str(), oldPath.c_str());
                return;
            }
            *ok = true;
        },
        [this, index, from, newName, path, ok] {
            samplesBusy_ = false;
            if (!*ok) {
                studio_->say("could not rename the sample", 3.0);
                return;
            }
            sampleLibrary().rename(index, newName, path);
            doc_.renameSample(from, newName);
            studio_->shelf.renameSample(from, newName);
            studio_->say(std::string("renamed: ") + sampleShortName(newName.c_str()));
        },
        jobsInPlace());
    return true;
}

bool AppCore::deleteSample(int index) {
    Studio& s = *studio_;
    SampleLibrary& lib = sampleLibrary();
    const SampleInfo& in = lib.info(index);
    if (in.gone) {
        s.say("no such sample");
        return false;
    }
    if (in.shipped) {
        s.say("shipped samples stay");
        return false;
    }
    if (in.file.empty() || sampleTrashDir().empty()) {
        s.say("this sample has no file to delete");
        return false;
    }
    if (samplesBusy_) {
        s.say("one moment");
        return false;
    }
    const std::string trash = in.kit.empty() ? sampleTrashDir() : fs::join(sampleTrashDir(), in.kit);
    const std::string file = in.file, base = withoutExtension(fileOf(in.file));
    const std::string name = in.name;
    const uint32_t users = sampleUsers(index);
    std::shared_ptr<bool> ok = std::make_shared<bool>(false);
    samplesBusy_ = true;
    jobs_.start(
        [file, trash, base, ok] {
            // Worker thread. Never over something already in the trash: a number is added.
            if (!fs::makeDirs(trash)) return;
            std::string to = fs::join(trash, base + ".wav");
            for (int n = 2; fs::exists(to) && n < 10000; ++n) to = fs::join(trash, base + " " + std::to_string(n) + ".wav");
            *ok = std::rename(file.c_str(), to.c_str()) == 0;
        },
        [this, index, name, users, ok] {
            samplesBusy_ = false;
            if (!*ok) {
                studio_->say("could not delete the sample", 3.0);
                return;
            }
            sampleLibrary().remove(index);
            const std::string what = std::string("deleted ") + sampleShortName(name.c_str());
            studio_->say(users ? what + ": " + trackList(users) + " silent there" : what, users ? 3.0 : 1.6);
        },
        jobsInPlace());
    return true;
}

void AppCore::rescanSamples() {
    const std::string dir = samplesDir();
    if (dir.empty() || samplesBusy_) return;
    const std::vector<SampleFile> known = sampleLibrary().filesUnder(dir);
    struct Scan {
        SampleFolderScan scan;
        std::vector<SampleLibrary::ReadFile> read;
    };
    std::shared_ptr<Scan> job = std::make_shared<Scan>();
    samplesBusy_ = true;
    jobs_.start(
        [dir, known, job] {
            // Worker thread: list the folder, read what is new or has changed, and leave out
            // what cannot be read (a kit keeps the first sixteen that can).
            job->scan = scanSampleFolder(dir);
            if (!job->scan.ok) return;
            auto usable = [&](const SampleFile& f) {
                for (const SampleFile& k : known)
                    if (samePath(k.path, f.path) && k.size == f.size && k.time == f.time) return true;
                SampleData d;
                if (!readSampleFile(f.path, d)) return false;
                d.name = f.name;
                d.kit = f.kit;
                if (!prepareSample(d)) return false;
                SampleLibrary::ReadFile r;
                r.path = f.path;
                r.sample = std::make_shared<const SampleData>(std::move(d));
                job->read.push_back(r);
                return true;
            };
            std::vector<SampleFile> loose;
            for (const SampleFile& f : job->scan.loose)
                if (usable(f)) loose.push_back(f);
            job->scan.loose.swap(loose);
            for (SampleFolderScan::Kit& k : job->scan.kits) {
                std::vector<SampleFile> files;
                for (const SampleFile& f : k.files) {
                    if ((int)files.size() >= kKitFiles) break;
                    if (usable(f)) files.push_back(f);
                }
                k.files.swap(files);
            }
        },
        [this, dir, job] {
            samplesBusy_ = false;
            const size_t kits = sampleLibrary().kits().size();
            if (sampleLibrary().applyScan(dir, job->scan, job->read) == 0) return;
            const size_t fresh = job->read.size();
            if (fresh > 0)
                studio_->say(fresh == 1 ? std::string("1 sample from the card") : std::to_string(fresh) + " samples from the card");
            else if (sampleLibrary().kits().size() != kits)
                studio_->say("the kits have changed");
        },
        jobsInPlace());
}

void AppCore::sampleNamesUpToDate() {
    const SampleLibrary& lib = sampleLibrary();
    const std::vector<SampleRename> records = lib.renames();
    for (const SampleRename& r : records) {
        // Not where a sample still has the old name itself (a file put back by hand plays as itself).
        if (lib.find(r.from) != lib.find(r.to)) continue;
        doc_.renameSample(r.from, r.to);
    }
}

// ---- hearing a sample (wave 7) ----

struct AppCore::Audition {
    int index = -1;                // a library sample, or kAuditionTake
    bool plain = true;
    int track = 0;
    ModuleState player;            // what the track plays meanwhile
    std::shared_ptr<const ModuleData> data;
    std::shared_ptr<const SampleData> hold;   // a take's audio: the library does not hold it
    int note = 60;
    int stopNote = -1;             // Flotsam: a silent pad that, with choke on, fades the sounding one
    bool noteOff = true;           // Drift lets go with a note-off; Flotsam plays out
    float velocity = 1.f;
    double seconds = 0.0;
    double startedAt = 0.0, offAt = 0.0, revertAt = 0.0;
    bool released = false;         // the note has been let go
    bool reverted = false;         // the track is itself again
};

namespace {

// A plain player for `sample` on a track whose instrument is `trackId`: Drift, or Flotsam where
// the track has a Drift, so the tape's own snapshot always swaps the player out again.
void plainPlayer(const ModuleRegistry& registry, const std::string& trackId, const std::shared_ptr<const SampleData>& sample,
                 ModuleState& ms, std::shared_ptr<const ModuleData>& data, int& note, int& stopNote, bool& noteOff) {
    const bool drift = trackId != Drift::moduleInfo().id;
    ms = ModuleState();
    if (drift) {
        ms.id = Drift::moduleInfo().id;
        if (const ModuleInfo* info = registry.find(ms.id.c_str())) defaultParams(*info, ms.params.data());
        // The whole sample, once, open, at its own pitch and at unity (a voice is -6 dB, the
        // volume +6), starting at once and letting go in 20 ms.
        ms.params[Drift::kSample] = 1.f;   // slot 32, where the data pins it
        ms.params[Drift::kStart] = 0.f;
        ms.params[Drift::kLength] = 1.f;
        ms.params[Drift::kTone] = 1.f;
        ms.params[Drift::kLoop] = 0.f;
        ms.params[Drift::kReverse] = 0.f;
        ms.params[Drift::kFade] = 0.f;
        ms.params[kAmpAttack] = 0.f;
        ms.params[kAmpSustain] = 1.f;
        ms.params[kAmpRelease] = 0.19f;
        ms.params[kAmpVelocity] = 0.f;
        ms.params[kAmpVolume] = 1.f;
        std::shared_ptr<DriftData> d = std::make_shared<DriftData>();
        d->slot = Drift::kSlots - 1;
        d->keep = sample;
        d->sample = sample.get();
        data = d;
        note = 60;
        stopNote = -1;
        noteOff = true;
    } else {
        ms.id = Flotsam::moduleInfo().id;
        if (const ModuleInfo* info = registry.find(ms.id.c_str())) defaultParams(*info, ms.params.data());
        ms.params[Flotsam::kTone] = 1.f;
        ms.params[Flotsam::kChoke] = 1.f;   // a hit on the silent pad 2 fades pad 1 over 8 ms
        std::shared_ptr<FlotsamData> d = std::make_shared<FlotsamData>();
        d->keep[0] = sample;
        d->pads[0] = Flotsam::padFrom(sample.get(), kitDefaults().data());
        data = d;
        note = Flotsam::kFirstNote;
        stopNote = Flotsam::kFirstNote + 1;
        noteOff = false;
    }
}

}  // namespace

bool AppCore::auditionSample(int index, bool asSound) {
    Studio& s = *studio_;
    const SampleLibrary& lib = sampleLibrary();
    const std::shared_ptr<const SampleData> sample = lib.at(index);
    if (!sample) {
        s.say("nothing to hear");
        return false;
    }
    std::shared_ptr<Audition> a = std::make_shared<Audition>();
    a->index = index;
    a->track = s.focus();
    const ModuleState& inst = doc_.project().sounds[(size_t)a->track].instrument;
    a->plain = !asSound || !(kitui::isSampler(inst) || kitui::isKit(inst));
    if (a->plain) {
        plainPlayer(registry_, inst.id, sample, a->player, a->data, a->note, a->stopNote, a->noteOff);
        a->seconds = sample->seconds();
    } else {
        // The track's own sampler, as it would be with this sample chosen.
        a->player = inst;
        a->velocity = kAsSoundVelocity;
        if (kitui::isSampler(inst)) {
            kitui::pinDrift(a->player, index);
            a->note = 60;
            a->noteOff = true;
            a->seconds = std::min(sample->seconds(), kAsSoundSeconds);
        } else {
            const int pad = kitui::shownPad(inst);
            kitui::putKit(a->player, kitui::withSample(kitui::kitOf(inst), pad, lib.name(index)));
            a->note = Flotsam::kFirstNote + pad;
            a->noteOff = false;
            a->seconds = std::min(sample->seconds(), kAsSoundSeconds);
        }
        a->data = instrumentData(a->player);
    }
    startAudition(a);
    return true;
}

bool AppCore::auditionMicTake() {
    Studio& s = *studio_;
    if (micState_ != 4 || !micTake_) return false;
    if (audition_ && audition_->index == kAuditionTake && !audition_->released) {
        stopAudition();
        return true;
    }
    // The take as it will be kept: trimmed, normalised or not, on 16-bit steps.
    std::vector<int16_t> pcm;
    if (takeToPcm(*micTake_, micFrom_, micTo_, s.prefs.micNormalise, kMaxMicGain, pcm) <= 0.f) {
        s.say("nothing heard there");
        return false;
    }
    std::shared_ptr<Audition> a = std::make_shared<Audition>();
    a->index = kAuditionTake;
    a->track = s.focus();
    a->plain = true;
    a->hold = sampleFromPcm(pcm, 1, "take");
    if (!a->hold) return false;
    const ModuleState& inst = doc_.project().sounds[(size_t)a->track].instrument;
    plainPlayer(registry_, inst.id, a->hold, a->player, a->data, a->note, a->stopNote, a->noteOff);
    a->seconds = a->hold->seconds();
    startAudition(a);
    return true;
}

void AppCore::startAudition(const std::shared_ptr<Audition>& a) {
    Studio& s = *studio_;
    if (recorder_.on()) {
        s.say("not while recording");
        return;
    }
    if (audition_) {
        if (audition_->plain && !audition_->reverted) {
            // Its player must go before another comes: let it go now, and start this one when the
            // track is itself again (kAuditionTail later).
            if (!audition_->released) {
                audition_->offAt = s.time;
                audition_->revertAt = s.time + kAuditionTail;
                tickAudition();
            }
            nextAudition_ = a;
            return;
        }
        // A sampler's audition: let its note go; the new one starts at once.
        if (!audition_->released && audition_->noteOff) engine_->noteOff(audition_->track, audition_->note);
        audition_.reset();
    }
    const Project& p = doc_.project();
    const int t = a->track;
    Snapshot snap = *makeSnapshot(p, doc_.takes());
    TrackSnap& ts = snap.tracks[(size_t)t];
    ts.instrument = a->player;
    ts.instrumentData = a->data;
    if (a->plain) {
        // Dry and at unity: the effects stand aside, the strip is a plain one (heard even when
        // another track is soloed).
        ts.fx[0].on = ts.fx[1].on = false;
        bool solo = false;
        for (int k = 0; k < kTracks; ++k) solo = solo || p.strips[(size_t)k].solo;
        Strip strip;
        strip.solo = solo;
        ts.strip = strip;
    }
    engine_->setSnapshot(std::make_shared<const Snapshot>(snap));
    engine_->noteOn(t, a->note, a->velocity);
    a->startedAt = s.time;
    a->offAt = s.time + std::max(a->seconds, 0.02);
    a->revertAt = a->offAt + kAuditionTail;
    if (!a->plain) {
        // The track is itself again at once: the note keeps the sample it started with.
        engine_->setSnapshot(makeSnapshot(p, doc_.takes()));
        desk_->afterSnapshot();
        a->reverted = true;
    }
    audition_ = a;
}

void AppCore::stopAudition() {
    nextAudition_.reset();
    if (!audition_) return;
    if (!audition_->released) {
        audition_->offAt = studio_->time;
        audition_->revertAt = studio_->time + kAuditionTail;
    }
    tickAudition();
}

// Once a frame: let the note go when its time is up, and bring the track's own sound back.
void AppCore::tickAudition() {
    const double now = studio_->time;
    std::shared_ptr<Audition> a = audition_;
    if (!a) return;
    if (!a->released && now >= a->offAt) {
        a->released = true;
        if (a->noteOff) engine_->noteOff(a->track, a->note);
        else if (a->stopNote >= 0) engine_->noteOn(a->track, a->stopNote, 1.f);   // choke: the sounding pad fades
    }
    if (a->released && a->reverted) {
        audition_.reset();
    } else if (a->released && now >= a->revertAt) {
        a->reverted = true;
        audition_.reset();
        // The tape's own snapshot swaps the player out; its audio (a take's) goes with it.
        engine_->setSnapshot(makeSnapshot(doc_.project(), doc_.takes()));
        desk_->afterSnapshot();
    }
    if (!audition_ && nextAudition_) {
        std::shared_ptr<Audition> next = nextAudition_;
        nextAudition_.reset();
        next->track = studio_->focus();
        startAudition(next);
    }
}

// An edit, or the library changing, ends what is being heard: the caller sends the tape's own
// snapshot next (syncEngine), which swaps a player out.
void AppCore::endAudition(bool now) {
    nextAudition_.reset();
    // A sampler's audition gave the track back at once: its note plays out on its own time.
    if (!audition_ || audition_->reverted) return;
    if (!audition_->released) {
        audition_->released = true;
        if (audition_->noteOff) engine_->noteOff(audition_->track, audition_->note);
    }
    if (now) audition_.reset();
}

int AppCore::auditioning() const {
    if (nextAudition_) return nextAudition_->index;
    return audition_ && !audition_->released ? audition_->index : -1;
}

float AppCore::auditionPosition() const {
    if (!audition_ || audition_->released || audition_->seconds <= 0.0) return 0.f;
    return clamp(float((studio_->time - audition_->startedAt) / audition_->seconds), 0.f, 1.f);
}

// ---- the microphone ----

void AppCore::setCapture(CaptureDevice* device) {
    if (capture_ && capture_ != device) listen(false);
    capture_ = device;
}

bool AppCore::listen(bool on) {
    if (!on) {
        // Closing lets go of what was being recorded or trimmed (the room has dealt with a take
        // being named: keepSample hands it to the worker first).
        mic_.stop(nullptr, nullptr);
        if (audition_ && audition_->index == kAuditionTake) stopAudition();
        if (newSample_ && newSample_->take) newSample_.reset();
        micTake_.reset();
        micPeaks_.clear();
        if (capture_ && capture_->isOpen()) {
            // wave 7 (audio): closing a device that does not stand by is paid for by this frame.
            const auto t0 = std::chrono::steady_clock::now();
            capture_->close();
            const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            if (ms >= 2.0 && logTimes) std::printf("namireel: microphone: closing it took %.1f ms of a frame\n", ms);
        }
        micState_ = 0;
        micLevel_ = 0.f;
        return true;
    }
    if (micState_ != 0) return true;
    if (takeRec_.usingMic()) {
        // wave 7: the microphone is being recorded straight to tape (app/take_recorder.h).
        studio_->say("the tape has the microphone");
        return false;
    }
    if (!capture_) {
        studio_->say("no microphone");
        return false;
    }
    std::string error;
    const auto opening = std::chrono::steady_clock::now();
    if (!capture_->open(error)) {
        std::fprintf(stderr, "namireel: microphone: %s\n", error.c_str());
        studio_->say("no microphone");
        return false;
    }
    // wave 7 (audio): what opening cost this frame (nothing to speak of when it stands by).
    std::printf("namireel: microphone: %s; opening it took %.2f ms of a frame\n", capture_->describe().c_str(),
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - opening).count());
    mic_.reset();
    mic_.setGainDb(studio_->prefs.micGainDb);
    mic_.setThresholdDb(studio_->prefs.micThresholdDb);
    micState_ = 1;
    micLevel_ = 0.f;
    return true;
}

bool AppCore::recordMic(bool on) {
    Studio& s = *studio_;
    if (!on) {
        if (micState_ == 3) {
            mic_.stop(nullptr, nullptr);   // stop waiting
            micState_ = 1;
        } else if (micState_ == 2) {
            stopMicTake();
        }
        return true;
    }
    if (micState_ == 2) return true;
    if (micState_ == 3) {
        mic_.record();   // waiting: at once, with what was heard just before
        micState_ = 2;
        return true;
    }
    if (micState_ == 4) {
        s.say("keep the take or let it go first");
        return false;
    }
    if (newSample_) {
        s.say("name the last sample first");
        return false;
    }
    if (samplesDir().empty()) {
        s.say("no folder for samples");
        return false;
    }
    if (!sampleLibrary().roomFor(maxSampleFrames(), 1)) {
        s.say("no room for more samples");
        return false;
    }
    if (micState_ == 0 && !listen(true)) return false;
    mic_.setGainDb(s.prefs.micGainDb);
    mic_.setThresholdDb(s.prefs.micThresholdDb);
    micTrack_ = s.focus();
    if (s.prefs.micOnSound) {
        mic_.arm();
        micState_ = 3;
    } else {
        mic_.record();
        micState_ = 2;
    }
    return true;
}

double AppCore::micSeconds() const {
    if (micState_ == 4 && micTake_) return double(micTake_->size()) / double(kSampleRate);
    return micState_ == 2 ? mic_.seconds() : 0.0;
}

float AppCore::micInputLevel() const { return micState_ == 0 ? 0.f : mic_.rawLevel(); }
bool AppCore::micClipping() const { return micState_ != 0 && mic_.clipping(); }

void AppCore::stopMicTake() {
    const bool clipped = mic_.clippedTake();
    std::vector<float> take, peaks;
    mic_.stop(&take, &peaks);
    micState_ = capture_ && capture_->isOpen() ? 1 : 0;
    if (take.empty()) return;
    float peak = 0.f;
    for (float p : peaks) peak = std::max(peak, p);
    if (!(peak > 1e-5f)) {
        studio_->say("nothing heard");
        return;
    }
    // The take waits in the panel to be trimmed, heard, and kept.
    micTo_ = int64_t(take.size());
    micFrom_ = 0;
    micTake_ = std::make_shared<const std::vector<float>>(std::move(take));
    micPeaks_.swap(peaks);
    micClipped_ = clipped;
    micState_ = 4;
}

bool AppCore::micTake(MicTakeView* out) const {
    if (micState_ != 4 || !micTake_) return false;
    if (out) {
        out->frames = int64_t(micTake_->size());
        out->from = micFrom_;
        out->to = micTo_;
        out->peaks = micPeaks_.data();
        out->peakCount = int(micPeaks_.size());
        out->peakFrames = MicInput::kPeakFrames;
        out->clipped = micClipped_;
        const float peak = peakOver(micPeaks_, micFrom_, micTo_);
        out->gain = studio_->prefs.micNormalise && peak > 1e-5f ? std::min(kNormalPeak / peak, kMaxMicGain) : 1.f;
    }
    return true;
}

void AppCore::setMicTrim(int64_t from, int64_t to) {
    if (micState_ != 4 || !micTake_) return;
    const int64_t n = int64_t(micTake_->size());
    const int64_t least = std::min(kMinTrimFrames, n);
    if (from != micFrom_) {
        micFrom_ = clamp<int64_t>(from, 0, std::max<int64_t>(0, micTo_ - least));
    }
    if (to != micTo_) {
        micTo_ = clamp<int64_t>(to, std::min(n, micFrom_ + least), n);
    }
}

bool AppCore::keepMicTake() {
    Studio& s = *studio_;
    if (micState_ != 4 || !micTake_) return false;
    if (newSample_) {
        s.say("name the last sample first");
        return false;
    }
    if (!(peakOver(micPeaks_, micFrom_, micTo_) > 1e-5f)) {
        s.say("nothing heard there");
        return false;
    }
    if (!sampleLibrary().roomFor(micTo_ - micFrom_, 1)) {
        s.say("no room for more samples");
        return false;
    }
    if (audition_ && audition_->index == kAuditionTake) stopAudition();
    std::shared_ptr<NewSample> job = std::make_shared<NewSample>();
    job->generated = freeSampleName();
    job->channels = 1;
    job->take = micTake_;
    job->from = micFrom_;
    job->to = micTo_;
    job->normalise = s.prefs.micNormalise;
    job->rendered = true;
    job->assignTrack = micTrack_;
    newSample_ = job;
    return true;
}

void AppCore::dropMicTake() {
    if (micState_ != 4) return;
    if (audition_ && audition_->index == kAuditionTake) stopAudition();
    if (newSample_ && newSample_->take) newSample_.reset();
    micTake_.reset();
    micPeaks_.clear();
    micState_ = capture_ && capture_->isOpen() ? 1 : 0;
}

void AppCore::pollMic() {
    if (micState_ == 0 || !capture_) return;
    if (!capture_->isOpen()) {
        // The device went away under us. A take being trimmed is in memory and stays.
        if (micState_ == 2) stopMicTake();
        if (micState_ != 4) micState_ = 0;
        micLevel_ = 0.f;
        return;
    }
    const Prefs& p = studio_->prefs;
    mic_.setGainDb(p.micGainDb);
    mic_.setThresholdDb(p.micThresholdDb);
    if (micBuf_.size() < 4096) micBuf_.resize(4096);
    for (;;) {
        const uint32_t n = capture_->read(micBuf_.data(), (uint32_t)micBuf_.size());
        if (n == 0) break;
        mic_.feed(micBuf_.data(), (int)n);
    }
    mic_.tick();
    micLevel_ = mic_.level();
    // Waiting for sound: it came.
    if (micState_ == 3 && mic_.state() == MicInput::State::Recording) micState_ = 2;
    if (micState_ == 2 && mic_.full()) {
        stopMicTake();
        studio_->say("30 s: the longest a sample may be");
    }
}

}  // namespace nr
