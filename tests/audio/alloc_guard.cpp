// SPDX-License-Identifier: GPL-3.0-or-later
// Replaces the global operator new and delete for the whole test program, so a test can prove
// that the audio thread never allocates or frees. A thread marks itself with tlAudioThread
// while it calls AudioEngine::render(); every new or delete seen with the mark set is counted.
// The engine's own render threads cannot be marked from outside, so gWatchEveryThread counts on
// every thread while it is set: a test sets it only while nothing but render() is running.
#include <atomic>
#include <cstdlib>
#include <new>

#ifdef _WIN32
#include <malloc.h>
#endif

namespace nrtest {

thread_local bool tlAudioThread = false;
std::atomic<bool> gWatchEveryThread{false};
std::atomic<long> gAudioAllocs{0};
std::atomic<long> gAudioFrees{0};

namespace {

inline bool watched() { return tlAudioThread || gWatchEveryThread.load(std::memory_order_relaxed); }

void* take(std::size_t size) {
    if (watched()) gAudioAllocs.fetch_add(1, std::memory_order_relaxed);
    void* p = std::malloc(size ? size : 1);
    if (!p) std::abort();
    return p;
}

void give(void* p) {
    if (!p) return;
    if (watched()) gAudioFrees.fetch_add(1, std::memory_order_relaxed);
    std::free(p);
}

void* takeAligned(std::size_t size, std::size_t align) {
    if (watched()) gAudioAllocs.fetch_add(1, std::memory_order_relaxed);
    if (align < sizeof(void*)) align = sizeof(void*);
    void* p = nullptr;
#ifdef _WIN32
    p = _aligned_malloc(size ? size : 1, align);
    if (!p) std::abort();
#else
    if (posix_memalign(&p, align, size ? size : 1) != 0) std::abort();
#endif
    return p;
}

void giveAligned(void* p) {
    if (!p) return;
    if (watched()) gAudioFrees.fetch_add(1, std::memory_order_relaxed);
#ifdef _WIN32
    _aligned_free(p);
#else
    std::free(p);
#endif
}

}  // namespace
}  // namespace nrtest

void* operator new(std::size_t size) { return nrtest::take(size); }
void* operator new[](std::size_t size) { return nrtest::take(size); }
void* operator new(std::size_t size, const std::nothrow_t&) noexcept { return nrtest::take(size); }
void* operator new[](std::size_t size, const std::nothrow_t&) noexcept { return nrtest::take(size); }
void* operator new(std::size_t size, std::align_val_t align) { return nrtest::takeAligned(size, (std::size_t)align); }
void* operator new[](std::size_t size, std::align_val_t align) { return nrtest::takeAligned(size, (std::size_t)align); }

void operator delete(void* p) noexcept { nrtest::give(p); }
void operator delete[](void* p) noexcept { nrtest::give(p); }
void operator delete(void* p, std::size_t) noexcept { nrtest::give(p); }
void operator delete[](void* p, std::size_t) noexcept { nrtest::give(p); }
void operator delete(void* p, const std::nothrow_t&) noexcept { nrtest::give(p); }
void operator delete[](void* p, const std::nothrow_t&) noexcept { nrtest::give(p); }
void operator delete(void* p, std::align_val_t) noexcept { nrtest::giveAligned(p); }
void operator delete[](void* p, std::align_val_t) noexcept { nrtest::giveAligned(p); }
void operator delete(void* p, std::size_t, std::align_val_t) noexcept { nrtest::giveAligned(p); }
void operator delete[](void* p, std::size_t, std::align_val_t) noexcept { nrtest::giveAligned(p); }
