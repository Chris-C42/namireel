// SPDX-License-Identifier: GPL-3.0-or-later
// Frame times over a stretch of a run, and the log lines made from them.
//
//   namireel: last minute: 3600 frames in 60.0 s (60.0 fps), longest frame 21.0 ms, 3 over 25 ms;
//       draw to swap 9.1/30.2 ms avg/worst (draw 3.0/8.0, flush 1.1/4.0, swap 5.0/25.0)
//   namireel: canvas: last minute: per frame 180 draw calls from 41 fills, 77 strokes, 120 subpaths,
//       22 texts, 30 measures
//
// "draw" is App::draw (the app's own work and NanoVG building its triangles), "flush" is
// GlCanvas::endFrame (NanoVG handing them to GL), and "swap" is the buffer swap, which is
// where a GPU that is behind, or a display being waited for, shows up. With --time-canvas the
// canvas line also says how the draw time splits between fills, strokes, and text.
#pragma once

#include <cstdio>

#include "platform/gl_canvas.h"

namespace nr {
namespace plat {

constexpr double kSlowFrame = 0.025;   // a frame longer than this counts as slow (60 Hz is 16.7 ms)

struct TimeSpan {
    double sum = 0.0, worst = 0.0;
    void add(double seconds) {
        sum += seconds;
        if (seconds > worst) worst = seconds;
    }
    double avgMs(long n) const { return n > 0 ? sum * 1000.0 / double(n) : 0.0; }
    double worstMs() const { return worst * 1000.0; }
};

struct FrameStats {
    long frames = 0;         // frame lengths measured, from one frame's start to the next
    long slow = 0;
    double longest = 0.0;
    long drawn = 0;          // frames drawn
    TimeSpan draw, flush, swap, present;   // present: the three together
    CanvasStats canvas;      // sums over the drawn frames

    void addLength(double dt) {
        ++frames;
        if (dt > kSlowFrame) ++slow;
        if (dt > longest) longest = dt;
    }

    void addDrawn(double drawSeconds, double flushSeconds, double swapSeconds, const CanvasStats& c) {
        ++drawn;
        draw.add(drawSeconds);
        flush.add(flushSeconds);
        swap.add(swapSeconds);
        present.add(drawSeconds + flushSeconds + swapSeconds);
        canvas.fills += c.fills;
        canvas.strokes += c.strokes;
        canvas.subpaths += c.subpaths;
        canvas.texts += c.texts;
        canvas.measures += c.measures;
        canvas.drawCalls += c.drawCalls;
        canvas.fillSeconds += c.fillSeconds;
        canvas.strokeSeconds += c.strokeSeconds;
        canvas.textSeconds += c.textSeconds;
        canvas.measureSeconds += c.measureSeconds;
    }

    // `seconds` of wall time; 0 leaves the frame rate out (scripted runs have no real one).
    void print(const char* what, double seconds, bool timedCanvas) const {
        if (seconds > 0.0)
            std::printf("namireel: %s: %ld frames in %.1f s (%.1f fps), longest frame %.1f ms, %ld over %.0f ms; ", what,
                        frames, seconds, double(frames) / seconds, longest * 1000.0, slow, kSlowFrame * 1000.0);
        else
            std::printf("namireel: %s: %ld frames drawn; ", what, drawn);
        std::printf("draw to swap %.1f/%.1f ms avg/worst (draw %.1f/%.1f, flush %.1f/%.1f, swap %.1f/%.1f)\n",
                    present.avgMs(drawn), present.worstMs(), draw.avgMs(drawn), draw.worstMs(), flush.avgMs(drawn),
                    flush.worstMs(), swap.avgMs(drawn), swap.worstMs());
        const double n = drawn > 0 ? double(drawn) : 1.0;
        std::printf("namireel: canvas: %s: per frame %.0f draw calls from %.0f fills, %.0f strokes, %.0f subpaths, "
                    "%.0f texts, %.0f measures",
                    what, double(canvas.drawCalls) / n, double(canvas.fills) / n, double(canvas.strokes) / n,
                    double(canvas.subpaths) / n, double(canvas.texts) / n, double(canvas.measures) / n);
        if (timedCanvas)
            std::printf("; ms per frame: fills %.2f, strokes %.2f, text %.2f, measures %.2f",
                        canvas.fillSeconds * 1000.0 / n, canvas.strokeSeconds * 1000.0 / n,
                        canvas.textSeconds * 1000.0 / n, canvas.measureSeconds * 1000.0 / n);
        std::printf("\n");
        std::fflush(stdout);
    }
};

}  // namespace plat
}  // namespace nr
