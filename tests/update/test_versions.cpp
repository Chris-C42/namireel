// SPDX-License-Identifier: GPL-3.0-or-later
#include "doctest.h"

#include "core/version.h"
#include "update/sha256.h"
#include "update/versions.h"

using namespace nr;
using namespace nr::upd;

TEST_CASE("versions: what is one") {
    CHECK(isVersion("0.8.0"));
    CHECK(isVersion("0.8"));
    CHECK(isVersion("1"));
    CHECK(isVersion("0.8.0.12"));
    CHECK(isVersion("10.20.30"));
    CHECK(isVersion("99999.0"));
    CHECK_FALSE(isVersion(""));
    CHECK_FALSE(isVersion("0.8.0.1.2"));
    CHECK_FALSE(isVersion("v0.8"));
    CHECK_FALSE(isVersion("0.8-test"));
    CHECK_FALSE(isVersion("0..8"));
    CHECK_FALSE(isVersion(".8"));
    CHECK_FALSE(isVersion("8."));
    CHECK_FALSE(isVersion("-1.0"));
    CHECK_FALSE(isVersion("+1.0"));
    CHECK_FALSE(isVersion(" 0.8"));
    CHECK_FALSE(isVersion("0.8 "));
    CHECK_FALSE(isVersion("100000.0"));
    CHECK_FALSE(isVersion("0.8\n"));
}

TEST_CASE("versions: comparing") {
    CHECK(compareVersions("0.8.0", "0.8.0") == 0);
    CHECK(compareVersions("0.8", "0.8.0") == 0);
    CHECK(compareVersions("0.8.0", "0.8.0.0") == 0);
    CHECK(compareVersions("0.8.1", "0.8.0") > 0);
    CHECK(compareVersions("0.8.0", "0.8.1") < 0);
    CHECK(compareVersions("0.9", "0.8.12") > 0);
    CHECK(compareVersions("0.10.0", "0.9.0") > 0);   // numbers, not text
    CHECK(compareVersions("1.0", "0.99.99") > 0);
    CHECK(compareVersions("0.8.0.1", "0.8.0") > 0);
    bool ok = true;
    CHECK(compareVersions("0.8", "garbage", &ok) == 0);
    CHECK_FALSE(ok);
    CHECK(compareVersions("0.8.1", "0.8.0", &ok) > 0);
    CHECK(ok);
}

TEST_CASE("versions: the app's own is one, and 0.8.0 or later") {
    CHECK(isVersion(appVersion()));
    CHECK(compareVersions(appVersion(), "0.8.0") >= 0);
}

TEST_CASE("sha256: the standard's examples") {
    CHECK(sha256Hex("") == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    CHECK(sha256Hex("abc") == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    CHECK(sha256Hex("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq") ==
          "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
    // A million 'a's, fed in pieces that do not line up with the 64-byte blocks.
    Sha256 s;
    const std::string chunk(997, 'a');
    size_t left = 1000000;
    while (left > 0) {
        const size_t n = left < chunk.size() ? left : chunk.size();
        s.add(chunk.data(), n);
        left -= n;
    }
    CHECK(s.hex() == "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
}
