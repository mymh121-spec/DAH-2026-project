"""Read-only loopback dashboard. No command or file-serving endpoints."""
from http.server import BaseHTTPRequestHandler, HTTPServer
import argparse
import json
from pathlib import Path

from .client import HOST, PLATFORMS, status


def snapshot(port):
    rows = []
    for slot, name in enumerate(PLATFORMS):
        try:
            info = status(port, slot, timeout=0.05)
        except (OSError, ValueError):
            info = {"state": "OFFLINE"}
        rows.append(dict(platform=name, **info))
    return rows


class Dashboard(BaseHTTPRequestHandler):
    def do_GET(self):
        if self.path == "/":
            body, mime = Path(__file__).with_name("index.html").read_bytes(), "text/html"
        elif self.path == "/status":
            body, mime = json.dumps(snapshot(self.server.port)).encode(), "application/json"
        else:
            return self.send_error(404)
        self.send_response(200)
        self.send_header("Content-Type", mime + "; charset=utf-8")
        self.send_header("Cache-Control", "no-store")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *args):
        pass


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", type=int, default=9200)
    parser.add_argument("--http", type=int, default=9201)
    args = parser.parse_args()
    with HTTPServer((HOST, args.http), Dashboard) as server:
        server.port = args.port
        print(f"http://{HOST}:{args.http}", flush=True)
        server.serve_forever()
