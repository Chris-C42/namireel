#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""NamiReel's release tool: makes the files an update is published as. It uploads nothing.

  python -I tools/release.py cut --notes NOTES.txt [--release-base URL]
      From the staged Brick Pro folder (dist/brick/NamiReel/, made by "wsl-build.sh device"),
      writes into dist/release/:
        namireel-<version>-brick.tar.gz          the whole app folder, NamiReel/, made the same
                                                 way every time (sorted, fixed times and owners)
        namireel-<version>-brick.tar.gz.sha256   its SHA-256, as sha256sum writes it
        test.json                                the test lane's file, naming that download
        release-<version>.txt                    what this tool needs to promote it later
      and prints exactly which files go where.

  python -I tools/release.py promote [--version V]
      Turns the tested build's lane file into the stable one: stable.json names the very same
      download (URL, size, SHA-256) as test.json, with "lane": "stable". Prints where it goes.

  python -I tools/release.py check FILE [--lane stable|test]
      Reads a lane file with the same rules as the app (src/update/lane.cpp) and says what a
      Brick would make of it.

The notes file: up to three lines of what is new, each at most 64 bytes (lines starting with
"#" and empty lines are left out). See docs/releasing.md.
"""

import argparse
import gzip
import hashlib
import io
import json
import os
import re
import sys
import tarfile

HERE = os.path.dirname(os.path.abspath(__file__))
PROJECT = os.path.dirname(HERE)
DEFAULT_DIST = os.path.join(PROJECT, "dist", "brick", "NamiReel")
DEFAULT_OUT = os.path.join(PROJECT, "dist", "release")

LANE_FORMAT = 1
MAX_LANE_BYTES = 64 * 1024
MAX_PACKAGE_BYTES = 256 << 20
NOTE_LINES = 3
MAX_NOTE_BYTES = 64
# Every entry in the archive carries this time (2026-12-11 00:00 UTC): the same build gives the
# same archive, byte for byte.
FIXED_MTIME = 1796947200
VERSION_RE = re.compile(r"^[0-9]{1,5}(\.[0-9]{1,5}){0,3}$")


class Refused(Exception):
    pass


def version_key(v):
    parts = [int(p) for p in v.split(".")]
    return parts + [0] * (4 - len(parts))


def sha256_file(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 16), b""):
            h.update(chunk)
    return h.hexdigest()


def read_key_values(path):
    out = {}
    with open(path, encoding="utf-8") as f:
        for line in f:
            line = line.strip()
            if "=" in line:
                k, v = line.split("=", 1)
                out[k.strip()] = v.strip()
    return out


def check_url(url, allow_file=False):
    if not url or len(url) > 2000 or any(ord(c) <= 0x20 or ord(c) >= 0x7F for c in url):
        return False
    m = re.match(r"^([A-Za-z]+)://(.+)$", url)
    if not m:
        return False
    scheme = m.group(1).lower()
    return scheme == "https" or (scheme == "file" and allow_file)


def check_lane(data, want_lane=None):
    """The app's rules (src/update/lane.cpp). Returns (lane dict, notes) or raises Refused."""
    if len(data) == 0:
        raise Refused("the lane file is empty")
    if len(data) > MAX_LANE_BYTES:
        raise Refused("the lane file is too large")
    try:
        j = json.loads(data.decode("utf-8"))
    except (UnicodeDecodeError, ValueError):
        raise Refused("the lane file is not JSON")
    if not isinstance(j, dict):
        raise Refused("the lane file is not a JSON object")
    fmt = j.get("format")
    if not isinstance(fmt, int) or isinstance(fmt, bool) or fmt < 1:
        raise Refused("no format number")
    if fmt > LANE_FORMAT:
        raise Refused("format %d is newer than the app reads (%d)" % (fmt, LANE_FORMAT))
    if j.get("app") != "namireel":
        raise Refused("not for NamiReel")
    if j.get("platform") != "brick":
        raise Refused("not for the Brick Pro")
    if "lane" in j:
        if not isinstance(j["lane"], str):
            raise Refused("lane is not text")
        if want_lane and j["lane"] != want_lane:
            raise Refused("the file is for the %s lane, not %s" % (j["lane"], want_lane))
    v = j.get("version")
    if not isinstance(v, str) or not VERSION_RE.match(v):
        raise Refused("no usable version")
    if not isinstance(j.get("url"), str) or not check_url(j["url"]):
        raise Refused("the download address is missing or not https://")
    size = j.get("size")
    if not isinstance(size, int) or isinstance(size, bool) or size <= 0 or size > MAX_PACKAGE_BYTES:
        raise Refused("the size is missing or out of range")
    sha = j.get("sha256")
    if not isinstance(sha, str) or not re.match(r"^[0-9a-fA-F]{64}$", sha):
        raise Refused("the SHA-256 is missing or not 64 hex digits")
    if "unpacked_size" in j:
        u = j["unpacked_size"]
        if not isinstance(u, int) or isinstance(u, bool) or u < 0 or u > 4 * MAX_PACKAGE_BYTES:
            raise Refused("unpacked_size is out of range")
    if "min_from" in j and (not isinstance(j["min_from"], str) or not VERSION_RE.match(j["min_from"])):
        raise Refused("min_from is not a version")
    notes = j.get("notes", [])
    if isinstance(notes, str):
        notes = [notes]
    shown = [n for n in notes if isinstance(n, str)][:NOTE_LINES] if isinstance(notes, list) else []
    return j, shown


def read_notes(path):
    lines = []
    with open(path, encoding="utf-8") as f:
        for raw in f:
            line = " ".join(raw.strip().split())
            if not line or line.startswith("#"):
                continue
            if len(line.encode("utf-8")) > MAX_NOTE_BYTES:
                raise Refused("a note is longer than %d bytes: %r" % (MAX_NOTE_BYTES, line))
            lines.append(line)
    if not lines:
        raise Refused("the notes file says nothing")
    if len(lines) > NOTE_LINES:
        raise Refused("the notes file has %d lines; the card shows %d" % (len(lines), NOTE_LINES))
    return lines


def verify_manifest(slot):
    listed = {}
    with open(os.path.join(slot, "MANIFEST"), encoding="utf-8") as f:
        for line in f:
            line = line.rstrip("\r\n")
            if not line:
                continue
            m = re.match(r"^([0-9a-fA-F]{64}) [ *](.+)$", line)
            if not m:
                raise Refused("a MANIFEST line is not \"<sha256>  <path>\": %r" % line)
            listed[m.group(2)[2:] if m.group(2).startswith("./") else m.group(2)] = m.group(1).lower()
    found = []
    for dirpath, dirnames, filenames in os.walk(slot):
        dirnames.sort()
        for name in filenames:
            full = os.path.join(dirpath, name)
            if os.path.islink(full):
                raise Refused("the version's folder holds a link: %s" % full)
            rel = os.path.relpath(full, slot).replace(os.sep, "/")
            if rel != "MANIFEST":
                found.append(rel)
    for rel in found:
        if rel not in listed:
            raise Refused("a file is not in the MANIFEST: %s" % rel)
        if sha256_file(os.path.join(slot, rel)) != listed[rel]:
            raise Refused("a file does not match the MANIFEST: %s" % rel)
    if len(found) != len(listed):
        raise Refused("the MANIFEST lists files that are not there")
    for must in ("namireel", "run.sh"):
        if must not in listed:
            raise Refused("the MANIFEST does not list %s" % must)
    return len(found)


def archive_entries(dist, version):
    """(archive name, full path or None for a folder) for everything that ships, sorted."""
    keep_top = {"launch.sh", "config.json", "icon.png", "README.txt", "args-example.txt"}
    slot = "v" + version
    entries = [("NamiReel", None)]
    for name in sorted(os.listdir(dist)):
        full = os.path.join(dist, name)
        if name in keep_top and os.path.isfile(full):
            entries.append(("NamiReel/" + name, full))
        elif name == "update":
            entries.append(("NamiReel/update", None))
            entries.append(("NamiReel/update/current", os.path.join(full, "current")))
        elif name == slot:
            for dirpath, dirnames, filenames in os.walk(full):
                dirnames.sort()
                rel_dir = os.path.relpath(dirpath, dist).replace(os.sep, "/")
                entries.append(("NamiReel/" + rel_dir, None))
                for f in sorted(filenames):
                    entries.append(("NamiReel/" + rel_dir + "/" + f, os.path.join(dirpath, f)))
        # Anything else (args.txt, lane.txt, other versions, trash) is the player's or stale.
    missing = [n for n in ("NamiReel/launch.sh", "NamiReel/config.json", "NamiReel/update/current",
                           "NamiReel/" + slot + "/namireel") if n not in dict(entries)]
    if missing:
        raise Refused("the staged folder lacks %s" % ", ".join(missing))
    return entries


def make_archive(entries, version, path):
    executable = {"NamiReel/launch.sh", "NamiReel/v%s/run.sh" % version, "NamiReel/v%s/namireel" % version}
    raw = io.BytesIO()
    with tarfile.open(fileobj=raw, mode="w", format=tarfile.USTAR_FORMAT) as tar:
        for name, full in entries:
            info = tarfile.TarInfo(name)
            info.mtime = FIXED_MTIME
            info.uid = info.gid = 0
            info.uname = info.gname = "root"
            if full is None:
                info.type = tarfile.DIRTYPE
                info.mode = 0o755
                tar.addfile(info)
            else:
                info.size = os.path.getsize(full)
                info.mode = 0o755 if name in executable else 0o644
                with open(full, "rb") as f:
                    tar.addfile(info, f)
    data = raw.getvalue()
    unpacked = sum(os.path.getsize(f) for _, f in entries if f) + 4096 * len(entries)
    with open(path + ".part", "wb") as out:
        with gzip.GzipFile(filename="", mode="wb", fileobj=out, compresslevel=9, mtime=0) as gz:
            gz.write(data)
    os.replace(path + ".part", path)
    return unpacked


def derive_release_base(update_url):
    m = re.match(r"^https://([A-Za-z0-9-]+)\.github\.io/([A-Za-z0-9._-]+)(/|$)", update_url or "")
    if not m:
        return None
    return "https://github.com/%s/%s/releases/download" % (m.group(1), m.group(2))


def lane_json(fields):
    return (json.dumps(fields, indent=2, ensure_ascii=False) + "\n").encode("utf-8")


def cmd_cut(args):
    dist = os.path.abspath(args.dist)
    out = os.path.abspath(args.out)
    current = os.path.join(dist, "update", "current")
    if not os.path.isfile(current):
        raise Refused("%s is not a staged NamiReel folder (no update/current); run wsl-build.sh device" % dist)
    with open(current, encoding="utf-8") as f:
        version = f.readline().strip()
    if not VERSION_RE.match(version):
        raise Refused("update/current holds %r, not a version" % version)
    slot = os.path.join(dist, "v" + version)
    build = read_key_values(os.path.join(slot, "build.txt"))
    if build.get("version") != version:
        raise Refused("v%s/build.txt says version %r" % (version, build.get("version")))
    update_url = build.get("update_url", "")
    count = verify_manifest(slot)
    notes = read_notes(args.notes)

    release_base = args.release_base or derive_release_base(update_url)
    if not release_base:
        raise Refused("no --release-base given, and none follows from the build's update address %r" % update_url)
    release_base = release_base.rstrip("/")
    tag = "v" + version
    name = "namireel-%s-brick.tar.gz" % version
    url = "%s/%s/%s" % (release_base, tag, name)
    if not check_url(url):
        raise Refused("the download address would be %r, which is not https://" % url)

    os.makedirs(out, exist_ok=True)
    archive = os.path.join(out, name)
    unpacked = make_archive(archive_entries(dist, version), version, archive)
    size = os.path.getsize(archive)
    sha = sha256_file(archive)
    with open(archive + ".sha256", "w", encoding="utf-8", newline="\n") as f:
        f.write("%s  %s\n" % (sha, name))

    fields = {
        "format": LANE_FORMAT,
        "app": "namireel",
        "platform": "brick",
        "lane": "test",
        "version": version,
        "notes": notes,
        "url": url,
        "size": size,
        "sha256": sha,
        "unpacked_size": unpacked,
    }
    if args.min_from:
        if not VERSION_RE.match(args.min_from):
            raise Refused("--min-from %r is not a version" % args.min_from)
        fields["min_from"] = args.min_from
    data = lane_json(fields)
    check_lane(data, "test")
    with open(os.path.join(out, "test.json"), "wb") as f:
        f.write(data)
    with open(os.path.join(out, "release-%s.txt" % version), "w", encoding="utf-8", newline="\n") as f:
        f.write("version=%s\nupdate_url=%s\nrelease_base=%s\nfile=%s\nsize=%d\nsha256=%s\n"
                % (version, update_url, release_base, name, size, sha))

    print("NamiReel %s: %d files checked against the MANIFEST; %s, %d bytes, SHA-256 %s" % (version, count, name, size, sha))
    print()
    print("Nothing has been uploaded. To publish it on the test lane, upload exactly these:")
    print("  1. %s" % archive)
    print("     as an asset of the GitHub release tagged %s, so that it is served at" % tag)
    print("     %s" % url)
    print("  2. %s" % os.path.join(out, "test.json"))
    if update_url:
        print("     to the Pages site, so that it is served at %s/test.json" % update_url.rstrip("/"))
    else:
        print("     to the Pages site, at <update address>/test.json. WARNING: this build has no update")
        print("     address (NR_UPDATE_URL in CMakeLists.txt), so it never looks for updates itself.")
    print("  (%s and release-%s.txt stay here.)" % (os.path.basename(archive) + ".sha256", version))
    print("Upload the archive first and check that its address answers before the lane file goes up.")
    return 0


def cmd_promote(args):
    out = os.path.abspath(args.out)
    test_path = os.path.join(out, "test.json")
    with open(test_path, "rb") as f:
        data = f.read()
    j, _ = check_lane(data, "test")
    version = j["version"]
    if args.version and args.version != version:
        raise Refused("test.json is %s, not %s" % (version, args.version))
    info_path = os.path.join(out, "release-%s.txt" % version)
    info = read_key_values(info_path) if os.path.isfile(info_path) else {}
    archive = os.path.join(out, info.get("file", "namireel-%s-brick.tar.gz" % version))
    if os.path.isfile(archive):
        if os.path.getsize(archive) != j["size"] or sha256_file(archive) != j["sha256"].lower():
            raise Refused("%s is not the download test.json names" % archive)
    else:
        print("(the archive is not here to check against; test.json is promoted as it is)")
    stable = dict(j)
    stable["lane"] = "stable"
    sdata = lane_json(stable)
    check_lane(sdata, "stable")
    with open(os.path.join(out, "stable.json"), "wb") as f:
        f.write(sdata)
    print("stable.json: NamiReel %s, the same download as the test lane:" % version)
    print("  %s, %d bytes, SHA-256 %s" % (j["url"], j["size"], j["sha256"]))
    print()
    print("Nothing has been uploaded. To release it, upload exactly this one file:")
    print("  %s" % os.path.join(out, "stable.json"))
    if info.get("update_url"):
        print("  to the Pages site, so that it is served at %s/stable.json" % info["update_url"].rstrip("/"))
    else:
        print("  to the Pages site, at <update address>/stable.json")
    print("The download itself is already in the release tagged v%s; it is not uploaded again." % version)
    return 0


def cmd_check(args):
    with open(args.file, "rb") as f:
        data = f.read()
    j, notes = check_lane(data, args.lane)
    print("a Brick on the %s lane reads it: NamiReel %s, %d bytes from %s" % (args.lane or j.get("lane", "?"), j["version"], j["size"], j["url"]))
    for n in notes:
        print("  - %s" % n)
    return 0


def main(argv):
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = p.add_subparsers(dest="cmd")
    c = sub.add_parser("cut", help="make the archive, its SHA-256, and test.json")
    c.add_argument("--notes", required=True, help="up to three lines of what is new")
    c.add_argument("--dist", default=DEFAULT_DIST, help="the staged NamiReel folder (default: dist/brick/NamiReel)")
    c.add_argument("--out", default=DEFAULT_OUT, help="where the files go (default: dist/release)")
    c.add_argument("--release-base", help="e.g. https://github.com/OWNER/REPO/releases/download "
                   "(default: from the build's update address when it is a github.io one)")
    c.add_argument("--min-from", help="the oldest version that may install this one directly")
    pr = sub.add_parser("promote", help="make stable.json from test.json")
    pr.add_argument("--out", default=DEFAULT_OUT)
    pr.add_argument("--version", help="refuse unless test.json is this version")
    ch = sub.add_parser("check", help="read a lane file as the app would")
    ch.add_argument("file")
    ch.add_argument("--lane", choices=["stable", "test"])
    args = p.parse_args(argv)
    try:
        if args.cmd == "cut":
            return cmd_cut(args)
        if args.cmd == "promote":
            return cmd_promote(args)
        if args.cmd == "check":
            return cmd_check(args)
        p.print_help()
        return 2
    except Refused as e:
        print("release.py: refused: %s" % e, file=sys.stderr)
        return 1
    except OSError as e:
        print("release.py: %s" % e, file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
