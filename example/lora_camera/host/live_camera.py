"""Live video of a camera through LoRa, shown in a page of this computer.

usage: live_camera.py [--port 8130] [--log FILE.jsonl]     then open http://127.0.0.1:8130

The camera is the one of the far computer, or the one of this computer: then its
frames go by the network to the far computer and come back by LoRa. The picture
shown is decoded here from the bytes that the board got from the radio. No
picture is written to the disk. See ../README.md.
"""

import argparse
import json
import sys
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

import transmission
from transmission import BUDGET, HERE, SIZE, Transmission


class Page(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"
    current, changing, log = None, threading.Lock(), None  # shared by all requests

    def log_message(self, *_):
        pass

    def handle(self):
        try:
            super().handle()
        except ConnectionError:
            pass  # the page was closed

    def give(self, data=b"", kind="application/octet-stream", code=200):
        self.send_response(code)
        self.send_header("Content-Type", kind)
        self.send_header("Content-Length", str(len(data)))
        self.send_header("Cache-Control", "no-store")
        self.send_header("X-Frame-Options", "DENY")
        self.send_header("Content-Security-Policy", "frame-ancestors 'none'")
        try:
            self.end_headers()
            self.wfile.write(data)
        except ConnectionError:
            self.close_connection = True

    def mine(self):
        """Other sites open in the browser must not reach the cameras."""
        port = self.server.server_address[1]
        return self.headers.get("Host") in (f"localhost:{port}", f"127.0.0.1:{port}")

    def do_GET(self):
        if not self.mine():
            self.give(code=403)
        elif self.path == "/":
            self.give((HERE / "page.html").read_bytes(), "text/html; charset=utf-8")
        elif self.path.startswith("/frame?after="):
            self.frame(int(self.path.split("=")[1]))
        else:
            self.give(code=404)

    def frame(self, after):
        """Waits for a frame other than `after`, or a new state: a line of JSON, and the picture."""
        t = Page.current
        if not t:
            time.sleep(0.3)
            return self.give(b'{"state":"parado","on":false}\n')
        t.watched = time.time()

        def new():
            return t.shown is not None and t.shown[0]["k"] != after

        with t.fresh:
            state = t.state
            t.fresh.wait_for(lambda: new() or t.state != state, 1)
            row, pixels = t.shown if new() else ({}, b"")
            head = json.dumps(row | dict(state=t.state, on=t.on, source=t.source, sf=t.sf))
        self.give(head.encode() + b"\n" + pixels)

    def do_POST(self):
        n = int(self.headers.get("Content-Length") or 0)
        data = self.rfile.read(n) if 0 <= n <= 65536 else b""
        if not self.mine() or self.headers.get("X-Lora") != "1":
            self.close_connection = True
            return self.give(code=403)
        if self.path == "/camera":
            t = Page.current
            if t and t.source == "near" and len(data) == SIZE:
                t.camera(data)
        elif self.path in ("/start", "/stop"):
            with Page.changing:
                code = self.change(json.loads(data) if self.path == "/start" else None)
            if code != 200:
                return self.give(code=code)
        else:
            return self.give(code=404)
        self.give(b"{}", "application/json")

    def change(self, wanted):
        """Stops what is going on and, if there is something wanted, starts it. Returns the HTTP code."""
        t = Page.current
        if t:
            t.stop()
            t.join(20)
            if t.is_alive():
                return 409  # the serial port is still taken
        if wanted:
            if wanted["source"] not in ("far", "near") or wanted["sf"] not in BUDGET:
                return 400
            Page.current = Transmission(wanted["source"], wanted["sf"], Page.log)
            Page.current.start()
        return 200


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--port", type=int, default=8130)
    parser.add_argument("--log", help="adds the measurements of every frame to this file")
    args = parser.parse_args()
    if not transmission.FAR_HOST:
        sys.exit("set LORA_FAR_HOST=user@host")
    transmission.install()
    if args.log:
        Page.log = open(args.log, "a")
    server = ThreadingHTTPServer(("127.0.0.1", args.port), Page)
    server.daemon_threads = True
    print(f"http://127.0.0.1:{args.port}", flush=True)
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass
    if Page.current:
        Page.current.stop()
        Page.current.join(20)


if __name__ == "__main__":
    main()
