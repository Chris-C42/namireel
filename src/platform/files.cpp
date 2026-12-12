// SPDX-License-Identifier: GPL-3.0-or-later
#include "platform/files.h"

#include <cmath>
#include <cstdlib>
#include <cstring>

#include <SDL.h>

#define STBI_WRITE_NO_STDIO
#include "stb_image_write.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <direct.h>
#else
#include <cerrno>
#include <sys/stat.h>
#include <sys/types.h>
#endif

namespace nr {
namespace plat {

#ifdef _WIN32
static std::wstring widen(const std::string& s) {
    if (s.empty()) return std::wstring();
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), int(s.size()), nullptr, 0);
    std::wstring w(size_t(n > 0 ? n : 0), L'\0');
    if (n > 0) MultiByteToWideChar(CP_UTF8, 0, s.c_str(), int(s.size()), &w[0], n);
    return w;
}
static std::string narrow(const wchar_t* w) {
    if (!w || !*w) return std::string();
    int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
    std::string s(size_t(n > 1 ? n - 1 : 0), '\0');
    if (n > 1) WideCharToMultiByte(CP_UTF8, 0, w, -1, &s[0], n, nullptr, nullptr);
    return s;
}
static bool isSep(char c) { return c == '/' || c == '\\'; }
#else
static bool isSep(char c) { return c == '/'; }
#endif

std::string homeDir() {
#ifdef _WIN32
    wchar_t w[1024];
    DWORD n = GetEnvironmentVariableW(L"USERPROFILE", w, 1024);
    std::string home = (n > 0 && n < 1024) ? narrow(w) : std::string();
#else
    const char* h = std::getenv("HOME");
    std::string home = h ? h : "";
#endif
    return home.empty() ? std::string(".") : home;
}

std::string exeDir() {
    std::string dir = ".";
    if (char* base = SDL_GetBasePath()) {
        dir = base;
        SDL_free(base);
        while (dir.size() > 1 && isSep(dir.back())) dir.pop_back();
    }
    return dir;
}

std::string joinPath(const std::string& a, const std::string& b) {
    if (a.empty()) return b;
    if (b.empty()) return a;
    if (isSep(a.back())) return a + b;
    return a + "/" + b;
}

std::string parentDir(const std::string& path) {
    size_t end = path.size();
    while (end > 0 && !isSep(path[end - 1])) --end;   // drop the file name
    while (end > 1 && isSep(path[end - 1])) --end;    // and the separator, but keep a root "/"
    return path.substr(0, end);
}

static bool dirExists(const std::string& path) {
#ifdef _WIN32
    DWORD attr = GetFileAttributesW(widen(path).c_str());
    return attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY) != 0;
#else
    struct stat st;
    return stat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
#endif
}

static bool makeOneDir(const std::string& path) {
#ifdef _WIN32
    if (_wmkdir(widen(path).c_str()) == 0) return true;
#else
    if (mkdir(path.c_str(), 0777) == 0) return true;
#endif
    return dirExists(path);
}

bool makeDirs(const std::string& path) {
    if (path.empty()) return false;
    if (dirExists(path)) return true;
    // Make each prefix that ends at a separator, then the whole path.
    for (size_t i = 1; i < path.size(); ++i) {
        if (!isSep(path[i]) || isSep(path[i - 1])) continue;
        std::string part = path.substr(0, i);
#ifdef _WIN32
        if (part.size() == 2 && part[1] == ':') continue;   // "C:"
#endif
        if (!dirExists(part) && !makeOneDir(part)) return false;
    }
    return makeOneDir(path);
}

bool readFile(const std::string& path, std::vector<uint8_t>& out) {
    out.clear();
    SDL_RWops* rw = SDL_RWFromFile(path.c_str(), "rb");
    if (!rw) return false;
    Sint64 size = SDL_RWsize(rw);
    bool ok = size >= 0;
    if (ok) {
        out.resize(size_t(size));
        size_t got = 0;
        while (got < out.size()) {
            size_t n = SDL_RWread(rw, out.data() + got, 1, out.size() - got);
            if (n == 0) break;
            got += n;
        }
        ok = got == out.size();
    }
    SDL_RWclose(rw);
    if (!ok) out.clear();
    return ok;
}

bool writeFile(const std::string& path, const void* data, size_t size) {
    SDL_RWops* rw = SDL_RWFromFile(path.c_str(), "wb");
    if (!rw) return false;
    bool ok = size == 0 || SDL_RWwrite(rw, data, 1, size) == size;
    if (SDL_RWclose(rw) != 0) ok = false;
    return ok;
}

static void appendToVector(void* context, void* data, int size) {
    std::vector<uint8_t>* v = static_cast<std::vector<uint8_t>*>(context);
    const uint8_t* p = static_cast<const uint8_t*>(data);
    v->insert(v->end(), p, p + size);
}

bool writePng(const std::string& path, const uint8_t* rgb, int w, int h) {
    std::vector<uint8_t> png;
    png.reserve(size_t(w) * size_t(h) / 2);
    if (!stbi_write_png_to_func(appendToVector, &png, w, h, 3, rgb, w * 3)) return false;
    return writeFile(path, png.data(), png.size());
}

// --- WAV ---

static void put16(uint8_t* p, uint32_t v) { p[0] = uint8_t(v); p[1] = uint8_t(v >> 8); }
static void put32(uint8_t* p, uint32_t v) {
    p[0] = uint8_t(v); p[1] = uint8_t(v >> 8); p[2] = uint8_t(v >> 16); p[3] = uint8_t(v >> 24);
}

void WavWriter::writeHeader() {
    uint8_t h[44];
    const uint32_t blockAlign = uint32_t(channels_) * 2u;
    std::memcpy(h, "RIFF", 4);
    put32(h + 4, 36u + dataBytes_);
    std::memcpy(h + 8, "WAVEfmt ", 8);
    put32(h + 16, 16);                                   // fmt chunk size
    put16(h + 20, 1);                                    // PCM
    put16(h + 22, uint32_t(channels_));
    put32(h + 24, uint32_t(sampleRate_));
    put32(h + 28, uint32_t(sampleRate_) * blockAlign);   // bytes per second
    put16(h + 32, blockAlign);
    put16(h + 34, 16);                                   // bits per sample
    std::memcpy(h + 36, "data", 4);
    put32(h + 40, dataBytes_);
    if (SDL_RWwrite(rw_, h, 1, sizeof(h)) != sizeof(h)) ok_ = false;
}

bool WavWriter::open(const std::string& path, int sampleRate, int channels) {
    close();
    rw_ = SDL_RWFromFile(path.c_str(), "wb");
    if (!rw_) return false;
    sampleRate_ = sampleRate;
    channels_ = channels;
    dataBytes_ = 0;
    ok_ = true;
    writeHeader();
    return ok_;
}

bool WavWriter::append(const float* interleaved, int frames) {
    if (!rw_ || frames <= 0) return ok_ && rw_ != nullptr;
    const size_t count = size_t(frames) * size_t(channels_);
    scratch_.resize(count * 2);
    for (size_t i = 0; i < count; ++i) {
        float v = interleaved[i];
        if (!(v > -1.f)) v = -1.f;    // also catches NaN
        if (v > 1.f) v = 1.f;
        const int s = int(std::lrintf(v * 32767.f));
        put16(&scratch_[i * 2], uint32_t(s) & 0xFFFFu);
    }
    if (SDL_RWwrite(rw_, scratch_.data(), 1, scratch_.size()) != scratch_.size()) ok_ = false;
    dataBytes_ += uint32_t(scratch_.size());
    return ok_;
}

bool WavWriter::close() {
    if (!rw_) return ok_;
    if (SDL_RWseek(rw_, 0, RW_SEEK_SET) < 0) ok_ = false;
    else writeHeader();
    if (SDL_RWclose(rw_) != 0) ok_ = false;
    rw_ = nullptr;
    return ok_;
}

}  // namespace plat
}  // namespace nr
