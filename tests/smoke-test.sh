#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 Ktelly contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Shares a test picture to a pretend DLNA TV and a pretend Chromecast on this machine and
# checks that real video arrives at both.
# Usage: tests/smoke-test.sh path/to/ktelly [encoder]

set -euo pipefail

KTELLY=${1:?path to the ktelly binary}
ENCODER=${2:-}
HERE=$(cd "$(dirname "$0")" && pwd)
WORK=$(mktemp -d)
FAKE=""
CAST=""
trap 'kill $FAKE $CAST 2>/dev/null || true; rm -rf "$WORK"' EXIT

check() {
    local streams
    streams=$(ffprobe -v error -show_entries stream=codec_name,width,height -of csv=p=0 "$1" | sort -u | tr '\n' ' ')
    echo "Streams: $streams"
    if [[ $streams != *h264,1920,1080* ]]; then
        echo "No 1080p H.264 video arrived at the $2"
        exit 1
    fi
    echo "Video arrived fine at the $2"
}

echo "== DLNA"

python3 "$HERE/fake-renderer.py" "$WORK/out.ts" 5 > "$WORK/fake.log" 2>&1 &
FAKE=$!
sleep 1

KTELLY_ENCODER=$ENCODER timeout 30 "$KTELLY" --cast 127.0.0.1 --test > "$WORK/ktelly.log" 2>&1 || true

echo "Ktelly said:"
sed 's/^/  /' "$WORK/ktelly.log"
echo "The pretend TV said:"
sed 's/^/  /' "$WORK/fake.log"

grep -q "user agent: .*SEC_HHP_.*Ktelly/" "$WORK/fake.log" || { echo "Ktelly did not tell the TV its name"; exit 1; }
check "$WORK/out.ts" "pretend TV"

echo "== Google Cast"
python3 "$HERE/fake-cast.py" 18009 "$WORK/cast.ts" 6 > "$WORK/cast.log" 2>&1 &
CAST=$!
sleep 2

KTELLY_ENCODER=$ENCODER timeout 60 "$KTELLY" --cast cast://127.0.0.1:18009 --test > "$WORK/ktelly-cast.log" 2>&1 || true

echo "Ktelly said:"
sed 's/^/  /' "$WORK/ktelly-cast.log"
echo "The pretend Chromecast said:"
sed 's/^/  /' "$WORK/cast.log"
grep -q "cors: \*" "$WORK/cast.log" || { echo "The playlist was served without the CORS header Chromecast needs"; exit 1; }
grep -q 'CODECS="avc1.*,mp4a.40.2"' "$WORK/cast.log" || { echo "The playlist does not say it has sound"; exit 1; }
check "$WORK/cast.ts" "pretend Chromecast"
