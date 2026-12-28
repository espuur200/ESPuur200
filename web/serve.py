#!/usr/bin/env python3
"""Serve the built demo on this machine: serve.py [PORT] [FOLDER].

As python3 -m http.server, but it tells the browser to ask for each file
again: Safari otherwise keeps old scripts through any number of reloads.
"""
import functools
import http.server
import pathlib
import sys


class Handler(http.server.SimpleHTTPRequestHandler):
    def end_headers(self):
        self.send_header("Cache-Control", "no-cache")
        super().end_headers()


port = int(sys.argv[1]) if len(sys.argv) > 1 else 8123
site = sys.argv[2] if len(sys.argv) > 2 else pathlib.Path(__file__).parent.parent / "build-web/site"
http.server.ThreadingHTTPServer(("127.0.0.1", port), functools.partial(Handler, directory=str(site))).serve_forever()
