// SPDX-License-Identifier: GPL-3.0-or-later
// Writing the song out as WAV files (48 kHz, 16-bit stereo): the stereo mix, and when asked
// one more file for each track that is heard, that track alone.
//
// The mix is exactly what the tape plays from the first frame of the range: every track
// through its effects, strip, and sends, the master, and the machine. It is rendered and
// written a quarter of a second at a time, so a whole tape never has to fit in memory.
//
// The range, set by whoever makes the plan:
//   - the loop when it is on: exactly the loop, so the file loops as the tape does;
//   - otherwise from the start of the tape to the end of its last piece, and on from there
//     until what is still ringing (an echo, a reverb, a long release) has died away, ten
//     seconds at the most. The last quarter second is faded, so the file never ends on a step.
// Every file of one export has the same length, so the tracks line up with the mix.
//
// A track's file is the tape with only that track heard: it goes through the sends, the
// master, and the machine like the mix, so it is what soloing the track sounds like. Tracks
// that are muted (or left out by another track's solo) are not written.
//
// Everything an export needs from the project and its takes is gathered when it is made, on
// the thread that makes it, so the tape can be changed, or another opened, while it runs.
// After that one thread at a time calls step(); progress(), finished(), and cancel() are for
// any thread.
#pragma once

#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "audio/tape_render.h"
#include "model/wav_file.h"

namespace nr {

class TapeExport {
public:
    struct Plan {
        Project project;          // a copy of the project, its loop already switched off
        std::string folder;       // where the files go; it must exist
        std::string name;         // "<name>.wav" for the mix, "<name> track 3.wav" for a track
        bool tracksToo = false;
        int64_t from = 0;         // the first tape frame
        int64_t to = 0;           // one past the last frame of what is on the tape
        bool tail = true;         // run on past `to` until the sound has died away
    };
    static constexpr int64_t kChunk = kSampleRate / 4;
    static constexpr int64_t kMaxTail = 10 * int64_t(kSampleRate);

    TapeExport(const Plan& plan, const TakeStore& takes, const ModuleRegistry& registry);
    ~TapeExport();
    TapeExport(const TapeExport&) = delete;
    TapeExport& operator=(const TapeExport&) = delete;

    // Renders and writes about `frames` more frames of sound. False once there is no more to
    // do: it finished, failed, or was cancelled.
    bool step(int64_t frames);
    // Stops at the next chunk and removes the file being written.
    void cancel() { cancel_.store(true); }

    float progress() const { return float(permille_.load()) / 1000.f; }
    bool finished() const { return finished_.load(); }   // step() has returned false
    bool ok() const { return finished() && error_.empty() && !cancel_.load(); }
    // Read these only after finished().
    const std::string& error() const { return error_; }
    const std::vector<std::string>& files() const { return files_; }   // full paths, the mix first
    int64_t frames() const { return total_; }                          // the length of each file
    const std::string& name() const { return plan_.name; }

private:
    bool beginPass();
    bool chunk();
    void fail(const std::string& why);

    Plan plan_;
    const ModuleRegistry& registry_;
    std::vector<int> passes_;            // -1 the mix, else a track
    std::vector<SnapshotPtr> snaps_;     // what each pass renders, with its takes
    size_t pass_ = 0;
    std::unique_ptr<MixPass> render_;
    WavWriter writer_;
    int64_t written_ = 0;                // frames of the pass in hand
    int64_t total_ = 0;                  // the mix's length, once its tail has ended
    float quiet_ = 0.f;                  // a chunk whose peak is under this ends the tail
    uint32_t noise_ = 0x9e3779b9u;       // the dither's state
    std::vector<float> mix_;
    std::vector<int16_t> pcm_;
    std::string error_;
    std::vector<std::string> files_;
    std::atomic<bool> cancel_{false}, finished_{false};
    std::atomic<int> permille_{0};
};

}  // namespace nr
