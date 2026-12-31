// SPDX-License-Identifier: GPL-3.0-or-later
#include "model/phrase.h"

#include <algorithm>

#include "model/music.h"

namespace nr {

namespace {

// The scale step of a note, counted from step 0 of octave 0, and how far off it the note is.
int stepOfNote(int note, int root, int scale, int* off) {
    int octave = 0;
    const int near = nearestScaleNote(note, root, scale);
    const int degree = degreeOf(near, root, scale, &octave);
    *off = note - near;
    return degree + octave * scaleSize(scale);
}

}  // namespace

Phrase makePhrase(const PlayedPhrase& played, int root, int scale, int32_t barTicks) {
    Phrase out;
    const int n = clamp(played.count, 0, kMaxPhraseNotes);
    if (n == 0) return out;
    if (barTicks <= 0) barTicks = 4 * kPPQ;
    PlayedPhrase::Note notes[kMaxPhraseNotes];
    for (int i = 0; i < n; ++i) notes[i] = played.notes[i];
    std::stable_sort(notes, notes + n, [](const PlayedPhrase::Note& a, const PlayedPhrase::Note& b) { return a.start < b.start; });
    const int32_t first = notes[0].start;
    int key = 127;
    for (int i = 0; i < n && notes[i].start - first <= kPPQ / 8; ++i) key = std::min<int>(key, notes[i].pitch);
    int keyOff = 0;
    const int keyStep = stepOfNote(key, root, scale, &keyOff);

    const int32_t most = std::min<int32_t>(kMaxPhraseBars * barTicks, kMaxPhraseTicks);
    int32_t bars = 1;
    for (int i = 0; i < n; ++i) {
        const int32_t start = notes[i].start - first, end = std::max(notes[i].end - first, start + 1);
        if (start >= most) break;
        PhraseNote& p = out.notes[out.count++];
        int off = 0;
        const int step = stepOfNote(notes[i].pitch, root, scale, &off);
        p.start = int16_t(start);
        p.length = int16_t(std::min(end - start, most));
        p.step = int8_t(clamp(step - keyStep, -100, 100));
        p.chroma = int8_t(clamp(off - keyOff, -12, 12));
        p.velocity = uint8_t(clamp<int>(notes[i].velocity, 1, 127));
        bars = std::max(bars, (start + kPPQ / 8) / barTicks + 1);
        bars = std::max(bars, (std::max(end - kPPQ / 2, 1) + barTicks - 1) / barTicks);
    }
    out.length = std::min(bars * barTicks, most);
    return out;
}

Phrase sanitized(Phrase p) {
    p.count = clamp<int32_t>(p.count, 0, kMaxPhraseNotes);
    p.length = clamp<int32_t>(p.length, kPPQ / 4, kMaxPhraseTicks);
    for (int i = 0; i < p.count; ++i) {
        PhraseNote& n = p.notes[i];
        n.start = int16_t(clamp<int>(n.start, 0, kMaxPhraseTicks - 1));
        n.length = int16_t(clamp<int>(n.length, 1, kMaxPhraseTicks));
        n.step = int8_t(clamp<int>(n.step, -100, 100));
        n.chroma = int8_t(clamp<int>(n.chroma, -12, 12));
        n.velocity = uint8_t(clamp<int>(n.velocity, 1, 127));
    }
    std::stable_sort(p.notes, p.notes + p.count, [](const PhraseNote& a, const PhraseNote& b) { return a.start < b.start; });
    return p;
}

bool samePhrase(const PhrasePtr& a, const PhrasePtr& b) {
    if (a == b) return true;
    if (!a || !b || a->length != b->length || a->count != b->count) return false;
    for (int i = 0; i < a->count; ++i) {
        const PhraseNote &x = a->notes[i], &y = b->notes[i];
        if (x.start != y.start || x.length != y.length || x.step != y.step || x.chroma != y.chroma || x.velocity != y.velocity)
            return false;
    }
    return true;
}

bool samePhrases(const PhraseTakes& a, const PhraseTakes& b) {
    return (a.now & 1) == (b.now & 1) && samePhrase(a.take[0], b.take[0]) && samePhrase(a.take[1], b.take[1]);
}

int phraseNote(int key, int steps, int chroma, int root, int scale) {
    int off = 0;
    const int step = stepOfNote(key, root, scale, &off);
    return foldToMidi(scaleNote(root, scale, step + steps, 0) + off + chroma);
}

int phraseRoot(const uint8_t* notes, int count) {
    if (!notes || count <= 0) return 0;
    int lowest = notes[0];
    for (int i = 1; i < count; ++i) lowest = std::min<int>(lowest, notes[i]);
    auto has = [&](int note, int above) {
        for (int i = 0; i < count; ++i)
            if ((notes[i] - note - above) % 12 == 0) return true;
        return false;
    };
    // The lowest note is the root wherever it can be: Am7 with A below is not C6.
    int best = -1;
    for (int i = 0; i < count; ++i) {
        const int v = notes[i];
        const bool third = has(v, 3) || has(v, 4), fifth = has(v, 6) || has(v, 7) || has(v, 8);
        if (!third || !fifth) continue;
        const bool plain = has(v, 7);
        const int score = v + (plain ? 0 : 1000);   // a true fifth first, then the lower
        const bool bestPlain = best >= 0 && has(best, 7);
        if (best < 0 || score < best + (bestPlain ? 0 : 1000)) best = v;
    }
    return best >= 0 ? best : lowest;
}

int laneShift(int fromDegree, int toDegree, int scale) {
    const int size = scaleSize(scale);
    int d = (toDegree - fromDegree) % size;
    if (d < 0) d += size;
    if (d > size / 2) d -= size;   // seven notes: -3 .. +3
    return d;
}

}  // namespace nr
