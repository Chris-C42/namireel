// SPDX-License-Identifier: GPL-3.0-or-later
// Recorded audio. A take is written once and never changed; regions point into it.
//
// For now every take is held in memory. Later (PLAN.md M4) takes stream from storage; code that
// plays takes should go through TakeData's accessors so that change stays local.
#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "model/project.h"

namespace nr {

// 16-bit interleaved stereo at kSampleRate. Immutable after creation.
struct TakeData {
    TakeId id = 0;
    std::vector<int16_t> pcm;                      // L R L R ...
    int64_t frames() const { return (int64_t)(pcm.size() / 2); }
};

using TakePtr = std::shared_ptr<const TakeData>;

// Owns the takes of one project. Use from the UI and worker threads, not the audio thread:
// the audio thread reads TakePtrs held by its snapshot.
class TakeStore {
public:
    TakeStore();
    ~TakeStore();

    // Adds a take from interleaved stereo samples and returns its id. Thread-safe.
    TakeId add(std::vector<int16_t>&& interleavedStereo);
    // Same, from float samples in -1..1 (dithered to 16 bits).
    TakeId addFloat(const float* left, const float* right, int64_t frames);

    TakePtr get(TakeId id) const;                  // nullptr when unknown
    bool contains(TakeId id) const;
    // Forgets a take that no arrangement refers to, now or in the history (a take made for a
    // moment and replaced: app/take_recorder.h). Whoever still holds its TakePtr keeps the
    // audio until they let go. Its file, if one was written, goes at the next save. Thread-safe.
    void drop(TakeId id);
    std::vector<TakeId> ids() const;

    // Files: <dir>/takes/<id as 6 digits>.wav. save() writes takes not yet on disk and, when
    // `keep` is given, deletes files of takes not listed in it. load() reads every file there.
    bool save(const std::string& dir, const std::vector<TakeId>* keep = nullptr);
    bool load(const std::string& dir);
    // The project folder was renamed with its take files in it: what is known to be on disk
    // in `fromDir` is now known to be in `toDir`, so the next save does not write it all again.
    void folderMoved(const std::string& fromDir, const std::string& toDir);
    void clear();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace nr
