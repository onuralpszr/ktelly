#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 Ktelly contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Shares a test picture to a pretend TV on this machine and checks that real video arrives.
# Usage: tests/smoke-test.sh path/to/ktelly [encoder]

set -euo pipefail

KTELLY=${1:?path to the ktelly binary}
ENCODER=${2:-}
HERE=$(cd "$(dirname "$0")" && pwd)
WORK=$(mktemp -d)
trap 'kill "$FAKE" 2>/dev/null || true; rm -rf "$WORK"' EXIT

python3 "$HERE/fake-renderer.py" "$WORK/out.ts" 5 > "$WORK/fake.log" 2>&1 &
FAKE=$!
sleep 1

KTELLY_ENCODER=$ENCODER timeout 30 "$KTELLY" --cast 127.0.0.1 --test > "$WORK/ktelly.log" 2>&1 || true

echo "Ktelly said:"
sed 's/^/  /' "$WORK/ktelly.log"
echo "The pretend TV said:"
sed 's/^/  /' "$WORK/fake.log"

streams=$(ffprobe -v error -show_entries stream=codec_name,width,height -of csv=p=0 "$WORK/out.ts" | tr '\n' ' ')
echo "Streams: $streams"
if [[ $streams != *h264,1920,1080* ]]; then
    echo "No 1080p H.264 video arrived"
    exit 1
fi
echo "Video arrived fine"
