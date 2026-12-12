// SPDX-License-Identifier: GPL-3.0-or-later
// Old tapes keep their sound: renders on the two first machines (nami.clean and nami.pocket),
// a print, and a bounce, checked bit for bit against hashes taken before more machines were
// added. Anything that changes a single sample of these changes a hash.
//
// The hashes are those of the Linux x86-64 build the tests run on. Another C library may round
// a sine in the cassette's wobble differently, so elsewhere the test only prints them.
#include <cinttypes>
#include <cstdio>
#include <cstring>
#include <vector>

#include "doctest.h"

#include "audio/engine.h"
#include "audio/tape_render.h"
#include "fakes.h"

using namespace nr;
using namespace nrtest;

namespace {

uint64_t fnv(const void* data, size_t bytes, uint64_t h = 1469598103934665603ull) {
    const unsigned char* p = static_cast<const unsigned char*>(data);
    for (size_t i = 0; i < bytes; ++i) {
        h ^= p[i];
        h *= 1099511628211ull;
    }
    return h;
}

uint64_t hashOf(const std::vector<float>& v) { return fnv(v.data(), v.size() * sizeof(float)); }
uint64_t hashOf(const std::vector<int16_t>& v) { return fnv(v.data(), v.size() * sizeof(int16_t)); }

// A tape with a bit of everything: clips, regions forwards and backwards, effects, a send, and
// a loop off the block grid.
struct OldTape {
    TakeStore takes;
    Project p = emptyProject();

    explicit OldTape(const char* machine) {
        Arrangement& a = arrangementOf(p);
        a.bpm = 118.0;
        a.machine = machine;
        const TakeId tone = sineTake(takes, 523.0, 150000, 0.35f);
        const TakeId noise = noiseTake(takes, 150000, 7000);
        for (int t = 0; t < 3; ++t) {
            giveSine(p, t);
            Clip& c = addClip(p, t, 0, 15360);
            for (int i = 0; i < 40; ++i) c.notes.push_back(note(i * 360 + t * 40, 300, 50 + t * 5 + (i % 6) * 2, 70 + i));
        }
        giveGain(p.sounds[1].fx[0], 0.4f);
        giveGain(p.master.sendFx[0]);
        p.strips[0].send[0] = 0.4f;
        p.strips[4].send[0] = 0.6f;
        p.strips[2].pan = 0.25f;
        addRegion(p, 4, tone, 0, 150000);
        addRegion(p, 5, noise, 20000, 90000, 3000, 0.6f, true);
        addRegion(p, 6, tone, 1000, 60000, 500, 0.8f);
    }
};

void report(const char* what, uint64_t got, uint64_t want) {
    std::printf("[golden] %-34s %016" PRIx64 "\n", what, got);
#if defined(__x86_64__) && defined(__linux__)
    CHECK_MESSAGE(got == want, what);
#else
    (void)want;
#endif
}

}  // namespace

TEST_CASE("machines: old tapes on the clean machine and the cassette sound exactly as before") {
    for (int m = 0; m < 2; ++m) {
        const char* machine = m == 0 ? "nami.clean" : "nami.pocket";
        CAPTURE(machine);
        OldTape tape(machine);

        // The mix, as an export renders it.
        std::vector<float> mix;
        renderMix(tape.p, tape.takes, fakeRegistry(), 2000, 2000 + 120000, mix);
        const uint64_t wantMix[2] = {0x5b7f4d75b0686827ull, 0x6a25847b421b862bull};
        report(m == 0 ? "clean: mix" : "pocket: mix", hashOf(mix), wantMix[m]);

        // The engine at another speed, then scrubbed backwards.
        AudioEngine e(fakeRegistry());
        e.setSnapshot(makeSnapshot(tape.p, tape.takes));
        e.setTapeRate(0.87f);
        e.locate(9000);
        e.play();
        std::vector<float> played = runEngine(e, 60000, 480);
        e.stop();
        e.scrub(-1.6f);
        const std::vector<float> scrubbed = runEngine(e, 24000, 256);
        played.insert(played.end(), scrubbed.begin(), scrubbed.end());
        const uint64_t wantPlay[2] = {0xa2b53526cbd51741ull, 0x8b92107ea20b14f6ull};
        report(m == 0 ? "clean: played and scrubbed" : "pocket: played and scrubbed", hashOf(played), wantPlay[m]);

        // A print and a bounce through the record stage.
        TakeStore out;
        const TakeId printed = printRange(tape.p, tape.takes, fakeRegistry(), 1, 960, 9600, out);
        REQUIRE(printed != 0);
        const uint64_t wantPrint[2] = {0xf4a0ef293cf32f1full, 0xed0629e0c3bf0319ull};
        report(m == 0 ? "clean: print" : "pocket: print", hashOf(out.get(printed)->pcm), wantPrint[m]);
        const TakeId bounced = bounceRange(tape.p, tape.takes, fakeRegistry(), 7, 3000, 80000, out);
        REQUIRE(bounced != 0);
        const uint64_t wantBounce[2] = {0x79bb812c53ec9843ull, 0x1e81e84c1f3089d7ull};
        report(m == 0 ? "clean: bounce" : "pocket: bounce", hashOf(out.get(bounced)->pcm), wantBounce[m]);
    }
}

// The five machines with a character of their own, the same way: hashes taken on the wave 5
// code, before the character amount (wave 6) was added. At its default of 100 % every machine
// must sound exactly as it did.
TEST_CASE("machines: the five newer machines at their full character sound exactly as before wave 6") {
    struct Want {
        const char* id;
        uint64_t mix, played, print, bounce;
    };
    const Want wants[5] = {
        {"nami.worn", 0x69e6237f96a26b37ull, 0x1e21e511bdb7e85dull, 0x8a25feb5408668c4ull, 0x1e29501231c2ea56ull},
        {"nami.memo", 0xb62bc34fd8151235ull, 0xbfca7781cd9020c5ull, 0x15d5c2178ddb5b42ull, 0x46300eb2efc25fe0ull},
        {"nami.video", 0x08e26faa8141d4ccull, 0xdb6516ded47e6d03ull, 0xf2aa3beb4539d8f6ull, 0x27d0c4702d7982d6ull},
        {"nami.twelve", 0xea4ba9f02d4fdfc9ull, 0x50ebecec1dbf3be7ull, 0xb9f5bbb77d28857bull, 0x2ec3c2f0f9bf5862ull},
        {"nami.disc", 0x6576f06d09ce1b57ull, 0x84896736f315b0adull, 0x525c0a89495d31bcull, 0x686ec21e1514676bull},
    };
    for (const Want& w : wants) {
        CAPTURE(w.id);
        OldTape tape(w.id);
        char what[48];

        std::vector<float> mix;
        renderMix(tape.p, tape.takes, fakeRegistry(), 2000, 2000 + 120000, mix);
        std::snprintf(what, sizeof what, "%s: mix", w.id + 5);
        report(what, hashOf(mix), w.mix);

        AudioEngine e(fakeRegistry());
        e.setSnapshot(makeSnapshot(tape.p, tape.takes));
        e.setTapeRate(0.87f);
        e.locate(9000);
        e.play();
        std::vector<float> played = runEngine(e, 60000, 480);
        e.stop();
        e.scrub(-1.6f);
        const std::vector<float> scrubbed = runEngine(e, 24000, 256);
        played.insert(played.end(), scrubbed.begin(), scrubbed.end());
        std::snprintf(what, sizeof what, "%s: played and scrubbed", w.id + 5);
        report(what, hashOf(played), w.played);

        TakeStore out;
        const TakeId printed = printRange(tape.p, tape.takes, fakeRegistry(), 1, 960, 9600, out);
        REQUIRE(printed != 0);
        std::snprintf(what, sizeof what, "%s: print", w.id + 5);
        report(what, hashOf(out.get(printed)->pcm), w.print);
        const TakeId bounced = bounceRange(tape.p, tape.takes, fakeRegistry(), 7, 3000, 80000, out);
        REQUIRE(bounced != 0);
        std::snprintf(what, sizeof what, "%s: bounce", w.id + 5);
        report(what, hashOf(out.get(bounced)->pcm), w.bounce);
    }
}
