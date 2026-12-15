#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Ktelly contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""A pretend DLNA screen for tests.

It answers like a TV on port 9197, and when Ktelly says Play it downloads the
stream for a few seconds into a file, so the result can be checked with ffprobe.
Usage: fake-renderer.py OUTPUT.ts [SECONDS]
"""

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

state = {"uri": None}


def record(uri):
    got = 0
    start = time.time()
    with urllib.request.urlopen(uri, timeout=10) as r, open(OUT, "wb") as f:
        print("content-type:", r.headers.get("Content-Type"), flush=True)
        while time.time() - start < SECONDS:
            chunk = r.read(65536)
            if not chunk:
                break
            f.write(chunk)
            got += len(chunk)
    print(f"recorded {got} bytes", flush=True)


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
        if action == "SetAVTransportURI":
            state["uri"] = unescape(re.search(r"<CurrentURI>(.*?)</CurrentURI>", body).group(1))
            print("uri:", state["uri"], flush=True)
        elif action == "Play" and state["uri"]:
            threading.Thread(target=record, args=(state["uri"],), daemon=True).start()
        reply = f'<?xml version="1.0"?><s:Envelope xmlns:s="http://schemas.xmlsoap.org/soap/envelope/"><s:Body><u:{action}Response xmlns:u="urn:schemas-upnp-org:service:AVTransport:1"/></s:Body></s:Envelope>'.encode()
        self.send_response(200)
        self.send_header("Content-Type", 'text/xml; charset="utf-8"')
        self.send_header("Content-Length", str(len(reply)))
        self.end_headers()
        self.wfile.write(reply)

    def log_message(self, *_):
        pass


ThreadingHTTPServer(("127.0.0.1", 9197), Handler).serve_forever()
