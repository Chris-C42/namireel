// SPDX-License-Identifier: GPL-3.0-or-later
// The test card: a diagnostic App that uses nothing but the Canvas and the InputFrame, so it
// checks the platform layer on its own. It draws the screen frame from DESIGN.md section 4 and
// every kind of drawing the Canvas offers, shows the live controls, and plays a 440 Hz tone
// while A is held. Built as its own program, namireel_testcard.
#include "app/app.h"

#include <atomic>
#include <cmath>
#include <cstdio>

#include "core/types.h"

namespace nr {

namespace {

// The palette of DESIGN.md section 8.
const Color kBg = rgb(0x0B0B0E);
const Color kPanel = rgb(0x14141A);
const Color kBody = rgb(0x34324A);
const Color kNeutral = rgb(0xB9B4D0);
const Color kHue[4] = {rgb(0x5B8CFF), rgb(0x2EE6A6), rgb(0xF2EFE6), rgb(0xFF7A3D)};   // blue, green, white, orange
const Color kDim = mix(kNeutral, kBg, 0.42f);

const float kPi = 3.14159265358979f;
const float kHair = 1.5f;
const float kLine = 3.f;

// The four test parameters, one per control colour, each driving one thing on the card.
const char* const kParamName[4] = {"MARKER", "SWELL", "SWEEP", "GLOW"};
const char* const kParamAxis[4] = {"LEFT STICK X", "LEFT STICK Y", "RIGHT STICK X", "RIGHT STICK Y"};
const Btn kFineButton[4] = {Btn::Y, Btn::X, Btn::B, Btn::A};

const float kToneHz = 440.f;
const float kToneLevel = 0.1f;   // quiet: -20 dBFS

void label(Canvas& c, float x, float y, const char* text, Color col = kDim, int align = AlignLeft | AlignBaseline) {
    c.text(x, y, text, Font::Medium, 14.f, col, align, 2.f);
}

void tile(Canvas& c, float x, float y, float w, float h, const char* name) {
    c.strokeRoundedRect(x, y, w, h, 12.f, kBody, kHair);
    label(c, x + 18.f, y + 28.f, name);
}

// A button drawn as a small rounded box with its name; filled while held.
void pill(Canvas& c, float x, float y, float w, float h, const char* name, bool held) {
    if (held) c.fillRoundedRect(x, y, w, h, 6.f, kNeutral);
    else c.strokeRoundedRect(x, y, w, h, 6.f, kBody, kHair);
    c.text(x + w * 0.5f, y + h * 0.5f, name, Font::Medium, 12.f, held ? kBg : kDim, AlignCenter | AlignMiddle, 1.f);
}

}  // namespace

struct App::Impl {
    AppConfig config;
    InputFrame in;
    double time = 0.0;
    long frames = 0;
    float value[4] = {0.35f, 0.5f, 0.65f, 0.5f};
    int latencyFrames = 0;

    // Audio thread.
    std::atomic<bool> toneOn{false};
    float rotC = 1.f, rotS = 0.f;   // one sample's rotation at kToneHz
    float oscX = 1.f, oscY = 0.f;
    float gain = 0.f;

    void drawStatus(Canvas& c);
    void drawScene(Canvas& c);
    void drawType(Canvas& c, float x, float y);
    void drawStrokes(Canvas& c, float x, float y);
    void drawFills(Canvas& c, float x, float y);
    void drawMotion(Canvas& c, float x, float y);
    void drawInput(Canvas& c, float x, float y);
    void drawParams(Canvas& c);
    void drawHints(Canvas& c);
};

App::App(const AppConfig& config) : impl_(new Impl()) {
    impl_->config = config;
    const float w = 2.f * kPi * kToneHz / float(kSampleRate);
    impl_->rotC = std::cos(w);
    impl_->rotS = std::sin(w);
}

App::~App() {}

void App::input(const InputFrame& frame) {
    Impl& s = *impl_;
    s.in = frame;
    s.toneOn.store(frame.isHeld(Btn::A), std::memory_order_relaxed);

    // Fine adjust: hold a colour's button, D-pad left/right for one step, up/down for ten.
    for (int h = 0; h < 4; ++h) {
        if (!frame.isHeld(kFineButton[h])) continue;
        float d = 0.f;
        if (frame.wasPressed(Btn::Right)) d += 0.01f;
        if (frame.wasPressed(Btn::Left)) d -= 0.01f;
        if (frame.wasPressed(Btn::Up)) d += 0.10f;
        if (frame.wasPressed(Btn::Down)) d -= 0.10f;
        s.value[h] = clamp(s.value[h] + d, 0.f, 1.f);
    }
}

void App::update(double dt) {
    Impl& s = *impl_;
    s.time += dt;
    ++s.frames;

    // Sticks are rate controls: the further the push, the faster the value moves.
    const float axis[4] = {s.in.lx, s.in.ly, s.in.rx, s.in.ry};
    for (int h = 0; h < 4; ++h) {
        const float a = axis[h];
        const float rate = a * std::fabs(a) * 0.8f;   // full throw crosses the range in 1.25 s
        s.value[h] = clamp(s.value[h] + rate * float(dt), 0.f, 1.f);
    }
}

void App::draw(Canvas& c) {
    Impl& s = *impl_;
    s.drawStatus(c);
    s.drawScene(c);
    s.drawParams(c);
    s.drawHints(c);
}

void App::renderAudio(float* out, int frames, const float* in) {
    Impl& s = *impl_;
    const float target = s.toneOn.load(std::memory_order_relaxed) ? kToneLevel : 0.f;
    const float step = kToneLevel / (0.005f * float(kSampleRate));   // 5 ms fade, so no clicks

    for (int i = 0; i < frames; ++i) {
        if (s.gain < target) s.gain = s.gain + step > target ? target : s.gain + step;
        else if (s.gain > target) s.gain = s.gain - step < target ? target : s.gain - step;

        float v = 0.f;
        if (s.gain > 0.f) {
            v = s.oscY * s.gain;
            const float nx = s.oscX * s.rotC - s.oscY * s.rotS;
            s.oscY = s.oscX * s.rotS + s.oscY * s.rotC;
            s.oscX = nx;
        } else {
            s.oscX = 1.f;   // every note starts at the same phase
            s.oscY = 0.f;
        }
        out[i * 2] = v;
        out[i * 2 + 1] = v;
    }
    // Keep the rotating pair on the unit circle.
    const float k = 0.5f * (3.f - (s.oscX * s.oscX + s.oscY * s.oscY));
    s.oscX *= k;
    s.oscY *= k;
}

void App::setOutputLatency(int frames) { impl_->latencyFrames = frames; }
void App::setAudioHealth(const AudioHealth&) {}
uint64_t App::audioCpus() const { return 0; }   // its one audio thread goes where the system likes
int App::runTool(const AppConfig&, const std::vector<std::string>&) { return -1; }
void App::setCapture(CaptureDevice*) {}   // the test card records nothing
bool App::wantsQuit() const { return false; }
int App::exitCode() const { return 0; }
void App::saveNow() {}
bool App::selectSheetRow(const std::string&) { return false; }   // no system sheet here
void App::showWelcome(const std::string&) {}                    // no welcome here
void App::putChords(const std::vector<int>&) {}

// --- status strip: 48 px ---

void App::Impl::drawStatus(Canvas& c) {
    c.fillRect(0.f, 0.f, kCanvasW, 48.f, kPanel);
    c.line(0.f, 48.f, kCanvasW, 48.f, kBody, kHair, Cap::Butt);

    const float base = 31.f;
    c.text(24.f, base, "NAMIREEL", Font::SemiBold, 18.f, kNeutral, AlignLeft | AlignBaseline, 2.f);
    const float w = c.textWidth("NAMIREEL", Font::SemiBold, 18.f, 2.f);
    c.text(24.f + w + 14.f, base, "TEST CARD", Font::Regular, 18.f, kDim, AlignLeft | AlignBaseline, 2.f);

    char buf[64];
    const int centis = int(time * 100.0);
    std::snprintf(buf, sizeof(buf), "%02d:%02d.%02d", centis / 6000, (centis / 100) % 60, centis % 100);
    c.text(512.f, base, buf, Font::Medium, 18.f, kNeutral, AlignCenter | AlignBaseline, 1.f);

    std::snprintf(buf, sizeof(buf), "FRAME %ld", frames);
    c.text(1000.f, base, buf, Font::Regular, 18.f, kDim, AlignRight | AlignBaseline, 2.f);

    if (latencyFrames > 0)
        std::snprintf(buf, sizeof(buf), "OUT %d FR  %.1f MS", latencyFrames,
                      double(latencyFrames) * 1000.0 / double(kSampleRate));
    else
        std::snprintf(buf, sizeof(buf), "NO SOUND DEVICE");
    c.text(840.f, base, buf, Font::Regular, 18.f, kDim, AlignRight | AlignBaseline, 2.f);
}

// --- scene: 1024 x 512 at y = 48 ---

void App::Impl::drawScene(Canvas& c) {
    drawType(c, 16.f, 64.f);
    drawStrokes(c, 352.f, 64.f);
    drawFills(c, 688.f, 64.f);
    drawMotion(c, 16.f, 312.f);
    drawInput(c, 352.f, 312.f);
}

// Text in the four weights, left and right aligned.
void App::Impl::drawType(Canvas& c, float x, float y) {
    tile(c, x, y, 320.f, 232.f, "TYPE");
    static const char* const kLines[4] = {"Barlow Light", "Barlow Regular", "Barlow Medium", "Barlow SemiBold"};
    static const char* const kWeights[4] = {"300", "400", "500", "600"};
    for (int i = 0; i < 4; ++i) {
        const float base = y + 72.f + 38.f * float(i);
        c.text(x + 18.f, base, kLines[i], Font(i), 32.f, kNeutral);
        c.text(x + 302.f, base, kWeights[i], Font::Regular, 16.f, kDim, AlignRight | AlignBaseline);
    }
    label(c, x + 18.f, y + 214.f, "SMALL CAPITALS 0123456789");
}

// Round caps at several widths, an arc, mitred corners, and curves.
void App::Impl::drawStrokes(Canvas& c, float x, float y) {
    tile(c, x, y, 320.f, 232.f, "STROKE");

    static const float kWidths[5] = {1.5f, 3.f, 5.f, 9.f, 14.f};
    for (int i = 0; i < 5; ++i) {
        const float ly = y + 56.f + 26.f * float(i);
        c.line(x + 28.f, ly, x + 140.f, ly, kNeutral, kWidths[i], Cap::Round);
    }

    // White: how far the arc sweeps.
    const float cx = x + 236.f, cy = y + 108.f, r = 52.f;
    c.strokeCircle(cx, cy, r, kBody, 5.f);
    if (value[2] > 0.001f) c.strokeArc(cx, cy, r, -0.5f * kPi, -0.5f * kPi + value[2] * 2.f * kPi, kHue[2], 5.f);

    // Butt caps and mitre joins.
    c.beginPath();
    c.moveTo(x + 24.f, y + 212.f);
    for (int i = 1; i <= 6; ++i) c.lineTo(x + 24.f + 19.f * float(i), y + ((i & 1) ? 186.f : 212.f));
    c.stroke(kNeutral, kLine, Cap::Butt, Join::Miter);

    // A cubic then a quadratic, round caps and joins.
    c.beginPath();
    c.moveTo(x + 172.f, y + 208.f);
    c.cubicTo(x + 196.f, y + 150.f, x + 220.f, y + 250.f, x + 244.f, y + 198.f);
    c.quadTo(x + 268.f, y + 150.f, x + 298.f, y + 204.f);
    c.stroke(kNeutral, kLine);
}

// A linear and a radial gradient, a clipped region, and a shape with holes.
void App::Impl::drawFills(Canvas& c, float x, float y) {
    tile(c, x, y, 320.f, 232.f, "FILL");

    c.beginPath();
    c.roundedRect(x + 18.f, y + 44.f, 132.f, 78.f, 10.f);
    c.fillLinear(x + 18.f, y + 44.f, x + 18.f, y + 122.f, mix(kBody, kNeutral, 0.55f), mix(kBg, kBody, 0.5f));

    // Orange: the size of the glow.
    const float gx = x + 236.f, gy = y + 83.f, gr = 14.f + 30.f * value[3];
    c.beginPath();
    c.circle(gx, gy, gr);
    c.fillRadial(gx, gy, gr * 0.12f, gr, kHue[3], kHue[3].alpha(0.f));

    // Stripes that run well past the box; the clip cuts them off at its edge.
    const float sx = x + 18.f, sy = y + 136.f, sw = 132.f, sh = 78.f;
    c.save();
    c.clip(sx, sy, sw, sh);
    for (float d = -sh; d < sw + 12.f; d += 14.f) c.line(sx + d, sy + sh + 8.f, sx + d + sh + 16.f, sy - 8.f, kNeutral, kLine);
    c.restore();
    c.strokeRect(sx, sy, sw, sh, kBody, kHair);

    // A plate with two holes; the line behind it shows through them.
    const float px = x + 170.f, py = y + 136.f;
    c.line(px - 8.f, py + 39.f, px + 140.f, py + 39.f, kNeutral, kLine);
    c.beginPath();
    c.roundedRect(px, py, 132.f, 78.f, 10.f);
    c.circle(px + 42.f, py + 39.f, 22.f);
    c.hole();
    c.roundedRect(px + 82.f, py + 21.f, 32.f, 36.f, 6.f);
    c.hole();
    c.fill(mix(kBg, kBody, 0.9f));
    c.stroke(kNeutral, kHair);
}

// Things that move with time and with the blue and green values.
void App::Impl::drawMotion(Canvas& c, float x, float y) {
    tile(c, x, y, 320.f, 232.f, "MOTION");

    // A reel turning at a steady rate.
    c.save();
    c.translate(x + 86.f, y + 128.f);
    c.rotate(float(std::fmod(time * 1.2, 2.0 * double(kPi))));
    c.beginPath();
    c.circle(0.f, 0.f, 58.f);
    for (int i = 0; i < 3; ++i) {
        const float a = float(i) * 2.f * kPi / 3.f;
        c.circle(std::cos(a) * 32.f, std::sin(a) * 32.f, 15.f);
        c.hole();
    }
    c.circle(0.f, 0.f, 6.f);
    c.hole();
    c.fill(mix(kBg, kBody, 0.9f));
    c.stroke(kNeutral, 2.f);
    c.restore();

    // Green: the height of the swell. Blue: where the marker rides on it.
    const float x0 = x + 168.f, x1 = x + 300.f, cy = y + 128.f;
    const float amp = 4.f + 52.f * value[1];
    const float phase = float(std::fmod(time * 3.0, 2.0 * double(kPi)));
    c.line(x0, cy, x1, cy, kBody, kHair, Cap::Butt);
    const int kPoints = 49;
    float xy[kPoints * 2];
    for (int i = 0; i < kPoints; ++i) {
        const float u = float(i) / float(kPoints - 1);
        xy[i * 2] = x0 + (x1 - x0) * u;
        xy[i * 2 + 1] = cy - amp * std::sin(u * 3.f * kPi + phase);
    }
    c.polyline(xy, kPoints, kHue[1], kLine);
    const float u = value[0];
    c.fillCircle(x0 + (x1 - x0) * u, cy - amp * std::sin(u * 3.f * kPi + phase), 7.f, kHue[0]);
}

// The live controls: every button, both sticks, and the slider.
void App::Impl::drawInput(Canvas& c, float x, float y) {
    tile(c, x, y, 656.f, 232.f, "INPUT");

    // Shoulders.
    pill(c, x + 30.f, y + 44.f, 56.f, 24.f, "L2", in.isHeld(Btn::L2));
    pill(c, x + 94.f, y + 44.f, 56.f, 24.f, "L1", in.isHeld(Btn::L1));
    pill(c, x + 506.f, y + 44.f, 56.f, 24.f, "R1", in.isHeld(Btn::R1));
    pill(c, x + 570.f, y + 44.f, 56.f, 24.f, "R2", in.isHeld(Btn::R2));

    // D-pad.
    {
        const float cx = x + 90.f, cy = y + 146.f, o = 32.f, s = 28.f;
        const Btn btn[4] = {Btn::Up, Btn::Down, Btn::Left, Btn::Right};
        const float dx[4] = {0.f, 0.f, -o, o}, dy[4] = {-o, o, 0.f, 0.f};
        for (int i = 0; i < 4; ++i) {
            const float bx = cx + dx[i] - s * 0.5f, by = cy + dy[i] - s * 0.5f;
            if (in.isHeld(btn[i])) c.fillRoundedRect(bx, by, s, s, 6.f, kNeutral);
            else c.strokeRoundedRect(bx, by, s, s, 6.f, kBody, kHair);
        }
    }

    // Face buttons. Each is the fine-adjust button of one colour, so it wears that colour.
    {
        const float cx = x + 566.f, cy = y + 146.f, o = 36.f, r = 17.f;
        const Btn btn[4] = {Btn::Y, Btn::X, Btn::B, Btn::A};   // in colour order
        const char* const name[4] = {"Y", "X", "B", "A"};
        const float dx[4] = {-o, 0.f, 0.f, o}, dy[4] = {0.f, -o, o, 0.f};
        for (int i = 0; i < 4; ++i) {
            const bool held = in.isHeld(btn[i]);
            if (held) c.fillCircle(cx + dx[i], cy + dy[i], r, kHue[i]);
            else c.strokeCircle(cx + dx[i], cy + dy[i], r, mix(kHue[i], kBg, 0.55f), kHair);
            c.text(cx + dx[i], cy + dy[i], name[i], Font::Medium, 15.f, held ? kBg : mix(kHue[i], kBg, 0.3f),
                   AlignCenter | AlignMiddle);
        }
    }

    // Sticks: a dot in a circle, and the numbers after the dead zone.
    for (int i = 0; i < 2; ++i) {
        const float cx = x + (i == 0 ? 206.f : 450.f), cy = y + 140.f, r = 40.f;
        const float sx = i == 0 ? in.lx : in.rx, sy = i == 0 ? in.ly : in.ry;
        const bool click = in.isHeld(i == 0 ? Btn::L3 : Btn::R3);
        c.line(cx - r, cy, cx + r, cy, kBody.alpha(0.5f), 1.f, Cap::Butt);
        c.line(cx, cy - r, cx, cy + r, kBody.alpha(0.5f), 1.f, Cap::Butt);
        c.strokeCircle(cx, cy, r, click ? kNeutral : kBody, click ? kLine : kHair);
        c.fillCircle(cx + sx * (r - 10.f), cy - sy * (r - 10.f), 9.f, kNeutral);
        char buf[48];
        std::snprintf(buf, sizeof(buf), "%+.2f  %+.2f", double(sx), double(sy));
        c.text(cx, y + 210.f, buf, Font::Regular, 14.f, kDim, AlignCenter | AlignBaseline, 1.f);
    }

    // The middle: system buttons and the slider.
    pill(c, x + 270.f, y + 44.f, 54.f, 24.f, "SELECT", in.isHeld(Btn::Select));
    pill(c, x + 332.f, y + 44.f, 54.f, 24.f, "START", in.isHeld(Btn::Start));
    pill(c, x + 270.f, y + 76.f, 54.f, 24.f, "MENU", in.isHeld(Btn::Menu));
    pill(c, x + 332.f, y + 76.f, 23.f, 24.f, "F1", in.isHeld(Btn::F1));
    pill(c, x + 363.f, y + 76.f, 23.f, 24.f, "F2", in.isHeld(Btn::F2));

    const float tx = x + 284.f, ty = y + 122.f, tw = 88.f, th = 26.f;
    c.strokeRoundedRect(tx, ty, tw, th, 8.f, kBody, kHair);
    c.fillRoundedRect(tx + (in.play ? tw - 43.f : 3.f), ty + 3.f, 40.f, th - 6.f, 6.f, kNeutral);
    c.text(x + 328.f, y + 186.f, in.play ? "PLAY" : "EDIT", Font::SemiBold, 28.f, kNeutral,
           AlignCenter | AlignBaseline, 2.f);
    label(c, x + 328.f, y + 210.f, "SLIDER", kDim, AlignCenter | AlignBaseline);
}

// --- four parameter cells: 128 px at y = 560 ---

void App::Impl::drawParams(Canvas& c) {
    const float top = 560.f;
    c.fillRect(0.f, top, kCanvasW, 128.f, kPanel);
    c.line(0.f, top, kCanvasW, top, kBody, kHair, Cap::Butt);
    for (int h = 0; h < 4; ++h) {
        const float x = 256.f * float(h);
        if (h > 0) c.line(x, top + 16.f, x, top + 112.f, kBody, kHair, Cap::Butt);

        c.text(x + 24.f, top + 34.f, kParamName[h], Font::Medium, 18.f, kHue[h], AlignLeft | AlignBaseline, 2.f);
        c.text(x + 232.f, top + 34.f, kParamAxis[h], Font::Regular, 12.f, kDim, AlignRight | AlignBaseline, 1.f);

        char buf[16];
        std::snprintf(buf, sizeof(buf), "%d", int(std::lround(value[h] * 100.f)));
        c.text(x + 22.f, top + 98.f, buf, Font::Light, 68.f, kHue[h]);

        const float bx0 = x + 24.f, bx1 = x + 232.f, by = top + 114.f;
        c.line(bx0, by, bx1, by, kBody, 2.f);
        c.line(bx0, by, bx0 + (bx1 - bx0) * value[h], by, kHue[h], kLine);
    }
}

// --- hint bar: 80 px at y = 688 ---

void App::Impl::drawHints(Canvas& c) {
    const float top = 688.f;
    c.line(0.f, top, kCanvasW, top, kBody, kHair, Cap::Butt);

    struct Hint { const char* key; const char* what; bool lit; };
    const bool fine = in.isHeld(Btn::Y) || in.isHeld(Btn::X) || in.isHeld(Btn::B) || in.isHeld(Btn::A);
    const bool sticks = in.lx != 0.f || in.ly != 0.f || in.rx != 0.f || in.ry != 0.f;
    const Hint hints[3] = {
        {"A", "TONE", in.isHeld(Btn::A)},
        {"STICKS", "MOVE THE VALUES", sticks},
        {"Y X B A + D-PAD", "FINE STEPS", fine},
    };
    float x = 24.f;
    const float mid = top + 40.f;
    for (int i = 0; i < 3; ++i) {
        const float kw = c.textWidth(hints[i].key, Font::Medium, 14.f, 1.f) + 20.f;
        if (hints[i].lit) c.fillRoundedRect(x, mid - 14.f, kw, 28.f, 7.f, kNeutral);
        else c.strokeRoundedRect(x, mid - 14.f, kw, 28.f, 7.f, kNeutral, kHair);
        c.text(x + kw * 0.5f, mid, hints[i].key, Font::Medium, 14.f, hints[i].lit ? kBg : kNeutral,
               AlignCenter | AlignMiddle, 1.f);
        x += kw + 10.f;
        c.text(x, mid, hints[i].what, Font::Regular, 14.f, kDim, AlignLeft | AlignMiddle, 1.5f);
        x += c.textWidth(hints[i].what, Font::Regular, 14.f, 1.5f) + 28.f;
    }

    // The slider's mode, as the real hint bar will show it.
    const char* mode = in.play ? "PLAY" : "EDIT";
    const float mw = 84.f;
    c.fillRoundedRect(1000.f - mw, mid - 16.f, mw, 32.f, 8.f, kNeutral);
    c.text(1000.f - mw * 0.5f, mid, mode, Font::SemiBold, 18.f, kBg, AlignCenter | AlignMiddle, 2.f);
}

}  // namespace nr
