// SPDX-License-Identifier: GPL-3.0-or-later
#include "model/chord_follow.h"

#include <algorithm>
#include <cstring>

#include "model/compare.h"
#include "model/edit.h"
#include "model/pattern.h"

namespace nr {

namespace {

int mod12(int v) {
    const int m = v % 12;
    return m < 0 ? m + 12 : m;
}

// The step of a seven-note key a member of a chord stands on, counted from its root; -1 for none.
int stepOfRole(ChordRole role) {
    switch (role) {
    case ChordRole::Root: return 0;
    case ChordRole::Ninth: return 1;
    case ChordRole::Third: return 2;
    case ChordRole::Fifth: return 4;
    case ChordRole::Sixth: return 5;
    case ChordRole::Seventh: return 6;
    default: return -1;
    }
}

// The pitch of class `pc` nearest to a note; six semitones either way goes down.
int nearestOfClass(int note, int pc) {
    const int d = mod12(pc - note);
    return d >= 6 ? note + d - 12 : note + d;
}

// The chord's note nearest to a pitch; halfway goes down.
int nearestMember(int note, const ChordHarmony& h) {
    int best = note, gap = 1000;
    for (int i = 0; i < h.tones; ++i) {
        const int p = nearestOfClass(note, h.root + h.interval[i]);
        const int d = p > note ? p - note : note - p;
        if (d < gap || (d == gap && p < best)) {
            best = p;
            gap = d;
        }
    }
    return best;
}

Chord plainChord(const Chord& c, int root, int scale) {
    Chord out = withVoicing(c, root, scale, 0);
    out.octave = 0;
    return out;
}

std::shared_ptr<Arrangement> copyOf(const Arrangement& a) { return std::make_shared<Arrangement>(a); }

// `change` on each named clip; lanes without a change stay shared.
template <typename Change>
ArrangementPtr changeClips(const Arrangement& a, const std::vector<uint32_t>& ids, Change change) {
    auto out = copyOf(a);
    for (size_t t = 0; t < out->tracks.size(); ++t) {
        if (!out->tracks[t]) continue;
        std::shared_ptr<TrackLane> lane;
        for (size_t i = 0; i < out->tracks[t]->clips.size(); ++i) {
            const std::shared_ptr<const Clip> c = out->tracks[t]->clips[i];
            if (!c || std::find(ids.begin(), ids.end(), c->id) == ids.end()) continue;
            Clip next = *c;
            change(next);
            if (equal(next, *c)) continue;
            if (!lane) lane = std::make_shared<TrackLane>(*out->tracks[t]);
            lane->clips[i] = std::make_shared<Clip>(std::move(next));
        }
        if (lane) out->tracks[t] = std::move(lane);
    }
    return out;
}

}  // namespace

// ---- the mapping ----

ChordHarmony harmonyOf(const Chord& chord, int root, int scale) {
    const ChordShape shape = chordShape(chord, root, scale);
    ChordHarmony h;
    h.root = int8_t(shape.root);
    h.steps = int8_t(scaleSize(scale));
    // The key's steps, counted from the root, or from the note of the key nearest to a root that a
    // nudge has put outside it.
    const int at = 60 + shape.root;
    const int home = nearestScaleNote(at, root, scale);
    int octave = 0;
    const int degree = std::max(0, degreeOf(home, root, scale, &octave));
    for (int i = 0; i < h.steps; ++i)
        h.key[i] = int8_t(i == 0 ? 0 : clamp(scaleNote(root, scale, degree + i, octave) - at, 0, 11));
    std::memcpy(h.ladder, h.key, sizeof h.ladder);
    ChordTone tone[kMaxChordNotes];   // ascending
    for (int i = 0; i < shape.count; ++i) {
        int place = i;
        for (; place > 0 && tone[place - 1].interval > shape.tone[i].interval; --place) tone[place] = tone[place - 1];
        tone[place] = shape.tone[i];
    }
    for (int i = 0; i < shape.count; ++i) {
        h.interval[i] = tone[i].interval;
        h.role[i] = tone[i].role;
        // A chord may alter a step of the key: its member stands there instead.
        const int step = h.steps == 7 ? stepOfRole(tone[i].role) : -1;
        if (step >= 0) h.ladder[step] = tone[i].interval;
        h.step[i] = int8_t(step);
    }
    h.tones = int8_t(shape.count);
    for (int i = 0; i < h.tones; ++i) {
        if (h.step[i] >= 0) continue;
        // No step of its own: the last one at or below it.
        h.step[i] = 0;
        for (int k = 0; k < h.steps; ++k)
            if (h.ladder[k] <= h.interval[i]) h.step[i] = int8_t(k);
    }
    return h;
}

namespace {

// A step of the ladder counted on past the octave.
int ladderAt(const ChordHarmony& h, int step) { return h.ladder[step % h.steps] + 12 * (step / h.steps); }

// The step a note `above` semitones over the root stands on: its own, or the one it is nearest to
// (halfway: the one below). h.steps is the root above.
int stepUnder(const ChordHarmony& h, int above) {
    for (int i = 0; i < h.steps; ++i)
        if (h.key[i] == above) return i;
    int best = 0, gap = 1000;
    for (int i = 0; i <= h.steps; ++i) {
        const int at = ladderAt(h, i);
        const int d = at > above ? at - above : above - at;
        if (d < gap || (d == gap && at < above)) {
            gap = d;
            best = i;
        }
    }
    return best;
}

}  // namespace

ChordMatch matchOf(const ChordHarmony& written, const ChordHarmony& now) {
    ChordMatch best;
    const int n = written.tones, m = now.tones;
    if (n <= 0 || m <= 0) return best;
    // Every way of going round both chords in order, starting the sounding one at each of its members.
    // While it has as many members as the written one no two voices share one.
    const bool own = n <= m;
    int bestCost = 1 << 20;
    for (int start = 0; start < m; ++start) {
        const int width = own ? m : m + 1;   // sharing, the last voice may come round to the first one's
        int cost[kMaxChordNotes][kMaxChordNotes + 1];
        int from[kMaxChordNotes][kMaxChordNotes + 1];
        for (int i = 0; i < n; ++i) {
            int lead = 1 << 20, leadAt = 0;   // the cheapest place the voice below may have
            for (int j = 0; j < width; ++j) {
                if (i > 0 && !own && cost[i - 1][j] < lead) {
                    lead = cost[i - 1][j];
                    leadAt = j;
                }
                const int t = (start + j) % m;
                const int d = mod12(now.root + now.interval[t] - written.root - written.interval[i]);
                // The least movement; between equals, the member of its own kind.
                const int kind = now.role[t] == written.role[i] ? 0 : 1;
                const int here = 8 * (d > 6 ? 12 - d : d) + kind;
                cost[i][j] = (i == 0 ? (j == 0 ? 0 : 1 << 20) : lead) + here;
                from[i][j] = leadAt;
                if (i > 0 && own && cost[i - 1][j] < lead) {
                    lead = cost[i - 1][j];
                    leadAt = j;
                }
            }
        }
        for (int j = 0; j < width; ++j) {
            if (cost[n - 1][j] >= bestCost) continue;
            bestCost = cost[n - 1][j];
            for (int i = n - 1, at = j; i >= 0; --i) {
                best.to[i] = int8_t((start + at) % m);
                at = from[i][at];
            }
        }
    }
    return best;
}

int followNote(int note, const ChordHarmony& written, const ChordHarmony& now, FollowMode mode) {
    return followNote(note, written, now, mode, mode == FollowMode::Close ? matchOf(written, now) : ChordMatch());
}

int followNote(int note, const ChordHarmony& written, const ChordHarmony& now, FollowMode mode, const ChordMatch& match) {
    if (mode == FollowMode::Off) return note;
    const int above = mod12(note - written.root);
    const int base = note - above;   // the written chord's root at or below the note
    int member = 0;                  // the written chord's member at or below it
    for (int i = 0; i < written.tones; ++i)
        if (written.interval[i] <= above) member = i;
    const bool chordNote = written.interval[member] == above;

    if (mode == FollowMode::Close) {
        const int to = clamp(int(match.to[member]), 0, int(now.tones) - 1);
        const int low = base + written.interval[member];
        int p = nearestOfClass(low, now.root + now.interval[to]);
        if (!chordNote) {
            // As many steps over the member below as it was written, and what it was off them.
            const int k = std::max(0, stepUnder(written, above) - written.step[member]);
            const int was = ladderAt(written, written.step[member] + k) - ladderAt(written, written.step[member]);
            const int is = ladderAt(now, now.step[to] + k) - ladderAt(now, now.step[to]);
            p += is + (above - written.interval[member] - was);
        }
        return foldToMidi(p);
    }

    int shift = mod12(now.root - written.root);
    if (shift >= 6) shift -= 12;
    if (chordNote) {
        int same = -1, had = 1000;
        for (int i = 0; i < now.tones; ++i) {
            if (now.role[i] != written.role[member]) continue;
            const int gap = now.interval[i] > above ? now.interval[i] - above : above - now.interval[i];
            // Of two sevenths the one more like it. Notes only nudges made are a match only close by.
            if (written.role[member] == ChordRole::Other && gap > 1) continue;
            if (gap < had) {
                same = i;
                had = gap;
            }
        }
        if (same < 0) return foldToMidi(nearestMember(note + shift, now));
        return foldToMidi(base + shift + now.interval[same]);
    }
    const int step = stepUnder(written, above);
    const int to = step == written.steps ? int(now.steps) : std::min(step, int(now.steps) - 1);
    return foldToMidi(base + shift + ladderAt(now, to) + above - ladderAt(written, step));
}

int unfollowNote(int sounds, const ChordHarmony& written, const ChordHarmony& now, FollowMode mode) {
    if (mode == FollowMode::Off) return sounds;
    const ChordMatch match = mode == FollowMode::Close ? matchOf(written, now) : ChordMatch();
    for (int d = 0; d <= 24; ++d) {
        if (sounds - d >= 0 && followNote(sounds - d, written, now, mode, match) == sounds) return sounds - d;
        if (sounds + d <= 127 && followNote(sounds + d, written, now, mode, match) == sounds) return sounds + d;
    }
    return -1;
}

int followedChord(const std::vector<ChordEvent>& lane, int64_t tick) {
    // The last chord that starts by the end of the grace.
    int lo = 0, hi = int(lane.size());
    while (lo < hi) {
        const int mid = (lo + hi) / 2;
        if (lane[size_t(mid)].start <= tick + kFollowEarly) lo = mid + 1;
        else hi = mid;
    }
    if (lo == 0) return -1;
    if (tick + kFollowEarly < lane[size_t(lo - 1)].start + lane[size_t(lo - 1)].length) return lo - 1;
    // Nothing is sounding there: the chord the tick itself is in.
    for (int i = lo - 1; i >= 0; --i) {
        const ChordEvent& e = lane[size_t(i)];
        if (e.start <= tick) return tick < e.start + e.length ? i : -1;
    }
    return -1;
}

// ---- a clip on the lane ----

bool sameFollow(const Clip& a, const Clip& b) {
    return a.follow == b.follow && (a.follow == FollowMode::Off || equal(a.written, b.written));
}

ClipFollower::ClipFollower(const Arrangement& a, const Clip& c, bool drums)
    : a_(a), mode_(c.follow), on_(c.follow != FollowMode::Off && !c.drum && !drums) {
    if (on_) written_ = harmonyOf(c.written);
}

bool ClipFollower::look(int64_t at) {
    if (!on_) return false;
    const int i = followedChord(a_.chords, at);
    if (i < 0) return false;
    if (i != at_) {
        now_ = harmonyOf(a_.chords[size_t(i)].chord, a_.root, a_.scale);
        if (mode_ == FollowMode::Close) match_ = matchOf(written_, now_);
        at_ = i;
    }
    return true;
}

int ClipFollower::pitch(int note, int64_t at) { return look(at) ? followNote(note, written_, now_, mode_, match_) : note; }

int ClipFollower::pitch(const Note& n, int64_t at) { return n.fixed ? int(n.pitch) : pitch(int(n.pitch), at); }

int ClipFollower::written(int sounds, int64_t at) {
    return look(at) ? unfollowNote(sounds, written_, now_, mode_) : sounds;
}

bool followSounds(const Arrangement& a, const Clip& c) {
    if (c.follow == FollowMode::Off || c.drum || c.notes.empty()) return false;
    bool has[128] = {};
    for (const Note& n : c.notes)
        if (!n.fixed) has[n.pitch & 127] = true;
    const ChordHarmony written = harmonyOf(c.written);
    for (const ChordEvent& e : a.chords) {
        if (e.start - kFollowEarly >= c.start + c.length || e.start + e.length <= c.start) continue;
        const ChordHarmony now = harmonyOf(e.chord, a.root, a.scale);
        const ChordMatch match = c.follow == FollowMode::Close ? matchOf(written, now) : ChordMatch();
        for (int p = 0; p < 128; ++p)
            if (has[p] && followNote(p, written, now, c.follow, match) != p) return true;
    }
    return false;
}

void writeHeard(const Arrangement& a, const Clip& c, int64_t at, Note& n) {
    ClipFollower f(a, c);
    if (!f.on() || n.fixed) return;
    const int w = f.written(n.pitch, at);
    if (w >= 0) n.pitch = uint8_t(w);
    else n.fixed = true;
}

void writeHeard(const Arrangement& a, const Clip& c, std::vector<Note>& batch) {
    if (c.follow == FollowMode::Off || c.drum) return;
    const int32_t step = patternStep(c);
    const std::vector<Note> heard = batch;
    for (Note& n : batch) {
        int64_t at = n.start;
        if (step > 0) at = c.start + std::max<int64_t>(0, (at - c.start + step / 2) / step) * step;
        writeHeard(a, c, at, n);
    }
    // A clip holds one note of a pitch at a start: two that came to be written alike stay as played.
    // One made to stand still may meet another, so it is looked at again until none do.
    for (bool again = true; again;) {
        again = false;
        for (size_t i = 0; i < batch.size(); ++i) {
            for (size_t j = i + 1; j < batch.size(); ++j) {
                if (batch[i].start != batch[j].start || batch[i].pitch != batch[j].pitch || heard[i].pitch == heard[j].pitch) continue;
                batch[i].pitch = heard[i].pitch;
                batch[j].pitch = heard[j].pitch;
                batch[i].fixed = batch[j].fixed = true;
                again = true;
            }
        }
    }
}

ChordRef chordRefAt(const Arrangement& a, int64_t start) {
    ChordRef ref;
    ref.root = a.root;
    ref.scale = a.scale;
    if (const ChordEvent* e = chordEventAt(a, start)) ref.chord = plainChord(e->chord, a.root, a.scale);
    return ref;
}

ArrangementPtr setFollow(const Arrangement& a, const std::vector<uint32_t>& clips, FollowMode mode) {
    return changeClips(a, clips, [&](Clip& c) {
        if (c.drum || c.toy) return;   // pads never move; a toy plays the chords already
        if (mode == FollowMode::Off) c.written = ChordRef();
        else if (c.follow == FollowMode::Off) c.written = chordRefAt(a, c.start);
        c.follow = mode;
    });
}

ArrangementPtr setWrittenChord(const Arrangement& a, const std::vector<uint32_t>& clips, const ChordRef& ref) {
    return changeClips(a, clips, [&](Clip& c) {
        if (c.follow != FollowMode::Off && !c.toy) c.written = ref;
    });
}

bool sameHarmony(const Chord& a, const Chord& b, int root, int scale) {
    const ChordShape x = chordShape(a, root, scale), y = chordShape(b, root, scale);
    return x.root == y.root && x.third == y.third && x.fifth == y.fifth && x.extensions == y.extensions && x.extra == y.extra;
}

std::vector<Chord> writtenChoices(const Arrangement& a) {
    std::vector<Chord> out;
    auto add = [&](const Chord& c) {
        for (const Chord& had : out)
            if (sameHarmony(had, c, a.root, a.scale)) return;
        out.push_back(plainChord(c, a.root, a.scale));
    };
    for (int d = 0; d < std::min(7, scaleSize(a.scale)); ++d) {
        Chord c;
        c.degree = int8_t(d);
        add(c);
    }
    for (const Chord& c : a.progression) add(c);
    for (const ChordEvent& e : a.chords) add(e.chord);
    return out;
}

Clip writtenOut(const Arrangement& a, int track, const Clip& c) {
    std::vector<Note> notes;
    if (!heardPatternNotes(c, track, notes)) return c;
    ClipFollower f(a, c);
    Clip out = c;
    out.loopLength = 0;
    out.steps = 0;
    out.follow = FollowMode::Off;
    out.written = ChordRef();
    out.notes.clear();
    for (Note& n : notes) {
        n.pitch = uint8_t(clamp(f.pitch(n, c.start + n.start), 0, 127));
        n.fixed = false;
        out = addNote(out, n);
    }
    return out;
}

const char* followName(FollowMode mode) {
    switch (mode) {
    case FollowMode::Root: return "with the root";
    case FollowMode::Close: return "stay close";
    default: return "off";
    }
}

}  // namespace nr
