// SPDX-License-Identifier: GPL-3.0-or-later
// The QR codes (wave 9): the app's use of Project Nayuki's library against what the library's
// Python version makes for the library's own demo texts and for the guide's pages, and how a
// code is drawn (a light plate, a quiet zone, whole pixels).
#include <string>
#include <vector>

#include "doctest.h"
#include "gfx/canvas.h"
#include "ui/help/links.h"
#include "ui/help/qr.h"

using namespace nr;

namespace {

#include "qr_golden.inc"

// A canvas that keeps the rectangles of each fill.
class RectCanvas : public Canvas {
public:
    struct R {
        float x, y, w, h;
    };
    struct Fill {
        Color c;
        std::vector<R> rects;
    };
    std::vector<Fill> fills;
    std::vector<R> path;
    std::vector<float> pts;   // moveTo / lineTo pairs of the path, for a stroke

    void save() override {}
    void restore() override {}
    void translate(float, float) override {}
    void rotate(float) override {}
    void scale(float, float) override {}
    void clip(float, float, float, float) override {}
    void resetClip() override {}
    void setAlpha(float) override {}
    void beginPath() override {
        path.clear();
        pts.clear();
    }
    void moveTo(float x, float y) override {
        pts.push_back(x);
        pts.push_back(y);
    }
    void lineTo(float x, float y) override {
        pts.push_back(x);
        pts.push_back(y);
    }
    void quadTo(float, float, float, float) override {}
    void cubicTo(float, float, float, float, float, float) override {}
    void arc(float, float, float, float, float, bool) override {}
    void rect(float x, float y, float w, float h) override { path.push_back(R{x, y, w, h}); }
    void roundedRect(float x, float y, float w, float h, float) override { path.push_back(R{x, y, w, h}); }
    void circle(float, float, float) override {}
    void ellipse(float, float, float, float) override {}
    void closePath() override {}
    void hole() override {}
    void fill(Color c) override { fills.push_back(Fill{c, path}); }
    void fillLinear(float, float, float, float, Color, Color) override {}
    void fillRadial(float, float, float, float, Color, Color) override {}
    // A stroke of straight horizontal segments with square-cut ends is a row of rectangles.
    void stroke(Color c, float width, Cap cap, Join) override {
        Fill f{c, {}};
        for (size_t i = 0; i + 3 < pts.size(); i += 4) {
            CHECK(pts[i + 1] == pts[i + 3]);   // horizontal
            CHECK(cap == Cap::Butt);
            f.rects.push_back(R{pts[i], pts[i + 1] - width * 0.5f, pts[i + 2] - pts[i], width});
        }
        fills.push_back(f);
        ++strokes;
    }
    int strokes = 0;
    void text(float, float, const char*, Font, float, Color, int, float) override {}
    float textWidth(const char* s, Font, float size, float) override { return float(std::string(s).size()) * size * 0.5f; }
};

float luminance(Color c) { return 0.2126f * c.r + 0.7152f * c.g + 0.0722f * c.b; }

}  // namespace

TEST_CASE("qr: the app's codes, module for module as the library's Python version makes them") {
    // encodeQr is what the cards call: medium. These are the guide's pages and the demo's numbers.
    int checked = 0;
    for (const QrGolden& g : kQrGolden) {
        if (g.ecc != 1) continue;
        CAPTURE(g.text);
        QrMatrix m;
        ++checked;
        REQUIRE(encodeQr(g.text, &m));
        CHECK(m.version == g.version);
        CHECK(m.ecc == g.eccOut);
        CHECK(m.mask == g.mask);
        REQUIRE(m.size == g.size);
        std::string rows;
        for (int y = 0; y < m.size; ++y)
            for (int x = 0; x < m.size; ++x) rows += m.at(x, y) ? '#' : '.';
        CHECK(rows == std::string(g.rows));
    }
    CHECK(checked == 8);
}

TEST_CASE("qr: the demo's texts at their own levels") {
    // The same call the app makes (encodeText), at each level the demo uses, against the Python
    // version's symbols: the C++ and Python ports agree bit for bit.
    int checked = 0;
    for (const QrGolden& g : kQrGolden) {
        CAPTURE(g.text);
        QrMatrix m;
        REQUIRE(encodeQrAt(g.text, g.ecc, &m));
        CHECK(m.version == g.version);
        CHECK(m.ecc == g.eccOut);
        CHECK(m.mask == g.mask);
        REQUIRE(m.size == g.size);
        std::string rows;
        for (int y = 0; y < m.size; ++y)
            for (int x = 0; x < m.size; ++x) rows += m.at(x, y) ? '#' : '.';
        CHECK(rows == std::string(g.rows));
        ++checked;
    }
    CHECK(checked == int(sizeof kQrGolden / sizeof kQrGolden[0]));
}

TEST_CASE("qr: the app's own addresses are the ones the golden codes hold") {
    // links.h builds the pages from the build's guide address; these are the codes above.
    const std::string home = links::guide(links::kHomePage);
    REQUIRE(!home.empty());
    CHECK(home.back() == '/');
    CHECK(links::guide(links::kQuickStartPage) == home + "quickstart.html");
    CHECK(std::string(links::mapPage(RoomId::Sound, false)) == "maps/sound.html");
    CHECK(std::string(links::mapPage(RoomId::Tape, false)) == "maps/tape.html");
    CHECK(std::string(links::mapPage(RoomId::Mix, false)) == "maps/mix.html");
    CHECK(std::string(links::mapPage(RoomId::Notes, false)) == "maps/notes.html");
    CHECK(std::string(links::mapPage(RoomId::Notes, true)) == "maps/notes.html");   // step entry is on the NOTES map
    CHECK(std::string(links::mapPage(RoomId::Tape, true)) == "maps/play.html");
    CHECK(links::readable("https://example.org/namireel/") == "example.org/namireel");
    // Every page the app points at fits a small code: version 4 at most, so a module stays large.
    const char* pages[7] = {links::kHomePage, links::kQuickStartPage, "maps/sound.html", "maps/tape.html",
                            "maps/mix.html", "maps/notes.html", "maps/play.html"};
    for (const char* p : pages) {
        QrMatrix m;
        REQUIRE(encodeQr(links::guide(p), &m));
        CHECK(m.version <= 4);
        CHECK(m.ecc >= 1);   // at least medium
    }
}

TEST_CASE("qr: drawn dark on a light plate, with a quiet zone of four modules, at whole pixels") {
    QrMatrix m;
    REQUIRE(encodeQr("https://chris-c42.github.io/namireel/", &m));
    RectCanvas c;
    drawQr(c, m, 100.4f, 50.6f, 4.3f);   // positions and module size are rounded to whole pixels
    REQUIRE(c.fills.size() == 2);
    CHECK(c.strokes == 1);   // every dark module in one stroke: one draw call on the device
    const RectCanvas::Fill& plate = c.fills[0];
    const RectCanvas::Fill& dark = c.fills[1];
    REQUIRE(plate.rects.size() == 1);
    const float px = 4.f;
    CHECK(plate.rects[0].x == 100.f);
    CHECK(plate.rects[0].y == 51.f);
    CHECK(plate.rects[0].w == float(m.size + 2 * kQrQuiet) * px);
    CHECK(qrSide(m, 4.3f) == plate.rects[0].w);
    // Dark on light, with a good deal between them.
    CHECK(luminance(plate.c) > 0.8f);
    CHECK(luminance(dark.c) < 0.05f);
    // Every dark module is inside the quiet zone's margin, on whole pixels, and together they are
    // exactly the code's dark modules.
    int modules = 0;
    for (const RectCanvas::R& r : dark.rects) {
        CHECK(r.x == float(int(r.x)));
        CHECK(r.y == float(int(r.y)));
        CHECK(r.h == px);
        const int col = int((r.x - 100.f) / px) - kQrQuiet, row = int((r.y - 51.f) / px) - kQrQuiet;
        CHECK(col >= 0);
        CHECK(row >= 0);
        const int n = int(r.w / px);
        CHECK(col + n <= m.size);
        CHECK(row < m.size);
        for (int k = 0; k < n; ++k) CHECK(m.at(col + k, row));
        modules += n;
    }
    int want = 0;
    for (uint8_t d : m.dark) want += d;
    CHECK(modules == want);
}

TEST_CASE("qr: text too long for any code gives none, and nothing is drawn") {
    QrMatrix m;
    CHECK_FALSE(encodeQr(std::string(8000, 'a'), &m));
    CHECK_FALSE(m.ok());
    RectCanvas c;
    drawQr(c, m, 0.f, 0.f, 4.f);
    CHECK(c.fills.empty());
}
