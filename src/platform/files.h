// SPDX-License-Identifier: GPL-3.0-or-later
// File locations and the few kinds of file the platform layer writes itself.
// Every path is UTF-8, on Windows too.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

struct SDL_RWops;

namespace nr {
namespace plat {

std::string homeDir();   // the user's home folder, or "." when it cannot be found
std::string exeDir();    // the folder holding the executable, without a trailing separator
std::string joinPath(const std::string& a, const std::string& b);
std::string parentDir(const std::string& path);   // "" when the path has no folder part

// Creates the folder and any missing parents. True when it exists afterwards.
bool makeDirs(const std::string& path);

bool readFile(const std::string& path, std::vector<uint8_t>& out);
bool writeFile(const std::string& path, const void* data, size_t size);

// rgb: w * h * 3 bytes, top row first.
bool writePng(const std::string& path, const uint8_t* rgb, int w, int h);

// 16-bit PCM WAV, written as it arrives. The sizes in the header are filled in by close().
class WavWriter {
public:
    WavWriter() {}
    ~WavWriter() { close(); }
    WavWriter(const WavWriter&) = delete;
    WavWriter& operator=(const WavWriter&) = delete;

    bool open(const std::string& path, int sampleRate, int channels);
    bool isOpen() const { return rw_ != nullptr; }
    // interleaved: frames * channels floats; values beyond -1..1 are clipped.
    bool append(const float* interleaved, int frames);
    bool close();

private:
    void writeHeader();

    SDL_RWops* rw_ = nullptr;
    int sampleRate_ = 0;
    int channels_ = 0;
    uint32_t dataBytes_ = 0;
    bool ok_ = true;
    std::vector<uint8_t> scratch_;
};

}  // namespace plat
}  // namespace nr
