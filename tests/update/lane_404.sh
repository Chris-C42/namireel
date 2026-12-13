#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# A Brick on the stable lane while no stable.json is published: the real updater (namireel
# --update-tool, the same code as the check at start) and the real curl, against a local HTTPS
# server that, like the Pages site before the first release to stable, has test.json but answers
# 404 for stable.json.
#
#   stable lane, 404       no answer (exit 4), in curl's words "the server has no such file" (its
#                          exit status 22), nothing offered, nothing left in the data folder, the
#                          app folder and the player's files as they were
#   test lane              the same server offers its version: so the 404 above is the server's
#                          answer, not a broken connection or certificate
#   stable.json put up     the stable lane offers it at the next check
#
# Usage: sh tests/update/lane_404.sh NAMIREEL_PROGRAM PROJECT_DIR
# Needs python3, openssl, and curl (the server is Python's own, with a certificate made here).
set -u
prog=$1
T=$(mktemp -d /tmp/nr-lane404.XXXXXX)
server=
cleanup() {
    [ -n "$server" ] && kill "$server" 2>/dev/null
    rm -rf "$T"
}
trap cleanup EXIT

pass=0
fail=0
expect() { # DESCRIPTION COMMAND...
    d_=$1
    shift
    if "$@"; then pass=$((pass + 1)); echo "ok   $d_"; else fail=$((fail + 1)); echo "FAIL $d_"; fi
}
same() { [ "$1" = "$2" ] || { echo "     got [$1], wanted [$2]"; return 1; }; }

# ---- a certificate for 127.0.0.1, and the server ----
openssl req -x509 -newkey rsa:2048 -nodes -days 2 -subj /CN=127.0.0.1 \
    -addext "subjectAltName=IP:127.0.0.1" -keyout "$T/key.pem" -out "$T/cert.pem" >/dev/null 2>&1 ||
    { echo "lane_404: openssl could not make a certificate"; exit 1; }
mkdir -p "$T/web/update"
cat >"$T/server.py" <<'EOF'
import functools, http.server, os, ssl, sys
root, cert, key, portfile = sys.argv[1:5]
class Quiet(http.server.SimpleHTTPRequestHandler):
    def log_message(self, *args):
        pass
srv = http.server.HTTPServer(("127.0.0.1", 0), functools.partial(Quiet, directory=root))
ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
ctx.load_cert_chain(cert, key)
srv.socket = ctx.wrap_socket(srv.socket, server_side=True)
with open(portfile + ".tmp", "w") as f:
    f.write(str(srv.server_address[1]))
os.rename(portfile + ".tmp", portfile)
srv.serve_forever()
EOF
python3 "$T/server.py" "$T/web" "$T/cert.pem" "$T/key.pem" "$T/port" &
server=$!
n=0
while [ ! -s "$T/port" ] && [ $n -lt 100 ]; do sleep 0.1; n=$((n + 1)); done
[ -s "$T/port" ] || { echo "lane_404: the server did not start"; exit 1; }
url=https://127.0.0.1:$(cat "$T/port")/update

# ---- a card as tools/gift_card.py makes it: 0.8.1, no lane.txt, no state.json ----
root=$T/sd/Apps/NamiReel
data=$T/sd/NamiReel
mkdir -p "$root/update" "$root/v0.8.1" "$data/tapes/driftwood radio"
printf '0.8.1\n' >"$root/update/current"
printf '#!/bin/sh\n' >"$root/v0.8.1/run.sh"
printf 'program\n' >"$root/v0.8.1/namireel"
printf 'manifest\n' >"$root/v0.8.1/MANIFEST"
printf '{}' >"$data/tapes/driftwood radio/project.json"
printf 'Robin\n' >"$data/welcome.txt"
sum() { (cd "$T/sd" && find . -type f ! -path './NamiReel/update/*' -exec sha256sum {} \; | LC_ALL=C sort -k 2) | sha256sum; }
before=$(sum)

lane() { # LANE VERSION: a lane file naming a download that is never fetched by "check"
    printf '{"format": 1, "app": "namireel", "platform": "brick", "lane": "%s", "version": "%s", "notes": ["new"], "url": "https://127.0.0.1/x.tar.gz", "size": 10, "sha256": "%s"}\n' \
        "$1" "$2" "$(printf '%064d' 0)"
}
lane test 0.8.2 >"$T/web/update/test.json"
tool() { # [--lane L]: the updater's check, as at start
    "$prog" --update-tool check --app-root "$root" --data "$data" --update-url "$url" --ca-file "$T/cert.pem" "$@" >"$T/tool.log" 2>&1
}

# ---- the stable lane, while only test.json is published ----
expect "stable.json is not there: the server answers 404" \
    same "$(curl -s -o /dev/null -w '%{http_code}' --cacert "$T/cert.pem" "$url/stable.json")" 404
tool
rc=$?
expect "the stable lane (no lane.txt) gets no answer (exit 4, got $rc)" same "$rc" 4
expect "... it asked for stable.json" grep -q "checking $url/stable.json" "$T/tool.log"
expect "... in curl's words: the server has no such file (curl exit 22)" sh -c "grep -q 'detail: the server has no such file (curl exit 22' '$T/tool.log'"
expect "... nothing is offered" sh -c "! grep -q '^offered:' '$T/tool.log'"
expect "... nothing is left in the data folder's update folder" \
    same "$(find "$data/update" -type f 2>/dev/null | wc -l | tr -d ' ')" 0
expect "... the app folder and the player's files are as they were" same "$(sum)" "$before"
expect "... no state.json was made" test ! -e "$data/state.json"

# ---- the same server, the test lane: the connection and the certificate are good ----
tool --lane test
rc=$?
expect "the test lane on the same server offers 0.8.2 (exit 0, got $rc)" same "$rc" 0

# ---- the day stable.json goes up ----
lane stable 0.8.2 >"$T/web/update/stable.json"
tool
rc=$?
expect "once stable.json is up, the stable lane offers 0.8.2 (exit 0, got $rc)" same "$rc" 0
expect "... and still nothing of the player's changed" same "$(sum)" "$before"

if [ "$fail" -ne 0 ]; then echo "--- the last tool output:"; cat "$T/tool.log"; fi
echo "lane_404: $pass passed, $fail failed"
[ "$fail" -eq 0 ]
