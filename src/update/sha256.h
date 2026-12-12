// SPDX-License-Identifier: GPL-3.0-or-later
// SHA-256 (FIPS 180-4), for checking a download and the files of an unpacked version against
// what the release says they are.
#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string>

namespace nr {
namespace upd {

class Sha256 {
public:
    Sha256();
    void add(const void* data, size_t bytes);
    // 64 lower-case hex digits. The object is spent afterwards.
    std::string hex();

private:
    void block(const uint8_t* p);
    uint32_t h_[8];
    uint8_t buf_[64];
    size_t used_ = 0;
    uint64_t total_ = 0;
};

std::string sha256Hex(const std::string& data);

// The file's SHA-256, or "" when it cannot be read (or `cancel` turned true). `bytes`, when
// given, gets its length.
std::string sha256File(const std::string& path, int64_t* bytes = nullptr, const std::atomic<bool>* cancel = nullptr);

}  // namespace upd
}  // namespace nr
