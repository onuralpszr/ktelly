#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Ktelly contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""A pretend Google Cast device for tests.

Speaks the Cast protocol over TLS like a Chromecast, opens the media player when asked and,
when told to play, downloads the HLS playlist and a few segments the way the real player does.
The video is saved for ffprobe to check. After the given number of seconds it reports that
playback finished.

Usage: fake-cast.py PORT OUTPUT.ts SECONDS
"""

import json
import os
import socket
import ssl
import struct
import subprocess
import sys
import tempfile
import threading
import time
import urllib.parse
import urllib.request

PORT, OUTPUT, SECONDS = int(sys.argv[1]), sys.argv[2], float(sys.argv[3])
RECEIVER = "urn:x-cast:com.google.cast.receiver"
MEDIA = "urn:x-cast:com.google.cast.media"
HEARTBEAT = "urn:x-cast:com.google.cast.tp.heartbeat"


def log(*args):
    print(*args, flush=True)


def varint(value):
    out = bytearray()
    while value >= 0x80:
        out.append((value & 0x7F) | 0x80)
        value >>= 7
    out.append(value)
    return bytes(out)


def encode(source, destination, namespace, payload):
    body = b"\x08\x00"
    for field, text in ((2, source), (3, destination), (4, namespace)):
        data = text.encode()
        body += varint(field << 3 | 2) + varint(len(data)) + data
    body += b"\x28\x00"
    data = json.dumps(payload).encode()
    body += varint(6 << 3 | 2) + varint(len(data)) + data
    return struct.pack(">I", len(body)) + body


def decode(body):
    fields, pos = {}, 0
    while pos < len(body):
        key, shift = 0, 0
        while True:
            byte = body[pos]
            pos += 1
            key |= (byte & 0x7F) << shift
            shift += 7
            if not byte & 0x80:
                break
        field, kind = key >> 3, key & 7
        value, shift = 0, 0
        while True:
            byte = body[pos]
            pos += 1
            value |= (byte & 0x7F) << shift
            shift += 7
            if not byte & 0x80:
                break
        if kind == 2:
            fields[field] = body[pos:pos + value].decode()
            pos += value
    return fields


def read_exact(conn, size):
    data = b""
    while len(data) < size:
        chunk = conn.recv(size - len(data))
        if not chunk:
            raise ConnectionError("closed")
        data += chunk
    return data


def fetch(url):
    with urllib.request.urlopen(url, timeout=10) as reply:
        return reply.headers, reply.read()


def play(conn, url, send):
    """Do what the Chromecast player does: read the playlist, then its segments."""
    headers, master = fetch(url)
    log("playlist content-type:", headers.get("Content-Type"))
    log("playlist cors:", headers.get("Access-Control-Allow-Origin"))
    for line in master.decode().splitlines():
        if line.startswith("#EXT-X-STREAM-INF"):
            log("stream info:", line)
        elif line and not line.startswith("#"):
            url = urllib.parse.urljoin(url, line)
    send("web-5", MEDIA, {"type": "MEDIA_STATUS", "status": [{"playerState": "BUFFERING", "mediaSessionId": 1}]})
    seen, saved = set(), 0
    end = time.time() + SECONDS
    with open(OUTPUT, "wb") as out:
        while time.time() < end:
            _, playlist = fetch(url)
            for line in playlist.decode().splitlines():
                if line and not line.startswith("#") and line not in seen:
                    seen.add(line)
                    _, segment = fetch(urllib.parse.urljoin(url, line))
                    out.write(segment)
                    saved += len(segment)
                    if len(seen) == 1:
                        send("web-5", MEDIA, {"type": "MEDIA_STATUS", "status": [{"playerState": "PLAYING", "mediaSessionId": 1}]})
            time.sleep(1)
    log(f"saved {len(seen)} segments, {saved} bytes")
    send("web-5", MEDIA, {"type": "MEDIA_STATUS", "status": [{"playerState": "IDLE", "idleReason": "FINISHED", "mediaSessionId": 1}]})


def play_file(media, send):
    """Do what the Chromecast player does with a file: download it and its subtitles."""
    send("web-5", MEDIA, {"type": "MEDIA_STATUS", "status": [{"playerState": "BUFFERING", "mediaSessionId": 1}]})
    for track in media.get("tracks", []):
        headers, body = fetch(track["trackContentId"])
        log("subtitles:", track["trackContentType"], "cors:", headers.get("Access-Control-Allow-Origin"), body.decode().splitlines()[0])
    headers, body = fetch(media["contentId"])
    with open(OUTPUT, "wb") as out:
        out.write(body)
    log(f"saved the file, {len(body)} bytes, content-type {headers.get('Content-Type')}")
    send("web-5", MEDIA, {"type": "MEDIA_STATUS", "status": [{"playerState": "PLAYING", "mediaSessionId": 1, "currentTime": 1.0,
                                                               "media": {"duration": 10.0}}]})
    time.sleep(2)
    send("web-5", MEDIA, {"type": "MEDIA_STATUS", "status": [{"playerState": "IDLE", "idleReason": "FINISHED", "mediaSessionId": 1}]})


def serve(conn):
    lock = threading.Lock()

    def send(source, namespace, payload):
        with lock:
            conn.sendall(encode(source, "sender-ktelly", namespace, payload))

    while True:
        try:
            (length,) = struct.unpack(">I", read_exact(conn, 4))
            fields = decode(read_exact(conn, length))
        except (ConnectionError, OSError):
            log("connection closed")
            return
        namespace, payload = fields.get(4, ""), json.loads(fields.get(6, "{}") or "{}")
        kind = payload.get("type")
        if namespace == HEARTBEAT:
            if kind == "PING":
                send("receiver-0", HEARTBEAT, {"type": "PONG"})
            continue
        log("got", kind, "for", fields.get(3))
        if kind == "LAUNCH":
            send("receiver-0", RECEIVER, {"type": "RECEIVER_STATUS", "requestId": payload.get("requestId"), "status": {"applications": [
                {"appId": payload["appId"], "transportId": "web-5", "sessionId": "session-1", "displayName": "Default Media Receiver"}]}})
        elif kind == "LOAD":
            media = payload["media"]
            log("load", media["contentId"], media["contentType"], media["streamType"])
            if media["streamType"] == "BUFFERED":
                threading.Thread(target=play_file, args=(media, send), daemon=True).start()
            else:
                threading.Thread(target=play, args=(conn, media["contentId"], send), daemon=True).start()
        elif kind == "STOP":
            send("receiver-0", RECEIVER, {"type": "RECEIVER_STATUS", "status": {"applications": []}})


def main():
    work = tempfile.mkdtemp()
    key, cert = os.path.join(work, "key.pem"), os.path.join(work, "cert.pem")
    subprocess.run(["openssl", "req", "-x509", "-newkey", "rsa:2048", "-nodes", "-days", "1", "-subj", "/CN=fake-cast",
                    "-keyout", key, "-out", cert], check=True, capture_output=True)
    context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    context.load_cert_chain(cert, key)
    server = socket.socket()
    server.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    server.bind(("127.0.0.1", PORT))
    server.listen(1)
    log("fake Cast device listening on", PORT)
    while True:
        conn, _ = server.accept()
        threading.Thread(target=serve, args=(context.wrap_socket(conn, server_side=True),), daemon=True).start()


main()
