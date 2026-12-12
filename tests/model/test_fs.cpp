// SPDX-License-Identifier: GPL-3.0-or-later
// The small file helpers everything on disk goes through.
#include <string>
#include <vector>

#include "doctest.h"

#include "helpers.h"
#include "model/fs.h"

using namespace nr;
using namespace nrtest;

TEST_CASE("fs: join") {
    CHECK(fs::join("a", "b") == "a/b");
    CHECK(fs::join("a/", "b") == "a/b");
    CHECK(fs::join("", "b") == "b");
    CHECK(fs::join("a", "") == "a");
    CHECK(fs::join("/", "b") == "/b");
    CHECK(fs::join("a/b", "c/d") == "a/b/c/d");
    CHECK(fs::tempName("x/project.json") == "x/project.json.tmp");
}

TEST_CASE("fs: folders") {
    TempDir dir("fs");
    CHECK(fs::exists(dir.path));
    CHECK(fs::isDir(dir.path));
    CHECK_FALSE(fs::isFile(dir.path));
    CHECK(fs::isDir(dir.path + "/"));        // a trailing separator changes nothing
    CHECK(fs::exists(dir.path + "//"));

    const std::string deep = dir.file("one/two/three");
    CHECK_FALSE(fs::exists(deep));
    CHECK(fs::makeDirs(deep));
    CHECK(fs::isDir(deep));
    CHECK(fs::isDir(dir.file("one/two")));
    CHECK(fs::makeDirs(deep));               // already there: fine
    CHECK(fs::makeDirs(dir.file("with/slash/")));
    CHECK(fs::isDir(dir.file("with/slash")));
    CHECK_FALSE(fs::makeDirs(""));

    // A file in the way stops a folder being made, at the end of the path or in the middle.
    REQUIRE(fs::writeFile(dir.file("plain"), "x"));
    CHECK_FALSE(fs::makeDirs(dir.file("plain")));
    CHECK_FALSE(fs::makeDirs(dir.file("plain/under")));
    CHECK(fs::isFile(dir.file("plain")));

    std::vector<std::string> names = {"stale"};
    REQUIRE(fs::listDir(dir.path, &names));
    CHECK(names == std::vector<std::string>{"one", "plain", "with"});   // sorted, no "." or ".."
    CHECK(fs::listDir(dir.path + "/", &names));
    CHECK(names.size() == 3);
    CHECK(fs::listDir(dir.path, nullptr));
    CHECK_FALSE(fs::listDir(dir.file("nowhere"), &names));
    CHECK(names.empty());
    CHECK_FALSE(fs::listDir(dir.file("plain"), &names));
    CHECK_FALSE(fs::listDir("", &names));

    // Only empty folders can be removed, and only folders.
    CHECK_FALSE(fs::removeDir(dir.file("one")));
    CHECK(fs::isDir(dir.file("one")));
    CHECK(fs::removeDir(deep));
    CHECK_FALSE(fs::exists(deep));
    CHECK(fs::removeDir(deep));               // already gone: fine
    CHECK(fs::removeDir(dir.file("with/slash/")));
    CHECK_FALSE(fs::removeDir(dir.file("plain")));
    CHECK(fs::isFile(dir.file("plain")));
}

TEST_CASE("fs: reading and writing files") {
    TempDir dir("fsfiles");
    const std::string path = dir.file("data.bin");

    // Any bytes at all, including zeros and none.
    std::string bytes;
    for (int i = 0; i < 70000; ++i) bytes.push_back(char(i * 31));
    REQUIRE(fs::writeFile(path, bytes));
    CHECK(fs::isFile(path));
    CHECK_FALSE(fs::isDir(path));
    CHECK_FALSE(fs::exists(fs::tempName(path)));   // the temporary file is gone
    std::string back = "stale";
    REQUIRE(fs::readFile(path, &back));
    CHECK(back == bytes);

    // Writing again replaces the old contents.
    REQUIRE(fs::writeFile(path, "short"));
    REQUIRE(fs::readFile(path, &back));
    CHECK(back == "short");
    REQUIRE(fs::writeFile(path, ""));
    REQUIRE(fs::readFile(path, &back));
    CHECK(back.empty());
    CHECK(fs::readFile(path, nullptr));

    // What cannot be read or written says so, and leaves the output empty.
    back = "stale";
    CHECK_FALSE(fs::readFile(dir.file("missing"), &back));
    CHECK(back.empty());
    CHECK_FALSE(fs::readFile(dir.path, &back));                     // a folder is not a file
    CHECK_FALSE(fs::writeFile(dir.file("no/such/folder/file"), "x"));
    REQUIRE(fs::makeDirs(dir.file("folder")));
    CHECK_FALSE(fs::writeFile(dir.file("folder"), "x"));            // a folder is in the way
    CHECK(fs::isDir(dir.file("folder")));
    CHECK_FALSE(fs::exists(fs::tempName(dir.file("folder"))));
}

TEST_CASE("fs: replacing and removing files") {
    TempDir dir("fsmove");
    const std::string a = dir.file("a");
    const std::string b = dir.file("b");
    REQUIRE(fs::writeFile(a, "from a"));
    REQUIRE(fs::writeFile(b, "from b"));

    // Onto an existing file: the old contents go.
    CHECK(fs::replaceFile(a, b));
    CHECK_FALSE(fs::exists(a));
    std::string text;
    REQUIRE(fs::readFile(b, &text));
    CHECK(text == "from a");

    // Onto a free name.
    CHECK(fs::replaceFile(b, a));
    CHECK_FALSE(fs::exists(b));
    CHECK(fs::isFile(a));

    // Nothing to move, or a folder in the way: nothing is lost.
    CHECK_FALSE(fs::replaceFile(dir.file("missing"), a));
    CHECK(fs::isFile(a));
    REQUIRE(fs::makeDirs(dir.file("folder")));
    CHECK_FALSE(fs::replaceFile(a, dir.file("folder")));
    CHECK(fs::isFile(a));
    CHECK(fs::isDir(dir.file("folder")));

    CHECK(fs::removeFile(a));
    CHECK_FALSE(fs::exists(a));
    CHECK(fs::removeFile(a));                       // already gone: fine
    CHECK_FALSE(fs::removeFile(dir.file("folder")));   // never a folder
    CHECK(fs::isDir(dir.file("folder")));
}
