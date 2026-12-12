// SPDX-License-Identifier: GPL-3.0-or-later
#include "dsp/denormal.h"

#include <cstdint>

#if defined(__SSE__) || defined(_M_X64) || (defined(_M_IX86_FP) && _M_IX86_FP >= 1)
#include <xmmintrin.h>
#define NR_DENORMAL_SSE 1
#endif

namespace nr {

bool enableFlushToZero() {
#if defined(NR_DENORMAL_SSE)
    // MXCSR bit 15 is flush-to-zero (results), bit 6 is denormals-are-zero (operands).
    _mm_setcsr(_mm_getcsr() | 0x8040u);
    return true;
#elif defined(__aarch64__)
    // FPCR bit 24 (FZ) flushes both denormal results and operands.
    uint64_t fpcr;
    __asm__ __volatile__("mrs %0, fpcr" : "=r"(fpcr));
    fpcr |= (uint64_t(1) << 24);
    __asm__ __volatile__("msr fpcr, %0" : : "r"(fpcr));
    return true;
#else
    return false;
#endif
}

uint32_t floatMode() {
#if defined(NR_DENORMAL_SSE)
    return (uint32_t)_mm_getcsr();
#elif defined(__aarch64__)
    uint64_t fpcr;
    __asm__ __volatile__("mrs %0, fpcr" : "=r"(fpcr));
    return (uint32_t)fpcr;
#else
    return 0;
#endif
}

void setFloatMode(uint32_t mode) {
#if defined(NR_DENORMAL_SSE)
    // Bits 0 to 5 are the sticky exception flags: a thread keeps its own.
    _mm_setcsr((mode & ~0x3fu) | (_mm_getcsr() & 0x3fu));
#elif defined(__aarch64__)
    const uint64_t fpcr = mode;
    __asm__ __volatile__("msr fpcr, %0" : : "r"(fpcr));
#else
    (void)mode;
#endif
}

}  // namespace nr
