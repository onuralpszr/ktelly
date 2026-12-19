#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 Telly contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Shares a test picture to a pretend DLNA TV, a pretend Chromecast and a pretend Miracast TV
# on this machine and checks that real video arrives at each.
# Usage: tests/smoke-test.sh path/to/telly [encoder]

set -euo pipefail

TELLY=${1:?path to the telly binary}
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

TELLY_ENCODER=$ENCODER timeout 30 "$TELLY" --cast 127.0.0.1 --test > "$WORK/telly.log" 2>&1 || true

echo "Telly said:"
sed 's/^/  /' "$WORK/telly.log"
echo "The pretend TV said:"
sed 's/^/  /' "$WORK/fake.log"

grep -q "user agent: .*SEC_HHP_.*Telly/" "$WORK/fake.log" || { echo "Telly did not tell the TV its name"; exit 1; }
check "$WORK/out.ts" "pretend TV"

echo "== Google Cast"
python3 "$HERE/fake-cast.py" 18009 "$WORK/cast.ts" 6 > "$WORK/cast.log" 2>&1 &
CAST=$!
sleep 2

TELLY_ENCODER=$ENCODER timeout 60 "$TELLY" --cast cast://127.0.0.1:18009 --test > "$WORK/telly-cast.log" 2>&1 || true

echo "Telly said:"
sed 's/^/  /' "$WORK/telly-cast.log"
echo "The pretend Chromecast said:"
sed 's/^/  /' "$WORK/cast.log"
grep -q "cors: \*" "$WORK/cast.log" || { echo "The playlist was served without the CORS header Chromecast needs"; exit 1; }
grep -q 'CODECS="avc1.*,mp4a.40.2"' "$WORK/cast.log" || { echo "The playlist does not say it has sound"; exit 1; }
check "$WORK/cast.ts" "pretend Chromecast"

echo "== Playing a file"
# The pretend devices from above still hold their ports.
kill $FAKE $CAST 2>/dev/null || true
wait $FAKE $CAST 2>/dev/null || true
# A short film with sound and Turkish subtitles in the old Windows code page.
VENC=x264enc
gst-inspect-1.0 --exists x264enc || VENC=openh264enc
gst-launch-1.0 -q videotestsrc num-buffers=90 ! video/x-raw,width=640,height=360,framerate=30/1 ! $VENC ! h264parse ! queue ! mp4mux name=m \
    ! filesink location="$WORK/film.mp4" audiotestsrc num-buffers=130 ! fdkaacenc ! queue ! m.
printf '1\r\n00:00:00,500 --> 00:00:02,500\r\nG\xfcne\xfe \xfd\xfe\xfd\xf0\xfd\r\n' > "$WORK/film.tr.srt"

python3 "$HERE/fake-renderer.py" "$WORK/film-tv.mp4" 3 > "$WORK/file.log" 2>&1 &
FAKE=$!
sleep 1
timeout 30 "$TELLY" --cast 127.0.0.1 "$WORK/film.mp4" > "$WORK/telly-file.log" 2>&1 || true
kill $FAKE 2>/dev/null || true
wait $FAKE 2>/dev/null || true
echo "Telly said:"
sed 's/^/  /' "$WORK/telly-file.log"
echo "The pretend TV said:"
grep -v "^action\|^user agent" "$WORK/file.log" | sed 's/^/  /'
grep -q "status: 206" "$WORK/file.log" || { echo "The file was not served with byte ranges"; exit 1; }
grep -q "subtitles: Güneş ışığı" "$WORK/file.log" || { echo "The TV did not get readable subtitles"; exit 1; }
cmp -s "$WORK/film.mp4" "$WORK/film-tv.mp4" || { echo "The TV got a different file"; exit 1; }
echo "The file arrived as it is, with its subtitles"

echo "== A TV that cannot play the file"
FAKE_REFUSE_FILES=1 python3 "$HERE/fake-renderer.py" "$WORK/converted.ts" 2 > "$WORK/refuse.log" 2>&1 &
FAKE=$!
sleep 1
TELLY_ENCODER=$ENCODER timeout 30 "$TELLY" --cast 127.0.0.1 "$WORK/film.mp4" > "$WORK/telly-refuse.log" 2>&1 || true
kill $FAKE 2>/dev/null || true
wait $FAKE 2>/dev/null || true
sed 's/^/  /' "$WORK/telly-refuse.log"
grep -q "Converting" "$WORK/telly-refuse.log" || { echo "Telly did not convert the file"; exit 1; }
check "$WORK/converted.ts" "pretend TV that cannot play the file"

echo "== A file on Google Cast"
python3 "$HERE/fake-cast.py" 18009 "$WORK/film-cast.mp4" 3 > "$WORK/cast-file.log" 2>&1 &
CAST=$!
sleep 2
timeout 30 "$TELLY" --cast cast://127.0.0.1:18009 "$WORK/film.mp4" > "$WORK/telly-cast-file.log" 2>&1 || true
sed 's/^/  /' "$WORK/telly-cast-file.log" "$WORK/cast-file.log"
grep -q "subtitles: text/vtt cors: \* WEBVTT" "$WORK/cast-file.log" || { echo "The Cast device did not get WebVTT subtitles it may load"; exit 1; }
cmp -s "$WORK/film.mp4" "$WORK/film-cast.mp4" || { echo "The Cast device got a different file"; exit 1; }
echo "The file arrived as it is at the pretend Chromecast"

echo "== Miracast"
# The pretend TV answers like a Samsung and decodes what arrives. TELLY_MIRACAST_LOCAL skips Wi-Fi Direct.
TELLY_MIRACAST_LOCAL=1 TELLY_ENCODER=$ENCODER timeout 25 "$TELLY" --miracast "Test TV" --test > "$WORK/telly-miracast.log" 2>&1 &
TELLY_PID=$!
python3 "$HERE/fake-miracast-sink.py" 5 > "$WORK/miracast.log" 2>&1 || MIRACAST_FAILED=1
kill -INT $TELLY_PID 2>/dev/null || true
wait $TELLY_PID 2>/dev/null || true
sed 's/^/  /' "$WORK/telly-miracast.log" "$WORK/miracast.log"
[ -z "${MIRACAST_FAILED:-}" ] || { echo "No Constrained Baseline video arrived at the pretend Miracast TV"; exit 1; }
echo "Video arrived fine at the pretend Miracast TV"
