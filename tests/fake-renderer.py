#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Ktelly contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""A pretend DLNA screen for tests.

It answers like a TV on port 9197, and when Ktelly says Play it downloads the
stream for a few seconds into a file, so the result can be checked with ffprobe.
Usage: fake-renderer.py OUTPUT.ts [SECONDS]
With FAKE_REFUSE_FILES=1 it turns down anything but the live stream, like a TV that
cannot play a file.
"""

import os
import re
import sys
import threading
import time
import urllib.request
from html import unescape
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

OUT = sys.argv[1]
SECONDS = float(sys.argv[2]) if len(sys.argv) > 2 else 6

DESCRIPTION = """<?xml version="1.0"?>
<root xmlns="urn:schemas-upnp-org:device-1-0"><device>
<deviceType>urn:schemas-upnp-org:device:MediaRenderer:1</deviceType>
<friendlyName>Test Screen</friendlyName><manufacturer>Ktelly</manufacturer><modelName>Fake TV</modelName>
<serviceList><service>
<serviceType>urn:schemas-upnp-org:service:AVTransport:1</serviceType>
<controlURL>/upnp/control/AVTransport1</controlURL>
</service></serviceList></device></root>"""

state = {"uri": None, "transport": "NO_MEDIA_PRESENT"}

# What a Samsung TV says it plays, in part.
SINK = "http-get:*:video/mp4:*,http-get:*:video/x-mkv:*,http-get:*:video/mpeg:*,http-get:*:audio/mpeg:*"


def record(uri):
    got = 0
    start = time.time()
    state["transport"] = "PLAYING"
    # Ask like a Samsung TV does, for a byte range and the subtitles.
    req = urllib.request.Request(uri, headers={"Range": "bytes=0-", "getcaptionInfo.sec": "1"})
    with urllib.request.urlopen(req, timeout=10) as r, open(OUT, "wb") as f:
        print("status:", r.status, flush=True)
        print("content-type:", r.headers.get("Content-Type"), flush=True)
        print("accept-ranges:", r.headers.get("Accept-Ranges"), flush=True)
        caption = r.headers.get("CaptionInfo.sec")
        if caption:
            print("caption:", caption, flush=True)
            with urllib.request.urlopen(caption, timeout=10) as c:
                print("subtitles:", c.read().decode("utf-8-sig").split("\n")[2], flush=True)
        while time.time() - start < SECONDS:
            chunk = r.read(65536)
            if not chunk:
                break
            f.write(chunk)
            got += len(chunk)
    print(f"recorded {got} bytes", flush=True)
    # A TV keeps playing what it downloaded.
    time.sleep(max(0, SECONDS - (time.time() - start)))
    state["transport"] = "STOPPED"


class Handler(BaseHTTPRequestHandler):
    def do_GET(self):
        body = DESCRIPTION.encode()
        self.send_response(200)
        self.send_header("Content-Type", "text/xml")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def do_POST(self):
        body = self.rfile.read(int(self.headers.get("Content-Length", 0))).decode()
        action = self.headers.get("SOAPACTION", "").strip('"').split("#")[-1]
        print("action:", action, flush=True)
        print("user agent:", self.headers.get("User-Agent"), flush=True)
        values = ""
        if action == "SetAVTransportURI" and os.environ.get("FAKE_REFUSE_FILES") == "1" and "/media" in body:
            print("refusing the file", flush=True)
            fault = ('<?xml version="1.0"?><s:Envelope xmlns:s="http://schemas.xmlsoap.org/soap/envelope/"><s:Body><s:Fault>'
                     '<faultcode>s:Client</faultcode><faultstring>UPnPError</faultstring><detail><UPnPError xmlns="urn:schemas-upnp-org:control-1-0">'
                     '<errorCode>714</errorCode><errorDescription>Illegal MIME-type</errorDescription></UPnPError></detail></s:Fault></s:Body></s:Envelope>').encode()
            self.send_response(500)
            self.send_header("Content-Type", 'text/xml; charset="utf-8"')
            self.send_header("Content-Length", str(len(fault)))
            self.end_headers()
            self.wfile.write(fault)
            return
        if action == "SetAVTransportURI":
            state["uri"] = unescape(re.search(r"<CurrentURI>(.*?)</CurrentURI>", body).group(1))
            print("uri:", state["uri"], flush=True)
            meta = unescape(re.search(r"<CurrentURIMetaData>(.*?)</CurrentURIMetaData>", body, re.S).group(1))
            print("metadata:", meta, flush=True)
        elif action == "Play" and state["uri"] and state["transport"] != "PLAYING":
            threading.Thread(target=record, args=(state["uri"],), daemon=True).start()
        elif action == "GetProtocolInfo":
            values = f"<Source></Source><Sink>{SINK}</Sink>"
        elif action == "GetTransportInfo":
            values = f"<CurrentTransportState>{state['transport']}</CurrentTransportState><CurrentTransportStatus>OK</CurrentTransportStatus>"
        elif action == "GetPositionInfo":
            values = "<Track>1</Track><TrackDuration>0:00:10</TrackDuration><RelTime>0:00:01</RelTime>"
        reply = f'<?xml version="1.0"?><s:Envelope xmlns:s="http://schemas.xmlsoap.org/soap/envelope/"><s:Body><u:{action}Response xmlns:u="urn:schemas-upnp-org:service:AVTransport:1">{values}</u:{action}Response></s:Body></s:Envelope>'.encode()
        self.send_response(200)
        self.send_header("Content-Type", 'text/xml; charset="utf-8"')
        self.send_header("Content-Length", str(len(reply)))
        self.end_headers()
        self.wfile.write(reply)

    def log_message(self, *_):
        pass


ThreadingHTTPServer(("127.0.0.1", 9197), Handler).serve_forever()
