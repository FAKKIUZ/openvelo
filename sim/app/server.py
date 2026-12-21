#!/usr/bin/env python3
"""Browser front end of the firmware simulator. Standard library only; listens on 127.0.0.1 only.
SPDX-License-Identifier: GPL-3.0-or-later
    server.py SIM_BINARY CARD_DIR TRACK.txt [PORT]
"""
import json
import os
import subprocess
import sys
import threading
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

FRAME = 240 * 320 * 2
HERE = os.path.dirname(os.path.abspath(__file__))
ARGS = {"p": 3, "k": 2, "v": 1, "t": 1, "r": 0, "g": 1, "b": 1, "s": 1, "c": 1, "n": 1}


class Sim:
    def __init__(self, cmd):
        self.lock = threading.Lock()
        self.proc = subprocess.Popen(cmd, stdin=subprocess.PIPE, stdout=subprocess.PIPE)

    def step(self, events):
        lines = []
        for ev in events:
            name, args = ev[0], ev[1:]
            if ARGS.get(name) != len(args) or not all(type(a) is int and -1000 <= a <= 1000 for a in args):
                raise ValueError("bad command")
            lines.append(" ".join([name] + [str(a) for a in args]))
        with self.lock:
            self.proc.stdin.write(("\n".join(lines + ["f"]) + "\n").encode("ascii"))
            self.proc.stdin.flush()
            frame = self.proc.stdout.read(FRAME)
        if len(frame) != FRAME:
            raise OSError("simulator stopped")
        return frame


def make_server(sim, port):
    class Handler(BaseHTTPRequestHandler):
        def log_message(self, *_):
            pass

        def reply(self, code, kind, body):
            self.send_response(code)
            self.send_header("Content-Type", kind)
            self.send_header("Content-Length", str(len(body)))
            self.send_header("Cache-Control", "no-store")
            self.end_headers()
            self.wfile.write(body)

        def local(self):                          # refuse DNS-rebinding requests
            now = self.server.server_address[1]
            return self.headers.get("Host") in ("127.0.0.1:%d" % now, "localhost:%d" % now)

        def do_GET(self):
            if not self.local() or self.path != "/":
                return self.reply(404, "text/plain", b"not found")
            with open(os.path.join(HERE, "index.html"), "rb") as f:
                return self.reply(200, "text/html; charset=utf-8", f.read())

        def do_POST(self):
            # a JSON content type cannot be sent cross-origin without a preflight, which is never granted
            if not self.local() or self.path != "/step" or self.headers.get("Content-Type") != "application/json":
                return self.reply(404, "text/plain", b"not found")
            try:
                length = int(self.headers.get("Content-Length", "0"))
                if not 0 < length <= 16384:
                    raise ValueError("bad length")
                frame = sim.step(json.loads(self.rfile.read(length)))
            except (ValueError, TypeError, IndexError, KeyError):
                return self.reply(400, "text/plain", b"bad request")
            except OSError:
                return self.reply(500, "text/plain", b"simulator stopped")
            return self.reply(200, "application/octet-stream", frame)

    return ThreadingHTTPServer(("127.0.0.1", port), Handler)


if __name__ == "__main__":
    if len(sys.argv) not in (4, 5):
        sys.exit(__doc__)
    server = make_server(Sim(sys.argv[1:4]), int(sys.argv[4]) if len(sys.argv) == 5 else 8701)
    print("simulatore: http://127.0.0.1:%d/   (Ctrl+C per uscire)" % server.server_address[1], flush=True)
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass
