// SPDX-License-Identifier: GPL-3.0-or-later
// A 16-bit stereo WAV file at kSampleRate, written a piece at a time, so a whole song can be
// put on storage without ever being held in memory. (Takes go through dr_wav in takes.cpp;
// they are written in one go.)
//
// The file is written as "<path>.tmp" and renamed into place by finish(), so a file with the
// real name is always a whole one. A writer that is destroyed without finish() removes what
// it had written.
#pragma once

#include <cstdint>
#include <cstdio>
#include <string>

namespace nr {

class WavWriter {
public:
    WavWriter() {}
    ~WavWriter() { abandon(); }
    WavWriter(const WavWriter&) = delete;
    WavWriter& operator=(const WavWriter&) = delete;

    // False when the file cannot be made. The folder must exist.
    bool open(const std::string& path);
    // Adds frames of interleaved stereo. False after any failure (a full card).
    bool write(const int16_t* interleaved, int64_t frames);
    // Writes the sizes into the header, pushes the file to storage, and gives it its name.
    bool finish();
    // Closes and removes the unfinished file.
    void abandon();

    bool isOpen() const { return file_ != nullptr; }
    int64_t frames() const { return frames_; }
    const std::string& path() const { return path_; }

private:
    std::FILE* file_ = nullptr;
    std::string path_;
    int64_t frames_ = 0;
    bool ok_ = false;
};

}  // namespace nr
