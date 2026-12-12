// SPDX-License-Identifier: GPL-3.0-or-later
// Replaces the global operator new and delete for the app tests, so a test can count the heap
// allocations a frame makes. Only the thread that is counting is counted (AllocCount in
// harness.h), so a worker thread never disturbs the numbers.
#include <cstdlib>
#include <new>

#ifdef _WIN32
#include <malloc.h>
#endif

namespace nrtest {

thread_local long tlAllocs = 0;

namespace {

void* take(std::size_t size) {
    ++tlAllocs;
    void* p = std::malloc(size ? size : 1);
    if (!p) std::abort();
    return p;
}

void* takeAligned(std::size_t size, std::size_t align) {
    ++tlAllocs;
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

void operator delete(void* p) noexcept { std::free(p); }
void operator delete[](void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
void operator delete[](void* p, std::size_t) noexcept { std::free(p); }
void operator delete(void* p, const std::nothrow_t&) noexcept { std::free(p); }
void operator delete[](void* p, const std::nothrow_t&) noexcept { std::free(p); }
void operator delete(void* p, std::align_val_t) noexcept { nrtest::giveAligned(p); }
void operator delete[](void* p, std::align_val_t) noexcept { nrtest::giveAligned(p); }
void operator delete(void* p, std::size_t, std::align_val_t) noexcept { nrtest::giveAligned(p); }
void operator delete[](void* p, std::size_t, std::align_val_t) noexcept { nrtest::giveAligned(p); }
