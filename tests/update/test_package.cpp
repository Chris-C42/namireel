// SPDX-License-Identifier: GPL-3.0-or-later
#include <unistd.h>

#include "doctest.h"
#include "util.h"

#include "update/app_folder.h"
#include "update/process.h"

using namespace nrtest;

TEST_CASE("package: the names an archive may hold") {
    std::string why;
    const std::vector<char> none;
    CHECK(checkArchiveNames({"NamiReel/", "NamiReel/launch.sh", "NamiReel/v0.8.1/", "NamiReel/v0.8.1/namireel"}, none,
                            "0.8.1", why));
    CHECK(checkArchiveNames({"./NamiReel/v0.8.1/run.sh"}, none, "0.8.1", why));
    // The version's folder must be there.
    CHECK_FALSE(checkArchiveNames({"NamiReel/", "NamiReel/v0.8.2/namireel"}, none, "0.8.1", why));
    CHECK_FALSE(checkArchiveNames({}, none, "0.8.1", why));
    // Nothing outside NamiReel/, nothing absolute, no "..".
    CHECK_FALSE(checkArchiveNames({"NamiReel/v0.8.1/x", "/etc/passwd"}, none, "0.8.1", why));
    CHECK_FALSE(checkArchiveNames({"NamiReel/v0.8.1/x", "NamiReel/../NamiReel/state.json"}, none, "0.8.1", why));
    CHECK_FALSE(checkArchiveNames({"NamiReel/v0.8.1/x", "Other/file"}, none, "0.8.1", why));
    CHECK_FALSE(checkArchiveNames({"NamiReel/v0.8.1/x", "NamiReelX/file"}, none, "0.8.1", why));
    CHECK_FALSE(checkArchiveNames({"NamiReel/v0.8.1/../../x"}, none, "0.8.1", why));
    CHECK_FALSE(checkArchiveNames({"NamiReel/v0.8.1//x"}, none, "0.8.1", why));
    CHECK_FALSE(checkArchiveNames({"NamiReel\\v0.8.1\\x", "NamiReel/v0.8.1/"}, none, "0.8.1", why));
    // Only files and folders: no links.
    CHECK(checkArchiveNames({"NamiReel/", "NamiReel/v0.8.1/x"}, {'d', '-'}, "0.8.1", why));
    CHECK_FALSE(checkArchiveNames({"NamiReel/", "NamiReel/v0.8.1/x"}, {'d', 'l'}, "0.8.1", why));
    CHECK_FALSE(checkArchiveNames({"NamiReel/", "NamiReel/v0.8.1/x"}, {'d', 'h'}, "0.8.1", why));
    CHECK_FALSE(checkArchiveNames({"NamiReel/", "NamiReel/v0.8.1/x"}, {'d'}, "0.8.1", why));
}

TEST_CASE("package: a version's files against its MANIFEST") {
    TempDir t;
    const std::string slot = t / "v0.8.1";
    std::map<std::string, std::string> files = slotFiles("0.8.1");
    writeSlot(slot, files);
    std::string why;
    CHECK(verifyManifest(slot, why));

    // A file changed.
    writeAll(slot + "/assets/fonts/a.ttf", "fonT");
    CHECK_FALSE(verifyManifest(slot, why));
    CHECK(why.find("assets/fonts/a.ttf") != std::string::npos);
    writeAll(slot + "/assets/fonts/a.ttf", "font");
    CHECK(verifyManifest(slot, why));

    // A file the MANIFEST does not list.
    writeAll(slot + "/extra.txt", "x");
    CHECK_FALSE(verifyManifest(slot, why));
    fs::removeFile(slot + "/extra.txt");

    // A file missing.
    fs::removeFile(slot + "/cacert.pem");
    CHECK_FALSE(verifyManifest(slot, why));
    writeAll(slot + "/cacert.pem", "certs");
    CHECK(verifyManifest(slot, why));

    // A link.
    REQUIRE(symlink("/etc/hostname", (slot + "/link").c_str()) == 0);
    CHECK_FALSE(verifyManifest(slot, why));
    fs::removeFile(slot + "/link");
    CHECK(verifyManifest(slot, why));

    // A MANIFEST that names a path outside, or is not one.
    const std::string good = readAll(slot + "/MANIFEST");
    writeAll(slot + "/MANIFEST", good + sha256Hex("x") + "  ../outside\n");
    CHECK_FALSE(verifyManifest(slot, why));
    writeAll(slot + "/MANIFEST", "garbage\n");
    CHECK_FALSE(verifyManifest(slot, why));
    writeAll(slot + "/MANIFEST", "");
    CHECK_FALSE(verifyManifest(slot, why));
    // "./" in front, as `sha256sum ./x` writes, and Windows line ends, are fine.
    std::string dotted;
    for (const auto& kv : files) dotted += sha256Hex(kv.second) + "  ./" + kv.first + "\r\n";
    writeAll(slot + "/MANIFEST", dotted);
    CHECK(verifyManifest(slot, why));
    // run.sh and namireel must be listed.
    files.erase("run.sh");
    fs::removeFile(slot + "/run.sh");
    writeAll(slot + "/MANIFEST", manifestFor(files));
    CHECK_FALSE(verifyManifest(slot, why));
}

TEST_CASE("package: removing a folder does not follow links") {
    TempDir t;
    const std::string keep = t / "keep";
    REQUIRE(fs::makeDirs(keep));
    writeAll(keep + "/precious", "tape");
    const std::string gone = t / "gone";
    REQUIRE(fs::makeDirs(gone + "/deep/er"));
    writeAll(gone + "/deep/er/file", "x");
    REQUIRE(symlink(keep.c_str(), (gone + "/link").c_str()) == 0);
    CHECK(removeTree(gone));
    CHECK_FALSE(fs::exists(gone));
    CHECK(readAll(keep + "/precious") == "tape");
    CHECK(removeTree(t / "never-there"));
}

TEST_CASE("package: the app folder's state files") {
    TempDir t;
    AppFolder f(t.path);
    CHECK(f.current().empty());
    REQUIRE(fs::makeDirs(t / "update"));
    writeAll(t / "update/current", "0.8.0\n");
    writeAll(t / "update/previous", "not a version\n");
    writeAll(t / "update/skip", "0.8.1\n\ngarbage\n0.8.2\r\n");
    CHECK(f.current() == "0.8.0");
    CHECK(f.previous().empty());
    CHECK(f.skipped() == std::vector<std::string>{"0.8.1", "0.8.2"});
    CHECK_FALSE(f.slotComplete("0.8.0"));
    writeSlot(t / "v0.8.0", slotFiles("0.8.0"));
    CHECK(f.slotComplete("0.8.0"));
    writeAll(t / "v0.8.0/namireel", "");
    CHECK_FALSE(f.slotComplete("0.8.0"));
    CHECK_FALSE(f.slotComplete("../x"));
    CHECK(f.writePending("install 0.8.1"));
    CHECK(f.pending() == "install 0.8.1");
    CHECK_FALSE(fs::exists(t / "update/pending.tmp"));
}

TEST_CASE("process: runs a program and reports how it ended") {
    REQUIRE(canRunProcesses());
    ProcessResult r = runProcess({"/bin/sh", "-c", "echo out; echo err >&2; exit 3"}, 10.0);
    CHECK(r.started);
    CHECK(r.exitCode == 3);
    CHECK(r.output.find("out") != std::string::npos);
    CHECK(r.output.find("err") != std::string::npos);
    CHECK_FALSE(r.ok());
    r = runProcess({"/bin/sh", "-c", "kill -9 $$"}, 10.0);
    CHECK(r.signal == 9);
    r = runProcess({"/bin/sh", "-c", "sleep 30"}, 0.3);
    CHECK(r.timedOut);
    r = runProcess({"/no/such/program"}, 1.0);
    CHECK_FALSE(r.started);
    CHECK_FALSE(r.describe().empty());
    std::atomic<bool> cancel(true);
    r = runProcess({"/bin/sh", "-c", "sleep 30"}, 0.0, &cancel);
    CHECK(r.cancelled);
    r = runProcess({"sh", "-c", "echo $NR_TEST_VALUE"}, 10.0, nullptr, 1024, {"NR_TEST_VALUE=hello"});
    CHECK(r.ok());
    CHECK(r.output == "hello\n");
    // Output past the limit is dropped, and the program still finishes.
    r = runProcess({"/bin/sh", "-c", "i=0; while [ $i -lt 2000 ]; do echo 0123456789; i=$((i+1)); done"}, 10.0, nullptr, 100);
    CHECK(r.ok());
    CHECK(r.output.size() == 100);
    // The app's own descriptors are not handed on.
    const int fd = dup2(1, 57);
    REQUIRE(fd == 57);
    r = runProcess({"/bin/sh", "-c", "ls /proc/self/fd"}, 10.0);
    CHECK(r.output.find(std::to_string(fd) + "\n") == std::string::npos);
    close(fd);
}
