// SPDX-License-Identifier: GPL-3.0-or-later
// What a held chord costs on each synth (Tide, Halyard, Drift), timed as the other benchmarks
// are: nanoseconds per 64-frame block, best of five, and the share of real time. Asserts only
// that each is faster than real time, since a busy build machine can slow any run.
//
// Also: chords struck one after another faster than their release tails die take voices from
// the tails without a click. (That no chord has more than seven notes, so one always fits in
// the synths' eight voices, is checked in tests/model/test_chord_play.cpp.)
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <vector>

#include "doctest.h"
#include "dsp/denormal.h"
#include "engines/inst/drift.h"
#include "engines/inst/halyard.h"
#include "engines/poly_synth.h"
#include "engines/tide.h"
#include "inst_test_util.h"

using namespace nr;
using namespace nrtest;

namespace {

constexpr double kBlockNs = 1e9 * (double)kBlock / (double)kSampleRate;  // 1.333 ms

template <typename F>
double nsPerBlock(F&& block, int blocks) {
    for (int i = 0; i < blocks / 4; ++i) block();  // warm up
    double best = 1e30;
    for (int run = 0; run < 5; ++run) {
        const auto t0 = std::chrono::steady_clock::now();
        for (int i = 0; i < blocks; ++i) block();
        const auto t1 = std::chrono::steady_clock::now();
        const double ns = (double)std::chrono::duration_cast<std::chrono::nanoseconds>(t1 - t0).count() / (double)blocks;
        if (ns < best) best = ns;
    }
    return best;
}

// Cmaj9 in root position: five notes.
const int kFive[5] = {60, 64, 67, 71, 74};

double chordNs(Instrument& inst, int notes, float* sink) {
    float l[kBlock], r[kBlock];
    HostClock clock;
    for (int i = 0; i < notes; ++i) inst.noteOn(kFive[i], 0.8f);
    float sum = 0.f;
    const double ns = nsPerBlock(
        [&] {
            inst.render(l, r, kBlock, clock);
            sum += l[5] + r[40];
        },
        10000);
    LiveState live;
    inst.publish(live);
    CHECK(live.voices == notes);   // every voice still sounding at the end
    *sink += sum;
    return ns;
}

void report(const char* what, double ns, double oneNs) {
    std::printf("%-50s %8.0f ns/block  %6.3f%% of real time", what, ns, 100.0 * ns / kBlockNs);
    if (oneNs > 0.0) std::printf("  (%.2fx one voice)", ns / oneNs);
    std::printf("\n");
    CHECK(ns > 0.0);
    CHECK(ns < kBlockNs);
}

}  // namespace

TEST_CASE("benchmark: a held five-note chord on Tide, Halyard, and Drift") {
    enableFlushToZero();
    loadBundledSamples();
    float sink = 0.f;
    std::printf("\n-- a held chord (Cmaj9, five notes), %d-frame blocks, best of 5 --\n", kBlock);
    {
        Tide one, five;
        const double a = chordNs(one, 1, &sink), b = chordNs(five, 5, &sink);
        report("Tide, one note (defaults)", a, 0.0);
        report("Tide, five-note chord (defaults)", b, a);
    }
    for (int worst = 0; worst < 2; ++worst) {
        Halyard one, five;
        for (Halyard* h : {&one, &five}) {
            if (worst) {
                h->setParam(Halyard::kStrings, 0.5f);
                h->setParam(Halyard::kDrive, 0.5f);
                h->setParam(Halyard::kBody, 1.f);
            }
            h->setParam(Halyard::kDecay, 1.f);   // keep ringing through the timing
        }
        const double a = chordNs(one, 1, &sink), b = chordNs(five, 5, &sink);
        report(worst ? "Halyard, one note (two strings, drive, body)" : "Halyard, one note (defaults)", a, 0.0);
        report(worst ? "Halyard, five-note chord (two strings, drive, body)" : "Halyard, five-note chord (defaults)", b,
               a);
    }
    {
        Drift one, five;
        for (Drift* d : {&one, &five}) {
            d->setParam(Drift::kSample, stepValue(0, 32));
            d->setParam(Drift::kLoop, 0.5f);   // the tine looping: it sounds as long as it is held
        }
        const double a = chordNs(one, 1, &sink), b = chordNs(five, 5, &sink);
        report("Drift, one note (tine, looping)", a, 0.0);
        report("Drift, five-note chord (tine, looping)", b, a);
    }
    std::printf("\n");
    CHECK(sink == sink);
}

TEST_CASE("chords and voices: quick changes of big chords steal without a click") {
    enableFlushToZero();
    // Two seven-note chords swapped every 150 ms on Tide with an eight-second release: each
    // change has seven tails still sounding and seven new notes, so most voices are stolen.
    const int a[7] = {60, 64, 67, 69, 70, 71, 74};
    const int b[7] = {62, 65, 69, 71, 72, 73, 76};
    Tide steady, changing;
    for (Tide* t : {&steady, &changing}) {
        t->setParam(kAmpRelease, 1.f);
        t->setParam(kAmpAttack, 0.f);
    }
    for (int n : a) steady.noteOn(n, 0.8f);
    const int blocks = 48000 * 3 / kBlock;
    const int every = 7200 / kBlock;   // 150 ms
    std::vector<float> outSteady, outChanging;
    float l[kBlock], r[kBlock];
    HostClock clock;
    int mostVoices = 0;
    for (int k = 0; k < blocks; ++k) {
        if (k % every == 0) {
            const int* off = (k / every) % 2 ? a : b;
            const int* on = (k / every) % 2 ? b : a;
            if (k > 0)
                for (int i = 0; i < 7; ++i) changing.noteOff(off[i]);
            for (int i = 0; i < 7; ++i) changing.noteOn(on[i], 0.8f);
        }
        steady.render(l, r, kBlock, clock);
        outSteady.insert(outSteady.end(), l, l + kBlock);
        changing.render(l, r, kBlock, clock);
        outChanging.insert(outChanging.end(), l, l + kBlock);
        LiveState live;
        changing.publish(live);
        mostVoices = std::max(mostVoices, int(live.voices));
    }
    CHECK(mostVoices <= kSynthVoices);
    // A click is a jump between neighbouring samples far beyond what the held chord's own
    // waveform makes. (The first 150 ms are the same in both and are left out.)
    const float held = maxStep(outSteady, (size_t)every * kBlock, outSteady.size());
    const float swapped = maxStep(outChanging, (size_t)every * kBlock, outChanging.size());
    size_t where = 0;
    for (size_t i = (size_t)every * kBlock + 1; i < outChanging.size(); ++i)
        if (std::fabs(outChanging[i] - outChanging[i - 1]) >= swapped) where = i;
    // The same chord struck from silence: what an onset looks like with no voice stolen.
    Tide fresh;
    fresh.setParam(kAmpRelease, 1.f);
    fresh.setParam(kAmpAttack, 0.f);
    std::vector<float> outFresh;
    for (int i = 0; i < 7; ++i) fresh.noteOn(b[i], 0.8f);
    for (int k = 0; k < every; ++k) {
        fresh.render(l, r, kBlock, clock);
        outFresh.insert(outFresh.end(), l, l + kBlock);
    }
    const float onset = maxStep(outFresh, 0, outFresh.size());
    // Right at each change, where a stolen voice is given its new note: the first 32 frames.
    float atChange = 0.f;
    for (size_t at = (size_t)every * kBlock; at + 32 < outChanging.size(); at += (size_t)every * kBlock)
        atChange = std::max(atChange, maxStep(outChanging, at > 0 ? at - 1 : 0, at + 32));
    std::printf("[voices] seven-note chords swapped every 150 ms: at most %d voices; largest sample step %.3f, "
                "%zu frames into a change, and %.3f in the 32 frames from it (a held chord: %.3f; the chord struck "
                "from silence: %.3f)\n",
                mostVoices, (double)swapped, where % (size_t)(every * kBlock), (double)atChange, (double)held,
                (double)onset);
    // A stolen voice changes note without a jump: no bigger step than the held chord makes ...
    CHECK(atChange < held * 1.6f + 0.02f);
    // ... and the attacks that follow are no sharper than the same chord struck from silence,
    // allowing for the tails still sounding under them.
    CHECK(swapped < onset * 1.6f);
}
