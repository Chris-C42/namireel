// SPDX-License-Identifier: GPL-3.0-or-later
// Decoded samples for the samplers (nami.drift, nami.flotsam), shared by every instance.
//
// The threading rule. A sample's *audio* only ever grows in the library while the app runs:
// the UI thread appends samples (at start-up, when one is sampled from the tape or recorded,
// and when the samples folder is looked at again), each sample's data is immutable once it is
// in (hence shared_ptr<const SampleData>), and its index never changes. Nothing frees a
// sample's audio before clear(), which is for start-up and tests only. So any thread may read
// count(), at(), raw(), looseAt(), and slotOf() while the UI thread works; they take no lock.
// The audio thread never calls the library at all: instruments are handed their samples off
// it (Drift::onPrepare, audio/module_data.h).
//
// Names, kits, and deleting (wave 7). What a sample is called, which kit folder it is in, and
// whether it is still listed are the library's, not the sample's: the UI thread can rename a
// sample or delete it, and a kit folder's files can change on the card. A deleted sample, or
// one whose file changed, is *gone*: no name finds it, no list shows it, at() and raw() return
// null for it, and new snapshots resolve nothing to it, so the sounds that named it go silent
// and keep the name, as for a sample that is not on the device. Its audio stays in memory until
// the app closes, so a voice that is still playing it, a snapshot that still holds it, or a
// Drift slot that copied it never reads freed memory. (Its memory counts until the next start.)
// Those names and the kit lists change under a mutex that find() and kitCopy() take, so the
// worker (prints, bounces, exports) may resolve names while the UI thread renames; the
// accessors that hand out references (info(), name(), kits(), renames()) are for the UI thread.
//
// Renaming leaves a record, old name to new (renames()), that find() follows when no sample
// has the asked-for name, so tapes and patches on the card that still say the old name play
// the same sample. Records are flattened (a renamed rename points straight at the newest name),
// and a sample renamed back drops its record. The app keeps them in a file
// (app/app_samples.cpp); the library only holds them.
//
// Drift copies the shared_ptrs of the first 32 loose samples in prepare(), which the host calls
// off the audio thread; a sound that names its sample gets it resolved into its snapshot instead
// (audio/module_data.h). Flotsam's pads are always resolved that way.
//
// Memory. Samples are held as floats, so a second of stereo at 48 kHz is 384 KB. Each sample
// is cut to kMaxSampleSeconds, and the library as a whole holds at most kSampleMemoryBudget
// bytes of audio: files past that are not loaded (refused() counts them), and making a new
// sample is refused while there is no room.
//
// Kits. A folder inside a samples folder is a kit: its first kKitFiles WAV files in name order
// are loaded, named "<folder>/<file>", and kits() lists them.
#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace nr {

constexpr int kSampleOutlinePoints = 128;
constexpr float kMaxSampleSeconds = 30.f;            // longer files are cut to their first 30 seconds
constexpr int kMaxSamples = 1024;                     // entries the library can hold
constexpr size_t kSampleMemoryBudget = size_t(128) << 20;   // 128 MB of decoded audio
constexpr int kKitFiles = 16;                         // files a kit folder gives its pads

struct SampleData {
    // The name and kit folder the sample was added under. Once it is in a library, the library's
    // name(index) is what it is called: a rename changes that, never these.
    std::string name;           // the file name without folder or extension ("01-tine"); a kit's
                                // files are "<kit>/<file>" ("dusty/03-hat")
    std::string kit;            // the kit folder it came from, or "" for a loose sample
    int sampleRate = 48000;     // the sample's own rate, frames per second
    int channels = 1;           // 1 (mono) or 2 (stereo)
    std::vector<float> frames;  // channels * frameCount() values, interleaved when stereo, within -1..1

    // Peak |value| (both channels) of each 128th of the sample, 0..1, worked out when the
    // sample is added. What the samplers' scenes draw as the sample's outline.
    float outline[kSampleOutlinePoints] = {};

    int frameCount() const { return channels > 0 ? (int)(frames.size() / (size_t)channels) : 0; }
    double seconds() const { return sampleRate > 0 ? double(frameCount()) / double(sampleRate) : 0.0; }
    size_t bytes() const { return frames.size() * sizeof(float); }
};

// A kit folder as the library holds it: its samples, in file-name order, by library index.
struct KitFolder {
    std::string name;            // the folder's name, "dusty"
    int count = 0;
    int members[kKitFiles] = {}; // library indices of its samples, the first `count` used
    bool shipped = false;        // from the app's own assets
    // The library index of the sample on pad `pad` (0-based), or -1.
    int at(int pad) const { return pad >= 0 && pad < count ? members[pad] : -1; }
};

// What the library knows of a sample besides its audio.
struct SampleInfo {
    std::string name;            // what it is called now
    std::string kit;             // its kit folder, or "" for a loose sample
    std::string file;            // where it lives on storage; "" for one made in memory (tests)
    int64_t fileSize = -1;       // the file as it was when read, to notice it changing
    int64_t fileTime = 0;
    bool shipped = false;        // from the app's own assets: never renamed or deleted
    bool noSlot = false;         // a loose sample that takes no Drift slot (loadUnslotted)
    bool gone = false;           // deleted, or its file changed (see the top of this file)
};

// A sample was renamed: sounds that still say `from` mean the sample now called `to`.
struct SampleRename {
    std::string from, to;
};

// A sample file found in a samples folder (scanSampleFolder), not yet read.
struct SampleFile {
    std::string path;            // "<dir>/<kit>/<file>.wav" or "<dir>/<file>.wav"
    std::string name;            // as the library names it: "<file>" or "<kit>/<file>"
    std::string kit;
    int64_t size = -1, time = 0;
};

// What a samples folder holds, listed and looked at but not read (for a worker thread).
struct SampleFolderScan {
    bool ok = false;                         // the folder could be read
    std::vector<SampleFile> loose;           // in name order
    struct Kit {
        std::string name;
        std::vector<SampleFile> files;       // its first kKitFiles WAV files, in name order
    };
    std::vector<Kit> kits;                   // in name order
};

class SampleLibrary {
public:
    SampleLibrary();
    SampleLibrary(const SampleLibrary&) = delete;
    SampleLibrary& operator=(const SampleLibrary&) = delete;

    // ---- any thread ----
    int count() const { return count_.load(std::memory_order_acquire); }
    // The sample at `index`, or nullptr when out of range or gone.
    std::shared_ptr<const SampleData> at(int index) const;
    // The same without touching the reference count. Valid until clear().
    const SampleData* raw(int index) const;
    bool gone(int index) const;
    // The sample called `name` now: a sample of that name that is not gone, or failing that the
    // one a rename record leads to. -1 when there is none.
    int find(const std::string& name) const;
    // Drift's slots: the loose samples (not in a kit folder), in the order they were added.
    // Loaded at start-up they come first, so slot k is sample k for them, as it always was; a kit
    // never fills a slot. A loose file that changed on the card keeps its slot. The library
    // index of slot `slot`, or -1; and back (-1 for a kit's).
    int looseAt(int slot) const;
    int slotOf(int index) const;
    // A copy of kit folder `k`; false when there is none.
    bool kitCopy(int k, KitFolder* out) const;

    // ---- UI thread (or before any other thread uses the library) ----

    // Reads every .wav file (any case) in `dir`, in name order, and appends those it can
    // read: mono or stereo, 8 to 32-bit integer or float, A-law, mu-law, or ADPCM, any sample
    // rate from 1 kHz to 384 kHz, up to kMaxSampleSeconds each. Files it cannot read, empty
    // files, and files with more than two channels are skipped (skipped() counts them). Returns
    // how many it added (0 when the folder is missing). Folders inside are not looked at.
    int loadFolder(const std::string& dir, bool shipped = false);
    // The shipped textures (wave 11; <assets>/textures): the same, but the samples are named
    // "<folder>/<file>" after the last part of `dir` and take none of Drift's slots, so a sound
    // that knows its sample only by slot (made before wave 6) still plays what it played. They
    // are not a kit. Samplers reach them by name, as they do a kit's files.
    int loadUnslotted(const std::string& dir, bool shipped);
    // Each folder inside `dir`, in name order, as a kit: its first kKitFiles WAV files that
    // can be read. A folder with none is not a kit. Returns how many kits it added.
    int loadKits(const std::string& dir, bool shipped);
    // One file, appended under `name` (and `kit`). The index, or -1.
    int loadFile(const std::string& path, const std::string& name, const std::string& kit = "", bool shipped = false,
                 bool noSlot = false);

    // Appends a sample already in memory (a recording, or a test signal) under its own name
    // and kit. It must have 1 or 2 channels, a positive rate, and at least one frame; the values
    // are cleaned (non-finite to 0, held within -1..1), cut to kMaxSampleSeconds, and outlined.
    // Returns its index, or -1 when it is refused (also when the library is full or over its
    // memory budget).
    int add(SampleData sample);
    // Appends a sample that prepareSample() has already been through (on a worker), under
    // `info`'s name, kit, and file: no more work than the append. The index, or -1.
    int addPrepared(std::shared_ptr<const SampleData> sample, const SampleInfo& info);

    // Whether a sample of this many frames and channels would fit in what is left.
    bool roomFor(int64_t frames, int channels) const;
    size_t bytes() const { return bytes_; }          // every sample's audio, gone ones too
    size_t goneBytes() const { return goneBytes_; }  // the gone ones', held until the next start
    int refused() const { return refused_; }   // files not loaded for want of room
    int skipped() const { return skipped_; }   // files that could not be read
    const std::vector<KitFolder>& kits() const { return kits_; }
    // The kit folder a sample belongs to, or -1.
    int kitOf(int index) const;
    // Changes whenever a sample is added, renamed, or gone, or the kits change (or the library
    // is cleared).
    uint32_t revision() const { return revision_; }

    const SampleInfo& info(int index) const;         // an empty, gone info when out of range
    const std::string& name(int index) const { return info(index).name; }

    // ---- renaming and deleting (wave 7) ----
    // True when a new name may be given to a sample (to `except`, or to a new one with -1): no
    // sample that is not gone has it (capitals do not count), and no rename record keeps it for
    // another sample's old users. A record that leads back to `except` does not count: a sample
    // may have an old name of its own back.
    bool nameFree(const std::string& name, int except = -1) const;
    // Gives sample `index` a new name (the caller has made sure it is free and moved its file;
    // `file` is the file's new path), and records the rename so the old name still finds it.
    // A kit's file keeps its kit. False when there is no such sample or it is gone.
    bool rename(int index, const std::string& newName, const std::string& file);
    // Marks sample `index` gone (see the top). Its kit, if any, loses it. False when there is no
    // such sample or it is gone already.
    bool remove(int index);
    const std::vector<SampleRename>& renames() const { return renames_; }
    // Replaces the records (read from the app's file at start-up).
    void setRenames(const std::vector<SampleRename>& renames);

    // ---- the samples folder, looked at again (wave 7) ----
    // What the library holds from files under `dir` (path, size, time; not gone), for a worker
    // to compare with scanSampleFolder(dir) and read what is new or changed.
    std::vector<SampleFile> filesUnder(const std::string& dir) const;
    // Brings the library in line with `scan` of the player's samples folder `dir`: `read` holds
    // the new or changed files, read and prepared (prepareSample), with the path each came from.
    // A file that is no longer there, or that changed, makes its sample gone (a changed loose
    // file's slot passes to the new one); a new file is added; the player's kit folders become
    // the scan's. Shipped samples and kits are left alone, and nothing happens when the scan
    // could not read the folder. Returns how many samples were added, gone, or moved between kits.
    struct ReadFile {
        std::string path;
        std::shared_ptr<const SampleData> sample;
    };
    int applyScan(const std::string& dir, const SampleFolderScan& scan, const std::vector<ReadFile>& read);

    // Forgets every sample. Only when no instrument, snapshot, or other thread uses the
    // library (start-up and tests).
    void clear();

private:
    int append(std::shared_ptr<const SampleData> sample, const SampleInfo& info);
    int findLocked(const std::string& name) const;

    std::unique_ptr<std::shared_ptr<const SampleData>[]> samples_;
    std::unique_ptr<std::atomic<bool>[]> gone_;
    std::unique_ptr<SampleInfo[]> info_;
    std::atomic<int> count_{0};
    std::unique_ptr<std::atomic<int>[]> loose_;   // library indices of the loose samples, in order
    std::atomic<int> looseCount_{0};
    size_t bytes_ = 0, goneBytes_ = 0;
    int refused_ = 0, skipped_ = 0;
    uint32_t revision_ = 0;
    std::vector<KitFolder> kits_;
    std::vector<SampleRename> renames_;
    mutable std::mutex mutex_;   // names, kits, and renames: written by the UI thread under it
};

// The one library the whole program shares.
SampleLibrary& sampleLibrary();

// ---- files ----

// Reads a WAV file as the library does (see loadFolder). False when it cannot be read, has
// more than two channels, or no frames. `out.name` and `out.kit` are left alone.
bool readSampleFile(const std::string& path, SampleData& out);
// Writes 16-bit PCM, interleaved when stereo, as "<path>.tmp" renamed into place, so a file
// with the real name is always whole. False on any failure (nothing is left behind).
bool writeSampleFile(const std::string& path, const int16_t* interleaved, int64_t frames, int channels,
                     int sampleRate);
// Any thread: what add() does to a sample before it goes in (cleans its values, cuts it to
// kMaxSampleSeconds, outlines it, and lets go of spare storage), so a worker can do it and the
// UI thread only appends (addPrepared). False when it is not a sample the library would take.
bool prepareSample(SampleData& s);
// Any thread: lists `dir` as loadFolder() and loadKits() would read it, with each file's size
// and time, and reads nothing.
SampleFolderScan scanSampleFolder(const std::string& dir);
// A file's size and modification time; false when it is not there.
bool sampleFileStat(const std::string& path, int64_t* size, int64_t* time);

// The rename records after a sample called `from` is renamed `to`: flattened, so whatever led to
// `from` leads to `to`; a record that would now lead to itself (a sample given an old name of
// its own back) goes; then `from` leads to `to`. What SampleLibrary::rename() keeps.
std::vector<SampleRename> renamedRecords(const std::vector<SampleRename>& records, const std::string& from,
                                         const std::string& to);

// "01-tine" -> "tine", "dusty/03-hat" -> "hat": the folder and the ordering number at the
// front of a file name are not part of the name a person reads. Points into `name`.
const char* sampleShortName(const char* name);
// The ordering number at the front of a file name with what follows it ("03-" of "03-hat"),
// kept when a kit's file is renamed, so it keeps its pad; "" when it has none.
std::string sampleNamePrefix(const std::string& fileName);

}  // namespace nr
