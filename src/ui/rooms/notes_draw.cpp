// SPDX-License-Identifier: GPL-3.0-or-later
// The NOTES room's picture and its hint bar.
//
// What is drawn, back to front: the rows (lit where a note of the scale has one), the grid
// lines, the tape outside every clip dimmed, the notes, the cursor's column and row, the
// cursor's box, and the playhead. Colour means control: the cursor's column and the mark on
// the ruler are blue (time), its row and the row's name green (pitch), its box white (length),
// and the meter at the right edge orange (velocity). On a drum track the rows are the pads,
// named in the gutter as the drum module names them. A pattern clip shows its loop across the
// whole width, its steps numbered on the ruler, and its locks in a strip below
// (notes_pattern.cpp).
//
// Each kind of line goes to the canvas as one stroke, and notes are short thick lines rather
// than filled shapes: an opaque stroke of any number of pieces is a single draw call, while
// every filled shape is one of its own (platform/gl_canvas.cpp).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>

#include "audio/toy_play.h"
#include "model/chord_follow.h"
#include "model/chord_play.h"
#include "model/music.h"
#include "model/pattern.h"
#include "ui/kit/draw.h"
#include "ui/kit/hold.h"
#include "ui/rooms/edits.h"
#include "ui/rooms/key_surface.h"
#include "ui/rooms/notes_room.h"
#include "ui/rooms/toy_tape.h"
#include "ui/rooms/toy_view.h"

namespace nr {

namespace {

constexpr float kLeft = 64.f;          // the grid's left edge; row names sit in the gutter before it
constexpr float kLeftNamed = 140.f;    // ... with pads named there ("15 tambourine")
constexpr float kLeftLocks = 104.f;    // ... in a pattern, where the lock strip names its parameters
constexpr float kRight = 1000.f;       // its right edge; the velocity meter sits after it
constexpr float kTopGap = 62.f;        // caption and ruler above the grid
constexpr float kBottomGap = 10.f;
constexpr float kLockStrip = 96.f;     // a pattern's locks, under its steps
constexpr float kCurveStrip = 190.f;   // the moves, under the notes
constexpr float kChordStrip = 22.f;    // the lane's chords, over the ruler of a tape that has some

// Kinds of note bar, each drawn as one stroke. kChancy: a pattern step's notes that play by chance.
enum BarKind : uint8_t { kSoft = 0, kMedium, kLoud, kBetween, kChancy, kChosen, kBarKinds };

// Small capitals as kit::caps draws them, from a buffer on the stack: the captions here change
// with the cursor, and a std::string for each would be an allocation every frame.
const float kCapsSize = 12.f, kCapsSpacing = 1.5f;

void upperInto(char* out, size_t cap, const char* text) {
    size_t i = 0;
    for (; text[i] && i + 1 < cap; ++i) out[i] = (text[i] >= 'a' && text[i] <= 'z') ? char(text[i] - 'a' + 'A') : text[i];
    out[i] = '\0';
}

float capsWide(Canvas& c, const char* text) {
    char up[96];
    upperInto(up, sizeof up, text);
    return c.textWidth(up, Font::Medium, kCapsSize, kCapsSpacing);
}

void capsAt(Canvas& c, float x, float y, const char* text, Color col, int align = AlignLeft | AlignBaseline) {
    char up[96];
    upperInto(up, sizeof up, text);
    c.text(x, y, up, Font::Medium, kCapsSize, col, align, kCapsSpacing);
}

}  // namespace

void NotesRoom::draw(Canvas& c, Studio& s, int touched) {
    if (toyShows(s)) {
        drawToyRoom(c, s, touched);
        return;
    }
    const Theme& t = theme();
    const Rect sc = layout::kScene;
    const Arrangement& a = s.arr();
    const int track = s.focus();
    const TrackLane& lane = *a.tracks[size_t(track)];
    const RowMap& map = rowMap(s);
    const bool pads = map.kind() == RowMap::Pads;
    const bool stepping = stepEntry(s);
    const ClipHit pat = pattern(s);

    const bool curves = curveMode();
    const bool onNotes = !lockMode() && !curves;   // the sticks are the note cursor's
    const float x0 = pads ? kLeftNamed : (pat || curves ? kLeftLocks : kLeft), x1 = kRight;
    const bool chordStrip = !pads && !a.chords.empty();
    const float y0 = sc.y + kTopGap + (chordStrip ? kChordStrip : 0.f), y1 = sc.bottom() - kBottomGap - (curves ? kCurveStrip : (pat ? kLockStrip : 0.f));
    const int shown = rowsShown(s);
    const float rowH = (y1 - y0) / float(shown);
    const int64_t barTicks = bar(s);
    const int64_t g = gridTicks(s);
    const int64_t beat = int64_t(kPPQ) * 4 / (a.sigDen > 0 ? a.sigDen : 4);
    int64_t view0 = 0, view1 = 1;
    viewSpan(s, &view0, &view1);
    const double pxPerTick = double(x1 - x0) / double(view1 - view0);
    auto X = [&](int64_t tick) { return float(double(x0) + double(tick - view0) * pxPerTick); };
    // The middle of a row position counted in half rows (RowMap::half).
    auto midY = [&](int half) { return y1 - (float(half) * 0.5f - float(rowLow_) + 0.5f) * rowH; };
    const float stepW = float(double(g) * pxPerTick);

    // The pass of a pattern that is playing: what its notes sound is that pass's.
    int64_t passShift = 0;
    if (pat && !stopped(s)) {
        const int64_t in = s.playheadTick() - pat.clip->start;
        if (in >= 0 && in < pat.clip->length) passShift = in - in % pat.clip->loopLength;
    }
    if (chordStrip) drawChordStrip(c, s, x0, x1, y0 - 44.f, kChordStrip - 4.f, view0, view1, passShift, pxPerTick);

    // ---- rows ----
    c.fillRect(x0, y0, x1 - x0, y1 - y0, t.panel);
    {
        // Rows that are not notes of the scale go dark (all-twelve view); the root's rows, or
        // every second group of four pads, are raised a shade so the eye can count from them.
        bool any = false;
        if (map.kind() == RowMap::AllTwelve) {
            for (int i = 0; i < shown; ++i) {
                if (inScale(map.pitchOfRow(rowLow_ + i), a.root, a.scale)) continue;
                if (!any) c.beginPath();
                any = true;
                const float y = midY(2 * (rowLow_ + i));
                c.moveTo(x0, y);
                c.lineTo(x1, y);
            }
            if (any) c.stroke(t.background, rowH, Cap::Butt);
        }
        any = false;
        for (int i = 0; i < shown; ++i) {
            const int p = map.pitchOfRow(rowLow_ + i);
            const bool raise = pads ? ((p - RowMap::kFirstPad) / 4) % 2 == 1 : (p % 12 == a.root % 12);
            if (!raise) continue;
            if (!any) c.beginPath();
            any = true;
            const float y = midY(2 * (rowLow_ + i));
            c.moveTo(x0, y);
            c.lineTo(x1, y);
        }
        if (any) c.stroke(pads ? mix(t.panel, t.body, 0.22f) : kit::raised(), rowH, Cap::Butt);
        c.beginPath();
        for (int i = 1; i < shown; ++i) {
            const float y = y1 - float(i) * rowH;
            c.moveTo(x0, y);
            c.lineTo(x1, y);
        }
        c.stroke(t.background, 1.f, Cap::Butt);
    }

    // ---- grid lines: steps, beats, bars (in a pattern: steps, every fourth, every sixteenth) ----
    for (int pass = 0; pass < 3; ++pass) {
        if (pass == 0 && stepW < 7.f) continue;   // too close to tell apart
        bool any = false;
        if (pat) {
            for (int i = 1; i < pat.clip->steps; ++i) {
                const int kind = i % 16 == 0 ? 2 : (i % 4 == 0 ? 1 : 0);
                if (kind != pass) continue;
                const float x = X(view0 + int64_t(i) * g);
                if (!any) c.beginPath();
                any = true;
                c.moveTo(x, y0);
                c.lineTo(x, y1);
            }
        } else {
            for (int64_t b0 = view0; b0 < view1; b0 += barTicks) {
                const int64_t unit = pass == 0 ? g : (pass == 1 ? beat : barTicks);
                for (int64_t in = 0; in < barTicks; in += unit) {
                    const bool isBar = in == 0, isBeat = in % beat == 0;
                    if (pass == 0 && isBeat) continue;
                    if (pass == 1 && (isBar || !isBeat)) continue;
                    const float x = X(b0 + in);
                    if (!any) c.beginPath();
                    any = true;
                    c.moveTo(x, y0);
                    c.lineTo(x, y1);
                }
            }
        }
        if (!any) continue;
        if (pass == 0) c.stroke(mix(t.panel, t.body, 0.5f), 1.f, Cap::Butt);
        else if (pass == 1) c.stroke(t.body, 1.f, Cap::Butt);
        else c.stroke(mix(t.neutral, t.background, 0.55f), stroke::kHair, Cap::Butt);
    }

    // ---- clips: the tape outside them is dimmed, and each wears a line along its top ----
    {
        int64_t at = view0;
        bool edges = false;
        for (size_t i = 0; i <= lane.clips.size(); ++i) {
            const int64_t from = i < lane.clips.size() ? lane.clips[i]->start : view1;
            const int64_t to = i < lane.clips.size() ? from + lane.clips[i]->length : view1;
            if (to <= view0) continue;
            const int64_t gapEnd = std::min(from, view1);
            if (gapEnd > at) c.fillRect(X(at), y0, X(gapEnd) - X(at), y1 - y0, t.background.alpha(0.62f));
            at = std::max(at, to);
            if (from >= view1) break;
            edges = true;
        }
        if (edges) {
            c.beginPath();
            for (const std::shared_ptr<const Clip>& cp : lane.clips) {
                const int64_t from = cp->start, to = cp->start + cp->length;
                if (to <= view0 || from >= view1) continue;
                const float cx0 = X(std::max(from, view0)), cx1 = X(std::min(to, view1));
                c.moveTo(cx0, y0 + 1.f);
                c.lineTo(cx1, y0 + 1.f);
                if (from >= view0) {
                    c.moveTo(cx0 + 0.75f, y0);
                    c.lineTo(cx0 + 0.75f, y1);
                }
                if (to <= view1) {
                    c.moveTo(cx1 - 0.75f, y0);
                    c.lineTo(cx1 - 0.75f, y1);
                }
            }
            c.stroke(mix(t.neutral, t.background, 0.3f), stroke::kHair, Cap::Butt);
        }
    }

    // ---- the ruler: bar numbers and the loop, or a pattern's step numbers ----
    if (pat) {
        const Clip& pc = *pat.clip;
        const int every = pc.steps > 16 ? 4 : (stepW >= 40.f ? 1 : 4);
        for (int i = 0; i < pc.steps; i += every) {
            char buf[16];
            std::snprintf(buf, sizeof buf, "%d", i + 1);
            const bool four = i % 4 == 0;
            c.text(X(view0 + int64_t(i) * g) + 3.f, y0 - 14.f, buf, Font::Medium, 12.f, four ? kit::dim() : kit::faint(),
                   AlignLeft | AlignBaseline, 1.f);
        }
        // A step that plays by chance: a short meter under its number, full at 100 %. Blue in
        // lock mode's step page, where the blue stick sets it. Two strokes.
        float chance[kMaxPatternSteps];
        bool seen[kMaxPatternSteps] = {}, any = false;
        for (int i = 0; i < kMaxPatternSteps; ++i) chance[i] = -1.f;
        for (const Note& n : pc.notes) {
            if (n.start < 0 || n.start >= pc.loopLength) continue;
            const int i = int(n.start / g);
            if (i >= kMaxPatternSteps || seen[i]) continue;
            seen[i] = true;
            if (n.chance < 100) {
                chance[i] = float(n.chance) / 100.f;
                any = true;
            }
        }
        if (any) {
            const float my = y0 - 9.f, inset = std::min(3.f, stepW * 0.2f);
            for (int pass = 0; pass < 2; ++pass) {
                c.beginPath();
                for (int i = 0; i < pc.steps && i < kMaxPatternSteps; ++i) {
                    if (chance[i] < 0.f) continue;
                    const float a = X(view0 + int64_t(i) * g) + inset, w = stepW - 2.f * inset;
                    c.moveTo(a, my);
                    c.lineTo(a + (pass == 0 ? w : std::max(1.f, w * chance[i])), my);
                }
                if (pass == 0) c.stroke(t.body, 3.f, Cap::Butt);
                else c.stroke(stepPage() ? hueColor(Hue::Blue) : t.neutral, 3.f, Cap::Butt);
            }
        }
    } else {
        for (int64_t b0 = view0; b0 < view1; b0 += barTicks) {
            char buf[16];
            std::snprintf(buf, sizeof buf, "%d", int(b0 / barTicks) + 1);
            // Above the playhead's and the cursor's marks, which sit on the grid's top edge.
            c.text(X(b0) + 3.f, y0 - 14.f, buf, Font::Medium, 12.f, kit::dim(), AlignLeft | AlignBaseline, 1.f);
        }
        if (a.loop && a.loopOut > view0 && a.loopIn < view1) {
            const float lx0 = X(std::max(a.loopIn, view0)), lx1 = X(std::min(a.loopOut, view1));
            c.beginPath();
            c.moveTo(lx0, y0 - 4.f);
            c.lineTo(lx1, y0 - 4.f);
            if (a.loopIn >= view0) {
                c.moveTo(lx0 + 1.f, y0 - 11.f);
                c.lineTo(lx0 + 1.f, y0 - 3.f);
            }
            if (a.loopOut <= view1) {
                c.moveTo(lx1 - 1.f, y0 - 11.f);
                c.lineTo(lx1 - 1.f, y0 - 3.f);
            }
            c.stroke(t.neutral, 2.f, Cap::Butt);
        }
    }

    // ---- notes ----
    // A pattern step's notes with a chance are a paler kind; a ratchet cuts each into as many
    // strokes as it plays, where they play in the step. Neither costs another draw call but the
    // pale kind's one.
    const NoteHit hit = curves ? NoteHit() : under(s);
    const int64_t hitTick = hit ? hit.tick() : -1;
    bars_.clear();
    sounding2_.clear();
    for (const std::shared_ptr<const Clip>& cp : lane.clips) {
        const ToyPlayPtr toyNow = toyPlay(cp, a, toyPads(s, track));   // a toy: the notes it plays, to look at
        const Clip& clip = toyNow ? toyNow->clip : *cp;
        if (clip.start >= view1) break;
        if (clip.start + clip.length <= view0) continue;
        const int32_t pstep = isPattern(clip) ? patternStep(clip) : 0;
        ClipFollower follow(a, clip, pads);
        for (const Note& n : clip.notes) {
            const int64_t from = clip.start + n.start;
            if (from >= view1) break;
            const int64_t to = from + n.length;
            if (to <= view0 || !map.shows(n.pitch)) continue;
            const int sounds = follow.pitch(n, from + (pat && clip.id == pat.clip->id ? passShift : 0));
            if (sounds != n.pitch && map.shows(sounds)) {
                NoteBar b;
                b.y = midY(map.half(sounds));
                b.x0 = std::max(X(from), x0) + 0.75f;
                b.x1 = std::max(std::min(X(to), x1) - 1.5f, b.x0 + 3.f);
                if (b.y >= y0 && b.y <= y1) sounding2_.push_back(b);
            }
            const int half = map.half(n.pitch);
            const float y = midY(half);
            if (y < y0 || y > y1) continue;
            NoteBar b;
            b.y = y;
            NoteRef r;
            r.tick = from;
            r.pitch = n.pitch;
            const bool chosen = (hit && from == hitTick && n.pitch == pitch_) || (!selection_.empty() && selected(r));
            if (chosen) b.kind = kChosen;
            else if (half & 1) b.kind = kBetween;
            else if (pstep > 0 && n.chance < 100) b.kind = kChancy;
            else b.kind = n.velocity < 56 ? kSoft : (n.velocity < 100 ? kMedium : kLoud);
            const int reps = pstep > 0 ? clamp(int(n.ratchet), 1, kMaxNoteRatchet) : 1;
            for (int j = 0; j < reps; ++j) {
                int64_t on = 0, off = n.length;
                if (reps > 1) ratchetSpan(pstep, n.length, reps, j, &on, &off);
                b.x0 = std::max(X(from + on), x0) + 0.75f;
                b.x1 = std::min(X(from + off), x1) - (reps > 1 ? 2.5f : 1.5f);
                if (b.x1 < b.x0 + 3.f) b.x1 = b.x0 + 3.f;
                bars_.push_back(b);
            }
        }
    }
    // Pads are drawn a little thinner than a row, so hits on neighbouring pads stay apart.
    const float thick = pads ? rowH - 9.f : (rowH - 5.f > 3.f ? rowH - 5.f : 3.f);
    const Color tones[kBarKinds] = {mix(t.body, t.neutral, 0.42f), mix(t.body, t.neutral, 0.72f), t.neutral,
                                    mix(t.body, t.neutral, 0.72f), mix(t.body, t.neutral, 0.3f), hueColor(Hue::White)};
    for (int kind = 0; kind < kBarKinds; ++kind) {
        bool any = false;
        for (const NoteBar& b : bars_) {
            if (b.kind != kind) continue;
            if (!any) c.beginPath();
            any = true;
            c.moveTo(b.x0, b.y);
            c.lineTo(b.x1, b.y);
        }
        // A note between two rows is drawn thinner, astride the line between them.
        if (any) c.stroke(tones[kind], kind == kBetween ? thick * 0.55f : thick, Cap::Butt);
    }

    // Where the notes that the chords move sound: a thin bright line on the row each one plays.
    if (!sounding2_.empty()) {
        c.beginPath();
        for (const NoteBar& b : sounding2_) {
            c.moveTo(b.x0, b.y);
            c.lineTo(b.x1, b.y);
        }
        c.stroke(t.neutral, 4.f, Cap::Butt);
    }

    // What is being played and has not reached a clip yet.
    if (s.rec.on && s.rec.track == track && !s.rec.notes.empty() && !pat) {
        bool any = false;
        for (const Note& n : s.rec.notes) {
            const int64_t from = n.start, to = from + n.length;
            if (to <= view0 || from >= view1 || !map.shows(n.pitch)) continue;
            const float y = midY(map.half(n.pitch));
            if (y < y0 || y > y1) continue;
            if (!any) c.beginPath();
            any = true;
            c.moveTo(std::max(X(from), x0), y);
            c.lineTo(std::min(std::max(X(to), X(from) + 3.f), x1), y);
        }
        if (any) c.stroke(t.record, thick * 0.6f, Cap::Butt);
    }

    // ---- the cursor ----
    const bool cursorInView = tick_ >= view0 && tick_ < view1;
    const int cursorHalf = map.shows(pitch_) ? map.half(pitch_) : 0;
    const float cursorY = midY(cursorHalf);
    const Color blue = hueColor(Hue::Blue), green = hueColor(Hue::Green), white = hueColor(Hue::White);
    if (cursorInView) {
        const float cx = X(tick_);
        c.fillRect(cx, y0, stepW, y1 - y0, blue.alpha(touched == 0 && onNotes ? 0.24f : 0.16f));
        c.fillRect(cx, y0 - 6.f, stepW, 5.f, blue);
    }
    if (!curves) {
        c.fillRect(x0, cursorY - rowH * 0.5f, x1 - x0, rowH, green.alpha(touched == 1 && onNotes ? 0.2f : 0.12f));
        c.fillRect(x0 - 6.f, cursorY - rowH * 0.5f, 5.f, rowH, green);
    }

    // The selection being stretched: a frame from where Select went down to the cursor.
    if (selectHeld_ && selectMoved_ && !curves) {
        const int h0 = map.half(std::min(anchorPitch_, pitch_)), h1 = map.half(std::max(anchorPitch_, pitch_));
        const float sx0 = std::max(X(selFrom_), x0), sx1 = std::min(X(selTo_), x1);
        const float sy0 = std::max(midY(h1) - rowH * 0.5f, y0), sy1 = std::min(midY(h0) + rowH * 0.5f, y1);
        if (sx1 > sx0 && sy1 > sy0) c.strokeRect(sx0 + 1.f, sy0 + 1.f, sx1 - sx0 - 2.f, sy1 - sy0 - 2.f, t.neutral, 2.f);
    }

    // The box: round the note under the cursor, or the note that A would place.
    if (!curves) {
        int64_t from = tick_, to = tick_ + int64_t(pendingLength(s));
        if (hit) {
            from = hit.tick();
            to = from + hit.note().length;
        }
        if (to > view0 && from < view1) {
            const float bx0 = std::max(X(from), x0), bx1 = std::min(X(to), x1 + 2.f);
            const float bw = bx1 - bx0 > 6.f ? bx1 - bx0 : 6.f;
            c.strokeRoundedRect(bx0 - 1.f, cursorY - rowH * 0.5f + 0.5f, bw + 1.f, rowH - 1.f, 4.f, white,
                                touched == 2 && onNotes ? 3.5f : 2.5f);
        }
    }

    // ---- the playhead: in a pattern, where it is in the pass it is playing ----
    {
        int64_t now = s.playheadTick();
        bool show = now >= view0 && now <= view1;
        if (pat) {
            const Clip& p = *pat.clip;
            show = now >= p.start && now < p.start + p.length;
            if (show) now = p.start + (now - p.start) % p.loopLength;
        }
        if (show) {
            // R2 + blue moves it, so with the view row showing it wears that row's blue.
            const Color col = s.altRow && !lockMode() ? mix(blue, t.background, 0.25f) : t.neutral;
            const float px = X(now);
            c.line(px, y0 - 2.f, px, y1, col, 2.f, Cap::Butt);
            c.beginPath();
            c.moveTo(px - 6.f, y0 - 12.f);
            c.lineTo(px + 6.f, y0 - 12.f);
            c.lineTo(px, y0 - 3.f);
            c.closePath();
            c.fill(col);
        }
    }

    // ---- the gutter: row names (every pad; the root of each octave) ----
    for (int i = 0; i < shown; ++i) {
        const int p = map.pitchOfRow(rowLow_ + i);
        // The cursor's row is named below, in green; a name right beside it would run into that.
        const int away = 2 * (rowLow_ + i) - cursorHalf;
        if (!curves && away >= -1 && away <= 1) continue;
        if (!pads && p % 12 != a.root % 12) continue;
        const std::string name = rowName(s, p);
        c.text(x0 - 12.f, midY(2 * (rowLow_ + i)) + 1.f, name.c_str(), Font::Medium, 12.f, kit::dim(),
               AlignRight | AlignMiddle, 0.5f);
    }
    if (!curves) {
        const std::string name = rowName(s, pitch_);
        c.text(x0 - 12.f, cursorY + 1.f, name.c_str(), Font::SemiBold, 13.f, green, AlignRight | AlignMiddle, 0.5f);
    }

    // ---- velocity: a meter up the right edge ----
    if (!curves) {
        const int v = hit ? int(hit.note().velocity) : defVelocity_;
        const float mx = x1 + 12.f, top = y1 - (y1 - y0) * float(v) / 127.f;
        c.line(mx, y0, mx, y1, t.body, 4.f, Cap::Butt);
        c.line(mx, top, mx, y1, hueColor(Hue::Orange), touched == 3 && onNotes ? 6.f : 4.f, Cap::Butt);
    }

    // ---- the moves, or a pattern's locks ----
    if (curves) drawCurve(c, s, x0, x1, y1 + 8.f, sc.bottom() - 6.f, view0, view1, pxPerTick, touched);
    else if (pat) drawLocks(c, s, x0, x1, y1 + 8.f, sc.bottom() - 6.f, view0, pxPerTick, lockMode() ? touched : -1);

    // ---- the caption ----
    char title[16], info[112];
    std::snprintf(title, sizeof title, "t%d", (track & 7) + 1);
    const ClipHit clip = clipAt(a, track, tick_);
    const ToyPlayPtr toyHere = toyPlay(clip.clip, a, toyPads(s, track));
    const int count = toyHere ? int(toyHere->clip.notes.size()) : (clip ? int(clip.clip->notes.size()) : 0);
    const char* things = pads ? (count == 1 ? "hit" : "hits") : (count == 1 ? "note" : "notes");
    if (pat) {
        const Clip& pc = *pat.clip;
        char size[24] = "";
        if (g != kPatternStepTicks) std::snprintf(size, sizeof size, " of %s", gridName(int(g)));
        char times[16];
        if (pc.length % pc.loopLength == 0) std::snprintf(times, sizeof times, "%d", int(pc.length / pc.loopLength));
        else std::snprintf(times, sizeof times, "%.1f", double(pc.length) / double(pc.loopLength));
        std::snprintf(info, sizeof info, "pattern  %d steps%s x %s  %d %s", int(pc.steps), size, times, count, things);
    } else if (clip) {
        const int clipBars = int((clip.clip->length + barTicks - 1) / barTicks);
        std::snprintf(info, sizeof info, "%d %s  %d %s", clipBars, clipBars == 1 ? "bar" : "bars", count, things);
    } else {
        std::snprintf(info, sizeof info, "no clip here");
    }
    // How many parameters the clip moves, so they are not forgotten while the strip is away.
    if (const int moves = clip ? curveCount(*clip.clip) : 0) {
        const size_t n = std::strlen(info);
        std::snprintf(info + n, sizeof info - n, "  %d %s", moves, moves == 1 ? "move" : "moves");
    }
    // A clip that follows the chords says how, and what it was written on.
    if (clip && !pads && clip.clip->follow != FollowMode::Off) {
        const size_t n = std::strlen(info);
        const ChordRef& ref = clip.clip->written;
        char name[24];
        capChordName(ref.chord, ref.root, ref.scale, name, int(sizeof name));
        std::snprintf(info + n, sizeof info - n, "  follows %s from %s", clip.clip->follow == FollowMode::Root ? "the root" : "close", name);
    }
    // Laid out as drawRoomCaption lays it out: the room, the track, what is here.
    {
        const float capY = sc.y + 30.f;
        float x = sc.x + layout::kMargin;
        capsAt(c, x, capY, "notes", kit::dim());
        x += capsWide(c, "notes") + 14.f;
        capsAt(c, x, capY, title, t.neutral);
        x += capsWide(c, title) + 14.f;
        capsAt(c, x, capY, info, kit::dim());

        // On the right: what the rows and the columns are, and what the buttons are doing.
        const bool flats = keyPrefersFlats(a.root, a.scale);
        char view[80];
        if (stepPage()) {
            std::snprintf(view, sizeof view, "step: chance, ratchet   page 1 of %d", lockPageCount(s));
        } else if (lockMode()) {
            LockPage lp;
            if (lockPageAt(s, lockPage_, &lp)) {
                char module[32];
                size_t i = 0;
                for (; lp.info->name[i] && i + 1 < sizeof module; ++i) module[i] = lp.info->name[i];
                module[i] = '\0';
                std::snprintf(view, sizeof view, "%s %s%s   page %d of %d", module, lp.info->pages[lp.page].name,
                              s.altRow ? ", row 2" : "", lockPage_ + 1, lockPageCount(s));
            } else {
                std::snprintf(view, sizeof view, "locks");
            }
        } else if (curves) {
            std::snprintf(view, sizeof view, "grid %s", gridName(int(g)));
        } else if (pads) {
            std::snprintf(view, sizeof view, "pads   grid %s", gridName(int(g)));
        } else if (s.prefs.rollAllTwelve) {
            std::snprintf(view, sizeof view, "all twelve   grid %s", gridName(int(g)));
        } else {
            std::snprintf(view, sizeof view, "%s %s   grid %s", pitchClassName(a.root, flats), scaleName(a.scale),
                          gridName(int(g)));
        }
        capsAt(c, x1, capY, view, kit::dim(), AlignRight | AlignBaseline);
        const char* doing = nullptr;
        char picked[32];
        if (lockMode()) doing = "locks";
        else if (curves) doing = "moves";
        else if (stepping) doing = "step entry";
        else if (!selection_.empty()) {
            std::snprintf(picked, sizeof picked, "%d selected", int(selection_.size()));
            doing = picked;
        }
        if (doing) capsAt(c, x1 - capsWide(c, view) - 22.f, capY, doing, white, AlignRight | AlignBaseline);
    }

    // A hold: the ring fills beside the cursor, over everything else.
    if (hold_.holding() != 0) {
        const char* what = "delete clip";
        switch (hold_.holding()) {
        case kHoldDeleteClip: what = pat ? "delete pattern" : "delete clip"; break;
        case kHoldPattern: what = pat ? "to notes" : "make pattern"; break;
        case kHoldClearLocks: what = "clear step"; break;
        case kHoldClearCurve: what = "clear move"; break;
        default: break;
        }
        // Beside the cursor: over the notes, or over the moves.
        const float ringY = curves ? y1 + 0.5f * kCurveStrip : clamp(cursorY, y0 + 30.f, y1 - 30.f);
        kit::holdRing(c, clamp(X(tick_) + 44.f, x0 + 30.f, x1 - 170.f), ringY,
                      hold_.progress(s.time), what);
    }

    if (lane.clips.empty() && !curves) {
        // In the upper part of the grid, clear of the cursor's row in the middle.
        const float cx = (x0 + x1) * 0.5f, cy = y0 + (y1 - y0) * 0.22f;
        kit::caps(c, cx, cy, "nothing on this track yet", 16.f, kit::dim(), AlignCenter | AlignBaseline);
        kit::caps(c, cx, cy + 24.f, pads ? "a puts a hit here; select + a makes a pattern, select + x a toy"
                                              : "a places a note here; select + a makes a pattern, select + x a toy",
                  12.f, kit::dim(), AlignCenter | AlignBaseline);
    }
    if (toyShelf_ >= 0) drawToyShelf(c, toyShelf_);
}

// The lane's chords over the notes, each over its stretch with its name.
void NotesRoom::drawChordStrip(Canvas& c, const Studio& s, float x0, float x1, float top, float h, int64_t view0,
                               int64_t view1, int64_t shift, double pxPerTick) const {
    const Theme& t = theme();
    const Arrangement& a = s.arr();
    const int64_t now = s.playheadTick();
    char name[32];
    for (const ChordEvent& e : a.chords) {
        const int64_t from = std::max(e.start - shift, view0), to = std::min(e.start + e.length - shift, view1);
        if (to <= from) continue;
        const float a0 = float(double(x0) + double(from - view0) * pxPerTick), a1 = float(double(x0) + double(to - view0) * pxPerTick);
        const bool on = now >= e.start && now < e.start + e.length;
        c.fillRoundedRect(a0 + 0.75f, top, std::max(a1 - a0 - 1.5f, 1.f), h, 4.f, mix(t.body, t.neutral, on ? 0.35f : 0.08f));
        const float room = a1 - a0 - 10.f;
        fullChordName(e.chord, a.root, a.scale, name, int(sizeof name));
        if (c.textWidth(name, Font::Medium, 13.f) > room) capChordName(e.chord, a.root, a.scale, name, int(sizeof name));
        if (c.textWidth(name, Font::Medium, 13.f) > room) continue;
        c.text(a0 + 6.f, top + h * 0.5f + 1.f, name, Font::Medium, 13.f, t.neutral, AlignLeft | AlignMiddle);
    }
    (void)x1;
}

void NotesRoom::hints(const Studio& s, std::vector<kit::Hint>& out) const {
    using namespace kit;
    if (toyShelf_ >= 0 || toyShows(s)) {
        toyHints(s, out);
        return;
    }
    if (clipRowShows(s) && !drumGrid(s)) {
        out.push_back(stickHint(1.f, 0.f, "follow chords"));
        out.push_back(stickHint(0.f, 1.f, "written on"));
        out.push_back(capHint2("SEL", "R2", "the clip here", true));
        return;
    }
    const bool drum = drumGrid(s);
    const bool pat = bool(pattern(s));
    const int all = kArmUp | kArmDown | kArmLeft | kArmRight;
    if (lockMode()) {
        if (s.isHeld(Btn::Select)) {
            // On the step page, Y (left) and X (up): chance and ratchet back to always and once.
            out.push_back(faceHint(stepPage() ? 9 : 15, stepPage() ? "chance, ratchet back" : "clear that lock"));
            return;
        }
        // Most needed first: the hint bar drops what does not fit from the end.
        out.push_back(stickHint(0.f, 1.f, stepPage() ? "chance, ratchet" : "lock the step"));
        out.push_back(capHint("L3", "locks off"));
        out.push_back(capHint2("L1", "R1", "page"));
        out.push_back(capHint("A", "hear"));
        out.push_back(capHint("Y", "copy locks"));
        out.push_back(capHint("X", "paste locks"));
        out.push_back(hold_.holding() == kHoldClearLocks ? holdHint("B", "keep holding", "clear step", true)
                                                         : holdHint("B", "", "clear step"));
        out.push_back(capHint("SELECT", "+ colour: clear"));
        out.push_back(dpadHint(kArmLeft | kArmRight, "step"));
        return;
    }
    if (curveMode()) {
        curveHints(s, out);
        return;
    }
    if (s.isHeld(Btn::Select)) {
        const bool onClip = bool(clipAt(s.arr(), s.focus(), tick_));
        out.push_back(dpadHint(all, "select", true));
        if (onClip && !drum) out.push_back(capHint("R2", "follow"));
        out.push_back(capHint("X", onClip ? "all" : "toys"));
        if (!clipSteps_) out.push_back(capHint("Y", "paste"));
        else if (pat && (!selection_.empty() || selectMoved_)) out.push_back(capHint("Y", "fill steps"));
        else out.push_back(capHint("Y", pat ? "paste steps" : "paste notes"));
        out.push_back(hold_.holding() == kHoldDeleteClip ? holdHint("B", "keep holding", pat ? "delete pattern" : "delete clip", true)
                                                         : holdHint("B", "", pat ? "delete pattern" : "delete clip"));
        if (!onClip) out.push_back(capHint("A", "new pattern"));
        else if (hold_.holding() == kHoldPattern) out.push_back(holdHint("A", "keep holding", pat ? "to notes" : "make pattern", true));
        else out.push_back(holdHint("A", "", pat ? "to notes" : "make pattern"));
        out.push_back(capHint2("L1", "R1", "clip"));
        return;
    }
    if (g_.kind == Gesture::Drag) {
        out.push_back(capHint("A", "holding", true));
        out.push_back(dpadHint(all, "drag", true));
        out.push_back(capHint2("L1", "R1", "bar"));
        return;
    }
    if (!selection_.empty()) {
        out.push_back(capHint("A", "hold: move"));
        out.push_back(capHint("B", "delete"));
        out.push_back(capHint("Y", pat ? "copy steps" : "copy"));
        out.push_back(capHint("X", "quantize"));
        out.push_back(capHint("SELECT", "tap: let go"));
        return;
    }
    const bool on = bool(under(s));
    out.push_back(capHint("A", on ? "hold: drag" : (drum ? "hit" : "note")));
    out.push_back(capHint("B", "delete"));
    if (pat) {
        // In a pattern its own controls come before the rest, which the hint bar may drop.
        out.push_back(capHint("L3", "locks"));
        out.push_back(capHint("R3", "moves"));
        out.push_back(capHint("R2", "shape", s.altRow));
        out.push_back(capHint("Y", "copy step"));
        out.push_back(capHint2("L1", "R1", "leave"));
        out.push_back(capHint("SELECT", "select"));
        out.push_back(capHint("X", "quantize"));
        return;
    }
    out.push_back(capHint("R3", "moves"));
    out.push_back(capHint("X", "quantize"));
    out.push_back(capHint2("L1", "R1", "bar"));
    out.push_back(capHint("SELECT", "select"));
    out.push_back(capHint("R2", "view", s.altRow));
}

bool NotesRoom::playHints(const Studio& s, std::vector<kit::Hint>& out) const {
    using namespace kit;
    if (!stepEntry(s)) return false;
    out.push_back(capHint2("L1", "R1", drumGrid(s) ? "bank" : "octave", s.isHeld(Btn::L1) || s.isHeld(Btn::R1)));
    out.push_back(capHint("L2", "tie", s.isHeld(Btn::L2)));
    out.push_back(stickHint(1.f, 0.f, "rest"));
    out.push_back(capHint("START", s.transport ? "stop" : "play"));
    out.push_back(capHint("F1", recordHint(s, false, s.isHeld(Btn::Select)), s.rec.on));
    out.push_back(s.isHeld(Btn::Select) ? capHint("F2", "redo") : capHint("F2", "undo"));
    return true;
}

}  // namespace nr
