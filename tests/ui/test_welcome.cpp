// SPDX-License-Identifier: GPL-3.0-or-later
// welcome.txt (wave 9): what the welcome card makes of it, whatever is in it, and that reading it
// never changes it. The card in the app is in tests/app/test_help.cpp.
#include <sys/stat.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "doctest.h"
#include "gfx/canvas.h"
#include "model/fs.h"
#include "ui/help/welcome.h"

using namespace nr;

namespace {

// Measures text as about half its size a byte, and remembers the widest line drawn.
class MeasureCanvas : public Canvas {
public:
    void save() override {}
    void restore() override {}
    void translate(float, float) override {}
    void rotate(float) override {}
    void scale(float, float) override {}
    void clip(float, float, float, float) override {}
    void resetClip() override {}
    void setAlpha(float) override {}
    void beginPath() override {}
    void moveTo(float, float) override {}
    void lineTo(float, float) override {}
    void quadTo(float, float, float, float) override {}
    void cubicTo(float, float, float, float, float, float) override {}
    void arc(float, float, float, float, float, bool) override {}
    void rect(float, float, float, float) override {}
    void roundedRect(float, float, float, float, float) override {}
    void circle(float, float, float) override {}
    void ellipse(float, float, float, float) override {}
    void closePath() override {}
    void hole() override {}
    void fill(Color) override {}
    void fillLinear(float, float, float, float, Color, Color) override {}
    void fillRadial(float, float, float, float, Color, Color) override {}
    void stroke(Color, float, Cap, Join) override {}
    void text(float, float, const char* s, Font f, float size, Color, int, float spacing) override {
        ++texts;
        const float w = textWidth(s, f, size, spacing);
        if (w > widest) widest = w;
    }
    float textWidth(const char* s, Font, float size, float spacing) override {
        float n = 0.f;
        for (const char* p = s; p && *p; ++p)
            if ((static_cast<unsigned char>(*p) & 0xC0) != 0x80) n += 1.f;   // a character, not a byte
        return n * (size * 0.5f + spacing);
    }
    int texts = 0;
    float widest = 0.f;
};

bool validUtf8(const std::string& s) { return cleanUtf8(s) == s; }

struct TempDir {
    TempDir() {
        char tmpl[] = "/tmp/nr_welcome_test_XXXXXX";
        const char* p = mkdtemp(tmpl);
        path = p ? p : "/tmp/nr_welcome_test";
    }
    ~TempDir() {
        std::vector<std::string> names;
        fs::listDir(path, &names);
        for (const std::string& n : names) fs::removeFile(fs::join(path, n));
        fs::removeDir(path);
    }
    std::string path;
};

}  // namespace

TEST_CASE("welcome.txt: the first line is the name, the rest the note") {
    const WelcomeText t = parseWelcome("Sandy\nA little studio for the long winter evenings.\n\nLove, all of us.\n");
    CHECK(t.fromFile);
    CHECK(t.name == "Sandy");
    REQUIRE(t.note.size() == 3);
    CHECK(t.note[0] == "A little studio for the long winter evenings.");
    CHECK(t.note[1] == "");   // a blank line between paragraphs, kept as one
    CHECK(t.note[2] == "Love, all of us.");
}

TEST_CASE("welcome.txt: a byte-order mark and Windows line ends change nothing") {
    const WelcomeText plain = parseWelcome("Sandy\nHello there.\nSee you soon.");
    const WelcomeText windows = parseWelcome("\xEF\xBB\xBFSandy\r\nHello there.\r\nSee you soon.\r\n");
    const WelcomeText oldMac = parseWelcome("Sandy\rHello there.\rSee you soon.\r");
    for (const WelcomeText* t : {&windows, &oldMac}) {
        CHECK(t->name == plain.name);
        CHECK(t->note == plain.note);
    }
    // A mark at the start of a line further on goes too, and so do blank lines and spaces at the ends.
    const WelcomeText t = parseWelcome("\r\n\r\n   \xEF\xBB\xBF  Sandy  \r\n\r\n\r\n  Hello.  \r\n\r\n");
    CHECK(t.name == "Sandy");
    REQUIRE(t.note.size() == 1);
    CHECK(t.note[0] == "Hello.");
}

TEST_CASE("welcome.txt: empty, blank, or only a mark is no welcome text") {
    for (const char* s : {"", "\n\n\n", "   \t  \r\n", "\xEF\xBB\xBF", "\xEF\xBB\xBF\r\n"}) {
        const WelcomeText t = parseWelcome(s);
        CHECK_FALSE(t.fromFile);
        CHECK(t.name.empty());
        CHECK(t.note.empty());
    }
    // A name alone is fine.
    const WelcomeText t = parseWelcome("Sandy");
    CHECK(t.name == "Sandy");
    CHECK(t.note.empty());
}

TEST_CASE("welcome.txt: names and notes in any script stay as they are; broken bytes and controls go") {
    const WelcomeText t = parseWelcome("Zoë Ångström 李\nØkse, café, naïve.");
    CHECK(t.name == "Zoë Ångström 李");
    CHECK(t.note[0] == "Økse, café, naïve.");
    // Not UTF-8 (Latin-1 bytes), a lone continuation byte, an overlong form, a surrogate, a NUL,
    // an escape, a bell, a C1 control, and a tab.
    const std::string bad = std::string("S\xE9\x80nd") + "y\xC0\xAF" + "\xED\xA0\x80" + std::string(1, '\0') + "\x1B[31m\a" +
                            "\xC2\x85" + "\tX\nok";
    const WelcomeText b = parseWelcome(bad);
    CHECK(validUtf8(b.name));
    CHECK(b.name == "Sndy[31m X");
    CHECK(b.note.size() == 1);
    CHECK(b.note[0] == "ok");
}

TEST_CASE("welcome.txt: long or odd text is clipped, never more than the card can hold") {
    // A name that goes on and on.
    const std::string longName(500, 'n');
    WelcomeText t = parseWelcome(longName + "\nhi");
    CHECK(utf8Length(t.name) == kWelcomeNameChars);
    CHECK(t.name.substr(t.name.size() - 3) == "...");
    // A name of wide characters is clipped by characters, never in the middle of one.
    std::string wide;
    for (int i = 0; i < 100; ++i) wide += "\xE6\x9D\x8E";   // 李
    t = parseWelcome(wide);
    CHECK(validUtf8(t.name));
    CHECK(utf8Length(t.name) == kWelcomeNameChars);
    // A note of hundreds of lines, and one of a single huge line.
    std::string many = "Sandy\n";
    for (int i = 0; i < 500; ++i) many += "line " + std::to_string(i) + "\n";
    t = parseWelcome(many);
    CHECK(t.note.size() <= kWelcomeNoteLines);
    size_t chars = 0;
    for (const std::string& l : t.note) chars += utf8Length(l);
    CHECK(chars <= kWelcomeNoteChars + 8);
    t = parseWelcome("Sandy\n" + std::string(100000, 'x'));
    REQUIRE(t.note.size() == 1);
    CHECK(utf8Length(t.note[0]) <= kWelcomeNoteChars);
    // Only the first few kilobytes are looked at.
    t = parseWelcome(std::string(kWelcomeFileBytes, '\n') + "Sandy");
    CHECK_FALSE(t.fromFile);
}

TEST_CASE("welcome.txt: random bytes never break it") {
    std::srand(9);
    for (int round = 0; round < 300; ++round) {
        std::string bytes(size_t(std::rand() % 3000), '\0');
        for (char& ch : bytes) ch = char(std::rand() % 256);
        const WelcomeText t = parseWelcome(bytes);
        CHECK(validUtf8(t.name));
        CHECK(utf8Length(t.name) <= kWelcomeNameChars);
        CHECK(t.note.size() <= kWelcomeNoteLines);
        for (const std::string& l : t.note) CHECK(validUtf8(l));
        // And laid out on the card, no line is wider than the card's column, and few lines show.
        MeasureCanvas c;
        const std::vector<std::string> lines = WelcomeCard::noteLines(c, t, 400.f, 23.f, 6);
        CHECK(lines.size() <= 6);
        for (const std::string& l : lines) CHECK(c.textWidth(l.c_str(), Font::Regular, 23.f, 0.f) <= 400.f + 0.01f);
    }
}

TEST_CASE("welcome card: a word too long for a line is broken, and the lines stop with \"...\"") {
    MeasureCanvas c;
    WelcomeText t = parseWelcome("Sandy\n" + std::string(300, 'w') + "\nsecond\nthird\nfourth\nfifth\nsixth\nseventh");
    const std::vector<std::string> lines = WelcomeCard::noteLines(c, t, 300.f, 20.f, 6);
    REQUIRE(lines.size() == 6);
    for (const std::string& l : lines) CHECK(c.textWidth(l.c_str(), Font::Regular, 20.f, 0.f) <= 300.f + 0.01f);
    CHECK(lines.back().substr(lines.back().size() - 3) == "...");
    // Drawn, nothing goes wrong and nothing spills.
    WelcomeCard card;
    card.open(t);
    REQUIRE(card.isOpen());
    card.draw(c);
    CHECK(c.texts > 5);
    CHECK(c.widest <= 640.f);
    CHECK(card.button(Btn::B, true) == WelcomeCard::Did::Nothing);   // only A begins
    CHECK(card.isOpen());
    CHECK(card.button(Btn::A, true) == WelcomeCard::Did::Close);
    CHECK_FALSE(card.isOpen());
}

TEST_CASE("welcome.txt: read from the data folder, a few kilobytes at most, and never written") {
    TempDir dir;
    CHECK_FALSE(readWelcomeFile(dir.path).fromFile);   // none there
    CHECK_FALSE(readWelcomeFile("").fromFile);
    const std::string path = fs::join(dir.path, "welcome.txt");
    std::string body = "\xEF\xBB\xBFSandy\r\nHappy Christmas!\r\n";
    body += std::string(200000, 'z');   // a file far larger than is read
    {
        std::FILE* f = std::fopen(path.c_str(), "wb");
        REQUIRE(f);
        std::fwrite(body.data(), 1, body.size(), f);
        std::fclose(f);
    }
    struct stat before;
    REQUIRE(stat(path.c_str(), &before) == 0);
    chmod(path.c_str(), 0444);   // read-only: reading must not need more
    const WelcomeText t = readWelcomeFile(dir.path);
    CHECK(t.name == "Sandy");
    REQUIRE(!t.note.empty());
    CHECK(t.note[0] == "Happy Christmas!");
    std::string after;
    REQUIRE(fs::readFile(path, &after));
    CHECK(after == body);   // untouched, byte for byte
    struct stat st;
    REQUIRE(stat(path.c_str(), &st) == 0);
    CHECK(st.st_mtime == before.st_mtime);
    CHECK(st.st_size == before.st_size);
    chmod(path.c_str(), 0644);
}
