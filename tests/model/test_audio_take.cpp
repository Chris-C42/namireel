// SPDX-License-Identifier: GPL-3.0-or-later
// Laying a recording made straight to tape onto a track (model/audio_take.h): what an overdub
// adds into the take, and what the take does to the regions and clips it covers.
#include <vector>

#include "doctest.h"

#include "model/audio_take.h"
#include "model/compare.h"
#include "model/document.h"
#include "model/tape_edit.h"

using namespace nr;

namespace {

// A take of `frames` frames whose left channel counts up from `base` and whose right is its negative.
TakeId rampTake(Document& doc, int64_t frames, int base) {
    std::vector<int16_t> pcm((size_t)frames * 2);
    for (int64_t i = 0; i < frames; ++i) {
        pcm[(size_t)i * 2] = (int16_t)(base + i);
        pcm[(size_t)i * 2 + 1] = (int16_t)(-(base + i));
    }
    return doc.takes().add(std::move(pcm));
}

Region regionOf(TakeId take, int64_t start, int64_t offset, int64_t length) {
    Region r;
    r.take = take;
    r.start = start;
    r.offset = offset;
    r.length = length;
    return r;
}

Clip clipAt(int64_t start, int64_t length) {
    Clip c;
    c.start = start;
    c.length = length;
    Note n;
    n.start = 0;
    n.length = kPPQ;
    c.notes.push_back(n);
    return c;
}

}  // namespace

TEST_CASE("audio take: an overdub adds what the regions hold, with their gain, direction, and edge fades") {
    Document doc;
    const TakeId take = rampTake(doc, 4000, 1000);
    ArrangementPtr a = doc.project().arrangement;
    a = insertRegion(*a, 2, regionOf(take, 10000, 0, 4000), doc);

    SUBCASE("plain: the middle of a region is added sample for sample, its edges faded as they play") {
        std::vector<int16_t> pcm(2 * 6000, 0);   // tape frames 9000 to 15000
        CHECK(mixRegionsInto(*a, doc.takes(), 2, 9000, pcm));
        CHECK(pcm[2 * 999] == 0);                               // before the region
        CHECK(pcm[2 * 5000] == 0);                              // after it
        // Frame 12000 is take frame 2000: 3000 on the left, -3000 on the right.
        CHECK(pcm[2 * 3000] == 3000);
        CHECK(pcm[2 * 3000 + 1] == -3000);
        // The first frame is faded to half a step of 96, the 96th is whole.
        CHECK(std::abs(pcm[2 * 1000] - int(1000 * 0.5f / 96.f + 0.5f)) <= 1);
        CHECK(pcm[2 * (1000 + kTakeEdgeFadeFrames)] == 1000 + kTakeEdgeFadeFrames);
        CHECK(std::abs(pcm[2 * (1000 + 3999)] - int(4999 * 0.5f / 96.f + 0.5f)) <= 1);
    }
    SUBCASE("what is in the take already stays: the old audio is added to it and held to full scale") {
        std::vector<int16_t> pcm(2 * 200, 0);   // frames 12000 to 12200
        for (size_t i = 0; i < 200; ++i) pcm[2 * i] = 30000;
        mixRegionsInto(*a, doc.takes(), 2, 12000, pcm);
        CHECK(pcm[0] == 32767);            // 30000 + 3000, held
        CHECK(pcm[1] == -3000);
    }
    SUBCASE("gain and direction are the region's") {
        a = setRegionGain(*a, a->tracks[2]->regions[0].id, 0.5f);
        a = setRegionReversed(*a, a->tracks[2]->regions[0].id, true);
        std::vector<int16_t> pcm(2 * 4000, 0);
        mixRegionsInto(*a, doc.takes(), 2, 10000, pcm);
        // Reversed, tape frame 12000 plays take frame 1999: half of 2999.
        CHECK(std::abs(pcm[2 * 2000] - 1500) <= 1);
    }
    SUBCASE("a region cut in two plays through the cut, and is added without a dip there") {
        a = splitRegion(*a, a->tracks[2]->regions[0].id, 12000, doc);
        REQUIRE(a->tracks[2]->regions.size() == 2);
        std::vector<int16_t> pcm(2 * 4000, 0);
        mixRegionsInto(*a, doc.takes(), 2, 10000, pcm);
        CHECK(pcm[2 * 1999] == 2999);
        CHECK(pcm[2 * 2000] == 3000);
    }
    SUBCASE("only a stretch of it, when asked") {
        std::vector<int16_t> pcm(2 * 4000, 0);
        mixRegionsInto(*a, doc.takes(), 2, 10000, pcm, 11000, 12000);
        CHECK(pcm[2 * 999] == 0);
        CHECK(pcm[2 * 1000] == 2000);
        CHECK(pcm[2 * 1999] == 2999);
        CHECK(pcm[2 * 2000] == 0);
    }
    SUBCASE("another track's regions, and a take that is missing, add nothing") {
        std::vector<int16_t> pcm(2 * 100, 0);
        CHECK_FALSE(mixRegionsInto(*a, doc.takes(), 3, 11000, pcm));
        TakeStore empty;
        mixRegionsInto(*a, empty, 2, 11000, pcm);
        CHECK(pcm[0] == 0);
    }
}

TEST_CASE("audio take: the take's region cuts away the regions it covers, and the clips when it holds them") {
    Document doc;
    const TakeId old = rampTake(doc, 48000, 0), fresh = rampTake(doc, 24000, 0);
    ArrangementPtr a = doc.project().arrangement;
    a = insertRegion(*a, 1, regionOf(old, 0, 0, 48000), doc);
    a = insertClip(*a, 1, clipAt(0, 4 * kPPQ), doc);         // one bar of notes under the same stretch
    a = insertClip(*a, 1, clipAt(8 * kPPQ, 4 * kPPQ), doc);  // and one well after it
    REQUIRE(validate(*a));

    SUBCASE("from the microphone: the old region is cut round the take; the clips stay") {
        const ArrangementPtr b = layAudioTake(*a, 1, fresh, 12000, 24000, false, doc);
        REQUIRE(validate(*b));
        const std::vector<Region>& rs = b->tracks[1]->regions;
        REQUIRE(rs.size() == 3);
        CHECK(rs[0].take == old);
        CHECK(rs[0].start == 0);
        CHECK(rs[0].length == 12000);
        CHECK(rs[1].take == fresh);
        CHECK(rs[1].start == 12000);
        CHECK(rs[1].length == 24000);
        CHECK(rs[2].take == old);
        CHECK(rs[2].start == 36000);
        CHECK(rs[2].offset == 36000);
        CHECK(b->tracks[1]->clips.size() == 2);
        CHECK(b->tracks[1]->clips[0]->length == 4 * kPPQ);
    }
    SUBCASE("of the track's own sound: the clips it covers are cut away too, the rest left") {
        const ArrangementPtr b = layAudioTake(*a, 1, fresh, 12000, 24000, true, doc);
        REQUIRE(validate(*b));
        CHECK(b->tracks[1]->regions.size() == 3);
        // The first clip ran from frame 0 to frame 96000 (a bar at 120 BPM): what is left of it
        // lies on either side of the take.
        for (const std::shared_ptr<const Clip>& c : b->tracks[1]->clips) {
            const int64_t from = ticksToFrames(c->start, b->bpm), to = ticksToFrames(c->start + c->length, b->bpm);
            CHECK((to <= 12001 || from >= 35999));
        }
        CHECK(b->tracks[1]->clips.back()->start == 8 * kPPQ);
        CHECK(b->tracks[0]->clips.empty());
    }
    SUBCASE("off the tape's start, only what is on the tape is laid") {
        const ArrangementPtr b = layAudioTake(*a, 4, fresh, -1000, 24000, false, doc);
        REQUIRE(b->tracks[4]->regions.size() == 1);
        CHECK(b->tracks[4]->regions[0].start == 0);
        CHECK(b->tracks[4]->regions[0].offset == 1000);
        CHECK(b->tracks[4]->regions[0].length == 23000);
    }
    SUBCASE("no take, or nothing of it: nothing changes") {
        CHECK(identical(*a, *layAudioTake(*a, 1, 0, 12000, 24000, true, doc)));
        CHECK(identical(*a, *layAudioTake(*a, 1, fresh, 12000, 0, true, doc)));
        CHECK(identical(*a, *layAudioTake(*a, 9, fresh, 12000, 24000, true, doc)));
    }
}
