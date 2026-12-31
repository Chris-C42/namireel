// SPDX-License-Identifier: GPL-3.0-or-later
#include "engines/inst/sample_library.h"

#include <dirent.h>
#include <sys/stat.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <utility>

#include "dr_wav.h"

namespace nr {

namespace {

bool endsWithWav(const std::string& name) {
    if (name.size() < 5) return false;
    std::string ext = name.substr(name.size() - 4);
    for (char& c : ext) c = (char)std::tolower((unsigned char)c);
    return ext == ".wav";
}

std::string baseName(const std::string& file) {
    std::string n = file;
    const size_t slash = n.find_last_of("/\\");
    if (slash != std::string::npos) n = n.substr(slash + 1);
    const size_t dot = n.find_last_of('.');
    if (dot != std::string::npos && dot > 0) n = n.substr(0, dot);
    return n;
}

std::string joinPath(const std::string& dir, const std::string& name) {
    std::string path = dir;
    if (!path.empty() && path.back() != '/' && path.back() != '\\') path += '/';
    return path + name;
}

bool isDirectory(const std::string& path) {
    struct stat st;
    return stat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

// The names in a folder, in name order: WAV files, or folders (not "." or "..", nor hidden ones).
// False when the folder cannot be read.
bool listFolder(const std::string& dir, bool folders, std::vector<std::string>& names) {
    names.clear();
    DIR* d = opendir(dir.c_str());
    if (!d) return false;
    while (dirent* e = readdir(d)) {
        const std::string name = e->d_name;
        if (name.empty() || name[0] == '.') continue;
        if (folders) {
            if (isDirectory(joinPath(dir, name))) names.push_back(name);
        } else if (endsWithWav(name)) {
            names.push_back(name);
        }
    }
    closedir(d);
    std::sort(names.begin(), names.end());
    return true;
}

std::vector<std::string> listFolder(const std::string& dir, bool folders) {
    std::vector<std::string> names;
    listFolder(dir, folders, names);
    return names;
}

std::string lower(const std::string& s) {
    std::string out = s;
    for (char& c : out) c = (char)std::tolower((unsigned char)c);
    return out;
}

// Paths compare the same whichever separator they were written with.
bool samePath(const std::string& a, const std::string& b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        const char x = a[i] == '\\' ? '/' : a[i], y = b[i] == '\\' ? '/' : b[i];
        if (x != y) return false;
    }
    return true;
}

bool under(const std::string& path, const std::string& dir) {
    if (dir.empty() || path.size() <= dir.size()) return false;
    if (!samePath(path.substr(0, dir.size()), dir)) return false;
    const char c = path[dir.size()];
    return c == '/' || c == '\\' || dir.back() == '/' || dir.back() == '\\';
}

// Cleans the values and fills in the outline.
void finish(SampleData& s) {
    for (float& x : s.frames) {
        if (!std::isfinite(x)) x = 0.f;
        else if (x > 1.f) x = 1.f;
        else if (x < -1.f) x = -1.f;
    }
    const size_t frames = (size_t)s.frameCount();
    const size_t ch = (size_t)s.channels;
    for (int k = 0; k < kSampleOutlinePoints; ++k) {
        size_t from = frames * (size_t)k / kSampleOutlinePoints;
        size_t to = frames * (size_t)(k + 1) / kSampleOutlinePoints;
        if (to <= from) to = from + 1;  // a sample shorter than 128 frames repeats its frames
        if (to > frames) to = frames;
        float peak = 0.f;
        for (size_t i = from * ch; i < to * ch; ++i) peak = std::max(peak, std::fabs(s.frames[i]));
        s.outline[k] = peak;
    }
}

const SampleInfo& noInfo() {
    static SampleInfo none = [] {
        SampleInfo i;
        i.gone = true;
        return i;
    }();
    return none;
}

}  // namespace

bool readSampleFile(const std::string& path, SampleData& out) {
    drwav wav;
    if (!drwav_init_file(&wav, path.c_str(), nullptr)) return false;
    bool ok = false;
    if ((wav.channels == 1 || wav.channels == 2) && wav.sampleRate >= 1000 && wav.sampleRate <= 384000 &&
        wav.totalPCMFrameCount > 0) {
        drwav_uint64 want = wav.totalPCMFrameCount;
        const drwav_uint64 most = (drwav_uint64)(kMaxSampleSeconds * (float)wav.sampleRate);
        if (want > most) want = most;
        out.channels = (int)wav.channels;
        out.sampleRate = (int)wav.sampleRate;
        out.frames.assign((size_t)want * wav.channels, 0.f);
        const drwav_uint64 got = drwav_read_pcm_frames_f32(&wav, want, out.frames.data());
        if (got > 0) {
            out.frames.resize((size_t)got * wav.channels);
            ok = true;
        }
    }
    drwav_uninit(&wav);
    return ok;
}

bool writeSampleFile(const std::string& path, const int16_t* interleaved, int64_t frames, int channels,
                     int sampleRate) {
    if (!interleaved || frames <= 0 || (channels != 1 && channels != 2) || sampleRate <= 0) return false;
    const std::string tmp = path + ".tmp";
    drwav_data_format fmt;
    fmt.container = drwav_container_riff;
    fmt.format = DR_WAVE_FORMAT_PCM;
    fmt.channels = (drwav_uint32)channels;
    fmt.sampleRate = (drwav_uint32)sampleRate;
    fmt.bitsPerSample = 16;
    drwav wav;
    if (!drwav_init_file_write(&wav, tmp.c_str(), &fmt, nullptr)) return false;
    const drwav_uint64 wrote = drwav_write_pcm_frames(&wav, (drwav_uint64)frames, interleaved);
    const bool closed = drwav_uninit(&wav) == DRWAV_SUCCESS;
    if (wrote != (drwav_uint64)frames || !closed) {
        std::remove(tmp.c_str());
        return false;
    }
    std::remove(path.c_str());   // Windows will not rename over a file (there should be none)
    if (std::rename(tmp.c_str(), path.c_str()) != 0) {
        std::remove(tmp.c_str());
        return false;
    }
    return true;
}

bool prepareSample(SampleData& s) {
    if (s.channels < 1 || s.channels > 2 || s.sampleRate < 1000 || s.frameCount() < 1) return false;
    s.frames.resize((size_t)s.frameCount() * (size_t)s.channels);  // whole frames only
    const size_t most = (size_t)(kMaxSampleSeconds * (float)s.sampleRate) * (size_t)s.channels;
    if (s.frames.size() > most) s.frames.resize(most);
    s.frames.shrink_to_fit();
    finish(s);
    return true;
}

bool sampleFileStat(const std::string& path, int64_t* size, int64_t* time) {
    struct stat st;
    if (stat(path.c_str(), &st) != 0 || S_ISDIR(st.st_mode)) return false;
    if (size) *size = (int64_t)st.st_size;
    if (time) *time = (int64_t)st.st_mtime;
    return true;
}

SampleFolderScan scanSampleFolder(const std::string& dir) {
    SampleFolderScan scan;
    std::vector<std::string> names;
    if (dir.empty() || !listFolder(dir, false, names)) return scan;
    scan.ok = true;
    for (const std::string& n : names) {
        SampleFile f;
        f.path = joinPath(dir, n);
        f.name = baseName(n);
        if (!sampleFileStat(f.path, &f.size, &f.time)) continue;
        scan.loose.push_back(f);
    }
    for (const std::string& folder : listFolder(dir, true)) {
        SampleFolderScan::Kit kit;
        kit.name = folder;
        const std::string path = joinPath(dir, folder);
        for (const std::string& n : listFolder(path, false)) {
            SampleFile f;
            f.path = joinPath(path, n);
            f.name = folder + "/" + baseName(n);
            f.kit = folder;
            if (!sampleFileStat(f.path, &f.size, &f.time)) continue;
            kit.files.push_back(f);
        }
        scan.kits.push_back(kit);
    }
    return scan;
}

const char* sampleShortName(const char* name) {
    if (!name) return "";
    const char* p = name;
    for (const char* q = name; *q; ++q)
        if ((*q == '/' || *q == '\\') && q[1]) p = q + 1;
    const char* digits = p;
    while (*digits >= '0' && *digits <= '9') ++digits;
    if (digits != p && (*digits == '-' || *digits == '_' || *digits == ' ') && digits[1]) return digits + 1;
    return p;
}

std::vector<SampleRename> renamedRecords(const std::vector<SampleRename>& records, const std::string& from,
                                         const std::string& to) {
    std::vector<SampleRename> out;
    if (from.empty() || to.empty() || from == to) return records;
    for (SampleRename r : records) {
        if (r.to == from) r.to = to;               // whatever led to the old name leads to the new one
        if (r.from == r.to || r.from == to) continue;   // ...and the new name is nobody's old one now
        out.push_back(r);
    }
    SampleRename r;
    r.from = from;
    r.to = to;
    out.push_back(r);
    return out;
}

std::string sampleNamePrefix(const std::string& fileName) {
    const char* p = fileName.c_str();
    const char* s = sampleShortName(p);
    // sampleShortName skips a folder too; the prefix is only the number in the last part.
    const char* last = p;
    for (const char* q = p; *q; ++q)
        if ((*q == '/' || *q == '\\') && q[1]) last = q + 1;
    return s > last ? std::string(last, size_t(s - last)) : std::string();
}

SampleLibrary::SampleLibrary()
    : samples_(new std::shared_ptr<const SampleData>[kMaxSamples]),
      gone_(new std::atomic<bool>[kMaxSamples]),
      info_(new SampleInfo[kMaxSamples]),
      loose_(new std::atomic<int>[kMaxSamples]) {
    for (int i = 0; i < kMaxSamples; ++i) {
        gone_[(size_t)i].store(false, std::memory_order_relaxed);
        loose_[(size_t)i].store(-1, std::memory_order_relaxed);
    }
}

int SampleLibrary::looseAt(int slot) const {
    if (slot < 0 || slot >= looseCount_.load(std::memory_order_acquire)) return -1;
    return loose_[(size_t)slot].load(std::memory_order_acquire);
}

int SampleLibrary::slotOf(int index) const {
    if (index < 0) return -1;
    const int n = looseCount_.load(std::memory_order_acquire);
    for (int k = 0; k < n; ++k)
        if (loose_[(size_t)k].load(std::memory_order_acquire) == index) return k;
    return -1;
}

std::shared_ptr<const SampleData> SampleLibrary::at(int index) const {
    if (index < 0 || index >= count() || gone_[(size_t)index].load(std::memory_order_acquire)) return nullptr;
    return samples_[(size_t)index];
}

const SampleData* SampleLibrary::raw(int index) const {
    if (index < 0 || index >= count() || gone_[(size_t)index].load(std::memory_order_acquire)) return nullptr;
    return samples_[(size_t)index].get();
}

bool SampleLibrary::gone(int index) const {
    return index < 0 || index >= count() || gone_[(size_t)index].load(std::memory_order_acquire);
}

const SampleInfo& SampleLibrary::info(int index) const {
    if (index < 0 || index >= count()) return noInfo();
    return info_[(size_t)index];
}

int SampleLibrary::findLocked(const std::string& name) const {
    if (name.empty()) return -1;
    const int n = count();
    const std::string* want = &name;   // no copy: this runs while frames are drawn
    // A sample of that name first; then the rename records, a few links at most (they are kept
    // flat, so one is the rule).
    for (int hop = 0; hop < 8; ++hop) {
        for (int i = 0; i < n; ++i)
            if (!info_[(size_t)i].gone && info_[(size_t)i].name == *want) return i;
        const std::string* next = nullptr;
        for (const SampleRename& r : renames_) {
            if (r.from == *want && r.to != *want) {
                next = &r.to;
                break;
            }
        }
        if (!next) return -1;
        want = next;
    }
    return -1;
}

int SampleLibrary::find(const std::string& name) const {
    std::lock_guard<std::mutex> lock(mutex_);
    return findLocked(name);
}

bool SampleLibrary::kitCopy(int k, KitFolder* out) const {
    std::lock_guard<std::mutex> lock(mutex_);
    if (k < 0 || k >= (int)kits_.size()) return false;
    if (out) *out = kits_[(size_t)k];
    return true;
}

bool SampleLibrary::roomFor(int64_t frames, int channels) const {
    if (count() >= kMaxSamples || frames <= 0) return false;
    const size_t want = (size_t)frames * (size_t)(channels > 1 ? 2 : 1) * sizeof(float);
    return bytes_ + want <= kSampleMemoryBudget;
}

int SampleLibrary::append(std::shared_ptr<const SampleData> sample, const SampleInfo& in) {
    const int n = count();
    if (!sample || n >= kMaxSamples || bytes_ + sample->bytes() > kSampleMemoryBudget) {
        ++refused_;
        return -1;
    }
    bytes_ += sample->bytes();
    const bool loose = in.kit.empty() && !in.noSlot;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        info_[(size_t)n] = in;
        info_[(size_t)n].gone = false;
        samples_[(size_t)n] = std::move(sample);
        gone_[(size_t)n].store(false, std::memory_order_release);
        count_.store(n + 1, std::memory_order_release);
        if (loose) {
            const int k = looseCount_.load(std::memory_order_relaxed);
            loose_[(size_t)k].store(n, std::memory_order_release);
            looseCount_.store(k + 1, std::memory_order_release);
        }
    }
    ++revision_;
    return n;
}

int SampleLibrary::add(SampleData sample) {
    if (!prepareSample(sample)) return -1;
    SampleInfo info;
    info.name = sample.name;
    info.kit = sample.kit;
    return append(std::make_shared<const SampleData>(std::move(sample)), info);
}

int SampleLibrary::addPrepared(std::shared_ptr<const SampleData> sample, const SampleInfo& info) {
    if (!sample || sample->channels < 1 || sample->channels > 2 || sample->frameCount() < 1) return -1;
    return append(std::move(sample), info);
}

int SampleLibrary::loadFile(const std::string& path, const std::string& name, const std::string& kit, bool shipped,
                            bool noSlot) {
    SampleData s;
    if (!readSampleFile(path, s)) {
        ++skipped_;
        std::fprintf(stderr, "namireel: samples: cannot read %s (not a WAV file this build reads, or more than two channels)\n",
                     path.c_str());
        return -1;
    }
    s.name = name;
    s.kit = kit;
    if (!prepareSample(s)) {
        ++skipped_;
        return -1;
    }
    SampleInfo info;
    info.name = name;
    info.kit = kit;
    info.file = path;
    info.shipped = shipped;
    info.noSlot = noSlot;
    sampleFileStat(path, &info.fileSize, &info.fileTime);
    const int at = append(std::make_shared<const SampleData>(std::move(s)), info);
    if (at < 0) std::fprintf(stderr, "namireel: samples: no room for %s (the samples take %lu MB)\n", path.c_str(),
                             (unsigned long)(bytes_ >> 20));
    return at;
}

int SampleLibrary::loadFolder(const std::string& dir, bool shipped) {
    int added = 0;
    for (const std::string& name : listFolder(dir, false))
        if (loadFile(joinPath(dir, name), baseName(name), "", shipped) >= 0) ++added;
    return added;
}

int SampleLibrary::loadUnslotted(const std::string& dir, bool shipped) {
    int added = 0;
    const size_t slash = dir.find_last_of("/\\");
    const std::string folder = slash == std::string::npos ? dir : dir.substr(slash + 1);
    for (const std::string& name : listFolder(dir, false))
        if (loadFile(joinPath(dir, name), folder + "/" + baseName(name), "", shipped, true) >= 0) ++added;
    return added;
}

int SampleLibrary::loadKits(const std::string& dir, bool shipped) {
    int added = 0;
    for (const std::string& folder : listFolder(dir, true)) {
        const std::string path = joinPath(dir, folder);
        KitFolder kit;
        kit.name = folder;
        kit.shipped = shipped;
        for (const std::string& name : listFolder(path, false)) {
            if (kit.count >= kKitFiles) break;
            const int at = loadFile(joinPath(path, name), folder + "/" + baseName(name), folder, shipped);
            if (at < 0) continue;
            kit.members[kit.count++] = at;
        }
        if (kit.count == 0) continue;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            kits_.push_back(kit);
        }
        ++revision_;
        ++added;
    }
    return added;
}

int SampleLibrary::kitOf(int index) const {
    if (index < 0) return -1;
    for (size_t k = 0; k < kits_.size(); ++k)
        for (int p = 0; p < kits_[k].count; ++p)
            if (kits_[k].members[p] == index) return (int)k;
    return -1;
}

bool SampleLibrary::nameFree(const std::string& name, int except) const {
    if (name.empty()) return false;
    const std::string want = lower(name);
    const int n = count();
    for (int i = 0; i < n; ++i)
        if (i != except && !info_[(size_t)i].gone && lower(info_[(size_t)i].name) == want) return false;
    for (const SampleRename& r : renames_) {
        if (lower(r.from) != want) continue;
        // The name is someone's old one: free only for the sample it leads to now.
        if (except < 0) return false;
        std::lock_guard<std::mutex> lock(mutex_);
        if (findLocked(r.to) != except) return false;
    }
    return true;
}

bool SampleLibrary::rename(int index, const std::string& newName, const std::string& file) {
    if (index < 0 || index >= count() || info_[(size_t)index].gone || newName.empty()) return false;
    const std::string old = info_[(size_t)index].name;
    if (old == newName) return true;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        SampleInfo& in = info_[(size_t)index];
        in.name = newName;
        if (!file.empty()) {
            in.file = file;
            sampleFileStat(file, &in.fileSize, &in.fileTime);
        }
        renames_ = renamedRecords(renames_, old, newName);
    }
    ++revision_;
    return true;
}

bool SampleLibrary::remove(int index) {
    if (index < 0 || index >= count() || info_[(size_t)index].gone) return false;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        info_[(size_t)index].gone = true;
        gone_[(size_t)index].store(true, std::memory_order_release);
        for (KitFolder& k : kits_) {
            int to = 0;
            for (int p = 0; p < k.count; ++p)
                if (k.members[p] != index) k.members[to++] = k.members[p];
            k.count = to;
        }
        kits_.erase(std::remove_if(kits_.begin(), kits_.end(), [](const KitFolder& k) { return k.count == 0; }),
                    kits_.end());
    }
    if (samples_[(size_t)index]) goneBytes_ += samples_[(size_t)index]->bytes();
    ++revision_;
    return true;
}

void SampleLibrary::setRenames(const std::vector<SampleRename>& renames) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        renames_.clear();
        for (const SampleRename& r : renames)
            if (!r.from.empty() && !r.to.empty() && r.from != r.to) renames_.push_back(r);
    }
    ++revision_;
}

std::vector<SampleFile> SampleLibrary::filesUnder(const std::string& dir) const {
    std::vector<SampleFile> out;
    const int n = count();
    for (int i = 0; i < n; ++i) {
        const SampleInfo& in = info_[(size_t)i];
        if (in.gone || in.shipped || in.file.empty() || !under(in.file, dir)) continue;
        SampleFile f;
        f.path = in.file;
        f.name = in.name;
        f.kit = in.kit;
        f.size = in.fileSize;
        f.time = in.fileTime;
        out.push_back(f);
    }
    return out;
}

int SampleLibrary::applyScan(const std::string& dir, const SampleFolderScan& scan, const std::vector<ReadFile>& read) {
    if (!scan.ok) return 0;
    int changes = 0;
    // Every file the scan found, loose or in a kit.
    std::vector<const SampleFile*> found;
    for (const SampleFile& f : scan.loose) found.push_back(&f);
    for (const SampleFolderScan::Kit& k : scan.kits)
        for (size_t i = 0; i < k.files.size() && i < (size_t)kKitFiles; ++i) found.push_back(&k.files[i]);
    auto findFound = [&](const std::string& path) -> const SampleFile* {
        for (const SampleFile* f : found)
            if (samePath(f->path, path)) return f;
        return nullptr;
    };
    auto readOf = [&](const std::string& path) -> std::shared_ptr<const SampleData> {
        for (const ReadFile& r : read)
            if (samePath(r.path, path)) return r.sample;
        return nullptr;
    };
    auto indexOf = [&](const std::string& path) -> int {
        const int n = count();
        for (int i = 0; i < n; ++i)
            if (!info_[(size_t)i].gone && !info_[(size_t)i].shipped && samePath(info_[(size_t)i].file, path)) return i;
        return -1;
    };

    // What the library holds that the card no longer has, or has changed.
    const int before = count();
    for (int i = 0; i < before; ++i) {
        const SampleInfo& in = info_[(size_t)i];
        if (in.gone || in.shipped || in.file.empty() || !under(in.file, dir)) continue;
        const SampleFile* f = findFound(in.file);
        const bool changed = f && (f->size != in.fileSize || f->time != in.fileTime);
        if (f && !changed) continue;
        std::shared_ptr<const SampleData> fresh = changed ? readOf(in.file) : nullptr;
        if (changed && !fresh) continue;   // changed, but could not be read again: keep what there is
        const int slot = slotOf(i);
        remove(i);
        ++changes;
        if (!fresh) continue;
        SampleInfo info;
        info.name = f->name;
        info.kit = f->kit;
        info.file = f->path;
        info.fileSize = f->size;
        info.fileTime = f->time;
        // A loose file that changed keeps its slot: appended, then put back in its place.
        const int at = append(fresh, info);
        if (at >= 0 && slot >= 0 && info.kit.empty()) {
            std::lock_guard<std::mutex> lock(mutex_);
            const int last = looseCount_.load(std::memory_order_relaxed) - 1;
            if (last >= 0 && loose_[(size_t)last].load(std::memory_order_relaxed) == at) {
                loose_[(size_t)slot].store(at, std::memory_order_release);
                looseCount_.store(last, std::memory_order_release);
            }
        }
    }
    // New files.
    for (const SampleFile* f : found) {
        if (indexOf(f->path) >= 0) continue;
        std::shared_ptr<const SampleData> fresh = readOf(f->path);
        if (!fresh) continue;
        SampleInfo info;
        info.name = f->name;
        info.kit = f->kit;
        info.file = f->path;
        info.fileSize = f->size;
        info.fileTime = f->time;
        if (append(fresh, info) >= 0) ++changes;
    }
    // The player's kit folders, as the card has them now.
    std::vector<KitFolder> own;
    for (const SampleFolderScan::Kit& k : scan.kits) {
        KitFolder kit;
        kit.name = k.name;
        for (const SampleFile& f : k.files) {
            if (kit.count >= kKitFiles) break;
            const int at = indexOf(f.path);
            if (at >= 0) kit.members[kit.count++] = at;
        }
        if (kit.count > 0) own.push_back(kit);
    }
    {
        std::lock_guard<std::mutex> lock(mutex_);
        std::vector<KitFolder> next;
        for (const KitFolder& k : kits_)
            if (k.shipped) next.push_back(k);
        bool same = next.size() + own.size() == kits_.size();
        for (size_t i = 0; same && i < own.size(); ++i) {
            const KitFolder& a = kits_[next.size() + i];
            const KitFolder& b = own[i];
            same = a.name == b.name && a.count == b.count && std::equal(a.members, a.members + a.count, b.members);
        }
        if (!same) {
            next.insert(next.end(), own.begin(), own.end());
            kits_.swap(next);
            ++changes;
        }
    }
    if (changes > 0) ++revision_;
    return changes;
}

void SampleLibrary::clear() {
    const int n = count();
    count_.store(0, std::memory_order_release);
    looseCount_.store(0, std::memory_order_release);
    for (int i = 0; i < n; ++i) {
        samples_[(size_t)i].reset();
        info_[(size_t)i] = SampleInfo();
        gone_[(size_t)i].store(false, std::memory_order_release);
        loose_[(size_t)i].store(-1, std::memory_order_release);
    }
    bytes_ = goneBytes_ = 0;
    refused_ = skipped_ = 0;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        kits_.clear();
        renames_.clear();
    }
    ++revision_;
}

SampleLibrary& sampleLibrary() {
    static SampleLibrary library;
    return library;
}

}  // namespace nr
