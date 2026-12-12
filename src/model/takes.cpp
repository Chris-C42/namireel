// SPDX-License-Identifier: GPL-3.0-or-later
#include "model/takes.h"

#include <algorithm>
#include <cstdio>
#include <map>
#include <mutex>
#include <new>
#include <set>

#include "dr_wav.h"

#include "model/fs.h"
#include "model/take_files.h"

namespace nr {

namespace {

// Small deterministic noise source for dither.
struct Lcg {
    uint32_t s = 0x1234567u;
    float next() {   // -0.5..0.5
        s = s * 1664525u + 1013904223u;
        return float(s >> 8) * (1.f / 16777216.f) - 0.5f;
    }
};

// "a/b/" and "a/b" are the same folder.
std::string withoutTrailingSlash(std::string dir) {
    while (dir.size() > 1 && (dir[dir.size() - 1] == '/' || dir[dir.size() - 1] == '\\')) dir.erase(dir.size() - 1);
    return dir;
}

bool endsWith(const std::string& s, const char* tail) {
    const std::string t = tail;
    return s.size() >= t.size() && s.compare(s.size() - t.size(), t.size(), t) == 0;
}

size_t writeBytes(void* user, const void* data, size_t bytes) {
    return std::fwrite(data, 1, bytes, static_cast<std::FILE*>(user));
}

drwav_bool32 seekBytes(void* user, int offset, drwav_seek_origin origin) {
    const int whence = origin == DRWAV_SEEK_SET ? SEEK_SET : (origin == DRWAV_SEEK_CUR ? SEEK_CUR : SEEK_END);
    return std::fseek(static_cast<std::FILE*>(user), offset, whence) == 0 ? DRWAV_TRUE : DRWAV_FALSE;
}

// Writes a take to "<name>.tmp", pushes it to storage, then renames it into place, so a file
// with a take's name is always a whole take.
bool writeTake(const std::string& folder, const TakeData& take) {
    const std::string path = fs::join(folder, takeFileName(take.id));
    const std::string tmp = fs::tempName(path);
    std::FILE* f = std::fopen(tmp.c_str(), "wb");
    if (!f) return false;

    drwav_data_format fmt;
    fmt.container = drwav_container_riff;
    fmt.format = DR_WAVE_FORMAT_PCM;
    fmt.channels = 2;
    fmt.sampleRate = kSampleRate;
    fmt.bitsPerSample = 16;

    bool ok = false;
    drwav wav;
    if (drwav_init_write(&wav, &fmt, writeBytes, seekBytes, f, nullptr)) {
        const drwav_uint64 frames = (drwav_uint64)take.frames();
        ok = frames == 0 || drwav_write_pcm_frames(&wav, frames, take.pcm.data()) == frames;
        ok = (drwav_uninit(&wav) == DRWAV_SUCCESS) && ok;   // uninit writes the final sizes
    }
    ok = ok && fs::syncToStorage(f);
    ok = (std::fclose(f) == 0) && ok;
    if (!ok) {
        std::remove(tmp.c_str());
        return false;
    }
    if (fs::replaceFile(tmp, path)) return true;
    if (fs::exists(path)) std::remove(tmp.c_str());
    return false;
}

// Reads a WAV file as 16-bit stereo. Mono is copied to both sides; extra channels are
// dropped. The sample rate is taken as kSampleRate whatever the file says: these are the
// project's own files. Null when the file cannot be read.
TakePtr readTake(const std::string& path, TakeId id) {
    drwav wav;
    if (!drwav_init_file(&wav, path.c_str(), nullptr)) return nullptr;
    auto take = std::make_shared<TakeData>();
    take->id = id;
    const unsigned channels = wav.channels;
    bool ok = channels >= 1;
    try {
        // The header's frame count is only a hint for reserving; a damaged header must not
        // be able to ask for an absurd amount of memory.
        drwav_uint64 remaining = wav.totalPCMFrameCount;
        take->pcm.reserve((size_t)std::min<drwav_uint64>(remaining, (drwav_uint64)kTapeFrames) * 2);
        const drwav_uint64 chunk = 16384;
        std::vector<int16_t> buf;
        if (channels != 2) buf.resize((size_t)chunk * channels);
        while (ok && remaining > 0) {
            const drwav_uint64 want = std::min(chunk, remaining);
            const size_t have = take->pcm.size();
            take->pcm.resize(have + (size_t)want * 2);
            drwav_uint64 got;
            if (channels == 2) {
                got = drwav_read_pcm_frames_s16(&wav, want, take->pcm.data() + have);
            } else {
                got = drwav_read_pcm_frames_s16(&wav, want, buf.data());
                for (drwav_uint64 i = 0; i < got; ++i) {
                    take->pcm[have + (size_t)i * 2] = buf[(size_t)i * channels];
                    take->pcm[have + (size_t)i * 2 + 1] = buf[(size_t)i * channels + (channels > 1 ? 1 : 0)];
                }
            }
            take->pcm.resize(have + (size_t)got * 2);
            remaining -= got;
            if (got < want) break;   // the file is shorter than its header says
        }
    } catch (const std::bad_alloc&) {
        ok = false;
    }
    drwav_uninit(&wav);
    if (!ok) return nullptr;
    take->pcm.shrink_to_fit();
    return take;
}

}  // namespace

struct TakeStore::Impl {
    std::mutex fileMutex;            // one save or load at a time; taken before `mutex`
    mutable std::mutex mutex;        // guards everything below
    std::map<TakeId, TakePtr> takes;
    std::set<TakeId> onDisk;         // takes whose files are known to be in diskDir
    std::set<TakeId> unreadable;     // files in diskDir that load() could not read; never deleted
    std::string diskDir;
    TakeId next = 1;
};

TakeStore::TakeStore() : impl_(new Impl) {}
TakeStore::~TakeStore() {}

TakeId TakeStore::add(std::vector<int16_t>&& interleavedStereo) {
    auto take = std::make_shared<TakeData>();
    take->pcm = std::move(interleavedStereo);
    if (take->pcm.size() % 2) take->pcm.push_back(0);
    std::lock_guard<std::mutex> lock(impl_->mutex);
    take->id = impl_->next++;
    impl_->takes[take->id] = take;
    return take->id;
}

TakeId TakeStore::addFloat(const float* left, const float* right, int64_t frames) {
    if (!left || !right || frames < 0) frames = 0;
    std::vector<int16_t> pcm((size_t)frames * 2);
    Lcg noise;
    for (int64_t i = 0; i < frames; ++i) {
        const float in[2] = {left[i], right[i]};
        for (int c = 0; c < 2; ++c) {
            // Triangular dither of one step, then round and clip.
            float v = in[c] * 32767.f + noise.next() + noise.next();
            if (!(v == v)) v = 0.f;   // NaN in, silence out
            v = v < -32768.f ? -32768.f : (v > 32767.f ? 32767.f : v);
            pcm[(size_t)i * 2 + (size_t)c] = (int16_t)(v < 0.f ? v - 0.5f : v + 0.5f);
        }
    }
    return add(std::move(pcm));
}

TakePtr TakeStore::get(TakeId id) const {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    auto it = impl_->takes.find(id);
    return it == impl_->takes.end() ? nullptr : it->second;
}

void TakeStore::drop(TakeId id) {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    impl_->takes.erase(id);
}

bool TakeStore::contains(TakeId id) const {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    return impl_->takes.count(id) != 0;
}

std::vector<TakeId> TakeStore::ids() const {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    std::vector<TakeId> out;
    out.reserve(impl_->takes.size());
    for (const auto& kv : impl_->takes) out.push_back(kv.first);
    return out;
}

bool TakeStore::save(const std::string& dir, const std::vector<TakeId>* keep) {
    std::lock_guard<std::mutex> files(impl_->fileMutex);
    const std::string folder = takesDir(dir);
    if (!fs::makeDirs(folder)) return false;
    const std::string key = withoutTrailingSlash(dir);

    std::set<TakeId> wanted;
    if (keep) wanted.insert(keep->begin(), keep->end());

    // Decide what to write under the lock; write without it, so add() and get() on other
    // threads never wait for the disk.
    std::vector<TakePtr> candidates;
    std::set<TakeId> believedOnDisk, damaged;
    {
        std::lock_guard<std::mutex> lock(impl_->mutex);
        if (impl_->diskDir != key) {   // a different folder: nothing of ours is there yet
            impl_->diskDir = key;
            impl_->onDisk.clear();
            impl_->unreadable.clear();
        }
        believedOnDisk = impl_->onDisk;
        damaged = impl_->unreadable;
        for (const auto& kv : impl_->takes) {
            if (!keep || wanted.count(kv.first)) candidates.push_back(kv.second);
        }
    }

    bool ok = true;
    std::vector<TakeId> written;
    for (const TakePtr& take : candidates) {
        const bool there = believedOnDisk.count(take->id) != 0 &&
                           fs::isFile(fs::join(folder, takeFileName(take->id)));
        if (there) continue;
        if (writeTake(folder, *take)) written.push_back(take->id);
        else ok = false;
    }

    // Only when everything wanted is safely written: remove the files nothing refers to.
    std::vector<TakeId> removed;
    if (keep && ok) {
        std::vector<std::string> names;
        fs::listDir(folder, &names);
        for (const std::string& name : names) {
            TakeId id = 0;
            if (parseTakeFileName(name, &id)) {
                // A file that could not be read is left for the user to rescue.
                if (wanted.count(id) || damaged.count(id)) continue;
                if (fs::removeFile(fs::join(folder, name))) removed.push_back(id);
            } else if (endsWith(name, ".wav.tmp")) {
                fs::removeFile(fs::join(folder, name));   // left behind by an interrupted save
            }
        }
    }

    std::lock_guard<std::mutex> lock(impl_->mutex);
    if (impl_->diskDir == key) {
        // A take cleared or replaced in the meantime is simply written again next time.
        for (TakeId id : written) {
            if (impl_->takes.count(id)) impl_->onDisk.insert(id);
        }
        for (TakeId id : removed) impl_->onDisk.erase(id);
    }
    return ok;
}

bool TakeStore::load(const std::string& dir) {
    std::lock_guard<std::mutex> files(impl_->fileMutex);
    const std::string folder = takesDir(dir);

    std::map<TakeId, TakePtr> loaded;
    std::set<TakeId> unreadable;
    bool ok = true;
    TakeId top = 0;   // highest id any file claims, readable or not
    std::vector<std::string> names;
    if (fs::isDir(folder)) {   // no folder: a project with no takes yet
        if (!fs::listDir(folder, &names)) ok = false;
        for (const std::string& name : names) {
            TakeId id = 0;
            if (!parseTakeFileName(name, &id)) continue;
            top = std::max(top, id);
            TakePtr take = readTake(fs::join(folder, name), id);
            if (!take) {
                ok = false;
                unreadable.insert(id);
                continue;
            }
            loaded[id] = take;
        }
    }

    std::lock_guard<std::mutex> lock(impl_->mutex);
    impl_->takes.swap(loaded);
    impl_->unreadable.swap(unreadable);
    impl_->onDisk.clear();
    for (const auto& kv : impl_->takes) impl_->onDisk.insert(kv.first);
    // New takes are numbered after every file found, so an unreadable file is never
    // overwritten by an unrelated take.
    impl_->next = top + 1;
    impl_->diskDir = withoutTrailingSlash(dir);
    return ok;
}

void TakeStore::folderMoved(const std::string& fromDir, const std::string& toDir) {
    std::lock_guard<std::mutex> files(impl_->fileMutex);
    std::lock_guard<std::mutex> lock(impl_->mutex);
    if (impl_->diskDir == withoutTrailingSlash(fromDir)) impl_->diskDir = withoutTrailingSlash(toDir);
}

void TakeStore::clear() {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    impl_->takes.clear();
    impl_->onDisk.clear();
    impl_->unreadable.clear();
    impl_->diskDir.clear();
    impl_->next = 1;
}

}  // namespace nr
