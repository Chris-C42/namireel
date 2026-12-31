// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/rooms/toy_tape.h"

#include <algorithm>
#include <cstdio>

#include "audio/toy_play.h"
#include "model/toy_clip.h"
#include "ui/rooms/tape_room.h"
#include "ui/rooms/toy_view.h"
#include "ui/theme.h"

namespace nr {

bool toyPads(const Studio& s, int track) {
    return track >= 0 && track < kTracks && playsPads(s.doc.project().sounds[size_t(track)]);
}

void drawToyOnTape(Canvas& c, const std::shared_ptr<const Clip>& clip, const Arrangement& a, bool pads, double pos,
                   double pxPerFrame, float cx, float x0, float x1, float top, float h) {
    const ToyPlayPtr play = toyPlay(clip, a, pads);
    if (!play) return;
    const Theme& t = theme();
    const double fpt = framesPerTick(a.bpm);
    auto X = [&](int64_t tick) { return float(double(cx) + (double(tick) * fpt - pos) * pxPerFrame); };
    const int64_t pass = toyPassTicks(*clip), end = clip->start + clip->length;
    const float passW = X(clip->start + pass) - X(clip->start);
    const float left = X(clip->start), right = X(end) - 2.f;
    // The ticks of the clip that show.
    const int64_t from = std::max<int64_t>(clip->start, int64_t((pos + double(x0 - cx) / pxPerFrame) / fpt) - 1);
    const int64_t to = std::min<int64_t>(end, int64_t((pos + double(x1 - cx) / pxPerFrame) / fpt) + 1);
    const int64_t second = toyPassStart(*clip, clip->start) + pass;   // where the second pass starts

    if (passW >= 4.f) {
        bool any = false;
        for (int64_t base = std::max(second, toyPassStart(*clip, from)); base < to; base += pass) {
            if (base <= clip->start) continue;
            const float x = X(base);
            if (!any) c.beginPath();
            any = true;
            c.moveTo(x, top);
            c.lineTo(x, top + 7.f);
            c.moveTo(x, top + h - 7.f);
            c.lineTo(x, top + h);
        }
        if (any) c.stroke(t.neutral, 3.f, Cap::Butt);
    }

    const std::vector<Note>& notes = play->clip.notes;
    const int span = std::max(12, int(play->high) - int(play->low));
    const int low = (int(play->low) + int(play->high)) / 2 - span / 2;
    // A note begun before the edge may still show: the longest is a bar.
    const int64_t reach = from - clip->start - kToyGates[kToyGateChoices - 1];
    const auto first = std::lower_bound(notes.begin(), notes.end(), reach, [](const Note& n, int64_t at) { return int64_t(n.start) < at; });
    for (int part = 0; part < 2; ++part) {
        bool any = false;
        // Far out, notes of one height that touch are one line: `open` is where each stands.
        float lineTo[128];
        std::fill(lineTo, lineTo + 128, -1.f);
        for (auto n = first; n != notes.end() && clip->start + n->start < to; ++n) {
            const bool later = clip->start + n->start >= second;
            if (later != (part == 1)) continue;
            const float nx0 = X(clip->start + n->start), nx1 = X(clip->start + n->start + n->length);
            if (nx1 < x0) continue;
            float& done = lineTo[n->pitch & 127];
            const float a0 = nx0 + 1.f, a1 = std::min(std::max(nx1, nx0 + 3.f), right);
            if (a1 <= done + 0.75f || a1 <= a0) continue;
            done = a1;
            const float y = top + h - 5.f - float(int(n->pitch) - low) / float(span) * (h - 10.f);
            if (!any) c.beginPath();
            any = true;
            c.moveTo(a0, y);
            c.lineTo(a1, y);
        }
        if (any) c.stroke(part == 0 ? t.neutral : mix(t.neutral, t.background, 0.45f), 2.5f, Cap::Butt);
    }

    // In the corner that shows, so a toy that began off the screen can still be told.
    const float corner = std::max(left, x0);
    if (right - corner > 34.f) {
        c.fillRoundedRect(corner + 2.f, top + 2.f, 19.f, 19.f, 3.f, t.background);
        drawToyMark(c, clip->toy->kind, corner + 11.5f, top + 11.5f, 7.f, t.neutral, 1.5f);
    }
}

std::vector<uint32_t> toysMeant(const Studio& s) {
    std::vector<uint32_t> out;
    const Arrangement& a = s.arr();
    if (!s.tapeSel.on) {
        const ClipHit hit = clipAt(a, s.focus(), TapeRoom::playhead(s).tick);
        if (hit && isToy(*hit.clip)) out.push_back(hit.clip->id);
        return out;
    }
    for (int t = s.tapeSel.trackFrom; t <= s.tapeSel.trackTo; ++t)
        for (const std::shared_ptr<const Clip>& c : a.tracks[size_t(t)]->clips)
            if (isToy(*c) && c->start < s.tapeSel.range.tickEnd && c->start + c->length > s.tapeSel.range.tickStart)
                out.push_back(c->id);
    return out;
}

void rerollToys(Studio& s, const std::vector<uint32_t>& ids) {
    if (ids.empty() || s.refusedWhileLocked()) return;
    ArrangementPtr next = s.doc.project().arrangement;
    int changes = 0;
    for (uint32_t id : ids) {
        const ClipHit hit = clipById(*next, id);
        if (!hit || !isToy(*hit.clip)) continue;
        changes += rollMatters(*hit.clip->toy) ? 1 : 0;
        next = rerollToy(*next, id, s.doc);
    }
    if (changes == 0) {
        s.say("exact: raise the scatter or stray first");
        return;
    }
    if (!s.commit("re-roll", next)) return;
    char buf[32];
    if (ids.size() == 1) std::snprintf(buf, sizeof buf, "re-roll");
    else std::snprintf(buf, sizeof buf, "re-roll %d toys", int(ids.size()));
    s.say(buf);
}

void varyToys(Studio& s, const std::vector<uint32_t>& ids) {
    if (ids.empty() || s.refusedWhileLocked()) return;
    bool all = true;
    for (uint32_t id : ids) {
        const ClipHit hit = clipById(s.arr(), id);
        if (hit && isToy(*hit.clip)) all = all && hit.clip->toy->vary;
    }
    ArrangementPtr next = s.doc.project().arrangement;
    for (uint32_t id : ids) {
        const ClipHit hit = clipById(*next, id);
        if (!hit || !isToy(*hit.clip)) continue;
        Toy t = *hit.clip->toy;
        t.vary = !all;
        next = setToy(*next, id, t, s.doc);
    }
    if (s.commit(all ? "vary off" : "vary on", next)) s.say(all ? "vary off: every pass the same" : "vary on: every pass its own");
}

void toysToNotes(Studio& s, const std::vector<uint32_t>& ids) {
    if (ids.empty() || s.refusedWhileLocked()) return;
    ArrangementPtr next = s.doc.project().arrangement;
    for (uint32_t id : ids) {
        const ClipHit hit = clipById(*next, id);
        if (hit) next = toyToNotes(*next, id, toyPads(s, hit.track), s.doc);
    }
    if (s.commit("toy to notes", next)) s.say(ids.size() == 1 ? "toy to notes" : "toys to notes");
}

}  // namespace nr
