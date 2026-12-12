// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/rooms/mix_draw.h"

#include <cmath>
#include <cstdio>
#include <cstring>

#include "audio/master_chain.h"
#include "audio/renderer.h"
#include "ui/kit/draw.h"

namespace nr {
namespace mixui {

namespace {

// ---- the console's layout ----
constexpr float kTrackW = 92.f;                 // eight strips: 0 .. 736
constexpr float kReturnX = kTrackW * 8.f;       // the two returns: 736 .. 880
constexpr float kReturnW = 72.f;
constexpr float kMasterX = kReturnX + 2.f * kReturnW;   // the master: 880 .. 1024
constexpr float kMasterW = 1024.f - kMasterX;
constexpr float kColTop = 48.f + 70.f;
constexpr float kColBottom = 404.f;
constexpr float kColW = 30.f;
constexpr float kPanY = 426.f, kSendAY = 448.f, kSendBY = 466.f, kRailHalf = 28.f;
constexpr float kNumY = 500.f, kMarkY = 526.f;
constexpr float kStripUnity = 0.75f, kMasterUnity = 0.8f;

float levelY(float level) { return kColBottom - (kColBottom - kColTop) * clamp(level, 0.f, 1.f); }

bool sameColor(Color a, Color b) { return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a; }

// Straight strokes collected by ink (colour, width, cap) and sent as one path per ink, in the
// order the inks were first asked for, so what is asked for first lies underneath.
class Strokes {
public:
    int ink(Color c, float width, Cap cap) {
        for (int i = 0; i < inks_; ++i)
            if (sameColor(ink_[i].c, c) && ink_[i].w == width && ink_[i].cap == cap) return i;
        if (inks_ == kMaxInks) return kMaxInks - 1;
        ink_[inks_].c = c;
        ink_[inks_].w = width;
        ink_[inks_].cap = cap;
        return inks_++;
    }
    void add(int ink, float x0, float y0, float x1, float y1) {
        if (n_ == kMaxItems) return;
        Item& it = item_[n_++];
        it.ink = ink;
        it.x0 = x0;
        it.y0 = y0;
        it.x1 = x1;
        it.y1 = y1;
    }
    // A round dot of the ink's width: a stroke too short to see as a line.
    void dot(int ink, float x, float y) { add(ink, x - 0.25f, y, x + 0.25f, y); }
    void flush(Canvas& c) {
        for (int k = 0; k < inks_; ++k) {
            bool any = false;
            for (int i = 0; i < n_; ++i) {
                if (item_[i].ink != k) continue;
                if (!any) c.beginPath();
                any = true;
                c.moveTo(item_[i].x0, item_[i].y0);
                c.lineTo(item_[i].x1, item_[i].y1);
            }
            if (any) c.stroke(ink_[k].c, ink_[k].w, ink_[k].cap);
        }
        n_ = inks_ = 0;
    }

private:
    enum { kMaxItems = 224, kMaxInks = 32 };
    struct Ink {
        Color c;
        float w = 1.f;
        Cap cap = Cap::Butt;
    };
    struct Item {
        int ink;
        float x0, y0, x1, y1;
    };
    Ink ink_[kMaxInks];
    Item item_[kMaxItems];
    int inks_ = 0, n_ = 0;
};

Color meterInk(float peak, bool audible) {
    const Theme& t = theme();
    return peak >= 0.999f ? t.neutral : mix(t.neutral, t.background, audible ? 0.35f : 0.75f);
}

// A pair of meter bars inside a column whose bottom is at kColBottom.
void meterBars(Strokes& st, float colX, float colW, const float pk[2], bool audible) {
    const float barW = (colW - 12.f) * 0.5f, h = kColBottom - kColTop - 10.f;
    for (int ch = 0; ch < 2; ++ch) {
        const float m = kit::meterPos(pk[ch]);
        if (m <= 0.f) continue;
        const float bx = colX + 5.f + barW * 0.5f + float(ch) * (barW + 2.f);
        st.add(st.ink(meterInk(pk[ch], audible), barW, Cap::Butt), bx, kColBottom - 5.f, bx, kColBottom - 5.f - h * m);
    }
}

// The colour of something on the console: bright when this page's main row moves it, dim when
// the R2 row does (and R2 is not held), and the quiet tone when nothing on this page does.
Color markColor(bool onPage, bool r2Row, bool altShowing, int hue) {
    if (!onPage) return kit::dim();
    return r2Row == altShowing ? hueColor(hue) : hueDim(hue);
}

}  // namespace

// ---- the console ----

void drawConsole(Canvas& c, const Studio& s, const MixPage& page, int touched) {
    const Theme& th = theme();
    const Project& pr = s.doc.project();
    const bool levels = page.kind == MixKind::Levels, sends = page.kind == MixKind::Sends;
    const bool out = page.kind == MixKind::Out;
    const bool alt = s.altRow;
    bool anySolo = false;
    for (const Strip& st : pr.strips) anySolo = anySolo || st.solo;

    // The focused strip stands on a lighter ground.
    const int f = s.focus();
    c.fillRoundedRect(kTrackW * float(f) + 5.f, 48.f + 44.f, kTrackW - 10.f, 512.f - 52.f, 12.f, kit::raised());

    Strokes st;
    // Back to front: the columns, then the meters, then the marks that move.
    const int colInk = st.ink(mix(th.panel, th.body, 0.45f), kColW, Cap::Round);
    const int masterColInk = st.ink(mix(th.panel, th.body, 0.45f), 40.f, Cap::Round);
    const int notchInk = st.ink(kit::dim(), stroke::kHair, Cap::Butt);
    const int railInk = st.ink(th.body, 2.f, Cap::Round);
    const int tickInk = st.ink(th.body, stroke::kHair, Cap::Butt);
    const int sendRailInk = st.ink(mix(th.panel, th.body, 0.7f), 5.f, Cap::Round);
    const float capR = kColW * 0.5f;

    for (int t = 0; t < kTracks + 2; ++t) {
        const bool ret = t >= kTracks;
        const float cx = ret ? kReturnX + kReturnW * (float(t - kTracks) + 0.5f) : kTrackW * (float(t) + 0.5f);
        st.add(colInk, cx, kColTop + capR, cx, kColBottom - capR);
        st.add(notchInk, cx - kColW * 0.5f - 7.f, levelY(kStripUnity), cx - kColW * 0.5f - 2.f, levelY(kStripUnity));
    }
    const float mcx = kMasterX + kMasterW * 0.5f - 8.f;
    st.add(masterColInk, mcx, kColTop + 20.f, mcx, kColBottom - 20.f);
    st.add(notchInk, mcx - 27.f, levelY(kMasterUnity), mcx - 22.f, levelY(kMasterUnity));

    // The tracks.
    for (int t = 0; t < kTracks; ++t) {
        const Strip& sp = pr.strips[(size_t)t];
        const float cx = kTrackW * (float(t) + 0.5f);
        const int hue = t & 3;
        const bool onPage = (levels || sends) && t / 4 == page.group;
        const bool audible = !sp.mute && (!anySolo || sp.solo);
        const float pk[2] = {s.live.trackPeak[t][0], s.live.trackPeak[t][1]};
        meterBars(st, cx - kColW * 0.5f, kColW, pk, audible);

        const Color handle = markColor(onPage && levels, false, alt, hue);
        st.add(st.ink(handle, 7.f, Cap::Round), cx - 20.5f, levelY(sp.level), cx + 20.5f, levelY(sp.level));

        st.add(railInk, cx - kRailHalf, kPanY, cx + kRailHalf, kPanY);
        st.add(tickInk, cx, kPanY - 5.f, cx, kPanY + 5.f);
        st.dot(st.ink(markColor(onPage && levels, true, alt, hue), 10.f, Cap::Round),
               cx + (sp.pan - 0.5f) * 2.f * kRailHalf, kPanY);

        for (int k = 0; k < 2; ++k) {
            const float y = k == 0 ? kSendAY : kSendBY;
            st.add(sendRailInk, cx - kRailHalf, y, cx + kRailHalf, y);
            const Color ink = onPage && sends ? markColor(true, k == 1, alt, hue) : kit::faint();
            const float v = clamp(sp.send[k], 0.f, 1.f);
            const float len = 2.f * kRailHalf * v;
            // At zero a send that this page moves still shows its colour, as a dot at the start.
            if (len >= 0.5f) st.add(st.ink(ink, 5.f, Cap::Round), cx - kRailHalf, y, cx - kRailHalf + len, y);
            else if (onPage && sends) st.dot(st.ink(ink, 7.f, Cap::Round), cx - kRailHalf, y);
        }
    }

    // The returns: their level is the out page's blue and green.
    for (int k = 0; k < 2; ++k) {
        const float cx = kReturnX + kReturnW * (float(k) + 0.5f);
        const float pk[2] = {s.live.busPeak[k][0], s.live.busPeak[k][1]};
        const bool has = !pr.master.sendFx[(size_t)k].id.empty();
        meterBars(st, cx - kColW * 0.5f, kColW, pk, has);
        const Color handle = out ? hueColor(k) : kit::dim();
        const float y = levelY(pr.master.sendReturn[k]);
        st.add(st.ink(handle, 7.f, Cap::Round), cx - 18.5f, y, cx + 18.5f, y);
    }

    // The master: its level is the out page's white. Beside the column, the compressor's gain
    // reduction hangs from the top.
    {
        const float pk[2] = {s.live.masterPeak[0], s.live.masterPeak[1]};
        meterBars(st, mcx - 20.f, 40.f, pk, true);
        const Color handle = out ? hueColor(Hue::White) : kit::dim();
        const float y = levelY(pr.master.level);
        st.add(st.ink(handle, 7.f, Cap::Round), mcx - 26.5f, y, mcx + 26.5f, y);
        const float gx = mcx + 34.f;   // 24 dB of reduction fills it
        st.add(st.ink(mix(th.panel, th.body, 0.7f), 4.f, Cap::Butt), gx, kColTop, gx, kColBottom);
        const float gr = clamp(s.live.compReductionDb / 24.f, 0.f, 1.f);
        if (gr > 0.002f)
            st.add(st.ink(mix(th.neutral, th.background, 0.2f), 4.f, Cap::Butt), gx, kColTop, gx,
                   kColTop + (kColBottom - kColTop) * gr);
    }
    st.flush(c);

    // Mute and solo: the boxes not lit as one outline path, the lit ones filled.
    c.beginPath();
    int outlines = 0;
    for (int t = 0; t < kTracks; ++t) {
        const Strip& sp = pr.strips[(size_t)t];
        const float cx = kTrackW * (float(t) + 0.5f);
        const bool on[2] = {sp.mute, sp.solo};
        for (int i = 0; i < 2; ++i) {
            if (on[i]) continue;
            c.roundedRect(cx - 25.25f + float(i) * 28.f, kMarkY - 8.25f, 22.5f, 16.5f, 5.f);
            ++outlines;
        }
    }
    if (outlines > 0) c.stroke(th.body, stroke::kHair);
    char buf[8];
    for (int t = 0; t < kTracks; ++t) {
        const Strip& sp = pr.strips[(size_t)t];
        const float cx = kTrackW * (float(t) + 0.5f);
        const bool focus = t == f;
        std::snprintf(buf, sizeof buf, "%d", t + 1);
        c.text(cx, kNumY, buf, focus ? Font::SemiBold : Font::Medium, 22.f, focus ? th.neutral : kit::dim(),
               AlignCenter | AlignBaseline);
        const bool on[2] = {sp.mute, sp.solo};
        const char* const marks[2] = {"M", "S"};
        for (int i = 0; i < 2; ++i) {
            const float bx = cx - 26.f + float(i) * 28.f;
            if (on[i]) c.fillRoundedRect(bx, kMarkY - 9.f, 24.f, 18.f, 5.f, th.neutral);
            c.text(bx + 12.f, kMarkY + 0.5f, marks[i], Font::SemiBold, 11.f, on[i] ? th.background : kit::dim(),
                   AlignCenter | AlignMiddle);
        }
    }
    // Which rail is which, once, by the first strip.
    kit::caps(c, 7.f, kSendAY + 4.f, "a", 10.f, kit::faint(), AlignLeft | AlignBaseline);
    kit::caps(c, 7.f, kSendBY + 4.f, "b", 10.f, kit::faint(), AlignLeft | AlignBaseline);

    // The returns' names and their effects.
    for (int k = 0; k < 2; ++k) {
        const float cx = kReturnX + kReturnW * (float(k) + 0.5f);
        const ModuleState& ms = pr.master.sendFx[(size_t)k];
        const ModuleInfo* info = ms.id.empty() ? nullptr : s.registry.find(ms.id.c_str());
        c.text(cx, kNumY, k == 0 ? "A" : "B", Font::Medium, 22.f, out ? hueColor(k) : kit::dim(), AlignCenter | AlignBaseline);
        kit::caps(c, cx, kMarkY + 4.f, info ? info->name : (ms.id.empty() ? "empty" : "missing"), 10.f,
                  info ? kit::dim() : kit::faint(), AlignCenter | AlignBaseline);
    }
    kit::caps(c, mcx, kNumY - 4.f, "master", 13.f, out ? hueColor(Hue::White) : kit::dim(), AlignCenter | AlignBaseline);
    kit::caps(c, mcx + 34.f, kColBottom + 18.f, "gr", 9.f, kit::faint(), AlignCenter | AlignBaseline);
    // What the master chain is doing, in words only while it does it.
    const char* chain = nullptr;
    if (s.live.limiterGain < 0.97f) chain = "limit";
    else if (s.live.compReductionDb > 0.05f) chain = "comp";
    if (chain) kit::caps(c, mcx, kMarkY + 4.f, chain, 11.f, th.neutral, AlignCenter | AlignBaseline);
    (void)touched;
}

// ---- the EQ ----

namespace {

constexpr float kPlotX = 96.f, kPlotW = 832.f, kPlotTop = 132.f, kPlotH = 320.f;
constexpr float kPxPerDb = 10.f;   // +-12 dB in 120 px, the plot spanning +-16 dB

float freqX(float hz) { return kPlotX + kPlotW * std::log(hz / 20.f) / std::log(1000.f); }
float dbY(float db) { return kPlotTop + kPlotH * 0.5f - clamp(db, -16.f, 16.f) * kPxPerDb; }

float curveFreq(int i) { return 20.f * std::pow(1000.f, float(i) / float(EqCurve::kPoints - 1)); }

}  // namespace

void drawEqView(Canvas& c, const Studio& s, int touched, EqCurve& curve) {
    const Theme& th = theme();
    const Master& m = s.doc.project().master;
    bool stale = false;
    for (int i = 0; i < 4; ++i) stale = stale || curve.key[i] != m.eq[i];
    if (stale) {
        float hz[EqCurve::kPoints];
        for (int i = 0; i < EqCurve::kPoints; ++i) hz[i] = curveFreq(i);
        BusEq::responseDb(eqGainDb(m.eq[0]), eqGainDb(m.eq[1]), eqMidHz(m.eq[3]), eqGainDb(m.eq[2]), hz, curve.db,
                          EqCurve::kPoints, (float)kSampleRate);
        for (int i = 0; i < 4; ++i) curve.key[i] = m.eq[i];
    }

    // The grid: octaves faint, 0 dB and +-12 dB marked.
    Strokes st;
    const int gridInk = st.ink(kit::faint().alpha(0.5f), stroke::kHair, Cap::Butt);
    const int zeroInk = st.ink(th.body, stroke::kHair, Cap::Butt);
    const float bottom = kPlotTop + kPlotH;
    for (float hz : {50.f, 100.f, 200.f, 500.f, 1000.f, 2000.f, 5000.f, 10000.f})
        st.add(gridInk, freqX(hz), kPlotTop, freqX(hz), bottom);
    st.add(gridInk, kPlotX, dbY(12.f), kPlotX + kPlotW, dbY(12.f));
    st.add(gridInk, kPlotX, dbY(-12.f), kPlotX + kPlotW, dbY(-12.f));
    st.add(zeroInk, kPlotX, dbY(0.f), kPlotX + kPlotW, dbY(0.f));
    // The bell's frequency: a white line through the whole plot.
    const float midHz = eqMidHz(m.eq[3]);
    st.add(st.ink(hueColor(Hue::White), touched == 2 ? stroke::kBold : 2.f, Cap::Butt), freqX(midHz), kPlotTop,
           freqX(midHz), bottom);
    st.flush(c);
    kit::caps(c, freqX(100.f), bottom + 22.f, "100", 11.f, kit::faint(), AlignCenter | AlignBaseline);
    kit::caps(c, freqX(1000.f), bottom + 22.f, "1k", 11.f, kit::faint(), AlignCenter | AlignBaseline);
    kit::caps(c, freqX(10000.f), bottom + 22.f, "10k", 11.f, kit::faint(), AlignCenter | AlignBaseline);

    // The curve, its area glowing with the level leaving the master.
    const float level = kit::meterPos(std::fmax(s.live.masterPeak[0], s.live.masterPeak[1]));
    c.beginPath();
    c.moveTo(kPlotX, dbY(0.f));
    for (int i = 0; i < EqCurve::kPoints; ++i) c.lineTo(freqX(curveFreq(i)), dbY(curve.db[i]));
    c.lineTo(kPlotX + kPlotW, dbY(0.f));
    c.closePath();
    c.fill(th.neutral.alpha(0.08f + 0.22f * level));
    c.beginPath();
    for (int i = 0; i < EqCurve::kPoints; ++i) {
        const float x = freqX(curveFreq(i)), y = dbY(curve.db[i]);
        if (i == 0) c.moveTo(x, y);
        else c.lineTo(x, y);
    }
    c.stroke(th.neutral, stroke::kLine);

    // The three gains, each a dot on the curve where its band has its say.
    const float at[3] = {35.f, midHz, 16000.f};
    const int hues[3] = {0, 1, 3};
    for (int b = 0; b < 3; ++b) {
        const float idx = std::log(at[b] / 20.f) / std::log(1000.f) * float(EqCurve::kPoints - 1);
        const int i0 = clamp((int)idx, 0, EqCurve::kPoints - 2);
        const float fr = clamp(idx - float(i0), 0.f, 1.f);
        const float db = curve.db[i0] + (curve.db[i0 + 1] - curve.db[i0]) * fr;
        const float x = freqX(at[b]), y = dbY(db);
        if (touched == hues[b]) c.strokeCircle(x, y, 15.f, hueColor(hues[b]), stroke::kHair);
        c.fillCircle(x, y, 8.f, hueColor(hues[b]));
    }
}

// ---- the compressor ----

void drawCompView(Canvas& c, const Studio& s, int touched) {
    const Theme& th = theme();
    const Master& m = s.doc.project().master;
    const float thr = compThresholdDb(m.comp[0]), ratio = compRatio(m.comp[1]);
    const float makeup = compMakeupDb(m.comp[4]);
    const bool off = ratio < 1.005f;

    // Left: what comes out for what goes in: -48 .. 0 dB in across, -48 .. +12 dB out up, so
    // the make-up has room above 0 dB.
    const float gx = 112.f, gy = 132.f, gs = 320.f;
    auto px = [&](float db) { return gx + gs * (clamp(db, -48.f, 0.f) + 48.f) / 48.f; };
    auto py = [&](float db) { return gy + gs - gs * (clamp(db, -48.f, 12.f) + 48.f) / 60.f; };
    Strokes st;
    const int frameInk = st.ink(th.body, stroke::kHair, Cap::Butt);
    st.add(frameInk, gx, gy, gx, gy + gs);
    st.add(frameInk, gx, gy + gs, gx + gs, gy + gs);
    st.add(st.ink(kit::faint().alpha(0.6f), stroke::kHair, Cap::Butt), gx, py(-48.f), px(0.f), py(0.f));   // 1:1
    // The threshold is the main row's blue; the make-up, a rise at the right edge from 0 dB,
    // the R2 row's.
    st.add(st.ink(s.altRow ? hueDim(0) : hueColor(Hue::Blue), touched == 0 && !s.altRow ? stroke::kBold : 2.f,
                  Cap::Butt),
           px(thr), gy, px(thr), gy + gs);
    st.add(st.ink(kit::faint(), stroke::kHair, Cap::Butt), gx + gs + 6.f, py(0.f), gx + gs + 22.f, py(0.f));
    if (makeup > 0.05f || s.altRow)
        st.add(st.ink(s.altRow ? hueColor(Hue::Blue) : hueDim(0), touched == 0 && s.altRow ? stroke::kBold : stroke::kLine,
                      Cap::Butt),
               gx + gs + 14.f, py(0.f), gx + gs + 14.f, py(makeup));
    st.flush(c);
    // The curve: neutral up to where the knee begins, green (the ratio) from there on.
    const float kneeAt = clamp(thr - BusComp::kKneeDb * 0.5f, -48.f, 0.f);
    for (int part = 0; part < 2; ++part) {
        const float from = part == 0 ? -48.f : kneeAt, to = part == 0 ? kneeAt : 0.f;
        if (to - from < 0.01f) continue;
        c.beginPath();
        const int n = 24;
        for (int i = 0; i <= n; ++i) {
            const float in = from + (to - from) * float(i) / float(n);
            const float outDb = in - BusComp::reductionFor(in, thr, ratio) + makeup;
            if (i == 0) c.moveTo(px(in), py(outDb));
            else c.lineTo(px(in), py(outDb));
        }
        const bool green = part == 1 && !off;
        c.stroke(green ? hueColor(Hue::Green) : th.neutral,
                 green && touched == 1 && !s.altRow ? stroke::kBold : stroke::kLine);
    }
    // Where the signal is on the curve while it is being squeezed.
    const float gr = s.live.compReductionDb;
    if (!off && gr > 0.05f) {
        const float slope = 1.f - 1.f / ratio, knee = BusComp::kKneeDb;
        float in = thr + gr / slope;
        if (gr < slope * knee * 0.5f) in = thr - knee * 0.5f + std::sqrt(2.f * knee * gr / slope);
        c.fillCircle(px(in), py(in - gr + makeup), 7.f, th.neutral);
    }

    // Right: the gain reduction now, as a bar falling from the top, and the shape the attack
    // (white) and release (orange) give a burst.
    const float bx = 520.f, by = gy, bh = gs;
    c.fillRoundedRect(bx, by, 22.f, bh, 6.f, mix(th.panel, th.body, 0.45f));
    const float grh = bh * clamp(gr / 24.f, 0.f, 1.f);
    if (grh > 1.f) c.fillRoundedRect(bx + 4.f, by + 4.f, 14.f, grh - 4.f > 2.f ? grh - 4.f : 2.f, 3.f, th.neutral);
    char buf[24];
    std::snprintf(buf, sizeof buf, "%.1f", gr > 0.05f ? -gr : 0.0f);
    c.text(bx + 11.f, by + bh + 30.f, buf, Font::Light, 22.f, gr > 0.05f ? th.neutral : kit::dim(), AlignCenter | AlignBaseline);

    const float ex = 600.f, ew = 360.f, top = gy + 40.f, depth = 160.f;
    const float aw = 30.f + 110.f * clamp(m.comp[2], 0.f, 1.f);    // attack, 1 .. 100 ms
    const float rw = 60.f + 170.f * clamp(m.comp[3], 0.f, 1.f);    // release, 20 .. 2000 ms
    const float hold = ew - 40.f - aw - rw;
    const float d = off ? 0.f : depth;
    Strokes env;
    const int base = env.ink(th.body, stroke::kHair, Cap::Butt);
    env.add(base, ex, top, ex + ew, top);
    env.flush(c);
    // Flat, a fall over the attack, held, a rise over the release, flat again.
    float x = ex + 20.f;
    c.beginPath();
    c.moveTo(ex, top);
    c.lineTo(x, top);
    for (int i = 1; i <= 10; ++i) c.lineTo(x + aw * float(i) / 10.f, top + d * (1.f - std::exp(-3.f * float(i) / 10.f)) / 0.95f);
    c.stroke(hueColor(Hue::White), touched == 2 ? stroke::kBold : stroke::kLine);
    x += aw;
    c.line(x, top + d, x + hold, top + d, th.neutral, stroke::kLine);
    x += hold;
    c.beginPath();
    c.moveTo(x, top + d);
    for (int i = 1; i <= 12; ++i) c.lineTo(x + rw * float(i) / 12.f, top + d * std::exp(-3.f * float(i) / 12.f));
    c.lineTo(ex + ew, top);
    c.stroke(hueColor(Hue::Orange), touched == 3 ? stroke::kBold : stroke::kLine);
}

// ---- buses ----

void drawBusMeter(Canvas& c, const Studio& s, int bus) {
    const Theme& th = theme();
    // At the right edge, out of the scene's way: a slim column with the bus's return meter.
    const float x = 1024.f - 34.f, w = 20.f, top = kColTop, bottom = kColBottom;
    c.fillRoundedRect(x, top, w, bottom - top, 6.f, th.background.alpha(0.7f));
    Strokes st;
    if (bus == kBusMaster) {
        const float pk[2] = {s.live.masterPeak[0], s.live.masterPeak[1]};
        for (int ch = 0; ch < 2; ++ch) {
            const float mpos = kit::meterPos(pk[ch]);
            if (mpos > 0.f)
                st.add(st.ink(meterInk(pk[ch], true), 6.f, Cap::Butt), x + 6.f + 8.f * float(ch), bottom - 4.f,
                       x + 6.f + 8.f * float(ch), bottom - 4.f - (bottom - top - 8.f) * mpos);
        }
    } else {
        for (int ch = 0; ch < 2; ++ch) {
            const float pk = s.live.busPeak[bus][ch];
            const float mpos = kit::meterPos(pk);
            if (mpos > 0.f)
                st.add(st.ink(meterInk(pk, true), 6.f, Cap::Butt), x + 6.f + 8.f * float(ch), bottom - 4.f,
                       x + 6.f + 8.f * float(ch), bottom - 4.f - (bottom - top - 8.f) * mpos);
        }
    }
    st.flush(c);
    kit::caps(c, x + w * 0.5f, bottom + 22.f, bus == kBusA ? "a" : (bus == kBusB ? "b" : "out"), 11.f, kit::dim(),
              AlignCenter | AlignBaseline);
}

void drawEmptyBus(Canvas& c, int bus) {
    const Theme& t = theme();
    const Rect a = layout::kScene;
    const float w = 360.f, h = 150.f;
    const float x = a.cx() - w * 0.5f, y = a.cy() - h * 0.5f - 10.f;
    // A dashed outline, as an empty socket: every dash in one path.
    const float dash = 10.f, gap = 8.f;
    c.beginPath();
    for (float d = x + 12.f; d < x + w - 12.f; d += dash + gap) {
        const float e = d + dash < x + w - 12.f ? d + dash : x + w - 12.f;
        c.moveTo(d, y);
        c.lineTo(e, y);
        c.moveTo(d, y + h);
        c.lineTo(e, y + h);
    }
    for (float d = y + 12.f; d < y + h - 12.f; d += dash + gap) {
        const float e = d + dash < y + h - 12.f ? d + dash : y + h - 12.f;
        c.moveTo(x, d);
        c.lineTo(x, e);
        c.moveTo(x + w, d);
        c.lineTo(x + w, e);
    }
    c.stroke(t.body, 2.f, Cap::Butt);
    // Small capitals written out in capitals, as kit::caps would draw them, so the frame makes
    // no strings on the heap.
    static const char* const kWhat[3] = {"SEND A IS EMPTY", "SEND B IS EMPTY", "MASTER FX IS EMPTY"};
    c.text(a.cx(), y + h * 0.5f - 4.f, kWhat[clamp(bus, 0, 2)], Font::Medium, 16.f, kit::dim(), AlignCenter | AlignBaseline,
           type::kLabelSpacing);
    c.text(a.cx(), y + h * 0.5f + 24.f, "HOLD SELECT: PICK AN EFFECT", Font::Medium, 12.f, kit::faint(),
           AlignCenter | AlignBaseline, 1.5f);
}

void drawPickList(Canvas& c, const PickList& v) {
    // As the SOUND room's pick list (ui/sound/sound_lists.h), without the patch row.
    const Theme& t = theme();
    const Rect a = layout::kScene;
    const float x = a.x + layout::kMargin, w = 470.f;
    const float head = 50.f, rowH = 46.f, blurbH = 56.f;
    const float h = head + rowH * float(v.count) + blurbH;
    const float y = a.y + 44.f;

    c.save();
    c.setAlpha(v.alpha);
    c.fillRect(a.x, a.y, a.w, a.h, t.background.alpha(0.5f));
    c.fillRoundedRect(x, y, w, h, 14.f, t.panel);
    c.strokeRoundedRect(x + 0.75f, y + 0.75f, w - 1.5f, h - 1.5f, 14.f, t.body, stroke::kHair);
    kit::caps(c, x + 24.f, y + 32.f, v.title, 14.f, kit::dim());
    kit::dpadGlyph(c, x + w - 48.f, y + 27.f, kit::kArmUp | kit::kArmDown, false);
    // Upwards, the first choice at the bottom: Select + D-pad up steps to the next one.
    for (int i = 0; i < v.count; ++i) {
        const float ry = y + head + rowH * float(v.count - 1 - i);
        const bool cur = i == v.current;
        if (cur) {
            c.fillRoundedRect(x + 10.f, ry + 3.f, w - 20.f, rowH - 6.f, 9.f, kit::raised());
            c.fillRoundedRect(x + 16.f, ry + 13.f, 4.f, rowH - 26.f, 2.f, t.neutral);
        }
        const ModuleInfo* m = v.choices[i];
        c.text(x + 30.f, ry + rowH * 0.5f + 8.5f, m ? m->name : "empty", Font::Regular, type::kBody,
               cur ? t.neutral : kit::dim());
    }
    const float by = y + head + rowH * float(v.count);
    const char* blurb = "";
    if (v.current >= 0 && v.current < v.count)
        blurb = v.choices[v.current] ? v.choices[v.current]->blurb : "Nothing here. The bus stays quiet.";
    if (blurb && blurb[0]) kit::fitText(c, x + 30.f, by + 32.f, blurb, Font::Light, 18.f, w - 60.f, kit::dim());
    c.restore();
}

void drawCaption(Canvas& c, const std::string& title, const std::string& pageName, const MixPage* pages, int count,
                 int page) {
    const Theme& t = theme();
    const float y = layout::kScene.y + 30.f;
    float x = layout::kScene.x + layout::kMargin;
    kit::caps(c, x, y, "mix", 12.f, kit::dim());
    x += kit::capsWidth(c, "mix", 12.f) + 14.f;
    if (!title.empty()) {
        kit::caps(c, x, y, title, 12.f, t.neutral);
        x += kit::capsWidth(c, title, 12.f) + 14.f;
    }
    kit::caps(c, x, y, pageName, 12.f, kit::dim());
    x += kit::capsWidth(c, pageName, 12.f) + 12.f;
    // One mark per page, a wider gap between sections; the rings in one path.
    float cx = x + 4.f, here = -1.f;
    c.beginPath();
    for (int i = 0; i < count; ++i) {
        if (i > 0 && pages[i].section() != pages[i - 1].section()) cx += 7.f;
        if (i == page) here = cx;
        else c.circle(cx, y - 4.5f, 3.f);
        cx += 12.f;
    }
    c.stroke(kit::dim(), 1.f);
    if (here >= 0.f) c.fillCircle(here, y - 4.5f, 3.5f, t.neutral);
}

}  // namespace mixui
}  // namespace nr
