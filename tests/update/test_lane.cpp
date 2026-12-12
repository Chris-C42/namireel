// SPDX-License-Identifier: GPL-3.0-or-later
#include <string>

#include "doctest.h"

#include "update/lane.h"

using namespace nr::upd;

namespace {

const char* const kHash = "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";

std::string good(const std::string& extra = std::string(), const std::string& version = "0.8.1") {
    return std::string("{\"format\": 1, \"app\": \"namireel\", \"platform\": \"brick\", \"lane\": \"stable\",") +
           " \"version\": \"" + version + "\", \"notes\": [\"one\", \"two\", \"three\"]," +
           " \"url\": \"https://example.org/namireel-" + version + "-brick.tar.gz\", \"size\": 1234," +
           " \"sha256\": \"" + kHash + "\"" + extra + "}";
}

bool parses(const std::string& text, Lane* out = nullptr, std::string* whyOut = nullptr,
            const std::string& lane = "stable", bool allowFile = false) {
    Lane l;
    std::string why;
    const bool ok = parseLane(text, lane, allowFile, l, why);
    if (out) *out = l;
    if (whyOut) *whyOut = why;
    if (!ok) CHECK_FALSE(why.empty());
    return ok;
}

}  // namespace

TEST_CASE("lane: a good file") {
    Lane l;
    REQUIRE(parses(good(), &l));
    CHECK(l.format == 1);
    CHECK(l.version == "0.8.1");
    CHECK(l.url == "https://example.org/namireel-0.8.1-brick.tar.gz");
    CHECK(l.size == 1234);
    CHECK(l.sha256 == kHash);
    REQUIRE(l.notes.size() == 3);
    CHECK(l.notes[2] == "three");
    CHECK(l.minFrom.empty());
    CHECK(l.unpackedSize == 0);
}

TEST_CASE("lane: garbage and files cut short are refused") {
    CHECK_FALSE(parses(""));
    CHECK_FALSE(parses("not json at all"));
    CHECK_FALSE(parses("<html><body>404</body></html>"));
    CHECK_FALSE(parses("[1, 2, 3]"));
    CHECK_FALSE(parses("\"just text\""));
    CHECK_FALSE(parses("null"));
    const std::string g = good();
    // Every cut of a good file is refused (a download that stopped part way).
    for (size_t n = 0; n < g.size(); ++n) CHECK_FALSE(parses(g.substr(0, n)));
    // Binary noise.
    std::string noise;
    for (int i = 0; i < 300; ++i) noise.push_back(char((i * 73 + 11) & 0xff));
    CHECK_FALSE(parses(noise));
    // Too large to be a lane file.
    CHECK_FALSE(parses(good(",\"pad\": \"" + std::string(kMaxLaneBytes, 'x') + "\"")));
}

TEST_CASE("lane: fields of the future are ignored") {
    Lane l;
    REQUIRE(parses(good(", \"signature\": {\"alg\": \"ed25519\", \"sig\": \"AAAA\"}, \"rollout\": 50,"
                        " \"mirrors\": [\"https://a\", \"https://b\"], \"published\": \"2027-01-01\""),
                   &l));
    CHECK(l.version == "0.8.1");
    // More than three notes, and notes that are not text: the first three texts are shown.
    const std::string many =
        "{\"format\":1,\"app\":\"namireel\",\"platform\":\"brick\",\"version\":\"0.9\",\"notes\":[{\"text\":\"x\"},\"a\",7,"
        "\"b\",\"c\",\"d\"],\"url\":\"https://e.org/x\",\"size\":5,\"sha256\":\"" +
        std::string(kHash) + "\"}";
    REQUIRE(parses(many, &l));
    REQUIRE(l.notes.size() == 3);
    CHECK(l.notes[0] == "a");
    CHECK(l.notes[2] == "c");
    CHECK(l.lane.empty());   // no lane field: fine
}

TEST_CASE("lane: a newer format is refused, an older one does not exist") {
    std::string why;
    std::string g = good();
    const std::string two = "{\"format\": 2," + g.substr(g.find(',') + 1);
    CHECK_FALSE(parses(two, nullptr, &why));
    CHECK(why.find("format 2") != std::string::npos);
    const std::string zero = "{\"format\": 0," + g.substr(g.find(',') + 1);
    CHECK_FALSE(parses(zero));
    const std::string text = "{\"format\": \"1\"," + g.substr(g.find(',') + 1);
    CHECK_FALSE(parses(text));
}

TEST_CASE("lane: every required field is checked") {
    auto without = [](const std::string& field) {
        std::string g = good();
        const size_t at = g.find("\"" + field + "\"");
        REQUIRE(at != std::string::npos);
        size_t end = g.find(',', at);
        const size_t notes = g.find('[', at);
        if (notes != std::string::npos && notes < end) end = g.find(']', at) + 1;
        if (g[end] == ',') ++end;
        return g.substr(0, at) + g.substr(end);
    };
    CHECK_FALSE(parses(without("app")));
    CHECK_FALSE(parses(without("platform")));
    CHECK_FALSE(parses(without("version")));
    CHECK_FALSE(parses(without("url")));
    CHECK_FALSE(parses(without("size")));
    CHECK(parses(without("lane")));
    CHECK(parses(without("notes")));
}

TEST_CASE("lane: bad values") {
    std::string g = good();
    auto with = [&](const std::string& from, const std::string& to) {
        std::string s = g;
        const size_t at = s.find(from);
        REQUIRE(at != std::string::npos);
        return s.replace(at, from.size(), to);
    };
    CHECK_FALSE(parses(with("\"namireel\"", "\"other\"")));
    CHECK_FALSE(parses(with("\"brick\"", "\"windows\"")));
    CHECK_FALSE(parses(with("\"0.8.1\"", "\"0.8.1-beta\"")));
    CHECK_FALSE(parses(with("\"0.8.1\"", "0.81")));
    CHECK_FALSE(parses(with("1234", "-5")));
    CHECK_FALSE(parses(with("1234", "0")));
    CHECK_FALSE(parses(with("1234", "1.5")));
    CHECK_FALSE(parses(with("1234", "\"1234\"")));
    CHECK_FALSE(parses(with("1234", "999999999999")));
    // A wrong hash: too short, too long, not hex.
    CHECK_FALSE(parses(with(kHash, std::string(kHash).substr(1))));
    CHECK_FALSE(parses(with(kHash, std::string(kHash) + "0")));
    CHECK_FALSE(parses(with(kHash, "g123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef")));
    // Upper case is fine, and kept in lower case.
    Lane l;
    REQUIRE(parses(with(kHash, "0123456789ABCDEF0123456789abcdef0123456789abcdef0123456789abcdef"), &l));
    CHECK(l.sha256 == kHash);
    // The lane must be the one asked for.
    std::string why;
    CHECK_FALSE(parses(g, nullptr, &why, "test"));
    CHECK(why.find("stable") != std::string::npos);
}

TEST_CASE("lane: only https downloads") {
    std::string g = good();
    auto url = [&](const std::string& u) {
        std::string s = g;
        const std::string from = "https://example.org/namireel-0.8.1-brick.tar.gz";
        return s.replace(s.find(from), from.size(), u);
    };
    CHECK_FALSE(parses(url("http://example.org/x.tar.gz")));
    CHECK_FALSE(parses(url("ftp://example.org/x.tar.gz")));
    CHECK_FALSE(parses(url("file:///tmp/x.tar.gz")));
    CHECK_FALSE(parses(url("//example.org/x")));
    CHECK_FALSE(parses(url("-o/etc/passwd")));
    CHECK_FALSE(parses(url("https://")));
    CHECK_FALSE(parses(url("https://exa mple.org/x")));
    CHECK(parses(url("HTTPS://example.org/x")));
    // A test may allow file:// explicitly; production never does.
    CHECK(parses(url("file:///tmp/x.tar.gz"), nullptr, nullptr, "stable", true));
    CHECK_FALSE(acceptableUrl("file:///tmp/x", false));
    CHECK(acceptableUrl("file:///tmp/x", true));
    CHECK_FALSE(acceptableUrl("http://x", true));
}

TEST_CASE("lane: notes are cleaned and cut") {
    const std::string long70(70, 'n');
    const std::string text =
        "{\"format\":1,\"app\":\"namireel\",\"platform\":\"brick\",\"version\":\"0.9\",\"notes\":[\"  tabs\\tand\\nnew  lines \","
        "\"" + long70 + "\",\"\\u00e9t\\u00e9 \\u00e9t\\u00e9 \\u00e9t\\u00e9 \\u00e9t\\u00e9 \\u00e9t\\u00e9 \\u00e9t\\u00e9 \\u00e9t\\u00e9 \\u00e9t\\u00e9 \\u00e9t\\u00e9 \\u00e9t\\u00e9 \\u00e9t\\u00e9\"],"
        "\"url\":\"https://e.org/x\",\"size\":5,\"sha256\":\"" + std::string(kHash) + "\"}";
    Lane l;
    REQUIRE(parses(text, &l));
    REQUIRE(l.notes.size() == 3);
    CHECK(l.notes[0] == "tabs and new lines");
    CHECK(l.notes[1].size() == kMaxNoteBytes);
    CHECK(l.notes[2].size() <= kMaxNoteBytes);
    // Not cut in the middle of a two-byte character.
    const unsigned char last = (unsigned char)l.notes[2].back();
    CHECK((last & 0xC0) != 0xC0);
}

TEST_CASE("lane: what is offered") {
    Lane l;
    REQUIRE(parses(good(), &l));
    const std::vector<std::string> none;
    CHECK(decideOffer("0.8.0", l, none) == OfferWhy::Offer);
    CHECK(decideOffer("0.8.1", l, none) == OfferWhy::Same);
    CHECK(decideOffer("0.8.1.0", l, none) == OfferWhy::Same);
    // A downgrade is never offered.
    CHECK(decideOffer("0.8.2", l, none) == OfferWhy::Older);
    CHECK(decideOffer("1.0", l, none) == OfferWhy::Older);
    // Gone back from: not offered by itself again.
    CHECK(decideOffer("0.8.0", l, std::vector<std::string>{"0.7.9", "0.8.1"}) == OfferWhy::Skipped);
    CHECK(decideOffer("0.8.0", l, std::vector<std::string>{"0.8.1.0"}) == OfferWhy::Skipped);
    CHECK(decideOffer("0.8.0", l, std::vector<std::string>{"0.8.2"}) == OfferWhy::Offer);
    // A running version that is not one is offered nothing.
    CHECK(decideOffer("dev", l, none) == OfferWhy::Same);
    // min_from: too old to install this one directly.
    REQUIRE(parses(good(", \"min_from\": \"0.8.0\""), &l));
    CHECK(decideOffer("0.8.0", l, none) == OfferWhy::Offer);
    CHECK(decideOffer("0.7.5", l, none) == OfferWhy::NeedsNewerFirst);
    CHECK_FALSE(parses(good(", \"min_from\": \"soon\"")));
    for (OfferWhy w : {OfferWhy::Offer, OfferWhy::Same, OfferWhy::Older, OfferWhy::Skipped, OfferWhy::NeedsNewerFirst})
        CHECK(std::string(offerWhyText(w)).size() > 0);
}
