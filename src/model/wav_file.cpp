// SPDX-License-Identifier: GPL-3.0-or-later
#include "model/wav_file.h"

#include "core/types.h"
#include "model/fs.h"

namespace nr {

namespace {

constexpr int kHeaderBytes = 44;
constexpr int64_t kMaxFrames = (int64_t(0xFFFFFFFF) - kHeaderBytes) / 4;   // what a WAV header can count

void put16(unsigned char* p, uint32_t v) {
    p[0] = (unsigned char)(v & 0xFF);
    p[1] = (unsigned char)((v >> 8) & 0xFF);
}

void put32(unsigned char* p, uint32_t v) {
    put16(p, v & 0xFFFF);
    put16(p + 2, v >> 16);
}

// The canonical 44-byte header for `frames` frames of 16-bit stereo.
void fillHeader(unsigned char* h, int64_t frames) {
    const uint32_t dataBytes = uint32_t(frames * 4);
    const char tags[] = "RIFFWAVEfmt data";
    for (int i = 0; i < 4; ++i) {
        h[i] = (unsigned char)tags[i];
        h[8 + i] = (unsigned char)tags[4 + i];
        h[12 + i] = (unsigned char)tags[8 + i];
        h[36 + i] = (unsigned char)tags[12 + i];
    }
    put32(h + 4, dataBytes + kHeaderBytes - 8);
    put32(h + 16, 16);                         // the format block's size
    put16(h + 20, 1);                          // PCM
    put16(h + 22, 2);                          // channels
    put32(h + 24, uint32_t(kSampleRate));
    put32(h + 28, uint32_t(kSampleRate) * 4);  // bytes a second
    put16(h + 32, 4);                          // bytes a frame
    put16(h + 34, 16);                         // bits a sample
    put32(h + 40, dataBytes);
}

}  // namespace

bool WavWriter::open(const std::string& path) {
    abandon();
    path_ = path;
    frames_ = 0;
    file_ = std::fopen(fs::tempName(path).c_str(), "wb");
    if (!file_) return false;
    unsigned char header[kHeaderBytes];
    fillHeader(header, 0);
    ok_ = std::fwrite(header, 1, kHeaderBytes, file_) == size_t(kHeaderBytes);
    return ok_;
}

bool WavWriter::write(const int16_t* interleaved, int64_t frames) {
    if (!file_ || !ok_ || frames < 0 || frames_ + frames > kMaxFrames) return ok_ = false;
    if (frames == 0) return true;
    // Samples go out as the processor holds them: every machine this runs on is little-endian,
    // which is what a WAV file wants.
    ok_ = std::fwrite(interleaved, sizeof(int16_t) * 2, size_t(frames), file_) == size_t(frames);
    if (ok_) frames_ += frames;
    return ok_;
}

bool WavWriter::finish() {
    if (!file_) return false;
    unsigned char header[kHeaderBytes];
    fillHeader(header, frames_);
    bool ok = ok_ && std::fseek(file_, 0, SEEK_SET) == 0 && std::fwrite(header, 1, kHeaderBytes, file_) == size_t(kHeaderBytes);
    ok = ok && fs::syncToStorage(file_);
    ok = (std::fclose(file_) == 0) && ok;
    file_ = nullptr;
    ok_ = false;
    const std::string tmp = fs::tempName(path_);
    if (ok && fs::replaceFile(tmp, path_)) return true;
    std::remove(tmp.c_str());
    return false;
}

void WavWriter::abandon() {
    if (!file_) return;
    std::fclose(file_);
    file_ = nullptr;
    ok_ = false;
    std::remove(fs::tempName(path_).c_str());
}

}  // namespace nr
