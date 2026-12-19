#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Telly contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""A pretend Miracast TV for tests, on this computer.

It connects to Telly's RTSP port, answers like a Samsung UE55NU7300 (the formats it sent in a real
session), asks for the stream on RTP port 19000 and decodes what arrives for a few seconds.
It prints the H.264 profile, the MPEG-TS PIDs and how many pictures it decoded.
Run Telly with TELLY_MIRACAST_LOCAL=1 telly --miracast "Test TV" --test, then this.
Usage: fake-miracast-sink.py [SECONDS]
"""

import socket
import sys
import time

import gi

gi.require_version("Gst", "1.0")
from gi.repository import GLib, Gst  # noqa: E402

SECONDS = float(sys.argv[1]) if len(sys.argv) > 1 else 8
RTP_PORT = 19000
# What the Samsung answered to GET_PARAMETER.
PARAMETERS = {
    "wfd_audio_codecs": "LPCM 00000003 00, AAC 00000001 00",
    "wfd_video_formats": "40 00 01 10 000001e3 0f3fffff 00000fff 00 0000 00c8 01 none none",
    "wfd_client_rtp_ports": f"RTP/AVP/UDP;unicast {RTP_PORT} 0 mode=play",
}


class Rtsp:
    def __init__(self, sock):
        self.sock = sock
        self.buf = b""
        self.cseq = 100
        self.pending = []  # requests from Telly that came while we waited for an answer

    def read(self):
        if self.pending:
            return self.pending.pop(0)
        return self.read_socket()

    def read_socket(self):
        while b"\r\n\r\n" not in self.buf:
            chunk = self.sock.recv(4096)
            if not chunk:
                raise ConnectionError("Telly closed the connection")
            self.buf += chunk
        head, _, self.buf = self.buf.partition(b"\r\n\r\n")
        lines = head.decode().split("\r\n")
        headers = {k.strip().lower(): v.strip() for k, _, v in (line.partition(":") for line in lines[1:])}
        length = int(headers.get("content-length", 0))
        while len(self.buf) < length:
            self.buf += self.sock.recv(4096)
        body, self.buf = self.buf[:length].decode(), self.buf[length:]
        return lines[0], headers, body

    def reply(self, cseq, extra="", body=""):
        msg = f"RTSP/1.0 200 OK\r\nCSeq: {cseq}\r\n{extra}"
        if body:
            msg += f"Content-Type: text/parameters\r\nContent-Length: {len(body)}\r\n"
        self.sock.sendall((msg + "\r\n" + body).encode())

    def request(self, method, url, extra=""):
        self.cseq += 1
        self.sock.sendall(f"{method} {url} RTSP/1.0\r\nCSeq: {self.cseq}\r\n{extra}\r\n".encode())
        while True:
            message = self.read_socket()
            if message[0].startswith("RTSP/"):
                return message[0], message[1]
            self.pending.append(message)


def decoder():
    # OpenH264 where FFmpeg comes without H.264, as on Fedora.
    for name in ("avdec_h264", "openh264dec"):
        if Gst.ElementFactory.find(name):
            return name
    sys.exit("No H.264 decoder: install the GStreamer libav or OpenH264 plugin")


def connect():
    for _ in range(50):
        try:
            return socket.create_connection(("127.0.0.1", 7236), timeout=10)
        except OSError:
            time.sleep(0.2)
    sys.exit("Telly is not listening on port 7236")


def main():
    Gst.init(None)
    rtsp = Rtsp(connect())
    url = None
    presentation = None
    # M1 to M5: Telly asks, we answer like the TV.
    while url is None:
        first, headers, body = rtsp.read()
        method = first.split()[0]
        cseq = headers.get("cseq")
        if method == "OPTIONS":
            rtsp.reply(cseq, "Public: org.wfa.wfd1.0, GET_PARAMETER, SET_PARAMETER\r\n")
            rtsp.request("OPTIONS", "*", "Require: org.wfa.wfd1.0\r\n")  # M2
        elif method == "GET_PARAMETER":
            asked = [line.strip() for line in body.splitlines() if line.strip()]
            rtsp.reply(cseq, body="".join(f"{k}: {PARAMETERS[k]}\r\n" for k in asked if k in PARAMETERS))
        elif method == "SET_PARAMETER":
            rtsp.reply(cseq)
            for line in body.splitlines():
                if line.startswith("wfd_video_formats"):
                    print("Telly chose:", line)
                if line.startswith("wfd_presentation_URL"):
                    presentation = line.split(":", 1)[1].split()[0]
                if "wfd_trigger_method: SETUP" in line:
                    url = presentation
        else:
            rtsp.reply(cseq)

    # The receiver starts before PLAY, so the first picture is not missed.
    pipeline = Gst.parse_launch(
        f"udpsrc port={RTP_PORT} caps=\"application/x-rtp,media=video,clock-rate=90000,encoding-name=MP2T\" "
        "! rtpjitterbuffer ! rtpmp2tdepay ! tsdemux name=demux "
        f"demux. ! queue ! h264parse name=parse ! {decoder()} ! fakesink name=video signal-handoffs=true "
        "demux. ! queue ! aacparse ! fakesink"
    )
    pictures = [0]
    pipeline.get_by_name("video").connect("handoff", lambda *a: pictures.__setitem__(0, pictures[0] + 1))
    pipeline.set_state(Gst.State.PLAYING)

    _, headers = rtsp.request("SETUP", url, f"Transport: RTP/AVP/UDP;unicast;client_port={RTP_PORT}\r\n")  # M6
    session = headers.get("session", "").split(";")[0]
    rtsp.request("PLAY", url, f"Session: {session}\r\n")  # M7

    loop = GLib.MainLoop()
    GLib.timeout_add(int(SECONDS * 1000), loop.quit)
    loop.run()

    caps = pipeline.get_by_name("parse").get_static_pad("src").get_current_caps()
    pipeline.set_state(Gst.State.NULL)
    rtsp.sock.close()
    profile = caps.get_structure(0).get_string("profile") if caps else None
    print(f"profile: {profile}")
    print(f"pictures decoded: {pictures[0]} in {SECONDS:g} seconds")
    ok = profile == "constrained-baseline" and pictures[0] > SECONDS * 10
    print("PASS" if ok else "FAIL")
    sys.exit(0 if ok else 1)


main()
